// 20261119 ZJH 执行用例（docs/04 P0“执行”）：空列表；工具失败后后续工具的行为；总超时；HALCON 异常被接成 −107；
// 另测框跟随失败回 −104、不认识的工具、本版本不支持的取图方式、缺参数用缺省值、有无判定工具的汇总
#include <QtTest>

#include "TestTools.h"
#include "gw/core/Executor.h"

using namespace gw;
using namespace gw::test;

namespace {

// 20261119 ZJH 假工具参数
JsonNode fake(int nStatus = 1, int nDelayMs = 0, double dValue = 0, const QString& strThrow = QStringLiteral("none")) {
    return JsonNode::object({{"status", JsonNode::number(nStatus)},
                             {"delayMs", JsonNode::number(nDelayMs)},
                             {"value", JsonNode::number(dValue)},
                             {"throw", JsonNode::string(strThrow)}});
}

// 20261119 ZJH 测试定位工具的参数：找没找到、位姿
JsonNode loc(int nStatus, double dX, double dY) {
    return JsonNode::object(
        {{"status", JsonNode::number(nStatus)}, {"x", JsonNode::number(dX)}, {"y", JsonNode::number(dY)}});
}

// 20261119 ZJH 探针的参数：跟随哪个定位工具（0 = 不跟随）
JsonNode probe(int nLocatorId) {
    return JsonNode::object({{"frame", JsonNode::string(nLocatorId ? QStringLiteral("tool:%1").arg(nLocatorId)
                                                                   : QStringLiteral("image"))}});
}

// 20261119 ZJH 取某个工具某一项的值；没有返回 NaN
double itemOf(const ToolResult& result, const QString& strKey) {
    for (const ItemValue& item : result.listItems) {
        if (item.strKey == strKey) {
            return item.dValue;
        }
    }
    return qQNaN();
}

}  // namespace

// 20261119 ZJH 执行测试类
class TstExecutor : public QObject {
    Q_OBJECT

private:
    ToolRegistry m_registry;  // 20261119 ZJH 内置工具 + 测试判定

private Q_SLOTS:
    // 20261123 ZJH 一拍要画的东西：各工具找到的图形（工具失败的画红）+ 每件一个 OK / NG 字
    void resultGraphicsOfShot() {
        ShotResult result;
        PieceResult piece;
        piece.eState = PieceState::Ng;
        piece.pose = Pose2D{50, 40, 0};
        ToolRun runOk;
        runOk.result.nStatus = tool_status::s_nOk;
        Graphic line;
        line.eKind = Graphic::Kind::Line;
        line.pt1 = QPointF(0, 0);
        line.pt2 = QPointF(10, 10);
        runOk.result.listGraphics = {line};
        ToolRun runFail = runOk;
        runFail.result.nStatus = tool_status::s_nNotFound;
        piece.listTools = {runOk, runFail};
        result.listPieces = {piece};
        const QList<Graphic> listGraphics = resultGraphics(result);
        QCOMPARE(listGraphics.size(), 3);
        QVERIFY(listGraphics[0].bOk);
        QVERIFY(!listGraphics[1].bOk);  // 20261123 ZJH 工具失败：红
        QCOMPARE(listGraphics[2].eKind, Graphic::Kind::Text);
        QCOMPARE(listGraphics[2].strText, QStringLiteral("NG"));
        QCOMPARE(listGraphics[2].pt1, QPointF(50, 40));
    }

    void initTestCase() { makeRegistry(m_registry); }

    // 20261119 ZJH 空工具列表：一件、结论“—”、码 0、不算合格
    void emptyList() {
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        QString strErr;
        QVERIFY(removeTool(doc, nSource, strErr));
        ShotExecutor exec(m_registry);
        const ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QCOMPARE(result.listPieces.size(), 1);  // 20261119 ZJH 内部结果永远是一串件
        QCOMPARE(result.eVerdict, Verdict::None);
        QCOMPARE(result.nCode, shot_code::s_nNone);
        QVERIFY(!result.bOk);
        QCOMPARE(result.listPieces[0].listTools.size(), 0);
    }

    // 20261119 ZJH 图像源：有图成功；没图 −102，原因说清是哪个工具
    void sourceTool() {
        int nShot = 0, nSource = 0;
        const Document doc = oneShotDoc(nShot, nSource);
        ShotExecutor exec(m_registry);
        ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QVERIFY(result.listPieces[0].listTools[0].result.ok());
        QCOMPARE(result.eVerdict, Verdict::None);  // 20261119 ZJH 没有判定工具
        result = exec.run(doc, 1, nShot, {}, Deadline(2000));
        QCOMPARE(result.listPieces[0].listTools[0].result.nStatus, tool_status::s_nNoImage);
        QCOMPARE(result.strReason, QStringLiteral("图像源：没有图"));
    }

