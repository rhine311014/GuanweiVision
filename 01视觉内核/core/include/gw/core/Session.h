// 20261119 ZJH 编辑会话：持有当前打开的方案，所有修改走 execute（命令），可撤销重做，改完自动落盘（docs/02 撤销、落盘）
//
// 撤销用快照实现：每条命令记下执行前后的整份文档（品种的模板字节隐式共享，不重复占内存）。
// 验收只看结果：做 → 撤 → 重做后落盘文件与只做一次逐字节相同。
// 合并：带同一个合并键、且离上一条不超过合并窗口（缺省 300 ms）的命令并成一步（例如拖动框）。
// 落盘：每次变化后等合并窗口内没有新变化再写（拖动时不会每帧写盘）；flush() 立即写。
// 撤销到底可以回到“没有方案”：新建方案本身也是一条命令，撤掉它会删掉这次新建写下的文件。
#pragma once

#include <QObject>
#include <QString>
#include <QTimer>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

#include "gw/core/Model.h"
#include "gw/core/ProjectStore.h"

namespace gw {

class Session : public QObject {
    Q_OBJECT

public:
    // 20261119 ZJH 一条命令要做的修改：改 doc，失败返回 false 并填中文原因（失败时不得改 doc）
    using EditFn = std::function<bool(Document& doc, QString& strErr)>;

    explicit Session(QObject* pParent = nullptr);
    ~Session() override;  // 20261119 ZJH 析构前把没写的落盘

    // 20261119 ZJH ------------------------------------------------ 打开、新建
    // 打开已有方案目录；清空撤销栈。listWarnings 带回要报警的事（例如用了备份）
    bool openProject(const QString& strDir, QStringList& listWarnings, QString& strErr);
    // 20261119 ZJH 新建方案（一条可撤销的命令“新建方案”）；目录里已有 project.json 时拒绝，不覆盖
    bool createProject(const QString& strDir, const Document& doc, QString& strErr);
    // 20261119 ZJH 关闭当前方案（先落盘），清空撤销栈
    void closeProject();

    bool hasProject() const { return m_optDoc.has_value(); }
    // 20261119 ZJH 当前文档；没有方案时为 nullptr
    const Document* doc() const { return m_optDoc ? &*m_optDoc : nullptr; }
    // 20261119 ZJH 当前文档的只读快照，给检测线程用（之后的修改不影响这份）
    std::shared_ptr<const Document> snapshot() const;
    const QString& projectDir() const { return m_strDir; }

    // 20261119 ZJH ------------------------------------------------ 命令
    // 执行一条命令：成功则进撤销栈、清空重做、安排落盘。strMergeKey 非空时可与上一条合并
    // 20261126 ZJH 合并键以 "hold:" 开头时不看合并窗口（同一次按住拖动算一步，每次按下要换一个键）
    bool execute(const QString& strName, const EditFn& fnEdit, QString& strErr, const QString& strMergeKey = {});

    bool canUndo() const { return m_nCursor > 0; }
    bool canRedo() const { return m_nCursor < static_cast<int>(m_vecEntries.size()); }
    // 20261119 ZJH 撤销 / 重做按钮悬停显示的名字（“撤销：xxx”里的 xxx）；不能撤销时为空
    QString undoName() const;
    QString redoName() const;
    bool undo();
    bool redo();
    // 20261124 ZJH 撤销、重做以后会变成的样子（不动状态，给调用方先查能不能这样改）；第一个值为 false 表示没有可撤销 /
    // 重做的；第二个值空表示变成“没有方案”
    std::pair<bool, const std::optional<Document>*> undoTarget() const;
    std::pair<bool, const std::optional<Document>*> redoTarget() const;
    int undoCount() const { return m_nCursor; }  // 20261119 ZJH 可撤销的步数
    // 20261126 ZJH 最近一次 execute 成功时是不是并进了上一步（没另起一步）。不能拿 undoCount 前后比来猜：
    // 撤销栈到了内存上限时另起一步会丢掉最旧的一步，步数照样不变
    bool lastExecuteMerged() const { return m_bLastMerged; }
    // 20261126 ZJH 合并键是不是“按住拖动”那一种（以 "hold:" 开头，不看合并窗口）
    static bool isHoldKey(const QString& strMergeKey) { return strMergeKey.startsWith(QLatin1String("hold:")); }

