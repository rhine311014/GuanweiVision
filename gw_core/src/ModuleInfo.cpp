// 20261119 ZJH gw_core 模块信息实现
#include "gw/core/ModuleInfo.h"

namespace gw::core {

// 20261119 ZJH 返回模块名常量字符串
const char* moduleName() {
    return "gw_core";  // 20261119 ZJH 静态字符串，调用方无需释放
}

}  // namespace gw::core