    // 20261119 ZJH 工具失败后，后面不依赖它的工具照常跑；原因取第一条；没有判定工具时仍是“—”
    void failureThenContinue() {
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        const int nBad = appendTool(doc, nShot, "fake", "坏工具", fake(tool_status::s_nNotFound));
        const int nGood = appendTool(doc, nShot, "fake", "好工具", fake(1, 0, 3.5));
        ShotExecutor exec(m_registry);
        ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        const PieceResult& piece = result.listPieces[0];
        QCOMPARE(piece.listTools.size(), 3);
        QCOMPARE(piece.listTools[1].nToolId, nBad);
        QVERIFY(!piece.listTools[1].result.ok());
        QCOMPARE(piece.listTools[2].nToolId, nGood);
        QVERIFY(piece.listTools[2].result.ok());  // 20261119 ZJH 照常跑
        QCOMPARE(piece.listTools[2].result.listItems[0].dValue, 3.5);
        QVERIFY2(result.strReason.startsWith(QStringLiteral("坏工具：")), qPrintable(result.strReason));
        QCOMPARE(result.eVerdict, Verdict::None);
        // 20261119 ZJH 加上判定工具：任一工具失败 → NG；测量工具没找到当不良，码 2
        appendTool(doc, nShot, "judge", "判定");
        result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QCOMPARE(result.eVerdict, Verdict::Ng);
        QCOMPARE(result.nCode, shot_code::s_nNg);
        QVERIFY(result.strReason.startsWith(QStringLiteral("坏工具：")));
    }

    // 20261119 ZJH 判定：项都过 → OK、码 1；超限 → NG、原因是那一项；未训练 → 码 −8
    void judgeVerdict() {
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        const int nMeasure = appendTool(doc, nShot, "fake", "测量", fake(1, 0, 4.0));
        const QString strKey = QStringLiteral("%1.value").arg(nMeasure);
        const JsonNode limits = JsonNode::object(
            {{"limits", JsonNode::object({{strKey, JsonNode::object({{"lo", JsonNode::number(3.9)},
                                                                     {"hi", JsonNode::number(4.1)}})}})}});
        const int nJudge = appendTool(doc, nShot, "judge", "判定", limits);
        ShotExecutor exec(m_registry);
        ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QCOMPARE(result.eVerdict, Verdict::Ok);
        QVERIFY(result.bOk);
        QCOMPARE(result.nCode, shot_code::s_nOk);
        QVERIFY(result.strReason.isEmpty());
        QCOMPARE(result.listPieces[0].listItems.size(), 1);
        QCOMPARE(result.listPieces[0].eState, PieceState::Ok);
        QString strErr;
        QVERIFY(setToolParams(doc, 1, nMeasure, fake(1, 0, 4.5), strErr));
        result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QCOMPARE(result.eVerdict, Verdict::Ng);
        QCOMPARE(result.nCode, shot_code::s_nNg);
        QVERIFY2(result.strReason.startsWith(QStringLiteral("判定：")), qPrintable(result.strReason));
        QVERIFY(!result.listPieces[0].listItems[0].bPass);
        QVERIFY(setToolParams(doc, 1, nMeasure, fake(tool_status::s_nNotTrained), strErr));
        result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QCOMPARE(result.nCode, shot_code::s_nNotTrained);
        Q_UNUSED(nJudge);
    }

    // 20261119 ZJH 框跟随的工具失败：跟随它的工具不计算，直接 −104
    void followFailedLocator() {
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        const int nLoc = appendTool(doc, nShot, "fake", "轮廓匹配", fake(tool_status::s_nNotFound));
        JsonNode params = fake(1, 0, 1.0);
        params.set("frame", JsonNode::string(QStringLiteral("tool:%1").arg(nLoc)));
        appendTool(doc, nShot, "fake", "找圆", params);
        ShotExecutor exec(m_registry);
        const ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        const ToolResult& follow = result.listPieces[0].listTools[2].result;
        QCOMPARE(follow.nStatus, tool_status::s_nNoLocator);
        QVERIFY2(follow.strReason.contains(QStringLiteral("轮廓匹配没找到")), qPrintable(follow.strReason));
        QVERIFY(follow.listItems.isEmpty());  // 20261119 ZJH 没计算
    }

