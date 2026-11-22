// 20261119 ZJH 进程资源统计：P0 验收要看跑 1000 拍内存不涨
#pragma once

#include <QtGlobal>

namespace gw {

// 20261119 ZJH 进程私有内存字节数（Windows 为 PrivateUsage）；取不到返回 0
qint64 processPrivateBytes();
// 20261122 ZJH 进程里所有堆上还在用的字节数（逐块走一遍堆，只数占用的块）；取不到返回 0。
// 和私有内存的区别：堆为了下次分配留着的空段不算。P0 验收量“内存不涨”用它：图片解码要临时分配约 0.5 MB，
// 堆有时留着这一段、有时还掉，私有内存在 8 MB 的进程里跟着来回跳 7%，看不出涨没涨
qint64 processHeapInUseBytes();

}  // namespace gw
