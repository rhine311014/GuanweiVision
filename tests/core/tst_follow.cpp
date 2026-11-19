// 20261119 ZJH 定位跟随用例（docs/01 第 6 节、docs/04 P1“跟随”的内核部分）：
// 局部 ↔ 图像换算互逆；换坐标系后图上位置不动；每个工具跟随排在它前面最近的已训练定位工具；假 PLC
#include <QtTest>

#include "gw/core/FakePlc.h"
#include "gw/core/Follow.h"
#include "gw/core/ModelEdit.h"

using namespace gw;

// 20261119 ZJH 跟随测试类
class TstFollow : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261119 ZJH 局部 -> 图像 -> 局部 回到原样；角度跟着加减
    void roundTrip() {
        const Pose2D pose{412.3, 301.7, 7.5};
        const PlacedPoint ptImage = toImage(pose, -137, -60, 0);
        const PlacedPoint ptBack = fromImage(pose, ptImage.dX, ptImage.dY, ptImage.dAngleDeg);
        QVERIFY(std::abs(ptBack.dX + 137) < 1e-9 && std::abs(ptBack.dY + 60) < 1e-9 &&
                std::abs(ptBack.dAngleDeg) < 1e-9);
        QCOMPARE(ptImage.dAngleDeg, 7.5);
        // 20261119 ZJH 没有位姿：原样
        const PlacedPoint ptSame = toImage(std::nullopt, 5, 6, 7);
        QCOMPARE(ptSame.dX, 5.0);
        QCOMPARE(ptSame.dAngleDeg, 7.0);
        // 20261119 ZJH 逆时针为正：转 90° 后局部 +x 指向图像上方（y 减小）
        const PlacedPoint ptUp = toImage(Pose2D{100, 100, 90}, 10, 0);
        QVERIFY(std::abs(ptUp.dX - 100) < 1e-9 && std::abs(ptUp.dY - 90) < 1e-9);
    }

    // 20261119 ZJH 换坐标系：图像 -> 定位工具 -> 另一个定位工具 -> 图像，图上位置始终不动
    void rebaseKeepsImagePosition() {
        const FrameKeys keys{"x", "y", "angle"};
        const JsonNode params = JsonNode::object({{"frame", JsonNode::string("image")},
                                                  {"x", JsonNode::number(320)},
                                                  {"y", JsonNode::number(230)},
                                                  {"angle", JsonNode::number(3)},
                                                  {"halfLen", JsonNode::number(30)}});
        const Pose2D poseA{450, 290, 4};
        const Pose2D poseB{455, 288, -2};
        const JsonNode inA = rebaseGeometry(params, keys, std::nullopt, poseA, FrameRef{5});
        QCOMPARE(inA.find("frame")->toString(), QStringLiteral("tool:5"));
        QCOMPARE(inA.find("halfLen")->toNumber(), 30.0);  // 20261119 ZJH 别的参数不动
        const JsonNode inB = rebaseGeometry(inA, keys, poseA, poseB, FrameRef{9});
        const JsonNode back = rebaseGeometry(inB, keys, poseB, std::nullopt, FrameRef{});
        QCOMPARE(back.find("frame")->toString(), QStringLiteral("image"));
        QVERIFY(std::abs(back.find("x")->toNumber() - 320) < 1e-9);
        QVERIFY(std::abs(back.find("y")->toNumber() - 230) < 1e-9);
        QVERIFY(std::abs(back.find("angle")->toNumber() - 3) < 1e-9);
        // 20261119 ZJH 在 B 坐标系里按 B 的位姿画出来，和原来图上同一个点
        const PlacedPoint ptDrawn = toImage(poseB, inB.find("x")->toNumber(), inB.find("y")->toNumber());
        QVERIFY(std::abs(ptDrawn.dX - 320) < 1e-9 && std::abs(ptDrawn.dY - 230) < 1e-9);
        // 20261119 ZJH 没有框的工具只改 frame
        const JsonNode noBox = rebaseGeometry(JsonNode::object(), FrameKeys{}, std::nullopt, poseA, FrameRef{5});
        QCOMPARE(noBox.members().size(), std::size_t(1));
    }

    // 20261119 ZJH 每个工具跟随排在它前面最近的已训练定位工具；没有则图像坐标
    void expectedFrames() {
        QString strErr;
        auto doc = createProject("线", "品种1", {{"工位1", 1}}, strErr);
        const int nShot = doc->project.listStations[0].listShots[0].nId;
        const int nSource = doc->project.listStations[0].listShots[0].listTools[0].nId;
        const int nLoc1 = insertTool(*doc, nShot, nSource, "shape", "模板匹配", strErr);
        const int nCircle = insertTool(*doc, nShot, nLoc1, "circle", "找圆", strErr);
        const int nLoc2 = insertTool(*doc, nShot, nCircle, "shape", "模板匹配2", strErr);
        const int nCaliper = insertTool(*doc, nShot, nLoc2, "caliper", "卡尺", strErr);
        const Shot& shot = *findShot(doc->project, nShot);
        // 20261119 ZJH 两个定位工具都训练过
        const auto bothTrained = [](const ToolEntry& tool) { return tool.strType == QStringLiteral("shape"); };
        QCOMPARE(expectedFrame(shot, nCircle, bothTrained).nLocatorId, nLoc1);
        QCOMPARE(expectedFrame(shot, nCaliper, bothTrained).nLocatorId, nLoc2);  // 20261119 ZJH 最近的那个
        QCOMPARE(expectedFrame(shot, nSource, bothTrained).nLocatorId, 0);
        // 20261119 ZJH 第二个没训练：卡尺跟第一个
        const auto firstOnly = [&](const ToolEntry& tool) { return tool.nId == nLoc1; };
        QCOMPARE(expectedFrame(shot, nCaliper, firstOnly).nLocatorId, nLoc1);
        // 20261119 ZJH 都没训练：图像坐标
        QCOMPARE(expectedFrame(shot, nCaliper, [](const ToolEntry&) { return false; }).nLocatorId, 0);
        QCOMPARE(FrameRef::fromParam("tool:7").nLocatorId, 7);
        QCOMPARE(FrameRef::fromParam("tool:x").nLocatorId, 0);
        QCOMPARE(FrameRef{}.toParam(), QStringLiteral("image"));
    }

    // 20261119 ZJH 假 PLC：读写、清空、计数
    void fakePlc() {
        FakePlc& plc = FakePlc::instance();
        plc.clear();
        plc.write(100, 1);
        plc.write(101, -2);
        QCOMPARE(plc.read(101), -2);
        QCOMPARE(plc.read(999), 0);
        QCOMPARE(plc.writeCount(), quint64(2));
        QCOMPARE(plc.snapshot().size(), 2);
        plc.clear();
        QCOMPARE(plc.snapshot().size(), 0);
    }
};

QTEST_GUILESS_MAIN(TstFollow)
#include "tst_follow.moc"
