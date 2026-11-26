// 20261124 ZJH 操作卡（docs/08 第 6 节）：照 docs/操作卡/ 里三张卡的步骤，在界面上一步步点：单拍单件（从零到能跑不超过
// 15 次点击）、一图多件、连拍。平时只验步骤走得通、每步看到卡上写的东西；设了 GW_CARDS_DIR=<目录> 时每一步截一张图
// （宽 960）存成 <卡>_<步>.png，界面改了用 -platform windows 重跑一遍就是新截图（拷进 docs/操作卡/img）
// 20261126 ZJH 卡 5 斑点查孔、卡 6 点胶（docs/12 G10）
#include <QtTest>

#include <QAbstractButton>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QSpinBox>
#include <QTableWidget>
#include <QTreeWidget>

#include "AppController.h"
#include "ImageCanvas.h"
#include "MainWindow.h"
#include "SetupView.h"
#include "Theme.h"
#include "gw/acq/ImageFile.h"
#include "gw/core/FakePlc.h"
#include "gw/core/Geometry.h"

using namespace gw;

class TstUiCards : public QObject {
    Q_OBJECT

private:
    std::unique_ptr<QTemporaryDir> m_pTmp;  // 20261124 ZJH 每张卡一个新的数据根（从零开始）
    std::unique_ptr<AppController> m_pCtrl;
    std::unique_ptr<MainWindow> m_pWindow;
    QString m_strCard;  // 20261124 ZJH 卡名前缀（截图文件名）
    int m_nStep = 0;    // 20261124 ZJH 第几步
    int m_nClicks = 0;  // 20261124 ZJH 点了几次

    template <typename W = QWidget>
    W* find(const QString& strName) {
        return m_pWindow->findChild<W*>(strName);
    }

