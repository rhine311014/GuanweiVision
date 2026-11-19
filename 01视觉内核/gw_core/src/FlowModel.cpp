// 20261119 ZJH 流程模型实现
#include "gw/core/FlowModel.h"

namespace gw {

// ------------------------------------------------------------------ PinBinding

// 20261119 ZJH 常数取值
PinBinding PinBinding::constant(const JsonNode& nodeValue, bool bRecipe) {
    PinBinding binding;
    binding.eKind = BindingKind::Const;
    binding.nodeConst = nodeValue;
    binding.bRecipe = bRecipe;
    return binding;
}

// 20261119 ZJH 关联取值
PinBinding PinBinding::link(const QString& strUnit, const QString& strOutput) {
    PinBinding binding;
    binding.eKind = BindingKind::Link;
    binding.strLinkUnit = strUnit;
    binding.strLinkOutput = strOutput;
    return binding;
}

// 20261119 ZJH 附属文件取值
PinBinding PinBinding::file(const QString& strFileName, const QString& strSha256, bool bRecipe) {
    PinBinding binding;
    binding.eKind = BindingKind::File;
    binding.strFile = strFileName;
    binding.strSha256 = strSha256;
    binding.bRecipe = bRecipe;
    return binding;
}

// 20261119 ZJH 逐字段比较
bool PinBinding::operator==(const PinBinding& other) const {
    return eKind == other.eKind && nodeConst == other.nodeConst && strLinkUnit == other.strLinkUnit &&
           strLinkOutput == other.strLinkOutput && strFile == other.strFile && strSha256 == other.strSha256 &&
           bRecipe == other.bRecipe && optOperatorRange == other.optOperatorRange && vecExtra == other.vecExtra;
}

// ------------------------------------------------------------------ UnitNode

// 20261119 ZJH 按引脚名查找（引脚数很少，线性查找即可）
const PinBinding* UnitNode::pin(const QString& strKey) const {
    for (const PinEntry& entry : vecPins) {
        if (entry.strKey == strKey) {
            return &entry.binding;
        }
    }
    return nullptr;
}

PinBinding* UnitNode::pin(const QString& strKey) {
    for (PinEntry& entry : vecPins) {
        if (entry.strKey == strKey) {
            return &entry.binding;
        }
    }
    return nullptr;
}

// 20261119 ZJH 设置引脚
void UnitNode::setPin(const QString& strKey, const PinBinding& binding) {
    bHasPins = true;  // 20261119 ZJH 有引脚就要写 "pins"
    // 20261119 ZJH 已有：原位替换
    if (PinBinding* pExisting = pin(strKey)) {
        *pExisting = binding;
        return;
    }
    vecPins.push_back(PinEntry{strKey, binding});  // 20261119 ZJH 新引脚追加到末尾
}

// 20261119 ZJH 全字段比较（含子块，递归）
bool UnitNode::operator==(const UnitNode& other) const {
    return strId == other.strId && strType == other.strType && nVer == other.nVer && optName == other.optName &&
           optDisabled == other.optDisabled && optNote == other.optNote && bHasPins == other.bHasPins &&
           vecPins == other.vecPins && bHasBody == other.bHasBody && vecBody == other.vecBody &&
           bHasThen == other.bHasThen && vecThen == other.vecThen && bHasElse == other.bHasElse &&
           vecElse == other.vecElse && bHasLanes == other.bHasLanes && vecLanes == other.vecLanes &&
           vecExtra == other.vecExtra;
}

// ------------------------------------------------------------------ Flow / AppDoc

bool Flow::operator==(const Flow& other) const {
    return strId == other.strId && strName == other.strName && nodeTrigger == other.nodeTrigger &&
           vecBody == other.vecBody && vecExtra == other.vecExtra;
}

// 20261119 ZJH 按 id 找流程
const Flow* AppDoc::flow(const QString& strId) const {
    for (const Flow& f : vecFlows) {
        if (f.strId == strId) {
            return &f;
        }
    }
    return nullptr;
}

Flow* AppDoc::flow(const QString& strId) {
    for (Flow& f : vecFlows) {
        if (f.strId == strId) {
            return &f;
        }
    }
    return nullptr;
}

bool AppDoc::operator==(const AppDoc& other) const {
    return nFormat == other.nFormat && nodeApp == other.nodeApp && vecFlows == other.vecFlows &&
           vecExtra == other.vecExtra;
}

// ------------------------------------------------------------------ 遍历

// 20261119 ZJH 递归查找（const 版）
const UnitNode* findUnit(const std::vector<UnitNode>& vecUnits, const QString& strId) {
    for (const UnitNode& node : vecUnits) {
        // 20261119 ZJH 命中自身
        if (node.strId == strId) {
            return &node;
        }
        // 20261119 ZJH 依次在各子块里找
        if (const UnitNode* pFound = findUnit(node.vecBody, strId)) {
            return pFound;
        }
        if (const UnitNode* pFound = findUnit(node.vecThen, strId)) {
            return pFound;
        }
        if (const UnitNode* pFound = findUnit(node.vecElse, strId)) {
            return pFound;
        }
        for (const std::vector<UnitNode>& vecLane : node.vecLanes) {
            if (const UnitNode* pFound = findUnit(vecLane, strId)) {
                return pFound;
            }
        }
    }
    return nullptr;  // 20261119 ZJH 没找到
}

// 20261119 ZJH 非 const 版复用 const 版
UnitNode* findUnit(std::vector<UnitNode>& vecUnits, const QString& strId) {
    return const_cast<UnitNode*>(findUnit(static_cast<const std::vector<UnitNode>&>(vecUnits), strId));
}

// 20261119 ZJH 先序遍历：先访问单元自身，再按 body、then、else、lanes 顺序访问子块
void forEachUnit(const std::vector<UnitNode>& vecUnits, const std::function<void(const UnitNode&)>& fnVisit) {
    for (const UnitNode& node : vecUnits) {
        fnVisit(node);
        forEachUnit(node.vecBody, fnVisit);
        forEachUnit(node.vecThen, fnVisit);
        forEachUnit(node.vecElse, fnVisit);
        for (const std::vector<UnitNode>& vecLane : node.vecLanes) {
            forEachUnit(vecLane, fnVisit);
        }
    }
}

}  // namespace gw
