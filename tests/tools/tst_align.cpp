// 20261126 ZJH 对位的算法（docs/17 第 2、8 节）：不拍图，拿一套已知的相机和平台造数，和真值比。
// 标定：已知换算、旋转中心、θ 方向造 13 个点，拟合回来的对得上；点共线、平台没动、分不出 θ 方向、残差超限明确报失败。
// 对位：已知来料偏差造对位点（1、2、4 个点，两种 θ 方向，一台 / 两台相机，轴位不在示教的位置），
//       照算出来的 ΔX、ΔY、Δθ 走完以后各点和目标重合；补偿超限、形状对不上、没示教、没标定回失败；到位标志、偏置。
// 本机没有 HALCON 时跳过要拟合的那些。
#include <QtTest>

#include <cmath>

#include "gw/core/Align.h"
#include "gw/tools/AlignSolver.h"
#include "gw/tools/Builtin.h"

using namespace gw;

namespace {

constexpr double s_dPi = 3.14159265358979323846;

QPointF rot(const QPointF& pt, double dDeg) {
    const double dRad = dDeg * s_dPi / 180.0;
    return {std::cos(dRad) * pt.x() - std::sin(dRad) * pt.y(), std::sin(dRad) * pt.x() + std::cos(dRad) * pt.y()};
}

double dist(const QPointF& a, const QPointF& b) {
    return std::hypot(a.x() - b.x(), a.y() - b.y());
}

// 20261126 ZJH 一台固定的相机（真值）：图上 (列, 行) 对着机台的哪里
struct Cam {
    QPointF ptCenter;        // 20261126 ZJH 视野中心的机台位置
    double dRotDeg = 0;      // 20261126 ZJH 相机相对机台转了多少度
    double dMmPerPx = 0.01;  // 20261126 ZJH 每像素多少毫米
    int nWidth = 1000;
    int nHeight = 800;

    QPointF toWorld(const QPointF& ptPx) const {
        return ptCenter +
               rot(QPointF((ptPx.x() - (nWidth - 1) / 2.0) * dMmPerPx, -(ptPx.y() - (nHeight - 1) / 2.0) * dMmPerPx),
                   dRotDeg);
    }
    QPointF toPixel(const QPointF& ptWorld) const {
        const QPointF ptRel = rot(ptWorld - ptCenter, -dRotDeg);
        return {(nWidth - 1) / 2.0 + ptRel.x() / dMmPerPx, (nHeight - 1) / 2.0 - ptRel.y() / dMmPerPx};
    }
    // 20261126 ZJH 机台上朝 dWorldDeg 的一个方向在图里是多少度（屏幕上逆时针为正）
    double toPixelAngle(double dWorldDeg) const {
        const QPointF ptA = toPixel(QPointF(0, 0));
        const QPointF ptB = toPixel(rot(QPointF(1, 0), dWorldDeg));
        return std::atan2(-(ptB.y() - ptA.y()), ptB.x() - ptA.x()) * 180.0 / s_dPi;
    }
};

// 20261126 ZJH 平台（真值）：位姿 (X, Y, θ) 时原点状态下的点 p 到了 R(方向 · θ)·(p − c) + c + (X, Y)
struct Stage {
    QPointF ptRotCenter;  // 20261126 ZJH 轴位 0、0 时旋转中心的机台位置
    int nSign = 1;        // 20261126 ZJH θ 增大是逆时针（+1）还是顺时针（−1）

    QPointF carry(const QPointF& ptHome, const align::StagePose& pose) const {
        return rot(ptHome - ptRotCenter, nSign * pose.dT) + ptRotCenter + QPointF(pose.dX, pose.dY);
    }
};

// 20261126 ZJH 这台相机该标出来的对位标定（真值）：平台坐标 = 机台坐标 − 旋转中心
AlignCalib truthCalib(const Cam& cam, const Stage& stage) {
    const double dCos = std::cos(cam.dRotDeg * s_dPi / 180.0);
    const double dSin = std::sin(cam.dRotDeg * s_dPi / 180.0);
    AlignCalib calib;
    calib.dA = dCos * cam.dMmPerPx;
    calib.dB = dSin * cam.dMmPerPx;
    calib.dD = dSin * cam.dMmPerPx;
    calib.dE = -dCos * cam.dMmPerPx;
    const QPointF ptOrigin = cam.toWorld(QPointF(0, 0)) - stage.ptRotCenter;  // 20261126 ZJH 像素 (0, 0) 的平台坐标
    calib.dC = ptOrigin.x();
    calib.dF = ptOrigin.y();
    calib.nThetaSign = stage.nSign;
    calib.nImageWidth = cam.nWidth;
    calib.nImageHeight = cam.nHeight;
    calib.strTime = QStringLiteral("2026-11-26T22:00:00");
    return calib;
}

// 20261126 ZJH 造一次标定走的 13 个点：Mark 装在平台上（原点状态下在 ptMarkHome），相机 cam 看着它
QList<AlignCalibPoint> calibPoints(const Cam& cam, const Stage& stage, const QPointF& ptMarkHome,
                                   const align::StagePose& start, double dStepMm, double dRotDeg,
                                   bool bRoundMark = false) {
    QList<AlignCalibPoint> listPoints = align::calibTargets(start, dStepMm, dRotDeg);
    for (AlignCalibPoint& point : listPoints) {
        const align::StagePose pose{point.dTargetX, point.dTargetY, point.dTargetT};
        const QPointF ptPx = cam.toPixel(stage.carry(ptMarkHome, pose));
        point.dAxisX = pose.dX;
        point.dAxisY = pose.dY;
        point.dAxisT = pose.dT;
        point.dPxX = ptPx.x();
        point.dPxY = ptPx.y();
        // 20261126 ZJH 圆形的 Mark 看不出转了没有：角度恒为 0
        point.dPxAngle = bRoundMark ? 0.0 : cam.toPixelAngle(stage.nSign * pose.dT);
    }
    return listPoints;
}

// 20261126 ZJH 一个对位点在图里的样子：产品上的点（原点状态、没有来料偏差时在 ptHome），来料偏差绕 ptPivot 转再平移
align::Point pointOf(const Cam& cam, const Stage& stage, int nToolId, int nCameraId, const QPointF& ptHome,
                     const align::StagePose& pose, const QPointF& ptPivot = {}, const QPointF& ptOffset = {},
                     double dOffsetDeg = 0) {
    const QPointF ptOnStage = rot(ptHome - ptPivot, dOffsetDeg) + ptPivot + ptOffset;
    align::Point point;
    point.nShotId = 1;  // 20261202 ZJH 用例里没另外说的都算拍照位 1 抓的
    point.nToolId = nToolId;
    point.nCameraId = nCameraId;
    point.ptPx = cam.toPixel(stage.carry(ptOnStage, pose));
    point.dAngleDeg = cam.toPixelAngle(stage.nSign * pose.dT + dOffsetDeg);
    point.bHasAngle = true;
    return point;
}

// 20261127 ZJH 相机装在 X、Y 轴上跟着走（第二种机构）：这台相机该标出来的九点标定（真值），视野中心换出来是 (0, 0)
CameraCalib truthMovingCalib(const Cam& cam) {
    const double dCos = std::cos(cam.dRotDeg * s_dPi / 180.0);
    const double dSin = std::sin(cam.dRotDeg * s_dPi / 180.0);
    CameraCalib calib;
    calib.dA = dCos * cam.dMmPerPx;
    calib.dB = dSin * cam.dMmPerPx;
    calib.dD = dSin * cam.dMmPerPx;
    calib.dE = -dCos * cam.dMmPerPx;
    calib.dC = -(calib.dA * (cam.nWidth - 1) / 2.0 + calib.dB * (cam.nHeight - 1) / 2.0);
    calib.dF = -(calib.dD * (cam.nWidth - 1) / 2.0 + calib.dE * (cam.nHeight - 1) / 2.0);
    calib.nImageWidth = cam.nWidth;
    calib.nImageHeight = cam.nHeight;
    calib.strTime = QStringLiteral("2026-11-27T00:30:00");
    return calib;
}

// 20261127 ZJH 相机停在轴位 ptAxis 时，机台上 ptMachine 处、朝 dWorldDeg 的一个 Mark 在图里的样子
align::Point movingPoint(const Cam& camBase, const QPointF& ptAxis, int nToolId, const QPointF& ptMachine,
                         double dWorldDeg = 0) {
    Cam cam = camBase;
    cam.ptCenter = ptAxis;  // 20261127 ZJH 视野中心就在轴位上（吸嘴偏移之类的常数对“挪了多少”没影响）
    align::Point point;
    point.nShotId = 1;
    point.nToolId = nToolId;
    point.nCameraId = 1;
    point.ptPx = cam.toPixel(ptMachine);
    point.dAngleDeg = cam.toPixelAngle(dWorldDeg);
    point.bHasAngle = true;
    return point;
}

// 20261202 ZJH 相机固定、目标示教、一个拍照位把对象点全拍到：最常见的那种对位要算时给的东西
align::StationInput fixedInput(const QList<align::Point>& listNow, const align::StagePose& pose,
                               const AlignRecipe& recipe, const QMap<int, AlignCalib>& mapCalibs, int nPairs = 2) {
    align::StationInput input;
    input.setting.nPairs = nPairs;
    input.listObject = {align::Capture{1, pose, listNow}};
    input.recipe = recipe;
    input.mapCalibs = mapCalibs;
    return input;
}

// 20261202 ZJH 一组点的中心
QPointF centroidOf(const QList<QPointF>& listPoints) {
    QPointF ptSum;
    for (const QPointF& pt : listPoints) {
        ptSum += pt;
    }
    return ptSum / static_cast<double>(listPoints.size());
}

// 20261202 ZJH 两条线段 a1–a2、b1–b2 所在直线的交点
QPointF crossOf(const QPointF& a1, const QPointF& a2, const QPointF& b1, const QPointF& b2) {
    const QPointF d1 = a2 - a1, d2 = b2 - b1, gap = b1 - a1;
    const double dT = (gap.x() * d2.y() - gap.y() * d2.x()) / (d1.x() * d2.y() - d1.y() * d2.x());
    return a1 + d1 * dT;
}

}  // namespace

