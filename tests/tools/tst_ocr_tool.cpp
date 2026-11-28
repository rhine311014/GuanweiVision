// 20261126 ZJH 字符识别用例（docs/12 第 9 节、第 12 节验收 5）：合成印字（实线字、点阵喷码字）用 HALCON 自带字库读出原文；
// 跟随定位转 ±30° 照样读；应有内容按“等于 / 符合格式（9 数字、A 字母、? 任意）”核对，错的字标红；
// Deep OCR 预训练（本机有深度学习授权才跑）；自己训字库：几张图上框字、填对的字，加进样本、训练，存进品种后能读新图
#include <HalconCpp.h>
#include <QDir>
#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QtTest>
#include <algorithm>
#include <cmath>

#include "../../06检测工具/tools/src/JudgeSendTools.h"
#include "../../06检测工具/tools/src/OcrTool.h"
#include "gw/tools/Builtin.h"

using namespace gw;

namespace {

// 20261126 ZJH 印字怎么画
struct PrintLook {
    double dAngleDeg = 0;                         // 20261126 ZJH 转多少度（逆时针为正）
    bool bInvert = false;                         // 20261126 ZJH 浅字深底
    bool bDots = false;                           // 20261126 ZJH 点阵喷码字
    QPointF ptCenter{320, 240};                   // 20261126 ZJH 字中心在图上的位置
    QString strFamily = QStringLiteral("Arial");  // 20261126 ZJH 字体
    int nPixel = 44;                              // 20261126 ZJH 字高（像素）
};

// 20261126 ZJH 合成一张印字图（640 × 480，深 30、浅 200）
Image printImage(const QString& strText, const PrintLook& look = {}) {
    QFont font(look.strFamily);
    font.setPixelSize(look.nPixel);
    font.setBold(true);
    font.setLetterSpacing(QFont::AbsoluteSpacing, look.nPixel * 0.12);
    // 20261126 ZJH 先在一张横平竖直的小图上写字（白字黑底当掩模）
    const QFontMetrics metrics(font);
    const QSize sizeText(metrics.horizontalAdvance(strText) + 20, metrics.height() + 10);
    QImage imgMask(sizeText, QImage::Format_Grayscale8);
    imgMask.fill(0);
    {
        QPainter painter(&imgMask);
        painter.setFont(font);
        painter.setPen(Qt::white);
        painter.drawText(QRect(QPoint(0, 0), sizeText), Qt::AlignCenter, strText);
    }
    // 20261126 ZJH 点阵：每隔 nPitch 取一点，字盖住的地方画一个圆点
    if (look.bDots) {
        const int nPitch = std::max(4, look.nPixel / 9);
        QImage imgDots(sizeText, QImage::Format_Grayscale8);
        imgDots.fill(0);
        QPainter painter(&imgDots);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(Qt::white);
        for (int y = nPitch / 2; y < sizeText.height(); y += nPitch) {
            for (int x = nPitch / 2; x < sizeText.width(); x += nPitch) {
                if (qGray(imgMask.pixel(x, y)) > 128) {
                    painter.drawEllipse(QPointF(x, y), nPitch * 0.38, nPitch * 0.38);
                }
            }
        }
        painter.end();
        imgMask = imgDots;
    }
    // 20261126 ZJH 转到大图上：深字浅底（反色时浅字深底）
    QImage imgOut(640, 480, QImage::Format_Grayscale8);
    const int nInk = look.bInvert ? 200 : 30;
    const int nPaper = look.bInvert ? 30 : 200;
    imgOut.fill(QColor(nPaper, nPaper, nPaper));
    {
        QImage imgInk(sizeText, QImage::Format_ARGB32);
        for (int y = 0; y < sizeText.height(); ++y) {
            for (int x = 0; x < sizeText.width(); ++x) {
                imgInk.setPixel(x, y, qRgba(nInk, nInk, nInk, qGray(imgMask.pixel(x, y))));
            }
        }
        QPainter painter(&imgOut);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.translate(look.ptCenter);
        painter.rotate(-look.dAngleDeg);  // 20261126 ZJH Qt 顺时针为正，这里逆时针为正
        painter.drawImage(QPointF(-sizeText.width() / 2.0, -sizeText.height() / 2.0), imgInk);
    }
    return Image::create(640, 480, PixelFormat::Mono8, [&](int, uchar* p, qsizetype nStride) {
        for (int y = 0; y < 480; ++y) {
            std::memcpy(p + y * nStride, imgOut.constScanLine(y), 640);
        }
    });
}

// 20261128 ZJH 圆环上一圈的字（像圆形件边上一圈激光字）：640 × 480，圆心 (320, 240)，里面一块亮盘、外面深底、浅字。
// 参数: strText - 字; dMidDeg - 字串中间在哪个角度（逆时针为正，0 = 右边）; bOutward - 字头朝外（顺时针读）还是朝圆心
// （逆时针读）; dRadius - 字中心所在的半径; nPixel - 字高（像素）
Image arcImage(const QString& strText, double dMidDeg, bool bOutward, double dRadius = 160, int nPixel = 22) {
    QImage imgOut(640, 480, QImage::Format_Grayscale8);
    imgOut.fill(QColor(40, 40, 40));
    QPainter painter(&imgOut);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(225, 225, 225));
    painter.drawEllipse(QPointF(320, 240), dRadius - 25, dRadius - 25);  // 20261128 ZJH 里面亮的一块（和现场图一样）
    QFont font(QStringLiteral("Arial"));
    font.setPixelSize(nPixel);
    font.setBold(true);
    painter.setFont(font);
    painter.setPen(QColor(205, 205, 205));
    const QFontMetricsF metrics(font);
    // 20261128 ZJH 每个字占多宽（字距放 12%），整串弧长
    QList<double> listAdvance;
    double dTotal = 0;
    for (const QChar ch : strText) {
        listAdvance << metrics.horizontalAdvance(ch) + nPixel * 0.12;
        dTotal += listAdvance.last();
    }
    const double dSign = bOutward ? -1.0 : 1.0;  // 20261128 ZJH 朝外的顺时针读（角度变小），朝里的逆时针读
    double dPos = -dTotal / 2;                   // 20261128 ZJH 当前字左边在弧上的位置（以字串中间为 0）
    for (qsizetype k = 0; k < strText.size(); ++k) {
        const double dTheta = dMidDeg + dSign * (dPos + listAdvance[k] / 2) / dRadius * 180.0 / M_PI;
        const double dRad = dTheta * M_PI / 180.0;
        painter.save();
        painter.translate(320 + dRadius * std::cos(dRad), 240 - dRadius * std::sin(dRad));
        // 20261128 ZJH Qt 顺时针转：字头朝外转 90° − θ，朝里再加半圈
        painter.rotate(bOutward ? 90 - dTheta : 270 - dTheta);
        painter.drawText(QRectF(-listAdvance[k] / 2, -nPixel * 0.7, listAdvance[k], nPixel * 1.4), Qt::AlignCenter,
                         QString(strText[k]));
        painter.restore();
        dPos += listAdvance[k];
    }
    painter.end();
    return Image::create(640, 480, PixelFormat::Mono8, [&](int, uchar* p, qsizetype nStride) {
        for (int y = 0; y < 480; ++y) {
            std::memcpy(p + y * nStride, imgOut.constScanLine(y), 640);
        }
    });
}

