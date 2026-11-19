// 20261119 ZJH gw_units_halcon 模块占位实现
#include "gw/units_halcon/ModuleInfo.h"

namespace gw::units_halcon {

// 20261119 ZJH 返回模块名常量字符串
const char* moduleName() {
    return "gw_units_halcon";  // 20261119 ZJH 静态字符串，调用方无需释放
}

}  // namespace gw::units_halcon
