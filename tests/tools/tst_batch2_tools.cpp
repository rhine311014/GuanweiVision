// 20261126 ZJH 第二批补的工具用例（都在自己画的已知内容的图上）：
// 边缘缺陷——直边上的缺口、毛刺（处数、最大偏差、最长一处），整圆上的缺口，干净的边没有缺陷，跟随定位，没取到边的算缺陷；
// 划痕——一条长的暗线量出条数和长度，短的按最短长度筛掉，亮暗选反了找不到；
// 模板比对——和好件一样没有缺陷，多一个点、少一个点各一处，允许错位、亮度对齐、掩模、跟随定位转了也对，没记好件、区域改了大小明确报；
// 字符核对——一样时相似度 100、偏位 0，整体挪了量得出偏了多少，缺一笔相似度和墨量都掉，印粗了墨量涨，变暗了不受影响；
// 清晰度——清楚的比糊的读数大，记下最清楚的后出百分数；
// 圆环展开——已知角度上的亮点落在展开图上该在的列、行，顺时针 / 逆时针、外圈 / 内圈在上，跟随定位时起始角跟着转；
// 执行器里它后面的工具用展开后的图、标上是在哪张图里量的，画到原图上的东西里没有它们；它后面的工具不跟它前面的定位
#include <HalconCpp.h>
#include <QtTest>
#include <cmath>

#include "../../06检测工具/tools/src/CompareTools.h"
#include "../../06检测工具/tools/src/FlawTools.h"
#include "../../06检测工具/tools/src/ImageTools.h"
#include "gw/core/Executor.h"
#include "gw/core/Follow.h"
#include "gw/core/ModelEdit.h"
#include "gw/core/Region.h"
#include "gw/core/ShotResult.h"
#include "gw/tools/Builtin.h"

using namespace gw;

