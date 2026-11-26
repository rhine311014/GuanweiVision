// 20261126 ZJH 图像预处理、颜色工具用例。
// 图像预处理：每种做法在已知灰度的图上对结果（反色、调亮度、二值化、拉开对比度、中值去麻点、开闭运算、膨胀腐蚀……），
// 三步按顺序做，处理后的图尺寸不变；高斯大小不对、选项不认识明确报；
// 执行器里排在它后面的工具用处理后的图（接着前面的 / 对原图处理都对），到下一个图像源换回原图，
// 它没处理成时后面的工具没有图（不悄悄拿原图量）。
// 颜色工具：色相换算；彩色图上量平均颜色（通道顺序、行对齐都对）；〔记下这个颜色〕后出颜色占比、颜色差；
// 色相跨过 0° 照样认；记下的是白色时不比色相；灰度图、排在图像预处理后面明确报
#include <HalconCpp.h>
#include <QtTest>
#include <cmath>

#include "../../06检测工具/tools/src/ColorTool.h"
#include "../../06检测工具/tools/src/InspectTools.h"
#include "../../06检测工具/tools/src/PreprocessTool.h"
#include "gw/core/Executor.h"
#include "gw/core/ModelEdit.h"
#include "gw/tools/Builtin.h"

using namespace gw;

namespace {

// 20261126 ZJH 跑一个工具
ToolResult runTool(ITool& tool, const ParamSet& params, const ShotImages& images) {
    const Deadline deadline(5000);
    const QList<ToolRun> listEarlier;
    const ToolContext ctx{images, nullptr, Calib{}, 1, deadline, listEarlier, 100, 1, {}, 1};
    return tool.run(ctx, params);
}

// 20261126 ZJH 按按钮
ToolResult act(ITool& tool, const QString& strKey, ParamSet& params, const ShotImages& images) {
    const Deadline deadline(5000);
    const QList<ToolRun> listEarlier;
    const ToolContext ctx{images, nullptr, Calib{}, 1, deadline, listEarlier, 100, 1};
    return tool.doAction(strKey, ctx, params, {});
}

// 20261126 ZJH 灰度图：fnGray(x, y) 给每个像素的灰度
Frame grayFrame(const std::function<int(int, int)>& fnGray, int nWidth = 301, int nHeight = 200) {
    Frame frame;
    frame.nCameraId = 1;
    frame.image = Image::create(nWidth, nHeight, PixelFormat::Mono8, [&](int, uchar* p, qsizetype nStride) {
        for (int y = 0; y < nHeight; ++y) {
            for (int x = 0; x < nWidth; ++x) {
                p[y * nStride + x] = static_cast<uchar>(std::clamp(fnGray(x, y), 0, 255));
            }
        }
    });
    return frame;
}

// 20261126 ZJH 一个颜色
struct Rgb {
    int nR, nG, nB;
};

// 20261126 ZJH 彩色图（RGB 交错）：fnColor(x, y) 给每个像素的颜色。宽 301：每行 903 字节，后面带 1 个对齐字节
Frame colorFrame(const std::function<Rgb(int, int)>& fnColor, int nWidth = 301, int nHeight = 200) {
    Frame frame;
    frame.nCameraId = 1;
    frame.image = Image::create(nWidth, nHeight, PixelFormat::Rgb8, [&](int, uchar* p, qsizetype nStride) {
        for (int y = 0; y < nHeight; ++y) {
            for (int x = 0; x < nWidth; ++x) {
                const Rgb rgb = fnColor(x, y);
                p[y * nStride + x * 3] = static_cast<uchar>(rgb.nR);
                p[y * nStride + x * 3 + 1] = static_cast<uchar>(rgb.nG);
                p[y * nStride + x * 3 + 2] = static_cast<uchar>(rgb.nB);
            }
        }
    });
    return frame;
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

// 20261126 ZJH 处理后的图上某个像素的灰度
int pixelOf(const ToolResult& result, int nX, int nY) {
    return result.optImage ? result.optImage->constScanLine(nY)[nX] : -1;
}

// 20261126 ZJH 图像预处理只做一步
ToolResult oneStep(const Frame& frame, const QString& strOp, std::vector<JsonMember> vecMore = {}) {
    PreprocessTool tool;
    std::vector<JsonMember> vecMembers{{"step1", JsonNode::string(strOp)}};
    vecMembers.insert(vecMembers.end(), vecMore.begin(), vecMore.end());
    return runTool(tool, paramsOf(tool, std::move(vecMembers)), ShotImages{frame});
}

// 20261126 ZJH 颜色工具的参数：矩形区域（图像坐标）
ParamSet colorParams(const ColorTool& tool, double dX, double dY, double dW, double dH,
                     std::vector<JsonMember> vecMore = {}) {
    std::vector<JsonMember> vecMembers{{"x", JsonNode::number(dX)},
                                       {"y", JsonNode::number(dY)},
                                       {"w", JsonNode::number(dW)},
                                       {"h", JsonNode::number(dH)}};
    vecMembers.insert(vecMembers.end(), vecMore.begin(), vecMore.end());
    return paramsOf(tool, std::move(vecMembers));
}

// 20261126 ZJH 灰底（128）上三块：红 (220, 30, 30) 在 x 20 ~ 100，绿 (40, 200, 60) 在 x 120 ~ 200，
// 白 (240, 240, 240) 在 x 220 ~ 280；都在 y 50 ~ 150
Frame blocksFrame(Rgb red = {220, 30, 30}) {
    return colorFrame([=](int nX, int nY) {
        if (nY < 50 || nY >= 150) {
            return Rgb{128, 128, 128};
        }
        if (nX >= 20 && nX < 100) {
            return red;
        }
        if (nX >= 120 && nX < 200) {
            return Rgb{40, 200, 60};
        }
        if (nX >= 220 && nX < 280) {
            return Rgb{240, 240, 240};
        }
        return Rgb{128, 128, 128};
    });
}

}  // namespace

class TstImageTools : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void initTestCase() {
        QString strWhy;
        if (!toolsHaveHalcon() || !halconRuntimeOk(strWhy)) {
            QSKIP("本机没有 HALCON");
        }
    }

