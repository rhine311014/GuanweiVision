// 20261119 ZJH 内置工具登记：把本版本的全部工具类型登记到注册表
// 已实现的可用；首版清单里本期还没做的也登记，标为不可用（工具库里标灰、不可点）
#pragma once

#include <QString>

#include "gw/core/ToolRegistry.h"

namespace gw {

// 20261119 ZJH 登记全部内置工具；失败返回 false（类型重复）
// bTestTools：把测试用的假工具（按参数返回状态和耗时）也登记进来。正式程序不带；
//             方案里有没登记的工具类型时，执行器会明确报失败，不会当成功
bool registerBuiltinTools(ToolRegistry& registry, QString& strErr, bool bTestTools = false);

// 20261119 ZJH 本次构建是否带 HALCON（没有 HALCON 时 HALCON 工具不可用）
bool toolsHaveHalcon();

}  // namespace gw
