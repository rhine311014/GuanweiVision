// 20261119 ZJH HALCON 异常守卫：工具内不许把异常抛到外面，HALCON 异常一律接住转成 −107，原文进日志
#pragma once

#include "gw/core/Tool.h"

namespace gw {

// 20261119 ZJH 把 HALCON 异常的原文记日志并转成 −107 结果（实现在 HalconGuard.cpp，有 HALCON 时才会被调用）
ToolResult halconFailure(const char* pOperator, const QString& strMessage, long nCode);

// 20261119 ZJH 测试用：抛一个 HALCON 异常（没有 HALCON 时抛标准异常）
[[noreturn]] void throwHalconForTest();

}  // namespace gw

#ifdef GW_HAVE_HALCON
#include <halconcpp/HalconCpp.h>

namespace gw {

// 20261119 ZJH 在守卫里跑：HALCON 异常 -> −107
template <typename Fn>
ToolResult guardedHalcon(Fn&& fnRun) {
    try {
        return fnRun();
    } catch (const HalconCpp::HException& ex) {
        return halconFailure(ex.ProcName().TextA(), QString::fromWCharArray(ex.ErrorMessage().TextW()), ex.ErrorCode());
    }
}

}  // namespace gw
#else
namespace gw {

// 20261119 ZJH 没有 HALCON：直接跑
template <typename Fn>
ToolResult guardedHalcon(Fn&& fnRun) {
    return fnRun();
}

}  // namespace gw
#endif