    // 20261126 ZJH 逐像素的做法：反色、调亮度（超过 255 截住）、固定阈值二值化、拉开对比度；图的尺寸不变
    void preprocessPointOps() {
        // 20261126 ZJH 左半边 60、右半边 180
        const Frame frame = grayFrame([](int nX, int) { return nX < 150 ? 60 : 180; });
        const ToolResult invert = oneStep(frame, "invert");
        QVERIFY2(invert.ok(), qPrintable(invert.strReason));
        QVERIFY(invert.optImage);
        QCOMPARE(invert.optImage->width(), 301);
        QCOMPARE(invert.optImage->height(), 200);
        QCOMPARE(invert.optImage->format(), PixelFormat::Mono8);
        QCOMPARE(pixelOf(invert, 10, 10), 195);
        QCOMPARE(pixelOf(invert, 290, 190), 75);
        // 20261126 ZJH 处理后平均灰度：给人看的那一项，缺省不判
        QVERIFY(std::abs(valueOf(invert, "mean") - (150 * 195 + 151 * 75) / 301.0) < 0.5);
        QVERIFY(!invert.listItems.first().bJudgeByDefault);
        const ToolResult gain = oneStep(frame, "gain", {{"gain1", JsonNode::number(2)}});
        QCOMPARE(pixelOf(gain, 10, 10), 120);
        QCOMPARE(pixelOf(gain, 290, 10), 255);
        const ToolResult binary = oneStep(frame, "threshold", {{"level1", JsonNode::number(100)}});
        QCOMPARE(pixelOf(binary, 10, 10), 0);
        QCOMPARE(pixelOf(binary, 290, 10), 255);
        const ToolResult autoBinary = oneStep(frame, "autoThreshold");
        QCOMPARE(pixelOf(autoBinary, 10, 10), 0);
        QCOMPARE(pixelOf(autoBinary, 290, 10), 255);
        const ToolResult stretch = oneStep(frame, "stretch");
        QCOMPARE(pixelOf(stretch, 10, 10), 0);
        QCOMPARE(pixelOf(stretch, 290, 10), 255);
        // 20261126 ZJH 不做：图原样出来
        const ToolResult none = oneStep(frame, "none");
        QVERIFY(none.ok() && none.optImage);
        QCOMPARE(pixelOf(none, 10, 10), 60);
    }

