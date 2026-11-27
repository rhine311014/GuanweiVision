// 20261123 ZJH 软件接 PLC（docs/05 第 3、4 节，第 14 节“指令”“检测”“连接”）：用例里的 TCP 假 PLC 扮演机台
// 检测回结果码、拍照号、判定项；没在生产回 −3；拍照号不对回 −2；换品种、查品种、复位；改设置立即重连、能撤销
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QThread>
#include <QtTest>
#include <cstring>

#include "AppController.h"
#include "PlcTestServer.h"
#include "ProductionView.h"
#include "gw/core/Cpk.h"
#include "gw/core/Paths.h"
#include "gw/core/PlcMap.h"
#include "gw/core/PlcPort.h"

using namespace gw;
using gw::test::PlcTestServer;

namespace {

constexpr int s_nBase = 100;  // 20261123 ZJH 新建方案的工位 1 基址（缺省 100）

// 20261123 ZJH 扮演 PLC 发一条指令并等回复；返回结果码，等不到返回 −999
int send(PlcTestServer& server, int nBase, int nCode, qint32 nParam1, int nTimeoutMs = 5000) {
    server.setWord(nBase + plc::s_nVisionTrigger, 0);
    server.setDword(nBase + plc::s_nParam1, nParam1);
    server.setWord(nBase + plc::s_nCommand, static_cast<quint16>(nCode));
    server.setWord(nBase + plc::s_nPlcTrigger, 1);
    QElapsedTimer timer;
    timer.start();
    // 20261123 ZJH 等视觉触发
    while (server.word(nBase + plc::s_nVisionTrigger) != 1) {
        if (timer.elapsed() > nTimeoutMs) {
            return -999;
        }
        QTest::qWait(5);
    }
    const int nResult = static_cast<qint16>(server.word(nBase + plc::s_nResultCode));
    // 20261123 ZJH 回显要对
    if (static_cast<qint16>(server.word(nBase + plc::s_nEchoCommand)) != nCode) {
        return -998;
    }
    server.setWord(nBase + plc::s_nVisionTrigger, 0);  // 20261123 ZJH 取走
    return nResult;
}

int countAlarms(const AppController& ctrl, const QString& strPart) {
    int n = 0;
    for (const AppController::Alarm& alarm : ctrl.alarms()) {
        n += alarm.strText.contains(strPart) ? 1 : 0;
    }
    return n;
}

}  // namespace

class TstUiPlc : public QObject {
    Q_OBJECT

private:
    // 20261123 ZJH 建方案：图像源 + 假工具（输出 5.5）+ 判定（5~6，OK）；再建品种 2（假工具输出 9，NG）
    void makeProject(AppController& ctrl) {
        QString strErr;
        QVERIFY2(ctrl.newProject("通讯线", "品种1", {{"工位1", 1}}, strErr), qPrintable(strErr));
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
        const int nJudge = ctrl.currentToolId();
        QVERIFY(ctrl.setParam(
            nJudge, "limits",
            JsonNode::object({{QStringLiteral("%1.value").arg(nFake),
                               JsonNode::object({{"lo", JsonNode::number(5)}, {"hi", JsonNode::number(6)}})}}),
            strErr));
        QVERIFY(ctrl.newRecipe("品种2", true, strErr));
        QCOMPARE(ctrl.currentRecipeNo(), 2);
        QVERIFY(ctrl.setParam(nFake, "value", JsonNode::number(9.0), strErr));
        QVERIFY(ctrl.switchRecipe(1, strErr));
    }

