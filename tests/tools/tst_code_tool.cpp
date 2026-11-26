// 20261126 ZJH 读码工具用例（docs/12 第 6 节、第 12 节验收 1、2）：合成 QR、Data Matrix、Code 128 图，转角、反色都能读；
// 应有内容按等于 / 开头是 / 含有核对；读不到不算工具失败；跟随定位转 ±30° 照样读（定位没找到由执行器报 −104）；〔按这张学〕后只按学到的读；
// 不认识的参数值明确报；HALCON 自带的 EAN-13、Code 39、交叉 25、QR 示例图（有 HALCONROOT 时）各读一张
#include <HalconCpp.h>
#include <QDir>
#include <QtTest>
#include <cmath>

#include "../../06检测工具/tools/src/CodeTool.h"
#include "CodeSynth.h"
#include "gw/acq/ImageFile.h"
#include "gw/tools/Builtin.h"

using namespace gw;
using namespace gw::test;

namespace {

// 20261126 ZJH 图包成一拍
ShotImages shotOf(const Image& img) {
    Frame frame;
    frame.image = img;
    frame.nCameraId = 1;
    return {frame};
}

// 20261126 ZJH 跑一次（pose 给了就是跟随的定位位姿）
ToolResult runTool(ITool& tool, const ParamSet& params, const ShotImages& images, std::optional<Pose2D> pose = {},
                   int nBudgetMs = 5000) {
    const Deadline deadline(nBudgetMs);
    const QList<ToolRun> listEarlier;
    const ToolContext ctx{images, pose ? &*pose : nullptr, Calib{}, 1, deadline, listEarlier, 100, 1, {}, 1};
    return tool.run(ctx, params);
}

// 20261126 ZJH 按按钮
ToolResult act(ITool& tool, const QString& strKey, ParamSet& params, const ShotImages& images) {
    const Deadline deadline(5000);
    const QList<ToolRun> listEarlier;
    const ToolContext ctx{images, nullptr, Calib{}, 1, deadline, listEarlier, 100, 1};
    return tool.doAction(strKey, ctx, params, {});
}

// 20261126 ZJH 读码参数：区域是图中间 420 × 360 的矩形，再加上各用例自己的
ParamSet codeParams(const CodeTool& tool, std::initializer_list<std::pair<const char*, JsonNode>> listExtra = {}) {
    JsonNode stored = JsonNode::object({{"x", JsonNode::number(320)},
                                        {"y", JsonNode::number(240)},
                                        {"w", JsonNode::number(420)},
                                        {"h", JsonNode::number(360)}});
    for (const auto& [pszKey, node] : listExtra) {
        stored.set(QString::fromUtf8(pszKey), node);
    }
    return ParamSet(stored, tool.params());
}

// 20261126 ZJH 输出项的值；没有这一项返回空
std::optional<double> itemOf(const ToolResult& result, const QString& strKey) {
    for (const ItemValue& item : result.listItems) {
        if (item.strKey == strKey && item.bValid) {
            return item.dValue;
        }
    }
    return std::nullopt;
}

// 20261126 ZJH 合成一张码图
Image codeImage(const QString& strKind, const QByteArray& baText, double dAngle = 0, bool bInvert = false,
                QPointF ptCenter = {320, 240}) {
    CodeLook look;
    look.dAngleDeg = dAngle;
    look.bInvert = bInvert;
    look.ptCenter = ptCenter;
    // 20261126 ZJH 一维码：模块 2.5 像素宽、条高 80
    if (strKind == QStringLiteral("code128")) {
        look.dModuleW = 2.5;
        look.dModuleH = 80;
        return renderBars(encodeCode128(baText), look);
    }
    return renderCode(strKind == QStringLiteral("qr") ? encodeQr(baText) : encodeDataMatrix(baText), look);
}

// 20261126 ZJH HALCON 示例图目录（HALCONROOT 没设或目录不在时为空）
QString halconImages() {
    const QString strRoot = qEnvironmentVariable("HALCONROOT");
    const QString strDir = QDir(strRoot).filePath(QStringLiteral("examples/images"));
    return !strRoot.isEmpty() && QDir(strDir).exists() ? strDir : QString();
}

}  // namespace

