// 20261126 ZJH 找角点、找矩形、多边间距用例：在自己画的已知尺寸的图上（转过角度的亮矩形、一排亮条）逐项对：
// 找角点的角点坐标、夹角，框放歪一点、件转了、跟随定位都对，框里没有角时说清是哪条边；
// 找矩形的中心、角度、宽高，件偏了、转了、跟随定位、横竖标定比例不一样时按毫米算准，少一条边时说清是哪条；
// 多边间距的个数、宽度、间距（亮条、暗条、每条边、最窄最宽筛选、斜着量、跟随定位），一条都没有时说怎么办
#include <HalconCpp.h>
#include <QtTest>
#include <cmath>

#include "../../06检测工具/tools/src/FindTools.h"
#include "../../06检测工具/tools/src/PitchTool.h"
#include "gw/core/Follow.h"
#include "gw/tools/Builtin.h"

using namespace gw;

namespace {

// 20261126 ZJH 跑一个工具
ToolResult runTool(ITool& tool, const ParamSet& params, const ShotImages& images, std::optional<Pose2D> pose = {},
                   Calib calib = {}) {
    const Deadline deadline(5000);
    const QList<ToolRun> listEarlier;
    const ToolContext ctx{images, pose ? &*pose : nullptr, calib, 1, deadline, listEarlier, 100, 1, {}, 1};
    return tool.run(ctx, params);
}

// 20261126 ZJH 画图：每个像素 4×4 超采样，fnGray(x, y) 给那一点的灰度；返回相机 1 的一帧
Frame draw(const std::function<double(double, double)>& fnGray, int nWidth = 900, int nHeight = 580) {
    constexpr int s_nSub = 4;  // 20261126 ZJH 每像素 4×4 个子采样点
    Frame frame;
    frame.nCameraId = 1;
    frame.image = Image::create(nWidth, nHeight, PixelFormat::Mono8, [&](int, uchar* p, qsizetype nStride) {
        for (int y = 0; y < nHeight; ++y) {
            for (int x = 0; x < nWidth; ++x) {
                double dSum = 0;
                for (int sy = 0; sy < s_nSub; ++sy) {
                    for (int sx = 0; sx < s_nSub; ++sx) {
                        dSum += fnGray(x - 0.5 + (sx + 0.5) / s_nSub, y - 0.5 + (sy + 0.5) / s_nSub);
                    }
                }
                p[y * nStride + x] = static_cast<uchar>(std::clamp(std::lround(dSum / (s_nSub * s_nSub)), 0L, 255L));
            }
        }
    });
    return frame;
}

// 20261126 ZJH 一个转过角度的亮矩形（暗底 40、矩形 200）：位姿是矩形中心和角度，dW 沿位姿的 x、dH 沿位姿的 y
Frame drawRect(const Pose2D& pose, double dW, double dH, double dInside = 200, double dOutside = 40) {
    return draw([=](double dX, double dY) {
        const QPointF ptLocal = imageToPose(pose, QPointF(dX, dY));
        return std::abs(ptLocal.x()) <= dW / 2 && std::abs(ptLocal.y()) <= dH / 2 ? dInside : dOutside;
    });
}

// 20261126 ZJH 一排条：位姿的 x 方向排 nCount 条，每条宽 dWidth、中心相隔 dPitch、长 100，整排以位姿原点为中心
Frame drawStripes(const Pose2D& pose, int nCount, double dWidth, double dPitch, double dStripe = 210,
                  double dBack = 50) {
    return draw([=](double dX, double dY) {
        const QPointF ptLocal = imageToPose(pose, QPointF(dX, dY));
        if (std::abs(ptLocal.y()) > 50) {
            return dBack;
        }
        for (int i = 0; i < nCount; ++i) {
            const double dCenter = (i - (nCount - 1) / 2.0) * dPitch;
            if (std::abs(ptLocal.x() - dCenter) <= dWidth / 2) {
                return dStripe;
            }
        }
        return dBack;
    });
}

// 20261126 ZJH 参数：在缺省值上改几项
ParamSet paramsOf(const ITool& tool, std::vector<JsonMember> vecMembers) {
    return ParamSet(JsonNode::object(std::move(vecMembers)), tool.params());
}

// 20261126 ZJH 取一项的值；没有或没算出来返回 NaN
double valueOf(const ToolResult& result, const char* pKey) {
    for (const ItemValue& item : result.listItems) {
        if (item.strKey == QLatin1String(pKey)) {
            return item.bValid ? item.dValue : std::nan("");
        }
    }
    return std::nan("");
}

}  // namespace

