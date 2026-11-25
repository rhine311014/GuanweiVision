// 20261123 ZJH 真相机连跑（docs/05 第 13 节验收 4）：海康相机软触发，AlignSim 当 PLC 按观微握手发检测（约每秒 5 拍），
// 跑满 GW_LONGRUN_SECONDS 秒（缺省 3600）。核对：PLC 发了几条就回了几条、回复全对；相机不丢帧、不掉线；
// 观微不报断开、没取走、多了一帧；进程内存（堆上在用的字节）首尾差 < 5%。
// 只在设了 GW_HIK_SERIAL（相机序列号）和 GW_ALIGNSIM_DIR（AlignSim.exe 所在目录）时跑，没设跳过。
// GW_ALIGNSIM_SCRIPT 指定脚本（缺省 AlignSim 目录下 scripts/观微_握手.lua）；GW_LONGRUN_PERIOD 两次检测间隔（缺省 200 ms）。
#include <QtTest>

#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>

#include "AppController.h"
#include "gw/core/ProcessStats.h"

using namespace gw;

class TstHikLongRun : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void run() {
        const QString strSerial = qEnvironmentVariable("GW_HIK_SERIAL");
        const QString strDir = qEnvironmentVariable("GW_ALIGNSIM_DIR");
        // 20261123 ZJH 没设：跳过
        if (strSerial.isEmpty() || strDir.isEmpty() || !QFileInfo::exists(QDir(strDir).filePath("AlignSim.exe"))) {
            QSKIP("没设 GW_HIK_SERIAL 或 GW_ALIGNSIM_DIR");
        }
        const int nSeconds = qEnvironmentVariableIntValue("GW_LONGRUN_SECONDS") > 0
                                 ? qEnvironmentVariableIntValue("GW_LONGRUN_SECONDS")
                                 : 3600;
        const int nPeriod =
            qEnvironmentVariableIsSet("GW_LONGRUN_PERIOD") ? qEnvironmentVariableIntValue("GW_LONGRUN_PERIOD") : 200;
        const int nPort = 7110;  // 20261123 ZJH MC 3E 二进制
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
        objComm["protocol"] = 0;
        objComm["port"] = nPort;
        objComm["clientMode"] = false;
        objComm["autoStart"] = true;
        objRoot["comm"] = objComm;
        QVERIFY(fileConfig.open(QIODevice::WriteOnly | QIODevice::Truncate));
        fileConfig.write(QJsonDocument(objRoot).toJson());
        fileConfig.close();
        // 20261123 ZJH 脚本：按时间跑、每条之间隔 nPeriod
        const QString strScript = qEnvironmentVariableIsSet("GW_ALIGNSIM_SCRIPT")
                                      ? qEnvironmentVariable("GW_ALIGNSIM_SCRIPT")
                                      : QDir(strDir).filePath("scripts/观微_握手.lua");
        QFile fileScript(strScript);
        QVERIFY2(fileScript.open(QIODevice::ReadOnly), qPrintable(strScript));
        const QByteArray baScript =
            QStringLiteral("GW_SECONDS = %1\nGW_PERIOD = %2\n").arg(nSeconds).arg(nPeriod).toUtf8() +
            fileScript.readAll();
        const QString strScriptCopy = QDir(strDir).filePath("scripts/观微_连跑_用例.lua");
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
        // 20261123 ZJH 观微：方案用这台海康相机（软触发），图像源 + 假测量 + 判定（OK），PLC 连 AlignSim
        QTemporaryDir tmp;
        AppController ctrl(tmp.filePath("data"), nullptr, true);
        QString strErr;
        QVERIFY2(ctrl.newProject("真相机连跑", "品种1", {{"工位1", 1}}, strErr), qPrintable(strErr));
        Camera cfg = ctrl.doc()->project.listCameras.first();
        cfg.strKind = QStringLiteral("hik");
        cfg.strSource = strSerial;
        QVERIFY2(ctrl.setCameraConfig(cfg.nId, cfg, strErr), qPrintable(strErr));
        QVERIFY2(ctrl.grab(strErr), qPrintable(strErr));
        qInfo().noquote() << "相机出图" << ctrl.pinned()->first().image.width() << "×"
                          << ctrl.pinned()->first().image.height();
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
        PlcSettings settings;
        settings.strKind = QStringLiteral("mc3e");
        settings.strHost = QStringLiteral("127.0.0.1");
        settings.nPort = nPort;
        QVERIFY2(ctrl.setPlcSettings(settings, strErr), qPrintable(strErr));
        QVERIFY2(ctrl.start(strErr), qPrintable(strErr));
        // 20261123 ZJH AlignSim：启动后跑脚本
        QProcess procSim;
        procSim.setWorkingDirectory(strDir);
        procSim.start(QDir(strDir).filePath("AlignSim.exe"),
                      {QStringLiteral("--run"), QStringLiteral("观微_连跑_用例")});
        QVERIFY(procSim.waitForStarted(10000));
        auto killSim = qScopeGuard([&] {
            procSim.kill();
            procSim.waitForFinished(5000);
        });
        QTRY_COMPARE_WITH_TIMEOUT(ctrl.plcState(), AppController::PlcState::Connected, 30000);
        // 20261123 ZJH 先跑 60 秒热身再量内存（缓冲、记录库、日志都到了稳定大小）
        QTest::qWait(60000);
        const qint64 nHeapStart = processHeapInUseBytes();
        const qint64 nPrivateStart = processPrivateBytes();
        const int nShotsStart = ctrl.stat(nShot).nOk + ctrl.stat(nShot).nNg;
        qInfo().noquote() << QStringLiteral("热身后：%1 拍，堆在用 %2 MB，私有 %3 MB")
                                 .arg(nShotsStart)
                                 .arg(nHeapStart / 1048576.0, 0, 'f', 1)
                                 .arg(nPrivateStart / 1048576.0, 0, 'f', 1);
        // 20261123 ZJH 等脚本跑完；每 5 分钟打一次进度
        QString strSummary;
        QElapsedTimer timer;
        timer.start();
        qint64 nNextReportMs = 300000;
        while (timer.elapsed() < (nSeconds + 300) * 1000LL) {
            QTest::qWait(1000);
            if (timer.elapsed() >= nNextReportMs) {
                nNextReportMs += 300000;
                qInfo().noquote() << QStringLiteral("%1 分钟：%2 拍，堆在用 %3 MB，报警 %4 条")
                                         .arg(timer.elapsed() / 60000)
                                         .arg(ctrl.stat(nShot).nOk + ctrl.stat(nShot).nNg)
                                         .arg(processHeapInUseBytes() / 1048576.0, 0, 'f', 1)
                                         .arg(ctrl.alarms().size());
            }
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
        QTest::qWait(2000);  // 20261123 ZJH 最后几拍的统计排进界面线程
        const qint64 nHeapEnd = processHeapInUseBytes();
        const qint64 nPrivateEnd = processPrivateBytes();
        const int nShots = ctrl.stat(nShot).nOk + ctrl.stat(nShot).nNg;
        qInfo().noquote() << strSummary;
        qInfo().noquote() << QStringLiteral("结束：观微做了 %1 拍（OK %2），堆在用 %3 → %4 MB（%5%），私有 %6 → %7 MB")
                                 .arg(nShots)
                                 .arg(ctrl.stat(nShot).nOk)
                                 .arg(nHeapStart / 1048576.0, 0, 'f', 1)
                                 .arg(nHeapEnd / 1048576.0, 0, 'f', 1)
                                 .arg((nHeapEnd - nHeapStart) * 100.0 / std::max<qint64>(1, nHeapStart), 0, 'f', 2)
                                 .arg(nPrivateStart / 1048576.0, 0, 'f', 1)
                                 .arg(nPrivateEnd / 1048576.0, 0, 'f', 1);
        for (const AppController::Alarm& alarm : ctrl.alarms()) {
            qInfo().noquote() << "报警：" << alarm.strText;
        }
        ctrl.stop();
        QVERIFY2(!strSummary.isEmpty(), "AlignSim 脚本没跑完");
        QVERIFY2(strSummary.contains(QStringLiteral("回复不对或超时 0")), qPrintable(strSummary));
        QVERIFY2(strSummary.contains(QStringLiteral("NG 0，负数码 0")), qPrintable(strSummary));
        // 20261123 ZJH PLC 发了几条检测，观微就做了几拍（脚本开头那条“检测拍照号 0”回 −2，不进检测）
        const QRegularExpression re(QStringLiteral("检测 (\\d+) 次"));
        const int nSent = re.match(strSummary).captured(1).toInt();
        QCOMPARE(nShots, nSent);
        // 20261123 ZJH 没有丢帧、掉线、断开、没取走、多了一帧
        for (const AppController::Alarm& alarm : ctrl.alarms()) {
            for (const QString& strBad : {QStringLiteral("丢了"), QStringLiteral("掉线"), QStringLiteral("PLC 断开"),
                                          QStringLiteral("没取走"), QStringLiteral("多了"), QStringLiteral("停线")}) {
                QVERIFY2(!alarm.strText.contains(strBad), qPrintable(alarm.strText));
            }
        }
        // 20261123 ZJH 内存不涨：堆上在用的首尾差 < 5%
        QVERIFY2(nHeapEnd < nHeapStart * 105 / 100,
                 qPrintable(QStringLiteral("%1 → %2").arg(nHeapStart).arg(nHeapEnd)));
    }
};

QTEST_MAIN(TstHikLongRun)
#include "tst_hik_longrun.moc"
