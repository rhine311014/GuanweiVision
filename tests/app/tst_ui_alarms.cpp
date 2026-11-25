// 20261119 ZJH 报警用例（docs/04 P1“报警”）：连续 3 拍 NG 报一次而不是每拍报；采集失败停线且必须复位；
// 确认后未确认数归零；没有判定工具不能启动生产
#include <QtTest>

#include "AppController.h"

using namespace gw;

class TstUiAlarms : public QObject {
    Q_OBJECT

private:
    // 20261119 ZJH 建一个方案：图像源 + 假工具（输出 1.0）+ 判定（上下限 5~6，必然 NG）
    void makeAlwaysNg(AppController& ctrl) {
        QString strErr;
        QVERIFY2(ctrl.newProject("报警线", "品种1", {{"工位1", 1}}, strErr), qPrintable(strErr));
        QVERIFY(ctrl.grab(strErr));
        // 20261119 ZJH 假工具不在工具库里，直接经会话加
        const int nShot = ctrl.currentShotId();
        int nFake = 0;
        QVERIFY(ctrl.session().execute(
            "加假工具",
            [&](Document& doc, QString& e) {
                nFake = insertTool(doc, nShot, doc.project.listStations[0].listShots[0].listTools[0].nId, "fake",
                                   "测量", e);
                return nFake > 0 &&
                       setToolParams(doc, 1, nFake, JsonNode::object({{"value", JsonNode::number(1.0)}}), e);
            },
            strErr));
        // 20261125 ZJH 新拍照位自带判定（docs/11 Q1a）：选中它
        ctrl.gotoStep(QStringLiteral("判定"));
        QCOMPARE(ctrl.currentTool()->strType, QStringLiteral("judge"));
        // 20261119 ZJH 没有判定工具：不能启动（20261125 ZJH 删掉自带的那个看，再撤销回来）
        QVERIFY(ctrl.removeTool(strErr));
        QString strDummy;
        QVERIFY(!ctrl.canStart(strDummy));
        QVERIFY(strDummy.contains(QStringLiteral("判定")));
        QVERIFY(ctrl.undo());
        ctrl.gotoStep(QStringLiteral("判定"));
        const int nJudge = ctrl.currentToolId();
        QVERIFY(ctrl.setParam(
            nJudge, "limits",
            JsonNode::object({{QStringLiteral("%1.value").arg(nFake),
                               JsonNode::object({{"lo", JsonNode::number(5)}, {"hi", JsonNode::number(6)}})}}),
            strErr));
    }

private Q_SLOTS:
    // 20261119 ZJH 连续 NG 只报一次；确认后未确认数归零
    void consecutiveNgOnce() {
        QTemporaryDir tmp;
        AppController ctrl(tmp.filePath("data"), nullptr, true);
        makeAlwaysNg(ctrl);
        QString strErr;
        ctrl.setProductionIntervalMs(60);
        QVERIFY2(ctrl.start(strErr), qPrintable(strErr));
        const int nShot = ctrl.currentShotId();
        QTRY_VERIFY_WITH_TIMEOUT(ctrl.stat(nShot).nNg >= 10, 20000);
        ctrl.stop();
        int nNgAlarms = 0;
        for (const AppController::Alarm& alarm : ctrl.alarms()) {
            nNgAlarms += alarm.strText.contains(QStringLiteral("连续")) ? 1 : 0;
        }
        QCOMPARE(nNgAlarms, 1);  // 20261119 ZJH 10 拍连续 NG 只报一次
        QVERIFY(ctrl.unackedAlarms() >= 1);
        ctrl.ackAllAlarms();
        QCOMPARE(ctrl.unackedAlarms(), 0);
        QCOMPARE(ctrl.stat(nShot).nOk, 0);
    }

    // 20261119 ZJH 采集失败：停线，状态显示原因，必须复位才能再启动
    void grabFailureStopsLine() {
        QTemporaryDir tmp;
        AppController ctrl(tmp.filePath("data"), nullptr, true);
        makeAlwaysNg(ctrl);
        QString strErr;
        // 20261119 ZJH 相机换成一个空文件夹：一拍都取不到
        QDir().mkpath(tmp.filePath("empty"));
        const int nCamera = ctrl.currentShot()->acquire.listCameraIds.first();
        QVERIFY(ctrl.setCameraSource(nCamera, tmp.filePath("empty"), strErr));
        ctrl.setProductionIntervalMs(60);
        QVERIFY2(ctrl.start(strErr), qPrintable(strErr));
        QTRY_VERIFY_WITH_TIMEOUT(ctrl.lineStopped(), 20000);
        QVERIFY(!ctrl.running());
        QVERIFY2(ctrl.stopReason().contains(QStringLiteral("取图失败")), qPrintable(ctrl.stopReason()));
        QVERIFY(!ctrl.start(strErr));  // 20261119 ZJH 没复位不能再启动
        QVERIFY(strErr.contains(QStringLiteral("复位")));
        ctrl.resetLine();
        QVERIFY(!ctrl.lineStopped());
        QVERIFY(ctrl.canStart(strErr));
    }
};

QTEST_MAIN(TstUiAlarms)
#include "tst_ui_alarms.moc"