    // 20261126 ZJH 邻域的做法：中值去掉单个麻点、均值把它抹淡；开运算去小亮点、闭运算填小暗点；膨胀亮的变粗、腐蚀变细；
    // 边缘强度图在平的地方是 0、在边上不是
    void preprocessNeighbourOps() {
        // 20261126 ZJH 平底 100，(50, 50) 一个亮麻点 250、(200, 100) 一个暗麻点 0，x 140 ~ 160 一条亮带 220
        const Frame frame = grayFrame([](int nX, int nY) {
            if (nX == 50 && nY == 50) {
                return 250;
            }
            if (nX == 200 && nY == 100) {
                return 0;
            }
            return nX >= 140 && nX <= 160 ? 220 : 100;
        });
        const ToolResult median = oneStep(frame, "median", {{"size1", JsonNode::number(3)}});
        QVERIFY2(median.ok(), qPrintable(median.strReason));
        QCOMPARE(pixelOf(median, 50, 50), 100);
        QCOMPARE(pixelOf(median, 200, 100), 100);
        QCOMPARE(pixelOf(median, 150, 100), 220);
        const ToolResult mean = oneStep(frame, "mean", {{"size1", JsonNode::number(5)}});
        QVERIFY(pixelOf(mean, 50, 50) > 100 && pixelOf(mean, 50, 50) < 120);
        const ToolResult gauss = oneStep(frame, "gauss", {{"size1", JsonNode::number(5)}});
        QVERIFY(pixelOf(gauss, 50, 50) > 100 && pixelOf(gauss, 50, 50) < 250);
        const ToolResult open = oneStep(frame, "open", {{"size1", JsonNode::number(3)}});
        QCOMPARE(pixelOf(open, 50, 50), 100);    // 20261126 ZJH 小亮点没了
        QCOMPARE(pixelOf(open, 200, 100), 0);    // 20261126 ZJH 暗点还在
        QCOMPARE(pixelOf(open, 150, 100), 220);  // 20261126 ZJH 宽的亮带不动
        const ToolResult close = oneStep(frame, "close", {{"size1", JsonNode::number(3)}});
        QCOMPARE(pixelOf(close, 200, 100), 100);  // 20261126 ZJH 小暗点填上了
        QCOMPARE(pixelOf(close, 50, 50), 250);
        const ToolResult dilate = oneStep(frame, "dilate", {{"size1", JsonNode::number(5)}});
        QCOMPARE(pixelOf(dilate, 138, 100), 220);  // 20261126 ZJH 亮带往外长了 2 个像素
        QCOMPARE(pixelOf(dilate, 130, 100), 100);
        const ToolResult erode = oneStep(frame, "erode", {{"size1", JsonNode::number(5)}});
        QCOMPARE(pixelOf(erode, 141, 100), 100);  // 20261126 ZJH 亮带往里缩了 2 个像素
        QCOMPARE(pixelOf(erode, 150, 100), 220);
        const ToolResult sobel = oneStep(frame, "sobel");
        QCOMPARE(pixelOf(sobel, 20, 150), 0);
        QVERIFY(pixelOf(sobel, 140, 150) > 20);
        const ToolResult sharpen = oneStep(frame, "sharpen");
        QVERIFY2(sharpen.ok(), qPrintable(sharpen.strReason));
        const ToolResult equalize = oneStep(frame, "equalize");
        QVERIFY2(equalize.ok(), qPrintable(equalize.strReason));
    }

