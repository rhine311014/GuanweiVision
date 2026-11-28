// 20261128 ZJH 机器人取料（docs/20 第 3 节）
#include "gw/core/Robot.h"

#include <array>
#include <cmath>

namespace gw::robot {

namespace {

constexpr double s_dPi = 3.14159265358979323846;
constexpr int s_nUnknowns = 8;  // 20261128 ZJH 手眼标定的未知数：A 的 4 个、b 的 2 个、Mark 的 2 个
// 20261128 ZJH θ 往哪边转的两样旁证，门槛同对位标定（gw/tools/AlignSolver.cpp）
constexpr double s_dAngleCueNone = 0.3;
constexpr double s_dAngleCueLow = 0.7;
constexpr double s_dAngleCueHigh = 1.4;
constexpr double s_dCurveCueTimes = 3.0;
constexpr double s_dCurveCuePx = 0.3;

using Matrix = std::array<std::array<double, s_nUnknowns>, s_nUnknowns>;
using Vector = std::array<double, s_nUnknowns>;

QPointF rotated(const QPointF& pt, double dDeg) {
    const double dRad = dDeg * s_dPi / 180.0;
    const double dCos = std::cos(dRad);
    const double dSin = std::sin(dRad);
    return {dCos * pt.x() - dSin * pt.y(), dSin * pt.x() + dCos * pt.y()};
}

// 20261128 ZJH 解 n × n 线性方程（高斯消元、列主元）；奇异返回 false
bool solveLinear(Matrix m, Vector b, Vector& x) {
    double dScale = 0;  // 20261128 ZJH 判奇异的尺度：矩阵里最大的那个数
    for (const auto& row : m) {
        for (const double d : row) {
            dScale = std::max(dScale, std::abs(d));
        }
    }
    if (!(dScale > 0)) {
        return false;
    }
    for (int c = 0; c < s_nUnknowns; ++c) {
        int nPivot = c;
        for (int r = c + 1; r < s_nUnknowns; ++r) {
            if (std::abs(m[r][c]) > std::abs(m[nPivot][c])) {
                nPivot = r;
            }
        }
        if (std::abs(m[nPivot][c]) < 1e-12 * dScale) {
            return false;
        }
        std::swap(m[c], m[nPivot]);
        std::swap(b[c], b[nPivot]);
        for (int r = c + 1; r < s_nUnknowns; ++r) {
            const double dF = m[r][c] / m[c][c];
            for (int k = c; k < s_nUnknowns; ++k) {
                m[r][k] -= dF * m[c][k];
            }
            b[r] -= dF * b[c];
        }
    }
    for (int r = s_nUnknowns - 1; r >= 0; --r) {
        double dSum = b[r];
        for (int k = r + 1; k < s_nUnknowns; ++k) {
            dSum -= m[r][k] * x[k];
        }
        x[r] = dSum / m[r][r];
    }
    for (const double d : x) {
        if (!std::isfinite(d)) {
            return false;
        }
    }
    return true;
}

// 20261128 ZJH 点散得开不开（挤成一条线返回 false）
bool spreadOk(const QList<QPointF>& listPts) {
    if (listPts.size() < 3) {
        return false;
    }
    QPointF ptMean;
    for (const QPointF& pt : listPts) {
        ptMean += pt;
    }
    ptMean /= static_cast<double>(listPts.size());
    double dSxx = 0, dSxy = 0, dSyy = 0;
    for (const QPointF& pt : listPts) {
        const QPointF d = pt - ptMean;
        dSxx += d.x() * d.x();
        dSxy += d.x() * d.y();
        dSyy += d.y() * d.y();
    }
    return dSxx > 0 && dSyy > 0 && (dSxx * dSyy - dSxy * dSxy) > 1e-9 * std::max(1.0, dSxx * dSyy);
}

// 20261128 ZJH 按一个 θ 方向解出来的手眼标定
struct HandEyeFit {
    bool bOk = false;
    AlignCalib calib;       // 20261128 ZJH 系数、符号（残差、RMS 填好了）
    double dRmsMovePx = 0;  // 20261128 ZJH 平移点 RMS（像素）
    double dRmsTurnPx = 0;  // 20261128 ZJH 旋转点 RMS（像素）
};

// 20261128 ZJH 按方向 nSign 解：A'·u + b − R(−s·θ)·M = −R(−s·θ)·t，u = (像素 − 中心) / 尺度（免得病态）
HandEyeFit fitOneSign(const QList<AlignCalibPoint>& listPoints, int nImageWidth, int nImageHeight, int nSign) {
    HandEyeFit fit;
    const QPointF ptCenter(nImageWidth / 2.0, nImageHeight / 2.0);
    const double dScale = std::max(1.0, std::max(nImageWidth, nImageHeight) / 2.0);
    Matrix ata{};
    Vector atb{};
    // 20261128 ZJH 一行方程加进法方程
    const auto addRow = [&](const Vector& row, double dRhs) {
        for (int i = 0; i < s_nUnknowns; ++i) {
            for (int k = 0; k < s_nUnknowns; ++k) {
                ata[i][k] += row[i] * row[k];
            }
            atb[i] += row[i] * dRhs;
        }
    };
    for (const AlignCalibPoint& point : listPoints) {
        const double dUx = (point.dPxX - ptCenter.x()) / dScale;
        const double dUy = (point.dPxY - ptCenter.y()) / dScale;
        const double dRad = -nSign * point.dAxisT * s_dPi / 180.0;
        const double r00 = std::cos(dRad), r01 = -std::sin(dRad), r10 = std::sin(dRad), r11 = std::cos(dRad);
        addRow({dUx, dUy, 0, 0, 1, 0, -r00, -r01}, -(r00 * point.dAxisX + r01 * point.dAxisY));
        addRow({0, 0, dUx, dUy, 0, 1, -r10, -r11}, -(r10 * point.dAxisX + r11 * point.dAxisY));
    }
    Vector x{};
    if (!solveLinear(ata, atb, x)) {
        return fit;
    }
    // 20261128 ZJH 换回原始像素：A = A' / 尺度，b = b' − A·中心
    AlignCalib& calib = fit.calib;
    calib.dA = x[0] / dScale;
    calib.dB = x[1] / dScale;
    calib.dD = x[2] / dScale;
    calib.dE = x[3] / dScale;
    calib.dC = x[4] - calib.dA * ptCenter.x() - calib.dB * ptCenter.y();
    calib.dF = x[5] - calib.dD * ptCenter.x() - calib.dE * ptCenter.y();
    calib.nThetaSign = nSign;
    calib.nImageWidth = nImageWidth;
    calib.nImageHeight = nImageHeight;
    calib.listPoints = listPoints;
    const double dDet = calib.dA * calib.dE - calib.dB * calib.dD;
    if (!std::isfinite(dDet) || dDet == 0) {
        return fit;
    }
    const QPointF ptMark(x[6], x[7]);
    double dSumMove = 0, dSumTurn = 0;
    int nMove = 0, nTurn = 0;
    for (AlignCalibPoint& point : calib.listPoints) {
        // 20261128 ZJH 预测的法兰坐标和实测的差（mm），再换成像素
        const QPointF ptFlange = align::pixelToStage(calib, QPointF(point.dPxX, point.dPxY));
        const QPointF ptExpect = rotated(ptMark - QPointF(point.dAxisX, point.dAxisY), -nSign * point.dAxisT);
        const QPointF ptResPx = align::stageToPixelDelta(calib, ptFlange - ptExpect);
        point.dResidualPx = std::hypot(ptResPx.x(), ptResPx.y());
        if (point.bRotate) {
            dSumTurn += point.dResidualPx * point.dResidualPx;
            ++nTurn;
        } else {
            dSumMove += point.dResidualPx * point.dResidualPx;
            ++nMove;
        }
    }
    fit.dRmsMovePx = nMove > 0 ? std::sqrt(dSumMove / nMove) : 0;
    fit.dRmsTurnPx = nTurn > 0 ? std::sqrt(dSumTurn / nTurn) : 0;
    calib.dRmsPx = fit.dRmsMovePx;
    calib.dRotRmsPx = fit.dRmsTurnPx;
    fit.bOk = true;
    return fit;
}

}  // namespace

// ================================================================ 手眼标定

bool fitHandEye(const QList<AlignCalibPoint>& listPoints, int nImageWidth, int nImageHeight, double dMaxResPx,
                AlignCalib& calibOut, QString& strErr) {
    QList<QPointF> listMovePx;
    QList<qsizetype> listMove, listTurn;
    for (qsizetype i = 0; i < listPoints.size(); ++i) {
        const AlignCalibPoint& point = listPoints[i];
        if (!std::isfinite(point.dPxX) || !std::isfinite(point.dPxY) || !std::isfinite(point.dAxisX) ||
            !std::isfinite(point.dAxisY) || !std::isfinite(point.dAxisT)) {
            strErr = QStringLiteral("第 %1 点的数不对（不是数）").arg(i + 1);
            return false;
        }
        if (point.bRotate) {
            listTurn.append(i);
        } else {
            listMove.append(i);
            listMovePx.append(QPointF(point.dPxX, point.dPxY));
        }
    }
    if (listMove.size() < 3 || listTurn.size() < 2) {
        strErr = QStringLiteral("手眼标定的点不够：平移点要 3 个以上（现在 %1 个）、旋转点要 2 个以上（现在 %2 个）")
                     .arg(listMove.size())
                     .arg(listTurn.size());
        return false;
    }
    if (!spreadOk(listMovePx)) {
        strErr = QStringLiteral("平移的几个点在图里挤成一条线：检查步长、PLC 写的当前轴位，Mark 是不是固定在台面上");
        return false;
    }
    // 20261128 ZJH 旋转点的角度要变
    double dTheta0 = 0;
    for (const qsizetype i : listMove) {
        dTheta0 += align::wrapDeg(listPoints[i].dAxisT - listPoints[listMove.first()].dAxisT);
    }
    dTheta0 = listPoints[listMove.first()].dAxisT + dTheta0 / static_cast<double>(listMove.size());
    double dSumAlphaSq = 0;
    for (const qsizetype i : listTurn) {
        const double dAlpha = align::wrapDeg(listPoints[i].dAxisT - dTheta0);
        dSumAlphaSq += dAlpha * dAlpha;
    }
    if (!(dSumAlphaSq > 1e-12)) {
        strErr = QStringLiteral("旋转的几个点机器人 θ 都没变，解不出相机离法兰多远：检查 PLC 写的当前角度和旋转步距");
        return false;
    }
    const HandEyeFit fitPlus = fitOneSign(listPoints, nImageWidth, nImageHeight, 1);
    const HandEyeFit fitMinus = fitOneSign(listPoints, nImageWidth, nImageHeight, -1);
    if (!fitPlus.bOk && !fitMinus.bOk) {
        strErr = QStringLiteral("手眼标定算不出来（方程奇异）：检查步长、旋转步距和 PLC 写的当前轴位、角度");
        return false;
    }
    // 20261128 ZJH ① 旋转时台面上的 Mark 在法兰坐标里反着转：角度变化 / 机器人转角该是 −s（圆形 Mark 不变，看不出）
    int nByAngle = 0;
    {
        const AlignCalib& calibAny = fitPlus.bOk ? fitPlus.calib : fitMinus.calib;  // 20261128 ZJH 只看角度差，哪个都行
        double dAngle0 = 0;
        const double dFirst = listPoints[listMove.first()].dPxAngle;
        for (const qsizetype i : listMove) {
            dAngle0 += align::wrapDeg(listPoints[i].dPxAngle - dFirst);
        }
        dAngle0 = align::pixelAngleToStage(calibAny, dFirst + dAngle0 / static_cast<double>(listMove.size()));
        double dSumTurnAlpha = 0;
        int nSame = 0, nOpposite = 0;
        for (const qsizetype i : listTurn) {
            const double dAlpha = align::wrapDeg(listPoints[i].dAxisT - dTheta0);
            const double dTurn = align::wrapDeg(align::pixelAngleToStage(calibAny, listPoints[i].dPxAngle) - dAngle0);
            dSumTurnAlpha += dTurn * dAlpha;
            nSame += dTurn * dAlpha > 0 ? 1 : 0;
            nOpposite += dTurn * dAlpha < 0 ? 1 : 0;
        }
        const double dRatio = dSumTurnAlpha / dSumAlphaSq;
        if (std::abs(dRatio) >= s_dAngleCueNone) {
            const bool bConsistent = nSame == 0 || nOpposite == 0;
            if (std::abs(dRatio) < s_dAngleCueLow || std::abs(dRatio) > s_dAngleCueHigh || !bConsistent) {
                strErr = QStringLiteral(
                             "旋转时 Mark 在图里转的角度和机器人转的角度对不上（是机器人的 %1 倍，该是 1 倍左右%2）："
                             "检查 PLC 写的当前角度的单位和倍率、旋转步距是不是太小")
                             .arg(std::abs(dRatio), 0, 'f', 2)
                             .arg(bConsistent ? QString() : QStringLiteral("，而且各点方向不一致"));
                return false;
            }
            nByAngle = dRatio < 0 ? 1 : -1;
        }
    }
    // 20261128 ZJH ② 方向错了旋转点的残差明显大
    int nByCurve = 0;
    if (fitPlus.bOk && fitMinus.bOk) {
        const double dBest = std::min(fitPlus.dRmsTurnPx, fitMinus.dRmsTurnPx);
        const double dWorst = std::max(fitPlus.dRmsTurnPx, fitMinus.dRmsTurnPx);
        if (dWorst > s_dCurveCueTimes * dBest + s_dCurveCuePx) {
            nByCurve = fitPlus.dRmsTurnPx < fitMinus.dRmsTurnPx ? 1 : -1;
        }
    } else {
        nByCurve = fitPlus.bOk ? 1 : -1;
    }
    if (nByAngle == 0 && nByCurve == 0) {
        strErr = QStringLiteral(
            "分不出机器人 θ 往哪边转：旋转时 Mark 在图里的角度没变（圆形的 Mark？），转出来的位移又太小。"
            "把旋转步距加大，或者换一个有方向的标定 Mark");
        return false;
    }
    if (nByAngle != 0 && nByCurve != 0 && nByAngle != nByCurve) {
        strErr = QStringLiteral(
            "机器人 θ 往哪边转，两样对不上：看 Mark 的角度是一个方向，看位移是另一个方向。检查 PLC "
            "写的当前角度，再标定一次");
        return false;
    }
    const int nSign = nByAngle != 0 ? nByAngle : nByCurve;
    const HandEyeFit& fit = nSign > 0 ? fitPlus : fitMinus;
    if (!fit.bOk) {
        strErr = QStringLiteral("手眼标定算不出来（方程奇异）：检查步长、旋转步距");
        return false;
    }
    calibOut = fit.calib;
    double dWorst = -1;
    qsizetype nWorst = 0;
    for (qsizetype i = 0; i < calibOut.listPoints.size(); ++i) {
        if (calibOut.listPoints[i].dResidualPx > dWorst) {
            dWorst = calibOut.listPoints[i].dResidualPx;
            nWorst = i;
        }
    }
    if (dWorst > dMaxResPx) {
        strErr = QStringLiteral("第 %1 点（%2）离群：残差 %3 像素，超过上限 %4 像素（平移 RMS %5、旋转 RMS %6 像素）")
                     .arg(nWorst + 1)
                     .arg(calibOut.listPoints[nWorst].bRotate ? QStringLiteral("旋转") : QStringLiteral("平移"))
                     .arg(dWorst, 0, 'f', 3)
                     .arg(dMaxResPx)
                     .arg(calibOut.dRmsPx, 0, 'f', 3)
                     .arg(calibOut.dRotRmsPx, 0, 'f', 3);
        return false;
    }
    return true;
}

// ================================================================ 像素 → 基坐标

bool mountOf(const Project& project, const Shot& shot, Mount& mountOut, QString& strErr) {
    if (!shot.multi.isRobot()) {
        strErr = QStringLiteral("%1 不是机器人取料的拍照位").arg(shot.strName);
        return false;
    }
    if (shot.acquire.listCameraIds.size() != 1) {
        strErr = QStringLiteral("%1：机器人取料只能用一台相机").arg(shot.strName);
        return false;
    }
    const Camera* pCamera = findCamera(project, shot.acquire.listCameraIds.first());
    if (!pCamera) {
        strErr = QStringLiteral("%1 用的相机不在方案里").arg(shot.strName);
        return false;
    }
    mountOut.bOnRobot = shot.multi.robotOnHand();
    mountOut.calib = mountOut.bOnRobot ? pCamera->handEye : pCamera->align;
    if (!mountOut.calib.isValid()) {
        strErr = mountOut.bOnRobot
                     ? QStringLiteral(
                           "%1还没做手眼标定（相机在机器人上：Mark 固定在台面上，PLC 发对位标定 40 / 41 走 13 个点）")
                           .arg(pCamera->strName)
                     : QStringLiteral(
                           "%1还没做对位标定（相机固定：机器人带 Mark 在相机下，PLC 发对位标定 40 / 41 走 13 个点）")
                           .arg(pCamera->strName);
        return false;
    }
    return true;
}

QPointF pixelToBase(const Mount& mount, const QPointF& ptPx, const align::StagePose& shotPose) {
    const QPointF ptCalib = align::pixelToStage(mount.calib, ptPx);
    if (!mount.bOnRobot) {
        return ptCalib;
    }
    // 20261128 ZJH 法兰坐标随法兰转：转到基坐标再加上拍照时法兰在哪
    return QPointF(shotPose.dX, shotPose.dY) + rotated(ptCalib, mount.calib.nThetaSign * shotPose.dT);
}

double pixelAngleToBase(const Mount& mount, double dPxAngleDeg, const align::StagePose& shotPose) {
    const double dAngle = align::pixelAngleToStage(mount.calib, dPxAngleDeg);
    return mount.bOnRobot ? align::wrapDeg(dAngle + mount.calib.nThetaSign * shotPose.dT) : dAngle;
}

// ================================================================ 抓取位

double foldDeg(double dDeg, int nSymmetry) {
    const int n = std::max(1, nSymmetry);
    const double dPeriod = 360.0 / n;
    double dOut = std::fmod(dDeg, dPeriod);
    if (dOut > dPeriod / 2) {
        dOut -= dPeriod;
    } else if (dOut <= -dPeriod / 2) {
        dOut += dPeriod;
    }
    return dOut;
}

Grip gripOf(const RobotRecipe& recipe, int nThetaSign, const QPointF& ptBase, double dAngleBase, const QPointF& ptBase0,
            double dAngleBase0) {
    Grip grip;
    const double dPhi = foldDeg(align::wrapDeg(dAngleBase - dAngleBase0), recipe.nSymmetry);
    // 20261128 ZJH 抓取位相对那一件是刚性的：跟着件挪、跟着件转
    const QPointF ptGrip0(recipe.dGripX, recipe.dGripY);
    const QPointF ptGrip = ptBase + rotated(ptGrip0 - ptBase0, dPhi);
    grip.dX = ptGrip.x() + recipe.dOffsetX;
    grip.dY = ptGrip.y() + recipe.dOffsetY;
    grip.dT = recipe.dGripT + nThetaSign * dPhi + recipe.dOffsetT;
    grip.dMoveMm = std::hypot(grip.dX - recipe.dGripX, grip.dY - recipe.dGripY);
    grip.dTurnDeg = grip.dT - recipe.dGripT;
    if (!std::isfinite(grip.dX) || !std::isfinite(grip.dY) || !std::isfinite(grip.dT)) {
        grip.strWhy = QStringLiteral("抓取位算不出来（不是数）");
        return grip;
    }
    // 20261128 ZJH 超最大移动量：不让机器人猛走
    if (recipe.dMaxMoveMm > 0 && grip.dMoveMm > recipe.dMaxMoveMm) {
        grip.strWhy = QStringLiteral("抓取位离示教的抓取位 %1 mm，超过最大移动量 %2 mm")
                          .arg(grip.dMoveMm, 0, 'f', 3)
                          .arg(recipe.dMaxMoveMm);
        return grip;
    }
    if (recipe.dMaxMoveDeg > 0 && std::abs(grip.dTurnDeg) > recipe.dMaxMoveDeg) {
        grip.strWhy =
            QStringLiteral("抓取时要多转 %1°，超过最大转角 %2°").arg(grip.dTurnDeg, 0, 'f', 3).arg(recipe.dMaxMoveDeg);
        return grip;
    }
    grip.bOk = true;
    return grip;
}

bool checkRecipe(const RobotRecipe& recipe, QString& strErr) {
    if (recipe.nSymmetry != 1 && recipe.nSymmetry != 2 && recipe.nSymmetry != 3 && recipe.nSymmetry != 4 &&
        recipe.nSymmetry != 6) {
        strErr = QStringLiteral("件的对称只能是 1、2、3、4、6 重");
        return false;
    }
    const double arrFinite[] = {recipe.dGripX,   recipe.dGripY,   recipe.dGripT, recipe.dOffsetX,
                                recipe.dOffsetY, recipe.dOffsetT, recipe.dPxX,   recipe.dPxY,
                                recipe.dPxAngle, recipe.dShotX,   recipe.dShotY, recipe.dShotT};
    for (const double d : arrFinite) {
        if (!std::isfinite(d)) {
            strErr = QStringLiteral("抓取位、偏置要填数");
            return false;
        }
    }
    if (!std::isfinite(recipe.dMaxMoveMm) || recipe.dMaxMoveMm < 0 || !std::isfinite(recipe.dMaxMoveDeg) ||
        recipe.dMaxMoveDeg < 0) {
        strErr = QStringLiteral("最大移动量、最大转角不能为负（0 = 不限）");
        return false;
    }
    return true;
}

bool applyPicks(const Project& project, const Recipe& recipe, const Shot& shot,
                const std::optional<align::StagePose>& optShotPose, ShotResult& result, int& nCode, QString& strWhy) {
    Mount mount;
    if (!mountOf(project, shot, mount, strWhy)) {
        nCode = shot_code::s_nNotTrained;
        return false;
    }
    const RobotRecipe robotRecipe = recipe.mapRobots.value(shot.nId);
    if (!robotRecipe.isTaught()) {
        nCode = shot_code::s_nNotTrained;
        strWhy =
            QStringLiteral(
                "%1 在品种「%2」里还没示教抓取（放一件，〔记下这一件〕，再把机器人走到抓得起的位置〔记下抓取位〕）")
                .arg(shot.strName, recipe.strName);
        return false;
    }
    if (robotRecipe.nCameraId != shot.acquire.listCameraIds.first()) {
        nCode = shot_code::s_nNotTrained;
        strWhy = QStringLiteral("%1 示教抓取时用的相机和现在的不是同一台，要重新示教").arg(shot.strName);
        return false;
    }
    // 20261128 ZJH 图的大小和标定时不一样：换算不了（硬规则 8，不猜）
    if (result.nImageWidth > 0 && result.nImageHeight > 0 &&
        (result.nImageWidth != mount.calib.nImageWidth || result.nImageHeight != mount.calib.nImageHeight)) {
        nCode = shot_code::s_nCalcFailed;
        strWhy = QStringLiteral("%1：图的大小（%2 × %3）和标定时（%4 × %5）不一样，要重新标定")
                     .arg(shot.strName)
                     .arg(result.nImageWidth)
                     .arg(result.nImageHeight)
                     .arg(mount.calib.nImageWidth)
                     .arg(mount.calib.nImageHeight);
        return false;
    }
    if (mount.bOnRobot && !optShotPose) {
        nCode = shot_code::s_nBadParam;
        strWhy =
            QStringLiteral("%1：相机在机器人上，可这一拍没带机器人位姿（工位要设当前轴位、当前角度，PLC 发检测前写好）")
                .arg(shot.strName);
        return false;
    }
    const align::StagePose poseShot = optShotPose.value_or(align::StagePose{});
    const align::StagePose poseTaught{robotRecipe.dShotX, robotRecipe.dShotY, robotRecipe.dShotT};
    const QPointF ptBase0 = pixelToBase(mount, QPointF(robotRecipe.dPxX, robotRecipe.dPxY), poseTaught);
    const double dAngle0 = pixelAngleToBase(mount, robotRecipe.dPxAngle, poseTaught);
    result.bRobotGrip = true;
    for (PieceResult& piece : result.listPieces) {
        if (!piece.pose) {
            piece.poseMm.reset();
            continue;
        }
        const QPointF ptBase = pixelToBase(mount, QPointF(piece.pose->dX, piece.pose->dY), poseShot);
        const double dAngle = pixelAngleToBase(mount, piece.pose->dAngleDeg, poseShot);
        const Grip grip = gripOf(robotRecipe, mount.calib.nThetaSign, ptBase, dAngle, ptBase0, dAngle0);
        piece.poseMm = Pose2D{grip.dX, grip.dY, grip.dT};
        if (!grip.bOk) {
            // 20261128 ZJH 这一件不让抓：NG，原因写清（PLC 按件看状态）
            piece.eState = PieceState::Ng;
            if (piece.strReason.isEmpty()) {
                piece.strReason = grip.strWhy;
            }
        }
    }
    return true;
}

}  // namespace gw::robot
