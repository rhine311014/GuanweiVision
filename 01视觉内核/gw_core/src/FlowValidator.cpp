// 20261119 ZJH 流程校验实现
#include "gw/core/FlowValidator.h"

#include <QHash>
#include <QSet>
#include <algorithm>

#include "gw/core/AttachmentStore.h"
#include "gw/core/BuiltinUnits.h"
#include "gw/core/PinResolver.h"

namespace gw {

namespace {

// 20261119 ZJH 子块种类
enum class Arm { Body, Then, Else, Lane };

// 20261119 ZJH 路径上的一步：所在结构块 + 子块种类（+ 支路序号）
struct PathStep {
    const UnitNode* pContainer = nullptr;  // 20261119 ZJH 结构块单元
    Arm eArm = Arm::Body;                  // 20261119 ZJH 在它的哪个子块里
    int nLane = 0;                         // 20261119 ZJH 并行支路序号（eArm == Lane 时有效）

    bool operator==(const PathStep& other) const {
        return pContainer == other.pContainer && eArm == other.eArm && nLane == other.nLane;
    }
};

// 20261119 ZJH 单元在流程里的位置
struct UnitPlace {
    const UnitNode* pNode = nullptr;  // 20261119 ZJH 单元
    int nOrder = 0;                   // 20261119 ZJH 先序遍历序号（文档顺序）
    QList<PathStep> listPath;         // 20261119 ZJH 从流程根到所在序列的路径
};

// 20261119 ZJH 一条流程的校验器
class FlowChecker {
public:
    FlowChecker(const Flow& flow, const UnitRegistry& registry) : m_flow(flow), m_registry(registry) {}

    QList<Status> run() {
        index(m_flow.vecBody, {});  // 20261119 ZJH 先建位置索引（同时查重复 id）
        // 20261119 ZJH 再按文档顺序逐个单元检查
        for (const UnitPlace& place : std::as_const(m_listPlaces)) {
            checkUnit(place);
        }
        return m_listIssues;
    }

private:
    // 20261119 ZJH 记录一个问题
    void issue(const QString& strReason, const QString& strUnitId, const QString& strPin = {},
               const QVariantMap& mapArgs = {}) {
        m_listIssues.append(Status::invalidInput(strReason, mapArgs).at(strUnitId, strPin));
    }

    // 20261119 ZJH 递归建索引
    void index(const std::vector<UnitNode>& vecUnits, const QList<PathStep>& listPath) {
        for (const UnitNode& node : vecUnits) {
            // 20261119 ZJH 重复 id
            if (m_hashPlaces.contains(node.strId)) {
                issue(QStringLiteral("flow.duplicateId"), node.strId);
            } else {
                UnitPlace place{&node, int(m_listPlaces.size()), listPath};
                m_hashPlaces.insert(node.strId, int(m_listPlaces.size()));
                m_listPlaces.append(place);
            }
            // 20261119 ZJH 子块：路径加一步
            QList<PathStep> listChild = listPath;
            listChild.append(PathStep{&node, Arm::Body, 0});
            index(node.vecBody, listChild);
            listChild.last().eArm = Arm::Then;
            index(node.vecThen, listChild);
            listChild.last().eArm = Arm::Else;
            index(node.vecElse, listChild);
            for (int i = 0; i < int(node.vecLanes.size()); ++i) {
                listChild.last() = PathStep{&node, Arm::Lane, i};
                index(node.vecLanes[size_t(i)], listChild);
            }
        }
    }

    // 20261119 ZJH 取工厂对一个单元给出的引脚描述（引脚可随常数参数变化）
    QList<PinDesc> pinsOf(const UnitNode& node, const IUnitFactory& factory) const {
        PinValues current;  // 20261119 ZJH 常数参数的当前值（按 JSON 形状粗略换算）
        for (const PinEntry& entry : node.vecPins) {
            if (entry.binding.eKind != BindingKind::Const) {
                continue;
            }
            const JsonNode& nodeConst = entry.binding.nodeConst;
            if (nodeConst.isNumber()) {
                current.set(entry.strKey, Value::number(nodeConst.toNumber()));
            } else if (nodeConst.isBool()) {
                current.set(entry.strKey, Value::boolean(nodeConst.toBool()));
            } else if (nodeConst.isString()) {
                current.set(entry.strKey, Value::text(nodeConst.toString()));
            }
        }
        return factory.pins(current);
    }