    // 20261123 ZJH 接到假 PLC
    void connectTo(AppController& ctrl, PlcTestServer& server) {
        PlcSettings settings;
        settings.strKind = QStringLiteral("mc3e");
        settings.strHost = QStringLiteral("127.0.0.1");
        settings.nPort = server.port();
        settings.strDevice = QStringLiteral("D");
        settings.nAckTimeoutMs = 2000;
        QString strErr;
        QVERIFY2(ctrl.setPlcSettings(settings, strErr), qPrintable(strErr));
        QTRY_COMPARE_WITH_TIMEOUT(ctrl.plcState(), AppController::PlcState::Connected, 3000);
    }

private Q_SLOTS:
    // 20261127 ZJH 一起拍（docs/11 第 11 节，用户 2026-11-27 定）：一个工位 3 个拍照位各用一台相机（1 号 1.5 OK、2 号 9 NG、
    // 3 号 2.5 OK）。参数 1 按位选拍照号：选 1、3 号回 1（都 OK）、回复数据回选的那几位、数值按拍照号从小到大一个接一个排、
    // 后面的格子写 0；三个都选回 2（有一个 NG），三个数都在；每个拍照位照样各记各的数。
    // 没选（0）、选了没有的拍照号、腔体号不对、有拍照位的结果区是逐行定的：回 −2
    void detectGroup() {
        QTemporaryDir tmp;
        AppController ctrl(tmp.filePath("data"), nullptr, true);
        QString strErr;
        QVERIFY2(ctrl.newProject("通讯线", "品种1", {{"工位1", 3}}, strErr), qPrintable(strErr));
        QList<int> listShots;  // 20261127 ZJH 三个拍照位的 id
        QVERIFY2(
            ctrl.session().execute(
                "三个拍照位",
                [&](Document& doc, QString& e) {
                    const int nStation = doc.project.listStations[0].nId;
                    const QList<double> listValues{1.5, 9.0, 2.5};  // 20261127 ZJH 各拍照位假工具量出来的数
                    for (int k = 0; k < 3; ++k) {
                        const int nShot = k == 0 ? doc.project.listStations[0].listShots[0].nId
                                                 : addShot(doc, nStation, QStringLiteral("拍照位%1").arg(k + 1), e);
                        if (nShot <= 0 || !setShotCameras(doc, nShot, {doc.project.listCameras[k].nId}, e)) {
                            return false;
                        }
                        listShots.append(nShot);
                        const int nSource = findShot(doc.project, nShot)->listTools[0].nId;
                        const int nFake = insertTool(doc, nShot, nSource, "fake", "测量", e);
                        // 20261127 ZJH 第一个拍照位自带判定；后加的拍照位（内核函数加的）没有，补一个
                        int nJudge = 0;
                        for (const ToolEntry& tool : findShot(doc.project, nShot)->listTools) {
                            nJudge = tool.strType == QStringLiteral("judge") ? tool.nId : nJudge;
                        }
                        if (nJudge == 0) {
                            nJudge = insertTool(doc, nShot, nFake, "judge", "判定", e);
                        }
                        const double dLo = k == 2 ? 2 : 1;  // 20261127 ZJH 1、2 号判 1 ~ 2，3 号判 2 ~ 3
                        if (nFake <= 0 || nJudge <= 0 ||
                            !setToolParams(doc, 1, nFake,
                                           JsonNode::object({{"value", JsonNode::number(listValues[k])}}), e) ||
                            !setToolParams(
                                doc, 1, nJudge,
                                JsonNode::object(
                                    {{"limits",
                                      JsonNode::object({{QStringLiteral("%1.value").arg(nFake),
                                                         JsonNode::object({{"lo", JsonNode::number(dLo)},
                                                                           {"hi", JsonNode::number(dLo + 1)}})}})}}),
                                e)) {
                            return false;
                        }
                    }
                    return true;
                },
                strErr),
            qPrintable(strErr));
        PlcTestServer server(PlcTestServer::Kind::Mc);
        QVERIFY(server.listen());
        // 20261127 ZJH 某个拍照位里头一个这种类型的工具的 id
        const auto toolOf = [&](int nShot, const QString& strType) {
            for (const ToolEntry& tool : findShot(ctrl.doc()->project, nShot)->listTools) {
                if (tool.strType == strType) {
                    return tool.nId;
                }
            }
            return 0;
        };
        // 20261127 ZJH 没接 PLC 的模拟生产：三个拍照位都能一起拍，每一轮一次触发全部——停下来以后三个拍照位最后那一拍
        // 是同一刻的，序号连着
        ctrl.setProductionIntervalMs(30);
        QVERIFY2(ctrl.start(strErr), qPrintable(strErr));
        for (int nShot : listShots) {
            QTRY_VERIFY_WITH_TIMEOUT(ctrl.lastOutput(nShot) && ctrl.lastOutput(nShot)->pResult, 5000);
        }
        ctrl.stop();
        QCOMPARE(ctrl.lastOutput(listShots[0])->pResult->dtTime, ctrl.lastOutput(listShots[1])->pResult->dtTime);
        QCOMPARE(ctrl.lastOutput(listShots[0])->pResult->dtTime, ctrl.lastOutput(listShots[2])->pResult->dtTime);
        QCOMPARE(ctrl.lastOutput(listShots[2])->pResult->nSeq, ctrl.lastOutput(listShots[0])->pResult->nSeq + 2);
        connectTo(ctrl, server);
        QVERIFY2(ctrl.start(strErr), qPrintable(strErr));
        const int nValues = s_nBase + plc::s_nValues;  // 20261127 ZJH 数值区（每项一个双字）
        server.setDword(s_nBase + plc::s_nParam2, 0);
        // 20261127 ZJH 选 1、3 号（按位 101 = 5）
        QCOMPARE(send(server, s_nBase, plc::s_nCmdDetectGroup, 5), shot_code::s_nOk);
        QCOMPARE(server.dword(s_nBase + plc::s_nReplyData), 5);
        QCOMPARE(server.dword(nValues), 1500);
        QCOMPARE(server.dword(nValues + 2), 2500);
        QCOMPARE(server.dword(nValues + 4), 0);
        QTRY_COMPARE_WITH_TIMEOUT(ctrl.stat(listShots[0]).nOk + ctrl.stat(listShots[2]).nOk, 2,
                                  3000);  // 20261127 ZJH 开始生产时统计清零，只数这一回的
        // 20261127 ZJH 没选的 2 号没拍
        QCOMPARE(ctrl.stat(listShots[1]).nOk + ctrl.stat(listShots[1]).nNg, 0);
        // 20261127 ZJH 三个都选（111 = 7）：2 号 NG，合起来回 2；三个数按拍照号排
        QCOMPARE(send(server, s_nBase, plc::s_nCmdDetectGroup, 7), shot_code::s_nNg);
        QCOMPARE(server.dword(s_nBase + plc::s_nReplyData), 7);
        QCOMPARE(server.dword(nValues), 1500);
        QCOMPARE(server.dword(nValues + 2), 9000);
        QCOMPARE(server.dword(nValues + 4), 2500);
        QTRY_COMPARE_WITH_TIMEOUT(ctrl.stat(listShots[1]).nNg, 1, 3000);
        // 20261128 ZJH 用户 2026-11-28 定：PLC 只要一个合起来的码，是哪个拍照位 NG 在视觉界面上看——生产画面每个拍照位
        // 一块，标题写这个拍照位本次的结论：2 号写 NG，1、3 号写 OK
        {
            ProductionView view(ctrl);
            view.refresh();
            view.refreshResults();
            const auto titleOf = [&](int nShot) {
                const QLabel* pTitle = view.findChild<QLabel*>(QStringLiteral("tileTitle_%1").arg(nShot));
                return pTitle ? pTitle->text() : QString();
            };
            QVERIFY2(titleOf(listShots[1]).contains(QStringLiteral("本次 NG")), qPrintable(titleOf(listShots[1])));
            QVERIFY2(titleOf(listShots[0]).contains(QStringLiteral("本次 OK")), qPrintable(titleOf(listShots[0])));
            QVERIFY2(titleOf(listShots[2]).contains(QStringLiteral("本次 OK")), qPrintable(titleOf(listShots[2])));
        }
        // 20261127 ZJH 腔体号三个拍照位共用：带腔体号 4 再拍一次，三个拍照位这一拍记的都是 4
        server.setDword(s_nBase + plc::s_nParam2, 4);
        QCOMPARE(send(server, s_nBase, plc::s_nCmdDetectGroup, 7), shot_code::s_nNg);
        for (int nShot : listShots) {
            QTRY_VERIFY_WITH_TIMEOUT(ctrl.lastOutput(nShot) && ctrl.lastOutput(nShot)->pResult->nCavity == 4, 3000);
        }
        // 20261127 ZJH 不认识的输入明确回 −2：没选、选了没有的 4 号、选到第 17 位、腔体号 1000；数值区清成 0
        server.setDword(s_nBase + plc::s_nParam2, 0);
        for (const qint32 nMask : {0, 8, 9, 1 << 16}) {
            QCOMPARE(send(server, s_nBase, plc::s_nCmdDetectGroup, nMask), shot_code::s_nBadParam);
            QCOMPARE(server.dword(nValues), 0);
        }
        server.setDword(s_nBase + plc::s_nParam2, 1000);
        QCOMPARE(send(server, s_nBase, plc::s_nCmdDetectGroup, 7), shot_code::s_nBadParam);
        server.setDword(s_nBase + plc::s_nParam2, 0);
        // 20261127 ZJH 原来的「检测」照旧一个一个拍
        QCOMPARE(send(server, s_nBase, plc::s_nCmdDetect, 2), shot_code::s_nNg);
        QCOMPARE(server.dword(nValues), 9000);
        ctrl.stop();
        // 20261127 ZJH 评审发现：2 号的工具这一拍没量出来（判定里就少了它那一项），3 号的数不能挪到 2 号的地址上——
        // 数值区整个写 0，结果码照常回不合格；不带 2 号时照常
        const int nFake2 = toolOf(listShots[1], QStringLiteral("fake"));
        QVERIFY2(ctrl.session().execute(
                     "2 号量不出来",
                     [&](Document& doc, QString& e) {
                         return setToolParams(
                             doc, 1, nFake2, JsonNode::object({{"status", JsonNode::number(tool_status::s_nNotFound)}}),
                             e);
                     },
                     strErr),
                 qPrintable(strErr));
        QVERIFY2(ctrl.start(strErr), qPrintable(strErr));
        const int nBroken = send(server, s_nBase, plc::s_nCmdDetectGroup, 7);
        QVERIFY2(nBroken != shot_code::s_nOk && nBroken != -999 && nBroken != -998,
                 qPrintable(QString::number(nBroken)));
        for (int k = 0; k < 3; ++k) {
            QCOMPARE(server.dword(nValues + 2 * k), 0);
        }
        QCOMPARE(send(server, s_nBase, plc::s_nCmdDetectGroup, 5), shot_code::s_nOk);
        QCOMPARE(server.dword(nValues), 1500);
        QCOMPARE(server.dword(nValues + 2), 2500);
        ctrl.stop();
        // 20261127 ZJH 评审发现：1 号拍照位设的是相机 1，图像源却指到了 2 号用的那台相机：实际会去拍同一台，明确回 −2；
        // 不带 1 号的照常
        const int nSource1 = toolOf(listShots[0], QStringLiteral("source"));
        QVERIFY2(
            ctrl.session().execute(
                "图像源指到别的相机",
                [&](Document& doc, QString& e) {
                    return setToolParams(doc, 1, nFake2, JsonNode::object({{"value", JsonNode::number(9.0)}}), e) &&
                           setToolParams(
                               doc, 1, nSource1,
                               JsonNode::object({{"camera", JsonNode::number(doc.project.listCameras[1].nId)}}), e);
                },
                strErr),
            qPrintable(strErr));
        QVERIFY2(ctrl.start(strErr), qPrintable(strErr));
        QCOMPARE(send(server, s_nBase, plc::s_nCmdDetectGroup, 3), shot_code::s_nBadParam);
        QCOMPARE(send(server, s_nBase, plc::s_nCmdDetectGroup, 4), shot_code::s_nOk);
        ctrl.stop();
        QVERIFY2(ctrl.session().execute(
                     "图像源改回来",
                     [&](Document& doc, QString& e) { return setToolParams(doc, 1, nSource1, JsonNode::object(), e); },
                     strErr),
                 qPrintable(strErr));
        // 20261127 ZJH 2 号拍照位的结果区改成逐行定：一起拍带上它回 −2（不悄悄换地址），不带它照常
        QVERIFY2(ctrl.session().execute(
                     "结果区逐行定",
                     [&](Document& doc, QString&) {
                         findShot(doc.project, listShots[1])->bPlcRowsCustom = true;
                         return true;
                     },
                     strErr),
                 qPrintable(strErr));
        QVERIFY2(ctrl.start(strErr), qPrintable(strErr));
        QCOMPARE(send(server, s_nBase, plc::s_nCmdDetectGroup, 7), shot_code::s_nBadParam);
        QCOMPARE(send(server, s_nBase, plc::s_nCmdDetectGroup, 5), shot_code::s_nOk);
        ctrl.stop();
        // 20261127 ZJH 内核的两个小函数：按位选的拍照号、结果码怎么合
        QCOMPARE(plc::groupShotNos(5), (QList<int>{1, 3}));
        QCOMPARE(plc::groupShotNos(0xFFFF).size(), 16);
        QVERIFY(plc::groupShotNos(0).isEmpty() && plc::groupShotNos(-1).isEmpty() &&
                plc::groupShotNos(1 << 16).isEmpty());
        QCOMPARE(plc::mergedGroupCode({1, 1}), 1);
        QCOMPARE(plc::mergedGroupCode({1, 2, 1}), 2);
        QCOMPARE(plc::mergedGroupCode({1, 0}), 0);
        QCOMPARE(plc::mergedGroupCode({2, -6, -7}), -6);  // 20261127 ZJH 没检成的回最前的那个
        QCOMPARE(plc::mergedGroupCode({2, -6, -3}), -3);  // 20261127 ZJH 取图失败、检测超时（视觉会停线）排在前面
        QCOMPARE(plc::mergedGroupCode({-7, 1, -4}), -4);
        QCOMPARE(plc::mergedGroupCode({}), shot_code::s_nBadParam);
    }

