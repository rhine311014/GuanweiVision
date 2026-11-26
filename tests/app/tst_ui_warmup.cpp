// 20261126 ZJH 深度学习预热（待确认 320，用户 2026-11-26 定“加预热”）：开始生产先把模型载好、空跑一次，第一拍不因载模型
// 超时；预热失败（TensorRT 包选了 CPU）报警说清哪个工具、开始被拦住；生产中 PLC 换品种先预热、好了才换，没好回失败、
// 品种不变（TCP 假 PLC 扮演机台）。要本机的测试模型包（GW_DL_PACKAGES 或 QuartzDeepLearningTool 的 _deploy_out），没有就跳过
#include <QtTest>

#include "AppController.h"
#include "PlcTestServer.h"
#include "gw/core/FakePlc.h"
#include "gw/core/PlcMap.h"
#include "gw/core/PlcSettings.h"
#include "gw/tools/Builtin.h"

using namespace gw;
using gw::test::PlcTestServer;

namespace {

constexpr int s_nBase = 100;  // 20261126 ZJH 新建方案的工位 1 基址（缺省 100）

// 20261126 ZJH 扮演 PLC 发一条指令并等回复（同 tst_ui_plc）；返回结果码，等不到返回 −999
int send(PlcTestServer& server, int nCode, qint32 nParam1, int nTimeoutMs = 20000) {
    server.setWord(s_nBase + plc::s_nVisionTrigger, 0);
    server.setDword(s_nBase + plc::s_nParam1, nParam1);
    server.setWord(s_nBase + plc::s_nCommand, static_cast<quint16>(nCode));
    server.setWord(s_nBase + plc::s_nPlcTrigger, 1);
    QElapsedTimer timer;
    timer.start();
    while (server.word(s_nBase + plc::s_nVisionTrigger) != 1) {
        if (timer.elapsed() > nTimeoutMs) {
            return -999;
        }
        QTest::qWait(5);
    }
    const int nResult = static_cast<qint16>(server.word(s_nBase + plc::s_nResultCode));
    server.setWord(s_nBase + plc::s_nVisionTrigger, 0);
    return nResult;
}

// 20261126 ZJH 某个测试包的目录；没有返回空
QString packageOf(const QString& strName) {
    QString strRoot = qEnvironmentVariable("GW_DL_PACKAGES");
    if (strRoot.isEmpty()) {
        strRoot = QStringLiteral("E:/DevelopmentTools/QuartzDeepLearningTool/testdata/_deploy_out");
    }
    const QString strDir = strRoot + QLatin1Char('/') + strName;
    return QFileInfo::exists(strDir + QStringLiteral("/manifest.json")) ? strDir : QString();
}

}  // namespace

class TstUiWarmup : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_tmp;  // 20261126 ZJH 数据根
    std::unique_ptr<AppController> m_pCtrl;
    int m_nDl = 0;           // 20261126 ZJH 深度学习工具
    int m_nGoodRecipe = 0;   // 20261126 ZJH 能用的品种
    int m_nBadRecipe = 0;    // 20261126 ZJH TensorRT 包选了 CPU 的品种
    int m_nGoodRecipe2 = 0;  // 20261126 ZJH 另一个能用的品种（PLC 换过去）
    QStringList m_listAlarms;
    std::unique_ptr<PlcTestServer> m_pServer;  // 20261126 ZJH 扮演 PLC

    // 20261126 ZJH 在当前品种里给深度学习工具导入一个包、设设备
    void importPackage(const QString& strDir, const QString& strDevice) {
        QString strErr;
        QVERIFY2(m_pCtrl->setParam(m_nDl, QStringLiteral("device"), JsonNode::string(strDevice), strErr),
                 qPrintable(strErr));
        QVERIFY2(m_pCtrl->setParam(m_nDl, QStringLiteral("packageDir"), JsonNode::string(strDir), strErr),
                 qPrintable(strErr));
        m_pCtrl->runAction(m_nDl, QStringLiteral("import"), strErr);  // 20261126 ZJH 坏品种导入后在钉图上会跑失败
        QVERIFY(!m_pCtrl->paramsOf(*m_pCtrl->currentTool()).text(QStringLiteral("package")).isEmpty());
    }

