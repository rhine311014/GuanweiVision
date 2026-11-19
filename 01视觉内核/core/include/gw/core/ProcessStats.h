// 20261119 ZJH 进程资源统计：P0 验收要看跑 1000 拍内存不涨
#pragma once

#include <QtGlobal>

namespace gw {

// 20261119 ZJH 进程私有内存字节数（Windows 为 PrivateUsage）；取不到返回 0
qint64 processPrivateBytes();

}  // namespace gw