    // 20261119 ZJH ------------------------------------------------ 当前品种（存 state.json，不进撤销）
    // 有效的当前品种号：state 里记的号若已不存在（被删、被撤销），退到最小的品种号；没有方案时为 0
    int currentRecipeNo() const;
    bool setCurrentRecipe(int nRecipeNo, QString& strErr);

    // 20261119 ZJH ------------------------------------------------ 落盘
    // 立即把未写的变化落盘
    bool flush(QString& strErr);
    bool hasUnsavedChanges() const { return m_bDirty; }

    // 20261119 ZJH ------------------------------------------------ 设置
    void setMergeWindowMs(int nMs);                         // 20261119 ZJH 合并与落盘延迟，缺省 300 ms
    void setMemoryLimitBytes(qint64 nBytes);                // 20261119 ZJH 撤销栈内存上限，缺省 512 MB，超了丢最旧的步
    void setClockForTest(std::function<qint64()> fnNowMs);  // 20261119 ZJH 用例注入时钟

Q_SIGNALS:
    // 20261119 ZJH 文档变了（执行、撤销、重做、打开、关闭）；界面据此刷新
    void documentChanged();
    // 20261119 ZJH 撤销 / 重做可用性或名字变了
    void undoStateChanged();
    // 20261119 ZJH 自动落盘失败；携带中文原因（界面要报警）
    void saveFailed(const QString& strReason);

private:
    // 20261119 ZJH 撤销栈里的一步
    struct Entry {
        QString strName;                 // 20261119 ZJH 中文名，例如“移动卡尺”
        QString strMergeKey;             // 20261119 ZJH 合并键；空表示不合并
        qint64 nLastMs = 0;              // 20261119 ZJH 最后一次合并进来的时间
        std::optional<Document> before;  // 20261119 ZJH 执行前（空表示没有方案）
        std::optional<Document> after;   // 20261119 ZJH 执行后
        qint64 nBytes = 0;               // 20261119 ZJH 估算占用
    };

    void applyState(const std::optional<Document>& optDoc);  // 20261119 ZJH 换成某个状态并安排落盘
    void scheduleSave();                                     // 20261119 ZJH 重启落盘计时
    void trimToMemoryLimit();                                // 20261119 ZJH 超内存上限时丢最旧的步
    static qint64 estimateBytes(const std::optional<Document>& optDoc);
    qint64 nowMs() const;

    QString m_strDir;                             // 20261119 ZJH 方案目录
    std::unique_ptr<ProjectStore> m_pStore;       // 20261119 ZJH 读写方案目录
    std::optional<Document> m_optDoc;             // 20261119 ZJH 当前文档；空表示没有方案
    std::vector<Entry> m_vecEntries;              // 20261119 ZJH 撤销栈
    int m_nCursor = 0;                            // 20261119 ZJH 已执行到第几步（之后的是可重做的）
    bool m_bDirty = false;                        // 20261119 ZJH 有未落盘的变化
    int m_nMergeWindowMs = 300;                   // 20261119 ZJH 合并窗口
    bool m_bLastMerged = false;                   // 20261126 ZJH 最近一次 execute 是不是并进了上一步
    qint64 m_nMemoryLimit = 512LL * 1024 * 1024;  // 20261119 ZJH 撤销栈内存上限
    QTimer m_timerSave;                           // 20261119 ZJH 落盘延时
    std::function<qint64()> m_fnNowMs;            // 20261119 ZJH 时钟（毫秒）
    ProjectState m_state;                         // 20261119 ZJH state.json 的内容
};

}  // namespace gw
