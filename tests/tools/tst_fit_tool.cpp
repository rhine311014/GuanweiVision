// 20261126 ZJH 多点拟合用例：几个点拟合直线（角度、最大偏差、残差、线段两头）、拟合圆（直径、圆心、圆度）；
// 横竖标定比例不一样时按毫米算准；点不够、几个点在一条线上拟合不出圆、没选、不在前面、前面没找到、给不出点都明确报。
// 不依赖 HALCON
#include <QtTest>
#include <cmath>

#include "../../06检测工具/tools/src/FitTool.h"

using namespace gw;

namespace {

// 20261126 ZJH 一个前面工具的结果：id、名字、给出的点（不给 = 这个工具给不出点）
ToolRun earlier(int nId, const QString& strName, std::optional<QPointF> optPoint, bool bOk = true) {
    ToolRun run;
    run.nToolId = nId;
    run.strType = QStringLiteral("caliper");
    run.strName = strName;
    run.result.geo.optPoint = optPoint;
    if (!bOk) {
        run.result = ToolResult::failure(tool_status::s_nNotFound, QStringLiteral("没找到"));
    }
    return run;
}

// 20261126 ZJH 一串点各当成一个前面的工具（id 从 2 起）
QList<ToolRun> runsOf(const QList<QPointF>& listPoints) {
    QList<ToolRun> listRuns;
    for (int i = 0; i < listPoints.size(); ++i) {
        listRuns.append(earlier(i + 2, QStringLiteral("点%1").arg(i + 1), listPoints[i]));
    }
    return listRuns;
}

// 20261126 ZJH 跑多点拟合：拟合什么、选哪几个工具（id，0 = 这一个不选）
ToolResult runFit(const QString& strWhat, const QList<int>& listIds, const QList<ToolRun>& listEarlier,
                  Calib calib = {}) {
    FitTool tool;
    std::vector<JsonMember> vecMembers{{"what", JsonNode::string(strWhat)}};
    for (int i = 0; i < listIds.size(); ++i) {
        if (listIds[i] > 0) {
            vecMembers.push_back(
                {QStringLiteral("p%1").arg(i + 1), JsonNode::string(QStringLiteral("tool:%1").arg(listIds[i]))});
        }
    }
    const ParamSet params(JsonNode::object(std::move(vecMembers)), tool.params());
    const ShotImages images;
    const Deadline deadline(5000);
    const ToolContext ctx{images, nullptr, calib, 1, deadline, listEarlier, 100, 1, {}, 1};
    return tool.run(ctx, params);
}

// 20261126 ZJH 取一项的值；没有返回 NaN
double valueOf(const ToolResult& result, const char* pKey) {
    for (const ItemValue& item : result.listItems) {
        if (item.strKey == QLatin1String(pKey)) {
            return item.bValid ? item.dValue : std::nan("");
        }
    }
    return std::nan("");
}

}  // namespace

