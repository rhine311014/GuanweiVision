// 20261126 ZJH 检测区域用例（docs/12 第 2 节，G1）：矩形（可转）、圆、圆环放到图上；跟随定位转 ±30° 后区域和掩模
// 跟着件走；换坐标系（定位重新训练）后图上位置不动；掩模读写；参数不对明确报
#include <QtTest>
#include <cmath>

#include "gw/core/Follow.h"
#include "gw/core/Region.h"

using namespace gw;

namespace {

// 20261126 ZJH 两点几乎重合
bool near(const QPointF& ptA, const QPointF& ptB, double dTol = 1e-9) {
    return std::hypot(ptA.x() - ptB.x(), ptA.y() - ptB.y()) <= dTol;
}

// 20261126 ZJH 区域参数：形状、中心、方向，外加几项
ParamSet regionParams(const QString& strKind, double dX, double dY, double dAngle, const QString& strFrame,
                      std::vector<JsonMember> listMore = {}) {
    std::vector<JsonMember> listMembers{{"frame", JsonNode::string(strFrame)},
                                        {"region", JsonNode::string(strKind)},
                                        {"x", JsonNode::number(dX)},
                                        {"y", JsonNode::number(dY)},
                                        {"angle", JsonNode::number(dAngle)}};
    for (JsonMember& member : listMore) {
        listMembers.push_back(std::move(member));
    }
    return ParamSet(JsonNode::object(std::move(listMembers)), regionParamDecls());
}

}  // namespace