    // 20261126 ZJH 三步按 1、2、3 的顺序做（顺序不同结果不同）；高斯的大小不对、做法不认识、没图都明确报
    void preprocessOrderAndFailures() {
        PreprocessTool tool;
        const Frame frame = grayFrame([](int, int) { return 100; });
        // 20261126 ZJH 先乘 2（200）再按 128 二值化 → 255，再反色 → 0
        const ToolResult first = runTool(tool,
                                         paramsOf(tool, {{"step1", JsonNode::string("gain")},
                                                         {"gain1", JsonNode::number(2)},
                                                         {"step2", JsonNode::string("threshold")},
                                                         {"level2", JsonNode::number(128)},
                                                         {"step3", JsonNode::string("invert")}}),
                                         ShotImages{frame});
        QVERIFY2(first.ok(), qPrintable(first.strReason));
        QCOMPARE(pixelOf(first, 5, 5), 0);
        // 20261126 ZJH 先二值化（100 不到 128 → 0）再乘 2 → 0，再反色 → 255
        const ToolResult second = runTool(tool,
                                          paramsOf(tool, {{"step1", JsonNode::string("threshold")},
                                                          {"level1", JsonNode::number(128)},
                                                          {"step2", JsonNode::string("gain")},
                                                          {"gain2", JsonNode::number(2)},
                                                          {"step3", JsonNode::string("invert")}}),
                                          ShotImages{frame});
        QCOMPARE(pixelOf(second, 5, 5), 255);
        const ToolResult badGauss = oneStep(frame, "gauss", {{"size1", JsonNode::number(6)}});
        QCOMPARE(badGauss.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(badGauss.strReason.contains(QStringLiteral("第 1 步")) &&
                     badGauss.strReason.contains(QStringLiteral("3、5、7、9、11")),
                 qPrintable(badGauss.strReason));
        QVERIFY(!badGauss.optImage);
        const ToolResult badOp = oneStep(frame, "magic");
        QCOMPARE(badOp.nStatus, tool_status::s_nCalcFailed);
        const ToolResult noImage = runTool(tool, paramsOf(tool, {}), ShotImages{});
        QCOMPARE(noImage.nStatus, tool_status::s_nNoImage);
        // 20261126 ZJH 彩色图：先转灰度再处理（纯红 (255, 0, 0) 的亮度约 77，反色后约 178）
        const Frame red = colorFrame([](int, int) { return Rgb{255, 0, 0}; });
        const ToolResult fromColor = oneStep(red, "invert");
        QVERIFY2(fromColor.ok(), qPrintable(fromColor.strReason));
        QVERIFY(std::abs(pixelOf(fromColor, 5, 5) - 178) <= 2);
    }

    // 20261126 ZJH 该用哪张图：没有图像预处理用原图；有就用它处理后的；它没处理成没有图；中间隔着图像源换回原图
    void imagesAfterRule() {
        const Frame frame = grayFrame([](int, int) { return 100; });
        const ShotImages images{frame};
        const Image imgProcessed = *oneStep(frame, "invert").optImage;
        const auto run = [](const QString& strType, std::optional<Image> optImage = {}, bool bOk = true) {
            ToolRun runOne;
            runOne.strType = strType;
            runOne.result.optImage = optImage;
            if (!bOk) {
                runOne.result = ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("没处理成"));
            }
            return runOne;
        };
        QVERIFY(imagesAfter(images, {}).first().image.sharesBufferWith(frame.image));
        QVERIFY(imagesAfter(images, {run("source"), run("caliper")}).first().image.sharesBufferWith(frame.image));
        const ShotImages after = imagesAfter(images, {run("source"), run("preprocess", imgProcessed), run("caliper")});
        QCOMPARE(after.size(), 1);
        QVERIFY(after.first().image.sharesBufferWith(imgProcessed));
        QCOMPARE(after.first().nCameraId, 1);
        // 20261126 ZJH 没处理成：后面的工具没有图
        QVERIFY(imagesAfter(images, {run("source"), run("preprocess", {}, false), run("caliper")}).isEmpty());
        // 20261126 ZJH 后面又来一个图像源：换回原图（前面的预处理成不成都不管）
        QVERIFY(imagesAfter(images, {run("preprocess", imgProcessed), run("source")})
                    .first()
                    .image.sharesBufferWith(frame.image));
        QVERIFY(imagesAfter(images, {run("preprocess", {}, false), run("source"), run("caliper")})
                    .first()
                    .image.sharesBufferWith(frame.image));
        // 20261126 ZJH 两个图像预处理：按最近的那个
        const Image imgSecond = *oneStep(frame, "gain").optImage;
        QVERIFY(imagesAfter(images, {run("preprocess", imgProcessed), run("preprocess", imgSecond)})
                    .first()
                    .image.sharesBufferWith(imgSecond));
    }