// 20261126 ZJH 图包成一拍
ShotImages shotOf(const Image& img) {
    Frame frame;
    frame.image = img;
    frame.nCameraId = 1;
    return {frame};
}

// 20261126 ZJH 跑一次（pose 给了就是跟随的定位位姿）
ToolResult runTool(ITool& tool, const ParamSet& params, const ShotImages& images, std::optional<Pose2D> pose = {},
                   int nBudgetMs = 20000) {
    const Deadline deadline(nBudgetMs);
    const QList<ToolRun> listEarlier;
    const ToolContext ctx{images, pose ? &*pose : nullptr, Calib{}, 1, deadline, listEarlier, 100, 1, {}, 1};
    return tool.run(ctx, params);
}

// 20261126 ZJH 按按钮
ToolResult act(ITool& tool, const QString& strKey, ParamSet& params, const ShotImages& images) {
    const Deadline deadline(60000);
    const QList<ToolRun> listEarlier;
    const ToolContext ctx{images, nullptr, Calib{}, 1, deadline, listEarlier, 100, 1};
    return tool.doAction(strKey, ctx, params, {});
}

// 20261126 ZJH 参数：区域是图中间 460 × 140 的矩形，再加上各用例自己的。
// 20261128 ZJH 缺省认字器改成 Deep OCR 以后，这里写明用工业印字字库（这些用例看的是一个字一个框、核对标红）
ParamSet ocrParams(const OcrTool& tool, std::initializer_list<std::pair<const char*, JsonNode>> listExtra = {}) {
    JsonNode stored = JsonNode::object({{"x", JsonNode::number(320)},
                                        {"y", JsonNode::number(240)},
                                        {"w", JsonNode::number(460)},
                                        {"h", JsonNode::number(140)},
                                        {"reader", JsonNode::string("industrial")}});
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

}  // namespace

