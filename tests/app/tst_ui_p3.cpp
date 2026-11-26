// 20261124 ZJH P3 一图多件界面（docs/06 第 8、9、13 节）：拍照位设置里改成一图多件、最多几件、发送顺序（改了就生效、
// 能撤销）；在一件上训练轮廓匹配，钉图上找出每一件；点哪件调哪件；「找几个」标灰；PLC 指令清单页列出多件结果区；
// 生产时 PLC 发检测，多件结果区写回件数、每件状态和毫米坐标；生产画面按件列；新加的控件都有悬停说明
#include <QtTest>

#include <QComboBox>
#include <QLabel>
#include <QSpinBox>
#include <QTableWidget>

#include "AppController.h"
#include "ImageCanvas.h"
#include "MainWindow.h"
#include "PlcTestServer.h"
#include "Theme.h"
#include "gw/core/PlcMap.h"

using namespace gw;
using gw::test::PlcTestServer;

namespace {

constexpr int s_nBase = 100;  // 20261124 ZJH 新建方案的工位 1 基址（缺省 100）

// 20261124 ZJH 扮演 PLC 发一条指令并等回复；返回结果码，等不到返回 −999
int send(PlcTestServer& server, int nBase, int nCode, qint32 nParam1, int nTimeoutMs = 8000) {
    server.setWord(nBase + plc::s_nVisionTrigger, 0);
    server.setDword(nBase + plc::s_nParam1, nParam1);
    server.setWord(nBase + plc::s_nCommand, static_cast<quint16>(nCode));
    server.setWord(nBase + plc::s_nPlcTrigger, 1);
    QElapsedTimer timer;
    timer.start();
    while (server.word(nBase + plc::s_nVisionTrigger) != 1) {
        if (timer.elapsed() > nTimeoutMs) {
            return -999;
        }
        QTest::qWait(5);
    }
    const int nResult = static_cast<qint16>(server.word(nBase + plc::s_nResultCode));
    server.setWord(nBase + plc::s_nVisionTrigger, 0);  // 20261124 ZJH 取走
    return nResult;
}

}  // namespace

class TstUiP3 : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_tmp;  // 20261124 ZJH 数据根
    std::unique_ptr<AppController> m_pCtrl;
    std::unique_ptr<MainWindow> m_pWindow;
    int m_nShape = 0;  // 20261124 ZJH 轮廓匹配的工具 id

    template <typename W = QWidget>
    W* find(const QString& strName) {
        return m_pWindow->findChild<W*>(strName);
    }

    // 20261124 ZJH 下拉选某个数据（触发 activated，和人点一样）
    void choose(const QString& strCombo, const QVariant& data) {
        auto* pCombo = find<QComboBox>(strCombo);
        QVERIFY2(pCombo, qPrintable(strCombo));
        const int nIndex = pCombo->findData(data);
        QVERIFY2(nIndex >= 0, qPrintable(QStringLiteral("%1 没有 %2").arg(strCombo, data.toString())));
        pCombo->setCurrentIndex(nIndex);
        Q_EMIT pCombo->activated(nIndex);
        QCoreApplication::processEvents();
    }

    // 20261124 ZJH 设了 GW_UI_SHOTS=<目录> 时截一张主窗口，方便人看布局
    void snap(const QString& strWhat) {
        const QString strDir = qEnvironmentVariable("GW_UI_SHOTS");
        if (strDir.isEmpty()) {
            return;
        }
        QDir().mkpath(strDir);
        QCoreApplication::processEvents();
        m_pWindow->grab().save(QStringLiteral("%1/p3_%2.png").arg(strDir, strWhat));
    }

    // 20261124 ZJH 这些控件都要有悬停说明
    void checkTips(const QStringList& listNames) {
        for (const QString& strName : listNames) {
            QWidget* pWidget = find(strName);
            QVERIFY2(pWidget, qPrintable(QStringLiteral("找不到 %1").arg(strName)));
            QVERIFY2(!pWidget->toolTip().trimmed().isEmpty(),
                     qPrintable(QStringLiteral("%1 没有悬停说明").arg(strName)));
        }
    }

