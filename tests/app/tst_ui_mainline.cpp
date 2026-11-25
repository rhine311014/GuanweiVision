// 20261119 ZJH P1 验收（docs/04 A 表）：Qt Test 驱动界面走主线 1 的 14 步，点击不超过 15 次；
// 接着验：拖走卡尺变 NG、Ctrl+Z 回 OK；撤销到头回到没有方案、重做到头文件逐字节相同；品种来回切；
// 生产中切调机被拦；1024×700 不出横向滚动、顶栏不折行；所有可交互控件都有悬停说明
// 设环境变量 GW_UI_SHOTS=<目录> 时每一步截图，方便人看
#include <QtTest>

#include <QAbstractButton>
#include <QComboBox>
#include <QDialog>
#include <QDirIterator>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QTableWidget>
#include <QTreeWidget>

#include "AppController.h"
#include "ImageCanvas.h"
#include "MainWindow.h"
#include "Theme.h"
#include "gw/core/FakePlc.h"
#include "gw/core/Follow.h"

using namespace gw;

namespace {

// 20261119 ZJH 目录下全部正式文件（不含 .bak、.tmp、state.json）
QMap<QString, QByteArray> filesIn(const QString& strDir) {
    QMap<QString, QByteArray> mapFiles;
    QDirIterator it(strDir, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString strPath = it.next();
        if (strPath.endsWith(".bak") || strPath.endsWith(".tmp") || strPath.endsWith("state.json") ||
            strPath.endsWith("app-state.json")) {
            continue;
        }
        QFile file(strPath);
        mapFiles.insert(QDir(strDir).relativeFilePath(strPath),
                        file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray());
    }
    return mapFiles;
}

}  // namespace

class TstUiMainline : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_tmp;  // 20261119 ZJH 数据根
    std::unique_ptr<AppController> m_pCtrl;
    std::unique_ptr<MainWindow> m_pWindow;
    int m_nClicks = 0;  // 20261119 ZJH 主线 1 的点击数
    int m_nShot = 0;    // 20261119 ZJH 截图序号

    // 20261119 ZJH 找控件：主窗口和弹出的小框里都找
    template <typename W = QWidget>
    W* find(const QString& strName) {
        if (W* p = m_pWindow->findChild<W*>(strName)) {
            return p;
        }
        for (QWidget* pTop : QApplication::topLevelWidgets()) {
            if (pTop->isVisible()) {
                if (pTop->objectName() == strName) {
                    return qobject_cast<W*>(pTop);
                }
                if (W* p = pTop->findChild<W*>(strName)) {
                    return p;
                }
            }
        }
        return nullptr;
    }

    // 20261119 ZJH 点一个按钮（计一次点击）
    void click(const QString& strName) {
        QAbstractButton* pButton = find<QAbstractButton>(strName);
        QVERIFY2(pButton, qPrintable(QStringLiteral("找不到按钮 %1").arg(strName)));
        QVERIFY2(pButton->isVisible() && pButton->isEnabled(),
                 qPrintable(QStringLiteral("按钮 %1 不可点").arg(strName)));
        QTest::mouseClick(pButton, Qt::LeftButton);
        ++m_nClicks;
        QCoreApplication::processEvents();
        snap(strName);
    }

    // 20261119 ZJH 截图
    void snap(const QString& strWhat) {
        const QString strDir = qEnvironmentVariable("GW_UI_SHOTS");
        if (strDir.isEmpty()) {
            return;
        }
        QDir().mkpath(strDir);
        QWidget* pTarget = m_pWindow.get();
        for (QWidget* pTop : QApplication::topLevelWidgets()) {
            if (pTop->isVisible() && qobject_cast<QDialog*>(pTop)) {
                pTarget = pTop;
            }
        }
        pTarget->grab().save(
            QStringLiteral("%1/%2_%3.png").arg(strDir).arg(++m_nShot, 2, 10, QLatin1Char('0')).arg(strWhat));
    }

    // 20261119 ZJH 步骤条某一步的状态
    QString stepState(const QString& strObj) {
        QAbstractButton* pButton = find<QAbstractButton>(strObj);
        return pButton ? pButton->property("state").toString() : QString();
    }

    // 20261119 ZJH 工具列表里某工具那一行的文字
    QString toolRow(const QString& strToolName) {
        auto* pList = find<QListWidget>("toolList");
        for (int i = 0; pList && i < pList->count(); ++i) {
            if (pList->item(i)->text().contains(strToolName)) {
                return pList->item(i)->text();
            }
        }
        return QString();
    }

    // 20261119 ZJH 当前工具某个输出项在钉图上的值
    double itemOf(const QString& strType, const QString& strKey) {
        const Shot* pShot = m_pCtrl->currentShot();
        for (const ToolEntry& tool : pShot->listTools) {
            if (tool.strType == strType) {
                if (const ToolRun* pRun = m_pCtrl->toolRun(tool.nId)) {
                    for (const ItemValue& item : pRun->result.listItems) {
                        if (item.strKey == strKey) {
                            return item.dValue;
                        }
                    }
                }
            }
        }
        return std::nan("");
    }

