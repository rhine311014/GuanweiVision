// 20261126 ZJH 对位的拟合（docs/17 第 2 节）：实现
#include "gw/tools/AlignSolver.h"

#include <algorithm>
#include <cmath>

#include "gw/core/Log.h"
#include "gw/tools/Builtin.h"

#ifdef GW_HAVE_HALCON
#include <halconcpp/HalconCpp.h>
#endif

namespace gw::align {

#ifdef GW_HAVE_HALCON

namespace {

using namespace HalconCpp;

constexpr double s_dPi = 3.14159265358979323846;
// 20261126 ZJH θ 往哪边转，看 Mark 自己的角度：量到的转角和平台转的角度之比该是 ±1。
// 20261127 ZJH 绝对值不到 s_dAngleCueNone 当成 Mark 的角度没跟着变（圆形 Mark），这一样不算数；
// 在 s_dAngleCueLow ~ s_dAngleCueHigh 之间、而且每个旋转点都是同一个方向才算看得出；
// 别的（比如 10、0.1、0.5）说明 PLC 写的当前角度单位或倍率不对、或者 Mark 找得不稳，标定不认
constexpr double s_dAngleCueNone = 0.3;
constexpr double s_dAngleCueLow = 0.7;
constexpr double s_dAngleCueHigh = 1.4;
// 20261126 ZJH θ 往哪边转，看弧往哪边弯：转错方向的残差要比转对的大这么多倍、再多这么多像素才算看得出
constexpr double s_dCurveCueTimes = 3.0;
constexpr double s_dCurveCuePx = 0.3;

// 20261126 ZJH 一串数装成 HALCON 的元组
HTuple toTuple(const QList<double>& listValues) {
    HTuple htOut;
    for (const double dValue : listValues) {
        htOut.Append(HTuple(dValue));
    }
    return htOut;
}

// 20261126 ZJH 点散得开不开：挤成一条线（或一个点）返回 false。listX / listY 一样长
bool spreadOk(const QList<double>& listX, const QList<double>& listY) {
    const qsizetype nCount = listX.size();
    double dMeanX = 0, dMeanY = 0;  // 20261126 ZJH 平均（先减掉，数值稳）
    for (qsizetype i = 0; i < nCount; ++i) {
        dMeanX += listX[i];
        dMeanY += listY[i];
    }
    dMeanX /= static_cast<double>(nCount);
    dMeanY /= static_cast<double>(nCount);
    double dSxx = 0, dSxy = 0, dSyy = 0;  // 20261126 ZJH 散布矩阵的三项
    for (qsizetype i = 0; i < nCount; ++i) {
        const double dX = listX[i] - dMeanX;
        const double dY = listY[i] - dMeanY;
        dSxx += dX * dX;
        dSxy += dX * dY;
        dSyy += dY * dY;
    }
    // 20261126 ZJH 行列式相对两个方向的散布很小 = 共线
    return dSxx > 0 && dSyy > 0 && (dSxx * dSyy - dSxy * dSxy) > 1e-9 * std::max(1.0, dSxx * dSyy);
}

// 20261126 ZJH HALCON 报错：原文进日志，给人一句中文
QString halconWhy(const HException& ex, const QString& strDoing) {
    qCWarning(lcCore).noquote() << strDoing << "时 HALCON 报错：" << ex.ProcName().TextA()
                                << QString::fromWCharArray(ex.ErrorMessage().TextW());
    return QStringLiteral("%1时出错（%2），细节在日志里").arg(strDoing, QString::fromLatin1(ex.ProcName().TextA()));
}

// 20261126 ZJH 旋转点按一个方向（nSign）解出来的东西
struct RotateFit {
    QPointF ptArm;           // 20261126 ZJH 标定起点的 θ 下，Mark 相对旋转中心的位置（mm）
    QList<QPointF> listErr;  // 20261126 ZJH 每个旋转点拟合后差多少（mm）
    double dSumSqMm = 0;     // 20261126 ZJH 残差平方和（mm²）
};

// 20261126 ZJH 已知各点转了多少度（listAlphaDeg，相对标定起点的 θ），解 v_k = (R(符号·α_k) − I)·r 里的 r（最小二乘）。
// (R − I)ᵀ(R − I) = (2 − 2cos α)·I，所以法方程是对角的，直接除
RotateFit fitRotate(const QList<QPointF>& listV, const QList<double>& listAlphaDeg, int nSign) {
    RotateFit fit;
    double dSumW = 0;  // 20261126 ZJH Σ(2 − 2cos α)
    double dSumX = 0;  // 20261126 ZJH Σ (R − I)ᵀ v 的 x
    double dSumY = 0;  // 20261126 ZJH Σ (R − I)ᵀ v 的 y
    for (qsizetype k = 0; k < listV.size(); ++k) {
        const double dRad = nSign * listAlphaDeg[k] * s_dPi / 180.0;
        const double dCos = std::cos(dRad);
        const double dSin = std::sin(dRad);
        const QPointF& ptV = listV[k];
        // 20261126 ZJH (R − I)ᵀ v = Rᵀ v − v
        dSumX += dCos * ptV.x() + dSin * ptV.y() - ptV.x();
        dSumY += -dSin * ptV.x() + dCos * ptV.y() - ptV.y();
        dSumW += 2.0 - 2.0 * dCos;
    }
    fit.ptArm = dSumW > 0 ? QPointF(dSumX / dSumW, dSumY / dSumW) : QPointF();
    for (qsizetype k = 0; k < listV.size(); ++k) {
        const double dRad = nSign * listAlphaDeg[k] * s_dPi / 180.0;
        const double dCos = std::cos(dRad);
        const double dSin = std::sin(dRad);
        // 20261126 ZJH (R − I)·r − v
        const QPointF ptErr(dCos * fit.ptArm.x() - dSin * fit.ptArm.y() - fit.ptArm.x() - listV[k].x(),
                            dSin * fit.ptArm.x() + dCos * fit.ptArm.y() - fit.ptArm.y() - listV[k].y());
        fit.listErr.append(ptErr);
        fit.dSumSqMm += ptErr.x() * ptErr.x() + ptErr.y() * ptErr.y();
    }
    return fit;
}

}  // namespace

bool fitCalib(const QList<AlignCalibPoint>& listPoints, int nImageWidth, int nImageHeight, double dMaxResPx,
              AlignCalib& calibOut, QString& strErr) {
    QList<qsizetype> listMove;  // 20261126 ZJH 平移点在 listPoints 里的下标
    QList<qsizetype> listTurn;  // 20261126 ZJH 旋转点的下标
    for (qsizetype i = 0; i < listPoints.size(); ++i) {
        (listPoints[i].bRotate ? listTurn : listMove).append(i);
    }
    // 20261126 ZJH 仿射 6 个未知数至少 3 个平移点；旋转中心至少 2 个旋转点
    if (listMove.size() < 3 || listTurn.size() < 2 || nImageWidth < 1 || nImageHeight < 1) {
        strErr = QStringLiteral("标定点不够（平移 %1 个、旋转 %2 个；至少 3 个、2 个）")
                     .arg(listMove.size())
                     .arg(listTurn.size());
        return false;
    }
    QList<double> listPx, listPy, listAx, listAy;  // 20261126 ZJH 平移点：图上位置、轴位
    for (const qsizetype i : listMove) {
        listPx.append(listPoints[i].dPxX);
        listPy.append(listPoints[i].dPxY);
        listAx.append(listPoints[i].dAxisX);
        listAy.append(listPoints[i].dAxisY);
    }
    // 20261126 ZJH Mark 在各点的图上位置排成一条线（或没动）、平台没走开：算不出两个方向的比例
    if (!spreadOk(listPx, listPy)) {
        strErr =
            QStringLiteral("Mark 在九点平移各点的图上位置排成了一条线（或没动），算不出换算：检查步长和 Mark 模板");
        return false;
    }
    if (!spreadOk(listAx, listAy)) {
        strErr = QStringLiteral("九点平移各点的轴位没有走开，算不出换算：检查 PLC 写的当前轴位");
        return false;
    }
    // 20261126 ZJH HALCON 自检没过（没装、没许可）：不碰它
    QString strWhy;
    if (!halconRuntimeOk(strWhy)) {
        strErr = QStringLiteral("HALCON 用不了（%1），做不了对位标定").arg(strWhy);
        return false;
    }
    AlignCalib calib;
    double dConstX = 0, dConstY = 0;   // 20261126 ZJH 拟合出来的常数项：线性部分 · 像素 + 它 = 轴位
    QList<double> listFitX, listFitY;  // 20261126 ZJH 平移点按拟合换出来的轴位（算残差）
    try {
        // 20261126 ZJH Mark 跟着平台走：Mark 的平台坐标 = 常数 + 轴位。拿（像素，轴位）拟合仿射，线性部分就是要的换算
        HTuple htHom;
        VectorToHomMat2d(toTuple(listPx), toTuple(listPy), toTuple(listAx), toTuple(listAy), &htHom);
        calib.dA = htHom[0].D();
        calib.dB = htHom[1].D();
        dConstX = htHom[2].D();
        calib.dD = htHom[3].D();
        calib.dE = htHom[4].D();
        dConstY = htHom[5].D();
        HTuple htFitX, htFitY;
        AffineTransPoint2d(htHom, toTuple(listPx), toTuple(listPy), &htFitX, &htFitY);
        for (Hlong i = 0; i < htFitX.Length(); ++i) {
            listFitX.append(htFitX[i].D());
            listFitY.append(htFitY[i].D());
        }
    } catch (const HException& ex) {
        strErr = halconWhy(ex, QStringLiteral("拟合对位标定"));
        return false;
    }
    // 20261126 ZJH 线性部分不可逆、不是数：用不了
    const double dDet = calib.dA * calib.dE - calib.dB * calib.dD;
    if (!std::isfinite(dDet) || dDet == 0 || listFitX.size() != listMove.size()) {
        strErr = QStringLiteral("对位标定的换算算不出来（线性部分不可逆）：检查步长和 PLC 写的当前轴位");
        return false;
    }
    calib.nImageWidth = nImageWidth;
    calib.nImageHeight = nImageHeight;
    calib.nThetaSign = 1;  // 20261126 ZJH 先占位（下面换算残差要 calib 的线性部分），方向在后面定
    calib.listPoints = listPoints;
    // 20261126 ZJH 平移点的残差：拟合出来的轴位和实际差多少 mm，再换成像素
    double dSumSq = 0;  // 20261126 ZJH 残差平方和（像素²）
    for (qsizetype n = 0; n < listMove.size(); ++n) {
        AlignCalibPoint& point = calib.listPoints[listMove[n]];
        const QPointF ptResPx = stageToPixelDelta(calib, QPointF(listFitX[n] - listAx[n], listFitY[n] - listAy[n]));
        point.dResidualPx = std::hypot(ptResPx.x(), ptResPx.y());
        dSumSq += point.dResidualPx * point.dResidualPx;
    }
    calib.dRmsPx = std::sqrt(dSumSq / static_cast<double>(listMove.size()));

    // 20261126 ZJH ---- 旋转：标定起点的 θ、Mark 的角度取九点平移各点的平均（九点里 θ 不动）
    const double dTheta0First = listPoints[listMove.first()].dAxisT;
    const double dAngle0First = listPoints[listMove.first()].dPxAngle;
    double dTheta0 = 0, dAngle0 = 0;
    for (const qsizetype i : listMove) {
        dTheta0 += wrapDeg(listPoints[i].dAxisT - dTheta0First);  // 20261126 ZJH 相对第一个点折一下再平均（防跨 ±180°）
        dAngle0 += wrapDeg(listPoints[i].dPxAngle - dAngle0First);
    }
    dTheta0 = dTheta0First + dTheta0 / static_cast<double>(listMove.size());
    dAngle0 = dAngle0First + dAngle0 / static_cast<double>(listMove.size());
    // 20261126 ZJH 每个旋转点：转了多少度 α；v = 按九点的换算算出来的“轴位” − 实际轴位（把 X、Y 的走位去掉，只剩转出来的那一段）
    QList<double> listAlphaDeg;
    QList<QPointF> listV;
    double dSumAlphaSq = 0;    // 20261126 ZJH Σα²（度²）
    double dSumTurnAlpha = 0;  // 20261126 ZJH Σ（Mark 自己在平台坐标里转了多少度 × α）
    int nTurnSame = 0;         // 20261127 ZJH 几个旋转点上 Mark 的转向和平台转的方向一样
    int nTurnOpposite = 0;     // 20261127 ZJH 几个相反
    const double dStageAngle0 = pixelAngleToStage(calib, dAngle0);
    for (const qsizetype i : listTurn) {
        const AlignCalibPoint& point = listPoints[i];
        const double dAlpha = wrapDeg(point.dAxisT - dTheta0);
        listAlphaDeg.append(dAlpha);
        listV.append(QPointF(calib.dA * point.dPxX + calib.dB * point.dPxY + dConstX - point.dAxisX,
                             calib.dD * point.dPxX + calib.dE * point.dPxY + dConstY - point.dAxisY));
        dSumAlphaSq += dAlpha * dAlpha;
        const double dTurn = wrapDeg(pixelAngleToStage(calib, point.dPxAngle) - dStageAngle0);
        dSumTurnAlpha += dTurn * dAlpha;
        nTurnSame += dTurn * dAlpha > 0 ? 1 : 0;
        nTurnOpposite += dTurn * dAlpha < 0 ? 1 : 0;
    }
    // 20261126 ZJH 旋转点的角度都没变：解不出旋转中心
    if (!(dSumAlphaSq > 1e-12)) {
        strErr = QStringLiteral("四点旋转各点的角度没有变化，算不出旋转中心：检查 PLC 写的当前角度和旋转步距");
        return false;
    }
    const RotateFit fitPlus = fitRotate(listV, listAlphaDeg, 1);
    const RotateFit fitMinus = fitRotate(listV, listAlphaDeg, -1);
    // 20261126 ZJH 残差换成像素的 RMS（两个方向各一个）
    const auto rmsPxOf = [&](const RotateFit& fit) {
        double dSum = 0;
        for (const QPointF& ptErr : fit.listErr) {
            const QPointF ptPx = stageToPixelDelta(calib, ptErr);
            dSum += ptPx.x() * ptPx.x() + ptPx.y() * ptPx.y();
        }
        return std::sqrt(dSum / static_cast<double>(fit.listErr.size()));
    };
    const double dRmsPlus = rmsPxOf(fitPlus);
    const double dRmsMinus = rmsPxOf(fitMinus);
    // 20261126 ZJH θ 往哪边转。只看一个点画的弧，一阶上分不出“这边的中心逆时针转”和“对面的中心顺时针转”，所以要两样旁证：
    // ① Mark 自己的角度跟着往哪边变（比值该是 ±1；圆形 Mark 角度不变，看不出）
    const double dAngleRatio = dSumTurnAlpha / dSumAlphaSq;
    int nByAngle = 0;
    if (std::abs(dAngleRatio) >= s_dAngleCueNone) {
        const bool bConsistent = nTurnSame == 0 || nTurnOpposite == 0;  // 20261127 ZJH 各旋转点方向一致
        // 20261127 ZJH Mark 的角度在变，可变的量和平台转的角度对不上：多半是 PLC 写的当前角度单位、倍率不对
        // （那样旋转中心会按倍率错位，而残差是二阶量、拦不住），或者 Mark 找得不稳。不认
        if (std::abs(dAngleRatio) < s_dAngleCueLow || std::abs(dAngleRatio) > s_dAngleCueHigh || !bConsistent) {
            strErr = QStringLiteral(
                         "旋转时 Mark 自己转的角度和平台转的角度对不上（是平台的 %1 倍，该是 1 倍左右%2）："
                         "检查 PLC 写的当前角度的单位和倍率、旋转步距是不是太小、标定 Mark 找得稳不稳")
                         .arg(std::abs(dAngleRatio), 0, 'f', 2)
                         .arg(bConsistent ? QString() : QStringLiteral("，而且各点方向不一致"));
            return false;
        }
        nByAngle = dAngleRatio > 0 ? 1 : -1;
    }
    // ② 弧往哪边弯（转错方向时残差明显大；弧太短看不出）
    const double dRmsBest = std::min(dRmsPlus, dRmsMinus);
    const double dRmsWorst = std::max(dRmsPlus, dRmsMinus);
    const int nByCurve = dRmsWorst > s_dCurveCueTimes * dRmsBest + s_dCurveCuePx ? (dRmsPlus < dRmsMinus ? 1 : -1) : 0;
    if (nByAngle == 0 && nByCurve == 0) {
        strErr = QStringLiteral(
            "分不出平台 θ 往哪边转：旋转时 Mark 自己的角度没跟着变（圆形的 Mark？），转出来的弧又太短。"
            "把旋转步距加大，或者换一个有方向的标定 Mark 重新训练");
        return false;
    }
    if (nByAngle != 0 && nByCurve != 0 && nByAngle != nByCurve) {
        strErr = QStringLiteral(
            "平台 θ 往哪边转，两样对不上：看 Mark 自己的角度是一个方向，看弧的弯向是另一个方向。"
            "检查 PLC 写的当前角度、标定 Mark 找得稳不稳，再标定一次");
        return false;
    }
    calib.nThetaSign = nByAngle != 0 ? nByAngle : nByCurve;
    const RotateFit& fit = calib.nThetaSign > 0 ? fitPlus : fitMinus;
    // 20261126 ZJH 常数项：九点拟合的常数 + Mark 相对旋转中心的位置——这样换出来的就是“原点在轴位 0、0 时旋转中心”的平台坐标
    calib.dC = dConstX + fit.ptArm.x();
    calib.dF = dConstY + fit.ptArm.y();
    dSumSq = 0;
    for (qsizetype n = 0; n < listTurn.size(); ++n) {
        AlignCalibPoint& point = calib.listPoints[listTurn[n]];
        const QPointF ptResPx = stageToPixelDelta(calib, fit.listErr[n]);
        point.dResidualPx = std::hypot(ptResPx.x(), ptResPx.y());
        dSumSq += point.dResidualPx * point.dResidualPx;
    }
    calib.dRotRmsPx = std::sqrt(dSumSq / static_cast<double>(listTurn.size()));
    calibOut = calib;
    // 20261126 ZJH 有点离群：不能用，说清第几点、残差多少
    double dWorst = -1;    // 20261126 ZJH 最大的残差
    qsizetype nWorst = 0;  // 20261126 ZJH 是第几个点（从 0 起）
    for (qsizetype i = 0; i < calib.listPoints.size(); ++i) {
        if (calib.listPoints[i].dResidualPx > dWorst) {
            dWorst = calib.listPoints[i].dResidualPx;
            nWorst = i;
        }
    }
    if (dWorst > dMaxResPx) {
        strErr = QStringLiteral("第 %1 点（%2）离群：残差 %3 像素，超过上限 %4 像素（平移 RMS %5、旋转 RMS %6 像素）")
                     .arg(nWorst + 1)
                     .arg(calib.listPoints[nWorst].bRotate ? QStringLiteral("旋转") : QStringLiteral("平移"))
                     .arg(dWorst, 0, 'f', 3)
                     .arg(dMaxResPx, 0, 'f', 3)
                     .arg(calib.dRmsPx, 0, 'f', 3)
                     .arg(calib.dRotRmsPx, 0, 'f', 3);
        return false;
    }
    return true;
}

bool fitRigid(const QList<QPointF>& listFrom, const QList<QPointF>& listTo, const QString& strMethod, double& dPhiDeg,
              QPointF& ptShift, QString& strErr) {
    const qsizetype nCount = listFrom.size();
    if (nCount < s_nMinPoints || listTo.size() != nCount) {
        strErr = QStringLiteral("对位要 %1 个点及以上，对象点和目标点一样多（现在 %2 对 %3）")
                     .arg(s_nMinPoints)
                     .arg(nCount)
                     .arg(listTo.size());
        return false;
    }
    // 20261126 ZJH 各点不能挤在一处（挤在一处定不出转角）
    double arrSpread[2] = {0, 0};  // 20261202 ZJH 对象点、目标点各自离第一个点最远的有多远
    int nWhich = 0;  // 20261202 ZJH 现在看的是对象点（0）还是目标点（1）；两个实参可能是同一个表，不能比地址
    for (const QList<QPointF>* pList : {&listFrom, &listTo}) {
        double dSpread = 0;  // 20261126 ZJH 离第一个点最远的有多远
        for (const QPointF& pt : *pList) {
            dSpread = std::max(dSpread, std::hypot(pt.x() - pList->first().x(), pt.y() - pList->first().y()));
        }
        arrSpread[nWhich] = dSpread;
        if (!(dSpread > 1e-6)) {
            strErr =
                nWhich == 0
                    ? QStringLiteral(
                          "几个对象点挤在同一个位置，定不出角度：检查对位点的工具是不是找到了同一个 Mark、轴位写对没有")
                    : QStringLiteral(
                          "几个目标点挤在同一个位置，定不出角度：检查对位点的工具是不是找到了同一个 "
                          "Mark、轴位写对没有");
            return false;
        }
        ++nWhich;
    }
    // 20261202 ZJH 评审改：对象点摊开的大小和目标点差了一倍以上——不是同一样东西（找错了 Mark、几个拍照位拍到的是
    // 同一个 Mark 只差一点噪声）。只查“不重合”拦不住真相机上差几个像素的假两点，拟合出来的转角是噪声定的
    if (arrSpread[0] < 0.5 * arrSpread[1] || arrSpread[0] > 2.0 * arrSpread[1]) {
        strErr = QStringLiteral(
                     "对象点之间最远 %1 mm、目标点之间最远 %2 mm，差了一倍以上，定不出角度："
                     "检查对位点的工具是不是找错了 Mark（或者几个拍照位拍到的是同一个 Mark）、轴位写对没有")
                     .arg(arrSpread[0], 0, 'f', 3)
                     .arg(arrSpread[1], 0, 'f', 3);
        return false;
    }
    if (strMethod == QStringLiteral("diag")) {
        // 20261202 ZJH 对角线交点对中心：只有 4 个点；点 1、3 一条对角线，点 2、4 另一条
        if (nCount != 4) {
            strErr = QStringLiteral("“对角线交点对中心”只有 4 个点能算（现在 %1 个）").arg(nCount);
            return false;
        }
        QPointF arrCentre[2];     // 20261202 ZJH 对象、目标各自的对角线交点
        double arrCross[2]{};     // 20261202 ZJH 两条对角线的叉积（符号 = 4 个点绕的方向）
        double arrAngle[2][2]{};  // 20261202 ZJH [对象 / 目标][哪条对角线] 的方向（度）
        const QList<QPointF>* arrLists[2] = {&listFrom, &listTo};
        for (int k = 0; k < 2; ++k) {
            const QList<QPointF>& list = *arrLists[k];
            const QPointF ptD1 = list[2] - list[0];  // 20261202 ZJH 点 1 → 点 3
            const QPointF ptD2 = list[3] - list[1];  // 20261202 ZJH 点 2 → 点 4
            const double dCross = ptD1.x() * ptD2.y() - ptD1.y() * ptD2.x();
            const QPointF ptGap = list[1] - list[0];
            // 20261202 ZJH 交点在两条对角线上各走了几成（都要落在 0 ~ 1 之间才是“对角线相交”）
            const double dT = std::abs(dCross) > 1e-12 ? (ptGap.x() * ptD2.y() - ptGap.y() * ptD2.x()) / dCross : -1;
            const double dU = std::abs(dCross) > 1e-12 ? (ptGap.x() * ptD1.y() - ptGap.y() * ptD1.x()) / dCross : -1;
            if (!(dT > 0 && dT < 1 && dU > 0 && dU < 1)) {
                strErr = QStringLiteral(
                             "%1的点 1、3 和点 2、4 两条连线不相交：“对角线交点对中心”要 4 个点绕一圈按顺序排"
                             "（点 1、3 是对角，点 2、4 是对角），把对位点的顺序调一下")
                             .arg(k == 0 ? QStringLiteral("对象") : QStringLiteral("目标"));
                return false;
            }
            arrCentre[k] = list[0] + ptD1 * dT;
            arrCross[k] = dCross;
            arrAngle[k][0] = std::atan2(ptD1.y(), ptD1.x()) * 180.0 / s_dPi;
            arrAngle[k][1] = std::atan2(ptD2.y(), ptD2.x()) * 180.0 / s_dPi;
        }
        // 20261202 ZJH 评审改：对象的 4 个点和目标的 4 个点绕的方向相反（一边顺时针排、一边逆时针排）：点 2、4 对反了，
        // 两条对角线算出来的转角差 180°，平均出来差 90° 还不报错——明确失败
        if ((arrCross[0] > 0) != (arrCross[1] > 0)) {
            strErr = QStringLiteral(
                "对象的 4 个点和目标的 4 个点绕的方向不一样（一边顺时针、一边逆时针）：把其中一边对位点的顺序倒过来");
            return false;
        }
        // 20261202 ZJH 转角 = 两条对角线各自转了多少的平均（第二个差折到离第一个最近的那一圈再平均，不会在 ±180° 上跳）
        const double dTurn1 = wrapDeg(arrAngle[1][0] - arrAngle[0][0]);
        const double dTurn2 = dTurn1 + wrapDeg(arrAngle[1][1] - arrAngle[0][1] - dTurn1);
        dPhiDeg = wrapDeg((dTurn1 + dTurn2) / 2.0);
        const double dRad = dPhiDeg * s_dPi / 180.0;
        const QPointF ptTurned(std::cos(dRad) * arrCentre[0].x() - std::sin(dRad) * arrCentre[0].y(),
                               std::sin(dRad) * arrCentre[0].x() + std::cos(dRad) * arrCentre[0].y());
        ptShift = arrCentre[1] - ptTurned;
        return true;
    }
    if (strMethod != QStringLiteral("lsq")) {
        strErr = QStringLiteral("对位算法“%1”不认识").arg(strMethod);
        return false;
    }
    QString strWhy;
    if (!halconRuntimeOk(strWhy)) {
        strErr = QStringLiteral("HALCON 用不了（%1），算不了对位").arg(strWhy);
        return false;
    }
    QList<double> listPx, listPy, listQx, listQy;
    for (qsizetype i = 0; i < nCount; ++i) {
        listPx.append(listFrom[i].x());
        listPy.append(listFrom[i].y());
        listQx.append(listTo[i].x());
        listQy.append(listTo[i].y());
    }
    try {
        // 20261126 ZJH 刚体变换（只有旋转和平移）：对象点 → 目标点，最小二乘
        HTuple htHom;
        VectorToRigid(toTuple(listPx), toTuple(listPy), toTuple(listQx), toTuple(listQy), &htHom);
        dPhiDeg = std::atan2(htHom[3].D(), htHom[0].D()) * 180.0 / s_dPi;
        ptShift = QPointF(htHom[2].D(), htHom[5].D());
    } catch (const HException& ex) {
        strErr = halconWhy(ex, QStringLiteral("算对位补偿"));
        return false;
    }
    return true;
}

Solution solveStation(const StationInput& input) {
    Solution solution;
    const StationAlign& setting = input.setting;
    // 20261202 ZJH 设置本身不对（方式不在 2 ~ 5、对角线配了不是 4V4、相机移动配了现拍）：明确回参数错
    if (!checkStation(setting, solution.strWhy)) {
        solution.nCode = shot_code::s_nBadParam;
        return solution;
    }
    const bool bMoving = setting.isMoving();
    const QString strMode = modeName(setting.nPairs);
    // 20261202 ZJH 一个点：哪台相机的图上、图里的位置、拍它那一刻的轴位
    struct Flat {
        Point point;
        StagePose pose;
    };
    const auto flatten = [](const QList<Capture>& listCaptures) {
        QList<Flat> listOut;
        for (const Capture& capture : listCaptures) {
            for (const Point& point : capture.listPoints) {
                listOut.append(Flat{point, capture.pose});
            }
        }
        return listOut;
    };
    const QList<Flat> listObject = flatten(input.listObject);
    // 20261202 ZJH 对象点的个数要和对位方式对得上
    if (listObject.size() != setting.nPairs) {
        solution.nCode = shot_code::s_nNotTrained;
        solution.strWhy = QStringLiteral("对位方式是 %1，要 %2 个对象点，这次拍到 %3 个")
                              .arg(strMode)
                              .arg(setting.nPairs)
                              .arg(listObject.size());
        return solution;
    }
    QList<Point> listObjectPoints;  // 20261202 ZJH 各对象点（和示教的目标比用）
    for (const Flat& flat : listObject) {
        listObjectPoints.append(flat.point);
    }
    const QList<Flat> listLive = flatten(input.listTarget);
    if (setting.isLive()) {
        // 20261202 ZJH 目标现拍：目标点的个数也要对得上
        if (listLive.size() != setting.nPairs) {
            solution.nCode = shot_code::s_nNotTrained;
            solution.strWhy = QStringLiteral("对位方式是 %1、目标现拍，要 %2 个目标点，这次拍到 %3 个")
                                  .arg(strMode)
                                  .arg(setting.nPairs)
                                  .arg(listLive.size());
            return solution;
        }
    } else if (!targetsMatch(input.recipe.listTargets, listObjectPoints, solution.strWhy)) {
        // 20261126 ZJH 没示教、示教以后改过对位点：要重新示教
        solution.nCode = shot_code::s_nNotTrained;
        return solution;
    }
    QList<QPointF> listP;  // 20261202 ZJH 刚体变换的起点
    QList<QPointF> listQ;  // 20261202 ZJH 刚体变换的终点
    int nThetaSign = 1;    // 20261126 ZJH 平台 θ 的方向（相机移动的机构在机台坐标里算，取 +1）
    if (!bMoving) {
        // ---- 相机固定、平台带着产品动
        const StagePose poseRef = input.listObject.last().pose;  // 20261202 ZJH 最后一次拍对象时平台在哪
        // 20261202 ZJH 抓对象的几个拍照位之间平台转过：各点不在同一个姿态下，合不到一起（平移过可以，下面各减各的轴位）。
        // 评审改：门槛取到位容差 θ（UVW 平台只平移时三根轴各自取整，换回来的 θ 会差一点点，写死 1e-6 就用不了）
        const double dTurnTol = std::max(1e-6, input.recipe.dTolT);
        for (const Capture& capture : input.listObject) {
            if (std::abs(capture.pose.dT - poseRef.dT) > dTurnTol) {
                solution.nCode = shot_code::s_nCalcFailed;
                solution.strWhy = QStringLiteral(
                                      "抓对象的几个拍照位之间平台转过（当前角度从 %1° 变成 %2°），合不到一起算："
                                      "拍完全部对象点以前平台不要转")
                                      .arg(capture.pose.dT)
                                      .arg(poseRef.dT);
                return solution;
            }
        }
        nThetaSign = 0;
        // 20261126 ZJH 取这台相机的对位标定；没做过、几台相机 θ 方向不一样都不能算
        const auto calibOf = [&](int nCameraId, const QString& strWho, AlignCalib& calibOut) {
            const auto itCalib = input.mapCalibs.constFind(nCameraId);
            if (itCalib == input.mapCalibs.cend() || !itCalib->isValid()) {
                solution.nCode = shot_code::s_nNotTrained;
                const QString strDetail = input.mapCalibWhy.value(nCameraId);
                solution.strWhy = strDetail.isEmpty() ? QStringLiteral("%1用的相机还没做对位标定").arg(strWho)
                                                      : QStringLiteral("%1用的%2").arg(strWho, strDetail);
                return false;
            }
            // 20261126 ZJH 两台相机标出来的 θ 方向相反：至少有一台标错了，不能混着算
            if (nThetaSign != 0 && nThetaSign != itCalib->nThetaSign) {
                solution.nCode = shot_code::s_nCalcFailed;
                solution.strWhy =
                    QStringLiteral("几台相机的对位标定里平台 θ 的方向不一样，至少有一台标错了：重新做对位标定");
                return false;
            }
            nThetaSign = itCalib->nThetaSign;
            calibOut = *itCalib;
            return true;
        };
        const QPointF ptRef(poseRef.dX, poseRef.dY);
        // 20261202 ZJH 评审改：目标示教时各拍照位是平台停在哪儿记的。对象点分几个拍照位抓、示教时平台在各拍照位之间
        // 平移过的（一台相机靠平台走位分别看几个 Mark），示教的像素不是同一个平台位置下的：都折到最后一个目标示教时的
        // 位置再用；没记下轴位（示教时没读到 PLC）又分了几个拍照位的，不能当它们是同一个位置拍的（硬规则 8）
        QPointF ptTaughtLast;      // 20261202 ZJH 最后一个目标示教时的轴位
        bool bTaughtAxes = false;  // 20261202 ZJH 示教的目标都记了轴位
        if (!setting.isLive()) {
            bTaughtAxes = true;
            for (const AlignTarget& target : input.recipe.listTargets) {
                // 20261127 ZJH 按“相机移动”的机构示教的目标：两种机构的目标不能混着用
                if (target.bCameraMoves) {
                    solution.nCode = shot_code::s_nNotTrained;
                    solution.strWhy = QStringLiteral("示教是按“相机移动”的机构做的，机构改过了，要重新示教");
                    return solution;
                }
                bTaughtAxes = bTaughtAxes && target.bHasAxis;
            }
            if (!bTaughtAxes && input.listObject.size() > 1) {
                solution.nCode = shot_code::s_nNotTrained;
                solution.strWhy = QStringLiteral(
                    "抓对象的拍照位不止一个，示教时要记下每个拍照位拍照时平台在哪，可当时没读到 PLC 的当前轴位："
                    "连上 PLC、让它把当前轴位写好，每个拍照位重新示教");
                return solution;
            }
            ptTaughtLast = QPointF(input.recipe.listTargets.last().dAxisX, input.recipe.listTargets.last().dAxisY);
        }
        for (qsizetype i = 0; i < listObject.size(); ++i) {
            AlignCalib calib;
            if (!calibOf(listObject[i].point.nCameraId, QStringLiteral("对象点 %1 ").arg(i + 1), calib)) {
                return solution;
            }
            // 20261126 ZJH 找到的位置按这台相机的标定换成平台坐标；旋转中心就在拍它那一刻的轴位上，减掉它
            const QPointF ptStage = pixelToStage(calib, listObject[i].point.ptPx);
            const QPointF ptRel = ptStage - QPointF(listObject[i].pose.dX, listObject[i].pose.dY);
            listP.append(ptRel);
            solution.listObjectMm.append(ptRel + ptRef);  // 20261202 ZJH 记录里写平台停在最后那个位置时它在哪
            // 20261126 ZJH 目标：示教的像素（按相机现在的标定换）或者现拍到的；目标不跟着平台动，减最后的轴位
            const QPointF ptTargetPx =
                setting.isLive() ? listLive[i].point.ptPx
                                 : QPointF(input.recipe.listTargets[i].dPxX, input.recipe.listTargets[i].dPxY);
            AlignCalib calibTarget = calib;
            if (setting.isLive() &&
                !calibOf(listLive[i].point.nCameraId, QStringLiteral("目标点 %1 ").arg(i + 1), calibTarget)) {
                return solution;
            }
            QPointF ptTarget = pixelToStage(calibTarget, ptTargetPx);
            // 20261202 ZJH 示教时这个拍照位的平台位置和最后一个不一样：折过去
            if (bTaughtAxes) {
                ptTarget -=
                    QPointF(input.recipe.listTargets[i].dAxisX, input.recipe.listTargets[i].dAxisY) - ptTaughtLast;
            }
            solution.listTargetMm.append(ptTarget);
            listQ.append(ptTarget - ptRef);
        }
    } else {
        // ---- 相机移动、产品不动：示教的点 → 现在的点，都在机台坐标里
        QList<QPointF> listTaught;  // 20261127 ZJH 示教时各点的机台坐标
        QList<QPointF> listNow;     // 20261127 ZJH 现在各点的机台坐标
        for (qsizetype i = 0; i < listObject.size(); ++i) {
            const auto itCalib = input.mapNine.constFind(listObject[i].point.nCameraId);
            // 20261127 ZJH 相机没做九点标定：换不成机台坐标
            if (itCalib == input.mapNine.cend() || !itCalib->isValid()) {
                solution.nCode = shot_code::s_nNotTrained;
                solution.strWhy =
                    QStringLiteral("对象点 %1 用的相机还没做九点标定（相机移动的机构靠它把图里的位置换成机台坐标）")
                        .arg(i + 1);
                return solution;
            }
            const AlignTarget& target = input.recipe.listTargets[i];
            // 20261127 ZJH 示教时没记下轴位（按“相机固定”的机构示教的）：两种机构的目标不能混着用
            if (!target.bHasAxis || !target.bCameraMoves) {
                solution.nCode = shot_code::s_nNotTrained;
                solution.strWhy = QStringLiteral("示教是按“相机固定”的机构做的，机构改过了，要重新示教");
                return solution;
            }
            listTaught.append(
                pixelToMachine(*itCalib, QPointF(target.dPxX, target.dPxY), QPointF(target.dAxisX, target.dAxisY)));
            listNow.append(pixelToMachine(*itCalib, listObject[i].point.ptPx,
                                          QPointF(listObject[i].pose.dX, listObject[i].pose.dY)));
        }
        // 20261127 ZJH 基准点 = 示教时各点的中心；各点都减掉它
        QPointF ptRef;
        for (const QPointF& pt : std::as_const(listTaught)) {
            ptRef += pt;
        }
        ptRef /= static_cast<double>(listTaught.size());
        for (qsizetype i = 0; i < listTaught.size(); ++i) {
            listP.append(listTaught[i] - ptRef);
            listQ.append(listNow[i] - ptRef);
        }
        solution.listObjectMm = listNow;
        solution.listTargetMm = listTaught;
    }
    double dPhiDeg = 0;  // 20261126 ZJH 要转多少度
    QPointF ptShift;     // 20261126 ZJH 转完还要平移多少
    if (!fitRigid(listP, listQ, setting.strMethod, dPhiDeg, ptShift, solution.strWhy)) {
        solution.nCode = shot_code::s_nCalcFailed;
        return solution;
    }
    // 20261126 ZJH 偏置、超限、形状、到位
    Solution finished = finishSolution(dPhiDeg, ptShift, nThetaSign, listP, listQ, input.recipe);
    finished.listObjectMm = solution.listObjectMm;
    finished.listTargetMm = solution.listTargetMm;
    return finished;
}

#else

// 20261126 ZJH 没有 HALCON 的构建：明确回失败（硬规则 8）
bool fitCalib(const QList<AlignCalibPoint>&, int, int, double, AlignCalib&, QString& strErr) {
    strErr = QStringLiteral("这台电脑没有 HALCON，做不了对位标定");
    return false;
}

bool fitRigid(const QList<QPointF>&, const QList<QPointF>&, const QString&, double&, QPointF&, QString& strErr) {
    strErr = QStringLiteral("这台电脑没有 HALCON，算不了对位");
    return false;
}

Solution solveStation(const StationInput&) {
    Solution solution;
    solution.nCode = shot_code::s_nCalcFailed;
    solution.strWhy = QStringLiteral("这台电脑没有 HALCON，算不了对位");
    return solution;
}

#endif

}  // namespace gw::align