private Q_SLOTS:
    void initTestCase() {
        QString strWhy;
        if (!toolsHaveHalcon() || !halconRuntimeOk(strWhy)) {
            QSKIP("本机没有 HALCON");
        }
        const QString strGood = packageOf(QStringLiteral("异常检测（含缺陷样本）_20260923-004148"));
        const QString strFp16 = packageOf(QStringLiteral("分类_fp16"));
        if (strGood.isEmpty() || strFp16.isEmpty()) {
            QSKIP("没有测试模型包");
        }
        QVERIFY(m_tmp.isValid());
        FakePlc::instance().clear();
        m_pCtrl = std::make_unique<AppController>(m_tmp.filePath("data"));
        connect(m_pCtrl.get(), &AppController::alarmRaised, this,
                [this](const QString& strText) { m_listAlarms << strText; });
        m_pCtrl->setProductionIntervalMs(200);
        QString strErr;
        QVERIFY2(m_pCtrl->newProject("预热", "好的", {{"工位1", 1}}, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        m_pCtrl->selectTool(m_pCtrl->currentShot()->listTools[0].nId);
        QVERIFY2(m_pCtrl->addTool("dl", strErr), qPrintable(strErr));
        m_nDl = m_pCtrl->currentToolId();
        m_nGoodRecipe = m_pCtrl->currentRecipeNo();
        importPackage(strGood, QStringLiteral("auto"));
        // 20261126 ZJH 另一个能用的品种（照抄）、一个坏品种（TensorRT 包、设备选 CPU）
        QVERIFY2(m_pCtrl->newRecipe("好的2", true, strErr), qPrintable(strErr));
        m_nGoodRecipe2 = m_pCtrl->currentRecipeNo();
        QVERIFY2(m_pCtrl->newRecipe("坏的", true, strErr), qPrintable(strErr));
        m_nBadRecipe = m_pCtrl->currentRecipeNo();
        m_pCtrl->selectTool(m_nDl);
        importPackage(strFp16, QStringLiteral("cpu"));
        // 20261126 ZJH 接上 PLC（检测、换品种都由它发）
        m_pServer = std::make_unique<PlcTestServer>(PlcTestServer::Kind::Mc);
        QVERIFY(m_pServer->listen());
        PlcSettings settings;
        settings.strKind = QStringLiteral("mc3e");
        settings.strHost = QStringLiteral("127.0.0.1");
        settings.nPort = m_pServer->port();
        settings.strDevice = QStringLiteral("D");
        settings.nAckTimeoutMs = 2000;
        QVERIFY2(m_pCtrl->setPlcSettings(settings, strErr), qPrintable(strErr));
        QTRY_COMPARE_WITH_TIMEOUT(m_pCtrl->plcState(), AppController::PlcState::Connected, 3000);
    }

    // 20261126 ZJH 坏品种开始生产：预热失败，开始被拦住，报警说清哪个工具
    void badPackageBlocksStart() {
        QString strErr;
        QVERIFY2(m_pCtrl->switchRecipe(m_nBadRecipe, strErr), qPrintable(strErr));
        m_listAlarms.clear();
        QVERIFY(!m_pCtrl->start(strErr));
        QVERIFY(!m_pCtrl->running());
        QVERIFY2(strErr.contains(QStringLiteral("「深度学习」")) && strErr.contains(QStringLiteral("GPU")),
                 qPrintable(strErr));
        QVERIFY2(!m_listAlarms.isEmpty() && m_listAlarms.last().contains(QStringLiteral("深度学习")),
                 qPrintable(m_listAlarms.join('|')));
    }

    // 20261126 ZJH 好品种开始生产：先预热，第一拍深度学习就跑成（没因载模型超时）
    void firstShotAfterWarm() {
        QString strErr;
        QVERIFY2(m_pCtrl->switchRecipe(m_nGoodRecipe, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        const int nShot = m_pCtrl->currentShotId();
        const int nCode = send(*m_pServer, plc::s_nCmdDetect, 1);  // 20261126 ZJH 开始后第一拍
        QVERIFY2(nCode == shot_code::s_nOk || nCode == shot_code::s_nNg, qPrintable(QString::number(nCode)));
        QTRY_VERIFY_WITH_TIMEOUT(m_pCtrl->lastOutput(nShot), 10000);
        const ShotResult& result = *m_pCtrl->lastOutput(nShot)->pResult;
        QCOMPARE(result.nSeq, quint64(1));  // 20261126 ZJH 看的就是第一拍
        bool bFound = false;
        for (const ToolRun& run : result.listPieces.first().listTools) {
            if (run.nToolId == m_nDl) {
                bFound = true;
                QVERIFY2(run.result.ok(), qPrintable(run.result.strReason));
                qInfo() << "第一拍深度学习用时" << run.result.dMs << "ms";
            }
        }
        QVERIFY(bFound);
    }

    // 20261126 ZJH 生产中 PLC 换品种：换坏品种先预热、没好回失败、品种不变；换好品种回成功、品种换了
    void plcSwitchWaitsForWarm() {
        QVERIFY(m_pCtrl->running());
        m_listAlarms.clear();
        QCOMPARE(send(*m_pServer, plc::s_nCmdSwitchRecipe, m_nBadRecipe), shot_code::s_nBadParam);
        QCOMPARE(m_pCtrl->currentRecipeNo(), m_nGoodRecipe);
        QVERIFY(m_pCtrl->running());  // 20261126 ZJH 没换成，照旧品种接着生产
        QVERIFY2(!m_listAlarms.isEmpty() && m_listAlarms.last().contains(QStringLiteral("没换成")),
                 qPrintable(m_listAlarms.join('|')));
        QCOMPARE(send(*m_pServer, plc::s_nCmdSwitchRecipe, m_nGoodRecipe2), 1);
        QCOMPARE(m_pCtrl->currentRecipeNo(), m_nGoodRecipe2);
        const int nCode = send(*m_pServer, plc::s_nCmdDetect, 1);  // 20261126 ZJH 换过去的第一拍照样跑成
        QVERIFY2(nCode == shot_code::s_nOk || nCode == shot_code::s_nNg, qPrintable(QString::number(nCode)));
        m_pCtrl->stop();
    }

    void cleanupTestCase() {
        m_pCtrl.reset();
        m_pServer.reset();
    }
};

QTEST_MAIN(TstUiWarmup)
#include "tst_ui_warmup.moc"