    // 20261119 ZJH 两个定位工具：跟随的工具拿到的是 frame 指的那个的位姿，不是离它最近的那个
    void followNamedLocator() {
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        const int nLocA = appendTool(doc, nShot, "tloc", "定位甲", loc(1, 10, 11));
        const int nLocB = appendTool(doc, nShot, "tloc", "定位乙", loc(1, 20, 21));
        appendTool(doc, nShot, "tprobe", "跟甲", probe(nLocA));
        appendTool(doc, nShot, "tprobe", "跟乙", probe(nLocB));
        ShotExecutor exec(m_registry);
        ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        const QList<ToolRun>& listRuns = result.listPieces[0].listTools;
        QCOMPARE(itemOf(listRuns[3].result, "poseX"), 10.0);  // 20261119 ZJH 乙离得更近，但跟的是甲
        QCOMPARE(itemOf(listRuns[3].result, "poseY"), 11.0);
        QCOMPARE(itemOf(listRuns[4].result, "poseX"), 20.0);
        QCOMPARE(itemOf(listRuns[4].result, "poseY"), 21.0);
    }

    // 20261119 ZJH 中间夹一个没找到的定位工具：跟甲的照样拿到甲的位姿；跟乙的 −104 且原因点名乙
    void followPastFailedLocator() {
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        const int nLocA = appendTool(doc, nShot, "tloc", "定位甲", loc(1, 10, 11));
        const int nLocB = appendTool(doc, nShot, "tloc", "定位乙", loc(tool_status::s_nNotFound, 0, 0));
        appendTool(doc, nShot, "tprobe", "跟甲", probe(nLocA));
        appendTool(doc, nShot, "tprobe", "跟乙", probe(nLocB));
        appendTool(doc, nShot, "tprobe", "不跟随", probe(0));
        ShotExecutor exec(m_registry);
        const ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        const QList<ToolRun>& listRuns = result.listPieces[0].listTools;
        QVERIFY(listRuns[3].result.ok());
        QCOMPARE(itemOf(listRuns[3].result, "hasPose"), 1.0);
        QCOMPARE(itemOf(listRuns[3].result, "poseX"), 10.0);  // 20261119 ZJH 以前这里拿到的是空位姿
        QCOMPARE(listRuns[4].result.nStatus, tool_status::s_nNoLocator);
        QVERIFY2(listRuns[4].result.strReason.contains(QStringLiteral("定位乙没找到")),
                 qPrintable(listRuns[4].result.strReason));
        QVERIFY(listRuns[4].result.listItems.isEmpty());  // 20261119 ZJH 没计算
        QVERIFY(listRuns[5].result.ok());                 // 20261119 ZJH 不跟随的照常跑
    }

    // 20261119 ZJH 跟随的定位工具排在自己后面（还没跑）：−104，不拿别人的位姿凑数
    void followLocatorNotRunYet() {
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        appendTool(doc, nShot, "tloc", "定位甲", loc(1, 10, 11));
        const int nProbe = appendTool(doc, nShot, "tprobe", "探针");
        const int nLocB = appendTool(doc, nShot, "tloc", "定位乙", loc(1, 20, 21));
        QString strErr;
        QVERIFY(setToolParams(doc, 1, nProbe, probe(nLocB), strErr));
        ShotExecutor exec(m_registry);
        const ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QCOMPARE(result.listPieces[0].listTools[2].result.nStatus, tool_status::s_nNoLocator);
    }

    // 20261119 ZJH 正式注册表里没有假工具：方案里写了它要明确报“没有”，不许悄悄当成功
    void productionRegistryHasNoFakeTool() {
        ToolRegistry registry;
        QString strErr;
        QVERIFY2(registerBuiltinTools(registry, strErr), qPrintable(strErr));
        for (const ToolTypeInfo& info : registry.all()) {
            QVERIFY2(info.strType != QStringLiteral("fake"), "正式注册表里不该有假工具");
        }
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        appendTool(doc, nShot, "fake", "混进来的", fake(1, 0, 1.0));
        ShotExecutor exec(registry);
        const ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        const ToolResult& run = result.listPieces[0].listTools[1].result;
        QVERIFY(!run.ok());
        QVERIFY2(run.strReason.contains(QStringLiteral("没有“fake”")), qPrintable(run.strReason));
        QVERIFY(!result.bOk);
    }

