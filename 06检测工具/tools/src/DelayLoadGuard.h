// 20261127 ZJH 延迟加载失败的守卫（待确认 260 ④）。HALCON、ONNX Runtime 是延迟加载的 DLL：头一次调到某个函数时才去
// 找模块、找函数。装的是别的版本、DLL 里缺这个函数时，延迟加载报的是系统异常（不是 C++ 异常），try / catch 接不住，
// 程序直接崩。这里只接“找不到模块、找不到函数”这两种，让调用的人能说清原因；别的系统异常（访问违例等真的崩）
// 不接，照旧留给崩溃记录（硬规则 8：失败不能报成成功，也不能把真的崩吞掉）
#pragma once

namespace gw {

// 20261127 ZJH 这个系统异常码是不是“延迟加载找不到模块 / 找不到函数”
// 参数: nCode - 系统异常码（GetExceptionCode 的值）
// 返回: 是这两种之一返回 true
bool isDelayLoadFailure(unsigned long nCode);

// 20261127 ZJH 调 pfnRun(pContext)，接住延迟加载失败
// 参数: pfnRun - 要调的函数（里面可以有 C++ 对象和 try / catch；本函数自己不能有，所以用函数指针隔开）；
//       pContext - 原样传给 pfnRun；nCode - 接住时带回异常码，正常跑完清 0
// 返回: 正常跑完 true；延迟加载失败 false
bool callCatchingDelayLoad(void (*pfnRun)(void*), void* pContext, unsigned long& nCode);

}  // namespace gw
