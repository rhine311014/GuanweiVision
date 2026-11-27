// 20261127 ZJH 训练期间把本进程优先级提到“高”，见头文件
#include "TimingPriority.h"

#include <mutex>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "gw/core/Log.h"

namespace gw {

namespace {

std::mutex s_mutex;      // 20261127 ZJH 护着下面四个
int s_nUsers = 0;        // 20261127 ZJH 现在有几个 TimingPriority 活着
bool s_bRaised = false;  // 20261127 ZJH 是不是我们提上去的（本来就高的不算，走的时候不动）
DWORD s_dwSaved = 0;     // 20261127 ZJH 提之前的优先级，走的时候改回它
int s_nUses = 0;         // 20261127 ZJH 一共用过几次（用例看）

// 20261127 ZJH 这个优先级是不是已经不低于“高”
bool isHighOrAbove(DWORD dwClass) {
    return dwClass == HIGH_PRIORITY_CLASS || dwClass == REALTIME_PRIORITY_CLASS;
}

}  // namespace

TimingPriority::TimingPriority() {
    const std::lock_guard<std::mutex> lock(s_mutex);
    ++s_nUses;
    // 20261127 ZJH 已经有人提过了：只记个数
    if (s_nUsers++ > 0) {
        return;
    }
    const HANDLE hProcess = GetCurrentProcess();     // 20261127 ZJH 本进程（伪句柄，不用关）
    const DWORD dwNow = GetPriorityClass(hProcess);  // 20261127 ZJH 现在的优先级；0 = 没拿到
    // 20261127 ZJH 没拿到（不知道该改回什么）、或者本来就不低于“高”：不动
    if (dwNow == 0 || isHighOrAbove(dwNow)) {
        return;
    }
    // 20261127 ZJH 提不上去不算错：照常训练，只是机器忙时量的用时不稳
    if (!SetPriorityClass(hProcess, HIGH_PRIORITY_CLASS)) {
        qCWarning(lcCore) << "训练时提不了本进程的优先级（错误" << GetLastError() << "），机器忙时量的用时会偏大";
        return;
    }
    s_dwSaved = dwNow;
    s_bRaised = true;
}

TimingPriority::~TimingPriority() {
    const std::lock_guard<std::mutex> lock(s_mutex);
    // 20261127 ZJH 还有别人在用、或者不是我们提的：不动
    if (--s_nUsers > 0 || !s_bRaised) {
        return;
    }
    s_bRaised = false;
    const HANDLE hProcess = GetCurrentProcess();
    // 20261127 ZJH 中间被别人改成了别的（不是我们提的“高”了）：听别人的，不改回去
    if (GetPriorityClass(hProcess) != HIGH_PRIORITY_CLASS) {
        return;
    }
    SetPriorityClass(hProcess, s_dwSaved);
}

int TimingPriority::uses() {
    const std::lock_guard<std::mutex> lock(s_mutex);
    return s_nUses;
}

bool TimingPriority::active() {
    return isHighOrAbove(GetPriorityClass(GetCurrentProcess()));
}

}  // namespace gw
