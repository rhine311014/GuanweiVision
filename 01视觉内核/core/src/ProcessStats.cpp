// 20261119 ZJH 进程资源统计实现
#include "gw/core/ProcessStats.h"

// 20261119 ZJH Windows 用 psapi
#ifdef Q_OS_WIN
#include <windows.h>
// 20261119 ZJH windows.h 之后再包含 psapi.h
#include <psapi.h>
#endif

namespace gw {

// 20261119 ZJH 进程私有内存
qint64 processPrivateBytes() {
#ifdef Q_OS_WIN
    PROCESS_MEMORY_COUNTERS_EX counters{};  // 20261119 ZJH 带 PrivateUsage 的版本
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                             sizeof(counters))) {
        return static_cast<qint64>(counters.PrivateUsage);
    }
#endif
    return 0;  // 20261119 ZJH 取不到
}

}  // namespace gw
