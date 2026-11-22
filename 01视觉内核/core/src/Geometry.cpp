// 20261119 ZJH 几何换算实现
#include "gw/core/Geometry.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace gw {

// 20261119 ZJH 局部 -> 图像：x = X + u·cosθ + v·sinθ，y = Y − u·sinθ + v·cosθ（y 向下时逆时针为正）
QPointF poseToImage(const Pose2D& pose, const QPointF& ptLocal) {
    const double dRad = pose.dAngleDeg * std::numbers::pi / 180.0;
    const double dCos = std::cos(dRad);
    const double dSin = std::sin(dRad);
    return {pose.dX + ptLocal.x() * dCos + ptLocal.y() * dSin, pose.dY - ptLocal.x() * dSin + ptLocal.y() * dCos};
}

// 20261119 ZJH 图像 -> 局部：上式的逆
QPointF imageToPose(const Pose2D& pose, const QPointF& ptImage) {
    const double dRad = pose.dAngleDeg * std::numbers::pi / 180.0;
    const double dCos = std::cos(dRad);
    const double dSin = std::sin(dRad);
    const double dDx = ptImage.x() - pose.dX;
    const double dDy = ptImage.y() - pose.dY;
    return {dDx * dCos - dDy * dSin, dDx * dSin + dDy * dCos};
}

// 20261122 ZJH 直线裁到图里
bool clipLineToImage(const QPointF& ptOn, const QPointF& ptDir, int nWidth, int nHeight, QPointF& ptFrom,
                     QPointF& ptTo) {
    // 20261122 ZJH 没有方向、没有图：画不了
    if ((ptDir.x() == 0 && ptDir.y() == 0) || nWidth <= 0 || nHeight <= 0) {
        return false;
    }
    double dTMin = -1e12, dTMax = 1e12;  // 20261122 ZJH 直线参数 t 的范围（点 = ptOn + t·方向）
    // 20261122 ZJH 一个方向上的上下界：方向分量是 0 时点要在界内，否则收紧 t 的范围
    const auto bound = [&](double dP, double dU, double dLo, double dHi) {
        if (std::abs(dU) < 1e-12) {
            return dP >= dLo && dP <= dHi;
        }
        const double dT1 = (dLo - dP) / dU, dT2 = (dHi - dP) / dU;
        dTMin = std::max(dTMin, std::min(dT1, dT2));
        dTMax = std::min(dTMax, std::max(dT1, dT2));
        return true;
    };
    if (!bound(ptOn.x(), ptDir.x(), 0, nWidth - 1.0) || !bound(ptOn.y(), ptDir.y(), 0, nHeight - 1.0) ||
        dTMin > dTMax) {
        return false;  // 20261122 ZJH 和图不相交
    }
    ptFrom = ptOn + ptDir * dTMin;
    ptTo = ptOn + ptDir * dTMax;
    return true;
}

}  // namespace gw
