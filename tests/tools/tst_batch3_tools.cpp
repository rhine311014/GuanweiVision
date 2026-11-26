// 20261127 ZJH 第三批补的工具用例（都在自己画的已知内容的图上，docs/16）：
// 极值点——一排高低不一的引脚里找出最高的那根的尖（位置、高度、高低差），找最近的得到的是件的上边，跟随定位转了也对，
//         极性选反了没找到，框有一部分出图明确报，给出点和过它横着的线；
// 找椭圆——已知中心、长短轴、角度的暗椭圆量得准，圆量出来长短轴一样，跟随定位，边上有一块脏的不带偏，
//         圆环太窄取不到边、圆环出图、极性选反都明确报，给出中心和长轴；
// 图像预处理取颜色通道——红、绿、蓝、色相、鲜艳程度各取出已知的值，交错存和分平面存的彩色图都行，灰度图上取颜色明确报
#include <HalconCpp.h>
#include <QElapsedTimer>
#include <QtTest>
#include <array>
#include <cmath>

#include "../../06检测工具/tools/src/EllipseTool.h"
#include "../../06检测工具/tools/src/ExtremeTool.h"
#include "../../06检测工具/tools/src/PreprocessTool.h"
#include "gw/core/Follow.h"
#include "gw/tools/Builtin.h"

using namespace gw;

namespace {

// 20261127 ZJH 跑一个工具
ToolResult runTool(ITool& tool, const ParamSet& params, const ShotImages& images, std::optional<Pose2D> pose = {}) {
    const Deadline deadline(5000);
    const QList<ToolRun> listEarlier;
    const ToolContext ctx{images, pose ? &*pose : nullptr, Calib{}, 1, deadline, listEarlier, 100, 1, {}, 1};
    return tool.run(ctx, params);
}

// 20261127 ZJH 画图：每个像素 4×4 超采样，fnGray(x, y) 给那一点的灰度；返回相机 1 的一帧
Frame draw(const std::function<double(double, double)>& fnGray, int nWidth = 900, int nHeight = 580) {
    constexpr int s_nSub = 4;  // 20261127 ZJH 每像素 4×4 个子采样点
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

// 20261127 ZJH 参数：在缺省值上改几项
ParamSet paramsOf(const ITool& tool, std::vector<JsonMember> vecMembers) {
    ParamSet params(JsonNode::object(), tool.params());
    for (const JsonMember& member : vecMembers) {
        params.set(member.first, member.second);
    }
    return params;
}

// 20261127 ZJH 取一项的值；没有或没算出来返回 NaN
double valueOf(const ToolResult& result, const char* pKey) {
    for (const ItemValue& item : result.listItems) {
        if (item.strKey == QLatin1String(pKey)) {
            return item.bValid ? item.dValue : std::nan("");
        }
    }
    return std::nan("");
}

// 20261127 ZJH 一排引脚（暗底 40、亮的 200；位姿是件上的原点和角度）：件坐标里 v ≥ 60 是件的本体，
// 五根 12 宽的引脚从本体往上伸，中心在 u = −120、−60、0、60、120，顶在 v = 10、−10、−40、0、20（中间那根最高）
Frame pinsFrame(const Pose2D& pose, const std::array<double, 5>& arrTops = {10, -10, -40, 0, 20}) {
    return draw([=](double dX, double dY) {
        const QPointF pt = imageToPose(pose, QPointF(dX, dY));
        if (pt.y() >= 60) {
            return 200.0;
        }
        for (size_t i = 0; i < 5; ++i) {
            if (std::abs(pt.x() - (-120.0 + 60.0 * static_cast<double>(i))) <= 6 && pt.y() >= arrTops[i]) {
                return 200.0;
            }
        }
        return 40.0;
    });
}

// 20261127 ZJH 极值点量这排引脚的参数：框中心在件坐标 (0, 10)，箭头朝上（90°），半长 80（框底边在 v = 90），横着 320 宽，
// 80 把卡尺。最高的尖在 v = −40，离框底边 130；件的上边 v = 60，离框底边 30
ParamSet pinParams(const ExtremeTool& tool, const QString& strFrame, std::vector<JsonMember> vecMore = {}) {
    const bool bImage = strFrame == QStringLiteral("image");
    std::vector<JsonMember> vecMembers{
        {"frame", JsonNode::string(strFrame)},      {"x", JsonNode::number(bImage ? 450 : 0)},
        {"y", JsonNode::number(bImage ? 300 : 10)}, {"angle", JsonNode::number(90)},
        {"halfLen", JsonNode::number(80)},          {"width", JsonNode::number(320)},
        {"calipers", JsonNode::number(80)},         {"caliperWidth", JsonNode::number(4)}};
    vecMembers.insert(vecMembers.end(), vecMore.begin(), vecMore.end());
    return paramsOf(tool, std::move(vecMembers));
}

// 20261127 ZJH 亮底 200 上一个暗（60）的椭圆：中心、长半轴、短半轴、长轴方向（度，逆时针为正）；
// bDirt 时椭圆右边压着一小块亮的脏东西（把那一段边盖掉）
Frame ellipseFrame(const QPointF& ptCenter, double dA, double dB, double dAngleDeg, bool bDirt = false) {
    const double dRad = dAngleDeg * M_PI / 180;
    const QPointF ptAxis(std::cos(dRad), -std::sin(dRad)), ptAcross(std::sin(dRad), std::cos(dRad));
    return draw([=](double dX, double dY) {
        const QPointF ptD = QPointF(dX, dY) - ptCenter;
        const double dU = QPointF::dotProduct(ptD, ptAxis), dV = QPointF::dotProduct(ptD, ptAcross);
        // 20261127 ZJH 脏东西：椭圆中心右边 50 ~ 75、上下 8 以内的一块，和底一样亮
        if (bDirt && ptD.x() >= 50 && ptD.x() <= 75 && std::abs(ptD.y()) <= 8) {
            return 200.0;
        }
        return (dU / dA) * (dU / dA) + (dV / dB) * (dV / dB) <= 1.0 ? 60.0 : 200.0;
    });
}

// 20261127 ZJH 一张彩色图（交错存或分平面存）：上半边左红 (220, 40, 40)、右绿 (40, 200, 40)；
// 下半边左蓝 (40, 40, 220)、右边差不多是灰的 (150, 150, 151)。宽 201：一行的字节数不是 4 的倍数
Frame colorFrame(bool bPlanar) {
    constexpr int s_nW = 201, s_nH = 100;
    Frame frame;
    frame.nCameraId = 1;
    frame.image = Image::create(s_nW, s_nH, bPlanar ? PixelFormat::Rgb8Planar : PixelFormat::Rgb8,
                                [&](int nPlane, uchar* p, qsizetype nStride) {
                                    const int arrLeft[3] = {220, 40, 40}, arrRight[3] = {40, 200, 40};
                                    const int arrBlue[3] = {40, 40, 220}, arrGrayish[3] = {150, 150, 151};
                                    for (int y = 0; y < s_nH; ++y) {
                                        for (int x = 0; x < s_nW; ++x) {
                                            const int* pRgb = y < s_nH / 2 ? (x < s_nW / 2 ? arrLeft : arrRight)
                                                                           : (x < s_nW / 2 ? arrBlue : arrGrayish);
                                            if (bPlanar) {
                                                p[y * nStride + x] = static_cast<uchar>(pRgb[nPlane]);
                                            } else {
                                                for (int c = 0; c < 3; ++c) {
                                                    p[y * nStride + x * 3 + c] = static_cast<uchar>(pRgb[c]);
                                                }
                                            }
                                        }
                                    }
                                });
    return frame;
}

}  // namespace

// 20261127 ZJH 第三批工具测试类
class TstBatch3Tools : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void initTestCase() {
        QString strWhy;
        if (!halconRuntimeOk(strWhy)) {
            QSKIP(qPrintable(QStringLiteral("本机 HALCON 用不了：") + strWhy));
        }
    }

