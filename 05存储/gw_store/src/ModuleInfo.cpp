// 20261119 ZJH gw_store 模块占位实现
#include "gw/store/ModuleInfo.h"

// 20261119 ZJH 本模块日志分类定义
Q_LOGGING_CATEGORY(lcStore, "gw.store")

namespace gw::store {

// 20261119 ZJH 返回模块名常量字符串
const char* moduleName() {
    return "gw_store";  // 20261119 ZJH 静态字符串，调用方无需释放
}

}  // namespace gw::store
