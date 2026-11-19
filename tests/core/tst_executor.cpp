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

}  // namespace

// 20261119 ZJH 执行测试类
class TstExecutor : public QObject {
    Q_OBJECT

private:
    ToolRegistry m_registry;  // 20261119 ZJH 内置工具 + 测试判定

private Q_SLOTS:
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
        const int nLoc = appendTool(doc, nShot, "fake", "模板匹配", fake(tool_status::s_nNotFound));
        JsonNode params = fake(1, 0, 1.0);
        params.set("frame", JsonNode::string(QStringLiteral("tool:%1").arg(nLoc)));
        appendTool(doc, nShot, "fake", "找圆", params);
        ShotExecutor exec(m_registry);
        const ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        const ToolResult& follow = result.listPieces[0].listTools[2].result;
        QCOMPARE(follow.nStatus, tool_status::s_nNoLocator);
        QVERIFY2(follow.strReason.contains(QStringLiteral("模板匹配没找到")), qPrintable(follow.strReason));
        QVERIFY(follow.listItems.isEmpty());  // 20261119 ZJH 没计算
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