    // 20261127 ZJH 极值点：参数都有悬停说明；缺省角度 0°（和别的斜框一样）；跟随键是 x、y、angle
    void extremeDecls() {
        ExtremeTool tool;
        for (const ParamDecl& decl : tool.params()) {
            QVERIFY2(!decl.strTip.isEmpty(), qPrintable(decl.strKey));
        }
        QCOMPARE(ParamSet(JsonNode::object(), tool.params()).number("angle"), 0.0);
        QCOMPARE(tool.frameKeys().strAngle, QStringLiteral("angle"));
        QCOMPARE(tool.items().first().strKey, QStringLiteral("height"));
    }

    // 20261127 ZJH 一排引脚里找最高的那根：尖在 (450, 250)，离框底边 130；各列的边点最远和最近差 100
    void extremeFindsTallestPin() {
        const Pose2D pose{450, 290, 0};
        const ShotImages images{pinsFrame(pose)};
        ExtremeTool tool;
        const ToolResult resFar = runTool(tool, pinParams(tool, "image"), images);
        QVERIFY2(resFar.ok(), qPrintable(resFar.strReason));
        QVERIFY2(std::abs(valueOf(resFar, "height") - 130) < 0.3,
                 qPrintable(QString::number(valueOf(resFar, "height"))));
        QVERIFY2(std::abs(valueOf(resFar, "y") - 250) < 0.3, qPrintable(QString::number(valueOf(resFar, "y"))));
        // 20261127 ZJH 尖是平的（12 宽）：极值点取平顶的正中间
        QVERIFY2(std::abs(valueOf(resFar, "x") - 450) <= 1.5, qPrintable(QString::number(valueOf(resFar, "x"))));
        QVERIFY2(std::abs(valueOf(resFar, "range") - 100) < 0.5, qPrintable(QString::number(valueOf(resFar, "range"))));
        QCOMPARE(valueOf(resFar, "points"), 80.0);  // 20261127 ZJH 每把卡尺都取得到边（引脚的尖或件的上边）
        // 20261127 ZJH 缺省判定：只判高度；位置、高低差、取到边的卡尺数不判（几根一样高时位置落在哪根说不准）
        for (const ItemValue& item : resFar.listItems) {
            QCOMPARE(item.bJudgeByDefault, item.strKey == QStringLiteral("height"));
        }
        // 20261127 ZJH 几何结果：点是那个尖；线过它、横着（和箭头垂直）
        QVERIFY(resFar.geo.optPoint && resFar.geo.optLine);
        QVERIFY(std::abs(resFar.geo.optPoint->y() - 250) < 0.3);
        QVERIFY(std::abs(resFar.geo.optLine->y1() - resFar.geo.optPoint->y()) < 0.01 &&
                std::abs(resFar.geo.optLine->y2() - resFar.geo.optPoint->y()) < 0.01);
        QVERIFY(std::abs(std::abs(resFar.geo.optLine->dx()) - 320) < 1e-6);
        QVERIFY(!resFar.listGraphics.isEmpty());
        // 20261127 ZJH 找最近的：每把取第一条边，最近的是没有引脚的那些列上件的上边（y = 350，离框底边 30）
        const ToolResult resNear =
            runTool(tool, pinParams(tool, "image", {{"which", JsonNode::string("near")}}), images);
        QVERIFY2(resNear.ok(), qPrintable(resNear.strReason));
        QVERIFY2(std::abs(valueOf(resNear, "height") - 30) < 0.3,
                 qPrintable(QString::number(valueOf(resNear, "height"))));
        QVERIFY(std::abs(valueOf(resNear, "y") - 350) < 0.3);
        // 20261127 ZJH 只框住左边两根（顶在 y = 300、280）：最高的是第二根
        const ToolResult two = runTool(
            tool, pinParams(tool, "image", {{"x", JsonNode::number(360)}, {"width", JsonNode::number(100)}}), images);
        QVERIFY2(two.ok(), qPrintable(two.strReason));
        QVERIFY2(std::abs(valueOf(two, "y") - 280) < 0.3, qPrintable(QString::number(valueOf(two, "y"))));
        QVERIFY2(std::abs(valueOf(two, "x") - 390) <= 1.5, qPrintable(QString::number(valueOf(two, "x"))));
    }