    // 20261126 ZJH 执行器里：图像预处理后面的浓淡检测量到的是处理后的灰度；“接着前面的”在上一个处理过的图上做，
    // “拍到的原图”从原图重新做；没处理成时后面的浓淡检测报没有图；再来一个图像源，后面的又量原图
    void executorUsesProcessedImage() {
        ToolRegistry registry;
        QString strErr;
        QVERIFY(registerBuiltinTools(registry, strErr));
        std::optional<Document> doc = createProject("预处理", "φ8 小件", {{"工位1", 1}}, strErr);
        QVERIFY2(doc, qPrintable(strErr));
        const int nShot = doc->project.listStations[0].listShots[0].nId;
        const int nSource = findShot(doc->project, nShot)->listTools[0].nId;
        // 20261126 ZJH 图像源 → 浓淡 A → 预处理 1（反色）→ 浓淡 B → 预处理 2（原图 × 2）→ 浓淡 C →
        // 预处理 3（接着前面的，反色）→ 浓淡 D → 预处理 4（高斯大小 6：不成）→ 浓淡 E → 图像源 2 → 浓淡 F
        const QStringList listTypes{"shading", "preprocess", "shading", "preprocess", "shading", "preprocess",
                                    "shading", "preprocess", "shading", "source",     "shading"};
        QList<int> listIds;
        int nAfter = nSource;
        for (const QString& strType : listTypes) {
            nAfter = insertTool(*doc, nShot, nAfter, strType, strType + QString::number(listIds.size()), strErr);
            QVERIFY2(nAfter > 0, qPrintable(strErr));
            listIds.append(nAfter);
        }
        const JsonNode shading = JsonNode::object({{"x", JsonNode::number(150)},
                                                   {"y", JsonNode::number(100)},
                                                   {"w", JsonNode::number(100)},
                                                   {"h", JsonNode::number(80)}});
        for (const int nIndex : {0, 2, 4, 6, 8, 10}) {
            QVERIFY2(setToolParams(*doc, 1, listIds[nIndex], shading, strErr), qPrintable(strErr));
        }
        QVERIFY(setToolParams(*doc, 1, listIds[1], JsonNode::object({{"step1", JsonNode::string("invert")}}), strErr));
        QVERIFY(setToolParams(*doc, 1, listIds[3],
                              JsonNode::object({{"from", JsonNode::string("original")},
                                                {"step1", JsonNode::string("gain")},
                                                {"gain1", JsonNode::number(2)}}),
                              strErr));
        QVERIFY(setToolParams(*doc, 1, listIds[5], JsonNode::object({{"step1", JsonNode::string("invert")}}), strErr));
        QVERIFY(setToolParams(*doc, 1, listIds[7],
                              JsonNode::object({{"step1", JsonNode::string("gauss")}, {"size1", JsonNode::number(6)}}),
                              strErr));
        const Frame frame = grayFrame([](int, int) { return 60; });
        ShotExecutor exec(registry);
        const ShotResult result = exec.run(*doc, 1, nShot, {frame}, Deadline(10000));
        QCOMPARE(result.listPieces.size(), 1);
        const auto runOf = [&](int nIndex) -> const ToolRun& {
            for (const ToolRun& run : result.listPieces[0].listTools) {
                if (run.nToolId == listIds[nIndex]) {
                    return run;
                }
            }
            static const ToolRun s_none;
            return s_none;
        };
        const auto meanOf = [&](int nIndex) { return valueOf(runOf(nIndex).result, "mean"); };
        QCOMPARE(meanOf(0), 60.0);   // 20261126 ZJH A：原图
        QCOMPARE(meanOf(2), 195.0);  // 20261126 ZJH B：反色后
        QCOMPARE(meanOf(4), 120.0);  // 20261126 ZJH C：原图 × 2（不是在反色后的图上乘）
        QCOMPARE(meanOf(6), 135.0);  // 20261126 ZJH D：接着 × 2 的图再反色
        QVERIFY(!runOf(7).result.ok());
        // 20261126 ZJH E：前面的预处理没成 → 没有图，不拿原图量
        QCOMPARE(runOf(8).result.nStatus, tool_status::s_nNoImage);
        QVERIFY2(runOf(9).result.ok(), qPrintable(runOf(9).result.strReason));  // 20261126 ZJH 图像源照样看得到原图
        QCOMPARE(meanOf(10), 60.0);                                             // 20261126 ZJH F：图像源之后换回原图
        // 20261126 ZJH 处理后的图带在结果里（调机画面拿它显示）
        QVERIFY(runOf(1).result.optImage && runOf(3).result.optImage);
        QVERIFY(!runOf(0).result.optImage);
    }

    // 20261126 ZJH 色相换算：红 0°、绿 120°、蓝 240°、黄 60°；灰白黑饱和度 0
    void hsvConversion() {
        double dH = 0, dS = 0, dV = 0;
        rgbToHsv(255, 0, 0, dH, dS, dV);
        QCOMPARE(dH, 0.0);
        QCOMPARE(dS, 255.0);
        QCOMPARE(dV, 255.0);
        rgbToHsv(0, 255, 0, dH, dS, dV);
        QCOMPARE(dH, 120.0);
        rgbToHsv(0, 0, 255, dH, dS, dV);
        QCOMPARE(dH, 240.0);
        rgbToHsv(200, 200, 0, dH, dS, dV);
        QCOMPARE(dH, 60.0);
        QCOMPARE(dV, 200.0);
        rgbToHsv(255, 0, 10, dH, dS, dV);
        QVERIFY(dH > 350 && dH < 360);
        rgbToHsv(128, 128, 128, dH, dS, dV);
        QCOMPARE(dS, 0.0);
        QCOMPARE(dV, 128.0);
        rgbToHsv(0, 0, 0, dH, dS, dV);
        QCOMPARE(dS, 0.0);
    }