    // 20261124 ZJH 连拍（docs/07 第 3 节）：连拍开始回 1、连拍结束回整串结论和收到张数，逐张结果区写满；
    // 逐张回时没发结束就能看到“已写张数”涨到 N；连拍拍照号发「检测」回 −2；没开始就结束回 −2；张数超范围回 −2
    void burstCommands() {
        QTemporaryDir tmp;
        AppController ctrl(tmp.filePath("data"), nullptr, true);
        makeProject(ctrl);
        QString strErr;
        AcquireSetting acq = ctrl.currentShot()->acquire;
        acq.strMode = QStringLiteral("burst");
        acq.nCount = 4;
        acq.strReply = QStringLiteral("merge");
        acq.nGapMs = 1000;
        QVERIFY2(ctrl.setShotAcquire(acq, strErr), qPrintable(strErr));
        PlcTestServer server(PlcTestServer::Kind::Mc);
        QVERIFY(server.listen());
        connectTo(ctrl, server);
        QVERIFY2(ctrl.start(strErr), qPrintable(strErr));
        const int nArea = s_nBase + 100;  // 20261124 ZJH 逐张结果区（缺省工位基址 + 100）
        // 20261124 ZJH 合并回：开始 → 结束，回 OK、+56 收到 4 张，结果区 +0 = 4，每张码 1、第一项 5.5
        server.setDword(s_nBase + plc::s_nParam2, 0);
        QCOMPARE(send(server, s_nBase, plc::s_nCmdBurstStart, 1), 1);
        QTest::qWait(300);  // 20261124 ZJH 软触发连取模拟，收齐 4 张
        QCOMPARE(send(server, s_nBase, plc::s_nCmdBurstEnd, 1), shot_code::s_nOk);
        QCOMPARE(server.dword(s_nBase + plc::s_nReplyData), 4);
        QCOMPARE(int(server.word(nArea)), 4);
        for (int k = 0; k < 4; ++k) {
            QCOMPARE(int(server.word(nArea + 2 + 8 * k)), 1);
            QCOMPARE(server.dword(nArea + 2 + 8 * k + 2), 5500);
        }
        // 20261124 ZJH 参数 2 给了张数：这一串按它收（2 张）
        server.setDword(s_nBase + plc::s_nParam2, 2);
        QCOMPARE(send(server, s_nBase, plc::s_nCmdBurstStart, 1), 1);
        QTest::qWait(300);
        QCOMPARE(send(server, s_nBase, plc::s_nCmdBurstEnd, 1), shot_code::s_nOk);
        QCOMPARE(server.dword(s_nBase + plc::s_nReplyData), 2);
        QCOMPARE(int(server.word(nArea)), 2);
        QCOMPARE(int(server.word(nArea + 2 + 8 * 2)), 0);  // 20261124 ZJH 第 3 张起清 0
        server.setDword(s_nBase + plc::s_nParam2, 0);
        // 20261124 ZJH 连拍拍照号发检测、没开始就结束、张数超范围：−2
        QCOMPARE(send(server, s_nBase, plc::s_nCmdDetect, 1), shot_code::s_nBadParam);
        QCOMPARE(send(server, s_nBase, plc::s_nCmdBurstEnd, 1), shot_code::s_nBadParam);
        server.setDword(s_nBase + plc::s_nParam2, 101);
        QCOMPARE(send(server, s_nBase, plc::s_nCmdBurstStart, 1), shot_code::s_nBadParam);
        server.setDword(s_nBase + plc::s_nParam2, 0);
        ctrl.stop();
        // 20261124 ZJH 逐张回：没发结束，已写张数就涨到 4，每张的码都在
        acq.strReply = QStringLiteral("each");
        QVERIFY2(ctrl.setShotAcquire(acq, strErr), qPrintable(strErr));
        QVERIFY2(ctrl.start(strErr), qPrintable(strErr));
        QTRY_COMPARE_WITH_TIMEOUT(ctrl.plcState(), AppController::PlcState::Connected, 3000);
        QCOMPARE(send(server, s_nBase, plc::s_nCmdBurstStart, 1), 1);
        QTRY_COMPARE_WITH_TIMEOUT(int(server.word(nArea)), 4, 3000);
        QCOMPARE(int(server.word(nArea + 2 + 8 * 3)), 1);
        QCOMPARE(send(server, s_nBase, plc::s_nCmdBurstEnd, 1), shot_code::s_nOk);
        ctrl.stop();
    }

