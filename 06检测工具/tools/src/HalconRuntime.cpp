// 20261124 ZJH HALCON 运行时自检（docs/08 第 2 节）：HALCON 是延迟加载的，先用 LoadLibrary 看 halcon.dll、halconcpp.dll
// 在不在，在了再查版本、跑一个最小的算子看许可。任何一步不过，HALCON 工具都登记成不可用，再也不碰 HALCON（延迟加载的 DLL
// 找不到时一调就崩）；只查一次，结果缓存
// 20261127 ZJH 两处补强（待确认 260 ②④）：① 自检有时限——浮动许可查不到时 HALCON 会一直等，到时没回话就当用不了、
// 说清原因，不卡住开机和安装包最后一页；② 装的是别的版本、运行库里缺函数时，延迟加载报的是系统异常，接住说清，不崩
#include "gw/tools/Builtin.h"

#ifdef GW_HAVE_HALCON
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// 20261124 ZJH windows.h 之后再包含 HALCON
#include <halconcpp/HalconCpp.h>
#else
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>  // 20261127 ZJH 没带 HALCON 时也要 TerminateProcess 的声明（hardExitIfHalconProbeStuck 里用）
#endif
#endif

#include <QDir>
#include <QFileInfo>

#include <atomic>
#include <cstdio>
#include <exception>
#include <optional>

#include "DelayLoadGuard.h"
#include "HalconRoot.h"
#include "gw/core/Bounded.h"
#include "gw/core/Log.h"