class TstAlign : public QObject {
    Q_OBJECT

private:
    bool m_bHalcon = false;  // 20261126 ZJH 本机 HALCON 能不能用

private Q_SLOTS:
    void initTestCase() {
        QString strWhy;
        m_bHalcon = toolsHaveHalcon() && halconRuntimeOk(strWhy);
    }

    // 20261126 ZJH 换算：像素 ↔ 平台坐标互逆；角度折算；走位的 13 个点
    void conversions() {
        const Cam cam{QPointF(12, 30), 20.0};
        const Stage stage{QPointF(3, -8), 1};
        const AlignCalib calib = truthCalib(cam, stage);
        QVERIFY(calib.isValid());
        for (const QPointF& ptPx : {QPointF(0, 0), QPointF(999, 799), QPointF(123.4, 567.8)}) {
            const QPointF ptMm = align::pixelToStage(calib, ptPx);
            QVERIFY(dist(ptMm, cam.toWorld(ptPx) - stage.ptRotCenter) < 1e-9);
            QVERIFY(dist(align::stageToPixel(calib, ptMm), ptPx) < 1e-6);
        }
        QVERIFY(dist(align::stageToPixelDelta(calib, rot(QPointF(0.01, 0), 20.0)), QPointF(1, 0)) < 1e-9);
        // 20261126 ZJH 图里 0°（朝右）在机台上朝相机转的那个角度；机台上转 30° 在图里也是多 30°
        QVERIFY(std::abs(align::wrapDeg(align::pixelAngleToStage(calib, 0) - 20.0)) < 1e-9);
        QVERIFY(std::abs(align::wrapDeg(align::pixelAngleToStage(calib, 30) - 50.0)) < 1e-9);
        QCOMPARE(align::wrapDeg(190.0), -170.0);
        QCOMPARE(align::wrapDeg(-180.0), 180.0);
        QCOMPARE(align::wrapDeg(725.0), 5.0);
        const auto [dScaleX, dScaleY] = align::calibScale(calib);
        QVERIFY(std::abs(dScaleX - 0.01) < 1e-12 && std::abs(dScaleY - 0.01) < 1e-12);
        // 20261126 ZJH 13 个点：九点平移（第 5 个是起点，θ 不动），四点旋转（X、Y 回起点，θ 一路从 −α 到 +α）
        const QList<AlignCalibPoint> listTargets = align::calibTargets({5, -3, 2}, 0.8, 1.0);
        QCOMPARE(listTargets.size(), 13);
        QCOMPARE(QPointF(listTargets[4].dTargetX, listTargets[4].dTargetY), QPointF(5, -3));
        QCOMPARE(QPointF(listTargets[0].dTargetX, listTargets[0].dTargetY), QPointF(4.2, -3.8));
        for (int i = 0; i < 9; ++i) {
            QVERIFY(!listTargets[i].bRotate);
            QCOMPARE(listTargets[i].dTargetT, 2.0);
        }
        const double arrTurn[4] = {1.0, 1.5, 2.5, 3.0};
        for (int i = 0; i < 4; ++i) {
            QVERIFY(listTargets[9 + i].bRotate);
            QCOMPARE(listTargets[9 + i].dTargetT, arrTurn[i]);
            QCOMPARE(QPointF(listTargets[9 + i].dTargetX, listTargets[9 + i].dTargetY), QPointF(5, -3));
        }
    }

    // 20261126 ZJH 走位过程：到位核对、收点、走完
    void calibRun() {
        align::CalibRun run;
        run.begin(1, 2, 3, {5, -3, 2}, 0.8, 1.0);
        QVERIFY(run.bActive && !run.finished());
        QCOMPARE(run.nextIndex(), 0);
        QString strWhy;
        // 20261126 ZJH 第 1 点该到 (4.2, −3.8, 2)：差一点在容差内，差多了不行，角度差多了也不行
        QVERIFY(run.inPosition({4.205, -3.8, 2.0}, 0.01, 0.01, strWhy));
        QVERIFY(!run.inPosition({4.25, -3.8, 2.0}, 0.01, 0.01, strWhy));
        QVERIFY2(strWhy.contains(QStringLiteral("第 1 点")), qPrintable(strWhy));
        QVERIFY(!run.inPosition({4.2, -3.8, 2.05}, 0.01, 0.01, strWhy));
        for (int i = 0; i < 13; ++i) {
            const AlignCalibPoint target = run.listTargets[i];
            run.addPoint({target.dTargetX, target.dTargetY, target.dTargetT}, QPointF(100 + i, 200), 0.5 * i);
        }
        QVERIFY(run.finished());
        QCOMPARE(run.listPoints[12].dPxX, 112.0);
        QCOMPARE(run.listPoints[12].dPxAngle, 6.0);
        QVERIFY(run.listPoints[12].bRotate);
        QVERIFY(!run.inPosition({5, -3, 3}, 0.01, 0.01, strWhy));  // 20261126 ZJH 没有该走的点了
        const QByteArray baCsv = align::calibCsv(run, AlignCalib{}, false, QStringLiteral("试,一下"));
        QVERIFY(baCsv.startsWith("\xEF\xBB\xBF"));
        QVERIFY(QString::fromUtf8(baCsv).contains(QStringLiteral("\"失败：试,一下\"")));
        QCOMPARE(QString::fromUtf8(baCsv).count(QStringLiteral(",旋转,")),
                 4);  // 20261126 ZJH 表头里是“平移/旋转”，不算
        run.abort();
        QVERIFY(!run.bActive);
    }

    // 20261126 ZJH 标定拟合：两种 θ 方向 × 相机正着 / 转 30°，拟合回来和真值一样
    void fitCalib_data() {
        QTest::addColumn<int>("nSign");
        QTest::addColumn<double>("dCamRot");
        QTest::newRow("逆时针，相机正着") << 1 << 0.0;
        QTest::newRow("顺时针，相机正着") << -1 << 0.0;
        QTest::newRow("逆时针，相机转 30 度") << 1 << 30.0;
        QTest::newRow("顺时针，相机转 −75 度") << -1 << -75.0;
    }
    void fitCalib() {
        if (!m_bHalcon) {
            QSKIP("本机没有 HALCON");
        }
        QFETCH(int, nSign);
        QFETCH(double, dCamRot);
        const Stage stage{QPointF(3, -8), nSign};
        const align::StagePose start{5, -3, 2};
        const QPointF ptMarkHome(40, 25);  // 20261126 ZJH Mark 离旋转中心 50 mm 左右
        Cam cam;
        cam.dRotDeg = dCamRot;
        cam.ptCenter = stage.carry(ptMarkHome, start) + QPointF(0.4, -0.3);  // 20261126 ZJH 起点时 Mark 在视野中间附近
        const QList<AlignCalibPoint> listPoints = calibPoints(cam, stage, ptMarkHome, start, 0.8, 1.0);
        AlignCalib calib;
        QString strErr;
        QVERIFY2(align::fitCalib(listPoints, cam.nWidth, cam.nHeight, 0.5, calib, strErr), qPrintable(strErr));
        calib.strTime = QStringLiteral("now");
        QVERIFY(calib.isValid());
        QCOMPARE(calib.nThetaSign, nSign);
        QVERIFY(calib.dRmsPx < 1e-6);
        QVERIFY(calib.dRotRmsPx < 1e-6);
        QCOMPARE(calib.listPoints.size(), 13);
        const AlignCalib truth = truthCalib(cam, stage);
        // 20261126 ZJH 图上四个角和中间：换出来的平台坐标和真值差不到 1e-6 mm（旋转中心离 50 mm 也一样）
        for (const QPointF& ptPx :
             {QPointF(0, 0), QPointF(999, 0), QPointF(0, 799), QPointF(999, 799), QPointF(500, 400)}) {
            QVERIFY2(dist(align::pixelToStage(calib, ptPx), align::pixelToStage(truth, ptPx)) < 1e-6,
                     qPrintable(QStringLiteral("%1 %2").arg(ptPx.x()).arg(ptPx.y())));
        }
    }

