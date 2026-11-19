// 20261119 ZJH 几何换算实现
#include "gw/core/Geometry.h"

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

}  // namespace gw
