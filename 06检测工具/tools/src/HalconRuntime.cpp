// 20261124 ZJH HALCON 运行时自检（docs/08 第 2 节）：HALCON 是延迟加载的，先用 LoadLibrary 看 halcon.dll、halconcpp.dll
// 在不在，在了再查版本、跑一个最小的算子看许可。任何一步不过，HALCON 工具都登记成不可用，再也不碰 HALCON（延迟加载的 DLL
// 找不到时一调就崩）；只查一次，结果缓存
#include "gw/tools/Builtin.h"

#ifdef GW_HAVE_HALCON
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// 20261124 ZJH windows.h 之后再包含 HALCON
#include <halconcpp/HalconCpp.h>
#endif

#include "gw/core/Log.h"

namespace gw {

namespace {

// 20261124 ZJH 自检结果
struct HalconState {
    bool bOk = false;    // 20261124 ZJH 能用
    QString strWhy;      // 20261124 ZJH 不能用的原因
    QString strVersion;  // 20261124 ZJH HALCON 版本
};

// 20261124 ZJH 查一次
HalconState checkOnce() {
    HalconState state;
#ifndef GW_HAVE_HALCON
    state.strWhy = QStringLiteral("本版本编译时没带 HALCON");
    return state;
#else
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
    try {
        HalconCpp::HTuple htVersion;  // 20261124 ZJH 版本，例如 26.05
        HalconCpp::GetSystem("version", &htVersion);
        state.strVersion = QString::fromWCharArray(htVersion.S().TextW());
        // 20261124 ZJH 版本不对：接口可能不一样，不用
        if (!state.strVersion.startsWith(QStringLiteral("26.05"))) {
            state.strWhy = QStringLiteral("HALCON 版本是 %1，要 26.05").arg(state.strVersion);
            return state;
        }
        // 20261124 ZJH 跑一个最小的算子：许可不在、过期时这里抛
        HalconCpp::HImage hoImage;
        hoImage.GenImageConst("byte", 8, 8);
    } catch (const HalconCpp::HException& ex) {
        state.strWhy = QStringLiteral("HALCON 用不了（多半是许可不在或过期）：%1（错误 %2）")
                           .arg(QString::fromWCharArray(ex.ErrorMessage().TextW()))
                           .arg(ex.ErrorCode());
        return state;
    }
    state.bOk = true;
    return state;
#endif
}

const HalconState& state() {
    static const HalconState s_state = [] {
        HalconState stateNew = checkOnce();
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

}  // namespace gw
