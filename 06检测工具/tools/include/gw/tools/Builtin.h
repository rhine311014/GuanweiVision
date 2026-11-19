// 20261119 ZJH 内置工具登记：把本版本的全部工具类型登记到注册表
// 已实现的可用；首版清单里本期还没做的也登记，标为不可用（工具库里标灰、不可点）
#pragma once

#include <QString>

#include "gw/core/ToolRegistry.h"

namespace gw {

// 20261119 ZJH 登记全部内置工具；失败返回 false（类型重复）
bool registerBuiltinTools(ToolRegistry& registry, QString& strErr);

// 20261119 ZJH 本次构建是否带 HALCON（没有 HALCON 时 HALCON 工具不可用）
bool toolsHaveHalcon();

}  // namespace gw
