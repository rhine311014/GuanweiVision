// 20261119 ZJH 进程资源统计实现
#include "gw/core/ProcessStats.h"

// 20261119 ZJH Windows 用 psapi
#ifdef Q_OS_WIN
#include <windows.h>
// 20261119 ZJH windows.h 之后再包含 psapi.h
#include <psapi.h>
#include <vector>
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

// 20261122 ZJH 各堆上占用的字节数
qint64 processHeapInUseBytes() {
#ifdef Q_OS_WIN
    const DWORD nCount = GetProcessHeaps(0, nullptr);
    std::vector<HANDLE> vecHeaps(nCount + 8);  // 20261122 ZJH 多留几个位置：两次调用之间可能新建了堆
    const DWORD nGot = GetProcessHeaps(static_cast<DWORD>(vecHeaps.size()), vecHeaps.data());
    qint64 nBusy = 0;
    for (DWORD i = 0; i < nGot && i < vecHeaps.size(); ++i) {
        // 20261122 ZJH 走一遍这个堆：锁住免得别的线程同时改，只数占用的块
        if (!HeapLock(vecHeaps[i])) {
            continue;
        }
        PROCESS_HEAP_ENTRY entry{};
        while (HeapWalk(vecHeaps[i], &entry)) {
            if (entry.wFlags & PROCESS_HEAP_ENTRY_BUSY) {
                nBusy += static_cast<qint64>(entry.cbData);
            }
        }
        HeapUnlock(vecHeaps[i]);
    }
    return nBusy;
#else
    return 0;  // 20261122 ZJH 取不到
#endif
}

}  // namespace gw
