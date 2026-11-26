// 20261127 ZJH 延迟加载失败的守卫（待确认 260 ④）：HALCON 是延迟加载的，装的是别的版本、DLL 里缺函数时，
// 头一次调用报的是系统异常（不是 C++ 异常），catch 接不住，程序直接崩。守卫只接“延迟加载找不到模块 / 找不到函数”
// 这两种，别的系统异常（真的崩）不接，照旧留给崩溃记录
#include <QtTest>

#include <windows.h>

#include "../../06检测工具/tools/src/DelayLoadGuard.h"

using namespace gw;

namespace {

// 20261127 ZJH 延迟加载报错时的异常码（和 delayimp.h 的 VcppException(ERROR_SEVERITY_ERROR, ...) 一样）
constexpr unsigned long s_nModNotFound = 0xC06D007E;   // 20261127 ZJH 找不到模块
constexpr unsigned long s_nProcNotFound = 0xC06D007F;  // 20261127 ZJH 模块里找不到函数

// 20261127 ZJH 被守卫调用的函数：pContext 指向一个 unsigned long，非 0 就抛这个码的系统异常，0 就把它改成 1 表示跑到了
void raiseOrMark(void* pContext) {
    auto* pCode = static_cast<unsigned long*>(pContext);
    if (*pCode != 0) {
        RaiseException(*pCode, 0, 0, nullptr);
    }
    *pCode = 1;
}

}  // namespace

class TstDelayLoadGuard : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261127 ZJH 正常跑完：返回 true，函数确实跑到了
    void passesNormal() {
        unsigned long nArg = 0;    // 20261127 ZJH 0 = 不抛
        unsigned long nCode = 99;  // 20261127 ZJH 守卫填的异常码，没异常时清 0
        QVERIFY(callCatchingDelayLoad(&raiseOrMark, &nArg, nCode));
        QCOMPARE(nArg, 1UL);
        QCOMPARE(nCode, 0UL);
    }

    // 20261127 ZJH 找不到函数、找不到模块：接住，返回 false，带回异常码
    void catchesDelayLoadFailures() {
        for (unsigned long nRaise : {s_nProcNotFound, s_nModNotFound}) {
            unsigned long nArg = nRaise;
            unsigned long nCode = 0;
            QVERIFY(!callCatchingDelayLoad(&raiseOrMark, &nArg, nCode));
            QCOMPARE(nCode, nRaise);
        }
    }

    // 20261127 ZJH 只认这两种：别的系统异常（比如访问违例）不归它管
    void onlyDelayLoadCodes() {
        QVERIFY(isDelayLoadFailure(s_nProcNotFound));
        QVERIFY(isDelayLoadFailure(s_nModNotFound));
        QVERIFY(!isDelayLoadFailure(EXCEPTION_ACCESS_VIOLATION));
        QVERIFY(!isDelayLoadFailure(EXCEPTION_INT_DIVIDE_BY_ZERO));
        QVERIFY(!isDelayLoadFailure(0));
    }
};

QTEST_GUILESS_MAIN(TstDelayLoadGuard)
#include "tst_delayload_guard.moc"
