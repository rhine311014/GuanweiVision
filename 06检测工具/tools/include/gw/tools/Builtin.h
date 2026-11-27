// 20261119 ZJH 内置工具登记：把本版本的全部工具类型登记到注册表
// 已实现的可用；首版清单里本期还没做的也登记，标为不可用（工具库里标灰、不可点）
#pragma once

#include <QString>

#include "gw/core/ToolRegistry.h"

namespace gw {

// 20261119 ZJH 登记全部内置工具；失败返回 false（类型重复）
// bTestTools：把测试用的假工具（按参数返回状态和耗时）也登记进来。正式程序不带；
//             方案里有没登记的工具类型时，执行器会明确报失败，不会当成功
bool registerBuiltinTools(ToolRegistry& registry, QString& strErr, bool bTestTools = false);

// 20261119 ZJH 本次构建是否带 HALCON（没有 HALCON 时 HALCON 工具不可用）
bool toolsHaveHalcon();

// 20261124 ZJH 本机 HALCON 能不能用：运行时 DLL 在、版本是 26.05、许可在（只查一次）；不能用时填原因。
// 不能用时 registerBuiltinTools 把 HALCON 工具登记成不可用，程序照样能开（docs/08 第 2 节）
bool halconRuntimeOk(QString& strWhy);
// 20261124 ZJH 查到的 HALCON 版本（DLL 不在时为空）
QString halconRuntimeVersion();

// 20261127 ZJH HALCON 自检有时限（待确认 260 ②，硬规则 8）：浮动许可查不到时 HALCON 会一直等，到时没回话就当用不了。
// 缺省最多等 30 秒；要改得在头一次自检（halconRuntimeOk、registerBuiltinTools）之前调，之后调不起作用。
// 参数: nTimeoutMs - 最多等多少毫秒；0 和负数不改
void setHalconProbeTimeoutMs(int nTimeoutMs);
// 20261127 ZJH 现在的时限（毫秒）：启动画面等自检时把“最多等多久”写给人看
int halconProbeTimeoutMs();
// 20261127 ZJH 自检是不是到时没回话（只读记号，不触发自检）
bool halconProbeTimedOut();
// 20261127 ZJH 进程要退出时调：自检到时没回话的话，那条线程还卡在 HALCON 里，正常收尾（卸载 DLL）可能被它卡住，
// 这时直接结束进程、退出码用 nExitCode，不再返回；自检正常的话什么也不做、立刻返回。
// 调之前自己该存的先存好（文件关掉、日志写完）
void hardExitIfHalconProbeStuck(int nExitCode);

// 20261127 ZJH HALCON 本身能用以后，还有两样“用到才知道缺”的东西：安装包里只带 halcon.dll、halconcpp.dll 而机器上
// 没装完整的 HALCON 运行时的时候可能没有。自检时一并查出来写清，不等到现场加了工具才发现
struct HalconExtras {
    bool bOcrFonts = false;  // 20261127 ZJH 字符识别的自带字库读得到（HALCON 安装目录 ocr 下的 .omc）
    QString strOcrWhy;       // 20261127 ZJH 读不到的原因
    bool bDlCpu = false;     // 20261127 ZJH HALCON 深度学习认得到 CPU 设备（hdl 模型包至少能在 CPU 上跑）
    int nDlGpus = 0;         // 20261127 ZJH HALCON 深度学习认到几个 GPU
    QString strDlWhy;        // 20261127 ZJH 深度学习用不了的原因
    bool bDeepOcr = false;   // 20261127 ZJH Deep OCR 的预训练模型在（HALCONROOT 的 dl 目录下那两个 .hdl）
    QString strDeepOcrWhy;   // 20261127 ZJH 不在的原因
    bool bAiLine = false;    // 20261127 ZJH 「AI 找线」用的自带边缘模型在（dl 目录下 pretrained_dl_edge_extractor.hdl）
    QString strAiLineWhy;    // 20261127 ZJH 不在的原因
    bool bAiMatch = false;   // 20261127 ZJH 「AI 匹配」要的模型在（dl 目录下 pretrained_dl_classifier_resnet50.hdl）
    QString strAiMatchWhy;   // 20261127 ZJH 不在的原因
};
// 20261127 ZJH 查这两样（只查一次、有时限，时限和 HALCON 自检一样）；HALCON 本身用不了时不查，两样都算没有。
// 会去读一个字库、问一遍深度学习设备，要几百毫秒：只在自检（gw-cli check）里调，开机不调
HalconExtras halconExtras();

}  // namespace gw
