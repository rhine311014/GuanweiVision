// 20261126 ZJH 对位（docs/17）：不用 HALCON 的那一半
#include "gw/core/Align.h"

#include <QCryptographicHash>
#include <QStringList>
#include <algorithm>
#include <cmath>

namespace gw::align {

namespace {

constexpr double s_dPi = 3.14159265358979323846;
const QByteArray s_baBom = QByteArrayLiteral("\xEF\xBB\xBF");  // 20261126 ZJH UTF-8 的 BOM（Excel 认中文）
const QString s_strShape = QStringLiteral("shape");            // 20261126 ZJH 定位工具 = 轮廓匹配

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

// 20261126 ZJH 毫米、度写 4 位小数
QString numText(double dValue) {
    return QString::number(dValue, 'f', 4);
}

// 20261126 ZJH 平台坐标里把 pt 转 dDeg 度（数学上逆时针为正）
QPointF rotated(const QPointF& pt, double dDeg) {
    const double dRad = dDeg * s_dPi / 180.0;
    const double dCos = std::cos(dRad);
    const double dSin = std::sin(dRad);
    return {dCos * pt.x() - dSin * pt.y(), dSin * pt.x() + dCos * pt.y()};
}

}  // namespace

// ================================================================ 换算

QPointF pixelToStage(const AlignCalib& calib, const QPointF& ptPx) {
    return {calib.dA * ptPx.x() + calib.dB * ptPx.y() + calib.dC, calib.dD * ptPx.x() + calib.dE * ptPx.y() + calib.dF};
}

QPointF stageToPixelDelta(const AlignCalib& calib, const QPointF& ptMm) {
    const double dDet = calib.dA * calib.dE - calib.dB * calib.dD;  // 20261126 ZJH isValid 保证不为 0
    return {(calib.dE * ptMm.x() - calib.dB * ptMm.y()) / dDet, (-calib.dD * ptMm.x() + calib.dA * ptMm.y()) / dDet};
}

QPointF stageToPixel(const AlignCalib& calib, const QPointF& ptMm) {
    // 20261126 ZJH 先减掉常数项，再过线性部分的逆
    return stageToPixelDelta(calib, ptMm - QPointF(calib.dC, calib.dF));
}

double pixelAngleToStage(const AlignCalib& calib, double dAngleDeg) {
    // 20261126 ZJH 图里的角度是屏幕上逆时针为正，而图像的行往下增：这个方向在（列, 行）里是 (cos, −sin)
    const double dRad = dAngleDeg * s_dPi / 180.0;
    const double dCol = std::cos(dRad);
    const double dRow = -std::sin(dRad);
    // 20261126 ZJH 过换算的线性部分就是它在平台坐标里的方向
    const double dX = calib.dA * dCol + calib.dB * dRow;
    const double dY = calib.dD * dCol + calib.dE * dRow;
    return std::atan2(dY, dX) * 180.0 / s_dPi;
}

std::pair<double, double> calibScale(const AlignCalib& calib) {
    // 20261126 ZJH 图上走一列、走一行，平台坐标里各走多远
    return {std::hypot(calib.dA, calib.dD), std::hypot(calib.dB, calib.dE)};
}

double wrapDeg(double dDeg) {
    double dOut = std::fmod(dDeg, 360.0);  // 20261126 ZJH 先折到 (−360, 360)
    if (dOut > 180.0) {
        dOut -= 360.0;
    } else if (dOut <= -180.0) {
        dOut += 360.0;
    }
    return dOut;
}

// ================================================================ 标定走位

QList<AlignCalibPoint> calibTargets(const StagePose& start, double dStepMm, double dRotDeg) {
    // 20261126 ZJH 九点平移：下排从左到右、中排从右到左、上排从左到右（相邻两点只动一个轴）；第 5 个点就是起点
    static const int s_arrOffsets[s_nTranslatePoints][2] = {{-1, -1}, {0, -1}, {1, -1}, {1, 0}, {0, 0},
                                                            {-1, 0},  {-1, 1}, {0, 1},  {1, 1}};
    QList<AlignCalibPoint> listTargets;
    for (const auto& arrOffset : s_arrOffsets) {
        AlignCalibPoint point;
        point.dTargetX = start.dX + arrOffset[0] * dStepMm;
        point.dTargetY = start.dY + arrOffset[1] * dStepMm;
        point.dTargetT = start.dT;  // 20261126 ZJH 平移时 θ 不动
        listTargets.append(point);
    }
    // 20261126 ZJH 四点旋转：回到起点的 X、Y，θ 从 −α 一路转到 +α
    static const double s_arrTurns[s_nRotatePoints] = {-1.0, -0.5, 0.5, 1.0};
    for (const double dTurn : s_arrTurns) {
        AlignCalibPoint point;
        point.dTargetX = start.dX;
        point.dTargetY = start.dY;
        point.dTargetT = start.dT + dTurn * dRotDeg;
        point.bRotate = true;
        listTargets.append(point);
    }
    return listTargets;
}

void CalibRun::begin(int nStation, int nShot, int nCamera, const StagePose& poseStart, double dStepMm, double dRotDeg) {
    *this = CalibRun{};
    bActive = true;
    nStationId = nStation;
    nShotNo = nShot;
    nCameraId = nCamera;
    start = poseStart;
    listTargets = calibTargets(poseStart, dStepMm, dRotDeg);
    dtStart = QDateTime::currentDateTime();
}

bool CalibRun::inPosition(const StagePose& poseNow, double dTolMm, double dTolDeg, QString& strWhy) const {
    const int nIndex = nextIndex();
    // 20261126 ZJH 没有该走的点了（不该走到这里）：当成没到位
    if (nIndex < 0 || nIndex >= listTargets.size()) {
        strWhy = QStringLiteral("各点已经走完了");
        return false;
    }
    const AlignCalibPoint& target = listTargets[nIndex];
    const double dOffMm =
        std::hypot(poseNow.dX - target.dTargetX, poseNow.dY - target.dTargetY);  // 20261126 ZJH X、Y 差多远
    const double dOffDeg = std::abs(wrapDeg(poseNow.dT - target.dTargetT));      // 20261126 ZJH θ 差多少
    if (dOffMm > dTolMm || dOffDeg > dTolDeg) {
        strWhy =
            QStringLiteral(
                "第 %1 点没走到位：该到 (%2, %3, %4°)，实到 (%5, %6, %7°)，"
                "差 %8 mm、%9°，到位容差 %10 mm、%11°")
                .arg(nIndex + 1)
                .arg(numText(target.dTargetX), numText(target.dTargetY), numText(target.dTargetT), numText(poseNow.dX),
                     numText(poseNow.dY), numText(poseNow.dT), numText(dOffMm), numText(dOffDeg))
                .arg(dTolMm)
                .arg(dTolDeg);
        return false;
    }
    return true;
}

void CalibRun::addPoint(const StagePose& poseNow, const QPointF& ptPx, double dPxAngleDeg) {
    const int nIndex = nextIndex();
    if (nIndex < 0 || nIndex >= listTargets.size()) {
        return;  // 20261126 ZJH 已经收满
    }
    AlignCalibPoint point = listTargets[nIndex];  // 20261126 ZJH 目标、是不是旋转点照抄
    point.dAxisX = poseNow.dX;
    point.dAxisY = poseNow.dY;
    point.dAxisT = poseNow.dT;
    point.dPxX = ptPx.x();
    point.dPxY = ptPx.y();
    point.dPxAngle = dPxAngleDeg;
    listPoints.append(point);
}

QByteArray calibCsv(const CalibRun& run, const AlignCalib& calib, bool bOk, const QString& strWhy) {
    QStringList listLines;
    listLines << QStringLiteral("点号,平移/旋转,目标X,目标Y,目标θ,实到X,实到Y,实到θ,图上列,图上行,图上角度,残差(像素)");
    // 20261126 ZJH 拟合过的点带残差；没走完就中止的只有原始点
    const QList<AlignCalibPoint>& listPoints =
        calib.listPoints.size() == run.listPoints.size() ? calib.listPoints : run.listPoints;
    for (qsizetype i = 0; i < listPoints.size(); ++i) {
        const AlignCalibPoint& point = listPoints[i];
        listLines << QStringLiteral("%1,%2,%3,%4,%5,%6,%7,%8,%9,%10,%11,%12")
                         .arg(i + 1)
                         .arg(point.bRotate ? QStringLiteral("旋转") : QStringLiteral("平移"), numText(point.dTargetX),
                              numText(point.dTargetY), numText(point.dTargetT), numText(point.dAxisX),
                              numText(point.dAxisY), numText(point.dAxisT))
                         .arg(point.dPxX, 0, 'f', 3)
                         .arg(point.dPxY, 0, 'f', 3)
                         .arg(point.dPxAngle, 0, 'f', 3)
                         .arg(point.dResidualPx, 0, 'f', 4);
    }
    listLines << QStringLiteral("结果,%1").arg(bOk ? QStringLiteral("成功")
                                                   : csvCell(QStringLiteral("失败：") + strWhy));
    listLines << QStringLiteral("平移RMS(像素),%1").arg(calib.dRmsPx, 0, 'f', 4);
    listLines << QStringLiteral("旋转RMS(像素),%1").arg(calib.dRotRmsPx, 0, 'f', 4);
    listLines << QStringLiteral("换算系数,%1,%2,%3,%4,%5,%6")
                     .arg(calib.dA, 0, 'g', 12)
                     .arg(calib.dB, 0, 'g', 12)
                     .arg(calib.dC, 0, 'g', 12)
                     .arg(calib.dD, 0, 'g', 12)
                     .arg(calib.dE, 0, 'g', 12)
                     .arg(calib.dF, 0, 'g', 12);
    listLines << QStringLiteral("θ方向,%1").arg(calib.nThetaSign);
    return s_baBom + listLines.join(QStringLiteral("\r\n")).toUtf8() + QByteArrayLiteral("\r\n");
}

// ================================================================ 对位点

QList<int> pointToolIds(const Shot& shot) {
    // 20261126 ZJH 指定了就用指定的
    if (!shot.alignment.listToolIds.isEmpty()) {
        return shot.alignment.listToolIds;
    }
    QList<int> listIds;  // 20261126 ZJH 没指定：每个定位工具，按工具顺序
    for (const ToolEntry& tool : shot.listTools) {
        if (tool.strType == s_strShape) {
            listIds.append(tool.nId);
        }
    }
    return listIds;
}

bool pointsOf(const Shot& shot, const ShotResult& result, int nDefaultCameraId, QList<Point>& listOut, int& nCodeOut,
              QString& strWhy) {
    listOut.clear();
    const QList<int> listIds = pointToolIds(shot);
    // 20261126 ZJH 没有对位点、太多
    if (listIds.isEmpty()) {
        nCodeOut = shot_code::s_nNotTrained;
        strWhy = QStringLiteral("这个拍照位还没有对位点：加一个「轮廓匹配」在产品的对位 Mark 上训练");
        return false;
    }
    if (listIds.size() > s_nMaxPoints) {
        nCodeOut = shot_code::s_nBadParam;
        strWhy = QStringLiteral("对位点有 %1 个，最多 %2 个").arg(listIds.size()).arg(s_nMaxPoints);
        return false;
    }
    // 20261126 ZJH 对位拍照位照单件跑：各工具的结果在第一件里
    const QList<ToolRun> listRuns =
        result.listPieces.isEmpty() ? QList<ToolRun>() : result.listPieces.first().listTools;
    for (qsizetype i = 0; i < listIds.size(); ++i) {
        const int nToolId = listIds[i];
        const ToolRun* pRun = nullptr;  // 20261126 ZJH 这个工具这一拍的结果
        for (const ToolRun& run : listRuns) {
            if (run.nToolId == nToolId) {
                pRun = &run;
                break;
            }
        }
        // 20261126 ZJH 这个工具这一拍没跑（前面超时了、工具被删了）
        if (!pRun) {
            nCodeOut = result.nCode < 0 ? result.nCode : shot_code::s_nCalcFailed;
            strWhy = QStringLiteral("对位点 %1 的工具这一拍没跑%2")
                         .arg(i + 1)
                         .arg(result.strReason.isEmpty() ? QString() : QStringLiteral("（%1）").arg(result.strReason));
            return false;
        }
        // 20261126 ZJH 工具失败：没找到 −6、没训练 −8、超时 −4……
        if (!pRun->result.ok()) {
            nCodeOut = summaryCodeOf(pRun->result.nStatus, true);
            // 20261127 ZJH 汇总成 2（NG）这类不是负数的，在对位上也是没成：回 −7（失败不能回成正数）
            if (nCodeOut >= 0) {
                nCodeOut = shot_code::s_nCalcFailed;
            }
            strWhy = QStringLiteral("对位点 %1（%2）没找到：%3")
                         .arg(i + 1)
                         .arg(pRun->strName, pRun->result.strReason.isEmpty() ? toolStatusText(pRun->result.nStatus)
                                                                              : pRun->result.strReason);
            return false;
        }
        Point point;
        point.nToolId = nToolId;
        point.nCameraId = pRun->nCameraId != 0 ? pRun->nCameraId : nDefaultCameraId;
        // 20261126 ZJH 点：有几何点用几何点（找线交点、圆心），没有用定位的位姿；角度：定位的位姿给
        if (pRun->result.geo.optPoint) {
            point.ptPx = *pRun->result.geo.optPoint;
        } else if (pRun->result.pose) {
            point.ptPx = QPointF(pRun->result.pose->dX, pRun->result.pose->dY);
        } else {
            nCodeOut = shot_code::s_nCalcFailed;
            strWhy = QStringLiteral("对位点 %1（%2）这个工具不给点，当不了对位点").arg(i + 1).arg(pRun->strName);
            return false;
        }
        if (pRun->result.pose) {
            point.dAngleDeg = pRun->result.pose->dAngleDeg;
            point.bHasAngle = true;
        }
        listOut.append(point);
    }
    return true;
}

QList<AlignTarget> targetsOf(const QList<Point>& listPoints) {
    QList<AlignTarget> listTargets;
    for (const Point& point : listPoints) {
        AlignTarget target;
        target.nToolId = point.nToolId;
        target.nCameraId = point.nCameraId;
        target.dPxX = point.ptPx.x();
        target.dPxY = point.ptPx.y();
        target.dAngleDeg = point.dAngleDeg;
        target.bHasAngle = point.bHasAngle;
        target.strStamp = point.strStamp;
        listTargets.append(target);
    }
    return listTargets;
}

QString toolStamp(const Recipe& recipe, int nToolId) {
    QCryptographicHash hash(QCryptographicHash::Sha1);
    const JsonNode nodeParams = recipe.mapToolParams.value(nToolId, JsonNode::object());
    const JsonNode* pBox = nodeParams.find(QStringLiteral("box"));
    const JsonNode* pOrigin = nodeParams.find(QStringLiteral("origin"));
    // 20261127 ZJH 有训练框、定位点的工具（轮廓匹配）只看这两项——别的参数（分数门槛、搜索范围）不会让找到的点挪位置；
    // 没有的工具（找线交点之类）看全部参数
    if (pBox || pOrigin) {
        hash.addData(pBox ? writeJson(*pBox) : QByteArray());
        hash.addData(QByteArrayLiteral("|"));
        hash.addData(pOrigin ? writeJson(*pOrigin) : QByteArray());
    } else {
        hash.addData(writeJson(nodeParams));
    }
    // 20261127 ZJH 这个工具的模板文件（重新训练了就变）；QMap 按文件名有序，顺序固定
    const QString strPrefix = modelFileName(nToolId, QString());
    for (auto it = recipe.mapModels.cbegin(); it != recipe.mapModels.cend(); ++it) {
        if (it.key().startsWith(strPrefix)) {
            hash.addData(it.key().toUtf8());
            hash.addData(it.value());
        }
    }
    return QString::fromLatin1(hash.result().toHex().left(16));
}

QMap<int, QString> toolStamps(const Recipe& recipe, const QList<int>& listToolIds) {
    QMap<int, QString> mapStamps;
    for (const int nToolId : listToolIds) {
        mapStamps.insert(nToolId, toolStamp(recipe, nToolId));
    }
    return mapStamps;
}

void stampPoints(QList<Point>& listPoints, const QMap<int, QString>& mapStamps) {
    for (Point& point : listPoints) {
        point.strStamp = mapStamps.value(point.nToolId);
    }
}

bool stampChanged(const QString& strTaught, const QString& strNow) {
    return !strTaught.isEmpty() && !strNow.isEmpty() && strTaught != strNow;
}

bool targetsMatchTools(const QList<AlignTarget>& listTargets, const QList<int>& listToolIds, QString& strWhy,
                       const QMap<int, QString>& mapStamps) {
    // 20261126 ZJH 没示教
    if (listTargets.isEmpty()) {
        strWhy = QStringLiteral("还没示教目标：把对好的产品放上去拍一张，点〔把现在这张图记成目标〕");
        return false;
    }
    // 20261127 ZJH 目标是按“相机移动”的机构示教的（带位置号）：两种机构的目标不能混着用
    for (const AlignTarget& target : listTargets) {
        if (target.nPosition != 0) {
            strWhy = QStringLiteral("示教是按“相机移动”的机构做的，机构改过了，要重新示教");
            return false;
        }
    }
    // 20261126 ZJH 示教以后加过、删过、换过对位点的工具
    if (listTargets.size() != listToolIds.size()) {
        strWhy = QStringLiteral("示教时是 %1 个对位点，现在是 %2 个，要重新示教")
                     .arg(listTargets.size())
                     .arg(listToolIds.size());
        return false;
    }
    for (qsizetype i = 0; i < listTargets.size(); ++i) {
        if (listTargets[i].nToolId != listToolIds[i]) {
            strWhy = QStringLiteral("对位点 %1 的工具和示教时的不是同一个，要重新示教").arg(i + 1);
            return false;
        }
        // 20261127 ZJH 示教以后这个工具重新训练过、挪过定位点：找到的点整体挪了，原来的目标不作数
        if (stampChanged(listTargets[i].strStamp, mapStamps.value(listToolIds[i]))) {
            strWhy = QStringLiteral("对位点 %1 的工具示教以后重新训练过（或者挪过定位点），要重新示教").arg(i + 1);
            return false;
        }
    }
    return true;
}

bool targetsMatch(const QList<AlignTarget>& listTargets, const QList<Point>& listPoints, QString& strWhy) {
    QList<int> listToolIds;
    for (const Point& point : listPoints) {
        listToolIds.append(point.nToolId);
    }
    if (!targetsMatchTools(listTargets, listToolIds, strWhy)) {
        return false;
    }
    // 20261126 ZJH 示教以后对位点换到另一台相机的图上了：示教存的是那台相机图里的位置，不能混用
    for (qsizetype i = 0; i < listTargets.size(); ++i) {
        if (listTargets[i].nCameraId != listPoints[i].nCameraId) {
            strWhy = QStringLiteral("对位点 %1 用的相机和示教时的不是同一台，要重新示教").arg(i + 1);
            return false;
        }
        if (stampChanged(listTargets[i].strStamp, listPoints[i].strStamp)) {
            strWhy = QStringLiteral("对位点 %1 的工具示教以后重新训练过（或者挪过定位点），要重新示教").arg(i + 1);
            return false;
        }
    }
    return true;
}

// ================================================================ 相机移动、产品不动

QPointF pixelToMachine(const CameraCalib& calib, const QPointF& ptPx, const QPointF& ptAxis) {
    // 20261127 ZJH 走到「轴位 + 相对视野中心」时相机正对着它：这就是它在机台上的位置
    return ptAxis + QPointF(calib.dA * ptPx.x() + calib.dB * ptPx.y() + calib.dC,
                            calib.dD * ptPx.x() + calib.dE * ptPx.y() + calib.dF);
}

double pixelAngleToMachine(const CameraCalib& calib, double dAngleDeg) {
    // 20261127 ZJH 同 pixelAngleToStage：图里的方向在（列, 行）里是 (cos, −sin)，过换算的线性部分
    const double dRad = dAngleDeg * s_dPi / 180.0;
    const double dCol = std::cos(dRad);
    const double dRow = -std::sin(dRad);
    const double dX = calib.dA * dCol + calib.dB * dRow;
    const double dY = calib.dD * dCol + calib.dE * dRow;
    return std::atan2(dY, dX) * 180.0 / s_dPi;
}

QList<AlignTarget> targetsOfPosition(const QList<Point>& listPoints, int nPosition, const QPointF& ptAxis) {
    QList<AlignTarget> listTargets = targetsOf(listPoints);
    for (AlignTarget& target : listTargets) {
        target.nPosition = nPosition;
        target.dAxisX = ptAxis.x();
        target.dAxisY = ptAxis.y();
    }
    return listTargets;
}

QList<AlignTarget> replacePosition(const QList<AlignTarget>& listTargets, const QList<AlignTarget>& listNew,
                                   int nPosition) {
    QList<AlignTarget> listOut;
    // 20261127 ZJH 别的位置的留着（相机固定时示教的、位置号为 0 的不留：两种机构的目标不能混）
    for (const AlignTarget& target : listTargets) {
        if (target.nPosition > 0 && target.nPosition != nPosition) {
            listOut.append(target);
        }
    }
    listOut.append(listNew);
    // 20261127 ZJH 按位置号排（同一个位置里保持工具的顺序）
    std::stable_sort(listOut.begin(), listOut.end(),
                     [](const AlignTarget& a, const AlignTarget& b) { return a.nPosition < b.nPosition; });
    return listOut;
}

bool targetsMatchPositions(const QList<AlignTarget>& listTargets, int nPositions, const QList<int>& listToolIds,
                           QString& strWhy, const QMap<int, QString>& mapStamps) {
    // 20261127 ZJH 没示教
    if (listTargets.isEmpty()) {
        strWhy = QStringLiteral(
            "还没示教目标：把对好的产品放着，相机走到每个位置各拍一张、各点一次〔把现在这张图记成目标〕");
        return false;
    }
    qsizetype nAt = 0;  // 20261127 ZJH 该看 listTargets 的第几个了
    for (int nPosition = 1; nPosition <= nPositions; ++nPosition) {
        for (const int nToolId : listToolIds) {
            // 20261127 ZJH 这个位置没示教、示教以后加过删过换过对位点的工具
            if (nAt >= listTargets.size() || listTargets[nAt].nPosition != nPosition) {
                strWhy = QStringLiteral("位置 %1 还没示教（或者示教以后改过对位点），到这个位置拍一张重新示教")
                             .arg(nPosition);
                return false;
            }
            if (listTargets[nAt].nToolId != nToolId) {
                strWhy = QStringLiteral("位置 %1 的对位点工具和示教时的不是同一个，要重新示教").arg(nPosition);
                return false;
            }
            if (stampChanged(listTargets[nAt].strStamp, mapStamps.value(nToolId))) {
                strWhy = QStringLiteral("对位点的工具示教以后重新训练过（或者挪过定位点），位置 %1 要重新示教")
                             .arg(nPosition);
                return false;
            }
            ++nAt;
        }
    }
    // 20261127 ZJH 示教的比现在要的多（拍的位置减少了、对位点的工具删了）
    if (nAt != listTargets.size()) {
        strWhy = QStringLiteral("示教的目标比现在的位置数、对位点多（示教以后改过设置），要重新示教");
        return false;
    }
    return true;
}

// ================================================================ 补偿量

Solution finishSolution(double dPhiDeg, const QPointF& ptShift, int nThetaSign, const QList<QPointF>& listP,
                        const QList<QPointF>& listQ, const AlignRecipe& recipe) {
    Solution solution;
    // 20261126 ZJH 不该有的输入（算出来不是数）：不能当 0 发出去
    if (!std::isfinite(dPhiDeg) || !std::isfinite(ptShift.x()) || !std::isfinite(ptShift.y()) ||
        (nThetaSign != 1 && nThetaSign != -1) || listP.size() != listQ.size()) {
        solution.nCode = shot_code::s_nCalcFailed;
        solution.strWhy = QStringLiteral("补偿量算不出来（结果不是数）");
        return solution;
    }
    // 20261126 ZJH 对拢以后每个点离目标多远：转 φ、平移以后和目标比
    for (qsizetype i = 0; i < listP.size(); ++i) {
        const QPointF ptMoved = rotated(listP[i], dPhiDeg) + ptShift;
        solution.dMaxResidualMm =
            std::max(solution.dMaxResidualMm, std::hypot(ptMoved.x() - listQ[i].x(), ptMoved.y() - listQ[i].y()));
    }
    // 20261126 ZJH 平台 θ 的方向 × 转角，再各加品种里手填的偏置
    solution.dT = nThetaSign * dPhiDeg + recipe.dOffsetT;
    solution.dX = ptShift.x() + recipe.dOffsetX;
    solution.dY = ptShift.y() + recipe.dOffsetY;
    // 20261126 ZJH 形状对不上（两个点及以上、填了形状容差）：多半找错了 Mark 或来料尺寸不对，不给补偿
    if (recipe.dShapeTolMm > 0 && listP.size() >= 2 && solution.dMaxResidualMm > recipe.dShapeTolMm) {
        solution.nCode = shot_code::s_nCalcFailed;
        solution.strWhy = QStringLiteral(
                              "对位点和示教的形状对不上：对拢以后最远的点还差 %1 mm，超过形状容差 %2 mm"
                              "（找错了 Mark，或者来料尺寸不对）")
                              .arg(numText(solution.dMaxResidualMm))
                              .arg(recipe.dShapeTolMm);
        return solution;
    }
    // 20261126 ZJH 补偿超限（0 = 这一项不限）：不给，免得平台猛走
    QStringList listOver;
    if (recipe.dMaxX > 0 && std::abs(solution.dX) > recipe.dMaxX) {
        listOver << QStringLiteral("ΔX = %1 mm（最大 %2）").arg(numText(solution.dX)).arg(recipe.dMaxX);
    }
    if (recipe.dMaxY > 0 && std::abs(solution.dY) > recipe.dMaxY) {
        listOver << QStringLiteral("ΔY = %1 mm（最大 %2）").arg(numText(solution.dY)).arg(recipe.dMaxY);
    }
    if (recipe.dMaxT > 0 && std::abs(solution.dT) > recipe.dMaxT) {
        listOver << QStringLiteral("Δθ = %1°（最大 %2）").arg(numText(solution.dT)).arg(recipe.dMaxT);
    }
    if (!listOver.isEmpty()) {
        solution.nCode = shot_code::s_nCalcFailed;
        solution.strWhy = QStringLiteral("补偿量超过最大补偿量：%1").arg(listOver.join(QStringLiteral("、")));
        return solution;
    }
    solution.bInPosition = std::abs(solution.dX) <= recipe.dTolX && std::abs(solution.dY) <= recipe.dTolY &&
                           std::abs(solution.dT) <= recipe.dTolT;
    solution.bOk = true;
    solution.nCode = shot_code::s_nOk;
    return solution;
}

bool checkRecipe(const AlignRecipe& recipe, QString& strErr) {
    const double arrNonNegative[] = {recipe.dTolX, recipe.dTolY, recipe.dTolT,      recipe.dMaxX,
                                     recipe.dMaxY, recipe.dMaxT, recipe.dShapeTolMm};
    for (const double dValue : arrNonNegative) {
        if (!std::isfinite(dValue) || dValue < 0) {
            strErr = QStringLiteral("到位容差、最大补偿量、形状容差不能为负");
            return false;
        }
    }
    if (!std::isfinite(recipe.dOffsetX) || !std::isfinite(recipe.dOffsetY) || !std::isfinite(recipe.dOffsetT)) {
        strErr = QStringLiteral("补偿偏置要填数");
        return false;
    }
    if (recipe.listTargets.size() > s_nMaxPoints) {
        strErr = QStringLiteral("对位点最多 %1 个").arg(s_nMaxPoints);
        return false;
    }
    return true;
}

// ================================================================ 记录

QByteArray recordCsvHeader() {
    QStringList listCells{QStringLiteral("时间"),   QStringLiteral("序列号"), QStringLiteral("品种"),
                          QStringLiteral("结果码"), QStringLiteral("ΔX(mm)"), QStringLiteral("ΔY(mm)"),
                          QStringLiteral("Δθ(度)"), QStringLiteral("到位"),   QStringLiteral("对拢后最大差(mm)"),
                          QStringLiteral("轴位X"),  QStringLiteral("轴位Y"),  QStringLiteral("轴位θ"),
                          QStringLiteral("原因")};
    for (int i = 1; i <= s_nMaxPoints; ++i) {
        listCells << QStringLiteral("点%1X").arg(i) << QStringLiteral("点%1Y").arg(i);
    }
    return s_baBom + listCells.join(QLatin1Char(',')).toUtf8() + QByteArrayLiteral("\r\n");
}

QByteArray recordCsvLine(const QDateTime& dtTime, const QString& strSerial, int nRecipeNo, const Solution& solution,
                         const StagePose& poseNow) {
    QStringList listCells{dtTime.toString(Qt::ISODateWithMs),
                          csvCell(strSerial),
                          QString::number(nRecipeNo),
                          QString::number(solution.nCode),
                          solution.bOk ? numText(solution.dX) : QString(),
                          solution.bOk ? numText(solution.dY) : QString(),
                          solution.bOk ? numText(solution.dT) : QString(),
                          solution.bOk ? QString::number(solution.bInPosition ? 1 : 0) : QString(),
                          solution.bOk ? numText(solution.dMaxResidualMm) : QString(),
                          numText(poseNow.dX),
                          numText(poseNow.dY),
                          numText(poseNow.dT),
                          csvCell(solution.strWhy)};
    // 20261126 ZJH 各点的平台坐标：没算到这一步的留空
    for (int i = 0; i < s_nMaxPoints; ++i) {
        if (i < solution.listObjectMm.size()) {
            listCells << numText(solution.listObjectMm[i].x()) << numText(solution.listObjectMm[i].y());
        } else {
            listCells << QString() << QString();
        }
    }
    return listCells.join(QLatin1Char(',')).toUtf8() + QByteArrayLiteral("\r\n");
}

}  // namespace gw::align
