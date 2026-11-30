// 20261119 ZJH 调机画面补的几块（评审后补齐）：加工位小框、加 / 删拍照位、PLC 指令清单页（基址、重叠提示、寄存器表）、
// 标定、拍照位换相机（钉图作废）、轮廓匹配搜索范围、删定位工具后框留在原处且一次撤销回来、生产统计与记录逐拍对得上；
// 图像源选本地图片、图片文件夹
#include <QProgressBar>
#include <QtTest>

#include <QAbstractButton>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScopeGuard>
#include <QScrollArea>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QTabWidget>
#include <QTableWidget>
#include <QTreeWidget>

#include "AppController.h"
#include "ImageCanvas.h"
#include "MainWindow.h"
#include "SetupView.h"
#include "Theme.h"
#include "gw/acq/ImageFile.h"
#include "gw/core/FakePlc.h"
#include "gw/core/Follow.h"
#include "gw/core/Paths.h"
#include "gw/core/PlcMap.h"
#include "gw/tools/ModelContours.h"

using namespace gw;

class TstUiSetup : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_tmp;  // 20261119 ZJH 数据根
    std::unique_ptr<AppController> m_pCtrl;
    std::unique_ptr<MainWindow> m_pWindow;
    QStringList m_listToasts;  // 20261119 ZJH 界面弹过的提示

    // 20261119 ZJH 找控件：主窗口和弹出的小框里都找
    template <typename W = QWidget>
    W* find(const QString& strName) {
        if (W* p = m_pWindow->findChild<W*>(strName)) {
            return p;
        }
        for (QWidget* pTop : QApplication::topLevelWidgets()) {
            if (!pTop->isVisible()) {
                continue;
            }
            if (pTop->objectName() == strName) {
                return qobject_cast<W*>(pTop);
            }
            if (W* p = pTop->findChild<W*>(strName)) {
                return p;
            }
        }
        return nullptr;
    }

    // 20261119 ZJH 点一个按钮
    void click(const QString& strName) {
        QAbstractButton* pButton = find<QAbstractButton>(strName);
        QVERIFY2(pButton, qPrintable(QStringLiteral("找不到按钮 %1").arg(strName)));
        QVERIFY2(pButton->isVisible() && pButton->isEnabled(),
                 qPrintable(QStringLiteral("按钮 %1 不可点").arg(strName)));
        QTest::mouseClick(pButton, Qt::LeftButton);
        QCoreApplication::processEvents();
    }

    // 20261119 ZJH 看得见的可交互控件都要有悬停说明；返回缺的
    QStringList missingTips() {
        QStringList listMissing;
        for (QWidget* pWidget : m_pWindow->findChildren<QWidget*>()) {
            const bool bInteractive = qobject_cast<QAbstractButton*>(pWidget) || qobject_cast<QComboBox*>(pWidget) ||
                                      qobject_cast<QLineEdit*>(pWidget) || qobject_cast<QAbstractSpinBox*>(pWidget) ||
                                      qobject_cast<QAbstractItemView*>(pWidget);
            if (bInteractive && pWidget->isVisible() && !pWidget->objectName().isEmpty() &&
                !pWidget->objectName().startsWith(QStringLiteral("qt_")) && pWidget->toolTip().isEmpty()) {
                listMissing << pWidget->objectName();
            }
        }
        return listMissing;
    }

    // 20261119 ZJH 当前拍照位里某类工具的 id
    int toolOf(const QString& strType) {
        for (const ToolEntry& tool : m_pCtrl->currentShot()->listTools) {
            if (tool.strType == strType) {
                return tool.nId;
            }
        }
        return 0;
    }

    // 20261119 ZJH 某工具在当前品种里的参数
    ParamSet paramsOf(int nToolId) { return m_pCtrl->paramsOf(*findTool(m_pCtrl->doc()->project, nToolId)); }

    // 20261120 ZJH 右栏切到某一页（页的控件名：pageBasic、pageMask、moreParams）
    void showTab(const QString& strPage) {
        auto* pTabs = find<QTabWidget>("toolTabs");
        QVERIFY2(pTabs && find(strPage), qPrintable(strPage));
        pTabs->setCurrentWidget(find(strPage));
        QCoreApplication::processEvents();
    }

    // 20261119 ZJH 最近一条提示
    QString lastToast() { return m_listToasts.isEmpty() ? QString() : m_listToasts.last(); }

