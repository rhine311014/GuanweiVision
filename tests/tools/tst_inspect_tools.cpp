// 20261126 ZJH P6b 检测工具用例（docs/12）：G1 区域转 HALCON（形状、掩模、出图、全涂掉）、已有工具给出几何结果
// （轮廓匹配给定位点、卡尺给边点和边、找线给线和中点、找圆给圆和圆心）；G2 斑点（已知个数、面积的圆点，打光渐变下
// “和周围比”仍对，跟随定位转 ±30° 结果不变，掩模、筛选、按这张定灰度、圆和圆环区域、出图、不认识的参数）；
// G3 浓淡检测（已知灰度块的平均、标准差、最低最高、亮暗占比，跟随转 ±30° 不变，记下好件后出和好件差）；
// G4 几何运算接真的找线、找圆（合成图上已知角度、交点、圆心距）；G7 点胶（合成胶路：已知宽度、挖掉一段、偏一段、
// 加宽一段逐项对；折线加圆弧的一圈；跟随转 ±30° 不变；沿胶自动描）；验收 2：一图多件时斑点、几何运算逐件跑
#include <HalconCpp.h>
#include <QtTest>
#include <cmath>

#include "../../06检测工具/tools/src/GeometryTool.h"
#include "../../06检测工具/tools/src/GlueTool.h"
#include "../../06检测工具/tools/src/InspectTools.h"
#include "../../06检测工具/tools/src/MeasureTools.h"
#include "../../06检测工具/tools/src/RegionSupport.h"
#include "../../06检测工具/tools/src/ShapeTool.h"
#include "gw/acq/Synth.h"
#include "gw/core/Executor.h"
#include "gw/core/GluePath.h"
#include "gw/core/ModelEdit.h"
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

// 20261126 ZJH 一个圆点：中心、半径、灰度
struct Dot {
    double dX, dY, dR, dGray;
};

// 20261126 ZJH 画图：底色按 fnBack(x, y) 给，上面画圆点（4×4 超采样抗锯齿），返回相机 1 的一帧
Frame drawDots(const QList<Dot>& listDots, const std::function<double(double, double)>& fnBack, int nWidth = 900,
               int nHeight = 580) {
    constexpr int s_nSub = 4;  // 20261126 ZJH 每像素 4×4 个子采样点
    Frame frame;
    frame.nCameraId = 1;
    frame.image = Image::create(nWidth, nHeight, PixelFormat::Mono8, [&](int, uchar* p, qsizetype nStride) {
        for (int y = 0; y < nHeight; ++y) {
            for (int x = 0; x < nWidth; ++x) {
                double dSum = 0;
                for (int sy = 0; sy < s_nSub; ++sy) {
                    for (int sx = 0; sx < s_nSub; ++sx) {
                        const double dX = x - 0.5 + (sx + 0.5) / s_nSub;
                        const double dY = y - 0.5 + (sy + 0.5) / s_nSub;
                        double dV = fnBack(dX, dY);
                        for (const Dot& dot : listDots) {
                            if (std::hypot(dX - dot.dX, dY - dot.dY) <= dot.dR) {
                                dV = dot.dGray;
                            }
                        }
                        dSum += dV;
                    }
                }
                p[y * nStride + x] = static_cast<uchar>(std::clamp(std::lround(dSum / (s_nSub * s_nSub)), 0L, 255L));
            }
        }
    });
    return frame;
}

// 20261126 ZJH 均匀底色
std::function<double(double, double)> flat(double dGray) {
    return [dGray](double, double) { return dGray; };
}

// 20261126 ZJH 件上的六个暗点（件坐标，件中心是原点）：五个半径 6、一个半径 10（最大的在 (60, 30)）
QList<Dot> partDots(const Pose2D& pose, double dGray = 40) {
    const QList<QPointF> listLocal{{-80, -40}, {-40, -40}, {0, -40}, {40, -40}, {-80, 30}};
    QList<Dot> listDots;
    for (const QPointF& pt : listLocal) {
        const QPointF ptImage = poseToImage(pose, pt);
        listDots.append({ptImage.x(), ptImage.y(), 6, dGray});
    }
    const QPointF ptBig = poseToImage(pose, QPointF(60, 30));
    listDots.append({ptBig.x(), ptBig.y(), 10, dGray});
    return listDots;
}

// 20261126 ZJH 斑点参数：区域（件坐标里 240 × 140 的矩形，盖住六个点）+ 别的
ParamSet blobParams(const BlobTool& tool, const QString& strFrame, std::vector<JsonMember> listMore = {}) {
    std::vector<JsonMember> listMembers{{"frame", JsonNode::string(strFrame)},
                                        {"x", JsonNode::number(strFrame == QStringLiteral("image") ? 450 : 0)},
                                        {"y", JsonNode::number(strFrame == QStringLiteral("image") ? 290 : 0)},
                                        {"w", JsonNode::number(240)},
                                        {"h", JsonNode::number(140)}};
    ParamSet params(JsonNode::object(std::move(listMembers)), tool.params());
    // 20261126 ZJH 后给的覆盖前面的（中心也能改）
    for (const JsonMember& member : listMore) {
        params.set(member.first, member.second);
    }
    return params;
}

