// 20261119 ZJH 流程编辑操作和撤销 / 重做实现
#include "gw/core/FlowEditor.h"

#include <QRegularExpression>
#include <algorithm>

namespace gw {

namespace {

// 20261119 ZJH 在一组单元里递归找某个 id 的位置
bool locate(const std::vector<UnitNode>& vecUnits, const QString& strParentId, const QString& strArm, int nLane,
            const QString& strId, UnitSlot& slotOut) {
    for (int i = 0; i < int(vecUnits.size()); ++i) {
        const UnitNode& node = vecUnits[size_t(i)];
        // 20261119 ZJH 命中
        if (node.strId == strId) {
            slotOut = UnitSlot{strParentId, strArm, nLane, i};
            return true;
        }
        // 20261119 ZJH 在子块里继续找
        if (locate(node.vecBody, node.strId, QStringLiteral("body"), 0, strId, slotOut) ||
            locate(node.vecThen, node.strId, QStringLiteral("then"), 0, strId, slotOut) ||
            locate(node.vecElse, node.strId, QStringLiteral("else"), 0, strId, slotOut)) {
            return true;
        }
        for (int nL = 0; nL < int(node.vecLanes.size()); ++nL) {
            if (locate(node.vecLanes[size_t(nL)], node.strId, QStringLiteral("lane"), nL, strId, slotOut)) {
                return true;
            }
        }
    }
    return false;
}

// 20261119 ZJH 单元 id 是否在方案任一流程里出现过
bool idExists(const AppDoc& doc, const QString& strId) {
    for (const Flow& flow : doc.vecFlows) {
        if (findUnit(flow.vecBody, strId)) {
            return true;
        }
    }
    return false;
}

// 20261119 ZJH 节点及其子块里是否含某个 id（用于检查 id 冲突和“移到自己里面”）
bool subtreeContains(const UnitNode& node, const QString& strId) {
    return node.strId == strId || findUnit(node.vecBody, strId) || findUnit(node.vecThen, strId) ||
           findUnit(node.vecElse, strId) ||
           std::any_of(node.vecLanes.cbegin(), node.vecLanes.cend(),
                       [&](const std::vector<UnitNode>& vecLane) { return findUnit(vecLane, strId) != nullptr; });
}

}  // namespace

FlowEditor::FlowEditor(AppDoc& doc, const QString& strFlowId) : m_doc(doc), m_strFlowId(strFlowId) {
    scanIds();
}

// 20261119 ZJH 扫描方案里所有 "u<数字>" 形式的 id，水位抬到最大编号 +1
void FlowEditor::scanIds() {
    static const QRegularExpression s_reId(QStringLiteral("^u(\\d+)$"));  // 20261119 ZJH 自动分配的 id 形式
    for (const Flow& f : m_doc.vecFlows) {
        forEachUnit(f.vecBody, [&](const UnitNode& node) {
            const QRegularExpressionMatch match = s_reId.match(node.strId);
            if (match.hasMatch()) {
                m_nNextId = std::max(m_nNextId, match.captured(1).toInt() + 1);
            }
        });
    }
}

QString FlowEditor::newUnitId() {
    scanIds();  // 20261119 ZJH 防止外部（例如粘贴、导入）新增了更大的编号
    QString strId;
    // 20261119 ZJH 跳过手工起名时恰好占用的编号
    do {
        strId = QStringLiteral("u%1").arg(m_nNextId++);
    } while (idExists(m_doc, strId));
    return strId;
}

Flow* FlowEditor::flow() {
    return m_doc.flow(m_strFlowId);
}

// 20261119 ZJH 位置对应的单元序列；结构块不存在或子块不匹配返回 nullptr
std::vector<UnitNode>* FlowEditor::sequence(std::vector<UnitNode>& vecRoot, const UnitSlot& slot) {
    // 20261119 ZJH 顶层
    if (slot.strParentId.isEmpty()) {
        return &vecRoot;
    }
    UnitNode* pParent = findUnit(vecRoot, slot.strParentId);
    if (!pParent) {
        return nullptr;
    }
    // 20261119 ZJH 子块必须与结构块类型相符（loop 只有 body，branch 只有 then / else，parallel 只有 lane）
    if (slot.strArm == QLatin1String("body") && pParent->strType == unit_types::s_strLoop) {
        pParent->bHasBody = true;
        return &pParent->vecBody;
    }
    if (slot.strArm == QLatin1String("then") && pParent->strType == unit_types::s_strBranch) {
        pParent->bHasThen = true;
        return &pParent->vecThen;
    }
    if (slot.strArm == QLatin1String("else") && pParent->strType == unit_types::s_strBranch) {
        pParent->bHasElse = true;
        return &pParent->vecElse;
    }
    if (slot.strArm == QLatin1String("lane") && pParent->strType == unit_types::s_strParallel && slot.nLane >= 0 &&
        slot.nLane < int(pParent->vecLanes.size())) {
        return &pParent->vecLanes[size_t(slot.nLane)];
    }
    return nullptr;
}

// 20261119 ZJH 记录一次已完成的操作：压入撤销栈，清空重做栈
void FlowEditor::commit(const QString& strTextKey, std::vector<UnitNode> vecBefore) {
    m_vecUndo.push_back(Step{strTextKey, std::move(vecBefore), flow()->vecBody});
    // 20261119 ZJH 超出上限丢最旧的
    if (int(m_vecUndo.size()) > s_nMaxUndo) {
        m_vecUndo.erase(m_vecUndo.begin());
    }
    m_vecRedo.clear();  // 20261119 ZJH 新操作后不能再重做旧的
}

Status FlowEditor::insertUnit(const UnitNode& node, const UnitSlot& slot) {
    Flow* pFlow = flow();
    // 20261119 ZJH 流程不存在
    if (!pFlow) {
        return Status::error(QStringLiteral("edit.noFlow"), {{QStringLiteral("flow"), m_strFlowId}});
    }
    // 20261119 ZJH id 为空或与方案里已有单元冲突（含被插入结构块的子单元）
    bool bConflict = node.strId.isEmpty();
    for (const Flow& f : m_doc.vecFlows) {
        forEachUnit(f.vecBody,
                    [&](const UnitNode& existing) { bConflict = bConflict || subtreeContains(node, existing.strId); });
    }
    if (bConflict) {
        return Status::error(QStringLiteral("edit.duplicateId")).at(node.strId);
    }
    std::vector<UnitNode> vecBefore = pFlow->vecBody;  // 20261119 ZJH 操作前快照
    std::vector<UnitNode>* pSeq = sequence(pFlow->vecBody, slot);
    // 20261119 ZJH 位置非法：恢复（sequence 可能置了 bHasXxx 标志）并报错
    if (!pSeq || slot.nIndex < 0 || slot.nIndex > int(pSeq->size())) {
        pFlow->vecBody = std::move(vecBefore);
        return Status::error(QStringLiteral("edit.badSlot")).at(node.strId);
    }
    pSeq->insert(pSeq->begin() + slot.nIndex, node);
    commit(QStringLiteral("edit.insert"), std::move(vecBefore));
    return Status::ok();
}

Status FlowEditor::removeUnit(const QString& strId) {
    Flow* pFlow = flow();
    if (!pFlow) {
        return Status::error(QStringLiteral("edit.noFlow"), {{QStringLiteral("flow"), m_strFlowId}});
    }
    const std::optional<UnitSlot> optSlot = slotOf(strId);
    // 20261119 ZJH 单元不存在
    if (!optSlot) {
        return Status::error(QStringLiteral("edit.noUnit")).at(strId);
    }
    std::vector<UnitNode> vecBefore = pFlow->vecBody;
    std::vector<UnitNode>* pSeq = sequence(pFlow->vecBody, *optSlot);
    pSeq->erase(pSeq->begin() + optSlot->nIndex);  // 20261119 ZJH 连同子块一起删除
    commit(QStringLiteral("edit.remove"), std::move(vecBefore));
    return Status::ok();
}

Status FlowEditor::moveUnit(const QString& strId, const UnitSlot& slotTarget) {
    Flow* pFlow = flow();
    if (!pFlow) {
        return Status::error(QStringLiteral("edit.noFlow"), {{QStringLiteral("flow"), m_strFlowId}});
    }
    const std::optional<UnitSlot> optFrom = slotOf(strId);
    if (!optFrom) {
        return Status::error(QStringLiteral("edit.noUnit")).at(strId);
    }
    // 20261119 ZJH 不能移到自己或自己的子块里
    const UnitNode* pMoving = findUnit(pFlow->vecBody, strId);
    if (!slotTarget.strParentId.isEmpty() && subtreeContains(*pMoving, slotTarget.strParentId)) {
        return Status::error(QStringLiteral("edit.moveIntoSelf")).at(strId);
    }
    std::vector<UnitNode> vecBefore = pFlow->vecBody;  // 20261119 ZJH 操作前快照
    // 20261119 ZJH 先取出
    std::vector<UnitNode>* pFromSeq = sequence(pFlow->vecBody, *optFrom);
    UnitNode nodeMoving = std::move((*pFromSeq)[size_t(optFrom->nIndex)]);
    pFromSeq->erase(pFromSeq->begin() + optFrom->nIndex);
    // 20261119 ZJH 再插入到目标位置
    std::vector<UnitNode>* pToSeq = sequence(pFlow->vecBody, slotTarget);
    if (!pToSeq || slotTarget.nIndex < 0 || slotTarget.nIndex > int(pToSeq->size())) {
        pFlow->vecBody = std::move(vecBefore);  // 20261119 ZJH 目标非法：整体恢复
        return Status::error(QStringLiteral("edit.badSlot")).at(strId);
    }
    pToSeq->insert(pToSeq->begin() + slotTarget.nIndex, std::move(nodeMoving));
    // 20261119 ZJH 位置没变不算一次操作
    if (pFlow->vecBody == vecBefore) {
        return Status::ok();
    }
    commit(QStringLiteral("edit.move"), std::move(vecBefore));
    return Status::ok();
}

Status FlowEditor::setPin(const QString& strUnitId, const QString& strPinKey,
                          const std::optional<PinBinding>& optBinding) {
    Flow* pFlow = flow();
    if (!pFlow) {
        return Status::error(QStringLiteral("edit.noFlow"), {{QStringLiteral("flow"), m_strFlowId}});
    }
    UnitNode* pNode = findUnit(pFlow->vecBody, strUnitId);
    if (!pNode) {
        return Status::error(QStringLiteral("edit.noUnit")).at(strUnitId, strPinKey);
    }
    std::vector<UnitNode> vecBefore = pFlow->vecBody;  // 20261119 ZJH 操作前快照
    pNode = findUnit(pFlow->vecBody, strUnitId);       // 20261119 ZJH 快照不影响原指针，此处重取只为清晰
    // 20261119 ZJH 设置或删除
    if (optBinding) {
        pNode->setPin(strPinKey, *optBinding);
    } else {
        pNode->vecPins.erase(std::remove_if(pNode->vecPins.begin(), pNode->vecPins.end(),
                                            [&](const PinEntry& e) { return e.strKey == strPinKey; }),
                             pNode->vecPins.end());
    }
    // 20261119 ZJH 值没变不算一次操作
    if (pFlow->vecBody == vecBefore) {
        return Status::ok();
    }
    commit(QStringLiteral("edit.setPin"), std::move(vecBefore));
    return Status::ok();
}

Status FlowEditor::undo() {
    Flow* pFlow = flow();
    if (!pFlow || m_vecUndo.empty()) {
        return Status::error(QStringLiteral("edit.nothingToUndo"));
    }
    Step step = std::move(m_vecUndo.back());
    m_vecUndo.pop_back();
    pFlow->vecBody = step.vecBefore;  // 20261119 ZJH 恢复操作前
    m_vecRedo.push_back(std::move(step));
    return Status::ok();
}

Status FlowEditor::redo() {
    Flow* pFlow = flow();
    if (!pFlow || m_vecRedo.empty()) {
        return Status::error(QStringLiteral("edit.nothingToRedo"));
    }
    Step step = std::move(m_vecRedo.back());
    m_vecRedo.pop_back();
    pFlow->vecBody = step.vecAfter;  // 20261119 ZJH 恢复到操作后
    m_vecUndo.push_back(std::move(step));
    return Status::ok();
}

QString FlowEditor::undoText() const {
    return m_vecUndo.empty() ? QString() : m_vecUndo.back().strTextKey;
}
QString FlowEditor::redoText() const {
    return m_vecRedo.empty() ? QString() : m_vecRedo.back().strTextKey;
}

std::optional<UnitSlot> FlowEditor::slotOf(const QString& strId) const {
    const Flow* pFlow = m_doc.flow(m_strFlowId);
    UnitSlot slot;
    if (pFlow && locate(pFlow->vecBody, QString(), QString(), 0, strId, slot)) {
        return slot;
    }
    return std::nullopt;
}

}  // namespace gw
