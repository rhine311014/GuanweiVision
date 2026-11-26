// 20261126 ZJH 蓝膜实现（docs/09）
#include "gw/core/BlueFilm.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "gw/core/AtomicFile.h"

#ifdef Q_OS_WIN
#include <io.h>
#else
#include <unistd.h>
#endif

namespace gw::bluefilm {

namespace {

constexpr double s_dPi = 3.14159265358979323846;
constexpr double s_dAngleTolDeg = 2.0;       // 20261126 ZJH 行列夹角允许偏离 90° 多少（docs/09 第 4 节）
constexpr double s_dLocalPitchAgree = 0.02;  // 20261126 ZJH 两头图里量的间距差不到这么多（比例）才拿来数行列
// 20261126 ZJH 图里量一个间距，就算两头量得一样，也当它有这么大的误差（比例：亚像素、镜头畸变、角上那颗不在视野中间）
constexpr double s_dLocalPitchFloor = 0.005;
// 20261126 ZJH 数行列时“间隔数 × 间距误差”最多到多少格才敢数（到 0.5 格就会数错一个，留一半余量）
constexpr double s_dCountMaxSlip = 0.25;
// 20261126 ZJH 角上那颗朝外要留几个间距的图：1 个是外面那一颗的中心，再加半个是它的外形
constexpr double s_dEdgePitches = 1.5;

// 20261126 ZJH 向量的长度、点积、叉积
double norm(const QPointF& pt) {
    return std::hypot(pt.x(), pt.y());
}
double dot(const QPointF& a, const QPointF& b) {
    return a.x() * b.x() + a.y() * b.y();
}
double cross(const QPointF& a, const QPointF& b) {
    return a.x() * b.y() - a.y() * b.x();
}

// 20261126 ZJH 视野中心（像素中心在整数坐标上，所以是 (宽 − 1) / 2）
QPointF imageCenter(int nWidth, int nHeight) {
    return {(nWidth - 1) / 2.0, (nHeight - 1) / 2.0};
}

// 20261126 ZJH 第 1 行第 1 列在哪个角 → 机台 X、Y 的正负（左 = −X，上 = +Y）
QPointF originSigns(const ArrayRecipe& recipe) {
    const bool bLeft = recipe.strOrigin == QStringLiteral("ul") || recipe.strOrigin == QStringLiteral("ll");
    const bool bUp = recipe.strOrigin == QStringLiteral("ul") || recipe.strOrigin == QStringLiteral("ur");
    return {bLeft ? -1.0 : 1.0, bUp ? 1.0 : -1.0};
}

// 20261126 ZJH 时间写成带毫秒的 ISO 串（落盘文件、结果文件用）
QString isoText(const QDateTime& dtTime) {
    return dtTime.isValid() ? dtTime.toString(Qt::ISODateWithMs) : QString();
}

// 20261126 ZJH CSV 的一格：有逗号、引号、换行的加引号
QString csvCell(const QString& strText) {
    if (strText.contains(QLatin1Char(',')) || strText.contains(QLatin1Char('"')) ||
        strText.contains(QLatin1Char('\n'))) {
        QString strQuoted = strText;
        strQuoted.replace(QLatin1Char('"'), QStringLiteral("\"\""));
        return QStringLiteral("\"%1\"").arg(strQuoted);
    }
    return strText;
}

// 20261126 ZJH 毫米数写 4 位小数
QString mmText(double dValue) {
    return QString::number(dValue, 'f', 4);
}

// 20261126 ZJH 同 isoText，直接出字节（整片结果文件一颗一行，几十万颗时 toString 太慢）；不是本地时间的照旧走 toString
QByteArray isoBytes(const QDateTime& dtTime) {
    if (!dtTime.isValid()) {
        return {};
    }
    if (dtTime.timeSpec() != Qt::LocalTime) {
        return dtTime.toString(Qt::ISODateWithMs).toLatin1();
    }
    const QDate date = dtTime.date();
    const QTime time = dtTime.time();
    char arrBuf[40];
    const int nLen = std::snprintf(arrBuf, sizeof(arrBuf), "%04d-%02d-%02dT%02d:%02d:%02d.%03d", date.year(),
                                   date.month(), date.day(), time.hour(), time.minute(), time.second(), time.msec());
    return QByteArray(arrBuf, nLen);
}

// 20261126 ZJH 整片结果文件的一行：晶粒号、行、列、X、Y（毫米 4 位小数），后面带逗号。
// 毫米数先乘一万取整再拆成整数、小数两段写（比按浮点格式化快一个量级）；太大、不是数的照旧走 number
void appendDieCells(QByteArray& baOut, const Die& die) {
    const auto mm = [](double dValue, char* pBuf, size_t nSize) {
        if (!std::isfinite(dValue) || std::abs(dValue) > 1e12) {
            return std::snprintf(pBuf, nSize, "%s", QByteArray::number(dValue, 'f', 4).constData());
        }
        const long long nScaled = std::llround(dValue * 10000.0);  // 20261126 ZJH 万分之一毫米
        const long long nAbs = nScaled < 0 ? -nScaled : nScaled;
        return std::snprintf(pBuf, nSize, "%s%lld.%04lld", nScaled < 0 ? "-" : "", nAbs / 10000, nAbs % 10000);
    };
    char arrX[48];
    char arrY[48];
    mm(die.ptAxis.x(), arrX, sizeof(arrX));
    mm(die.ptAxis.y(), arrY, sizeof(arrY));
    char arrBuf[160];
    const int nLen = std::snprintf(arrBuf, sizeof(arrBuf), "%d,%d,%d,%s,%s,", die.nNo, die.nRow, die.nCol, arrX, arrY);
    baOut.append(arrBuf, nLen);
}

const QByteArray s_baBom = QByteArrayLiteral("\xEF\xBB\xBF");  // 20261126 ZJH UTF-8 的 BOM（Excel 认中文）

}  // namespace

// ================================================================ 标定换算

QPointF pixelToCamera(const CameraCalib& calib, const QPointF& ptPx) {
    return {calib.dA * ptPx.x() + calib.dB * ptPx.y() + calib.dC, calib.dD * ptPx.x() + calib.dE * ptPx.y() + calib.dF};
}

QPointF mmToPixelDelta(const CameraCalib& calib, const QPointF& ptMm) {
    const double dDet = calib.dA * calib.dE - calib.dB * calib.dD;  // 20261126 ZJH isValid 保证不为 0
    return {(calib.dE * ptMm.x() - calib.dB * ptMm.y()) / dDet, (-calib.dD * ptMm.x() + calib.dA * ptMm.y()) / dDet};
}

QPointF pixelToNozzle(const Camera& camera, const QPointF& ptPx, const QPointF& ptAxis) {
    // 20261126 ZJH 走到「轴位 + 相对视野中心」时相机正对着它；吸嘴比相机偏出去一个吸嘴偏移，所以再减掉
    return ptAxis + pixelToCamera(camera.calib, ptPx) - QPointF(camera.dNozzleX, camera.dNozzleY);
}

std::pair<double, double> calibScale(const CameraCalib& calib) {
    // 20261126 ZJH 图上走一列、走一行，机台上各走多远
    return {std::hypot(calib.dA, calib.dD), std::hypot(calib.dB, calib.dE)};
}

std::pair<double, double> cameraMmPerPx(const Camera& camera) {
    return camera.calib.isValid() ? calibScale(camera.calib) : std::pair{camera.dMmPerPxX, camera.dMmPerPxY};
}

std::pair<double, double> shotMmPerPx(const Project& project, const Recipe& recipe, const Shot& shot) {
    if (shot.acquire.listCameraIds.size() == 1) {
        if (const Camera* pCamera = findCamera(project, shot.acquire.listCameraIds.first())) {
            const auto [dMmX, dMmY] = cameraMmPerPx(*pCamera);
            if (dMmX > 0 && dMmY > 0) {
                return {dMmX, dMmY};
            }
        }
    }
    return {recipe.dMmPerPxX, recipe.dMmPerPxY};
}

QList<QPointF> ninePointTargets(const QPointF& ptStart, double dStepMm) {
    // 20261126 ZJH 蛇形：下排从左到右、中排从右到左、上排从左到右；第 5 个点就是起点
    static const int s_arrOffsets[9][2] = {{-1, -1}, {0, -1}, {1, -1}, {1, 0}, {0, 0},
                                           {-1, 0},  {-1, 1}, {0, 1},  {1, 1}};
    QList<QPointF> listTargets;
    for (const auto& arrOffset : s_arrOffsets) {
        listTargets.append(ptStart + QPointF(arrOffset[0] * dStepMm, arrOffset[1] * dStepMm));
    }
    return listTargets;
}

bool fitCalib(const QList<CalibPoint>& listPoints, int nImageWidth, int nImageHeight, double dMaxResPx,
              CameraCalib& calibOut, QString& strErr) {
    const qsizetype nCount = listPoints.size();
    // 20261126 ZJH 仿射 6 个未知数，至少 3 个点
    if (nCount < 3 || nImageWidth < 1 || nImageHeight < 1) {
        strErr = QStringLiteral("标定点不够（%1 个，至少 3 个）").arg(nCount);
        return false;
    }
    // 20261126 ZJH Mark 固定在机台上、相机跟着轴走：Mark 相对视野中心的位置 = 常数 − 轴位。
    // 所以拟合「像素 → −轴位」的仿射，线性部分就是要的换算，常数项再按“视野中心换出来是 0”重新定
    double dMeanPx = 0, dMeanPy = 0, dMeanU = 0, dMeanV = 0;  // 20261126 ZJH 各量的平均（先减掉，数值稳）
    for (const CalibPoint& point : listPoints) {
        dMeanPx += point.dPxX;
        dMeanPy += point.dPxY;
        dMeanU += -point.dAxisX;
        dMeanV += -point.dAxisY;
    }
    dMeanPx /= nCount;
    dMeanPy /= nCount;
    dMeanU /= nCount;
    dMeanV /= nCount;
    double dSxx = 0, dSxy = 0, dSyy = 0, dSxu = 0, dSyu = 0, dSxv = 0, dSyv = 0;  // 20261126 ZJH 法方程的各项和
    for (const CalibPoint& point : listPoints) {
        const double dX = point.dPxX - dMeanPx;
        const double dY = point.dPxY - dMeanPy;
        const double dU = -point.dAxisX - dMeanU;
        const double dV = -point.dAxisY - dMeanV;
        dSxx += dX * dX;
        dSxy += dX * dY;
        dSyy += dY * dY;
        dSxu += dX * dU;
        dSyu += dY * dU;
        dSxv += dX * dV;
        dSyv += dY * dV;
    }
    const double dDet = dSxx * dSyy - dSxy * dSxy;
    // 20261126 ZJH 点在图里挤成一条线（或一个点）：算不出两个方向的比例
    if (!(dDet > 1e-9 * std::max(1.0, dSxx * dSyy)) || dSxx <= 0 || dSyy <= 0) {
        strErr = QStringLiteral("Mark 在各点的图上位置排成了一条线（或没动），算不出换算：检查步长和 Mark 模板");
        return false;
    }
    CameraCalib calib;
    calib.dA = (dSxu * dSyy - dSyu * dSxy) / dDet;
    calib.dB = (dSyu * dSxx - dSxu * dSxy) / dDet;
    calib.dD = (dSxv * dSyy - dSyv * dSxy) / dDet;
    calib.dE = (dSyv * dSxx - dSxv * dSxy) / dDet;
    // 20261126 ZJH 轴没动（步长为 0）或两个轴的走位在图上重合：线性部分不可逆
    if (calib.dA * calib.dE - calib.dB * calib.dD == 0) {
        strErr = QStringLiteral("各点的轴位没有变化，算不出换算：检查 PLC 写的当前轴位");
        return false;
    }
    const QPointF ptCenter = imageCenter(nImageWidth, nImageHeight);
    calib.dC = -(calib.dA * ptCenter.x() + calib.dB * ptCenter.y());  // 20261126 ZJH 视野中心换出来是 (0, 0)
    calib.dF = -(calib.dD * ptCenter.x() + calib.dE * ptCenter.y());
    calib.nImageWidth = nImageWidth;
    calib.nImageHeight = nImageHeight;
    // 20261126 ZJH 每点残差：拟合出来的位置和实际差多少 mm，再换成像素
    double dSumSq = 0;   // 20261126 ZJH 残差平方和
    double dWorst = -1;  // 20261126 ZJH 最大的残差
    qsizetype nWorst = 0;
    for (qsizetype i = 0; i < nCount; ++i) {
        CalibPoint point = listPoints[i];
        const double dX = point.dPxX - dMeanPx;
        const double dY = point.dPxY - dMeanPy;
        const QPointF ptResMm(calib.dA * dX + calib.dB * dY - (-point.dAxisX - dMeanU),
                              calib.dD * dX + calib.dE * dY - (-point.dAxisY - dMeanV));
        point.dResidualPx = norm(mmToPixelDelta(calib, ptResMm));
        dSumSq += point.dResidualPx * point.dResidualPx;
        if (point.dResidualPx > dWorst) {
            dWorst = point.dResidualPx;
            nWorst = i;
        }
        calib.listPoints.append(point);
    }
    calib.dRmsPx = std::sqrt(dSumSq / nCount);
    calibOut = calib;
    // 20261126 ZJH 有点离群：不能用，说清第几点、残差多少
    if (dWorst > dMaxResPx) {
        strErr = QStringLiteral("第 %1 点离群：残差 %2 像素，超过上限 %3 像素（整体 RMS %4 像素）")
                     .arg(nWorst + 1)
                     .arg(dWorst, 0, 'f', 3)
                     .arg(dMaxResPx, 0, 'f', 3)
                     .arg(calib.dRmsPx, 0, 'f', 3);
        return false;
    }
    return true;
}

void CalibRun::begin(int nStation, int nShot, int nCamera, const QPointF& ptStartAxis, double dStepMm) {
    *this = CalibRun{};
    bActive = true;
    nStationId = nStation;
    nShotNo = nShot;
    nCameraId = nCamera;
    listTargets = ninePointTargets(ptStartAxis, dStepMm);
    dtStart = QDateTime::currentDateTime();
}

double CalibRun::offTarget(const QPointF& ptAxis) const {
    const int nIndex = nextIndex();
    // 20261126 ZJH 没有该走的点了（不该走到这里）：当成差得很远
    if (nIndex < 0 || nIndex >= listTargets.size()) {
        return 1e9;
    }
    return norm(ptAxis - listTargets[nIndex]);
}

void CalibRun::addPoint(const QPointF& ptAxis, const QPointF& ptPx) {
    const int nIndex = nextIndex();
    if (nIndex < 0 || nIndex >= listTargets.size()) {
        return;  // 20261126 ZJH 已经收满
    }
    CalibPoint point;
    point.dTargetX = listTargets[nIndex].x();
    point.dTargetY = listTargets[nIndex].y();
    point.dAxisX = ptAxis.x();
    point.dAxisY = ptAxis.y();
    point.dPxX = ptPx.x();
    point.dPxY = ptPx.y();
    listPoints.append(point);
}

QByteArray calibCsv(const CalibRun& run, const CameraCalib& calib, bool bOk, const QString& strWhy) {
    QStringList listLines;
    listLines << QStringLiteral("点号,目标X,目标Y,实到X,实到Y,图上列,图上行,残差(像素)");
    // 20261126 ZJH 拟合过的点带残差；没走完就中止的只有原始点
    const QList<CalibPoint>& listPoints =
        calib.listPoints.size() == run.listPoints.size() ? calib.listPoints : run.listPoints;
    for (qsizetype i = 0; i < listPoints.size(); ++i) {
        const CalibPoint& point = listPoints[i];
        listLines << QStringLiteral("%1,%2,%3,%4,%5,%6,%7,%8")
                         .arg(i + 1)
                         .arg(mmText(point.dTargetX), mmText(point.dTargetY), mmText(point.dAxisX),
                              mmText(point.dAxisY))
                         .arg(point.dPxX, 0, 'f', 3)
                         .arg(point.dPxY, 0, 'f', 3)
                         .arg(point.dResidualPx, 0, 'f', 4);
    }
    listLines << QStringLiteral("结果,%1").arg(bOk ? QStringLiteral("成功")
                                                   : csvCell(QStringLiteral("失败：") + strWhy));
    listLines << QStringLiteral("整体RMS(像素),%1").arg(calib.dRmsPx, 0, 'f', 4);
    listLines << QStringLiteral("换算系数,%1,%2,%3,%4,%5,%6")
                     .arg(calib.dA, 0, 'g', 12)
                     .arg(calib.dB, 0, 'g', 12)
                     .arg(calib.dC, 0, 'g', 12)
                     .arg(calib.dD, 0, 'g', 12)
                     .arg(calib.dE, 0, 'g', 12)
                     .arg(calib.dF, 0, 'g', 12);
    return s_baBom + listLines.join(QStringLiteral("\r\n")).toUtf8() + QByteArrayLiteral("\r\n");
}

// ================================================================ 阵列和角

QPointF nominalColDir(const ArrayRecipe& recipe) {
    const QPointF ptSigns = originSigns(recipe);
    // 20261126 ZJH 列号从第 1 列那个角往对面增：行沿 X 时列号沿 X 变，否则沿 Y
    return recipe.bRowsAlongX ? QPointF(-ptSigns.x(), 0) : QPointF(0, -ptSigns.y());
}

QPointF nominalRowDir(const ArrayRecipe& recipe) {
    const QPointF ptSigns = originSigns(recipe);
    return recipe.bRowsAlongX ? QPointF(0, -ptSigns.y()) : QPointF(-ptSigns.x(), 0);
}

QPointF cornerOutward(const ArrayRecipe& recipe, int nCorner) {
    const bool bLastCol = nCorner == 2 || nCorner == 4;  // 20261126 ZJH 这个角在第 C 列
    const bool bLastRow = nCorner == 3 || nCorner == 4;  // 20261126 ZJH 这个角在第 R 行
    // 20261126 ZJH 在第 1 列的角朝列号减小的方向是外面，在第 C 列的朝增大的方向；行同理
    return nominalColDir(recipe) * (bLastCol ? 1.0 : -1.0) + nominalRowDir(recipe) * (bLastRow ? 1.0 : -1.0);
}

QList<int> cornersNeeded(const ArrayRecipe& recipe, const ArraySetting& setting) {
    // 20261126 ZJH 只有 1 行：角 1、角 2；只有 1 列：角 1、角 3
    if (recipe.nRows <= 1) {
        return {1, 2};
    }
    if (recipe.nCols <= 1) {
        return {1, 3};
    }
    return setting.bCheckCorner4 ? QList<int>{1, 2, 3, 4} : QList<int>{1, 2, 3};
}

CornerPick pickCornerDie(const QList<QPointF>& listPx, int nImageWidth, int nImageHeight, const Camera& camera,
                         const ArrayRecipe& recipe, int nCorner, const QPointF& ptAxis, int nMaxFind) {
    CornerPick pick;
    const CameraCalib& calib = camera.calib;
    // 20261126 ZJH 没做九点标定：换不了机台坐标
    if (!calib.isValid()) {
        pick.eStatus = CornerStatus::BadImage;
        pick.strWhy = QStringLiteral("%1还没做九点标定，换不了机台坐标").arg(camera.strName);
        return pick;
    }
    // 20261126 ZJH 图的大小和标定时不一样（改过相机的图像大小）：视野中心对不上，不能硬算
    if (nImageWidth != calib.nImageWidth || nImageHeight != calib.nImageHeight) {
        pick.eStatus = CornerStatus::BadImage;
        pick.strWhy = QStringLiteral("图的大小（%1 × %2）和九点标定时（%3 × %4）不一样，要重新标定")
                          .arg(nImageWidth)
                          .arg(nImageHeight)
                          .arg(calib.nImageWidth)
                          .arg(calib.nImageHeight);
        return pick;
    }
    if (listPx.isEmpty()) {
        pick.eStatus = CornerStatus::NoDie;
        pick.strWhy = QStringLiteral("角 %1 的图里一颗晶粒都没找到").arg(nCorner);
        return pick;
    }
    // 20261126 ZJH 找到的到了上限：定位工具按分数只留前这么多颗，角上那颗可能被挤掉了，不能拿剩下的里面最靠外的充数
    if (nMaxFind > 0 && listPx.size() >= nMaxFind) {
        pick.eStatus = CornerStatus::TooMany;
        pick.strWhy = QStringLiteral(
                          "角 %1 的图里晶粒到了「一张图最多找」的上限 %2 颗，可能没找全：把上限调大，"
                          "或者把视野调小、让一张图里整颗的晶粒少于这个数")
                          .arg(nCorner)
                          .arg(nMaxFind);
        return pick;
    }
    const QPointF ptOut = cornerOutward(recipe, nCorner);  // 20261126 ZJH 朝阵列外的方向
    double dBest = 0;                                      // 20261126 ZJH 最靠外的那颗在这个方向上的投影
    for (int i = 0; i < listPx.size(); ++i) {
        const double dProj = dot(pixelToCamera(calib, listPx[i]), ptOut);
        if (pick.nIndex < 0 || dProj > dBest) {
            dBest = dProj;
            pick.nIndex = i;
        }
    }
    pick.ptPx = listPx[pick.nIndex];
    pick.ptNozzle = pixelToNozzle(camera, pick.ptPx, ptAxis);
    // 20261126 ZJH 在这张图里量间距：角上那颗往阵列里面（列方向、行方向各一次）最近的那一颗离它多远
    {
        const bool bLastCol = nCorner == 2 || nCorner == 4;
        const bool bLastRow = nCorner == 3 || nCorner == 4;
        const QPointF ptInCol = nominalColDir(recipe) * (bLastCol ? -1.0 : 1.0);  // 20261126 ZJH 往里的列方向
        const QPointF ptInRow = nominalRowDir(recipe) * (bLastRow ? -1.0 : 1.0);  // 20261126 ZJH 往里的行方向
        const QPointF ptCorner = pixelToCamera(calib, pick.ptPx);
        double dCol = 0, dRow = 0;
        for (int i = 0; i < listPx.size(); ++i) {
            if (i == pick.nIndex) {
                continue;
            }
            const QPointF ptOff = pixelToCamera(calib, listPx[i]) - ptCorner;
            const double dDist = norm(ptOff);
            // 20261126 ZJH 朝这个方向（偏不到 30°）的才算这个方向的邻居，取最近的
            if (dot(ptOff, ptInCol) > dDist * 0.866 && (dCol == 0 || dDist < dCol)) {
                dCol = dDist;
            }
            if (dot(ptOff, ptInRow) > dDist * 0.866 && (dRow == 0 || dDist < dRow)) {
                dRow = dDist;
            }
        }
        pick.ptLocalPitch = QPointF(dCol, dRow);
    }
    // 20261126 ZJH 机台 X、Y 方向上相邻两颗隔多远（只有一行或一列时那个方向没有间距，借另一个方向的）
    double dPitchX = recipe.bRowsAlongX ? recipe.dPitchCol : recipe.dPitchRow;
    double dPitchY = recipe.bRowsAlongX ? recipe.dPitchRow : recipe.dPitchCol;
    dPitchX = dPitchX > 0 ? dPitchX : dPitchY;
    dPitchY = dPitchY > 0 ? dPitchY : dPitchX;
    // 20261126 ZJH 它朝外一个半间距的位置（X、Y 各看一次）要还在图里：朝外一个间距是外面那一颗（要是有）的中心，
    // 再加半个间距是那一颗的外形。整颗都在图里还没找到，才说明它真是最外面一颗；
    // 不够的话外面可能还有一颗没拍全（外形被图边切掉的轮廓匹配找不到），不猜
    const auto inImage = [&](const QPointF& pt) {
        return pt.x() >= 0 && pt.y() >= 0 && pt.x() <= nImageWidth - 1 && pt.y() <= nImageHeight - 1;
    };
    const QPointF ptOutX = pick.ptPx + mmToPixelDelta(calib, QPointF(ptOut.x() * dPitchX * s_dEdgePitches, 0));
    const QPointF ptOutY = pick.ptPx + mmToPixelDelta(calib, QPointF(0, ptOut.y() * dPitchY * s_dEdgePitches));
    if (!inImage(ptOutX) || !inImage(ptOutY)) {
        pick.eStatus = CornerStatus::NearEdge;
        pick.strWhy =
            QStringLiteral(
                "角 %1 上那颗贴着视野边（朝外留的图不到一个半间距），看不出是不是真的角：把这个角往视野中间挪")
                .arg(nCorner);
        return pick;
    }
    pick.eStatus = CornerStatus::Ok;
    return pick;
}

double corner4Tolerance(const ArrayRecipe& recipe, const ArraySetting& setting) {
    if (setting.dCheckTolMm > 0) {
        return setting.dCheckTolMm;
    }
    // 20261126 ZJH 没填：行距、列距里小的那个的 1/4（只有一个方向有间距就用它）
    const double dRow = recipe.dPitchRow > 0 ? recipe.dPitchRow : recipe.dPitchCol;
    const double dCol = recipe.dPitchCol > 0 ? recipe.dPitchCol : recipe.dPitchRow;
    return std::min(dRow, dCol) / 4.0;
}

ArraySolve solveArray(const ArrayRecipe& recipe, const ArraySetting& setting, const QMap<int, QPointF>& mapCorners,
                      const QMap<int, QPointF>& mapLocalPitch) {
    ArraySolve solve;
    // 20261126 ZJH 品种里行列数、间距没填好
    if (!recipe.isSet()) {
        solve.strWhy = QStringLiteral("品种里的行数、列数、间距还没填好");
        return solve;
    }
    // 20261126 ZJH 该拍的角要都有
    for (const int nCorner : cornersNeeded(recipe, setting)) {
        if (!mapCorners.contains(nCorner)) {
            solve.strWhy = QStringLiteral("角 %1 还没拍").arg(nCorner);
            return solve;
        }
    }
    const QPointF ptP1 = mapCorners.value(1);
    solve.grid.nRows = recipe.nRows;
    solve.grid.nCols = recipe.nCols;
    solve.grid.ptOrigin = ptP1;
    const double dTol = recipe.dTolPct / 100.0;  // 20261126 ZJH 间距容差（比例）
    // 20261126 ZJH 数一数两个角之间到底有几列（行）：两头那两张图里量的间距差不到 2% 时，拿它们的平均去除两个角的距离；
    // 数出来和品种里填的不一样就是行列数填错了（或者角找错了一颗）。量不到、两头差得多（扩膜不均）时不数。
    // 列（行）多了也不数：间隔数 × 间距误差到半格就会数错一个，好片会被误拦，所以“间隔数 × 误差”超过 1/4 格就只按容差查
    const auto checkCount = [&](int nCornerFar, bool bCol, int nCount, const QString& strName) {
        const QPointF ptA = mapLocalPitch.value(1);
        const QPointF ptB = mapLocalPitch.value(nCornerFar);
        const double dA = bCol ? ptA.x() : ptA.y();
        const double dB = bCol ? ptB.x() : ptB.y();
        if (dA <= 0 || dB <= 0 || std::abs(dA - dB) > s_dLocalPitchAgree * (dA + dB) / 2.0) {
            return true;
        }
        const double dMean = (dA + dB) / 2.0;
        const double dSpans = norm(mapCorners.value(nCornerFar) - ptP1) / dMean;
        // 20261126 ZJH 间距的误差：两头实测差多少，至少当它有 0.5%
        const double dRel = std::max(std::abs(dA - dB) / dMean, s_dLocalPitchFloor);
        if (std::max(dSpans, static_cast<double>(nCount - 1)) * dRel > s_dCountMaxSlip) {
            return true;
        }
        const int nSeen = static_cast<int>(std::lround(dSpans)) + 1;
        if (nSeen != nCount) {
            solve.strWhy =
                QStringLiteral(
                    "按图里量的间距，角 1 到角 %1 之间有 %2 %3，品种里填的是 %4 %3：%3数填错了，或者角找错了一颗")
                    .arg(nCornerFar)
                    .arg(nSeen)
                    .arg(strName)
                    .arg(nCount);
            return false;
        }
        return true;
    };
    // 20261126 ZJH 一个方向：实际间距在标称 ± 容差内、朝向和品种里设的一致（偏不到 45°）
    const auto checkAxis = [&](const QPointF& ptVec, double dNominal, const QPointF& ptNominalDir,
                               const QString& strName, const QString& strCountName, double& dPitchOut) {
        dPitchOut = norm(ptVec);
        if (std::abs(dPitchOut - dNominal) > dNominal * dTol) {
            solve.strWhy = QStringLiteral("实际%1 %2 mm，不在标称 %3 mm ± %4% 以内：多半是%5填错了，或者角找错了一颗")
                               .arg(strName)
                               .arg(dPitchOut, 0, 'f', 4)
                               .arg(dNominal, 0, 'f', 4)
                               .arg(recipe.dTolPct)
                               .arg(strCountName);
            return false;
        }
        const double dAlong = dot(ptVec, ptNominalDir);
        if (dAlong <= 0 || std::abs(cross(ptVec, ptNominalDir)) >= dAlong) {
            solve.strWhy = QStringLiteral(
                               "%1的方向和品种里设的阵列方向对不上：检查「第 1 行第 1 列在哪个角」「行沿 X 还是沿 Y」，"
                               "或者角拍反了")
                               .arg(strName.left(1));
            return false;
        }
        return true;
    };
    if (recipe.nCols > 1) {
        if (!checkCount(2, true, recipe.nCols, QStringLiteral("列"))) {
            return solve;
        }
        solve.grid.vecCol = (mapCorners.value(2) - ptP1) / static_cast<double>(recipe.nCols - 1);
        if (!checkAxis(solve.grid.vecCol, recipe.dPitchCol, nominalColDir(recipe), QStringLiteral("列距"),
                       QStringLiteral("列数"), solve.dPitchCol)) {
            return solve;
        }
    }
    if (recipe.nRows > 1) {
        if (!checkCount(3, false, recipe.nRows, QStringLiteral("行"))) {
            return solve;
        }
        solve.grid.vecRow = (mapCorners.value(3) - ptP1) / static_cast<double>(recipe.nRows - 1);
        if (!checkAxis(solve.grid.vecRow, recipe.dPitchRow, nominalRowDir(recipe), QStringLiteral("行距"),
                       QStringLiteral("行数"), solve.dPitchRow)) {
            return solve;
        }
    }
    if (recipe.nRows > 1 && recipe.nCols > 1) {
        // 20261126 ZJH 行和列的夹角要在 90° ± 2° 内
        const double dCos = dot(solve.grid.vecCol, solve.grid.vecRow) / (solve.dPitchCol * solve.dPitchRow);
        solve.dAngleDeg = std::acos(std::clamp(dCos, -1.0, 1.0)) * 180.0 / s_dPi;
        if (std::abs(solve.dAngleDeg - 90.0) > s_dAngleTolDeg) {
            solve.strWhy = QStringLiteral("行和列的夹角 %1°，不在 90° ± %2° 以内：有一个角找错了")
                               .arg(solve.dAngleDeg, 0, 'f', 2)
                               .arg(s_dAngleTolDeg);
            return solve;
        }
        // 20261126 ZJH 角 4 核对：实测和三点推出来的差
        if (setting.bCheckCorner4) {
            const double dTolMm = corner4Tolerance(recipe, setting);
            solve.dCorner4Diff = norm(mapCorners.value(4) - solve.grid.at(recipe.nRows, recipe.nCols));
            if (solve.dCorner4Diff > dTolMm) {
                solve.strWhy = QStringLiteral("阵列不规则：角 4 差 %1 mm（容差 %2 mm），这片不给取")
                                   .arg(solve.dCorner4Diff, 0, 'f', 4)
                                   .arg(dTolMm, 0, 'f', 4);
                return solve;
            }
        }
    }
    solve.bOk = true;
    return solve;
}

QList<std::pair<int, int>> pickOrder(int nRows, int nCols, int nStartCorner, bool bRowFirst) {
    QList<std::pair<int, int>> listOrder;
    if (nRows < 1 || nCols < 1) {
        return listOrder;
    }
    const bool bFromLastCol = nStartCorner == 2 || nStartCorner == 4;  // 20261126 ZJH 起点在第 C 列
    const bool bFromLastRow = nStartCorner == 3 || nStartCorner == 4;  // 20261126 ZJH 起点在第 R 行
    // 20261126 ZJH 外层走的那个方向几条、内层每条几颗（先行后列：外层是行；先列后行：外层是列）
    const int nOuter = bRowFirst ? nRows : nCols;
    const int nInner = bRowFirst ? nCols : nRows;
    const bool bOuterFromLast = bRowFirst ? bFromLastRow : bFromLastCol;
    const bool bInnerFromLast = bRowFirst ? bFromLastCol : bFromLastRow;
    listOrder.reserve(static_cast<qsizetype>(nOuter) * nInner);
    for (int i = 0; i < nOuter; ++i) {
        const int nOuterNo = bOuterFromLast ? nOuter - i : i + 1;
        // 20261126 ZJH 蛇形：偶数条照起点那头开始，奇数条反过来（走完一条就近接下一条）
        const bool bReverse = (i % 2 == 1) != bInnerFromLast;
        for (int k = 0; k < nInner; ++k) {
            const int nInnerNo = bReverse ? nInner - k : k + 1;
            listOrder.append(bRowFirst ? std::pair{nOuterNo, nInnerNo} : std::pair{nInnerNo, nOuterNo});
        }
    }
    return listOrder;
}

// ================================================================ 一片的取料状态

QString dieStateText(DieState eState) {
    switch (eState) {
        case DieState::Pending:
            return QStringLiteral("未取");
        case DieState::Given:
            return QStringLiteral("已给出");
        case DieState::Picked:
            return QStringLiteral("已取");
        case DieState::Failed:
            return QStringLiteral("取失败");
        case DieState::Unsure:
            return QStringLiteral("不确定");
    }
    return QStringLiteral("未取");
}

void Wafer::begin(const QString& strId, const QDateTime& dtStart, int nRecipeNo, const ArrayRecipe& recipe,
                  const ArraySetting& setting) {
    *this = Wafer{};
    m_strId = strId;
    m_dtStart = dtStart;
    m_nRecipeNo = nRecipeNo;
    m_recipe = recipe;
    m_setting = setting;
}

bool Wafer::cornersComplete() const {
    for (const int nCorner : cornersNeeded(m_recipe, m_setting)) {
        if (!m_mapCorners.contains(nCorner)) {
            return false;
        }
    }
    return started();
}

ArraySolve Wafer::finalize() {
    m_bReady = false;
    m_listDice.clear();
    m_nCursor = 0;
    m_nLastGiven = 0;
    m_solve = solveArray(m_recipe, m_setting, m_mapCorners, m_mapLocalPitch);
    // 20261126 ZJH 核对没过：这片不给取（硬规则 9）
    if (!m_solve.bOk) {
        return m_solve;
    }
    const QList<std::pair<int, int>> listOrder =
        pickOrder(m_recipe.nRows, m_recipe.nCols, m_setting.nStartCorner, m_setting.bRowFirst);
    m_listDice.reserve(listOrder.size());
    for (qsizetype i = 0; i < listOrder.size(); ++i) {
        Die die;
        die.nNo = static_cast<int>(i) + 1;
        die.nRow = listOrder[i].first;
        die.nCol = listOrder[i].second;
        die.ptAxis = m_solve.grid.at(die.nRow, die.nCol);
        m_listDice.append(die);
    }
    m_nPending = static_cast<int>(m_listDice.size());  // 20261126 ZJH 刚定好：全都没取
    m_bReady = true;
    return m_solve;
}

int Wafer::next(const QDateTime& dtNow, Die& dieOut, int& nRemainOut, QByteArray& baJournalOut) {
    baJournalOut.clear();
    if (!m_bReady) {
        return pick_code::s_nNotReady;
    }
    int nConfirmed = 0;  // 20261126 ZJH 这一次顺带确认取到的那颗
    // 20261126 ZJH 上一颗给出的还没确认：又来问下一颗，就当它取到了（问题 A7）
    if (m_nLastGiven > 0 && m_listDice[m_nLastGiven - 1].eState == DieState::Given) {
        m_listDice[m_nLastGiven - 1].eState = DieState::Picked;
        m_listDice[m_nLastGiven - 1].dtTime = dtNow;
        nConfirmed = m_nLastGiven;
    }
    // 20261126 ZJH 找下一颗没取的（取失败、不确定的跳过，不再给）
    while (m_nCursor < m_listDice.size() && m_listDice[m_nCursor].eState != DieState::Pending) {
        ++m_nCursor;
    }
    if (m_nCursor >= m_listDice.size()) {
        // 20261126 ZJH 没有了：刚确认的那颗单独记一行（没有下一颗的“给出”行来带它）
        if (nConfirmed > 0) {
            baJournalOut = QStringLiteral("C,%1,%2\n").arg(nConfirmed).arg(isoText(dtNow)).toUtf8();
        }
        return pick_code::s_nDone;
    }
    Die& die = m_listDice[m_nCursor];
    die.eState = DieState::Given;
    die.dtTime = dtNow;
    m_nLastGiven = die.nNo;
    ++m_nCursor;
    --m_nPending;  // 20261126 ZJH 没取的少一颗
    baJournalOut = QStringLiteral("G,%1,%2\n").arg(die.nNo).arg(isoText(dtNow)).toUtf8();
    dieOut = die;
    nRemainOut = m_nPending;  // 20261126 ZJH 剩几颗不含这颗
    return pick_code::s_nOk;
}

int Wafer::fail(int nDieNo, const QDateTime& dtNow, QByteArray& baJournalOut) {
    baJournalOut.clear();
    if (!m_bReady) {
        return pick_code::s_nNotReady;
    }
    // 20261126 ZJH 只认最近给出、还没确认的那一颗；别的号（没给过、早就确认了、已经记过失败）一律参数错
    if (nDieNo < 1 || nDieNo != m_nLastGiven || m_listDice[nDieNo - 1].eState != DieState::Given) {
        return pick_code::s_nBadParam;
    }
    m_listDice[nDieNo - 1].eState = DieState::Failed;
    m_listDice[nDieNo - 1].dtTime = dtNow;
    baJournalOut = QStringLiteral("F,%1,%2\n").arg(nDieNo).arg(isoText(dtNow)).toUtf8();
    return pick_code::s_nOk;
}

Wafer::Counts Wafer::counts() const {
    Counts counts;
    counts.nTotal = static_cast<int>(m_listDice.size());
    for (const Die& die : m_listDice) {
        switch (die.eState) {
            case DieState::Pending:
                ++counts.nPending;
                break;
            case DieState::Given:
                ++counts.nGiven;
                break;
            case DieState::Picked:
                ++counts.nPicked;
                break;
            case DieState::Failed:
                ++counts.nFailed;
                break;
            case DieState::Unsure:
                ++counts.nUnsure;
                break;
        }
    }
    return counts;
}

int Wafer::remaining() const {
    const Counts counts = this->counts();
    return counts.nPending + counts.nGiven;
}

QByteArray Wafer::journalHeader() const {
    QJsonObject objCorners;  // 20261126 ZJH 角号 -> [X, Y]
    for (auto it = m_mapCorners.cbegin(); it != m_mapCorners.cend(); ++it) {
        objCorners.insert(QString::number(it.key()), QJsonArray{it.value().x(), it.value().y()});
    }
    const QJsonObject objHeader{
        {QStringLiteral("v"), 1},
        {QStringLiteral("id"), m_strId},
        {QStringLiteral("start"), isoText(m_dtStart)},
        {QStringLiteral("recipe"), m_nRecipeNo},
        {QStringLiteral("rows"), m_recipe.nRows},
        {QStringLiteral("cols"), m_recipe.nCols},
        {QStringLiteral("pitchRow"), m_recipe.dPitchRow},
        {QStringLiteral("pitchCol"), m_recipe.dPitchCol},
        {QStringLiteral("tolPct"), m_recipe.dTolPct},
        {QStringLiteral("origin"), m_recipe.strOrigin},
        {QStringLiteral("rowsAlongX"), m_recipe.bRowsAlongX},
        {QStringLiteral("startCorner"), m_setting.nStartCorner},
        {QStringLiteral("rowFirst"), m_setting.bRowFirst},
        {QStringLiteral("checkCorner4"), m_setting.bCheckCorner4},
        {QStringLiteral("checkTolMm"), m_setting.dCheckTolMm},
        {QStringLiteral("corners"), objCorners},
        {QStringLiteral("stamp"), m_strStamp},  // 20261126 ZJH 按哪一份标定、吸嘴偏移、阵列尺寸算的
    };
    return QJsonDocument(objHeader).toJson(QJsonDocument::Compact) + '\n';
}

bool Wafer::restore(const QByteArray& baJournal, QList<int>& listUnsureOut, QByteArray& baRewriteOut, QString& strErr) {
    listUnsureOut.clear();
    baRewriteOut.clear();
    const QList<QByteArray> listLines = baJournal.split('\n');
    // 20261126 ZJH 头一行：片号、阵列、各角
    QJsonParseError parseErr;
    const QJsonDocument docHeader = QJsonDocument::fromJson(listLines.value(0), &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !docHeader.isObject()) {
        strErr = QStringLiteral("头一行读不出来（%1）").arg(parseErr.errorString());
        return false;
    }
    const QJsonObject objHeader = docHeader.object();
    if (objHeader.value(QStringLiteral("v")).toInt() != 1 ||
        objHeader.value(QStringLiteral("id")).toString().isEmpty()) {
        strErr = QStringLiteral("头一行不是这个版本写的");
        return false;
    }
    ArrayRecipe recipe;
    recipe.nRows = objHeader.value(QStringLiteral("rows")).toInt();
    recipe.nCols = objHeader.value(QStringLiteral("cols")).toInt();
    recipe.dPitchRow = objHeader.value(QStringLiteral("pitchRow")).toDouble();
    recipe.dPitchCol = objHeader.value(QStringLiteral("pitchCol")).toDouble();
    recipe.dTolPct = objHeader.value(QStringLiteral("tolPct")).toDouble();
    recipe.strOrigin = objHeader.value(QStringLiteral("origin")).toString();
    recipe.bRowsAlongX = objHeader.value(QStringLiteral("rowsAlongX")).toBool();
    ArraySetting setting;
    setting.nStartCorner = objHeader.value(QStringLiteral("startCorner")).toInt();
    setting.bRowFirst = objHeader.value(QStringLiteral("rowFirst")).toBool();
    setting.bCheckCorner4 = objHeader.value(QStringLiteral("checkCorner4")).toBool();
    setting.dCheckTolMm = objHeader.value(QStringLiteral("checkTolMm")).toDouble();
    Wafer wafer;  // 20261126 ZJH 先恢复到局部，全部读对了才交出去
    wafer.begin(objHeader.value(QStringLiteral("id")).toString(),
                QDateTime::fromString(objHeader.value(QStringLiteral("start")).toString(), Qt::ISODateWithMs),
                objHeader.value(QStringLiteral("recipe")).toInt(), recipe, setting);
    wafer.m_strStamp = objHeader.value(QStringLiteral("stamp")).toString();
    const QJsonObject objCorners = objHeader.value(QStringLiteral("corners")).toObject();
    for (auto it = objCorners.constBegin(); it != objCorners.constEnd(); ++it) {
        const QJsonArray arrPoint = it.value().toArray();
        if (arrPoint.size() != 2) {
            strErr = QStringLiteral("角 %1 的坐标不对").arg(it.key());
            return false;
        }
        wafer.setCorner(it.key().toInt(), QPointF(arrPoint[0].toDouble(), arrPoint[1].toDouble()));
    }
    // 20261126 ZJH 落盘时阵列是定好了的：按记下的角重新算，算不出说明文件不对
    const ArraySolve solve = wafer.finalize();
    if (!solve.bOk) {
        strErr = QStringLiteral("记下的角定不出阵列（%1）").arg(solve.strWhy);
        return false;
    }
    bool bTorn = false;                                       // 20261126 ZJH 最后一行没写完（写到一半断电）
    QByteArray baKept = listLines.value(0).trimmed() + '\n';  // 20261126 ZJH 读得出的内容：头一行 + 下面每一行
    qsizetype nScan = 0;  // 20261126 ZJH 这个下标之前的都不是“未取”了（查缺行用，只往前走）
    for (qsizetype i = 1; i < listLines.size(); ++i) {
        const QByteArray baLine = listLines[i].trimmed();
        if (baLine.isEmpty()) {
            continue;
        }
        const bool bLast = i == listLines.size() - 1;  // 20261126 ZJH 后面没有换行：这一行可能没写完
        const QList<QByteArray> listParts = baLine.split(',');
        bool bNoOk = false;
        const int nNo = listParts.value(1).toInt(&bNoOk);
        const QDateTime dtTime = QDateTime::fromString(QString::fromUtf8(listParts.value(2)), Qt::ISODateWithMs);
        const char chKind = listParts.value(0).size() == 1 ? listParts.value(0).at(0) : '?';
        const bool bKnown = chKind == 'G' || chKind == 'F' || chKind == 'C' || chKind == 'U';
        if (!bKnown || !bNoOk || nNo < 1 || nNo > wafer.m_listDice.size() || listParts.size() != 3 ||
            !dtTime.isValid()) {
            // 20261126 ZJH 最后一行残缺：断电时正写到一半，按“可能给出了下一颗”处理（下面记不确定）
            if (bLast) {
                bTorn = true;
                break;
            }
            strErr = QStringLiteral("第 %1 行读不出来").arg(i + 1);
            return false;
        }
        Die& die = wafer.m_listDice[nNo - 1];
        if (chKind == 'G') {
            // 20261126 ZJH 晶粒是按号从小到大给的：给出第 n 颗时前面要是还有“未取”的，说明文件中间缺了行
            // （磁盘一时写不进，丢了一行又接着写）。照缺行的文件接着取，那一颗就永远不给了，数也对不上：不接
            while (nScan < nNo - 1 && wafer.m_listDice[nScan].eState != DieState::Pending) {
                ++nScan;
            }
            if (nScan < nNo - 1 || die.eState != DieState::Pending) {
                strErr = nScan < nNo - 1
                             ? QStringLiteral("第 %1 行给出了第 %2 颗，可第 %3 颗还没有记录：文件中间缺了行")
                                   .arg(i + 1)
                                   .arg(nNo)
                                   .arg(nScan + 1)
                             : QStringLiteral("第 %1 行又给出了一次第 %2 颗：文件不对").arg(i + 1).arg(nNo);
                return false;
            }
            // 20261126 ZJH 给出下一颗：上一颗给出没确认的就当取到了
            if (wafer.m_nLastGiven > 0 && wafer.m_listDice[wafer.m_nLastGiven - 1].eState == DieState::Given) {
                wafer.m_listDice[wafer.m_nLastGiven - 1].eState = DieState::Picked;
                wafer.m_listDice[wafer.m_nLastGiven - 1].dtTime = dtTime;
            }
            die.eState = DieState::Given;
            wafer.m_nLastGiven = nNo;
            wafer.m_nCursor = std::max(wafer.m_nCursor, nNo);
        } else if (chKind == 'F') {
            die.eState = DieState::Failed;
        } else if (chKind == 'C') {
            die.eState = DieState::Picked;
        } else {
            die.eState = DieState::Unsure;
        }
        die.dtTime = dtTime;
        baKept += baLine + '\n';
    }
    const QDateTime dtNow = QDateTime::currentDateTime();
    // 20261126 ZJH 最后给出没确认的那颗：不知道取没取走，记“不确定”，不再给（硬规则 9）
    if (wafer.m_nLastGiven > 0 && wafer.m_listDice[wafer.m_nLastGiven - 1].eState == DieState::Given) {
        listUnsureOut.append(wafer.m_nLastGiven);
    }
    // 20261126 ZJH 最后一行没写完：看不出它记的是什么，可能就是给出了下一颗没取的，那一颗也记不确定
    if (bTorn) {
        int nIndex = wafer.m_nCursor;
        while (nIndex < wafer.m_listDice.size() && wafer.m_listDice[nIndex].eState != DieState::Pending) {
            ++nIndex;
        }
        if (nIndex < wafer.m_listDice.size()) {
            listUnsureOut.append(nIndex + 1);
        }
    }
    for (const int nUnsure : listUnsureOut) {
        wafer.m_listDice[nUnsure - 1].eState = DieState::Unsure;
        wafer.m_listDice[nUnsure - 1].dtTime = dtNow;
        baKept += QStringLiteral("U,%1,%2\n").arg(nUnsure).arg(isoText(dtNow)).toUtf8();
    }
    // 20261126 ZJH 有残行、文件没以换行结尾、新记了不确定：文件要整个重写成读得出的样子（残行不留——
    // 留着的话后面再追加，它就成了中间一行读不出的，下次重开整片接不上）
    if (bTorn || !listUnsureOut.isEmpty() || !baJournal.endsWith('\n')) {
        baRewriteOut = baKept;
    }
    // 20261126 ZJH 还没取的有几颗：照恢复出来的状态数一遍
    wafer.m_nPending = 0;
    for (const Die& dieNow : std::as_const(wafer.m_listDice)) {
        wafer.m_nPending += dieNow.eState == DieState::Pending ? 1 : 0;
    }
    *this = wafer;
    return true;
}

QByteArray Wafer::resultCsv() const {
    QStringList listLines;
    const Counts counts = this->counts();
    // 20261126 ZJH 开头：片号、品种、阵列、四个角的实测轴位、核对差
    listLines << QStringLiteral("# 片号,%1").arg(csvCell(m_strId));
    listLines << QStringLiteral("# 开始时间,%1").arg(isoText(m_dtStart));
    listLines << QStringLiteral("# 品种号,%1,行数,%2,列数,%3").arg(m_nRecipeNo).arg(m_recipe.nRows).arg(m_recipe.nCols);
    for (int nCorner = 1; nCorner <= 4; ++nCorner) {
        listLines << (m_mapCorners.contains(nCorner)
                          ? QStringLiteral("# 角%1实测,%2,%3")
                                .arg(nCorner)
                                .arg(mmText(m_mapCorners.value(nCorner).x()), mmText(m_mapCorners.value(nCorner).y()))
                          : QStringLiteral("# 角%1实测,没拍,").arg(nCorner));
    }
    listLines << (m_solve.dCorner4Diff >= 0 ? QStringLiteral("# 角4核对差(mm),%1").arg(mmText(m_solve.dCorner4Diff))
                                            : QStringLiteral("# 角4核对差(mm),没核对"));
    if (!m_bReady) {
        listLines << QStringLiteral("# 阵列没定好,%1").arg(csvCell(m_solve.strWhy));
    }
    listLines << QStringLiteral("片号,时间,晶粒号,行,列,X,Y,取料状态,取的时间");
    QByteArray baCsv = s_baBom + listLines.join(QStringLiteral("\r\n")).toUtf8() + QByteArrayLiteral("\r\n");
    // 20261126 ZJH 每颗一行：直接拼字节（几十万颗时一行一个 QString 太慢，这一步是在通讯线程里做的）
    const QByteArray baPrefix = (csvCell(m_strId) + QLatin1Char(',') + isoText(m_dtStart) + QLatin1Char(',')).toUtf8();
    QByteArray arrStateText[5];  // 20261126 ZJH 五种取料状态的字
    for (const DieState eState :
         {DieState::Pending, DieState::Given, DieState::Picked, DieState::Failed, DieState::Unsure}) {
        arrStateText[static_cast<int>(eState)] = dieStateText(eState).toUtf8();
    }
    baCsv.reserve(baCsv.size() + m_listDice.size() * (baPrefix.size() + 80) + 128);
    for (const Die& die : m_listDice) {
        baCsv += baPrefix;
        appendDieCells(baCsv, die);
        baCsv += arrStateText[static_cast<int>(die.eState)];
        baCsv += ',';
        baCsv += isoBytes(die.dtTime);
        baCsv += "\r\n";
    }
    baCsv += QStringLiteral("汇总,共 %1 颗,已取 %2,取失败 %3,不确定 %4,没取 %5\r\n")
                 .arg(counts.nTotal)
                 .arg(counts.nPicked)
                 .arg(counts.nFailed)
                 .arg(counts.nUnsure)
                 .arg(counts.nPending + counts.nGiven)
                 .toUtf8();
    return baCsv;
}

QString waferStamp(const Camera& camera, const ArrayRecipe& recipe, const ArraySetting& setting) {
    // 20261126 ZJH 数写 12 位有效数字：方案文件存取不丢精度，同一份设置前后算出来的串一样
    const auto num = [](double dValue) { return QString::number(dValue, 'g', 12); };
    const CameraCalib& calib = camera.calib;
    const QString strCalib = QStringLiteral("c:%1;%2;%3;%4;%5;%6;%7;%8;%9")
                                 .arg(calib.strTime, num(calib.dA), num(calib.dB), num(calib.dC), num(calib.dD),
                                      num(calib.dE), num(calib.dF))
                                 .arg(calib.nImageWidth)
                                 .arg(calib.nImageHeight);
    const QString strNozzle = QStringLiteral("n:%1;%2").arg(num(camera.dNozzleX), num(camera.dNozzleY));
    // 20261126 ZJH 容差、角 4 核对只管“定阵列时查什么”，定好以后改它们不影响坐标，不算进来
    const QString strArrayPart = QStringLiteral("a:%1;%2;%3;%4;%5;%6;%7;%8")
                                     .arg(recipe.nRows)
                                     .arg(recipe.nCols)
                                     .arg(num(recipe.dPitchRow), num(recipe.dPitchCol), recipe.strOrigin)
                                     .arg(recipe.bRowsAlongX ? 1 : 0)
                                     .arg(setting.nStartCorner)
                                     .arg(setting.bRowFirst ? 1 : 0);
    return strCalib + QLatin1Char('|') + strNozzle + QLatin1Char('|') + strArrayPart;
}

QString stampDiffText(const QString& strOld, const QString& strNew) {
    if (strOld == strNew) {
        return {};
    }
    const QStringList listOld = strOld.split(QLatin1Char('|'));
    const QStringList listNew = strNew.split(QLatin1Char('|'));
    // 20261126 ZJH 段数不对（文件里没记）：说不出是哪一段
    if (listOld.size() != 3 || listNew.size() != 3) {
        return QStringLiteral("标定或阵列设置");
    }
    static const QStringList s_listNames{QStringLiteral("九点标定"), QStringLiteral("吸嘴偏移"),
                                         QStringLiteral("阵列尺寸或取料顺序")};
    QStringList listChanged;
    for (int i = 0; i < 3; ++i) {
        if (listOld[i] != listNew[i]) {
            listChanged << s_listNames[i];
        }
    }
    return listChanged.join(QStringLiteral("、"));
}

QString waferIdFromTime(const QDateTime& dtNow) {
    return dtNow.toString(QStringLiteral("yyyyMMdd_HHmmss"));
}

QString waferFileStem(const QString& strId, const QDateTime& dtNow) {
    QString strStem = strId.trimmed();
    static const QString s_strBad = QStringLiteral("<>:\"/\\|?*");  // 20261126 ZJH Windows 文件名不许的字符
    for (QChar& ch : strStem) {
        if (s_strBad.contains(ch) || ch.unicode() < 0x20) {
            ch = QLatin1Char('_');
        }
    }
    // 20261126 ZJH 文件名末尾的点、空格 Windows 会吃掉
    while (strStem.endsWith(QLatin1Char('.')) || strStem.endsWith(QLatin1Char(' '))) {
        strStem.chop(1);
    }
    return strStem.isEmpty() ? waferIdFromTime(dtNow) : strStem;
}

bool writeJournalHeader(const QString& strPath, const QByteArray& baHeader, QString& strErr) {
    return writeFileAtomic(strPath, baHeader, strErr);
}

bool appendJournal(const QString& strPath, const QByteArray& baLines, QString& strErr) {
    if (baLines.isEmpty()) {
        return true;  // 20261126 ZJH 没有要记的
    }
    QFile file(strPath);
    // 20261126 ZJH 只往后接；文件不在（被人删了）也不新建——没有头一行的文件恢复不了
    if (!file.exists() || !file.open(QIODevice::WriteOnly | QIODevice::Append)) {
        strErr = QStringLiteral("取料状态文件 %1 打不开：%2")
                     .arg(strPath, file.exists() ? file.errorString() : QStringLiteral("文件不在了"));
        return false;
    }
    if (file.write(baLines) != baLines.size() || !file.flush()) {
        strErr = QStringLiteral("取料状态文件 %1 写不进：%2").arg(strPath, file.errorString());
        return false;
    }
    // 20261126 ZJH 写穿到磁盘：断电后重开要能接着取
#ifdef Q_OS_WIN
    const bool bSynced = _commit(file.handle()) == 0;
#else
    const bool bSynced = fsync(file.handle()) == 0;
#endif
    if (!bSynced) {
        strErr = QStringLiteral("取料状态文件 %1 刷不到磁盘上").arg(strPath);
        return false;
    }
    return true;
}

}  // namespace gw::bluefilm