    // 20261124 ZJH 开机自动进生产（用户 2026-11-24 定先修）：方案里勾了，重开软件打开上次的方案后自己开始；没勾不开；
    // 打开时有报警（方案文件坏了、用了备份）不开，报警说清为什么没开
    void autoStartAfterLaunch() {
        QTemporaryDir tmp;
        QString strErr;
        {
            AppController ctrl(tmp.filePath("data"), nullptr, true);
            makeProject(ctrl);
            QVERIFY(!ctrl.doc()->project.bAutoStart);
            QVERIFY2(ctrl.setAutoStart(true, strErr), qPrintable(strErr));
            QVERIFY(ctrl.doc()->project.bAutoStart);
            QVERIFY2(ctrl.session().flush(strErr), qPrintable(strErr));
        }
        // 20261124 ZJH 重开：自己开始
        {
            AppController ctrl(tmp.filePath("data"), nullptr, true);
            QVERIFY2(ctrl.openLastProject(strErr), qPrintable(strErr));
            QVERIFY(ctrl.autoStartAfterLaunch());
            QVERIFY(ctrl.running());
            QTRY_VERIFY_WITH_TIMEOUT(ctrl.stat(ctrl.currentShotId()).nOk > 0,
                                     3000);  // 20261124 ZJH 没接 PLC：模拟触发在跑
            ctrl.stop();
            QVERIFY2(ctrl.setAutoStart(false, strErr), qPrintable(strErr));
            QVERIFY2(ctrl.session().flush(strErr), qPrintable(strErr));
        }
        // 20261124 ZJH 没勾：不开，也不报警
        {
            AppController ctrl(tmp.filePath("data"), nullptr, true);
            QVERIFY(ctrl.openLastProject(strErr));
            QVERIFY(!ctrl.autoStartAfterLaunch());
            QVERIFY(!ctrl.running());
            QCOMPARE(countAlarms(ctrl, QStringLiteral("开机")), 0);
            QVERIFY(ctrl.setAutoStart(true, strErr));
            QVERIFY(ctrl.session().flush(strErr));
            // 20261124 ZJH 再存一次别的改动：备份（上一版）里也是勾着的，下面坏了读备份时才走得到“有报警不开”
            StorageSetting storage = ctrl.doc()->project.storage;
            storage.nKeepDays = 20;
            QVERIFY2(ctrl.setStorage(storage, strErr), qPrintable(strErr));
            QVERIFY(ctrl.session().flush(strErr));
        }
        // 20261124 ZJH 方案文件坏了（读了备份）：不开，报警说清
        QString strProject;
        {
            QFile fileState(QDir(tmp.filePath("data")).filePath("app-state.json"));
            QVERIFY(fileState.open(QIODevice::ReadOnly));
            strProject = QJsonDocument::fromJson(fileState.readAll()).object().value("lastProject").toString();
            strProject = QDir(projectsDir(tmp.filePath("data"))).filePath(strProject);  // 20261126 ZJH 记的是相对路径
        }
        QFile fileProject(QDir(strProject).filePath("project.json"));
        QVERIFY(fileProject.open(QIODevice::WriteOnly | QIODevice::Truncate));
        fileProject.write("{ 坏了");
        fileProject.close();
        {
            AppController ctrl(tmp.filePath("data"), nullptr, true);
            QVERIFY2(ctrl.openLastProject(strErr), qPrintable(strErr));
            QVERIFY(ctrl.doc()->project.bAutoStart);  // 20261124 ZJH 备份里也勾着：没开是因为有报警
            QVERIFY(!ctrl.autoStartAfterLaunch());
            QVERIFY(!ctrl.running());
            QCOMPARE(countAlarms(ctrl, QStringLiteral("开机没有自动开始生产")), 1);
        }
    }

    // 20261124 ZJH 生产指令不经界面线程（用户 2026-11-24 定先修）：界面线程卡住 1.5 秒（一个事件都不处理），
    // PLC 发的检测、连拍开始照样在这期间回；换品种这类要动界面的等界面线程空了再做
    void productionCommandsBypassUi() {
        QTemporaryDir tmp;
        AppController ctrl(tmp.filePath("data"), nullptr, true);
        makeProject(ctrl);
        PlcTestServer server(PlcTestServer::Kind::Mc);
        QVERIFY(server.listen());
        connectTo(ctrl, server);
        QString strErr;
        QVERIFY2(ctrl.start(strErr), qPrintable(strErr));
        QTRY_COMPARE_WITH_TIMEOUT(int(server.word(s_nBase + plc::s_nStatus)), plc::s_nStateRunning, 2000);
        // 20261124 ZJH 发检测，界面线程马上卡死 1.5 秒
        server.setWord(s_nBase + plc::s_nVisionTrigger, 0);
        server.setDword(s_nBase + plc::s_nParam1, 1);
        server.setWord(s_nBase + plc::s_nCommand, plc::s_nCmdDetect);
        server.setWord(s_nBase + plc::s_nPlcTrigger, 1);
        QThread::msleep(1500);
        QCOMPARE(int(server.word(s_nBase + plc::s_nVisionTrigger)), 1);  // 20261124 ZJH 界面卡着也回了
        QCOMPARE(static_cast<qint16>(server.word(s_nBase + plc::s_nResultCode)), qint16(shot_code::s_nOk));
        QCOMPARE(server.dword(s_nBase + plc::s_nValues), 5500);
        server.setWord(s_nBase + plc::s_nVisionTrigger, 0);
        // 20261124 ZJH 统计、记录照常（界面线程空了以后补上）
        QTRY_COMPARE_WITH_TIMEOUT(ctrl.stat(ctrl.currentShotId()).nOk, 1, 3000);
        // 20261124 ZJH 停线以后：通讯线程直接回 −3，不碰已经拆掉的运行器；只报一次警
        ctrl.stop();
        QCOMPARE(send(server, s_nBase, plc::s_nCmdDetect, 1), shot_code::s_nGrabFailed);
        QCOMPARE(send(server, s_nBase, plc::s_nCmdDetect, 1), shot_code::s_nGrabFailed);
        QTRY_COMPARE_WITH_TIMEOUT(countAlarms(ctrl, QStringLiteral("没在生产")), 1, 2000);
        // 20261124 ZJH 开始、停止来回切的时候一直发检测：都有回复（成功或 −3），不崩
        for (int i = 0; i < 5; ++i) {
            QVERIFY2(ctrl.start(strErr), qPrintable(strErr));
            const int nCode = send(server, s_nBase, plc::s_nCmdDetect, 1);
            QVERIFY2(nCode == shot_code::s_nOk || nCode == shot_code::s_nGrabFailed,
                     qPrintable(QString::number(nCode)));
            ctrl.stop();
        }
    }

