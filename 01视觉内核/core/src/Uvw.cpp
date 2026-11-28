// 20261128 ZJH UVW 平台解算（docs/20 第 2 节）
#include "gw/core/Uvw.h"

#include <cmath>

namespace gw::uvw {

namespace {

constexpr double s_dPi = 3.14159265358979323846;
constexpr int s_nMaxIter = 20;           // 20261128 ZJH 牛顿迭代最多几次（正常 3 ~ 5 次就收敛）
constexpr double s_dConvergeMm = 1e-10;  // 20261128 ZJH 三根轴都差不到这么多算收敛（mm）
constexpr double s_dSingular = 1e-6;     // 20261128 ZJH 雅可比按行长归一后的行列式小于它算奇异

// 20261128 ZJH 一根轴的驱动方向（单位向量）
void dirOf(const UvwAxis& axis, double& dDx, double& dDy) {
    const double dRad = axis.dDirDeg * s_dPi / 180.0;
    dDx = std::cos(dRad);
    dDy = std::sin(dRad);
}

// 20261128 ZJH 位姿 (X, Y, θ 弧度) 时三根轴的轴值和雅可比（每行：对 X、Y、θ 的偏导）
void evaluate(const QList<UvwAxis>& listAxes, double dX, double dY, double dRad, std::array<double, 3>& arrS,
              std::array<std::array<double, 3>, 3>& arrJ) {
    const double dC = std::cos(dRad);
    const double dSn = std::sin(dRad);
    for (int i = 0; i < s_nAxes; ++i) {
        const UvwAxis& axis = listAxes[i];
        double dDx = 0, dDy = 0;
        dirOf(axis, dDx, dDy);
        // 20261128 ZJH 支点转 θ、平移以后，减掉零位时的位置
        const double dPx = dC * axis.dX - dSn * axis.dY + dX - axis.dX;
        const double dPy = dSn * axis.dX + dC * axis.dY + dY - axis.dY;
        arrS[i] = dDx * dPx + dDy * dPy;
        // 20261128 ZJH 对 θ 的偏导：d · (R(θ + 90°)·a)
        const double dQx = -dSn * axis.dX - dC * axis.dY;
        const double dQy = dC * axis.dX - dSn * axis.dY;
        arrJ[i] = {dDx, dDy, dDx * dQx + dDy * dQy};
    }
}

double det3(const std::array<std::array<double, 3>, 3>& m) {
    return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
           m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
}

// 20261128 ZJH 按行长归一后的行列式（排法“差不多奇异”时接近 0，和尺寸大小无关）
double normalizedDet(const std::array<std::array<double, 3>, 3>& m) {
    double dNorm = 1.0;
    for (const auto& row : m) {
        dNorm *= std::sqrt(row[0] * row[0] + row[1] * row[1] + row[2] * row[2]);
    }
    return dNorm > 0 ? det3(m) / dNorm : 0.0;
}

// 20261128 ZJH 解 3 × 3 线性方程（克拉默法则）；奇异返回 false
bool solve3(const std::array<std::array<double, 3>, 3>& m, const std::array<double, 3>& b, std::array<double, 3>& x) {
    const double dDet = det3(m);
    if (std::abs(normalizedDet(m)) < s_dSingular || !std::isfinite(dDet)) {
        return false;
    }
    for (int k = 0; k < 3; ++k) {
        std::array<std::array<double, 3>, 3> mk = m;
        for (int i = 0; i < 3; ++i) {
            mk[i][k] = b[i];
        }
        x[k] = det3(mk) / dDet;
    }
    return true;
}

const char* axisName(int i) {
    return i == 0 ? "U" : (i == 1 ? "V" : "W");
}

}  // namespace

QList<UvwAxis> preset(const QString& strLayout, double dRadiusMm) {
    const double r = dRadiusMm;
    if (strLayout == QStringLiteral("xyy")) {
        // 20261128 ZJH U 推 X（支点在下边），V、W 推 Y（支点在左上、右上）
        return {UvwAxis{0, -r, 0}, UvwAxis{-r, r, 90}, UvwAxis{r, r, 90}};
    }
    // 20261128 ZJH xxy：U、V 推 X（支点在左上、左下），W 推 Y（支点在右边）
    return {UvwAxis{-r, r, 0}, UvwAxis{-r, -r, 0}, UvwAxis{r, 0, 90}};
}

bool checkAxes(const QList<UvwAxis>& listAxes, QString& strErr) {
    if (listAxes.size() != s_nAxes) {
        strErr = QStringLiteral("UVW 平台要正好三根轴（U、V、W），现在是 %1 根").arg(listAxes.size());
        return false;
    }
    for (int i = 0; i < s_nAxes; ++i) {
        const UvwAxis& axis = listAxes[i];
        if (!std::isfinite(axis.dX) || !std::isfinite(axis.dY) || !std::isfinite(axis.dDirDeg)) {
            strErr = QStringLiteral("%1 轴的支点位置、驱动方向要填数").arg(QLatin1String(axisName(i)));
            return false;
        }
    }
    std::array<double, 3> arrS{};
    std::array<std::array<double, 3>, 3> arrJ{};
    evaluate(listAxes, 0, 0, 0, arrS, arrJ);
    if (std::abs(normalizedDet(arrJ)) < s_dSingular) {
        strErr = QStringLiteral(
            "这三根轴定不住平台（比如三根都推同一个方向，或者两根推同一个方向的轴支点在一条线上、转不动）：查支点位置和"
            "驱动方向");
        return false;
    }
    return true;
}

Values fromPose(const QList<UvwAxis>& listAxes, const align::StagePose& pose) {
    std::array<double, 3> arrS{};
    std::array<std::array<double, 3>, 3> arrJ{};
    if (listAxes.size() != s_nAxes) {
        return {};
    }
    evaluate(listAxes, pose.dX, pose.dY, pose.dT * s_dPi / 180.0, arrS, arrJ);
    return {arrS[0], arrS[1], arrS[2]};
}

bool toPose(const QList<UvwAxis>& listAxes, const Values& values, align::StagePose& poseOut, QString& strErr) {
    if (listAxes.size() != s_nAxes) {
        strErr = QStringLiteral("UVW 平台要正好三根轴");
        return false;
    }
    if (!std::isfinite(values.dU) || !std::isfinite(values.dV) || !std::isfinite(values.dW)) {
        strErr = QStringLiteral("PLC 写的 U、V、W 不是数");
        return false;
    }
    double dX = 0, dY = 0, dRad = 0;
    for (int nIter = 0; nIter < s_nMaxIter; ++nIter) {
        std::array<double, 3> arrS{};
        std::array<std::array<double, 3>, 3> arrJ{};
        evaluate(listAxes, dX, dY, dRad, arrS, arrJ);
        const std::array<double, 3> arrErr{values.dU - arrS[0], values.dV - arrS[1], values.dW - arrS[2]};
        if (std::abs(arrErr[0]) < s_dConvergeMm && std::abs(arrErr[1]) < s_dConvergeMm &&
            std::abs(arrErr[2]) < s_dConvergeMm) {
            poseOut = {dX, dY, dRad * 180.0 / s_dPi};
            return true;
        }
        std::array<double, 3> arrStep{};
        if (!solve3(arrJ, arrErr, arrStep)) {
            strErr = QStringLiteral("U、V、W = %1、%2、%3 换不成平台位置：平台转到了三根轴定不住的地方")
                         .arg(values.dU)
                         .arg(values.dV)
                         .arg(values.dW);
            return false;
        }
        dX += arrStep[0];
        dY += arrStep[1];
        dRad += arrStep[2];
        if (!std::isfinite(dX) || !std::isfinite(dY) || !std::isfinite(dRad)) {
            break;
        }
    }
    strErr = QStringLiteral("U、V、W = %1、%2、%3 换不成平台位置（算不收敛）：查 UVW 三根轴的位置、方向填得对不对")
                 .arg(values.dU)
                 .arg(values.dV)
                 .arg(values.dW);
    return false;
}

Values replyOf(const QList<UvwAxis>& listAxes, const align::StagePose& poseNow, const Values& valuesNow, double dX,
               double dY, double dT, bool bTarget) {
    const align::StagePose poseTarget{poseNow.dX + dX, poseNow.dY + dY, poseNow.dT + dT};
    const Values target = fromPose(listAxes, poseTarget);
    if (bTarget) {
        return target;
    }
    return {target.dU - valuesNow.dU, target.dV - valuesNow.dV, target.dW - valuesNow.dW};
}

}  // namespace gw::uvw