    // 20261119 ZJH 检查一个单元
    void checkUnit(const UnitPlace& place) {
        const UnitNode& node = *place.pNode;
        std::shared_ptr<IUnitFactory> pFactory = m_registry.factory(node.strType);
        // 20261119 ZJH 未注册的类型：无法继续检查引脚
        if (!pFactory) {
            issue(QStringLiteral("unit.unknownType"), node.strId, {}, {{QStringLiteral("type"), node.strType}});
            return;
        }
        checkStructure(place);
        const QList<PinDesc> listDescs = pinsOf(node, *pFactory);
        // 20261119 ZJH 文件里写了、类型里没有的引脚（或给输出引脚赋了值）
        for (const PinEntry& entry : node.vecPins) {
            const auto itDesc = std::find_if(listDescs.cbegin(), listDescs.cend(),
                                             [&](const PinDesc& d) { return d.key == entry.strKey; });
            if (itDesc == listDescs.cend() || itDesc->role == PinRole::Output) {
                issue(QStringLiteral("pin.unknown"), node.strId, entry.strKey);
            }
        }
        // 20261119 ZJH 逐个输入 / 参数引脚检查
        for (const PinDesc& desc : listDescs) {
            if (desc.role != PinRole::Output) {
                checkPin(place, desc);
            }
        }
    }

    // 20261119 ZJH 结构块必须带对的子块，普通单元不能带子块；continue 必须在循环里
    void checkStructure(const UnitPlace& place) {
        const UnitNode& node = *place.pNode;
        const bool bLoop = node.strType == unit_types::s_strLoop;
        const bool bBranch = node.strType == unit_types::s_strBranch;
        const bool bParallel = node.strType == unit_types::s_strParallel;
        // 20261119 ZJH 子块与类型不匹配
        if (node.bHasBody != bLoop || (node.bHasThen || node.bHasElse) != bBranch ||
            (bBranch && !(node.bHasThen && node.bHasElse)) || node.bHasLanes != bParallel) {
            issue(QStringLiteral("unit.badBlocks"), node.strId, {}, {{QStringLiteral("type"), node.strType}});
        }
        // 20261119 ZJH continue 必须位于某个循环的循环体内
        if (node.strType == unit_types::s_strContinue) {
            const bool bInLoop = std::any_of(place.listPath.cbegin(), place.listPath.cend(), [](const PathStep& s) {
                return s.pContainer->strType == unit_types::s_strLoop && s.eArm == Arm::Body;
            });
            if (!bInLoop) {
                issue(QStringLiteral("continue.outsideLoop"), node.strId);
            }
        }
    }

    // 20261119 ZJH 检查一个输入 / 参数引脚
    void checkPin(const UnitPlace& place, const PinDesc& desc) {
        const UnitNode& node = *place.pNode;
        const PinBinding* pBinding = node.pin(desc.key);
        // 20261119 ZJH 没写取值：必填的输入报错；参数没有缺省值且不允许为空也报错
        if (!pBinding) {
            const bool bHasDefault = desc.role == PinRole::Param && valueFromDefault(desc).has_value();
            if (!desc.optional && !bHasDefault) {
                issue(QStringLiteral("pin.unbound"), node.strId, desc.key);
            }
            return;
        }
        // 20261119 ZJH 按取值方式检查
        switch (pBinding->eKind) {
            case BindingKind::Const:
                if (desc.role == PinRole::Input) {
                    issue(QStringLiteral("pin.inputMustLink"), node.strId, desc.key);
                } else if (!valueFromConst(desc, pBinding->nodeConst)) {
                    issue(QStringLiteral("pin.badConst"), node.strId, desc.key,
                          {{QStringLiteral("expected"), valueTypeToString(desc.type)}});
                }
                break;
            case BindingKind::File:
                // 20261119 ZJH 第 2.1 版：哈希可暂缺（草稿），写了就必须是合法的 64 位小写十六进制
                if (desc.type != ValueType::File || pBinding->strFile.isEmpty() ||
                    (!pBinding->strSha256.isEmpty() && !AttachmentStore::isValidSha256(pBinding->strSha256))) {
                    issue(QStringLiteral("pin.badFile"), node.strId, desc.key);
                }
                break;
            case BindingKind::Link:
                checkLink(place, desc, *pBinding);
                break;
        }
    }