    // 20261124 ZJH 开一张新卡：新数据根、新窗口
    void beginCard(const QString& strCard) {
        m_pWindow.reset();
        m_pCtrl.reset();
        m_pTmp = std::make_unique<QTemporaryDir>();
        QVERIFY(m_pTmp->isValid());
        FakePlc::instance().clear();
        m_pCtrl = std::make_unique<AppController>(m_pTmp->filePath("data"));
        m_pCtrl->setProductionIntervalMs(150);
        m_pWindow = std::make_unique<MainWindow>(*m_pCtrl);
        m_pWindow->resize(1440, 860);
        m_pWindow->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_pWindow.get()));
        m_strCard = strCard;
        m_nStep = 0;
        m_nClicks = 0;
    }

    // 20261124 ZJH 截这一步（开着小框时截小框）
    void shot() {
        ++m_nStep;
        const QString strDir = qEnvironmentVariable("GW_CARDS_DIR");
        if (strDir.isEmpty()) {
            return;
        }
        QDir().mkpath(strDir);
        QCoreApplication::processEvents();
        QWidget* pTarget = m_pWindow.get();
        for (QWidget* pTop : QApplication::topLevelWidgets()) {
            if (pTop->isVisible() && qobject_cast<QDialog*>(pTop)) {
                pTarget = pTop;
            }
        }
        QImage img = pTarget->grab().toImage();
        if (img.width() > 960) {
            img = img.scaledToWidth(960, Qt::SmoothTransformation);
        }
        img.save(QStringLiteral("%1/%2_%3.png").arg(strDir, m_strCard).arg(m_nStep, 2, 10, QLatin1Char('0')));
    }

    // 20261124 ZJH 点一个按钮（计一次）
    void click(const QString& strName) {
        auto* pButton = find<QAbstractButton>(strName);
        QVERIFY2(pButton, qPrintable(QStringLiteral("找不到按钮 %1").arg(strName)));
        QVERIFY2(pButton->isVisible() && pButton->isEnabled(), qPrintable(QStringLiteral("%1 点不了").arg(strName)));
        QTest::mouseClick(pButton, Qt::LeftButton);
        ++m_nClicks;
        QCoreApplication::processEvents();
    }

    // 20261124 ZJH 下拉里选一项（计一次）
    void choose(const QString& strCombo, const QVariant& data) {
        auto* pCombo = find<QComboBox>(strCombo);
        QVERIFY2(pCombo && pCombo->isVisible(), qPrintable(strCombo));
        const int nIndex = pCombo->findData(data);
        QVERIFY2(nIndex >= 0, qPrintable(QStringLiteral("%1 没有 %2").arg(strCombo, data.toString())));
        pCombo->setCurrentIndex(nIndex);
        Q_EMIT pCombo->activated(nIndex);
        ++m_nClicks;
        QCoreApplication::processEvents();
    }

    // 20261124 ZJH 点左栏的拍照位名字（右栏变成拍照位设置）
    void clickShotInTree() {
        auto* pTree = find<QTreeWidget>("shotTree");
        QTreeWidgetItem* pItem = pTree->topLevelItem(0)->child(0);
        QTest::mouseClick(pTree->viewport(), Qt::LeftButton, {}, pTree->visualItemRect(pItem).center());
        ++m_nClicks;
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->view(), AppController::View::Shot);
    }

    // 20261124 ZJH 〔绘制训练区域〕后在图上拖一个框，框住最大的一件（框的位置照“框住整件”算出来的）
    void drawTrainBox() {
        QString strErr;
        const int nShape = m_pCtrl->currentToolId();
        QVERIFY2(m_pCtrl->runAction(nShape, "fitbox", strErr), qPrintable(strErr));
        const ParamSet fitted = m_pCtrl->paramsOf(*m_pCtrl->currentTool());
        const JsonNode* pBox = fitted.value("box");
        const QPointF ptC(pBox->find("x")->toNumber(), pBox->find("y")->toNumber());
        const QPointF ptHalf(pBox->find("w")->toNumber() / 2, pBox->find("h")->toNumber() / 2);
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        find("toast")->hide();  // 20261124 ZJH 上面算框位置的“已撤销”提示不是卡上的步骤，不进截图
        click("btnDrawBox");
        auto* pCanvas = find<ImageCanvas>("canvas");
        const QPoint ptFrom = pCanvas->toWidget(ptC - ptHalf).toPoint();
        const QPoint ptTo = pCanvas->toWidget(ptC + ptHalf).toPoint();
        QTest::mousePress(pCanvas, Qt::LeftButton, {}, ptFrom);
        QTest::mouseMove(pCanvas, (ptFrom + ptTo) / 2);
        QTest::mouseMove(pCanvas, ptTo);
        QTest::mouseRelease(pCanvas, Qt::LeftButton, {}, ptTo);
        ++m_nClicks;
        QCoreApplication::processEvents();
    }

    // 20261124 ZJH 改一个数字框（整数、小数都行）
    void setSpin(const QString& strName, double dValue) {
        QWidget* pWidget = find(strName);
        QVERIFY2(pWidget && pWidget->isVisible(), qPrintable(QStringLiteral("%1 看不见").arg(strName)));
        if (auto* pDouble = qobject_cast<QDoubleSpinBox*>(pWidget)) {
            pDouble->setValue(dValue);
        } else if (auto* pInt = qobject_cast<QSpinBox*>(pWidget)) {
            pInt->setValue(static_cast<int>(dValue));
        } else {
            QFAIL(qPrintable(QStringLiteral("%1 不是数字框").arg(strName)));
        }
        ++m_nClicks;
        QCoreApplication::processEvents();
    }

    // 20261124 ZJH 新建方案（两次点击）
    void newProject() {
        click("btnNewProject");
        shot();
        click("btnCreateProject");
        QVERIFY(m_pCtrl->hasProject());
        QVERIFY(find("setupView")->isVisible());
        shot();
    }

    // 20261124 ZJH 生产画面上有没有哪个标签写着这段字
    bool anyLabel(const QString& strText) {
        for (QLabel* pLabel : m_pWindow->findChildren<QLabel*>()) {
            if (pLabel->isVisible() && pLabel->text().contains(strText)) {
                return true;
            }
        }
        return false;
    }

