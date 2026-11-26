// 20261123 ZJH 和 AlignSim 联调（docs/05 第 13 节验收 3）：AlignSim 当 PLC 跑 scripts/观微_握手.lua，
// 观微按方案设的 PLC 连上去，生产中受理 1000 次检测，回显、结果码、拍照号逐条核对；三菱 MC 和上位链路各跑一遍。
// 只在设了环境变量 GW_ALIGNSIM_DIR（AlignSim.exe 所在目录）时跑，没设跳过。
// AlignSim 的协议、端口改它的 config/app_config.json：跑前备份，跑完原样还回去。
// GW_ALIGNSIM_COUNT 改检测次数（缺省 1000）；GW_ALIGNSIM_SCRIPT 指定脚本（缺省 AlignSim 目录下 scripts/观微_握手.lua）。
#include <QtTest>

#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>

#include "AppController.h"

using namespace gw;

class TstAlignSim : public QObject {
    Q_OBJECT

private:
    // 20261123 ZJH 方案：图像源 + 假工具（5.5）+ 判定（5~6，OK）
    void makeProject(AppController& ctrl) {
        QString strErr;
        QVERIFY2(ctrl.newProject("联调线", "品种1", {{"工位1", 1}}, strErr), qPrintable(strErr));
        QVERIFY(ctrl.grab(strErr));
        const int nShot = ctrl.currentShotId();
        int nFake = 0;
        QVERIFY(ctrl.session().execute(
            "加假工具",
            [&](Document& doc, QString& e) {
                nFake = insertTool(doc, nShot, doc.project.listStations[0].listShots[0].listTools[0].nId, "fake",
                                   "测量", e);
                return nFake > 0 &&
                       setToolParams(doc, 1, nFake, JsonNode::object({{"value", JsonNode::number(5.5)}}), e);
            },
            strErr));
        ctrl.selectTool(nFake);
        // 20261125 ZJH 新拍照位自带判定（docs/11 Q1a）：选中它
        ctrl.gotoStep(QStringLiteral("判定"));
        QCOMPARE(ctrl.currentTool()->strType, QStringLiteral("judge"));
        QVERIFY(ctrl.setParam(
            ctrl.currentToolId(), "limits",
            JsonNode::object({{QStringLiteral("%1.value").arg(nFake),
                               JsonNode::object({{"lo", JsonNode::number(5)}, {"hi", JsonNode::number(6)}})}}),
            strErr));
        QCOMPARE(ctrl.doc()->project.listStations[0].nPlcBase, 100);  // 20261123 ZJH 脚本按 D100 起
    }

private Q_SLOTS:
    void run_data() {
        QTest::addColumn<QString>("kind");
        QTest::addColumn<int>("protocol");  // 20261123 ZJH AlignSim 的协议号：0 MC 3E 二进制、2 基恩士上位链路
        QTest::addColumn<int>("port");
        QTest::newRow("mc3e") << "mc3e" << 0 << 7110;
        QTest::newRow("kvlink") << "kvlink" << 2 << 8501;
        // 20261126 ZJH 第二批（待确认 400、401）：AlignSim 里这两种的协议号云端看不到，要本地设环境变量
        // GW_ALIGNSIM_PROTO_MCASCII、GW_ALIGNSIM_PROTO_MODBUS（app_config.json 里 comm.protocol 的值）才跑；
        // 端口缺省 7111、502，可用 GW_ALIGNSIM_PORT_MCASCII、GW_ALIGNSIM_PORT_MODBUS 改
        const auto envInt = [](const char* pName, int nDefault) {
            bool bOk = false;
            const int nValue = qEnvironmentVariable(pName).toInt(&bOk);
            return bOk ? nValue : nDefault;
        };
        QTest::newRow("mc3eascii") << "mc3eascii" << envInt("GW_ALIGNSIM_PROTO_MCASCII", -1)
                                   << envInt("GW_ALIGNSIM_PORT_MCASCII", 7111);
        QTest::newRow("modbus") << "modbus" << envInt("GW_ALIGNSIM_PROTO_MODBUS", -1)
                                << envInt("GW_ALIGNSIM_PORT_MODBUS", 502);
    }

