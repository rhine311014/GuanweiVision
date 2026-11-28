// 20261128 ZJH 机器人取料（docs/20 第 3 节）：一图多件的每一件换成机器人该去的抓取位（X、Y、θ）。
// 两种装法：
//   相机固定（eye-to-hand）：机器人带 Mark 在相机下走 13 个点（就是 docs/17 的对位标定，结果在相机的 align），
//     像素 → 机器人基坐标：W = A·p + t（align::pixelToStage），θ 方向 = align.nThetaSign；
//   相机在机器人上（eye-in-hand）：Mark 固定在台面上，机器人带着相机走同样 13 个点（结果在相机的 handEye），
//     像素 → 法兰坐标：q = A·p + b，基坐标 W = (Xs, Ys) + R(s·θs)·q，(Xs, Ys, θs) 是拍照时的机器人位姿。
// 夹爪偏移、抓取角度不手填：品种里示教一次标准抓取（那一件的像素、角度，抓起它时机器人的位姿），之后每件按刚体关系推。
// 坐标约定：mm、度；角度从 X 轴转向 Y 轴为正；PLC 写的、回的都是同一个坐标系里的机器人位姿（法兰或 TCP，前后一致）。
#pragma once

#include <QList>
#include <QPointF>
#include <QString>
#include <optional>

#include "gw/core/Align.h"
#include "gw/core/Model.h"
#include "gw/core/ShotResult.h"

namespace gw::robot {

// 20261128 ZJH ================================================================ 相机在机器人上的手眼标定

// 20261128 ZJH 拿走完的 13 个点拟合手眼标定（相机在机器人上）。
// 参数: listPoints - 每点实到的机器人位姿（dAxisX / Y / T）、台面上那个 Mark 在图里的位置和角度、是不是旋转点
//       （平移点至少 3 个不共线，旋转点至少 2 个）; nImageWidth / nImageHeight - 图多大; dMaxResPx - 残差上限（像素）;
//       calibOut - 结果：dA..dF 是 像素 → 法兰坐标（dC、dF 是 b），nThetaSign 是机器人 θ 的方向，每点残差、两段 RMS
// 做法：Mark 不动（基坐标 M 未知），A·p_k + b = R(−s·θ_k)·(M − (x_k, y_k))，对 A、b、M 是线性的，最小二乘一次解出；
//       s 取 +1、−1 各解一次，按两样旁证挑（同对位标定：旋转时 Mark 在图里的角度跟着往哪边变、残差哪边小）。
// 返回: 成功 true；点不够、共线、没转、分不出方向、有点残差超上限 false，strErr 说清（超限时 calibOut 照样填好给人看）
bool fitHandEye(const QList<AlignCalibPoint>& listPoints, int nImageWidth, int nImageHeight, double dMaxResPx,
                AlignCalib& calibOut, QString& strErr);

// 20261128 ZJH ================================================================ 像素 → 机器人基坐标

// 20261128 ZJH 这一拍用的是哪一种装法、哪一份标定（拍照位、相机都要对）
struct Mount {
    bool bOnRobot = false;  // 20261128 ZJH 相机在机器人上
    AlignCalib calib;       // 20261128 ZJH 相机固定 = 相机的 align；相机在机器人上 = 相机的 handEye
};

// 20261128 ZJH 拍照位用的那台相机的标定。没有 / 没做过标定返回 false，strErr 说清（回 PLC 用 −8）
bool mountOf(const Project& project, const Shot& shot, Mount& mountOut, QString& strErr);

// 20261128 ZJH 图里一点、一个方向在机器人基坐标里在哪、朝哪（度，X 轴转向 Y 轴为正）。
// pShotPose：拍这张图时机器人的位姿（相机在机器人上时要给，相机固定时不看）
QPointF pixelToBase(const Mount& mount, const QPointF& ptPx, const align::StagePose& shotPose);
double pixelAngleToBase(const Mount& mount, double dPxAngleDeg, const align::StagePose& shotPose);

// 20261128 ZJH ================================================================ 抓取位

// 20261128 ZJH 一件的抓取位
struct Grip {
    bool bOk = false;
    double dX = 0;        // 20261128 ZJH 机器人该去的 X（mm）
    double dY = 0;        // 20261128 ZJH Y（mm）
    double dT = 0;        // 20261128 ZJH θ（度，机器人自己的 θ）
    QString strWhy;       // 20261128 ZJH 没成时一句中文原因（超最大移动量）
    double dMoveMm = 0;   // 20261128 ZJH 离示教的抓取位多远（mm）
    double dTurnDeg = 0;  // 20261128 ZJH 比示教的抓取位多转多少度
};

// 20261128 ZJH 角度差按件的对称折到 (−180/n, 180/n]（n = 1、2、4……）
double foldDeg(double dDeg, int nSymmetry);

// 20261128 ZJH 一件的抓取位：这件在基坐标里在 ptBase、朝 dAngleBase；示教那一件在 ptBase0、朝 dAngleBase0，抓它时机器人在 grip0。
// Δφ = 折过的 (φ − φ0)；G = P + R(Δφ)·(G0 − P0)，Gθ = G0θ + s·Δφ，再加偏置；超最大移动量 bOk = false
Grip gripOf(const RobotRecipe& recipe, int nThetaSign, const QPointF& ptBase, double dAngleBase, const QPointF& ptBase0,
            double dAngleBase0);

// 20261128 ZJH 品种里的机器人取料参数对不对（界面改之前查）
bool checkRecipe(const RobotRecipe& recipe, QString& strErr);

// 20261128 ZJH 一图多件跑完以后，把每件的 poseMm 换成抓取位（Executor 调）。
// 参数: project - 方案; recipe - 这一拍的品种; shot - 拍照位（multi 且 isRobot）; optShotPose - 拍照时机器人的位姿
//       （相机在机器人上时没有就失败）; result - 这一拍的结果（改里面每件的 poseMm；某件超最大移动量就这一件 NG）
// 返回: 整拍换不了（没标定、没示教、缺拍照位姿）时 false，nCode / strWhy 是这一拍的码（−8 / −2）和原因
bool applyPicks(const Project& project, const Recipe& recipe, const Shot& shot,
                const std::optional<align::StagePose>& optShotPose, ShotResult& result, int& nCode, QString& strWhy);

}  // namespace gw::robot
