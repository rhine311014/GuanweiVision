// 20261126 ZJH P6b 检测工具用例（docs/12）：G1 区域转 HALCON（形状、掩模、出图、全涂掉）、已有工具给出几何结果
// （轮廓匹配给定位点、卡尺给边点和边、找线给线和中点、找圆给圆和圆心）
#include <HalconCpp.h>
#include <QtTest>
#include <cmath>

#include "../../06检测工具/tools/src/MeasureTools.h"
#include "../../06检测工具/tools/src/RegionSupport.h"
#include "../../06检测工具/tools/src/ShapeTool.h"
#include "gw/acq/Synth.h"
#include "gw/core/Region.h"
#include "gw/tools/Builtin.h"

using namespace gw;

namespace {

// 20261126 ZJH 名义位置的 φ8 小件（左边框 x = 300、上边框 y = 195、孔心 (510, 290)、孔径 80）
Frame nominalFrame() {
    SynthParams params;
    params.part = *synthPreset(QStringLiteral("φ8 小件"));
    Frame frame;
    frame.image = renderSynth(params, nullptr);
    frame.nCameraId = 1;
    return frame;
}

// 20261126 ZJH 跑一个工具
ToolResult runTool(ITool& tool, const ParamSet& params, const ShotImages& images, std::optional<Pose2D> pose = {},
                   const QList<ToolRun>& listEarlier = {}, Calib calib = {}) {
    const Deadline deadline(5000);
    const ToolContext ctx{images, pose ? &*pose : nullptr, calib, 1, deadline, listEarlier, 100, 1, {}, 1};
    return tool.run(ctx, params);
}

// 20261126 ZJH 按按钮
ToolResult act(ITool& tool, const QString& strKey, ParamSet& params, const ShotImages& images) {
    const Deadline deadline(5000);
    const ToolContext ctx{images, nullptr, Calib{}, 1, deadline, {}, 100, 1};
    return tool.doAction(strKey, ctx, params, {});
}

// 20261126 ZJH HALCON 区域面积
double areaOf(const HalconCpp::HRegion& hoRegion) {
    double dRow = 0, dCol = 0;
    return static_cast<double>(hoRegion.AreaCenter(&dRow, &dCol));
}

// 20261126 ZJH 放一个区域（图像坐标）
PlacedRegion placed(RegionKind eKind, double dX, double dY, double dAngle, double dW, double dH, double dRIn,
                    double dROut, const QList<RegionMaskDot>& listMask = {}) {
    PlacedRegion region;
    region.eKind = eKind;
    region.ptCenter = QPointF(dX, dY);
    region.dAngleDeg = dAngle;
    region.dW = dW;
    region.dH = dH;
    region.dRIn = dRIn;
    region.dROut = dROut;
    region.listMask = listMask;
    return region;
}

}  // namespace