    // 20261125 ZJH CPK 发 PLC（docs/11 Q22）：拍照位开了“每件把 CPK 发给 PLC”，测量值后面接 CPK（×1000）和“已就绪”；
    // 不够 30 件 CPK 写 0、已就绪 0；第 30 件起 CPK 和统计算的一样、已就绪 1；寄存器表多这两行；开始生产前算位置
    void cpkToPlc() {
        QTemporaryDir tmp;
        AppController ctrl(tmp.filePath("data"), nullptr, true);
        makeProject(ctrl);
        QString strErr;
        int nFake = 0;
        for (const ToolEntry& tool : ctrl.currentShot()->listTools) {
            nFake = tool.strType == QStringLiteral("fake") ? tool.nId : nFake;
        }
        QVERIFY(ctrl.setParam(nFake, "spread", JsonNode::number(0.2), strErr));  // 20261125 ZJH 5.3 ~ 5.7 轮着来
        QVERIFY2(ctrl.setShotCpk(30, false, true, strErr), qPrintable(strErr));
        QVERIFY(!ctrl.setShotCpk(29, false, true, strErr));  // 20261125 ZJH 少于 30 不行
        PlcTestServer server(PlcTestServer::Kind::Mc);
        QVERIFY(server.listen());
        connectTo(ctrl, server);
        QVERIFY2(ctrl.grab(strErr), qPrintable(strErr));
        QVERIFY2(ctrl.start(strErr), qPrintable(strErr));
        QTRY_COMPARE_WITH_TIMEOUT(int(server.word(s_nBase + plc::s_nStatus)), plc::s_nStateRunning, 2000);
        const int nShot = ctrl.currentShotId();
        for (int i = 1; i <= 31; ++i) {
            QCOMPARE(send(server, s_nBase, plc::s_nCmdDetect, 1), shot_code::s_nOk);
            const qint32 nCpk = server.dword(s_nBase + plc::s_nValues + 2);
            const qint32 nReady = server.dword(s_nBase + plc::s_nValues + 4);
            if (i < 30) {
                QCOMPARE(nCpk, 0);
                QCOMPARE(nReady, 0);
                continue;
            }
            const QList<CpkRow> listRows = ctrl.cpk().rows(nShot, 1, 0, 30);
            QCOMPARE(listRows.size(), 1);
            QVERIFY(listRows[0].optCpk);
            QVERIFY2(std::abs(nCpk - *listRows[0].optCpk * 1000) <= 1,
                     qPrintable(QStringLiteral("%1 %2").arg(nCpk).arg(*listRows[0].optCpk)));
            QCOMPARE(nReady, 1);
        }
        // 20261125 ZJH 腔体号超出 1 ~ 999：回 −2（评审发现）
        server.setDword(s_nBase + plc::s_nParam2, 1000);
        QCOMPARE(send(server, s_nBase, plc::s_nCmdDetect, 1), shot_code::s_nBadParam);
        server.setDword(s_nBase + plc::s_nParam2, 0);
        ctrl.stop();
        // 20261125 ZJH 停了再开：不从记录库再补一遍（评审发现：原来生产中换过品种会重复算）
        QVERIFY2(ctrl.start(strErr), qPrintable(strErr));
        ctrl.stop();
        QCOMPARE(ctrl.cpk().rows(nShot, 1, 0, 1000).value(0).nCount, 31);
        // 20261125 ZJH 重开软件：从记录库按这个方案补回 31 件，单位也在
        QVERIFY(ctrl.recordDb().flush(3000));
        {
            AppController ctrl2(tmp.filePath("data"), nullptr, true);
            QVERIFY2(ctrl2.openLastProject(strErr), qPrintable(strErr));
            QVERIFY2(ctrl2.start(strErr), qPrintable(strErr));
            ctrl2.stop();
            const QList<CpkRow> listSeeded = ctrl2.cpk().rows(nShot, 1, 0, 1000);
            QCOMPARE(listSeeded.value(0).nCount, 31);
        }
        // 20261125 ZJH 寄存器表：测量值后面两行是 CPK 和已就绪
        const QList<plc::RegisterRow> listRows =
            plc::registerPlan(s_nBase, ctrl.result()->listPieces.front().listItems, 3, true);
        QVERIFY(listRows[listRows.size() - 2].strMeaning.startsWith(QStringLiteral("CPK：")));
        QVERIFY(listRows.last().strMeaning.contains(QStringLiteral("已就绪")));
    }

