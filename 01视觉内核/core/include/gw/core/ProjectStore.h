// 20261119 ZJH 方案目录的读写（docs/01 第 2 节磁盘布局）
//   <方案目录>/project.json(.bak)
//             recipes/001-<品种名>/recipe.json(.bak)、models/tool<id>.<扩展名>
//             state.json   当前品种号等，不进撤销
// 打开：project.json 坏了读 .bak 并报警；两份都坏拒绝打开，不生成空方案顶替。品种文件同样处理。
// 保存：只写内容有变化的文件；一次保存涉及的全部文件要么都生效要么都不生效（临时文件 + 保存日志 save.journal，
// 打开时按日志补完被打断的保存）；品种改名、删除时清掉旧目录。
// 20261129 ZJH 两个程序同时用一个方案目录（docs/待确认.md R1）：可写打开时在目录里放 project.lock 占住，
// 另一个程序再可写打开、保存都明确失败并说清是谁占着；只读打开不占锁、不补完、不删临时文件，也不能保存。
// 同一个进程里的多个 ProjectStore 共用一把锁。保存前核对盘上要覆盖的文件还是不是上次读到 / 写下的内容，
// 被别人改过就不保存（不拿旧记录覆盖别人的改动）。
#pragma once

#include <QMap>
#include <QString>
#include <QStringList>
#include <memory>

#include "gw/core/Model.h"

namespace gw {

// 20261119 ZJH 打开方案的结果
struct OpenResult {
    bool bOk = false;          // 20261119 ZJH 是否打开成功
    Document doc;              // 20261119 ZJH 成功时的内容
    QStringList listWarnings;  // 20261119 ZJH 要报警的事，例如“方案文件损坏，已用备份”
    QString strErr;            // 20261119 ZJH 失败时的中文原因
};

// 20261119 ZJH 界面状态（state.json），不进撤销栈
struct ProjectState {
    int nCurrentRecipeNo = 0;  // 20261119 ZJH 当前品种号；0 表示未选（取最小的品种号）
};

// 20261129 ZJH 打开方式
enum class StoreMode {
    ReadWrite,  // 20261129 ZJH 可写：占住方案目录，别的程序不能同时可写打开
    ReadOnly,   // 20261129 ZJH 只读：不占锁、不改盘，不能保存（gw-cli 这类只读的用）
};

struct DirLock;  // 20261129 ZJH 方案目录的进程间锁（实现里定义）

class ProjectStore {
public:
    // 20261119 ZJH 参数: strDir - 方案目录（project.json 所在目录）
    // 20261129 ZJH       eMode - 打开方式，缺省可写
    explicit ProjectStore(const QString& strDir, StoreMode eMode = StoreMode::ReadWrite);
    ~ProjectStore();
    ProjectStore(const ProjectStore&) = delete;
    ProjectStore& operator=(const ProjectStore&) = delete;

    StoreMode mode() const { return m_eMode; }

    const QString& dir() const { return m_strDir; }

    // 20261119 ZJH 打开方案目录；成功后把读到的内容记为“已落盘”，之后 save 只写变化
    OpenResult open();

    // 20261119 ZJH 把文档落盘：只写和上次落盘相比有变化的文件，删掉不再需要的文件；整次保存原子生效
    // 返回: 成功 true；失败 false（失败在临时文件阶段则什么都没变；在提交阶段则下次保存或打开时补完）
    bool save(const Document& doc, QString& strErr);

    // 20261119 ZJH 删掉本对象写过（或打开时读到）的全部文件和 state.json，目录空了也删
    // 用于撤销“新建方案”：回到没有方案的状态（20261129 ZJH 同时放掉锁；只读打开时什么都不做）
    void removeAll();

    // 20261119 ZJH 读写 state.json；读不到返回缺省值
    ProjectState readState() const;
    bool writeState(const ProjectState& state, QString& strErr) const;

    // 20261119 ZJH 文档对应的全部文件：相对路径 -> 内容（project.json、各品种的 recipe.json 和模板）
    static QMap<QString, QByteArray> filesOf(const Document& doc);

private:
    // 20261129 ZJH 可写时确保占着锁；只读或别人占着时返回 false 并给原因
    bool ensureWritable(QString& strErr) const;

    QString m_strDir;                          // 20261119 ZJH 方案目录
    StoreMode m_eMode = StoreMode::ReadWrite;  // 20261129 ZJH 打开方式
    mutable std::shared_ptr<DirLock> m_pLock;  // 20261129 ZJH 占着的锁（同进程共用）；空 = 还没占
    QMap<QString, QByteArray> m_mapSaved;      // 20261119 ZJH 上次落盘的文件：相对路径 -> 内容
};

}  // namespace gw
