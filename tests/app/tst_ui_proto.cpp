// 20261126 ZJH 对照原型（prototype/guanwei-prototype.html）补的几处界面：
// 新建方案小框的工位表、钉图条写清在调哪里、步骤条每步自己的悬停说明、参数归「方案」还是「品种」、
// 新建品种小框写出品种号、生产画面没启动时的提示
// 设环境变量 GW_UI_SHOTS=<目录> 时截图，方便人看
#include <QtTest>

#include <QAbstractButton>
#include <QApplication>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTreeWidget>

#include "AppController.h"
#include "Dialogs.h"
#include "ImageCanvas.h"
#include "MainWindow.h"
#include "Theme.h"

using namespace gw;

class TstUiProto : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_tmp;  // 20261126 ZJH 数据根
    std::unique_ptr<AppController> m_pCtrl;
    std::unique_ptr<MainWindow> m_pWindow;
    int m_nShot = 0;  // 20261126 ZJH 截图序号

    // 20261126 ZJH 找控件：主窗口和弹出的小框里都找（小框是主窗口的子窗口）
    template <typename W = QWidget>
    W* find(const QString& strName) {
        QCoreApplication::processEvents();
        for (W* pWidget : m_pWindow->findChildren<W*>(strName)) {
            // 20261126 ZJH 关掉还没删的小框里的同名控件不算
            if (pWidget->isVisible()) {
                return pWidget;
            }
        }
        return nullptr;
    }

    // 20261126 ZJH 现在开着的那个小框
    template <typename D>
    D* openDialog() {
        QCoreApplication::processEvents();
        for (D* pDlg : m_pWindow->findChildren<D*>()) {
            if (pDlg->isVisible()) {
                return pDlg;
            }
        }
        return nullptr;
    }

    // 20261126 ZJH 截图（设了 GW_UI_SHOTS 才截）
    void snap(const QString& strName) {
        const QString strDir = qEnvironmentVariable("GW_UI_SHOTS");
        if (strDir.isEmpty()) {
            return;
        }
        QDir().mkpath(strDir);
        QCoreApplication::processEvents();
        QWidget* pTop = QApplication::activeModalWidget() ? QApplication::activeModalWidget() : m_pWindow.get();
        pTop->grab().save(QDir(strDir).filePath(
            QStringLiteral("proto_%1_%2.png").arg(++m_nShot, 2, 10, QLatin1Char('0')).arg(strName)));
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
    }

    // 20261126 ZJH 新建方案小框的工位表：行数跟着工位数，名字能改，能和前面的工位共用相机，中间的行能删
    void stationTable() {
        auto* pNew = find<QAbstractButton>("btnNewProject");
        QVERIFY(pNew);
        pNew->click();
        auto* pDlg = openDialog<NewProjectDialog>();
        QVERIFY(pDlg);
        auto* pStations = pDlg->findChild<QSpinBox*>("dlgStations");
        // 20261126 ZJH 一开始一行，叫工位1，删不了（至少留一个）
        QCOMPARE(pStations->value(), 1);
        QCOMPARE(pDlg->findChild<QLineEdit*>("dlgStationName_1")->text(), QStringLiteral("工位1"));
        QVERIFY(!pDlg->findChild<QPushButton*>("dlgStationDel_1")->isEnabled());
        QVERIFY(!pDlg->findChild<QLineEdit*>("dlgStationName_2"));
        // 20261126 ZJH 〔＋ 加一行〕两次：三行，工位数跟着变 3
        pDlg->findChild<QPushButton*>("btnDlgAddStationRow")->click();
        pDlg->findChild<QPushButton*>("btnDlgAddStationRow")->click();
        QCoreApplication::processEvents();
        QCOMPARE(pStations->value(), 3);
        QCOMPARE(pDlg->findChild<QLineEdit*>("dlgStationName_3")->text(), QStringLiteral("工位3"));
        // 20261126 ZJH 每个能点的控件都有悬停说明
        for (const char* pName : {"dlgStationName_1", "dlgStationCam_1", "dlgStationDel_1", "btnDlgAddStationRow",
                                  "dlgStationName_3", "dlgStationCam_3", "dlgStationDel_3"}) {
            QVERIFY2(!pDlg->findChild<QWidget*>(pName)->toolTip().trimmed().isEmpty(), pName);
        }
        // 20261126 ZJH 改名：后面各行“和「…」共用”里的名字跟着换
        pDlg->findChild<QLineEdit*>("dlgStationName_1")->setText(QStringLiteral("上料"));
        pDlg->findChild<QLineEdit*>("dlgStationName_2")->setText(QStringLiteral("下料"));
        pDlg->findChild<QLineEdit*>("dlgStationName_3")->setText(QStringLiteral("复检"));
        auto* pCam3 = pDlg->findChild<QComboBox*>("dlgStationCam_3");
        QCOMPARE(pCam3->count(), 3);  // 20261126 ZJH 自己的、和上料共用、和下料共用
        QVERIFY(pCam3->itemText(1).contains(QStringLiteral("上料")));
        QVERIFY(pCam3->itemText(2).contains(QStringLiteral("下料")));
        QCOMPARE(pDlg->findChild<QComboBox*>("dlgStationCam_1")->count(), 1);  // 20261126 ZJH 第一行前面没有工位
        // 20261126 ZJH 复检和下料共用；再删掉中间的上料后面一行（下料）：复检改回自己的相机，行数 2
        pCam3->setCurrentIndex(2);
        snap("station_table");
        pDlg->findChild<QPushButton*>("dlgStationDel_2")->click();
        QCoreApplication::processEvents();
        QCOMPARE(pStations->value(), 2);
        QCOMPARE(pDlg->findChild<QLineEdit*>("dlgStationName_2")->text(), QStringLiteral("复检"));
        QVERIFY(!pDlg->findChild<QLineEdit*>("dlgStationName_3"));
        QCOMPARE(pDlg->findChild<QComboBox*>("dlgStationCam_2")->currentIndex(), 0);
        // 20261126 ZJH 复检和上料共用，再加一个自己相机的工位；工位数从 3 调回 4 再调回 3 只动最后的行
        pDlg->findChild<QComboBox*>("dlgStationCam_2")->setCurrentIndex(1);
        pStations->setValue(4);
        pStations->setValue(3);
        QCoreApplication::processEvents();
        QCOMPARE(pDlg->findChild<QLineEdit*>("dlgStationName_2")->text(), QStringLiteral("复检"));
        QCOMPARE(pDlg->findChild<QComboBox*>("dlgStationCam_2")->currentIndex(), 1);
        pDlg->findChild<QLineEdit*>("dlgStationName_3")->setText(QStringLiteral("包装"));
        pDlg->findChild<QLineEdit*>("dlgProjectName")->setText(QStringLiteral("原型线"));
        pDlg->findChild<QPushButton*>("btnCreateProject")->click();
        QCoreApplication::processEvents();
        // 20261126 ZJH 建出来：三个工位照表上的名字；复检用上料的相机，方案里只有两台相机
        QVERIFY(m_pCtrl->hasProject());
        const Project& project = m_pCtrl->doc()->project;
        QCOMPARE(project.listStations.size(), 3);
        QCOMPARE(project.listStations[0].strName, QStringLiteral("上料"));
        QCOMPARE(project.listStations[1].strName, QStringLiteral("复检"));
        QCOMPARE(project.listStations[2].strName, QStringLiteral("包装"));
        QCOMPARE(project.listCameras.size(), 2);
        QCOMPARE(project.listStations[1].listShots[0].acquire.listCameraIds,
                 project.listStations[0].listShots[0].acquire.listCameraIds);
        QVERIFY(project.listStations[2].listShots[0].acquire.listCameraIds !=
                project.listStations[0].listShots[0].acquire.listCameraIds);
        auto* pTree = find<QTreeWidget>("shotTree");
        QCOMPARE(pTree->topLevelItemCount(), 3);
        QVERIFY(pTree->topLevelItem(1)->text(0).startsWith(QStringLiteral("复检")));
    }

    // 20261126 ZJH 工位名空着：建不了，小框留着让人改
    void stationTableEmptyName() {
        // 20261126 ZJH 开着方案时新建要管理员；这里没建用户，权限没开
        auto* pDlg = new NewProjectDialog(*m_pCtrl, m_pWindow.get());
        pDlg->setAttribute(Qt::WA_DeleteOnClose);
        pDlg->open();
        QCoreApplication::processEvents();
        pDlg->findChild<QLineEdit*>("dlgProjectName")->setText(QStringLiteral("空名线"));
        pDlg->findChild<QLineEdit*>("dlgStationName_1")->setText(QStringLiteral("  "));
        pDlg->findChild<QPushButton*>("btnCreateProject")->click();
        QCoreApplication::processEvents();
        QVERIFY(pDlg->isVisible());
        QCOMPARE(m_pCtrl->doc()->project.strName, QStringLiteral("原型线"));
        pDlg->reject();
        QCoreApplication::processEvents();
    }

    // 20261126 ZJH 钉图条：左边写钉着什么，右边写工位 › 拍照位 · 品种；选别的拍照位、改名、换品种都跟着变
    void pinBar() {
        auto* pInfo = find<QLabel>("pinInfo");
        auto* pWhere = find<QLabel>("pinWhere");
        QVERIFY(pInfo && pWhere);
        QVERIFY2(pInfo->text().contains(QStringLiteral("还没有图")), qPrintable(pInfo->text()));
        QCOMPARE(pWhere->text(), QStringLiteral("上料 › 拍照位1 · 品种 1「品种1」"));
        QVERIFY(!pInfo->toolTip().isEmpty() && pWhere->toolTip().contains(QStringLiteral("上料")));
        QString strErr;
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        QCOMPARE(pInfo->text(), QStringLiteral("调机图（钉住）"));  // 20261126 ZJH 单件：不写第几件
        // 20261126 ZJH 选第三个工位的拍照位
        m_pCtrl->selectShot(m_pCtrl->doc()->project.listStations[2].listShots[0].nId);
        QCoreApplication::processEvents();
        QVERIFY2(pWhere->text().startsWith(QStringLiteral("包装 › 拍照位1")), qPrintable(pWhere->text()));
        QVERIFY2(pInfo->text().contains(QStringLiteral("还没有图")), qPrintable(pInfo->text()));
        QVERIFY2(m_pCtrl->renameShot(QStringLiteral("顶面"), strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        QVERIFY2(pWhere->text().startsWith(QStringLiteral("包装 › 顶面")), qPrintable(pWhere->text()));
        snap("pin_bar");
    }

    // 20261126 ZJH 新建品种小框写出品种号；建好后钉图条、右栏的“归品种”都写新品种
    void recipeNo() {
        auto* pCombo = find<QComboBox>("recipeCombo");
        const int nNewIndex = pCombo->findData(0);
        QVERIFY(nNewIndex >= 0);
        pCombo->setCurrentIndex(nNewIndex);
        Q_EMIT pCombo->activated(nNewIndex);
        auto* pDlg = openDialog<NewRecipeDialog>();
        QVERIFY(pDlg);
        auto* pNote = pDlg->findChild<QLabel*>("dlgRecipeNoNote");
        QVERIFY(pNote && !pNote->toolTip().isEmpty());
        QVERIFY2(pNote->text().contains(QStringLiteral("品种号 2")), qPrintable(pNote->text()));
        snap("recipe_no");
        pDlg->findChild<QLineEdit*>("dlgNewRecipeName")->setText(QStringLiteral("大件"));
        pDlg->findChild<QAbstractButton*>("btnCreateRecipe")->click();
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->currentRecipeNo(), 2);
        QVERIFY2(find<QLabel>("pinWhere")->text().endsWith(QStringLiteral("品种 2「大件」")),
                 qPrintable(find<QLabel>("pinWhere")->text()));
    }

    // 20261126 ZJH 右栏写参数归谁：图像源分开写品种的和方案的，别的工具归当前品种，拍照位设置归方案
    void scopeLabels() {
        m_pCtrl->selectShot(m_pCtrl->doc()->project.listStations[0].listShots[0].nId);
        m_pCtrl->selectTool(m_pCtrl->currentShot()->listTools.first().nId);  // 20261126 ZJH 图像源
        QCoreApplication::processEvents();
        auto* pScope = find<QLabel>("toolScope");
        QVERIFY(pScope && !pScope->toolTip().isEmpty());
        QVERIFY2(pScope->text().contains(QStringLiteral("归「品种」：用哪台相机、曝光、增益")) &&
                     pScope->text().contains(QStringLiteral("归「方案」")) &&
                     pScope->text().contains(QStringLiteral("品种 2「大件」")),
                 qPrintable(pScope->text()));
        // 20261126 ZJH 判定：归当前品种
        m_pCtrl->gotoStep(QStringLiteral("判定"));
        QCoreApplication::processEvents();
        pScope = find<QLabel>("toolScope");
        QVERIFY(pScope);
        QVERIFY2(pScope->text().startsWith(QStringLiteral("参数归「品种」")) &&
                     pScope->text().contains(QStringLiteral("品种 2「大件」")),
                 qPrintable(pScope->text()));
        // 20261126 ZJH 换回品种 1：这句跟着换
        QString strErr;
        QVERIFY2(m_pCtrl->switchRecipe(1, strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        pScope = find<QLabel>("toolScope");
        QVERIFY(pScope);
        QVERIFY2(pScope->text().contains(QStringLiteral("品种 1「品种1」")), qPrintable(pScope->text()));
        snap("scope_tool");
        // 20261126 ZJH 拍照位设置
        m_pCtrl->setView(AppController::View::Shot);
        QCoreApplication::processEvents();
        auto* pShotScope = find<QLabel>("shotScope");
        QVERIFY(pShotScope && !pShotScope->toolTip().isEmpty());
        QVERIFY2(pShotScope->text().contains(QStringLiteral("归「方案」")) &&
                     pShotScope->text().contains(QStringLiteral("「标定」归「品种」")),
                 qPrintable(pShotScope->text()));
        snap("scope_shot");
    }

    // 20261126 ZJH 步骤条每一步的悬停说明写它自己的状态和提示
    void stepTips() {
        m_pCtrl->selectTool(m_pCtrl->currentShot()->listTools.first().nId);
        QCoreApplication::processEvents();
        QString strErr;
        // 20261126 ZJH 没有钉图（换过品种）就再抓一帧
        if (!m_pCtrl->pinned()) {
            QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
            QCoreApplication::processEvents();
        }
        auto* pCamera = find<QPushButton>("step_camera");
        auto* pLocate = find<QPushButton>("step_locate");
        auto* pRun = find<QPushButton>("step_run");
        QVERIFY(pCamera && pLocate && pRun);
        QVERIFY2(pCamera->toolTip().contains(QStringLiteral("「相机」做完了")), qPrintable(pCamera->toolTip()));
        QVERIFY2(pLocate->toolTip().contains(QStringLiteral("「定位」还没做：加「轮廓匹配」")),
                 qPrintable(pLocate->toolTip()));
        QVERIFY2(pRun->toolTip().contains(QStringLiteral("「运行」还没做：前面还没做完")), qPrintable(pRun->toolTip()));
        // 20261126 ZJH 加一个没训练的轮廓匹配：定位这一步有问题，说是哪个工具、什么原因
        QVERIFY2(m_pCtrl->addTool("shape", strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        QVERIFY2(pLocate->toolTip().contains(QStringLiteral("「定位」有问题：轮廓匹配")),
                 qPrintable(pLocate->toolTip()));
        // 20261126 ZJH 没抓图的拍照位：相机这一步写抓一帧
        m_pCtrl->selectShot(m_pCtrl->doc()->project.listStations[1].listShots[0].nId);
        QCoreApplication::processEvents();
        QVERIFY2(pCamera->toolTip().contains(QStringLiteral("「相机」还没做：抓一帧")), qPrintable(pCamera->toolTip()));
        snap("steps");
    }

    // 20261126 ZJH 生产画面：没启动时图块上写点启动、标题写未启动；启动后写等件；右栏底下有一句谁来触发
    void productionIdle() {
        QString strErr;
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Production, strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        const int nShot = m_pCtrl->doc()->project.listStations[0].listShots[0].nId;
        auto* pCanvas = find<ImageCanvas>(QStringLiteral("tileCanvas_%1").arg(nShot));
        auto* pTitle = find<QLabel>(QStringLiteral("tileTitle_%1").arg(nShot));
        auto* pNote = find<QLabel>("runNote");
        QVERIFY(pCanvas && pTitle && pNote);
        QCOMPARE(pCanvas->placeholder(), QStringLiteral("未启动：点右上〔启动〕"));
        QVERIFY2(pTitle->text().contains(QStringLiteral("本次 未启动")), qPrintable(pTitle->text()));
        QVERIFY(!pNote->toolTip().isEmpty());
        QVERIFY2(
            pNote->text().contains(QStringLiteral("没设 PLC")) && pNote->text().contains(QStringLiteral("切到调机")),
            qPrintable(pNote->text()));
        snap("production_idle");
        // 20261126 ZJH 启动（触发间隔拉长，先不来件）：改成等件
        m_pCtrl->setProductionIntervalMs(60000);
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        if (!m_pCtrl->lastOutput(nShot)) {
            QCOMPARE(pCanvas->placeholder(), QStringLiteral("等件"));
            QVERIFY2(pTitle->text().contains(QStringLiteral("本次 等件")), qPrintable(pTitle->text()));
        }
        m_pCtrl->stop();
        QCoreApplication::processEvents();
    }

    void cleanupTestCase() {
        m_pWindow.reset();
        m_pCtrl.reset();
    }
};

QTEST_MAIN(TstUiProto)
#include "tst_ui_proto.moc"