    // 20261126 ZJH 颜色工具：没记颜色时出平均颜色（通道顺序、每行的对齐字节都没弄错），占比、颜色差没算出来、不判；
    // 记下红色后：整块红占比 100%、差 0；一半压在灰底上占比一半；放到绿块上占比 0、差很大
    void colorMeanAndLearn() {
        ColorTool tool;
        const ShotImages images{blocksFrame()};
        ParamSet params = colorParams(tool, 60, 100, 60, 60);
        const ToolResult before = runTool(tool, params, images);
        QVERIFY2(before.ok(), qPrintable(before.strReason));
        QCOMPARE(valueOf(before, "r"), 220.0);
        QCOMPARE(valueOf(before, "g"), 30.0);
        QCOMPARE(valueOf(before, "b"), 30.0);
        QVERIFY(std::abs(valueOf(before, "hue")) < 0.01);
        QVERIFY(std::isnan(valueOf(before, "ratio")) && std::isnan(valueOf(before, "diff")));
        for (const ItemValue& item : before.listItems) {
            QVERIFY2(!item.bJudgeByDefault, qPrintable(item.strKey));
        }
        // 20261126 ZJH 绿块、白块上的平均颜色
        QCOMPARE(valueOf(runTool(tool, colorParams(tool, 160, 100, 60, 60), images), "g"), 200.0);
        QCOMPARE(valueOf(runTool(tool, colorParams(tool, 250, 100, 40, 60), images), "b"), 240.0);
        // 20261126 ZJH 记下红色
        const ToolResult learned = act(tool, QStringLiteral("learnColor"), params, images);
        QVERIFY2(learned.ok(), qPrintable(learned.strReason));
        QCOMPARE(params.number("refR"), 220.0);
        QCOMPARE(params.number("refG"), 30.0);
        QCOMPARE(params.number("refB"), 30.0);
        QCOMPARE(valueOf(learned, "ratio"), 100.0);
        QVERIFY(valueOf(learned, "diff") < 0.01);
        QVERIFY(valueOf(learned, "area") >= 3600 && valueOf(learned, "area") <= 3721);
        // 20261126 ZJH 记过以后占比、颜色差缺省判
        for (const ItemValue& item : learned.listItems) {
            QCOMPARE(item.bJudgeByDefault,
                     item.strKey == QStringLiteral("ratio") || item.strKey == QStringLiteral("diff"));
        }
        // 20261126 ZJH 图上：一块红的轮廓 + 中心一行字
        QCOMPARE(learned.listGraphics.size(), 2);
        QCOMPARE(learned.listGraphics.last().eKind, Graphic::Kind::Text);
        QVERIFY(learned.listGraphics.last().strText.contains(QStringLiteral("占 100.0%")));
        // 20261126 ZJH 区域一半在红块上、一半在灰底上（x 70 ~ 130，红到 x = 99）
        ParamSet half = params;
        half.set("x", JsonNode::number(100));
        const ToolResult halfResult = runTool(tool, half, images);
        QVERIFY2(std::abs(valueOf(halfResult, "ratio") - 50) < 2.5,
                 qPrintable(QString::number(valueOf(halfResult, "ratio"))));
        QVERIFY(valueOf(halfResult, "diff") > 30);
        // 20261126 ZJH 放到绿块上：不是这个颜色
        ParamSet onGreen = params;
        onGreen.set("x", JsonNode::number(160));
        const ToolResult greenResult = runTool(tool, onGreen, images);
        QVERIFY2(greenResult.ok(), qPrintable(greenResult.strReason));
        QCOMPARE(valueOf(greenResult, "ratio"), 0.0);
        QVERIFY(valueOf(greenResult, "diff") > 200);
        // 20261126 ZJH 不认识的按钮
        ParamSet copy = params;
        QVERIFY(!act(tool, QStringLiteral("magic"), copy, images).ok());
    }