    // 20261125 ZJH 结果区逐行定（docs/11 Q5a / Q5d）：测量值写成高字在前的浮点、×100 无符号双字，已就绪、腔体号各一个单字；
    // 测量值起始那 20 格不再写；行压到握手区时不让开始生产，说是第几行
    void customRows() {
        QTemporaryDir tmp;
        AppController ctrl(tmp.filePath("data"), nullptr, true);
        makeProject(ctrl);
        QString strErr;
        int nFake = 0;
        for (const ToolEntry& tool : ctrl.currentShot()->listTools) {
            nFake = tool.strType == QStringLiteral("fake") ? tool.nId : nFake;
        }
        const QString strItem = QStringLiteral("item:%1.value").arg(nFake);
        // 20261126 ZJH 码内容（docs/12 问题 4）：假工具当读码，读到的文字按 ASCII 写 +30 起 4 个字
        QVERIFY(ctrl.setParam(nFake, "text", JsonNode::string(QStringLiteral("SN-0042X")), strErr));
        PlcValueRow rowCode{QStringLiteral("code:%1").arg(nFake), 30, QStringLiteral("ascii")};
        rowCode.nWords = 4;
        QList<PlcValueRow> listRows{{strItem, 20, QStringLiteral("float"), 0, true, QStringLiteral("high")},
                                    {QStringLiteral("cpkReady"), 22, QStringLiteral("word")},
                                    {QStringLiteral("cavity"), 23, QStringLiteral("word")},
                                    {strItem, 24, QStringLiteral("dword"), 2, false},
                                    rowCode};
        QVERIFY2(ctrl.setShotPlcRows(true, listRows, strErr), qPrintable(strErr));
        PlcTestServer server(PlcTestServer::Kind::Mc);
        QVERIFY(server.listen());
        connectTo(ctrl, server);
        QVERIFY2(ctrl.grab(strErr), qPrintable(strErr));
        QVERIFY2(ctrl.start(strErr), qPrintable(strErr));
        QTRY_COMPARE_WITH_TIMEOUT(int(server.word(s_nBase + plc::s_nStatus)), plc::s_nStateRunning, 2000);
        server.setDword(s_nBase + plc::s_nValues, 12345);  // 20261125 ZJH 测量值起始那格放个记号，逐行定时不该碰
        server.setDword(s_nBase + plc::s_nParam2, 3);
        QCOMPARE(send(server, s_nBase, plc::s_nCmdDetect, 1), shot_code::s_nOk);
        const quint32 nBits =
            static_cast<quint32>(plc::joinDword(server.word(s_nBase + 20), server.word(s_nBase + 21), true));
        float fValue = 0;
        std::memcpy(&fValue, &nBits, sizeof(fValue));
        QVERIFY2(std::abs(fValue - 5.5f) < 1e-6, qPrintable(QString::number(fValue)));
        QCOMPARE(int(server.word(s_nBase + 22)), 0);  // 20261125 ZJH 表里没有 CPK 行：已就绪 0
        QCOMPARE(int(server.word(s_nBase + 23)), 3);  // 20261125 ZJH 腔体号
        QCOMPARE(server.dword(s_nBase + 24), 550);    // 20261125 ZJH 5.5 ×100
        QCOMPARE(server.dword(s_nBase + plc::s_nValues), 12345);
        // 20261126 ZJH 码内容逐字核对：S N - 0 0 4 2 X，低字节在前
        const QList<quint16> listCodeWords{server.word(s_nBase + 30), server.word(s_nBase + 31),
                                           server.word(s_nBase + 32), server.word(s_nBase + 33)};
        QCOMPARE(listCodeWords, (QList<quint16>{0x4E53, 0x302D, 0x3430, 0x5832}));
        QCOMPARE(plc::decodeAsciiWords(listCodeWords, 0, 4), QStringLiteral("SN-0042X"));
        QCOMPARE(int(server.word(s_nBase + 34)), 0);  // 20261126 ZJH 只写 4 个字
        // 20261125 ZJH 这一拍没检成（腔体号超范围回 −2）：逐行定的行清 0，测量值区照样不碰（评审发现：原来反过来）
        server.setDword(s_nBase + plc::s_nParam2, 1000);
        QCOMPARE(send(server, s_nBase, plc::s_nCmdDetect, 1), shot_code::s_nBadParam);
        QCOMPARE(server.dword(s_nBase + 20), 0);
        QCOMPARE(int(server.word(s_nBase + 23)), 0);
        QCOMPARE(server.dword(s_nBase + 24), 0);
        QCOMPARE(int(server.word(s_nBase + 30)), 0);  // 20261126 ZJH 没检成：码内容也清 0
        QCOMPARE(server.dword(s_nBase + plc::s_nValues), 12345);
        server.setDword(s_nBase + plc::s_nParam2, 0);
        ctrl.stop();
        // 20261125 ZJH 真算出 CPK：没勾“CPK 发给 PLC”，逐行定照样按行发 CPK；满 30 件已就绪 1（评审要的用例）
        QVERIFY(ctrl.setParam(nFake, "spread", JsonNode::number(0.2), strErr));
        QList<PlcValueRow> listCpkRows = listRows;
        listCpkRows.append({QStringLiteral("cpk:%1.value").arg(nFake), 26});
        QVERIFY2(ctrl.setShotPlcRows(true, listCpkRows, strErr), qPrintable(strErr));
        QVERIFY2(ctrl.grab(strErr), qPrintable(strErr));
        QVERIFY2(ctrl.start(strErr), qPrintable(strErr));
        for (int i = 1; i <= 30; ++i) {
            QCOMPARE(send(server, s_nBase, plc::s_nCmdDetect, 1), shot_code::s_nOk);
        }
        QCOMPARE(int(server.word(s_nBase + 22)), 1);  // 20261125 ZJH 已就绪
        const std::optional<double> optCpk = ctrl.cpk().rows(ctrl.currentShotId(), 1, 0, 50).value(0).optCpk;
        QVERIFY(optCpk);
        QVERIFY2(std::abs(server.dword(s_nBase + 26) - *optCpk * 1000) <= 1,
                 qPrintable(QStringLiteral("%1 %2").arg(server.dword(s_nBase + 26)).arg(*optCpk)));
        ctrl.stop();
        // 20261125 ZJH 行要写的项在判定里没有：开始生产拦住（评审发现）
        listCpkRows.append({QStringLiteral("item:%1.nothing").arg(nFake), 40});
        QVERIFY2(ctrl.setShotPlcRows(true, listCpkRows, strErr), qPrintable(strErr));
        QVERIFY(!ctrl.start(strErr));
        QVERIFY2(strErr.contains(QStringLiteral("没启用")), qPrintable(strErr));
        QVERIFY2(ctrl.setShotPlcRows(true, listRows, strErr), qPrintable(strErr));
        // 20261125 ZJH 一行压到视觉触发：存得进（界面标红），开始生产拦住
        listRows[1].nOffset = plc::s_nVisionTrigger;
        QVERIFY2(ctrl.setShotPlcRows(true, listRows, strErr), qPrintable(strErr));
        QVERIFY(!ctrl.start(strErr));
        QVERIFY2(strErr.contains(QStringLiteral("结果区第 2 行")) && strErr.contains(QStringLiteral("视觉触发")),
                 qPrintable(strErr));
        // 20261125 ZJH 数据项的工具删了：也拦
        listRows[1].nOffset = 22;
        listRows.append({QStringLiteral("item:99999.value"), 40});
        QVERIFY2(ctrl.setShotPlcRows(true, listRows, strErr), qPrintable(strErr));
        QVERIFY(!ctrl.start(strErr));
        QVERIFY2(strErr.contains(QStringLiteral("第 6 行")) && strErr.contains(QStringLiteral("删了")),
                 qPrintable(strErr));
        // 20261125 ZJH 每行的基本检查不过：不存
        listRows.last().strType = QStringLiteral("text");
        QVERIFY(!ctrl.setShotPlcRows(true, listRows, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("第 6 行")), qPrintable(strErr));
        // 20261126 ZJH 码内容指的工具删了：也拦
        listRows.removeLast();
        listRows.append({QStringLiteral("code:99999"), 40, QStringLiteral("ascii")});
        listRows.last().nWords = 4;  // 20261126 ZJH 40 ~ 43，不压到视觉状态
        QVERIFY2(ctrl.setShotPlcRows(true, listRows, strErr), qPrintable(strErr));
        QVERIFY(!ctrl.start(strErr));
        QVERIFY2(strErr.contains(QStringLiteral("第 6 行")) && strErr.contains(QStringLiteral("删了")),
                 qPrintable(strErr));
    }