// 20261126 ZJH P6b 检测工具测试类
class TstInspectTools : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void initTestCase() {
        QString strWhy;
        if (!toolsHaveHalcon() || !halconRuntimeOk(strWhy)) {
            QSKIP("本机没有 HALCON");
        }
        // 20261126 ZJH HALCON 生成区域时按系统宽高裁剪（缺省 128 × 128，建图时跟着图改）：工具里总是先转好图再建区域，
        // 直接调 regionToHalcon 的用例先建一张 900 × 580 的图
        std::vector<uchar> vecPixels(900 * 580, 10);
        HalconCpp::HImage hoImage;
        hoImage.GenImage1("byte", 900, 580, vecPixels.data());
    }

    // 20261126 ZJH G1：三种形状转 HALCON 区域，面积和算出来的差不到一圈边上的像素（矩形 4%、圆 3%）；转 30° 的矩形面积不变
    void regionShapes() {
        HalconCpp::HRegion hoRegion;
        ToolResult failure;
        QVERIFY2(regionToHalcon(placed(RegionKind::Rect, 400, 300, 0, 100, 40, 0, 0), 900, 580, hoRegion, failure),
                 qPrintable(failure.strReason));
        QVERIFY2(std::abs(areaOf(hoRegion) - 4000) < 150, qPrintable(QString::number(areaOf(hoRegion))));
        QVERIFY(regionToHalcon(placed(RegionKind::Rect, 400, 300, 30, 100, 40, 0, 0), 900, 580, hoRegion, failure));
        QVERIFY2(std::abs(areaOf(hoRegion) - 4000) < 150, qPrintable(QString::number(areaOf(hoRegion))));
        QVERIFY(regionToHalcon(placed(RegionKind::Circle, 400, 300, 0, 0, 0, 0, 50), 900, 580, hoRegion, failure));
        QVERIFY(std::abs(areaOf(hoRegion) - M_PI * 2500) < M_PI * 2500 * 0.03);
        QVERIFY(regionToHalcon(placed(RegionKind::Ring, 400, 300, 0, 0, 0, 30, 50), 900, 580, hoRegion, failure));
        QVERIFY(std::abs(areaOf(hoRegion) - M_PI * 1600) < M_PI * 1600 * 0.03);
    }

    // 20261126 ZJH G1：掩模涂掉的减掉、擦回的加回来；全涂掉报 −107；形状有一块出图报 −105
    void regionMaskAndOutside() {
        HalconCpp::HRegion hoPlain, hoMasked, hoErased;
        ToolResult failure;
        QVERIFY(regionToHalcon(placed(RegionKind::Circle, 400, 300, 0, 0, 0, 0, 50), 900, 580, hoPlain, failure));
        // 20261126 ZJH 中间涂掉半径 10 的一块
        QVERIFY(regionToHalcon(placed(RegionKind::Circle, 400, 300, 0, 0, 0, 0, 50, {{QPointF(400, 300), 10, false}}),
                               900, 580, hoMasked, failure));
        const double dCut = areaOf(hoPlain) - areaOf(hoMasked);
        QVERIFY2(std::abs(dCut - M_PI * 100) < 20, qPrintable(QString::number(dCut)));
        // 20261126 ZJH 再擦回半径 5：比只涂掉的多回来一块
        QVERIFY(regionToHalcon(placed(RegionKind::Circle, 400, 300, 0, 0, 0, 0, 50,
                                      {{QPointF(400, 300), 10, false}, {QPointF(400, 300), 5, true}}),
                               900, 580, hoErased, failure));
        QVERIFY(std::abs(areaOf(hoErased) - areaOf(hoMasked) - M_PI * 25) < 10);
        // 20261126 ZJH 掩模涂满整个区域
        QVERIFY(!regionToHalcon(placed(RegionKind::Rect, 400, 300, 0, 20, 20, 0, 0, {{QPointF(400, 300), 30, false}}),
                                900, 580, hoMasked, failure));
        QCOMPARE(failure.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(failure.strReason.contains(QStringLiteral("掩模")), qPrintable(failure.strReason));
        // 20261126 ZJH 出图：矩形转了之后角出去、圆的一边出去
        QVERIFY(!regionToHalcon(placed(RegionKind::Rect, 40, 300, 45, 100, 20, 0, 0), 900, 580, hoMasked, failure));
        QCOMPARE(failure.nStatus, tool_status::s_nOutOfImage);
        QVERIFY(!regionToHalcon(placed(RegionKind::Circle, 880, 300, 0, 0, 0, 0, 30), 900, 580, hoMasked, failure));
        QCOMPARE(failure.nStatus, tool_status::s_nOutOfImage);
    }

    // 20261126 ZJH G1：已有工具给出几何结果——轮廓匹配的定位点、卡尺的边点和沿边的线、找线的线和中点、找圆的圆和圆心；
    // 失败时没有几何结果
    void existingToolsGiveGeometry() {
        const ShotImages images{nominalFrame()};
        // 20261126 ZJH 轮廓匹配：点 = 定位点
        ShapeTool shape;
        ParamSet shapeParams(JsonNode::object(), shape.params());
        QVERIFY(act(shape, QStringLiteral("fitbox"), shapeParams, images).ok());
        shapeParams.set(QStringLiteral("origin"),
                        JsonNode::object({{"x", JsonNode::number(450)}, {"y", JsonNode::number(290)}}));
        QVERIFY(act(shape, QStringLiteral("train"), shapeParams, images).ok());
        const ToolResult loc = runTool(shape, shapeParams, images);
        QVERIFY(loc.ok() && loc.geo.optPoint);
        QVERIFY(std::hypot(loc.geo.optPoint->x() - loc.pose->dX, loc.geo.optPoint->y() - loc.pose->dY) < 1e-9);
        // 20261126 ZJH 卡尺单边：左边框 x = 300；点在边上，线竖着（沿边）
        CaliperTool caliper;
        const ParamSet single(JsonNode::object({{"x", JsonNode::number(300)},
                                                {"y", JsonNode::number(230)},
                                                {"mode", JsonNode::string("single")},
                                                {"halfLen", JsonNode::number(10)}}),
                              caliper.params());
        const ToolResult edge = runTool(caliper, single, images);
        QVERIFY2(edge.ok(), qPrintable(edge.strReason));
        QVERIFY(edge.geo.optPoint && edge.geo.optLine && !edge.geo.optCircle);
        QVERIFY(std::abs(edge.geo.optPoint->x() - 300) < 0.1);
        QVERIFY(std::abs(edge.geo.optLine->dx()) < 1e-6 && std::abs(edge.geo.optLine->dy()) > 1);
        // 20261126 ZJH 卡尺取多点：线沿拟合出的边
        ParamSet multi = single;
        multi.set(QStringLiteral("pointCount"), JsonNode::number(3));
        multi.set(QStringLiteral("width"), JsonNode::number(30));
        const ToolResult edgeMulti = runTool(caliper, multi, images);
        QVERIFY2(edgeMulti.ok(), qPrintable(edgeMulti.strReason));
        QVERIFY(edgeMulti.geo.optLine && std::abs(edgeMulti.geo.optLine->center().x() - 300) < 0.1);
        QVERIFY(std::abs(edgeMulti.geo.optLine->dx()) < 0.05 * std::abs(edgeMulti.geo.optLine->dy()));
        // 20261126 ZJH 找线：上边框 y = 195，线横着，点在线段中点
        LineTool line;
        const ParamSet lineParams(JsonNode::object({{"x", JsonNode::number(410)},
                                                    {"y", JsonNode::number(195)},
                                                    {"angle", JsonNode::number(90)},
                                                    {"length", JsonNode::number(160)}}),
                                  line.params());
        const ToolResult fitted = runTool(line, lineParams, images);
        QVERIFY2(fitted.ok(), qPrintable(fitted.strReason));
        QVERIFY(fitted.geo.optLine && fitted.geo.optPoint);
        QVERIFY(std::abs(fitted.geo.optLine->p1().y() - 195) < 0.1 &&
                std::abs(fitted.geo.optLine->p2().y() - 195) < 0.1);
        QVERIFY(std::hypot(fitted.geo.optPoint->x() - fitted.geo.optLine->center().x(),
                           fitted.geo.optPoint->y() - fitted.geo.optLine->center().y()) < 1e-9);
        // 20261126 ZJH 找圆：孔心 (510, 290)、半径 40
        CircleTool circle;
        const ParamSet circleParams(JsonNode::object({{"cx", JsonNode::number(510)},
                                                      {"cy", JsonNode::number(290)},
                                                      {"rIn", JsonNode::number(30)},
                                                      {"rOut", JsonNode::number(50)}}),
                                    circle.params());
        const ToolResult hole = runTool(circle, circleParams, images);
        QVERIFY2(hole.ok(), qPrintable(hole.strReason));
        QVERIFY(hole.geo.optCircle && hole.geo.optPoint && !hole.geo.optLine);
        QVERIFY(std::abs(hole.geo.optCircle->dRadius - 40) < 0.1);
        QVERIFY(std::hypot(hole.geo.optCircle->ptCenter.x() - 510, hole.geo.optCircle->ptCenter.y() - 290) < 0.1);
        // 20261126 ZJH 失败：没有几何结果
        const ParamSet blank(JsonNode::object({{"x", JsonNode::number(100)}, {"y", JsonNode::number(60)}}),
                             caliper.params());
        const ToolResult none = runTool(caliper, blank, images);
        QVERIFY(!none.ok());
        QVERIFY(none.geo == ToolGeometry{});
    }
};

QTEST_GUILESS_MAIN(TstInspectTools)
#include "tst_inspect_tools.moc"