    // 20261126 ZJH 色相是一个圈：记下的红在 0°，来料偏紫一点的红（约 357°）照样认；偏到橙色（约 30°）超出 15° 就不认；
    // 亮度容差：暗一半的红在缺省容差 100 以外，填 255 = 不管亮度就认
    void colorTolerances() {
        ColorTool tool;
        ParamSet params = colorParams(tool, 60, 100, 60, 60);
        QVERIFY(act(tool, QStringLiteral("learnColor"), params, ShotImages{blocksFrame()}).ok());
        const ToolResult purplish = runTool(tool, params, ShotImages{blocksFrame({220, 30, 40})});
        QVERIFY2(purplish.ok(), qPrintable(purplish.strReason));
        QCOMPARE(valueOf(purplish, "ratio"), 100.0);
        const ToolResult orange = runTool(tool, params, ShotImages{blocksFrame({220, 125, 30})});
        QCOMPARE(valueOf(orange, "ratio"), 0.0);
        ParamSet wide = params;
        wide.set("hTol", JsonNode::number(40));
        QCOMPARE(valueOf(runTool(tool, wide, ShotImages{blocksFrame({220, 125, 30})}), "ratio"), 100.0);
        const ShotImages dim{blocksFrame({110, 15, 15})};
        QCOMPARE(valueOf(runTool(tool, params, dim), "ratio"), 0.0);
        ParamSet anyBrightness = params;
        anyBrightness.set("vTol", JsonNode::number(255));
        QCOMPARE(valueOf(runTool(tool, anyBrightness, dim), "ratio"), 100.0);
    }

    // 20261126 ZJH 评审改：色相范围正好贴着 0° / 360° 的边（记下的色相 13.6°、345.8°，容差 15°）也认得出来——
    // 原来绕回去的那一段上下界反了，HALCON 报错，〔记下这个颜色〕当场失败
    void colorHueRangeAtWrapEdge() {
        ColorTool tool;
        for (const Rgb& rgb : {Rgb{220, 50, 0}, Rgb{220, 0, 52}, Rgb{220, 55, 0}, Rgb{220, 0, 55}}) {
            ParamSet params = colorParams(tool, 60, 100, 60, 60);
            const ShotImages images{blocksFrame(rgb)};
            const ToolResult learned = act(tool, QStringLiteral("learnColor"), params, images);
            QVERIFY2(
                learned.ok(),
                qPrintable(QStringLiteral("%1,%2,%3：%4").arg(rgb.nR).arg(rgb.nG).arg(rgb.nB).arg(learned.strReason)));
            QCOMPARE(valueOf(learned, "ratio"), 100.0);
            // 20261126 ZJH 绿块上照样不认
            params.set("x", JsonNode::number(160));
            QCOMPARE(valueOf(runTool(tool, params, images), "ratio"), 0.0);
        }
    }

    // 20261126 ZJH 评审改：按相机分段时变量计算和判定一样最后跑，取得到各段量到的数（两台相机各量一个平均灰度再相减）
    void calcAcrossCameraSegments() {
        ToolRegistry registry;
        QString strErr;
        QVERIFY(registerBuiltinTools(registry, strErr));
        std::optional<Document> doc = createProject("两台相机", "φ8 小件", {{"工位1", 2}}, strErr);
        QVERIFY2(doc, qPrintable(strErr));
        QCOMPARE(doc->project.listCameras.size(), 2);
        const int nCamera1 = doc->project.listCameras[0].nId;
        const int nCamera2 = doc->project.listCameras[1].nId;
        const int nShot = doc->project.listStations[0].listShots[0].nId;
        const int nSource1 = findShot(doc->project, nShot)->listTools[0].nId;
        const int nShading1 = insertTool(*doc, nShot, nSource1, "shading", "灰度1", strErr);
        const int nSource2 = insertTool(*doc, nShot, nShading1, "source", "图像源2", strErr);
        const int nShading2 = insertTool(*doc, nShot, nSource2, "shading", "灰度2", strErr);
        const int nCalc = insertTool(*doc, nShot, nShading2, "calc", "灰度差", strErr);
        QVERIFY2(nCalc > 0, qPrintable(strErr));
        QVERIFY(setToolParams(*doc, 1, nSource1, JsonNode::object({{"camera", JsonNode::number(nCamera1)}}), strErr));
        QVERIFY(setToolParams(*doc, 1, nSource2, JsonNode::object({{"camera", JsonNode::number(nCamera2)}}), strErr));
        const JsonNode shading = JsonNode::object({{"x", JsonNode::number(150)},
                                                   {"y", JsonNode::number(100)},
                                                   {"w", JsonNode::number(100)},
                                                   {"h", JsonNode::number(80)}});
        QVERIFY(setToolParams(*doc, 1, nShading1, shading, strErr));
        QVERIFY(setToolParams(*doc, 1, nShading2, shading, strErr));
        QVERIFY(
            setToolParams(*doc, 1, nCalc,
                          JsonNode::object({{"op", JsonNode::string("sub")},
                                            {"a", JsonNode::string(QStringLiteral("item:%1.mean").arg(nShading1))},
                                            {"b", JsonNode::string(QStringLiteral("item:%1.mean").arg(nShading2))}}),
                          strErr));
        Frame frame1 = grayFrame([](int, int) { return 60; });
        frame1.nCameraId = nCamera1;
        Frame frame2 = grayFrame([](int, int) { return 100; });
        frame2.nCameraId = nCamera2;
        ShotExecutor exec(registry);
        const ShotResult result = exec.run(*doc, 1, nShot, {frame1, frame2}, Deadline(10000));
        QVERIFY2(result.bSegments, qPrintable(result.strReason));
        QCOMPARE(result.listPieces.size(), 1);
        const ToolRun* pCalc = nullptr;
        for (const ToolRun& run : result.listPieces[0].listTools) {
            pCalc = run.nToolId == nCalc ? &run : pCalc;
        }
        QVERIFY(pCalc);
        QVERIFY2(pCalc->result.ok(), qPrintable(pCalc->result.strReason));
        QCOMPARE(valueOf(pCalc->result, "value"), -40.0);
    }

