// 20261119 ZJH 方案目录的读写（docs/01 第 2 节磁盘布局）
//   <方案目录>/project.json(.bak)
//             recipes/001-<品种名>/recipe.json(.bak)、models/tool<id>.<扩展名>
//             state.json   当前品种号等，不进撤销
// 打开：project.json 坏了读 .bak 并报警；两份都坏拒绝打开，不生成空方案顶替。品种文件同样处理。
// 保存：只写内容有变化的文件；一次保存涉及的全部文件要么都生效要么都不生效（临时文件 + 保存日志 save.journal，
// 打开时按日志补完被打断的保存）；品种改名、删除时清掉旧目录。
// 20261129 ZJH 两个程序同时用一个方案目录（docs/待确认.md R1，用户 2026-11-29 定：观微和上位机接口能同时打开）：
// 不再整段占住目录。每次写盘（保存、写 state.json、补完保存日志）时短暂拿写锁 project.lock，拿不到等有限时间后失败；
// 观微调机时另占“调机中”标记 tuning.lock，设了 setRefuseWhileTuning 的（上位机接口）在写锁里看到它就不保存。
// 两把都是 QLockFile：占着的进程被强杀后按进程号认出是残留的，自动清掉。
// 保存前核对盘上要覆盖的文件还是不是上次读到 / 写下的内容，被别人改过就不保存（后保存的失败），原因说清是哪个品种、
// 谁改的。每次保存顺带在保存记录 lastsave.json 里记下每个文件最后是谁写的、内容摘要，跟着保存日志一起原子生效；
// 别的程序据此知道谁改了哪个品种（externalChanges），读回来换上（readFromDisk、adoptRecipes）。
// 只读打开不拿锁、不补完、不删临时文件，也不能保存。
#pragma once

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
#include <memory>

#include "gw/core/Model.h"

QT_BEGIN_NAMESPACE
class QLockFile;  // 20261129 ZJH 调机中标记用 QLockFile（实现里才用到）
QT_END_NAMESPACE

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
    ReadWrite,  // 20261129 ZJH 可写：写盘时短暂拿写锁，别的程序也能同时可写打开
    ReadOnly,   // 20261129 ZJH 只读：不拿锁、不改盘，不能保存（gw-cli 这类只读的用）
};

// 20261129 ZJH 保存（写盘）失败的类别：调用方据此回不同的失败码
enum class SaveFail {
    None,      // 20261129 ZJH 没失败
    ReadOnly,  // 20261129 ZJH 只读打开的
    Busy,      // 20261129 ZJH 别的程序一直拿着写锁，等到超时
    Tuning,    // 20261129 ZJH 观微正在调机（只有设了 setRefuseWhileTuning 的才会因此失败）
    Conflict,  // 20261129 ZJH 要覆盖的文件在打开之后被别人改过
    Io,        // 20261129 ZJH 写不了盘、保存日志坏了等
};

// 20261129 ZJH 别的程序保存过、本对象还不知道的改动（对照本对象上次读到 / 写下的内容）
struct ExternalChanges {
    bool bBusy = false;        // 20261129 ZJH 别的程序正在提交（目录里有保存日志），过一会儿再查
    QList<int> listRecipeNos;  // 20261129 ZJH 被改了（含新增、删掉）的品种号，升序
    bool bStructure = false;   // 20261129 ZJH 方案文件或标定模板被改了：开着时换不了，要重新打开方案
    int nStateRecipe = 0;      // 20261129 ZJH 别人把当前品种换成了几号（state.json 变了）；0 = 没换
    QByteArray baState;        // 20261129 ZJH 那时 state.json 的原样内容（adoptState 用）
    QStringList listWhat;      // 20261129 ZJH 每处一句：“品种 1「φ8 小件」被上位机接口（进程号 123，10:00:01）改了”
    bool isEmpty() const { return !bBusy && listRecipeNos.isEmpty() && !bStructure && nStateRecipe == 0; }
};