// 20261126 ZJH 字符识别测试类
class TstOcrTool : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void initTestCase() {
        QString strWhy;
        if (!toolsHaveHalcon() || !halconRuntimeOk(strWhy)) {
            QSKIP("本机没有 HALCON");
        }
        // 20261126 ZJH 用例进程里 Qt 不一定找得到系统字体：直接从 Windows 字体目录加载要用的几种
        const QDir dirFonts(QDir(qEnvironmentVariable("WINDIR")).filePath(QStringLiteral("Fonts")));
        for (const char* pszFile : {"arial.ttf", "arialbd.ttf", "cour.ttf", "courbd.ttf"}) {
            QFontDatabase::addApplicationFont(dirFonts.filePath(QString::fromLatin1(pszFile)));
        }
        QVERIFY2(QFontDatabase::families().contains(QStringLiteral("Arial")), "没有 Arial 字体");
        // 20261126 ZJH 设了 GW_OCR_SHOTS 时存一张合成印字图（看字画得对不对）
        if (const QString strShots = qEnvironmentVariable("GW_OCR_SHOTS"); !strShots.isEmpty()) {
            for (const auto& [strName, look] : {std::pair{QStringLiteral("solid"), PrintLook{}},
                                                std::pair{QStringLiteral("dots"), PrintLook{0, false, true}}}) {
                const Image img = printImage(QStringLiteral("LOT2026A7"), look);
                QImage(img.constData(), img.width(), img.height(), img.stride(), QImage::Format_Grayscale8)
                    .save(QDir(strShots).filePath(strName + QStringLiteral(".png")));
            }
        }
    }

    // 20261126 ZJH HALCON 自带字库：工业印字读实线字、点阵喷码读点阵字；深字浅底、浅字深底都读出原文；
    // 读到字数、最低置信度、耗时都有，每个字一个框和认出的字
    void builtinFonts_data() {
        QTest::addColumn<QString>("reader");
        QTest::addColumn<QString>("text");
        QTest::addColumn<bool>("dots");
        QTest::addColumn<bool>("invert");
        QTest::newRow("工业-深字") << "industrial" << "LOT2026A7" << false << false;
        QTest::newRow("工业-浅字") << "industrial" << "LOT2026A7" << false << true;
        QTest::newRow("点阵-深字") << "dotprint" << "20261126" << true << false;
        QTest::newRow("点阵-浅字") << "dotprint" << "B7K4X9" << true << true;
    }
    void builtinFonts() {
        QFETCH(QString, reader);
        QFETCH(QString, text);
        QFETCH(bool, dots);
        QFETCH(bool, invert);
        PrintLook look;
        look.bDots = dots;
        look.bInvert = invert;
        OcrTool tool;
        const ParamSet params = ocrParams(tool, {{"reader", JsonNode::string(reader)}});
        const ToolResult result = runTool(tool, params, shotOf(printImage(text, look)));
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QCOMPARE(result.strText, text);
        QCOMPARE(itemOf(result, QStringLiteral("chars")).value_or(-1), double(text.size()));
        const double dConf = itemOf(result, QStringLiteral("minConf")).value_or(-1);
        QVERIFY2(dConf > 0 && dConf <= 1, qPrintable(QString::number(dConf)));
        QVERIFY(itemOf(result, QStringLiteral("ms")).has_value());
        int nBoxes = 0, nLetters = 0;
        for (const Graphic& g : result.listGraphics) {
            nBoxes += g.eKind == Graphic::Kind::Polyline ? 1 : 0;
            nLetters += g.eKind == Graphic::Kind::Text ? 1 : 0;
        }
        QCOMPARE(nBoxes, int(text.size()));
        QCOMPARE(nLetters, int(text.size()));
    }

    // 20261126 ZJH 跟随定位：区域存在定位坐标系里，件转 ±30° 字跟着转，照样读出原文（转正了再认）
    void followsLocator() {
        OcrTool tool;
        const ParamSet params(JsonNode::object({{"frame", JsonNode::string("tool:1")},
                                                {"x", JsonNode::number(0)},
                                                {"y", JsonNode::number(0)},
                                                {"w", JsonNode::number(360)},
                                                {"h", JsonNode::number(90)},
                                                {"reader", JsonNode::string("industrial")}}),
                              tool.params());
        for (double dAngle : {-30.0, 0.0, 30.0}) {
            PrintLook look;
            look.dAngleDeg = dAngle;
            look.ptCenter = QPointF(330, 250);
            const ToolResult result =
                runTool(tool, params, shotOf(printImage(QStringLiteral("AB12CD"), look)), Pose2D{330, 250, dAngle});
            QVERIFY2(result.ok(), qPrintable(result.strReason));
            QCOMPARE(result.strText, QStringLiteral("AB12CD"));
            // 20261126 ZJH 字框画回原图上：都在字中心附近（不是转正后的小图坐标）
            for (const Graphic& g : result.listGraphics) {
                if (g.eKind == Graphic::Kind::Polyline) {
                    QVERIFY(std::hypot(g.listPoints.front().x() - 330, g.listPoints.front().y() - 250) < 200);
                }
            }
        }
    }

    // 20261126 ZJH 应有内容：等于、符合格式（9 数字、A 字母、? 任意，别的字照原样比）；对的出 1，不对出 0、错的那个字标红
    void expectContent_data() {
        QTest::addColumn<QString>("mode");
        QTest::addColumn<QString>("expect");
        QTest::addColumn<double>("match");
        QTest::newRow("等于-对") << "equal" << "LOT2026A7" << 1.0;
        QTest::newRow("等于-错") << "equal" << "LOT2026A8" << 0.0;
        QTest::newRow("格式-对") << "format" << "AAA9999A9" << 1.0;
        QTest::newRow("格式-问号") << "format" << "LOT????A?" << 1.0;
        QTest::newRow("格式-错一个") << "format" << "AAA9999AA" << 0.0;
        QTest::newRow("格式-长度不对") << "format" << "AAA9999A" << 0.0;
    }
    void expectContent() {
        QFETCH(QString, mode);
        QFETCH(QString, expect);
        QFETCH(double, match);
        OcrTool tool;
        const ParamSet params =
            ocrParams(tool, {{"expect", JsonNode::string(expect)}, {"matchMode", JsonNode::string(mode)}});
        const ToolResult result = runTool(tool, params, shotOf(printImage(QStringLiteral("LOT2026A7"))));
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QCOMPARE(itemOf(result, QStringLiteral("match")).value_or(-1), match);
        // 20261126 ZJH 错一个的：最后一个字的框标红，前面的不红
        if (QString::fromLatin1(QTest::currentDataTag()) == QStringLiteral("格式-错一个")) {
            QList<bool> listOk;
            for (const Graphic& g : result.listGraphics) {
                if (g.eKind == Graphic::Kind::Polyline) {
                    listOk << g.bOk;
                }
            }
            QCOMPARE(listOk.size(), 9);
            QVERIFY(!listOk.last());
            QVERIFY(!listOk.mid(0, 8).contains(false));
        }
    }

    // 20261126 ZJH 读不到字：工具成功、读到字数 0、没有内容；填了应有内容时内容对不对是 0
    void nothingToRead() {
        OcrTool tool;
        const Image blank = Image::create(640, 480, PixelFormat::Mono8, [](int, uchar* p, qsizetype nStride) {
            for (int y = 0; y < 480; ++y) {
                std::fill(p + y * nStride, p + y * nStride + 640, uchar(180));
            }
        });
        const ToolResult result = runTool(tool, ocrParams(tool, {{"expect", JsonNode::string("X")}}), shotOf(blank));
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QCOMPARE(itemOf(result, QStringLiteral("chars")).value_or(-1), 0.0);
        QCOMPARE(itemOf(result, QStringLiteral("match")).value_or(-1), 0.0);
        QVERIFY(result.strText.isEmpty());
    }

    // 20261126 ZJH Deep OCR 预训练模型：读出原文（没有深度学习授权时跳过并说清）
    void deepOcr() {
        OcrTool tool;
        const ParamSet params = ocrParams(tool, {{"reader", JsonNode::string("deep")}});
        const ToolResult result = runTool(tool, params, shotOf(printImage(QStringLiteral("LOT2026A7"))), {}, 60000);
        if (!result.ok() && result.strReason.contains(QStringLiteral("授权"))) {
            QSKIP(qPrintable(result.strReason));
        }
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QCOMPARE(result.strText, QStringLiteral("LOT2026A7"));
        qInfo() << "Deep OCR 读一次" << itemOf(result, QStringLiteral("ms")).value_or(-1) << "ms";
    }

    // 20261128 ZJH 加上就能读：缺省认字器是 Deep OCR（不用训），什么都不改直接读出原文
    void defaultReadsWithoutTraining() {
        OcrTool tool;
        const QList<ParamDecl> listDecls = tool.params();
        const auto it = std::find_if(listDecls.begin(), listDecls.end(),
                                     [](const ParamDecl& d) { return d.strKey == QStringLiteral("reader"); });
        QVERIFY(it != listDecls.end());
        QCOMPARE(it->def.toString(), QStringLiteral("deep"));
        const ParamSet params(JsonNode::object({{"x", JsonNode::number(320)},
                                                {"y", JsonNode::number(240)},
                                                {"w", JsonNode::number(460)},
                                                {"h", JsonNode::number(140)}}),
                              listDecls);
        const ToolResult result = runTool(tool, params, shotOf(printImage(QStringLiteral("LOT2026A7"))), {}, 60000);
        if (!result.ok() && result.strReason.contains(QStringLiteral("授权"))) {
            QSKIP(qPrintable(result.strReason));
        }
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QCOMPARE(result.strText, QStringLiteral("LOT2026A7"));
    }

    // 20261128 ZJH 圆环上一圈的字：区域形状选圆环，展开成一条再读。字头朝外 / 朝里、字跨过圆环起点（区域方向）
    // 都读出一整串、只读一遍；字头朝向缺省自动；字框画回原图、贴着圆环
    void ringText_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<double>("midDeg");
        QTest::addColumn<bool>("outward");
        QTest::addColumn<QString>("dir");
        QTest::addColumn<QString>("reader");
        QTest::newRow("朝外-跨起点-自动") << "1710380562-LS-260812" << 0.0 << true << "auto" << "deep";
        QTest::newRow("朝外-左上-自动") << "1710380562-LS-260812" << 135.0 << true << "auto" << "deep";
        QTest::newRow("朝里-下边-自动") << "1710375342-LS-202608" << 270.0 << false << "auto" << "deep";
        QTest::newRow("朝里-跨起点-自动") << "1710375342-LS-202608" << 10.0 << false << "auto" << "deep";
        QTest::newRow("朝外-指定朝外") << "LOT2026A7" << 60.0 << true << "out" << "deep";
        QTest::newRow("朝里-指定朝里") << "LOT2026A7" << 200.0 << false << "in" << "deep";
        QTest::newRow("工业字库-朝外") << "AB12CD" << 90.0 << true << "auto" << "industrial";
    }
    void ringText() {
        QFETCH(QString, text);
        QFETCH(double, midDeg);
        QFETCH(bool, outward);
        QFETCH(QString, dir);
        QFETCH(QString, reader);
        OcrTool tool;
        const ParamSet params(JsonNode::object({{"region", JsonNode::string("ring")},
                                                {"x", JsonNode::number(320)},
                                                {"y", JsonNode::number(240)},
                                                {"rIn", JsonNode::number(140)},
                                                {"rOut", JsonNode::number(182)},
                                                {"textDir", JsonNode::string(dir)},
                                                {"reader", JsonNode::string(reader)}}),
                              tool.params());
        const ToolResult result = runTool(tool, params, shotOf(arcImage(text, midDeg, outward)), {}, 60000);
        if (!result.ok() && result.strReason.contains(QStringLiteral("授权"))) {
            QSKIP(qPrintable(result.strReason));
        }
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QCOMPARE(result.strText, text);
        qInfo() << QTest::currentDataTag() << "读字耗时" << itemOf(result, QStringLiteral("ms")).value_or(-1) << "ms";
        // 20261128 ZJH 字框回到原图上：每个点离圆心都在圆环附近（不是展开图上的坐标），所有框点的平均方向在字串
        // 中间那个角度附近（角度方向、上下颠倒错了都对不上）
        int nBoxes = 0;
        double dSumCos = 0, dSumSin = 0;
        for (const Graphic& g : result.listGraphics) {
            if (g.eKind != Graphic::Kind::Polyline) {
                continue;
            }
            ++nBoxes;
            for (const QPointF& pt : g.listPoints) {
                const double dDist = std::hypot(pt.x() - 320, pt.y() - 240);
                QVERIFY2(dDist > 130 && dDist < 192, qPrintable(QString::number(dDist)));
                dSumCos += (pt.x() - 320) / dDist;
                dSumSin += -(pt.y() - 240) / dDist;
            }
        }
        QVERIFY(nBoxes > 0);
        const double dMeanDeg = std::atan2(dSumSin, dSumCos) * 180.0 / M_PI;
        const double dOff = std::remainder(dMeanDeg - midDeg, 360.0);
        QVERIFY2(std::abs(dOff) < 15,
                 qPrintable(QStringLiteral("字框平均方向 %1°，应在 %2° 附近").arg(dMeanDeg).arg(midDeg)));
    }

    // 20261128 ZJH 圆环跟随定位：件转了，圆环跟着转，照样读出原文
    void ringFollowsLocator() {
        OcrTool tool;
        const ParamSet params(JsonNode::object({{"frame", JsonNode::string("tool:1")},
                                                {"region", JsonNode::string("ring")},
                                                {"x", JsonNode::number(0)},
                                                {"y", JsonNode::number(0)},
                                                {"rIn", JsonNode::number(140)},
                                                {"rOut", JsonNode::number(182)}}),
                              tool.params());
        for (double dAngle : {-100.0, 0.0, 170.0}) {
            const ToolResult result =
                runTool(tool, params, shotOf(arcImage(QStringLiteral("1710380562-LS-260812"), 30 + dAngle, true)),
                        Pose2D{320, 240, dAngle}, 60000);
            if (!result.ok() && result.strReason.contains(QStringLiteral("授权"))) {
                QSKIP(qPrintable(result.strReason));
            }
            QVERIFY2(result.ok(), qPrintable(result.strReason));
            QCOMPARE(result.strText, QStringLiteral("1710380562-LS-260812"));
        }
    }

    // 20261128 ZJH 矩形框住弯的字（用户现场：矩形框住圆边上一段弧形字，当直的读把 6、2 认成 0）：认出字是弯的，
    // 顺着字拉直再读，读出原文；字框画回原图在字附近
    void curvedTextInRect_data() {
        QTest::addColumn<double>("midDeg");
        QTest::addColumn<bool>("outward");
        QTest::newRow("右上-朝外") << 30.0 << true;
        QTest::newRow("上边-朝外") << 90.0 << true;
        QTest::newRow("下边-朝圆心") << 270.0 << false;
    }
    void curvedTextInRect() {
        QFETCH(double, midDeg);
        QFETCH(bool, outward);
        const QString strText = QStringLiteral("1710380562-LS-260812");
        // 20261128 ZJH 矩形套住字那一段：中心放在字串中间、方向顺着读的方向（字在矩形里是正的），宽 300、高 110
        // （字串弦长约 260、弯出约 70）
        const double dRad = midDeg * M_PI / 180.0;
        OcrTool tool;
        const ParamSet params(JsonNode::object({{"x", JsonNode::number(320 + 160 * std::cos(dRad))},
                                                {"y", JsonNode::number(240 - 160 * std::sin(dRad))},
                                                {"angle", JsonNode::number(outward ? midDeg - 90 : midDeg + 90)},
                                                {"w", JsonNode::number(300)},
                                                {"h", JsonNode::number(110)}}),
                              tool.params());
        const ToolResult result = runTool(tool, params, shotOf(arcImage(strText, midDeg, outward)), {}, 60000);
        if (!result.ok() && result.strReason.contains(QStringLiteral("授权"))) {
            QSKIP(qPrintable(result.strReason));
        }
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QCOMPARE(result.strText, strText);
    }

    // 20261128 ZJH 填了应有内容、读到的不对：判定里没定上下限也判 NG，原因说清读到的和应有的；
    // 别的项“还没定上下限”不能把它盖住（用户看到的是“定位分数还没定上下限”，内容不对被盖住）
    void wrongContentJudgedNg() {
        OcrTool tool;
        const ParamSet params = ocrParams(tool, {{"expect", JsonNode::string("LOT2026A8")}});
        const ShotImages images = shotOf(printImage(QStringLiteral("LOT2026A7")));
        const ToolResult read = runTool(tool, params, images);
        QVERIFY2(read.ok(), qPrintable(read.strReason));
        ToolRun locator;
        locator.nToolId = 1;
        locator.strName = QStringLiteral("轮廓匹配");
        locator.result.listItems.append({QStringLiteral("score"), 0.99, true, QStringLiteral("分数"), QString()});
        ToolRun ocr;
        ocr.nToolId = 2;
        ocr.strName = QStringLiteral("字符识别");
        ocr.result = read;
        const QList<ToolRun> listEarlier{locator, ocr};
        const Deadline deadline(5000);
        const ToolContext ctx{images, nullptr, Calib{}, 1, deadline, listEarlier, 100, 1};
        JudgeTool judge;
        const ToolResult judged = judge.run(ctx, ParamSet(JsonNode::object({}), judge.params()));
        QCOMPARE(judged.nStatus, tool_status::s_nJudgeNg);
        QVERIFY2(judged.strReason.contains(QStringLiteral("内容对不对")), qPrintable(judged.strReason));
        QVERIFY2(judged.strReason.contains(QStringLiteral("LOT2026A7")) &&
                     judged.strReason.contains(QStringLiteral("LOT2026A8")),
                 qPrintable(judged.strReason));
        // 20261128 ZJH 判定表里这一项显示缺省的 1 ~ 1
        bool bFound = false;
        for (const JudgedItem& item : judged.listJudged) {
            if (item.strKey == QStringLiteral("match")) {
                bFound = true;
                QVERIFY(item.bHasLimits);
                QCOMPARE(item.dLo, 1.0);
                QCOMPARE(item.dHi, 1.0);
                QVERIFY(!item.bPass);
            }
        }
        QVERIFY(bFound);
        // 20261128 ZJH 拍照位设了“超限 2 项及以上判 NG”：内容不对照样 NG（它不算超限项，不过就判）
        const ToolContext ctxTwo{images, nullptr, Calib{}, 1, deadline, listEarlier, 100, 1, {}, 2};
        const ToolResult judgedTwo = judge.run(ctxTwo, ParamSet(JsonNode::object({}), judge.params()));
        QCOMPARE(judgedTwo.nStatus, tool_status::s_nJudgeNg);
        QVERIFY2(judgedTwo.strReason.contains(QStringLiteral("内容对不对")), qPrintable(judgedTwo.strReason));
        // 20261128 ZJH 〔按最近 20 件定〕不碰内容对不对（近几件里有不对的，定出来会成 0 ~ 1，以后不对也判过）
        ParamSet judgeParams(JsonNode::object({}), judge.params());
        const ToolResult autoLimits =
            judge.doAction(QStringLiteral("autolimits"), ctx, judgeParams, QList<QList<ToolRun>>{listEarlier});
        Q_UNUSED(autoLimits);
        const JsonNode* pLimits = judgeParams.value(QStringLiteral("limits"));
        QVERIFY(pLimits && pLimits->find(QStringLiteral("1.score")));
        QVERIFY(!pLimits->find(QStringLiteral("2.match")));
        // 20261128 ZJH 内容对的：这一项过
        const ToolResult good = runTool(tool, ocrParams(tool, {{"expect", JsonNode::string("LOT2026A7")}}), images);
        ocr.result = good;
        const QList<ToolRun> listGood{ocr};
        const ToolContext ctxGood{images, nullptr, Calib{}, 1, deadline, listGood, 100, 1};
        const ToolResult judgedGood = judge.run(ctxGood, ParamSet(JsonNode::object({}), judge.params()));
        bool bGoodPass = false;
        for (const JudgedItem& item : judgedGood.listJudged) {
            bGoodPass = bGoodPass || (item.strKey == QStringLiteral("match") && item.bPass);
        }
        QVERIFY(bGoodPass);
    }

    // 20261128 ZJH 同一个工具矩形、圆环来回换着读（Deep OCR 找词设置跟着换），每次都读对
    void switchRectAndRing() {
        OcrTool tool;
        const ParamSet rect(JsonNode::object({{"x", JsonNode::number(320)},
                                              {"y", JsonNode::number(240)},
                                              {"w", JsonNode::number(460)},
                                              {"h", JsonNode::number(140)}}),
                            tool.params());
        const ParamSet ring(JsonNode::object({{"region", JsonNode::string("ring")},
                                              {"x", JsonNode::number(320)},
                                              {"y", JsonNode::number(240)},
                                              {"rIn", JsonNode::number(140)},
                                              {"rOut", JsonNode::number(182)}}),
                            tool.params());
        const ShotImages flat = shotOf(printImage(QStringLiteral("LOT2026A7")));
        const ShotImages arc = shotOf(arcImage(QStringLiteral("1710380562-LS-260812"), 45, true));
        for (int nRound = 0; nRound < 2; ++nRound) {
            const ToolResult r1 = runTool(tool, rect, flat, {}, 60000);
            if (!r1.ok() && r1.strReason.contains(QStringLiteral("授权"))) {
                QSKIP(qPrintable(r1.strReason));
            }
            QCOMPARE(r1.strText, QStringLiteral("LOT2026A7"));
            QCOMPARE(runTool(tool, ring, arc, {}, 60000).strText, QStringLiteral("1710380562-LS-260812"));
        }
    }

    // 20261128 ZJH 圆环上训字库加样本：字头朝向是自动时不加、说清（猜反了样本会全标错）；选定朝外能加
    void ringSampleNeedsDirection() {
        OcrTool tool;
        PrintLook look;
        ParamSet params(JsonNode::object({{"region", JsonNode::string("ring")},
                                          {"x", JsonNode::number(320)},
                                          {"y", JsonNode::number(240)},
                                          {"rIn", JsonNode::number(140)},
                                          {"rOut", JsonNode::number(182)},
                                          {"reader", JsonNode::string("custom")},
                                          {"sampleText", JsonNode::string("AB12CD")}}),
                        tool.params());
        const ShotImages images = shotOf(arcImage(QStringLiteral("AB12CD"), 90, true));
        const ToolResult autoDir = act(tool, QStringLiteral("addSample"), params, images);
        QVERIFY(!autoDir.ok());
        QVERIFY2(autoDir.strReason.contains(QStringLiteral("字头朝向")), qPrintable(autoDir.strReason));
        QVERIFY(params.models().value(QStringLiteral("trf")).isEmpty());
        params.set(QStringLiteral("textDir"), JsonNode::string(QStringLiteral("out")));
        const ToolResult added = act(tool, QStringLiteral("addSample"), params, images);
        QVERIFY2(added.ok(), qPrintable(added.strReason));
        QCOMPARE(params.number(QStringLiteral("sampleCount")), 6.0);
    }

    // 20261128 ZJH 不认识的字头朝向明确报，说清哪一项
    void badTextDir() {
        OcrTool tool;
        const ParamSet params(JsonNode::object({{"region", JsonNode::string("ring")},
                                                {"x", JsonNode::number(320)},
                                                {"y", JsonNode::number(240)},
                                                {"rIn", JsonNode::number(140)},
                                                {"rOut", JsonNode::number(182)},
                                                {"textDir", JsonNode::string("up")}}),
                              tool.params());
        const ToolResult result = runTool(tool, params, shotOf(arcImage(QStringLiteral("AB12"), 0, true)));
        QCOMPARE(result.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(result.strReason.contains(QStringLiteral("字头朝向")), qPrintable(result.strReason));
    }

    // 20261128 ZJH 现场图（设了 GW_OCR_REAL 才跑，指到“丝印-2”那一层）：圆形件边上一圈激光字，件在图上位置、转角
    // 每张都不一样。用例里找亮盘当定位（真软件里是定位工具），圆环套住字那一圈，缺省设置一张张读，全对
    void realRingImages() {
        const QString strRoot = qEnvironmentVariable("GW_OCR_REAL");
        if (strRoot.isEmpty()) {
            QSKIP("没设 GW_OCR_REAL");
        }
        const QList<std::pair<QString, QString>> listSets{
            {QStringLiteral("1mark"), QStringLiteral("1710380562-LS-260812")},
            {QStringLiteral("工mark"), QStringLiteral("1710375342-LS-202608")}};
        OcrTool tool;
        int nImages = 0;
        double dMaxMs = 0, dSumMs = 0;
        for (const auto& [strDir, strExpect] : listSets) {
            const QDir dir(QDir(strRoot).filePath(strDir));
            for (const QString& strFile : dir.entryList({QStringLiteral("*.bmp")}, QDir::Files, QDir::Name)) {
                const QString strPath = dir.filePath(strFile);
                HalconCpp::HImage hoImage(HalconCpp::HString(reinterpret_cast<const wchar_t*>(strPath.utf16())));
                // 20261128 ZJH 亮盘：最大的亮块的最小外接圆
                const HalconCpp::HRegion hoDisk =
                    hoImage.Threshold(200.0, 255.0).Connection().SelectShapeStd("max_area", 70);
                double dRow = 0, dCol = 0, dRad = 0;
                hoDisk.SmallestCircle(&dRow, &dCol, &dRad);
                Hlong nW = 0, nH = 0;
                hoImage.GetImageSize(&nW, &nH);
                const Image img =
                    Image::create(int(nW), int(nH), PixelFormat::Mono8, [&](int, uchar* p, qsizetype nStride) {
                        HalconCpp::HString strType;
                        Hlong nPw = 0, nPh = 0;
                        const uchar* pSrc = static_cast<const uchar*>(hoImage.GetImagePointer1(&strType, &nPw, &nPh));
                        for (Hlong y = 0; y < nPh; ++y) {
                            std::memcpy(p + y * nStride, pSrc + y * nPw, size_t(nPw));
                        }
                    });
                const ParamSet params(JsonNode::object({{"frame", JsonNode::string("tool:1")},
                                                        {"region", JsonNode::string("ring")},
                                                        {"x", JsonNode::number(0)},
                                                        {"y", JsonNode::number(0)},
                                                        {"rIn", JsonNode::number(dRad - 5)},
                                                        {"rOut", JsonNode::number(dRad + 40)}}),
                                      tool.params());
                const ToolResult result = runTool(tool, params, shotOf(img), Pose2D{dCol, dRow, 0}, 60000);
                if (!result.ok() && result.strReason.contains(QStringLiteral("授权"))) {
                    QSKIP(qPrintable(result.strReason));
                }
                QVERIFY2(result.ok(), qPrintable(strFile + QStringLiteral("：") + result.strReason));
                const double dMs = itemOf(result, QStringLiteral("ms")).value_or(-1);
                qInfo() << strDir << strFile << result.strText << dMs << "ms" << "最低置信度"
                        << itemOf(result, QStringLiteral("minConf")).value_or(-1);
                QCOMPARE(result.strText, strExpect);
                ++nImages;
                dSumMs += dMs;
                dMaxMs = std::max(dMaxMs, dMs);
            }
        }
        QVERIFY(nImages > 0);
        qInfo() << "现场图" << nImages << "张，平均" << dSumMs / nImages << "ms，最慢" << dMaxMs << "ms";
    }

    // 20261128 ZJH 现场图（设了 GW_OCR_REAL 才跑）：用户那样拿矩形框住弯的字（1mark 第 2 张，字在件的右上），
    // 缺省设置读对（以前当直的读成 A719380802LS-260813）
    void realCurvedInRect() {
        const QString strRoot = qEnvironmentVariable("GW_OCR_REAL");
        if (strRoot.isEmpty()) {
            QSKIP("没设 GW_OCR_REAL");
        }
        const QString strPath = QDir(strRoot).filePath(QStringLiteral("1mark/1-2.bmp"));
        HalconCpp::HImage hoImage(HalconCpp::HString(reinterpret_cast<const wchar_t*>(strPath.utf16())));
        Hlong nW = 0, nH = 0;
        hoImage.GetImageSize(&nW, &nH);
        const Image img = Image::create(int(nW), int(nH), PixelFormat::Mono8, [&](int, uchar* p, qsizetype nStride) {
            HalconCpp::HString strType;
            Hlong nPw = 0, nPh = 0;
            const uchar* pSrc = static_cast<const uchar*>(hoImage.GetImagePointer1(&strType, &nPw, &nPh));
            for (Hlong y = 0; y < nPh; ++y) {
                std::memcpy(p + y * nStride, pSrc + y * nPw, size_t(nPw));
            }
        });
        OcrTool tool;
        const ParamSet params(JsonNode::object({{"x", JsonNode::number(2560)},
                                                {"y", JsonNode::number(1360)},
                                                {"w", JsonNode::number(420)},
                                                {"h", JsonNode::number(260)}}),
                              tool.params());
        const ToolResult result = runTool(tool, params, shotOf(img), {}, 60000);
        if (!result.ok() && result.strReason.contains(QStringLiteral("授权"))) {
            QSKIP(qPrintable(result.strReason));
        }
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QCOMPARE(result.strText, QStringLiteral("1710380562-LS-260812"));
        // 20261128 ZJH 同一个工具再读两遍（模型已经准备好）看稳定以后的耗时，每遍都读对
        for (int nRound = 0; nRound < 2; ++nRound) {
            const ToolResult again = runTool(tool, params, shotOf(img), {}, 60000);
            QCOMPARE(again.strText, QStringLiteral("1710380562-LS-260812"));
            qInfo() << "矩形框弯字" << again.strText << "头一遍" << itemOf(result, QStringLiteral("ms")).value_or(-1)
                    << "ms，再读" << itemOf(again, QStringLiteral("ms")).value_or(-1) << "ms";
        }
    }

    // 20261126 ZJH 自己训字库：样本上的字和填的对不上数时不加、说清；三张图加进样本、训练，字库存进品种；
    // 用它读一张新排列的图读出原文；清空样本能撤（参数里的样本、字库跟着品种走）
    void trainOwnFont() {
        OcrTool tool;
        ParamSet params = ocrParams(tool, {{"reader", JsonNode::string("custom")}});
        PrintLook look;
        look.strFamily = QStringLiteral("Courier New");
        // 20261126 ZJH 还没训：读的时候明确说要先训
        const ToolResult untrained = runTool(tool, params, shotOf(printImage(QStringLiteral("GW25"), look)));
        QCOMPARE(untrained.nStatus, tool_status::s_nNotTrained);
        // 20261126 ZJH 填的字数和图上分出来的对不上：不加
        params.set(QStringLiteral("sampleText"), JsonNode::string(QStringLiteral("GW2")));
        const ToolResult wrong = act(tool, QStringLiteral("addSample"), params, shotOf(printImage("GW25", look)));
        QVERIFY(!wrong.ok());
        QVERIFY2(wrong.strReason.contains(QStringLiteral("对不上")), qPrintable(wrong.strReason));
        QVERIFY(params.models().value(QStringLiteral("trf")).isEmpty());
        // 20261126 ZJH 训练前没样本：说清
        QVERIFY(!act(tool, QStringLiteral("trainFont"), params, shotOf(printImage("GW25", look))).ok());
        for (const QString& strText : {QStringLiteral("GW25"), QStringLiteral("52WG"), QStringLiteral("W2G5")}) {
            params.set(QStringLiteral("sampleText"), JsonNode::string(strText));
            const ToolResult added = act(tool, QStringLiteral("addSample"), params, shotOf(printImage(strText, look)));
            QVERIFY2(added.ok(), qPrintable(added.strReason));
        }
        QCOMPARE(params.number(QStringLiteral("sampleCount")), 12.0);
        const ToolResult trained = act(tool, QStringLiteral("trainFont"), params, shotOf(printImage("GW25", look)));
        QVERIFY2(trained.ok(), qPrintable(trained.strReason));
        QVERIFY(!params.models().value(QStringLiteral("omc")).isEmpty());
        const ToolResult read = runTool(tool, params, shotOf(printImage(QStringLiteral("5G2W"), look)));
        QVERIFY2(read.ok(), qPrintable(read.strReason));
        QCOMPARE(read.strText, QStringLiteral("5G2W"));
        // 20261126 ZJH 清空样本：样本、字库、样本数都清掉
        QVERIFY(act(tool, QStringLiteral("clearSamples"), params, shotOf(printImage("GW25", look))).ok());
        QVERIFY(params.models().value(QStringLiteral("trf")).isEmpty());
        QVERIFY(params.models().value(QStringLiteral("omc")).isEmpty());
        QCOMPARE(params.number(QStringLiteral("sampleCount")), 0.0);
        // 20261126 ZJH 认字器不是自己训的：按训练按钮明确说
        ParamSet builtin = ocrParams(tool);
        const ToolResult notCustom = act(tool, QStringLiteral("addSample"), builtin, shotOf(printImage("GW25", look)));
        QVERIFY(!notCustom.ok());
        QVERIFY2(notCustom.strReason.contains(QStringLiteral("自己训")), qPrintable(notCustom.strReason));
    }

    // 20261126 ZJH 不认识的参数值明确报，说清哪一项；整拍时间到了回 −4；图没了回 −102；区域出图 −105
    void badInputs() {
        OcrTool tool;
        const ShotImages images = shotOf(printImage(QStringLiteral("AB12")));
        const ToolResult badReader =
            runTool(tool, ocrParams(tool, {{"reader", JsonNode::string("tesseract")}}), images);
        QCOMPARE(badReader.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(badReader.strReason.contains(QStringLiteral("认字器")), qPrintable(badReader.strReason));
        const ToolResult badMode = runTool(tool, ocrParams(tool, {{"matchMode", JsonNode::string("regex")}}), images);
        QCOMPARE(badMode.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(badMode.strReason.contains(QStringLiteral("核对方式")), qPrintable(badMode.strReason));
        const ToolResult badHeight = runTool(tool, ocrParams(tool, {{"charHeight", JsonNode::number(-3)}}), images);
        QCOMPARE(badHeight.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(badHeight.strReason.contains(QStringLiteral("字高")), qPrintable(badHeight.strReason));
        QCOMPARE(runTool(tool, ocrParams(tool), images, std::nullopt, 0).nStatus, tool_status::s_nTimeout);
        QCOMPARE(runTool(tool, ocrParams(tool), ShotImages{}).nStatus, tool_status::s_nNoImage);
        QCOMPARE(runTool(tool, ocrParams(tool, {{"x", JsonNode::number(620)}}), images).nStatus,
                 tool_status::s_nOutOfImage);
    }
};

// 20261126 ZJH 合成印字要用字体：起 QGuiApplication（不弹窗口）
int main(int argc, char* argv[]) {
    QGuiApplication app(argc, argv);
    TstOcrTool test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_ocr_tool.moc"