class TstFindTools : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void initTestCase() {
        QString strWhy;
        if (!toolsHaveHalcon() || !halconRuntimeOk(strWhy)) {
            QSKIP("本机没有 HALCON");
        }
    }

    // 20261126 ZJH 找角点：正放的矩形（左上角 (300, 195)），框中心差几个像素也找得准；夹角 90°；给出角点和第一条边
    void cornerNominal() {
        CornerTool tool;
        const ShotImages images{drawRect({450, 290, 0}, 300, 190)};
        const ToolResult result =
            runTool(tool, paramsOf(tool, {{"x", JsonNode::number(306)}, {"y", JsonNode::number(189)}}), images);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY2(std::abs(valueOf(result, "x") - 300) < 0.3, qPrintable(QString::number(valueOf(result, "x"))));
        QVERIFY2(std::abs(valueOf(result, "y") - 195) < 0.3, qPrintable(QString::number(valueOf(result, "y"))));
        QVERIFY2(std::abs(valueOf(result, "angle") - 90) < 0.2, qPrintable(QString::number(valueOf(result, "angle"))));
        QVERIFY(valueOf(result, "points") >= 3);
        QVERIFY(result.geo.optPoint && result.geo.optLine);
        QVERIFY(QLineF(*result.geo.optPoint, QPointF(300, 195)).length() < 0.3);
        // 20261126 ZJH 第一条边沿箭头方向（朝右）量到的是竖着的左边：线上两点 x 都是 300
        QVERIFY(std::abs(result.geo.optLine->p1().x() - 300) < 0.3 &&
                std::abs(result.geo.optLine->p2().x() - 300) < 0.3);
        // 20261126 ZJH 图上：两条边各一段、角点一个十字
        QCOMPARE(result.listGraphics.size(), 3);
        QCOMPARE(result.listGraphics.last().eKind, Graphic::Kind::Cross);
    }

    // 20261126 ZJH 找角点：件转了 −20° / 12° / 35°，框跟着转或不转（差 12°）都找得到；四个角都试
    void cornerRotated() {
        CornerTool tool;
        for (const double dAngle : {-20.0, 12.0, 35.0}) {
            const Pose2D pose{450, 290, dAngle};
            const ShotImages images{drawRect(pose, 300, 190)};
            for (const QPointF& ptSign : {QPointF(-1, -1), QPointF(1, -1), QPointF(1, 1), QPointF(-1, 1)}) {
                const QPointF ptTrue = poseToImage(pose, QPointF(ptSign.x() * 150, ptSign.y() * 95));
                // 20261126 ZJH 框的角度：和件一样，或者少转 12°（只试 12° 那一张）
                for (const double dBoxAngle : {dAngle, dAngle == 12.0 ? 0.0 : dAngle}) {
                    const ToolResult result = runTool(tool,
                                                      paramsOf(tool, {{"x", JsonNode::number(ptTrue.x() + 3)},
                                                                      {"y", JsonNode::number(ptTrue.y() - 4)},
                                                                      {"angle", JsonNode::number(dBoxAngle)},
                                                                      {"halfLen", JsonNode::number(50)},
                                                                      {"width", JsonNode::number(100)}}),
                                                      images);
                    const QString strCase = QStringLiteral("件 %1° 框 %2° 角 (%3, %4)：%5")
                                                .arg(dAngle)
                                                .arg(dBoxAngle)
                                                .arg(ptSign.x())
                                                .arg(ptSign.y())
                                                .arg(result.strReason);
                    QVERIFY2(result.ok(), qPrintable(strCase));
                    const double dErr =
                        std::hypot(valueOf(result, "x") - ptTrue.x(), valueOf(result, "y") - ptTrue.y());
                    QVERIFY2(dErr < 0.5, qPrintable(strCase + QString::number(dErr)));
                    QVERIFY2(std::abs(valueOf(result, "angle") - 90) < 0.5, qPrintable(strCase));
                }
            }
        }
    }

    // 20261126 ZJH 找角点跟随定位：框存在定位坐标里，件平移加转动后角点换回件坐标不变
    void cornerFollowsLocator() {
        CornerTool tool;
        const ParamSet params = paramsOf(tool, {{"frame", JsonNode::string("tool:5")},
                                                {"x", JsonNode::number(-150)},
                                                {"y", JsonNode::number(-95)},
                                                {"halfLen", JsonNode::number(50)},
                                                {"width", JsonNode::number(100)}});
        for (const double dAngle : {-30.0, 0.0, 30.0}) {
            const Pose2D pose{450 + dAngle / 2, 290 - dAngle / 3, dAngle};
            const ShotImages images{drawRect(pose, 300, 190)};
            const ToolResult result = runTool(tool, params, images, pose);
            QVERIFY2(result.ok(), qPrintable(result.strReason));
            const QPointF ptLocal = imageToPose(pose, QPointF(valueOf(result, "x"), valueOf(result, "y")));
            QVERIFY2(std::hypot(ptLocal.x() + 150, ptLocal.y() + 95) < 0.5, qPrintable(QString::number(dAngle)));
        }
    }

    // 20261126 ZJH 找角点失败：框里只有一条边（放在边的中间）说清是哪条边没找到；极性反了找不到；选项不认识
    void cornerFailures() {
        CornerTool tool;
        const ShotImages images{drawRect({450, 290, 0}, 300, 190)};
        // 20261126 ZJH 框放在左边的中间：竖边找得到（第一条），横边没有（第二条）
        const ToolResult oneEdge = runTool(tool,
                                           paramsOf(tool, {{"x", JsonNode::number(300)},
                                                           {"y", JsonNode::number(290)},
                                                           {"halfLen", JsonNode::number(30)},
                                                           {"width", JsonNode::number(60)}}),
                                           images);
        QVERIFY(!oneEdge.ok());
        QVERIFY2(oneEdge.strReason.startsWith(QStringLiteral("第二条边")), qPrintable(oneEdge.strReason));
        // 20261126 ZJH 框在件外面的空地上：第一条边就没有
        const ToolResult nothing =
            runTool(tool, paramsOf(tool, {{"x", JsonNode::number(120)}, {"y", JsonNode::number(100)}}), images);
        QVERIFY(!nothing.ok());
        QVERIFY2(nothing.strReason.startsWith(QStringLiteral("第一条边")), qPrintable(nothing.strReason));
        // 20261126 ZJH 极性选“由亮变暗”：左上角两条边沿量的方向都是由暗变亮，找不到
        const ToolResult wrongPolarity = runTool(tool,
                                                 paramsOf(tool, {{"x", JsonNode::number(300)},
                                                                 {"y", JsonNode::number(195)},
                                                                 {"polarity", JsonNode::string("dark")}}),
                                                 images);
        QVERIFY(!wrongPolarity.ok());
        const ToolResult rightPolarity = runTool(tool,
                                                 paramsOf(tool, {{"x", JsonNode::number(300)},
                                                                 {"y", JsonNode::number(195)},
                                                                 {"polarity", JsonNode::string("light")}}),
                                                 images);
        QVERIFY2(rightPolarity.ok(), qPrintable(rightPolarity.strReason));
        const ToolResult badChoice = runTool(tool, paramsOf(tool, {{"edgeSelect", JsonNode::string("magic")}}), images);
        QCOMPARE(badChoice.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(badChoice.strReason.contains(QStringLiteral("取哪条边")), qPrintable(badChoice.strReason));
        // 20261126 ZJH 框压在一个 10° 的尖楔上（两条边只夹 10°）：不拿远在框外的交点当角点，报不像一个角（或平行）
        const ShotImages wedge{draw([](double dX, double dY) {
            const double dHalf = (dX - 300) * std::tan(5 * M_PI / 180);  // 20261126 ZJH 楔在这一列的半高
            return dX > 300 && std::abs(dY - 290) <= dHalf ? 200.0 : 40.0;
        })};
        const ToolResult sharp = runTool(tool,
                                         paramsOf(tool, {{"x", JsonNode::number(420)},
                                                         {"y", JsonNode::number(290)},
                                                         {"angle", JsonNode::number(90)},
                                                         {"polarity", JsonNode::string("light")}}),
                                         wedge);
        QVERIFY(!sharp.ok());
        QVERIFY2(sharp.strReason.contains(QStringLiteral("不像一个角")) ||
                     sharp.strReason.contains(QStringLiteral("平行")) ||
                     sharp.strReason.contains(QStringLiteral("取到的边太少")),
                 qPrintable(sharp.strReason));
        // 20261126 ZJH 没图
        const ToolResult noImage = runTool(tool, paramsOf(tool, {}), ShotImages{});
        QVERIFY(!noImage.ok());
    }

    // 20261126 ZJH 找矩形：正放的 300 × 190，框套得大一点、偏几个像素；中心、角度、宽高都对；四个角连成一圈
    void rectangleNominal() {
        RectangleTool tool;
        const ShotImages images{drawRect({452, 288, 0}, 300, 190)};
        const ToolResult result = runTool(tool, paramsOf(tool, {}), images);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY2(std::abs(valueOf(result, "cx") - 452) < 0.3, qPrintable(QString::number(valueOf(result, "cx"))));
        QVERIFY2(std::abs(valueOf(result, "cy") - 288) < 0.3, qPrintable(QString::number(valueOf(result, "cy"))));
        QVERIFY2(std::abs(valueOf(result, "angle")) < 0.1, qPrintable(QString::number(valueOf(result, "angle"))));
        QVERIFY2(std::abs(valueOf(result, "width") - 300) < 0.4, qPrintable(QString::number(valueOf(result, "width"))));
        QVERIFY2(std::abs(valueOf(result, "height") - 190) < 0.4,
                 qPrintable(QString::number(valueOf(result, "height"))));
        QVERIFY(valueOf(result, "squareness") < 0.2);
        QCOMPARE(result.listGraphics.first().eKind, Graphic::Kind::Polyline);
        QCOMPARE(result.listGraphics.first().listPoints.size(), 5);
        QVERIFY(result.geo.optPoint && QLineF(*result.geo.optPoint, QPointF(452, 288)).length() < 0.3);
        // 20261126 ZJH 极性：外暗里亮 = 由暗变亮找得到，反过来找不到
        QVERIFY(runTool(tool, paramsOf(tool, {{"polarity", JsonNode::string("light")}}), images).ok());
        QVERIFY(!runTool(tool, paramsOf(tool, {{"polarity", JsonNode::string("dark")}}), images).ok());
    }

    // 20261126 ZJH 找矩形：件转了，框的角度差 3° 以内（找多远 30）照样找准；角度围着框的方向给，不在 ±90° 上跳
    void rectangleRotated() {
        RectangleTool tool;
        for (const double dAngle : {-25.0, 8.0, 88.0}) {
            const Pose2D pose{455, 285, dAngle};
            const ShotImages images{drawRect(pose, 260, 160)};
            const ToolResult result = runTool(tool,
                                              paramsOf(tool, {{"x", JsonNode::number(450)},
                                                              {"y", JsonNode::number(290)},
                                                              {"angle", JsonNode::number(dAngle + 3)},
                                                              {"halfLen", JsonNode::number(130)},
                                                              {"width", JsonNode::number(160)},
                                                              {"search", JsonNode::number(30)}}),
                                              images);
            QVERIFY2(result.ok(), qPrintable(QStringLiteral("%1°：%2").arg(dAngle).arg(result.strReason)));
            QVERIFY2(std::hypot(valueOf(result, "cx") - 455, valueOf(result, "cy") - 285) < 0.5,
                     qPrintable(QString::number(dAngle)));
            QVERIFY2(std::abs(valueOf(result, "angle") - dAngle) < 0.2,
                     qPrintable(QStringLiteral("%1° 量成 %2°").arg(dAngle).arg(valueOf(result, "angle"))));
            QVERIFY2(std::abs(valueOf(result, "width") - 260) < 0.6, qPrintable(QString::number(dAngle)));
            QVERIFY2(std::abs(valueOf(result, "height") - 160) < 0.6, qPrintable(QString::number(dAngle)));
        }
    }

    // 20261126 ZJH 找矩形跟随定位（框存在定位坐标里）；横竖标定比例不一样时宽高按平均比例换毫米正好是真的毫米数
    void rectangleFollowsAndCalib() {
        RectangleTool tool;
        const ParamSet params = paramsOf(tool, {{"frame", JsonNode::string("tool:5")},
                                                {"x", JsonNode::number(0)},
                                                {"y", JsonNode::number(0)},
                                                {"halfLen", JsonNode::number(150)},
                                                {"width", JsonNode::number(190)}});
        for (const double dAngle : {-30.0, 30.0}) {
            const Pose2D pose{450 + dAngle / 2, 290 - dAngle / 3, dAngle};
            const ShotImages images{drawRect(pose, 300, 190)};
            const ToolResult result = runTool(tool, params, images, pose);
            QVERIFY2(result.ok(), qPrintable(result.strReason));
            QVERIFY(std::hypot(valueOf(result, "cx") - pose.dX, valueOf(result, "cy") - pose.dY) < 0.5);
            QVERIFY(std::abs(valueOf(result, "angle") - dAngle) < 0.2);
            QVERIFY(std::abs(valueOf(result, "width") - 300) < 0.6);
        }
        // 20261126 ZJH 横 0.02、竖 0.04 mm/px：正放的 300 × 190 px 是 6 × 7.6 mm；输出的“px”乘平均比例 0.03 得毫米
        const ShotImages images{drawRect({450, 290, 0}, 300, 190)};
        const ToolResult calibrated = runTool(tool, paramsOf(tool, {}), images, {}, Calib{0.02, 0.04});
        QVERIFY2(calibrated.ok(), qPrintable(calibrated.strReason));
        QVERIFY2(std::abs(valueOf(calibrated, "width") * 0.03 - 6.0) < 0.02,
                 qPrintable(QString::number(valueOf(calibrated, "width") * 0.03)));
        QVERIFY2(std::abs(valueOf(calibrated, "height") * 0.03 - 7.6) < 0.02,
                 qPrintable(QString::number(valueOf(calibrated, "height") * 0.03)));
    }

    // 20261126 ZJH 找矩形失败：框比件大太多（边不在「找多远」里）说清是哪条边；框有一半在图外
    void rectangleFailures() {
        RectangleTool tool;
        const ShotImages images{drawRect({450, 290, 0}, 300, 190)};
        // 20261126 ZJH 框的箭头前头（右边）比件宽出 60：右边那条边不在带子里
        const ToolResult farSide =
            runTool(tool, paramsOf(tool, {{"x", JsonNode::number(480)}, {"halfLen", JsonNode::number(180)}}), images);
        QVERIFY(!farSide.ok());
        QVERIFY2(farSide.strReason.startsWith(QStringLiteral("箭头前头那条边")), qPrintable(farSide.strReason));
        const ToolResult outside = runTool(tool, paramsOf(tool, {{"x", JsonNode::number(880)}}), images);
        QVERIFY(!outside.ok());
        // 20261126 ZJH 评审改：框很小、「找多远」比框的半长还大：前后两条带子叠在一起找到同一条边，报没找到，
        // 不出一个“宽差不多是 0”的结果。框放在件的右边上（中心 x = 592），半长 20、找多远 40
        const ToolResult sameEdge = runTool(tool,
                                            paramsOf(tool, {{"x", JsonNode::number(592)},
                                                            {"halfLen", JsonNode::number(20)},
                                                            {"search", JsonNode::number(40)}}),
                                            images);
        QVERIFY(!sameEdge.ok());
        QVERIFY2(sameEdge.strReason.contains(QStringLiteral("同一条边")), qPrintable(sameEdge.strReason));
        // 20261126 ZJH 评审改：平滑太大用本工具的叫法报（「找多远」），不说找线的“卡尺半长”
        const ToolResult bigSigma =
            runTool(tool, paramsOf(tool, {{"sigma", JsonNode::number(5)}, {"search", JsonNode::number(8)}}), images);
        QCOMPARE(bigSigma.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(bigSigma.strReason.contains(QStringLiteral("找多远")) &&
                     !bigSigma.strReason.contains(QStringLiteral("卡尺半长")),
                 qPrintable(bigSigma.strReason));
        CornerTool corner;
        const ToolResult cornerSigma = runTool(
            corner, paramsOf(corner, {{"sigma", JsonNode::number(20)}, {"halfLen", JsonNode::number(30)}}), images);
        QCOMPARE(cornerSigma.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(cornerSigma.strReason.contains(QStringLiteral("半长")) &&
                     !cornerSigma.strReason.contains(QStringLiteral("卡尺半长")),
                 qPrintable(cornerSigma.strReason));
        const ToolResult badChoice = runTool(tool, paramsOf(tool, {{"polarity", JsonNode::string("magic")}}), images);
        QCOMPARE(badChoice.nStatus, tool_status::s_nCalcFailed);
    }

    // 20261126 ZJH 多边间距：6 条亮条（宽 10、间距 25）：个数、宽度、间距；读数条的曲线和采用的边；图上每条两道边加中心
    void pitchBrightStripes() {
        PitchTool tool;
        const ShotImages images{drawStripes({450, 290, 0}, 6, 10, 25)};
        const ToolResult result = runTool(tool, paramsOf(tool, {{"halfLen", JsonNode::number(120)}}), images);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QCOMPARE(valueOf(result, "count"), 6.0);
        for (const char* pKey : {"widthAvg", "widthMin", "widthMax"}) {
            QVERIFY2(std::abs(valueOf(result, pKey) - 10) < 0.3, pKey);
        }
        for (const char* pKey : {"pitchAvg", "pitchMin", "pitchMax"}) {
            QVERIFY2(std::abs(valueOf(result, pKey) - 25) < 0.3, pKey);
        }
        QVERIFY(!result.listProfile.isEmpty());
        QCOMPARE(result.listEdgeChosen.size(), 12);
        QCOMPARE(result.listGraphics.size(), 18);
        // 20261126 ZJH 几何结果：整排的中间
        QVERIFY(result.geo.optPoint && QLineF(*result.geo.optPoint, QPointF(450, 290)).length() < 0.5);
        // 20261126 ZJH 少一条、宽一条的不良：个数、最大宽度看得出来
        const ShotImages missing{draw([](double dX, double dY) {
            if (std::abs(dY - 290) > 50) {
                return 50.0;
            }
            for (const double dCenter : {387.5, 412.5, 462.5, 487.5, 512.5}) {
                if (std::abs(dX - dCenter) <= (dCenter == 487.5 ? 8 : 5)) {
                    return 210.0;
                }
            }
            return 50.0;
        })};
        const ToolResult bad = runTool(tool, paramsOf(tool, {{"halfLen", JsonNode::number(120)}}), missing);
        QVERIFY2(bad.ok(), qPrintable(bad.strReason));
        QCOMPARE(valueOf(bad, "count"), 5.0);
        QVERIFY(std::abs(valueOf(bad, "widthMax") - 16) < 0.4);
        QVERIFY(std::abs(valueOf(bad, "pitchMax") - 50) < 0.4);
    }

    // 20261126 ZJH 多边间距：暗条、每条边、最窄最宽筛选
    void pitchModes() {
        PitchTool tool;
        // 20261126 ZJH 亮底上的 5 条暗条（宽 8、间距 30）
        const ShotImages dark{drawStripes({450, 290, 0}, 5, 8, 30, 40, 200)};
        const ToolResult resultDark = runTool(
            tool, paramsOf(tool, {{"what", JsonNode::string("dark")}, {"halfLen", JsonNode::number(120)}}), dark);
        QVERIFY2(resultDark.ok(), qPrintable(resultDark.strReason));
        QCOMPARE(valueOf(resultDark, "count"), 5.0);
        QVERIFY(std::abs(valueOf(resultDark, "widthAvg") - 8) < 0.3);
        QVERIFY(std::abs(valueOf(resultDark, "pitchAvg") - 30) < 0.3);
        // 20261126 ZJH 同一张图按亮条找：暗条之间的 4 段亮的（宽 22）
        const ToolResult resultLight = runTool(tool, paramsOf(tool, {{"halfLen", JsonNode::number(75)}}), dark);
        QVERIFY2(resultLight.ok(), qPrintable(resultLight.strReason));
        QCOMPARE(valueOf(resultLight, "count"), 4.0);
        QVERIFY(std::abs(valueOf(resultLight, "widthAvg") - 22) < 0.3);
        // 20261126 ZJH 每条边：10 条边，宽度没有（没算出来），间距是相邻两条边的距离（8 和 22 交替）
        const ToolResult resultEdges = runTool(
            tool, paramsOf(tool, {{"what", JsonNode::string("edges")}, {"halfLen", JsonNode::number(120)}}), dark);
        QVERIFY2(resultEdges.ok(), qPrintable(resultEdges.strReason));
        QCOMPARE(valueOf(resultEdges, "count"), 10.0);
        QVERIFY(std::isnan(valueOf(resultEdges, "widthAvg")));
        QVERIFY(std::abs(valueOf(resultEdges, "pitchMin") - 8) < 0.3);
        QVERIFY(std::abs(valueOf(resultEdges, "pitchMax") - 22) < 0.3);
        // 20261126 ZJH 最宽 15：亮的 22 都不算 → 一条都没有，说配不成
        const ToolResult filtered = runTool(
            tool, paramsOf(tool, {{"halfLen", JsonNode::number(75)}, {"maxWidth", JsonNode::number(15)}}), dark);
        QCOMPARE(filtered.nStatus, tool_status::s_nNotFound);
        QVERIFY2(filtered.strReason.contains(QStringLiteral("配不成亮条")), qPrintable(filtered.strReason));
        // 20261126 ZJH 空地上：一条边都没有
        const ToolResult empty =
            runTool(tool, paramsOf(tool, {{"y", JsonNode::number(100)}, {"halfLen", JsonNode::number(120)}}), dark);
        QCOMPARE(empty.nStatus, tool_status::s_nNotFound);
        QVERIFY2(empty.strReason.contains(QStringLiteral("边强度")), qPrintable(empty.strReason));
        // 20261126 ZJH 卡尺出图
        const ToolResult outside = runTool(tool, paramsOf(tool, {{"x", JsonNode::number(850)}}), dark);
        QCOMPARE(outside.nStatus, tool_status::s_nOutOfImage);
    }

    // 20261126 ZJH 多边间距跟随定位：整排转 ±25°，卡尺跟着转，个数、宽度、间距不变；横竖标定不一样时斜着量也按毫米算准
    void pitchFollowsLocator() {
        PitchTool tool;
        const ParamSet params = paramsOf(tool, {{"frame", JsonNode::string("tool:5")},
                                                {"x", JsonNode::number(0)},
                                                {"y", JsonNode::number(0)},
                                                {"halfLen", JsonNode::number(120)}});
        for (const double dAngle : {-25.0, 25.0}) {
            const Pose2D pose{450 + dAngle / 2, 290 - dAngle / 3, dAngle};
            const ShotImages images{drawStripes(pose, 6, 10, 25)};
            const ToolResult result = runTool(tool, params, images, pose);
            QVERIFY2(result.ok(), qPrintable(result.strReason));
            QCOMPARE(valueOf(result, "count"), 6.0);
            QVERIFY2(std::abs(valueOf(result, "widthAvg") - 10) < 0.4, qPrintable(QString::number(dAngle)));
            QVERIFY2(std::abs(valueOf(result, "pitchAvg") - 25) < 0.4, qPrintable(QString::number(dAngle)));
        }
        // 20261126 ZJH 横 0.02、竖 0.04：竖着排的一排（卡尺朝上量，角度 90°），间距 25 px 是 1.0 mm
        const Pose2D poseUp{450, 290, 90};
        const ShotImages images{drawStripes(poseUp, 6, 10, 25)};
        const ToolResult result = runTool(tool, params, images, poseUp, Calib{0.02, 0.04});
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY2(std::abs(valueOf(result, "pitchAvg") * 0.03 - 1.0) < 0.02,
                 qPrintable(QString::number(valueOf(result, "pitchAvg") * 0.03)));
    }
};

QTEST_GUILESS_MAIN(TstFindTools)
#include "tst_find_tools.moc"
