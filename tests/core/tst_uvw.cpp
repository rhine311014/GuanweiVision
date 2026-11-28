// 20261128 ZJH UVW 平台解算（docs/20 第 2 节、第 5 节）：两种预设、随手排的三根轴，位姿 → 轴值 → 位姿往返；
// 奇异排法拒绝；小转角时和线性近似一致；对位补偿换成回 PLC 的三个轴值（还要走多少 / 走到哪）；方案文件读写往返
#include <QtTest>
#include <cmath>
#include <random>

#include "gw/core/ModelJson.h"
#include "gw/core/Uvw.h"

using namespace gw;

namespace {

// 20261128 ZJH 解析一段 JSON（用例里的都是软件自己写出来的）
JsonNode parsed(const QByteArray& baText) {
    JsonNode node;
    JsonParseError err;
    if (!parseJson(baText, node, err)) {
        qWarning().noquote() << "JSON 解析不了：" << err.strMessage << err.nLine << err.nColumn;
    }
    return node;
}

}  // namespace

class TestUvw : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261128 ZJH 零位时三根轴都是 0；只平移 X 时推 X 的两根走同样多、推 Y 的不动
    void zeroAndTranslate() {
        const QList<UvwAxis> listAxes = uvw::preset(QStringLiteral("xxy"), 60);
        QString strErr;
        QVERIFY2(uvw::checkAxes(listAxes, strErr), qPrintable(strErr));
        const uvw::Values zero = uvw::fromPose(listAxes, {0, 0, 0});
        QCOMPARE(zero.dU, 0.0);
        QCOMPARE(zero.dV, 0.0);
        QCOMPARE(zero.dW, 0.0);
        const uvw::Values move = uvw::fromPose(listAxes, {1.5, -0.7, 0});
        QVERIFY(std::abs(move.dU - 1.5) < 1e-12);
        QVERIFY(std::abs(move.dV - 1.5) < 1e-12);
        QVERIFY(std::abs(move.dW + 0.7) < 1e-12);
    }

    // 20261128 ZJH 只转一点点：两根推 X 的一前一后、反向走，量 ≈ 支点离中心的距离 × 弧度
    void smallRotationLinear() {
        const QList<UvwAxis> listAxes = uvw::preset(QStringLiteral("xxy"), 50);
        const double dRad = 0.01 * 3.14159265358979323846 / 180.0;
        const uvw::Values v = uvw::fromPose(listAxes, {0, 0, 0.01});
        // 20261128 ZJH U 在 (−50, 50)：d·(J·a) = −a_y = −50；V 在 (−50, −50)：+50；W 在 (50, 0)、推 Y：+50
        QVERIFY(std::abs(v.dU - (-50 * dRad)) < 1e-6);  // 20261128 ZJH 二阶项约 a·θ²/2
        QVERIFY(std::abs(v.dV - (50 * dRad)) < 1e-6);
        QVERIFY(std::abs(v.dW - (50 * dRad)) < 1e-6);
    }

    // 20261128 ZJH 往返：随机位姿（±5 mm、±5°）→ 轴值 → 位姿，误差 < 1e-9
    void roundTrip_data() {
        QTest::addColumn<QString>("strLayout");
        QTest::newRow("xxy") << QStringLiteral("xxy");
        QTest::newRow("xyy") << QStringLiteral("xyy");
        QTest::newRow("skew") << QStringLiteral("skew");
    }
    void roundTrip() {
        QFETCH(QString, strLayout);
        QList<UvwAxis> listAxes =
            strLayout == QStringLiteral("skew")
                ? QList<UvwAxis>{UvwAxis{-37, 55, 12}, UvwAxis{41, -48, -170}, UvwAxis{63, 20, 95}}
                : uvw::preset(strLayout, 45);
        QString strErr;
        QVERIFY2(uvw::checkAxes(listAxes, strErr), qPrintable(strErr));
        std::mt19937 rng(20261128);
        std::uniform_real_distribution<double> dist(-5.0, 5.0);
        for (int i = 0; i < 200; ++i) {
            const align::StagePose pose{dist(rng), dist(rng), dist(rng)};
            const uvw::Values values = uvw::fromPose(listAxes, pose);
            align::StagePose back;
            QVERIFY2(uvw::toPose(listAxes, values, back, strErr), qPrintable(strErr));
            QVERIFY2(std::abs(back.dX - pose.dX) < 1e-9 && std::abs(back.dY - pose.dY) < 1e-9 &&
                         std::abs(back.dT - pose.dT) < 1e-9,
                     qPrintable(QStringLiteral("%1 %2 %3 -> %4 %5 %6")
                                    .arg(pose.dX)
                                    .arg(pose.dY)
                                    .arg(pose.dT)
                                    .arg(back.dX)
                                    .arg(back.dY)
                                    .arg(back.dT)));
        }
    }

    // 20261128 ZJH 定不住平台的排法拒绝，并说清
    void singularRejected() {
        QString strErr;
        // 20261128 ZJH 三根都推 X
        QVERIFY(!uvw::checkAxes({UvwAxis{0, 50, 0}, UvwAxis{0, -50, 0}, UvwAxis{50, 0, 0}}, strErr));
        QVERIFY(!strErr.isEmpty());
        // 20261128 ZJH 两根推 X 的支点在同一条水平线上：转不动
        QVERIFY(!uvw::checkAxes({UvwAxis{-50, 0, 0}, UvwAxis{50, 0, 0}, UvwAxis{0, 50, 90}}, strErr));
        // 20261128 ZJH 不是三根
        QVERIFY(!uvw::checkAxes({UvwAxis{-50, 0, 0}, UvwAxis{50, 0, 90}}, strErr));
        // 20261128 ZJH 不是数
        QVERIFY(!uvw::checkAxes({UvwAxis{qQNaN(), 0, 0}, UvwAxis{0, -50, 0}, UvwAxis{50, 0, 90}}, strErr));
        // 20261128 ZJH 换不成位姿的轴值（不是数）明确回失败
        align::StagePose pose;
        QVERIFY(!uvw::toPose(uvw::preset(QStringLiteral("xxy"), 50), {qQNaN(), 0, 0}, pose, strErr));
    }

    // 20261128 ZJH 对位补偿换成回 PLC 的轴值：走完以后平台就在 当前 + Δ 的位姿上
    void replyOf() {
        const QList<UvwAxis> listAxes = uvw::preset(QStringLiteral("xyy"), 55);
        const align::StagePose poseNow{0.8, -1.2, 0.6};
        const uvw::Values valuesNow = uvw::fromPose(listAxes, poseNow);
        const uvw::Values delta = uvw::replyOf(listAxes, poseNow, valuesNow, 0.3, -0.05, -0.4, false);
        const uvw::Values target = uvw::replyOf(listAxes, poseNow, valuesNow, 0.3, -0.05, -0.4, true);
        QVERIFY(std::abs(valuesNow.dU + delta.dU - target.dU) < 1e-12);
        QVERIFY(std::abs(valuesNow.dV + delta.dV - target.dV) < 1e-12);
        QVERIFY(std::abs(valuesNow.dW + delta.dW - target.dW) < 1e-12);
        align::StagePose poseAfter;
        QString strErr;
        QVERIFY(uvw::toPose(listAxes, target, poseAfter, strErr));
        QVERIFY(std::abs(poseAfter.dX - 1.1) < 1e-9);
        QVERIFY(std::abs(poseAfter.dY - (-1.25)) < 1e-9);
        QVERIFY(std::abs(poseAfter.dT - 0.2) < 1e-9);
    }

    // 20261128 ZJH 方案文件：UVW 平台的拍照位读写往返；XYθ 的不写这几项；排法定不住的文件拒绝打开
    void jsonRoundTrip() {
        Project project;
        project.strName = QStringLiteral("UVW 线");
        project.nNextId = 10;
        Camera camera;
        camera.nId = 1;
        camera.strName = QStringLiteral("相机1");
        camera.strKind = QStringLiteral("sim");
        project.listCameras = {camera};
        Station station;
        station.nId = 2;
        station.strName = QStringLiteral("工位1");
        Shot shot;
        shot.nId = 3;
        shot.strName = QStringLiteral("拍照位1");
        shot.nNo = 1;
        shot.acquire.listCameraIds = {1};
        shot.strPieces = QStringLiteral("align");
        shot.listTools = {{4, QStringLiteral("source"), QStringLiteral("图像源")},
                          {5, QStringLiteral("shape"), QStringLiteral("Mark")}};
        station.listShots = {shot};
        project.listStations = {station};
        // 20261128 ZJH XYθ：不写 stage
        QVERIFY(!projectToBytes(project).contains("\"stage\""));
        project.listStations[0].listShots[0].alignment.strStage = QStringLiteral("uvw");
        project.listStations[0].listShots[0].alignment.listUvw = uvw::preset(QStringLiteral("xyy"), 70);
        project.listStations[0].listShots[0].alignment.strUvwReply = QStringLiteral("target");
        const QByteArray baJson = projectToBytes(project);
        Project back;
        QString strErr;
        QVERIFY2(projectFromJson(parsed(baJson), back, strErr), qPrintable(strErr));
        QCOMPARE(back.listStations[0].listShots[0].alignment, project.listStations[0].listShots[0].alignment);
        QVERIFY(back.listStations[0].listShots[0].alignment.isUvw());
        // 20261128 ZJH 三根都推 X：打不开
        QByteArray baBad = baJson;
        baBad.replace("\"dir\": 90", "\"dir\": 0");
        Project bad;
        QVERIFY(!projectFromJson(parsed(baBad), bad, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("定不住")), qPrintable(strErr));
        // 20261128 ZJH 镜头畸变（docs/20 第 4 节）：没标过、没改过起始值不写；标过的读写往返；开着却没标过的打不开
        QVERIFY(!baJson.contains("\"lens\""));
        LensCalib lens;
        lens.bEnabled = true;
        lens.dFocusMm = 16;
        lens.dPixelUm = 2.74;
        lens.strPlate = QStringLiteral("calplate_80mm.cpd");
        lens.strCamType = QStringLiteral("area_scan_division");
        lens.listCamParam = {0.01612345678901, -812.5, 2.74e-6, 2.74e-6, 1223.4, 1025.7, 2448, 2048};
        lens.nImageWidth = 2448;
        lens.nImageHeight = 2048;
        lens.nImages = 12;
        lens.dErrorPx = 0.087;
        lens.strTime = QStringLiteral("2026-11-28T10:00:00");
        project.listCameras[0].lens = lens;
        const QByteArray baLens = projectToBytes(project);
        Project backLens;
        QVERIFY2(projectFromJson(parsed(baLens), backLens, strErr), qPrintable(strErr));
        QCOMPARE(backLens.listCameras[0].lens, lens);
        project.listCameras[0].lens.strTime.clear();
        Project badLens;
        QVERIFY(!projectFromJson(parsed(projectToBytes(project)), badLens, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("镜头畸变")), qPrintable(strErr));
    }
};

QTEST_GUILESS_MAIN(TestUvw)
#include "tst_uvw.moc"