// 20261126 ZJH 检测区域测试类
class TstRegion : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261126 ZJH 缺省：矩形 200 × 150，不跟随；形状选项是矩形、圆、圆环，有悬停说明
    void defaults() {
        const QList<ParamDecl> listDecls = regionParamDecls();
        const ParamSet params(JsonNode::object(), listDecls);
        PlacedRegion region;
        QString strErr;
        QVERIFY2(placeRegion(params, std::nullopt, region, strErr), qPrintable(strErr));
        QCOMPARE(region.eKind, RegionKind::Rect);
        QCOMPARE(region.dW, 200.0);
        QCOMPARE(region.dH, 150.0);
        QVERIFY(region.listMask.isEmpty());
        for (const ParamDecl& decl : listDecls) {
            QVERIFY2(!decl.strTip.isEmpty(), qPrintable(decl.strKey));  // 20261126 ZJH 硬规则 12
            if (decl.strKey == QStringLiteral("region")) {
                QCOMPARE(decl.listOptions,
                         QStringList({QStringLiteral("rect"), QStringLiteral("circle"), QStringLiteral("ring")}));
            }
        }
        // 20261126 ZJH 跟随键：中心和方向
        QCOMPARE(regionFrameKeys().strAngle, QStringLiteral("angle"));
    }

    // 20261126 ZJH 矩形转 30°：四个角、在不在里面
    void rectRotated() {
        const ParamSet params = regionParams(QStringLiteral("rect"), 400, 300, 30, QStringLiteral("image"),
                                             {{"w", JsonNode::number(100)}, {"h", JsonNode::number(40)}});
        PlacedRegion region;
        QString strErr;
        QVERIFY(placeRegion(params, std::nullopt, region, strErr));
        const QList<QPointF> polyCorners = region.corners();
        // 20261126 ZJH 右上角 = 中心 + 沿方向 50 − 垂直 20（逆时针转 30°：沿方向是 (cos30, −sin30)）
        const double dRad = 30 * M_PI / 180;
        const QPointF ptU(std::cos(dRad), -std::sin(dRad)), ptV(std::sin(dRad), std::cos(dRad));
        QVERIFY(near(polyCorners[1], QPointF(400, 300) + ptU * 50 - ptV * 20, 1e-9));
        QVERIFY(region.contains(QPointF(400, 300) + ptU * 49));
        QVERIFY(!region.contains(QPointF(400, 300) + ptV * 21));
        // 20261126 ZJH 区域坐标来回换
        const QPointF ptImage = region.toImage(QPointF(12, -7));
        QVERIFY(near(region.toLocal(ptImage), QPointF(12, -7)));
    }

    // 20261126 ZJH 圆、圆环：在不在里面看半径；圆环内半径以内不算
    void circleAndRing() {
        PlacedRegion region;
        QString strErr;
        QVERIFY(placeRegion(regionParams(QStringLiteral("circle"), 100, 100, 0, QStringLiteral("image"),
                                         {{"rOut", JsonNode::number(30)}}),
                            std::nullopt, region, strErr));
        QCOMPARE(region.eKind, RegionKind::Circle);
        QVERIFY(region.contains(QPointF(100, 100)));
        QVERIFY(!region.contains(QPointF(131, 100)));
        QVERIFY(placeRegion(regionParams(QStringLiteral("ring"), 100, 100, 0, QStringLiteral("image"),
                                         {{"rIn", JsonNode::number(10)}, {"rOut", JsonNode::number(30)}}),
                            std::nullopt, region, strErr));
        QCOMPARE(region.eKind, RegionKind::Ring);
        QVERIFY(!region.contains(QPointF(105, 100)));
        QVERIFY(region.contains(QPointF(120, 100)));
        // 20261126 ZJH 外接方框
        QVERIFY(near(region.corners()[0], QPointF(70, 70)));
        QVERIFY(near(region.corners()[2], QPointF(130, 130)));
    }

    // 20261126 ZJH 跟随定位：件转 ±30°、平移，区域中心、方向、掩模都跟着件走（在件上的位置不变）
    void followsLocatorWithMask() {
        const QList<RegionMaskDot> listMask{{QPointF(20, 5), 6, false}, {QPointF(22, 5), 2, true}};
        const ParamSet params = regionParams(
            QStringLiteral("rect"), -60, 15, 10, QStringLiteral("tool:5"),
            {{"w", JsonNode::number(80)}, {"h", JsonNode::number(30)}, {"mask", regionMaskParam(listMask)}});
        for (double dAngle : {-30.0, 0.0, 30.0}) {
            const Pose2D pose{450 + dAngle, 290 - dAngle / 2, dAngle};
            PlacedRegion region;
            QString strErr;
            QVERIFY2(placeRegion(params, pose, region, strErr), qPrintable(strErr));
            QVERIFY(near(region.ptCenter, poseToImage(pose, QPointF(-60, 15)), 1e-9));
            QCOMPARE(region.dAngleDeg, 10 + dAngle);
            QCOMPARE(region.listMask.size(), 2);
            // 20261126 ZJH 掩模点在件坐标里不动：图像坐标换回件坐标，等于“区域中心 + 区域方向上的偏移”
            const PlacedRegion regionAtZero = [&] {
                PlacedRegion r;
                placeRegion(params, Pose2D{0, 0, 0}, r, strErr);
                return r;
            }();
            for (int i = 0; i < 2; ++i) {
                QVERIFY(near(imageToPose(pose, region.listMask[i].pt), regionAtZero.listMask[i].pt, 1e-9));
                QCOMPARE(region.listMask[i].dR, listMask[i].dR);
                QCOMPARE(region.listMask[i].bErase, listMask[i].bErase);
            }
        }
    }

    // 20261126 ZJH 定位重新训练（坐标系变了）：按钉图换算一次，区域和掩模在图上的位置都不动
    void rebaseKeepsRegionAndMask() {
        const ParamSet params = regionParams(QStringLiteral("ring"), 30, -12, 25, QStringLiteral("tool:5"),
                                             {{"rIn", JsonNode::number(10)},
                                              {"rOut", JsonNode::number(40)},
                                              {"mask", regionMaskParam({{QPointF(30, 0), 8, false}})}});
        const Pose2D poseOld{450, 290, 4}, poseNew{447, 293, -7};
        PlacedRegion before, after;
        QString strErr;
        QVERIFY(placeRegion(params, poseOld, before, strErr));
        const JsonNode rebased = rebaseGeometry(params.stored(), regionFrameKeys(), poseOld, poseNew, FrameRef{9});
        QVERIFY(placeRegion(ParamSet(rebased, regionParamDecls()), poseNew, after, strErr));
        QVERIFY(near(before.ptCenter, after.ptCenter, 1e-9));
        QVERIFY(std::abs(before.dAngleDeg - after.dAngleDeg) < 1e-9);
        QVERIFY(near(before.listMask[0].pt, after.listMask[0].pt, 1e-9));
    }

    // 20261126 ZJH 掩模读写：写成数组再读回来一样；手改坏的点（缺键、半径不大于 0）不要
    void maskRoundTrip() {
        const QList<RegionMaskDot> listDots{{QPointF(1.25, -3.5), 4, false}, {QPointF(0, 0), 2, true}};
        const JsonNode node = regionMaskParam(listDots);
        const ParamSet params(JsonNode::object({{"mask", node}}), regionParamDecls());
        const QList<RegionMaskDot> listBack = regionMaskOf(params);
        QCOMPARE(listBack.size(), 2);
        QVERIFY(near(listBack[0].pt, QPointF(1.3, -3.5), 1e-9));  // 20261126 ZJH 坐标留一位小数
        QVERIFY(listBack[1].bErase);
        const ParamSet broken(
            JsonNode::object({{"mask", JsonNode::array({JsonNode::object({{"u", JsonNode::number(1)}}),
                                                        JsonNode::object({{"u", JsonNode::number(1)},
                                                                          {"v", JsonNode::number(1)},
                                                                          {"r", JsonNode::number(0)}})})}}),
            regionParamDecls());
        QVERIFY(regionMaskOf(broken).isEmpty());
    }

    // 20261126 ZJH 参数不对：形状不认识、宽高太小、圆环内半径不小于外半径，都说清哪一项
    void badParams() {
        PlacedRegion region;
        QString strErr;
        QVERIFY(!placeRegion(regionParams(QStringLiteral("polygon"), 0, 0, 0, QStringLiteral("image")), std::nullopt,
                             region, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("区域形状")), qPrintable(strErr));
        QVERIFY(!placeRegion(
            regionParams(QStringLiteral("rect"), 0, 0, 0, QStringLiteral("image"), {{"w", JsonNode::number(0)}}),
            std::nullopt, region, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("宽")), qPrintable(strErr));
        QVERIFY(!placeRegion(regionParams(QStringLiteral("ring"), 0, 0, 0, QStringLiteral("image"),
                                          {{"rIn", JsonNode::number(40)}, {"rOut", JsonNode::number(40)}}),
                             std::nullopt, region, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("内半径")), qPrintable(strErr));
        QVERIFY(!placeRegion(
            regionParams(QStringLiteral("circle"), 0, 0, 0, QStringLiteral("image"), {{"rOut", JsonNode::number(0)}}),
            std::nullopt, region, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("半径")), qPrintable(strErr));
    }
};

QTEST_GUILESS_MAIN(TstRegion)
#include "tst_region.moc"