    // 20261127 ZJH 跟随定位：件挪了、转了 20°，框存在件坐标里，量出来的高度不变，尖的位置是件坐标 (0, −40) 换到图上
    void extremeFollowsLocator() {
        const Pose2D pose{470, 300, 20};
        const ShotImages images{pinsFrame(pose)};
        ExtremeTool tool;
        const ToolResult found = runTool(tool, pinParams(tool, "tool:1"), images, pose);
        QVERIFY2(found.ok(), qPrintable(found.strReason));
        QVERIFY2(std::abs(valueOf(found, "height") - 130) < 0.5, qPrintable(QString::number(valueOf(found, "height"))));
        const QPointF ptTip = poseToImage(pose, QPointF(0, -40));
        // 20261127 ZJH 尖是平的（12 宽）：极值点取平顶的正中间，转了以后也一样（评审改：原来容差正好是半个尖宽，没验住）
        const QPointF ptOff = imageToPose(pose, QPointF(valueOf(found, "x"), valueOf(found, "y"))) - QPointF(0, -40);
        QVERIFY2(std::abs(ptOff.y()) < 0.5 && std::abs(ptOff.x()) <= 2.0,
                 qPrintable(QStringLiteral("%1, %2 应在 %3, %4 附近")
                                .arg(valueOf(found, "x"))
                                .arg(valueOf(found, "y"))
                                .arg(ptTip.x())
                                .arg(ptTip.y())));
    }

    // 20261127 ZJH 评审补：要找最矮的一根、要看齐不齐，框底边得压在引脚上（不把件的本体框进去）。这样引脚之间的空当里
    // 一条边也没有、被跳过：最近的是最矮那根的顶（v = 20，离框底边 30），高低差是最高和最矮的差 60
    void extremeOnPinsOnly() {
        const ShotImages images{pinsFrame(Pose2D{450, 290, 0})};
        ExtremeTool tool;
        // 20261127 ZJH 框中心在 v = 0，半长 50：框底边在 v = 50，件的上边在 v = 60，没框进去
        const auto params = [&](const char* pWhich) {
            return pinParams(
                tool, "image",
                {{"y", JsonNode::number(290)}, {"halfLen", JsonNode::number(50)}, {"which", JsonNode::string(pWhich)}});
        };
        const ToolResult resFar = runTool(tool, params("far"), images);
        QVERIFY2(resFar.ok(), qPrintable(resFar.strReason));
        QVERIFY2(std::abs(valueOf(resFar, "height") - 90) < 0.3,
                 qPrintable(QString::number(valueOf(resFar, "height"))));
        QVERIFY2(std::abs(valueOf(resFar, "range") - 60) < 0.5, qPrintable(QString::number(valueOf(resFar, "range"))));
        // 20261127 ZJH 空当里的卡尺取不到边：取到边的卡尺比 80 把少得多（五根 12 宽的引脚，卡尺隔 4 一把）
        QVERIFY2(valueOf(resFar, "points") >= 15 && valueOf(resFar, "points") <= 30,
                 qPrintable(QString::number(valueOf(resFar, "points"))));
        const ToolResult resNear = runTool(tool, params("near"), images);
        QVERIFY2(resNear.ok(), qPrintable(resNear.strReason));
        QVERIFY2(std::abs(valueOf(resNear, "height") - 30) < 0.3,
                 qPrintable(QString::number(valueOf(resNear, "height"))));
        // 20261127 ZJH 最矮的是最右边那根（中心 x = 570，顶 y = 310）
        QVERIFY2(std::abs(valueOf(resNear, "x") - 570) <= 1.5, qPrintable(QString::number(valueOf(resNear, "x"))));
        QVERIFY(std::abs(valueOf(resNear, "y") - 310) < 0.3);
    }

