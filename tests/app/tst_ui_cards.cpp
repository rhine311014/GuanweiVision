// 20261124 ZJH 操作卡（docs/08 第 6 节）：照 docs/操作卡/ 里三张卡的步骤，在界面上一步步点：单拍单件（从零到能跑不超过
// 15 次点击）、一图多件、连拍。平时只验步骤走得通、每步看到卡上写的东西；设了 GW_CARDS_DIR=<目录> 时每一步截一张图
// （宽 960）存成 <卡>_<步>.png，界面改了用 -platform windows 重跑一遍就是新截图（拷进 docs/操作卡/img）
// 20261126 ZJH 卡 5 斑点查孔、卡 6 点胶（docs/12 G10）
// 20261126 ZJH 卡 7 量尺寸、卡 8 先处理图再量、卡 9 查外观（docs/14、docs/15 补的两批工具）
#include <QtTest>

#include <QAbstractButton>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QSpinBox>
#include <QTableWidget>
#include <QTreeWidget>
#include <algorithm>
#include <cmath>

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

    // 20261126 ZJH 在图上从 ptFrom 拖到 ptTo（图像坐标；计一次）
    void dragOnCanvas(const QPointF& ptFrom, const QPointF& ptTo) {
        auto* pCanvas = find<ImageCanvas>("canvas");
        const QPoint ptA = pCanvas->toWidget(ptFrom).toPoint(), ptB = pCanvas->toWidget(ptTo).toPoint();
        QTest::mousePress(pCanvas, Qt::LeftButton, {}, ptA);
        QTest::mouseMove(pCanvas, (ptA + ptB) / 2);
        QTest::mouseMove(pCanvas, ptB);
        QTest::mouseRelease(pCanvas, Qt::LeftButton, {}, ptB);
        ++m_nClicks;
        QCoreApplication::processEvents();
    }

    // 20261127 ZJH 一张自己画的彩色图（900 × 580）：灰底、左上一块红、中间几条暗竖条当印字、右下一条暗细线当划痕。
    // 卡 8 的取颜色、卡 9 的颜色 / 字符核对 / 划痕在合成图上演示不了，截图用它
    static Image colorSample() {
        return Image::create(900, 580, PixelFormat::Rgb8, [](int, uchar* p, qsizetype nStride) {
            // 20261126 ZJH 印字：中间五条暗的竖条（左边 x、宽、上 y、下 y，相对图中心）
            const int arrBars[5][4] = {
                {-80, 8, -20, 20}, {-50, 14, -20, 20}, {-15, 6, -10, 20}, {15, 10, -20, 5}, {50, 18, -20, 20}};
            for (int nY = 0; nY < 580; ++nY) {
                for (int nX = 0; nX < 900; ++nX) {
                    int nR = 150, nG = 150, nB = 150;  // 20261126 ZJH 灰底
                    if (nX >= 60 && nX < 320 && nY >= 60 && nY < 260) {
                        nR = 220;  // 20261126 ZJH 红块
                        nG = nB = 40;
                    }
                    for (const auto& bar : arrBars) {
                        if (nX - 450 >= bar[0] && nX - 450 < bar[0] + bar[1] && nY - 290 >= bar[2] &&
                            nY - 290 < bar[3]) {
                            nR = nG = nB = 40;
                        }
                    }
                    // 20261126 ZJH 划痕：(630, 410) 到 (770, 460) 的一条 3 宽的暗线
                    const double dT =
                        std::clamp(((nX - 630) * 140.0 + (nY - 410) * 50.0) / (140.0 * 140 + 50.0 * 50), 0.0, 1.0);
                    if (std::hypot(nX - (630 + 140 * dT), nY - (410 + 50 * dT)) <= 1.5) {
                        nR = nG = nB = 90;
                    }
                    p[nY * nStride + nX * 3] = static_cast<uchar>(nR);
                    p[nY * nStride + nX * 3 + 1] = static_cast<uchar>(nG);
                    p[nY * nStride + nX * 3 + 2] = static_cast<uchar>(nB);
                }
            }
        });
    }

    // 20261126 ZJH 把前面留下的提示条藏起来（不是这一步的，不进截图）
    void hideToast() {
        if (QWidget* pToast = find("toast")) {
            pToast->hide();
        }
    }

    // 20261126 ZJH 某工具在钉图上某一项的值；没跑、没这一项、没算出来返回 NaN
    double itemOf(int nToolId, const char* pKey) {
        const ToolRun* pRun = m_pCtrl->toolRun(nToolId);
        for (const ItemValue& item : pRun ? pRun->result.listItems : QList<ItemValue>()) {
            if (item.strKey == QLatin1String(pKey) && item.bValid) {
                return item.dValue;
            }
        }
        return std::nan("");
    }

    // 20261126 ZJH 新建方案、抓一帧、加轮廓匹配框住整件训练好（卡 7、卡 9 的头四步）；返回轮廓匹配在钉图上的位姿
    Pose2D locatedProject() {
        newProject();      // 20261126 ZJH 1、2
        click("btnGrab");  // 20261126 ZJH 3 抓一帧
        shot();
        click("lib_shape");  // 20261126 ZJH 4 轮廓匹配，框住整件，训练
        drawTrainBox();
        click("act_train");
        shot();
        const ToolRun* pLocator = m_pCtrl->toolRun(m_pCtrl->currentShot()->listTools[1].nId);
        return pLocator && pLocator->result.pose ? *pLocator->result.pose : Pose2D{};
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

    // 20261126 ZJH 卡 7 量尺寸：定位后加找矩形、把框拖到件上，量出宽 300、高 190；加变量计算算 宽 − 高；按最近 20 件定
    void card7Measure() {
        beginCard(QStringLiteral("c7"));
        const Pose2D pose = locatedProject();  // 20261126 ZJH 1 ~ 4
        QCOMPARE(find<QAbstractButton>("step_locate")->property("state").toString(), QStringLiteral("done"));
        click("lib_rectangle");  // 20261126 ZJH 5 找矩形：把框拖到件上
        const int nRect = m_pCtrl->currentToolId();
        auto* pCanvas = find<ImageCanvas>("canvas");
        QCOMPARE(pCanvas->editShape().eKind, EditShape::Kind::RotRect);
        dragOnCanvas(pCanvas->editShape().ptCenter, QPointF(pose.dX, pose.dY));
        QVERIFY2(m_pCtrl->toolRun(nRect) && m_pCtrl->toolRun(nRect)->result.ok(),
                 qPrintable(m_pCtrl->toolRun(nRect) ? m_pCtrl->toolRun(nRect)->result.strReason : QString()));
        QVERIFY2(std::abs(itemOf(nRect, "width") - 300) < 2, qPrintable(QString::number(itemOf(nRect, "width"))));
        QVERIFY2(std::abs(itemOf(nRect, "height") - 190) < 2, qPrintable(QString::number(itemOf(nRect, "height"))));
        shot();
        click("lib_calc");  // 20261126 ZJH 6 变量计算：A 选宽、B 选高，缺省算 A − B
        const int nCalc = m_pCtrl->currentToolId();
        choose("param_a", ItemRef{nRect, QStringLiteral("width")}.toParam());
        choose("param_b", ItemRef{nRect, QStringLiteral("height")}.toParam());
        QVERIFY2(std::abs(itemOf(nCalc, "value") - 110) < 3, qPrintable(QString::number(itemOf(nCalc, "value"))));
        shot();
        click("step_judge");  // 20261126 ZJH 7 判定：按最近 20 件定
        click("act_autolimits");
        QCOMPARE(find<QLabel>("frameVerdict")->text(), QStringLiteral("这一帧：OK"));
        shot();
        // 20261126 ZJH 卡上“别的量法”里说的三个工具也都加得上、图上是能拖的斜框（多点拟合是选前面的点）
        m_pCtrl->selectTool(nRect);
        click("lib_corner");
        QCOMPARE(pCanvas->editShape().eKind, EditShape::Kind::RotRect);
        // 20261126 ZJH 找角点：框的中心拖到件的左上角（件坐标 (−150, −95)）上，量出 90° 的角
        const int nCorner = m_pCtrl->currentToolId();
        const QPointF ptCorner = poseToImage(pose, QPointF(-150, -95));
        dragOnCanvas(pCanvas->editShape().ptCenter, ptCorner);
        QVERIFY2(m_pCtrl->toolRun(nCorner)->result.ok(), qPrintable(m_pCtrl->toolRun(nCorner)->result.strReason));
        QVERIFY(std::abs(itemOf(nCorner, "angle") - 90) < 1);
        QVERIFY(std::hypot(itemOf(nCorner, "x") - ptCorner.x(), itemOf(nCorner, "y") - ptCorner.y()) <
                12);  // 20261126 ZJH 定位点不一定正好在件中心，留点余量
        hideToast();
        shot();  // 20261126 ZJH 8 找角点
        click("lib_pitch");
        QCOMPARE(pCanvas->editShape().eKind, EditShape::Kind::RotRect);
        QVERIFY(find("profile")->isVisible());
        shot();  // 20261126 ZJH 9 多边间距
        click("lib_fit");
        // 20261126 ZJH 多点拟合：选找矩形的中心、找角点的角点两个点，拟合出一条线
        const int nFit = m_pCtrl->currentToolId();
        choose("param_p1", QStringLiteral("tool:%1").arg(nRect));
        choose("param_p2", QStringLiteral("tool:%1").arg(nCorner));
        QVERIFY2(m_pCtrl->toolRun(nFit)->result.ok(), qPrintable(m_pCtrl->toolRun(nFit)->result.strReason));
        QCOMPARE(itemOf(nFit, "points"), 2.0);
        shot();  // 20261126 ZJH 10 多点拟合
        // 20261126 ZJH 11 几何运算：「算什么」选“点到线的垂足”，点选找矩形（中心）、线选找角点（第一条边）
        click("lib_geometry");
        const int nGeo = m_pCtrl->currentToolId();
        choose("param_op", QStringLiteral("foot"));
        choose("param_pointA", QStringLiteral("tool:%1").arg(nRect));
        choose("param_lineB", QStringLiteral("tool:%1").arg(nCorner));
        QVERIFY2(m_pCtrl->toolRun(nGeo)->result.ok(), qPrintable(m_pCtrl->toolRun(nGeo)->result.strReason));
        // 20261126 ZJH 件的中心到它一条边的垂足：离中心半个宽（150）或半个高（95）
        const double dToEdge =
            std::hypot(itemOf(nGeo, "x") - itemOf(nRect, "cx"), itemOf(nGeo, "y") - itemOf(nRect, "cy"));
        QVERIFY2(std::abs(dToEdge - 150) < 3 || std::abs(dToEdge - 95) < 3, qPrintable(QString::number(dToEdge)));
        shot();
        // 20261127 ZJH 12 极值点：「角度」填 135（箭头朝左上），把框拖到件的左上角上，找到的就是角尖
        click("lib_extreme");
        const int nExtreme = m_pCtrl->currentToolId();
        QCOMPARE(pCanvas->editShape().eKind, EditShape::Kind::RotRect);
        setSpin("param_angle", 135);
        dragOnCanvas(pCanvas->editShape().ptCenter, ptCorner);
        QVERIFY2(m_pCtrl->toolRun(nExtreme)->result.ok(), qPrintable(m_pCtrl->toolRun(nExtreme)->result.strReason));
        // 20261127 ZJH 和第 8 步找角点量到的是同一个角：两个点差不了几个像素（角尖是圆的，极值点落在尖上稍靠里）
        const double dToCorner =
            std::hypot(itemOf(nExtreme, "x") - itemOf(nCorner, "x"), itemOf(nExtreme, "y") - itemOf(nCorner, "y"));
        QVERIFY2(dToCorner < 5, qPrintable(QString::number(dToCorner)));
        hideToast();
        shot();
        // 20261127 ZJH 13 找椭圆：把圆环拖到孔上（合成件的孔在件坐标 (60, 0)），「外半径」填 70（免得碰到件的右边）
        click("lib_ellipse");
        const int nEllipse = m_pCtrl->currentToolId();
        QCOMPARE(pCanvas->editShape().eKind, EditShape::Kind::Annulus);
        const QPointF ptRing = pCanvas->editShape().ptCenter;
        const QPointF ptHole = poseToImage(pose, QPointF(60, 0));
        // 20261127 ZJH 按住圆环上边那一段拖（内外圈正中间）；圆环正右边是改粗细的小方块，避开
        dragOnCanvas(ptRing + QPointF(0, -60), ptHole + QPointF(0, -60));
        setSpin("param_rOut", 70);
        QVERIFY2(m_pCtrl->toolRun(nEllipse)->result.ok(), qPrintable(m_pCtrl->toolRun(nEllipse)->result.strReason));
        // 20261127 ZJH 合成件的孔是圆的：长短轴差不多一样，中心就在孔上
        QVERIFY2(itemOf(nEllipse, "ratio") > 0.97, qPrintable(QString::number(itemOf(nEllipse, "ratio"))));
        QVERIFY2(
            std::hypot(itemOf(nEllipse, "centerX") - ptHole.x(), itemOf(nEllipse, "centerY") - ptHole.y()) < 12,
            qPrintable(QStringLiteral("%1, %2").arg(itemOf(nEllipse, "centerX")).arg(itemOf(nEllipse, "centerY"))));
        hideToast();
        shot();
    }

    // 20261126 ZJH 卡 8 先处理图再量：图像预处理二值化后，后面的斑点在黑白图上找孔；清晰度记下最清楚的；
    // 圆环展开后，后面的浓淡检测看到的是展开的那一条
    void card8ImagePrep() {
        beginCard(QStringLiteral("c8"));
        newProject();      // 20261126 ZJH 1、2
        click("btnGrab");  // 20261126 ZJH 3 抓一帧
        shot();
        click("lib_preprocess");  // 20261126 ZJH 4 图像预处理：第 1 步选二值化（固定阈值）
        const int nPre = m_pCtrl->currentToolId();
        choose("param_step1", QStringLiteral("threshold"));
        setSpin("param_level1", 80);
        QVERIFY2(m_pCtrl->toolRun(nPre)->result.ok(), qPrintable(m_pCtrl->toolRun(nPre)->result.strReason));
        // 20261126 ZJH 选着它：图上是处理后的黑白图（图角上的背景比 80 暗，变成 0）
        QCOMPARE(static_cast<int>(m_pCtrl->viewImage().constScanLine(2)[2]), 0);
        shot();
        click("lib_blob");  // 20261126 ZJH 5 后面加斑点：它看到的也是黑白图
        const int nBlob = m_pCtrl->currentToolId();
        QVERIFY(m_pCtrl->viewImage() == *m_pCtrl->toolRun(nPre)->result.optImage);
        QVERIFY2(m_pCtrl->toolRun(nBlob)->result.ok(), qPrintable(m_pCtrl->toolRun(nBlob)->result.strReason));
        shot();
        click("lib_sharpness");  // 20261126 ZJH 6 清晰度：〔记下最清楚的〕
        const int nSharp = m_pCtrl->currentToolId();
        click("act_learnBest");
        QVERIFY2(std::abs(itemOf(nSharp, "percent") - 100) < 0.01,
                 qPrintable(QString::number(itemOf(nSharp, "percent"))));
        shot();
        click("lib_unwrap");  // 20261126 ZJH 7 圆环展开：图上摆圆环（选着它时看的是展开前的图）
        const int nUnwrap = m_pCtrl->currentToolId();
        QCOMPARE(find<ImageCanvas>("canvas")->editShape().eKind, EditShape::Kind::Annulus);
        QVERIFY2(m_pCtrl->toolRun(nUnwrap)->result.ok(), qPrintable(m_pCtrl->toolRun(nUnwrap)->result.strReason));
        QCOMPARE(m_pCtrl->viewImage().width(), 900);
        shot();
        click("lib_shading");  // 20261126 ZJH 8 它后面加的工具看到的是展开后的那一条
        QCOMPARE(m_pCtrl->viewImage().width(), 408);
        QCOMPARE(m_pCtrl->viewImage().height(), 50);
        QCOMPARE(m_pCtrl->viewSpaceId(), nUnwrap);
        // 20261126 ZJH 缺省的区域（200 × 150）比这一条（高 50）大：拖角缩到条里（这里直接改宽高，算一次）
        const int nStrip = m_pCtrl->currentToolId();
        QString strErr;
        QVERIFY2(
            m_pCtrl->setParams(
                nStrip, {{QStringLiteral("w"), JsonNode::number(120)}, {QStringLiteral("h"), JsonNode::number(30)}},
                QStringLiteral("缩区域"), strErr, QString()),
            qPrintable(strErr));
        ++m_nClicks;
        QCoreApplication::processEvents();
        QVERIFY2(m_pCtrl->toolRun(nStrip)->result.ok(), qPrintable(m_pCtrl->toolRun(nStrip)->result.strReason));
        QCOMPARE(m_pCtrl->toolRun(nStrip)->nSpaceId, nUnwrap);
        if (QWidget* pToast = find("toast")) {
            pToast->hide();  // 20261126 ZJH 前面留下的提示不是这一步的，不进截图
        }
        shot();
    }

    // 20261126 ZJH 卡 9 查外观：定位后加模板比对、把区域拖到件上、记下好件，和自己比没有缺陷；按最近 20 件定；
    // 来一件孔大了或小了的不良，缺陷个数超限 NG
    void card9Appearance() {
        beginCard(QStringLiteral("c9"));
        const Pose2D pose = locatedProject();  // 20261126 ZJH 1 ~ 4
        click("lib_compare");                  // 20261126 ZJH 5 模板比对：区域拖到件中间（盖住孔）、〔记下好件〕
        const int nCompare = m_pCtrl->currentToolId();
        auto* pCanvas = find<ImageCanvas>("canvas");
        QVERIFY(pCanvas->editShape().bRegion);
        dragOnCanvas(pCanvas->editShape().ptCenter, poseToImage(pose, QPointF(40, 0)));
        click("act_learnGood");
        QVERIFY2(m_pCtrl->toolRun(nCompare)->result.ok(), qPrintable(m_pCtrl->toolRun(nCompare)->result.strReason));
        QCOMPARE(itemOf(nCompare, "count"), 0.0);
        shot();
        click("step_judge");  // 20261126 ZJH 6 判定：按最近 20 件定
        click("act_autolimits");
        QCOMPARE(find<QLabel>("frameVerdict")->text(), QStringLiteral("这一帧：OK"));
        shot();
        // 20261126 ZJH 7 来一件不良：孔大了或小了时和好件不一样，缺陷个数超限 NG（边宽不对的不良这里看不出，多点几次）
        bool bNg = false;
        for (int i = 0; i < 10 && !bNg; ++i) {
            click("btnGrabBad");
            bNg =
                find<QLabel>("frameVerdict")->text() == QStringLiteral("这一帧：NG") && itemOf(nCompare, "count") >= 1;
        }
        QVERIFY(bNg);
        m_pCtrl->selectTool(nCompare);
        QCoreApplication::processEvents();
        shot();
        // 20261126 ZJH 卡上“别的查法”里说的四个工具也都加得上：边缘缺陷（斜框）、划痕、字符核对、颜色（区域）
        click("lib_edgeflaw");
        QCOMPARE(pCanvas->editShape().eKind, EditShape::Kind::RotRect);
        // 20261126 ZJH 边缘缺陷：框拖到件的上边（件坐标 (0, −95)）上，量得出、缺陷处数是个数
        const int nFlaw = m_pCtrl->currentToolId();
        const Pose2D poseNow = *m_pCtrl->toolRun(m_pCtrl->currentShot()->listTools[1].nId)->result.pose;
        setSpin("param_angle", 90);  // 20261126 ZJH 箭头朝上（横穿上边）
        dragOnCanvas(pCanvas->editShape().ptCenter, poseToImage(poseNow, QPointF(0, -95)));
        QVERIFY2(m_pCtrl->toolRun(nFlaw)->result.ok(), qPrintable(m_pCtrl->toolRun(nFlaw)->result.strReason));
        QVERIFY(itemOf(nFlaw, "maxDev") < 3);
        hideToast();
        shot();  // 20261126 ZJH 8 边缘缺陷
        click("lib_scratch");
        QVERIFY(pCanvas->editShape().bRegion);
        QVERIFY(find("param_lineWidth") && find("param_contrast"));
        click("lib_printcheck");
        QVERIFY(pCanvas->editShape().bRegion);
        QVERIFY(find("act_learnGood") && find("param_ink"));
        click("lib_color");
        QVERIFY(pCanvas->editShape().bRegion);
        QVERIFY(find("act_learnColor") && find("param_hTol"));
        // 20261126 ZJH 合成图是黑白的：颜色工具明确说量不了
        QVERIFY2(m_pCtrl->toolRun(m_pCtrl->currentToolId())->result.strReason.contains(QStringLiteral("不是彩色")),
                 "灰度图上的颜色工具");
    }

    // 20261126 ZJH 卡 9 的第 9 ~ 12 步：颜色、字符核对、划痕在合成图上演示不了（合成图是灰度的、没有印字和划痕），
    // 换一张自己画的彩色图（灰底、左上一块红、中间几条暗竖条当印字、右下一条暗细线当划痕）接着截
    void card9OwnImage() {
        beginCard(QStringLiteral("c9"));
        const Image imgColor = colorSample();
        QString strErr;
        const QString strFile = m_pTmp->filePath("彩色件.png");
        QVERIFY2(writeImageFile(imgColor, strFile, strErr), qPrintable(strErr));
        click("btnNewProject");  // 20261126 ZJH 新建方案这两步卡上前面截过了，这里不截
        click("btnCreateProject");
        QVERIFY(m_pCtrl->hasProject());
        m_nStep = 8;  // 20261126 ZJH 接着卡 9 的第 8 步往下编号
        auto* pSetup = m_pWindow->findChild<SetupView*>();
        pSetup->setPathPicker([strFile](bool, const QString&) { return strFile; });
        choose("cameraSource", QStringLiteral("pick:file"));  // 20261126 ZJH 9 图像源选一张彩色图
        pSetup->setPathPicker({});
        QVERIFY(m_pCtrl->pinned());
        shot();
        auto* pCanvas = find<ImageCanvas>("canvas");
        click("lib_color");  // 20261126 ZJH 10 颜色：区域拖到红块上、〔记下这个颜色〕
        const int nColor = m_pCtrl->currentToolId();
        dragOnCanvas(pCanvas->editShape().ptCenter, QPointF(190, 160));
        click("act_learnColor");
        QVERIFY2(m_pCtrl->toolRun(nColor)->result.ok(), qPrintable(m_pCtrl->toolRun(nColor)->result.strReason));
        QCOMPARE(itemOf(nColor, "ratio"), 100.0);
        hideToast();
        shot();
        click("lib_printcheck");  // 20261126 ZJH 11 字符核对：缺省的区域正好框住中间那几条竖条，〔记下好件〕
        const int nPrint = m_pCtrl->currentToolId();
        click("act_learnGood");
        QVERIFY2(m_pCtrl->toolRun(nPrint)->result.ok(), qPrintable(m_pCtrl->toolRun(nPrint)->result.strReason));
        QVERIFY(itemOf(nPrint, "quality") > 99.9);
        hideToast();
        shot();
        click("lib_scratch");  // 20261126 ZJH 12 划痕：区域拖到右下那条细线上
        const int nScratch = m_pCtrl->currentToolId();
        dragOnCanvas(pCanvas->editShape().ptCenter, QPointF(700, 435));
        QVERIFY2(m_pCtrl->toolRun(nScratch)->result.ok(), qPrintable(m_pCtrl->toolRun(nScratch)->result.strReason));
        QCOMPARE(itemOf(nScratch, "count"), 1.0);
        hideToast();
        shot();
    }

    // 20261127 ZJH 卡 8 的第 9 步：图像预处理「取哪个颜色」。合成图是灰度的演示不了，换成自己画的那张彩色图：
    // 选“鲜艳程度”后只有红块是亮的，灰底、暗条都变黑；后面的工具看到的就是这张
    void card8Color() {
        beginCard(QStringLiteral("c8"));
        QString strErr;
        const QString strFile = m_pTmp->filePath("彩色件.png");
        QVERIFY2(writeImageFile(colorSample(), strFile, strErr), qPrintable(strErr));
        click("btnNewProject");  // 20261127 ZJH 新建方案这两步卡上前面截过了，这里不截
        click("btnCreateProject");
        QVERIFY(m_pCtrl->hasProject());
        m_nStep = 8;  // 20261127 ZJH 接着卡 8 的第 8 步往下编号
        auto* pSetup = m_pWindow->findChild<SetupView*>();
        pSetup->setPathPicker([strFile](bool, const QString&) { return strFile; });
        choose("cameraSource", QStringLiteral("pick:file"));  // 20261127 ZJH 图像源选一张彩色图
        pSetup->setPathPicker({});
        QVERIFY(m_pCtrl->pinned());
        click("lib_preprocess");  // 20261127 ZJH 9 图像预处理：「取哪个颜色」选鲜艳程度，第 1 步不做
        const int nPre = m_pCtrl->currentToolId();
        choose("param_channel", QStringLiteral("s"));
        choose("param_step1", QStringLiteral("none"));
        QVERIFY2(m_pCtrl->toolRun(nPre)->result.ok(), qPrintable(m_pCtrl->toolRun(nPre)->result.strReason));
        // 20261127 ZJH 选着它：图上是取出来的那一层。红块 (220, 40, 40) 的鲜艳程度是 (220 − 40) / 220 × 255 ≈ 209，灰底是 0
        QCOMPARE(m_pCtrl->viewImage().format(), PixelFormat::Mono8);
        QVERIFY(std::abs(static_cast<int>(m_pCtrl->viewImage().constScanLine(160)[190]) - 209) <= 1);
        QCOMPARE(static_cast<int>(m_pCtrl->viewImage().constScanLine(500)[100]), 0);
        hideToast();
        shot();
        // 20261127 ZJH 换成取红：红块 220，灰底 150
        choose("param_channel", QStringLiteral("r"));
        QCOMPARE(static_cast<int>(m_pCtrl->viewImage().constScanLine(160)[190]), 220);
        QCOMPARE(static_cast<int>(m_pCtrl->viewImage().constScanLine(500)[100]), 150);
    }

    void cleanupTestCase() {
        m_pWindow.reset();
        m_pCtrl.reset();
    }
};

QTEST_MAIN(TstUiCards)
#include "tst_ui_cards.moc"