namespace {

// 20261126 ZJH 跑一个工具
ToolResult runTool(ITool& tool, const ParamSet& params, const ShotImages& images, std::optional<Pose2D> pose = {}) {
    const Deadline deadline(5000);
    const QList<ToolRun> listEarlier;
    const ToolContext ctx{images, pose ? &*pose : nullptr, Calib{}, 1, deadline, listEarlier, 100, 1, {}, 1};
    return tool.run(ctx, params);
}

// 20261126 ZJH 按按钮
ToolResult act(ITool& tool, const QString& strKey, ParamSet& params, const ShotImages& images,
               std::optional<Pose2D> pose = {}) {
    const Deadline deadline(5000);
    const QList<ToolRun> listEarlier;
    const ToolContext ctx{images, pose ? &*pose : nullptr, Calib{}, 1, deadline, listEarlier, 100, 1};
    return tool.doAction(strKey, ctx, params, {});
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

// 20261126 ZJH 参数：在缺省值上改几项；同一个键给了两次时后给的算数
ParamSet paramsOf(const ITool& tool, std::vector<JsonMember> vecMembers) {
    ParamSet params(JsonNode::object(), tool.params());
    for (const JsonMember& member : vecMembers) {
        params.set(member.first, member.second);
    }
    return params;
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

// 20261126 ZJH 图上某个像素的灰度
int pixelOf(const Image& img, int nX, int nY) {
    return img.isNull() ? -1 : img.constScanLine(nY)[nX];
}

// 20261126 ZJH 画红了的图形有几个（缺陷标记）
int redCount(const ToolResult& result) {
    int nRed = 0;
    for (const Graphic& graphic : result.listGraphics) {
        nRed += graphic.bOk ? 0 : 1;
    }
    return nRed;
}

// 20261126 ZJH 一个亮件（暗底 40、件 200，位姿是件中心和角度，300 × 190），上边（件坐标 y = −95）上可以有：
// 缺口——件坐标 x 在 dNotchFrom ~ dNotchTo、往件里 dNotchDepth 深的一块是暗的；
// 毛刺——x 在 20 ~ 26、往件外凸出 dBurr 高的一块是亮的
Frame partWithEdgeFlaws(const Pose2D& pose, double dNotchFrom, double dNotchTo, double dNotchDepth, double dBurr) {
    return draw([=](double dX, double dY) {
        const QPointF pt = imageToPose(pose, QPointF(dX, dY));
        const bool bInside = std::abs(pt.x()) <= 150 && std::abs(pt.y()) <= 95;
        const bool bNotch = pt.x() >= dNotchFrom && pt.x() <= dNotchTo && pt.y() >= -95 && pt.y() <= -95 + dNotchDepth;
        const bool bBurr = pt.x() >= 20 && pt.x() <= 26 && pt.y() < -95 && pt.y() >= -95 - dBurr;
        return (bInside && !bNotch) || bBurr ? 200.0 : 40.0;
    });
}

// 20261126 ZJH 边缘缺陷查上边的参数：框中心在上边中点（件坐标 (0, −95)），卡尺朝上量（角度 90°），沿边 240，60 把卡尺
ParamSet topEdgeParams(const EdgeFlawTool& tool, const QString& strFrame, std::vector<JsonMember> vecMore = {}) {
    const bool bImage = strFrame == QStringLiteral("image");
    std::vector<JsonMember> vecMembers{
        {"frame", JsonNode::string(strFrame)},       {"x", JsonNode::number(bImage ? 450 : 0)},
        {"y", JsonNode::number(bImage ? 195 : -95)}, {"angle", JsonNode::number(90)},
        {"halfLen", JsonNode::number(30)},           {"width", JsonNode::number(240)},
        {"calipers", JsonNode::number(60)}};
    vecMembers.insert(vecMembers.end(), vecMore.begin(), vecMore.end());
    return paramsOf(tool, std::move(vecMembers));
}

// 20261126 ZJH 模板比对、字符核对用的图：亮底 200 上几个暗点（半径、位置在件坐标里），整体灰度乘 dGain
struct Dot {
    double dX, dY, dR;
};
Frame dotsFrame(const Pose2D& pose, const QList<Dot>& listDots, double dGain = 1.0) {
    return draw([=](double dX, double dY) {
        const QPointF pt = imageToPose(pose, QPointF(dX, dY));
        for (const Dot& dot : listDots) {
            if (std::hypot(pt.x() - dot.dX, pt.y() - dot.dY) <= dot.dR) {
                return 50.0 * dGain;
            }
        }
        return 200.0 * dGain;
    });
}
const QList<Dot> s_listGoodDots{{-60, -20, 10}, {0, 15, 12}, {55, -10, 8}};  // 20261126 ZJH 好件上的三个点

// 20261126 ZJH 印字：亮底 210 上几条暗的竖条（件坐标里：左边 x、宽、上 y、下 y），整体挪 (dShiftX, dShiftY)、灰度乘 dGain
struct Bar {
    double dLeft, dWidth, dTop, dBottom;
};
Frame printFrame(const QList<Bar>& listBars, double dShiftX = 0, double dShiftY = 0, double dGain = 1.0) {
    return draw([=](double dX, double dY) {
        const double dU = dX - 450 - dShiftX, dV = dY - 290 - dShiftY;
        for (const Bar& bar : listBars) {
            if (dU >= bar.dLeft && dU <= bar.dLeft + bar.dWidth && dV >= bar.dTop && dV <= bar.dBottom) {
                return 40.0 * dGain;
            }
        }
        return 210.0 * dGain;
    });
}
// 20261126 ZJH 好件的印字：五条不一样的竖条（像“1 I L”那样有宽有窄、有高有矮）
const QList<Bar> s_listGoodPrint{
    {-80, 8, -20, 20}, {-50, 14, -20, 20}, {-15, 6, -10, 20}, {15, 10, -20, 5}, {50, 18, -20, 20}};

// 20261126 ZJH 模板比对 / 字符核对的区域参数（矩形，图像坐标或跟随）
template <typename Tool>
ParamSet rectParams(const Tool& tool, const QString& strFrame, double dW, double dH,
                    std::vector<JsonMember> vecMore = {}) {
    const bool bImage = strFrame == QStringLiteral("image");
    std::vector<JsonMember> vecMembers{{"frame", JsonNode::string(strFrame)},
                                       {"x", JsonNode::number(bImage ? 450 : 0)},
                                       {"y", JsonNode::number(bImage ? 290 : 0)},
                                       {"w", JsonNode::number(dW)},
                                       {"h", JsonNode::number(dH)}};
    vecMembers.insert(vecMembers.end(), vecMore.begin(), vecMore.end());
    return paramsOf(tool, std::move(vecMembers));
}

// 20261126 ZJH 圆环展开用的图：暗底 60，圆心 (450, 290)、半径 dRadius 的圆上，在给的几个角度（0° 朝右、逆时针为正）各一个亮点
Frame ringDots(const QList<double>& listAnglesDeg, double dRadius = 70, const Pose2D& pose = {450, 290, 0}) {
    return draw([=](double dX, double dY) {
        for (const double dAngle : listAnglesDeg) {
            const double dRad = (dAngle + pose.dAngleDeg) * M_PI / 180;
            const QPointF ptDot(pose.dX + dRadius * std::cos(dRad), pose.dY - dRadius * std::sin(dRad));
            if (std::hypot(dX - ptDot.x(), dY - ptDot.y()) <= 4) {
                return 230.0;
            }
        }
        return 60.0;
    });
}

}  // namespace

class TstBatch2Tools : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void initTestCase() {
        QString strWhy;
        if (!toolsHaveHalcon() || !halconRuntimeOk(strWhy)) {
            QSKIP("本机没有 HALCON");
        }
    }

    // 20261126 ZJH 边缘缺陷（直边）：干净的边没有缺陷；一个 8 深 20 宽的缺口加一个 5 高的毛刺是两处，
    // 最大偏差约 8，最长一处约 20；缺陷点画红；给出拟合的边
    void edgeFlawLine() {
        EdgeFlawTool tool;
        const ParamSet params = topEdgeParams(tool, QStringLiteral("image"));
        const ToolResult clean = runTool(tool, params, ShotImages{partWithEdgeFlaws({450, 290, 0}, 0, 0, 0, 0)});
        QVERIFY2(clean.ok(), qPrintable(clean.strReason));
        QCOMPARE(valueOf(clean, "count"), 0.0);
        QVERIFY2(valueOf(clean, "maxDev") < 0.3, qPrintable(QString::number(valueOf(clean, "maxDev"))));
        QCOMPARE(valueOf(clean, "missing"), 0.0);
        QCOMPARE(redCount(clean), 0);
        QVERIFY(clean.geo.optLine);
        QVERIFY(std::abs(clean.geo.optLine->p1().y() - 195) < 0.3 && std::abs(clean.geo.optLine->p2().y() - 195) < 0.3);
        const ToolResult flawed = runTool(tool, params, ShotImages{partWithEdgeFlaws({450, 290, 0}, -10, 10, 8, 5)});
        QVERIFY2(flawed.ok(), qPrintable(flawed.strReason));
        QCOMPARE(valueOf(flawed, "count"), 2.0);
        QVERIFY2(std::abs(valueOf(flawed, "maxDev") - 8) < 1.0, qPrintable(QString::number(valueOf(flawed, "maxDev"))));
        QVERIFY2(std::abs(valueOf(flawed, "maxLen") - 20) <= 8, qPrintable(QString::number(valueOf(flawed, "maxLen"))));
        QVERIFY(valueOf(flawed, "totalLen") > valueOf(flawed, "maxLen"));
        QVERIFY(redCount(flawed) >= 5);
        // 20261126 ZJH 容差放到 10：缺口（8）、毛刺（5）都不算了
        const ToolResult loose =
            runTool(tool, topEdgeParams(tool, QStringLiteral("image"), {{"tol", JsonNode::number(10)}}),
                    ShotImages{partWithEdgeFlaws({450, 290, 0}, -10, 10, 8, 5)});
        QCOMPARE(valueOf(loose, "count"), 0.0);
        // 20261126 ZJH 「连着几把才算」填 3：毛刺只有 6 宽（一两把卡尺），不算；缺口还算
        const ToolResult minRun =
            runTool(tool, topEdgeParams(tool, QStringLiteral("image"), {{"minRun", JsonNode::number(3)}}),
                    ShotImages{partWithEdgeFlaws({450, 290, 0}, -10, 10, 8, 5)});
        QCOMPARE(valueOf(minRun, "count"), 1.0);
    }

    // 20261126 ZJH 边缘缺陷：缺口比卡尺还深（卡尺上没有边）——没取到边的卡尺也算缺陷；跟随定位，件转了结果不变；
    // 框在空地上报没找到，框出图报出图，平滑太大用「半长」报
    void edgeFlawMissingFollowFailures() {
        EdgeFlawTool tool;
        // 20261126 ZJH 缺口 60 深、30 宽：这一段卡尺（半长 30）上全是暗的
        const ToolResult deep = runTool(tool, topEdgeParams(tool, QStringLiteral("image")),
                                        ShotImages{partWithEdgeFlaws({450, 290, 0}, -15, 15, 60, 0)});
        QVERIFY2(deep.ok(), qPrintable(deep.strReason));
        QCOMPARE(valueOf(deep, "count"), 1.0);
        QVERIFY(valueOf(deep, "missing") >= 5);
        QVERIFY(std::abs(valueOf(deep, "maxLen") - 30) <= 10);
        const ParamSet follow = topEdgeParams(tool, QStringLiteral("tool:5"));
        for (const double dAngle : {-20.0, 20.0}) {
            const Pose2D pose{450 + dAngle / 2, 290 - dAngle / 4, dAngle};
            const ToolResult clean = runTool(tool, follow, ShotImages{partWithEdgeFlaws(pose, 0, 0, 0, 0)}, pose);
            QVERIFY2(clean.ok(), qPrintable(clean.strReason));
            QCOMPARE(valueOf(clean, "count"), 0.0);
            const ToolResult flawed = runTool(tool, follow, ShotImages{partWithEdgeFlaws(pose, -10, 10, 8, 0)}, pose);
            QCOMPARE(valueOf(flawed, "count"), 1.0);
            QVERIFY2(std::abs(valueOf(flawed, "maxDev") - 8) < 1.2,
                     qPrintable(QString::number(valueOf(flawed, "maxDev"))));
        }
        const ShotImages images{partWithEdgeFlaws({450, 290, 0}, 0, 0, 0, 0)};
        const ToolResult nothing =
            runTool(tool, topEdgeParams(tool, QStringLiteral("image"), {{"y", JsonNode::number(90)}}), images);
        QCOMPARE(nothing.nStatus, tool_status::s_nNotFound);
        const ToolResult outside =
            runTool(tool, topEdgeParams(tool, QStringLiteral("image"), {{"y", JsonNode::number(-200)}}), images);
        QCOMPARE(outside.nStatus, tool_status::s_nOutOfImage);
        const ToolResult bigSigma =
            runTool(tool, topEdgeParams(tool, QStringLiteral("image"), {{"sigma", JsonNode::number(20)}}), images);
        QVERIFY2(bigSigma.strReason.contains(QStringLiteral("半长")), qPrintable(bigSigma.strReason));
        QVERIFY(!runTool(tool, topEdgeParams(tool, QStringLiteral("image")), ShotImages{}).ok());
    }

    // 20261126 ZJH 边缘缺陷（整圆）：亮底上半径 60 的暗圆，干净的没有缺陷；右边（0°）±6° 里凹进去 5 个像素是一处；
    // 给出拟合的圆（半径约 60）
    void edgeFlawCircle() {
        EdgeFlawTool tool;
        const ParamSet params = paramsOf(tool, {{"edge", JsonNode::string("circle")},
                                                {"x", JsonNode::number(448)},
                                                {"y", JsonNode::number(292)},
                                                {"rIn", JsonNode::number(40)},
                                                {"rOut", JsonNode::number(80)},
                                                {"calipers", JsonNode::number(90)}});
        const auto disc = [](bool bNotch) {
            return draw([=](double dX, double dY) {
                const double dDist = std::hypot(dX - 450, dY - 290);
                const double dAngle = std::atan2(-(dY - 290), dX - 450) * 180 / M_PI;
                // 20261126 ZJH 缺口：0° 两边各 6° 里圆的边往里缩 5
                const double dRadius = bNotch && std::abs(dAngle) <= 6 ? 55 : 60;
                return dDist <= dRadius ? 40.0 : 200.0;
            });
        };
        const ToolResult clean = runTool(tool, params, ShotImages{disc(false)});
        QVERIFY2(clean.ok(), qPrintable(clean.strReason));
        QCOMPARE(valueOf(clean, "count"), 0.0);
        QVERIFY2(valueOf(clean, "maxDev") < 0.5, qPrintable(QString::number(valueOf(clean, "maxDev"))));
        QVERIFY(clean.geo.optCircle);
        QVERIFY(std::abs(clean.geo.optCircle->dRadius - 60) < 0.5);
        QVERIFY(QLineF(clean.geo.optCircle->ptCenter, QPointF(450, 290)).length() < 0.5);
        const ToolResult flawed = runTool(tool, params, ShotImages{disc(true)});
        QVERIFY2(flawed.ok(), qPrintable(flawed.strReason));
        // 20261126 ZJH 缺口正好跨着第一把卡尺（0°）：首尾相接算一处，不算成两处
        QCOMPARE(valueOf(flawed, "count"), 1.0);
        QVERIFY2(std::abs(valueOf(flawed, "maxDev") - 5) < 1.0, qPrintable(QString::number(valueOf(flawed, "maxDev"))));
        QVERIFY(redCount(flawed) >= 2);
        const ToolResult badRing = runTool(tool,
                                           paramsOf(tool, {{"edge", JsonNode::string("circle")},
                                                           {"rIn", JsonNode::number(50)},
                                                           {"rOut", JsonNode::number(50)}}),
                                           ShotImages{disc(false)});
        QCOMPARE(badRing.nStatus, tool_status::s_nCalcFailed);
    }

    // 20261126 ZJH 划痕：平底 150 上一条 3 宽的暗线（长约 215）和一条 12 长的短线：最短 20 时一条、长度对；
    // 最短 5 时两条；选亮划痕找不到；亮底上的亮线选亮划痕找得到
    void scratch() {
        ScratchTool tool;
        const auto lines = [](double dLine, double dBack) {
            return draw([=](double dX, double dY) {
                // 20261126 ZJH 点到线段的距离
                const auto distTo = [&](const QPointF& ptA, const QPointF& ptB) {
                    const QPointF ptAB = ptB - ptA, ptAP = QPointF(dX, dY) - ptA;
                    const double dT =
                        std::clamp(QPointF::dotProduct(ptAP, ptAB) / QPointF::dotProduct(ptAB, ptAB), 0.0, 1.0);
                    const QPointF ptD = ptAP - ptAB * dT;
                    return std::hypot(ptD.x(), ptD.y());
                };
                const bool bOnLine = distTo({350, 250}, {550, 330}) <= 1.5 || distTo({380, 340}, {392, 340}) <= 1.5;
                return bOnLine ? dLine : dBack;
            });
        };
        const ShotImages dark{lines(90, 150)};
        const auto params = [&](std::vector<JsonMember> vecMore) {
            std::vector<JsonMember> vecMembers{{"x", JsonNode::number(450)},
                                               {"y", JsonNode::number(290)},
                                               {"w", JsonNode::number(300)},
                                               {"h", JsonNode::number(200)}};
            vecMembers.insert(vecMembers.end(), vecMore.begin(), vecMore.end());
            return paramsOf(tool, std::move(vecMembers));
        };
        const ToolResult result = runTool(tool, params({}), dark);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QCOMPARE(valueOf(result, "count"), 1.0);
        QVERIFY2(std::abs(valueOf(result, "maxLen") - 215) < 20,
                 qPrintable(QString::number(valueOf(result, "maxLen"))));
        QCOMPARE(result.listGraphics.size(), 1);
        QCOMPARE(result.listGraphics.first().eKind, Graphic::Kind::Polyline);
        const ToolResult withShort = runTool(tool, params({{"minLen", JsonNode::number(5)}}), dark);
        QCOMPARE(valueOf(withShort, "count"), 2.0);
        QVERIFY(valueOf(withShort, "totalLen") > valueOf(withShort, "maxLen"));
        const ToolResult wrongKind = runTool(tool, params({{"what", JsonNode::string("light")}}), dark);
        QVERIFY2(wrongKind.ok(), qPrintable(wrongKind.strReason));
        QCOMPARE(valueOf(wrongKind, "count"), 0.0);
        const ToolResult light =
            runTool(tool, params({{"what", JsonNode::string("light")}}), ShotImages{lines(210, 150)});
        QCOMPARE(valueOf(light, "count"), 1.0);
        // 20261126 ZJH 对比度要求比划痕实际的（60）还高：不算
        QCOMPARE(valueOf(runTool(tool, params({{"contrast", JsonNode::number(120)}}), dark), "count"), 0.0);
        // 20261126 ZJH 干净的图：0 条，成功
        const ToolResult clean = runTool(tool, params({}), ShotImages{draw([](double, double) { return 150.0; })});
        QVERIFY2(clean.ok(), qPrintable(clean.strReason));
        QCOMPARE(valueOf(clean, "count"), 0.0);
        QVERIFY(!runTool(tool, params({}), ShotImages{}).ok());
        // 20261126 ZJH 评审改：「最宽」填到最小（1）也跑得成（平滑有下限）
        const ToolResult thin = runTool(tool, params({{"lineWidth", JsonNode::number(1)}}), dark);
        QVERIFY2(thin.ok(), qPrintable(thin.strReason));
    }

    // 20261126 ZJH 模板文件的打包、拆包：来回一致；乱数据、长度不对的拆不出来
    void templatePacking() {
        QByteArray baPixels(12 * 5, '\0');
        for (int i = 0; i < baPixels.size(); ++i) {
            baPixels[i] = static_cast<char>(i * 3);
        }
        const QByteArray baPacked = packTemplate(12, 5, reinterpret_cast<const uchar*>(baPixels.constData()));
        int nW = 0, nH = 0;
        QByteArray baBack;
        QVERIFY(unpackTemplate(baPacked, nW, nH, baBack));
        QCOMPARE(nW, 12);
        QCOMPARE(nH, 5);
        QCOMPARE(baBack, baPixels);
        QVERIFY(!unpackTemplate(QByteArray("not a template"), nW, nH, baBack));
        QVERIFY(!unpackTemplate(QByteArray(), nW, nH, baBack));
        QVERIFY(!unpackTemplate(qCompress(QByteArray(40, 'x')), nW, nH, baBack));
    }

    // 20261126 ZJH 模板比对：没记好件明确报；记下后和自己比没有缺陷；多一个暗点、少一个暗点各是一处，面积差不多是点的面积，
    // 缺陷轮廓画红、位置在多出来的点上
    void compareFindsDifferences() {
        CompareTool tool;
        ParamSet params = rectParams(tool, QStringLiteral("image"), 200, 120);
        const ShotImages good{dotsFrame({450, 290, 0}, s_listGoodDots)};
        const ToolResult notLearned = runTool(tool, params, good);
        QCOMPARE(notLearned.nStatus, tool_status::s_nNotTrained);
        QVERIFY2(notLearned.strReason.contains(QStringLiteral("记下好件")), qPrintable(notLearned.strReason));
        const ToolResult learned = act(tool, QStringLiteral("learnGood"), params, good);
        QVERIFY2(learned.ok(), qPrintable(learned.strReason));
        QVERIFY(!params.models().value(QStringLiteral("tpl")).isEmpty());
        QCOMPARE(valueOf(learned, "count"), 0.0);
        QCOMPARE(valueOf(learned, "area"), 0.0);
        // 20261126 ZJH 多一个半径 7 的暗点（面积约 154）在件坐标 (30, 35)
        QList<Dot> listExtra = s_listGoodDots;
        listExtra.append({30, 35, 7});
        const ToolResult extra = runTool(tool, params, ShotImages{dotsFrame({450, 290, 0}, listExtra)});
        QVERIFY2(extra.ok(), qPrintable(extra.strReason));
        QCOMPARE(valueOf(extra, "count"), 1.0);
        QVERIFY2(std::abs(valueOf(extra, "area") - M_PI * 49) < M_PI * 49 * 0.4,
                 qPrintable(QString::number(valueOf(extra, "area"))));
        QCOMPARE(valueOf(extra, "maxArea"), valueOf(extra, "area"));
        QCOMPARE(extra.listGraphics.size(), 1);
        QVERIFY(!extra.listGraphics.first().bOk);
        // 20261126 ZJH 轮廓的点都在多出来的那个点附近（图像坐标 (480, 325)）
        for (const QPointF& pt : extra.listGraphics.first().listPoints) {
            QVERIFY2(QLineF(pt, QPointF(480, 325)).length() < 10,
                     qPrintable(QStringLiteral("%1,%2").arg(pt.x()).arg(pt.y())));
        }
        // 20261126 ZJH 少了中间那个点
        const ToolResult missing =
            runTool(tool, params, ShotImages{dotsFrame({450, 290, 0}, {s_listGoodDots[0], s_listGoodDots[2]})});
        QCOMPARE(valueOf(missing, "count"), 1.0);
        QVERIFY(valueOf(missing, "area") > 250);
        // 20261126 ZJH 不认识的按钮；选项不认识
        ParamSet copy = params;
        QVERIFY(!act(tool, QStringLiteral("magic"), copy, good).ok());
        // 20261126 ZJH 区域改了大小：好件对不上了，明确说
        ParamSet resized = params;
        resized.set("w", JsonNode::number(180));
        const ToolResult sizeChanged = runTool(tool, resized, good);
        QCOMPARE(sizeChanged.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(sizeChanged.strReason.contains(QStringLiteral("大小改过了")), qPrintable(sizeChanged.strReason));
        // 20261126 ZJH 模板文件坏了
        ParamSet broken = params;
        broken.setModel(QStringLiteral("tpl"), QByteArray("junk"));
        QVERIFY2(runTool(tool, broken, good).strReason.contains(QStringLiteral("读不出来")), "坏文件");
    }

    // 20261126 ZJH 模板比对的几个开关：整体挪 1 个像素——允许错位 1 时没有缺陷、0 时有；整体暗两成——亮度对齐时没有缺陷、
    // 不对齐时一大片；多出来的点在掩模里不算；跟随定位，件转了 ±15° 和好件比照样没有缺陷、多一个点照样查得出
    void compareTolerances() {
        CompareTool tool;
        ParamSet params = rectParams(tool, QStringLiteral("image"), 200, 120, {{"minArea", JsonNode::number(5)}});
        const ShotImages good{dotsFrame({450, 290, 0}, s_listGoodDots)};
        QVERIFY(act(tool, QStringLiteral("learnGood"), params, good).ok());
        const ShotImages shifted{dotsFrame({451, 290, 0}, s_listGoodDots)};
        QCOMPARE(valueOf(runTool(tool, params, shifted), "count"), 0.0);
        ParamSet strict = params;
        strict.set("shift", JsonNode::number(0));
        QVERIFY(valueOf(runTool(tool, strict, shifted), "count") >= 1);
        const ShotImages dimmer{dotsFrame({450, 290, 0}, s_listGoodDots, 0.8)};
        QCOMPARE(valueOf(runTool(tool, params, dimmer), "count"), 0.0);
        ParamSet noEqualize = params;
        noEqualize.set("equalize", JsonNode::boolean(false));
        QVERIFY(valueOf(runTool(tool, noEqualize, dimmer), "area") > 10000);
        // 20261126 ZJH 掩模：区域坐标 (30, 35) 上涂一个半径 12 的圆，多出来的点正好在里面
        QList<Dot> listExtra = s_listGoodDots;
        listExtra.append({30, 35, 7});
        const ShotImages extra{dotsFrame({450, 290, 0}, listExtra)};
        QCOMPARE(valueOf(runTool(tool, params, extra), "count"), 1.0);
        ParamSet masked = params;
        masked.set("mask", regionMaskParam({{QPointF(30, 35), 12, false}}));
        QCOMPARE(valueOf(runTool(tool, masked, extra), "count"), 0.0);
        // 20261126 ZJH 跟随定位：在不转的件上记，转了的件上比
        ParamSet follow = rectParams(tool, QStringLiteral("tool:5"), 200, 120);
        const Pose2D poseLearn{450, 290, 0};
        QVERIFY(act(tool, QStringLiteral("learnGood"), follow, good, poseLearn).ok());
        for (const double dAngle : {-15.0, 15.0}) {
            const Pose2D pose{450 + dAngle, 290 - dAngle / 2, dAngle};
            const ToolResult same = runTool(tool, follow, ShotImages{dotsFrame(pose, s_listGoodDots)}, pose);
            QVERIFY2(same.ok(), qPrintable(same.strReason));
            QVERIFY2(valueOf(same, "count") == 0.0,
                     qPrintable(QStringLiteral("%1°：%2 处").arg(dAngle).arg(valueOf(same, "count"))));
            const ToolResult found = runTool(tool, follow, ShotImages{dotsFrame(pose, listExtra)}, pose);
            QCOMPARE(valueOf(found, "count"), 1.0);
            // 20261126 ZJH 轮廓画在转了以后那个点在图上的位置
            const QPointF ptExtra = poseToImage(pose, QPointF(30, 35));
            QVERIFY(QLineF(found.listGraphics.first().listPoints.first(), ptExtra).length() < 12);
        }
    }

    // 20261126 ZJH 字符核对：和好件一样——相似度 100、墨量 100、偏位 0；整体挪 (3, −2)——相似度还是高、量出偏位；
    // 「偏位找多远」填 0 时挪了相似度就掉；整体暗两成不受影响
    void printCheckSameAndShifted() {
        PrintCheckTool tool;
        ParamSet params = rectParams(tool, QStringLiteral("image"), 220, 70);
        const ShotImages good{printFrame(s_listGoodPrint)};
        QCOMPARE(runTool(tool, params, good).nStatus, tool_status::s_nNotTrained);
        const ToolResult learned = act(tool, QStringLiteral("learnGood"), params, good);
        QVERIFY2(learned.ok(), qPrintable(learned.strReason));
        QVERIFY(valueOf(learned, "quality") > 99.9);
        QVERIFY(std::abs(valueOf(learned, "ink") - 100) < 0.5);
        QCOMPARE(valueOf(learned, "shiftX"), 0.0);
        QCOMPARE(valueOf(learned, "shiftY"), 0.0);
        QVERIFY(learned.listGraphics.last().strText.contains(QStringLiteral("相似 100.0%")));
        const ShotImages shifted{printFrame(s_listGoodPrint, 3, -2)};
        const ToolResult moved = runTool(tool, params, shifted);
        QVERIFY2(moved.ok(), qPrintable(moved.strReason));
        QVERIFY2(valueOf(moved, "quality") > 99, qPrintable(QString::number(valueOf(moved, "quality"))));
        QCOMPARE(valueOf(moved, "shiftX"), 3.0);
        QCOMPARE(valueOf(moved, "shiftY"), -2.0);
        ParamSet noSearch = params;
        noSearch.set("shift", JsonNode::number(0));
        const ToolResult stuck = runTool(tool, noSearch, shifted);
        QVERIFY2(valueOf(stuck, "quality") < 90, qPrintable(QString::number(valueOf(stuck, "quality"))));
        QCOMPARE(valueOf(stuck, "shiftX"), 0.0);
        const ToolResult dimmer = runTool(tool, params, ShotImages{printFrame(s_listGoodPrint, 0, 0, 0.8)});
        QVERIFY2(valueOf(dimmer, "quality") > 99.5, qPrintable(QString::number(valueOf(dimmer, "quality"))));
        QVERIFY2(std::abs(valueOf(dimmer, "ink") - 100) < 5, qPrintable(QString::number(valueOf(dimmer, "ink"))));
    }

    // 20261126 ZJH 字符核对：缺一笔——相似度、墨量都掉；每条都印粗 4 个像素——墨量涨；一个字都没有——相似度 0；
    // 区域比「偏位找多远」小太多、区域改了大小都明确报
    void printCheckDefects() {
        PrintCheckTool tool;
        ParamSet params = rectParams(tool, QStringLiteral("image"), 220, 70);
        QVERIFY(act(tool, QStringLiteral("learnGood"), params, ShotImages{printFrame(s_listGoodPrint)}).ok());
        // 20261126 ZJH 少了最宽的那一条
        const ToolResult missing = runTool(tool, params, ShotImages{printFrame(s_listGoodPrint.mid(0, 4))});
        QVERIFY2(missing.ok(), qPrintable(missing.strReason));
        QVERIFY2(valueOf(missing, "quality") < 85, qPrintable(QString::number(valueOf(missing, "quality"))));
        QVERIFY2(valueOf(missing, "ink") < 80, qPrintable(QString::number(valueOf(missing, "ink"))));
        // 20261126 ZJH 每条两边各粗 2 个像素
        QList<Bar> listFat;
        for (const Bar& bar : s_listGoodPrint) {
            listFat.append({bar.dLeft - 2, bar.dWidth + 4, bar.dTop, bar.dBottom});
        }
        const ToolResult fat = runTool(tool, params, ShotImages{printFrame(listFat)});
        QVERIFY2(valueOf(fat, "ink") > 120, qPrintable(QString::number(valueOf(fat, "ink"))));
        QVERIFY(valueOf(fat, "quality") < 99);
        // 20261126 ZJH 一片空白
        const ToolResult blank = runTool(tool, params, ShotImages{printFrame({})});
        QVERIFY2(blank.ok(), qPrintable(blank.strReason));
        QCOMPARE(valueOf(blank, "quality"), 0.0);
        QVERIFY(valueOf(blank, "ink") < 5);
        ParamSet small = rectParams(tool, QStringLiteral("image"), 30, 20, {{"shift", JsonNode::number(10)}});
        QVERIFY(act(tool, QStringLiteral("learnGood"), small, ShotImages{printFrame(s_listGoodPrint)}).nStatus ==
                tool_status::s_nCalcFailed);
        ParamSet resized = params;
        resized.set("h", JsonNode::number(60));
        QVERIFY2(runTool(tool, resized, ShotImages{printFrame(s_listGoodPrint)})
                     .strReason.contains(QStringLiteral("大小改过了")),
                 "改了大小");
    }

    // 20261126 ZJH 清晰度：同一条边，清楚的（一步跳变）比糊的（20 个像素的缓坡）读数大得多；没记时只有读数；
    // 记下最清楚的后清楚的是 100%、糊的低很多；一片平的没法当基准
    void sharpness() {
        SharpnessTool tool;
        // 20261126 ZJH x = 450 处由 60 变到 200，过渡带宽 dBlur
        const auto edge = [](double dBlur) {
            return draw([=](double dX, double) {
                const double dT = dBlur <= 0 ? (dX >= 450 ? 1.0 : 0.0) : std::clamp((dX - 450) / dBlur + 0.5, 0.0, 1.0);
                return 60 + 140 * dT;
            });
        };
        ParamSet params = paramsOf(tool, {{"x", JsonNode::number(450)},
                                          {"y", JsonNode::number(290)},
                                          {"w", JsonNode::number(120)},
                                          {"h", JsonNode::number(100)}});
        const ShotImages sharp{edge(0)}, blurred{edge(20)};
        const ToolResult before = runTool(tool, params, sharp);
        QVERIFY2(before.ok(), qPrintable(before.strReason));
        QVERIFY(std::isnan(valueOf(before, "percent")));
        const double dSharp = valueOf(before, "score");
        const double dBlurred = valueOf(runTool(tool, params, blurred), "score");
        QVERIFY2(dSharp > 2 * dBlurred && dBlurred > 0,
                 qPrintable(QStringLiteral("%1 / %2").arg(dSharp).arg(dBlurred)));
        const ToolResult learned = act(tool, QStringLiteral("learnBest"), params, sharp);
        QVERIFY2(learned.ok(), qPrintable(learned.strReason));
        QVERIFY(std::abs(valueOf(learned, "percent") - 100) < 0.01);
        const ToolResult soft = runTool(tool, params, blurred);
        QVERIFY2(valueOf(soft, "percent") < 50, qPrintable(QString::number(valueOf(soft, "percent"))));
        // 20261126 ZJH 记过以后相对清晰度缺省判，读数不判
        for (const ItemValue& item : soft.listItems) {
            QCOMPARE(item.bJudgeByDefault, item.strKey == QStringLiteral("percent"));
        }
        ParamSet flat =
            paramsOf(tool, {{"x", JsonNode::number(200)}, {"y", JsonNode::number(290)}, {"w", JsonNode::number(100)}});
        const ToolResult flatLearn = act(tool, QStringLiteral("learnBest"), flat, sharp);
        QCOMPARE(flatLearn.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(flatLearn.strReason.contains(QStringLiteral("没有边缘")), qPrintable(flatLearn.strReason));
        QVERIFY(!act(tool, QStringLiteral("magic"), params, sharp).ok());
    }

    // 20261126 ZJH 圆环展开：半径 70 的圆上 90°（上）、0°（右）各一个亮点；圆环 60 ~ 80，从 180° 起顺时针展开一整圈：
    // 图宽 440（中间那一圈的周长）、高 20；上面的点在 1/4 处（列 110）、右边的点在 1/2 处（列 220），都在中间那一行；
    // 逆时针时上面的点到 3/4 处；点靠外圈时“外圈在上”在上半、“内圈在上”在下半
    void unwrapMapsAngles() {
        UnwrapTool tool;
        const ShotImages images{ringDots({90, 0})};
        const auto params = [&](std::vector<JsonMember> vecMore) {
            std::vector<JsonMember> vecMembers{{"cx", JsonNode::number(450)},
                                               {"cy", JsonNode::number(290)},
                                               {"rIn", JsonNode::number(60)},
                                               {"rOut", JsonNode::number(80)}};
            vecMembers.insert(vecMembers.end(), vecMore.begin(), vecMore.end());
            return paramsOf(tool, std::move(vecMembers));
        };
        const ToolResult result = runTool(tool, params({}), images);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY(result.optImage);
        QCOMPARE(result.optImage->width(), 440);
        QCOMPARE(result.optImage->height(), 20);
        QCOMPARE(valueOf(result, "width"), 440.0);
        QVERIFY(pixelOf(*result.optImage, 110, 10) > 180);
        QVERIFY(pixelOf(*result.optImage, 220, 10) > 180);
        QVERIFY(pixelOf(*result.optImage, 330, 10) < 90);
        QVERIFY(pixelOf(*result.optImage, 30, 10) < 90);
        // 20261126 ZJH 逆时针：从 180° 往下走，右边的点（0°）还在 1/2 处，上面的点（90°）到 3/4 处
        const ToolResult ccw = runTool(tool, params({{"dir", JsonNode::string("ccw")}}), images);
        QVERIFY(pixelOf(*ccw.optImage, 330, 10) > 180);
        QVERIFY(pixelOf(*ccw.optImage, 220, 10) > 180);
        QVERIFY(pixelOf(*ccw.optImage, 110, 10) < 90);
        // 20261126 ZJH 只展开上面半圈（180° 顺时针到 0°）：宽 220，上面的点在正中
        const ToolResult half = runTool(tool, params({{"span", JsonNode::number(180)}}), images);
        QCOMPARE(half.optImage->width(), 220);
        QVERIFY(pixelOf(*half.optImage, 110, 10) > 180);
        // 20261126 ZJH 点在半径 76（靠外圈）：外圈在上时在第 4 行附近，内圈在上时在第 15 行附近
        const ShotImages outerDot{ringDots({90}, 76)};
        const ToolResult outerTop = runTool(tool, params({}), outerDot);
        QVERIFY(pixelOf(*outerTop.optImage, 110, 4) > 180 && pixelOf(*outerTop.optImage, 110, 16) < 90);
        const ToolResult innerTop = runTool(tool, params({{"top", JsonNode::string("inner")}}), outerDot);
        QVERIFY(pixelOf(*innerTop.optImage, 110, 15) > 180 && pixelOf(*innerTop.optImage, 110, 3) < 90);
        // 20261126 ZJH 跟随定位：件转了 30°，起始角跟着转，件上“上面”的那个点还在 1/4 处
        const Pose2D pose{440, 300, 30};
        const ToolResult followed = runTool(tool,
                                            paramsOf(tool, {{"frame", JsonNode::string("tool:5")},
                                                            {"cx", JsonNode::number(0)},
                                                            {"cy", JsonNode::number(0)},
                                                            {"rIn", JsonNode::number(60)},
                                                            {"rOut", JsonNode::number(80)}}),
                                            ShotImages{ringDots({90, 0}, 70, pose)}, pose);
        QVERIFY2(followed.ok(), qPrintable(followed.strReason));
        QVERIFY(pixelOf(*followed.optImage, 110, 10) > 180);
        QVERIFY(pixelOf(*followed.optImage, 220, 10) > 180);
        // 20261126 ZJH 圆环出图、内外圈不对、没图
        QCOMPARE(runTool(tool, params({{"cx", JsonNode::number(850)}}), images).nStatus, tool_status::s_nOutOfImage);
        QCOMPARE(runTool(tool, params({{"rIn", JsonNode::number(80)}}), images).nStatus, tool_status::s_nCalcFailed);
        QCOMPARE(runTool(tool, params({}), ShotImages{}).nStatus, tool_status::s_nNoImage);
    }

    // 20261126 ZJH 评审改：件转了 90°、180° 时摆正裁出来的块和好件对得上、不错开一个像素——
    // 字符核对量出来的偏位是 0、相似度还是高；模板比对「允许错位」填 0 也没有缺陷以外的大片差异
    void patchAlignedAtRightAngles() {
        PrintCheckTool print;
        ParamSet printParams = rectParams(print, QStringLiteral("tool:5"), 220, 70);
        const Pose2D poseLearn{450, 290, 0};
        QVERIFY(act(print, QStringLiteral("learnGood"), printParams, ShotImages{dotsFrame(poseLearn, s_listGoodDots)},
                    poseLearn)
                    .ok());
        for (const double dAngle : {90.0, 180.0, -90.0}) {
            const Pose2D pose{452, 288, dAngle};
            const ToolResult result = runTool(print, printParams, ShotImages{dotsFrame(pose, s_listGoodDots)}, pose);
            QVERIFY2(result.ok(), qPrintable(result.strReason));
            const QString strCase = QStringLiteral("%1°：偏位 (%2, %3)，相似度 %4")
                                        .arg(dAngle)
                                        .arg(valueOf(result, "shiftX"))
                                        .arg(valueOf(result, "shiftY"))
                                        .arg(valueOf(result, "quality"));
            QVERIFY2(valueOf(result, "shiftX") == 0.0 && valueOf(result, "shiftY") == 0.0, qPrintable(strCase));
            QVERIFY2(valueOf(result, "quality") > 99, qPrintable(strCase));
        }
    }

    // 20261126 ZJH 评审改：字符核对在一片平的地方不让记好件；掩模把要比的地方全涂掉了明确报；
    // 区域很大、偏位又找得远时明确报太费时间；记下后和自己比墨量正好 100
    void printCheckGuards() {
        PrintCheckTool tool;
        ParamSet flat = rectParams(tool, QStringLiteral("image"), 220, 70,
                                   {{"x", JsonNode::number(150)}, {"y", JsonNode::number(80)}});
        const ShotImages images{printFrame(s_listGoodPrint)};
        const ToolResult flatLearn = act(tool, QStringLiteral("learnGood"), flat, images);
        QCOMPARE(flatLearn.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(flatLearn.strReason.contains(QStringLiteral("没有字")), qPrintable(flatLearn.strReason));
        QVERIFY(flat.models().value(QStringLiteral("tpl")).isEmpty());
        ParamSet params = rectParams(tool, QStringLiteral("image"), 220, 70);
        const ToolResult learned = act(tool, QStringLiteral("learnGood"), params, images);
        QVERIFY2(learned.ok(), qPrintable(learned.strReason));
        QCOMPARE(valueOf(learned, "ink"), 100.0);
        // 20261126 ZJH 掩模：一个半径 200 的圆把整个区域都涂掉——区域转 HALCON 时就报了
        ParamSet masked = params;
        masked.set("mask", regionMaskParam({{QPointF(0, 0), 200, false}}));
        QVERIFY(!runTool(tool, masked, images).ok());
        // 20261126 ZJH 很大的区域配很远的偏位
        ParamSet huge = rectParams(tool, QStringLiteral("image"), 860, 560, {{"shift", JsonNode::number(15)}});
        const ToolResult hugeLearn = act(tool, QStringLiteral("learnGood"), huge, images);
        QCOMPARE(hugeLearn.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(hugeLearn.strReason.contains(QStringLiteral("太费时间")), qPrintable(hugeLearn.strReason));
    }

    // 20261126 ZJH 评审改：圆环展开的「从哪开始」跟着定位转，换跟随的定位时（重挂）要一起换算——
    // 原来不跟随（起始 180°）的圆环挂到一个转了 12° 的定位上，展开出来的图和原来一模一样
    void unwrapRebaseKeepsImage() {
        UnwrapTool tool;
        QCOMPARE(tool.frameKeys().strAngle, QStringLiteral("start"));
        const ShotImages images{ringDots({90, 0, 200})};
        const ParamSet before = paramsOf(tool, {{"cx", JsonNode::number(450)},
                                                {"cy", JsonNode::number(290)},
                                                {"rIn", JsonNode::number(60)},
                                                {"rOut", JsonNode::number(80)},
                                                {"start", JsonNode::number(180)}});
        const ToolResult resultBefore = runTool(tool, before, images);
        QVERIFY2(resultBefore.ok(), qPrintable(resultBefore.strReason));
        const Pose2D pose{430, 310, 12};
        const JsonNode rebased = rebaseGeometry(before.stored(), tool.frameKeys(), std::nullopt, pose, FrameRef{5});
        QVERIFY(std::abs(rebased.find("start")->toNumber() - 168) < 1e-9);
        const ToolResult resultAfter = runTool(tool, ParamSet(rebased, tool.params()), images, pose);
        QVERIFY2(resultAfter.ok(), qPrintable(resultAfter.strReason));
        // 20261126 ZJH 圆心来回换算有一点点浮点误差：逐像素比，差不超过 2 个灰度
        QCOMPARE(resultAfter.optImage->width(), resultBefore.optImage->width());
        int nDifferent = 0;
        for (int nY = 0; nY < resultBefore.optImage->height(); ++nY) {
            for (int nX = 0; nX < resultBefore.optImage->width(); ++nX) {
                nDifferent +=
                    std::abs(pixelOf(*resultAfter.optImage, nX, nY) - pixelOf(*resultBefore.optImage, nX, nY)) > 2 ? 1
                                                                                                                   : 0;
            }
        }
        QCOMPARE(nDifferent, 0);
    }

    // 20261126 ZJH 评审改：一图多件时圆环展开排在定位工具前面（件的坐标就成了展开图上的）：整拍明确报
    void multiPieceUnwrapBeforeLocator() {
        ToolRegistry registry;
        QString strErr;
        QVERIFY(registerBuiltinTools(registry, strErr));
        std::optional<Document> doc = createProject("多件展开", "φ8 小件", {{"工位1", 1}}, strErr);
        QVERIFY2(doc, qPrintable(strErr));
        const int nShot = doc->project.listStations[0].listShots[0].nId;
        Shot* pShot = findShot(doc->project, nShot);
        pShot->strPieces = QStringLiteral("multi");
        QVERIFY(setRecipeCalib(*doc, 1, 0.05, 0.05, strErr));
        const int nUnwrap = insertTool(*doc, nShot, pShot->listTools[0].nId, "unwrap", "圆环展开", strErr);
        const int nShape = insertTool(*doc, nShot, nUnwrap, "shape", "轮廓匹配", strErr);
        QVERIFY2(nShape > 0, qPrintable(strErr));
        ShotExecutor exec(registry);
        const ShotResult result = exec.run(*doc, 1, nShot, {ringDots({90, 0})}, Deadline(10000));
        QVERIFY(result.eVerdict != Verdict::Ok);
        QVERIFY2(result.strReason.contains(QStringLiteral("不能排在定位工具")), qPrintable(result.strReason));
    }

    // 20261126 ZJH 哪些工具交出处理后的图、哪些改了图的形状；一个工具是在哪张图里量的
    void imageSpaceRules() {
        QVERIFY(toolProducesImage(QStringLiteral("preprocess")) && toolProducesImage(QStringLiteral("unwrap")));
        QVERIFY(!toolProducesImage(QStringLiteral("caliper")));
        QVERIFY(toolReshapesImage(QStringLiteral("unwrap")) && !toolReshapesImage(QStringLiteral("preprocess")));
        const auto run = [](int nId, const QString& strType) {
            ToolRun runOne;
            runOne.nToolId = nId;
            runOne.strType = strType;
            return runOne;
        };
        QCOMPARE(imageSpaceAfter({}), 0);
        QCOMPARE(imageSpaceAfter({run(1, "source"), run(2, "preprocess"), run(3, "caliper")}), 0);
        QCOMPARE(imageSpaceAfter({run(1, "source"), run(2, "unwrap"), run(3, "preprocess"), run(4, "caliper")}), 2);
        // 20261126 ZJH 后面又来一个图像源：回到拍到的图
        QCOMPARE(imageSpaceAfter({run(1, "source"), run(2, "unwrap"), run(5, "source"), run(6, "caliper")}), 0);
        // 20261126 ZJH 评审改：前面那个工具的结果能不能给现在这个用——得是同一张图里量的
        ToolRun runBefore = run(3, "circle");
        ToolRun runInStrip = run(4, "caliper");
        runInStrip.nSpaceId = 2;
        QVERIFY(sameImageSpace(runBefore, {run(1, "source"), runBefore}));
        QVERIFY(!sameImageSpace(runBefore, {run(1, "source"), runBefore, run(2, "unwrap")}));
        QVERIFY(sameImageSpace(runInStrip, {run(1, "source"), run(2, "unwrap"), runInStrip}));
        // 20261126 ZJH 跟随：圆环展开自己还跟它前面的定位，它后面的工具不跟（是另一张图的坐标）；
        // 展开后的图上再加定位，后面的又跟这个新的
        Shot shot;
        shot.listTools = {{1, "source", "图像源"}, {2, "shape", "定位"},  {3, "unwrap", "圆环展开"},
                          {4, "caliper", "卡尺"},  {5, "shape", "定位2"}, {6, "caliper", "卡尺2"}};
        const auto isLocator = [](const ToolEntry& tool) { return tool.strType == QStringLiteral("shape"); };
        QCOMPARE(expectedFrame(shot, 3, isLocator).nLocatorId, 2);
        QCOMPARE(expectedFrame(shot, 4, isLocator).nLocatorId, 0);
        QCOMPARE(expectedFrame(shot, 6, isLocator).nLocatorId, 5);
    }

    // 20261126 ZJH 执行器里：圆环展开后面的浓淡检测量的是展开后的图（区域在展开图的坐标里，压在亮点上很亮），
    // 标着是在圆环展开那张图里量的；它前面的工具标 0。画到原图上的东西（生产画面、存图）里只有前面那个浓淡检测的字，
    // 没有后面那个的
    void executorUnwrapSpace() {
        ToolRegistry registry;
        QString strErr;
        QVERIFY(registerBuiltinTools(registry, strErr));
        std::optional<Document> doc = createProject("展开", "φ8 小件", {{"工位1", 1}}, strErr);
        QVERIFY2(doc, qPrintable(strErr));
        const int nShot = doc->project.listStations[0].listShots[0].nId;
        const int nSource = findShot(doc->project, nShot)->listTools[0].nId;
        const int nBefore = insertTool(*doc, nShot, nSource, "shading", "展开前", strErr);
        const int nUnwrap = insertTool(*doc, nShot, nBefore, "unwrap", "圆环展开", strErr);
        const int nAfter = insertTool(*doc, nShot, nUnwrap, "shading", "展开后", strErr);
        QVERIFY2(nAfter > 0, qPrintable(strErr));
        QVERIFY(setToolParams(*doc, 1, nBefore,
                              JsonNode::object({{"x", JsonNode::number(200)},
                                                {"y", JsonNode::number(100)},
                                                {"w", JsonNode::number(40)},
                                                {"h", JsonNode::number(40)}}),
                              strErr));
        QVERIFY(setToolParams(*doc, 1, nUnwrap,
                              JsonNode::object({{"cx", JsonNode::number(450)},
                                                {"cy", JsonNode::number(290)},
                                                {"rIn", JsonNode::number(60)},
                                                {"rOut", JsonNode::number(80)}}),
                              strErr));
        // 20261126 ZJH 展开图上亮点在 (110, 10)：区域 4 × 4 压在它上面
        QVERIFY(setToolParams(*doc, 1, nAfter,
                              JsonNode::object({{"x", JsonNode::number(110)},
                                                {"y", JsonNode::number(10)},
                                                {"w", JsonNode::number(4)},
                                                {"h", JsonNode::number(4)}}),
                              strErr));
        ShotExecutor exec(registry);
        const ShotResult result = exec.run(*doc, 1, nShot, {ringDots({90, 0})}, Deadline(10000));
        QCOMPARE(result.listPieces.size(), 1);
        const ToolRun* pBefore = nullptr;
        const ToolRun* pUnwrap = nullptr;
        const ToolRun* pAfter = nullptr;
        for (const ToolRun& run : result.listPieces[0].listTools) {
            pBefore = run.nToolId == nBefore ? &run : pBefore;
            pUnwrap = run.nToolId == nUnwrap ? &run : pUnwrap;
            pAfter = run.nToolId == nAfter ? &run : pAfter;
        }
        QVERIFY(pBefore && pUnwrap && pAfter);
        QVERIFY2(pUnwrap->result.ok(), qPrintable(pUnwrap->result.strReason));
        QVERIFY2(pAfter->result.ok(), qPrintable(pAfter->result.strReason));
        QVERIFY2(valueOf(pAfter->result, "mean") > 180, qPrintable(QString::number(valueOf(pAfter->result, "mean"))));
        QVERIFY(std::abs(valueOf(pBefore->result, "mean") - 60) < 1);
        QCOMPARE(pBefore->nSpaceId, 0);
        QCOMPARE(pUnwrap->nSpaceId, 0);
        QCOMPARE(pAfter->nSpaceId, nUnwrap);
        int nTextBefore = 0, nTextAfter = 0;
        for (const Graphic& graphic : resultGraphics(result)) {
            if (graphic.eKind == Graphic::Kind::Text) {
                nTextBefore += graphic.pt1 == QPointF(200, 100) ? 1 : 0;
                nTextAfter += graphic.pt1 == QPointF(110, 10) ? 1 : 0;
            }
        }
        QVERIFY(nTextBefore >= 1);
        QCOMPARE(nTextAfter, 0);
    }
};

QTEST_GUILESS_MAIN(TstBatch2Tools)
#include "tst_batch2_tools.moc"