    // 20261127 ZJH 评审补：两根一样高的引脚（中间隔着空当）：极值点落在其中一根的顶的正中间，不落在两根之间的空当里
    void extremeEqualPins() {
        const ShotImages images{pinsFrame(Pose2D{450, 290, 0}, {10, -40, -40, 0, 20})};
        ExtremeTool tool;
        const ToolResult found = runTool(tool, pinParams(tool, "image"), images);
        QVERIFY2(found.ok(), qPrintable(found.strReason));
        QVERIFY(std::abs(valueOf(found, "height") - 130) < 0.3);
        const double dX = valueOf(found, "x");
        QVERIFY2(std::abs(dX - 390) <= 1.5 || std::abs(dX - 450) <= 1.5, qPrintable(QString::number(dX)));
    }

    // 20261127 ZJH 评审补：一把卡尺上有好几条边时取哪条。两条横着的亮带（暗底 40、亮 200）：下面一条 v 在 20 ~ 40，
    // 整个框宽都有；上面一条 v 在 −30 ~ −10，只有中间 |u| ≤ 50 有。箭头朝上，框底边在 v = 60，沿箭头依次碰到：
    // 20（暗变亮）、40（亮变暗），中间那些卡尺还有 70（暗变亮）、90（亮变暗）
    void extremePicksEdgeByDirectionAndPolarity() {
        const ShotImages images{draw([](double dX, double dY) {
            const double dU = dX - 450, dV = dY - 290;
            const bool bLower = dV >= 20 && dV <= 40;
            const bool bUpper = dV >= -30 && dV <= -10 && std::abs(dU) <= 50;
            return bLower || bUpper ? 200.0 : 40.0;
        })};
        ExtremeTool tool;
        const auto heightOf = [&](const char* pWhich, const char* pPolarity) {
            const ToolResult found = runTool(tool,
                                             paramsOf(tool, {{"x", JsonNode::number(450)},
                                                             {"y", JsonNode::number(290)},
                                                             {"angle", JsonNode::number(90)},
                                                             {"halfLen", JsonNode::number(60)},
                                                             {"width", JsonNode::number(200)},
                                                             {"calipers", JsonNode::number(50)},
                                                             {"which", JsonNode::string(pWhich)},
                                                             {"polarity", JsonNode::string(pPolarity)}}),
                                             images);
            return found.ok() ? valueOf(found, "height") : std::nan("");
        };
        // 20261127 ZJH 最远的：每把取最后一条合乎极性的边，再挑最远的
        QVERIFY2(std::abs(heightOf("far", "any") - 90) < 0.3, qPrintable(QString::number(heightOf("far", "any"))));
        QVERIFY2(std::abs(heightOf("far", "light") - 70) < 0.3, qPrintable(QString::number(heightOf("far", "light"))));
        QVERIFY2(std::abs(heightOf("far", "dark") - 90) < 0.3, qPrintable(QString::number(heightOf("far", "dark"))));
        // 20261127 ZJH 最近的：每把取第一条合乎极性的边，再挑最近的
        QVERIFY2(std::abs(heightOf("near", "any") - 20) < 0.3, qPrintable(QString::number(heightOf("near", "any"))));
        QVERIFY2(std::abs(heightOf("near", "dark") - 40) < 0.3, qPrintable(QString::number(heightOf("near", "dark"))));
        QVERIFY2(std::abs(heightOf("near", "light") - 20) < 0.3,
                 qPrintable(QString::number(heightOf("near", "light"))));
    }

