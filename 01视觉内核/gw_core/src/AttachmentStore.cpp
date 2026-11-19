// 20261119 ZJH 附属文件仓库和发布清单实现
#include "gw/core/AttachmentStore.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>
#include <QSaveFile>

#include "gw/core/FlowIo.h"

namespace gw {

namespace {

// 20261119 ZJH 写一个只读文件（原子写，写完去掉写权限，防止被就地改掉）
Status writeReadOnlyFile(const QString& strPath, const QByteArray& baContent, const QString& strReason) {
    QDir().mkpath(QFileInfo(strPath).absolutePath());  // 20261119 ZJH 目录不存在则创建
    // 20261119 ZJH 已存在的只读文件先恢复写权限，否则 QSaveFile 无法替换
    if (QFile::exists(strPath)) {
        QFile::setPermissions(strPath, QFile::ReadOwner | QFile::WriteOwner);
    }
    QSaveFile file(strPath);
    if (!file.open(QIODevice::WriteOnly) || file.write(baContent) != baContent.size() || !file.commit()) {
        return Status::error(strReason,
                             {{QStringLiteral("path"), strPath}, {QStringLiteral("message"), file.errorString()}});
    }
    QFile::setPermissions(strPath, QFile::ReadOwner | QFile::ReadGroup | QFile::ReadOther);  // 20261119 ZJH 只读
    return Status::ok();
}

// 20261119 ZJH 收集一组单元里所有 file 引脚：（单元 id、引脚名、文件名、哈希）
struct FileRef {
    QString strUnitId;  // 20261119 ZJH 单元
    QString strPin;     // 20261119 ZJH 引脚
    QString strName;    // 20261119 ZJH 文件名
    QString strSha256;  // 20261119 ZJH 哈希
};
void collectFileRefs(const std::vector<UnitNode>& vecUnits, QList<FileRef>& listOut) {
    forEachUnit(vecUnits, [&](const UnitNode& node) {
        for (const PinEntry& entry : node.vecPins) {
            if (entry.binding.eKind == BindingKind::File) {
                listOut.append(FileRef{node.strId, entry.strKey, entry.binding.strFile, entry.binding.strSha256});
            }
        }
    });
}

}  // namespace

// ------------------------------------------------------------------ AttachmentStore

AttachmentStore::AttachmentStore(QString strRootDir) : m_strRootDir(std::move(strRootDir)) {}

QString AttachmentStore::sha256Hex(const QByteArray& baContent) {
    return QString::fromLatin1(QCryptographicHash::hash(baContent, QCryptographicHash::Sha256).toHex());
}

bool AttachmentStore::isValidSha256(const QString& strSha256) {
    static const QRegularExpression s_reSha(QStringLiteral("^[0-9a-f]{64}$"));  // 20261119 ZJH 小写十六进制 64 位
    return s_reSha.match(strSha256).hasMatch();
}

QString AttachmentStore::pathOf(const QString& strSha256) const {
    // 20261119 ZJH 按前两位分子目录，避免单个目录文件过多
    return QDir(m_strRootDir).filePath(strSha256.left(2) + QLatin1Char('/') + strSha256);
}

bool AttachmentStore::contains(const QString& strSha256) const {
    return isValidSha256(strSha256) && QFile::exists(pathOf(strSha256));
}

Status AttachmentStore::put(const QByteArray& baContent, QString& strSha256Out) {
    strSha256Out = sha256Hex(baContent);  // 20261119 ZJH 内容即地址
    // 20261119 ZJH 已有同一内容：不重复写（同一内容只存一份）
    if (QFile::exists(pathOf(strSha256Out))) {
        return Status::ok();
    }
    return writeReadOnlyFile(pathOf(strSha256Out), baContent, QStringLiteral("store.writeFailed"));
}

Status AttachmentStore::putFile(const QString& strSrcPath, QString& strSha256Out) {
    QFile file(strSrcPath);
    if (!file.open(QIODevice::ReadOnly)) {
        return Status::error(QStringLiteral("store.readFailed"),
                             {{QStringLiteral("path"), strSrcPath}, {QStringLiteral("message"), file.errorString()}});
    }
    return put(file.readAll(), strSha256Out);
}

Status AttachmentStore::read(const QString& strSha256, QByteArray& baOut) const {
    baOut.clear();
    QFile file(pathOf(strSha256));
    // 20261119 ZJH 格式不对或文件不存在
    if (!isValidSha256(strSha256) || !file.open(QIODevice::ReadOnly)) {
        return Status::error(QStringLiteral("store.missing"), {{QStringLiteral("sha256"), strSha256}});
    }
    const QByteArray baContent = file.readAll();
    // 20261119 ZJH 内容被改过
    if (sha256Hex(baContent) != strSha256) {
        return Status::error(QStringLiteral("store.hashMismatch"), {{QStringLiteral("sha256"), strSha256}});
    }
    baOut = baContent;
    return Status::ok();
}

Status AttachmentStore::verify(const QString& strSha256) const {
    QByteArray baIgnored;  // 20261119 ZJH 只核对，不要内容
    return read(strSha256, baIgnored);
}

// ------------------------------------------------------------------ 发布

Status publishApp(const AppDoc& doc, const QList<Recipe>& listRecipes, AttachmentStore& store,
                  const QString& strManifestPath, PublishedManifest& manifestOut) {
    manifestOut = PublishedManifest();
    // 20261119 ZJH 收集流程里全部 file 引脚
    QList<FileRef> listRefs;
    for (const Flow& flow : doc.vecFlows) {
        collectFileRefs(flow.vecBody, listRefs);
    }
    // 20261119 ZJH 配方覆盖 file 引脚时写的也是哈希：{ "file": 名, "sha256": 哈希 }
    for (const Recipe& recipe : listRecipes) {
        for (auto it = recipe.mapOverrides.cbegin(); it != recipe.mapOverrides.cend(); ++it) {
            const JsonNode* pSha = it.value().find(QStringLiteral("sha256"));
            if (it.value().isObject() && pSha) {
                const JsonNode* pName = it.value().find(QStringLiteral("file"));
                const qsizetype nDot = it.key().indexOf(QLatin1Char('.'));
                listRefs.append(FileRef{it.key().left(nDot), it.key().mid(nDot + 1),
                                        pName ? pName->toString() : QString(), pSha->toString()});
            }
        }
    }
    QMap<QString, QString> mapBySha;  // 20261119 ZJH 哈希 -> 文件名（去重，按哈希排序，清单内容稳定）
    for (const FileRef& ref : std::as_const(listRefs)) {
        // 20261119 ZJH 已发布版本必须带合法哈希
        if (!AttachmentStore::isValidSha256(ref.strSha256)) {
            return Status::error(QStringLiteral("publish.fileHashMissing"), {{QStringLiteral("file"), ref.strName}})
                .at(ref.strUnitId, ref.strPin);
        }
        // 20261119 ZJH 仓库里要有这份内容，且未被改动
        if (!store.verify(ref.strSha256).isOk()) {
            return Status::error(QStringLiteral("publish.missingAttachment"),
                                 {{QStringLiteral("file"), ref.strName}, {QStringLiteral("sha256"), ref.strSha256}})
                .at(ref.strUnitId, ref.strPin);
        }
        mapBySha.insert(ref.strSha256, ref.strName);
    }
    // 20261119 ZJH 流程文件本身也按内容存进仓库
    Status st = store.put(writeAppDoc(doc), manifestOut.strFlowSha256);
    if (!st.isOk()) {
        return st;
    }
    manifestOut.nodeApp = doc.nodeApp;
    for (auto it = mapBySha.cbegin(); it != mapBySha.cend(); ++it) {
        manifestOut.listAttachments.append({it.value(), it.key()});
    }
    // 20261119 ZJH 写只读清单
    std::vector<JsonNode> vecAttachments;
    for (const auto& pairItem : std::as_const(manifestOut.listAttachments)) {
        vecAttachments.push_back(JsonNode::object({{QStringLiteral("name"), JsonNode::string(pairItem.first)},
                                                   {QStringLiteral("sha256"), JsonNode::string(pairItem.second)}}));
    }
    const JsonNode nodeManifest =
        JsonNode::object({{QStringLiteral("manifest"), JsonNode::number(1)},
                          {QStringLiteral("app"), doc.nodeApp},
                          {QStringLiteral("flow"),
                           JsonNode::object({{QStringLiteral("sha256"), JsonNode::string(manifestOut.strFlowSha256)}})},
                          {QStringLiteral("attachments"), JsonNode::array(std::move(vecAttachments))}});
    return writeReadOnlyFile(strManifestPath, writeJson(nodeManifest), QStringLiteral("publish.writeFailed"));
}

Status loadPublished(const QString& strManifestPath, const AttachmentStore& store, AppDoc& docOut,
                     PublishedManifest& manifestOut) {
    docOut = AppDoc();
    manifestOut = PublishedManifest();
    // 20261119 ZJH 读清单
    QFile file(strManifestPath);
    JsonNode nodeManifest;
    JsonParseError parseErr;
    if (!file.open(QIODevice::ReadOnly) || !parseJson(file.readAll(), nodeManifest, parseErr) ||
        !nodeManifest.isObject()) {
        return Status::error(QStringLiteral("publish.badManifest"), {{QStringLiteral("path"), strManifestPath}});
    }
    const JsonNode* pFlow = nodeManifest.find(QStringLiteral("flow"));
    const JsonNode* pFlowSha = pFlow ? pFlow->find(QStringLiteral("sha256")) : nullptr;
    const JsonNode* pAttachments = nodeManifest.find(QStringLiteral("attachments"));
    if (!pFlowSha || !pFlowSha->isString() || !pAttachments || !pAttachments->isArray()) {
        return Status::error(QStringLiteral("publish.badManifest"), {{QStringLiteral("path"), strManifestPath}});
    }
    manifestOut.strFlowSha256 = pFlowSha->toString();
    if (const JsonNode* pApp = nodeManifest.find(QStringLiteral("app"))) {
        manifestOut.nodeApp = *pApp;
    }
    // 20261119 ZJH 逐个校验附属文件
    for (const JsonNode& nodeItem : pAttachments->items()) {
        const JsonNode* pName = nodeItem.find(QStringLiteral("name"));
        const JsonNode* pSha = nodeItem.find(QStringLiteral("sha256"));
        const QString strName = pName ? pName->toString() : QString();
        const QString strSha = pSha ? pSha->toString() : QString();
        if (!store.verify(strSha).isOk()) {
            return Status::error(QStringLiteral("publish.hashMismatch"),
                                 {{QStringLiteral("name"), strName}, {QStringLiteral("sha256"), strSha}});
        }
        manifestOut.listAttachments.append({strName, strSha});
    }
    // 20261119 ZJH 取流程文件（read 内部校验哈希）并解析
    QByteArray baFlow;
    if (!store.read(manifestOut.strFlowSha256, baFlow).isOk()) {
        return Status::error(QStringLiteral("publish.hashMismatch"),
                             {{QStringLiteral("name"), QStringLiteral("(flow)")},
                              {QStringLiteral("sha256"), manifestOut.strFlowSha256}});
    }
    return readAppDoc(baFlow, docOut);
}

}  // namespace gw
