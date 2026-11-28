// 20261128 ZJH 机器人取料（docs/20 第 3 节、第 5 节）：
// 手眼标定（相机在机器人上）：已知手眼关系、两种 θ 方向、带噪声造 13 点，拟合回来对得上；点不够、没转、分不出方向不认；
// 抓取：已知夹爪偏移、夹爪角度造件（随机位置、角度、2 重对称），示教一件以后算出的抓取位和真值一致（两种装法）；
// 超最大移动量这一件 NG；没标定、没示教、缺拍照位姿整拍失败并说清；品种文件读写往返
#include <QtTest>
#include <cmath>
#include <random>

#include "gw/core/ModelJson.h"
#include "gw/core/Robot.h"

using namespace gw;

namespace {

constexpr double s_dPi = 3.14159265358979323846;

QPointF rot(const QPointF& pt, double dDeg) {
    const double r = dDeg * s_dPi / 180.0;
    return {std::cos(r) * pt.x() - std::sin(r) * pt.y(), std::sin(r) * pt.x() + std::cos(r) * pt.y()};
}

// 20261128 ZJH pixelAngleToStage 的逆：坐标系里朝 dDeg 的方向，在图里是多少度（屏幕上逆时针为正）
double imageAngleOf(const AlignCalib& calib, double dDeg) {
    const double r = dDeg * s_dPi / 180.0;
    const QPointF ptPx = align::stageToPixelDelta(calib, QPointF(std::cos(r), std::sin(r)));
    return std::atan2(-ptPx.y(), ptPx.x()) * 180.0 / s_dPi;
}

// 20261128 ZJH 一份像素 → 坐标的换算（线性部分带点歪斜、镜像）
AlignCalib makeCalib(int nSign, bool bMirror) {
    AlignCalib calib;
    calib.dA = 0.0101;
    calib.dB = 0.0004;
    calib.dD = 0.0003;
    calib.dE = bMirror ? -0.0099 : 0.0099;
    calib.dC = -12.5;
    calib.dF = 31.0;
    calib.nThetaSign = nSign;
    calib.nImageWidth = 2448;
    calib.nImageHeight = 2048;
    calib.strTime = QStringLiteral("2026-11-28T10:00:00");
    return calib;
}

// 20261128 ZJH 相机在机器人上：台面上固定的 Mark（基坐标 ptMark、朝 dMarkDeg），机器人走 13 个点时 Mark 在图里的样子
QList<AlignCalibPoint> handEyePoints(const AlignCalib& truth, const QPointF& ptMark, double dMarkDeg,
                                     const align::StagePose& start, double dStep, double dRot, double dNoisePx,
                                     std::mt19937& rng) {
    std::normal_distribution<double> noise(0.0, dNoisePx);
    QList<AlignCalibPoint> listPoints = align::calibTargets(start, dStep, dRot);
    for (AlignCalibPoint& point : listPoints) {
        point.dAxisX = point.dTargetX;
        point.dAxisY = point.dTargetY;
        point.dAxisT = point.dTargetT;
        const double dPhys = truth.nThetaSign * point.dAxisT;  // 20261128 ZJH 法兰在基坐标里转了多少
        const QPointF ptFlange = rot(ptMark - QPointF(point.dAxisX, point.dAxisY), -dPhys);
        const QPointF ptPx = align::stageToPixel(truth, ptFlange);
        point.dPxX = ptPx.x() + (dNoisePx > 0 ? noise(rng) : 0);
        point.dPxY = ptPx.y() + (dNoisePx > 0 ? noise(rng) : 0);
        point.dPxAngle = imageAngleOf(truth, dMarkDeg - dPhys);
    }
    return listPoints;
}

// 20261128 ZJH 一个机器人取料的方案：一台相机、一个工位、一个多件拍照位
Project makeProject(const QString& strRobot, const AlignCalib& calib) {
    Project project;
    project.strName = QStringLiteral("取料线");
    project.nNextId = 10;
    Camera camera;
    camera.nId = 1;
    camera.strName = QStringLiteral("相机1");
    camera.strKind = QStringLiteral("sim");
    if (strRobot == QStringLiteral("onRobot")) {
        camera.handEye = calib;
    } else {
        camera.align = calib;
    }
    project.listCameras = {camera};
    Station station;
    station.nId = 2;
    station.strName = QStringLiteral("工位1");
    Shot shot;
    shot.nId = 3;
    shot.strName = QStringLiteral("拍照位1");
    shot.nNo = 1;
    shot.acquire.listCameraIds = {1};
    shot.strPieces = QStringLiteral("multi");
    shot.multi.strRobot = strRobot;
    shot.listTools = {{4, QStringLiteral("source"), QStringLiteral("图像源")},
                      {5, QStringLiteral("shape"), QStringLiteral("件")}};
    station.listShots = {shot};
    project.listStations = {station};
    return project;
}

JsonNode parsed(const QByteArray& baText) {
    JsonNode node;
    JsonParseError err;
    if (!parseJson(baText, node, err)) {
        qWarning().noquote() << "JSON 解析不了：" << err.strMessage;
    }
    return node;
}

// 20261128 ZJH 真的机器人和夹爪：夹爪中心在法兰坐标里的 ptTool，夹爪方向比法兰多转 dToolDeg；θ 方向 nSign
struct Rig {
    QPointF ptTool{35.0, -12.0};
    double dToolDeg = 27.0;
    int nSign = 1;
    int nSymmetry = 1;
    // 20261128 ZJH 抓起基坐标里 (P, φ) 这一件时机器人该在哪（法兰位姿 X、Y、机器人 θ）；dNearT 附近选对称里最近的那个
    align::StagePose gripOf(const QPointF& ptPiece, double dPieceDeg, double dNearT) const {
        double dPhys = dPieceDeg - dToolDeg;  // 20261128 ZJH 法兰在基坐标里该朝哪
        const double dPeriod = 360.0 / nSymmetry;
        double dT = nSign * dPhys;
        while (dT - dNearT > dPeriod / 2) {
            dT -= dPeriod;
        }
        while (dT - dNearT <= -dPeriod / 2) {
            dT += dPeriod;
        }
        dPhys = nSign * dT;
        const QPointF ptFlange = ptPiece - rot(ptTool, dPhys);
        return {ptFlange.x(), ptFlange.y(), dT};
    }
};

}  // namespace

