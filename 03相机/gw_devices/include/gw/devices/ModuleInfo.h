// 20261119 ZJH gw_devices 模块占位头文件：工程骨架阶段只提供模块名，用于验证工程能编译链接
#pragma once

#include <QLoggingCategory>

// 20261119 ZJH 本模块日志分类 "gw.devices"，经 gw_core 安装的统一处理器输出
Q_DECLARE_LOGGING_CATEGORY(lcDevices)

namespace gw::devices {

// 20261119 ZJH 返回本模块名，供骨架冒烟测试确认链接正确
const char* moduleName();

}  // namespace gw::devices