namespace gw {

namespace {

// 20261124 ZJH 自检结果
struct HalconState {
    bool bOk = false;    // 20261124 ZJH 能用
    QString strWhy;      // 20261124 ZJH 不能用的原因
    QString strVersion;  // 20261124 ZJH HALCON 版本
};

constexpr int s_nProbeTimeoutDefaultMs = 30000;  // 20261127 ZJH 自检缺省最多等 30 秒（许可在的话一两秒就回）
// 20261127 ZJH 自检最多等多久（毫秒）；头一次自检之前可以用 setHalconProbeTimeoutMs 改
std::atomic<int> s_nProbeTimeoutMs{s_nProbeTimeoutDefaultMs};
// 20261127 ZJH 自检是不是到时没回话（那条线程还卡在 HALCON 里）；退出进程时要看它
std::atomic<bool> s_bProbeTimedOut{false};

#ifdef GW_HAVE_HALCON
// 20261127 ZJH 真正调 HALCON 的那几步：查版本、跑一个最小的算子。里面有 C++ 对象和 try / catch，
// 所以单独一个函数，由延迟加载守卫隔着调（守卫那个函数里不能有 C++ 对象）
// 参数: pContext - 指向要填的 HalconState
void probeHalconCalls(void* pContext) {
    auto* pState = static_cast<HalconState*>(pContext);  // 20261127 ZJH 结果填到这里
    try {
        HalconCpp::HTuple htVersion;                  // 20261124 ZJH 版本，例如 26.05
        HalconCpp::GetSystem("version", &htVersion);  // 20261127 ZJH 头一次真的调进 HALCON：缺函数时系统异常从这里出
        pState->strVersion = QString::fromWCharArray(htVersion.S().TextW());
        // 20261124 ZJH 版本不对：接口可能不一样，不用
        if (!pState->strVersion.startsWith(QStringLiteral("26.05"))) {
            pState->strWhy = QStringLiteral("HALCON 版本是 %1，要 26.05").arg(pState->strVersion);
            return;  // 20261127 ZJH 版本不对：不往下试算子
        }
        // 20261124 ZJH 跑一个最小的算子：许可不在、过期时这里抛
        HalconCpp::HImage hoImage;
        hoImage.GenImageConst("byte", 8, 8);
    } catch (const HalconCpp::HException& ex) {
        pState->strWhy = QStringLiteral("HALCON 用不了（多半是许可不在或过期）：%1（错误 %2）")
                             .arg(QString::fromWCharArray(ex.ErrorMessage().TextW()))
                             .arg(ex.ErrorCode());
        return;  // 20261127 ZJH 许可不过：用不了
    }
    pState->bOk = true;  // 20261127 ZJH 版本对、算子跑得动：能用
}
#endif

// 20261124 ZJH 查一次（可能一直不回来：见 state() 里的时限）
HalconState checkOnce() {
    HalconState state;
#ifndef GW_HAVE_HALCON
    state.strWhy = QStringLiteral("本版本编译时没带 HALCON");
    return state;
#else
    // 20261127 ZJH 这条线程里加载 DLL 出错不弹系统的对话框（halcon.dll、halconcpp.dll 版本混装时会弹“无法定位程序
    // 输入点”，没人点就一直卡着、还占着加载 DLL 的锁，别的线程加载 DLL 也跟着卡）；出错直接返回失败，下面说清
    DWORD nOldErrorMode = 0;  // 20261127 ZJH 原来的设置，不用还原：这条线程只做这一次自检
    SetThreadErrorMode(SEM_FAILCRITICALERRORS, &nOldErrorMode);
    // 20261124 ZJH DLL 在不在（找不到时延迟加载会直接崩，所以先用 LoadLibrary 试；加载上的常驻）
    for (const wchar_t* pszDll : {L"halcon.dll", L"halconcpp.dll"}) {
        if (!LoadLibraryW(pszDll)) {
            const DWORD nErr = GetLastError();
            state.strWhy = QStringLiteral("没装 HALCON 运行时（找不到 %1，错误 %2）：要装 HALCON 26.05 运行时")
                               .arg(QString::fromWCharArray(pszDll))
                               .arg(nErr);
            return state;
        }
    }
    unsigned long nCode = 0;  // 20261127 ZJH 延迟加载失败时的系统异常码
    // 20261127 ZJH DLL 在、但不是我们编译时用的那一版（缺函数）：延迟加载在头一次调用时报系统异常，接住说清。
    // 这种异常不走 C++ 的栈展开，probeHalconCalls 里的临时对象不会析构——只在这一次自检里漏一点，之后不再碰 HALCON
    if (!callCatchingDelayLoad(&probeHalconCalls, &state, nCode)) {
        state.bOk = false;  // 20261127 ZJH 半路出的异常：不管填到哪一步，都算用不了
        state.strWhy =
            QStringLiteral("装的 HALCON 运行时不是 26.05（运行库里缺要用的函数，错误 0x%1）：要装 HALCON 26.05 运行时")
                .arg(nCode, 8, 16, QLatin1Char('0'));
    }
    return state;
#endif
}

#ifdef GW_HAVE_HALCON
// 20261127 ZJH HALCON 异常写成一句话：原文加错误号
QString halconErrorText(const HalconCpp::HException& ex) {
    return QStringLiteral("%1（错误 %2）").arg(QString::fromWCharArray(ex.ErrorMessage().TextW())).arg(ex.ErrorCode());
}

// 20261127 ZJH 查字库和深度学习设备（在限时的线程里跑；HALCON 本身已经查过能用）
HalconExtras probeExtras() {
    HalconExtras extras;
    // 20261127 ZJH 字库：照字符识别工具的读法读一个最常用的自带字库，读得到就算在
    try {
        const HalconCpp::HTextModel hoModel(HalconCpp::HTuple("auto"),
                                            HalconCpp::HTuple("Industrial_0-9A-Z_NoRej.omc"));
        extras.bOcrFonts = true;  // 20261127 ZJH 读到了
    } catch (const HalconCpp::HException& ex) {
        extras.strOcrWhy = halconErrorText(ex);  // 20261127 ZJH 读不到：多半是没装完整的 HALCON（没有 ocr 目录）
    }
    // 20261127 ZJH 深度学习：照深度学习工具的问法问 CPU 设备；问不到就是深度学习库没装全或没有授权
    try {
        HalconCpp::HTuple htCpus;  // 20261127 ZJH 认到的 CPU 设备
        HalconCpp::QueryAvailableDlDevices(HalconCpp::HTuple("runtime"), HalconCpp::HTuple("cpu"), &htCpus);
        extras.bDlCpu = htCpus.Length() > 0;
        if (!extras.bDlCpu) {
            extras.strDlWhy = QStringLiteral("认不到 CPU 设备（深度学习库没装全，或没有深度学习授权）");
        }
    } catch (const HalconCpp::HException& ex) {
        extras.strDlWhy = halconErrorText(ex);
    }
    // 20261127 ZJH Deep OCR 用的预训练模型在 HALCONROOT 的 dl 目录下（检测、识别各一个）：两个文件都在才算有
    const QString strHalconRoot = qEnvironmentVariable("HALCONROOT");  // 20261127 ZJH 机器上的，或者上面指过去的
    if (strHalconRoot.isEmpty()) {
        extras.strDeepOcrWhy = extras.strAiLineWhy = extras.strAiMatchWhy =
            QStringLiteral("这台机器没装 HALCON（没有 HALCONROOT），程序旁边也没带");
    } else {
        const QDir dirDl(QDir(strHalconRoot).filePath(QStringLiteral("dl")));  // 20261127 ZJH 预训练模型的目录
        extras.bDeepOcr = QFileInfo(dirDl.filePath(QStringLiteral("pretrained_deep_ocr_detection.hdl"))).isFile() &&
                          QFileInfo(dirDl.filePath(QStringLiteral("pretrained_deep_ocr_recognition.hdl"))).isFile();
        if (!extras.bDeepOcr) {
            extras.strDeepOcrWhy =
                QStringLiteral("%1 下没有 pretrained_deep_ocr_detection.hdl、pretrained_deep_ocr_recognition.hdl")
                    .arg(QDir::toNativeSeparators(dirDl.path()));
        }
        // 20261127 ZJH 「AI 找线」的通用边缘模型、「AI 匹配」粗定位要的模型，同样是 dl 目录下 HALCON 自带的文件
        extras.bAiLine = QFileInfo(dirDl.filePath(QStringLiteral("pretrained_dl_edge_extractor.hdl"))).isFile();
        if (!extras.bAiLine) {
            extras.strAiLineWhy = QStringLiteral("%1 下没有 pretrained_dl_edge_extractor.hdl")
                                      .arg(QDir::toNativeSeparators(dirDl.path()));
        }
        extras.bAiMatch = QFileInfo(dirDl.filePath(QStringLiteral("pretrained_dl_classifier_resnet50.hdl"))).isFile();
        if (!extras.bAiMatch) {
            extras.strAiMatchWhy = QStringLiteral("%1 下没有 pretrained_dl_classifier_resnet50.hdl")
                                       .arg(QDir::toNativeSeparators(dirDl.path()));
        }
    }
    // 20261127 ZJH GPU 单独问：问不到（没有显卡、驱动不对）不算深度学习用不了，只是没有 GPU
    try {
        HalconCpp::HTuple htGpus;  // 20261127 ZJH 认到的 GPU 设备
        HalconCpp::QueryAvailableDlDevices(HalconCpp::HTuple("runtime"), HalconCpp::HTuple("gpu"), &htGpus);
        extras.nDlGpus = static_cast<int>(htGpus.Length());
    } catch (const HalconCpp::HException&) {
        extras.nDlGpus = 0;  // 20261127 ZJH 当没有
    }
    return extras;
}
#endif

// 20261127 ZJH 等了多久，写给人看：整秒写“N 秒”，不到一秒写“N 毫秒”
QString waitedText(int nTimeoutMs) {
    return nTimeoutMs >= 1000 ? QStringLiteral("%1 秒").arg(nTimeoutMs / 1000)
                              : QStringLiteral("%1 毫秒").arg(nTimeoutMs);
}

const HalconState& state() {
    static const HalconState s_state = [] {
        const int nTimeoutMs = s_nProbeTimeoutMs.load();  // 20261127 ZJH 这次自检最多等多久
        // 20261127 ZJH 发布文件夹里带了 HALCON 的字库和预训练模型、这台机器又没装 HALCON：把 HALCONROOT 指过去。
        // 要赶在 halcon.dll 加载之前（下面那条线程里才加载）
        if (const QString strBundledRoot = applyBundledHalconRoot(); !strBundledRoot.isEmpty()) {
            qCInfo(lcCore).noquote() << "这台机器没设 HALCONROOT，用程序旁边带的 HALCON 字库和模型：" << strBundledRoot;
        }
        HalconState stateNew;
        std::optional<HalconState> optState;  // 20261127 ZJH 自检查到的；到时没回话为空
        bool bStarted = true;                 // 20261127 ZJH 自检的线程起没起来
        // 20261127 ZJH 自检放到另一条线程里做、限时等（硬规则 8）：许可查不到时 HALCON 自己不返回。
        // 线程起不来（系统资源不够）会抛异常：接住当用不了，不能让它从这里穿出去把开机弄崩
        try {
            optState = runBounded<HalconState>(&checkOnce, nTimeoutMs);
        } catch (const std::exception& ex) {
            bStarted = false;
            stateNew.strWhy = QStringLiteral("HALCON 自检没做成（%1）。检测工具先不能用，重新打开观微再试")
                                  .arg(QString::fromLocal8Bit(ex.what()));
        }
        if (bStarted && optState) {
            stateNew = *optState;  // 20261127 ZJH 按时回话了：用它查到的
        } else if (bStarted) {
            // 20261127 ZJH 到时没回话：当用不了。那条线程还卡在 HALCON 里，记下来，退出进程时要绕开它
            s_bProbeTimedOut = true;
            stateNew.strWhy = QStringLiteral(
                                  "HALCON 自检等了 %1没回应（多半是许可查不到：浮动许可的服务器连不上，"
                                  "或者加密狗没插好）。检测工具先不能用，查好许可后重新打开观微")
                                  .arg(waitedText(nTimeoutMs));
        }
        if (stateNew.bOk) {
            qCInfo(lcCore).noquote() << "HALCON" << stateNew.strVersion << "可用";
        } else {
            qCWarning(lcCore).noquote() << "HALCON 用不了：" << stateNew.strWhy;
        }
        return stateNew;
    }();
    return s_state;
}

}  // namespace

bool halconRuntimeOk(QString& strWhy) {
    strWhy = state().strWhy;
    return state().bOk;
}

QString halconRuntimeVersion() {
    return state().strVersion;
}

HalconExtras halconExtras() {
    static const HalconExtras s_extras = [] {
        HalconExtras extras;
        // 20261127 ZJH HALCON 本身用不了：不查（查也查不了），两样都算没有
        if (!state().bOk) {
            extras.strOcrWhy = extras.strDlWhy = extras.strDeepOcrWhy = extras.strAiLineWhy = extras.strAiMatchWhy =
                QStringLiteral("HALCON 用不了，没查");
            return extras;
        }
#ifdef GW_HAVE_HALCON
        const int nTimeoutMs = s_nProbeTimeoutMs.load();  // 20261127 ZJH 时限和 HALCON 自检用同一个
        // 20261127 ZJH 同样另开线程限时等：问深度学习设备要加载显卡的库，万一不回话不能卡住自检
        try {
            if (const std::optional<HalconExtras> optExtras = runBounded<HalconExtras>(&probeExtras, nTimeoutMs)) {
                extras = *optExtras;  // 20261127 ZJH 按时回话了
            } else {
                s_bProbeTimedOut = true;  // 20261127 ZJH 那条线程还卡在 HALCON 里：退出进程时要绕开它
                extras.strOcrWhy = extras.strDlWhy = extras.strDeepOcrWhy = extras.strAiLineWhy = extras.strAiMatchWhy =
                    QStringLiteral("等了 %1没回应").arg(waitedText(nTimeoutMs));
            }
        } catch (const std::exception& ex) {
            // 20261127 ZJH 线程起不来：当没查成，说清
            extras.strOcrWhy = extras.strDlWhy = extras.strDeepOcrWhy = extras.strAiLineWhy = extras.strAiMatchWhy =
                QStringLiteral("没查成（%1）").arg(QString::fromLocal8Bit(ex.what()));
        }
#endif
        return extras;
    }();
    return s_extras;
}

void setHalconProbeTimeoutMs(int nTimeoutMs) {
    // 20261127 ZJH 只收正数；0 和负数不改（“不等”没有意义：那样 HALCON 永远算用不了）
    if (nTimeoutMs > 0) {
        s_nProbeTimeoutMs = nTimeoutMs;
    }
}

int halconProbeTimeoutMs() {
    return s_nProbeTimeoutMs.load();  // 20261127 ZJH 只读，不会触发自检
}

bool halconProbeTimedOut() {
    return s_bProbeTimedOut.load();  // 20261127 ZJH 只读记号，不会触发自检
}

void hardExitIfHalconProbeStuck(int nExitCode) {
    // 20261127 ZJH 自检按时回话了（或者根本没查过）：什么也不做，照常退出
    if (!s_bProbeTimedOut.load()) {
        return;
    }
#ifdef _WIN32
    std::fflush(nullptr);  // 20261127 ZJH 标准输出、标准错误里还没写出去的先写出去
    // 20261127 ZJH 直接结束进程，不走正常的收尾：正常收尾要卸载 DLL，卡在 HALCON 里的那条线程手里可能拿着
    // HALCON 的锁，卸载时会一直等——那样进程退不掉，安装包最后一页也就一直等着
    TerminateProcess(GetCurrentProcess(), static_cast<UINT>(nExitCode));
#else
    (void)nExitCode;  // 20261127 ZJH 别的平台没有这个毛病，照常退出
#endif
}

}  // namespace gw