private Q_SLOTS:
    void initTestCase() {
        QVERIFY(m_tmp.isValid());
        applyTheme(*qApp);
        m_pCtrl = std::make_unique<AppController>(m_tmp.filePath("data"), nullptr, true);
        m_pWindow = std::make_unique<MainWindow>(*m_pCtrl);
        m_pWindow->resize(1440, 860);
        m_pWindow->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_pWindow.get()));
        QString strErr;
        QVERIFY2(m_pCtrl->newProject("多件线", "品种1", {{"工位1", 1}}, strErr), qPrintable(strErr));
        // 20261124 ZJH 合成图一张 6 件
        const int nCamera = m_pCtrl->doc()->project.listCameras.first().nId;
        QVERIFY2(m_pCtrl->setCameraSource(nCamera, QStringLiteral("synth:φ8 小件 × 6"), strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->setCalib(0.05, 0.05, strErr), qPrintable(strErr));
    }

    // 20261124 ZJH 拍照位设置：改成一图多件、最多几件、发送顺序；改了就生效，能撤销；单件时多件设置藏起来
    void shotPanel() {
        m_pCtrl->setView(AppController::View::Shot);
        QCoreApplication::processEvents();
        checkTips({"shotPieces", "multiMax", "multiExpect", "multiFirst", "multiSecond"});
        QVERIFY(!find("multiBox")->isVisible());  // 20261124 ZJH 单件：不显示
        const int nUndo = m_pCtrl->session().undoCount();
        choose("shotPieces", QStringLiteral("multi"));
        QCOMPARE(m_pCtrl->currentShot()->strPieces, QStringLiteral("multi"));
        QCOMPARE(m_pCtrl->session().undoCount(), nUndo + 1);
        QVERIFY(find("multiBox")->isVisible());
        find<QSpinBox>("multiMax")->setValue(8);
        QCOMPARE(m_pCtrl->currentShot()->multi.nMaxCount, 8);
        choose("multiFirst", QStringLiteral("x1"));  // 20261124 ZJH 先按 X 从右到左
        QCOMPARE(m_pCtrl->currentShot()->multi.strFirstAxis, QStringLiteral("x"));
        QVERIFY(m_pCtrl->currentShot()->multi.bFirstDesc);
        QCOMPARE(find<QComboBox>("multiSecond")->itemText(0), QStringLiteral("再按 Y 从上到下"));
        QVERIFY(m_pCtrl->undo());  // 20261124 ZJH 最多几件、顺序连着改，合成一步
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->currentShot()->multi, MultiSetting{});
        QCOMPARE(find<QSpinBox>("multiMax")->value(), 20);
        QVERIFY(m_pCtrl->undo());  // 20261124 ZJH 撤回单件
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->currentShot()->strPieces, QStringLiteral("single"));
        QVERIFY(!find("multiBox")->isVisible());
        QVERIFY(m_pCtrl->redo());
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->currentShot()->strPieces, QStringLiteral("multi"));
        snap("shot");
    }

    // 20261124 ZJH 在一件上训练轮廓匹配：钉图上找出每一件，件号按发送顺序；点哪件调哪件；「找几个」标灰
    void piecesOnPinned() {
        QString strErr;
        m_pCtrl->selectTool(m_pCtrl->currentShot()->listTools.first().nId);
        QVERIFY2(m_pCtrl->addTool("shape", strErr), qPrintable(strErr));
        m_nShape = m_pCtrl->currentToolId();
        QVERIFY2(m_pCtrl->runAction(m_nShape, "fitbox", strErr), qPrintable(strErr));  // 20261124 ZJH 框住最大的一件
        QVERIFY2(m_pCtrl->setParam(m_nShape, "angleRange", JsonNode::number(30), strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->runAction(m_nShape, "train", strErr), qPrintable(strErr));
        const ShotResult* pResult = m_pCtrl->result();
        QVERIFY(pResult && pResult->bMulti);
        // 20261125 ZJH 自带的判定还没定上下限（docs/11 Q1a）：原因只能是这个，不能是件数不对
        QVERIFY2(pResult->strReason.isEmpty() || pResult->strReason.contains(QStringLiteral("还没定上下限")),
                 qPrintable(pResult->strReason));
        QCOMPARE(pResult->listPieces.size(), 6);
        // 20261124 ZJH 缺省顺序：先上一行从左到右
        for (int k = 1; k < 3; ++k) {
            QVERIFY(pResult->listPieces[k].pose->dX > pResult->listPieces[k - 1].pose->dX);
        }
        QVERIFY(pResult->listPieces[3].pose->dY > pResult->listPieces[2].pose->dY + 100);
        QVERIFY(pResult->listPieces[0].poseMm);
        QCOMPARE(m_pCtrl->currentPieceIndex(), 0);
        // 20261124 ZJH 「找几个」由最多几件管：标灰
        m_pCtrl->setView(AppController::View::Tool);
        QCoreApplication::processEvents();
        QWidget* pCountRow = find("row_count");
        QVERIFY(pCountRow);
        QVERIFY(!pCountRow->isEnabled());
        // 20261124 ZJH 点第 5 件：切到它，白框画在它上面；卡尺等后面的工具结果看这一件
        auto* pCanvas = find<ImageCanvas>("canvas");
        const Pose2D pose5 = *pResult->listPieces[4].pose;
        QTest::mouseClick(pCanvas, Qt::LeftButton, Qt::NoModifier,
                          pCanvas->toWidget(QPointF(pose5.dX + 20, pose5.dY + 10)).toPoint());
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->currentPieceIndex(), 4);
        // 20261126 ZJH 钉图条写在第几件上调（对照原型补的：原来写死“件号 1”）
        auto* pPinInfo = find<QLabel>("pinInfo");
        QVERIFY(pPinInfo);
        QVERIFY2(pPinInfo->text().contains(QStringLiteral("在第 5 件上调（共 6 件）")), qPrintable(pPinInfo->text()));
        QCOMPARE(pCanvas->highlight().size(), 4);
        QVERIFY(pCanvas->highlight().containsPoint(QPointF(pose5.dX, pose5.dY), Qt::OddEvenFill));
        QCOMPARE(m_pCtrl->toolRun(m_nShape)->result.pose, pose5);
        // 20261124 ZJH 点在两件之间的空地上：不换
        const Pose2D pose6 = *pResult->listPieces[5].pose;
        QTest::mouseClick(pCanvas, Qt::LeftButton, Qt::NoModifier,
                          pCanvas->toWidget(QPointF((pose5.dX + pose6.dX) / 2, pose5.dY)).toPoint());
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->currentPieceIndex(), 4);
        // 20261124 ZJH 重新抓一帧：件挪了，仍选离原来位置最近的那件
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        // 20261126 ZJH 新的一帧是哪一张合成图不一定（撤销、改像素当量不再重开相机，帧序号接着往下数），所以不写死件号：
        // 算出新图上离原来那件最近的是第几件，选中的就该是它
        {
            const ShotResult* pAfter = m_pCtrl->result();
            QVERIFY(pAfter && !pAfter->listPieces.isEmpty());
            int nNearest = -1;
            double dNearest = 0;
            for (int i = 0; i < pAfter->listPieces.size(); ++i) {
                if (!pAfter->listPieces[i].pose) {
                    continue;
                }
                const double dDist =
                    std::hypot(pAfter->listPieces[i].pose->dX - pose5.dX, pAfter->listPieces[i].pose->dY - pose5.dY);
                if (nNearest < 0 || dDist < dNearest) {
                    nNearest = i;
                    dNearest = dDist;
                }
            }
            QCOMPARE(m_pCtrl->currentPieceIndex(), nNearest);
        }
        snap("pieces");
    }

    // 20261124 ZJH PLC：指令清单页列多件结果区；结果区基址能改（能撤销）；生产时检测写回件数、每件状态和毫米坐标
    void plcMulti() {
        QString strErr;
        // 20261124 ZJH 加判定（生产要有）
        // 20261125 ZJH 新拍照位自带判定（docs/11 Q1a）：选中它
        m_pCtrl->gotoStep(QStringLiteral("判定"));
        QCOMPARE(m_pCtrl->currentTool()->strType, QStringLiteral("judge"));
        PlcTestServer server(PlcTestServer::Kind::Mc);
        QVERIFY(server.listen());
        PlcSettings settings;
        settings.strKind = QStringLiteral("mc3e");
        settings.strHost = QStringLiteral("127.0.0.1");
        settings.nPort = server.port();
        settings.strDevice = QStringLiteral("D");
        settings.nAckTimeoutMs = 2000;
        QVERIFY2(m_pCtrl->setPlcSettings(settings, strErr), qPrintable(strErr));
        QTRY_COMPARE_WITH_TIMEOUT(m_pCtrl->plcState(), AppController::PlcState::Connected, 3000);
        m_pCtrl->setView(AppController::View::PlcList);
        QCoreApplication::processEvents();
        const int nStation = m_pCtrl->currentStation()->nId;
        checkTips({QStringLiteral("plcMultiBase_%1").arg(nStation)});
        auto* pTable = find<QTableWidget>("plcTable");
        bool bListed = false;
        for (int i = 0; i < pTable->rowCount(); ++i) {
            bListed = bListed || (pTable->item(i, 2)->text().contains(QStringLiteral("一图多件：件数")) &&
                                  pTable->item(i, 1)->text() == QStringLiteral("D%1").arg(s_nBase + 100));
        }
        QVERIFY(bListed);
        // 20261124 ZJH 结果区压到别的区上：提示说清哪两块；撤销回去
        auto* pMultiBase = find<QSpinBox>(QStringLiteral("plcMultiBase_%1").arg(nStation));
        pMultiBase->setValue(s_nBase + 50);
        QCOMPARE(m_pCtrl->currentStation()->nPlcMultiBase, s_nBase + 50);
        QVERIFY(find("plcOverlap")->isVisible());
        QVERIFY2(find<QLabel>("plcOverlap")->text().contains(QStringLiteral("多件结果区")),
                 qPrintable(find<QLabel>("plcOverlap")->text()));
        QVERIFY(!m_pCtrl->canStart(strErr));
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        QVERIFY(!find("plcOverlap")->isVisible());
        QTRY_COMPARE_WITH_TIMEOUT(m_pCtrl->plcState(), AppController::PlcState::Connected, 3000);
        // 20261124 ZJH 生产：检测写回多件结果区
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        const int nResult = send(server, s_nBase, plc::s_nCmdDetect, 1);
        QVERIFY2(nResult == shot_code::s_nOk || nResult == shot_code::s_nNg, qPrintable(QString::number(nResult)));
        const int nMulti = s_nBase + 100;
        QCOMPARE(int(server.word(nMulti)), 6);
        // 20261124 ZJH 这一拍的结果排进界面线程，等它到
        QTRY_VERIFY_WITH_TIMEOUT(m_pCtrl->lastOutput(m_pCtrl->currentShotId()), 3000);
        const std::shared_ptr<const ShotOutput> pOut = m_pCtrl->lastOutput(m_pCtrl->currentShotId());
        QVERIFY(pOut->pResult && pOut->pResult->listPieces.size() == 6);
        for (int k = 0; k < 6; ++k) {
            const PieceResult& piece = pOut->pResult->listPieces[k];
            const int nAt = nMulti + 2 + 8 * k;
            QCOMPARE(int(server.word(nAt)), piece.eState == PieceState::Ok ? 1 : 2);
            QCOMPARE(server.dword(nAt + 2), plc::scaledValue(piece.poseMm->dX, 3));
            QCOMPARE(server.dword(nAt + 4), plc::scaledValue(piece.poseMm->dY, 3));
            QCOMPARE(server.dword(nAt + 6), plc::scaledValue(piece.poseMm->dAngleDeg, 3));
            QVERIFY(std::abs(piece.poseMm->dX - piece.pose->dX * 0.05) < 1e-9);
        }
        QCOMPARE(int(server.word(nMulti + 2 + 8 * 6)), 0);  // 20261124 ZJH 第 7 件起全 0
        // 20261124 ZJH 生产画面：标题带“多件 6 件”，检查项按件列
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                for (QLabel* pLabel : m_pWindow->findChildren<QLabel*>()) {
                    if (pLabel->text().contains(QStringLiteral("多件 6 件"))) {
                        return true;
                    }
                }
                return false;
            }(),
            3000);
        bool bPieceRow = false;
        for (QTableWidget* pItems : m_pWindow->findChildren<QTableWidget*>()) {
            for (int i = 0; i < pItems->rowCount(); ++i) {
                bPieceRow =
                    bPieceRow || (pItems->item(i, 0) && pItems->item(i, 0)->text().endsWith(QStringLiteral("件6")));
            }
        }
        QVERIFY(bPieceRow);
        snap("production");
        m_pCtrl->stop();
    }

    void cleanupTestCase() {
        m_pWindow.reset();
        m_pCtrl.reset();
    }
};

QTEST_MAIN(TstUiP3)
#include "tst_ui_p3.moc"