// 20261126 ZJH 读码测试类
class TstCodeTool : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void initTestCase() {
        QString strWhy;
        if (!toolsHaveHalcon() || !halconRuntimeOk(strWhy)) {
            QSKIP("本机没有 HALCON");
        }
    }

    // 20261126 ZJH 合成码自己先对：长度不合适回空（编码器写错了后面的用例就没意义）
    void synthEncoders() {
        QCOMPARE(encodeQr("GW-2026").size(), 21);            // 20261126 ZJH 版本 1
        QCOMPARE(encodeQr(QByteArray(40, 'A')).size(), 29);  // 20261126 ZJH 版本 3
        QCOMPARE(encodeQr(QByteArray(60, 'A')).size(), 33);  // 20261126 ZJH 版本 4（两块交错）
        QVERIFY(encodeQr(QByteArray(70, 'A')).isEmpty());
        QCOMPARE(encodeDataMatrix("AB").size(), 10);
        QCOMPARE(encodeDataMatrix("LOT20261126").size(), 16);
        QVERIFY(encodeDataMatrix(QByteArray(50, 'A')).isEmpty());
        QCOMPARE(encodeCode128("A1").size(), 11 * 4 + 13);  // 20261126 ZJH 起始 + 2 个字 + 校验 + 终止
        QVERIFY(encodeCode128("\x01").isEmpty());
    }

    // 20261126 ZJH 三种码各在 0°、30°、−45°、反色下读，码的种类选自动和选对应的都能读出原文
    void readsEachKind_data() {
        QTest::addColumn<QString>("kind");
        QTest::addColumn<QString>("choice");
        QTest::addColumn<double>("angle");
        QTest::addColumn<bool>("invert");
        const QList<std::pair<QString, QString>> listKinds{{QStringLiteral("qr"), QStringLiteral("qr")},
                                                           {QStringLiteral("dm"), QStringLiteral("dm")},
                                                           {QStringLiteral("code128"), QStringLiteral("code128")}};
        for (const auto& [strKind, strChoice] : listKinds) {
            for (const QString& strUse : {QStringLiteral("auto"), strChoice}) {
                for (double dAngle : {0.0, 30.0, -45.0}) {
                    for (bool bInvert : {false, true}) {
                        QTest::addRow("%s-%s-%g-%s", qPrintable(strKind), qPrintable(strUse), dAngle,
                                      bInvert ? "inv" : "norm")
                            << strKind << strUse << dAngle << bInvert;
                    }
                }
            }
        }
    }
    void readsEachKind() {
        QFETCH(QString, kind);
        QFETCH(QString, choice);
        QFETCH(double, angle);
        QFETCH(bool, invert);
        const QByteArray baText = kind == QStringLiteral("dm") ? "LOT20261126" : "GW-2026-A17";
        CodeTool tool;
        const ParamSet params = codeParams(tool, {{"codeType", JsonNode::string(choice)}});
        const ToolResult result = runTool(tool, params, shotOf(codeImage(kind, baText, angle, invert)));
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QCOMPARE(itemOf(result, QStringLiteral("count")).value_or(-1), 1.0);
        QCOMPARE(result.strText, QString::fromLatin1(baText));
        QCOMPARE(itemOf(result, QStringLiteral("chars")).value_or(-1), double(baText.size()));
        QVERIFY(itemOf(result, QStringLiteral("ms")).has_value());
        QVERIFY(!itemOf(result, QStringLiteral("match")));  // 20261126 ZJH 没填应有内容不出“内容对不对”
        // 20261126 ZJH 画码的外框和内容，不画区域框
        bool bFrame = false, bText = false;
        for (const Graphic& g : result.listGraphics) {
            bFrame = bFrame || (g.eKind == Graphic::Kind::Polyline && g.listPoints.size() >= 4);
            bText = bText || (g.eKind == Graphic::Kind::Text && g.strText.contains(QString::fromLatin1(baText)));
        }
        QVERIFY(bFrame && bText);
    }

    // 20261126 ZJH 应有内容：等于、开头是、含有；对的出 1，不对出 0（工具照样成功，由判定判 NG）
    void expectContent_data() {
        QTest::addColumn<QString>("mode");
        QTest::addColumn<QString>("expect");
        QTest::addColumn<double>("match");
        QTest::newRow("等于-对") << "equal" << "GW-2026-A17" << 1.0;
        QTest::newRow("等于-错") << "equal" << "GW-2026-A1" << 0.0;
        QTest::newRow("开头是-对") << "start" << "GW-2026" << 1.0;
        QTest::newRow("开头是-错") << "start" << "2026" << 0.0;
        QTest::newRow("含有-对") << "contain" << "2026-A" << 1.0;
        QTest::newRow("含有-错") << "contain" << "B17" << 0.0;
    }
    void expectContent() {
        QFETCH(QString, mode);
        QFETCH(QString, expect);
        QFETCH(double, match);
        CodeTool tool;
        const ParamSet params =
            codeParams(tool, {{"expect", JsonNode::string(expect)}, {"matchMode", JsonNode::string(mode)}});
        const ToolResult result = runTool(tool, params, shotOf(codeImage(QStringLiteral("qr"), "GW-2026-A17")));
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QCOMPARE(itemOf(result, QStringLiteral("match")).value_or(-1), match);
    }

    // 20261126 ZJH 读不到：工具成功、读到个数 0、没有内容、不画东西；填了应有内容时内容对不对是 0
    void nothingToRead() {
        CodeTool tool;
        const Image blank = Image::create(640, 480, PixelFormat::Mono8, [](int, uchar* p, qsizetype nStride) {
            for (int y = 0; y < 480; ++y) {
                std::fill(p + y * nStride, p + y * nStride + 640, uchar(180));
            }
        });
        const ParamSet params = codeParams(tool, {{"expect", JsonNode::string("X")}});
        const ToolResult result = runTool(tool, params, shotOf(blank));
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QCOMPARE(itemOf(result, QStringLiteral("count")).value_or(-1), 0.0);
        QCOMPARE(itemOf(result, QStringLiteral("match")).value_or(-1), 0.0);
        QVERIFY(result.strText.isEmpty());
        QVERIFY(result.listGraphics.isEmpty());
    }

    // 20261126 ZJH 读几个：区域里两个码，读 2 个时都读出、按从上到下排、用“;”连起来；读 1 个只出一个
    void severalCodes() {
        CodeLook look;
        const ModuleGrid gridA = encodeQr("AAA-1");
        const ModuleGrid gridB = encodeQr("BBB-2");
        look.ptCenter = QPointF(320, 150);
        const Image imgA = renderCode(gridA, look);
        look.ptCenter = QPointF(320, 340);
        const Image imgB = renderCode(gridB, look);
        // 20261126 ZJH 两张拼一张：取更深的
        const Image both = Image::create(640, 480, PixelFormat::Mono8, [&](int, uchar* p, qsizetype nStride) {
            for (int y = 0; y < 480; ++y) {
                for (int x = 0; x < 640; ++x) {
                    p[y * nStride + x] = std::min(imgA.constScanLine(y)[x], imgB.constScanLine(y)[x]);
                }
            }
        });
        CodeTool tool;
        const ToolResult two = runTool(tool, codeParams(tool, {{"count", JsonNode::number(2)}}), shotOf(both));
        QVERIFY2(two.ok(), qPrintable(two.strReason));
        QCOMPARE(itemOf(two, QStringLiteral("count")).value_or(-1), 2.0);
        QCOMPARE(two.strText, QStringLiteral("AAA-1;BBB-2"));
        const ToolResult one = runTool(tool, codeParams(tool), shotOf(both));
        QCOMPARE(itemOf(one, QStringLiteral("count")).value_or(-1), 1.0);
        // 20261126 ZJH 读 2 个、都要等于 AAA-1：有一个不对就是 0
        const ToolResult judged =
            runTool(tool, codeParams(tool, {{"count", JsonNode::number(2)}, {"expect", JsonNode::string("AAA-1")}}),
                    shotOf(both));
        QCOMPARE(itemOf(judged, QStringLiteral("match")).value_or(-1), 0.0);
    }

    // 20261126 ZJH 跟随定位：区域存在定位坐标系里，件转 ±30°、挪了位置，码跟着转，照样读；不跟随时读不到
    void followsLocator() {
        CodeTool tool;
        // 20261126 ZJH 区域在定位点上，220 × 220（只够放下转过的码），跟随 tool:1
        const ParamSet params(JsonNode::object({{"frame", JsonNode::string("tool:1")},
                                                {"x", JsonNode::number(0)},
                                                {"y", JsonNode::number(0)},
                                                {"w", JsonNode::number(220)},
                                                {"h", JsonNode::number(220)}}),
                              tool.params());
        for (double dAngle : {-30.0, 0.0, 30.0}) {
            const QPointF ptAt(380, 260);
            const ShotImages images = shotOf(codeImage(QStringLiteral("dm"), "LOT-77", dAngle, false, ptAt));
            const ToolResult result = runTool(tool, params, images, Pose2D{ptAt.x(), ptAt.y(), dAngle});
            QVERIFY2(result.ok(), qPrintable(result.strReason));
            QCOMPARE(result.strText, QStringLiteral("LOT-77"));
        }
        // 20261126 ZJH 定位位姿在别处：区域跟过去，码不在里面
        const ShotImages images = shotOf(codeImage(QStringLiteral("dm"), "LOT-77", 0, false, QPointF(380, 260)));
        const ToolResult away = runTool(tool, params, images, Pose2D{150, 130, 0});
        QVERIFY(away.ok());
        QCOMPARE(itemOf(away, QStringLiteral("count")).value_or(-1), 0.0);
    }

    // 20261126 ZJH 〔按这张学〕：学到种类和码的模型存进品种；之后只按学到的读（别的码种读不到）；
    // 码的种类改成别的明确码种时不用学到的；没读到码时学不了，参数不动
    void learnThisImage() {
        CodeTool tool;
        ParamSet params = codeParams(tool);
        const ShotImages dm = shotOf(codeImage(QStringLiteral("dm"), "LOT20261126"));
        const ToolResult learned = act(tool, QStringLiteral("learn"), params, dm);
        QVERIFY2(learned.ok(), qPrintable(learned.strReason));
        QCOMPARE(params.text(QStringLiteral("learnedType")), QStringLiteral("dm"));
        QVERIFY(!params.models().value(QStringLiteral("code")).isEmpty());
        const ToolResult again = runTool(tool, params, dm);
        QCOMPARE(again.strText, QStringLiteral("LOT20261126"));
        // 20261126 ZJH 学过 DM：QR 图读不到
        const ShotImages qr = shotOf(codeImage(QStringLiteral("qr"), "GW-2026-A17"));
        QCOMPARE(itemOf(runTool(tool, params, qr), QStringLiteral("count")).value_or(-1), 0.0);
        // 20261126 ZJH 码的种类明确选 QR：学到的 DM 不用
        ParamSet asQr = params;
        asQr.set(QStringLiteral("codeType"), JsonNode::string(QStringLiteral("qr")));
        QCOMPARE(runTool(tool, asQr, qr).strText, QStringLiteral("GW-2026-A17"));
        // 20261126 ZJH 一维码也能学
        ParamSet bars = codeParams(tool);
        QVERIFY(act(tool, QStringLiteral("learn"), bars, shotOf(codeImage(QStringLiteral("code128"), "A-1234"))).ok());
        QCOMPARE(bars.text(QStringLiteral("learnedType")), QStringLiteral("code128"));
        QCOMPARE(runTool(tool, bars, shotOf(codeImage(QStringLiteral("code128"), "B-5678", 20))).strText,
                 QStringLiteral("B-5678"));
        // 20261126 ZJH 反色的一维码：学的时候记下反色，之后反色的照样读
        ParamSet barsInv = codeParams(tool);
        QVERIFY(
            act(tool, QStringLiteral("learn"), barsInv, shotOf(codeImage(QStringLiteral("code128"), "INV-1", 0, true)))
                .ok());
        QCOMPARE(runTool(tool, barsInv, shotOf(codeImage(QStringLiteral("code128"), "INV-22", -15, true))).strText,
                 QStringLiteral("INV-22"));
        // 20261126 ZJH 空图上学：失败、说清没读到，参数不动
        ParamSet blank = codeParams(tool);
        const ToolResult failed =
            act(tool, QStringLiteral("learn"), blank, shotOf(Image::create(640, 480, PixelFormat::Mono8, nullptr)));
        QVERIFY(!failed.ok());
        QVERIFY2(failed.strReason.contains(QStringLiteral("没读到")), qPrintable(failed.strReason));
        QVERIFY(blank.text(QStringLiteral("learnedType")).isEmpty());
        QVERIFY(blank.models().value(QStringLiteral("code")).isEmpty());
    }

    // 20261126 ZJH 不认识的参数值明确报，说清哪一项；整拍时间到了回 −4；图没了回 −102
    void badInputs() {
        CodeTool tool;
        const ShotImages images = shotOf(codeImage(QStringLiteral("qr"), "GW"));
        const ToolResult badType = runTool(tool, codeParams(tool, {{"codeType", JsonNode::string("pdf417")}}), images);
        QCOMPARE(badType.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(badType.strReason.contains(QStringLiteral("码的种类")), qPrintable(badType.strReason));
        const ToolResult badMode = runTool(tool, codeParams(tool, {{"matchMode", JsonNode::string("regex")}}), images);
        QCOMPARE(badMode.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(badMode.strReason.contains(QStringLiteral("核对方式")), qPrintable(badMode.strReason));
        const ToolResult badCount = runTool(tool, codeParams(tool, {{"count", JsonNode::number(11)}}), images);
        QCOMPARE(badCount.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(badCount.strReason.contains(QStringLiteral("读几个")), qPrintable(badCount.strReason));
        // 20261126 ZJH 学到的种类不认识（方案文件被改坏）：明确报
        const ToolResult badLearned =
            runTool(tool, codeParams(tool, {{"learnedType", JsonNode::string("aztec")}}), images);
        QCOMPARE(badLearned.nStatus, tool_status::s_nCalcFailed);
        QCOMPARE(runTool(tool, codeParams(tool), images, std::nullopt, 0).nStatus, tool_status::s_nTimeout);
        QCOMPARE(runTool(tool, codeParams(tool), ShotImages{}).nStatus, tool_status::s_nNoImage);
        // 20261126 ZJH 区域出图：−105
        const ToolResult outside = runTool(tool, codeParams(tool, {{"x", JsonNode::number(620)}}), images);
        QCOMPARE(outside.nStatus, tool_status::s_nOutOfImage);
    }

    // 20261126 ZJH HALCON 自带示例图：EAN-13、Code 39、交叉 25、QR 各读一张（码的种类选对应的、选自动都能读出东西）
    void halconSamples_data() {
        QTest::addColumn<QString>("file");
        QTest::addColumn<QString>("choice");
        QTest::newRow("EAN-13") << "barcode/ean13/ean1301.png" << "ean13";
        QTest::newRow("Code 39") << "barcode/code39/code3901.png" << "code39";
        QTest::newRow("交叉 25") << "barcode/25interleaved/25interleaved01.png" << "i25";
        QTest::newRow("QR") << "datacode/qrcode/qr_generated.png" << "qr";
    }
    void halconSamples() {
        QFETCH(QString, file);
        QFETCH(QString, choice);
        const QString strDir = halconImages();
        if (strDir.isEmpty()) {
            QSKIP("没设 HALCONROOT 或没有示例图");
        }
        QString strErr;
        const Image img = readImageFile(QDir(strDir).filePath(file), strErr);
        QVERIFY2(!img.isNull(), qPrintable(strErr));
        CodeTool tool;
        // 20261126 ZJH 区域盖满整张图
        for (const QString& strUse : {choice, QStringLiteral("auto")}) {
            const ParamSet params(JsonNode::object({{"x", JsonNode::number((img.width() - 1) / 2.0)},
                                                    {"y", JsonNode::number((img.height() - 1) / 2.0)},
                                                    {"w", JsonNode::number(img.width() - 2)},
                                                    {"h", JsonNode::number(img.height() - 2)},
                                                    {"codeType", JsonNode::string(strUse)},
                                                    {"timeLimit", JsonNode::number(2000)}}),
                                  tool.params());
            const ToolResult result = runTool(tool, params, shotOf(img));
            QVERIFY2(result.ok(), qPrintable(result.strReason));
            QVERIFY2(itemOf(result, QStringLiteral("count")).value_or(0) >= 1, qPrintable(strUse));
            QVERIFY(!result.strText.isEmpty());
        }
    }
};

QTEST_GUILESS_MAIN(TstCodeTool)
#include "tst_code_tool.moc"