    // 20261126 ZJH θ 方向的两样旁证：圆形 Mark 靠弧的弯向；弧太短又是圆形 Mark 就不认；两样说的相反也不认
    void fitCalibSign() {
        if (!m_bHalcon) {
            QSKIP("本机没有 HALCON");
        }
        const Stage stage{QPointF(3, -8), -1};
        const align::StagePose start{5, -3, 2};
        const QPointF ptMarkHome(40, 25);
        Cam cam;
        cam.ptCenter = stage.carry(ptMarkHome, start);
        AlignCalib calib;
        QString strErr;
        // 20261126 ZJH 圆形 Mark、转 ±3°（弧够长）：靠弯向定出顺时针
        QVERIFY2(align::fitCalib(calibPoints(cam, stage, ptMarkHome, start, 0.8, 3.0, true), cam.nWidth, cam.nHeight,
                                 0.5, calib, strErr),
                 qPrintable(strErr));
        QCOMPARE(calib.nThetaSign, -1);
        // 20261126 ZJH 圆形 Mark、只转 ±0.1°：分不出，明确说
        QVERIFY(!align::fitCalib(calibPoints(cam, stage, ptMarkHome, start, 0.8, 0.1, true), cam.nWidth, cam.nHeight,
                                 0.5, calib, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("分不出平台 θ 往哪边转")), qPrintable(strErr));
        // 20261126 ZJH 有方向的 Mark、只转 ±0.1°：靠 Mark 自己的角度定得出
        QVERIFY2(align::fitCalib(calibPoints(cam, stage, ptMarkHome, start, 0.8, 0.1, false), cam.nWidth, cam.nHeight,
                                 0.5, calib, strErr),
                 qPrintable(strErr));
        QCOMPARE(calib.nThetaSign, -1);
        // 20261126 ZJH Mark 的角度被报反了（弧是顺时针的、角度说逆时针）、弧又够长：两样对不上，不认
        QList<AlignCalibPoint> listFlipped = calibPoints(cam, stage, ptMarkHome, start, 0.8, 3.0, false);
        for (AlignCalibPoint& point : listFlipped) {
            point.dPxAngle = -point.dPxAngle;
        }
        QVERIFY(!align::fitCalib(listFlipped, cam.nWidth, cam.nHeight, 0.5, calib, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("两样对不上")), qPrintable(strErr));
        // 20261127 ZJH PLC 写的当前角度小了 10 倍（单位或倍率不对）：Mark 自己转的角度是平台“转的角度”的 10 倍，不认、说清
        QList<AlignCalibPoint> listScaled = calibPoints(cam, stage, ptMarkHome, start, 0.8, 1.0, false);
        for (AlignCalibPoint& point : listScaled) {
            point.dAxisT = start.dT + (point.dAxisT - start.dT) / 10.0;
        }
        QVERIFY(!align::fitCalib(listScaled, cam.nWidth, cam.nHeight, 0.5, calib, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("对不上")) && strErr.contains(QStringLiteral("单位和倍率")),
                 qPrintable(strErr));
        // 20261127 ZJH 写大了 10 倍：也标不成（不管报的是哪一条）
        listScaled = calibPoints(cam, stage, ptMarkHome, start, 0.8, 1.0, false);
        for (AlignCalibPoint& point : listScaled) {
            point.dAxisT = start.dT + (point.dAxisT - start.dT) * 10.0;
        }
        QVERIFY(!align::fitCalib(listScaled, cam.nWidth, cam.nHeight, 0.5, calib, strErr));
        // 20261127 ZJH Mark 的角度一个点往这边、一个点往那边（找得不稳）：不认
        QList<AlignCalibPoint> listJitter = calibPoints(cam, stage, ptMarkHome, start, 0.8, 1.0, false);
        listJitter[10].dPxAngle = 2 * listJitter[4].dPxAngle - listJitter[10].dPxAngle;  // 第 11 点（转 −α/2）反着
        QVERIFY(!align::fitCalib(listJitter, cam.nWidth, cam.nHeight, 0.5, calib, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("对不上")), qPrintable(strErr));
    }

    // 20261126 ZJH 标定做不成的几种：点不够、共线、平台没动、角度没变、有点离群（说清第几点）
    void fitCalibFailures() {
        const Stage stage{QPointF(3, -8), 1};
        const align::StagePose start{5, -3, 2};
        const QPointF ptMarkHome(40, 25);
        Cam cam;
        cam.ptCenter = stage.carry(ptMarkHome, start);
        const QList<AlignCalibPoint> listGood = calibPoints(cam, stage, ptMarkHome, start, 0.8, 1.0);
        AlignCalib calib;
        QString strErr;
        // 20261126 ZJH 点不够（不用 HALCON 就拦下）
        QVERIFY(!align::fitCalib(listGood.mid(0, 2) + listGood.mid(9), cam.nWidth, cam.nHeight, 0.5, calib, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("标定点不够")), qPrintable(strErr));
        QVERIFY(!align::fitCalib(listGood.mid(0, 9) + listGood.mid(9, 1), cam.nWidth, cam.nHeight, 0.5, calib, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("标定点不够")), qPrintable(strErr));
        // 20261126 ZJH 平移点的图上位置共线（Mark 没跟着 Y 动）
        QList<AlignCalibPoint> listLine = listGood;
        for (int i = 0; i < 9; ++i) {
            listLine[i].dPxY = 400;
        }
        QVERIFY(!align::fitCalib(listLine, cam.nWidth, cam.nHeight, 0.5, calib, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("排成了一条线")), qPrintable(strErr));
        // 20261126 ZJH 轴位没走开（PLC 写的当前轴位一直不变）
        QList<AlignCalibPoint> listStill = listGood;
        for (int i = 0; i < 9; ++i) {
            listStill[i].dAxisX = 5;
            listStill[i].dAxisY = -3;
        }
        QVERIFY(!align::fitCalib(listStill, cam.nWidth, cam.nHeight, 0.5, calib, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("轴位没有走开")), qPrintable(strErr));
        if (!m_bHalcon) {
            QSKIP("本机没有 HALCON");
        }
        // 20261126 ZJH 旋转点的角度没变（PLC 写的当前角度一直不变）
        QList<AlignCalibPoint> listNoTurn = listGood;
        for (int i = 9; i < 13; ++i) {
            listNoTurn[i].dAxisT = 2;
        }
        QVERIFY(!align::fitCalib(listNoTurn, cam.nWidth, cam.nHeight, 0.5, calib, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("角度没有变化")), qPrintable(strErr));
        // 20261126 ZJH 第 3 点的 Mark 找偏了 4 个像素：离群，说清第几点；结果照样填好（要看每点残差）但不能用
        QList<AlignCalibPoint> listOutlier = listGood;
        listOutlier[2].dPxX += 4.0;
        calib = AlignCalib{};
        QVERIFY(!align::fitCalib(listOutlier, cam.nWidth, cam.nHeight, 0.5, calib, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("第 3 点（平移）离群")), qPrintable(strErr));
        QCOMPARE(calib.listPoints.size(), 13);
        QVERIFY(calib.listPoints[2].dResidualPx > 0.5);
        // 20261126 ZJH 第 11 点（旋转点）找偏了
        listOutlier = listGood;
        listOutlier[10].dPxY -= 4.0;
        QVERIFY(!align::fitCalib(listOutlier, cam.nWidth, cam.nHeight, 0.5, calib, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("（旋转）离群")), qPrintable(strErr));
    }