private Q_SLOTS:
    void initTestCase() {
        QVERIFY(m_tmp.isValid());
        applyTheme(*qApp);
        FakePlc::instance().clear();
        m_pCtrl = std::make_unique<AppController>(m_tmp.filePath("data"));
        connect(m_pCtrl.get(), &AppController::toast, this,
                [this](const QString& strText) { m_listToasts << strText; });
        m_pWindow = std::make_unique<MainWindow>(*m_pCtrl);
        m_pWindow->resize(1440, 860);
        m_pWindow->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_pWindow.get()));
        QString strErr;
        QVERIFY2(m_pCtrl->newProject("调机补齐", "φ8 小件", {{"工位1", 1}}, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
    }

    // 20261119 ZJH ＋工位：一层小框；名字不对框留着并说原因；共用已有相机不新加相机；一次撤销整个撤回
    void addStationDialog() {
        const int nCamerasBefore = static_cast<int>(m_pCtrl->doc()->project.listCameras.size());
        const int nCamera1 = m_pCtrl->doc()->project.listCameras[0].nId;
        click("btnAddStation");
        QVERIFY(find("addStationDialog") && find("addStationDialog")->isVisible());
        QCOMPARE(find<QLineEdit>("dlgStationName")->text(), QStringLiteral("工位2"));  // 20261119 ZJH 已填好
        // 20261119 ZJH 小框不在主窗口里：单独查悬停说明
        for (QWidget* pWidget : find("addStationDialog")->findChildren<QWidget*>()) {
            if ((qobject_cast<QAbstractButton*>(pWidget) || qobject_cast<QComboBox*>(pWidget) ||
                 qobject_cast<QLineEdit*>(pWidget)) &&
                !pWidget->objectName().isEmpty() && !pWidget->objectName().startsWith(QStringLiteral("qt_"))) {
                QVERIFY2(!pWidget->toolTip().isEmpty(), qPrintable(pWidget->objectName()));
            }
        }
        // 20261119 ZJH 名字空：加不上，框还在，提示说清原因
        find<QLineEdit>("dlgStationName")->setText(QStringLiteral("  "));
        click("btnCreateStation");
        QCOMPARE(m_pCtrl->doc()->project.listStations.size(), 1);
        QVERIFY(find("addStationDialog") && find("addStationDialog")->isVisible());
        QVERIFY2(lastToast().contains(QStringLiteral("工位名")), qPrintable(lastToast()));
        // 20261119 ZJH 共用相机 1
        find<QLineEdit>("dlgStationName")->setText(QStringLiteral("下料"));
        auto* pCamera = find<QComboBox>("dlgStationCamera");
        pCamera->setCurrentIndex(pCamera->findData(nCamera1));
        click("btnCreateStation");
        QTRY_VERIFY(!find("addStationDialog"));
        const Project& project = m_pCtrl->doc()->project;
        QCOMPARE(project.listStations.size(), 2);
        QCOMPARE(static_cast<int>(project.listCameras.size()), nCamerasBefore);
        QCOMPARE(project.listStations[1].strName, QStringLiteral("下料"));
        QCOMPARE(project.listStations[1].listShots[0].acquire.listCameraIds, QList<int>{nCamera1});
        QCOMPARE(m_pCtrl->currentStation()->nId, project.listStations[1].nId);  // 20261119 ZJH 选中新工位
        QCOMPARE(find<QTreeWidget>("shotTree")->topLevelItemCount(), 2);
        QVERIFY(m_pCtrl->undo());  // 20261119 ZJH 一次撤销
        QCOMPARE(m_pCtrl->doc()->project.listStations.size(), 1);
        QCOMPARE(find<QTreeWidget>("shotTree")->topLevelItemCount(), 1);
        // 20261119 ZJH 新加一台相机：缺省出合成图，接着能抓一帧
        click("btnAddStation");
        find<QComboBox>("dlgStationCamera")->setCurrentIndex(0);
        click("btnCreateStation");
        QTRY_VERIFY(!find("addStationDialog"));
        QCOMPARE(m_pCtrl->doc()->project.listStations.size(), 2);
        QCOMPARE(static_cast<int>(m_pCtrl->doc()->project.listCameras.size()), nCamerasBefore + 1);
        QString strErr;
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        // 20261119 ZJH 取消：什么都不加
        click("btnAddStation");
        click("dlgStationCancel");
        QTRY_VERIFY(!find("addStationDialog"));
        QCOMPARE(m_pCtrl->doc()->project.listStations.size(), 2);
    }

    // 20261122 ZJH 删工位：点工位那一行选中它的第一个拍照位，拍照位设置里〔删除这个工位〕把工位连拍照位、工具一起删，
    // 可撤销；只剩一个工位时按钮灰掉、悬停说原因
    void removeStationButton() {
        const Project& project = m_pCtrl->doc()->project;
        QCOMPARE(project.listStations.size(), 2);  // 20261122 ZJH 上一个用例加了第二个工位
        const int nStation1 = project.listStations[0].nId;
        const int nStation2 = project.listStations[1].nId;
        auto* pTree = find<QTreeWidget>("shotTree");
        // 20261122 ZJH 先选第一个工位的拍照位，再点第二个工位那一行（不是拍照位那一行）
        m_pCtrl->selectShot(project.listStations[0].listShots[0].nId);
        QCoreApplication::processEvents();
        Q_EMIT pTree->itemClicked(pTree->topLevelItem(1), 0);
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->currentStation()->nId, nStation2);
        auto* pDelete = find<QAbstractButton>("btnDeleteStation");
        QVERIFY(pDelete && pDelete->isEnabled());
        QVERIFY2(pDelete->toolTip().contains(project.listStations[1].strName), qPrintable(pDelete->toolTip()));
        click("btnDeleteStation");
        QCOMPARE(m_pCtrl->doc()->project.listStations.size(), 1);
        QCOMPARE(m_pCtrl->currentStation()->nId, nStation1);  // 20261122 ZJH 退到剩下的工位
        QCOMPARE(pTree->topLevelItemCount(), 1);
        // 20261122 ZJH 只剩一个：灰掉，悬停说原因
        pDelete = find<QAbstractButton>("btnDeleteStation");
        QVERIFY(pDelete && !pDelete->isEnabled());
        QVERIFY2(pDelete->toolTip().contains(QStringLiteral("至少")), qPrintable(pDelete->toolTip()));
        // 20261122 ZJH 一次撤销：工位、拍照位都回来
        QVERIFY(m_pCtrl->undo());
        QCOMPARE(m_pCtrl->doc()->project.listStations.size(), 2);
        QCOMPARE(m_pCtrl->doc()->project.listStations[1].nId, nStation2);
        QCOMPARE(m_pCtrl->doc()->project.listStations[1].listShots.size(), 1);
        QCOMPARE(find<QTreeWidget>("shotTree")->topLevelItemCount(), 2);
        QVERIFY2(missingTips().isEmpty(), qPrintable(missingTips().join(',')));
    }

    // 20261119 ZJH ＋拍照位：加到选中拍照位的工位，拍照号接着排，钉图带过来；删拍照位可撤销，最后一个删不了
    void addAndRemoveShot() {
        const Station& station1 = m_pCtrl->doc()->project.listStations[0];
        const int nStation1 = station1.nId;
        const int nShot1 = station1.listShots[0].nId;
        m_pCtrl->selectShot(nShot1);
        QCoreApplication::processEvents();
        QVERIFY(m_pCtrl->pinned());
        QVERIFY(!find<QAbstractButton>("btnDeleteShot")->isEnabled());  // 20261119 ZJH 工位里只有一个
        click("btnAddShot");
        const Station* pStation = findStation(m_pCtrl->doc()->project, nStation1);
        QCOMPARE(pStation->listShots.size(), 2);
        const Shot& shotNew = pStation->listShots[1];
        QCOMPARE(shotNew.nNo, 2);
        QCOMPARE(shotNew.strName, QStringLiteral("拍照位2"));
        QCOMPARE(m_pCtrl->currentShotId(), shotNew.nId);
        QVERIFY(m_pCtrl->pinned());  // 20261119 ZJH 钉图照抄过来了
        QVERIFY(lastToast().contains(QStringLiteral("照抄")));
        QCOMPARE(find<QSpinBox>("shotNo")->value(), 2);
        // 20261119 ZJH 删掉新的：回到 1 个；撤销回来
        click("btnDeleteShot");
        QCOMPARE(findStation(m_pCtrl->doc()->project, nStation1)->listShots.size(), 1);
        QCOMPARE(m_pCtrl->currentShotId(), nShot1);
        QVERIFY(m_pCtrl->undo());
        QCOMPARE(findStation(m_pCtrl->doc()->project, nStation1)->listShots.size(), 2);
        QVERIFY(m_pCtrl->undo());  // 20261119 ZJH 再撤掉加拍照位，后面的用例只用一个
        QCOMPARE(findStation(m_pCtrl->doc()->project, nStation1)->listShots.size(), 1);
        m_pCtrl->selectShot(nShot1);
        QCoreApplication::processEvents();
        QVERIFY2(missingTips().isEmpty(), qPrintable(missingTips().join(',')));  // 20261119 ZJH 拍照位设置
    }

    // 20261119 ZJH 标定：填横向，纵向跟着一样；再改纵向两个各自记；提示说按毫米；改坏的不写进去
    void calibration() {
        m_pCtrl->selectShot(m_pCtrl->doc()->project.listStations[0].listShots[0].nId);
        QCoreApplication::processEvents();
        QVERIFY(find<QLabel>("calibHint")->text().contains(QStringLiteral("像素")));
        auto* pX = find<QDoubleSpinBox>("calibX");
        auto* pY = find<QDoubleSpinBox>("calibY");
        QVERIFY(pX && pY);
        pX->setValue(0.05);
        const Recipe& recipe = m_pCtrl->doc()->mapRecipes[m_pCtrl->currentRecipeNo()];
        QCOMPARE(recipe.dMmPerPxX, 0.05);
        QCOMPARE(recipe.dMmPerPxY, 0.05);  // 20261119 ZJH 另一个方向跟着
        QCOMPARE(pY->value(), 0.05);
        pY->setValue(0.04);
        QCOMPARE(m_pCtrl->doc()->mapRecipes[m_pCtrl->currentRecipeNo()].dMmPerPxX, 0.05);
        QCOMPARE(m_pCtrl->doc()->mapRecipes[m_pCtrl->currentRecipeNo()].dMmPerPxY, 0.04);
        QVERIFY(find<QLabel>("calibHint")->text().contains(QStringLiteral("毫米")));
        QString strErr;
        QVERIFY(!m_pCtrl->setCalib(-1, 0.04, strErr));
        QVERIFY(!strErr.isEmpty());
        QCOMPARE(m_pCtrl->doc()->mapRecipes[m_pCtrl->currentRecipeNo()].dMmPerPxX, 0.05);
        // 20261119 ZJH 清回未标定，后面的用例按像素
        QVERIFY(m_pCtrl->setCalib(0, 0, strErr));
        QCoreApplication::processEvents();
        QCOMPARE(pX->value(), 0.0);
    }

    // 20261119 ZJH 拍照位换相机：勾选第二台 → 两台；一台都不留被拒并改回勾；换了相机钉图作废
    void shotCameras() {
        m_pCtrl->selectShot(m_pCtrl->doc()->project.listStations[0].listShots[0].nId);
        QCoreApplication::processEvents();
        const int nCam1 = m_pCtrl->doc()->project.listCameras[0].nId;
        const int nCam2 = m_pCtrl->doc()->project.listCameras[1].nId;
        auto* pCheck1 = find<QCheckBox>(QStringLiteral("shotCam_%1").arg(nCam1));
        auto* pCheck2 = find<QCheckBox>(QStringLiteral("shotCam_%1").arg(nCam2));
        QVERIFY(pCheck1 && pCheck2);
        QVERIFY(pCheck1->isChecked());
        QVERIFY(!pCheck2->isChecked());
        QVERIFY(m_pCtrl->pinned());
        // 20261119 ZJH 一台都不留：被拒，勾改回去，提示说原因
        pCheck1->setChecked(false);
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->currentShot()->acquire.listCameraIds, QList<int>{nCam1});
        QVERIFY(find<QCheckBox>(QStringLiteral("shotCam_%1").arg(nCam1))->isChecked());
        QVERIFY2(lastToast().contains(QStringLiteral("至少要有一台相机")), qPrintable(lastToast()));
        QVERIFY(m_pCtrl->pinned());  // 20261119 ZJH 没换成，钉图照旧
        // 20261119 ZJH 加第二台：取图的相机变了，钉图作废
        find<QCheckBox>(QStringLiteral("shotCam_%1").arg(nCam2))->setChecked(true);
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->currentShot()->acquire.listCameraIds, (QList<int>{nCam1, nCam2}));
        QVERIFY(!m_pCtrl->pinned());
        // 20261119 ZJH 撤销：回到一台；重新抓一帧
        QVERIFY(m_pCtrl->undo());
        QCOMPARE(m_pCtrl->currentShot()->acquire.listCameraIds, QList<int>{nCam1});
        QString strErr;
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
    }

    // 20261119 ZJH 轮廓匹配搜索范围：缺省全图；去掉勾给一块范围，改数字生效；范围内照样找到；勾回去回全图
    void searchRange() {
        QString strErr;
        m_pCtrl->selectShot(m_pCtrl->doc()->project.listStations[0].listShots[0].nId);
        m_pCtrl->selectTool(m_pCtrl->currentShot()->listTools[0].nId);
        QVERIFY(m_pCtrl->addTool("shape", strErr));
        const int nShape = m_pCtrl->currentToolId();
        QVERIFY2(m_pCtrl->runAction(nShape, "fitbox", strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->runAction(nShape, "train", strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        auto* pWhole = find<QCheckBox>("searchWhole");
        QVERIFY(pWhole && pWhole->isChecked());
        // 20261120 ZJH 搜索范围不填数（用户 2026-11-20 定）：没有数字框
        QVERIFY(!find("search_w") && !find("search_x"));
        pWhole->setChecked(false);
        QCoreApplication::processEvents();
        const ParamSet limited = paramsOf(nShape);  // 20261119 ZJH 留一份，下面的指针才不悬空
        const JsonNode* pSearch = limited.value("search");
        QVERIFY(pSearch && pSearch->find("w")->toNumber() > 0 && pSearch->find("h")->toNumber() > 0);
        QVERIFY(m_pCtrl->toolRun(nShape) && m_pCtrl->toolRun(nShape)->result.ok());  // 20261119 ZJH 范围里照样找到
        // 20261120 ZJH 在图上画搜索区域：按〔绘制搜索区域〕，围着训练框拖一个大一圈的框
        const ParamSet paramsBox = paramsOf(nShape);
        const JsonNode* pBox = paramsBox.value("box");
        const QPointF ptC(pBox->find("x")->toNumber(), pBox->find("y")->toNumber());
        const QPointF ptHalf(pBox->find("w")->toNumber(), pBox->find("h")->toNumber());  // 20261120 ZJH 大一倍
        // 20261120 ZJH 搜索范围在基本页（用户 2026-11-20 定），不再单占一页
        QVERIFY(!find("pageSearch"));
        showTab("pageBasic");
        QVERIFY(find("searchWhole")->isVisible());
        click("btnDrawSearch");
        auto* pCanvas = find<ImageCanvas>("canvas");
        QCOMPARE(pCanvas->drawMode(), 2);
        const QPoint ptFrom = pCanvas->toWidget(ptC - ptHalf).toPoint();
        const QPoint ptTo = pCanvas->toWidget(ptC + ptHalf).toPoint();
        QTest::mousePress(pCanvas, Qt::LeftButton, {}, ptFrom);
        QTest::mouseMove(pCanvas, ptTo);
        QTest::mouseRelease(pCanvas, Qt::LeftButton, {}, ptTo);
        QCoreApplication::processEvents();
        const ParamSet drawn = paramsOf(nShape);
        QVERIFY2(std::abs(drawn.value("search")->find("w")->toNumber() - 2 * ptHalf.x()) < 4,
                 qPrintable(QString::number(drawn.value("search")->find("w")->toNumber())));
        QVERIFY(m_pCtrl->toolRun(nShape)->result.ok());
        showTab("pageBasic");
        // 20261119 ZJH 勾回全图
        find<QCheckBox>("searchWhole")->setChecked(true);
        QCoreApplication::processEvents();
        const ParamSet whole = paramsOf(nShape);
        QCOMPARE(whole.value("search")->find("w")->toNumber(), 0.0);
        QVERIFY2(missingTips().isEmpty(), qPrintable(missingTips().join(',')));
    }

    // 20261119 ZJH 删掉定位工具：跟随它的找圆换成图像坐标、留在图上原处、照样量得到；一次撤销两样都回来
    void removeLocatorKeepsBoxes() {
        QString strErr;
        const int nShape = toolOf("shape");
        QVERIFY(nShape > 0);
        m_pCtrl->selectTool(nShape);
        QVERIFY(m_pCtrl->addTool("circle", strErr));
        const int nCircle = m_pCtrl->currentToolId();
        QVERIFY2(m_pCtrl->runAction(nCircle, "snap", strErr), qPrintable(strErr));
        const ParamSet before = paramsOf(nCircle);
        QCOMPARE(before.text("frame"), QStringLiteral("tool:%1").arg(nShape));
        const std::optional<Pose2D> pose = m_pCtrl->toolRun(nShape)->result.pose;
        QVERIFY(pose);
        const PlacedPoint ptImage = toImage(pose, before.number("cx"), before.number("cy"));
        const double dDiameter = [&] {
            for (const ItemValue& item : m_pCtrl->toolRun(nCircle)->result.listItems) {
                if (item.strKey == QStringLiteral("diameter")) {
                    return item.dValue;
                }
            }
            return -1.0;
        }();
        QVERIFY(std::abs(dDiameter - 80) < 1.0);
        // 20261119 ZJH 删轮廓匹配
        m_pCtrl->selectTool(nShape);
        QVERIFY2(m_pCtrl->removeTool(strErr), qPrintable(strErr));
        QVERIFY(!findTool(m_pCtrl->doc()->project, nShape));
        const ParamSet after = paramsOf(nCircle);
        QCOMPARE(after.text("frame"), QStringLiteral("image"));
        QVERIFY2(std::abs(after.number("cx") - ptImage.dX) < 1e-6, qPrintable(QString::number(after.number("cx"))));
        QVERIFY(std::abs(after.number("cy") - ptImage.dY) < 1e-6);
        const ToolRun* pRun = m_pCtrl->toolRun(nCircle);
        QVERIFY2(pRun && pRun->result.ok(), pRun ? qPrintable(pRun->result.strReason) : "没跑");
        // 20261119 ZJH 一次撤销：轮廓匹配回来，找圆接着跟随它，局部坐标原样
        QVERIFY(m_pCtrl->undo());
        QVERIFY(findTool(m_pCtrl->doc()->project, nShape));
        const ParamSet undone = paramsOf(nCircle);
        QCOMPARE(undone.text("frame"), QStringLiteral("tool:%1").arg(nShape));
        QCOMPARE(undone.number("cx"), before.number("cx"));
        QCOMPARE(undone.number("cy"), before.number("cy"));
        QVERIFY(m_pCtrl->toolRun(nCircle)->result.ok());
    }

    // 20261122 ZJH 第二个轮廓匹配：全图找时不跟随；限定搜索范围后跟随前面的轮廓匹配（存它坐标系里的局部坐标，
    // 图上位置不动、右栏显示“跟随：…”），照样找到；勾回全图又不跟随；撤销回到跟随
    void secondShapeFollowsFirst() {
        QString strErr;
        const int nFirst = toolOf("shape");
        QVERIFY(nFirst > 0);
        m_pCtrl->selectTool(nFirst);
        QVERIFY(m_pCtrl->addTool("shape", strErr));
        const int nSecond = m_pCtrl->currentToolId();
        QVERIFY(nSecond != nFirst);
        QVERIFY2(m_pCtrl->runAction(nSecond, "fitbox", strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->runAction(nSecond, "train", strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        QCOMPARE(paramsOf(nSecond).text("frame", "image"), QStringLiteral("image"));  // 20261122 ZJH 全图找：不跟随
        QVERIFY(!find<QLabel>("followLabel")->isVisible());
        // 20261122 ZJH 去掉〔全图找〕：缺省范围按训练框给（图像坐标），提交后换到第一个的坐标系
        showTab("pageBasic");
        find<QCheckBox>("searchWhole")->setChecked(false);
        QCoreApplication::processEvents();
        const ParamSet limited = paramsOf(nSecond);
        QCOMPARE(limited.text("frame"), QStringLiteral("tool:%1").arg(nFirst));
        const std::optional<Pose2D> pose = m_pCtrl->toolRun(nFirst)->result.pose;
        QVERIFY(pose);
        const JsonNode* pSearch = limited.value("search");
        const JsonNode* pBox = limited.value("box");
        QVERIFY(pSearch && pBox);
        const QRectF rcPlaced = followedRect(pose, pSearch->find("x")->toNumber(), pSearch->find("y")->toNumber(),
                                             pSearch->find("w")->toNumber(), pSearch->find("h")->toNumber(),
                                             pSearch->find("a")->toNumber());
        // 20261122 ZJH 图上还是正的、中心在训练框中心附近（缺省范围是训练框放大一倍、夹在图里）
        QVERIFY2(rcPlaced.contains(QPointF(pBox->find("x")->toNumber(), pBox->find("y")->toNumber())),
                 qPrintable(QStringLiteral("%1,%2 %3x%4")
                                .arg(rcPlaced.x())
                                .arg(rcPlaced.y())
                                .arg(rcPlaced.width())
                                .arg(rcPlaced.height())));
        QVERIFY(std::abs(rcPlaced.width() - pSearch->find("w")->toNumber()) < 1e-6);
        QVERIFY(std::abs(pSearch->find("a")->toNumber() + pose->dAngleDeg) < 1e-6);
        QVERIFY(find<QLabel>("followLabel")->isVisible());
        QVERIFY2(find<QLabel>("followLabel")->text().contains(QStringLiteral("跟随")),
                 qPrintable(find<QLabel>("followLabel")->text()));
        const ToolRun* pRun = m_pCtrl->toolRun(nSecond);
        QVERIFY2(pRun && pRun->result.ok(), pRun ? qPrintable(pRun->result.strReason) : "没跑");
        // 20261122 ZJH 勾回全图：不跟随
        find<QCheckBox>("searchWhole")->setChecked(true);
        QCoreApplication::processEvents();
        QCOMPARE(paramsOf(nSecond).text("frame"), QStringLiteral("image"));
        QVERIFY(m_pCtrl->toolRun(nSecond)->result.ok());
        // 20261122 ZJH 撤销：回到限定范围、跟随第一个
        QVERIFY(m_pCtrl->undo());
        QCOMPARE(paramsOf(nSecond).text("frame"), QStringLiteral("tool:%1").arg(nFirst));
        // 20261122 ZJH 收尾：删掉第二个，后面的用例只认一个轮廓匹配；训练第二个时钉到了它的训练图，钉回第一个的
        m_pCtrl->selectTool(nSecond);
        QVERIFY2(m_pCtrl->removeTool(strErr), qPrintable(strErr));
        m_pCtrl->selectTool(nFirst);
        QCoreApplication::processEvents();
        click("btnTrainImage");
        QCOMPARE(m_pCtrl->trainViewTool(), nFirst);
    }

    // 20261123 ZJH 多模板：「模板几个」选多个才出「模板」那一行；加一个换到模板 2（没训练时整个工具报模板 2 没训练），
    // 训练后按顺序试；下拉换回模板 1；删掉一个；不出普通的“加一个模板”按钮；收尾全部撤销
    void shapeMultiModelRow() {
        QString strErr;
        const int nShape = toolOf("shape");
        QVERIFY(nShape > 0);
        m_pCtrl->selectTool(nShape);
        QCoreApplication::processEvents();
        showTab("pageBasic");
        const JsonNode storedBefore = paramsOf(nShape).stored();
        QVERIFY(!find<QWidget>("modelRow")->isVisible());
        QVERIFY(!m_pWindow->findChild<QPushButton*>("act_modelAdd"));
        QVERIFY2(m_pCtrl->setParam(nShape, "modelCount", JsonNode::string("multi"), strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        QVERIFY(find<QWidget>("modelRow")->isVisible());
        // 20261123 ZJH 这一行不撑出右栏、每个控件有悬停说明
        auto* pScroll = find<QScrollArea>("rightPanel");
        for (QWidget* pWidget : find<QWidget>("modelRow")->findChildren<QWidget*>()) {
            // 20261123 ZJH 下拉框收着的弹出列表不算
            if (!pWidget->isVisibleTo(pScroll)) {
                continue;
            }
            const int nRight = pWidget->mapTo(pScroll->viewport(), QPoint(pWidget->width(), 0)).x();
            QVERIFY2(nRight <= pScroll->viewport()->width() + 1,
                     qPrintable(QStringLiteral("%1 %2 右边 %3 宽 %4 视口 %5")
                                    .arg(pWidget->objectName(), pWidget->metaObject()->className())
                                    .arg(nRight)
                                    .arg(pWidget->width())
                                    .arg(pScroll->viewport()->width())));
        }
        QVERIFY2(missingTips().isEmpty(), qPrintable(missingTips().join(',')));
        QCOMPARE(find<QComboBox>("modelPick")->count(), 1);
        QVERIFY(!find<QPushButton>("btnModelDel")->isEnabled());
        // 20261123 ZJH 加一个：换到模板 2，没训练
        click("btnModelAdd");
        QCOMPARE(paramsOf(nShape).number("modelEdit"), 2.0);
        QCOMPARE(find<QComboBox>("modelPick")->count(), 2);
        QCOMPARE(find<QComboBox>("modelPick")->currentIndex(), 1);
        QVERIFY2(find<QLabel>("trainState")->text().contains(QStringLiteral("模板 2")),
                 qPrintable(find<QLabel>("trainState")->text()));
        const ToolRun* pRun = m_pCtrl->toolRun(nShape);
        QVERIFY(pRun && pRun->result.nStatus == tool_status::s_nNotTrained);
        QVERIFY2(pRun->result.strReason.contains(QStringLiteral("模板 2")), qPrintable(pRun->result.strReason));
        // 20261123 ZJH 训练模板 2：找得到，模板 1 先过关
        QVERIFY2(m_pCtrl->runAction(nShape, "train", strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        pRun = m_pCtrl->toolRun(nShape);
        QVERIFY2(pRun && pRun->result.ok(), pRun ? qPrintable(pRun->result.strReason) : "没跑");
        bool bModelItem = false;
        for (const ItemValue& item : pRun->result.listItems) {
            bModelItem = bModelItem || (item.strKey == QStringLiteral("model") && item.dValue == 1.0);
        }
        QVERIFY(bModelItem);
        // 20261123 ZJH 下拉换回模板 1
        Q_EMIT find<QComboBox>("modelPick")->activated(0);
        QCoreApplication::processEvents();
        QCOMPARE(paramsOf(nShape).number("modelEdit"), 1.0);
        QCOMPARE(find<QComboBox>("modelPick")->currentIndex(), 0);
        QVERIFY(find<QPushButton>("btnModelDel")->isEnabled());
        // 20261123 ZJH 删掉模板 1：剩原来的模板 2（现在是 1 号）
        click("btnModelDel");
        QCOMPARE(find<QComboBox>("modelPick")->count(), 1);
        QVERIFY(m_pCtrl->toolRun(nShape)->result.ok());
        // 20261123 ZJH 收尾：撤销到改「模板几个」之前
        for (int i = 0; i < 5; ++i) {
            QVERIFY(m_pCtrl->undo());
        }
        QCoreApplication::processEvents();
        QVERIFY(paramsOf(nShape).stored() == storedBefore);
        QVERIFY(!find<QWidget>("modelRow")->isVisible());
        click("btnTrainImage");
    }

    // 20261122 ZJH 测距：两把卡尺后面加测距，下拉里只列排在它前面的卡尺（序号和名字同工具列表），选好就量；
    // 没选时状态说“还没选”；收尾全部撤销
    void distanceTool() {
        QString strErr;
        const int nShape = toolOf("shape");
        QVERIFY(nShape > 0);
        const int nUndoBefore =
            static_cast<int>(m_pCtrl->currentShot()->listTools.size());  // 20261122 ZJH 收尾撤到这么多个
        m_pCtrl->selectTool(nShape);
        QVERIFY(m_pCtrl->addTool("caliper", strErr));
        const int nCal1 = m_pCtrl->currentToolId();
        QVERIFY2(m_pCtrl->runAction(nCal1, "autopair", strErr), qPrintable(strErr));
        QVERIFY(m_pCtrl->addTool("caliper", strErr));
        const int nCal2 = m_pCtrl->currentToolId();
        QVERIFY2(m_pCtrl->runAction(nCal2, "autopair", strErr), qPrintable(strErr));
        QVERIFY(m_pCtrl->addTool("distance", strErr));
        const int nDist = m_pCtrl->currentToolId();
        QCoreApplication::processEvents();
        // 20261122 ZJH 没选：明确报
        QVERIFY(m_pCtrl->toolRun(nDist) && !m_pCtrl->toolRun(nDist)->result.ok());
        QVERIFY2(m_pCtrl->toolRun(nDist)->result.strReason.contains(QStringLiteral("还没选")),
                 qPrintable(m_pCtrl->toolRun(nDist)->result.strReason));
        auto* pA = find<QComboBox>("param_caliperA");
        auto* pB = find<QComboBox>("param_caliperB");
        QVERIFY(pA && pB);
        QCOMPARE(pA->count(), 3);  // 20261122 ZJH “选一个”加两把卡尺；轮廓匹配、图像源不列
        const int nIndex1 = pA->findData(QStringLiteral("tool:%1").arg(nCal1));
        const int nIndex2 = pB->findData(QStringLiteral("tool:%1").arg(nCal2));
        QVERIFY(nIndex1 > 0 && nIndex2 > 0);
        QVERIFY2(pA->itemText(nIndex1).contains(QStringLiteral("卡尺")), qPrintable(pA->itemText(nIndex1)));
        pA->setCurrentIndex(nIndex1);
        Q_EMIT pA->activated(nIndex1);
        QCoreApplication::processEvents();
        pB = find<QComboBox>("param_caliperB");
        pB->setCurrentIndex(nIndex2);
        Q_EMIT pB->activated(nIndex2);
        QCoreApplication::processEvents();
        QCOMPARE(paramsOf(nDist).text("caliperA"), QStringLiteral("tool:%1").arg(nCal1));
        QCOMPARE(paramsOf(nDist).text("caliperB"), QStringLiteral("tool:%1").arg(nCal2));
        const ToolRun* pRun = m_pCtrl->toolRun(nDist);
        QVERIFY2(pRun && pRun->result.ok(), pRun ? qPrintable(pRun->result.strReason) : "没跑");
        QVERIFY(!pRun->result.listItems.isEmpty());
        QCOMPARE(find<QComboBox>("param_caliperA")->currentIndex(), nIndex1);  // 20261122 ZJH 刷新后还显示选的那把
        QVERIFY2(missingTips().isEmpty(), qPrintable(missingTips().join(',')));
        // 20261122 ZJH 收尾：撤到加卡尺之前
        while (static_cast<int>(m_pCtrl->currentShot()->listTools.size()) > nUndoBefore) {
            QVERIFY(m_pCtrl->undo());
        }
    }

    // 20261122 ZJH 卡尺能在图上拖宽（用户 2026-11-22：卡尺拉不宽，取点数一多都挤在一起）：长边中间的圆点往外拖，
    // 宽度跟着变、中心和方向不动；一次拖动一步撤销
    void caliperWidthHandle() {
        QString strErr;
        const int nShape = toolOf("shape");
        QVERIFY(nShape > 0);
        m_pCtrl->selectTool(nShape);
        QVERIFY(m_pCtrl->addTool("caliper", strErr));
        const int nCal = m_pCtrl->currentToolId();
        QVERIFY2(m_pCtrl->runAction(nCal, "autopair", strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        // 20261122 ZJH 宽度只在图上拖（用户 2026-11-22 定：宽度不手输），右栏没有宽度格；取点数、忽略点数有
        QVERIFY(!find("param_width"));
        QVERIFY(find("param_pointCount") && find("param_ignoreCount"));
        auto* pCanvas = find<ImageCanvas>("canvas");
        const EditShape shape = pCanvas->editShape();
        QCOMPARE(shape.eKind, EditShape::Kind::RotRect);
        // 20261122 ZJH 缺省宽度 10 很窄：宽度圆点照样有（离中心挪开一点，不和挪整把抢）
        const QPointF ptHandle = pCanvas->sideHandleWidget();
        const QPointF ptCenterW = pCanvas->toWidget(shape.ptCenter);
        const QPointF ptOut = (ptHandle - ptCenterW) / QLineF(ptCenterW, ptHandle).length();  // 20261122 ZJH 往外的方向
        const QPoint ptFrom = ptHandle.toPoint();
        const QPoint ptTo = (ptHandle + ptOut * 40).toPoint();
        const double dCenterX = paramsOf(nCal).number("x");
        QTest::mousePress(pCanvas, Qt::LeftButton, {}, ptFrom);
        QTest::mouseMove(pCanvas, ptTo);
        QTest::mouseRelease(pCanvas, Qt::LeftButton, {}, ptTo);
        QCoreApplication::processEvents();
        // 20261122 ZJH 宽度 = 松手处到中线距离的两倍
        const double dRad = shape.dAngleDeg * M_PI / 180.0;
        const QPointF ptN(std::sin(dRad), std::cos(dRad));  // 20261122 ZJH 卡尺横向（和 MeasureTools 的 normalOf 一致）
        const double dWant = 2 * std::abs(QPointF::dotProduct(pCanvas->toImage(ptTo) - shape.ptCenter, ptN));
        const double dWidth = paramsOf(nCal).number("width");
        QVERIFY2(dWidth > 10 &&
                     std::abs(dWidth - dWant) <
                         2 + 2 / std::max(0.01, QLineF(pCanvas->toWidget({0, 0}), pCanvas->toWidget({1, 0})).length()),
                 qPrintable(QStringLiteral("%1 %2").arg(dWidth).arg(dWant)));
        QCOMPARE(paramsOf(nCal).number("x"), dCenterX);  // 20261122 ZJH 中心没动
        // 20261122 ZJH 收尾：撤到加卡尺之前
        while (findTool(m_pCtrl->doc()->project, nCal)) {
            QVERIFY(m_pCtrl->undo());
        }
    }

    // 20261130 ZJH 找圆在图上是卡尺扇形（用户 2026-11-30：别家的卡尺找圆看得见一把把卡尺、能拖出一段弧）：
    // 卡尺数、卡尺宽度跟着右栏的数；弧的终点、起点圆点能拖，拖完写进「起始角」「弧长」，一次拖动一步撤销；
    // 只有一段弧时内外半径的圆点在弧的正中；终点拖回起点旁边就合成整圈
    void circleCaliperFan() {
        QString strErr;
        const int nShape = toolOf("shape");
        QVERIFY(nShape > 0);
        m_pCtrl->selectTool(nShape);
        QVERIFY2(m_pCtrl->addTool("circle", strErr), qPrintable(strErr));
        const int nCircle = m_pCtrl->currentToolId();
        QCoreApplication::processEvents();
        auto* pCanvas = find<ImageCanvas>("canvas");
        EditShape shape = pCanvas->editShape();
        QCOMPARE(shape.eKind, EditShape::Kind::Annulus);
        QCOMPARE(shape.nCalipers, 36);
        QCOMPARE(shape.dCaliperWidth, 2.0);
        QCOMPARE(shape.dArcStartDeg, 0.0);
        QCOMPARE(shape.dArcSpanDeg, 360.0);
        // 20261130 ZJH 内外半径、起始角、弧长只在图上拖（用户 2026-11-30 定），右栏没有这四个数字框；卡尺数、卡尺宽度有
        for (const char* pName : {"param_rIn", "param_rOut", "param_arcStart", "param_arcSpan"}) {
            QVERIFY2(!find(pName), pName);
        }
        QVERIFY(find("param_calipers") && find("param_width"));
        // 20261130 ZJH 「取哪条边」没有“最强”了（用户 2026-11-30 定）：三项，缺省“最成圆的”，「成圆容差」露着；
        // 老方案里存着“最强”的，界面上显示成“最成圆的”，工具也按它算
        auto* pSelect = find<QComboBox>("param_edgeSelect");
        QVERIFY(pSelect);
        QCOMPARE(pSelect->count(), 3);
        QCOMPARE(pSelect->findData(QStringLiteral("strongest")), -1);
        QCOMPARE(pSelect->currentData().toString(), QStringLiteral("consensus"));
        QVERIFY2(
            m_pCtrl->setParams(nCircle, {{QStringLiteral("edgeSelect"), JsonNode::string(QStringLiteral("strongest"))}},
                               QStringLiteral("老方案的值"), strErr, QString()),
            qPrintable(strErr));
        QCoreApplication::processEvents();
        pSelect = find<QComboBox>("param_edgeSelect");
        QCOMPARE(pSelect->currentData().toString(), QStringLiteral("consensus"));
        QVERIFY(find("param_consensusTol") && find("param_consensusTol")->isVisibleTo(m_pWindow.get()));
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        pCanvas = find<ImageCanvas>("canvas");
        // 20261130 ZJH 从一个窗口位置拖到另一个
        const auto drag = [&](const QPointF& ptFrom, const QPointF& ptTo) {
            QTest::mousePress(pCanvas, Qt::LeftButton, {}, ptFrom.toPoint());
            QTest::mouseMove(pCanvas, ptTo.toPoint());
            QTest::mouseRelease(pCanvas, Qt::LeftButton, {}, ptTo.toPoint());
            QCoreApplication::processEvents();
        };
        // 20261130 ZJH 外圈上几度方向的窗口位置（0° 朝右，逆时针为正，窗口 y 向下）
        const auto onOuter = [&](double dDeg) {
            const EditShape now = pCanvas->editShape();
            const double dR =
                QLineF(pCanvas->toWidget(now.ptCenter), pCanvas->toWidget(now.ptCenter + QPointF(now.dROut, 0)))
                    .length();
            const double dRad = dDeg * M_PI / 180.0;
            return pCanvas->toWidget(now.ptCenter) + QPointF(std::cos(dRad), -std::sin(dRad)) * dR;
        };
        // 20261130 ZJH 设了 GW_UI_SHOTS=<目录> 时把画面存下来，方便人看扇形画成什么样
        const auto shot = [&](const QString& strName) {
            if (const QString strDir = qEnvironmentVariable("GW_UI_SHOTS"); !strDir.isEmpty()) {
                QDir().mkpath(strDir);
                pCanvas->grab().save(QDir(strDir).filePath(strName));
            }
        };
        shot(QStringLiteral("circle_fan_full.png"));
        // 20261130 ZJH 整圈时起点、终点圆点错开，两个都点得到
        QVERIFY(QLineF(pCanvas->arcHandleWidget(false), pCanvas->arcHandleWidget(true)).length() > 16);
        // 20261130 ZJH 终点拖到正下方（270°）：起始角不动，弧长 270
        drag(pCanvas->arcHandleWidget(true), onOuter(270));
        QCOMPARE(paramsOf(nCircle).number("arcStart"), 0.0);
        QVERIFY2(std::abs(paramsOf(nCircle).number("arcSpan") - 270) <= 2.5,
                 qPrintable(QString::number(paramsOf(nCircle).number("arcSpan"))));
        // 20261130 ZJH 一次拖动一步：撤一步回到整圈，重做又是 270
        QVERIFY(m_pCtrl->undo());
        QCOMPARE(paramsOf(nCircle).number("arcSpan"), 360.0);
        QVERIFY(m_pCtrl->redo());
        QCoreApplication::processEvents();
        QVERIFY(std::abs(paramsOf(nCircle).number("arcSpan") - 270) <= 2.5);
        // 20261130 ZJH 起点拖到正左（180°）：终点不动，起始角 180、弧长 90
        drag(pCanvas->arcHandleWidget(false), onOuter(180));
        QVERIFY2(std::abs(paramsOf(nCircle).number("arcStart") - 180) <= 2.5,
                 qPrintable(QString::number(paramsOf(nCircle).number("arcStart"))));
        QVERIFY2(std::abs(paramsOf(nCircle).number("arcSpan") - 90) <= 4,
                 qPrintable(QString::number(paramsOf(nCircle).number("arcSpan"))));
        shape = pCanvas->editShape();
        QVERIFY(std::abs(shape.dArcStartDeg - paramsOf(nCircle).number("arcStart")) < 1e-9);
        QVERIFY(std::abs(shape.dArcSpanDeg - paramsOf(nCircle).number("arcSpan")) < 1e-9);
        shot(QStringLiteral("circle_fan_arc.png"));
        // 20261130 ZJH 拖完找圆照新的弧重跑过
        const ToolRun* pRun = m_pCtrl->toolRun(nCircle);
        QVERIFY(pRun);
        // 20261130 ZJH 终点圆点往外拖开 30 个窗口像素（用户 2026-11-30：拖两端要能调圆弧大小）：圆弧的大小、位置跟着变，
        // 起点和弧正中那个点（都在外圈上）不动，卡尺长度（内外圈差多少）不变；一步撤销回去
        {
            const EditShape before = pCanvas->editShape();
            const auto outerAt = [](const EditShape& fan, double dDeg) {
                const double dRad = dDeg * M_PI / 180.0;
                return fan.ptCenter + QPointF(std::cos(dRad), -std::sin(dRad)) * fan.dROut;
            };
            const QPointF ptStart = outerAt(before, before.dArcStartDeg);
            const QPointF ptMid = outerAt(before, before.dArcStartDeg + before.dArcSpanDeg / 2);
            const QPointF ptEndW = pCanvas->arcHandleWidget(true);
            const QPointF ptCenterW = pCanvas->toWidget(before.ptCenter);
            drag(ptEndW, ptEndW + (ptEndW - ptCenterW) / QLineF(ptCenterW, ptEndW).length() * 30);
            const EditShape after = pCanvas->editShape();
            QVERIFY2(QLineF(after.ptCenter, before.ptCenter).length() > 1 && std::abs(after.dROut - before.dROut) > 1,
                     qPrintable(QStringLiteral("%1 %2").arg(after.dROut).arg(before.dROut)));
            QVERIFY2(std::abs(QLineF(after.ptCenter, ptStart).length() - after.dROut) < 0.5,
                     qPrintable(QString::number(QLineF(after.ptCenter, ptStart).length() - after.dROut)));
            QVERIFY2(std::abs(QLineF(after.ptCenter, ptMid).length() - after.dROut) < 0.5,
                     qPrintable(QString::number(QLineF(after.ptCenter, ptMid).length() - after.dROut)));
            QVERIFY(std::abs((after.dROut - after.dRIn) - (before.dROut - before.dRIn)) < 1e-6);
            QVERIFY(std::abs(paramsOf(nCircle).number("rOut") - after.dROut) < 1e-6);
            shot(QStringLiteral("circle_fan_reshaped.png"));
            QVERIFY(m_pCtrl->undo());
            QCoreApplication::processEvents();
            QVERIFY(std::abs(paramsOf(nCircle).number("rOut") - before.dROut) < 1e-9);
            QVERIFY(std::abs(pCanvas->editShape().dArcSpanDeg - before.dArcSpanDeg) < 1e-9);
        }
        // 20261130 ZJH 只有一段弧：外半径的圆点在弧正中，往外拖 12 个窗口像素，外半径跟着变大、弧不动
        const double dMidDeg = shape.dArcStartDeg + shape.dArcSpanDeg / 2;
        const double dMidRad = dMidDeg * M_PI / 180.0;
        const double dROutBefore = paramsOf(nCircle).number("rOut");
        const double dStartBefore = paramsOf(nCircle).number("arcStart");
        drag(onOuter(dMidDeg), onOuter(dMidDeg) + QPointF(std::cos(dMidRad), -std::sin(dMidRad)) * 12);
        QVERIFY2(paramsOf(nCircle).number("rOut") > dROutBefore + 3,
                 qPrintable(QString::number(paramsOf(nCircle).number("rOut"))));
        QCOMPARE(paramsOf(nCircle).number("arcStart"), dStartBefore);
        // 20261130 ZJH 撤销一步：外半径回去
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        QCOMPARE(paramsOf(nCircle).number("rOut"), dROutBefore);
        // 20261130 ZJH 右栏改卡尺数、卡尺宽度：图上的扇形跟着变
        QVERIFY2(m_pCtrl->setParams(nCircle,
                                    {{QStringLiteral("calipers"), JsonNode::number(12)},
                                     {QStringLiteral("width"), JsonNode::number(9)}},
                                    QStringLiteral("改卡尺"), strErr, QString()),
                 qPrintable(strErr));
        QCoreApplication::processEvents();
        QCOMPARE(pCanvas->editShape().nCalipers, 12);
        QCOMPARE(pCanvas->editShape().dCaliperWidth, 9.0);
        // 20261130 ZJH 终点拖回起点旁边（差 2°）：合成整圈
        drag(pCanvas->arcHandleWidget(true), onOuter(pCanvas->editShape().dArcStartDeg - 2));
        QCOMPARE(paramsOf(nCircle).number("arcSpan"), 360.0);
        QVERIFY2(missingTips().isEmpty(), qPrintable(missingTips().join(',')));
        // 20261130 ZJH 收尾：撤到加找圆之前
        while (findTool(m_pCtrl->doc()->project, nCircle)) {
            QVERIFY(m_pCtrl->undo());
        }
        // 20261130 ZJH 现场图上看卡尺扇形：GW_CIRCLE_REAL_IMAGE 给图，GW_UI_SHOT_FAN 给 tst_halcon_tools 的
        // circleRealImage 写出来的那个目录（GW_CIRCLE_REAL_DUMP），每个文本文件另开一块画布照着画一张、存到 GW_UI_SHOTS
        const QString strFanDir = qEnvironmentVariable("GW_UI_SHOT_FAN");
        const QString strShotDir = qEnvironmentVariable("GW_UI_SHOTS");
        if (!strFanDir.isEmpty() && !strShotDir.isEmpty()) {
            const Image imgReal = readImageFile(qEnvironmentVariable("GW_CIRCLE_REAL_IMAGE"), strErr);
            QVERIFY2(strErr.isEmpty(), qPrintable(strErr));
            QDir().mkpath(strShotDir);
            for (const QFileInfo& info : QDir(strFanDir).entryInfoList({QStringLiteral("ring*.txt")}, QDir::Files)) {
                QFile file(info.filePath());
                QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
                EditShape fan;
                QList<Graphic> listGraphics;
                while (!file.atEnd()) {
                    const QStringList listParts =
                        QString::fromUtf8(file.readLine()).trimmed().split(QLatin1Char(' '), Qt::SkipEmptyParts);
                    if (listParts.size() == 9 && listParts[0] == QStringLiteral("ring")) {
                        fan.eKind = EditShape::Kind::Annulus;
                        fan.ptCenter = QPointF(listParts[1].toDouble(), listParts[2].toDouble());
                        fan.dRIn = listParts[3].toDouble();
                        fan.dROut = listParts[4].toDouble();
                        fan.dArcStartDeg = listParts[5].toDouble();
                        fan.dArcSpanDeg = listParts[6].toDouble();
                        fan.nCalipers = listParts[7].toInt();
                        fan.dCaliperWidth = listParts[8].toDouble();
                    } else if (listParts.size() == 4) {
                        Graphic graphic;
                        graphic.eKind =
                            listParts[0] == QStringLiteral("circle") ? Graphic::Kind::Circle : Graphic::Kind::Cross;
                        graphic.pt1 = QPointF(listParts[1].toDouble(), listParts[2].toDouble());
                        graphic.dRadius = listParts[3].toDouble();
                        listGraphics.append(graphic);
                    }
                }
                ImageCanvas canvas;
                canvas.resize(1000, 840);
                canvas.setImage(imgReal);
                canvas.setEditShape(fan);
                canvas.setGraphics(listGraphics);
                canvas.show();
                QVERIFY(QTest::qWaitForWindowExposed(&canvas));
                canvas.grab().save(QDir(strShotDir).filePath(info.completeBaseName() + QStringLiteral(".png")));
            }
        }
    }

    // 20261126 ZJH 找线右栏：「成线容差」只在「取哪条边」选了“最成线的”时出现（待确认 353）；
    // 缺省“最强”时藏着，选了存的是 consensus，换成别的取法、撤销后又藏起来；
    // 管它的那一行藏着时它也藏（两条边模式下「成线容差」不露，一条线模式下内边的「亮到几成」不露）
    void lineConsensusTolRow() {
        QString strErr;
        const int nShape = toolOf("shape");
        QVERIFY(nShape > 0);
        m_pCtrl->selectTool(nShape);
        QVERIFY2(m_pCtrl->addTool("line", strErr), qPrintable(strErr));
        const int nLine = m_pCtrl->currentToolId();
        QCoreApplication::processEvents();
        // 20261126 ZJH 下面连着改三次「取哪条边」要并成一步再撤：合并窗口放宽，机器忙时也不超（原来 300 ms，
        // 前慢后快时后两次单独并成一步，撤一步回到“最成线的”，用例会偶发不过）
        m_pCtrl->session().setMergeWindowMs(3000);
        const auto restoreWindow = qScopeGuard([this] { m_pCtrl->session().setMergeWindowMs(300); });
        // 20261126 ZJH 「取哪条边」在基本页，四个选项，最后一个是“最成线的”，缺省“最强”
        auto* pSelect = find<QComboBox>("param_edgeSelect");
        QVERIFY(pSelect && pSelect->isVisible());
        QCOMPARE(pSelect->count(), 4);
        QCOMPARE(pSelect->currentText(), QStringLiteral("最强"));
        const int nConsensus = pSelect->findData("consensus");
        QCOMPARE(nConsensus, 3);
        QCOMPARE(pSelect->itemText(nConsensus), QStringLiteral("最成线的"));
        // 20261126 ZJH 缺省时「成线容差」那一行有但看不见
        QVERIFY(find("row_consensusTol") && !find("row_consensusTol")->isVisible());
        // 20261126 ZJH 选“最成线的”：行出现，格子里是缺省 3.5，带悬停说明
        pSelect->setCurrentIndex(nConsensus);
        Q_EMIT pSelect->activated(nConsensus);
        QCoreApplication::processEvents();
        QCOMPARE(paramsOf(nLine).text("edgeSelect"), QStringLiteral("consensus"));
        QVERIFY(find("row_consensusTol")->isVisible() && find("row_consensusTol")->isEnabled());
        auto* pTol = find<QDoubleSpinBox>("param_consensusTol");
        QVERIFY(pTol && pTol->isVisible());
        QCOMPARE(pTol->value(), 3.5);
        QVERIFY2(pTol->toolTip().contains(QStringLiteral("最成线的")), qPrintable(pTol->toolTip()));
        // 20261126 ZJH 换成“第一条”：行又藏起来
        pSelect = find<QComboBox>("param_edgeSelect");
        pSelect->setCurrentIndex(1);
        Q_EMIT pSelect->activated(1);
        QCoreApplication::processEvents();
        QCOMPARE(paramsOf(nLine).text("edgeSelect"), QStringLiteral("first"));
        QVERIFY(!find("row_consensusTol")->isVisible());
        // 20261126 ZJH 再选回“最成线的”：行又出现
        pSelect->setCurrentIndex(nConsensus);
        Q_EMIT pSelect->activated(nConsensus);
        QCoreApplication::processEvents();
        QVERIFY(find("row_consensusTol")->isVisible());
        // 20261126 ZJH 撤一步：行跟着藏起来（连着改同一项在合并窗口内算一步，撤回缺省）
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        QCOMPARE(paramsOf(nLine).text("edgeSelect"), QStringLiteral("strongest"));
        QVERIFY(!find("row_consensusTol")->isVisible());
        // 20261126 ZJH 再选上“最成线的”，看和「量什么」连着的那几行
        pSelect = find<QComboBox>("param_edgeSelect");
        pSelect->setCurrentIndex(nConsensus);
        Q_EMIT pSelect->activated(nConsensus);
        QCoreApplication::processEvents();
        QVERIFY(find("row_consensusTol")->isVisible());
        // 20261126 ZJH 一条线模式下内边的「亮到几成」不露出来（管它的「内边取哪条」藏着，它跟着藏）
        QVERIFY(find("row_innerSelect") && !find("row_innerSelect")->isVisible());
        QVERIFY(find("row_innerLevel") && !find("row_innerLevel")->isVisible());
        // 20261126 ZJH 切到两条边：「取哪条边」藏了，「成线容差」跟着藏（存的还是“最成线的”，但这个模式用不上）；
        // 内边那两行出现。切回一条线又反过来
        auto* pMeasure = find<QComboBox>("param_measure");
        QVERIFY(pMeasure && pMeasure->findData("gap") >= 0 && pMeasure->findData("line") >= 0);
        for (const bool bGap : {true, false}) {
            pMeasure = find<QComboBox>("param_measure");
            const int nIndex = pMeasure->findData(bGap ? "gap" : "line");
            pMeasure->setCurrentIndex(nIndex);
            Q_EMIT pMeasure->activated(nIndex);
            QCoreApplication::processEvents();
            QCOMPARE(paramsOf(nLine).text("measure"), QLatin1String(bGap ? "gap" : "line"));
            QCOMPARE(paramsOf(nLine).text("edgeSelect"), QStringLiteral("consensus"));
            QCOMPARE(find("row_edgeSelect")->isVisible(), !bGap);
            QCOMPARE(find("row_consensusTol")->isVisible(), !bGap);
            QCOMPARE(find("row_innerSelect")->isVisible(), bGap);
            QCOMPARE(find("row_innerLevel")->isVisible(), bGap);
        }
        // 20261126 ZJH 收尾：撤到加找线之前
        while (findTool(m_pCtrl->doc()->project, nLine)) {
            QVERIFY(m_pCtrl->undo());
        }
    }

    // 20261120 ZJH 轮廓匹配右栏：训练状态、定位点的数字（训练框只在图上拖）、放到中心、更多参数（选项显示现场叫法）、
    // 画笔掩模（在图上拖着画，一下一步撤销，画了要重新训练）
    void shapePanel() {
        const int nShape = toolOf("shape");
        QVERIFY(nShape > 0);
        m_pCtrl->selectTool(nShape);
        QCoreApplication::processEvents();
        const QString strRecipe = m_pCtrl->doc()->mapRecipes.value(m_pCtrl->currentRecipeNo()).strName;
        QCOMPARE(find<QLabel>("trainState")->text(), QStringLiteral("已训练 · %1").arg(strRecipe));
        // 20261120 ZJH 训练框只在图上拖，右栏没有数字框（用户 2026-11-20 定）
        QVERIFY(!find("box_w"));
        // 20261120 ZJH 放到中心：定位点 = 训练框中心
        find<QDoubleSpinBox>("origin_x")->setValue(find<QDoubleSpinBox>("origin_x")->value() + 30);
        QCoreApplication::processEvents();
        click("btnOriginCenter");
        const ParamSet centered = paramsOf(nShape);
        QCOMPARE(centered.value("origin")->find("x")->toNumber(), centered.value("box")->find("x")->toNumber());
        QCOMPARE(centered.value("origin")->find("y")->toNumber(), centered.value("box")->find("y")->toNumber());
        QVERIFY(find("toolStatus") != nullptr);
        // 20261120 ZJH 更多参数在自己那一页：缺省停在基本页；切过去后选项显示现场叫法，选了存的是值，
        // 改了训练参数要重新训练；状态、标题在页签上方，哪一页都看得见
        QVERIFY(!find("moreParams")->isVisible());
        showTab("moreParams");
        QVERIFY(find("moreParams")->isVisible() && find("toolStatus")->isVisible() && find("btnDelete")->isVisible());
        showTab("pageBasic");
        // 20261120 ZJH 模板匹配按现场问题问（靠什么认、大小会变吗、黑白会反吗、模板几个），都在基本页
        auto* pPolarity = find<QComboBox>("param_polarity");
        QVERIFY(pPolarity && pPolarity->isVisible());
        QCOMPARE(pPolarity->currentText(), QStringLiteral("不会"));
        pPolarity->setCurrentIndex(1);
        Q_EMIT pPolarity->activated(1);
        QCoreApplication::processEvents();
        QCOMPARE(paramsOf(nShape).text("polarity"), QStringLiteral("ignore_global_polarity"));
        QVERIFY2(find<QLabel>("trainState")->text().contains(QStringLiteral("改了「黑白会反吗」")),
                 qPrintable(find<QLabel>("trainState")->text()));
        auto* pMethod = find<QComboBox>("param_method");
        QCOMPARE(pMethod->itemText(1), QStringLiteral("明暗图案"));
        // 20261120 ZJH 后面版本才做的选项：显示但标灰
        const auto* pModel = qobject_cast<const QStandardItemModel*>(pMethod->model());
        QVERIFY(pModel && !pModel->item(pMethod->findData("descriptor"))->isEnabled());
        QVERIFY(find("param_modelCount") && find("param_scaleMode")->isVisible());
        // 20261120 ZJH 缩放和形变分开列（用户 2026-11-20 定），都在基本页：缩放自己一个选项，里面没有“变形”；
        // 「缩放范围」一直列着，不缩放时标灰；同比时能填；横竖各自时换成两格。「允许形变」是另外一行
        auto* pScale = find<QComboBox>("param_scaleMode");
        // 20261120 ZJH 缺省是“自动”（找到的件不够像时软件自己量大小）
        QCOMPARE(pScale->currentText(), QStringLiteral("自动"));
        QCOMPARE(pScale->itemText(2), QStringLiteral("同比缩放"));
        QCOMPARE(pScale->findData("deformable"), -1);
        QVERIFY(find("row_deformPct")->isVisible() && find("row_deformPct")->isEnabled());
        QVERIFY(find("row_scalePct")->isVisible() && !find("row_scalePct")->isEnabled() &&
                !find("row_scaleRowPct")->isVisible());
        pScale->setCurrentIndex(2);
        Q_EMIT pScale->activated(2);
        QCoreApplication::processEvents();
        QVERIFY(find("row_scalePct")->isVisible() && find("row_scalePct")->isEnabled() &&
                !find("row_scaleRowPct")->isVisible());
        pScale->setCurrentIndex(3);
        Q_EMIT pScale->activated(3);
        QCoreApplication::processEvents();
        QVERIFY(!find("row_scalePct")->isVisible() && find("row_scaleRowPct")->isVisible() &&
                find("row_scaleColPct")->isVisible());
        QVERIFY(m_pCtrl->undo() && m_pCtrl->undo());
        QCoreApplication::processEvents();
        QVERIFY(find("row_scalePct")->isVisible() && !find("row_scalePct")->isEnabled());
        // 20261120 ZJH 靠“明暗图案”认时，“大小也会变”“局部会反”标灰；换回“轮廓”又能选
        {
            QString strErr;
            QVERIFY(m_pCtrl->setParam(nShape, "method", JsonNode::string("ncc"), strErr));
            QCoreApplication::processEvents();
            const auto* pScaleModel = qobject_cast<const QStandardItemModel*>(pScale->model());
            const auto* pPolModel = qobject_cast<const QStandardItemModel*>(find<QComboBox>("param_polarity")->model());
            QVERIFY(!pScaleModel->item(pScale->findData("iso"))->isEnabled());
            QVERIFY(
                !pPolModel->item(find<QComboBox>("param_polarity")->findData("ignore_local_polarity"))->isEnabled());
            QVERIFY(m_pCtrl->undo());
            QCoreApplication::processEvents();
            QVERIFY(pScaleModel->item(pScale->findData("iso"))->isEnabled());
        }
        // 20261120 ZJH 自动调参（基本页，缺省勾上）：勾着时金字塔层数、对比度这些整行标灰；去掉勾就能改，撤销回来又标灰
        {
            showTab("pageBasic");
            auto* pAuto = find<QCheckBox>("param_autoTune");
            QVERIFY(pAuto && pAuto->isVisible() && pAuto->isChecked());
            // 20261120 ZJH 自动调参是所有调参项都自动（用户 2026-11-20 定）：基本页的最低分数、最低灰度相似度、灰度精修
            // 也标灰，行名后面写着“自动”；件会怎么样的（找几个、角度范围、允许形变）照旧能填
            for (const char* pKey : {"row_minScore", "row_minCorr", "row_refine"}) {
                QVERIFY2(!find(pKey)->isEnabled(), pKey);
                QVERIFY2(find(pKey)->findChild<QLabel*>("rowLabel")->text().endsWith(QStringLiteral("（自动）")), pKey);
            }
            for (const char* pKey : {"row_count", "row_angleRange", "row_deformPct", "row_polarity"}) {
                QVERIFY2(find(pKey)->isEnabled(), pKey);
            }
            showTab("moreParams");
            QVERIFY(!find("row_numLevels")->isEnabled());
            QVERIFY(!find("row_greediness")->isEnabled());
            QVERIFY(!find("row_subpixel")->isEnabled());
            QVERIFY(find("row_angleCenter")->isEnabled());  // 20261120 ZJH 不是调参项的照旧能改
            QVERIFY2(find("param_numLevels")->toolTip().contains(QStringLiteral("自动调参")),
                     qPrintable(find("param_numLevels")->toolTip()));
            const int nShapeNow = m_pCtrl->currentToolId();
            QString strErr;
            QVERIFY(m_pCtrl->setParam(nShapeNow, "autoTune", JsonNode::boolean(false), strErr));
            QCoreApplication::processEvents();
            QVERIFY(find("row_numLevels")->isEnabled());
            QVERIFY(!find("param_numLevels")->toolTip().contains(QStringLiteral("去掉「自动调参」")));
            QVERIFY(find("row_minScore")->isEnabled());
            QCOMPARE(find("row_minScore")->findChild<QLabel*>("rowLabel")->text(), QStringLiteral("最低分数"));
            QVERIFY(m_pCtrl->undo());
            QCoreApplication::processEvents();
            QVERIFY(!find("row_numLevels")->isEnabled());
        }
        // 20261120 ZJH 亚像素各档名字不重样，形变按 %
        auto* pSub = find<QComboBox>("param_subpixel");
        QStringList listSub;
        for (int i = 0; i < pSub->count(); ++i) {
            listSub << pSub->itemText(i);
        }
        QCOMPARE(QSet<QString>(listSub.begin(), listSub.end()).size(), listSub.size());
        QVERIFY2(!listSub.join(',').contains(QStringLiteral("最小二乘")), qPrintable(listSub.join(',')));
        QVERIFY(find("param_deformPct") && !find("param_maxDeformation"));
        QVERIFY2(missingTips().isEmpty(), qPrintable(missingTips().join(',')));  // 20261120 ZJH 展开后的也要有说明
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        QCOMPARE(find<QLabel>("trainState")->text(), QStringLiteral("已训练 · %1").arg(strRecipe));
        // 20261120 ZJH 画笔在掩模页：按下〔涂掉〕，在训练框中心拖一下，松手算一步
        showTab("pageMask");
        click("brushPaint");
        auto* pCanvas = find<ImageCanvas>("canvas");
        QCOMPARE(pCanvas->brushMode(), 1);
        const ParamSet paramsBox = paramsOf(nShape);  // 20261120 ZJH 留一份，下面的指针才不悬空
        const JsonNode* pBox = paramsBox.value("box");
        const QPoint ptFrom =
            pCanvas->toWidget(QPointF(pBox->find("x")->toNumber(), pBox->find("y")->toNumber())).toPoint();
        QTest::mousePress(pCanvas, Qt::LeftButton, {}, ptFrom);
        QTest::mouseMove(pCanvas, ptFrom + QPoint(10, 0));
        QTest::mouseMove(pCanvas, ptFrom + QPoint(20, 5));
        QTest::mouseRelease(pCanvas, Qt::LeftButton, {}, ptFrom + QPoint(20, 5));
        QCoreApplication::processEvents();
        const ParamSet painted = paramsOf(nShape);
        QVERIFY(painted.value("mask")->isArray() && painted.value("mask")->items().size() >= 2);
        QVERIFY(painted.value("mask")->items().front().find("e")->toBool() == false);
        QVERIFY2(find<QLabel>("maskNote")->text().contains(QStringLiteral("掩模")),
                 qPrintable(find<QLabel>("maskNote")->text()));
        QVERIFY2(find<QLabel>("trainState")->text().contains(QStringLiteral("改了「画笔掩模」")),
                 qPrintable(find<QLabel>("trainState")->text()));
        QVERIFY(m_pCtrl->undo());  // 20261120 ZJH 一下一步撤销
        QCoreApplication::processEvents();
        const ParamSet paramsUndone = paramsOf(nShape);  // 20261120 ZJH 留一份再取指针
        QVERIFY(!paramsUndone.value("mask") || paramsUndone.value("mask")->items().empty());
        // 20261120 ZJH 再点一下收起画笔：左键拖回到挪框
        click("brushPaint");
        QCOMPARE(pCanvas->brushMode(), 0);
        QVERIFY(!find<QPushButton>("brushPaint")->isChecked());
        showTab("pageBasic");  // 20261120 ZJH 切回基本页，别影响后面的用例
    }

    // 20261120 ZJH 训练区域可以转、四个角都能拖；训练时存下训练图，〔获取训练图像〕钉回来；在别的图上找成功时
    // 不画编辑框（画布上看不到训练区域）；〔全部涂掉〕涂满整个训练区域；模板特征图在基本页
    void trainRegionAndImage() {
        QString strErr;
        const int nShape = toolOf("shape");
        QVERIFY(nShape > 0);
        m_pCtrl->selectTool(nShape);
        QCoreApplication::processEvents();
        auto* pCanvas = find<ImageCanvas>("canvas");
        // 20261120 ZJH 转训练区域：拖上边外面的圆点到框的正右方，方向变成 −90°（顺时针转了 90°）
        const ParamSet before = paramsOf(nShape);
        const JsonNode* pBox = before.value("box");
        const QPointF ptC(pBox->find("x")->toNumber(), pBox->find("y")->toNumber());
        const double dH = pBox->find("h")->toNumber();
        const QPoint ptRot = (pCanvas->toWidget(ptC - QPointF(0, dH / 2)) - QPointF(0, 24)).toPoint();
        const QPoint ptRight = pCanvas->toWidget(ptC + QPointF(dH, 0)).toPoint();
        QTest::mousePress(pCanvas, Qt::LeftButton, {}, ptRot);
        QTest::mouseMove(pCanvas, ptRight);
        QTest::mouseRelease(pCanvas, Qt::LeftButton, {}, ptRight);
        QCoreApplication::processEvents();
        const ParamSet turned = paramsOf(nShape);
        QVERIFY2(std::abs(turned.value("box")->find("a")->toNumber() + 90) < 3,
                 qPrintable(QString::number(turned.value("box")->find("a")->toNumber())));
        // 20261120 ZJH 转过的训练区域照样能训练
        QVERIFY2(m_pCtrl->runAction(nShape, "train", strErr), qPrintable(strErr));
        QVERIFY(!paramsOf(nShape).models().value("tri").isEmpty());  // 20261120 ZJH 训练图存下了
        // 20261120 ZJH 模板轮廓也存下了（模板特征图一直画它，不靠这次找没找到）
        QVERIFY(!decodePolylines(paramsOf(nShape).models().value("tcf")).isEmpty());
        QCOMPARE(m_pCtrl->trainViewTool(), nShape);
        QVERIFY(m_pCtrl->undo());  // 20261120 ZJH 撤回训练和转框，后面的用例用原来的框
        QVERIFY(m_pCtrl->undo());
        QVERIFY2(m_pCtrl->runAction(nShape, "train", strErr), qPrintable(strErr));
        // 20261120 ZJH 抓一帧：不再是训练图；找成功时画布上不画训练区域（命中不到框）
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->trainViewTool(), 0);
        QVERIFY(m_pCtrl->toolRun(nShape)->result.ok());
        QVERIFY(find<QLabel>("modelThumb")->pixmap().width() > 0);  // 20261120 ZJH 模板特征图有图
        // 20261120 ZJH 获取训练图像：钉回训练图，又能看到、改训练区域
        click("btnTrainImage");
        QCOMPARE(m_pCtrl->trainViewTool(), nShape);
        QVERIFY(m_pCtrl->pinned()->first().strSourceName.contains(QStringLiteral("训练图")));
        // 20261120 ZJH 全部涂掉：掩模多一笔，半径盖住整个训练区域
        showTab("pageMask");
        click("btnMaskAll");
        const ParamSet masked = paramsOf(nShape);
        QVERIFY(masked.value("mask") && !masked.value("mask")->items().empty());
        QVERIFY(masked.value("mask")->items().back().find("r")->toNumber() >=
                std::hypot(masked.value("box")->find("w")->toNumber(), masked.value("box")->find("h")->toNumber()) / 2);
        QVERIFY(m_pCtrl->undo());
        showTab("pageBasic");
    }

    // 20261120 ZJH 打开上次的方案：照样能记下这次的（以前读 app-state.json 没关文件，改名被占用，留下 .tmp）
    // 20261120 ZJH 训练时有进度框（用户 2026-11-20 要求：免得现场以为软件卡死）：训练期间看得见、写着进行到哪一步、
    // 进度条往前走；训练完自己消失；每个控件有悬停说明
    void trainShowsProgress() {
        const int nShape = toolOf("shape");
        QVERIFY(nShape > 0);
        m_pCtrl->selectTool(nShape);
        QCoreApplication::processEvents();
        auto* pBox = find("busyBox");
        QVERIFY(pBox);
        QVERIFY(!pBox->isVisible());
        QStringList listStages;       // 20261120 ZJH 训练期间报过的步骤
        QList<int> listValues;        // 20261120 ZJH 每报一步时进度条的值
        bool bVisibleDuring = false;  // 20261120 ZJH 训练期间进度框看得见
        const auto conn = connect(m_pCtrl.get(), &AppController::busyStage, this, [&](const QString& strStage) {
            listStages << strStage;
            bVisibleDuring = bVisibleDuring || find("busyBox")->isVisible();
            listValues << find<QProgressBar>("busyBar")->value();
            QVERIFY(find<QLabel>("busyText")->text().contains(strStage));
        });
        QString strErr;
        QVERIFY2(m_pCtrl->runAction(nShape, "train", strErr), qPrintable(strErr));
        disconnect(conn);
        QVERIFY(bVisibleDuring);
        QVERIFY2(listStages.size() >= 4, qPrintable(listStages.join(',')));
        QVERIFY2(listValues.last() > listValues.first(), "进度条要往前走");
        QCoreApplication::processEvents();
        QVERIFY(!pBox->isVisible());  // 20261120 ZJH 训练完消失
        QVERIFY(!find("busyText")->toolTip().isEmpty() && !find("busyBar")->toolTip().isEmpty() &&
                !find("busyElapsed")->toolTip().isEmpty());
        // 20261120 ZJH 训练结果照常生效
        QVERIFY(paramsOf(nShape).boolean("trained"));
    }

    void reopenLastProject() {
        QString strErr;
        QVERIFY2(m_pCtrl->session().flush(strErr), qPrintable(strErr));  // 20261120 ZJH 方案先落盘
        AppController ctrl(m_tmp.filePath("data"));
        QVERIFY2(ctrl.openLastProject(strErr), qPrintable(strErr));
        const QString strState = QDir(m_tmp.filePath("data")).filePath("app-state.json");
        QVERIFY(QFile::exists(strState));
        QVERIFY2(!QFile::exists(strState + ".tmp"), "app-state.json 没换成功，留下了 .tmp");
    }

    // 20261120 ZJH 右栏放得下：每种工具选中、更多参数展开时，右栏里看得见的控件都不超出右栏右边（以前定宽 310，
    // 标题行的〔删除〕和输入框右半截被截掉，看不见也点不到）
    // 20261120 ZJH 步骤条上的提示很长（工具报的长原因）：不能把窗口撑宽、把右栏挤出屏幕（用户截图：跑着跑着右栏没了）
    void longStepHintKeepsRightPanel() {
        const int nWidthBefore = m_pWindow->width();
        // 20261127 ZJH 窗口不再被里面的东西撑大（待确认 F1），窗口最少要多宽可以比窗口宽（没显示的页也算在里面）：
        // 这里比的改成“长提示没让它变宽”
        const int nMinBefore = m_pWindow->minimumSizeHint().width();
        auto* pHint = find<QLabel>("stepHint");
        QVERIFY(pHint);
        pHint->setText(QStringLiteral("定位：模板匹配：") +
                       QString(QStringLiteral("找到的那处轮廓像、框里灰度不像，")).repeated(20));
        QCoreApplication::processEvents();
        QVERIFY2(m_pWindow->minimumSizeHint().width() <= nMinBefore,
                 qPrintable(QString::number(m_pWindow->minimumSizeHint().width())));
        QCOMPARE(m_pWindow->width(), nWidthBefore);
        auto* pRight = find<QScrollArea>("rightPanel");
        QVERIFY(pRight && pRight->isVisible());
        const int nRightEdge = pRight->mapTo(m_pWindow.get(), QPoint(pRight->width(), 0)).x();
        QVERIFY2(nRightEdge <= m_pWindow->width(), qPrintable(QString::number(nRightEdge)));
        // 20261120 ZJH 很长的浮动提示（训练提示常有好几句）：折行，整块留在窗口里
        Q_EMIT m_pCtrl->toast(
            QString(QStringLiteral("模板在训练图上找自己只有 0.65 分，框里的边不清楚；")).repeated(12));
        QCoreApplication::processEvents();
        auto* pToast = find<QLabel>("toast");
        QVERIFY(pToast && pToast->isVisible());
        QVERIFY2(pToast->geometry().left() >= 0 && pToast->geometry().right() <= m_pWindow->width() &&
                     pToast->geometry().top() >= 0,
                 qPrintable(QStringLiteral("%1,%2 %3x%4")
                                .arg(pToast->x())
                                .arg(pToast->y())
                                .arg(pToast->width())
                                .arg(pToast->height())));
        QVERIFY(pToast->height() > 2 * pToast->fontMetrics().height());  // 20261120 ZJH 折成了好几行
        m_pCtrl->selectTool(m_pCtrl->currentShot()->listTools[0].nId);   // 20261120 ZJH 刷新一次，提示回到正常
        QCoreApplication::processEvents();
    }

    void rightPanelFits() {
        QString strErr;
        auto* pScroll = find<QScrollArea>("rightPanel");
        QVERIFY(pScroll);
        m_pCtrl->selectTool(m_pCtrl->currentShot()->listTools[0].nId);
        for (const char* pType : {"shape", "caliper", "circle", "line", "distance", "judge", "send", "source"}) {
            if (QString(pType) != QStringLiteral("source")) {
                QVERIFY2(m_pCtrl->addTool(pType, strErr), qPrintable(strErr));
            } else {
                m_pCtrl->selectTool(m_pCtrl->currentShot()->listTools[0].nId);
            }
            QCoreApplication::processEvents();
            // 20261120 ZJH 每一页都切过去看
            auto* pTabs = find<QTabWidget>("toolTabs");
            QVERIFY2(pTabs, pType);
            for (int nPage = 0; nPage < pTabs->count(); ++nPage) {
                pTabs->setCurrentIndex(nPage);
                QCoreApplication::processEvents();
                QWidget* pViewport = pScroll->viewport();
                QStringList listOut;  // 20261120 ZJH 超出右边的控件
                for (QWidget* pWidget : pScroll->widget()->findChildren<QWidget*>()) {
                    if (!pWidget->isVisibleTo(pScroll) || pWidget->objectName().startsWith(QStringLiteral("qt_"))) {
                        continue;
                    }
                    const int nRight = pWidget->mapTo(pViewport, QPoint(pWidget->width(), 0)).x();
                    if (nRight > pViewport->width() + 1) {
                        listOut << QStringLiteral("%1(%2)").arg(pWidget->objectName(),
                                                                pWidget->metaObject()->className());
                    }
                }
                QVERIFY2(
                    listOut.isEmpty(),
                    qPrintable(QStringLiteral("%1 第 %2 页：%3").arg(pType).arg(nPage + 1).arg(listOut.join(','))));
                QVERIFY2(missingTips().isEmpty(), qPrintable(missingTips().join(',')));
            }
            pTabs->setCurrentIndex(0);
            QVERIFY2(find<QAbstractButton>("btnDelete") && find<QAbstractButton>("btnDelete")->isVisible(), pType);
        }
        // 20261120 ZJH 删按钮能删：删掉刚加的几个，用例后面不受影响
        for (int i = 0; i < 7; ++i) {
            QVERIFY(m_pCtrl->undo());
        }
    }

    // 20261119 ZJH PLC 指令清单页：寄存器表、指令码、拍照号对照；改基址生效、重叠时提示；没有发送结果时测连通说清楚
    void plcPage() {
        m_pCtrl->selectShot(m_pCtrl->doc()->project.listStations[0].listShots[0].nId);
        m_pCtrl->setView(AppController::View::PlcList);
        QCoreApplication::processEvents();
        auto* pTable = find<QTableWidget>("plcTable");
        QVERIFY(pTable && pTable->isVisible());
        const Project& project = m_pCtrl->doc()->project;
        const int nBase1 = project.listStations[0].nPlcBase;
        QVERIFY(pTable->rowCount() >= 6);
        QStringList listAddresses;  // 20261119 ZJH 表里列出的地址
        for (int i = 0; i < pTable->rowCount(); ++i) {
            listAddresses << pTable->item(i, 1)->text();
        }
        QVERIFY2(listAddresses.contains(QStringLiteral("D%1").arg(nBase1)), qPrintable(listAddresses.join(',')));
        // 20261126 ZJH 加了蓝膜的五条（docs/09 第 7.2 节）；20261127 ZJH 对位的三条（docs/17 第 4.2 节）、一起拍（docs/11 第 11 节）
        QCOMPARE(find<QTableWidget>("plcCommands")->rowCount(), 15);
        // 20261125 ZJH 握手区地址可改（docs/11 Q5b / Q5d）：视觉触发挪到 +45 生效、能撤销；挪到状态那一格不改、说重叠；
        // 字序改高字在前；地址恢复默认
        {
            auto* pTable = find<QTableWidget>("plcTable");
            const Station* pStation = m_pCtrl->currentStation();
            const int nStationId = pStation->nId;
            const int nBaseNow = pStation->nPlcBase;
            int nRowTrigger = -1;
            for (int i = 0; i < pTable->rowCount(); ++i) {
                nRowTrigger = pTable->item(i, 1)->data(Qt::UserRole + 1).toString() == QStringLiteral("visionTrigger")
                                  ? i
                                  : nRowTrigger;
            }
            QVERIFY(nRowTrigger >= 0);
            QVERIFY(pTable->item(nRowTrigger, 1)->flags() & Qt::ItemIsEditable);
            pTable->item(nRowTrigger, 1)->setText(QStringLiteral("D%1").arg(nBaseNow + 45));
            QCoreApplication::processEvents();
            QVERIFY2(findStation(m_pCtrl->doc()->project, nStationId)->plcHandshake.nVisionTrigger == 45,
                     qPrintable(lastToast()));
            pTable = find<QTableWidget>("plcTable");
            for (int i = 0; i < pTable->rowCount(); ++i) {
                if (pTable->item(i, 1)->data(Qt::UserRole + 1).toString() == QStringLiteral("visionTrigger")) {
                    pTable->item(i, 1)->setText(QString::number(nBaseNow + 48));
                }
            }
            QCoreApplication::processEvents();
            QVERIFY2(lastToast().contains(QStringLiteral("重叠")), qPrintable(lastToast()));
            QCOMPARE(findStation(m_pCtrl->doc()->project, nStationId)->plcHandshake.nVisionTrigger, 45);
            {
                auto* pOrder = find<QComboBox>("plcWordOrder");
                pOrder->setCurrentIndex(pOrder->findData(true));
                Q_EMIT pOrder->activated(pOrder->currentIndex());
                QCoreApplication::processEvents();
            }
            QVERIFY(findStation(m_pCtrl->doc()->project, nStationId)->plcHandshake.bHighWordFirst);
            click("btnPlcMapDefault");
            QVERIFY(findStation(m_pCtrl->doc()->project, nStationId)->plcHandshake == PlcHandshake{});
            QVERIFY(m_pCtrl->undo());
            QVERIFY(findStation(m_pCtrl->doc()->project, nStationId)->plcHandshake.bHighWordFirst);
            QVERIFY(m_pCtrl->undo());
            QVERIFY(m_pCtrl->undo());
            QVERIFY(findStation(m_pCtrl->doc()->project, nStationId)->plcHandshake == PlcHandshake{});
            QVERIFY(!find("plcWordOrder")->toolTip().isEmpty() && !find("plcSerialWords")->toolTip().isEmpty() &&
                    !find("btnPlcMapDefault")->toolTip().isEmpty());
        }
        // 20261125 ZJH 结果区逐行定（docs/11 Q5a）：勾上按现在启用的判定项生成；改地址压到视觉触发标红、存得进；
        // 加一行、删一行、恢复默认、取消勾，都能撤销
        {
            m_pCtrl->setView(AppController::View::PlcList);
            QCoreApplication::processEvents();
            auto* pCustom = find<QCheckBox>("plcRowsCustom");
            QVERIFY(pCustom && !pCustom->toolTip().isEmpty());
            QVERIFY(!find("plcRows")->isVisible());
            const int nUndoRows = m_pCtrl->session().undoCount();
            pCustom->setChecked(true);
            QCoreApplication::processEvents();
            QVERIFY(m_pCtrl->currentShot()->bPlcRowsCustom);
            QVERIFY(find("plcRows")->isVisible());
            const int nRows = static_cast<int>(m_pCtrl->currentShot()->listPlcRows.size());
            QCOMPARE(find<QTableWidget>("plcRows")->rowCount(), nRows);
            QVERIFY(nRows > 0);
            for (const char* pszName :
                 {"plcRows", "btnPlcRowAdd", "btnPlcRowDel", "btnPlcRowsDefault", "plcRowSource_0", "plcRowAddr_0",
                  "plcRowType_0", "plcRowScale_0", "plcRowSigned_0", "plcRowOrder_0"}) {
                QWidget* pWidget = find(QString::fromLatin1(pszName));
                QVERIFY2(pWidget && !pWidget->toolTip().isEmpty(), pszName);
            }
            const int nBaseNow = m_pCtrl->currentStation()->nPlcBase;
            find<QSpinBox>("plcRowAddr_0")->setValue(nBaseNow + plc::s_nVisionTrigger);
            QCoreApplication::processEvents();
            QCOMPARE(m_pCtrl->currentShot()->listPlcRows[0].nOffset, plc::s_nVisionTrigger);
            {
                // 20261125 ZJH 表格刷新后换了新控件：从表里当前的格子取
                auto* pAddrNow = qobject_cast<QSpinBox*>(find<QTableWidget>("plcRows")->cellWidget(0, 1));
                QVERIFY(pAddrNow);
                QVERIFY2(pAddrNow->property("conflict").toString().contains(QStringLiteral("视觉触发")),
                         qPrintable(pAddrNow->property("conflict").toString()));
            }
            // 20261125 ZJH 设了 GW_UI_SHOTS 时截一张 PLC 页（看结果区逐行表的排版）
            if (const QString strShots = qEnvironmentVariable("GW_UI_SHOTS"); !strShots.isEmpty()) {
                QDir().mkpath(strShots);
                QCoreApplication::processEvents();
                m_pWindow->grab().save(QStringLiteral("%1/plc_rows.png").arg(strShots));
            }
            click("btnPlcRowAdd");
            QCOMPARE(m_pCtrl->currentShot()->listPlcRows.size(), nRows + 1);
            // 20261126 ZJH 码内容（docs/12 问题 4）：拍照位里加一个读码，新行选“码内容：读码”，类型跟着变 ASCII，
            // 第 4 格变成字数框，改成 6 个字存进去（都在撤销栈里，下面一起撤掉）
            {
                QString strErr;
                QVERIFY2(m_pCtrl->addTool(QStringLiteral("code"), strErr), qPrintable(strErr));
                const int nCode = m_pCtrl->currentToolId();
                QCOMPARE(m_pCtrl->currentTool()->strType, QStringLiteral("code"));
                m_pCtrl->setView(AppController::View::PlcList);
                QCoreApplication::processEvents();
                // 20261126 ZJH 表格刷新后换了新控件：从表里当前的格子取
                auto* pSource = qobject_cast<QComboBox*>(find<QTableWidget>("plcRows")->cellWidget(nRows, 0));
                QVERIFY(pSource);
                const int nAt = pSource->findData(QStringLiteral("code:%1").arg(nCode));
                QVERIFY2(nAt >= 0, "码内容不在下拉里");
                QCOMPARE(pSource->itemText(nAt), QStringLiteral("码内容：读码"));
                pSource->setCurrentIndex(nAt);
                Q_EMIT pSource->activated(nAt);
                QCoreApplication::processEvents();
                const PlcValueRow& rowNow = m_pCtrl->currentShot()->listPlcRows[nRows];
                QCOMPARE(rowNow.strSource, QStringLiteral("code:%1").arg(nCode));
                QCOMPARE(rowNow.strType, QStringLiteral("ascii"));
                auto* pWords = qobject_cast<QSpinBox*>(find<QTableWidget>("plcRows")->cellWidget(nRows, 3));
                QVERIFY(pWords && !pWords->toolTip().isEmpty());
                pWords->setValue(6);
                QCoreApplication::processEvents();
                QCOMPARE(m_pCtrl->currentShot()->listPlcRows[nRows].nWords, 6);
            }
            find<QTableWidget>("plcRows")->setCurrentCell(nRows, 0);
            click("btnPlcRowDel");
            QCOMPARE(m_pCtrl->currentShot()->listPlcRows.size(), nRows);
            click("btnPlcRowsDefault");
            QCOMPARE(m_pCtrl->currentShot()->listPlcRows[0].nOffset, plc::s_nValues);
            while (m_pCtrl->session().undoCount() > nUndoRows) {
                QVERIFY(m_pCtrl->undo());
            }
            QCoreApplication::processEvents();
            QVERIFY(!m_pCtrl->currentShot()->bPlcRowsCustom);
            QVERIFY(m_pCtrl->currentShot()->listPlcRows.isEmpty());
            QVERIFY(!find<QCheckBox>("plcRowsCustom")->isChecked());
        }
        // 20261125 ZJH 指令码可改（docs/11 Q5c）：检测改成 100 生效（1 是复位）、能撤销；改成和换品种一样的 5 不改、说重号
        {
            auto* pCommands = find<QTableWidget>("plcCommands");
            QTableWidgetItem* pDetect = pCommands->item(0, 1);
            QCOMPARE(pDetect->data(Qt::UserRole).toInt(), plc::s_nCmdDetect);
            const int nUndoCmd = m_pCtrl->session().undoCount();
            pDetect->setText(QStringLiteral("100"));
            QCoreApplication::processEvents();
            QVERIFY2(plc_cmd::siteCode(m_pCtrl->plcSettings(), plc::s_nCmdDetect) == 100, qPrintable(lastToast()));
            QCOMPARE(m_pCtrl->session().undoCount(), nUndoCmd + 1);
            pDetect = find<QTableWidget>("plcCommands")->item(0, 1);
            pDetect->setText(QString::number(plc::s_nCmdSwitchRecipe));
            QCoreApplication::processEvents();
            QVERIFY2(lastToast().contains(QStringLiteral("重号")), qPrintable(lastToast()));
            QCOMPARE(find<QTableWidget>("plcCommands")->item(0, 1)->text(), QStringLiteral("100"));
            click("btnPlcCmdDefault");
            QCOMPARE(plc_cmd::siteCode(m_pCtrl->plcSettings(), plc::s_nCmdDetect), plc::s_nCmdDetect);
            QVERIFY(m_pCtrl->undo());
            QCOMPARE(plc_cmd::siteCode(m_pCtrl->plcSettings(), plc::s_nCmdDetect), 100);
            QVERIFY(m_pCtrl->undo());
            QCOMPARE(plc_cmd::siteCode(m_pCtrl->plcSettings(), plc::s_nCmdDetect), plc::s_nCmdDetect);
        }  // 20261124 ZJH 检测、连拍开始 / 结束、换品种、查品种、复位
        int nShots = 0;
        for (const Station& station : project.listStations) {
            nShots += static_cast<int>(station.listShots.size());
        }
        QCOMPARE(find<QTableWidget>("plcShots")->rowCount(), nShots);
        QCOMPARE(find<QLabel>("plcBadge")->text(), QStringLiteral("未测试"));
        QVERIFY(!find("plcOverlap")->isVisible());
        // 20261119 ZJH 改工位 2 的基址：离工位 1 不足 100 → 重叠提示；改开 → 提示消失；可撤销
        const int nStation2 = project.listStations[1].nId;
        auto* pBase2 = find<QSpinBox>(QStringLiteral("plcBase_%1").arg(nStation2));
        QVERIFY(pBase2);
        // 20261124 ZJH 连着改两次要并成一步：合并窗口放宽，机器忙（并行跑用例）时也不超
        m_pCtrl->session().setMergeWindowMs(3000);
        pBase2->setValue(nBase1 + 50);
        QCoreApplication::processEvents();
        QCOMPARE(findStation(m_pCtrl->doc()->project, nStation2)->nPlcBase, nBase1 + 50);
        QVERIFY(find("plcOverlap")->isVisible());
        find<QSpinBox>(QStringLiteral("plcBase_%1").arg(nStation2))->setValue(nBase1 + 500);
        QCoreApplication::processEvents();
        QVERIFY(!find("plcOverlap")->isVisible());
        QVERIFY(m_pCtrl->undo());  // 20261119 ZJH 同一个输入框连着改并成一步
        QCOMPARE(findStation(m_pCtrl->doc()->project, nStation2)->nPlcBase, nBase1 + 100);
        m_pCtrl->session().setMergeWindowMs(300);
        // 20261119 ZJH 没有发送结果：测得通，但说清楚要加上发送结果再测
        // 20261125 ZJH 新拍照位自带发送结果（docs/11 Q1a）：先删掉它测，再撤销回来
        QString strErr;
        m_pCtrl->gotoStep(QStringLiteral("输出"));
        QCOMPARE(m_pCtrl->currentTool()->strType, QStringLiteral("send"));
        QVERIFY2(m_pCtrl->removeTool(strErr), qPrintable(strErr));
        m_pCtrl->setView(AppController::View::PlcList);
        QCoreApplication::processEvents();
        click("btnPlcTest");
        QVERIFY2(lastToast().contains(QStringLiteral("还没有「发送结果」")), qPrintable(lastToast()));
        QVERIFY(m_pCtrl->undo());
        m_pCtrl->setView(AppController::View::PlcList);
        QCoreApplication::processEvents();
        FakePlc::instance().setOnlineForTest(false);
        click("btnPlcTest");
        QVERIFY2(lastToast().contains(QStringLiteral("连不上")), qPrintable(lastToast()));
        FakePlc::instance().setOnlineForTest(true);
        QVERIFY2(missingTips().isEmpty(), qPrintable(missingTips().join(',')));
    }

    // 20261119 ZJH 发送结果的右栏有〔看指令清单〕，点了换到 PLC 指令清单页
    void sendPanelLinksPlcList() {
        QString strErr;
        // 20261125 ZJH 新拍照位自带发送结果（docs/11 Q1a）：选中它
        m_pCtrl->gotoStep(QStringLiteral("输出"));
        QCOMPARE(m_pCtrl->currentTool()->strType, QStringLiteral("send"));
        QCoreApplication::processEvents();
        click("btnSeePlcList");
        QVERIFY(m_pCtrl->view() == AppController::View::PlcList);
        QVERIFY(find("plcTable")->isVisible());
    }

    // 20261119 ZJH 图像源：选图片文件夹 → 换来源、马上抓一帧，抓一帧换下一张；选一张图片 → 每次都是它；
    // 路径不在被拒、来源不变；取消选择什么都不变；一次撤销回到合成图
    void imageSourceFileAndFolder() {
        QTemporaryDir tmpImages;
        // 20261119 ZJH 三张不同灰度的图
        for (const auto& [strName, nGray] :
             {std::pair<const char*, int>{"b2.png", 20}, {"b10.png", 30}, {"a1.png", 10}}) {
            const Image img = Image::create(64, 48, PixelFormat::Mono8, [&](int, uchar* p, qsizetype nStride) {
                for (int y = 0; y < 48; ++y) {
                    std::memset(p + y * nStride, nGray, 64);
                }
            });
            QString strErr;
            QVERIFY2(writeImageFile(img, tmpImages.filePath(strName), strErr), qPrintable(strErr));
        }
        auto* pSetup = find<SetupView>("setupView");
        QVERIFY(pSetup);
        QString strPicked;  // 20261119 ZJH 用例代替选择框给出的路径
        bool bAskedFolder = false;
        pSetup->setPathPicker([&](bool bFolder, const QString&) {
            bAskedFolder = bFolder;
            return strPicked;
        });
        m_pCtrl->selectShot(m_pCtrl->doc()->project.listStations[0].listShots[0].nId);
        m_pCtrl->selectTool(m_pCtrl->currentShot()->listTools[0].nId);  // 20261119 ZJH 图像源
        QCoreApplication::processEvents();
        auto* pCombo = find<QComboBox>("cameraSource");
        QVERIFY(pCombo);
        const auto choose = [&](const QString& strData) {
            const int nIndex = find<QComboBox>("cameraSource")->findData(strData);
            QVERIFY2(nIndex >= 0, qPrintable(strData));
            find<QComboBox>("cameraSource")->setCurrentIndex(nIndex);
            Q_EMIT find<QComboBox>("cameraSource")->activated(nIndex);
            QCoreApplication::processEvents();
        };
        const auto source = [&] { return m_pCtrl->doc()->project.listCameras[0].strSource; };
        const QString strSynth = source();
        // 20261119 ZJH 选文件夹：按文件名自然顺序 a1、b2、b10
        strPicked = tmpImages.path();
        choose("pick:folder");
        QVERIFY(bAskedFolder);
        QCOMPARE(source(), tmpImages.path());
        QVERIFY(m_pCtrl->pinned());
        QCOMPARE(m_pCtrl->pinned()->first().strSourceName, QStringLiteral("a1.png"));
        QCOMPARE(find<QLabel>("sourceFrame")->text(), QStringLiteral("当前图：a1.png"));
        QVERIFY2(find<QComboBox>("cameraSource")->currentText().startsWith(QStringLiteral("图片文件夹：")),
                 qPrintable(find<QComboBox>("cameraSource")->currentText()));
        QString strErr;
        QVERIFY(m_pCtrl->grab(strErr));
        QCOMPARE(m_pCtrl->pinned()->first().strSourceName, QStringLiteral("b2.png"));
        QVERIFY(m_pCtrl->grab(strErr));
        QCOMPARE(m_pCtrl->pinned()->first().strSourceName, QStringLiteral("b10.png"));
        QVERIFY(m_pCtrl->grab(strErr));
        QCOMPARE(m_pCtrl->pinned()->first().strSourceName, QStringLiteral("a1.png"));  // 20261119 ZJH 放完从头来
        // 20261119 ZJH 选一张图片：每次都是它
        strPicked = tmpImages.filePath("b10.png");
        choose("pick:file");
        QVERIFY(!bAskedFolder);
        QCOMPARE(source(), tmpImages.filePath("b10.png"));
        QCOMPARE(m_pCtrl->pinned()->first().strSourceName, QStringLiteral("b10.png"));
        QVERIFY(m_pCtrl->grab(strErr));
        QCOMPARE(m_pCtrl->pinned()->first().strSourceName, QStringLiteral("b10.png"));
        QCOMPARE(int(m_pCtrl->pinned()->first().image.constScanLine(0)[0]), 30);
        QVERIFY2(find<QComboBox>("cameraSource")->currentText().startsWith(QStringLiteral("图片：")),
                 qPrintable(find<QComboBox>("cameraSource")->currentText()));
        // 20261119 ZJH 取消：什么都不变
        strPicked.clear();
        choose("pick:folder");
        QCOMPARE(source(), tmpImages.filePath("b10.png"));
        // 20261119 ZJH 路径不在：被拒，说原因
        strPicked = tmpImages.filePath("gone");
        choose("pick:folder");
        QCOMPARE(source(), tmpImages.filePath("b10.png"));
        QVERIFY2(lastToast().contains(QStringLiteral("不存在")), qPrintable(lastToast()));
        QVERIFY(
            !m_pCtrl->setCameraSource(m_pCtrl->doc()->project.listCameras[0].nId, tmpImages.filePath("x.txt"), strErr));
        QVERIFY2(missingTips().isEmpty(), qPrintable(missingTips().join(',')));
        // 20261119 ZJH 撤销两次：回到合成图
        QVERIFY(m_pCtrl->undo());
        QVERIFY(m_pCtrl->undo());
        QCOMPARE(source(), strSynth);
        pSetup->setPathPicker({});
    }

    // 20261128 ZJH 方案从别的电脑拷来、相机的图片文件夹在这台电脑上不在：图像源下拉框明说找不到、悬停说怎么重选；
    // 重选一个在的文件夹马上生效（换来源、抓一帧）；撤销回到原来
    void imageSourceMissingFolderRepick() {
        QTemporaryDir tmpImages;
        const Image img = Image::create(64, 48, PixelFormat::Mono8, [&](int, uchar* p, qsizetype nStride) {
            for (int y = 0; y < 48; ++y) {
                std::memset(p + y * nStride, 40, 64);
            }
        });
        QString strErr;
        QVERIFY2(writeImageFile(img, tmpImages.filePath("c1.png"), strErr), qPrintable(strErr));
        auto* pSetup = find<SetupView>("setupView");
        QVERIFY(pSetup);
        QString strPicked;    // 20261128 ZJH 用例代替选择框给出的路径
        QString strStartDir;  // 20261128 ZJH 选择框从哪个目录开始
        pSetup->setPathPicker([&](bool, const QString& strStart) {
            strStartDir = strStart;
            return strPicked;
        });
        m_pCtrl->selectShot(m_pCtrl->doc()->project.listStations[0].listShots[0].nId);
        m_pCtrl->selectTool(m_pCtrl->currentShot()->listTools[0].nId);  // 20261128 ZJH 图像源
        const int nCamera = m_pCtrl->doc()->project.listCameras[0].nId;
        const QString strBefore = m_pCtrl->doc()->project.listCameras[0].strSource;
        // 20261128 ZJH 方案里存的是别的电脑上的路径（setCameraSource 不收不在的路径，直接改文档模拟拷来的方案）
        const QString strGone = tmpImages.filePath("别的电脑/红外同轴光/1mark");
        QVERIFY2(m_pCtrl->session().execute(
                     QStringLiteral("拷来的方案"),
                     [&](Document& doc, QString& strWhy) {
                         for (Camera& camera : doc.project.listCameras) {
                             if (camera.nId == nCamera) {
                                 camera.strKind = QStringLiteral("sim");
                                 camera.strSource = strGone;
                                 return true;
                             }
                         }
                         strWhy = QStringLiteral("没有相机");
                         return false;
                     },
                     strErr),
                 qPrintable(strErr));
        QCoreApplication::processEvents();
        auto* pCombo = find<QComboBox>("cameraSource");
        QVERIFY(pCombo);
        QVERIFY2(pCombo->currentText().contains(QStringLiteral("找不到")) &&
                     pCombo->currentText().contains(QStringLiteral("1mark")),
                 qPrintable(pCombo->currentText()));
        QVERIFY2(pCombo->itemData(pCombo->currentIndex(), Qt::ToolTipRole).toString().contains(QStringLiteral("重选")),
                 qPrintable(pCombo->itemData(pCombo->currentIndex(), Qt::ToolTipRole).toString()));
        // 20261128 ZJH 抓图：说清是哪个文件夹不在
        QVERIFY(!m_pCtrl->grab(strErr));
        QVERIFY2(strErr.contains(QStringLiteral("不存在")), qPrintable(strErr));
        // 20261128 ZJH 重选：选择框从还在的那一级开始（不是不在的路径）
        strPicked = tmpImages.path();
        const int nIndex = pCombo->findData(QStringLiteral("pick:folder"));
        QVERIFY(nIndex >= 0);
        pCombo->setCurrentIndex(nIndex);
        Q_EMIT pCombo->activated(nIndex);
        QCoreApplication::processEvents();
        QVERIFY2(QFileInfo(strStartDir).isDir(), qPrintable(strStartDir));
        QCOMPARE(m_pCtrl->doc()->project.listCameras[0].strSource, tmpImages.path());
        QVERIFY(m_pCtrl->pinned());
        QCOMPARE(m_pCtrl->pinned()->first().strSourceName, QStringLiteral("c1.png"));
        QVERIFY2(find<QComboBox>("cameraSource")->currentText().startsWith(QStringLiteral("图片文件夹：")),
                 qPrintable(find<QComboBox>("cameraSource")->currentText()));
        // 20261128 ZJH 撤销两次：回到原来的来源
        QVERIFY(m_pCtrl->undo());
        QVERIFY(m_pCtrl->undo());
        QCOMPARE(m_pCtrl->doc()->project.listCameras[0].strSource, strBefore);
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        pSetup->setPathPicker({});
    }

    // 20261128 ZJH 一台相机的图片文件夹不在（方案从别的电脑拷来）：别的相机照常抓图，不被它连累（工控机上选了新文件夹
    // 还报另一台相机的文件夹不存在）；抓它、开生产都说清是它；文件夹后来放回去了不用重选就能抓
    void oneMissingFolderDoesNotBlockOthers() {
        QTemporaryDir tmp;
        AppController ctrl(tmp.filePath("data"), nullptr, true);
        QString strErr;
        QVERIFY2(ctrl.newProject("缺文件夹", "品种1", {{"工位1", 1}, {"工位2", 1}}, strErr), qPrintable(strErr));
        QCOMPARE(ctrl.doc()->project.listCameras.size(), 2);
        const int nCamera2 = ctrl.doc()->project.listCameras[1].nId;
        const QString strCamera2 = ctrl.doc()->project.listCameras[1].strName;
        const QString strGone = tmp.filePath("别的电脑/1mark");
        QVERIFY2(ctrl.session().execute(
                     QStringLiteral("拷来的方案"),
                     [&](Document& doc, QString& strWhy) {
                         for (Camera& camera : doc.project.listCameras) {
                             if (camera.nId == nCamera2) {
                                 camera.strKind = QStringLiteral("sim");
                                 camera.strSource = strGone;
                                 return true;
                             }
                         }
                         strWhy = QStringLiteral("没有相机");
                         return false;
                     },
                     strErr),
                 qPrintable(strErr));
        // 20261128 ZJH 工位1 的相机好好的：照常抓
        ctrl.selectShot(ctrl.doc()->project.listStations[0].listShots[0].nId);
        QVERIFY2(ctrl.grab(strErr), qPrintable(strErr));
        // 20261128 ZJH 工位2：说清是它的文件夹不在
        ctrl.selectShot(ctrl.doc()->project.listStations[1].listShots[0].nId);
        QVERIFY(!ctrl.grab(strErr));
        QVERIFY2(strErr.contains(strCamera2) && strErr.contains(QStringLiteral("不存在")), qPrintable(strErr));
        // 20261128 ZJH 开生产：不能带着打不开的相机开
        const bool bStarted = ctrl.start(strErr);
        if (bStarted) {
            ctrl.stop();
        }
        QVERIFY(!bStarted);
        QVERIFY2(strErr.contains(QStringLiteral("相机打不开")) && strErr.contains(strCamera2), qPrintable(strErr));
        // 20261128 ZJH 文件夹放回去了：不用重选，再抓就能抓到
        QVERIFY(QDir().mkpath(strGone));
        const Image img = Image::create(32, 24, PixelFormat::Mono8, [&](int, uchar* p, qsizetype nStride) {
            for (int y = 0; y < 24; ++y) {
                std::memset(p + y * nStride, 50, 32);
            }
        });
        QVERIFY2(writeImageFile(img, QDir(strGone).filePath("m1.png"), strErr), qPrintable(strErr));
        QVERIFY2(ctrl.grab(strErr), qPrintable(strErr));
        QCOMPARE(ctrl.pinned()->first().strSourceName, QStringLiteral("m1.png"));
    }

    // 20261119 ZJH 生产：每一拍都计进统计（不靠会丢帧的显示槽），统计条数和记录行数一致
    void productionStatsMatchRecords() {
        QTemporaryDir tmp;
        AppController ctrl(tmp.filePath("data"), nullptr, true);
        QString strErr;
        QVERIFY2(ctrl.newProject("统计线", "品种1", {{"工位1", 1}}, strErr), qPrintable(strErr));
        QVERIFY(ctrl.grab(strErr));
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
        ctrl.selectTool(nFake);
        // 20261125 ZJH 新拍照位自带判定（docs/11 Q1a）：选中它
        ctrl.gotoStep(QStringLiteral("判定"));
        QCOMPARE(ctrl.currentTool()->strType, QStringLiteral("judge"));
        QVERIFY(ctrl.setParam(
            ctrl.currentToolId(), "limits",
            JsonNode::object({{QStringLiteral("%1.value").arg(nFake),
                               JsonNode::object({{"lo", JsonNode::number(0)}, {"hi", JsonNode::number(2)}})}}),
            strErr));
        ctrl.setProductionIntervalMs(40);  // 20261119 ZJH 来得快一点，界面一次取好几拍也不能漏
        QVERIFY2(ctrl.start(strErr), qPrintable(strErr));
        QTRY_VERIFY_WITH_TIMEOUT(ctrl.stat(nShot).nOk >= 30, 30000);
        ctrl.stop();
        const AppController::ShotStat stat = ctrl.stat(nShot);
        QCOMPARE(stat.nNg, 0);
        int nLines = 0;  // 20261119 ZJH 记录里的行数
        const QDir dirRecords(recordsDir(tmp.filePath("data")));
        for (const QString& strName : dirRecords.entryList({"*.jsonl"}, QDir::Files)) {
            QFile file(dirRecords.filePath(strName));
            QVERIFY(file.open(QIODevice::ReadOnly));
            for (const QByteArray& baLine : file.readAll().split('\n')) {
                nLines += baLine.trimmed().isEmpty() ? 0 : 1;
            }
        }
        QCOMPARE(nLines, stat.nOk + stat.nNg);
    }

    void cleanupTestCase() {
        m_pCtrl->stop();
        m_pWindow.reset();
        m_pCtrl.reset();
    }
};

QTEST_MAIN(TstUiSetup)
#include "tst_ui_setup.moc"
