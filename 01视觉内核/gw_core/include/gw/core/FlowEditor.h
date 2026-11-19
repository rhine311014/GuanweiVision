// 20261119 ZJH 流程编辑操作和撤销 / 重做（任务 3.7）
// 插入、删除、移动单元，改引脚取值；每个操作可撤销、重做。新操作会清掉重做栈。
// 关联按单元 id 记录，移动单元不改 id，所以移动后输入关联不会丢。
// 单元 id 分配用“高水位”：本编辑会话内只增不减，删除、撤销后也不复用（规格：删除后不复用）。
// 跨存档的局限：冻结的文件格式里没有下一个 id 的字段，重新打开文件后从现有最大编号 +1 开始，
// 若删掉的恰好是最大编号的单元并已保存，该编号可能被再次使用（已向用户说明）。
// 实现：每个操作保存修改前后该流程体的快照（流程规模为几十到几百个单元，代价可接受，正确性最好）。
// 编辑后的作用域校验由调用方（编辑器界面）在放下后立即调用 validateFlow 完成。
#pragma once

#include <QString>
#include <QStringList>
#include <optional>
#include <vector>

#include "gw/core/FlowModel.h"
#include "gw/core/GwCoreExport.h"
#include "gw/core/Status.h"

namespace gw {

// 20261119 ZJH 单元在流程里的放置位置
struct UnitSlot {
    QString strParentId;  // 20261119 ZJH 所在结构块的 id；为空表示流程体顶层
    QString strArm;       // 20261119 ZJH 子块："body" / "then" / "else" / "lane"；顶层时忽略
    int nLane = 0;        // 20261119 ZJH 并行支路序号（strArm == "lane" 时有效）
    int nIndex = 0;       // 20261119 ZJH 在该序列中的下标（0 = 最前）
    bool operator==(const UnitSlot& other) const = default;
};

class GW_CORE_EXPORT FlowEditor {
public:
    // 20261119 ZJH 编辑方案里的某条流程。doc 的生命周期必须覆盖编辑器
    FlowEditor(AppDoc& doc, const QString& strFlowId);

    // 20261119 ZJH 分配一个新的单元 id（"u" + 编号），会话内不重复
    QString newUnitId();

    // 20261119 ZJH 在指定位置插入单元（可以是带子块的结构块）
    // 返回: 成功；流程不存在 edit.noFlow，位置非法 edit.badSlot，id 为空或已被占用 edit.duplicateId
    Status insertUnit(const UnitNode& node, const UnitSlot& slot);
    // 20261119 ZJH 删除单元（连同它的子块）；不存在 edit.noUnit
    Status removeUnit(const QString& strId);
    // 20261119 ZJH 移动单元到目标位置。目标下标按“先取出、再插入”后的序列计算
    // 返回: 成功；不能移到自己或自己的子块里 edit.moveIntoSelf
    Status moveUnit(const QString& strId, const UnitSlot& slotTarget);
    // 20261119 ZJH 设置引脚取值；optBinding 为空表示删除该引脚的取值
    Status setPin(const QString& strUnitId, const QString& strPinKey, const std::optional<PinBinding>& optBinding);

    bool canUndo() const { return !m_vecUndo.empty(); }  // 20261119 ZJH 有可撤销的操作
    bool canRedo() const { return !m_vecRedo.empty(); }  // 20261119 ZJH 有可重做的操作
    Status undo();                                       // 20261119 ZJH 撤销最近一次操作；无可撤销 edit.nothingToUndo
    Status redo();                                       // 20261119 ZJH 重做；无可重做 edit.nothingToRedo
    QString undoText() const;                            // 20261119 ZJH 最近一次可撤销操作的名字（翻译键），界面菜单用
    QString redoText() const;

    // 20261119 ZJH 查单元所在位置；不存在返回空
    std::optional<UnitSlot> slotOf(const QString& strId) const;

    static constexpr int s_nMaxUndo = 200;  // 20261119 ZJH 撤销栈上限，超出丢最旧的

private:
    // 20261119 ZJH 一次操作的记录
    struct Step {
        QString strTextKey;               // 20261119 ZJH 操作名翻译键，例如 edit.insert
        std::vector<UnitNode> vecBefore;  // 20261119 ZJH 操作前的流程体
        std::vector<UnitNode> vecAfter;   // 20261119 ZJH 操作后的流程体
    };

    Flow* flow();  // 20261119 ZJH 当前编辑的流程；不存在返回 nullptr
    std::vector<UnitNode>* sequence(std::vector<UnitNode>& vecRoot,
                                    const UnitSlot& slot);                    // 20261119 ZJH 位置对应的序列
    void commit(const QString& strTextKey, std::vector<UnitNode> vecBefore);  // 20261119 ZJH 记录一次已完成的操作
    void scanIds();                                                           // 20261119 ZJH 按方案里现有 id 抬高水位

    AppDoc& m_doc;                // 20261119 ZJH 被编辑的方案
    QString m_strFlowId;          // 20261119 ZJH 被编辑的流程 id
    int m_nNextId = 1;            // 20261119 ZJH 下一个可用编号（高水位）
    std::vector<Step> m_vecUndo;  // 20261119 ZJH 撤销栈
    std::vector<Step> m_vecRedo;  // 20261119 ZJH 重做栈
};

}  // namespace gw
