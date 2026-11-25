// 20261124 ZJH 真相机一图多件（docs/06 第 13 节，用户 2026-11-24 要真相机试）：海康相机对着显示器，显示器上 AlignSim
// 「大视野拾取」页全屏画一片产品。只在设了 GW_HIK_SERIAL 时跑，没设跳过；GW_HIK_MULTI_OUT 指定存图目录。
//   snap：抓一帧存成 view.png（看相机拍到了什么、件多大）；GW_HIK_MULTI_EXPOSURE 设曝光（微秒）
//   run ：在第一帧最大的那件上框住整件、训练轮廓匹配，改成一图多件；连抓 GW_HIK_MULTI_SHOTS 帧（缺省 20），
//         每帧逐件跑，打印件数、每件毫米坐标、用时，存画了结果的图；件数每帧应一样（画面不动），找一次不超过 100 ms
//   burst：20261124 ZJH P4 真相机连拍（触发线没接，用户定软触发模拟）：一串 10 张，模拟生产连跑 GW_HIK_BURST_SERIES 串
//         （缺省 5），每串收齐 10 张、没漏没多、相机帧号一张接一张
#include <QtTest>

#include "AppController.h"
#include "gw/acq/ImageFile.h"
#include "gw/core/ModelEdit.h"
#include "gw/store/ImageSaver.h"

using namespace gw;

class TstHikMulti : public QObject {
    Q_OBJECT

private:
    QString m_strSerial;  // 20261124 ZJH 相机序列号
    QString m_strOut;     // 20261124 ZJH 存图目录

    // 20261124 ZJH 建方案、接海康相机、抓一帧
    bool openCamera(AppController& ctrl, QString& strErr) {
        if (!ctrl.newProject("真相机多件", "品种1", {{"工位1", 1}}, strErr)) {
            return false;
        }
        Camera cfg = ctrl.doc()->project.listCameras.first();
        cfg.strKind = QStringLiteral("hik");
        cfg.strSource = m_strSerial;
        if (!ctrl.setCameraConfig(cfg.nId, cfg, strErr) || !ctrl.grab(strErr)) {
            return false;
        }
        // 20261124 ZJH GW_HIK_MULTI_EXPOSURE（微秒）：显示器拍出来偏暗时加曝光，改完再抓一帧
        if (qEnvironmentVariableIntValue("GW_HIK_MULTI_EXPOSURE") > 0) {
            const int nSource = ctrl.currentShot()->listTools.first().nId;
            return ctrl.setParam(nSource, "exposureUs",
                                 JsonNode::number(qEnvironmentVariableIntValue("GW_HIK_MULTI_EXPOSURE")), strErr) &&
                   ctrl.grab(strErr);
        }
        return true;
    }

private Q_SLOTS:
    void initTestCase() {
        m_strSerial = qEnvironmentVariable("GW_HIK_SERIAL");
        if (m_strSerial.isEmpty()) {
            QSKIP("没设 GW_HIK_SERIAL");
        }
        m_strOut = qEnvironmentVariable("GW_HIK_MULTI_OUT", QDir::tempPath() + "/gw_hik_multi");
        QDir().mkpath(m_strOut);
    }

    // 20261124 ZJH 抓一帧存下来
    void snap() {
        QTemporaryDir tmp;
        AppController ctrl(tmp.filePath("data"), nullptr, true);
        QString strErr;
        QVERIFY2(openCamera(ctrl, strErr), qPrintable(strErr));
        const Image img = ctrl.pinned()->first().image;
        qInfo().noquote() << "相机出图" << img.width() << "x" << img.height();
        QVERIFY2(writeImageFile(img, m_strOut + "/view.png", strErr), qPrintable(strErr));
    }