    // 20261126 ZJH 对位：照算出来的补偿走完，各对象点和目标重合。
    // 20261202 ZJH 2V2 ~ 5V5；目标示教或者现拍；对象点一个拍照位拍完，或者分两个拍照位拍
    void solve_data() {
        QTest::addColumn<int>("nPoints");
        QTest::addColumn<int>("nSign");
        QTest::addColumn<bool>("bTwoCameras");
        QTest::addColumn<bool>("bLive");
        QTest::addColumn<bool>("bTwoShots");
        QTest::addColumn<QString>("strMethod");
        const QString strLsq = QStringLiteral("lsq");
        QTest::newRow("2V2 一台相机") << 2 << 1 << false << false << false << strLsq;
        QTest::newRow("2V2 一台相机，顺时针") << 2 << -1 << false << false << false << strLsq;
        QTest::newRow("2V2 两台相机") << 2 << 1 << true << false << false << strLsq;
        QTest::newRow("2V2 两台相机，顺时针，目标现拍") << 2 << -1 << true << true << false << strLsq;
        QTest::newRow("2V2 两个拍照位各拍一个点") << 2 << 1 << true << false << true << strLsq;
        QTest::newRow("3V3 目标现拍") << 3 << 1 << false << true << false << strLsq;
        QTest::newRow("4V4 两台相机") << 4 << -1 << true << false << false << strLsq;
        QTest::newRow("4V4 对角线交点") << 4 << 1 << false << false << false << QStringLiteral("diag");
        QTest::newRow("4V4 对角线交点，目标现拍，分两个拍照位")
            << 4 << -1 << false << true << true << QStringLiteral("diag");
        QTest::newRow("5V5 分两个拍照位") << 5 << 1 << false << false << true << strLsq;
        QTest::newRow("5V5 目标现拍") << 5 << -1 << false << true << false << strLsq;
    }
    void solve() {
        QFETCH(int, nPoints);
        QFETCH(int, nSign);
        QFETCH(bool, bTwoCameras);
        QFETCH(bool, bLive);
        QFETCH(bool, bTwoShots);
        QFETCH(QString, strMethod);
        if (!m_bHalcon) {
            QSKIP("本机没有 HALCON");
        }
        const Stage stage{QPointF(3, -8), nSign};
        // 20261126 ZJH 产品上的对位点（原点状态下的机台位置）：两台相机时单数点在相机 1 的视野里、双数点在相机 2 的视野里；
        // 一台相机时 5 个点绕一圈（前 4 个按顺序是个四边形，点 1、3 和点 2、4 是对角）
        const QList<QPointF> listAll =
            bTwoCameras ? QList<QPointF>{QPointF(-40, 30), QPointF(40, 31), QPointF(-38, 32), QPointF(42, 28.5)}
                        : QList<QPointF>{QPointF(-2, 31), QPointF(2.5, 31.5), QPointF(3, 27.5), QPointF(-1.5, 28),
                                         QPointF(0.5, 32.5)};
        const QList<QPointF> listHome = listAll.mid(0, nPoints);
        const QPointF ptCentroid = centroidOf(listHome);
        Cam cam1{bTwoCameras ? QPointF(-39, 31) : QPointF(0, 29.5), 12.0};
        Cam cam2{QPointF(41, 30), -8.0};
        const auto camOf = [&](int nPoint) -> const Cam& { return bTwoCameras && nPoint % 2 == 1 ? cam2 : cam1; };
        const auto camIdOf = [&](int nPoint) { return bTwoCameras && nPoint % 2 == 1 ? 2 : 1; };
        // 20261202 ZJH 分两个拍照位拍对象：前一半点是拍照位 1 拍的，后一半是拍照位 2 拍的
        const auto shotOf = [&](int nPoint) { return bTwoShots && nPoint >= nPoints / 2 ? 2 : 1; };
        align::StationInput input;
        input.setting.nPairs = nPoints;
        input.setting.strMethod = strMethod;
        input.setting.strTarget = bLive ? QStringLiteral("live") : QStringLiteral("teach");
        input.mapCalibs = {{1, truthCalib(cam1, stage)}, {2, truthCalib(cam2, stage)}};
        // 20261126 ZJH 目标：平台在 (1, 2, 0.5°)、产品放得正时各点在机台上的位置。
        // 20261202 ZJH 评审改：示教也是一个拍照位一个拍照位记的——分两个拍照位、目标示教时，示教第二个拍照位前平台
        // 平移了 (0.4, −0.6)（一台相机靠平台走位分别看几个 Mark 的机台就是这样）；各拍照位的目标带着示教时的轴位，
        // 算的时候折到最后一个拍照位示教时的位置下
        const align::StagePose poseTeach{1.0, 2.0, 0.5};
        const align::StagePose poseTeach2 = bTwoShots && !bLive ? align::StagePose{1.4, 1.4, 0.5} : poseTeach;
        const auto poseTeachOf = [&](int nPoint) { return shotOf(nPoint) == 2 ? poseTeach2 : poseTeach; };
        QList<align::Point> listTaught;
        for (int i = 0; i < nPoints; ++i) {
            listTaught << pointOf(camOf(i), stage, 10 + i, camIdOf(i), listHome[i], poseTeachOf(i));
            listTaught.last().nShotId = shotOf(i);
        }
        if (bLive) {
            // 20261202 ZJH 现拍的目标：另一个拍照位（9）抓到的，目标不跟着平台动
            QList<align::Point> listTargetPoints = listTaught;
            for (align::Point& point : listTargetPoints) {
                point.nShotId = 9;
                point.nToolId += 50;
            }
            input.listTarget = {
                align::Capture{9, {7.7, -7.7, 3.3}, listTargetPoints}};  // 20261202 ZJH 拍目标时的轴位不参与
        } else if (bTwoShots) {
            for (int nShot = 1; nShot <= 2; ++nShot) {
                QList<align::Point> listOfShot;
                for (int i = 0; i < nPoints; ++i) {
                    if (shotOf(i) == nShot) {
                        listOfShot << listTaught[i];
                    }
                }
                const align::StagePose poseShot = nShot == 2 ? poseTeach2 : poseTeach;
                input.recipe.listTargets += align::targetsOf(listOfShot, &poseShot);
            }
        } else {
            input.recipe.listTargets = align::targetsOf(listTaught);
        }
        // 20261126 ZJH 来料：偏 (0.6, −0.4) mm、歪 0.8°，平台停在另一个位置 (1.5, 1.2, 0.3°)；
        // 20261202 ZJH 分两个拍照位拍时，拍第二个拍照位前平台又平移了 (0.25, −0.15)
        const QPointF ptOffset(0.6, -0.4);
        const double dOffsetDeg = 0.8;
        const align::StagePose poseFirst{1.5, 1.2, 0.3};
        align::StagePose pose = bTwoShots ? align::StagePose{1.75, 1.05, 0.3} : poseFirst;
        const auto shoot = [&](const align::StagePose& poseA, const align::StagePose& poseB) {
            QList<align::Capture> listCaptures{align::Capture{1, poseA, {}}};
            if (bTwoShots) {
                listCaptures << align::Capture{2, poseB, {}};
            }
            for (int i = 0; i < nPoints; ++i) {
                align::Capture& capture = listCaptures[shotOf(i) - 1];
                capture.listPoints << pointOf(camOf(i), stage, 10 + i, camIdOf(i), listHome[i], capture.pose,
                                              ptCentroid, ptOffset, dOffsetDeg);
                capture.listPoints.last().nShotId = shotOf(i);
            }
            return listCaptures;
        };
        input.listObject = shoot(poseFirst, pose);
        const align::Solution solution = align::solveStation(input);
        QVERIFY2(solution.bOk, qPrintable(solution.strWhy));
        QCOMPARE(solution.nCode, 1);
        QVERIFY(!solution.bInPosition);
        QVERIFY(solution.dMaxResidualMm < 1e-6);
        QCOMPARE(solution.listObjectMm.size(), nPoints);
        QCOMPARE(solution.listTargetMm.size(), nPoints);
        // 20261126 ZJH 平台照补偿走完：每个对象点都到了目标的机台位置
        pose.dX += solution.dX;
        pose.dY += solution.dY;
        pose.dT += solution.dT;
        for (int i = 0; i < nPoints; ++i) {
            const QPointF ptOnStage = rot(listHome[i] - ptCentroid, dOffsetDeg) + ptCentroid + ptOffset;
            // 20261202 ZJH 目标的位置 = 产品放得正、平台停在示教最后一个拍照位时的位置
            QVERIFY2(dist(stage.carry(ptOnStage, pose), stage.carry(listHome[i], poseTeach2)) < 1e-6,
                     qPrintable(QStringLiteral("点 %1").arg(i + 1)));
        }
        // 20261126 ZJH 走完再拍一次：补偿是 0，到位
        input.listObject = shoot(pose, pose);
        const align::Solution again = align::solveStation(input);
        QVERIFY2(again.bOk, qPrintable(again.strWhy));
        QVERIFY(again.bInPosition);
        QVERIFY(std::abs(again.dX) < 1e-6 && std::abs(again.dY) < 1e-6 && std::abs(again.dT) < 1e-6);
    }