class TestRobot : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261128 ZJH 手眼标定：两种 θ 方向、镜像不镜像，无噪声时系数对到 1e-9，带 0.05 像素噪声时 RMS 在噪声量级
    void handEyeFit_data() {
        QTest::addColumn<int>("nSign");
        QTest::addColumn<bool>("bMirror");
        QTest::addColumn<double>("dNoise");
        QTest::newRow("plus") << 1 << false << 0.0;
        QTest::newRow("minus") << -1 << false << 0.0;
        QTest::newRow("mirror-minus") << -1 << true << 0.0;
        QTest::newRow("noise") << 1 << false << 0.05;
    }
    void handEyeFit() {
        QFETCH(int, nSign);
        QFETCH(bool, bMirror);
        QFETCH(double, dNoise);
        std::mt19937 rng(7);
        const AlignCalib truth = makeCalib(nSign, bMirror);
        const QPointF ptMark(412.0, -133.0);
        const align::StagePose start{380.0, -160.0, 12.0};
        const QList<AlignCalibPoint> listPoints = handEyePoints(truth, ptMark, 33.0, start, 2.0, 2.0, dNoise, rng);
        AlignCalib calib;
        QString strErr;
        QVERIFY2(robot::fitHandEye(listPoints, truth.nImageWidth, truth.nImageHeight, 0.5, calib, strErr),
                 qPrintable(strErr));
        QCOMPARE(calib.nThetaSign, nSign);
        const double dTol = dNoise > 0 ? 1e-3 : 1e-9;
        QVERIFY(std::abs(calib.dA - truth.dA) < dTol * 0.01 + 1e-12);
        QVERIFY(std::abs(calib.dE - truth.dE) < dTol * 0.01 + 1e-12);
        // 20261128 ZJH 换回来的 Mark：每个点按标定换到基坐标都该落在 ptMark 上
        robot::Mount mount;
        mount.bOnRobot = true;
        mount.calib = calib;
        for (const AlignCalibPoint& point : listPoints) {
            const QPointF ptBase =
                robot::pixelToBase(mount, QPointF(point.dPxX, point.dPxY), {point.dAxisX, point.dAxisY, point.dAxisT});
            QVERIFY2(std::hypot(ptBase.x() - ptMark.x(), ptBase.y() - ptMark.y()) <
                         (dNoise > 0 ? 0.05 : 1e-7),  // 20261128 ZJH 转 ±2° 时噪声放大约 1 / α 倍
                     qPrintable(QStringLiteral("%1 %2").arg(ptBase.x()).arg(ptBase.y())));
        }
        if (dNoise > 0) {
            QVERIFY(calib.dRmsPx < 0.2 && calib.dRotRmsPx < 0.2);
        } else {
            QVERIFY(calib.dRmsPx < 1e-6 && calib.dRotRmsPx < 1e-6);
        }
    }

    // 20261128 ZJH 不认的情况：点不够、机器人没转、圆形 Mark 又转得太少分不出方向、残差超上限
    void handEyeRejects() {
        std::mt19937 rng(1);
        const AlignCalib truth = makeCalib(1, false);
        const align::StagePose start{100, 50, 0};
        QList<AlignCalibPoint> listPoints = handEyePoints(truth, QPointF(120, 40), 0, start, 2.0, 2.0, 0, rng);
        AlignCalib calib;
        QString strErr;
        QVERIFY(!robot::fitHandEye(listPoints.mid(0, 2), 2448, 2048, 0.5, calib, strErr));
        QVERIFY(strErr.contains(QStringLiteral("不够")));
        // 20261128 ZJH 旋转点的 θ 没变
        QList<AlignCalibPoint> listStill = listPoints;
        for (AlignCalibPoint& point : listStill) {
            point.dAxisT = 0;
        }
        QVERIFY(!robot::fitHandEye(listStill, 2448, 2048, 0.5, calib, strErr));
        QVERIFY(strErr.contains(QStringLiteral("没变")));
        // 20261128 ZJH 圆形 Mark（角度不跟着变）+ 相机就在法兰轴心上（转出来的位移几乎没有）：分不出方向
        AlignCalib center = truth;
        center.dC = -center.dA * 1224 - center.dB * 1024;
        center.dF = -center.dD * 1224 - center.dE * 1024;
        QList<AlignCalibPoint> listRound = handEyePoints(center, QPointF(100, 50), 0, start, 2.0, 0.2, 0, rng);
        for (AlignCalibPoint& point : listRound) {
            point.dPxAngle = 0;
        }
        QVERIFY(!robot::fitHandEye(listRound, 2448, 2048, 0.5, calib, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("分不出")), qPrintable(strErr));
        // 20261128 ZJH 一个点离群
        QList<AlignCalibPoint> listBad = listPoints;
        listBad[6].dPxX += 3.0;
        QVERIFY(!robot::fitHandEye(listBad, 2448, 2048, 0.5, calib, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("离群")), qPrintable(strErr));
    }

    // 20261128 ZJH 角度按对称折
    void fold() {
        QCOMPARE(robot::foldDeg(170, 2), -10.0);
        QCOMPARE(robot::foldDeg(-100, 2), 80.0);
        QCOMPARE(robot::foldDeg(100, 1), 100.0);
        QCOMPARE(robot::foldDeg(50, 4), -40.0);
    }

    // 20261128 ZJH 抓取：示教一件，随机来 30 件，算出的抓取位和真机该去的一样（两种装法、两种方向、2 重对称）
    void picks_data() {
        QTest::addColumn<QString>("strRobot");
        QTest::addColumn<int>("nSign");
        QTest::addColumn<int>("nSymmetry");
        QTest::newRow("fixed+") << QStringLiteral("fixed") << 1 << 1;
        QTest::newRow("fixed-sym2") << QStringLiteral("fixed") << -1 << 2;
        QTest::newRow("onRobot+") << QStringLiteral("onRobot") << 1 << 1;
        QTest::newRow("onRobot-sym2") << QStringLiteral("onRobot") << -1 << 2;
    }
    void picks() {
        QFETCH(QString, strRobot);
        QFETCH(int, nSign);
        QFETCH(int, nSymmetry);
        const bool bOnRobot = strRobot == QStringLiteral("onRobot");
        const AlignCalib calib = makeCalib(nSign, false);
        Rig rig;
        rig.nSign = nSign;
        rig.nSymmetry = nSymmetry;
        robot::Mount mount{bOnRobot, calib};
        // 20261128 ZJH 一件在基坐标 (P, φ) 时、机器人在 poseShot 拍，图里是什么样
        const auto pixelOf = [&](const QPointF& ptPiece, double dPieceDeg, const align::StagePose& poseShot) {
            QPointF ptCalib = ptPiece;
            double dDeg = dPieceDeg;
            if (bOnRobot) {
                ptCalib = rot(ptPiece - QPointF(poseShot.dX, poseShot.dY), -nSign * poseShot.dT);
                dDeg = dPieceDeg - nSign * poseShot.dT;
            }
            return Pose2D{align::stageToPixel(calib, ptCalib).x(), align::stageToPixel(calib, ptCalib).y(),
                          imageAngleOf(calib, dDeg)};
        };
        // 20261128 ZJH 示教：一件在 (10, 20)、朝 15°；机器人在 (0, 0, 5°) 拍；抓它时机器人在真机该在的地方
        const align::StagePose poseShot0{bOnRobot ? -3.0 : 0.0, bOnRobot ? 4.0 : 0.0, bOnRobot ? 5.0 : 0.0};
        const QPointF ptPiece0(10, 20);
        const double dPiece0 = 15;
        const Pose2D px0 = pixelOf(ptPiece0, dPiece0, poseShot0);
        const align::StagePose grip0 = rig.gripOf(ptPiece0, dPiece0, 0);
        Project project = makeProject(strRobot, calib);
        Recipe recipe;
        recipe.nNo = 1;
        recipe.strName = QStringLiteral("品种1");
        RobotRecipe rb;
        rb.nCameraId = 1;
        rb.dPxX = px0.dX;
        rb.dPxY = px0.dY;
        rb.dPxAngle = px0.dAngleDeg;
        rb.dShotX = poseShot0.dX;
        rb.dShotY = poseShot0.dY;
        rb.dShotT = poseShot0.dT;
        rb.bPieceTaught = true;
        rb.dGripX = grip0.dX;
        rb.dGripY = grip0.dY;
        rb.dGripT = grip0.dT;
        rb.bGripTaught = true;
        rb.nSymmetry = nSymmetry;
        recipe.mapRobots.insert(3, rb);
        // 20261128 ZJH 30 件，机器人每次换个位置拍
        std::mt19937 rng(20261128);
        std::uniform_real_distribution<double> distPos(-40, 40), distDeg(-179, 179), distT(-20, 20);
        ShotResult result;
        QList<align::StagePose> listExpect;
        const align::StagePose poseShot{bOnRobot ? distPos(rng) : 0.0, bOnRobot ? distPos(rng) : 0.0,
                                        bOnRobot ? distT(rng) : 0.0};
        for (int i = 0; i < 30; ++i) {
            const QPointF ptPiece(distPos(rng), distPos(rng));
            const double dDeg = distDeg(rng);
            PieceResult piece;
            piece.nIndex = i + 1;
            piece.eState = PieceState::Ok;
            piece.pose = pixelOf(ptPiece, dDeg, poseShot);
            result.listPieces.append(piece);
            listExpect.append(rig.gripOf(ptPiece, dDeg, grip0.dT));
        }
        int nCode = 0;
        QString strWhy;
        QVERIFY2(
            robot::applyPicks(project, recipe, project.listStations[0].listShots[0], poseShot, result, nCode, strWhy),
            qPrintable(strWhy));
        QVERIFY(result.bRobotGrip);
        for (int i = 0; i < 30; ++i) {
            const PieceResult& piece = result.listPieces[i];
            QVERIFY(piece.poseMm.has_value());
            QCOMPARE(piece.eState, PieceState::Ok);
            const align::StagePose& e = listExpect[i];
            QVERIFY2(std::abs(piece.poseMm->dX - e.dX) < 1e-7 && std::abs(piece.poseMm->dY - e.dY) < 1e-7 &&
                         std::abs(piece.poseMm->dAngleDeg - e.dT) < 1e-7,
                     qPrintable(QStringLiteral("件 %1：%2 %3 %4，该是 %5 %6 %7")
                                    .arg(i + 1)
                                    .arg(piece.poseMm->dX)
                                    .arg(piece.poseMm->dY)
                                    .arg(piece.poseMm->dAngleDeg)
                                    .arg(e.dX)
                                    .arg(e.dY)
                                    .arg(e.dT)));
        }
        // 20261128 ZJH 最大移动量：超了的件 NG，没超的照常
        recipe.mapRobots[3].dMaxMoveMm = 30;
        ShotResult limited;
        limited.listPieces = result.listPieces;
        for (PieceResult& piece : limited.listPieces) {
            piece.eState = PieceState::Ok;
            piece.strReason.clear();
        }
        QVERIFY(
            robot::applyPicks(project, recipe, project.listStations[0].listShots[0], poseShot, limited, nCode, strWhy));
        int nNg = 0;
        for (const PieceResult& piece : limited.listPieces) {
            const double dMove = std::hypot(piece.poseMm->dX - grip0.dX, piece.poseMm->dY - grip0.dY);
            QCOMPARE(piece.eState == PieceState::Ng, dMove > 30);
            nNg += piece.eState == PieceState::Ng ? 1 : 0;
        }
        QVERIFY(nNg > 0 && nNg < 30);
    }

    // 20261128 ZJH 整拍换不了：没标定、没示教、相机不对、缺拍照位姿、图大小不对
    void picksRefused() {
        const AlignCalib calib = makeCalib(1, false);
        Recipe recipe;
        recipe.strName = QStringLiteral("品种1");
        ShotResult result;
        int nCode = 0;
        QString strWhy;
        // 20261128 ZJH 没标定
        Project noCalib = makeProject(QStringLiteral("fixed"), AlignCalib{});
        QVERIFY(!robot::applyPicks(noCalib, recipe, noCalib.listStations[0].listShots[0], std::nullopt, result, nCode,
                                   strWhy));
        QCOMPARE(nCode, shot_code::s_nNotTrained);
        QVERIFY(strWhy.contains(QStringLiteral("对位标定")));
        // 20261128 ZJH 没示教
        Project project = makeProject(QStringLiteral("onRobot"), calib);
        QVERIFY(!robot::applyPicks(project, recipe, project.listStations[0].listShots[0], std::nullopt, result, nCode,
                                   strWhy));
        QCOMPARE(nCode, shot_code::s_nNotTrained);
        QVERIFY(strWhy.contains(QStringLiteral("示教")));
        // 20261128 ZJH 示教了，可相机在机器人上又没带拍照位姿
        RobotRecipe rb;
        rb.nCameraId = 1;
        rb.bPieceTaught = rb.bGripTaught = true;
        recipe.mapRobots.insert(3, rb);
        QVERIFY(!robot::applyPicks(project, recipe, project.listStations[0].listShots[0], std::nullopt, result, nCode,
                                   strWhy));
        QCOMPARE(nCode, shot_code::s_nBadParam);
        // 20261128 ZJH 图的大小和标定时不一样
        result.nImageWidth = 1280;
        result.nImageHeight = 1024;
        QVERIFY(!robot::applyPicks(project, recipe, project.listStations[0].listShots[0], align::StagePose{}, result,
                                   nCode, strWhy));
        QCOMPARE(nCode, shot_code::s_nCalcFailed);
        // 20261128 ZJH 示教时的相机换了
        recipe.mapRobots[3].nCameraId = 7;
        result.nImageWidth = 0;
        QVERIFY(!robot::applyPicks(project, recipe, project.listStations[0].listShots[0], align::StagePose{}, result,
                                   nCode, strWhy));
        QVERIFY(strWhy.contains(QStringLiteral("重新示教")));
    }

    // 20261128 ZJH 文件：拍照位的 robot、相机的 handEye、品种的 robots 读写往返；不是机器人取料的不写这几项
    void json() {
        const AlignCalib calib = makeCalib(-1, true);
        Project project = makeProject(QString(), AlignCalib{});
        QVERIFY(!projectToBytes(project).contains("robot") && !projectToBytes(project).contains("handEye"));
        project = makeProject(QStringLiteral("onRobot"), calib);
        project.listCameras[0].handEye.listPoints = align::calibTargets({1, 2, 3}, 2, 1);
        Project back;
        QString strErr;
        QVERIFY2(projectFromJson(parsed(projectToBytes(project)), back, strErr), qPrintable(strErr));
        QCOMPARE(back.listCameras[0].handEye, project.listCameras[0].handEye);
        QCOMPARE(back.listStations[0].listShots[0].multi.strRobot, QStringLiteral("onRobot"));
        Recipe recipe;
        recipe.nNo = 1;
        recipe.strName = QStringLiteral("品种1");
        QVERIFY(!recipeToBytes(recipe).contains("robots"));
        RobotRecipe rb;
        rb.nCameraId = 1;
        rb.dPxX = 1200.5;
        rb.dPxY = 980.25;
        rb.dPxAngle = -12.5;
        rb.dShotX = 3;
        rb.dShotY = -4;
        rb.dShotT = 5;
        rb.bPieceTaught = true;
        rb.dGripX = 300.125;
        rb.dGripY = -45.5;
        rb.dGripT = 88;
        rb.bGripTaught = true;
        rb.strTaughtTime = QStringLiteral("2026-11-28T11:00:00");
        rb.nSymmetry = 2;
        rb.dOffsetX = 0.05;
        rb.dMaxMoveMm = 120;
        rb.dMaxMoveDeg = 90;
        recipe.mapRobots.insert(3, rb);
        Recipe recipeBack;
        QVERIFY2(recipeFromJson(parsed(recipeToBytes(recipe)), recipeBack, strErr), qPrintable(strErr));
        QCOMPARE(recipeBack.mapRobots, recipe.mapRobots);
        // 20261128 ZJH 对称写成 5：拒绝
        QByteArray baBad = recipeToBytes(recipe);
        baBad.replace("\"symmetry\": 2", "\"symmetry\": 5");
        QVERIFY(!recipeFromJson(parsed(baBad), recipeBack, strErr));
    }
};

QTEST_GUILESS_MAIN(TestRobot)
#include "tst_robot.moc"
