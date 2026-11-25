// 20261123 ZJH 真相机掉线（docs/05 第 13 节验收 5）：生产中拔相机网线 → 停线报警 → 插回 → 自动重连 → 复位 → 继续跑，
// 复位前不出结果。要人动手拔插：用例按步骤在输出里提示，每步最多等 GW_UNPLUG_WAIT 秒（缺省 180）。
// 只在设了 GW_HIK_SERIAL（相机序列号）时跑，没设跳过。没设 PLC，生产按间隔触发（每 200 ms 一拍）。
#include <QtTest>

#include <cstdio>
#include <functional>

#include "AppController.h"

using namespace gw;

// 20261123 ZJH 给人看的提示：QtTest 的输出重定向到文件时有缓冲，另写一份到 stderr 并立即刷出
static void prompt(const QString& strText) {
    qInfo().noquote() << strText;
    std::fputs(strText.toLocal8Bit().constData(), stderr);
    std::fputs("\n", stderr);
    std::fflush(stderr);
}

class TstHikUnplug : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void run() {
        const QString strSerial = qEnvironmentVariable("GW_HIK_SERIAL");
        // 20261123 ZJH 没设：跳过
        if (strSerial.isEmpty()) {
            QSKIP("没设 GW_HIK_SERIAL");
        }
        const int nWaitMs =
            (qEnvironmentVariableIntValue("GW_UNPLUG_WAIT") > 0 ? qEnvironmentVariableIntValue("GW_UNPLUG_WAIT")
                                                                : 180) *
            1000;
        QTemporaryDir tmp;
        AppController ctrl(tmp.filePath("data"), nullptr, true);
        QString strErr;
        QVERIFY2(ctrl.newProject("拔网线", "品种1", {{"工位1", 1}}, strErr), qPrintable(strErr));
        Camera cfg = ctrl.doc()->project.listCameras.first();
        cfg.strKind = QStringLiteral("hik");
        cfg.strSource = strSerial;
        QVERIFY2(ctrl.setCameraConfig(cfg.nId, cfg, strErr), qPrintable(strErr));
        QVERIFY2(ctrl.grab(strErr), qPrintable(strErr));
        // 20261125 ZJH 新拍照位自带判定（docs/11 Q1a）：选中它
        ctrl.gotoStep(QStringLiteral("判定"));
        QCOMPARE(ctrl.currentTool()->strType, QStringLiteral("judge"));
        const int nShot = ctrl.currentShotId();
        auto countAlarms = [&ctrl](const QString& strPart) {
            int n = 0;
            for (const AppController::Alarm& alarm : ctrl.alarms()) {
                n += alarm.strText.contains(strPart) ? 1 : 0;
            }
            return n;
        };
        // 20261123 ZJH 等到条件成立或超时；等的时候新报警、每 5 秒的拍数都立即打到 stderr（人在现场看得到进展）
        qsizetype nAlarmsShown = 0;
        auto waitFor = [&](const std::function<bool()>& fnDone, int nMs) {
            QElapsedTimer timer;
            timer.start();
            qint64 nNextBeatMs = 5000;
            while (!fnDone() && timer.elapsed() < nMs) {
                QTest::qWait(200);
                const QList<AppController::Alarm> listAlarms = ctrl.alarms();
                for (; nAlarmsShown < listAlarms.size(); ++nAlarmsShown) {
                    prompt(QStringLiteral("  报警：") + listAlarms[nAlarmsShown].strText);
                }
                if (timer.elapsed() >= nNextBeatMs) {
                    nNextBeatMs += 5000;
                    prompt(QStringLiteral("  %1 秒：OK %2，NG %3，在跑 %4")
                               .arg(timer.elapsed() / 1000)
                               .arg(ctrl.stat(nShot).nOk)
                               .arg(ctrl.stat(nShot).nNg)
                               .arg(ctrl.running() ? "是" : "否"));
                }
            }
            return fnDone();
        };
        ctrl.setProductionIntervalMs(200);
        QVERIFY2(ctrl.start(strErr), qPrintable(strErr));
        QTRY_VERIFY_WITH_TIMEOUT(ctrl.stat(nShot).nOk + ctrl.stat(nShot).nNg >= 10, 30000);
        // 20261123 ZJH 第 1 步：拔网线 → 停线
        prompt(QStringLiteral("【请拔掉相机网线】"));
        QVERIFY2(waitFor([&] { return ctrl.lineStopped(); }, nWaitMs), "拔网线后没停线");
        prompt(QStringLiteral("停线：") + ctrl.stopReason());
        QVERIFY(!ctrl.running());
        const int nShotsAtStop = ctrl.stat(nShot).nOk + ctrl.stat(nShot).nNg;
        // 20261123 ZJH 第 2 步：插回 → 自动重连（报“重连上”）；复位前不出结果
        prompt(QStringLiteral("【请插回相机网线】"));
        QVERIFY2(waitFor([&] { return countAlarms(QStringLiteral("重连上")) >= 1; }, nWaitMs), "插回后没重连上");
        prompt(QStringLiteral("相机重连上了"));
        QTest::qWait(1000);
        prompt(QStringLiteral("停线时 %1 拍，重连后 %2 拍")
                   .arg(nShotsAtStop)
                   .arg(ctrl.stat(nShot).nOk + ctrl.stat(nShot).nNg));
        QCOMPARE(ctrl.stat(nShot).nOk + ctrl.stat(nShot).nNg, nShotsAtStop);
        const bool bStartedEarly = ctrl.start(strErr);
        prompt(QStringLiteral("没复位就开始：%1（%2）").arg(bStartedEarly ? "开了" : "开不了", strErr));
        QVERIFY(!bStartedEarly);  // 20261123 ZJH 没复位不能开
        QVERIFY(strErr.contains(QStringLiteral("复位")));
        // 20261123 ZJH 第 3 步：复位 → 开始 → 接着出结果
        ctrl.resetLine();
        strErr.clear();
        const bool bStarted = ctrl.start(strErr);
        prompt(QStringLiteral("复位后开始：%1 %2").arg(bStarted ? "开了" : "开不了", strErr));
        QVERIFY2(bStarted, qPrintable(strErr));
        // 20261123 ZJH 开始生产时统计从 0 记，复位后接着出 10 拍就算接上了
        QVERIFY2(waitFor([&] { return ctrl.stat(nShot).nOk + ctrl.stat(nShot).nNg >= 10; }, 30000),
                 "复位后 30 秒内没接着出结果");
        prompt(QStringLiteral("复位后接着跑：%1 拍").arg(ctrl.stat(nShot).nOk + ctrl.stat(nShot).nNg));
        ctrl.stop();
        for (const AppController::Alarm& alarm : ctrl.alarms()) {
            prompt(QStringLiteral("报警：") + alarm.strText);
        }
    }
};

QTEST_MAIN(TstHikUnplug)
#include "tst_hik_unplug.moc"
