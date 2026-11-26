// 20261127 ZJH 延迟加载失败的守卫实现
#include "DelayLoadGuard.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace gw {

namespace {

// 20261127 ZJH 延迟加载辅助函数抛的异常码：VcppException(ERROR_SEVERITY_ERROR, 错误码)，见 delayimp.h
constexpr unsigned long s_nDelayModNotFound = 0xC06D007E;   // 20261127 ZJH ERROR_MOD_NOT_FOUND：找不到模块
constexpr unsigned long s_nDelayProcNotFound = 0xC06D007F;  // 20261127 ZJH ERROR_PROC_NOT_FOUND：模块里找不到函数

}  // namespace

bool isDelayLoadFailure(unsigned long nCode) {
    return nCode == s_nDelayModNotFound || nCode == s_nDelayProcNotFound;  // 20261127 ZJH 只认这两种
}

bool callCatchingDelayLoad(void (*pfnRun)(void*), void* pContext, unsigned long& nCode) {
    nCode = 0;  // 20261127 ZJH 先清掉：正常跑完时调用的人看到的是 0
#ifdef _WIN32
    // 20261127 ZJH 结构化异常：是延迟加载失败就接住，别的继续往外找（最后到崩溃记录）
    __try {
        pfnRun(pContext);  // 20261127 ZJH 真正要做的事
    } __except (isDelayLoadFailure(GetExceptionCode()) ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        nCode = GetExceptionCode();  // 20261127 ZJH 带回是哪一种
        return false;                // 20261127 ZJH 没跑完
    }
#else
    pfnRun(pContext);  // 20261127 ZJH 别的平台没有延迟加载这回事，直接调
#endif
    return true;  // 20261127 ZJH 正常跑完
}

}  // namespace gw
