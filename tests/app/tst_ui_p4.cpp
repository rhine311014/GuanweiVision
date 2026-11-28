// 20261124 ZJH P4 连拍与线扫界面（docs/07 第 6、7 节）：拍照位设置「图怎么来」改连拍、线扫（改了就生效、能撤销）；
// 连拍〔抓一串〕钉住一串、选第几张调；线扫〔抓一帧〕收齐几趟拼成一张；没接 PLC 的模拟生产按连拍走，生产画面标题写收了几张、
// 检查项按张列，记录一串一条（张数、每张）；新加的控件都有悬停说明
#include <QtTest>

#include <QAbstractButton>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>

#include "AppController.h"
#include "MainWindow.h"
#include "Theme.h"
#include "gw/acq/SimCameras.h"
#include "gw/core/ModelEdit.h"

using namespace gw;

class TstUiP4 : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_tmp;  // 20261124 ZJH 数据根
    std::unique_ptr<AppController> m_pCtrl;
    std::unique_ptr<MainWindow> m_pWindow;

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
        m_pWindow->grab().save(QStringLiteral("%1/p4_%2.png").arg(strDir, strWhat));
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
        QVERIFY2(m_pCtrl->newProject("连拍线", "品种1", {{"工位1", 1}}, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        // 20261124 ZJH 假测量（值 5.5）+ 判定（5~6）：每张 OK
        const int nShot = m_pCtrl->currentShotId();
        int nFake = 0;
        QVERIFY(m_pCtrl->session().execute(
            "加假工具",
            [&](Document& doc, QString& e) {
                nFake = insertTool(doc, nShot, doc.project.listStations[0].listShots[0].listTools[0].nId, "fake",
                                   "测量", e);
                return nFake > 0 &&
                       setToolParams(doc, 1, nFake, JsonNode::object({{"value", JsonNode::number(5.5)}}), e);
            },
            strErr));
        m_pCtrl->selectTool(nFake);
        // 20261125 ZJH 新拍照位自带判定（docs/11 Q1a）：选中它
        m_pCtrl->gotoStep(QStringLiteral("判定"));
        QCOMPARE(m_pCtrl->currentTool()->strType, QStringLiteral("judge"));
        QVERIFY(m_pCtrl->setParam(
            m_pCtrl->currentToolId(), "limits",
            JsonNode::object({{QStringLiteral("%1.value").arg(nFake),
                               JsonNode::object({{"lo", JsonNode::number(5)}, {"hi", JsonNode::number(6)}})}}),
            strErr));
    }

    // 20261124 ZJH 改成连拍：张数、怎么回、张间超时改了就生效、能撤销；〔抓一串〕钉住一串，选第几张调
    void burstSetup() {
        m_pCtrl->setView(AppController::View::Shot);
        QCoreApplication::processEvents();
        QVERIFY(!find("burstBox")->isVisible());
        const int nUndo = m_pCtrl->session().undoCount();
        choose("shotAcquire", QStringLiteral("burst"));
        QCOMPARE(m_pCtrl->currentShot()->acquire.strMode, QStringLiteral("burst"));
        QCOMPARE(m_pCtrl->session().undoCount(), nUndo + 1);
        QVERIFY(find("burstBox")->isVisible());
        QVERIFY(!find("lineBox")->isVisible());
        checkTips({"shotAcquire", "burstCount", "burstReply", "burstGap", "burstFrame"});
        find<QSpinBox>("burstCount")->setValue(3);
        QCOMPARE(m_pCtrl->currentShot()->acquire.nCount, 3);
        choose("burstReply", QStringLiteral("each"));
        QCOMPARE(m_pCtrl->currentShot()->acquire.strReply, QStringLiteral("each"));
        QVERIFY(m_pCtrl->undo());  // 20261124 ZJH 张数、怎么回连着改合成一步
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->currentShot()->acquire.nCount, 10);
        QCOMPARE(m_pCtrl->currentShot()->acquire.strMode, QStringLiteral("burst"));
        find<QSpinBox>("burstCount")->setValue(3);
        QCOMPARE(find<QPushButton>("btnGrab")->text(), QStringLiteral("抓一串"));
        QString strErr;
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->burstPinnedCount(), 3);
        auto* pFrame = find<QComboBox>("burstFrame");
        QVERIFY(pFrame->isVisible());
        QCOMPARE(pFrame->count(), 3);
        const Image imgFirst = m_pCtrl->pinned()->first().image;
        pFrame->setCurrentIndex(2);
        Q_EMIT pFrame->activated(2);
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->burstFrameIndex(), 2);
        QVERIFY(!(m_pCtrl->pinned()->first().image == imgFirst));  // 20261124 ZJH 合成图每张不一样
        QVERIFY(m_pCtrl->result() && m_pCtrl->result()->bOk);
        snap("burst_setup");
        // 20261124 ZJH 开机自动开始生产的勾：有悬停说明，勾了落进方案，能撤销
        // 20261128 ZJH 它挪到了顶栏〔系统设置〕的存图和记录页
        m_pCtrl->setView(AppController::View::Shot);
        QCoreApplication::processEvents();
        QTest::mouseClick(find<QAbstractButton>("btnSystemSettings"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(find("systemSettingsDialog") && find("systemSettingsDialog")->isVisible(), 3000);
        checkTips({"autoStart"});
        auto* pAuto = find<QCheckBox>("autoStart");
        pAuto->setChecked(true);
        QVERIFY(m_pCtrl->doc()->project.bAutoStart);
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        QVERIFY(!m_pCtrl->doc()->project.bAutoStart);
        QVERIFY(!find<QCheckBox>("autoStart")->isChecked());
        QTest::mouseClick(find<QAbstractButton>("btnSysClose"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(!find("systemSettingsDialog"), 3000);
    }

    // 20261124 ZJH 没接 PLC 的模拟生产：按连拍开始、结束走，一串 3 张；标题写收了几张，检查项按张列；记录一串一条
    void burstProduction() {
        QString strErr;
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        const int nShot = m_pCtrl->currentShotId();
        QTRY_VERIFY_WITH_TIMEOUT(m_pCtrl->lastOutput(nShot) && m_pCtrl->lastOutput(nShot)->pResult->bBurst, 5000);
        const ShotResult& series = *m_pCtrl->lastOutput(nShot)->pResult;
        QCOMPARE(series.nBurstReceived, 3);
        QCOMPARE(series.nCode, shot_code::s_nOk);
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                for (QLabel* pLabel : m_pWindow->findChildren<QLabel*>()) {
                    if (pLabel->text().contains(QStringLiteral("连拍 收 3 / 3 张"))) {
                        return true;
                    }
                }
                return false;
            }(),
            3000);
        bool bFrameRow = false;
        for (QTableWidget* pItems : m_pWindow->findChildren<QTableWidget*>()) {
            for (int i = 0; i < pItems->rowCount(); ++i) {
                bFrameRow =
                    bFrameRow || (pItems->item(i, 0) && pItems->item(i, 0)->text().endsWith(QStringLiteral("第3张")));
            }
        }
        QVERIFY(bFrameRow);
        snap("burst_production");
        m_pCtrl->stop();
        QVERIFY(m_pCtrl->recordDb().flush(3000));
        const QList<RecordRow> listRows = m_pCtrl->recordDb().query(RecordFilter{}, strErr);
        QVERIFY(!listRows.isEmpty());
        QCOMPARE(listRows.first().nPieces, 3);
        QCOMPARE(listRows.first().strPieces, QStringLiteral("第1张:OK 第2张:OK 第3张:OK"));
    }

    // 20261124 ZJH 线扫：线扫模拟相机，3 趟往右接、重叠 50，〔抓一帧〕收齐拼成一张（2900 宽）
    void lineScanSetup() {
        QString strErr;
        const int nCamera = m_pCtrl->doc()->project.listCameras.first().nId;
        QVERIFY2(m_pCtrl->setCameraSource(nCamera, QStringLiteral("synth:") + lineScanPresetName(), strErr),
                 qPrintable(strErr));
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Setup, strErr), qPrintable(strErr));
        m_pCtrl->setView(AppController::View::Shot);
        QCoreApplication::processEvents();
        choose("shotAcquire", QStringLiteral("linescan"));
        QVERIFY(find("lineBox")->isVisible());
        QVERIFY(!find("burstBox")->isVisible());
        checkTips({"lineLines", "linePasses", "lineStitch", "lineOverlap"});
        find<QSpinBox>("lineLines")->setValue(1000);
        find<QSpinBox>("linePasses")->setValue(3);
        find<QSpinBox>("lineOverlap")->setValue(50);
        const AcquireSetting& acq = m_pCtrl->currentShot()->acquire;
        QCOMPARE(acq.nPasses, 3);
        QCOMPARE(acq.nOverlap, 50);
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        QCOMPARE(m_pCtrl->pinned()->first().image.width(), 2900);
        QCOMPARE(m_pCtrl->pinned()->first().image.height(), 1000);
        QVERIFY(!find("burstFrame")->isVisible());
        snap("linescan");
    }

    void cleanupTestCase() {
        m_pWindow.reset();
        m_pCtrl.reset();
    }
};

QTEST_MAIN(TstUiP4)
#include "tst_ui_p4.moc"
