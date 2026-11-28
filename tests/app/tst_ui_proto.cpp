// 20261126 ZJH 对照原型（prototype/guanwei-prototype.html）补的几处界面：
// 新建方案小框的工位表、钉图条写清在调哪里、步骤条每步自己的悬停说明、参数归「方案」还是「品种」、
// 新建品种小框写出品种号、生产画面没启动时的提示
// 设环境变量 GW_UI_SHOTS=<目录> 时截图，方便人看
// 各条用例共用一个窗口、一个方案，要按顺序整组跑（单挑一条跑会缺前面留下的状态）：stationTable 建“原型线”
// （上料、复检、包装三个工位）→ pinBar 在上料抓一帧、把包装的拍照位改名 → recipeNo 建品种 2
// → exposureRegrab 在品种 2 上改上料的曝光 → scopeLabels 切回品种 1
// → stepTips 给上料加一个没训练的轮廓匹配 → productionIdle、productionStopped 在这个方案上看生产画面 → projectSwitchClears 换到新建的方案
#include <QtTest>

#include <QAbstractButton>
#include <QApplication>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSlider>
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

    // 20261126 ZJH 图的平均灰度（第 0 平面；看图亮了还是暗了）
    static double meanGray(const Image& img) {
        if (img.isNull()) {
            return 0;
        }
        double dSum = 0;
        for (int nRow = 0; nRow < img.height(); ++nRow) {
            const uchar* pLine = img.constScanLine(nRow);
            for (int nCol = 0; nCol < img.width(); ++nCol) {
                dSum += pLine[nCol];
            }
        }
        return dSum / (double(img.width()) * img.height());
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
        QVERIFY(pStations);
        // 20261126 ZJH 工位数敲完才算数：把 3 改成 12 时不能先按 1 把后两行删掉
        QVERIFY(!pStations->keyboardTracking());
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
        // 20261126 ZJH 三行都看得见，表照三行的高度撑开（小框开着时加的行也要显示出来）
        auto* pScroll3 = pDlg->findChild<QWidget*>("dlgStationScroll");
        auto* pThird = pDlg->findChild<QLineEdit*>("dlgStationName_3");
        QVERIFY(pScroll3 && pThird->isVisible());
        QVERIFY2(pScroll3->height() >= 3 * pThird->height(), qPrintable(QString::number(pScroll3->height())));
        QVERIFY(pScroll3->rect().contains(pThird->mapTo(pScroll3, pThird->rect().center())));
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
        // 20261126 ZJH 复检和上料共用，再加一个自己相机的工位；工位数从 2 调到 4 再调回 3 只动最后的行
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

    // 20261126 ZJH 工位名空着：建不了，说清是第几个工位，小框留着让人改
    void stationTableEmptyName() {
        // 20261126 ZJH 开着方案时新建要管理员；这里没建用户，权限没开
        auto* pDlg = new NewProjectDialog(*m_pCtrl, m_pWindow.get());
        pDlg->setAttribute(Qt::WA_DeleteOnClose);
        pDlg->open();
        QCoreApplication::processEvents();
        pDlg->findChild<QLineEdit*>("dlgProjectName")->setText(QStringLiteral("空名线"));
        pDlg->findChild<QSpinBox*>("dlgStations")->setValue(3);
        QCoreApplication::processEvents();
        pDlg->findChild<QLineEdit*>("dlgStationName_2")->setText(QStringLiteral("  "));
        QSignalSpy spyToast(m_pCtrl.get(), &AppController::toast);
        pDlg->findChild<QPushButton*>("btnCreateProject")->click();
        QCoreApplication::processEvents();
        QVERIFY(pDlg->isVisible());
        QCOMPARE(spyToast.size(), 1);
        QVERIFY2(spyToast.first().first().toString().contains(QStringLiteral("第 2 个工位的名字不能为空")),
                 qPrintable(spyToast.first().first().toString()));
        QCOMPARE(m_pCtrl->doc()->project.strName, QStringLiteral("原型线"));
        pDlg->reject();
        QCoreApplication::processEvents();
    }

    // 20261126 ZJH 工位表删行时共用关系怎么跟：被删的行有人共用，就接着用它原来用的相机；指着后面行的序号往前挪；
    // 连点两个〔删〕各删各的那一行；加到 16 行〔＋ 加一行〕变灰，表在滚动区里不再长高
    void stationTableShareOnDelete() {
        auto* pDlg = new NewProjectDialog(*m_pCtrl, m_pWindow.get());
        pDlg->setAttribute(Qt::WA_DeleteOnClose);
        pDlg->open();
        QCoreApplication::processEvents();
        auto* pStations = pDlg->findChild<QSpinBox*>("dlgStations");
        QVERIFY(pStations);
        const auto name = [pDlg](int nNo) {
            auto* pEdit = pDlg->findChild<QLineEdit*>(QStringLiteral("dlgStationName_%1").arg(nNo));
            return pEdit ? pEdit->text() : QString();
        };
        const auto cam = [pDlg](int nNo) {
            return pDlg->findChild<QComboBox*>(QStringLiteral("dlgStationCam_%1").arg(nNo));
        };
        const auto del = [pDlg](int nNo) {
            return pDlg->findChild<QPushButton*>(QStringLiteral("dlgStationDel_%1").arg(nNo));
        };
        // 20261126 ZJH 在工位名框里按回车：跳到这一行的相机下拉，不当成点了〔建好，开始调机〕（小框还开着，方案没换）
        auto* pName1 = pDlg->findChild<QLineEdit*>("dlgStationName_1");
        QVERIFY(pName1);
        pName1->setFocus();
        QTest::keyClick(pName1, Qt::Key_Return);
        QCoreApplication::processEvents();
        QVERIFY(pDlg->isVisible());
        QCOMPARE(m_pCtrl->doc()->project.strName, QStringLiteral("原型线"));
        QVERIFY(pDlg->focusWidget());
        QCOMPARE(pDlg->focusWidget()->objectName(), QStringLiteral("dlgStationCam_1"));
        // 20261126 ZJH 四行：工位2 和工位1 共用，工位3 和工位2 共用，工位4 和工位3 共用（一串）
        pStations->setValue(4);
        QCoreApplication::processEvents();
        QVERIFY(cam(2) && cam(3) && cam(4));
        cam(2)->setCurrentIndex(1);
        cam(3)->setCurrentIndex(2);
        cam(4)->setCurrentIndex(3);
        // 20261126 ZJH 删工位2：工位3 接着用工位2 原来用的（工位1 的）相机；工位4 还是和工位3 共用，序号往前挪一位
        QVERIFY(del(2));
        del(2)->click();
        QCoreApplication::processEvents();
        QCOMPARE(pStations->value(), 3);
        QCOMPARE(name(2), QStringLiteral("工位3"));
        QVERIFY(cam(2) && cam(3));
        QCOMPARE(cam(2)->currentIndex(), 1);
        QCOMPARE(cam(3)->currentIndex(), 2);
        QVERIFY(cam(3)->itemText(2).contains(QStringLiteral("工位3")));
        // 20261126 ZJH 删工位1：工位3 没处共用了，改回自己的相机；工位4 还是和工位3 共用（现在是第 1 行）
        del(1)->click();
        QCoreApplication::processEvents();
        QCOMPARE(pStations->value(), 2);
        QCOMPARE(name(1), QStringLiteral("工位3"));
        QCOMPARE(cam(1)->currentIndex(), 0);
        QCOMPARE(cam(2)->currentIndex(), 1);
        // 20261126 ZJH 加到 5 行，连点第 2、第 4 行的〔删〕，中间不处理事件：删的就是这两行，不是按旧行号删错行
        pStations->setValue(5);
        QCoreApplication::processEvents();
        const QStringList listBefore{name(1), name(2), name(3), name(4), name(5)};
        del(2)->click();
        del(4)->click();
        QCoreApplication::processEvents();
        QCOMPARE(pStations->value(), 3);
        QCOMPARE((QStringList{name(1), name(2), name(3)}), (QStringList{listBefore[0], listBefore[2], listBefore[4]}));
        // 20261126 ZJH 加到 16 行：〔＋ 加一行〕变灰；表在滚动区里，最高 300 像素
        pStations->setValue(16);
        QCoreApplication::processEvents();
        QVERIFY(!pDlg->findChild<QPushButton*>("btnDlgAddStationRow")->isEnabled());
        QVERIFY(!name(16).isEmpty());
        auto* pScroll = pDlg->findChild<QWidget*>("dlgStationScroll");
        QVERIFY(pScroll);
        QVERIFY2(pScroll->height() <= 300 && pScroll->height() >= 150, qPrintable(QString::number(pScroll->height())));
        // 20261126 ZJH 第 1 行看得见、在滚动区里面（表不能缩成一条缝）
        auto* pFirst = pDlg->findChild<QLineEdit*>("dlgStationName_1");
        QVERIFY(pFirst && pFirst->isVisible());
        QVERIFY(pScroll->rect().contains(pFirst->mapTo(pScroll, pFirst->rect().center())));
        snap("station_table_16");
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

    // 20261126 ZJH 调机时改了图像源的曝光：隔一小会儿自动再抓一帧，钉着的还是那一件（来源名不变），图变亮了；
    // 再点〔抓一帧〕照常换下一件；曝光的拖动条跟着数值走、拖了会下发、点一下不拖不改曝光、按住拖一次在撤销里算一步；
    // 共用相机的另一个拍照位抓过图以后、撤销和重做以后，钉着的那一件照样跟着曝光变（按内容重出，不看相机出到第几件）；
    // 没抓过图的拍照位不替人抓第一帧
    void exposureRegrab() {
        QString strErr;
        const int nShotA = m_pCtrl->doc()->project.listStations[0].listShots[0].nId;  // 20261126 ZJH 上料
        const int nShotB =
            m_pCtrl->doc()->project.listStations[1].listShots[0].nId;  // 20261126 ZJH 复检，和上料共用相机
        m_pCtrl->selectShot(nShotA);
        m_pCtrl->selectTool(m_pCtrl->currentShot()->listTools.first().nId);  // 20261126 ZJH 图像源
        QCoreApplication::processEvents();
        const int nSource = m_pCtrl->currentToolId();
        const auto pieceName = [this] {
            return m_pCtrl->pinnedFrame() ? m_pCtrl->pinnedFrame()->strSourceName : QString();
        };
        const auto brightness = [this] {
            return m_pCtrl->pinnedFrame() ? meanGray(m_pCtrl->pinnedFrame()->image) : 0.0;
        };
        QVERIFY2(m_pCtrl->setParam(nSource, "exposureUs", JsonNode::number(4000), strErr), qPrintable(strErr));
        QTest::qWait(250);  // 20261126 ZJH 等排着的那一次自动再抓过去
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        const QString strPiece = pieceName();  // 20261126 ZJH 合成图 #N
        const double dBefore = brightness();
        QVERIFY(!strPiece.isEmpty() && dBefore > 0);
        // 20261126 ZJH 曝光加到 2 倍：不是当场抓（图先不变），隔一小会儿自动再抓一帧，还是那一件，明显变亮
        QVERIFY2(m_pCtrl->setParam(nSource, "exposureUs", JsonNode::number(8000), strErr), qPrintable(strErr));
        QCOMPARE(brightness(), dBefore);
        QTRY_VERIFY_WITH_TIMEOUT(brightness() > dBefore * 1.2, 3000);
        QCOMPARE(pieceName(), strPiece);
        const double dAfter = brightness();
        // 20261126 ZJH 增益也一样：还是那一件，更亮
        QVERIFY2(m_pCtrl->setParam(nSource, "gain", JsonNode::number(3), strErr), qPrintable(strErr));
        QTRY_VERIFY_WITH_TIMEOUT(brightness() > dAfter * 1.1, 3000);
        QCOMPARE(pieceName(), strPiece);
        QVERIFY2(m_pCtrl->setParam(nSource, "gain", JsonNode::number(0), strErr), qPrintable(strErr));
        QTRY_VERIFY_WITH_TIMEOUT(brightness() < dAfter * 1.05, 3000);
        // 20261126 ZJH 再点〔抓一帧〕：照常换下一件（“重出上一帧”的记号没留到这一次）
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        QVERIFY(pieceName() != strPiece);
        // 20261126 ZJH 拖动条：8000 µs 在 (lg 8000 − lg 10) × 100 = 290 格；拖到 270 格 = 10^3.7 ≈ 5010 µs（三位有效数字）
        auto* pSlider = find<QSlider>("exposureSlider");
        auto* pSpin = find<QDoubleSpinBox>("param_exposureUs");
        QVERIFY(pSlider && pSpin && !pSlider->toolTip().isEmpty());
        QCOMPARE(pSlider->value(), 290);
        const QString strPiece2 = pieceName();
        const double dBright = brightness();
        // 20261126 ZJH 上料那个图像源现在的曝光（按工具 id 找，不看现在选中的是谁）
        const auto exposureNow = [this, nSource] {
            for (const Station& station : m_pCtrl->doc()->project.listStations) {
                for (const Shot& shot : station.listShots) {
                    for (const ToolEntry& tool : shot.listTools) {
                        if (tool.nId == nSource) {
                            return m_pCtrl->paramsOf(tool).number("exposureUs");
                        }
                    }
                }
            }
            return 0.0;
        };
        pSlider->setValue(270);
        QTRY_COMPARE_WITH_TIMEOUT(exposureNow(), 5010.0, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(brightness() < dBright * 0.9, 3000);
        QCOMPARE(pSpin->value(), 5010.0);
        QCOMPARE(pSlider->value(), 270);  // 20261126 ZJH 下发以后拖动条还在原地（换算回来是同一格）
        QCOMPARE(pieceName(), strPiece2);
        // 20261126 ZJH 数字框改了，拖动条跟着走：4000 µs 在 260 格（不在格点上）。这时点一下滑块不拖（按下又松开）：
        // 曝光还是 4000，不被取整成 3980，撤销栈也不多一步
        pSpin->setValue(4000);
        QCoreApplication::processEvents();
        QCOMPARE(pSlider->value(), 260);
        QTest::qWait(250);
        const int nUndo = m_pCtrl->session().undoCount();
        Q_EMIT pSlider->sliderReleased();
        QTest::qWait(250);
        QCOMPARE(exposureNow(), 4000.0);
        QCOMPARE(m_pCtrl->session().undoCount(), nUndo);
        snap("exposure_slider");
        // 20261126 ZJH 共用相机的另一个拍照位（复检）抓了一帧，相机已经往下出了一件：回上料改曝光，
        // 上料钉着的还是原来那一件（按内容重出，不是相机最近出的那一件），亮度跟着变
        const QString strPieceA = pieceName();
        const double dBrightA = brightness();
        m_pCtrl->selectShot(nShotB);
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        const QString strPieceB = pieceName();
        QVERIFY(strPieceB != strPieceA);
        m_pCtrl->selectShot(nShotA);
        QCOMPARE(pieceName(), strPieceA);
        QVERIFY2(m_pCtrl->setParam(nSource, "exposureUs", JsonNode::number(8000), strErr), qPrintable(strErr));
        QTRY_VERIFY_WITH_TIMEOUT(brightness() > dBrightA * 1.2, 3000);
        QCOMPARE(pieceName(), strPieceA);
        // 20261126 ZJH 复检钉着的没被动；这以后复检再〔抓一帧〕照常出下一件（上料的重出没把相机的序号带跑）
        m_pCtrl->selectShot(nShotB);
        QCOMPARE(pieceName(), strPieceB);
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        QVERIFY(pieceName() != strPieceB && pieceName() != strPieceA);
        m_pCtrl->selectShot(nShotA);
        // 20261126 ZJH 撤销改回曝光：图也跟着变回去，还是那一件；重做又变亮
        QTest::qWait(350);  // 20261126 ZJH 等过撤销的合并窗口，下面这一次改曝光单独算一步
        const double dBright8000 = brightness();
        QVERIFY2(m_pCtrl->setParam(nSource, "exposureUs", JsonNode::number(2000), strErr), qPrintable(strErr));
        QTRY_VERIFY_WITH_TIMEOUT(brightness() < dBright8000 * 0.5, 3000);
        QCOMPARE(pieceName(), strPieceA);
        const double dBright2000 = brightness();
        QVERIFY(m_pCtrl->undo());
        QCOMPARE(exposureNow(), 8000.0);
        QTRY_VERIFY_WITH_TIMEOUT(brightness() > dBright2000 * 2, 3000);
        QCOMPARE(pieceName(), strPieceA);
        QVERIFY(m_pCtrl->redo());
        QCOMPARE(exposureNow(), 2000.0);
        QTRY_VERIFY_WITH_TIMEOUT(brightness() < dBright8000 * 0.5, 3000);
        QCOMPARE(pieceName(), strPieceA);
        // 20261126 ZJH 按住拖动条拖一次（按下、拖两格、中间停得比合并窗口久、松手）：撤销里只多一步，一步撤回拖之前
        QTest::qWait(350);
        m_pCtrl->selectTool(nSource);
        QCoreApplication::processEvents();
        pSlider = find<QSlider>("exposureSlider");
        QVERIFY(pSlider);
        const int nUndoDrag = m_pCtrl->session().undoCount();
        pSlider->setSliderDown(true);
        pSlider->setValue(250);
        QTRY_COMPARE_WITH_TIMEOUT(exposureNow(), 3160.0, 3000);
        QTest::qWait(450);
        pSlider->setValue(280);
        QTRY_COMPARE_WITH_TIMEOUT(exposureNow(), 6310.0, 3000);
        QTest::qWait(450);
        pSlider->setValue(300);
        pSlider->setSliderDown(false);  // 20261126 ZJH 松手：立刻下发最后的值
        QCOMPARE(exposureNow(), 10000.0);
        QCOMPARE(m_pCtrl->session().undoCount(), nUndoDrag + 1);
        QVERIFY(m_pCtrl->undo());
        QCOMPARE(exposureNow(), 2000.0);
        QTest::qWait(250);
        // 20261126 ZJH 再按住拖一次是另一步
        pSlider = find<QSlider>("exposureSlider");
        pSlider->setSliderDown(true);
        pSlider->setValue(260);
        pSlider->setSliderDown(false);
        pSlider->setSliderDown(true);
        pSlider->setValue(270);
        pSlider->setSliderDown(false);
        QCOMPARE(m_pCtrl->session().undoCount(), nUndoDrag + 2);
        QTest::qWait(250);
        // 20261126 ZJH 相机真重开了（改了取图超时，是和取图有关的设置，相机对象换了、从头数）再改曝光：
        // 凭钉着的那一帧的记号照样重出，还是那一件，亮度跟着变（按内容重出，不看是哪个相机对象出的）
        const QString strPieceE = pieceName();
        const double dBrightE = brightness();
        const int nCameraA = m_pCtrl->currentShot()->acquire.listCameraIds.first();  // 20261126 ZJH 上料用的那台相机
        Camera cfgCamera;                                                            // 20261126 ZJH 那台相机现在的设置
        for (const Camera& camera : m_pCtrl->doc()->project.listCameras) {
            // 20261126 ZJH 按相机号找
            if (camera.nId == nCameraA) {
                cfgCamera = camera;
            }
        }
        QCOMPARE(cfgCamera.nId, nCameraA);
        cfgCamera.nGrabTimeoutMs += 100;  // 20261126 ZJH 取图超时加 100 ms：相机要照新设置重开
        QVERIFY2(m_pCtrl->setCameraConfig(nCameraA, cfgCamera, strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        QCOMPARE(pieceName(), strPieceE);
        QTest::qWait(350);
        QVERIFY2(m_pCtrl->setParam(nSource, "exposureUs", JsonNode::number(exposureNow() * 2), strErr),
                 qPrintable(strErr));
        QTRY_VERIFY_WITH_TIMEOUT(brightness() > dBrightE * 1.2, 3000);
        QCOMPARE(pieceName(), strPieceE);
        // 20261126 ZJH 没抓过图的拍照位（包装的顶面）：改曝光不替人抓第一帧
        m_pCtrl->selectShot(m_pCtrl->doc()->project.listStations[2].listShots[0].nId);
        QVERIFY(!m_pCtrl->pinned());
        const int nSource3 = m_pCtrl->currentShot()->listTools.first().nId;
        QVERIFY2(m_pCtrl->setParam(nSource3, "exposureUs", JsonNode::number(6000), strErr), qPrintable(strErr));
        QTest::qWait(250);
        QVERIFY(!m_pCtrl->pinned());
        // 20261126 ZJH 要重出的那张图没了（图片文件夹里钉着的那张被删掉）：提示没抓到和原因，钉着的还是原来那张，
        // 不拿文件夹里别的图顶替
        const QString strFolder = m_tmp.filePath("replay");
        QVERIFY(QDir().mkpath(strFolder));
        for (const char* pName : {"a.png", "b.png"}) {
            QImage img(64, 48, QImage::Format_Grayscale8);
            img.fill(pName[0] == 'a' ? 60 : 120);
            QVERIFY(img.save(QDir(strFolder).filePath(QString::fromLatin1(pName))));
        }
        const int nCamera3 = m_pCtrl->currentShot()->acquire.listCameraIds.first();
        QString strOldSource;  // 20261126 ZJH 这台相机原来的来源（合成图预设）
        for (const Camera& camera : m_pCtrl->doc()->project.listCameras) {
            if (camera.nId == nCamera3) {
                strOldSource = camera.strSource;
            }
        }
        QVERIFY(!strOldSource.isEmpty());
        QVERIFY2(m_pCtrl->setCameraSource(nCamera3, strFolder, strErr), qPrintable(strErr));
        QTest::qWait(250);
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        QCOMPARE(pieceName(), QStringLiteral("a.png"));
        const double dBrightFile = brightness();
        QVERIFY(QFile::remove(QDir(strFolder).filePath("a.png")));
        {
            QSignalSpy spyToast(m_pCtrl.get(), &AppController::toast);
            QVERIFY2(m_pCtrl->setParam(nSource3, "exposureUs", JsonNode::number(9000), strErr), qPrintable(strErr));
            QTRY_VERIFY_WITH_TIMEOUT(!spyToast.isEmpty(), 3000);
            QVERIFY2(spyToast.last().first().toString().contains(QStringLiteral("没抓到")),
                     qPrintable(spyToast.last().first().toString()));
            QCOMPARE(pieceName(), QStringLiteral("a.png"));
            QCOMPARE(brightness(), dBrightFile);
        }
        // 20261126 ZJH 相机换回合成图：来源变了，钉图作废，这个拍照位又是没抓过图的（后面的用例要用）
        QVERIFY2(m_pCtrl->setCameraSource(nCamera3, strOldSource, strErr), qPrintable(strErr));
        QTest::qWait(250);
        QVERIFY(!m_pCtrl->pinned());
    }

    // 20261126 ZJH 右栏写参数归谁：图像源分开写品种的和方案的，别的工具归当前品种，拍照位设置归方案
    void scopeLabels() {
        m_pCtrl->selectShot(m_pCtrl->doc()->project.listStations[0].listShots[0].nId);
        m_pCtrl->selectTool(m_pCtrl->currentShot()->listTools.first().nId);  // 20261126 ZJH 图像源
        QCoreApplication::processEvents();
        auto* pScope = find<QLabel>("toolScope");
        QVERIFY(pScope && !pScope->toolTip().isEmpty());
        QVERIFY2(pScope->text().contains(QStringLiteral("归「品种」：这个图像源取哪台相机的图、曝光、增益")) &&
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
        // 20261126 ZJH 没抓图的拍照位（包装的顶面，前面一直没抓过）：相机这一步写抓一帧
        m_pCtrl->selectShot(m_pCtrl->doc()->project.listStations[2].listShots[0].nId);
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
        QCOMPARE(pCanvas->placeholder(), QStringLiteral("未启动：点顶栏〔启动〕"));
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
        QVERIFY(!m_pCtrl->lastOutput(nShot));  // 20261126 ZJH 第一次触发要等一个间隔（60 秒），这时还没有结果
        QCOMPARE(pCanvas->placeholder(), QStringLiteral("等件"));
        QVERIFY2(pTitle->text().contains(QStringLiteral("本次 等件")), qPrintable(pTitle->text()));
        // 20261126 ZJH 停止：回到未启动
        m_pCtrl->stop();
        QCoreApplication::processEvents();
        QCOMPARE(pCanvas->placeholder(), QStringLiteral("未启动：点顶栏〔启动〕"));
        QVERIFY2(pTitle->text().contains(QStringLiteral("本次 未启动")), qPrintable(pTitle->text()));
        // 20261126 ZJH 跑出几拍再停：停下来还看得到最后一拍的图
        m_pCtrl->setProductionIntervalMs(60);
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        QTRY_VERIFY_WITH_TIMEOUT(m_pCtrl->lastOutput(nShot) && pCanvas->hasImage(), 20000);
        m_pCtrl->stop();
        QCoreApplication::processEvents();
        QVERIFY(pCanvas->hasImage());
        // 20261126 ZJH 再启动（先不来件）：上一轮的图清掉，写等件，不能还留着上一轮的图和 OK / NG
        m_pCtrl->setProductionIntervalMs(60000);
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        QVERIFY(!m_pCtrl->lastOutput(nShot));
        QVERIFY(!pCanvas->hasImage());
        QCOMPARE(pCanvas->placeholder(), QStringLiteral("等件"));
        QVERIFY2(pTitle->text().contains(QStringLiteral("本次 等件")), qPrintable(pTitle->text()));
        m_pCtrl->stop();
        QCoreApplication::processEvents();
    }

    // 20261126 ZJH 停线以后：没出过结果的图块写先复位（这时点启动会被拦，不能还叫人点启动），取图失败的图块写没检成和原因；
    // 复位后没出过结果的图块回到未启动
    void productionStopped() {
        QString strErr;
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Setup, strErr), qPrintable(strErr));
        // 20261126 ZJH 上料、复检共用的那台相机换成一个空文件夹：一拍都取不到，会停线
        QVERIFY(QDir().mkpath(m_tmp.filePath("empty")));
        const int nCamera = m_pCtrl->doc()->project.listStations[0].listShots[0].acquire.listCameraIds.first();
        QVERIFY2(m_pCtrl->setCameraSource(nCamera, m_tmp.filePath("empty"), strErr), qPrintable(strErr));
        const Project project = m_pCtrl->doc()->project;  // 20261126 ZJH 拷一份：后面不再改方案，但文档对象可能换
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Production, strErr), qPrintable(strErr));
        m_pCtrl->setProductionIntervalMs(60);
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        QTRY_VERIFY_WITH_TIMEOUT(m_pCtrl->lineStopped(), 20000);
        QCoreApplication::processEvents();
        QVERIFY(!m_pCtrl->running());
        int nNoOutput = 0, nNoImage = 0;  // 20261126 ZJH 没出过结果的图块、出了结果但没图的图块各几个
        QList<int> listNoOutput;          // 20261126 ZJH 没出过结果的拍照位
        for (const Station& station : project.listStations) {
            for (const Shot& shot : station.listShots) {
                auto* pCanvas = find<ImageCanvas>(QStringLiteral("tileCanvas_%1").arg(shot.nId));
                auto* pTitle = find<QLabel>(QStringLiteral("tileTitle_%1").arg(shot.nId));
                QVERIFY(pCanvas && pTitle);
                const auto pOut = m_pCtrl->lastOutput(shot.nId);
                // 20261126 ZJH 没出过结果：先复位
                if (!pOut) {
                    ++nNoOutput;
                    listNoOutput << shot.nId;
                    QCOMPARE(pCanvas->placeholder(), QStringLiteral("停线了：先点右边的〔复位〕"));
                    QVERIFY2(pTitle->text().contains(QStringLiteral("本次 停线")), qPrintable(pTitle->text()));
                } else if (pOut->images.isEmpty()) {
                    // 20261126 ZJH 取图失败的那一拍：写没检成和原因，不是等件
                    ++nNoImage;
                    QVERIFY2(pCanvas->placeholder().startsWith(QStringLiteral("没检成：")),
                             qPrintable(pCanvas->placeholder()));
                }
            }
        }
        QVERIFY2(nNoOutput + nNoImage >= 1, "停线了，至少有一个图块没有图");
        snap("production_stopped");
        // 20261126 ZJH 复位：没出过结果的图块回到未启动
        m_pCtrl->resetLine();
        QCoreApplication::processEvents();
        for (int nShotId : listNoOutput) {
            auto* pCanvas = find<ImageCanvas>(QStringLiteral("tileCanvas_%1").arg(nShotId));
            QVERIFY(pCanvas);
            QCOMPARE(pCanvas->placeholder(), QStringLiteral("未启动：点顶栏〔启动〕"));
        }
        // 20261126 ZJH 设了 PLC（进程内假 PLC）：右栏底下那句换成只响应 PLC
        auto* pNote = find<QLabel>("runNote");
        QVERIFY(pNote);
        QVERIFY2(pNote->text().startsWith(QStringLiteral("没设 PLC")), qPrintable(pNote->text()));
        PlcSettings settings = m_pCtrl->plcSettings();
        settings.strKind = QStringLiteral("fake");
        QVERIFY2(m_pCtrl->setPlcSettings(settings, strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        QVERIFY2(pNote->text().startsWith(QStringLiteral("生产时只响应 PLC")), qPrintable(pNote->text()));
    }

    // 20261126 ZJH 换方案（这里是新建一个）：上一个方案的生产计数、最后一拍的图不带过来，
    // 生产画面的图块是空的、写未启动（原来拍照位 id 一样时会一直显示上一个方案最后一拍的图和 OK / NG）
    void projectSwitchClears() {
        QString strErr;
        QList<int> listOldShots;  // 20261126 ZJH 上一个方案的拍照位
        bool bAnyOutput = false;  // 20261126 ZJH 上一个方案有没有出过结果（前面停线那一条跑过）
        for (const Station& station : m_pCtrl->doc()->project.listStations) {
            for (const Shot& shot : station.listShots) {
                listOldShots << shot.nId;
                bAnyOutput = bAnyOutput || m_pCtrl->lastOutput(shot.nId) != nullptr;
            }
        }
        QVERIFY(bAnyOutput);
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Setup, strErr), qPrintable(strErr));
        // 20261126 ZJH 先试一次建不成的（名字和现在这个方案一样，目录里已经有方案）：还留在原方案，
        // 原方案的最后一拍、计数不能被清掉（原来是先清后建）
        QVERIFY(!m_pCtrl->newProject(QStringLiteral("原型线"), QStringLiteral("品种1"), {{QStringLiteral("工位1"), 1}},
                                     strErr));
        QCOMPARE(m_pCtrl->doc()->project.strName, QStringLiteral("原型线"));
        bool bStillThere = false;  // 20261126 ZJH 原方案出过的结果还在
        for (int nShotId : listOldShots) {
            bStillThere = bStillThere || m_pCtrl->lastOutput(nShotId) != nullptr;
        }
        QVERIFY(bStillThere);
        QVERIFY2(
            m_pCtrl->newProject(
                QStringLiteral("第二条线"), QStringLiteral("品种1"),
                {{QStringLiteral("工位1"), 1}, {QStringLiteral("工位2"), 1}, {QStringLiteral("工位3"), 1}}, strErr),
            qPrintable(strErr));
        QCoreApplication::processEvents();
        for (int nShotId : listOldShots) {
            QVERIFY(!m_pCtrl->lastOutput(nShotId));
            QCOMPARE(m_pCtrl->stat(nShotId).nOk + m_pCtrl->stat(nShotId).nNg, 0);
        }
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Production, strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        for (const Station& station : m_pCtrl->doc()->project.listStations) {
            for (const Shot& shot : station.listShots) {
                auto* pCanvas = find<ImageCanvas>(QStringLiteral("tileCanvas_%1").arg(shot.nId));
                auto* pTitle = find<QLabel>(QStringLiteral("tileTitle_%1").arg(shot.nId));
                QVERIFY(pCanvas && pTitle);
                QVERIFY(!pCanvas->hasImage());
                QCOMPARE(pCanvas->placeholder(), QStringLiteral("未启动：点顶栏〔启动〕"));
                QVERIFY2(
                    pTitle->text().contains(QStringLiteral("OK 0")) && pTitle->text().contains(QStringLiteral("NG 0")),
                    qPrintable(pTitle->text()));
            }
        }
    }

    void cleanupTestCase() {
        m_pWindow.reset();
        m_pCtrl.reset();
    }
};

QTEST_MAIN(TstUiProto)
#include "tst_ui_proto.moc"