// 20261129 ZJH 别人保存过的改动，读出来、拼好的样子（观微的 Session、上位机接口共用）
struct ExternalReload {
    enum class Kind {
        None,    // 20261129 ZJH 没有别人的改动
        Busy,    // 20261129 ZJH 别人正在提交，过一会儿再看
        Ready,   // 20261129 ZJH 读好了，可以换上
        Failed,  // 20261129 ZJH 换不了（读不回来、方案结构被改了、换到的品种没有等），strErr 说清
    };
    Kind eKind = Kind::None;
    QList<int> listRecipeNos;                  // 20261129 ZJH 被别人改的品种号
    bool bStructure = false;                   // 20261129 ZJH Failed 是因为方案结构被改了
    int nStateRecipe = 0;                      // 20261129 ZJH 别人换到的当前品种；0 = 没换
    QByteArray baState;                        // 20261129 ZJH 那时 state.json 的原样内容
    QStringList listWhat;                      // 20261129 ZJH 每处一句：哪个品种、被谁改的
    QString strErr;                            // 20261129 ZJH Failed 时的中文原因
    std::shared_ptr<const Document> pDocNew;   // 20261129 ZJH 换上以后的整份文档（Ready 时有）
    std::shared_ptr<const Document> pDocDisk;  // 20261129 ZJH 盘上读到的整份方案（Ready 且有品种被改时有）
};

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

    // 20261129 ZJH 最近一次 save / writeState 失败的类别（成功时为 None）
    SaveFail lastSaveFail() const { return m_eLastFail; }

    // 20261119 ZJH 删掉本对象写过（或打开时读到）的全部文件和 state.json，目录空了也删
    // 用于撤销“新建方案”：回到没有方案的状态（20261129 ZJH 同时放掉调机中标记；只读打开时什么都不做）
    void removeAll();

    // 20261129 ZJH ------------------------------------------------ 两个程序同时用（待确认 R1）
    // 保存记录里记的“谁改的”，例如“观微”“上位机接口”；不设用程序名
    void setWriterName(const QString& strName) { m_strWriter = strName; }
    // 20261129 ZJH 设了以后：别人（观微）占着调机中标记时 save 失败（lastSaveFail() == Tuning），不写盘。上位机接口用
    void setRefuseWhileTuning(bool bRefuse) { m_bRefuseWhileTuning = bRefuse; }
    // 20261129 ZJH 拿写锁、调机中标记最多等多久（缺省 3000 毫秒；用例调小）
    void setLockWaitMs(int nMs) { m_nLockWaitMs = nMs < 0 ? 0 : nMs; }
    // 20261129 ZJH 占住调机中标记（目录不在就先建）；别人占着时等有限时间后失败并说清是谁。已占着时直接成功
    bool beginTuning(QString& strErr);
    void endTuning();  // 20261129 ZJH 放掉调机中标记（没占着时什么都不做）
    bool holdsTuning() const { return m_pTuning != nullptr; }
    // 20261129 ZJH 保存记录 lastsave.json 的原样内容（没有为空）：变了说明有人保存过，再用 externalChanges 细看
    QByteArray saveRecordStamp() const;
    // 20261129 ZJH 别人保存过、本对象还不知道的改动（自己写的不算）
    ExternalChanges externalChanges() const;
    // 20261129 ZJH 按只读方式把盘上的方案整份读出来（不改本对象）。用了备份等有报警的也算失败：
    // 不能拿备份里的旧参数顶替别人刚改的
    bool readFromDisk(Document& docOut, QString& strErr) const;
    // 20261129 ZJH 把盘上读到的这些品种记为“已落盘”（调用方已把它们换进文档）：之后保存不再当成被别人改过
    void adoptRecipes(const Document& docDisk, const QList<int>& listRecipeNos);
    // 20261129 ZJH 整份方案按盘上的记为已落盘（结构变了、整份重读以后）
    void adoptAll(const Document& docDisk);
    // 20261129 ZJH 把 state.json 的这份内容记为“已知道”（跟着别人换了品种以后；不写盘，免得来回触发）
    void adoptState(const QByteArray& baState) const;
    // 20261129 ZJH 看别人的改动并读好：docNow 是手里的文档；只换被改的品种，结构变了、读不回来、
    // 换到的品种手里没有都是 Failed。不改本对象（换上时调用方再 adoptRecipes / adoptState）
    ExternalReload prepareReload(const Document& docNow) const;

    // 20261119 ZJH 读写 state.json；读不到返回缺省值
    ProjectState readState() const;
    bool writeState(const ProjectState& state, QString& strErr) const;

    // 20261119 ZJH 文档对应的全部文件：相对路径 -> 内容（project.json、各品种的 recipe.json 和模板）
    static QMap<QString, QByteArray> filesOf(const Document& doc);

private:
    // 20261129 ZJH 可写时确保目录在；只读时返回 false 并给原因
    bool ensureWritable(QString& strErr) const;
    // 20261129 ZJH 记一个已落盘文件（连内容摘要）、去掉一个
    void rememberSaved(const QString& strRel, const QByteArray& baData);
    void forgetSaved(const QString& strRel);
    void forgetAllSaved();

    QString m_strDir;                               // 20261119 ZJH 方案目录
    StoreMode m_eMode = StoreMode::ReadWrite;       // 20261129 ZJH 打开方式
    QString m_strWriter;                            // 20261129 ZJH 保存记录里的“谁”
    bool m_bRefuseWhileTuning = false;              // 20261129 ZJH 别人调机时不保存
    int m_nLockWaitMs = 3000;                       // 20261129 ZJH 等锁上限
    mutable SaveFail m_eLastFail = SaveFail::None;  // 20261129 ZJH 最近一次写盘失败的类别
    std::unique_ptr<QLockFile> m_pTuning;           // 20261129 ZJH 占着的调机中标记；空 = 没占
    QMap<QString, QByteArray> m_mapSaved;           // 20261119 ZJH 上次落盘的文件：相对路径 -> 内容
    QMap<QString, QByteArray> m_mapSavedSha;        // 20261129 ZJH 同上，内容的 SHA-256（和保存记录对照用）
    mutable QByteArray m_baStateKnown;              // 20261129 ZJH 上次读到 / 写下的 state.json 原样内容
    mutable bool m_bStateKnown = false;             // 20261129 ZJH 读过或写过 state.json（没有就不看别人换品种）
};

}  // namespace gw