// 20261126 ZJH 取一个输出项
const ItemValue* itemOf(const ToolResult& result, const char* pKey) {
    for (const ItemValue& value : result.listItems) {
        if (value.strKey == QLatin1String(pKey)) {
            return &value;
        }
    }
    return nullptr;
}
double valueOf(const ToolResult& result, const char* pKey) {
    const ItemValue* pItem = itemOf(result, pKey);
    return pItem ? pItem->dValue : std::nan("");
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

    // 20261126 ZJH G2 斑点：六个已知暗点，自动分：个数 6、最大面积 ≈ π·10²、中心、宽高、圆度；缺省判定只判个数和最大面积；
    // 几何结果是最大斑点中心；画了六个轮廓和一个十字
    void blobKnownDots() {
        BlobTool blob;
        const ShotImages images{drawDots(partDots(Pose2D{450, 290, 0}), flat(200))};
        const ToolResult result = runTool(blob, blobParams(blob, QStringLiteral("image")), images);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QCOMPARE(valueOf(result, "count"), 6.0);
        QVERIFY2(std::abs(valueOf(result, "maxArea") - M_PI * 100) < M_PI * 100 * 0.06,
                 qPrintable(QString::number(valueOf(result, "maxArea"))));
        QVERIFY(std::abs(valueOf(result, "maxX") - 510) < 0.3 && std::abs(valueOf(result, "maxY") - 320) < 0.3);
        QVERIFY2(std::abs(valueOf(result, "maxWidth") - 20) <= 1.5,
                 qPrintable(QString::number(valueOf(result, "maxWidth"))));
        QVERIFY(std::abs(valueOf(result, "maxHeight") - 20) <= 1.5);
        QVERIFY(valueOf(result, "maxRound") > 0.8);
        QVERIFY(std::abs(valueOf(result, "totalArea") - M_PI * (5 * 36 + 100)) < M_PI * (5 * 36 + 100) * 0.08);
        QVERIFY(valueOf(result, "ratio") > 0 && valueOf(result, "ratio") < 5);
        QCOMPARE(itemOf(result, "maxArea")->strUnit, QStringLiteral("px2"));
        for (const ItemValue& item : result.listItems) {
            const bool bDefault = item.strKey == QStringLiteral("count") || item.strKey == QStringLiteral("maxArea");
            QVERIFY2(item.bJudgeByDefault == bDefault, qPrintable(item.strKey));
        }
        QVERIFY(result.geo.optPoint && std::abs(result.geo.optPoint->x() - 510) < 0.3);
        int nOutlines = 0;
        for (const Graphic& graphic : result.listGraphics) {
            nOutlines += graphic.eKind == Graphic::Kind::Polyline ? 1 : 0;
        }
        QCOMPARE(nOutlines, 6);
        // 20261126 ZJH 面积最小 200：只剩大的那个；面积最大 200：只剩五个小的
        QCOMPARE(
            valueOf(runTool(blob, blobParams(blob, "image", {{"areaMin", JsonNode::number(200)}}), images), "count"),
            1.0);
        QCOMPARE(
            valueOf(runTool(blob, blobParams(blob, "image", {{"areaMax", JsonNode::number(200)}}), images), "count"),
            5.0);
        // 20261126 ZJH 按宽筛：宽最小 15 只剩大的
        QCOMPARE(
            valueOf(runTool(blob, blobParams(blob, "image", {{"widthMin", JsonNode::number(15)}}), images), "count"),
            1.0);
        // 20261126 ZJH 固定灰度 0 ~ 100：一样六个
        const ToolResult fixed = runTool(blob,
                                         blobParams(blob, "image",
                                                    {{"method", JsonNode::string("fixed")},
                                                     {"grayLo", JsonNode::number(0)},
                                                     {"grayHi", JsonNode::number(100)}}),
                                         images);
        QCOMPARE(valueOf(fixed, "count"), 6.0);
        // 20261126 ZJH 找亮的：暗底上的亮点
        const ShotImages imagesLight{drawDots(partDots(Pose2D{450, 290, 0}, 230), flat(60))};
        QCOMPARE(
            valueOf(runTool(blob, blobParams(blob, "image", {{"polarity", JsonNode::string("light")}}), imagesLight),
                    "count"),
            6.0);
    }

    // 20261126 ZJH G2 斑点：干净区域（自动）个数 0，最大斑点几项算不出、不算工具失败；掩模盖住一个点后少一个
    void blobCleanAndMask() {
        BlobTool blob;
        const ShotImages clean{drawDots({}, flat(200))};
        const ToolResult none = runTool(blob, blobParams(blob, QStringLiteral("image")), clean);
        QVERIFY2(none.ok(), qPrintable(none.strReason));
        QCOMPARE(valueOf(none, "count"), 0.0);
        QVERIFY(!itemOf(none, "maxArea")->bValid);
        QCOMPARE(valueOf(none, "ratio"), 0.0);
        QVERIFY(!none.geo.optPoint);
        // 20261126 ZJH 掩模：在区域坐标 (60, 30)（最大点）涂掉半径 15
        const ShotImages images{drawDots(partDots(Pose2D{450, 290, 0}), flat(200))};
        const ToolResult masked = runTool(
            blob, blobParams(blob, "image", {{"mask", regionMaskParam({{QPointF(60, 30), 15, false}})}}), images);
        QCOMPARE(valueOf(masked, "count"), 5.0);
        QVERIFY(std::abs(valueOf(masked, "maxArea") - M_PI * 36) < M_PI * 36 * 0.1);
    }

    // 20261126 ZJH 评审改：圆环区域整圈都暗时勾〔补洞〕，内圆不会补进来——面积不超过区域、占比不超过 100%；
    // 〔按这张定灰度〕在干净图上明确报定不出
    void blobFillHolesStaysInRegion() {
        BlobTool blob;
        const ShotImages images{drawDots({{450, 290, 120, 30}}, flat(200))};  // 20261126 ZJH 一大块暗圆
        const ToolResult result = runTool(blob,
                                          blobParams(blob, "image",
                                                     {{"region", JsonNode::string("ring")},
                                                      {"rIn", JsonNode::number(40)},
                                                      {"rOut", JsonNode::number(80)},
                                                      {"method", JsonNode::string("fixed")},
                                                      {"grayLo", JsonNode::number(0)},
                                                      {"grayHi", JsonNode::number(100)},
                                                      {"fillHoles", JsonNode::boolean(true)}}),
                                          images);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY2(valueOf(result, "ratio") <= 100.0 + 1e-9, qPrintable(QString::number(valueOf(result, "ratio"))));
        QVERIFY2(valueOf(result, "totalArea") < M_PI * (80 * 80 - 40 * 40) * 1.03,
                 qPrintable(QString::number(valueOf(result, "totalArea"))));
        ParamSet clean = blobParams(blob, QStringLiteral("image"));
        const ToolResult fixFail = act(blob, QStringLiteral("fixGray"), clean, ShotImages{drawDots({}, flat(200))});
        QVERIFY(!fixFail.ok());
        QVERIFY2(fixFail.strReason.contains(QStringLiteral("定不出")), qPrintable(fixFail.strReason));
        QCOMPARE(clean.text(QStringLiteral("method")), QStringLiteral("auto"));  // 20261126 ZJH 没改
    }

    // 20261126 ZJH G2 斑点：打光从左到右 80 → 220 渐变，点比当地底色暗 50：自动分不对，“和周围比”仍是六个
    void blobGradientLocal() {
        BlobTool blob;
        const auto ramp = [](double dX, double) { return 80 + 140 * dX / 900; };
        QList<Dot> listDots;
        for (const Dot& dot : partDots(Pose2D{450, 290, 0})) {
            listDots.append({dot.dX, dot.dY, dot.dR, ramp(dot.dX, 0) - 50});
        }
        const ShotImages images{drawDots(listDots, ramp)};
        const ToolResult local = runTool(
            blob,
            blobParams(blob, "image", {{"method", JsonNode::string("local")}, {"localDiff", JsonNode::number(25)}}),
            images);
        QVERIFY2(local.ok(), qPrintable(local.strReason));
        QCOMPARE(valueOf(local, "count"), 6.0);
        QVERIFY(std::abs(valueOf(local, "maxArea") - M_PI * 100) < M_PI * 100 * 0.1);
        const ToolResult autoSplit = runTool(blob, blobParams(blob, QStringLiteral("image")), images);
        QVERIFY(valueOf(autoSplit, "count") != 6.0 || std::abs(valueOf(autoSplit, "maxArea") - M_PI * 100) > 50);
    }

    // 20261126 ZJH G2 斑点：跟随定位，件平移、转 −30° / 0 / +30°，个数、最大面积、宽高、中心（换回件坐标）都不变
    void blobFollowsLocator() {
        BlobTool blob;
        const ParamSet params = blobParams(blob, QStringLiteral("tool:5"));
        for (double dAngle : {-30.0, 0.0, 30.0}) {
            const Pose2D pose{450 + dAngle / 2, 290 - dAngle / 3, dAngle};
            const ShotImages images{drawDots(partDots(pose), flat(200))};
            const ToolResult result = runTool(blob, params, images, pose);
            QVERIFY2(result.ok(), qPrintable(result.strReason));
            QCOMPARE(valueOf(result, "count"), 6.0);
            QVERIFY(std::abs(valueOf(result, "maxArea") - M_PI * 100) < M_PI * 100 * 0.06);
            QVERIFY2(std::abs(valueOf(result, "maxWidth") - 20) <= 1.5,
                     qPrintable(QString::number(valueOf(result, "maxWidth"))));
            const QPointF ptLocal = imageToPose(pose, QPointF(valueOf(result, "maxX"), valueOf(result, "maxY")));
            QVERIFY2(std::hypot(ptLocal.x() - 60, ptLocal.y() - 30) < 0.3, qPrintable(QString::number(dAngle)));
        }
        // 20261126 ZJH 掩模跟着件转：转 30° 时区域坐标里的掩模照样盖住最大的点
        const Pose2D pose{455, 280, 30};
        ParamSet masked = params;
        masked.set(QStringLiteral("mask"), regionMaskParam({{QPointF(60, 30), 15, false}}));
        QCOMPARE(valueOf(runTool(blob, masked, ShotImages{drawDots(partDots(pose), flat(200))}, pose), "count"), 5.0);
    }

    // 20261126 ZJH G2 斑点：〔按这张定灰度〕改成固定灰度、找暗的 0 ~ 阈值；圆、圆环区域；出图 −105；参数不认识 −107
    void blobActionsAndShapes() {
        BlobTool blob;
        const ShotImages images{drawDots(partDots(Pose2D{450, 290, 0}), flat(200))};
        ParamSet params = blobParams(blob, QStringLiteral("image"));
        const ToolResult fixed = act(blob, QStringLiteral("fixGray"), params, images);
        QVERIFY2(fixed.ok(), qPrintable(fixed.strReason));
        QCOMPARE(params.text(QStringLiteral("method")), QStringLiteral("fixed"));
        QCOMPARE(params.number(QStringLiteral("grayLo")), 0.0);
        QVERIFY(params.number(QStringLiteral("grayHi")) > 40 && params.number(QStringLiteral("grayHi")) < 200);
        QCOMPARE(valueOf(fixed, "count"), 6.0);
        // 20261126 ZJH 圆：圆心 (510, 320) 半径 20，只盖住最大的点
        const ToolResult circle = runTool(blob,
                                          blobParams(blob, "image",
                                                     {{"region", JsonNode::string("circle")},
                                                      {"x", JsonNode::number(510)},
                                                      {"y", JsonNode::number(320)},
                                                      {"rOut", JsonNode::number(20)}}),
                                          images);
        QCOMPARE(valueOf(circle, "count"), 1.0);
        // 20261126 ZJH 圆环：圆心 (450, 290)，内 48 外 80：只盖住离中心 56.6、56.6、67.1 的三个点
        // （离中心 40 的在内圆里；85.4 的只擦进一条细边，面积不到最小面积）
        const ToolResult ring = runTool(
            blob,
            blobParams(
                blob, "image",
                {{"region", JsonNode::string("ring")}, {"rIn", JsonNode::number(48)}, {"rOut", JsonNode::number(80)}}),
            images);
        QCOMPARE(valueOf(ring, "count"), 3.0);
        // 20261126 ZJH 出图
        QCOMPARE(runTool(blob, blobParams(blob, "image", {{"x", JsonNode::number(20)}}), images).nStatus,
                 tool_status::s_nOutOfImage);
        // 20261126 ZJH 不认识的选项值、下限比上限大：说清哪一项
        const ToolResult bad =
            runTool(blob, blobParams(blob, "image", {{"method", JsonNode::string("magic")}}), images);
        QCOMPARE(bad.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(bad.strReason.contains(QStringLiteral("怎么分")), qPrintable(bad.strReason));
        const ToolResult swapped = runTool(blob,
                                           blobParams(blob, "image",
                                                      {{"method", JsonNode::string("fixed")},
                                                       {"grayLo", JsonNode::number(120)},
                                                       {"grayHi", JsonNode::number(20)}}),
                                           images);
        QVERIFY2(swapped.strReason.contains(QStringLiteral("下限")), qPrintable(swapped.strReason));
        // 20261126 ZJH 没图
        QCOMPARE(runTool(blob, params, {}).nStatus, tool_status::s_nNoImage);
    }

    // 20261126 ZJH G3 浓淡：件上一块左暗（50）右亮（200）各半的方块，区域正好盖住它：平均 125、标准差 75、
    // 最低 50、最高 200、亮暗像素各占一半；跟随转 −30° / 0 / +30° 都不变；缺省判定只判平均灰度和好件差
    void shadingKnownBlocks() {
        ShadingTool shading;
        const ParamSet params(JsonNode::object({{"frame", JsonNode::string("tool:5")},
                                                {"x", JsonNode::number(0)},
                                                {"y", JsonNode::number(0)},
                                                {"w", JsonNode::number(80)},
                                                {"h", JsonNode::number(60)}}),
                              shading.params());
        for (double dAngle : {-30.0, 0.0, 30.0}) {
            const Pose2D pose{450 + dAngle, 290, dAngle};
            // 20261126 ZJH 底色 120；件坐标里 u < 0 的一半 50、u ≥ 0 的一半 200（方块比区域大一圈，边上抗锯齿不进区域）
            const auto back = [&](double dX, double dY) {
                const QPointF ptLocal = imageToPose(pose, QPointF(dX, dY));
                if (std::abs(ptLocal.x()) > 60 || std::abs(ptLocal.y()) > 50) {
                    return 120.0;
                }
                return ptLocal.x() < 0 ? 50.0 : 200.0;
            };
            const ShotImages images{drawDots({}, back)};
            const ToolResult result = runTool(shading, params, images, pose);
            QVERIFY2(result.ok(), qPrintable(result.strReason));
            // 20261126 ZJH 中线上一列像素是混合灰度，转了角两边像素数也差一点：容差放到 3
            QVERIFY2(std::abs(valueOf(result, "mean") - 125) < 3, qPrintable(QString::number(valueOf(result, "mean"))));
            QVERIFY2(std::abs(valueOf(result, "std") - 75) < 3, qPrintable(QString::number(valueOf(result, "std"))));
            QVERIFY(std::abs(valueOf(result, "min") - 50) <= 1 && std::abs(valueOf(result, "max") - 200) <= 1);
            QVERIFY2(std::abs(valueOf(result, "brightRatio") - 50) < 3,
                     qPrintable(QString::number(valueOf(result, "brightRatio"))));
            QVERIFY(std::abs(valueOf(result, "darkRatio") - 50) < 3);
            QVERIFY(!itemOf(result, "diffGood"));  // 20261126 ZJH 没记好件不出
            QVERIFY(itemOf(result, "mean")->bJudgeByDefault && !itemOf(result, "std")->bJudgeByDefault);
        }
    }

    // 20261126 ZJH G3 浓淡：〔记下好件〕记进参数、和好件差是 0；图暗了 20 时差是 −20；区域出图 −105
    void shadingLearnGood() {
        ShadingTool shading;
        ParamSet params(JsonNode::object(), shading.params());
        const ShotImages good{drawDots({}, flat(150))};
        const ToolResult learned = act(shading, QStringLiteral("learnGood"), params, good);
        QVERIFY2(learned.ok(), qPrintable(learned.strReason));
        QVERIFY(std::abs(params.number(QStringLiteral("goodMean")) - 150) < 0.01);
        QVERIFY(std::abs(valueOf(learned, "diffGood")) < 0.01);
        QVERIFY(itemOf(learned, "diffGood")->bJudgeByDefault);
        const ToolResult darker = runTool(shading, params, ShotImages{drawDots({}, flat(130))});
        QVERIFY(std::abs(valueOf(darker, "diffGood") + 20) < 0.01);
        params.set(QStringLiteral("x"), JsonNode::number(30));
        QCOMPARE(runTool(shading, params, good).nStatus, tool_status::s_nOutOfImage);
        // 20261126 ZJH 出图时按钮不记
        const double dBefore = params.number(QStringLiteral("goodMean"));
        QVERIFY(!act(shading, QStringLiteral("learnGood"), params, ShotImages{drawDots({}, flat(90))}).ok());
        QCOMPARE(params.number(QStringLiteral("goodMean")), dBefore);
    }

    // 20261126 ZJH G4 几何运算接真工具：左半边一条横边（y = 150）、右半边一条 35° 的边，两个找线量出来，夹角 35°
    // （< 0.05°）、交点和解析解差 < 0.3 px（交点在图外 300 多像素，拟合角度的一点误差会放大）；两个找圆量圆心距
    void geometryOnRealTools() {
        const double dRad = 35 * M_PI / 180;
        const QPointF ptOn(650, 350);                       // 20261126 ZJH 斜边过这一点
        const QPointF ptN(std::sin(dRad), std::cos(dRad));  // 20261126 ZJH 斜边的法向（指向亮的一侧）
        const auto back = [&](double dX, double dY) {
            if (dX < 450) {
                return dY > 150 ? 200.0 : 40.0;  // 20261126 ZJH 横边：下面亮
            }
            return QPointF::dotProduct(QPointF(dX, dY) - ptOn, ptN) > 0 ? 200.0 : 40.0;
        };
        const ShotImages images{drawDots({}, back)};
        LineTool line;
        const ToolResult lineA = runTool(line,
                                         ParamSet(JsonNode::object({{"x", JsonNode::number(250)},
                                                                    {"y", JsonNode::number(150)},
                                                                    {"angle", JsonNode::number(90)},
                                                                    {"length", JsonNode::number(200)}}),
                                                  line.params()),
                                         images);
        const ToolResult lineB = runTool(line,
                                         ParamSet(JsonNode::object({{"x", JsonNode::number(650)},
                                                                    {"y", JsonNode::number(350)},
                                                                    {"angle", JsonNode::number(125)},
                                                                    {"length", JsonNode::number(160)}}),
                                                  line.params()),
                                         images);
        QVERIFY2(lineA.ok() && lineB.ok(), qPrintable(lineA.strReason + lineB.strReason));
        QList<ToolRun> listRuns;
        for (const auto& [nId, pResult] : {std::pair{2, &lineA}, std::pair{3, &lineB}}) {
            ToolRun run;
            run.nToolId = nId;
            run.strType = QStringLiteral("line");
            run.strName = QStringLiteral("找线%1").arg(nId);
            run.result = *pResult;
            listRuns.append(run);
        }
        GeometryTool geometry;
        const auto runOp = [&](const QString& strOp) {
            return runTool(geometry,
                           ParamSet(JsonNode::object({{"op", JsonNode::string(strOp)},
                                                      {"lineA", JsonNode::string("tool:2")},
                                                      {"lineB", JsonNode::string("tool:3")}}),
                                    geometry.params()),
                           images, {}, listRuns);
        };
        const ToolResult angle = runOp(QStringLiteral("angle"));
        QVERIFY2(std::abs(valueOf(angle, "angle") - 35) < 0.05, qPrintable(QString::number(valueOf(angle, "angle"))));
        const ToolResult cross = runOp(QStringLiteral("intersect"));
        const double dT = (ptOn.y() - 150) / std::sin(dRad);  // 20261126 ZJH 从 ptOn 沿斜边往右上走到 y = 150
        const QPointF ptExpect(ptOn.x() + dT * std::cos(dRad), 150);
        QVERIFY2(std::hypot(valueOf(cross, "x") - ptExpect.x(), valueOf(cross, "y") - ptExpect.y()) < 0.3,
                 qPrintable(QStringLiteral("%1,%2").arg(valueOf(cross, "x")).arg(valueOf(cross, "y"))));
        // 20261126 ZJH 两个孔：(250, 400) 半径 30、(330, 460) 半径 20，圆心距 100
        const ShotImages holes{drawDots({{250, 400, 30, 40}, {330, 460, 20, 40}}, flat(200))};
        CircleTool circle;
        QList<ToolRun> listHoles;
        for (const auto& [nId, dX, dY, dR] : {std::tuple{2, 250.0, 400.0, 30.0}, std::tuple{3, 330.0, 460.0, 20.0}}) {
            ToolRun run;
            run.nToolId = nId;
            run.strType = QStringLiteral("circle");
            run.strName = QStringLiteral("找圆%1").arg(nId);
            run.result = runTool(circle,
                                 ParamSet(JsonNode::object({{"cx", JsonNode::number(dX)},
                                                            {"cy", JsonNode::number(dY)},
                                                            {"rIn", JsonNode::number(dR - 8)},
                                                            {"rOut", JsonNode::number(dR + 8)}}),
                                          circle.params()),
                                 holes);
            QVERIFY2(run.result.ok(), qPrintable(run.result.strReason));
            listHoles.append(run);
        }
        const ToolResult c2c = runTool(geometry,
                                       ParamSet(JsonNode::object({{"op", JsonNode::string("c2c")},
                                                                  {"circleA", JsonNode::string("tool:2")},
                                                                  {"circleB", JsonNode::string("tool:3")}}),
                                                geometry.params()),
                                       holes, {}, listHoles);
        QVERIFY2(std::abs(valueOf(c2c, "distance") - 100) < 0.05,
                 qPrintable(QString::number(valueOf(c2c, "distance"))));
    }

    // 20261126 ZJH G7 点胶：一条横着的亮胶（y = 300，x 200 ~ 700，宽 12）：胶宽 12、偏位 ≈ 0、没断；
    // 挖掉 x 400 ~ 450 一段 → 断 1 处、最长断胶 ≈ 50；x 520 ~ 600 往下偏 5 → 最大偏位 ≈ 5；x 280 ~ 340 加宽到 20 →
    // 最大胶宽 ≈ 20，胶宽上限 15 时超限的几把画红；缺省判定判最小、最大胶宽、断胶处数、最大偏位
    void glueStraight() {
        GlueTool glue;
        const auto band = [](bool bGap, bool bShift, bool bWide) {
            return [=](double dX, double dY) {
                if (dX < 200 || dX > 700) {
                    return 60.0;
                }
                if (bGap && dX > 400 && dX < 450) {
                    return 60.0;  // 20261126 ZJH 断胶
                }
                const double dCenter = bShift && dX > 520 && dX < 600 ? 305.0 : 300.0;
                const double dHalf = bWide && dX > 280 && dX < 340 ? 10.0 : 6.0;
                return std::abs(dY - dCenter) <= dHalf ? 200.0 : 60.0;
            };
        };
        const auto params = [&](std::vector<JsonMember> listMore = {}) {
            ParamSet set(JsonNode::object(), glue.params());
            for (const JsonMember& member :
                 gluePathParams({{QPointF(200, 300), false}, {QPointF(700, 300), false}}, std::nullopt)) {
                set.set(member.first, member.second);
            }
            set.set(QStringLiteral("glueWidth"), JsonNode::number(12));
            for (const JsonMember& member : listMore) {
                set.set(member.first, member.second);
            }
            return set;
        };
        const ToolResult clean = runTool(glue, params(), ShotImages{drawDots({}, band(false, false, false))});
        QVERIFY2(clean.ok(), qPrintable(clean.strReason));
        QCOMPARE(valueOf(clean, "measured"), 25.0);  // 20261126 ZJH 500 / 20
        QVERIFY2(std::abs(valueOf(clean, "minWidth") - 12) < 0.3 && std::abs(valueOf(clean, "maxWidth") - 12) < 0.3,
                 qPrintable(QStringLiteral("%1 %2").arg(valueOf(clean, "minWidth")).arg(valueOf(clean, "maxWidth"))));
        QVERIFY(valueOf(clean, "maxOffset") < 0.3);
        QCOMPARE(valueOf(clean, "breakCount"), 0.0);
        for (const ItemValue& item : clean.listItems) {
            const bool bDefault = QStringList{"minWidth", "maxWidth", "breakCount", "maxOffset"}.contains(item.strKey);
            QVERIFY2(item.bJudgeByDefault == bDefault, qPrintable(item.strKey));
        }
        const ToolResult gap = runTool(glue, params(), ShotImages{drawDots({}, band(true, false, false))});
        QCOMPARE(valueOf(gap, "breakCount"), 1.0);
        QVERIFY2(valueOf(gap, "maxBreak") >= 40 && valueOf(gap, "maxBreak") <= 60,
                 qPrintable(QString::number(valueOf(gap, "maxBreak"))));
        int nRed = 0;
        for (const Graphic& graphic : gap.listGraphics) {
            nRed += graphic.bOk ? 0 : 1;
        }
        QVERIFY(nRed >= 2);  // 20261126 ZJH 断胶处画红叉
        // 20261126 ZJH 连续 3 把没量到才算断胶：50 像素只空 2 ~ 3 把
        QVERIFY(valueOf(runTool(glue, params({{"gapCount", JsonNode::number(4)}}),
                                ShotImages{drawDots({}, band(true, false, false))}),
                        "breakCount") == 0.0);
        const ToolResult shift = runTool(glue, params(), ShotImages{drawDots({}, band(false, true, false))});
        QVERIFY2(std::abs(valueOf(shift, "maxOffset") - 5) < 0.3,
                 qPrintable(QString::number(valueOf(shift, "maxOffset"))));
        const ToolResult wide = runTool(glue, params({{"widthHi", JsonNode::number(15)}}),
                                        ShotImages{drawDots({}, band(false, false, true))});
        QVERIFY2(std::abs(valueOf(wide, "maxWidth") - 20) < 0.3,
                 qPrintable(QString::number(valueOf(wide, "maxWidth"))));
        QVERIFY(valueOf(wide, "overCount") >= 2);
        bool bRedLine = false;
        for (const Graphic& graphic : wide.listGraphics) {
            bRedLine = bRedLine || (graphic.eKind == Graphic::Kind::Line && !graphic.bOk);
        }
        QVERIFY(bRedLine);
        // 20261126 ZJH 没示教胶路：−101，说怎么办
        const ToolResult untaught =
            runTool(glue, ParamSet(JsonNode::object(), glue.params()), ShotImages{drawDots({}, flat(60))});
        QCOMPARE(untaught.nStatus, tool_status::s_nNotTrained);
        QVERIFY2(untaught.strReason.contains(QStringLiteral("胶路")), qPrintable(untaught.strReason));
    }

    // 20261126 ZJH G7 点胶：一圈胶（圆心 (450, 290)、中线半径 100、宽 10），胶路用两个圆弧点示教成一圈：每把都量到、
    // 胶宽 ≈ 10、偏位 < 0.5；件转 −30° / 0 / +30°（跟随）结果不变；〔沿胶自动描〕描出一圈、胶宽 ≈ 10
    void glueRingAndTrace() {
        GlueTool glue;
        for (double dAngle : {-30.0, 0.0, 30.0}) {
            const Pose2D pose{450 + dAngle / 3, 290 - dAngle / 4, dAngle};
            const QPointF ptC = poseToImage(pose, QPointF(0, 0));
            // 20261126 ZJH 胶是圆环，件上另画一个小方块看得出转了
            const auto back = [&](double dX, double dY) {
                const double dR = std::hypot(dX - ptC.x(), dY - ptC.y());
                return std::abs(dR - 100) <= 5 ? 210.0 : 70.0;
            };
            const ShotImages images{drawDots({}, back)};
            ParamSet params(JsonNode::object(), glue.params());
            params.set(QStringLiteral("frame"), JsonNode::string(QStringLiteral("tool:5")));
            // 20261126 ZJH 件坐标里四个点：右、上（圆弧点）、左、下（圆弧点），闭合
            for (const JsonMember& member : gluePathParams({{QPointF(100, 0), false},
                                                            {QPointF(0, -100), true},
                                                            {QPointF(-100, 0), false},
                                                            {QPointF(0, 100), true}},
                                                           Pose2D{0, 0, 0})) {
                params.set(member.first, member.second);
            }
            params.set(QStringLiteral("closed"), JsonNode::boolean(true));
            params.set(QStringLiteral("glueWidth"), JsonNode::number(10));
            const ToolResult result = runTool(glue, params, images, pose);
            QVERIFY2(result.ok(), qPrintable(result.strReason));
            QCOMPARE(valueOf(result, "measured"), 31.0);  // 20261126 ZJH 周长 628 / 20 ≈ 31 把
            QCOMPARE(valueOf(result, "breakCount"), 0.0);
            QVERIFY2(
                std::abs(valueOf(result, "minWidth") - 10) < 0.4 && std::abs(valueOf(result, "maxWidth") - 10) < 0.4,
                qPrintable(QStringLiteral("%1 %2").arg(valueOf(result, "minWidth")).arg(valueOf(result, "maxWidth"))));
            QVERIFY2(valueOf(result, "maxOffset") < 0.5, qPrintable(QString::number(valueOf(result, "maxOffset"))));
        }
        // 20261126 ZJH 沿胶自动描：框住整圈
        const QPointF ptC(450, 290);
        const ShotImages ring{drawDots({}, [&](double dX, double dY) {
            return std::abs(std::hypot(dX - ptC.x(), dY - ptC.y()) - 100) <= 5 ? 210.0 : 70.0;
        })};
        ParamSet traced(JsonNode::object(), glue.params());
        traced.set(QStringLiteral("traceBox"), JsonNode::object({{"x", JsonNode::number(450)},
                                                                 {"y", JsonNode::number(290)},
                                                                 {"w", JsonNode::number(260)},
                                                                 {"h", JsonNode::number(260)}}));
        const ToolResult result = act(glue, QStringLiteral("autotrace"), traced, ring);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY(traced.boolean(QStringLiteral("closed")));
        QVERIFY2(std::abs(traced.number(QStringLiteral("glueWidth")) - 10) < 2,
                 qPrintable(QString::number(traced.number(QStringLiteral("glueWidth")))));
        QCOMPARE(valueOf(result, "breakCount"), 0.0);
        QVERIFY2(std::abs(valueOf(result, "minWidth") - 10) < 0.6 && std::abs(valueOf(result, "maxWidth") - 10) < 0.6,
                 qPrintable(QStringLiteral("%1 %2").arg(valueOf(result, "minWidth")).arg(valueOf(result, "maxWidth"))));
        // 20261126 ZJH 没框就按：说先框
        ParamSet noBox(JsonNode::object(), glue.params());
        const ToolResult noBoxResult = act(glue, QStringLiteral("autotrace"), noBox, ring);
        QVERIFY2(noBoxResult.strReason.contains(QStringLiteral("框")), qPrintable(noBoxResult.strReason));
    }

    // 20261126 ZJH 验收 2（docs/12 第 12 节）：一图多件（6 件、各转 ±8° 以内），执行器逐件跑——每件的斑点只看这一件的孔
    // （个数 1、中心在这件的孔上），几何运算算这一件定位点到孔心的距离 ≈ 60
    void multiPiecePerPiece() {
        ToolRegistry registry;
        QString strErr;
        QVERIFY(registerBuiltinTools(registry, strErr));
        SynthSeries s;
        s.part = *synthPreset(QStringLiteral("φ8 小件"));
        s.nPieces = 6;
        s.nSeed = 7;
        // 20261126 ZJH 训练图：都不转，在第 1 件上训练
        QList<SynthTruth> listTrain;
        const QList<SynthParams> listTrainPieces = synthSeriesMulti(s, 1);
        Frame frameTrain;
        frameTrain.nCameraId = 1;
        frameTrain.image = renderSynthMulti(listTrainPieces.front(), listTrainPieces, &listTrain);
        std::optional<Document> doc = createProject("多件斑点", "φ8 小件", {{"工位1", 1}}, strErr);
        QVERIFY2(doc, qPrintable(strErr));
        const int nShot = doc->project.listStations[0].listShots[0].nId;
        Shot* pShot = findShot(doc->project, nShot);
        pShot->strPieces = QStringLiteral("multi");
        pShot->multi.nMaxCount = 10;
        QVERIFY(setRecipeCalib(*doc, 1, 0.05, 0.05, strErr));  // 20261126 ZJH 一图多件要发毫米坐标，品种要有标定
        const int nShape = insertTool(*doc, nShot, pShot->listTools[0].nId, "shape", "轮廓匹配", strErr);
        const int nBlob = insertTool(*doc, nShot, nShape, "blob", "孔", strErr);
        const int nGeo = insertTool(*doc, nShot, nBlob, "geometry", "孔偏", strErr);
        ShapeTool shape;
        ParamSet shapeParams(
            JsonNode::object({{"box", JsonNode::object({{"x", JsonNode::number(listTrain[0].dCenterX)},
                                                        {"y", JsonNode::number(listTrain[0].dCenterY)},
                                                        {"w", JsonNode::number(330)},
                                                        {"h", JsonNode::number(220)}})},
                              {"origin", JsonNode::object({{"x", JsonNode::number(listTrain[0].dCenterX)},
                                                           {"y", JsonNode::number(listTrain[0].dCenterY)}})},
                              {"angleRange", JsonNode::number(60)},
                              {"minScore", JsonNode::number(0.5)}}),
            shape.params());
        QVERIFY(act(shape, QStringLiteral("train"), shapeParams, ShotImages{frameTrain}).ok());
        QVERIFY(setToolParams(*doc, 1, nShape, shapeParams.stored(), strErr));
        for (auto it = shapeParams.models().cbegin(); it != shapeParams.models().cend(); ++it) {
            QVERIFY(setToolModel(*doc, 1, nShape, it.key(), it.value(), strErr));
        }
        const QString strFrame = QStringLiteral("tool:%1").arg(nShape);
        QVERIFY(setToolParams(*doc, 1, nBlob,
                              JsonNode::object({{"frame", JsonNode::string(strFrame)},
                                                {"region", JsonNode::string("circle")},
                                                {"x", JsonNode::number(60)},
                                                {"y", JsonNode::number(0)},
                                                {"rOut", JsonNode::number(55)}}),
                              strErr));
        QVERIFY(setToolParams(*doc, 1, nGeo,
                              JsonNode::object({{"op", JsonNode::string("p2p")},
                                                {"pointA", JsonNode::string(strFrame)},
                                                {"pointB", JsonNode::string(QStringLiteral("tool:%1").arg(nBlob))}}),
                              strErr));
        // 20261126 ZJH 生产图：各件转 ±8° 以内
        s.dAngleRange = 8;
        const QList<SynthParams> listPieces = synthSeriesMulti(s, 5);
        QList<SynthTruth> listTruths;
        Frame frame;
        frame.nCameraId = 1;
        frame.image = renderSynthMulti(listPieces.front(), listPieces, &listTruths);
        ShotExecutor exec(registry);
        const ShotResult result = exec.run(*doc, 1, nShot, {frame}, Deadline(10000));
        QVERIFY2(result.listPieces.size() == 6, qPrintable(result.strReason));
        for (const PieceResult& piece : result.listPieces) {
            const ToolRun* pBlob = nullptr;
            const ToolRun* pGeo = nullptr;
            for (const ToolRun& run : piece.listTools) {
                pBlob = run.nToolId == nBlob ? &run : pBlob;
                pGeo = run.nToolId == nGeo ? &run : pGeo;
            }
            QVERIFY(pBlob && pGeo && piece.pose);
            QVERIFY2(pBlob->result.ok(), qPrintable(pBlob->result.strReason));
            QCOMPARE(valueOf(pBlob->result, "count"), 1.0);
            const QPointF ptHole = poseToImage(*piece.pose, QPointF(60, 0));
            QVERIFY2(std::hypot(valueOf(pBlob->result, "maxX") - ptHole.x(),
                                valueOf(pBlob->result, "maxY") - ptHole.y()) < 1.0,
                     qPrintable(QStringLiteral("件 %1").arg(piece.nIndex)));
            QVERIFY2(pGeo->result.ok(), qPrintable(pGeo->result.strReason));
            QVERIFY2(std::abs(valueOf(pGeo->result, "distance") - 60) < 1.0,
                     qPrintable(QString::number(valueOf(pGeo->result, "distance"))));
        }
    }

    // 20261126 ZJH G2：面积有标定时按 X、Y 比例相乘换成 mm²
    void areaToMm2() {
        QList<ItemValue> listItems{
            {QStringLiteral("maxArea"), 100, true, QStringLiteral("最大斑点面积"), QStringLiteral("px2")}};
        itemsToMm(listItems, Calib{0.01, 0.02});
        QVERIFY(std::abs(listItems[0].dValue - 0.02) < 1e-12);
        QCOMPARE(listItems[0].strUnit, QStringLiteral("mm²"));
    }
};

QTEST_GUILESS_MAIN(TstInspectTools)
#include "tst_inspect_tools.moc"
