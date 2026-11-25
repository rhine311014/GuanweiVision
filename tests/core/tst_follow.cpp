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

    // 20261122 ZJH 框放在一个子对象里（轮廓匹配的搜索范围 search{x,y,w,h,a}）：只换算子对象里的点和角度，
    // 宽高、别的参数（训练框 box）不动；换回图像坐标回到原样
    void rebaseGroupKeepsImagePosition() {
        const FrameKeys keys{"x", "y", "a", "search"};
        const JsonNode box = JsonNode::object({{"x", JsonNode::number(600)}, {"y", JsonNode::number(300)}});
        const JsonNode params = JsonNode::object({{"frame", JsonNode::string("image")},
                                                  {"box", box},
                                                  {"search", JsonNode::object({{"x", JsonNode::number(620)},
                                                                               {"y", JsonNode::number(310)},
                                                                               {"w", JsonNode::number(200)},
                                                                               {"h", JsonNode::number(160)}})}});
        const Pose2D poseA{300, 290, 12};
        const JsonNode inA = rebaseGeometry(params, keys, std::nullopt, poseA, FrameRef{5});
        QCOMPARE(inA.find("frame")->toString(), QStringLiteral("tool:5"));
        QVERIFY(*inA.find("box") == box);  // 20261122 ZJH 训练框不跟着换算
        const JsonNode* pSearch = inA.find("search");
        QVERIFY(pSearch && pSearch->isObject());
        QCOMPARE(pSearch->find("w")->toNumber(), 200.0);
        QCOMPARE(pSearch->find("h")->toNumber(), 160.0);
        QVERIFY(std::abs(pSearch->find("a")->toNumber() + 12) < 1e-9);  // 20261122 ZJH 图上是正的：局部角度 = −定位角度
        const PlacedPoint ptDrawn = toImage(poseA, pSearch->find("x")->toNumber(), pSearch->find("y")->toNumber());
        QVERIFY(std::abs(ptDrawn.dX - 620) < 1e-9 && std::abs(ptDrawn.dY - 310) < 1e-9);
        const JsonNode back = rebaseGeometry(inA, keys, poseA, std::nullopt, FrameRef{});
        QVERIFY(std::abs(back.find("search")->find("x")->toNumber() - 620) < 1e-9);
        QVERIFY(std::abs(back.find("search")->find("y")->toNumber() - 310) < 1e-9);
        QVERIFY(std::abs(back.find("search")->find("a")->toNumber()) < 1e-9);
        // 20261122 ZJH 没有子对象（全图找）：只改 frame，不凭空造出搜索范围
        const JsonNode whole = rebaseGeometry(JsonNode::object({{"box", box}}), keys, std::nullopt, poseA, FrameRef{5});
        QVERIFY(!whole.find("search"));
        QVERIFY(hasPlacedFrameBox(params, keys));
        QVERIFY(!hasPlacedFrameBox(whole, keys));
        QVERIFY(!hasPlacedFrameBox(JsonNode::object({{"search", JsonNode::object({{"x", JsonNode::number(1)},
                                                                                  {"y", JsonNode::number(1)},
                                                                                  {"w", JsonNode::number(0)},
                                                                                  {"h", JsonNode::number(0)}})}}),
                                   keys));
    }

    // 20261122 ZJH 跟随后的搜索范围在图上的外接正框：不转时原样；转 90° 宽高对调；转 30° 按外接框变大，中心跟着定位走
    void followedRectBounds() {
        const QRectF rcSame = followedRect(std::nullopt, 100, 80, 60, 20, 0);
        QCOMPARE(rcSame, QRectF(70, 70, 60, 20));
        const Pose2D pose{300, 200, 90};
        const QRectF rcTurned = followedRect(pose, 0, 0, 60, 20, -90);  // 20261122 ZJH 钉图上定位转着 90°、框是正的
        QVERIFY(std::abs(rcTurned.width() - 60) < 1e-9 && std::abs(rcTurned.height() - 20) < 1e-9);
        QVERIFY(std::abs(rcTurned.center().x() - 300) < 1e-9 && std::abs(rcTurned.center().y() - 200) < 1e-9);
        const QRectF rcQuarter = followedRect(pose, 50, 0, 60, 20, 0);  // 20261122 ZJH 框跟着转了 90°
        QVERIFY(std::abs(rcQuarter.width() - 20) < 1e-9 && std::abs(rcQuarter.height() - 60) < 1e-9);
        const PlacedPoint ptC = toImage(pose, 50, 0);
        QVERIFY(std::abs(rcQuarter.center().x() - ptC.dX) < 1e-9 && std::abs(rcQuarter.center().y() - ptC.dY) < 1e-9);
        const QRectF rc30 = followedRect(Pose2D{0, 0, 30}, 0, 0, 60, 20, 0);
        const double dC = std::cos(M_PI / 6), dS = std::sin(M_PI / 6);
        QVERIFY(std::abs(rc30.width() - (60 * dC + 20 * dS)) < 1e-9);
        QVERIFY(std::abs(rc30.height() - (60 * dS + 20 * dC)) < 1e-9);
    }

    // 20261119 ZJH 每个工具跟随排在它前面最近的已训练定位工具；没有则图像坐标
    void expectedFrames() {
        QString strErr;
        auto doc = createProject("线", "品种1", {{"工位1", 1}}, strErr);
        const int nShot = doc->project.listStations[0].listShots[0].nId;
        const int nSource = doc->project.listStations[0].listShots[0].listTools[0].nId;
        const int nLoc1 = insertTool(*doc, nShot, nSource, "shape", "轮廓匹配", strErr);
        const int nCircle = insertTool(*doc, nShot, nLoc1, "circle", "找圆", strErr);
        const int nLoc2 = insertTool(*doc, nShot, nCircle, "shape", "轮廓匹配2", strErr);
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
        // 20261125 ZJH 按相机分段：卡尺前面插两个指定了相机的图像源 -> 卡尺在第二段，跟不到第一段的定位
        const int nSourceA = insertTool(*doc, nShot, nLoc2, "source", "图像源A", strErr);
        const int nSourceB = insertTool(*doc, nShot, nSourceA, "source", "图像源B", strErr);
        const Shot& shotSeg = *findShot(doc->project, nShot);
        const auto cameraOf = [&](const ToolEntry& tool) {
            return tool.nId == nSourceA || tool.nId == nSourceB ? 5 : 0;
        };
        QCOMPARE(expectedFrame(shotSeg, nCaliper, bothTrained, cameraOf).nLocatorId, 0);
        QCOMPARE(expectedFrame(shotSeg, nCircle, bothTrained, cameraOf).nLocatorId, nLoc1);  // 20261125 ZJH 段前照旧
        // 20261125 ZJH 只一个图像源指定了相机：不分段，照旧跟最近的
        const auto oneCamera = [&](const ToolEntry& tool) { return tool.nId == nSourceB ? 5 : 0; };
        QCOMPARE(expectedFrame(shotSeg, nCaliper, bothTrained, oneCamera).nLocatorId, nLoc2);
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