    // 20261202 ZJH 对角线交点对中心（用户 2026-12-02 定要做）：来料比目标大一圈、四个角还不一样歪时，
    // 最小二乘对的是四个点的中心，对角线交点对的是两条对角线的交点——走完以后两边的对角线交点重合
    void solveDiagonal() {
        if (!m_bHalcon) {
            QSKIP("本机没有 HALCON");
        }
        const Stage stage{QPointF(3, -8), 1};
        const Cam cam{QPointF(0, 29.5), 5.0};
        const QMap<int, AlignCalib> mapCalibs{{1, truthCalib(cam, stage)}};
        const align::StagePose pose{0.4, -0.3, 0.2};
        // 20261202 ZJH 目标：一个梯形（对角线交点不在四个点的中心上）；对象：大 2%、右上角再多出去一点，转 1.2°、挪开
        const QList<QPointF> listTargetWorld{QPointF(-2, 31), QPointF(2.6, 31.4), QPointF(3.2, 27.4),
                                             QPointF(-1.4, 28)};
        const QPointF ptTargetCross =
            crossOf(listTargetWorld[0], listTargetWorld[2], listTargetWorld[1], listTargetWorld[3]);
        QVERIFY(dist(ptTargetCross, centroidOf(listTargetWorld)) > 0.05);
        QList<QPointF> listObjectWorld;
        for (const QPointF& pt : listTargetWorld) {
            listObjectWorld << rot((pt - ptTargetCross) * 1.02, 1.2) + ptTargetCross + QPointF(0.5, -0.35);
        }
        listObjectWorld[1] += QPointF(0.08, 0.05);
        // 20261202 ZJH 造点：对象在平台上（当前就在 listObjectWorld 这些机台位置），目标示教
        const auto pointAt = [&](int nToolId, const QPointF& ptWorld) {
            align::Point point;
            point.nShotId = 1;
            point.nToolId = nToolId;
            point.nCameraId = 1;
            point.ptPx = cam.toPixel(ptWorld);
            return point;
        };
        QList<align::Point> listTaught, listNow;
        for (int i = 0; i < 4; ++i) {
            listTaught << pointAt(10 + i, listTargetWorld[i]);
            listNow << pointAt(10 + i, listObjectWorld[i]);
        }
        AlignRecipe recipe;
        recipe.listTargets = align::targetsOf(listTaught);
        align::StationInput input = fixedInput(listNow, pose, recipe, mapCalibs, 4);
        input.setting.strMethod = QStringLiteral("diag");
        const align::Solution diag = align::solveStation(input);
        QVERIFY2(diag.bOk, qPrintable(diag.strWhy));
        // 20261202 ZJH 平台照补偿走：平台上的点 w 到了 R(Δθ)·(w − 旋转中心现在的位置) + 旋转中心 + (ΔX, ΔY)
        const QPointF ptCentreNow = stage.ptRotCenter + QPointF(pose.dX, pose.dY);
        const auto moved = [&](const align::Solution& solution) {
            QList<QPointF> listOut;
            for (const QPointF& pt : listObjectWorld) {
                listOut << rot(pt - ptCentreNow, solution.dT) + ptCentreNow + QPointF(solution.dX, solution.dY);
            }
            return listOut;
        };
        const QList<QPointF> listDiag = moved(diag);
        QVERIFY2(dist(crossOf(listDiag[0], listDiag[2], listDiag[1], listDiag[3]), ptTargetCross) < 1e-6,
                 "走完以后对角线交点没对上");
        // 20261202 ZJH 最小二乘对的是中心：对角线交点差着一截；两种算法给的补偿不一样
        input.setting.strMethod = QStringLiteral("lsq");
        const align::Solution lsq = align::solveStation(input);
        QVERIFY2(lsq.bOk, qPrintable(lsq.strWhy));
        const QList<QPointF> listLsq = moved(lsq);
        QVERIFY(dist(centroidOf(listLsq), centroidOf(listTargetWorld)) < 1e-6);
        QVERIFY(dist(crossOf(listLsq[0], listLsq[2], listLsq[1], listLsq[3]), ptTargetCross) > 0.005);
        // 20261202 ZJH 4 个点没绕一圈排（点 2、3 对调，1–3 和 2–4 成了两条对边）：不相交，明确失败
        std::swap(listNow[1], listNow[2]);
        std::swap(listNow[1].nToolId, listNow[2].nToolId);  // 20261202 ZJH 工具还按示教的顺序，只是找到的位置对调了
        input = fixedInput(listNow, pose, recipe, mapCalibs, 4);
        input.setting.strMethod = QStringLiteral("diag");
        const align::Solution crossed = align::solveStation(input);
        QCOMPARE(crossed.nCode, -7);
        QVERIFY2(crossed.strWhy.contains(QStringLiteral("不相交")), qPrintable(crossed.strWhy));
        // 20261202 ZJH 评审改：对象的 4 个点顺时针排、目标的逆时针排（点 2、4 对反了）：两边各自的对角线都相交，
        // 但转角会平均出差 90° 的数——明确失败
        {
            const QList<QPointF> listCw{QPointF(-5, 4), QPointF(5, 4), QPointF(5, -4), QPointF(-5, -4)};
            const QList<QPointF> listCcw{QPointF(-5, 4), QPointF(-5, -4), QPointF(5, -4), QPointF(5, 4)};
            double dPhiBad = 0;
            QPointF ptShiftBad;
            QString strWinding;
            QVERIFY(!align::fitRigid(listCw, listCcw, QStringLiteral("diag"), dPhiBad, ptShiftBad, strWinding));
            QVERIFY2(strWinding.contains(QStringLiteral("绕的方向不一样")), qPrintable(strWinding));
        }
        // 20261202 ZJH 直接调刚体变换：个数不对、算法不认识、对角线配了 3 个点
        double dPhi = 0;
        QPointF ptShift;
        QString strErr;
        const QList<QPointF> listA{QPointF(0, 0), QPointF(10, 0), QPointF(10, 5)};
        QVERIFY(!align::fitRigid(listA.mid(0, 1), listA.mid(0, 1), QStringLiteral("lsq"), dPhi, ptShift, strErr));
        QVERIFY(!align::fitRigid(listA, listA.mid(0, 2), QStringLiteral("lsq"), dPhi, ptShift, strErr));
        QVERIFY(!align::fitRigid(listA, listA, QStringLiteral("diag"), dPhi, ptShift, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("只有 4 个点")), qPrintable(strErr));
        QVERIFY(!align::fitRigid(listA, listA, QStringLiteral("magic"), dPhi, ptShift, strErr));
        // 20261202 ZJH 两个点：转 90°、挪 (1, 2)
        QVERIFY2(align::fitRigid({QPointF(0, 0), QPointF(10, 0)}, {QPointF(1, 2), QPointF(1, 12)},
                                 QStringLiteral("lsq"), dPhi, ptShift, strErr),
                 qPrintable(strErr));
        QVERIFY(std::abs(dPhi - 90) < 1e-9 && dist(ptShift, QPointF(1, 2)) < 1e-9);
        // 20261202 ZJH 对角线的转角在 ±180° 附近不跳：正方形转 179°
        const QList<QPointF> listSquare{QPointF(-5, 5), QPointF(5, 5), QPointF(5, -5), QPointF(-5, -5)};
        QList<QPointF> listTurned;
        for (const QPointF& pt : listSquare) {
            listTurned << rot(pt, 179.0) + QPointF(0.3, 0.1);
        }
        QVERIFY2(align::fitRigid(listSquare, listTurned, QStringLiteral("diag"), dPhi, ptShift, strErr),
                 qPrintable(strErr));
        QVERIFY2(std::abs(dPhi - 179.0) < 1e-9 && dist(ptShift, QPointF(0.3, 0.1)) < 1e-9, qPrintable(strErr));
    }