    // 20261119 ZJH 检查一个关联：四条作用域规则 + 输出存在 + 类型匹配
    void checkLink(const UnitPlace& placeR, const PinDesc& desc, const PinBinding& binding) {
        const QString& strR = placeR.pNode->strId;  // 20261119 ZJH 接收单元
        const QVariantMap mapArgs{{QStringLiteral("target"), binding.strLinkUnit},
                                  {QStringLiteral("output"), binding.strLinkOutput}};
        const auto itT = m_hashPlaces.constFind(binding.strLinkUnit);
        // 20261119 ZJH 关联的单元不存在
        if (itT == m_hashPlaces.cend()) {
            issue(QStringLiteral("link.unknownUnit"), strR, desc.key, mapArgs);
            return;
        }
        const UnitPlace& placeT = m_listPlaces[itT.value()];  // 20261119 ZJH 被关联单元
        const UnitNode& nodeT = *placeT.pNode;
        std::shared_ptr<IUnitFactory> pFactoryT = m_registry.factory(nodeT.strType);
        // 20261119 ZJH 被关联单元类型未注册：已在它自己身上报过，这里不重复
        if (!pFactoryT) {
            return;
        }
        // 20261119 ZJH 找被关联的输出
        const QList<PinDesc> listDescsT = pinsOf(nodeT, *pFactoryT);
        const auto itOut = std::find_if(listDescsT.cbegin(), listDescsT.cend(), [&](const PinDesc& d) {
            return d.key == binding.strLinkOutput && d.role == PinRole::Output;
        });
        if (itOut == listDescsT.cend()) {
            issue(QStringLiteral("link.unknownOutput"), strR, desc.key, mapArgs);
            return;
        }
        const bool bLoopT = nodeT.strType == unit_types::s_strLoop;
        const bool bLoopIter = bLoopT && (binding.strLinkOutput == loop_pins::s_strItem ||
                                          binding.strLinkOutput == loop_pins::s_strIndex);  // 20261119 ZJH 迭代变量
        // 20261119 ZJH T 是否是 R 的祖先（R 在 T 的子块里）
        const auto itAncestor = std::find_if(placeR.listPath.cbegin(), placeR.listPath.cend(),
                                             [&](const PathStep& s) { return s.pContainer == &nodeT; });
        if (itAncestor != placeR.listPath.cend()) {
            // 20261119 ZJH 规则 1 例外：循环体内关联所在循环的 item / index
            if (!(bLoopIter && itAncestor->eArm == Arm::Body)) {
                issue(QStringLiteral("link.notYetProduced"), strR, desc.key,
                      mapArgs);  // 20261119 ZJH 例如体内取 records
                return;
            }
            checkType(strR, desc, *itOut, 0, binding.strLinkOutput == loop_pins::s_strItem, mapArgs);
            return;
        }
        // 20261119 ZJH 规则 2：item / index 只能在该循环体内关联
        if (bLoopIter) {
            issue(QStringLiteral("link.loopItemOutsideBody"), strR, desc.key, mapArgs);
            return;
        }
        // 20261119 ZJH 规则 1：只能关联排在前面的单元
        if (placeT.nOrder >= placeR.nOrder) {
            issue(QStringLiteral("link.notBefore"), strR, desc.key, mapArgs);
            return;
        }
        // 20261119 ZJH 求两条路径的公共前缀
        int nCommon = 0;
        while (nCommon < placeT.listPath.size() && nCommon < placeR.listPath.size() &&
               placeT.listPath[nCommon] == placeR.listPath[nCommon]) {
            ++nCommon;
        }
        // 20261119 ZJH 两者在同一结构块的不同子块里分叉
        if (nCommon < placeT.listPath.size() && nCommon < placeR.listPath.size() &&
            placeT.listPath[nCommon].pContainer == placeR.listPath[nCommon].pContainer) {
            const Arm eArm = placeT.listPath[nCommon].eArm;
            // 20261119 ZJH 规则 4：并行支路之间
            if (eArm == Arm::Lane) {
                issue(QStringLiteral("link.acrossLanes"), strR, desc.key, mapArgs);
            } else {
                issue(QStringLiteral("link.otherBranchArm"), strR, desc.key,
                      mapArgs);  // 20261119 ZJH then 与 else 之间
            }
            return;
        }
        // 20261119 ZJH T 比 R 多出来的路径：每跨出一层循环包一层列表；跨出分支则可能不存在
        int nListDepth = 0;                      // 20261119 ZJH 列表层数
        bool bMayBeAbsent = nodeT.isDisabled();  // 20261119 ZJH 停用的单元不产出
        for (int i = nCommon; i < placeT.listPath.size(); ++i) {
            const PathStep& step = placeT.listPath[i];
            if (step.pContainer->strType == unit_types::s_strLoop) {
                ++nListDepth;  // 20261119 ZJH 规则 2：得到每次循环一个值的列表
            } else if (step.pContainer->strType == unit_types::s_strBranch) {
                bMayBeAbsent = true;  // 20261119 ZJH 规则 3：分支没走到就没有值
            }
            // 20261119 ZJH 并行块：块结束后各支路结果都在，无需处理（规则 4）
        }
        // 20261119 ZJH 规则 3：可能不存在的值，接收引脚必须允许为空
        if (bMayBeAbsent && !desc.optional) {
            issue(QStringLiteral("link.mayBeAbsent"), strR, desc.key, mapArgs);
        }
        checkType(strR, desc, *itOut, nListDepth, false, mapArgs);
    }

