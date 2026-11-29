// 20261119 ZJH 方案目录读写实现
#include "gw/core/ProjectStore.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QRegularExpression>
#include <QSet>
#include <climits>
#include <cmath>
#include <map>
#include <mutex>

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

const QString s_strLockFile = QStringLiteral("project.lock");  // 20261129 ZJH 进程间锁文件
constexpr int s_nLockWaitMs = 200;  // 20261129 ZJH 拿锁最多等多久（别的程序正好在放手时给一点余地）

// 20261129 ZJH 内容的 SHA-256（十六进制），保存日志里记下每个要提交文件的内容，补完时核对
QByteArray sha256Hex(const QByteArray& baData) {
    return QCryptographicHash::hash(baData, QCryptographicHash::Sha256).toHex();
}

// 20261129 ZJH 进程里的锁表：同一个方案目录只拿一次 QLockFile，多个 ProjectStore 记个数共用
struct LockEntry {
    std::unique_ptr<QLockFile> pFile;  // 20261129 ZJH 占着的锁文件
    int nRef = 0;                      // 20261129 ZJH 有几个 ProjectStore 在用
};
std::mutex s_mutexLocks;                  // 20261129 ZJH 护着锁表
std::map<QString, LockEntry> s_mapLocks;  // 20261129 ZJH 目录（规范化后）-> 锁

