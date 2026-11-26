// 20261126 ZJH 变量计算用例：两个数的加、减、差多少、乘、除；选了的几个数的平均、最大、最小；自己写算式
// （优先级、括号、负号、函数、全角符号）；有标定时拿换成毫米后的数算、单位跟着走；没选、不在前面、前面没量到、
// 那一项没算出来、除以 0、算式看不懂都明确报。不依赖 HALCON
#include <QtTest>
#include <cmath>

#include "../../06检测工具/tools/src/CalcTool.h"

using namespace gw;

namespace {

// 20261126 ZJH 一个前面工具的结果：id、名字、几个输出项
ToolRun earlier(int nId, const QString& strName, const QList<ItemValue>& listItems, bool bOk = true) {
    ToolRun run;
    run.nToolId = nId;
    run.strType = QStringLiteral("caliper");
    run.strName = strName;
    run.result.listItems = listItems;
    if (!bOk) {
        run.result = ToolResult::failure(tool_status::s_nNotFound, QStringLiteral("没找到"));
    }
    return run;
}

// 20261126 ZJH 一个输出项
ItemValue item(const QString& strKey, double dValue, const QString& strUnit, bool bValid = true) {
    return {strKey, dValue, bValid, strKey, strUnit};
}

// 20261126 ZJH 跑变量计算：op、A ~ D 选的项（"<工具id>.<项键>"，空 = 不选）、算式
ToolResult runCalc(const QString& strOp, const QStringList& listPicks, const QList<ToolRun>& listEarlier,
                   const QString& strFormula = {}, Calib calib = {}) {
    CalcTool tool;
    std::vector<JsonMember> vecMembers{{"op", JsonNode::string(strOp)}, {"formula", JsonNode::string(strFormula)}};
    const QStringList listKeys{"a", "b", "c", "d"};
    for (int i = 0; i < listPicks.size() && i < 4; ++i) {
        if (!listPicks[i].isEmpty()) {
            vecMembers.push_back({listKeys[i], JsonNode::string(QStringLiteral("item:") + listPicks[i])});
        }
    }
    const ParamSet params(JsonNode::object(std::move(vecMembers)), tool.params());
    const ShotImages images;
    const Deadline deadline(5000);
    const ToolContext ctx{images, nullptr, calib, 1, deadline, listEarlier, 100, 1, {}, 1};
    return tool.run(ctx, params);
}

// 20261126 ZJH 结果那一项
const ItemValue& valueOf(const ToolResult& result) {
    static const ItemValue s_none;
    return result.listItems.isEmpty() ? s_none : result.listItems.first();
}

// 20261126 ZJH 两把卡尺（宽度 12.5、10）、一个找圆（直径 80、圆心 X）、一个找线（角度 30°，两边距离没算出来）
QList<ToolRun> sampleRuns() {
    return {earlier(2, QStringLiteral("卡尺A"), {item("width", 12.5, "px")}),
            earlier(3, QStringLiteral("卡尺B"), {item("width", 10, "px")}),
            earlier(4, QStringLiteral("找圆"), {item("diameter", 80, "px"), item("cx", 510, "px.x")}),
            earlier(5, QStringLiteral("找线"), {item("angle", 30, "°"), item("gap", 0, "px", false)})};
}

}  // namespace