    // 20261124 ZJH 真相机连拍
    void burst() {
        if (!qEnvironmentVariableIsSet("GW_HIK_BURST")) {
            QSKIP("没设 GW_HIK_BURST");
        }
        QTemporaryDir tmp;
        AppController ctrl(tmp.filePath("data"), nullptr, true);
        QString strErr;
        QVERIFY2(openCamera(ctrl, strErr), qPrintable(strErr));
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
        AcquireSetting acq = ctrl.currentShot()->acquire;
        acq.strMode = QStringLiteral("burst");
        acq.nCount = 10;
        QVERIFY2(ctrl.setShotAcquire(acq, strErr), qPrintable(strErr));
        const int nSeriesWant = qEnvironmentVariableIntValue("GW_HIK_BURST_SERIES") > 0
                                    ? qEnvironmentVariableIntValue("GW_HIK_BURST_SERIES")
                                    : 5;
        QVERIFY2(ctrl.start(strErr), qPrintable(strErr));
        QSet<quint64> setSeen;  // 20261124 ZJH 看过的串（序号）
        QElapsedTimer timer;
        timer.start();
        while (setSeen.size() < nSeriesWant && timer.elapsed() < 120000) {
            QTest::qWait(20);
            const std::shared_ptr<const ShotOutput> pOut = ctrl.lastOutput(nShot);
            if (!pOut || !pOut->pResult->bBurst || setSeen.contains(pOut->pResult->nSeq)) {
                continue;
            }
            const ShotResult& series = *pOut->pResult;
            setSeen.insert(series.nSeq);
            QStringList listSeq;
            quint64 nPrev = 0;
            bool bConsecutive = true;
            for (const ShotImages& images : pOut->listBurstImages) {
                const quint64 nSeq = images.isEmpty() ? 0 : images.first().nSeq;
                listSeq << QString::number(nSeq);
                bConsecutive = bConsecutive && nSeq > 0 && (nPrev == 0 || nSeq == nPrev + 1);
                nPrev = nSeq;
            }
            qInfo().noquote() << QStringLiteral("第 %1 串：收 %2 / %3 张，多 %4，码 %5，取图 %6 ms，相机帧号 %7")
                                     .arg(setSeen.size())
                                     .arg(series.nBurstReceived)
                                     .arg(series.nBurstCount)
                                     .arg(series.nBurstExtra)
                                     .arg(series.nCode)
                                     .arg(series.dMsGrab, 0, 'f', 0)
                                     .arg(listSeq.join(' '));
            QCOMPARE(series.nBurstReceived, 10);
            QCOMPARE(series.nBurstExtra, 0);
            QCOMPARE(series.nCode, shot_code::s_nOk);
            QVERIFY2(bConsecutive, qPrintable(listSeq.join(' ')));
        }
        ctrl.stop();
        QCOMPARE(setSeen.size(), nSeriesWant);
        for (const AppController::Alarm& alarm : ctrl.alarms()) {
            qInfo().noquote() << "报警：" << alarm.strText;
            QVERIFY2(!alarm.strText.contains(QStringLiteral("漏了")) && !alarm.strText.contains(QStringLiteral("丢了")),
                     qPrintable(alarm.strText));
        }
    }