private Q_SLOTS:
    void initTestCase() {
        QVERIFY(m_tmp.isValid());
        applyTheme(*qApp);
        FakePlc::instance().clear();
        m_pCtrl = std::make_unique<AppController>(m_tmp.filePath("data"));
        m_pWindow = std::make_unique<MainWindow>(*m_pCtrl);
        m_pWindow->resize(1440, 860);
        m_pWindow->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_pWindow.get()));
        snap("start");
    }

    // 20261119 ZJH A 表 1~14 步
    void mainline14Steps() {
        // 20261119 ZJH 1. 新建方案：一层小框，名字、工位数 1、相机数 1 已填好
        click("btnNewProject");
        auto* pStations = find<QSpinBox>("dlgStations");
        QVERIFY(pStations && pStations->value() == 1);
        QCOMPARE(find<QSpinBox>("dlgCameras")->value(), 1);
        QVERIFY(!find<QLineEdit>("dlgProjectName")->text().isEmpty());
        // 20261119 ZJH 2. 建好，开始调机：进调机；左栏有工位1、拍照位1（拍照号 1）；工具列表已有图像源；相机提示抓一帧
        click("btnCreateProject");
        QVERIFY(m_pCtrl->hasProject());
        QVERIFY(find("setupView")->isVisible());
        auto* pTree = find<QTreeWidget>("shotTree");
        QCOMPARE(pTree->topLevelItemCount(), 1);
        QVERIFY(pTree->topLevelItem(0)->text(0).startsWith(QStringLiteral("工位1")));
        QVERIFY(pTree->topLevelItem(0)->child(0)->text(0).contains(QStringLiteral("拍照号 1")));
        QVERIFY(!toolRow(QStringLiteral("图像源")).isEmpty());
        QVERIFY(find<QLabel>("stepHint")->text().contains(QStringLiteral("抓一帧")));
        // 20261119 ZJH 3. 抓一帧：图出来，相机变绿
        click("btnGrab");
        QVERIFY(m_pCtrl->pinned());
        QCOMPARE(stepState("step_camera"), QStringLiteral("done"));
        // 20261119 ZJH 4. 工具库点轮廓匹配：插在图像源后面并选中；状态“还没训练”
        click("lib_shape");
        QCOMPARE(m_pCtrl->currentTool()->strType, QStringLiteral("shape"));
        QCOMPARE(m_pCtrl->currentShot()->listTools[1].strType, QStringLiteral("shape"));
        QVERIFY(find<QLabel>("toolStatus")->text().contains(QStringLiteral("还没训练")));
        // 20261119 ZJH 5. 框住整件。20261120 ZJH 改成在图上绘制训练区域：先按“框住整件”的算法算出件在哪，
        // 再按〔绘制训练区域〕照着在画布上拖一个框
        {
            QString strErr;
            const int nShape = m_pCtrl->currentToolId();
            QVERIFY2(m_pCtrl->runAction(nShape, "fitbox", strErr), qPrintable(strErr));
            const ParamSet fitted = m_pCtrl->paramsOf(*m_pCtrl->currentTool());
            const JsonNode* pBox = fitted.value("box");
            const QPointF ptC(pBox->find("x")->toNumber(), pBox->find("y")->toNumber());
            const QPointF ptHalf(pBox->find("w")->toNumber() / 2, pBox->find("h")->toNumber() / 2);
            QVERIFY(m_pCtrl->undo());  // 20261120 ZJH 撤掉算出来的框，下面在图上画
            QCoreApplication::processEvents();
            QVERIFY(!find("act_fitbox"));  // 20261120 ZJH 右栏没有〔框住整件〕了
            click("btnDrawBox");
            auto* pCanvas = find<ImageCanvas>("canvas");
            QCOMPARE(pCanvas->drawMode(), 1);
            const QPoint ptFrom = pCanvas->toWidget(ptC - ptHalf).toPoint();
            const QPoint ptTo = pCanvas->toWidget(ptC + ptHalf).toPoint();
            QTest::mousePress(pCanvas, Qt::LeftButton, {}, ptFrom);
            QTest::mouseMove(pCanvas, (ptFrom + ptTo) / 2);
            QTest::mouseMove(pCanvas, ptTo);
            QTest::mouseRelease(pCanvas, Qt::LeftButton, {}, ptTo);
            QCoreApplication::processEvents();
            QCOMPARE(pCanvas->drawMode(), 0);
            const ParamSet drawn = m_pCtrl->paramsOf(*m_pCtrl->currentTool());
            QVERIFY(std::abs(drawn.value("box")->find("x")->toNumber() - ptC.x()) < 3);
            QVERIFY(std::abs(drawn.value("box")->find("w")->toNumber() - 2 * ptHalf.x()) < 6);
        }
        // 20261119 ZJH 6. 训练：轮廓和定位点画出来，定位变绿
        click("act_train");
        QCOMPARE(stepState("step_locate"), QStringLiteral("done"));
        // 20261119 ZJH 7. 找圆：右栏显示“跟随：轮廓匹配”
        click("lib_circle");
        QCOMPARE(find<QLabel>("followLabel")->text(), QStringLiteral("跟随：轮廓匹配"));
        // 20261119 ZJH 8. 套到孔上：列表里显示直径
        click("act_snap");
        QVERIFY2(toolRow(QStringLiteral("找圆")).contains(QStringLiteral("直径")),
                 qPrintable(toolRow(QStringLiteral("找圆"))));
        QVERIFY(std::abs(itemOf("circle", "diameter") - 80) < 1.0);
        // 20261119 ZJH 9. 卡尺：下方有灰度曲线
        click("lib_caliper");
        // 20261119 ZJH 10. 自动摆放：压在亮边上；曲线两条黄线；列表显示宽度；测量变绿
        click("act_autopair");
        QVERIFY(find("profile")->isVisible());
        const ToolRun* pCal = m_pCtrl->toolRun(m_pCtrl->currentTool()->nId);
        QVERIFY(pCal && pCal->result.listEdgeChosen.size() == 2);
        QVERIFY(std::abs(itemOf("caliper", "width") - 26) < 1.0);
        QVERIFY(toolRow(QStringLiteral("卡尺")).contains(QStringLiteral("宽度")));
        QCOMPARE(stepState("step_measure"), QStringLiteral("done"));
        // 20261119 ZJH 11. 判定：列出直径、宽度等项，上下限为空，提示还没定上下限
        click("step_judge");  // 20261125 ZJH 自带判定：点步骤条选中它
        auto* pTable = find<QTableWidget>("judgeTable");
        QVERIFY(pTable && pTable->rowCount() >= 2);
        QVERIFY(find<QLabel>("stepHint")->text().contains(QStringLiteral("定上下限")));
        // 20261119 ZJH 12. 按最近 20 件定：上下限填好；每项通过；判定变绿；这一帧 OK
        click("act_autolimits");
        QCOMPARE(stepState("step_judge"), QStringLiteral("done"));
        QCOMPARE(find<QLabel>("frameVerdict")->text(), QStringLiteral("这一帧：OK"));
        // 20261119 ZJH 13. 发送结果：右栏显示会写哪些寄存器
        click("step_output");  // 20261125 ZJH 自带发送结果：点步骤条选中它
        QVERIFY(find<QLabel>("sendRegs")->text().contains(QStringLiteral("结果码")));
        // 20261119 ZJH 14. 测试连通：输出变绿；运行变绿
        click("act_testplc");
        QCOMPARE(stepState("step_output"), QStringLiteral("done"));
        QCOMPARE(stepState("step_run"), QStringLiteral("done"));
        qInfo() << "主线 1 点击次数" << m_nClicks;
        QVERIFY2(m_nClicks <= 15, qPrintable(QString::number(m_nClicks)));
    }

    // 20261119 ZJH 启动：切到生产；图在刷新；计数在涨；生产中切调机被拦
    void production() {
        m_pCtrl->setProductionIntervalMs(150);
        QTest::mouseClick(find<QAbstractButton>("btnStart"), Qt::LeftButton);
        QVERIFY(m_pCtrl->running());
        QVERIFY(find("productionView")->isVisible());
        const int nShot = m_pCtrl->currentShotId();
        QTRY_VERIFY_WITH_TIMEOUT(m_pCtrl->stat(nShot).nOk + m_pCtrl->stat(nShot).nNg >= 5, 15000);
        snap("production");
        QTest::mouseClick(find<QAbstractButton>("btnModeSetup"), Qt::LeftButton);
        QVERIFY(m_pCtrl->mode() == AppController::Mode::Production);  // 20261119 ZJH 被拦
        QTest::mouseClick(find<QAbstractButton>("btnStop"), Qt::LeftButton);
        QVERIFY(!m_pCtrl->running());
        QVERIFY(m_pCtrl->stat(nShot).nOk >= 3);  // 20261119 ZJH 良品大多 OK
        QTest::mouseClick(find<QAbstractButton>("btnModeSetup"), Qt::LeftButton);
        QVERIFY(m_pCtrl->mode() == AppController::Mode::Setup);
    }

    // 20261119 ZJH 拖走卡尺 → NG，原因指到卡尺；Ctrl+Z → 回到 OK
    void dragCaliperAwayAndUndo() {
        const Shot* pShot = m_pCtrl->currentShot();
        int nCaliper = 0;
        for (const ToolEntry& tool : pShot->listTools) {
            if (tool.strType == QStringLiteral("caliper")) {
                nCaliper = tool.nId;
            }
        }
        m_pCtrl->selectTool(nCaliper);
        QString strErr;
        QVERIFY(m_pCtrl->grab(strErr));  // 20261119 ZJH 换一帧良品
        QCOMPARE(m_pCtrl->result()->eVerdict, Verdict::Ok);
        auto* pCanvas = find<ImageCanvas>("canvas");
        const ToolRun* pRun = m_pCtrl->toolRun(nCaliper);
        QVERIFY(pRun && pRun->result.listGraphics.size() == 2);
        // 20261119 ZJH 从卡尺中心拖开 150 像素
        const ParamSet params = m_pCtrl->paramsOf(*findTool(m_pCtrl->doc()->project, nCaliper));
        const ToolRun* pLoc = m_pCtrl->toolRun(pShot->listTools[1].nId);
        const PlacedPoint ptCal = toImage(pLoc->result.pose, params.number("x"), params.number("y"));
        const QPoint ptFrom = pCanvas->toWidget(QPointF(ptCal.dX, ptCal.dY)).toPoint();
        QTest::mousePress(pCanvas, Qt::LeftButton, {}, ptFrom);
        QTest::mouseMove(pCanvas, ptFrom + QPoint(40, 10));
        QTest::mouseMove(pCanvas, ptFrom + QPoint(80, 25));
        QTest::mouseMove(pCanvas, ptFrom + QPoint(150, 40));
        QTest::mouseRelease(pCanvas, Qt::LeftButton, {}, ptFrom + QPoint(150, 40));
        snap("dragged");
        QCOMPARE(m_pCtrl->result()->eVerdict, Verdict::Ng);
        QVERIFY2(m_pCtrl->result()->strReason.contains(QStringLiteral("卡尺")),
                 qPrintable(m_pCtrl->result()->strReason));
        m_pWindow->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(m_pWindow.get()));
        QTest::keyClick(m_pWindow.get(), Qt::Key_Z, Qt::ControlModifier);
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->result()->eVerdict, Verdict::Ok);  // 20261119 ZJH 一次 Ctrl+Z 撤回整次拖动
    }

    // 20261119 ZJH 新建品种 φ12 大件、相机换大件 → 定位变红，提示模板是另一品种训的；重做后变绿；切回 φ8 不用动就是 OK
    void recipes() {
        QString strErr;
        const int nSmall = m_pCtrl->currentRecipeNo();
        auto* pCombo = find<QComboBox>("recipeCombo");
        const int nNewIndex = pCombo->findData(0);
        QVERIFY(nNewIndex >= 0);
        pCombo->setCurrentIndex(nNewIndex);
        Q_EMIT pCombo->activated(nNewIndex);
        QCoreApplication::processEvents();
        find<QLineEdit>("dlgNewRecipeName")->setText(QStringLiteral("φ12 大件"));
        QTest::mouseClick(find<QAbstractButton>("btnCreateRecipe"), Qt::LeftButton);
        QVERIFY(m_pCtrl->currentRecipeNo() != nSmall);
        const int nCameraId = m_pCtrl->currentShot()->acquire.listCameraIds.first();
        QVERIFY(m_pCtrl->setCameraSource(nCameraId, QStringLiteral("synth:φ12 大件"), strErr));
        QVERIFY(m_pCtrl->grab(strErr));
        QCOMPARE(stepState("step_locate"), QStringLiteral("bad"));
        QVERIFY2(find<QLabel>("stepHint")->text().contains(QStringLiteral("别的品种")),
                 qPrintable(find<QLabel>("stepHint")->text()));
        snap("recipe_big_untrained");
        // 20261119 ZJH 重新训练、重新摆框、重新定上下限
        const QList<ToolEntry> listTools = m_pCtrl->currentShot()->listTools;
        for (const ToolEntry& tool : listTools) {
            if (tool.strType == QStringLiteral("shape")) {
                QVERIFY(m_pCtrl->runAction(tool.nId, "fitbox", strErr));
                QVERIFY2(m_pCtrl->runAction(tool.nId, "train", strErr), qPrintable(strErr));
            } else if (tool.strType == QStringLiteral("circle")) {
                QVERIFY2(m_pCtrl->runAction(tool.nId, "snap", strErr), qPrintable(strErr));
            } else if (tool.strType == QStringLiteral("caliper")) {
                QVERIFY2(m_pCtrl->runAction(tool.nId, "autopair", strErr), qPrintable(strErr));
            } else if (tool.strType == QStringLiteral("judge")) {
                QVERIFY2(m_pCtrl->runAction(tool.nId, "autolimits", strErr), qPrintable(strErr));
            }
        }
        QCOMPARE(stepState("step_locate"), QStringLiteral("done"));
        QCOMPARE(m_pCtrl->result()->eVerdict, Verdict::Ok);
        // 20261119 ZJH 切回 φ8：相机换回小件，不用动任何参数就是 OK
        QVERIFY(m_pCtrl->switchRecipe(nSmall, strErr));
        QVERIFY(m_pCtrl->setCameraSource(nCameraId, QStringLiteral("synth:φ8 小件"), strErr));
        QVERIFY(m_pCtrl->grab(strErr));
        QCOMPARE(m_pCtrl->result()->eVerdict, Verdict::Ok);
        snap("recipe_back_small");
    }

    // 20261119 ZJH 1024×700 不出横向滚动、顶栏不折行；悬停说明遍历
    void layoutAndTooltips() {
        m_pWindow->resize(1024, 700);
        QCoreApplication::processEvents();
        snap("1024x700");
        QWidget* pTopBar = find("topBar");
        QVERIFY2(pTopBar->sizeHint().width() <= 1024, qPrintable(QString::number(pTopBar->sizeHint().width())));
        QVERIFY(pTopBar->height() <= 60);
        for (QScrollArea* pScroll : m_pWindow->findChildren<QScrollArea*>()) {
            if (pScroll->isVisible()) {
                QVERIFY2(!pScroll->horizontalScrollBar()->isVisible(), qPrintable(pScroll->objectName()));
            }
        }
        // 20261119 ZJH 所有可见的可交互控件都要有悬停说明
        QStringList listMissing;
        for (QWidget* pWidget : m_pWindow->findChildren<QWidget*>()) {
            const bool bInteractive = qobject_cast<QAbstractButton*>(pWidget) || qobject_cast<QComboBox*>(pWidget) ||
                                      qobject_cast<QLineEdit*>(pWidget) || qobject_cast<QAbstractSpinBox*>(pWidget) ||
                                      qobject_cast<QAbstractItemView*>(pWidget);
            // 20261119 ZJH 控件内部的子部件（如下拉框里的编辑框、表头）不算
            if (bInteractive && pWidget->isVisible() && !pWidget->objectName().isEmpty() &&
                !pWidget->objectName().startsWith(QStringLiteral("qt_")) && pWidget->toolTip().isEmpty()) {
                listMissing << pWidget->objectName();
            }
        }
        QVERIFY2(listMissing.isEmpty(), qPrintable(listMissing.join(',')));
        m_pWindow->resize(1440, 860);
    }

    // 20261119 ZJH 撤销到头 → 回到没有方案；重做到头 → 文件与撤销前逐字节相同
    void undoAllRedoAll() {
        QString strErr;
        QVERIFY(m_pCtrl->session().flush(strErr));
        const QString strDir = m_pCtrl->session().projectDir();
        const QMap<QString, QByteArray> mapBefore = filesIn(strDir);
        QVERIFY(!mapBefore.isEmpty());
        int nUndo = 0;
        while (m_pCtrl->undo()) {
            ++nUndo;
        }
        QVERIFY(!m_pCtrl->hasProject());
        QVERIFY(find("btnNewProject")->isVisible());
        QVERIFY(!find<QAbstractButton>("btnUndo")->isVisible() || !find<QAbstractButton>("btnUndo")->isEnabled());
        int nRedo = 0;
        while (m_pCtrl->redo()) {
            ++nRedo;
        }
        QCOMPARE(nRedo, nUndo);
        QVERIFY(m_pCtrl->session().flush(strErr));
        QCOMPARE(filesIn(strDir), mapBefore);
    }

    void cleanupTestCase() {
        m_pCtrl->stop();
        m_pWindow.reset();
        m_pCtrl.reset();
    }
};

QTEST_MAIN(TstUiMainline)
#include "tst_ui_mainline.moc"