class TstCalcTool : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261126 ZJH 两个数：减、加、差多少、乘、除；单位：同单位的加减沿用，长度乘长度是面积，除没有单位
    void twoValues() {
        const QList<ToolRun> listRuns = sampleRuns();
        const ToolResult sub = runCalc("sub", {"2.width", "3.width"}, listRuns);
        QVERIFY2(sub.ok(), qPrintable(sub.strReason));
        QCOMPARE(valueOf(sub).dValue, 2.5);
        QCOMPARE(valueOf(sub).strUnit, QStringLiteral("px"));
        QCOMPARE(valueOf(sub).strKey, QStringLiteral("value"));
        QCOMPARE(valueOf(runCalc("sub", {"3.width", "2.width"}, listRuns)).dValue, -2.5);
        QCOMPARE(valueOf(runCalc("absdiff", {"3.width", "2.width"}, listRuns)).dValue, 2.5);
        QCOMPARE(valueOf(runCalc("add", {"2.width", "3.width"}, listRuns)).dValue, 22.5);
        const ToolResult mul = runCalc("mul", {"2.width", "3.width"}, listRuns);
        QCOMPARE(valueOf(mul).dValue, 125.0);
        QCOMPARE(valueOf(mul).strUnit, QStringLiteral("px2"));
        const ToolResult div = runCalc("div", {"2.width", "3.width"}, listRuns);
        QCOMPARE(valueOf(div).dValue, 1.25);
        QCOMPARE(valueOf(div).strUnit, QString());
        // 20261126 ZJH 单位不一样（长度和角度）：照算，不带单位
        const ToolResult mixed = runCalc("add", {"2.width", "5.angle"}, listRuns);
        QCOMPARE(valueOf(mixed).dValue, 42.5);
        QCOMPARE(valueOf(mixed).strUnit, QString());
    }

    // 20261126 ZJH 平均、最大、最小：选了几个算几个
    void manyValues() {
        const QList<ToolRun> listRuns = sampleRuns();
        const ToolResult avg = runCalc("avg", {"2.width", "3.width", "4.diameter"}, listRuns);
        QVERIFY2(avg.ok(), qPrintable(avg.strReason));
        QVERIFY(std::abs(valueOf(avg).dValue - (12.5 + 10 + 80) / 3) < 1e-9);
        QCOMPARE(valueOf(avg).strUnit, QStringLiteral("px"));
        QCOMPARE(valueOf(runCalc("max", {"2.width", "3.width", "", "4.diameter"}, listRuns)).dValue, 80.0);
        QCOMPARE(valueOf(runCalc("min", {"2.width", "3.width", "", "4.diameter"}, listRuns)).dValue, 10.0);
        QCOMPARE(valueOf(runCalc("avg", {"", "3.width"}, listRuns)).dValue, 10.0);
        const ToolResult none = runCalc("avg", {}, listRuns);
        QCOMPARE(none.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(none.strReason.contains(QStringLiteral("一个都还没选")), qPrintable(none.strReason));
    }

    // 20261126 ZJH 有标定：拿换成毫米后的数算（界面上看到什么数就算什么数），单位是毫米；横竖比例不同时坐标按各自方向换
    void usesMillimetres() {
        const QList<ToolRun> listRuns = sampleRuns();
        const Calib calib{0.02, 0.04};
        const ToolResult sub = runCalc("sub", {"2.width", "3.width"}, listRuns, {}, calib);
        QVERIFY2(sub.ok(), qPrintable(sub.strReason));
        QVERIFY(std::abs(valueOf(sub).dValue - 2.5 * 0.03) < 1e-9);
        QCOMPARE(valueOf(sub).strUnit, QStringLiteral("mm"));
        const ToolResult mul = runCalc("mul", {"2.width", "3.width"}, listRuns, {}, calib);
        QCOMPARE(valueOf(mul).strUnit, QStringLiteral("mm²"));
        const ToolResult cx = runCalc("add", {"4.cx", "2.width"}, listRuns, {}, calib);
        QVERIFY(std::abs(valueOf(cx).dValue - (510 * 0.02 + 12.5 * 0.03)) < 1e-9);
        QCOMPARE(valueOf(cx).strUnit, QStringLiteral("mm"));
        // 20261126 ZJH 角度不换
        QCOMPARE(valueOf(runCalc("add", {"5.angle", "5.angle"}, listRuns, {}, calib)).dValue, 60.0);
        // 20261126 ZJH 没标定时坐标减坐标：单位写成 px
        QCOMPARE(valueOf(runCalc("sub", {"4.cx", "4.cx"}, listRuns)).strUnit, QStringLiteral("px"));
    }

    // 20261126 ZJH 自己写算式：优先级、括号、负号、函数、大小写、全角符号
    void formula() {
        const QList<ToolRun> listRuns = sampleRuns();
        const QStringList listPicks{"2.width", "3.width", "4.diameter"};
        const auto calc = [&](const QString& strFormula) {
            return runCalc("formula", listPicks, listRuns, strFormula);
        };
        QCOMPARE(valueOf(calc("(A + B) / 2 - C")).dValue, (12.5 + 10) / 2 - 80);
        QCOMPARE(valueOf(calc("a+b*2")).dValue, 32.5);
        QCOMPARE(valueOf(calc("-A + 0.5")).dValue, -12.0);
        QCOMPARE(valueOf(calc("abs(B - A) * 4")).dValue, 10.0);
        QCOMPARE(valueOf(calc("sqrt(C + 1)")).dValue, 9.0);
        QCOMPARE(valueOf(calc("max(A, B) - min(A, B)")).dValue, 2.5);
        QCOMPARE(valueOf(calc(QStringLiteral("A × B ÷ 5 − 1"))).dValue, 24.0);
        QCOMPARE(valueOf(calc(QStringLiteral("max(A，B)"))).dValue, 12.5);
        QCOMPARE(valueOf(calc("A")).strUnit, QString());
        // 20261126 ZJH 看不懂的都说清哪里
        const auto reason = [&](const QString& strFormula) {
            const ToolResult result = calc(strFormula);
            return result.ok() ? QStringLiteral("（算出来了）") : result.strReason;
        };
        QVERIFY2(reason("").contains(QStringLiteral("还没填")), qPrintable(reason("")));
        QVERIFY2(reason("A + ").contains(QStringLiteral("没写完")), qPrintable(reason("A + ")));
        QVERIFY2(reason("(A + B").contains(QStringLiteral("右括号")), qPrintable(reason("(A + B")));
        QVERIFY2(reason("A B").contains(QStringLiteral("看不懂")), qPrintable(reason("A B")));
        QVERIFY2(reason("A + D").contains(QStringLiteral("「D」还没选")), qPrintable(reason("A + D")));
        QVERIFY2(reason("sin(A)").contains(QStringLiteral("不认识")), qPrintable(reason("sin(A)")));
        QVERIFY2(reason("min(A)").contains(QStringLiteral("逗号")), qPrintable(reason("min(A)")));
        QVERIFY2(reason("A / (B - B)").contains(QStringLiteral("不是一个数")), qPrintable(reason("A / (B - B)")));
        QVERIFY2(reason("sqrt(B - A)").contains(QStringLiteral("不是一个数")), qPrintable(reason("sqrt(B - A)")));
        QVERIFY2(reason("A # B").contains(QStringLiteral("看不懂")), qPrintable(reason("A # B")));
        QVERIFY2(reason(QStringLiteral("（A）")).contains(QStringLiteral("看不懂")),
                 qPrintable(reason(QStringLiteral("（A）"))));
        QVERIFY2(reason("1.2.3 + A").contains(QStringLiteral("不是一个数")), qPrintable(reason("1.2.3 + A")));
        // 20261126 ZJH 评审改：除以 0、负数开方外面套了 min / max 也照样报（不让无穷大被盖成一个正常的数）
        QVERIFY2(reason("min(A / (B - B), 10)").contains(QStringLiteral("除数是 0")),
                 qPrintable(reason("min(A / (B - B), 10)")));
        QVERIFY2(reason("max(1, sqrt(B - A))").contains(QStringLiteral("负数开方")),
                 qPrintable(reason("max(1, sqrt(B - A))")));
        // 20261126 ZJH 评审改：括号、负号套太深、算式太长都明确报，不把栈用完
        QCOMPARE(
            valueOf(calc(QString(60, QLatin1Char('(')) + QStringLiteral("A") + QString(60, QLatin1Char(')')))).dValue,
            12.5);
        const QString strDeep = QString(200, QLatin1Char('(')) + QStringLiteral("A") + QString(200, QLatin1Char(')'));
        QVERIFY2(reason(strDeep).contains(QStringLiteral("套得太深")), qPrintable(reason(strDeep)));
        QVERIFY2(reason(QString(300, QLatin1Char('-')) + QStringLiteral("A")).contains(QStringLiteral("套得太深")),
                 "一串负号");
        QVERIFY2(reason(QString(100000, QLatin1Char('('))).contains(QStringLiteral("太长")), "十万个括号");
    }

    // 20261126 ZJH 取不到数都明确报：没选、选的工具不在前面、前面没量到、那一项没算出来、除以 0、算法不认识
    void failures() {
        QList<ToolRun> listRuns = sampleRuns();
        const ToolResult noA = runCalc("sub", {"", "3.width"}, listRuns);
        QCOMPARE(noA.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(noA.strReason.contains(QStringLiteral("「A」还没选")), qPrintable(noA.strReason));
        const ToolResult noB = runCalc("sub", {"2.width"}, listRuns);
        QVERIFY2(noB.strReason.contains(QStringLiteral("「B」还没选")), qPrintable(noB.strReason));
        const ToolResult gone = runCalc("sub", {"2.width", "9.width"}, listRuns);
        QCOMPARE(gone.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(gone.strReason.contains(QStringLiteral("不在变量计算前面")), qPrintable(gone.strReason));
        const ToolResult noItem = runCalc("sub", {"2.width", "5.gap"}, listRuns);
        QVERIFY2(noItem.strReason.contains(QStringLiteral("找线")), qPrintable(noItem.strReason));
        const ToolResult wrongKey = runCalc("sub", {"2.width", "3.diameter"}, listRuns);
        QVERIFY2(wrongKey.strReason.contains(QStringLiteral("卡尺B")), qPrintable(wrongKey.strReason));
        const ToolResult zero = runCalc("div", {"2.width", "5.gap"},
                                        {earlier(2, QStringLiteral("卡尺A"), {item("width", 3, "px")}),
                                         earlier(5, QStringLiteral("零"), {item("gap", 0, "px")})});
        QCOMPARE(zero.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(zero.strReason.contains(QStringLiteral("没法除")), qPrintable(zero.strReason));
        const ToolResult badOp = runCalc("magic", {"2.width", "3.width"}, listRuns);
        QVERIFY2(badOp.strReason.contains(QStringLiteral("算什么")), qPrintable(badOp.strReason));
        // 20261126 ZJH 前面那个工具这一件上没量到：回“没找到”（不是计算失败），说是谁
        listRuns[1] = earlier(3, QStringLiteral("卡尺B"), {}, false);
        const ToolResult notFound = runCalc("sub", {"2.width", "3.width"}, listRuns);
        QCOMPARE(notFound.nStatus, tool_status::s_nNotFound);
        QVERIFY2(notFound.strReason.contains(QStringLiteral("卡尺B")), qPrintable(notFound.strReason));
        // 20261126 ZJH 两个数的算法不看 C、D：C 选了个不在的工具也不碍事
        const ToolResult ignoreC = runCalc("sub", {"2.width", "2.width", "9.width"}, listRuns);
        QVERIFY2(ignoreC.ok(), qPrintable(ignoreC.strReason));
    }

    // 20261126 ZJH 选输出项的写法："item:<id>.<项键>" 来回一致；写法不对当没选
    void itemRefParam() {
        const ItemRef ref = ItemRef::fromParam(QStringLiteral("item:12.width"));
        QVERIFY(ref.isValid());
        QCOMPARE(ref.nToolId, 12);
        QCOMPARE(ref.strKey, QStringLiteral("width"));
        QCOMPARE(ref.toParam(), QStringLiteral("item:12.width"));
        QCOMPARE(ItemRef().toParam(), QString());
        for (const QString& strBad :
             {QString(), QStringLiteral("tool:12"), QStringLiteral("item:12"), QStringLiteral("item:.width"),
              QStringLiteral("item:x.width"), QStringLiteral("item:0.width"), QStringLiteral("item:12.")}) {
            QVERIFY2(!ItemRef::fromParam(strBad).isValid(), qPrintable(strBad));
        }
    }
};

QTEST_GUILESS_MAIN(TstCalcTool)
#include "tst_calc_tool.moc"