    // 20261124 ZJH 连拍验收 1（docs/07 第 11 节）：一串 10 张，合并回、逐张回各跑 100 串，每串的回复码、收到张数、
    // 逐张结果区（已写张数、每张码和第一项）逐条对
    void burstHundred() {
        QTemporaryDir tmp;
        AppController ctrl(tmp.filePath("data"), nullptr, true);
        makeProject(ctrl);
        QString strErr;
        PlcTestServer server(PlcTestServer::Kind::Mc);
        QVERIFY(server.listen());
        connectTo(ctrl, server);
        const int nArea = s_nBase + 100;
        server.setDword(s_nBase + plc::s_nParam2, 0);
        for (const QString& strReply : {QStringLiteral("merge"), QStringLiteral("each")}) {
            AcquireSetting acq = ctrl.currentShot()->acquire;
            acq.strMode = QStringLiteral("burst");
            acq.nCount = 10;
            acq.strReply = strReply;
            QVERIFY2(ctrl.setShotAcquire(acq, strErr), qPrintable(strErr));
            QVERIFY2(ctrl.start(strErr), qPrintable(strErr));
            QTRY_COMPARE_WITH_TIMEOUT(ctrl.plcState(), AppController::PlcState::Connected, 3000);
            QElapsedTimer timer;
            timer.start();
            for (int nSeries = 1; nSeries <= 100; ++nSeries) {
                const QString strWhere = QStringLiteral("%1 第 %2 串").arg(strReply).arg(nSeries);
                QVERIFY2(send(server, s_nBase, plc::s_nCmdBurstStart, 1) == 1, qPrintable(strWhere));
                // 20261124 ZJH 逐张回：不发结束也能等到已写张数到 10
                if (strReply == QStringLiteral("each")) {
                    QTRY_COMPARE_WITH_TIMEOUT(int(server.word(nArea)), 10, 3000);
                } else {
                    QTest::qWait(20);
                }
                QVERIFY2(send(server, s_nBase, plc::s_nCmdBurstEnd, 1) == shot_code::s_nOk, qPrintable(strWhere));
                QVERIFY2(server.dword(s_nBase + plc::s_nReplyData) == 10, qPrintable(strWhere));
                QVERIFY2(server.word(nArea) == 10, qPrintable(strWhere));
                for (int k = 0; k < 10; ++k) {
                    QVERIFY2(server.word(nArea + 2 + 8 * k) == 1 && server.dword(nArea + 2 + 8 * k + 2) == 5500,
                             qPrintable(QStringLiteral("%1 第 %2 张").arg(strWhere).arg(k + 1)));
                }
            }
            qInfo().noquote() << strReply << "100 串（每串 10 张）用了" << timer.elapsed() << "ms";
            QTRY_COMPARE_WITH_TIMEOUT(ctrl.stat(ctrl.currentShotId()).nOk, 100, 3000);  // 20261124 ZJH 一串记一拍
            ctrl.stop();
        }
        QCOMPARE(countAlarms(ctrl, QStringLiteral("漏了")), 0);
        QCOMPARE(countAlarms(ctrl, QStringLiteral("多了")), 0);
    }