    // 20261126 ZJH 评审改：一图多件时图像预处理排在定位工具后面（每件都要重做一遍整图）：整拍明确报，让人挪到前面
    void multiPiecePreprocessAfterLocator() {
        ToolRegistry registry;
        QString strErr;
        QVERIFY(registerBuiltinTools(registry, strErr));
        std::optional<Document> doc = createProject("多件预处理", "φ8 小件", {{"工位1", 1}}, strErr);
        QVERIFY2(doc, qPrintable(strErr));
        const int nShot = doc->project.listStations[0].listShots[0].nId;
        Shot* pShot = findShot(doc->project, nShot);
        pShot->strPieces = QStringLiteral("multi");
        QVERIFY(setRecipeCalib(*doc, 1, 0.05, 0.05, strErr));
        const int nShape = insertTool(*doc, nShot, pShot->listTools[0].nId, "shape", "轮廓匹配", strErr);
        const int nPre = insertTool(*doc, nShot, nShape, "preprocess", "图像预处理", strErr);
        QVERIFY2(nPre > 0, qPrintable(strErr));
        ShotExecutor exec(registry);
        const ShotResult result = exec.run(*doc, 1, nShot, {grayFrame([](int, int) { return 60; })}, Deadline(10000));
        QVERIFY(result.eVerdict != Verdict::Ok);
        QVERIFY2(result.strReason.contains(QStringLiteral("要排在定位工具")), qPrintable(result.strReason));
    }

    // 20261126 ZJH 记下的是白色（没有色相）：不比色相，只看鲜艳程度和亮度——白块认、红块不认、灰底（暗了 112）不认
    void colorGrayishReference() {
        ColorTool tool;
        const ShotImages images{blocksFrame()};
        ParamSet params = colorParams(tool, 250, 100, 40, 60);
        QVERIFY(act(tool, QStringLiteral("learnColor"), params, images).ok());
        QCOMPARE(valueOf(runTool(tool, params, images), "ratio"), 100.0);
        ParamSet onRed = params;
        onRed.set("x", JsonNode::number(60));
        QCOMPARE(valueOf(runTool(tool, onRed, images), "ratio"), 0.0);
        ParamSet onBack = params;
        onBack.set("y", JsonNode::number(25));
        onBack.set("h", JsonNode::number(30));
        QCOMPARE(valueOf(runTool(tool, onBack, images), "ratio"), 0.0);
    }

    // 20261126 ZJH 灰度图量不了颜色：明确说，并说排在图像预处理后面时怎么办；区域出图、没图也报
    void colorFailures() {
        ColorTool tool;
        const ToolResult gray =
            runTool(tool, colorParams(tool, 60, 100, 60, 60), ShotImages{grayFrame([](int, int) { return 100; })});
        QCOMPARE(gray.nStatus, tool_status::s_nBadImage);
        QVERIFY2(gray.strReason.contains(QStringLiteral("不是彩色")) &&
                     gray.strReason.contains(QStringLiteral("图像预处理")),
                 qPrintable(gray.strReason));
        const ToolResult outside = runTool(tool, colorParams(tool, 290, 100, 60, 60), ShotImages{blocksFrame()});
        QCOMPARE(outside.nStatus, tool_status::s_nOutOfImage);
        QCOMPARE(runTool(tool, colorParams(tool, 60, 100, 60, 60), ShotImages{}).nStatus, tool_status::s_nNoImage);
    }
};

QTEST_GUILESS_MAIN(TstImageTools)
#include "tst_image_tools.moc"
