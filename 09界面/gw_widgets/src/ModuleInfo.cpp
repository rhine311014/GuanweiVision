// 20261119 ZJH gw_widgets 模块占位实现
#include "gw/widgets/ModuleInfo.h"

// 20261119 ZJH 本模块日志分类定义
Q_LOGGING_CATEGORY(lcWidgets, "gw.widgets")

namespace gw::widgets {

// 20261119 ZJH 返回模块名常量字符串
const char* moduleName() {
    return "gw_widgets";  // 20261119 ZJH 静态字符串，调用方无需释放
}

}  // namespace gw::widgets