    // 20261123 ZJH 检测、换品种、查品种、复位
    void commands() {
        QTemporaryDir tmp;
        AppController ctrl(tmp.filePath("data"), nullptr, true);
        makeProject(ctrl);
        PlcTestServer server(PlcTestServer::Kind::Mc);
        QVERIFY(server.listen());
        connectTo(ctrl, server);
        QVERIFY(ctrl.plcStatusText().contains(QStringLiteral("已连接")));
        QVERIFY(plc_port::online());
        QVERIFY(plc_port::handshakeWrites());
        // 20261125 ZJH 新拍照位自带发送结果（docs/11 Q1a）：连上 PLC 后重抓一帧，钉图结果里发送结果才算发得出去
        {
            QString strGrabErr;
            QVERIFY2(ctrl.grab(strGrabErr), qPrintable(strGrabErr));
        }
        // 20261123 ZJH 没在生产：检测回 −3，报一次警
        QCOMPARE(send(server, s_nBase, plc::s_nCmdDetect, 1), shot_code::s_nGrabFailed);
        QCOMPARE(send(server, s_nBase, plc::s_nCmdDetect, 1), shot_code::s_nGrabFailed);
        QCOMPARE(countAlarms(ctrl, QStringLiteral("没在生产")), 1);
        QTRY_COMPARE_WITH_TIMEOUT(int(server.word(s_nBase + plc::s_nStatus)), plc::s_nStateStopped, 2000);
        // 20261123 ZJH 查品种在调机时也能回
        QCOMPARE(send(server, s_nBase, plc::s_nCmdQueryRecipe, 0), 1);
        QCOMPARE(server.dword(s_nBase + plc::s_nReplyData), 1);
        // 20261123 ZJH 开始生产：+48 变运行；不再按间隔自己触发
        QString strErr;
        QVERIFY2(ctrl.start(strErr), qPrintable(strErr));
        QTRY_COMPARE_WITH_TIMEOUT(int(server.word(s_nBase + plc::s_nStatus)), plc::s_nStateRunning, 2000);
        const int nShot = ctrl.currentShotId();
        QTest::qWait(600);
        QCOMPARE(ctrl.stat(nShot).nOk + ctrl.stat(nShot).nNg, 0);
        // 20261123 ZJH 检测拍照号 1：OK，+56 回拍照号，+60 起判定项 ×1000
        QCOMPARE(send(server, s_nBase, plc::s_nCmdDetect, 1), shot_code::s_nOk);
        QCOMPARE(server.dword(s_nBase + plc::s_nReplyData), 1);
        QCOMPARE(server.dword(s_nBase + plc::s_nValues), 5500);
        QTRY_COMPARE_WITH_TIMEOUT(ctrl.stat(nShot).nOk, 1, 2000);
        // 20261123 ZJH 记录里补上了回写、受理到写回的用时（docs/05 第 9 节）
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                QString strQueryErr;
                ctrl.recordDb().flush(1000);
                const QList<RecordRow> listRows = ctrl.recordDb().query(RecordFilter{}, strQueryErr);
                return !listRows.isEmpty() && listRows.first().dMsTotal > 0 &&
                       listRows.first().dMsTotal >= listRows.first().dMsWrite;
            }(),
            3000);
        // 20261125 ZJH 检测带序列号（+8 起 ASCII）、腔体号（参数 2）：记进记录（docs/11 Q19）；腔体号负数回 −2
        const QList<quint16> listSerial = plc::encodeAsciiWords(QStringLiteral("SN-0001"), plc::s_nSerialWords);
        for (int i = 0; i < listSerial.size(); ++i) {
            server.setWord(s_nBase + plc::s_nSerial + i, listSerial[i]);
        }
        server.setDword(s_nBase + plc::s_nParam2, 3);
        QCOMPARE(send(server, s_nBase, plc::s_nCmdDetect, 1), shot_code::s_nOk);
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                QString strQueryErr;
                ctrl.recordDb().flush(1000);
                const QList<RecordRow> listRows = ctrl.recordDb().query(RecordFilter{}, strQueryErr);
                return !listRows.isEmpty() && listRows.first().nCavity == 3 &&
                       listRows.first().strSerial == QStringLiteral("SN-0001");
            }(),
            3000);
        server.setDword(s_nBase + plc::s_nParam2, -1);
        QCOMPARE(send(server, s_nBase, plc::s_nCmdDetect, 1), shot_code::s_nBadParam);
        server.setDword(s_nBase + plc::s_nParam2, 0);
        for (int i = 0; i < plc::s_nSerialWords; ++i) {
            server.setWord(s_nBase + plc::s_nSerial + i, 0);
        }
        // 20261123 ZJH 拍照号不存在、为 0：−2
        QCOMPARE(send(server, s_nBase, plc::s_nCmdDetect, 9), shot_code::s_nBadParam);
        QCOMPARE(send(server, s_nBase, plc::s_nCmdDetect, 0), shot_code::s_nBadParam);
        // 20261123 ZJH 生产中换品种 2：下一拍按品种 2 做（NG，值 9）
        QCOMPARE(send(server, s_nBase, plc::s_nCmdSwitchRecipe, 2), 1);
        QCOMPARE(ctrl.currentRecipeNo(), 2);
        QCOMPARE(send(server, s_nBase, plc::s_nCmdQueryRecipe, 0), 1);
        QCOMPARE(server.dword(s_nBase + plc::s_nReplyData), 2);
        QCOMPARE(send(server, s_nBase, plc::s_nCmdDetect, 1), shot_code::s_nNg);
        QCOMPARE(server.dword(s_nBase + plc::s_nValues), 9000);
        // 20261123 ZJH 品种不存在、为 0：−2，当前品种不变
        QCOMPARE(send(server, s_nBase, plc::s_nCmdSwitchRecipe, 99), shot_code::s_nBadParam);
        QCOMPARE(send(server, s_nBase, plc::s_nCmdSwitchRecipe, 0), shot_code::s_nBadParam);
        QCOMPARE(ctrl.currentRecipeNo(), 2);
        // 20261123 ZJH 不认识的指令：−9
        QCOMPARE(send(server, s_nBase, 33, 1), -9);
        // 20261123 ZJH 停止：+48 变停止，检测回 −3
        // 20261123 ZJH 生产中钉图不动（还是品种 1 的结果）
        QVERIFY2(ctrl.result() && ctrl.result()->bOk, qPrintable(ctrl.result() ? ctrl.result()->strReason : QString()));
        ctrl.stop();
        QVERIFY(ctrl.result() && !ctrl.result()->bOk);  // 20261123 ZJH 停止后钉图按品种 2 重算（值 9，NG）
        QTRY_COMPARE_WITH_TIMEOUT(int(server.word(s_nBase + plc::s_nStatus)), plc::s_nStateStopped, 2000);
        QCOMPARE(send(server, s_nBase, plc::s_nCmdDetect, 1), shot_code::s_nGrabFailed);
        // 20261123 ZJH 复位：回 1
        QCOMPARE(send(server, s_nBase, plc::s_nCmdReset, 0), 1);
    }

    // 20261123 ZJH 改设置立即生效、能撤销；设置不全时说清原因；改回“没设”工具回到进程内的表
    void settingsLive() {
        QTemporaryDir tmp;
        AppController ctrl(tmp.filePath("data"), nullptr, true);
        makeProject(ctrl);
        QCOMPARE(ctrl.plcState(), AppController::PlcState::None);
        QVERIFY(!plc_port::handshakeWrites());
        PlcTestServer server(PlcTestServer::Kind::Mc);
        QVERIFY(server.listen());
        connectTo(ctrl, server);
        // 20261123 ZJH 端口改错：断开
        PlcSettings settings = ctrl.plcSettings();
        settings.nPort = 1;
        QString strErr;
        QVERIFY(ctrl.setPlcSettings(settings, strErr));
        QTRY_VERIFY_WITH_TIMEOUT(ctrl.plcStatusText().contains(QStringLiteral("断开")), 3000);
        QVERIFY(!plc_port::online());
        QVERIFY(!plc_port::test(strErr));
        QVERIFY2(strErr.contains(QStringLiteral("连不上")), qPrintable(strErr));
        // 20261123 ZJH 撤销：回到对的端口，自己连上
        QVERIFY(ctrl.undo());
        QTRY_COMPARE_WITH_TIMEOUT(ctrl.plcState(), AppController::PlcState::Connected, 3000);
        QVERIFY2(plc_port::test(strErr), qPrintable(strErr));
        // 20261123 ZJH 没填 IP：不连，说原因
        settings = ctrl.plcSettings();
        settings.strHost.clear();
        QVERIFY(ctrl.setPlcSettings(settings, strErr));
        QCOMPARE(ctrl.plcState(), AppController::PlcState::Disconnected);
        QVERIFY2(ctrl.plcStatusText().contains(QStringLiteral("IP")), qPrintable(ctrl.plcStatusText()));
        // 20261123 ZJH 超范围的数：拒绝，不进撤销
        const int nUndo = ctrl.session().undoCount();
        settings.nPollMs = 0;
        QVERIFY(!ctrl.setPlcSettings(settings, strErr));
        QVERIFY(strErr.contains(QStringLiteral("轮询")));
        QCOMPARE(ctrl.session().undoCount(), nUndo);
        // 20261123 ZJH 改回没设
        QVERIFY(ctrl.setPlcSettings(PlcSettings{}, strErr));
        QCOMPARE(ctrl.plcState(), AppController::PlcState::None);
        QVERIFY(!plc_port::handshakeWrites());
    }

    // 20261123 ZJH 生产时存图、写记录库（没设 PLC，按间隔模拟触发）：存下的图和库里的条数对得上，库里记着图在哪
    void storageDuringProduction() {
        QTemporaryDir tmp;
        AppController ctrl(tmp.filePath("data"), nullptr, true);
        makeProject(ctrl);
        QString strErr;
        QVERIFY(ctrl.setShotSave({QStringLiteral("all"), 10, true}, strErr));
        StorageSetting storage;
        storage.strImageRoot = tmp.filePath("图");
        storage.nMinFreeGb = 0;
        QVERIFY(ctrl.setStorage(storage, strErr));
        QCOMPARE(ctrl.imageRoot(), tmp.filePath("图"));
        QVERIFY(!ctrl.setShotSave({QStringLiteral("some"), 10, true}, strErr));  // 20261123 ZJH 不认识的方式
        ctrl.setProductionIntervalMs(50);
        QVERIFY2(ctrl.start(strErr), qPrintable(strErr));
        const int nShot = ctrl.currentShotId();
        QTRY_VERIFY_WITH_TIMEOUT(ctrl.stat(nShot).nOk >= 5, 10000);
        ctrl.stop();
        const int nShots = ctrl.stat(nShot).nOk + ctrl.stat(nShot).nNg;
        int nPng = 0;
        QDirIterator it(tmp.filePath("图"), {QStringLiteral("*.png")}, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            it.next();
            ++nPng;
        }
        QCOMPARE(nPng, nShots);
        RecordFilter filter;
        filter.nLimit = 0;
        strErr.clear();
        const QList<RecordRow> listRows = ctrl.recordDb().query(filter, strErr);
        QVERIFY2(strErr.isEmpty(), qPrintable(strErr));
        QCOMPARE(int(listRows.size()), nShots);
        QCOMPARE(listRows.front().strShot, ctrl.currentShot()->strName);
        QCOMPARE(listRows.front().strRecipe, QStringLiteral("品种1"));
        QCOMPARE(listRows.front().listImages.size(), 1);
        QVERIFY(QFileInfo::exists(listRows.front().listImages.front()));
    }

    // 20261123 ZJH 工位基址改了：按新基址读写
    void baseChanged() {
        QTemporaryDir tmp;
        AppController ctrl(tmp.filePath("data"), nullptr, true);
        makeProject(ctrl);
        PlcTestServer server(PlcTestServer::Kind::Kv);
        QVERIFY(server.listen());
        PlcSettings settings;
        settings.strKind = QStringLiteral("kvlink");
        settings.strHost = QStringLiteral("127.0.0.1");
        settings.nPort = server.port();
        QString strErr;
        QVERIFY(ctrl.setPlcSettings(settings, strErr));
        QTRY_COMPARE_WITH_TIMEOUT(ctrl.plcState(), AppController::PlcState::Connected, 3000);
        QVERIFY(ctrl.setStationPlcBase(ctrl.doc()->project.listStations[0].nId, 500, strErr));
        QTRY_COMPARE_WITH_TIMEOUT(ctrl.plcState(), AppController::PlcState::Connected, 3000);
        QCOMPARE(send(server, 500, plc::s_nCmdQueryRecipe, 0), 1);
        QCOMPARE(server.dword(500 + plc::s_nReplyData), 1);
    }
};

QTEST_MAIN(TstUiPlc)
#include "tst_ui_plc.moc"