    // 20261119 ZJH 类型匹配：源类型每跨出一层循环变成 List；loop.item 的类型由引擎运行时推导，静态不检查
    void checkType(const QString& strR, const PinDesc& descR, const PinDesc& descOut, int nListDepth, bool bAnySource,
                   QVariantMap mapArgs) {
        const ValueType eSource = nListDepth > 0 ? ValueType::List : descOut.type;  // 20261119 ZJH 实际得到的类型
        // 20261119 ZJH 任意类型源（循环当前元素），在体内直接关联时不检查
        if (bAnySource && nListDepth == 0) {
            return;
        }
        if (eSource != descR.type) {
            mapArgs.insert(QStringLiteral("expected"), valueTypeToString(descR.type));
            mapArgs.insert(QStringLiteral("actual"), valueTypeToString(eSource));
            issue(QStringLiteral("link.typeMismatch"), strR, descR.key, mapArgs);
        }
    }

    const Flow& m_flow;                // 20261119 ZJH 被校验的流程
    const UnitRegistry& m_registry;    // 20261119 ZJH 单元类型来源
    QList<UnitPlace> m_listPlaces;     // 20261119 ZJH 全部单元位置，按文档顺序
    QHash<QString, int> m_hashPlaces;  // 20261119 ZJH 单元 id -> m_listPlaces 下标
    QList<Status> m_listIssues;        // 20261119 ZJH 发现的问题
};

}  // namespace

QList<Status> validateFlow(const Flow& flow, const UnitRegistry& registry) {
    FlowChecker checker(flow, registry);
    return checker.run();
}

QList<Status> validateAppDoc(const AppDoc& doc, const UnitRegistry& registry) {
    QList<Status> listIssues;  // 20261119 ZJH 全部问题
    QSet<QString> setFlowIds;  // 20261119 ZJH 流程 id 查重
    QSet<QString> setUnitIds;  // 20261119 ZJH 跨流程的单元 id 查重
    for (const Flow& flow : doc.vecFlows) {
        // 20261119 ZJH 流程 id 重复
        if (setFlowIds.contains(flow.strId)) {
            listIssues.append(
                Status::invalidInput(QStringLiteral("flow.duplicateFlowId"), {{QStringLiteral("flow"), flow.strId}}));
        }
        setFlowIds.insert(flow.strId);
        listIssues.append(validateFlow(flow, registry));  // 20261119 ZJH 流程内的问题（含流程内重复 id）
        // 20261119 ZJH 单元 id 在别的流程里已出现（同流程内的重复已由 validateFlow 报出）
        QSet<QString> setThisFlow;
        forEachUnit(flow.vecBody, [&](const UnitNode& node) { setThisFlow.insert(node.strId); });
        for (const QString& strId : std::as_const(setThisFlow)) {
            if (setUnitIds.contains(strId)) {
                listIssues.append(Status::invalidInput(QStringLiteral("flow.duplicateId")).at(strId));
            }
        }
        setUnitIds.unite(setThisFlow);
    }
    return listIssues;
}

}  // namespace gw