    // 20261124 ZJH 训练、连拍、逐件
    void run() {
        if (!qEnvironmentVariableIsSet("GW_HIK_MULTI_RUN")) {
            QSKIP("没设 GW_HIK_MULTI_RUN");
        }
        QTemporaryDir tmp;
        AppController ctrl(tmp.filePath("data"), nullptr, true);
        QString strErr;
        QVERIFY2(openCamera(ctrl, strErr), qPrintable(strErr));
        QVERIFY2(ctrl.setShotPieces(QStringLiteral("multi"), strErr), qPrintable(strErr));
        QVERIFY2(ctrl.setCalib(0.05, 0.05, strErr), qPrintable(strErr));  // 20261124 ZJH 比例只为出毫米数，不是真标定
        ctrl.selectTool(ctrl.currentShot()->listTools.first().nId);
        QVERIFY2(ctrl.addTool("shape", strErr), qPrintable(strErr));
        const int nShape = ctrl.currentToolId();
        // 20261124 ZJH 框住最大的一件（亮的前景里面积最大的一块）；GW_HIK_MULTI_BOX=x,y,w,h 时用给的框
        const QStringList listBox = qEnvironmentVariable("GW_HIK_MULTI_BOX").split(',');
        if (listBox.size() == 4) {
            QVERIFY(ctrl.setParam(nShape, "box",
                                  JsonNode::object({{"x", JsonNode::number(listBox[0].toDouble())},
                                                    {"y", JsonNode::number(listBox[1].toDouble())},
                                                    {"w", JsonNode::number(listBox[2].toDouble())},
                                                    {"h", JsonNode::number(listBox[3].toDouble())}}),
                                  strErr));
            QVERIFY(ctrl.setParam(nShape, "origin",
                                  JsonNode::object({{"x", JsonNode::number(listBox[0].toDouble())},
                                                    {"y", JsonNode::number(listBox[1].toDouble())}}),
                                  strErr));
        } else {
            QVERIFY2(ctrl.runAction(nShape, "fitbox", strErr), qPrintable(strErr));
        }
        QVERIFY2(ctrl.setParam(nShape, "angleRange", JsonNode::number(180), strErr), qPrintable(strErr));
        QString strNote;
        QVERIFY2(ctrl.runAction(nShape, "train", strErr, &strNote), qPrintable(strErr));
        qInfo().noquote() << "训练：" << strNote;
        const int nShots = qEnvironmentVariableIntValue("GW_HIK_MULTI_SHOTS") > 0
                               ? qEnvironmentVariableIntValue("GW_HIK_MULTI_SHOTS")
                               : 20;
        int nFirstCount = -1;
        double dSlowest = 0;
        for (int i = 1; i <= nShots; ++i) {
            QVERIFY2(ctrl.grab(strErr), qPrintable(strErr));
            const ShotResult* pResult = ctrl.result();
            QVERIFY(pResult && pResult->bMulti);
            const ToolRun* pRun = nullptr;
            // 20261126 ZJH 不用 value(0)：临时副本里的指针出了循环就悬空
            QVERIFY(!pResult->listPieces.isEmpty());
            for (const ToolRun& run : pResult->listPieces.front().listTools) {
                pRun = run.nToolId == nShape ? &run : pRun;
            }
            const double dMs = pRun ? pRun->result.dMs : 0;
            dSlowest = std::max(dSlowest, dMs);
            QStringList listPieces;
            for (const PieceResult& piece : pResult->listPieces) {
                listPieces << QStringLiteral("%1(%2,%3,%4°)")
                                  .arg(piece.nIndex)
                                  .arg(piece.pose->dX, 0, 'f', 1)
                                  .arg(piece.pose->dY, 0, 'f', 1)
                                  .arg(piece.pose->dAngleDeg, 0, 'f', 1);
            }
            qInfo().noquote() << QStringLiteral("第 %1 帧：%2 件，轮廓匹配 %3 ms，%4 %5")
                                     .arg(i)
                                     .arg(pResult->listPieces.size())
                                     .arg(dMs, 0, 'f', 1)
                                     .arg(pResult->strReason, listPieces.join(' '));
            if (nFirstCount < 0) {
                nFirstCount = static_cast<int>(pResult->listPieces.size());
            }
            QCOMPARE(static_cast<int>(pResult->listPieces.size()), nFirstCount);  // 20261124 ZJH 画面不动，件数不变
            // 20261124 ZJH 头一帧、最后一帧存原图和画了结果的图
            if (i == 1 || i == nShots) {
                const QString strBase = QStringLiteral("%1/shot%2").arg(m_strOut).arg(i);
                QVERIFY2(writeImageFile(ctrl.pinned()->first().image, strBase + ".png", strErr), qPrintable(strErr));
                QVERIFY2(ImageSaver::writeResultJpg(ctrl.pinned()->first().image, resultGraphics(*pResult),
                                                    strBase + "_结果.jpg", strErr),
                         qPrintable(strErr));
            }
        }
        qInfo().noquote() << QStringLiteral("%1 帧，每帧 %2 件，轮廓匹配最慢 %3 ms")
                                 .arg(nShots)
                                 .arg(nFirstCount)
                                 .arg(dSlowest, 0, 'f', 1);
        QVERIFY(nFirstCount >= 2);
        QVERIFY2(dSlowest <= 100, qPrintable(QString::number(dSlowest)));
    }
};

QTEST_MAIN(TstHikMulti)
#include "tst_hik_multi.moc"
