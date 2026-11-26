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
    point.nToolId = nToolId;
    point.nCameraId = 1;
    point.ptPx = cam.toPixel(ptMachine);
    point.dAngleDeg = cam.toPixelAngle(dWorldDeg);
    point.bHasAngle = true;
    return point;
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

    // 20261126 ZJH 对位：照算出来的补偿走完，各点和目标重合
    void solve_data() {
        QTest::addColumn<int>("nPoints");
        QTest::addColumn<int>("nSign");
        QTest::addColumn<bool>("bTwoCameras");
        QTest::newRow("一个点（用 Mark 的角度）") << 1 << 1 << false;
        QTest::newRow("一个点，顺时针") << 1 << -1 << false;
        QTest::newRow("两个点一台相机") << 2 << 1 << false;
        QTest::newRow("两个点一台相机，顺时针") << 2 << -1 << false;
        QTest::newRow("两个点两台相机") << 2 << 1 << true;
        QTest::newRow("两个点两台相机，顺时针") << 2 << -1 << true;
        QTest::newRow("四个点两台相机") << 4 << -1 << true;
    }
    void solve() {
        QFETCH(int, nPoints);
        QFETCH(int, nSign);
        QFETCH(bool, bTwoCameras);
        if (nPoints >= 2 && !m_bHalcon) {
            QSKIP("本机没有 HALCON");
        }
        const Stage stage{QPointF(3, -8), nSign};
        // 20261126 ZJH 产品上的对位点（原点状态下的机台位置）：前两个在相机 1 的视野里，后两个在相机 2 的视野里（两台相机时）
        const QList<QPointF> listAll =
            bTwoCameras ? QList<QPointF>{QPointF(-40, 30), QPointF(40, 31), QPointF(-38, 32), QPointF(42, 28.5)}
                        : QList<QPointF>{QPointF(-2, 30), QPointF(2.5, 31), QPointF(-1, 28), QPointF(3, 27.5)};
        const QList<QPointF> listHome = listAll.mid(0, nPoints);
        QPointF ptCentroid;
        for (const QPointF& pt : listHome) {
            ptCentroid += pt;
        }
        ptCentroid /= nPoints;
        Cam cam1{bTwoCameras ? QPointF(-39, 31) : QPointF(0, 29.5), 12.0};
        Cam cam2{QPointF(41, 30), -8.0};
        const auto camOf = [&](int nPoint) -> const Cam& { return bTwoCameras && nPoint % 2 == 1 ? cam2 : cam1; };
        const auto camIdOf = [&](int nPoint) { return bTwoCameras && nPoint % 2 == 1 ? 2 : 1; };
        QMap<int, AlignCalib> mapCalibs{{1, truthCalib(cam1, stage)}, {2, truthCalib(cam2, stage)}};
        // 20261126 ZJH 示教：平台在 (1, 2, 0.5°)，产品放得正
        const align::StagePose poseTeach{1.0, 2.0, 0.5};
        QList<align::Point> listTaught;
        for (int i = 0; i < nPoints; ++i) {
            listTaught << pointOf(camOf(i), stage, 10 + i, camIdOf(i), listHome[i], poseTeach);
        }
        AlignRecipe recipe;
        recipe.listTargets = align::targetsOf(listTaught);
        // 20261126 ZJH 来料：偏 (0.6, −0.4) mm、歪 0.8°，平台停在另一个位置 (1.5, 1.2, 0.3°)
        const QPointF ptOffset(0.6, -0.4);
        const double dOffsetDeg = 0.8;
        align::StagePose pose{1.5, 1.2, 0.3};
        QList<align::Point> listNow;
        for (int i = 0; i < nPoints; ++i) {
            listNow << pointOf(camOf(i), stage, 10 + i, camIdOf(i), listHome[i], pose, ptCentroid, ptOffset,
                               dOffsetDeg);
        }
        const align::Solution solution =
            align::solve(listNow, recipe.listTargets, mapCalibs, recipe, QPointF(pose.dX, pose.dY));
        QVERIFY2(solution.bOk, qPrintable(solution.strWhy));
        QCOMPARE(solution.nCode, 1);
        QVERIFY(!solution.bInPosition);
        QVERIFY(solution.dMaxResidualMm < 1e-6);
        QCOMPARE(solution.listObjectMm.size(), nPoints);
        // 20261126 ZJH 平台照补偿走完：每个对位点都回到示教时的机台位置
        pose.dX += solution.dX;
        pose.dY += solution.dY;
        pose.dT += solution.dT;
        for (int i = 0; i < nPoints; ++i) {
            const QPointF ptOnStage = rot(listHome[i] - ptCentroid, dOffsetDeg) + ptCentroid + ptOffset;
            QVERIFY2(dist(stage.carry(ptOnStage, pose), stage.carry(listHome[i], poseTeach)) < 1e-6,
                     qPrintable(QStringLiteral("点 %1").arg(i + 1)));
        }
        // 20261126 ZJH 走完再拍一次：补偿是 0，到位
        QList<align::Point> listAfter;
        for (int i = 0; i < nPoints; ++i) {
            listAfter << pointOf(camOf(i), stage, 10 + i, camIdOf(i), listHome[i], pose, ptCentroid, ptOffset,
                                 dOffsetDeg);
        }
        const align::Solution again =
            align::solve(listAfter, recipe.listTargets, mapCalibs, recipe, QPointF(pose.dX, pose.dY));
        QVERIFY2(again.bOk, qPrintable(again.strWhy));
        QVERIFY(again.bInPosition);
        QVERIFY(std::abs(again.dX) < 1e-6 && std::abs(again.dY) < 1e-6 && std::abs(again.dT) < 1e-6);
    }

    // 20261126 ZJH 只有一个点、工具不给角度：只补 X、Y
    void solveSingleNoAngle() {
        const Stage stage{QPointF(3, -8), 1};
        const Cam cam{QPointF(0, 29.5), 0.0};
        const QMap<int, AlignCalib> mapCalibs{{1, truthCalib(cam, stage)}};
        const align::StagePose pose{0, 0, 0};
        align::Point taught = pointOf(cam, stage, 10, 1, QPointF(-2, 30), pose);
        taught.bHasAngle = false;
        AlignRecipe recipe;
        recipe.listTargets = align::targetsOf({taught});
        QVERIFY(!recipe.listTargets[0].bHasAngle);
        align::Point now = pointOf(cam, stage, 10, 1, QPointF(-2, 30), pose, QPointF(-2, 30), QPointF(0.3, 0.2), 5.0);
        now.bHasAngle = false;
        const align::Solution solution = align::solve({now}, recipe.listTargets, mapCalibs, recipe, QPointF(0, 0));
        QVERIFY2(solution.bOk, qPrintable(solution.strWhy));
        QVERIFY(std::abs(solution.dX + 0.3) < 1e-9 && std::abs(solution.dY + 0.2) < 1e-9);
        QCOMPARE(solution.dT, 0.0);
    }

    // 20261126 ZJH 核对和失败：补偿超限、形状对不上、偏置、到位容差、没示教、示教对不上、没标定、几台相机 θ 方向不一样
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
        const QPointF ptAxis(0, 0);
        // 20261126 ZJH 偏 0.004 mm：在到位容差 0.01 内，到位；容差收到 0.001 就不到位
        align::Solution solution = align::solve(shoot({0.004, 0}, 0), recipe.listTargets, mapCalibs, recipe, ptAxis);
        QVERIFY(solution.bOk && solution.bInPosition);
        QVERIFY(std::abs(solution.dX + 0.004) < 1e-9);
        recipe.dTolX = 0.001;
        solution = align::solve(shoot({0.004, 0}, 0), recipe.listTargets, mapCalibs, recipe, ptAxis);
        QVERIFY(solution.bOk && !solution.bInPosition);
        recipe.dTolX = 0.01;
        // 20261126 ZJH 偏置：加在补偿上；放得正时补偿就是偏置，按偏置判到位
        recipe.dOffsetX = 0.05;
        recipe.dOffsetT = -0.02;
        solution = align::solve(shoot({}, 0), recipe.listTargets, mapCalibs, recipe, ptAxis);
        QVERIFY(solution.bOk && !solution.bInPosition);
        QVERIFY(std::abs(solution.dX - 0.05) < 1e-9 && std::abs(solution.dT + 0.02) < 1e-9);
        recipe.dOffsetX = 0;
        recipe.dOffsetT = 0;
        // 20261126 ZJH 补偿超限：偏 6 mm（最大 5）不给，说清哪一项；改成不限（0）就给
        solution = align::solve(shoot({6, 0}, 0), recipe.listTargets, mapCalibs, recipe, ptAxis);
        QVERIFY(!solution.bOk);
        QCOMPARE(solution.nCode, -7);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("ΔX")), qPrintable(solution.strWhy));
        recipe.dMaxX = 0;
        solution = align::solve(shoot({6, 0}, 0), recipe.listTargets, mapCalibs, recipe, ptAxis);
        QVERIFY(solution.bOk);
        recipe.dMaxX = 5;
        // 20261126 ZJH 角度超限：歪 6°
        solution = align::solve(shoot({}, 6.0), recipe.listTargets, mapCalibs, recipe, ptAxis);
        QVERIFY(!solution.bOk);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("Δθ")), qPrintable(solution.strWhy));
        // 20261126 ZJH 形状对不上：第 2 个点多出去 0.5 mm（找错了 Mark）。不查时照算、对拢后的差看得到；查就不给
        QList<align::Point> listWrong = shoot({0.2, 0.1}, 0.3);
        listWrong[1].ptPx += QPointF(50, 0);
        solution = align::solve(listWrong, recipe.listTargets, mapCalibs, recipe, ptAxis);
        QVERIFY(solution.bOk);
        QVERIFY(solution.dMaxResidualMm > 0.2);
        recipe.dShapeTolMm = 0.1;
        solution = align::solve(listWrong, recipe.listTargets, mapCalibs, recipe, ptAxis);
        QVERIFY(!solution.bOk);
        QCOMPARE(solution.nCode, -7);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("形状对不上")), qPrintable(solution.strWhy));
        recipe.dShapeTolMm = 0;
        // 20261126 ZJH 没示教、示教的点数对不上、工具换了、相机换了：−8，要重新示教
        solution = align::solve(shoot({}, 0), {}, mapCalibs, recipe, ptAxis);
        QCOMPARE(solution.nCode, -8);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("还没示教")), qPrintable(solution.strWhy));
        solution = align::solve(shoot({}, 0).mid(0, 1), recipe.listTargets, mapCalibs, recipe, ptAxis);
        QCOMPARE(solution.nCode, -8);
        QList<align::Point> listOtherTool = shoot({}, 0);
        listOtherTool[1].nToolId = 99;
        solution = align::solve(listOtherTool, recipe.listTargets, mapCalibs, recipe, ptAxis);
        QCOMPARE(solution.nCode, -8);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("重新示教")), qPrintable(solution.strWhy));
        QList<align::Point> listOtherCam = shoot({}, 0);
        listOtherCam[1].nCameraId = 2;
        solution = align::solve(listOtherCam, recipe.listTargets, mapCalibs, recipe, ptAxis);
        QCOMPARE(solution.nCode, -8);
        // 20261126 ZJH 相机没做对位标定：−8
        solution = align::solve(shoot({}, 0), recipe.listTargets, {}, recipe, ptAxis);
        QCOMPARE(solution.nCode, -8);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("还没做对位标定")), qPrintable(solution.strWhy));
        // 20261126 ZJH 两台相机标出来的 θ 方向相反：−7
        AlignRecipe recipeTwo;
        QList<align::Point> listTwoCams = shoot({}, 0);
        listTwoCams[1].nCameraId = 2;
        recipeTwo.listTargets = align::targetsOf(listTwoCams);
        AlignCalib calibOther = truthCalib(cam, stage);
        calibOther.nThetaSign = -1;
        mapCalibs.insert(2, calibOther);
        solution = align::solve(listTwoCams, recipeTwo.listTargets, mapCalibs, recipeTwo, ptAxis);
        QCOMPARE(solution.nCode, -7);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("θ 的方向不一样")), qPrintable(solution.strWhy));
        // 20261126 ZJH 两个点挤在同一个位置：定不出角度
        QList<align::Point> listSame = shoot({}, 0);
        listSame[1].ptPx = listSame[0].ptPx;
        solution = align::solve(listSame, recipe.listTargets, mapCalibs, recipe, ptAxis);
        QCOMPARE(solution.nCode, -7);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("挤在同一个位置")), qPrintable(solution.strWhy));
    }

    // 20261126 ZJH 对位点从一拍的结果里取：缺省是每个轮廓匹配、指定了用指定的；没找到 −6、没训练 −8、工具不给点 −7
    void pointsOfResult() {
        Shot shot;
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
        QCOMPARE(listTargets[1].nToolId, 4);
        QCOMPARE(listTargets[1].nCameraId, 7);
        QCOMPARE(listTargets[1].dAngleDeg, -1.0);
        QVERIFY(align::targetsMatch(listTargets, listPoints, strWhy));
        QVERIFY(align::targetsMatchTools(listTargets, {2, 4}, strWhy));
        QVERIFY(!align::targetsMatchTools(listTargets, {2}, strWhy));
        QVERIFY(!align::targetsMatchTools(listTargets, {4, 2}, strWhy));
        QVERIFY(!align::targetsMatchTools({}, {2, 4}, strWhy));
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
        // 20261126 ZJH 一个定位工具都没有：−8；超过 4 个：−2
        Shot shotEmpty;
        QVERIFY(!align::pointsOf(shotEmpty, result, 1, listPoints, nCode, strWhy));
        QCOMPARE(nCode, -8);
        shotEmpty.alignment.listToolIds = {1, 2, 3, 4, 5};
        QVERIFY(!align::pointsOf(shotEmpty, result, 1, listPoints, nCode, strWhy));
        QCOMPARE(nCode, -2);
    }

    // 20261127 ZJH 第二种机构（相机移动、产品不动）：相机走到每个位置各拍一张，算出来的就是产品相对示教时挪了多少、转了多少
    void solveMoving_data() {
        QTest::addColumn<int>("nPositions");
        QTest::addColumn<int>("nTools");
        QTest::addColumn<double>("dCamRot");
        QTest::newRow("两个位置各一个点") << 2 << 1 << 0.0;
        QTest::newRow("两个位置各一个点，相机转 25 度") << 2 << 1 << 25.0;
        QTest::newRow("四个位置各一个点") << 4 << 1 << -10.0;
        QTest::newRow("一个位置两个点") << 1 << 2 << 5.0;
        QTest::newRow("两个位置各两个点") << 2 << 2 << 0.0;
        QTest::newRow("一个位置一个点（用 Mark 的角度）") << 1 << 1 << 15.0;
    }
    void solveMoving() {
        QFETCH(int, nPositions);
        QFETCH(int, nTools);
        QFETCH(double, dCamRot);
        if (nPositions * nTools >= 2 && !m_bHalcon) {
            QSKIP("本机没有 HALCON");
        }
        Cam cam;
        cam.dRotDeg = dCamRot;
        const CameraCalib calib = truthMovingCalib(cam);
        // 20261127 ZJH 每个位置：相机停在哪、这个位置上各对位点在机台上的位置（一个位置上的两个点隔 3 mm，在一个视野里）
        const QList<QPointF> listAxes{QPointF(10.3, 19.8), QPointF(59.7, 22.1), QPointF(60.2, 71.9),
                                      QPointF(9.8, 70.4)};
        const auto markOf = [&](int nPosition, int nTool) {
            return listAxes[nPosition - 1] + QPointF(-0.3 + 3.0 * nTool, 0.2 - 0.4 * nTool);
        };
        // 20261127 ZJH 示教
        QList<AlignTarget> listTargets;
        QPointF ptRef;  // 20261127 ZJH 基准点 = 示教时各点的中心
        for (int nPosition = 1; nPosition <= nPositions; ++nPosition) {
            QList<align::Point> listPoints;
            for (int nTool = 0; nTool < nTools; ++nTool) {
                listPoints << movingPoint(cam, listAxes[nPosition - 1], 10 + nTool, markOf(nPosition, nTool));
                ptRef += markOf(nPosition, nTool);
            }
            listTargets = align::replacePosition(
                listTargets, align::targetsOfPosition(listPoints, nPosition, listAxes[nPosition - 1]), nPosition);
        }
        ptRef /= nPositions * nTools;
        QCOMPARE(listTargets.size(), nPositions * nTools);
        QList<int> listToolIds;
        for (int nTool = 0; nTool < nTools; ++nTool) {
            listToolIds << 10 + nTool;
        }
        QString strWhy;
        QVERIFY2(align::targetsMatchPositions(listTargets, nPositions, listToolIds, strWhy), qPrintable(strWhy));
        QVERIFY(!align::targetsMatchTools(listTargets, listToolIds, strWhy) || nPositions * nTools != nTools);
        // 20261127 ZJH 来料：绕基准点转 0.8°、挪 (0.6, −0.4)；相机这次停的位置也和示教时差一点
        const double dTurn = 0.8;
        const QPointF ptMove(0.6, -0.4);
        QList<align::PositionShot> listShots;
        for (int nPosition = 1; nPosition <= nPositions; ++nPosition) {
            const QPointF ptAxis = listAxes[nPosition - 1] + QPointF(0.12 * nPosition, -0.07);
            align::PositionShot shot{nPosition, ptAxis, {}};
            for (int nTool = 0; nTool < nTools; ++nTool) {
                const QPointF ptNow = rot(markOf(nPosition, nTool) - ptRef, dTurn) + ptRef + ptMove;
                shot.listPoints << movingPoint(cam, ptAxis, 10 + nTool, ptNow, dTurn);
            }
            listShots << shot;
        }
        AlignRecipe recipe;
        const align::Solution solution = align::solveMoving(listShots, listTargets, calib, recipe);
        QVERIFY2(solution.bOk, qPrintable(solution.strWhy));
        QVERIFY2(std::abs(solution.dX - 0.6) < 1e-6 && std::abs(solution.dY + 0.4) < 1e-6 &&
                     std::abs(solution.dT - dTurn) < 1e-6,
                 qPrintable(QStringLiteral("%1 %2 %3").arg(solution.dX).arg(solution.dY).arg(solution.dT)));
        QVERIFY(!solution.bInPosition);
        QVERIFY(solution.dMaxResidualMm < 1e-6);
        QCOMPARE(solution.listObjectMm.size(), nPositions * nTools);
        // 20261127 ZJH 产品没动、相机停的位置差一点：补偿是 0、到位
        QList<align::PositionShot> listSame;
        for (int nPosition = 1; nPosition <= nPositions; ++nPosition) {
            const QPointF ptAxis = listAxes[nPosition - 1] + QPointF(-0.2, 0.15);
            align::PositionShot shot{nPosition, ptAxis, {}};
            for (int nTool = 0; nTool < nTools; ++nTool) {
                shot.listPoints << movingPoint(cam, ptAxis, 10 + nTool, markOf(nPosition, nTool));
            }
            listSame << shot;
        }
        const align::Solution same = align::solveMoving(listSame, listTargets, calib, recipe);
        QVERIFY2(same.bOk && same.bInPosition, qPrintable(same.strWhy));
        QVERIFY(std::abs(same.dX) < 1e-6 && std::abs(same.dY) < 1e-6 && std::abs(same.dT) < 1e-6);
    }

    // 20261127 ZJH 第二种机构的核对：没标定、没示教、位置没示教全、示教以后改过设置都是 −8；补偿超限 −7；
    // 重新示教一个位置只换这个位置的；两种机构的目标不能混着用
    void solveMovingChecks() {
        Cam cam;
        const CameraCalib calib = truthMovingCalib(cam);
        const QPointF ptAxis1(10, 20), ptAxis2(60, 22);
        const auto shotOf = [&](int nPosition, const QPointF& ptAxis, const QPointF& ptMark) {
            return align::PositionShot{nPosition, ptAxis, {movingPoint(cam, ptAxis, 10, ptMark)}};
        };
        const QList<align::PositionShot> listTeach{shotOf(1, ptAxis1, ptAxis1), shotOf(2, ptAxis2, ptAxis2)};
        QList<AlignTarget> listTargets;
        AlignRecipe recipe;
        QString strWhy;
        // 20261127 ZJH 没示教
        align::Solution solution = align::solveMoving(listTeach, listTargets, calib, recipe);
        QCOMPARE(solution.nCode, -8);
        QVERIFY(!align::targetsMatchPositions(listTargets, 2, {10}, strWhy));
        QVERIFY2(strWhy.contains(QStringLiteral("还没示教")), qPrintable(strWhy));
        // 20261127 ZJH 只示教了位置 1
        listTargets =
            align::replacePosition(listTargets, align::targetsOfPosition(listTeach[0].listPoints, 1, ptAxis1), 1);
        QVERIFY(!align::targetsMatchPositions(listTargets, 2, {10}, strWhy));
        QVERIFY2(strWhy.contains(QStringLiteral("位置 2 还没示教")), qPrintable(strWhy));
        QCOMPARE(align::solveMoving(listTeach, listTargets, calib, recipe).nCode, -8);
        // 20261127 ZJH 先示教位置 2 再补位置 1 也一样：按位置号排好
        QList<AlignTarget> listBackwards =
            align::replacePosition({}, align::targetsOfPosition(listTeach[1].listPoints, 2, ptAxis2), 2);
        listBackwards =
            align::replacePosition(listBackwards, align::targetsOfPosition(listTeach[0].listPoints, 1, ptAxis1), 1);
        QCOMPARE(listBackwards.size(), 2);
        QCOMPARE(listBackwards[0].nPosition, 1);
        QCOMPARE(listBackwards[1].nPosition, 2);
        listTargets = listBackwards;
        QVERIFY2(align::targetsMatchPositions(listTargets, 2, {10}, strWhy), qPrintable(strWhy));
        QCOMPARE(listTargets[1].dAxisX, 60.0);
        // 20261127 ZJH 重新示教位置 1：只换位置 1 的，位置 2 的不动
        const QList<AlignTarget> listRetaught =
            align::replacePosition(listTargets,
                                   align::targetsOfPosition(shotOf(1, ptAxis1 + QPointF(0.5, 0), ptAxis1).listPoints, 1,
                                                            ptAxis1 + QPointF(0.5, 0)),
                                   1);
        QCOMPARE(listRetaught.size(), 2);
        QCOMPARE(listRetaught[0].dAxisX, 10.5);
        QCOMPARE(listRetaught[1], listTargets[1]);
        // 20261127 ZJH 位置数改成 1、3，或者对位点的工具换了：对不上
        QVERIFY(!align::targetsMatchPositions(listTargets, 1, {10}, strWhy));
        QVERIFY(!align::targetsMatchPositions(listTargets, 3, {10}, strWhy));
        QVERIFY(!align::targetsMatchPositions(listTargets, 2, {11}, strWhy));
        // 20261127 ZJH 按相机移动示教的目标拿到“相机固定”的机构上：不认
        QVERIFY(!align::targetsMatchTools(listTargets.mid(0, 1), {10}, strWhy));
        QVERIFY2(strWhy.contains(QStringLiteral("相机移动")), qPrintable(strWhy));
        // 20261127 ZJH 相机固定时示教的目标（没有位置号）拿到相机移动的机构上：换掉、不留
        AlignTarget targetFixed;
        targetFixed.nToolId = 10;
        const QList<AlignTarget> listMixed =
            align::replacePosition({targetFixed}, align::targetsOfPosition(listTeach[0].listPoints, 1, ptAxis1), 1);
        QCOMPARE(listMixed.size(), 1);
        QCOMPARE(listMixed[0].nPosition, 1);
        // 20261127 ZJH 相机没做九点标定：−8
        solution = align::solveMoving(listTeach, listTargets, CameraCalib{}, recipe);
        QCOMPARE(solution.nCode, -8);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("九点标定")), qPrintable(solution.strWhy));
        if (!m_bHalcon) {
            QSKIP("本机没有 HALCON");
        }
        // 20261127 ZJH 产品挪了 6 mm：超过最大补偿量 5 mm，−7
        solution = align::solveMoving(
            {shotOf(1, ptAxis1, ptAxis1 + QPointF(6, 0)), shotOf(2, ptAxis2, ptAxis2 + QPointF(6, 0))}, listTargets,
            calib, recipe);
        QCOMPARE(solution.nCode, -7);
        QVERIFY2(solution.strWhy.contains(QStringLiteral("最大补偿量")), qPrintable(solution.strWhy));
        // 20261127 ZJH 只拍到位置 1 就拿来算：−8（比示教的少）
        QCOMPARE(align::solveMoving(listTeach.mid(0, 1), listTargets, calib, recipe).nCode, -8);
        // 20261127 ZJH 两个位置的轴位写成了同一个、Mark 也在同一个地方：定不出角度
        QList<AlignTarget> listSamePlace =
            align::replacePosition({}, align::targetsOfPosition(listTeach[0].listPoints, 1, ptAxis1), 1);
        listSamePlace =
            align::replacePosition(listSamePlace, align::targetsOfPosition(listTeach[0].listPoints, 2, ptAxis1), 2);
        solution = align::solveMoving({shotOf(1, ptAxis1, ptAxis1), shotOf(2, ptAxis1, ptAxis1)}, listSamePlace, calib,
                                      recipe);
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
        QList<align::Point> listPoints{align::Point{5, 1, QPointF(100, 200), 0, true, {}}};
        align::stampPoints(listPoints, {{5, strStamp}});
        QCOMPARE(listPoints[0].strStamp, strStamp);
        const QList<AlignTarget> listTargets = align::targetsOf(listPoints);
        QCOMPARE(listTargets[0].strStamp, strStamp);
        QString strWhy;
        QVERIFY(align::targetsMatchTools(listTargets, {5}, strWhy, {{5, strStamp}}));
        QVERIFY(align::targetsMatchTools(listTargets, {5}, strWhy));  // 20261127 ZJH 不给现在的指纹：不查
        QVERIFY(!align::targetsMatchTools(listTargets, {5}, strWhy, {{5, QStringLiteral("changed")}}));
        QVERIFY2(strWhy.contains(QStringLiteral("重新训练过")), qPrintable(strWhy));
        listPoints[0].strStamp = QStringLiteral("changed");
        QVERIFY(!align::targetsMatch(listTargets, listPoints, strWhy));
        QVERIFY2(strWhy.contains(QStringLiteral("重新训练过")), qPrintable(strWhy));
        // 20261127 ZJH 老数据（目标里没有指纹）：不查
        QList<AlignTarget> listOld = listTargets;
        listOld[0].strStamp.clear();
        QVERIFY(align::targetsMatch(listOld, listPoints, strWhy));
        // 20261127 ZJH 相机移动的机构同样查
        const QList<AlignTarget> listMoving =
            align::targetsOfPosition({align::Point{5, 1, QPointF(100, 200), 0, true, strStamp}}, 1, QPointF(10, 20));
        QVERIFY(align::targetsMatchPositions(listMoving, 1, {5}, strWhy, {{5, strStamp}}));
        QVERIFY(!align::targetsMatchPositions(listMoving, 1, {5}, strWhy, {{5, QStringLiteral("changed")}}));
        Cam cam;
        const align::Solution solution = align::solveMoving(
            {align::PositionShot{1, QPointF(10, 20), {align::Point{5, 1, QPointF(100, 200), 0, true, "changed"}}}},
            listMoving, truthMovingCalib(cam), AlignRecipe{});
        QCOMPARE(solution.nCode, -8);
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
        QVERIFY2(strLine.contains(QStringLiteral("1.5000,2.5000,0.2500,,1.0000,2.0000,3.0000,4.0000,,,,")),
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
