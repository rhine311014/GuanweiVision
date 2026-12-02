// 20261119 ZJH 方案目录读写实现
#include "gw/core/ProjectStore.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QRegularExpression>
#include <QSet>
#include <QSysInfo>
#include <climits>
#include <cmath>

#include "gw/core/AtomicFile.h"
#include "gw/core/Log.h"
#include "gw/core/ModelJson.h"

namespace gw {

namespace {

const QString s_strProjectFile = QStringLiteral("project.json");  // 20261119 ZJH 方案文件名
const QString s_strRecipeFile = QStringLiteral("recipe.json");    // 20261119 ZJH 品种文件名
const QString s_strStateFile = QStringLiteral("state.json");      // 20261119 ZJH 状态文件名
const QString s_strRecipesDir = QStringLiteral("recipes");        // 20261119 ZJH 品种目录
const QString s_strModelsDir = QStringLiteral("models");          // 20261119 ZJH 模板目录
const QString s_strCalibDir = QStringLiteral("calib");            // 20261126 ZJH 各相机标定 Mark 的模板（跟方案走）

const QString s_strLockFile = QStringLiteral("project.lock");     // 20261129 ZJH 写锁：写盘时短暂拿着
const QString s_strTuningFile = QStringLiteral("tuning.lock");    // 20261129 ZJH 调机中标记：观微调机时一直拿着
const QString s_strRecordFile = QStringLiteral("lastsave.json");  // 20261129 ZJH 保存记录：每个文件最后是谁写的

// 20261129 ZJH 内容的 SHA-256（十六进制），保存日志里记下每个要提交文件的内容，补完时核对
QByteArray sha256Hex(const QByteArray& baData) {
    return QCryptographicHash::hash(baData, QCryptographicHash::Sha256).toHex();
}

// 20261129 ZJH 锁文件里记的占用者，说成一句：“上位机程序 host.exe（进程号 123，电脑 PC1）”；读不到为空
QString lockHolder(QLockFile& file) {
    qint64 nPid = 0;
    QString strHost;
    QString strApp;
    if (!file.getLockInfo(&nPid, &strHost, &strApp)) {
        return {};
    }
    return QStringLiteral("%1（进程号 %2%3）")
        .arg(strApp.isEmpty() ? QStringLiteral("不知名的程序") : strApp)
        .arg(nPid)
        .arg(strHost.isEmpty() ? QString() : QStringLiteral("，电脑 %1").arg(strHost));
}

constexpr int s_nEmptyLockStaleMs = 2000;  // 20261129 ZJH 空的锁文件放了多久就当残留

// 20261129 ZJH 拿锁，最多等 nWaitMs。QLockFile 按锁文件里的进程号认残留；拿锁的进程刚建好文件、还没写进程号就被强杀时
// 留下空文件，认不出是谁的（又不按时间过期）就永远拿不到：空了 2 秒以上的当残留删掉再拿（活着的程序建完马上就写进程号）
bool lockWithin(QLockFile& file, const QString& strPath, int nWaitMs) {
    QElapsedTimer timer;
    timer.start();
    if (file.tryLock(nWaitMs)) {
        return true;
    }
    qint64 nPid = 0;
    QString strHost;
    QString strApp;
    if (file.error() != QLockFile::LockFailedError || file.getLockInfo(&nPid, &strHost, &strApp)) {
        return false;
    }
    const QFileInfo info(strPath);
    if (!info.exists() || info.lastModified().msecsTo(QDateTime::currentDateTime()) <= s_nEmptyLockStaleMs) {
        return false;
    }
    qCWarning(lcCore).noquote() << "锁文件是空的（拿锁的程序可能刚建完就被强杀），当残留删掉："
                                << QDir::toNativeSeparators(strPath);
    file.removeStaleLockFile();
    return file.tryLock(static_cast<int>(std::max<qint64>(0, nWaitMs - timer.elapsed())));
}

// 20261129 ZJH 拿写锁（目录要已存在），最多等 nWaitMs；拿不到返回空并说清是谁占着
std::unique_ptr<QLockFile> acquireWriteLock(const QString& strDir, int nWaitMs, SaveFail& eFail, QString& strErr) {
    auto pFile = std::make_unique<QLockFile>(QDir(strDir).filePath(s_strLockFile));
    pFile->setStaleLockTime(0);  // 20261129 ZJH 不按时间算过期：只有占锁的进程已经不在了才当残留锁清掉
    if (lockWithin(*pFile, QDir(strDir).filePath(s_strLockFile), nWaitMs)) {
        return pFile;
    }
    const QString strNative = QDir::toNativeSeparators(strDir);
    if (pFile->error() == QLockFile::LockFailedError) {
        const QString strWho = lockHolder(*pFile);
        eFail = SaveFail::Busy;
        strErr = QStringLiteral("方案目录 %1 正在写盘（%2拿着写锁），等了 %3 毫秒还没写完；稍后再试")
                     .arg(strNative, strWho.isEmpty() ? QStringLiteral("另一个程序") : strWho)
                     .arg(nWaitMs);
    } else {
        eFail = SaveFail::Io;
        strErr = QStringLiteral("方案目录 %1 里放不了锁文件 %2（没有写权限或磁盘满），不能写盘")
                     .arg(strNative, s_strLockFile);
    }
    return nullptr;
}

// 20261129 ZJH 相对路径是哪个品种的文件：recipes/NNN-名字/... 返回品种号并给出名字；不是品种的返回 0
int recipeOfPath(const QString& strRel, QString* pName = nullptr) {
    static const QRegularExpression s_re(QStringLiteral("^recipes/(\\d{3,})-([^/]*)/"));
    const QRegularExpressionMatch match = s_re.match(strRel);
    if (!match.hasMatch()) {
        return 0;
    }
    if (pName) {
        *pName = match.captured(2);
    }
    return match.captured(1).toInt();
}

// 20261129 ZJH 文件说成现场叫法：“品种 1「φ8 小件」（recipes/001-φ8 小件/recipe.json）”“方案文件 project.json”
QString describeFile(const QString& strRel) {
    QString strName;
    const int nNo = recipeOfPath(strRel, &strName);
    if (nNo > 0) {
        return QStringLiteral("品种 %1「%2」（%3）").arg(nNo).arg(strName, strRel);
    }
    if (strRel.startsWith(QStringLiteral("calib/"))) {
        return QStringLiteral("标定模板 %1").arg(strRel);
    }
    return QStringLiteral("方案文件 %1").arg(strRel);
}

// 20261129 ZJH 读保存记录（坏了、没有都当空的：只用来说清是谁改的、看有没有别人的改动）
JsonNode readRecord(const QString& strDir) {
    QFile file(QDir(strDir).filePath(s_strRecordFile));
    JsonNode node;
    JsonParseError err;
    if (!file.open(QIODevice::ReadOnly) || !parseJson(file.readAll(), node, err) || !node.isObject()) {
        return JsonNode::object();
    }
    return node;
}

// 20261129 ZJH 保存记录里某个文件的那一项
const JsonNode* recordEntry(const JsonNode& record, const QString& strRel) {
    const JsonNode* pFiles = record.find(QStringLiteral("files"));
    return pFiles && pFiles->isObject() ? pFiles->find(strRel) : nullptr;
}

// 20261129 ZJH 记录里一项说成“谁、什么时候”：“上位机接口（进程号 123，11-29 10:00:01）”；没有记录时说不知道是谁
QString whoOf(const JsonNode* pEntry) {
    if (!pEntry || !pEntry->isObject()) {
        return QStringLiteral("别的程序（没有保存记录，可能是手改或旧版程序）");
    }
    const auto text = [pEntry](const char* pszKey) {
        const JsonNode* p = pEntry->find(QString::fromLatin1(pszKey));
        return p ? p->toString() : QString();
    };
    const JsonNode* pPid = pEntry->find(QStringLiteral("pid"));
    const QString strBy = text("by");
    const QString strHost = text("host");
    const QDateTime dtTime = QDateTime::fromString(text("time"), Qt::ISODate);
    return QStringLiteral("%1（进程号 %2%3%4）")
        .arg(strBy.isEmpty() ? QStringLiteral("别的程序") : strBy)
        .arg(pPid ? static_cast<qint64>(pPid->toNumber()) : 0)
        .arg(strHost.isEmpty() ? QString() : QStringLiteral("，电脑 %1").arg(strHost))
        .arg(dtTime.isValid()
                 ? QStringLiteral("，%1").arg(dtTime.toLocalTime().toString(QStringLiteral("MM-dd HH:mm:ss")))
                 : QString());
}

// 20261129 ZJH 保存记录里的一项：内容摘要、谁、进程号、电脑、时间
JsonNode writerEntry(const QString& strWriter, const QByteArray& baSha) {
    return JsonNode::object(
        {{QStringLiteral("sha256"), JsonNode::string(QString::fromLatin1(baSha))},
         {QStringLiteral("by"), JsonNode::string(strWriter.isEmpty() ? QStringLiteral("不知名的程序") : strWriter)},
         {QStringLiteral("pid"), JsonNode::number(static_cast<double>(QCoreApplication::applicationPid()))},
         {QStringLiteral("host"), JsonNode::string(QSysInfo::machineHostName())},
         {QStringLiteral("time"), JsonNode::string(QDateTime::currentDateTimeUtc().toString(Qt::ISODate))}});
}

// 20261129 ZJH state.json 节点里的当前品种号：1 起的整数；小数、超出 int、0 都当没选（返回 0）
int recipeNoOf(const JsonNode& node) {
    // 20261129 ZJH 原来 1e20 直接转 int 是未定义行为
    if (const JsonNode* pNo = node.find(QStringLiteral("currentRecipe")); pNo && pNo->isNumber()) {
        const double dNo = pNo->toNumber();
        if (dNo >= 1 && dNo <= INT_MAX && std::floor(dNo) == dNo) {
            return static_cast<int>(dNo);
        }
    }
    return 0;
}

// 20261129 ZJH state.json 原样内容里的当前品种号；读不懂返回 0
int stateRecipeOf(const QByteArray& baState) {
    JsonNode node;
    JsonParseError err;
    return parseJson(baState, node, err) ? recipeNoOf(node) : 0;
}

// 20261119 ZJH 校验回调：能解析成 JSON 就算可用（语义校验在后面做）
bool checkJson(const QByteArray& baData, QString& strWhy) {
    JsonNode node;
    JsonParseError err;
    // 20261119 ZJH 解析失败：截断、乱码都会落到这里
    if (!parseJson(baData, node, err)) {
        strWhy = QStringLiteral("内容损坏（第 %1 行第 %2 列：%3）").arg(err.nLine).arg(err.nColumn).arg(err.strMessage);
        return false;
    }
    return true;
}

// 20261119 ZJH 读一个 JSON 文件（带备份），解析成节点
bool readJsonWithBackup(const QString& strPath, JsonNode& nodeOut, bool& bUsedBackup, QString& strErr) {
    const BackupReadResult rd = readFileWithBackup(strPath, checkJson);  // 20261119 ZJH 先正式文件后备份
    // 20261119 ZJH 两份都不行
    if (!rd.bOk) {
        strErr = rd.strErr;
        return false;
    }
    JsonParseError err;
    parseJson(rd.baData, nodeOut, err);  // 20261119 ZJH 校验时已解析成功过，这里不会失败
    bUsedBackup = rd.bUsedBackup;
    strErr = rd.strErr;  // 20261119 ZJH 用了备份时，这是正式文件的问题
    return true;
}

// 20261119 ZJH 删除文件和它的 .bak、.tmp
void removeWithSiblings(const QString& strPath) {
    QFile::remove(strPath);
    QFile::remove(strPath + QStringLiteral(".bak"));
    QFile::remove(strPath + QStringLiteral(".tmp"));
}

// 20261119 ZJH 目录里只剩空目录时删掉它（自底向上）
void removeIfEmpty(const QString& strDir) {
    QDir dir(strDir);
    // 20261119 ZJH 先处理子目录
    for (const QString& strSub : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        removeIfEmpty(dir.filePath(strSub));
    }
    // 20261119 ZJH 自己空了就删
    if (dir.exists() && dir.isEmpty(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System)) {
        QDir().rmdir(strDir);
    }
}

const QString s_strJournal = QStringLiteral("save.journal");  // 20261119 ZJH 保存日志：这次保存要提交、要删的文件

// 20261119 ZJH 删掉目录下所有残留的 .tmp（没有保存日志时它们属于一次没写完的保存，作废）
void removeStrayTemps(const QString& strDir) {
    QDirIterator it(strDir, {QStringLiteral("*.tmp")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QFile::remove(it.next());
    }
}

// 20261119 ZJH 按保存日志提交：逐个把 <名>.tmp 改成正式名，删该删的文件，清空目录，最后删日志
// 可以重复执行：已提交的文件没有 .tmp 了，跳过
// 20261129 ZJH 没有 .tmp 的文件要核对正式文件：不在、或内容不是日志里记的（mapSha 有记录时）都报失败，
// 不能当成“已经提交过”——临时文件可能被别的程序删了，这次保存其实没落盘
bool applyJournal(const QString& strDir, const QStringList& listWrites, const QStringList& listDeletes,
                  const QMap<QString, QByteArray>& mapSha, QString& strErr) {
    const QDir dir(strDir);
    // 20261119 ZJH 提交写入
    for (const QString& strRel : listWrites) {
        const QString strPath = dir.filePath(strRel);
        // 20261119 ZJH 还有临时文件：没提交过（或提交到一半），提交它
        if (QFileInfo::exists(strPath + QStringLiteral(".tmp"))) {
            if (!commitTempFile(strPath, strErr)) {
                return false;
            }
            continue;
        }
        // 20261129 ZJH 没有临时文件：正式文件应当就是这次要写的内容
        QFile file(strPath);
        if (!file.open(QIODevice::ReadOnly)) {
            strErr = QStringLiteral(
                         "保存日志里要写的 %1 既没有临时文件也没有正式文件，上次保存的结果不确定（要人工核对方案文件）")
                         .arg(strRel);
            return false;
        }
        const auto itSha = mapSha.constFind(strRel);
        if (itSha != mapSha.cend() && sha256Hex(file.readAll()) != itSha.value()) {
            strErr = QStringLiteral(
                         "保存日志里要写的 %1 "
                         "没有临时文件，正式文件也不是这次保存的内容，上次保存的结果不确定（要人工核对方案文件）")
                         .arg(strRel);
            return false;
        }
    }
    QSet<QString> setDirsTouched;  // 20261119 ZJH 删过文件的目录
    // 20261119 ZJH 删除（删掉的工具的模板、改名或删除的品种的旧文件）
    for (const QString& strRel : listDeletes) {
        const QString strPath = dir.filePath(strRel);
        removeWithSiblings(strPath);
        setDirsTouched.insert(QFileInfo(strPath).absolutePath());
    }
    // 20261119 ZJH 被删空的品种目录一并删掉（recipes 目录本身保留）
    for (const QString& strTouched : setDirsTouched) {
        QString strRecipeDir = strTouched;
        // 20261119 ZJH 从 models 目录退到品种目录
        if (QFileInfo(strRecipeDir).fileName() == s_strModelsDir) {
            strRecipeDir = QFileInfo(strRecipeDir).absolutePath();
        }
        removeIfEmpty(strRecipeDir);
    }
    QFile::remove(dir.filePath(s_strJournal));  // 20261119 ZJH 提交完成
    return true;
}

// 20261119 ZJH 打开或保存前：有保存日志说明上次保存在提交阶段被打断，补完它（往前滚）；
// 没有日志的残留 .tmp 是没写完的保存，作废（往回滚）。补完了在 strNote 里说明
bool recoverJournal(const QString& strDir, QString& strNote, QString& strErr) {
    const QString strJournal = QDir(strDir).filePath(s_strJournal);
    // 20261119 ZJH 没有日志：清掉残留临时文件即可
    if (!QFileInfo::exists(strJournal)) {
        removeStrayTemps(strDir);
        return true;
    }
    QFile file(strJournal);
    JsonNode node;
    JsonParseError err;
    // 20261119 ZJH 日志是原子改名放上去的，读不了说明磁盘有问题：拒绝
    if (!file.open(QIODevice::ReadOnly) || !parseJson(file.readAll(), node, err) || !node.find("write") ||
        !node.find("delete")) {
        strErr = QStringLiteral("保存日志 %1 读不了，上次保存的结果不确定").arg(s_strJournal);
        return false;
    }
    file.close();
    QStringList listWrites;   // 20261119 ZJH 要提交的
    QStringList listDeletes;  // 20261119 ZJH 要删的
    for (const JsonNode& item : node.find("write")->items()) {
        listWrites << item.toString();
    }
    for (const JsonNode& item : node.find("delete")->items()) {
        listDeletes << item.toString();
    }
    QMap<QString, QByteArray> mapSha;  // 20261129 ZJH 各文件这次的内容摘要（旧版日志没有这一项）
    if (const JsonNode* pSha = node.find("sha256"); pSha && pSha->isObject()) {
        for (const JsonMember& member : pSha->members()) {
            mapSha.insert(member.first, member.second.toString().toLatin1());
        }
    }
    // 20261119 ZJH 往前滚
    if (!applyJournal(strDir, listWrites, listDeletes, mapSha, strErr)) {
        return false;
    }
    removeStrayTemps(strDir);
    strNote = QStringLiteral("上次保存被打断，已补完（%1 个文件）").arg(listWrites.size() + listDeletes.size());
    return true;
}

// 20261129 ZJH 方案目录里有没有保存日志（有 = 有人在提交，或上次提交被打断）
bool hasJournal(const QString& strDir) {
    return QFileInfo::exists(QDir(strDir).filePath(s_strJournal));
}

}  // namespace

ProjectStore::ProjectStore(const QString& strDir, StoreMode eMode)
    : m_strDir(strDir), m_eMode(eMode), m_strWriter(QCoreApplication::applicationName()) {}

ProjectStore::~ProjectStore() = default;

// 20261129 ZJH 可写时确保目录在（新建方案第一次保存时还没有）；只读时失败
bool ProjectStore::ensureWritable(QString& strErr) const {
    // 20261129 ZJH 只读打开的不能写
    if (m_eMode == StoreMode::ReadOnly) {
        m_eLastFail = SaveFail::ReadOnly;
        strErr = QStringLiteral("方案 %1 是只读打开的，不能保存").arg(QDir::toNativeSeparators(m_strDir));
        return false;
    }
    QDir().mkpath(m_strDir);
    return true;
}

// 20261129 ZJH 落盘记录：内容和摘要一起记
void ProjectStore::rememberSaved(const QString& strRel, const QByteArray& baData) {
    m_mapSaved.insert(strRel, baData);
    m_mapSavedSha.insert(strRel, sha256Hex(baData));
}

void ProjectStore::forgetSaved(const QString& strRel) {
    m_mapSaved.remove(strRel);
    m_mapSavedSha.remove(strRel);
}

void ProjectStore::forgetAllSaved() {
    m_mapSaved.clear();
    m_mapSavedSha.clear();
}

// 20261119 ZJH 文档对应的全部文件
QMap<QString, QByteArray> ProjectStore::filesOf(const Document& doc) {
    QMap<QString, QByteArray> mapFiles;                              // 20261119 ZJH 相对路径 -> 内容
    mapFiles.insert(s_strProjectFile, projectToBytes(doc.project));  // 20261119 ZJH 方案文件
    // 20261119 ZJH 每个品种：recipe.json 加 models/ 下的文件
    for (const Recipe& recipe : doc.mapRecipes) {
        const QString strRecipeDir = s_strRecipesDir + QLatin1Char('/') + recipeDirName(recipe);
        mapFiles.insert(strRecipeDir + QLatin1Char('/') + s_strRecipeFile, recipeToBytes(recipe));
        // 20261119 ZJH 模板文件
        for (auto it = recipe.mapModels.cbegin(); it != recipe.mapModels.cend(); ++it) {
            mapFiles.insert(strRecipeDir + QLatin1Char('/') + s_strModelsDir + QLatin1Char('/') + it.key(), it.value());
        }
    }
    // 20261126 ZJH 各相机标定 Mark 的模板：calib/ 下
    for (auto it = doc.mapCalibModels.cbegin(); it != doc.mapCalibModels.cend(); ++it) {
        mapFiles.insert(s_strCalibDir + QLatin1Char('/') + it.key(), it.value());
    }
    return mapFiles;
}

// 20261119 ZJH 打开方案目录
OpenResult ProjectStore::open() {
    OpenResult result;  // 20261119 ZJH 返回值
    const QDir dir(m_strDir);
    forgetAllSaved();  // 20261119 ZJH 打开失败时不留旧的落盘记录

    // 20261129 ZJH 只读：不补完、不删临时文件；有保存日志说明有人正在提交或上次没补完，读到的可能是半套，拒绝
    const QString strJournalBusy =
        QStringLiteral(
            "打不开方案：目录里有保存日志 "
            "%1（另一个程序正在保存，或上次保存被打断还没补完），只读打开不补；稍后再试，或用观微打开一次补完")
            .arg(s_strJournal);
    if (m_eMode == StoreMode::ReadOnly) {
        if (hasJournal(m_strDir)) {
            result.strErr = strJournalBusy;
            return result;
        }
    } else if (QFileInfo(m_strDir).isDir()) {
        // 20261129 ZJH 可写：补完、作废要动盘，拿着写锁做（别的程序可能正写到一半）；目录不在下面读文件会报打不开
        SaveFail eFail = SaveFail::None;
        const std::unique_ptr<QLockFile> pLock = acquireWriteLock(m_strDir, m_nLockWaitMs, eFail, result.strErr);
        if (!pLock) {
            result.strErr = QStringLiteral("打不开方案：%1").arg(result.strErr);
            return result;
        }
        // 20261119 ZJH ---------------- 上次保存若被打断，先补完或作废
        QString strNote;
        if (!recoverJournal(m_strDir, strNote, result.strErr)) {
            result.strErr = QStringLiteral("打不开方案：%1").arg(result.strErr);
            return result;
        }
        if (!strNote.isEmpty()) {
            result.listWarnings << strNote;
        }
    }

    // 20261119 ZJH ---------------- project.json
    JsonNode nodeProject;      // 20261119 ZJH 解析出的方案节点
    bool bUsedBackup = false;  // 20261119 ZJH 是否用了备份
    QString strWhy;            // 20261119 ZJH 原因
    // 20261119 ZJH 两份都读不了：拒绝打开
    if (!readJsonWithBackup(dir.filePath(s_strProjectFile), nodeProject, bUsedBackup, strWhy)) {
        result.strErr = QStringLiteral("打不开方案：%1").arg(strWhy);
        return result;
    }
    // 20261119 ZJH 用了备份：报警
    if (bUsedBackup) {
        result.listWarnings << QStringLiteral("方案文件损坏，已用备份（%1）").arg(strWhy);
    }
    // 20261119 ZJH 语义校验不过：拒绝打开
    if (!projectFromJson(nodeProject, result.doc.project, strWhy)) {
        result.strErr = QStringLiteral("打不开方案：%1").arg(strWhy);
        return result;
    }

    // 20261119 ZJH ---------------- recipes/NNN-名字/
    static const QRegularExpression s_reRecipeDir(QStringLiteral("^(\\d{3,})-"));  // 20261119 ZJH 目录名开头的品种号
    const QDir dirRecipes(dir.filePath(s_strRecipesDir));
    int nMaxNo = 0;  // 20261119 ZJH 现有最大品种号，补齐 nextRecipeNo 用
    // 20261119 ZJH 按名字顺序遍历品种目录
    for (const QString& strSub : dirRecipes.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        const QRegularExpressionMatch match = s_reRecipeDir.match(strSub);
        // 20261119 ZJH 不是品种目录（名字不以三位数字开头），跳过
        if (!match.hasMatch()) {
            continue;
        }
        const int nDirNo = match.captured(1).toInt();  // 20261119 ZJH 目录名里的品种号
        const QString strRecipeDir = dirRecipes.filePath(strSub);
        JsonNode nodeRecipe;
        // 20261119 ZJH 品种文件两份都坏：数据不可信，拒绝打开整个方案
        if (!readJsonWithBackup(QDir(strRecipeDir).filePath(s_strRecipeFile), nodeRecipe, bUsedBackup, strWhy)) {
            result.strErr = QStringLiteral("打不开品种 %1：%2").arg(strSub, strWhy);
            return result;
        }
        // 20261119 ZJH 用了备份：报警
        if (bUsedBackup) {
            result.listWarnings << QStringLiteral("品种 %1 的文件损坏，已用备份（%2）").arg(strSub, strWhy);
        }
        Recipe recipe;
        // 20261119 ZJH 语义校验
        if (!recipeFromJson(nodeRecipe, recipe, strWhy, &result.doc.project)) {
            result.strErr = QStringLiteral("打不开品种 %1：%2").arg(strSub, strWhy);
            return result;
        }
        // 20261119 ZJH 文件里的品种号和目录名对不上
        if (recipe.nNo != nDirNo) {
            result.strErr = QStringLiteral("品种目录 %1 里的品种号是 %2，对不上").arg(strSub).arg(recipe.nNo);
            return result;
        }
        // 20261119 ZJH 品种号重复（两个目录同号）
        if (result.doc.mapRecipes.contains(recipe.nNo)) {
            result.strErr = QStringLiteral("品种号 %1 重复").arg(recipe.nNo);
            return result;
        }
        // 20261119 ZJH 读模板文件（跳过 .bak、.tmp）
        const QDir dirModels(QDir(strRecipeDir).filePath(s_strModelsDir));
        for (const QString& strFile : dirModels.entryList(QDir::Files, QDir::Name)) {
            // 20261119 ZJH 备份和临时文件不是模板
            if (strFile.endsWith(QStringLiteral(".bak")) || strFile.endsWith(QStringLiteral(".tmp"))) {
                continue;
            }
            QFile file(dirModels.filePath(strFile));
            // 20261119 ZJH 模板读不了：拒绝打开（不能拿不完整的模板生产）
            if (!file.open(QIODevice::ReadOnly)) {
                result.strErr = QStringLiteral("读不了模板 %1/%2：%3").arg(strSub, strFile, file.errorString());
                return result;
            }
            recipe.mapModels.insert(strFile, file.readAll());
        }
        nMaxNo = std::max(nMaxNo, recipe.nNo);
        result.doc.mapRecipes.insert(recipe.nNo, recipe);
    }
    // 20261126 ZJH 读各相机标定 Mark 的模板（没有这个目录 = 都没训练过；跳过 .bak、.tmp）
    const QDir dirCalib(dir.filePath(s_strCalibDir));
    for (const QString& strFile : dirCalib.entryList(QDir::Files, QDir::Name)) {
        if (strFile.endsWith(QStringLiteral(".bak")) || strFile.endsWith(QStringLiteral(".tmp"))) {
            continue;
        }
        QFile file(dirCalib.filePath(strFile));
        // 20261126 ZJH 读不了：拒绝打开（同品种的模板，不能拿不完整的模板标定）
        if (!file.open(QIODevice::ReadOnly)) {
            result.strErr = QStringLiteral("读不了标定模板 calib/%1：%2").arg(strFile, file.errorString());
            return result;
        }
        result.doc.mapCalibModels.insert(strFile, file.readAll());
    }
    // 20261119 ZJH nextRecipeNo 缺失或落后于现有品种：补到最大号 + 1，保证不复用
    if (result.doc.project.nNextRecipeNo <= nMaxNo) {
        result.doc.project.nNextRecipeNo = nMaxNo + 1;
    }
    // 20261129 ZJH 只读：读的过程中有人开始提交了，读到的可能新旧混着，拒绝
    if (m_eMode == StoreMode::ReadOnly && hasJournal(m_strDir)) {
        result.strErr = strJournalBusy;
        result.doc = Document{};
        return result;
    }

    // 20261119 ZJH 读到的内容就是已落盘内容
    const QMap<QString, QByteArray> mapFiles = filesOf(result.doc);
    for (auto it = mapFiles.cbegin(); it != mapFiles.cend(); ++it) {
        rememberSaved(it.key(), it.value());
    }
    // 20261119 ZJH 用了备份的文件和规范写法可能不同（或 nextRecipeNo 被补齐），记成空让下次保存重写
    if (!result.listWarnings.isEmpty()) {
        forgetAllSaved();
    }
    result.bOk = true;
    // 20261119 ZJH 报警同时进日志
    for (const QString& strWarn : result.listWarnings) {
        qCWarning(lcCore).noquote() << strWarn;
    }
    return result;
}

// 20261119 ZJH 落盘：只写变化的文件，一次保存要么全部生效要么全不生效
//   1. 每个要写的文件先写成 <名>.tmp 并刷盘（断电在这一步：旧内容原封不动，残留 .tmp 下次作废）
//   2. 原子地放上保存日志 save.journal，列出要提交和要删的文件（放上去这一刻，这次保存就算成了）
//   3. 逐个提交、删除，最后删日志（断电在这一步：下次打开或保存时按日志补完）
bool ProjectStore::save(const Document& doc, QString& strErr) {
    m_eLastFail = SaveFail::None;
    // 20261129 ZJH 只读打开的不写
    if (!ensureWritable(strErr)) {
        return false;
    }
    const QDir dir(m_strDir);
    const QMap<QString, QByteArray> mapNow = filesOf(doc);  // 20261119 ZJH 现在应有的文件
    // 20261129 ZJH 没有变化：不拿锁、不碰盘（没有上次保存留下的日志时）
    if (m_mapSaved == mapNow && !QFileInfo::exists(dir.filePath(s_strJournal))) {
        return true;
    }
    // 20261129 ZJH 写锁：整次保存（补完、核对、写临时文件、提交）都拿着，别的程序这时等着
    const std::unique_ptr<QLockFile> pLock = acquireWriteLock(m_strDir, m_nLockWaitMs, m_eLastFail, strErr);
    if (!pLock) {
        return false;
    }
    // 20261129 ZJH 上位机接口：观微正在调机就不存。看的时候占着调机中标记，存完才放，观微这时进不了调机
    std::unique_ptr<QLockFile> pTuningProbe;
    if (m_bRefuseWhileTuning && !m_pTuning) {
        pTuningProbe = std::make_unique<QLockFile>(dir.filePath(s_strTuningFile));
        pTuningProbe->setStaleLockTime(0);  // 20261129 ZJH 观微被强杀留下的按进程号认出来清掉
        if (!lockWithin(*pTuningProbe, dir.filePath(s_strTuningFile), 0)) {
            if (pTuningProbe->error() == QLockFile::LockFailedError) {
                const QString strWho = lockHolder(*pTuningProbe);
                m_eLastFail = SaveFail::Tuning;
                strErr = QStringLiteral("观微正在调机%1，不能改参数；在观微里切回生产再改")
                             .arg(strWho.isEmpty() ? QString() : QStringLiteral("（%1）").arg(strWho));
            } else {
                m_eLastFail = SaveFail::Io;
                strErr = QStringLiteral("方案目录 %1 里看不了调机中标记 %2（没有写权限或磁盘满），不能写盘")
                             .arg(QDir::toNativeSeparators(m_strDir), s_strTuningFile);
            }
            return false;
        }
    }
    QString strNote;
    // 20261119 ZJH 上一次保存失败留下了日志：先补完，并且这次全部重写，不信任落盘记录
    if (QFileInfo::exists(dir.filePath(s_strJournal))) {
        if (!recoverJournal(m_strDir, strNote, strErr)) {
            m_eLastFail = SaveFail::Io;
            return false;
        }
        forgetAllSaved();
    }
    QStringList listWrites;   // 20261119 ZJH 要写的（新的或变了的）
    QStringList listDeletes;  // 20261119 ZJH 要删的（不再需要的）
    // 20261119 ZJH 内容变了或新出现的要写
    for (auto it = mapNow.cbegin(); it != mapNow.cend(); ++it) {
        const auto itSaved = m_mapSaved.constFind(it.key());
        if (itSaved == m_mapSaved.cend() || itSaved.value() != it.value()) {
            listWrites << it.key();
        }
    }
    // 20261119 ZJH 落盘过但现在不要了的要删
    for (auto it = m_mapSaved.cbegin(); it != m_mapSaved.cend(); ++it) {
        if (!mapNow.contains(it.key())) {
            listDeletes << it.key();
        }
    }
    // 20261119 ZJH 没有变化
    if (listWrites.isEmpty() && listDeletes.isEmpty()) {
        return true;
    }
    JsonNode record = readRecord(m_strDir);  // 20261129 ZJH 保存记录（说清谁改的；这次要更新）
    // 20261129 ZJH 要覆盖、要删的文件得还是上次读到 / 写下的内容：被别人改过就不保存，免得把别人的改动盖掉（后保存的失败）
    // 新写的文件（品种改名后的新目录等）盘上已经有、内容又不一样：也是别人刚写的，同样不盖
    for (const QStringList* pList : {&listWrites, &listDeletes}) {
        for (const QString& strRel : *pList) {
            const auto itSaved = m_mapSaved.constFind(strRel);
            QFile file(dir.filePath(strRel));
            const bool bExists = file.exists();
            bool bChanged = false;
            if (itSaved != m_mapSaved.cend()) {
                bChanged = !file.open(QIODevice::ReadOnly) || file.readAll() != itSaved.value();
            } else if (m_mapSaved.isEmpty()) {
                continue;  // 20261129 ZJH 没有落盘记录（新建方案，或记录作废后整套重写）：没法比
            } else {
                bChanged = bExists && (!file.open(QIODevice::ReadOnly) || file.readAll() != mapNow.value(strRel));
            }
            if (bChanged) {
                m_eLastFail = SaveFail::Conflict;
                strErr = QStringLiteral("%1在打开之后被%2改过（或删了），这次的改动没保存；重新打开方案再改")
                             .arg(describeFile(strRel), whoOf(recordEntry(record, strRel)));
                return false;
            }
        }
    }
    // 20261129 ZJH 更新保存记录：这次写、删的文件记成“我”写的
    {
        JsonNode nodeFiles = JsonNode::object();
        if (const JsonNode* pFiles = record.find(QStringLiteral("files")); pFiles && pFiles->isObject()) {
            nodeFiles = *pFiles;
        }
        const auto entryOf = [this](const QByteArray& baSha) { return writerEntry(m_strWriter, baSha); };
        for (const QString& strRel : listWrites) {
            nodeFiles.set(strRel, entryOf(sha256Hex(mapNow.value(strRel))));
        }
        for (const QString& strRel : listDeletes) {
            nodeFiles.set(strRel, entryOf(QByteArray()));  // 20261129 ZJH 删掉的记空摘要
        }
        const JsonNode* pSeq = record.find(QStringLiteral("seq"));
        record = JsonNode::object({{QStringLiteral("format"), JsonNode::number(1)},
                                   {QStringLiteral("seq"), JsonNode::number(pSeq ? pSeq->toNumber() + 1 : 1)},
                                   {QStringLiteral("files"), std::move(nodeFiles)}});
    }
    QMap<QString, QByteArray> mapCommit;  // 20261129 ZJH 这次要提交的：要写的文件加保存记录
    for (const QString& strRel : listWrites) {
        mapCommit.insert(strRel, mapNow.value(strRel));
    }
    mapCommit.insert(s_strRecordFile, writeJson(record));
    // 20261129 ZJH 写失败时只删自己这次写的临时文件
    const auto removeOwnTemps = [&] {
        for (auto it = mapCommit.cbegin(); it != mapCommit.cend(); ++it) {
            QFile::remove(dir.filePath(it.key()) + QStringLiteral(".tmp"));
        }
        QFile::remove(dir.filePath(s_strJournal) + QStringLiteral(".tmp"));
    };
    // 20261119 ZJH 第 1 步：写全部临时文件
    for (auto it = mapCommit.cbegin(); it != mapCommit.cend(); ++it) {
        const QString strPath = dir.filePath(it.key());
        QDir().mkpath(QFileInfo(strPath).absolutePath());  // 20261119 ZJH 品种目录、models 目录按需创建
        // 20261119 ZJH 写失败：已写的临时文件作废，旧内容不受影响
        if (!writeTempFile(strPath + QStringLiteral(".tmp"), it.value(), strErr)) {
            m_eLastFail = SaveFail::Io;
            removeOwnTemps();
            return false;
        }
    }
    // 20261119 ZJH 用例：在临时文件阶段断电
    if (atomicWriteFailPoint() == AtomicWriteFailPoint::AfterTempWritten) {
        m_eLastFail = SaveFail::Io;
        strErr = QStringLiteral("模拟断电（临时文件阶段）");
        return false;
    }
    // 20261119 ZJH 第 2 步：放上保存日志（先写日志的临时文件，再原子改名）
    std::vector<JsonNode> vecWrites;
    std::vector<JsonNode> vecDeletes;
    JsonNode nodeSha = JsonNode::object();  // 20261129 ZJH 各文件这次内容的摘要，补完时核对
    QMap<QString, QByteArray> mapSha;
    QStringList listCommit;
    for (auto it = mapCommit.cbegin(); it != mapCommit.cend(); ++it) {
        listCommit << it.key();
        vecWrites.push_back(JsonNode::string(it.key()));
        const QByteArray baSha = sha256Hex(it.value());
        nodeSha.set(it.key(), JsonNode::string(QString::fromLatin1(baSha)));
        mapSha.insert(it.key(), baSha);
    }
    for (const QString& strRel : listDeletes) {
        vecDeletes.push_back(JsonNode::string(strRel));
    }
    const QByteArray baJournal = writeJson(JsonNode::object({{"write", JsonNode::array(std::move(vecWrites))},
                                                             {"delete", JsonNode::array(std::move(vecDeletes))},
                                                             {"sha256", std::move(nodeSha)}}));
    const QString strJournal = dir.filePath(s_strJournal);
    if (!writeTempFile(strJournal + QStringLiteral(".tmp"), baJournal, strErr) ||
        !replaceFile(strJournal + QStringLiteral(".tmp"), strJournal, strErr)) {
        m_eLastFail = SaveFail::Io;
        removeOwnTemps();
        return false;
    }
    // 20261119 ZJH 第 3 步：提交。中途失败时日志还在，下次保存或打开会补完；落盘记录作废，下次全部重写
    if (!applyJournal(m_strDir, listCommit, listDeletes, mapSha, strErr)) {
        m_eLastFail = SaveFail::Io;
        forgetAllSaved();
        return false;
    }
    // 20261119 ZJH 记为已落盘
    for (const QString& strRel : listWrites) {
        rememberSaved(strRel, mapNow.value(strRel));
    }
    for (const QString& strRel : listDeletes) {
        forgetSaved(strRel);
    }
    return true;
}

// 20261119 ZJH 删掉全部已落盘文件
void ProjectStore::removeAll() {
    // 20261129 ZJH 只读打开的不动盘
    if (m_eMode == StoreMode::ReadOnly) {
        return;
    }
    const QDir dir(m_strDir);
    endTuning();  // 20261129 ZJH 放掉调机中标记（锁文件删掉），目录才能删空
    // 20261129 ZJH 拿着写锁删（拿不到也删：这是撤销“新建方案”，目录是这次新建的）
    SaveFail eIgnored = SaveFail::None;
    QString strIgnored;
    std::unique_ptr<QLockFile> pLock =
        QFileInfo(m_strDir).isDir() ? acquireWriteLock(m_strDir, m_nLockWaitMs, eIgnored, strIgnored) : nullptr;
    // 20261119 ZJH 逐个删已落盘的文件（连同 .bak、.tmp）
    for (auto it = m_mapSaved.cbegin(); it != m_mapSaved.cend(); ++it) {
        removeWithSiblings(dir.filePath(it.key()));
    }
    forgetAllSaved();
    removeWithSiblings(dir.filePath(s_strStateFile));   // 20261119 ZJH 界面状态也删
    removeWithSiblings(dir.filePath(s_strRecordFile));  // 20261129 ZJH 保存记录也删
    QFile::remove(dir.filePath(s_strJournal));          // 20261119 ZJH 保存日志也删
    pLock.reset();                                      // 20261129 ZJH 放掉写锁（锁文件删掉），目录才能删空
    removeIfEmpty(m_strDir);                            // 20261119 ZJH 品种目录、方案目录空了就删
}

// 20261119 ZJH 读 state.json；读不到或坏了用缺省值（只是界面状态，不影响数据）
ProjectState ProjectStore::readState() const {
    ProjectState state;  // 20261119 ZJH 缺省值
    // 20261129 ZJH 记下原样内容：之后和盘上比，看别人有没有换品种
    {
        QFile fileRaw(QDir(m_strDir).filePath(s_strStateFile));
        adoptState(fileRaw.open(QIODevice::ReadOnly) ? fileRaw.readAll() : QByteArray());
    }
    JsonNode node;
    bool bUsedBackup = false;
    QString strWhy;
    // 20261119 ZJH 读不到就用缺省
    if (!readJsonWithBackup(QDir(m_strDir).filePath(s_strStateFile), node, bUsedBackup, strWhy)) {
        return state;
    }
    // 20261119 ZJH 只取认识的字段
    state.nCurrentRecipeNo = recipeNoOf(node);
    return state;
}

// 20261119 ZJH 写 state.json
bool ProjectStore::writeState(const ProjectState& state, QString& strErr) const {
    m_eLastFail = SaveFail::None;
    // 20261129 ZJH 只读：不写
    if (!ensureWritable(strErr)) {
        return false;
    }
    // 20261129 ZJH 写锁（别的程序正在保存时等它写完）
    const std::unique_ptr<QLockFile> pLock = acquireWriteLock(m_strDir, m_nLockWaitMs, m_eLastFail, strErr);
    if (!pLock) {
        return false;
    }
    const JsonNode node =
        JsonNode::object({{QStringLiteral("format"), JsonNode::number(s_nFormatVersion)},
                          {QStringLiteral("currentRecipe"), JsonNode::number(state.nCurrentRecipeNo)}});
    // 20261123 ZJH 新建方案后合并窗口内就换品种时方案目录还没写出来：先建目录（撤销新建时 removeAll 会连它删掉）
    // 20261129 ZJH 目录在 ensureWritable 里已建
    const QByteArray baState = writeJson(node);
    if (!writeFileAtomic(QDir(m_strDir).filePath(s_strStateFile), baState, strErr)) {
        m_eLastFail = SaveFail::Io;
        return false;
    }
    adoptState(baState);  // 20261129 ZJH 自己写的，之后不当成别人换的
    // 20261129 ZJH 保存记录里记一笔谁换的（只为说清是谁；对方按内容比，记录写不下不影响跟随）
    JsonNode record = readRecord(m_strDir);
    JsonNode nodeFiles = JsonNode::object();
    if (const JsonNode* pFiles = record.find(QStringLiteral("files")); pFiles && pFiles->isObject()) {
        nodeFiles = *pFiles;
    }
    nodeFiles.set(s_strStateFile, writerEntry(m_strWriter, sha256Hex(baState)));
    const JsonNode* pSeq = record.find(QStringLiteral("seq"));
    record = JsonNode::object({{QStringLiteral("format"), JsonNode::number(1)},
                               {QStringLiteral("seq"), JsonNode::number(pSeq ? pSeq->toNumber() + 1 : 1)},
                               {QStringLiteral("files"), std::move(nodeFiles)}});
    QString strRecordErr;
    if (!writeFileAtomic(QDir(m_strDir).filePath(s_strRecordFile), writeJson(record), strRecordErr)) {
        qCWarning(lcCore).noquote() << "换品种的保存记录写不下：" << strRecordErr;
    }
    return true;
}

// 20261129 ZJH 占住调机中标记
bool ProjectStore::beginTuning(QString& strErr) {
    if (m_pTuning) {
        return true;
    }
    if (!ensureWritable(strErr)) {
        return false;
    }
    auto pFile = std::make_unique<QLockFile>(QDir(m_strDir).filePath(s_strTuningFile));
    pFile->setStaleLockTime(0);  // 20261129 ZJH 不按时间过期：占着的观微被强杀了才当残留的清掉
    // 20261129 ZJH 上位机接口保存时也短暂占着它（看完存完就放），等一会儿
    if (!lockWithin(*pFile, QDir(m_strDir).filePath(s_strTuningFile), m_nLockWaitMs)) {
        const QString strNative = QDir::toNativeSeparators(m_strDir);
        if (pFile->error() == QLockFile::LockFailedError) {
            const QString strWho = lockHolder(*pFile);
            strErr = QStringLiteral("方案 %1 正被 %2 调机（或上位机接口正在改参数），不能同时调机；稍后再试")
                         .arg(strNative, strWho.isEmpty() ? QStringLiteral("另一个程序") : strWho);
        } else {
            strErr = QStringLiteral("方案目录 %1 里放不了调机中标记 %2（没有写权限或磁盘满）")
                         .arg(strNative, s_strTuningFile);
        }
        return false;
    }
    m_pTuning = std::move(pFile);
    return true;
}

// 20261129 ZJH 放掉调机中标记（锁文件随之删掉）
void ProjectStore::endTuning() {
    if (m_pTuning) {
        m_pTuning->unlock();
        m_pTuning.reset();
    }
}

// 20261129 ZJH 保存记录原样
QByteArray ProjectStore::saveRecordStamp() const {
    // 20261129 ZJH 保存记录加 state.json：换品种也算“有人存过”
    QFile file(QDir(m_strDir).filePath(s_strRecordFile));
    QFile fileState(QDir(m_strDir).filePath(s_strStateFile));
    return (file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray()) + QByteArrayLiteral("\n--state--\n") +
           (fileState.open(QIODevice::ReadOnly) ? fileState.readAll() : QByteArray());
}

// 20261129 ZJH 对照保存记录找别人的改动：记录里每个文件的摘要和自己落盘记录的摘要不一样，就是别人写的
// （自己写的、已经换上的，摘要都对得上）
ExternalChanges ProjectStore::externalChanges() const {
    ExternalChanges changes;
    if (hasJournal(m_strDir)) {
        changes.bBusy = true;
        return changes;
    }
    const JsonNode record = readRecord(m_strDir);
    const JsonNode* pFiles = record.find(QStringLiteral("files"));
    if (!pFiles || !pFiles->isObject()) {
        return changes;
    }
    QMap<int, QString> mapRecipeWhat;  // 20261129 ZJH 品种号 -> 一句话（同一个品种几个文件只说一次）
    QSet<int> setRecipeWritten;        // 20261129 ZJH 写过（不只是删）文件的品种：说“改了”
    for (const JsonMember& member : pFiles->members()) {
        const QString& strRel = member.first;
        if (strRel == s_strStateFile) {
            continue;  // 20261129 ZJH 当前品种另外看（按内容，不按摘要）
        }
        const JsonNode* pSha = member.second.find(QStringLiteral("sha256"));
        const QByteArray baSha = pSha ? pSha->toString().toLatin1() : QByteArray();
        if (baSha == m_mapSavedSha.value(strRel)) {
            continue;
        }
        const bool bDeleted = baSha.isEmpty();
        QString strName;
        const int nNo = recipeOfPath(strRel, &strName);
        const QString strWho = whoOf(&member.second);
        if (nNo > 0) {
            // 20261129 ZJH 改名时旧目录记“删了”、新目录记“写了”：说新名字、说“改了”
            if (!mapRecipeWhat.contains(nNo) || (!bDeleted && !setRecipeWritten.contains(nNo))) {
                mapRecipeWhat.insert(
                    nNo, QStringLiteral("品种 %1「%2」被%3%4")
                             .arg(nNo)
                             .arg(strName, strWho, bDeleted ? QStringLiteral("删了") : QStringLiteral("改了")));
            }
            if (!bDeleted) {
                setRecipeWritten.insert(nNo);
            }
        } else {
            changes.bStructure = true;
            changes.listWhat << QStringLiteral("%1被%2%3")
                                    .arg(describeFile(strRel), strWho,
                                         bDeleted ? QStringLiteral("删了") : QStringLiteral("改了"));
        }
    }
    changes.listRecipeNos = mapRecipeWhat.keys();
    changes.listWhat = mapRecipeWhat.values() + changes.listWhat;
    // 20261129 ZJH 当前品种：state.json 和自己上次读到 / 写下的不一样，就是别人换的（R1e）
    if (m_bStateKnown) {
        QFile fileState(QDir(m_strDir).filePath(s_strStateFile));
        const QByteArray baState = fileState.open(QIODevice::ReadOnly) ? fileState.readAll() : QByteArray();
        if (baState != m_baStateKnown) {
            const int nNo = stateRecipeOf(baState);
            if (nNo > 0) {
                changes.nStateRecipe = nNo;
                changes.baState = baState;
                changes.listWhat << QStringLiteral("%1把当前品种换成了品种 %2")
                                        .arg(whoOf(recordEntry(record, s_strStateFile)))
                                        .arg(nNo);
            }
        }
    }
    return changes;
}

// 20261129 ZJH 记下 state.json 的这份内容
void ProjectStore::adoptState(const QByteArray& baState) const {
    m_baStateKnown = baState;
    m_bStateKnown = true;
}

// 20261129 ZJH 整份按盘上的记
void ProjectStore::adoptAll(const Document& docDisk) {
    forgetAllSaved();
    const QMap<QString, QByteArray> mapDisk = filesOf(docDisk);
    for (auto it = mapDisk.cbegin(); it != mapDisk.cend(); ++it) {
        rememberSaved(it.key(), it.value());
    }
}

// 20261129 ZJH 看别人的改动并读好
ExternalReload ProjectStore::prepareReload(const Document& docNow) const {
    ExternalReload reload;
    const ExternalChanges changes = externalChanges();
    if (changes.bBusy) {
        reload.eKind = ExternalReload::Kind::Busy;
        return reload;
    }
    if (changes.isEmpty()) {
        return reload;
    }
    reload.listRecipeNos = changes.listRecipeNos;
    reload.nStateRecipe = changes.nStateRecipe;
    reload.baState = changes.baState;
    reload.listWhat = changes.listWhat;
    const QString strWhat = changes.listWhat.join(QStringLiteral("；"));
    // 20261129 ZJH 方案文件、标定模板被改了：拍照位、工具都可能变了，开着的方案只换品种不够
    if (changes.bStructure) {
        reload.eKind = ExternalReload::Kind::Failed;
        reload.bStructure = true;
        reload.strErr = QStringLiteral("%1；方案结构变了，开着的方案换不了，要重新打开方案").arg(strWhat);
        return reload;
    }
    auto pDocNew = std::make_shared<Document>(docNow);
    if (!changes.listRecipeNos.isEmpty()) {
        auto pDocDisk = std::make_shared<Document>();
        QString strErr;
        if (!readFromDisk(*pDocDisk, strErr)) {
            // 20261129 ZJH 读的时候别人又开始提交了：过一会儿再读
            if (hasJournal(m_strDir)) {
                reload.eKind = ExternalReload::Kind::Busy;
                return reload;
            }
            reload.eKind = ExternalReload::Kind::Failed;
            reload.strErr = QStringLiteral("%1，重新加载失败：%2").arg(strWhat, strErr);
            return reload;
        }
        for (int nNo : changes.listRecipeNos) {
            if (pDocDisk->mapRecipes.contains(nNo)) {
                pDocNew->mapRecipes.insert(nNo, pDocDisk->mapRecipes.value(nNo));
            } else {
                pDocNew->mapRecipes.remove(nNo);
            }
        }
        reload.pDocDisk = std::move(pDocDisk);
    }
    // 20261129 ZJH 换到的品种手里没有：不能悄悄用别的品种
    if (changes.nStateRecipe > 0 && !pDocNew->mapRecipes.contains(changes.nStateRecipe)) {
        reload.eKind = ExternalReload::Kind::Failed;
        reload.strErr = QStringLiteral("%1，可这里没有品种 %2").arg(strWhat).arg(changes.nStateRecipe);
        return reload;
    }
    reload.eKind = ExternalReload::Kind::Ready;
    reload.pDocNew = std::move(pDocNew);
    return reload;
}

// 20261129 ZJH 只读方式读盘上的整份方案
bool ProjectStore::readFromDisk(Document& docOut, QString& strErr) const {
    ProjectStore reader(m_strDir, StoreMode::ReadOnly);
    OpenResult opened = reader.open();
    if (!opened.bOk) {
        strErr = opened.strErr;
        return false;
    }
    // 20261129 ZJH 用了备份：读到的是旧内容，不能当成别人刚改的
    if (!opened.listWarnings.isEmpty()) {
        strErr = QStringLiteral("盘上的方案读回来不完整（%1）").arg(opened.listWarnings.join(QStringLiteral("；")));
        return false;
    }
    docOut = std::move(opened.doc);
    return true;
}

// 20261129 ZJH 这些品种按盘上的记为已落盘（目录名可能改了：按品种号前缀整个换掉）
void ProjectStore::adoptRecipes(const Document& docDisk, const QList<int>& listRecipeNos) {
    const QMap<QString, QByteArray> mapDisk = filesOf(docDisk);
    for (int nNo : listRecipeNos) {
        const QStringList listOld = m_mapSaved.keys();
        for (const QString& strRel : listOld) {
            if (recipeOfPath(strRel) == nNo) {
                forgetSaved(strRel);
            }
        }
        for (auto it = mapDisk.cbegin(); it != mapDisk.cend(); ++it) {
            if (recipeOfPath(it.key()) == nNo) {
                rememberSaved(it.key(), it.value());
            }
        }
    }
}

}  // namespace gw