    void run() {
        QFETCH(QString, kind);
        QFETCH(int, protocol);
        QFETCH(int, port);
        // 20261126 ZJH 没设协议号（第二批）：跳过
        if (protocol < 0) {
            QSKIP("没设这种协议在 AlignSim 里的协议号（GW_ALIGNSIM_PROTO_MCASCII / GW_ALIGNSIM_PROTO_MODBUS）");
        }
        const QString strDir = qEnvironmentVariable("GW_ALIGNSIM_DIR");
        // 20261123 ZJH 没设：跳过
        if (strDir.isEmpty() || !QFileInfo::exists(QDir(strDir).filePath("AlignSim.exe"))) {
            QSKIP("没设 GW_ALIGNSIM_DIR（AlignSim.exe 所在目录）");
        }
        const int nCount = qEnvironmentVariableIntValue("GW_ALIGNSIM_COUNT") > 0
                               ? qEnvironmentVariableIntValue("GW_ALIGNSIM_COUNT")
                               : 1000;
        // 20261123 ZJH AlignSim 的配置：备份，改协议、端口，跑完还原
        const QString strConfig = QDir(strDir).filePath("config/app_config.json");
        QFile fileConfig(strConfig);
        QVERIFY(fileConfig.open(QIODevice::ReadOnly));
        const QByteArray baBackup = fileConfig.readAll();
        fileConfig.close();
        auto restore = qScopeGuard([&] {
            QFile fileBack(strConfig);
            if (fileBack.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                fileBack.write(baBackup);
            }
        });
        QJsonObject objRoot = QJsonDocument::fromJson(baBackup).object();
        QJsonObject objComm = objRoot.value("comm").toObject();
        objComm["protocol"] = protocol;
        objComm["port"] = port;
        objComm["clientMode"] = false;
        objComm["autoStart"] = true;
        objRoot["comm"] = objComm;
        QVERIFY(fileConfig.open(QIODevice::WriteOnly | QIODevice::Truncate));
        fileConfig.write(QJsonDocument(objRoot).toJson());
        fileConfig.close();
        // 20261123 ZJH 脚本：把检测次数写进脚本开头（--run 传不了参数）
        // 20261123 ZJH 脚本在 AlignSim 仓库的 scripts/ 下；GW_ALIGNSIM_SCRIPT 可另指
        const QString strScript = qEnvironmentVariableIsSet("GW_ALIGNSIM_SCRIPT")
                                      ? qEnvironmentVariable("GW_ALIGNSIM_SCRIPT")
                                      : QDir(strDir).filePath("scripts/观微_握手.lua");
        QFile fileScript(strScript);
        QVERIFY2(fileScript.open(QIODevice::ReadOnly), qPrintable(strScript));
        const QByteArray baScript = QStringLiteral("GW_COUNT = %1\n").arg(nCount).toUtf8() + fileScript.readAll();
        const QString strScriptCopy = QDir(strDir).filePath("scripts/观微_握手_用例.lua");
        QFile fileCopy(strScriptCopy);
        QVERIFY(fileCopy.open(QIODevice::WriteOnly | QIODevice::Truncate));
        fileCopy.write(baScript);
        fileCopy.close();
        const QString strCsv = QDir(strDir).filePath("guanwei_handshake.csv");
        QFile::remove(strCsv);
        auto cleanFiles = qScopeGuard([&] {
            QFile::remove(strScriptCopy);
            QFile::remove(strCsv);
        });
        // 20261123 ZJH 观微：方案、PLC 设置、开始生产
        QTemporaryDir tmp;
        AppController ctrl(tmp.filePath("data"), nullptr, true);
        makeProject(ctrl);
        PlcSettings settings;
        settings.strKind = kind;
        settings.strHost = QStringLiteral("127.0.0.1");
        settings.nPort = port;
        QString strErr;
        QVERIFY2(ctrl.setPlcSettings(settings, strErr), qPrintable(strErr));
        QVERIFY2(ctrl.start(strErr), qPrintable(strErr));
        // 20261123 ZJH AlignSim：自动监听，启动后跑脚本
        QProcess procSim;
        procSim.setWorkingDirectory(strDir);
        procSim.start(QDir(strDir).filePath("AlignSim.exe"),
                      {QStringLiteral("--run"), QStringLiteral("观微_握手_用例")});
        QVERIFY(procSim.waitForStarted(10000));
        auto killSim = qScopeGuard([&] {
            procSim.kill();
            procSim.waitForFinished(5000);
        });
        QTRY_COMPARE_WITH_TIMEOUT(ctrl.plcState(), AppController::PlcState::Connected, 30000);
        // 20261123 ZJH 等脚本跑完（结果文件最后一行是汇总）
        QString strSummary;
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 60000 + nCount * 200) {
            QTest::qWait(500);
            QFile fileCsv(strCsv);
            if (fileCsv.open(QIODevice::ReadOnly)) {
                const QString strAll = QString::fromUtf8(fileCsv.readAll());
                const qsizetype nAt = strAll.indexOf(QStringLiteral("# 汇总"));
                if (nAt >= 0) {
                    strSummary = strAll.mid(nAt).trimmed();
                    break;
                }
            }
        }
        qInfo().noquote() << kind << strSummary;
        QVERIFY2(!strSummary.isEmpty(), "AlignSim 脚本没跑完");
        QVERIFY2(strSummary.contains(QStringLiteral("OK %1，").arg(nCount)), qPrintable(strSummary));
        QVERIFY2(strSummary.contains(QStringLiteral("回复不对或超时 0")), qPrintable(strSummary));
        QVERIFY2(strSummary.contains(QStringLiteral("心跳在涨")), qPrintable(strSummary));
        // 20261123 ZJH 观微这边：受理的检测都做了，没报 PLC 断开
        const int nShot = ctrl.currentShotId();
        QTRY_VERIFY_WITH_TIMEOUT(ctrl.stat(nShot).nOk >= nCount, 5000);
        for (const AppController::Alarm& alarm : ctrl.alarms()) {
            QVERIFY2(!alarm.strText.contains(QStringLiteral("PLC 断开")) &&
                         !alarm.strText.contains(QStringLiteral("没取走")),
                     qPrintable(alarm.strText));
        }
        // 20261123 ZJH 中途停掉 AlignSim 再开：观微报断开一次、自动重连
        procSim.kill();
        procSim.waitForFinished(5000);
        QTRY_COMPARE_WITH_TIMEOUT(ctrl.plcState(), AppController::PlcState::Disconnected, 10000);
        procSim.start(QDir(strDir).filePath("AlignSim.exe"), {});
        QVERIFY(procSim.waitForStarted(10000));
        QTRY_COMPARE_WITH_TIMEOUT(ctrl.plcState(), AppController::PlcState::Connected, 30000);
        // 20261123 ZJH 报警从通讯线程排进界面线程，晚一点才到
        auto countAlarms = [&ctrl](const QString& strPart) {
            int n = 0;
            for (const AppController::Alarm& alarm : ctrl.alarms()) {
                n += alarm.strText.contains(strPart) ? 1 : 0;
            }
            return n;
        };
        QTRY_COMPARE_WITH_TIMEOUT(countAlarms(QStringLiteral("重连上")), 1, 5000);
        QCOMPARE(countAlarms(QStringLiteral("PLC 断开")), 1);
        ctrl.stop();
    }
};

QTEST_MAIN(TstAlignSim)
#include "tst_alignsim.moc"
