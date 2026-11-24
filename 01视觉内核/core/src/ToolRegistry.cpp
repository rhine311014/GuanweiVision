// 20261119 ZJH 工具注册表实现
#include "gw/core/ToolRegistry.h"

namespace gw {

// 20261119 ZJH 登记
bool ToolRegistry::add(const ToolTypeInfo& info, QString& strErr) {
    // 20261119 ZJH 类型重复
    if (find(info.strType)) {
        strErr = QStringLiteral("工具类型 %1 重复登记").arg(info.strType);
        return false;
    }
    // 20261119 ZJH 可用却造不出实例
    if (info.bAvailable && !info.fnCreate) {
        strErr = QStringLiteral("工具类型 %1 没有造实例的函数").arg(info.strType);
        return false;
    }
    m_listTypes.append(info);
    return true;
}

// 20261119 ZJH 按类型找
const ToolTypeInfo* ToolRegistry::find(const QString& strType) const {
    for (const ToolTypeInfo& info : m_listTypes) {
        if (info.strType == strType) {
            return &info;
        }
    }
    return nullptr;
}

// 20261119 ZJH 造实例
std::unique_ptr<ITool> ToolRegistry::create(const QString& strType, QString& strErr) const {
    const ToolTypeInfo* pInfo = find(strType);
    // 20261119 ZJH 不认识
    if (!pInfo) {
        strErr = QStringLiteral("本版本没有“%1”这种工具").arg(strType);
        return nullptr;
    }
    // 20261119 ZJH 登记了但本版本不可用
    if (!pInfo->bAvailable) {
        strErr =
            pInfo->strWhyOff.isEmpty() ? QStringLiteral("“%1”本版本还不能用").arg(pInfo->strName) : pInfo->strWhyOff;
        return nullptr;
    }
    return pInfo->fnCreate();
}

}  // namespace gw
