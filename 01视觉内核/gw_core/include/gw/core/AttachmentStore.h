// 20261119 ZJH 附属文件仓库和发布清单（任务 3.3，第 2.1 版）
// 附属文件（模板、模型、标定结果）按内容的 SHA-256 存放：<仓库>/<前两位>/<完整哈希>，同一内容只存一份，存入后只读。
// file 引脚除文件名外带 sha256；重新建模板得到新哈希、新文件，已发布版本引用的旧文件不受影响。
// 发布：把流程文件和它引用的全部附属文件（含配方覆盖的）的哈希写进只读清单；
// 加载已发布版本时逐个校验哈希，对不上就拒绝运行。
#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <utility>

#include "gw/core/FlowModel.h"
#include "gw/core/GwCoreExport.h"
#include "gw/core/PinResolver.h"
#include "gw/core/Status.h"

namespace gw {

class GW_CORE_EXPORT AttachmentStore {
public:
    explicit AttachmentStore(QString strRootDir);  // 20261119 ZJH 仓库根目录，不存在时第一次写入自动创建

    // 20261119 ZJH 存入一段内容，返回其哈希；已存在则不重复写。失败 reason=store.writeFailed
    Status put(const QByteArray& baContent, QString& strSha256Out);
    // 20261119 ZJH 存入一个文件的内容。读不到 reason=store.readFailed
    Status putFile(const QString& strSrcPath, QString& strSha256Out);

    bool contains(const QString& strSha256) const;   // 20261119 ZJH 仓库里是否有这份内容
    QString pathOf(const QString& strSha256) const;  // 20261119 ZJH 内容文件的绝对路径（不检查存在）
    // 20261119 ZJH 重新计算哈希核对内容；缺失 reason=store.missing，不符 reason=store.hashMismatch
    Status verify(const QString& strSha256) const;
    // 20261119 ZJH 读出内容（先核对哈希）
    Status read(const QString& strSha256, QByteArray& baOut) const;

    const QString& rootDir() const { return m_strRootDir; }

    static QString sha256Hex(const QByteArray& baContent);  // 20261119 ZJH 64 位小写十六进制
    static bool isValidSha256(const QString& strSha256);    // 20261119 ZJH 格式检查

private:
    QString m_strRootDir;  // 20261119 ZJH 仓库根目录
};

// 20261119 ZJH 发布清单（本版草案，未冻结）：
// { "manifest": 1, "app": { "name": ..., "revision": ... }, "flow": { "sha256": ... },
//   "attachments": [ { "name": "product.shm", "sha256": ... }, ... ] }
struct GW_CORE_EXPORT PublishedManifest {
    QString strFlowSha256;                               // 20261119 ZJH 流程文件内容的哈希
    QList<std::pair<QString, QString>> listAttachments;  // 20261119 ZJH 附属文件：文件名 -> 哈希（按哈希去重、排序）
    JsonNode nodeApp;                                    // 20261119 ZJH 方案信息原样
};

// 20261119 ZJH 发布：流程文件（规范写法）存进仓库，收集所有 file 引脚和配方覆盖的哈希，写只读清单到 strManifestPath
// 返回: 成功；file 引脚缺哈希或哈希格式不对 publish.fileHashMissing，仓库里没有对应内容 publish.missingAttachment
//       （都带单元 id 和引脚），写文件失败 publish.writeFailed
GW_CORE_EXPORT Status publishApp(const AppDoc& doc, const QList<Recipe>& listRecipes, AttachmentStore& store,
                                 const QString& strManifestPath, PublishedManifest& manifestOut);

// 20261119 ZJH 加载已发布版本：读清单，从仓库取流程文件并逐个校验哈希
// 返回: 成功；清单损坏 publish.badManifest，任一哈希对不上或内容缺失 publish.hashMismatch（参数 sha256、name）
GW_CORE_EXPORT Status loadPublished(const QString& strManifestPath, const AttachmentStore& store, AppDoc& docOut,
                                    PublishedManifest& manifestOut);

}  // namespace gw
