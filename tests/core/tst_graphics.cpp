// 20261119 ZJH Region、Pose2D、Graphics 测试（任务 2.3）：四种图元带状态色，可存可读
#include <QtTest>

#include "gw/core/Geometry.h"
#include "gw/core/Graphics.h"
#include "gw/core/Value.h"

// 20261119 ZJH 几何与图形测试类
class TstGraphics : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261119 ZJH 矩形区域：面积、包含、外接矩形、角点颠倒自动交换
    void rectRegion() {
        const gw::Region region = gw::Region::fromRect(12, 30, 10, 20);  // 20261119 ZJH 3 行 x 11 列
        QCOMPARE(region.area(), qint64(33));
        QVERIFY(region.contains(11, 25));
        QVERIFY(!region.contains(13, 25));
        int nR1 = 0, nC1 = 0, nR2 = 0, nC2 = 0;
        QVERIFY(region.boundingBox(nR1, nC1, nR2, nC2));
        QCOMPARE(QList<int>({nR1, nC1, nR2, nC2}), QList<int>({10, 20, 12, 30}));
    }

    // 20261119 ZJH 游程规范化：排序、合并重叠和相邻、丢弃非法
    void runsNormalize() {
        const gw::Region region = gw::Region::fromRuns({{1, 5, 8}, {0, 0, 2}, {1, 0, 4}, {1, 7, 10}, {2, 5, 3}});
        const QList<gw::Run> listExpected = {{0, 0, 2}, {1, 0, 10}};
        QCOMPARE(region.runs(), listExpected);
        QCOMPARE(region.area(), qint64(14));
    }

    // 20261119 ZJH 区域、位姿经 JSON 往返，也能装进 Value
    void geometryJson() {
        const gw::Region region = gw::Region::fromRuns({{0, 0, 2}, {3, 4, 5}});
        QCOMPARE(gw::Region::fromJson(region.toJson()), region);
        const gw::Pose2D pose{100.5, 200.25, -12.5};
        QCOMPARE(gw::Pose2D::fromJson(pose.toJson()), pose);
        QVERIFY(!gw::Pose2D::fromJson(QJsonObject{{"row", 1}}).has_value());
        const gw::Value valPose = gw::Value::pose(pose);
        QCOMPARE(gw::Value::fromTypedJson(valPose.toTypedJson()), valPose);
        const gw::Value valRegion = gw::Value::region(region);
        QCOMPARE(gw::Value::fromTypedJson(valRegion.toTypedJson()), valRegion);
    }

    // 20261119 ZJH 核心完成标准：四种图元各带状态色，存成 JSON 再读回完全一致
    void graphicsRoundTrip() {
        gw::Graphics gfx;
        gfx.addContour({{0, 0}, {0, 10}, {10, 10}}, true, gw::GraphicStatus::Ok);
        gfx.addRect(gw::GRect{50, 60, 20, 10, 30}, gw::GraphicStatus::Neutral);
        gfx.addCross(100.5, 200.25, 12, 45, gw::GraphicStatus::Ng);
        gfx.addText(5, 5, "分数 0.62", gw::GraphicStatus::Warn);
        QCOMPARE(gfx.items().size(), 4);

        const std::optional<gw::Graphics> optBack = gw::Graphics::fromJson(gfx.toJson());
        QVERIFY(optBack.has_value());
        QCOMPARE(*optBack, gfx);
        QCOMPARE(optBack->items().at(2).eStatus, gw::GraphicStatus::Ng);
        QVERIFY(std::holds_alternative<gw::GText>(optBack->items().at(3).shape));
    }

    // 20261119 ZJH 损坏的图元 JSON 要被发现，不能悄悄丢掉
    void graphicsRejectsBadJson() {
        QVERIFY(!gw::Graphics::fromJson(QJsonArray{QJsonObject{{"kind", "circle"}, {"status", "ok"}}}).has_value());
        QVERIFY(!gw::Graphics::fromJson(QJsonArray{QJsonObject{{"kind", "cross"}, {"status", "ok"}}}).has_value());
        QVERIFY(!gw::Graphics::fromJson(QJsonArray{QJsonObject{{"kind", "text"}, {"status", "red"}}}).has_value());
    }
};

QTEST_GUILESS_MAIN(TstGraphics)
#include "tst_graphics.moc"
