// 20261127 ZJH 发布文件夹里带的 HALCON 字库和预训练模型（用户 2026-11-27 定：字库和深度学习库也放进发布文件夹）。
// HALCON 按环境变量 HALCONROOT 找 ocr 目录下的自带字库、dl 目录下的预训练模型。没装 HALCON 的机器上没有这个变量，
// 所以发布文件夹里放一份 <程序所在文件夹>/halcon/（里面是 ocr、dl），开机查 HALCON 之前把 HALCONROOT 指过去。
// 机器上装了 HALCON（HALCONROOT 已经有值）时不动：许可文件、字库都用机器自己那一份
#pragma once

#include <QString>

namespace gw {

// 20261127 ZJH 该不该用程序旁边带的那份、用的话是哪个文件夹
// 参数: strEnvRoot - 现在环境变量 HALCONROOT 的值（没设为空）；strModuleDir - 程序（或接口库）所在的文件夹
// 返回: 要设成的 HALCONROOT（本机写法的绝对路径）；不该设时为空
QString pickBundledHalconRoot(const QString& strEnvRoot, const QString& strModuleDir);

// 20261127 ZJH 照上面的规则把这个进程的 HALCONROOT 设好；要在 halcon.dll 加载之前调（它加载时读一遍环境变量）
// 返回: 设成了哪个文件夹；没设为空
QString applyBundledHalconRoot();

}  // namespace gw
