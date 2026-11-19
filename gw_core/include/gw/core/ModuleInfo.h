// 20261119 ZJH gw_core 模块信息
#pragma once

#include "gw/core/GwCoreExport.h"

namespace gw::core {

// 20261119 ZJH 返回本模块名，供骨架冒烟测试确认 DLL 能被链接和调用
GW_CORE_EXPORT const char* moduleName();

}  // namespace gw::core