    // 20261119 ZJH 总超时：假工具要 5 秒，200 ms 时该拍返回 −4，后面的工具没跑；下一拍照常
    void totalTimeout() {
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        const int nSlow = appendTool(doc, nShot, "fake", "慢工具", fake(1, 5000));
        appendTool(doc, nShot, "fake", "后面的", fake(1, 0, 2.0));
        ShotExecutor exec(m_registry);
        QElapsedTimer timer;
        timer.start();
        ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(200));
        QVERIFY2(timer.elapsed() < 600, qPrintable(QString::number(timer.elapsed())));
        QCOMPARE(result.nCode, shot_code::s_nTimeout);
        QCOMPARE(result.eVerdict, Verdict::Ng);
        QCOMPARE(result.listPieces[0].listTools[1].result.nStatus, tool_status::s_nTimeout);
        QCOMPARE(result.listPieces[0].listTools[2].result.nStatus, tool_status::s_nTimeout);  // 20261119 ZJH 没来得及跑
        // 20261119 ZJH 下一拍照常
        QString strErr;
        QVERIFY(setToolParams(doc, 1, nSlow, fake(1, 0), strErr));
        result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(200));
        QVERIFY(result.listPieces[0].listTools[2].result.ok());
        QCOMPARE(result.nCode, shot_code::s_nNone);
    }

    // 20261119 ZJH 异常：HALCON 异常由工具接成 −107；标准异常由执行器兜底接成 −107；进程不崩
    void exceptions() {
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        appendTool(doc, nShot, "fake", "抛标准异常", fake(1, 0, 0, "std"));
        appendTool(doc, nShot, "fake", "抛 HALCON 异常", fake(1, 0, 0, "halcon"));
        ShotExecutor exec(m_registry);
        const ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        const ToolResult& std1 = result.listPieces[0].listTools[1].result;
        const ToolResult& hal = result.listPieces[0].listTools[2].result;
        QCOMPARE(std1.nStatus, tool_status::s_nCalcFailed);
        QVERIFY(std1.strReason.startsWith(QStringLiteral("计算失败")));
        QCOMPARE(hal.nStatus, tool_status::s_nCalcFailed);
        // 20261119 ZJH 有 HALCON 时由工具守卫接住，原因带 HALCON 字样
        if (toolsHaveHalcon()) {
            QVERIFY2(hal.strReason.contains(QStringLiteral("HALCON")), qPrintable(hal.strReason));
        }
    }

    // 20261119 ZJH 不认识的工具、本版本不可用的工具：失败并说明，不崩
    void unknownTools() {
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        appendTool(doc, nShot, "zzz", "外星工具");
        appendTool(doc, nShot, "blob", "斑点");
        ShotExecutor exec(m_registry);
        const ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QVERIFY2(result.listPieces[0].listTools[1].result.strReason.contains(QStringLiteral("没有“zzz”")),
                 qPrintable(result.listPieces[0].listTools[1].result.strReason));
        QVERIFY(result.listPieces[0].listTools[2].result.strReason.contains(QStringLiteral("还不能用")));
    }

    // 20261119 ZJH 连拍、线扫、料盘本版本不支持：明确报 −2，不崩
    void unsupportedModes() {
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        findShot(doc.project, nShot)->acquire.strMode = QStringLiteral("burst");
        ShotExecutor exec(m_registry);
        ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QCOMPARE(result.nCode, shot_code::s_nBadParam);
        QVERIFY(result.strReason.contains(QStringLiteral("不支持")));
        findShot(doc.project, nShot)->acquire.strMode = QStringLiteral("single");
        findShot(doc.project, nShot)->strPieces = QStringLiteral("tray");
        result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QCOMPARE(result.nCode, shot_code::s_nBadParam);
        result = exec.run(doc, 9, nShot, {grayFrame()}, Deadline(2000));  // 20261119 ZJH 品种不存在
        QCOMPARE(result.nCode, shot_code::s_nBadParam);
    }

    // 20261119 ZJH 方案加了工具而品种里没有它的参数：用声明的缺省值，不报错
    void defaultsWhenRecipeLacksParams() {
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        appendTool(doc, nShot, "fake", "新工具");  // 20261119 ZJH 不写参数
        ShotExecutor exec(m_registry);
        const ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        const ToolResult& tool = result.listPieces[0].listTools[1].result;
        QVERIFY(tool.ok());
        QCOMPARE(tool.listItems[0].dValue, 0.0);
    }

    // 20261119 ZJH 记录行：含时间、工位、拍照号、品种、结果、原因、各项数值、耗时
    void recordJson() {
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        const int nMeasure = appendTool(doc, nShot, "fake", "测量", fake(1, 0, 4.0));
        ShotExecutor exec(m_registry);
        ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        result.nSeq = 7;
        const QJsonObject obj = result.toRecordJson();
        for (const char* pKey :
             {"time", "seq", "station", "shotNo", "recipe", "result", "reason", "pieces", "msInspect"}) {
            QVERIFY2(obj.contains(QLatin1String(pKey)), pKey);
        }
        QCOMPARE(obj["result"].toString(), QStringLiteral("—"));
        QCOMPARE(obj["pieces"]
                     .toArray()[0]
                     .toObject()["values"]
                     .toObject()[QStringLiteral("%1.value").arg(nMeasure)]
                     .toDouble(),
                 4.0);
    }
};

QTEST_GUILESS_MAIN(TstExecutor)
#include "tst_executor.moc"