// 20261129 ZJH 锁表的键：目录的规范路径（还不存在时用绝对路径）；Windows 不分大小写
QString lockKey(const QString& strDir) {
    const QFileInfo info(strDir);
    QString strKey = info.canonicalFilePath();
    if (strKey.isEmpty()) {
        strKey = QDir::cleanPath(info.absoluteFilePath());
    }
#ifdef Q_OS_WIN
    strKey = strKey.toLower();
#endif
    return strKey;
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

// 20261129 ZJH 一个 ProjectStore 对锁表里一项的引用；析构时减个数，减到 0 放掉锁（锁文件随之删掉）
struct DirLock {
    QString strKey;  // 20261129 ZJH 锁表的键
    ~DirLock() {
        const std::lock_guard<std::mutex> lock(s_mutexLocks);
        const auto it = s_mapLocks.find(strKey);
        if (it != s_mapLocks.end() && --it->second.nRef <= 0) {
            it->second.pFile->unlock();
            s_mapLocks.erase(it);
        }
    }
};

namespace {

// 20261129 ZJH 占住方案目录（目录要已存在）。同进程已占着就共用；别的程序占着时失败并说清是谁
std::shared_ptr<DirLock> acquireDirLock(const QString& strDir, QString& strErr) {
    const std::lock_guard<std::mutex> lock(s_mutexLocks);
    const QString strKey = lockKey(strDir);
    // 20261129 ZJH 引用在占上之后才建（它析构时要拿 s_mutexLocks，不能在这里还拿着锁时析构）
    const auto makeRef = [&strKey] {
        auto pRef = std::make_shared<DirLock>();
        pRef->strKey = strKey;
        return pRef;
    };
    LockEntry& entry = s_mapLocks[strKey];
    // 20261129 ZJH 本进程已经占着
    if (entry.pFile) {
        ++entry.nRef;
        return makeRef();
    }
    auto pFile = std::make_unique<QLockFile>(QDir(strDir).filePath(s_strLockFile));
    pFile->setStaleLockTime(0);  // 20261129 ZJH 不按时间算过期：只有占锁的进程已经不在了才当残留锁清掉
    // 20261129 ZJH 拿不到：说清原因
    if (!pFile->tryLock(s_nLockWaitMs)) {
        const QString strNative = QDir::toNativeSeparators(strDir);
        qint64 nPid = 0;
        QString strHost;
        QString strApp;
        if (pFile->error() == QLockFile::LockFailedError && pFile->getLockInfo(&nPid, &strHost, &strApp)) {
            strErr = QStringLiteral("方案目录 %1 正被另一个程序（%2，进程号 %3%4）打开着，不能同时改；先关掉那边再打开")
                         .arg(strNative, strApp.isEmpty() ? QStringLiteral("不知名的程序") : strApp)
                         .arg(nPid)
                         .arg(strHost.isEmpty() ? QString() : QStringLiteral("，电脑 %1").arg(strHost));
        } else if (pFile->error() == QLockFile::LockFailedError) {
            strErr = QStringLiteral("方案目录 %1 正被另一个程序打开着，不能同时改；先关掉那边再打开").arg(strNative);
        } else {
            strErr = QStringLiteral("方案目录 %1 里放不了锁文件 %2（没有写权限或磁盘满），不能改方案")
                         .arg(strNative, s_strLockFile);
        }
        s_mapLocks.erase(strKey);
        return nullptr;
    }
    entry.pFile = std::move(pFile);
    entry.nRef = 1;
    return makeRef();
}

}  // namespace

ProjectStore::ProjectStore(const QString& strDir, StoreMode eMode) : m_strDir(strDir), m_eMode(eMode) {}

ProjectStore::~ProjectStore() = default;

// 20261129 ZJH 可写时确保占着锁（目录不在就先建）；只读或别人占着时失败
bool ProjectStore::ensureWritable(QString& strErr) const {
    // 20261129 ZJH 只读打开的不能写
    if (m_eMode == StoreMode::ReadOnly) {
        strErr = QStringLiteral("方案 %1 是只读打开的，不能保存").arg(QDir::toNativeSeparators(m_strDir));
        return false;
    }
    if (m_pLock) {
        return true;
    }
    QDir().mkpath(m_strDir);  // 20261129 ZJH 新建方案第一次保存时目录还没有
    m_pLock = acquireDirLock(m_strDir, strErr);
    return m_pLock != nullptr;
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
    m_mapSaved.clear();  // 20261119 ZJH 打开失败时不留旧的落盘记录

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
    } else {
        // 20261129 ZJH 可写：先占住目录（目录不在就不占，下面读文件会报打不开）
        if (QFileInfo(m_strDir).isDir() && !ensureWritable(result.strErr)) {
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
        if (!recipeFromJson(nodeRecipe, recipe, strWhy)) {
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

    m_mapSaved = filesOf(result.doc);  // 20261119 ZJH 读到的内容就是已落盘内容
    // 20261119 ZJH 用了备份的文件和规范写法可能不同（或 nextRecipeNo 被补齐），记成空让下次保存重写
    if (!result.listWarnings.isEmpty()) {
        m_mapSaved.clear();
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
    // 20261129 ZJH 只读打开的、或别的程序占着目录：不写
    if (!ensureWritable(strErr)) {
        return false;
    }
    const QDir dir(m_strDir);
    QString strNote;
    // 20261119 ZJH 上一次保存失败留下了日志：先补完，并且这次全部重写，不信任落盘记录
    if (QFileInfo::exists(dir.filePath(s_strJournal))) {
        if (!recoverJournal(m_strDir, strNote, strErr)) {
            return false;
        }
        m_mapSaved.clear();
    }
    const QMap<QString, QByteArray> mapNow = filesOf(doc);  // 20261119 ZJH 现在应有的文件
    QStringList listWrites;                                 // 20261119 ZJH 要写的（新的或变了的）
    QStringList listDeletes;                                // 20261119 ZJH 要删的（不再需要的）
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
    // 20261129 ZJH 要覆盖、要删的文件得还是上次读到 / 写下的内容：被别人改过就不保存，免得把别人的改动盖掉
    for (const QStringList* pList : {&listWrites, &listDeletes}) {
        for (const QString& strRel : *pList) {
            const auto itSaved = m_mapSaved.constFind(strRel);
            if (itSaved == m_mapSaved.cend()) {
                continue;  // 20261129 ZJH 没有落盘记录（新文件，或记录作废后整套重写）
            }
            QFile file(dir.filePath(strRel));
            if (!file.open(QIODevice::ReadOnly) || file.readAll() != itSaved.value()) {
                strErr =
                    QStringLiteral("方案文件 %1 在打开之后被别的程序改过（或删了），这次的改动没保存；重新打开方案再改")
                        .arg(strRel);
                return false;
            }
        }
    }
    // 20261129 ZJH 写失败时只删自己这次写的临时文件
    const auto removeOwnTemps = [&] {
        for (const QString& strRel : listWrites) {
            QFile::remove(dir.filePath(strRel) + QStringLiteral(".tmp"));
        }
        QFile::remove(dir.filePath(s_strJournal) + QStringLiteral(".tmp"));
    };
    // 20261119 ZJH 第 1 步：写全部临时文件
    for (const QString& strRel : listWrites) {
        const QString strPath = dir.filePath(strRel);
        QDir().mkpath(QFileInfo(strPath).absolutePath());  // 20261119 ZJH 品种目录、models 目录按需创建
        // 20261119 ZJH 写失败：已写的临时文件作废，旧内容不受影响
        if (!writeTempFile(strPath + QStringLiteral(".tmp"), mapNow.value(strRel), strErr)) {
            removeOwnTemps();
            return false;
        }
    }
    // 20261119 ZJH 用例：在临时文件阶段断电
    if (atomicWriteFailPoint() == AtomicWriteFailPoint::AfterTempWritten) {
        strErr = QStringLiteral("模拟断电（临时文件阶段）");
        return false;
    }
    // 20261119 ZJH 第 2 步：放上保存日志（先写日志的临时文件，再原子改名）
    std::vector<JsonNode> vecWrites;
    std::vector<JsonNode> vecDeletes;
    JsonNode nodeSha = JsonNode::object();  // 20261129 ZJH 各文件这次内容的摘要，补完时核对
    QMap<QString, QByteArray> mapSha;
    for (const QString& strRel : listWrites) {
        vecWrites.push_back(JsonNode::string(strRel));
        const QByteArray baSha = sha256Hex(mapNow.value(strRel));
        nodeSha.set(strRel, JsonNode::string(QString::fromLatin1(baSha)));
        mapSha.insert(strRel, baSha);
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
        removeOwnTemps();
        return false;
    }
    // 20261119 ZJH 第 3 步：提交。中途失败时日志还在，下次保存或打开会补完；落盘记录作废，下次全部重写
    if (!applyJournal(m_strDir, listWrites, listDeletes, mapSha, strErr)) {
        m_mapSaved.clear();
        return false;
    }
    // 20261119 ZJH 记为已落盘
    for (const QString& strRel : listWrites) {
        m_mapSaved.insert(strRel, mapNow.value(strRel));
    }
    for (const QString& strRel : listDeletes) {
        m_mapSaved.remove(strRel);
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
    // 20261119 ZJH 逐个删已落盘的文件（连同 .bak、.tmp）
    for (auto it = m_mapSaved.cbegin(); it != m_mapSaved.cend(); ++it) {
        removeWithSiblings(dir.filePath(it.key()));
    }
    m_mapSaved.clear();
    removeWithSiblings(dir.filePath(s_strStateFile));  // 20261119 ZJH 界面状态也删
    QFile::remove(dir.filePath(s_strJournal));         // 20261119 ZJH 保存日志也删
    m_pLock.reset();          // 20261129 ZJH 放掉锁（锁文件删掉），目录才能删空
    removeIfEmpty(m_strDir);  // 20261119 ZJH 品种目录、方案目录空了就删
}

// 20261119 ZJH 读 state.json；读不到或坏了用缺省值（只是界面状态，不影响数据）
ProjectState ProjectStore::readState() const {
    ProjectState state;  // 20261119 ZJH 缺省值
    JsonNode node;
    bool bUsedBackup = false;
    QString strWhy;
    // 20261119 ZJH 读不到就用缺省
    if (!readJsonWithBackup(QDir(m_strDir).filePath(s_strStateFile), node, bUsedBackup, strWhy)) {
        return state;
    }
    // 20261119 ZJH 只取认识的字段
    // 20261129 ZJH 品种号是 1 起的整数；小数、超出 int 的当没选（原来 1e20 直接转 int 是未定义行为）
    if (const JsonNode* pNo = node.find(QStringLiteral("currentRecipe")); pNo && pNo->isNumber()) {
        const double dNo = pNo->toNumber();
        if (dNo >= 1 && dNo <= INT_MAX && std::floor(dNo) == dNo) {
            state.nCurrentRecipeNo = static_cast<int>(dNo);
        }
    }
    return state;
}

// 20261119 ZJH 写 state.json
bool ProjectStore::writeState(const ProjectState& state, QString& strErr) const {
    // 20261129 ZJH 只读或别人占着：不写
    if (!ensureWritable(strErr)) {
        return false;
    }
    const JsonNode node =
        JsonNode::object({{QStringLiteral("format"), JsonNode::number(s_nFormatVersion)},
                          {QStringLiteral("currentRecipe"), JsonNode::number(state.nCurrentRecipeNo)}});
    // 20261123 ZJH 新建方案后合并窗口内就换品种时方案目录还没写出来：先建目录（撤销新建时 removeAll 会连它删掉）
    // 20261129 ZJH 目录在 ensureWritable 里已建
    return writeFileAtomic(QDir(m_strDir).filePath(s_strStateFile), writeJson(node), strErr);
}

}  // namespace gw
