// 20261128 ZJH UVW 平台解算（docs/20 第 2 节）：用户 2026-11-28 定 UVW 的三根轴由视觉算，PLC 只管走轴。
// 视觉内部照旧按 X、Y、θ 算对位（docs/17），只在进出 PLC 时换：读进来的 U、V、W → 位姿；回出去的位姿 → U、V、W。
//
// 平台坐标同 docs/17：方向 = 平台 X、Y 轴，原点 = 平台零位（U = V = W = 0）时的旋转中心，mm；θ 从 X 轴转向 Y 轴为正，度。
// 第 i 根轴：支点 a_i（零位时的平台坐标）、驱动方向 d_i（单位向量）。平台在位姿 (X, Y, θ) 时轴值
//   s_i = d_i · (R(θ)·a_i + (X, Y) − a_i)
// （十字滑台 + 旋转轴承：只走驱动方向，垂直方向和转角由随动滑块、轴承放开）。反过来没有闭式解，用牛顿迭代。
#pragma once

#include <QList>
#include <QString>
#include <array>

#include "gw/core/Align.h"
#include "gw/core/Model.h"

namespace gw::uvw {

constexpr int s_nAxes = 3;  // 20261128 ZJH U、V、W

// 20261128 ZJH 三根轴的轴值（mm）
struct Values {
    double dU = 0;
    double dV = 0;
    double dW = 0;

    double at(int i) const { return i == 0 ? dU : (i == 1 ? dV : dW); }
};

// 20261128 ZJH 两种常见排法的预设（strLayout：xxy 两根推 X 一根推 Y | xyy 一根推 X 两根推 Y）；dRadiusMm 支点离中心多远
QList<UvwAxis> preset(const QString& strLayout, double dRadiusMm);

// 20261128 ZJH 三根轴的排法能不能确定平台：要正好三根、数都是有限数、零位的雅可比可逆（不可逆时 strErr 说清）
bool checkAxes(const QList<UvwAxis>& listAxes, QString& strErr);

// 20261128 ZJH 位姿 → 轴值（listAxes 要过 checkAxes）
Values fromPose(const QList<UvwAxis>& listAxes, const align::StagePose& pose);

// 20261128 ZJH 轴值 → 位姿（牛顿迭代，起点 θ = 0）。不收敛、雅可比奇异、结果不是数时返回 false，strErr 说清
bool toPose(const QList<UvwAxis>& listAxes, const Values& values, align::StagePose& poseOut, QString& strErr);

// 20261128 ZJH 对位的补偿换成回给 PLC 的三个轴值。
// 参数: poseNow - PLC 写的 U、V、W 换出来的当前位姿; valuesNow - PLC 写的当前 U、V、W;
//       dX / dY / dT - 对位算出的补偿（平台在 X、Y、θ 上还要走多少）; bTarget - true 回“走到哪”，false 回“还要走多少”
// “还要走多少” = 目标位姿换出的轴值 − PLC 写的当前轴值（不拿换回来的当前值减，迭代误差不攒进去）
Values replyOf(const QList<UvwAxis>& listAxes, const align::StagePose& poseNow, const Values& valuesNow, double dX,
               double dY, double dT, bool bTarget);

}  // namespace gw::uvw