class TstFitTool : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261126 ZJH 参数声明：六个选点的下拉都有悬停说明，能选找角点、找矩形、多点拟合自己
    void decls() {
        FitTool tool;
        int nPoints = 0;
        for (const ParamDecl& decl : tool.params()) {
            QVERIFY2(!decl.strTip.isEmpty(), qPrintable(decl.strKey));
            if (decl.eKind == ParamKind::ToolRef) {
                ++nPoints;
                QVERIFY(decl.listOptions.contains(QStringLiteral("corner")) &&
                        decl.listOptions.contains(QStringLiteral("fit")) &&
                        decl.listOptions.contains(QStringLiteral("caliper")));
            }
        }
        QCOMPARE(nPoints, 6);
    }

    // 20261126 ZJH 直线：三个点正好在一条线上（往右上斜 26.565°），偏差 0；线段的两头是最靠外的两个点
    void lineExact() {
        const QList<ToolRun> listRuns = runsOf({{100, 200}, {200, 150}, {300, 100}});
        const ToolResult result = runFit("line", {2, 3, 4}, listRuns);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY(std::abs(valueOf(result, "angle") - std::atan2(50.0, 100.0) * 180 / M_PI) < 1e-6);
        QVERIFY(valueOf(result, "maxDev") < 1e-6);
        QVERIFY(valueOf(result, "rms") < 1e-6);
        QCOMPARE(valueOf(result, "points"), 3.0);
        QVERIFY(result.geo.optLine && result.geo.optPoint);
        const QLineF lineFound = *result.geo.optLine;
        // 20261126 ZJH 两头（不管哪头在前）
        const bool bForward = QLineF(lineFound.p1(), QPointF(100, 200)).length() < 1e-6 &&
                              QLineF(lineFound.p2(), QPointF(300, 100)).length() < 1e-6;
        const bool bBackward = QLineF(lineFound.p1(), QPointF(300, 100)).length() < 1e-6 &&
                               QLineF(lineFound.p2(), QPointF(100, 200)).length() < 1e-6;
        QVERIFY(bForward || bBackward);
        QVERIFY(QLineF(*result.geo.optPoint, QPointF(200, 150)).length() < 1e-6);
        // 20261126 ZJH 图上：一条线 + 三个点
        QCOMPARE(result.listGraphics.size(), 4);
        // 20261126 ZJH 两个点也能拟合；竖直的线角度是 90°
        const ToolResult vertical = runFit("line", {2, 3}, runsOf({{50, 10}, {50, 300}}));
        QVERIFY2(vertical.ok(), qPrintable(vertical.strReason));
        QVERIFY(std::abs(std::abs(valueOf(vertical, "angle")) - 90) < 1e-6);  // 20261126 ZJH 竖线：+90 或 −90 都是它
    }

    // 20261126 ZJH 直线：四个点，三个在 y = 100 上、一个偏出去 9；最大偏差、残差都大于 0，角度接近水平；
    // 中间空着没选的下拉不碍事
    void lineWithOutlier() {
        const QList<ToolRun> listRuns = runsOf({{0, 100}, {100, 100}, {200, 109}, {300, 100}});
        const ToolResult result = runFit("line", {2, 0, 3, 4, 0, 5}, listRuns);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QCOMPARE(valueOf(result, "points"), 4.0);
        QVERIFY(std::abs(valueOf(result, "angle")) < 2.0);
        QVERIFY(valueOf(result, "maxDev") > 5 && valueOf(result, "maxDev") < 9);
        QVERIFY(valueOf(result, "rms") > 1);
    }

    // 20261126 ZJH 圆：圆心 (200, 150)、半径 50 上的四个点、三个点；直径、圆心、圆度；给出圆和圆心
    void circleExact() {
        const QList<ToolRun> listRuns = runsOf({{250, 150}, {200, 100}, {150, 150}, {200, 200}});
        for (const QList<int>& listIds : {QList<int>{2, 3, 4, 5}, QList<int>{2, 3, 4}}) {
            const ToolResult result = runFit("circle", listIds, listRuns);
            QVERIFY2(result.ok(), qPrintable(result.strReason));
            QVERIFY(std::abs(valueOf(result, "diameter") - 100) < 1e-6);
            QVERIFY(std::abs(valueOf(result, "centerX") - 200) < 1e-6);
            QVERIFY(std::abs(valueOf(result, "centerY") - 150) < 1e-6);
            QVERIFY(valueOf(result, "roundness") < 1e-6);
            QVERIFY(result.geo.optCircle && std::abs(result.geo.optCircle->dRadius - 50) < 1e-6);
            QVERIFY(result.geo.optPoint && QLineF(*result.geo.optPoint, QPointF(200, 150)).length() < 1e-6);
        }
        // 20261126 ZJH 一个点往外偏 4：圆度大于 0
        const ToolResult bumpy =
            runFit("circle", {2, 3, 4, 5}, runsOf({{254, 150}, {200, 100}, {150, 150}, {200, 200}}));
        QVERIFY2(bumpy.ok(), qPrintable(bumpy.strReason));
        QVERIFY(valueOf(bumpy, "roundness") > 1);
        QVERIFY(std::abs(valueOf(bumpy, "diameter") - 102) < 3);
    }

    // 20261126 ZJH 横 0.02、竖 0.04 mm/px：毫米里圆心 (4, 4)、半径 1 的圆，像素里是个扁的；
    // 拟合出的直径乘平均比例 0.03 是 2 mm，圆心还是图像坐标
    void circleWithCalib() {
        QList<QPointF> listPoints;
        for (const double dAngle : {10.0, 100.0, 190.0, 280.0, 330.0}) {
            const double dXmm = 4 + std::cos(dAngle * M_PI / 180), dYmm = 4 + std::sin(dAngle * M_PI / 180);
            listPoints.append(QPointF(dXmm / 0.02, dYmm / 0.04));
        }
        const ToolResult result = runFit("circle", {2, 3, 4, 5, 6}, runsOf(listPoints), Calib{0.02, 0.04});
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY2(std::abs(valueOf(result, "diameter") * 0.03 - 2.0) < 1e-6,
                 qPrintable(QString::number(valueOf(result, "diameter") * 0.03)));
        QVERIFY(std::abs(valueOf(result, "centerX") - 200) < 1e-6);
        QVERIFY(std::abs(valueOf(result, "centerY") - 100) < 1e-6);
        QVERIFY(valueOf(result, "roundness") * 0.03 < 1e-6);
    }

    // 20261126 ZJH 拟合不了、取不到点都明确报
    void failures() {
        QList<ToolRun> listRuns = runsOf({{0, 0}, {100, 0}, {200, 0}});
        const ToolResult tooFewLine = runFit("line", {2}, listRuns);
        QCOMPARE(tooFewLine.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(tooFewLine.strReason.contains(QStringLiteral("至少要选 2 个点")), qPrintable(tooFewLine.strReason));
        const ToolResult tooFewCircle = runFit("circle", {2, 3}, listRuns);
        QVERIFY2(tooFewCircle.strReason.contains(QStringLiteral("至少要选 3 个点")),
                 qPrintable(tooFewCircle.strReason));
        // 20261126 ZJH 三个点在一条直线上：拟合不出圆
        const ToolResult collinear = runFit("circle", {2, 3, 4}, listRuns);
        QCOMPARE(collinear.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(collinear.strReason.contains(QStringLiteral("一条直线上")), qPrintable(collinear.strReason));
        // 20261126 ZJH 两个点在同一个地方：定不出直线
        const ToolResult samePoint = runFit("line", {2, 3}, runsOf({{5, 5}, {5, 5}}));
        QVERIFY2(samePoint.strReason.contains(QStringLiteral("同一个地方")), qPrintable(samePoint.strReason));
        const ToolResult gone = runFit("line", {2, 9}, listRuns);
        QVERIFY2(gone.strReason.contains(QStringLiteral("不在多点拟合前面")), qPrintable(gone.strReason));
        const ToolResult badWhat = runFit("magic", {2, 3}, listRuns);
        QVERIFY2(badWhat.strReason.contains(QStringLiteral("拟合什么")), qPrintable(badWhat.strReason));
        // 20261126 ZJH 前面那个工具没找到：回“没找到”，说是谁
        listRuns[1] = earlier(3, QStringLiteral("卡尺B"), {}, false);
        const ToolResult notFound = runFit("line", {2, 3}, listRuns);
        QCOMPARE(notFound.nStatus, tool_status::s_nNotFound);
        QVERIFY2(notFound.strReason.contains(QStringLiteral("卡尺B")), qPrintable(notFound.strReason));
        // 20261126 ZJH 评审改：前面那个工具是在圆环展开后的图上量的，多点拟合自己在原图上：不是同一张图上的点
        listRuns[1] = earlier(3, QStringLiteral("展开图上的卡尺"), QPointF(100, 0));
        listRuns[1].nSpaceId = 7;
        const ToolResult otherImage = runFit("line", {2, 3}, listRuns);
        QCOMPARE(otherImage.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(otherImage.strReason.contains(QStringLiteral("隔着圆环展开")), qPrintable(otherImage.strReason));
        // 20261126 ZJH 前面那个工具成功了但给不出点
        listRuns[1] = earlier(3, QStringLiteral("判定"), {});
        const ToolResult noPoint = runFit("line", {2, 3}, listRuns);
        QVERIFY2(noPoint.strReason.contains(QStringLiteral("给不出点")), qPrintable(noPoint.strReason));
    }
};

QTEST_GUILESS_MAIN(TstFitTool)
#include "tst_fit_tool.moc"