private Q_SLOTS:
    void initTestCase() { applyTheme(*qApp); }

    // 20261124 ZJH 卡 1 单拍单件：新建、抓图、定位、量、判、发、开始；不超过 15 次点击（docs/08 验收 5）
    void card1Single() {
        beginCard(QStringLiteral("c1"));
        newProject();      // 20261124 ZJH 1、2
        click("btnGrab");  // 20261124 ZJH 3 抓一帧
        QVERIFY(m_pCtrl->pinned());
        shot();
        click("lib_shape");  // 20261124 ZJH 4 轮廓匹配
        drawTrainBox();      // 20261124 ZJH 5 画训练区域
        shot();
        click("act_train");  // 20261124 ZJH 6 训练
        QCOMPARE(find<QAbstractButton>("step_locate")->property("state").toString(), QStringLiteral("done"));
        shot();
        click("lib_caliper");   // 20261124 ZJH 7 卡尺
        click("act_autopair");  // 20261124 ZJH 8 自动摆放
        QCOMPARE(find<QAbstractButton>("step_measure")->property("state").toString(), QStringLiteral("done"));
        shot();
        click("step_judge");      // 20261124 ZJH 9 判定
        click("act_autolimits");  // 20261124 ZJH 10 按最近 20 件定上下限
        QCOMPARE(find<QLabel>("frameVerdict")->text(), QStringLiteral("这一帧：OK"));
        shot();
        click("step_output");  // 20261124 ZJH 11 发送结果
        click("act_testplc");  // 20261124 ZJH 12 测试连通
        QCOMPARE(find<QAbstractButton>("step_run")->property("state").toString(), QStringLiteral("done"));
        shot();
        click("btnStart");  // 20261124 ZJH 13 启动
        QVERIFY(m_pCtrl->running());
        const int nShot = m_pCtrl->currentShotId();
        QTRY_VERIFY_WITH_TIMEOUT(m_pCtrl->stat(nShot).nOk >= 3, 15000);
        shot();
        click("btnStop");
        qInfo() << "卡 1 点击次数" << m_nClicks;
        QVERIFY2(m_nClicks <= 15, qPrintable(QString::number(m_nClicks)));
    }

    // 20261124 ZJH 卡 2 一图多件：拍照位改一图多件，在一件上训练，找出每一件；生产按件列
    void card2Multi() {
        beginCard(QStringLiteral("c2"));
        newProject();
        choose("cameraSource", QStringLiteral("synth:φ8 小件 × 6"));  // 20261124 ZJH 现场这里选海康相机
        click("btnGrab");
        shot();
        clickShotInTree();
        choose("shotPieces", QStringLiteral("multi"));
        find<QSpinBox>("multiExpect")->setValue(6);
        QCOMPARE(m_pCtrl->currentShot()->multi.nExpectCount, 6);
        // 20261124 ZJH 发给 PLC 的是毫米坐标：品种要先填每像素多少毫米（只填横向，纵向跟着填）
        find<QDoubleSpinBox>("calibX")->setValue(0.05);
        QCOMPARE(m_pCtrl->doc()->mapRecipes.value(m_pCtrl->currentRecipeNo()).dMmPerPxY, 0.05);
        shot();
        click("lib_shape");
        setSpin("param_angleRange", 30);  // 20261124 ZJH 料盘里的件会转：角度范围放大到 ±30°
        QCOMPARE(m_pCtrl->paramsOf(*m_pCtrl->currentTool()).number("angleRange"), 30.0);
        drawTrainBox();
        click("act_train");
        // 20261124 ZJH 一图多件训练完的提示不叫人去调「找几个」（标灰的，由最多几件管）
        QVERIFY2(!find<QLabel>("toast")->text().contains(QStringLiteral("「找几个」")),
                 qPrintable(find<QLabel>("toast")->text()));
        const ShotResult* pResult = m_pCtrl->result();
        QVERIFY2(pResult && pResult->bMulti, qPrintable(pResult ? QStringLiteral("码 %1 %2 件数 %3 状态 %4")
                                                                      .arg(pResult->nCode)
                                                                      .arg(pResult->strReason)
                                                                      .arg(pResult->listPieces.size())
                                                                      .arg(find<QLabel>("toolStatus")->text())
                                                                : QStringLiteral("没有结果")));
        QCOMPARE(pResult->listPieces.size(), 6);
        shot();
        // 20261124 ZJH 点第 5 件：后面的工具看这一件调
        auto* pCanvas = find<ImageCanvas>("canvas");
        const Pose2D pose5 = *pResult->listPieces[4].pose;
        QTest::mouseClick(pCanvas, Qt::LeftButton, {}, pCanvas->toWidget(QPointF(pose5.dX, pose5.dY)).toPoint());
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->currentPieceIndex(), 4);
        shot();
        click("step_judge");
        click("act_autolimits");
        QCOMPARE(find<QAbstractButton>("step_judge")->property("state").toString(), QStringLiteral("done"));
        click("step_output");
        click("act_testplc");
        click("btnPlcList");
        QVERIFY(find<QTableWidget>("plcTable")->rowCount() > 8);
        shot();
        click("btnStart");
        QVERIFY(m_pCtrl->running());
        const int nShot = m_pCtrl->currentShotId();
        // 20261124 ZJH 合成图里有翻面、有缺陷的件，生产里有 NG（卡上说怎么看哪一件不过）
        QTRY_VERIFY_WITH_TIMEOUT(m_pCtrl->stat(nShot).nOk + m_pCtrl->stat(nShot).nNg >= 3, 15000);
        QTRY_VERIFY_WITH_TIMEOUT(anyLabel(QStringLiteral("多件 ")), 3000);
        shot();
        click("btnStop");
    }

    // 20261124 ZJH 卡 3 连拍：拍照位改连拍 5 张，〔抓一串〕选第几张调；生产收 5 张按张列
    void card3Burst() {
        beginCard(QStringLiteral("c3"));
        newProject();
        clickShotInTree();
        choose("shotAcquire", QStringLiteral("burst"));
        find<QSpinBox>("burstCount")->setValue(5);
        QCOMPARE(m_pCtrl->currentShot()->acquire.nCount, 5);
        shot();
        QCOMPARE(find<QAbstractButton>("btnGrab")->text(), QStringLiteral("抓一串"));
        click("btnGrab");
        QCOMPARE(m_pCtrl->burstPinnedCount(), 5);
        {
            auto* pFrame = find<QComboBox>("burstFrame");  // 20261124 ZJH 「第 3 / 5 张」
            pFrame->setCurrentIndex(2);
            Q_EMIT pFrame->activated(2);
            ++m_nClicks;
            QCoreApplication::processEvents();
        }
        QCOMPARE(m_pCtrl->burstFrameIndex(), 2);
        shot();
        click("lib_shape");
        drawTrainBox();
        click("act_train");
        QCOMPARE(find<QAbstractButton>("step_locate")->property("state").toString(), QStringLiteral("done"));
        shot();
        click("lib_caliper");
        click("act_autopair");
        click("step_judge");
        click("act_autolimits");
        click("step_output");
        click("act_testplc");
        shot();
        click("btnStart");
        QVERIFY(m_pCtrl->running());
        QTRY_VERIFY_WITH_TIMEOUT(anyLabel(QStringLiteral("连拍 收 5 / 5 张")), 15000);
        shot();
        click("btnStop");
    }

    // 20261126 ZJH 卡 5 斑点查孔的有无和大小：定位、斑点框到孔上、按最近 20 件定、来一件不良（孔大了或小了）判 NG
    void card5Blob() {
        beginCard(QStringLiteral("c5"));
        newProject();      // 20261126 ZJH 1、2
        click("btnGrab");  // 20261126 ZJH 3 抓一帧
        shot();
        click("lib_shape");  // 20261126 ZJH 4 轮廓匹配，框住整件
        drawTrainBox();
        click("act_train");  // 20261126 ZJH 5 训练
        QCOMPARE(find<QAbstractButton>("step_locate")->property("state").toString(), QStringLiteral("done"));
        shot();
        click("lib_blob");  // 20261126 ZJH 6 斑点：区域形状选圆，拖到孔上
        const int nBlob = m_pCtrl->currentToolId();
        choose("param_region", QStringLiteral("circle"));
        auto* pCanvas = find<ImageCanvas>("canvas");
        QVERIFY(pCanvas->editShape().bRegion);
        const QPointF ptFrom = pCanvas->editShape().ptCenter;
        const QPointF ptHole = poseToImage(*m_pCtrl->toolRun(m_pCtrl->currentShot()->listTools[1].nId)->result.pose,
                                           QPointF(60, 0));  // 20261126 ZJH 合成件的孔在件坐标 (60, 0)
        {
            const QPoint ptA = pCanvas->toWidget(ptFrom).toPoint(), ptB = pCanvas->toWidget(ptHole).toPoint();
            QTest::mousePress(pCanvas, Qt::LeftButton, {}, ptA);
            QTest::mouseMove(pCanvas, (ptA + ptB) / 2);
            QTest::mouseMove(pCanvas, ptB);
            QTest::mouseRelease(pCanvas, Qt::LeftButton, {}, ptB);
            ++m_nClicks;
            QCoreApplication::processEvents();
        }
        const ToolRun* pBlob = m_pCtrl->toolRun(nBlob);
        QVERIFY2(pBlob && pBlob->result.ok(), qPrintable(pBlob ? pBlob->result.strReason : QString()));
        QCOMPARE(pBlob->result.listItems.first().dValue, 1.0);  // 20261126 ZJH 斑点个数 1（孔）
        shot();
        click("step_judge");  // 20261126 ZJH 7 判定：按最近 20 件定
        click("act_autolimits");
        QCOMPARE(find<QLabel>("frameVerdict")->text(), QStringLiteral("这一帧：OK"));
        shot();
        // 20261126 ZJH 8 来一件不良：孔大了或小了时斑点最大面积超限 NG（边宽不对的不良斑点看不出，多点几次）
        bool bNg = false;
        for (int i = 0; i < 8 && !bNg; ++i) {
            click("btnGrabBad");
            bNg = find<QLabel>("frameVerdict")->text() == QStringLiteral("这一帧：NG");
        }
        QVERIFY(bNg);
        shot();
    }

    // 20261126 ZJH 卡 6 点胶：图像源选好件图、沿胶自动描、按最近 20 件定；换一张断胶的图判 NG
    void card6Glue() {
        beginCard(QStringLiteral("c6"));
        // 20261126 ZJH 两张图：一圈亮胶；同一圈右上断掉一段
        const auto ring = [](bool bGap) {
            return Image::create(900, 580, PixelFormat::Mono8, [bGap](int, uchar* p, qsizetype nStride) {
                for (int y = 0; y < 580; ++y) {
                    for (int x = 0; x < 900; ++x) {
                        const bool bOn = std::abs(std::hypot(x - 450.0, y - 290.0) - 100) <= 5;
                        const bool bCut = bGap && x > 500 && y < 240;
                        p[y * nStride + x] = bOn && !bCut ? 210 : 70;
                    }
                }
            });
        };
        QString strErr;
        const QString strGood = m_pTmp->filePath("好件胶圈.png");
        const QString strBad = m_pTmp->filePath("断胶.png");
        QVERIFY2(writeImageFile(ring(false), strGood, strErr), qPrintable(strErr));
        QVERIFY2(writeImageFile(ring(true), strBad, strErr), qPrintable(strErr));
        newProject();  // 20261126 ZJH 1、2
        auto* pSetup = m_pWindow->findChild<SetupView*>();
        pSetup->setPathPicker([strGood](bool, const QString&) { return strGood; });
        choose("cameraSource", QStringLiteral("pick:file"));  // 20261126 ZJH 3 图像源选好件的图
        QVERIFY(m_pCtrl->pinned());
        shot();
        click("lib_glue");  // 20261126 ZJH 4 点胶检测
        const int nGlue = m_pCtrl->currentToolId();
        shot();
        click("act_autotrace");  // 20261126 ZJH 5 沿胶自动描：框住整圈
        auto* pCanvas = find<ImageCanvas>("canvas");
        {
            const QPoint ptA = pCanvas->toWidget(QPointF(320, 160)).toPoint();
            const QPoint ptB = pCanvas->toWidget(QPointF(580, 420)).toPoint();
            QTest::mousePress(pCanvas, Qt::LeftButton, {}, ptA);
            QTest::mouseMove(pCanvas, (ptA + ptB) / 2);
            QTest::mouseMove(pCanvas, ptB);
            QTest::mouseRelease(pCanvas, Qt::LeftButton, {}, ptB);
            ++m_nClicks;
            QCoreApplication::processEvents();
        }
        QVERIFY2(m_pCtrl->toolRun(nGlue)->result.ok(), qPrintable(m_pCtrl->toolRun(nGlue)->result.strReason));
        shot();
        click("step_judge");  // 20261126 ZJH 6 判定：按最近 20 件定
        click("act_autolimits");
        QCOMPARE(find<QLabel>("frameVerdict")->text(), QStringLiteral("这一帧：OK"));
        shot();
        // 20261126 ZJH 7 图像源换成断胶的图：断胶处数超限 NG，图上红叉
        m_pCtrl->selectTool(m_pCtrl->currentShot()->listTools[0].nId);
        QCoreApplication::processEvents();
        pSetup->setPathPicker([strBad](bool, const QString&) { return strBad; });
        choose("cameraSource", QStringLiteral("pick:file"));
        m_pCtrl->selectTool(nGlue);
        QCoreApplication::processEvents();
        QCOMPARE(find<QLabel>("frameVerdict")->text(), QStringLiteral("这一帧：NG"));
        shot();
        pSetup->setPathPicker({});
    }

    void cleanupTestCase() {
        m_pWindow.reset();
        m_pCtrl.reset();
    }
};

QTEST_MAIN(TstUiCards)
#include "tst_ui_cards.moc"