    // 20261126 ZJH 核对和失败：补偿超限、形状对不上、偏置、到位容差、没示教、示教对不上、没标定、几台相机 θ 方向不一样；
    // 20261202 ZJH 点数和对位方式对不上、一个点不做、相机移动配现拍不做、抓对象的拍照位之间平台转过
    void solveChecks() {
        if (!m_bHalcon) {
            QSKIP("本机没有 HALCON");
        }
        const Stage stage{QPointF(3, -8), 1};
        const Cam cam{QPointF(0, 29.5), 0.0};
        QMap<int, AlignCalib> mapCalibs{{1, truthCalib(cam, stage)}};
        const align::StagePose pose{0, 0, 0};
        const QList<QPointF> listHome{QPointF(-2, 30), QPointF(2.5, 31)};
        const QPointF ptCentroid = (listHome[0] + listHome[1]) / 2.0;
        const auto shoot = [&](const QPointF& ptOffset, double dOffsetDeg) {
            return QList<align::Point>{pointOf(cam, stage, 10, 1, listHome[0], pose, ptCentroid, ptOffset, dOffsetDeg),
                                       pointOf(cam, stage, 11, 1, listHome[1], pose, ptCentroid, ptOffset, dOffsetDeg)};
        };
        AlignRecipe recipe;
        recipe.listTargets = align::targetsOf(shoot({}, 0));
        const auto solveNow = [&](const QList<align::Point>& listNow) {
            return align::solveStation(fixedInput(listNow, pose, recipe, mapCalibs));
        };
        // 20261126 ZJH 偏 0.004 mm：在到位容差 0.01 内，到位；容差收到 0.001 就不到位
        align::Solution solution = solveNow(shoot({0.004, 0}, 0));
        QVERIFY(solution.bOk && solution.bInPosition);
        QVERIFY(std::abs(solution.dX + 0.004) < 1e-9);
        recipe.dTolX = 0.001;
        solution = solveNow(shoot({0.004, 0}, 0));
        QVERIFY(solution.bOk && !solution.bInPosition);
        recipe.dTolX = 0.01;
        // 20261126 ZJH 偏置：加在补偿上；放得正时补偿就是偏置，按偏置判到位
        recipe.dOffsetX = 0.05;
        recipe.dOffsetT = -0.02;
        solution = solveNow(shoot({}, 0));
        QVERIFY(solution.bOk && !solution.bInPosition);
        QVERIFY(std::abs(solution.dX - 0.05) < 1e-9 && std::abs(solution.dT + 0.02) < 1e-9);
        recipe.dOffsetX = 0;
        recipe.dOffsetT = 0;
        // 20261126 ZJH 补偿超限：偏 6 mm（最大 5）不给，说清哪一项；改成不限（0）就给
        solution = solveNow(shoot({6, 0}, 0));
        QVERIFY(!solution.bOk);
        QCOMPARE(solution.nCode, -7);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("ΔX")), qPrintable(solution.strWhy));
        recipe.dMaxX = 0;
        solution = solveNow(shoot({6, 0}, 0));
        QVERIFY(solution.bOk);
        recipe.dMaxX = 5;
        // 20261126 ZJH 角度超限：歪 6°
        solution = solveNow(shoot({}, 6.0));
        QVERIFY(!solution.bOk);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("Δθ")), qPrintable(solution.strWhy));
        // 20261126 ZJH 形状对不上：第 2 个点多出去 0.5 mm（找错了 Mark）。不查时照算、对拢后的差看得到；查就不给
        QList<align::Point> listWrong = shoot({0.2, 0.1}, 0.3);
        listWrong[1].ptPx += QPointF(50, 0);
        solution = solveNow(listWrong);
        QVERIFY(solution.bOk);
        QVERIFY(solution.dMaxResidualMm > 0.2);
        recipe.dShapeTolMm = 0.1;
        solution = solveNow(listWrong);
        QVERIFY(!solution.bOk);
        QCOMPARE(solution.nCode, -7);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("形状对不上")), qPrintable(solution.strWhy));
        recipe.dShapeTolMm = 0;
        // 20261126 ZJH 没示教、工具换了、拍照位换了、相机换了：−8，要重新示教
        AlignRecipe recipeEmpty;
        solution = align::solveStation(fixedInput(shoot({}, 0), pose, recipeEmpty, mapCalibs));
        QCOMPARE(solution.nCode, -8);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("还没示教")), qPrintable(solution.strWhy));
        QList<align::Point> listOtherTool = shoot({}, 0);
        listOtherTool[1].nToolId = 99;
        solution = solveNow(listOtherTool);
        QCOMPARE(solution.nCode, -8);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("重新示教")), qPrintable(solution.strWhy));
        QList<align::Point> listOtherShot = shoot({}, 0);
        listOtherShot[1].nShotId = 2;
        QCOMPARE(solveNow(listOtherShot).nCode, -8);
        QList<align::Point> listOtherCam = shoot({}, 0);
        listOtherCam[1].nCameraId = 2;
        QCOMPARE(solveNow(listOtherCam).nCode, -8);
        // 20261202 ZJH 只拍到 1 个点、对位方式是 2V2：−8，说清要几个、拍到几个
        solution = solveNow(shoot({}, 0).mid(0, 1));
        QCOMPARE(solution.nCode, -8);
        QVERIFY2(
            solution.strWhy.contains(QStringLiteral("2V2")) && solution.strWhy.contains(QStringLiteral("拍到 1 个")),
            qPrintable(solution.strWhy));
        // 20261202 ZJH 对位方式设成 1 个点、6 个点：不做（−2）；对角线配了 2V2、相机移动配了现拍：−2
        align::StationInput inputBad = fixedInput(shoot({}, 0).mid(0, 1), pose, recipe, mapCalibs, 1);
        QCOMPARE(align::solveStation(inputBad).nCode, -2);
        inputBad = fixedInput(shoot({}, 0), pose, recipe, mapCalibs, 6);
        QCOMPARE(align::solveStation(inputBad).nCode, -2);
        inputBad = fixedInput(shoot({}, 0), pose, recipe, mapCalibs);
        inputBad.setting.strMethod = QStringLiteral("diag");
        solution = align::solveStation(inputBad);
        QCOMPARE(solution.nCode, -2);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("只有 4V4")), qPrintable(solution.strWhy));
        inputBad = fixedInput(shoot({}, 0), pose, recipe, mapCalibs);
        inputBad.setting.strMount = QStringLiteral("moving");
        inputBad.setting.strTarget = QStringLiteral("live");
        QCOMPARE(align::solveStation(inputBad).nCode, -2);
        // 20261202 ZJH 目标现拍：目标点少一个 −8；目标那台相机没标定 −8
        align::StationInput inputLive = fixedInput(shoot({0.1, 0}, 0), pose, recipeEmpty, mapCalibs);
        inputLive.setting.strTarget = QStringLiteral("live");
        inputLive.listTarget = {align::Capture{2, pose, shoot({}, 0)}};
        solution = align::solveStation(inputLive);
        QVERIFY2(solution.bOk, qPrintable(solution.strWhy));
        QVERIFY(std::abs(solution.dX + 0.1) < 1e-9);
        inputLive.listTarget[0].listPoints.removeLast();
        solution = align::solveStation(inputLive);
        QCOMPARE(solution.nCode, -8);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("目标点")), qPrintable(solution.strWhy));
        inputLive.listTarget = {align::Capture{2, pose, shoot({}, 0)}};
        inputLive.listTarget[0].listPoints[1].nCameraId = 7;
        solution = align::solveStation(inputLive);
        QCOMPARE(solution.nCode, -8);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("目标点 2")), qPrintable(solution.strWhy));
        // 20261126 ZJH 相机没做对位标定：−8
        solution = align::solveStation(fixedInput(shoot({}, 0), pose, recipe, {}));
        QCOMPARE(solution.nCode, -8);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("还没做对位标定")), qPrintable(solution.strWhy));
        // 20261202 ZJH 评审改：给了“这台相机的标定为什么用不了”（相机映射过期之类）就照它说，不只说没标定
        align::StationInput inputWhy = fixedInput(shoot({}, 0), pose, recipe, {});
        inputWhy.mapCalibWhy.insert(1, QStringLiteral("相机2是从相机1映射过来的：要重新做映射"));
        solution = align::solveStation(inputWhy);
        QCOMPARE(solution.nCode, -8);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("要重新做映射")), qPrintable(solution.strWhy));
        // 20261126 ZJH 两台相机标出来的 θ 方向相反：−7
        AlignRecipe recipeTwo;
        QList<align::Point> listTwoCams = shoot({}, 0);
        listTwoCams[1].nCameraId = 2;
        recipeTwo.listTargets = align::targetsOf(listTwoCams);
        AlignCalib calibOther = truthCalib(cam, stage);
        calibOther.nThetaSign = -1;
        mapCalibs.insert(2, calibOther);
        solution = align::solveStation(fixedInput(listTwoCams, pose, recipeTwo, mapCalibs));
        QCOMPARE(solution.nCode, -7);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("θ 的方向不一样")), qPrintable(solution.strWhy));
        // 20261126 ZJH 两个点挤在同一个位置：定不出角度
        QList<align::Point> listSame = shoot({}, 0);
        listSame[1].ptPx = listSame[0].ptPx;
        solution = solveNow(listSame);
        QCOMPARE(solution.nCode, -7);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("挤在同一个位置")), qPrintable(solution.strWhy));
        // 20261202 ZJH 两个拍照位各抓一个对象点，中间平台转了 0.5°：合不到一起，−7
        AlignRecipe recipeSplit;
        QList<align::Point> listSplit = shoot({}, 0);
        listSplit[1].nShotId = 2;
        recipeSplit.listTargets = align::targetsOf(listSplit);
        align::StationInput inputSplit = fixedInput({listSplit[0]}, pose, recipeSplit, mapCalibs);
        inputSplit.listObject << align::Capture{2, {0, 0, 0.5}, {listSplit[1]}};
        solution = align::solveStation(inputSplit);
        QCOMPARE(solution.nCode, -7);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("平台转过")), qPrintable(solution.strWhy));
        // 20261202 ZJH 评审改：对象点分两个拍照位抓，示教时却没记下轴位（没读到 PLC）：不能当它们是同一个平台位置下拍的，−8
        inputSplit.listObject[1].pose = pose;
        solution = align::solveStation(inputSplit);
        QCOMPARE(solution.nCode, -8);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("没读到 PLC 的当前轴位")), qPrintable(solution.strWhy));
        // 20261202 ZJH 记了轴位就能算（两个拍照位示教时平台都在原位）
        recipeSplit.listTargets = align::targetsOf({listSplit[0]}, &pose) + align::targetsOf({listSplit[1]}, &pose);
        inputSplit.recipe = recipeSplit;
        solution = align::solveStation(inputSplit);
        QVERIFY2(solution.bOk && solution.bInPosition, qPrintable(solution.strWhy));
        // 20261202 ZJH 按“相机移动”示教的目标拿到相机固定的机构上：不认，−8
        inputSplit.recipe.listTargets[0].bCameraMoves = true;
        solution = align::solveStation(inputSplit);
        QCOMPARE(solution.nCode, -8);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("相机移动")), qPrintable(solution.strWhy));
        // 20261202 ZJH 评审改：两个对象点几乎重合（两个拍照位拍到了同一个 Mark，只差一点噪声），目标点隔着 4.6 mm：
        // 不是“完全重合”也要拦，不然转角是噪声定的
        QList<align::Point> listNear = shoot({}, 0);
        listNear[1].ptPx = listNear[0].ptPx + QPointF(0.4, -0.3);
        solution = solveNow(listNear);
        QCOMPARE(solution.nCode, -7);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("差了一倍以上")), qPrintable(solution.strWhy));
    }

    // 20261126 ZJH 对位点从一拍的结果里取：缺省是每个轮廓匹配、指定了用指定的；没找到 −6、没训练 −8、工具不给点 −7
    void pointsOfResult() {
        Shot shot;
        shot.nId = 77;
        shot.strPieces = QStringLiteral("align");
        shot.listTools = {{1, QStringLiteral("source"), QStringLiteral("图像源")},
                          {2, QStringLiteral("shape"), QStringLiteral("左 Mark")},
                          {3, QStringLiteral("line"), QStringLiteral("找线")},
                          {4, QStringLiteral("shape"), QStringLiteral("右 Mark")}};
        QCOMPARE(align::pointToolIds(shot), (QList<int>{2, 4}));
        ShotResult result;
        PieceResult piece;
        ToolRun runLeft{2, QStringLiteral("shape"), QStringLiteral("左 Mark"), {}, 0};
        runLeft.result.pose = Pose2D{100, 200, 3.5};
        runLeft.result.geo.optPoint = QPointF(100, 200);
        ToolRun runLine{3, QStringLiteral("line"), QStringLiteral("找线"), {}, 0};
        runLine.result.geo.optPoint = QPointF(555, 444);
        ToolRun runRight{4, QStringLiteral("shape"), QStringLiteral("右 Mark"), {}, 7};
        runRight.result.pose = Pose2D{800, 210, -1.0};
        piece.listTools = {runLeft, runLine, runRight};
        result.listPieces = {piece};
        QList<align::Point> listPoints;
        int nCode = 0;
        QString strWhy;
        QVERIFY2(align::pointsOf(shot, result, 1, listPoints, nCode, strWhy), qPrintable(strWhy));
        QCOMPARE(listPoints.size(), 2);
        QCOMPARE(listPoints[0].ptPx, QPointF(100, 200));
        QCOMPARE(listPoints[0].nCameraId, 1);  // 20261126 ZJH 没分段：用缺省的相机
        QCOMPARE(listPoints[0].dAngleDeg, 3.5);
        QVERIFY(listPoints[0].bHasAngle);
        QCOMPARE(listPoints[1].ptPx, QPointF(800, 210));
        QCOMPARE(listPoints[1].nCameraId, 7);  // 20261126 ZJH 分了段：用那一段的相机
        const QList<AlignTarget> listTargets = align::targetsOf(listPoints);
        QCOMPARE(listTargets[1].nShotId, 77);  // 20261202 ZJH 带着是哪个拍照位抓的
        QCOMPARE(listTargets[1].nToolId, 4);
        QCOMPARE(listTargets[1].nCameraId, 7);
        QCOMPARE(listTargets[1].dAngleDeg, -1.0);
        QVERIFY(align::targetsMatch(listTargets, listPoints, strWhy));
        QVERIFY(!align::targetsMatch(listTargets, listPoints.mid(0, 1), strWhy));
        QVERIFY(!align::targetsMatch({}, listPoints, strWhy));
        // 20261126 ZJH 指定对位点：找线的点也能当对位点（没有角度）
        shot.alignment.listToolIds = {3, 2};
        QCOMPARE(align::pointToolIds(shot), (QList<int>{3, 2}));
        QVERIFY(align::pointsOf(shot, result, 1, listPoints, nCode, strWhy));
        QCOMPARE(listPoints[0].ptPx, QPointF(555, 444));
        QVERIFY(!listPoints[0].bHasAngle);
        shot.alignment.listToolIds.clear();
        // 20261126 ZJH 右 Mark 没找到：−6，说清是哪个
        result.listPieces[0].listTools[2].result =
            ToolResult::failure(tool_status::s_nNotFound, QStringLiteral("分数不够"));
        QVERIFY(!align::pointsOf(shot, result, 1, listPoints, nCode, strWhy));
        QCOMPARE(nCode, -6);
        QVERIFY2(strWhy.contains(QStringLiteral("对位点 2（右 Mark）没找到：分数不够")), qPrintable(strWhy));
        // 20261126 ZJH 没训练：−8
        result.listPieces[0].listTools[2].result =
            ToolResult::failure(tool_status::s_nNotTrained, QStringLiteral("还没训练"));
        QVERIFY(!align::pointsOf(shot, result, 1, listPoints, nCode, strWhy));
        QCOMPARE(nCode, -8);
        // 20261127 ZJH 工具的状态汇总出来不是负数（判定不合格 → 2）：对位上也是没成，回 −7，不能回成正数
        result.listPieces[0].listTools[2].result = ToolResult::failure(tool_status::s_nJudgeNg, QStringLiteral("超限"));
        QVERIFY(!align::pointsOf(shot, result, 1, listPoints, nCode, strWhy));
        QCOMPARE(nCode, -7);
        // 20261126 ZJH 工具这一拍没跑（被删了）：−7
        result.listPieces[0].listTools.removeLast();
        QVERIFY(!align::pointsOf(shot, result, 1, listPoints, nCode, strWhy));
        QCOMPARE(nCode, -7);
        // 20261126 ZJH 一个定位工具都没有：−8；超过 5 个：−2
        Shot shotEmpty;
        QVERIFY(!align::pointsOf(shotEmpty, result, 1, listPoints, nCode, strWhy));
        QCOMPARE(nCode, -8);
        shotEmpty.alignment.listToolIds = {1, 2, 3, 4, 5, 6};
        QVERIFY(!align::pointsOf(shotEmpty, result, 1, listPoints, nCode, strWhy));
        QCOMPARE(nCode, -2);
    }

    // 20261127 ZJH 第二种机构（相机移动、产品不动）：相机走到每个位置各拍一张，算出来的就是产品相对示教时挪了多少、转了多少。
    // 20261202 ZJH 一个位置一个拍照位（拍照位 id = 100 + 第几个位置）
    void solveMoving_data() {
        QTest::addColumn<int>("nPositions");
        QTest::addColumn<int>("nTools");
        QTest::addColumn<double>("dCamRot");
        QTest::newRow("两个位置各一个点") << 2 << 1 << 0.0;
        QTest::newRow("两个位置各一个点，相机转 25 度") << 2 << 1 << 25.0;
        QTest::newRow("四个位置各一个点") << 4 << 1 << -10.0;
        QTest::newRow("一个位置两个点") << 1 << 2 << 5.0;
        QTest::newRow("两个位置各两个点") << 2 << 2 << 0.0;
        QTest::newRow("五个位置各一个点") << 5 << 1 << 15.0;
    }
    void solveMoving() {
        QFETCH(int, nPositions);
        QFETCH(int, nTools);
        QFETCH(double, dCamRot);
        if (!m_bHalcon) {
            QSKIP("本机没有 HALCON");
        }
        Cam cam;
        cam.dRotDeg = dCamRot;
        // 20261127 ZJH 每个位置：相机停在哪、这个位置上各对位点在机台上的位置（一个位置上的两个点隔 3 mm，在一个视野里）
        const QList<QPointF> listAxes{QPointF(10.3, 19.8), QPointF(59.7, 22.1), QPointF(60.2, 71.9), QPointF(9.8, 70.4),
                                      QPointF(35.1, 45.6)};
        const auto markOf = [&](int nPosition, int nTool) {
            return listAxes[nPosition - 1] + QPointF(-0.3 + 3.0 * nTool, 0.2 - 0.4 * nTool);
        };
        const auto captureOf = [&](int nPosition, const QPointF& ptAxis, const QPointF& ptMove, double dTurn,
                                   const QPointF& ptRef) {
            align::Capture capture{100 + nPosition, {ptAxis.x(), ptAxis.y(), 0}, {}};
            for (int nTool = 0; nTool < nTools; ++nTool) {
                const QPointF ptNow = rot(markOf(nPosition, nTool) - ptRef, dTurn) + ptRef + ptMove;
                capture.listPoints << movingPoint(cam, ptAxis, 10 + nTool, ptNow, dTurn);
                capture.listPoints.last().nShotId = capture.nShotId;
            }
            return capture;
        };
        align::StationInput input;
        input.setting.nPairs = nPositions * nTools;
        input.setting.strMount = QStringLiteral("moving");
        input.mapNine = {{1, truthMovingCalib(cam)}};
        // 20261127 ZJH 示教：一个位置（拍照位）一个位置记；故意倒着记，结果照拍照位的顺序排好
        QList<int> listShotOrder;
        QPointF ptRef;  // 20261127 ZJH 基准点 = 示教时各点的中心
        for (int nPosition = 1; nPosition <= nPositions; ++nPosition) {
            listShotOrder << 100 + nPosition;
            for (int nTool = 0; nTool < nTools; ++nTool) {
                ptRef += markOf(nPosition, nTool);
            }
        }
        ptRef /= nPositions * nTools;
        for (int nPosition = nPositions; nPosition >= 1; --nPosition) {
            const align::Capture capture = captureOf(nPosition, listAxes[nPosition - 1], {}, 0, ptRef);
            input.recipe.listTargets = align::replaceShotTargets(
                input.recipe.listTargets, align::targetsOf(capture.listPoints, &capture.pose, true), capture.nShotId,
                listShotOrder);
        }
        QCOMPARE(input.recipe.listTargets.size(), nPositions * nTools);
        QCOMPARE(input.recipe.listTargets.first().nShotId, 101);
        QVERIFY(input.recipe.listTargets.first().bHasAxis);
        // 20261127 ZJH 来料：绕基准点转 0.8°、挪 (0.6, −0.4)；相机这次停的位置也和示教时差一点
        const double dTurn = 0.8;
        const QPointF ptMove(0.6, -0.4);
        for (int nPosition = 1; nPosition <= nPositions; ++nPosition) {
            input.listObject << captureOf(nPosition, listAxes[nPosition - 1] + QPointF(0.12 * nPosition, -0.07), ptMove,
                                          dTurn, ptRef);
        }
        const align::Solution solution = align::solveStation(input);
        QVERIFY2(solution.bOk, qPrintable(solution.strWhy));
        QVERIFY2(std::abs(solution.dX - 0.6) < 1e-6 && std::abs(solution.dY + 0.4) < 1e-6 &&
                     std::abs(solution.dT - dTurn) < 1e-6,
                 qPrintable(QStringLiteral("%1 %2 %3").arg(solution.dX).arg(solution.dY).arg(solution.dT)));
        QVERIFY(!solution.bInPosition);
        QVERIFY(solution.dMaxResidualMm < 1e-6);
        QCOMPARE(solution.listObjectMm.size(), nPositions * nTools);
        // 20261127 ZJH 产品没动、相机停的位置差一点：补偿是 0、到位
        input.listObject.clear();
        for (int nPosition = 1; nPosition <= nPositions; ++nPosition) {
            input.listObject << captureOf(nPosition, listAxes[nPosition - 1] + QPointF(-0.2, 0.15), {}, 0, ptRef);
        }
        const align::Solution same = align::solveStation(input);
        QVERIFY2(same.bOk && same.bInPosition, qPrintable(same.strWhy));
        QVERIFY(std::abs(same.dX) < 1e-6 && std::abs(same.dY) < 1e-6 && std::abs(same.dT) < 1e-6);
    }

    // 20261127 ZJH 第二种机构的核对：没标定、没示教、没示教全、示教以后改过设置都是 −8；补偿超限 −7；
    // 两种机构的目标不能混着用
    void solveMovingChecks() {
        Cam cam;
        const QPointF ptAxis1(10, 20), ptAxis2(60, 22);
        const auto captureOf = [&](int nShotId, const QPointF& ptAxis, const QPointF& ptMark) {
            align::Capture capture{nShotId, {ptAxis.x(), ptAxis.y(), 0}, {movingPoint(cam, ptAxis, 10, ptMark)}};
            capture.listPoints[0].nShotId = nShotId;
            return capture;
        };
        const QList<align::Capture> listTeach{captureOf(101, ptAxis1, ptAxis1), captureOf(102, ptAxis2, ptAxis2)};
        align::StationInput input;
        input.setting.strMount = QStringLiteral("moving");
        input.mapNine = {{1, truthMovingCalib(cam)}};
        input.listObject = listTeach;
        // 20261127 ZJH 没示教
        align::Solution solution = align::solveStation(input);
        QCOMPARE(solution.nCode, -8);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("还没示教")), qPrintable(solution.strWhy));
        // 20261127 ZJH 只示教了第一个拍照位
        input.recipe.listTargets = align::targetsOf(listTeach[0].listPoints, &listTeach[0].pose, true);
        QCOMPARE(align::solveStation(input).nCode, -8);
        // 20261127 ZJH 两个都示教了
        input.recipe.listTargets += align::targetsOf(listTeach[1].listPoints, &listTeach[1].pose, true);
        QCOMPARE(input.recipe.listTargets[1].dAxisX, 60.0);
        // 20261127 ZJH 相机没做九点标定：−8
        align::StationInput inputNoCalib = input;
        inputNoCalib.mapNine.clear();
        solution = align::solveStation(inputNoCalib);
        QCOMPARE(solution.nCode, -8);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("九点标定")), qPrintable(solution.strWhy));
        // 20261127 ZJH 按“相机固定”示教的目标（没有轴位）拿到相机移动的机构上：不认
        align::StationInput inputFixedTeach = input;
        inputFixedTeach.recipe.listTargets[0].bHasAxis = false;
        solution = align::solveStation(inputFixedTeach);
        QCOMPARE(solution.nCode, -8);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("相机固定")), qPrintable(solution.strWhy));
        if (!m_bHalcon) {
            QSKIP("本机没有 HALCON");
        }
        QVERIFY2(align::solveStation(input).bOk, "示教完原样再算一次应该到位");
        // 20261127 ZJH 产品挪了 6 mm：超过最大补偿量 5 mm，−7
        input.listObject = {captureOf(101, ptAxis1, ptAxis1 + QPointF(6, 0)),
                            captureOf(102, ptAxis2, ptAxis2 + QPointF(6, 0))};
        solution = align::solveStation(input);
        QCOMPARE(solution.nCode, -7);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("最大补偿量")), qPrintable(solution.strWhy));
        // 20261127 ZJH 只拍到第一个拍照位就拿来算：−8
        input.listObject = listTeach.mid(0, 1);
        QCOMPARE(align::solveStation(input).nCode, -8);
        // 20261127 ZJH 两个拍照位的轴位写成了同一个、Mark 也在同一个地方：定不出角度
        const align::Capture captureSame = captureOf(102, ptAxis1, ptAxis1);
        input.recipe.listTargets = align::targetsOf(listTeach[0].listPoints, &listTeach[0].pose, true) +
                                   align::targetsOf(captureSame.listPoints, &captureSame.pose, true);
        input.listObject = {listTeach[0], captureSame};
        solution = align::solveStation(input);
        QCOMPARE(solution.nCode, -7);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("定不出角度")), qPrintable(solution.strWhy));
    }

    // 20261127 ZJH 工具的指纹：训练框、定位点、模板文件变了就变，别的参数（分数门槛、搜索范围）变了不变；
    // 示教以后指纹对不上，目标不认（要重新示教）；老数据（没有指纹）不查
    void toolStamp() {
        Recipe recipe;
        recipe.mapToolParams.insert(
            5, JsonNode::object({{QStringLiteral("box"),
                                  JsonNode::object({{"x", JsonNode::number(100)}, {"y", JsonNode::number(200)}})},
                                 {QStringLiteral("origin"),
                                  JsonNode::object({{"x", JsonNode::number(100)}, {"y", JsonNode::number(200)}})},
                                 {QStringLiteral("minScore"), JsonNode::number(0.6)}}));
        recipe.mapModels.insert(modelFileName(5, QStringLiteral("shm")), QByteArray("model-a"));
        recipe.mapModels.insert(modelFileName(50, QStringLiteral("shm")), QByteArray("other tool"));
        const QString strStamp = align::toolStamp(recipe, 5);
        QVERIFY(!strStamp.isEmpty());
        QCOMPARE(align::toolStamp(recipe, 5), strStamp);
        Recipe recipeEdit = recipe;
        recipeEdit.mapToolParams[5].set(QStringLiteral("minScore"), JsonNode::number(0.8));
        recipeEdit.mapToolParams[5].set(QStringLiteral("search"), JsonNode::object({{"w", JsonNode::number(300)}}));
        recipeEdit.mapModels[modelFileName(50, QStringLiteral("shm"))] = QByteArray("other tool changed");
        QCOMPARE(align::toolStamp(recipeEdit, 5), strStamp);  // 20261127 ZJH 不相干的改动：不变
        recipeEdit = recipe;
        recipeEdit.mapToolParams[5].set(QStringLiteral("origin"),
                                        JsonNode::object({{"x", JsonNode::number(120)}, {"y", JsonNode::number(200)}}));
        QVERIFY(align::toolStamp(recipeEdit, 5) != strStamp);  // 20261127 ZJH 定位点挪了
        recipeEdit = recipe;
        recipeEdit.mapModels[modelFileName(5, QStringLiteral("shm"))] = QByteArray("model-b");
        QVERIFY(align::toolStamp(recipeEdit, 5) != strStamp);  // 20261127 ZJH 重新训练了
        // 20261127 ZJH 没有训练框、定位点的工具：看全部参数
        recipe.mapToolParams.insert(7, JsonNode::object({{QStringLiteral("mode"), JsonNode::string("cross")}}));
        const QString strGeo = align::toolStamp(recipe, 7);
        recipe.mapToolParams[7].set(QStringLiteral("mode"), JsonNode::string("mid"));
        QVERIFY(align::toolStamp(recipe, 7) != strGeo);
        QCOMPARE(align::toolStamps(recipe, {5, 7}).size(), 2);
        // 20261127 ZJH 示教时带上指纹；之后工具动过：对不上
        QList<align::Point> listPoints{align::Point{3, 5, 1, QPointF(100, 200), 0, true, {}}};
        align::stampPoints(listPoints, {{5, strStamp}});
        QCOMPARE(listPoints[0].strStamp, strStamp);
        const QList<AlignTarget> listTargets = align::targetsOf(listPoints);
        QCOMPARE(listTargets[0].strStamp, strStamp);
        const QList<align::ShotPoints> listShots{{3, 1, QStringLiteral("拍照位1"), {5}}};
        QString strWhy;
        QVERIFY(align::targetsMatchShots(listTargets, listShots, strWhy, {{5, strStamp}}));
        QVERIFY(align::targetsMatchShots(listTargets, listShots, strWhy));  // 20261127 ZJH 不给现在的指纹：不查
        QVERIFY(!align::targetsMatchShots(listTargets, listShots, strWhy, {{5, QStringLiteral("changed")}}));
        QVERIFY2(strWhy.contains(QStringLiteral("重新训练过")), qPrintable(strWhy));
        listPoints[0].strStamp = QStringLiteral("changed");
        QVERIFY(!align::targetsMatch(listTargets, listPoints, strWhy));
        QVERIFY2(strWhy.contains(QStringLiteral("重新训练过")), qPrintable(strWhy));
        // 20261127 ZJH 老数据（目标里没有指纹）：不查
        QList<AlignTarget> listOld = listTargets;
        listOld[0].strStamp.clear();
        QVERIFY(align::targetsMatch(listOld, listPoints, strWhy));
    }

    // 20261126 ZJH 品种参数的检查、记录文件的一行
    void recipeAndRecord() {
        AlignRecipe recipe;
        QString strErr;
        QVERIFY(align::checkRecipe(recipe, strErr));
        recipe.dTolX = -0.1;
        QVERIFY(!align::checkRecipe(recipe, strErr));
        recipe.dTolX = 0.01;
        recipe.dOffsetY = std::nan("");
        QVERIFY(!align::checkRecipe(recipe, strErr));
        const QByteArray baHeader = align::recordCsvHeader();
        QVERIFY(baHeader.startsWith("\xEF\xBB\xBF"));
        align::Solution solution;
        solution.bOk = true;
        solution.nCode = 1;
        solution.dX = 0.1234;
        solution.dY = -0.5;
        solution.dT = 0.0321;
        solution.bInPosition = false;
        solution.listObjectMm = {QPointF(1, 2), QPointF(3, 4)};
        const QString strLine = QString::fromUtf8(align::recordCsvLine(
            QDateTime(QDate(2026, 11, 26), QTime(22, 0, 0)), QStringLiteral("SN,1"), 3, solution, {1.5, 2.5, 0.25}));
        QVERIFY2(strLine.contains(QStringLiteral("\"SN,1\",3,1,0.1234,-0.5000,0.0321,0,")), qPrintable(strLine));
        QVERIFY2(strLine.contains(QStringLiteral("1.5000,2.5000,0.2500,,1.0000,2.0000,3.0000,4.0000,,,,,,")),
                 qPrintable(strLine));
        // 20261126 ZJH 表头和一行的格数一样
        QCOMPARE(QString::fromUtf8(baHeader).count(QLatin1Char(',')),
                 QString(strLine).remove(QStringLiteral("\"SN,1\"")).count(QLatin1Char(',')));
        // 20261126 ZJH 没成的一行：补偿量留空，写原因
        align::Solution failed;
        failed.nCode = -6;
        failed.strWhy = QStringLiteral("对位点 1 没找到");
        const QString strFailed =
            QString::fromUtf8(align::recordCsvLine(QDateTime::currentDateTime(), QString(), 1, failed, {0, 0, 0}));
        QVERIFY2(strFailed.contains(QStringLiteral(",1,-6,,,,,,")), qPrintable(strFailed));
        QVERIFY(strFailed.contains(QStringLiteral("对位点 1 没找到")));
    }
};

QTEST_GUILESS_MAIN(TstAlign)
#include "tst_align.moc"