    // 20261127 ZJH 失败都说清：极性选反了一条边也取不到（−106）；框有一部分出图（−105，说了几把）；平滑太大；选项不认识
    void extremeFailures() {
        const ShotImages images{pinsFrame(Pose2D{450, 290, 0})};
        ExtremeTool tool;
        // 20261127 ZJH 箭头朝上从亮的件里往外量，边都是由亮变暗；只要由暗变亮的就一条也没有
        const ToolResult wrong =
            runTool(tool, pinParams(tool, "image", {{"polarity", JsonNode::string("light")}}), images);
        QCOMPARE(wrong.nStatus, tool_status::s_nNotFound);
        QVERIFY2(wrong.strReason.contains(QStringLiteral("一条边也没取到")), qPrintable(wrong.strReason));
        const ToolResult partly = runTool(tool, pinParams(tool, "image", {{"x", JsonNode::number(800)}}), images);
        QCOMPARE(partly.nStatus, tool_status::s_nOutOfImage);
        QVERIFY2(partly.strReason.contains(QStringLiteral("一部分")), qPrintable(partly.strReason));
        const ToolResult gone = runTool(tool, pinParams(tool, "image", {{"x", JsonNode::number(2000)}}), images);
        QCOMPARE(gone.nStatus, tool_status::s_nOutOfImage);
        QVERIFY2(!gone.strReason.contains(QStringLiteral("一部分")), qPrintable(gone.strReason));
        const ToolResult blurry = runTool(
            tool, pinParams(tool, "image", {{"sigma", JsonNode::number(25)}, {"halfLen", JsonNode::number(20)}}),
            images);
        QCOMPARE(blurry.nStatus, tool_status::s_nCalcFailed);
        const ToolResult badWhich =
            runTool(tool, pinParams(tool, "image", {{"which", JsonNode::string("top")}}), images);
        QCOMPARE(badWhich.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(badWhich.strReason.contains(QStringLiteral("找哪个点")), qPrintable(badWhich.strReason));
        // 20261127 ZJH 没图
        const ToolResult noImage = runTool(tool, pinParams(tool, "image"), ShotImages{});
        QCOMPARE(noImage.nStatus, tool_status::s_nNoImage);
    }

    // 20261127 ZJH 找椭圆：参数都有悬停说明；跟随键是 cx、cy，没有角度
    void ellipseDecls() {
        EllipseTool tool;
        for (const ParamDecl& decl : tool.params()) {
            QVERIFY2(!decl.strTip.isEmpty(), qPrintable(decl.strKey));
        }
        QCOMPARE(tool.frameKeys().strX, QStringLiteral("cx"));
        QVERIFY(tool.frameKeys().strAngle.isEmpty());
    }

    // 20261127 ZJH 已知的椭圆（中心 (452.3, 288.6)、长半轴 80、短半轴 50、长轴朝 30°）：长短轴、中心、角度都量得准
    void ellipseMeasuresKnown() {
        const ShotImages images{ellipseFrame(QPointF(452.3, 288.6), 80, 50, 30)};
        EllipseTool tool;
        const ParamSet params = paramsOf(
            tool, {{"rIn", JsonNode::number(30)}, {"rOut", JsonNode::number(110)}, {"calipers", JsonNode::number(72)}});
        const ToolResult found = runTool(tool, params, images);
        QVERIFY2(found.ok(), qPrintable(found.strReason));
        QVERIFY2(std::abs(valueOf(found, "major") - 160) < 0.4, qPrintable(QString::number(valueOf(found, "major"))));
        QVERIFY2(std::abs(valueOf(found, "minor") - 100) < 0.4, qPrintable(QString::number(valueOf(found, "minor"))));
        QVERIFY2(std::abs(valueOf(found, "centerX") - 452.3) < 0.2,
                 qPrintable(QString::number(valueOf(found, "centerX"))));
        QVERIFY2(std::abs(valueOf(found, "centerY") - 288.6) < 0.2,
                 qPrintable(QString::number(valueOf(found, "centerY"))));
        QVERIFY2(std::abs(valueOf(found, "angle") - 30) < 0.3, qPrintable(QString::number(valueOf(found, "angle"))));
        QVERIFY(std::abs(valueOf(found, "ratio") - 0.625) < 0.005);
        QVERIFY2(valueOf(found, "maxDev") < 0.6, qPrintable(QString::number(valueOf(found, "maxDev"))));
        QVERIFY(valueOf(found, "rms") <= valueOf(found, "maxDev"));
        QCOMPARE(valueOf(found, "points"), 72.0);
        // 20261127 ZJH 缺省判定：长轴、短轴、中心判；角度、比值、偏差、残差、边点数不判
        for (const ItemValue& item : found.listItems) {
            const bool bJudged = QStringList{"major", "minor", "centerX", "centerY"}.contains(item.strKey);
            QCOMPARE(item.bJudgeByDefault, bJudged);
        }
        // 20261127 ZJH 几何结果：中心；长轴（方向 30°，长 160）
        QVERIFY(found.geo.optPoint && found.geo.optLine);
        QVERIFY(std::abs(found.geo.optLine->length() - 160) < 0.4);
        const double dLineDeg = std::atan2(-found.geo.optLine->dy(), found.geo.optLine->dx()) * 180 / M_PI;
        QVERIFY2(std::abs(std::remainder(dLineDeg - 30, 180)) < 0.3, qPrintable(QString::number(dLineDeg)));
        // 20261127 ZJH 图上：椭圆一圈、长轴、中心十字
        QCOMPARE(found.listGraphics.size(), 3);
        QCOMPARE(found.listGraphics.first().eKind, Graphic::Kind::Polyline);
        // 20261127 ZJH 长轴朝 −50° 的：角度带正负
        const ShotImages imagesNeg{ellipseFrame(QPointF(450, 290), 80, 50, -50)};
        const ToolResult neg = runTool(tool, params, imagesNeg);
        QVERIFY2(neg.ok(), qPrintable(neg.strReason));
        QVERIFY2(std::abs(valueOf(neg, "angle") + 50) < 0.3, qPrintable(QString::number(valueOf(neg, "angle"))));
        // 20261127 ZJH 圆：长短轴一样，比值是 1
        const ShotImages imagesRound{ellipseFrame(QPointF(450, 290), 60, 60, 0)};
        const ToolResult round = runTool(tool, params, imagesRound);
        QVERIFY2(round.ok(), qPrintable(round.strReason));
        QVERIFY(std::abs(valueOf(round, "major") - 120) < 0.4 && std::abs(valueOf(round, "minor") - 120) < 0.4);
        QVERIFY(valueOf(round, "ratio") > 0.995);
    }

    // 20261127 ZJH 跟随定位：件转了 25°、挪了，圆环存在件坐标里；量出来的中心跟着走，角度多 25°，长短轴不变
    void ellipseFollowsLocator() {
        const Pose2D pose{480, 270, 25};
        const QPointF ptCenter = poseToImage(pose, QPointF(20, -10));  // 20261127 ZJH 椭圆在件坐标 (20, −10)
        const ShotImages images{ellipseFrame(ptCenter, 80, 50, 30 + 25)};
        EllipseTool tool;
        const ParamSet params = paramsOf(tool, {{"frame", JsonNode::string("tool:1")},
                                                {"cx", JsonNode::number(20)},
                                                {"cy", JsonNode::number(-10)},
                                                {"rIn", JsonNode::number(30)},
                                                {"rOut", JsonNode::number(110)},
                                                {"calipers", JsonNode::number(72)}});
        const ToolResult found = runTool(tool, params, images, pose);
        QVERIFY2(found.ok(), qPrintable(found.strReason));
        QVERIFY(std::abs(valueOf(found, "centerX") - ptCenter.x()) < 0.2 &&
                std::abs(valueOf(found, "centerY") - ptCenter.y()) < 0.2);
        QVERIFY2(std::abs(valueOf(found, "angle") - 55) < 0.3, qPrintable(QString::number(valueOf(found, "angle"))));
        QVERIFY(std::abs(valueOf(found, "major") - 160) < 0.4 && std::abs(valueOf(found, "minor") - 100) < 0.4);
    }

    // 20261127 ZJH 边上压着一块脏的（那一段边取到别处去了）：稳健拟合不被带偏，最大偏差看得出有点离得远；
    // 不剔除时被带偏得多
    void ellipseRobustToDirt() {
        const ShotImages images{ellipseFrame(QPointF(450, 290), 80, 50, 0, true)};
        EllipseTool tool;
        const auto params = [&](const char* pFit) {
            return paramsOf(tool, {{"rIn", JsonNode::number(30)},
                                   {"rOut", JsonNode::number(110)},
                                   {"calipers", JsonNode::number(72)},
                                   {"fitMode", JsonNode::string(pFit)}});
        };
        const ToolResult robust = runTool(tool, params("tukey"), images);
        QVERIFY2(robust.ok(), qPrintable(robust.strReason));
        QVERIFY2(std::abs(valueOf(robust, "major") - 160) < 0.6, qPrintable(QString::number(valueOf(robust, "major"))));
        QVERIFY2(std::abs(valueOf(robust, "centerX") - 450) < 0.4,
                 qPrintable(QString::number(valueOf(robust, "centerX"))));
        QVERIFY2(valueOf(robust, "maxDev") > 3, qPrintable(QString::number(valueOf(robust, "maxDev"))));
        const ToolResult huber = runTool(tool, params("huber"), images);
        QVERIFY2(huber.ok(), qPrintable(huber.strReason));
        QVERIFY(std::abs(valueOf(huber, "major") - 160) < 3);
        const ToolResult plain = runTool(tool, params("none"), images);
        QVERIFY2(plain.ok(), qPrintable(plain.strReason));
        QVERIFY2(std::abs(valueOf(plain, "centerX") - 450) > std::abs(valueOf(robust, "centerX") - 450),
                 qPrintable(QString::number(valueOf(plain, "centerX"))));
    }

    // 20261127 ZJH 评审补：圆环有一部分出了图（椭圆靠着图的左边）：出图的卡尺跳过，剩下的够一半就接着量，量得还准
    void ellipsePartlyOutside() {
        const ShotImages images{ellipseFrame(QPointF(70, 290), 60, 40, 0)};
        EllipseTool tool;
        const ToolResult found = runTool(tool,
                                         paramsOf(tool, {{"cx", JsonNode::number(70)},
                                                         {"cy", JsonNode::number(290)},
                                                         {"rIn", JsonNode::number(20)},
                                                         {"rOut", JsonNode::number(90)},
                                                         {"calipers", JsonNode::number(72)}}),
                                         images);
        QVERIFY2(found.ok(), qPrintable(found.strReason));
        QVERIFY2(valueOf(found, "points") < 72 && valueOf(found, "points") >= 36,
                 qPrintable(QString::number(valueOf(found, "points"))));
        QVERIFY2(std::abs(valueOf(found, "major") - 120) < 1.0, qPrintable(QString::number(valueOf(found, "major"))));
        QVERIFY2(std::abs(valueOf(found, "minor") - 80) < 1.0, qPrintable(QString::number(valueOf(found, "minor"))));
        QVERIFY(std::abs(valueOf(found, "centerX") - 70) < 0.6);
    }

    // 20261127 ZJH 评审补：环里有两圈边（一圈暗的椭圆环带：外边长半轴 80、短半轴 50，内边 60、37.5）。
    // 「取哪条边」选第一条量到的是里面那圈，最后一条是外面那圈；极性也分得开（从里往外：里圈亮变暗、外圈暗变亮）
    void ellipseEdgeSelect() {
        const ShotImages images{draw([](double dX, double dY) {
            const double dU = dX - 450, dV = dY - 290;
            const bool bInOuter = (dU / 80) * (dU / 80) + (dV / 50) * (dV / 50) <= 1.0;
            const bool bInInner = (dU / 60) * (dU / 60) + (dV / 37.5) * (dV / 37.5) <= 1.0;
            return bInOuter && !bInInner ? 60.0 : 200.0;
        })};
        EllipseTool tool;
        const auto majorOf = [&](std::vector<JsonMember> vecMore) {
            std::vector<JsonMember> vecMembers{
                {"rIn", JsonNode::number(20)}, {"rOut", JsonNode::number(110)}, {"calipers", JsonNode::number(72)}};
            vecMembers.insert(vecMembers.end(), vecMore.begin(), vecMore.end());
            const ToolResult found = runTool(tool, paramsOf(tool, std::move(vecMembers)), images);
            return found.ok() ? valueOf(found, "major") : std::nan("");
        };
        QVERIFY2(std::abs(majorOf({{"edgeSelect", JsonNode::string("first")}}) - 120) < 0.5,
                 qPrintable(QString::number(majorOf({{"edgeSelect", JsonNode::string("first")}}))));
        QVERIFY2(std::abs(majorOf({{"edgeSelect", JsonNode::string("last")}}) - 160) < 0.5,
                 qPrintable(QString::number(majorOf({{"edgeSelect", JsonNode::string("last")}}))));
        QVERIFY(std::abs(majorOf({{"polarity", JsonNode::string("dark")}}) - 120) < 0.5);
        QVERIFY(std::abs(majorOf({{"polarity", JsonNode::string("light")}}) - 160) < 0.5);
        // 20261127 ZJH 最少边点填得比卡尺还多：取到 72 个也算不够，明确报
        QVERIFY(std::isnan(majorOf({{"edgeSelect", JsonNode::string("last")}, {"minPoints", JsonNode::number(100)}})));
    }

    // 20261127 ZJH 失败都说清：圆环太窄套不住（取到的边太少，−106）、极性选反、圆环出图（−105）、内外圈反了、平滑太大
    void ellipseFailures() {
        const ShotImages images{ellipseFrame(QPointF(450, 290), 80, 50, 0)};
        EllipseTool tool;
        // 20261127 ZJH 圆环只有 70 ~ 76 这么窄：椭圆的边只有长轴两头那一小段落在环里，别处都取不到
        const ToolResult narrow =
            runTool(tool, paramsOf(tool, {{"rIn", JsonNode::number(70)}, {"rOut", JsonNode::number(76)}}), images);
        QCOMPARE(narrow.nStatus, tool_status::s_nNotFound);
        QVERIFY2(narrow.strReason.contains(QStringLiteral("取到的边太少")), qPrintable(narrow.strReason));
        // 20261127 ZJH 暗椭圆从里往外是由暗变亮；只要由亮变暗的就取不到
        const ToolResult wrong = runTool(tool,
                                         paramsOf(tool, {{"rIn", JsonNode::number(30)},
                                                         {"rOut", JsonNode::number(110)},
                                                         {"polarity", JsonNode::string("dark")}}),
                                         images);
        QCOMPARE(wrong.nStatus, tool_status::s_nNotFound);
        const ToolResult gone =
            runTool(tool, paramsOf(tool, {{"cx", JsonNode::number(3000)}, {"cy", JsonNode::number(3000)}}), images);
        QCOMPARE(gone.nStatus, tool_status::s_nOutOfImage);
        const ToolResult swapped =
            runTool(tool, paramsOf(tool, {{"rIn", JsonNode::number(90)}, {"rOut", JsonNode::number(60)}}), images);
        QCOMPARE(swapped.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(swapped.strReason.contains(QStringLiteral("外半径")), qPrintable(swapped.strReason));
        const ToolResult blurry = runTool(
            tool,
            paramsOf(tool,
                     {{"rIn", JsonNode::number(30)}, {"rOut", JsonNode::number(50)}, {"sigma", JsonNode::number(20)}}),
            images);
        QCOMPARE(blurry.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(blurry.strReason.contains(QStringLiteral("圆环宽度")), qPrintable(blurry.strReason));
    }

    // 20261127 ZJH 图像预处理「取哪个颜色」：红、绿、蓝、色相、鲜艳程度各取出已知的值；交错存、分平面存的彩色图一样；
    // 缺省（按亮度）和原来一样；灰度图上取颜色明确报
    void preprocessChannel() {
        PreprocessTool tool;
        // 20261127 ZJH 这一条只看取出来的那一层，三步都不做
        const auto params = [&](const char* pChannel) {
            return paramsOf(tool, {{"step1", JsonNode::string("none")}, {"channel", JsonNode::string(pChannel)}});
        };
        // 20261127 ZJH 期望：左半边（红 220, 40, 40）、右半边（绿 40, 200, 40）取出来各是多少
        struct Expect {
            const char* pChannel;
            int nLeft, nRight;
        };
        const QList<Expect> listExpect{
            {"r", 220, 40},
            {"g", 40, 200},
            {"b", 40, 40},
            {"h", 0, 85},  // 20261127 ZJH 红 0°、绿 120° → 120 / 360 × 255
            {"s", static_cast<int>(std::lround((220 - 40) / 220.0 * 255)),  // 20261127 ZJH (最大 − 最小) / 最大 × 255
             static_cast<int>(std::lround((200 - 40) / 200.0 * 255))},
        };
        for (const bool bPlanar : {false, true}) {
            const ShotImages images{colorFrame(bPlanar)};
            for (const Expect& expect : listExpect) {
                const ToolResult done = runTool(tool, params(expect.pChannel), images);
                QVERIFY2(done.ok(), qPrintable(done.strReason));
                QVERIFY(done.optImage.has_value());
                QCOMPARE(done.optImage->format(), PixelFormat::Mono8);
                QCOMPARE(done.optImage->width(), 201);
                const int nLeft = done.optImage->constScanLine(20)[30], nRight = done.optImage->constScanLine(20)[170];
                QVERIFY2(std::abs(nLeft - expect.nLeft) <= 1 && std::abs(nRight - expect.nRight) <= 1,
                         qPrintable(QStringLiteral("%1：左 %2 右 %3，应是 %4 / %5")
                                        .arg(QLatin1String(expect.pChannel))
                                        .arg(nLeft)
                                        .arg(nRight)
                                        .arg(expect.nLeft)
                                        .arg(expect.nRight)));
            }
            // 20261127 ZJH 分平面存的彩色图本来就只有取颜色这一条路能用（按亮度转灰度只支持交错存的，相机出的都是交错存）
            if (bPlanar) {
                continue;
            }
            // 20261127 ZJH 缺省按亮度：红的那半边比绿的暗（和没有这一项以前一样，是按亮度转的灰度）
            const ToolResult gray = runTool(tool, params("gray"), images);
            QVERIFY2(gray.ok(), qPrintable(gray.strReason));
            QVERIFY(gray.optImage->constScanLine(20)[30] < gray.optImage->constScanLine(20)[170]);
        }
        QCOMPARE(ParamSet(JsonNode::object(), tool.params()).text("channel"), QStringLiteral("gray"));
        // 20261127 ZJH 取出红的那一层后接着做一步二值化：红的那半边变白、绿的那半边变黑
        const ToolResult binar = runTool(tool,
                                         paramsOf(tool, {{"channel", JsonNode::string("r")},
                                                         {"step1", JsonNode::string("threshold")},
                                                         {"level1", JsonNode::number(128)}}),
                                         ShotImages{colorFrame(false)});
        QVERIFY2(binar.ok(), qPrintable(binar.strReason));
        QCOMPARE(static_cast<int>(binar.optImage->constScanLine(20)[30]), 255);
        QCOMPARE(static_cast<int>(binar.optImage->constScanLine(20)[170]), 0);
        // 20261127 ZJH 灰度图上取颜色：明确说这张图不是彩色的
        // 20261127 ZJH 评审补：蓝的色相是 240° → 170；差不多是灰的 (150, 150, 151) 没有色相给 0（不是 170），
        // 鲜艳程度只有 2；取红是 40 和 150
        const ShotImages imagesMore{colorFrame(false)};
        const ToolResult hue = runTool(tool, params("h"), imagesMore);
        QCOMPARE(static_cast<int>(hue.optImage->constScanLine(80)[30]), 170);
        QCOMPARE(static_cast<int>(hue.optImage->constScanLine(80)[170]), 0);
        const ToolResult sat = runTool(tool, params("s"), imagesMore);
        QVERIFY(std::abs(static_cast<int>(sat.optImage->constScanLine(80)[30]) - 209) <= 1);
        QVERIFY(static_cast<int>(sat.optImage->constScanLine(80)[170]) <= 3);
        const ToolResult red = runTool(tool, params("r"), imagesMore);
        QCOMPARE(static_cast<int>(red.optImage->constScanLine(80)[30]), 40);
        QCOMPARE(static_cast<int>(red.optImage->constScanLine(80)[170]), 150);
        QCOMPARE(static_cast<int>(red.optImage->constScanLine(99)[200]), 150);  // 20261127 ZJH 最后一行最后一个像素
        // 20261127 ZJH 评审补：500 万像素的彩色图取色相要多久（记下来，不是验收线；只防慢得离谱）
        Frame big;
        big.nCameraId = 1;
        big.image = Image::create(2448, 2048, PixelFormat::Rgb8, [](int, uchar* p, qsizetype nStride) {
            for (int y = 0; y < 2048; ++y) {
                for (int x = 0; x < 2448; ++x) {
                    p[y * nStride + x * 3] = static_cast<uchar>(x & 255);
                    p[y * nStride + x * 3 + 1] = static_cast<uchar>(y & 255);
                    p[y * nStride + x * 3 + 2] = static_cast<uchar>((x + y) & 255);
                }
            }
        });
        for (const char* pChannel : {"h", "s", "r"}) {
            QElapsedTimer timer;
            timer.start();
            const ToolResult timed = runTool(tool, params(pChannel), ShotImages{big});
            QVERIFY2(timed.ok(), qPrintable(timed.strReason));
            qInfo("500 万像素取 %s：%lld ms", pChannel, timer.elapsed());
            QVERIFY(timer.elapsed() < 3000);
        }
        const ShotImages imagesGray{draw([](double, double) { return 120.0; }, 200, 100)};
        const ToolResult noColor = runTool(tool, params("r"), imagesGray);
        QCOMPARE(noColor.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(noColor.strReason.contains(QStringLiteral("不是彩色")), qPrintable(noColor.strReason));
        // 20261127 ZJH 选项不认识
        const ToolResult badChannel = runTool(tool, params("x"), ShotImages{colorFrame(false)});
        QCOMPARE(badChannel.nStatus, tool_status::s_nCalcFailed);
    }
};

QTEST_GUILESS_MAIN(TstBatch3Tools)
#include "tst_batch3_tools.moc"
