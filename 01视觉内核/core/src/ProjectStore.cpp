// 20261119 ZJH 方案目录读写实现
#include "gw/core/ProjectStore.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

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

}  // namespace

ProjectStore::ProjectStore(const QString& strDir) : m_strDir(strDir) {}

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
    return mapFiles;
}

// 20261119 ZJH 打开方案目录
OpenResult ProjectStore::open() {
    OpenResult result;  // 20261119 ZJH 返回值
    const QDir dir(m_strDir);
    m_mapSaved.clear();  // 20261119 ZJH 打开失败时不留旧的落盘记录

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
    // 20261119 ZJH nextRecipeNo 缺失或落后于现有品种：补到最大号 + 1，保证不复用
    if (result.doc.project.nNextRecipeNo <= nMaxNo) {
        result.doc.project.nNextRecipeNo = nMaxNo + 1;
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

// 20261119 ZJH 落盘：只写变化的文件
bool ProjectStore::save(const Document& doc, QString& strErr) {
    const QMap<QString, QByteArray> mapNow = filesOf(doc);  // 20261119 ZJH 现在应有的文件
    const QDir dir(m_strDir);
    bool bAllOk = true;  // 20261119 ZJH 是否全部成功
    // 20261119 ZJH 先写新的、变了的（先写后删：中途断电时宁可多一份，不能少一份）
    for (auto it = mapNow.cbegin(); it != mapNow.cend(); ++it) {
        const auto itSaved = m_mapSaved.constFind(it.key());
        // 20261119 ZJH 内容没变，跳过
        if (itSaved != m_mapSaved.cend() && itSaved.value() == it.value()) {
            continue;
        }
        const QString strPath = dir.filePath(it.key());
        QDir().mkpath(QFileInfo(strPath).absolutePath());  // 20261119 ZJH 品种目录、models 目录按需创建
        QString strWhy;
        // 20261119 ZJH 写失败：记下第一条原因，继续写别的
        if (!writeFileAtomic(strPath, it.value(), strWhy)) {
            if (bAllOk) {
                strErr = strWhy;
            }
            bAllOk = false;
            continue;
        }
        m_mapSaved.insert(it.key(), it.value());  // 20261119 ZJH 记为已落盘
    }
    // 20261119 ZJH 再删不再需要的（删掉的工具的模板、改名或删除的品种的旧目录）
    QSet<QString> setDirsTouched;  // 20261119 ZJH 删过文件的目录，之后清理空目录
    const QStringList listSavedKeys = m_mapSaved.keys();
    for (const QString& strKey : listSavedKeys) {
        // 20261119 ZJH 还需要的不删
        if (mapNow.contains(strKey)) {
            continue;
        }
        const QString strPath = dir.filePath(strKey);
        removeWithSiblings(strPath);
        m_mapSaved.remove(strKey);
        setDirsTouched.insert(QFileInfo(strPath).absolutePath());
    }
    // 20261119 ZJH 被删空的品种目录一并删掉（recipes 目录本身保留）
    for (const QString& strTouched : setDirsTouched) {
        QString strRecipeDir = strTouched;  // 20261119 ZJH models 目录的上一级才是品种目录
        // 20261119 ZJH 从 models 目录退到品种目录
        if (QFileInfo(strRecipeDir).fileName() == s_strModelsDir) {
            strRecipeDir = QFileInfo(strRecipeDir).absolutePath();
        }
        removeIfEmpty(strRecipeDir);
    }
    return bAllOk;
}

// 20261119 ZJH 删掉全部已落盘文件
void ProjectStore::removeAll() {
    const QDir dir(m_strDir);
    // 20261119 ZJH 逐个删已落盘的文件（连同 .bak、.tmp）
    for (auto it = m_mapSaved.cbegin(); it != m_mapSaved.cend(); ++it) {
        removeWithSiblings(dir.filePath(it.key()));
    }
    m_mapSaved.clear();
    removeWithSiblings(dir.filePath(s_strStateFile));  // 20261119 ZJH 界面状态也删
    removeIfEmpty(m_strDir);                           // 20261119 ZJH 品种目录、方案目录空了就删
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
    if (const JsonNode* pNo = node.find(QStringLiteral("currentRecipe")); pNo && pNo->isNumber()) {
        state.nCurrentRecipeNo = static_cast<int>(pNo->toNumber());
    }
    return state;
}

// 20261119 ZJH 写 state.json
bool ProjectStore::writeState(const ProjectState& state, QString& strErr) const {
    const JsonNode node =
        JsonNode::object({{QStringLiteral("format"), JsonNode::number(s_nFormatVersion)},
                          {QStringLiteral("currentRecipe"), JsonNode::number(state.nCurrentRecipeNo)}});
    return writeFileAtomic(QDir(m_strDir).filePath(s_strStateFile), writeJson(node), strErr);
}

}  // namespace gw
