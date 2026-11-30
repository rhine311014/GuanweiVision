// 20261128 ZJH 生产画面收起、展开（用户 2026-11-28：图两边空白太多；下面的 CPK 要能藏、能看折线图和柱状图；
// 右边也要能藏；运行和停止放在顶部）：
// 统计标题栏切表格 / 折线图 / 柱状图、整块收起；右栏把手收起后顶栏显示全线判定；停线时右栏一直开着；
// 收没收起、看哪种图记在数据目录的 ui.json 里，重开照旧；图块按图的比例排，图两边不留空；启动、停止在顶栏左边
// 20261128 ZJH 用户 2026-11-28：图块各有一个框、顶上单独一条标题栏写工位拍照位；双击图块上面的标题栏弹那个工位拍照位的报警和记录
// 20261128 ZJH 用户 2026-11-28：一个工位的要在一起，不要一字排开：每个工位一个框，框顶右边写这个工位的状态
// （右栏顶上的大字去掉）；测量和 CPK 照旧在最底下汇总；右栏有明显的〔隐藏〕，收起后把手写〔展开〕；窄屏时底下的表缺省收起
#include <QtTest>

#include <QAbstractButton>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QHeaderView>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QListWidget>
#include <QScrollBar>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <cstdlib>

#include "AppController.h"
#include "ImageCanvas.h"
#include "MainWindow.h"
#include "MeasureChart.h"
#include "ProductionView.h"
#include "Theme.h"
#include "gw/core/ModelEdit.h"

using namespace gw;

class TstUiProdPanels : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_tmp;  // 20261128 ZJH 数据根
    std::unique_ptr<AppController> m_pCtrl;
    std::unique_ptr<MainWindow> m_pWindow;
    int m_nShot = 0;

    // 20261128 ZJH 唯一那个工位的 id
    int stationId() const { return m_pCtrl->doc()->project.listStations.first().nId; }

    // 20261128 ZJH 这个工位框里的测量与 CPK（对象名后面带工位 id：measureTable_1 这样）
    QString st(const char* pName) const { return QStringLiteral("%1_%2").arg(QLatin1String(pName)).arg(stationId()); }

    template <typename W = QWidget>
    W* find(const QString& strName) {
        return m_pWindow->findChild<W*>(strName);
    }

    void click(const QString& strName) {
        auto* pButton = find<QAbstractButton>(strName);
        QVERIFY2(pButton && pButton->isVisible(), qPrintable(strName));
        QTest::mouseClick(pButton, Qt::LeftButton);
        QCoreApplication::processEvents();
    }

    // 20261128 ZJH 数据根里的 ui.json
    QJsonObject uiJson() {
        QFile file(QDir(m_pCtrl->dataRoot()).filePath(QStringLiteral("ui.json")));
        if (!file.open(QIODevice::ReadOnly)) {
            return {};
        }
        return QJsonDocument::fromJson(file.readAll()).object();
    }

private Q_SLOTS:
    // 20261128 ZJH 一个工位一台相机：图像源 + 假测量（1.0 mm）+ 判定（0.5 ~ 1.5，OK）；生产跑几拍再停
    void initTestCase() {
        QVERIFY(m_tmp.isValid());
        applyTheme(*qApp);
        m_pCtrl = std::make_unique<AppController>(m_tmp.filePath("data"), nullptr, true);
        m_pWindow = std::make_unique<MainWindow>(*m_pCtrl);
        m_pWindow->resize(1440, 860);
        m_pWindow->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_pWindow.get()));
        QString strErr;
        QVERIFY2(m_pCtrl->newProject("收起展开", "品种1", {{"工位1", 1}}, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        m_nShot = m_pCtrl->currentShotId();
        int nFake = 0;
        QVERIFY2(m_pCtrl->session().execute(
                     "加假工具",
                     [&](Document& doc, QString& e) {
                         nFake = insertTool(doc, m_nShot, findShot(doc.project, m_nShot)->listTools[0].nId, "fake",
                                            "测量", e);
                         return nFake > 0 && setToolParams(doc, 1, nFake,
                                                           JsonNode::object({{"value", JsonNode::number(1.0)},
                                                                             {"unit", JsonNode::string("mm")}}),
                                                           e);
                     },
                     strErr),
                 qPrintable(strErr));
        m_pCtrl->gotoStep(QStringLiteral("判定"));
        QCOMPARE(m_pCtrl->currentTool()->strType, QStringLiteral("judge"));
        QVERIFY2(
            m_pCtrl->setParam(
                m_pCtrl->currentToolId(), "limits",
                JsonNode::object({{QStringLiteral("%1.value").arg(nFake),
                                   JsonNode::object({{"lo", JsonNode::number(0.5)}, {"hi", JsonNode::number(1.5)}})}}),
                strErr),
            qPrintable(strErr));
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Production, strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        // 20261128 ZJH 启动、停止在顶栏左边：紧跟在生产、调机后面（在撤销前面）
        auto* pStart = find("btnStart");
        QVERIFY(pStart && pStart->isVisible());
        QVERIFY(pStart->x() > find("btnModeSetup")->x() && pStart->x() < find("btnUndo")->x());
        m_pCtrl->setProductionIntervalMs(30);
        click(QStringLiteral("btnStart"));
        QVERIFY(m_pCtrl->running());
        QTRY_VERIFY_WITH_TIMEOUT(m_pCtrl->stat(m_nShot).nOk >= 5, 20000);
        click(QStringLiteral("btnStop"));
        QVERIFY(!m_pCtrl->running());
    }

    // 20261128 ZJH 缺省：统计展开看表格，右栏展开，顶栏不显示全线判定；没点过不写 ui.json
    void defaults() {
        QVERIFY(find("measurePanel")->isVisible());
        QVERIFY(find(st("measureTable"))->isVisible());
        QVERIFY(!find<QTableWidget>(st("measureTable"))->verticalScrollBar()->isVisible());  // 20261128 ZJH 8 行放全
        QVERIFY(!find(st("measureChart"))->isVisible());
        // 20261128 ZJH 测量表在这个工位的框里（用户 2026-11-28：CPK 按工位统计）
        QVERIFY(find(QStringLiteral("stationGroup_%1").arg(stationId()))->isAncestorOf(find(st("measureTable"))));
        QVERIFY(find<QAbstractButton>("btnMeasureTable")->isChecked());
        QVERIFY(find("prodSide")->isVisible());
        QVERIFY(!find("lineBadge")->isVisible());
        QVERIFY(!QFileInfo::exists(QDir(m_pCtrl->dataRoot()).filePath(QStringLiteral("ui.json"))));
        for (const char* pName :
             {"btnMeasureTable", "btnMeasureLine", "btnMeasureBar", "btnMeasureFold", "btnSideToggle", "btnSideHide"}) {
            QVERIFY2(!find(QString::fromLatin1(pName))->toolTip().isEmpty(), pName);
        }
        // 20261128 ZJH 用户 2026-11-28：右栏顶上不放大字；状态在工位框顶那一行右边（只有一个工位也有框）
        QVERIFY(!find("lineVerdict")->isVisible());
        auto* pGroup = find(QStringLiteral("stationGroup_%1").arg(stationId()));
        auto* pVerdict = find<QLabel>(QStringLiteral("stationVerdict_%1").arg(stationId()));
        QVERIFY(pGroup && pVerdict && pVerdict->isVisible() && pGroup->isAncestorOf(pVerdict));
        QVERIFY(!pVerdict->toolTip().isEmpty());
        QCOMPARE(pVerdict->text(), QStringLiteral("未启动"));
        QVERIFY(pGroup->isAncestorOf(find(QStringLiteral("tile_%1").arg(m_nShot))));
        // 20261128 ZJH 和工位名在同一行，在图块上面
        auto* pTitle = find(QStringLiteral("stationTitle_%1").arg(stationId()));
        QVERIFY(std::abs(pTitle->mapTo(pGroup, QPoint(0, pTitle->height() / 2)).y() -
                         pVerdict->mapTo(pGroup, QPoint(0, pVerdict->height() / 2)).y()) <= 4);
        QVERIFY(pVerdict->mapTo(pGroup, QPoint(0, 0)).x() > pTitle->mapTo(pGroup, QPoint(0, 0)).x());
        QVERIFY(pVerdict->mapTo(pGroup, QPoint(0, pVerdict->height())).y() <=
                find(QStringLiteral("tile_%1").arg(m_nShot))->mapTo(pGroup, QPoint(0, 0)).y());
    }

    // 20261128 ZJH 右栏〔隐藏〕：一点就收，把手上写〔展开〕，点把手又出来；都记进 ui.json
    void hideButton() {
        click(QStringLiteral("btnSideHide"));
        QVERIFY(!find("prodSide")->isVisible());
        auto* pToggle = find<QAbstractButton>("btnSideToggle");
        QVERIFY2(pToggle->text().contains(QStringLiteral("展")), qPrintable(pToggle->text()));
        QCOMPARE(uiJson().value(QStringLiteral("sideShown")).toBool(true), false);
        click(QStringLiteral("btnSideToggle"));
        QVERIFY(find("prodSide")->isVisible());
        QVERIFY(find("btnSideHide")->isVisible());
        QCOMPARE(uiJson().value(QStringLiteral("sideShown")).toBool(false), true);
    }

    // 20261128 ZJH 用户 2026-11-28：窄屏时底下的表缺省收起。窗口不到 800 高算窄屏；窄屏、宽屏各记各的，窗口变回来照宽屏的
    void narrowScreen() {
        m_pWindow->resize(1024, 700);
        QCoreApplication::processEvents();
        QTRY_VERIFY(!find(st("measureStack"))->isVisible());
        QVERIFY(find("measureHead")->isVisible());
        QCOMPARE(find<QAbstractButton>("btnMeasureFold")->text(), QStringLiteral("展开 ▴"));
        click(QStringLiteral("btnMeasureFold"));
        QVERIFY(find(st("measureStack"))->isVisible());
        QCOMPARE(uiJson().value(QStringLiteral("measureShownNarrow")).toBool(false), true);
        QCOMPARE(uiJson().value(QStringLiteral("measureShown")).toBool(false), true);  // 20261128 ZJH 宽屏的不动
        click(QStringLiteral("btnMeasureFold"));
        QVERIFY(!find(st("measureStack"))->isVisible());
        QCOMPARE(uiJson().value(QStringLiteral("measureShownNarrow")).toBool(true), false);
        m_pWindow->resize(1440, 860);
        QCoreApplication::processEvents();
        QTRY_VERIFY(find(st("measureStack"))->isVisible());
        QCOMPARE(find<QAbstractButton>("btnMeasureFold")->text(), QStringLiteral("收起 ▾"));
    }

    // 20261128 ZJH 切折线图、柱状图：图表换上来，每项一格，带最近几件的值和上下限；记进 ui.json
    void switchCharts() {
        click(QStringLiteral("btnMeasureLine"));
        auto* pChart = find<MeasureChart>(st("measureChart"));
        QVERIFY(pChart->isVisible());
        QVERIFY(!find(st("measureTable"))->isVisible());
        QCOMPARE(pChart->kind(), MeasureChart::Kind::Line);
        QCOMPARE(pChart->series().size(), 1);
        const ChartSeries& series = pChart->series().front();
        QVERIFY2(series.listValues.size() >= 5, qPrintable(QString::number(series.listValues.size())));
        QVERIFY(series.bLimits && series.dLo == 0.5 && series.dHi == 1.5);
        QCOMPARE(series.strUnit, QStringLiteral("mm"));
        QVERIFY(find<QAbstractButton>("btnMeasureLine")->isChecked());
        QVERIFY(!find<QAbstractButton>("btnMeasureTable")->isChecked());
        QCOMPARE(uiJson().value(QStringLiteral("measureView")).toString(), QStringLiteral("line"));
        click(QStringLiteral("btnMeasureBar"));
        QCOMPARE(pChart->kind(), MeasureChart::Kind::Bar);
        QVERIFY(pChart->isVisible());
        QCOMPARE(uiJson().value(QStringLiteral("measureView")).toString(), QStringLiteral("bar"));
        QVERIFY(!pChart->grab().isNull());  // 20261128 ZJH 画得出来
    }

    // 20261128 ZJH 整块收起：表格、图表都不见，标题栏还在（点得回来）；图变高
    void foldMeasure() {
        auto* pCanvas = find<ImageCanvas>(QStringLiteral("tileCanvas_%1").arg(m_nShot));
        const int nHeightBefore = pCanvas->height();
        click(QStringLiteral("btnMeasureFold"));
        QVERIFY(!find(st("measureStack"))->isVisible());
        QVERIFY(find("measureHead")->isVisible());
        QCOMPARE(uiJson().value(QStringLiteral("measureShown")).toBool(true), false);
        QTRY_VERIFY(pCanvas->height() > nHeightBefore);
        // 20261128 ZJH 收起着点〔表格〕：顺手展开
        click(QStringLiteral("btnMeasureTable"));
        QVERIFY(find(st("measureStack"))->isVisible() && find(st("measureTable"))->isVisible());
        QCOMPARE(uiJson().value(QStringLiteral("measureShown")).toBool(false), true);
        click(QStringLiteral("btnMeasureFold"));
        click(QStringLiteral("btnMeasureFold"));
        QVERIFY(find(st("measureStack"))->isVisible());
        // 20261128 ZJH 换回柱状图走后面（remembered 按柱状图查重开照旧）
        click(QStringLiteral("btnMeasureBar"));
        QCOMPARE(uiJson().value(QStringLiteral("measureView")).toString(), QStringLiteral("bar"));
    }

    // 20261128 ZJH 右栏收起：顶栏显示全线判定（和右栏大字一样）；切到调机不显示；再展开就不显示
    void foldSide() {
        auto* pCanvas = find<ImageCanvas>(QStringLiteral("tileCanvas_%1").arg(m_nShot));
        const int nWidthBefore = find("tileArea")->width();
        click(QStringLiteral("btnSideToggle"));
        QVERIFY(!find("prodSide")->isVisible());
        auto* pBadge = find<QLabel>("lineBadge");
        QVERIFY(pBadge->isVisible() && !pBadge->toolTip().isEmpty());
        QCOMPARE(pBadge->text(), find<QLabel>("lineVerdict")->text());
        QCOMPARE(pBadge->text(), QStringLiteral("未启动"));
        QCOMPARE(uiJson().value(QStringLiteral("sideShown")).toBool(true), false);
        QTRY_VERIFY(find("tileArea")->width() > nWidthBefore);
        // 20261128 ZJH 顶栏不比 1024 宽（加了这个小标签也是）
        QVERIFY2(find("topBar")->sizeHint().width() <= 1024,
                 qPrintable(QString::number(find("topBar")->sizeHint().width())));
        // 20261128 ZJH 小标签占了撤销、重做的位置：显示它时这两个藏掉（待确认 U7）
        QVERIFY(!find("btnUndo")->isVisible() && !find("btnRedo")->isVisible());
        // 20261128 ZJH 图块按图的比例排：图被高度卡着时两边不空（空出来的挪到整块外面）
        QVERIFY(pCanvas->hasImage());
        const QSize sizeImage = pCanvas->imageSize();
        QTRY_VERIFY2(pCanvas->width() <= pCanvas->height() * sizeImage.width() / sizeImage.height() + 8,
                     qPrintable(QStringLiteral("图块 %1x%2，图 %3x%4")
                                    .arg(pCanvas->width())
                                    .arg(pCanvas->height())
                                    .arg(sizeImage.width())
                                    .arg(sizeImage.height())));
        // 20261128 ZJH 生产中顶栏的判定跟着变
        click(QStringLiteral("btnStart"));
        QTRY_VERIFY_WITH_TIMEOUT(pBadge->text() == QStringLiteral("OK"), 10000);
        // 20261128 ZJH 工位框顶的状态也跟着变
        auto* pStationVerdict = find<QLabel>(QStringLiteral("stationVerdict_%1").arg(stationId()));
        QTRY_COMPARE(pStationVerdict->text(), QStringLiteral("OK"));
        QCOMPARE(pStationVerdict->property("state").toString(), QStringLiteral("ok"));
        QCOMPARE(pBadge->property("state").toString(), QStringLiteral("ok"));
        click(QStringLiteral("btnStop"));
        QTRY_COMPARE(pBadge->text(), QStringLiteral("未启动"));
        QString strErr;
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Setup, strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        QVERIFY(!pBadge->isVisible());
        QVERIFY(find("btnUndo")->isVisible() && find("btnRedo")->isVisible());  // 20261128 ZJH 调机照旧有
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Production, strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        QVERIFY(pBadge->isVisible());
        QVERIFY(!find("btnUndo")->isVisible());
    }

    // 20261128 ZJH 图块一个框、标题栏在框里顶上写工位拍照位；双击标题栏弹这个工位拍照位的报警和记录（双击图不弹，图照旧复位）：
    // 记录是这个拍照位最近的（新的在上面，选中最新一条有详细）；再双击换一个新的（只开一个）；关掉就没了
    void shotDetail() {
        auto* pTile = find(QStringLiteral("tile_%1").arg(m_nShot));
        QVERIFY(pTile && pTile->property("tileCell").toBool());
        auto* pTitle = find<QLabel>(QStringLiteral("tileTitle_%1").arg(m_nShot));
        QCOMPARE(pTitle->property("tileHead").toString(), QStringLiteral("bar"));
        QVERIFY2(pTitle->text().startsWith(QStringLiteral("工位1 · ")), qPrintable(pTitle->text()));
        QVERIFY(pTitle->toolTip().contains(QStringLiteral("双击")));
        QVERIFY(pTile->isAncestorOf(pTitle) &&
                pTitle->geometry().bottom() <= find(QStringLiteral("tileCanvas_%1").arg(m_nShot))->y());
        // 20261128 ZJH 用户 2026-11-28 定：双击图不弹
        auto* pCanvas = find<ImageCanvas>(QStringLiteral("tileCanvas_%1").arg(m_nShot));
        QVERIFY(!pCanvas->toolTip().contains(QStringLiteral("双击看")));
        QTest::mouseDClick(pCanvas, Qt::LeftButton);
        QCoreApplication::processEvents();
        QVERIFY(!find("shotDetail"));
        QTest::mouseDClick(pTitle, Qt::LeftButton);
        QCoreApplication::processEvents();
        auto* pDlg = find<QDialog>("shotDetail");
        QVERIFY(pDlg && pDlg->isVisible());
        const QString strHead = find<QLabel>("shotDetailHead")->text();
        QVERIFY2(strHead.contains(QStringLiteral("工位1 · ")) &&
                     strHead.contains(QStringLiteral("OK %1").arg(m_pCtrl->stat(m_nShot).nOk)),
                 qPrintable(strHead));
        auto* pTabs = find<QTabWidget>("shotDetailTabs");
        QCOMPARE(pTabs->count(), 2);
        QCOMPARE(pTabs->tabText(0), QStringLiteral("报警"));
        QCOMPARE(pTabs->tabText(1), QStringLiteral("记录"));
        QVERIFY(find<QListWidget>("shotDetailAlarms")->count() >= 1);  // 20261128 ZJH 没有报警也写一行“没有报警”
        pTabs->setCurrentIndex(1);
        m_pCtrl->recordDb().flush(3000);
        auto* pRecords = find<QTableWidget>("shotDetailRecords");
        QTRY_VERIFY_WITH_TIMEOUT(pRecords->rowCount() >= 5, 5000);
        QCOMPARE(pRecords->item(0, 1)->text(), QStringLiteral("OK"));
        QCOMPARE(pRecords->currentRow(), 0);
        QVERIFY(!find<QLabel>("shotDetailRecord")->text().isEmpty());
        for (const char* pName : {"shotDetailHead", "shotDetailAlarms", "shotDetailRecords", "shotDetailRecord",
                                  "shotDetailCount", "shotDetailClose"}) {
            QVERIFY2(!find(QString::fromLatin1(pName))->toolTip().isEmpty(), pName);
        }
        // 20261128 ZJH 再双击一次：只开一个
        QTest::mouseDClick(pTitle, Qt::LeftButton);
        QTRY_COMPARE(m_pWindow->findChildren<QDialog*>(QStringLiteral("shotDetail")).size(), 1);
        click(QStringLiteral("shotDetailClose"));
        QTRY_VERIFY(!find("shotDetail"));
    }

    // 20261128 ZJH 重开照旧：另建一个生产画面读同一个数据根，右栏收着、看柱状图
    void remembered() {
        ProductionView view(*m_pCtrl);
        view.refresh();  // 20261128 ZJH 测量在拍照位卡片里：建了卡片才有
        QVERIFY(!view.sideShown());
        auto* pChart = view.findChild<MeasureChart*>(st("measureChart"));
        QVERIFY(pChart && pChart->kind() == MeasureChart::Kind::Bar);
        QVERIFY(!view.findChild<QWidget*>(QStringLiteral("prodSide"))->isVisibleTo(&view));
        auto* pStack = view.findChild<QStackedWidget*>(st("measureStack"));
        QVERIFY(pStack->isVisibleTo(&view) && pStack->currentWidget() == pChart);
        // 20261128 ZJH ui.json 坏了：按缺省
        {
            QFile file(QDir(m_pCtrl->dataRoot()).filePath(QStringLiteral("ui.json")));
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            file.write("不是 JSON");
        }
        QFile::remove(QDir(m_pCtrl->dataRoot()).filePath(QStringLiteral("ui.json.bak")));
        ProductionView viewBroken(*m_pCtrl);
        viewBroken.refresh();
        QVERIFY(viewBroken.sideShown());
        QCOMPARE(viewBroken.findChild<MeasureChart*>(st("measureChart"))->kind(), MeasureChart::Kind::Line);
        QCOMPARE(viewBroken.findChild<QStackedWidget*>(st("measureStack"))->currentIndex(), 0);
    }

    // 20261128 ZJH 用户 2026-11-28：“一个字符识别要什么 CPK”：没定上下限的项（字符识别字数、匹配分数这类）
    // 不进底下的测量表和图表（统计页签同一个规矩）。放在停线那条前面（那条把相机换成空文件夹，之后跑不出图）
    void onlyMeasuredItems() {
        QString strErr;
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Setup, strErr), qPrintable(strErr));
        int nFree = 0;
        QVERIFY2(m_pCtrl->session().execute(
                     "加没上下限的假工具",
                     [&](Document& doc, QString& e) {
                         const Shot* pShot = findShot(doc.project, m_nShot);
                         nFree = insertTool(doc, m_nShot, pShot->listTools[0].nId, "fake", "无限", e);
                         return nFree > 0 && setToolParams(doc, 1, nFree,
                                                           JsonNode::object({{"value", JsonNode::number(3.0)},
                                                                             {"unit", JsonNode::string("个")}}),
                                                           e);
                     },
                     strErr),
                 qPrintable(strErr));
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Production, strErr), qPrintable(strErr));
        const int nBefore = m_pCtrl->stat(m_nShot).nOk + m_pCtrl->stat(m_nShot).nNg;
        click(QStringLiteral("btnStart"));
        QTRY_VERIFY_WITH_TIMEOUT(m_pCtrl->stat(m_nShot).nOk + m_pCtrl->stat(m_nShot).nNg >= nBefore + 3, 20000);
        click(QStringLiteral("btnStop"));
        QCoreApplication::processEvents();
        auto* pMeasure = find<QTableWidget>(st("measureTable"));
        QCOMPARE(pMeasure->columnCount(), 1);
        QVERIFY2(!pMeasure->horizontalHeaderItem(0)->text().contains(QStringLiteral("无限")),
                 qPrintable(pMeasure->horizontalHeaderItem(0)->text()));
        QCOMPARE(find<MeasureChart>(st("measureChart"))->series().size(), 1);
    }

    // 20261128 ZJH 停线时右栏一直开着（复位在右栏上），复位以后照记下的收回去
    void stoppedKeepsSide() {
        QVERIFY(!find("prodSide")->isVisible());
        QString strErr;
        QDir().mkpath(m_tmp.filePath("empty"));
        const int nCamera = m_pCtrl->currentShot()->acquire.listCameraIds.first();
        QVERIFY2(m_pCtrl->setCameraSource(nCamera, m_tmp.filePath("empty"), strErr), qPrintable(strErr));
        click(QStringLiteral("btnStart"));
        QTRY_VERIFY_WITH_TIMEOUT(m_pCtrl->lineStopped(), 20000);
        QTRY_VERIFY(find("prodSide")->isVisible());
        QVERIFY(find("btnReset")->isVisible());
        QVERIFY(!find("lineBadge")->isVisible());
        click(QStringLiteral("btnReset"));
        QVERIFY(!m_pCtrl->lineStopped());
        QTRY_VERIFY(!find("prodSide")->isVisible());
        QVERIFY(find("lineBadge")->isVisible());
        // 20261128 ZJH 展开回去，ui.json 跟着改
        click(QStringLiteral("btnSideToggle"));
        QVERIFY(find("prodSide")->isVisible());
        QCOMPARE(uiJson().value(QStringLiteral("sideShown")).toBool(false), true);
    }

    // 20261128 ZJH 双击图块看报警：只列写了这个拍照位或它的相机的报警（新的在上面），别的报警不列
    void detailAlarms() {
        const Shot* pShot = m_pCtrl->currentShot();
        const Camera* pCamera = findCamera(m_pCtrl->doc()->project, pShot->acquire.listCameraIds.first());
        QVERIFY(pShot && pCamera);
        QStringList
            listMine;  // 20261128 ZJH 照规则该列的（名字后面不跟数字；这里只有一个拍照位、一台相机，直接按包含认）
        for (const AppController::Alarm& alarm : m_pCtrl->alarms()) {
            if (alarm.strText.contains(pShot->strName) || alarm.strText.contains(pCamera->strName)) {
                listMine.prepend(alarm.strText);
            }
        }
        QTest::mouseDClick(find(QStringLiteral("tileTitle_%1").arg(m_nShot)), Qt::LeftButton);
        QCoreApplication::processEvents();
        auto* pAlarms = find<QListWidget>("shotDetailAlarms");
        QVERIFY(pAlarms);
        if (listMine.isEmpty()) {
            QCOMPARE(pAlarms->count(), 1);
            QCOMPARE(pAlarms->item(0)->text(), QStringLiteral("这个拍照位没有报警"));
        } else {
            QCOMPARE(pAlarms->count(), listMine.size());
            QVERIFY2(pAlarms->item(0)->text().contains(listMine.first()), qPrintable(pAlarms->item(0)->text()));
        }
        click(QStringLiteral("shotDetailClose"));
        QTRY_VERIFY(!find("shotDetail"));
    }

    // 20261128 ZJH 几个工位：每个工位一个框（顶上写工位名、右边写状态），它的拍照位图块都在自己的框里，不和别的工位混排。
    // 用户 2026-11-28：CPK 按工位统计。测量表在这个工位框里的底下、和框一样宽，只列这个工位的项；
    // 没有尺寸测量项的工位不显示表
    void stationGroups() {
        QString strErr;
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Setup, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->newProject("两个工位", "品种1", {{"工位A", 1}, {"工位B", 2}}, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Production, strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        const Project& project = m_pCtrl->doc()->project;
        QCOMPARE(project.listStations.size(), 2);
        for (const Station& station : project.listStations) {
            auto* pGroup = find(QStringLiteral("stationGroup_%1").arg(station.nId));
            QVERIFY2(pGroup && pGroup->isVisible() && pGroup->property("stationGroup").toBool(),
                     qPrintable(station.strName));
            auto* pTitle = find<QLabel>(QStringLiteral("stationTitle_%1").arg(station.nId));
            QVERIFY(pTitle && pGroup->isAncestorOf(pTitle) && !pTitle->toolTip().isEmpty());
            QCOMPARE(pTitle->text(), station.strName);
            for (const Shot& shot : station.listShots) {
                auto* pTile = find(QStringLiteral("tile_%1").arg(shot.nId));
                QVERIFY(pTile && pGroup->isAncestorOf(pTile));
            }
            auto* pVerdict = find<QLabel>(QStringLiteral("stationVerdict_%1").arg(station.nId));
            QVERIFY(pVerdict && pGroup->isAncestorOf(pVerdict) && pVerdict->isVisible());
        }
        // 20261128 ZJH 两个工位的框不重叠
        const QWidget* pA = find(QStringLiteral("stationGroup_%1").arg(project.listStations[0].nId));
        const QWidget* pB = find(QStringLiteral("stationGroup_%1").arg(project.listStations[1].nId));
        QVERIFY(!pA->geometry().intersects(pB->geometry()));
        // 20261128 ZJH 工位A 的拍照位加一项尺寸测量（0.5 ~ 1.5），工位B 不加；跑一拍
        const int nIdA = project.listStations[0].nId;
        const int nIdB = project.listStations[1].nId;
        const int nShotA = project.listStations[0].listShots.first().nId;
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Setup, strErr), qPrintable(strErr));
        int nFake = 0;
        QVERIFY2(m_pCtrl->session().execute(
                     "工位A 加假测量",
                     [&](Document& doc, QString& e) {
                         nFake = insertTool(doc, nShotA, findShot(doc.project, nShotA)->listTools[0].nId, "fake",
                                            "测量A", e);
                         return nFake > 0 && setToolParams(doc, 1, nFake,
                                                           JsonNode::object({{"value", JsonNode::number(1.0)},
                                                                             {"unit", JsonNode::string("mm")}}),
                                                           e);
                     },
                     strErr),
                 qPrintable(strErr));
        QCOMPARE(m_pCtrl->currentShotId(), nShotA);
        m_pCtrl->gotoStep(QStringLiteral("判定"));
        QCOMPARE(m_pCtrl->currentTool()->strType, QStringLiteral("judge"));
        QVERIFY2(
            m_pCtrl->setParam(
                m_pCtrl->currentToolId(), "limits",
                JsonNode::object({{QStringLiteral("%1.value").arg(nFake),
                                   JsonNode::object({{"lo", JsonNode::number(0.5)}, {"hi", JsonNode::number(1.5)}})}}),
                strErr),
            qPrintable(strErr));
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Production, strErr), qPrintable(strErr));
        // 20261128 ZJH 按这一回跑出来的件数等（拍照位 id 和前面那个方案的可能一样，不能拿“有过结果”当跑过了）
        const int nBefore = m_pCtrl->stat(nShotA).nOk + m_pCtrl->stat(nShotA).nNg;
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        QTRY_VERIFY_WITH_TIMEOUT(m_pCtrl->stat(nShotA).nOk + m_pCtrl->stat(nShotA).nNg >= nBefore + 2, 20000);
        m_pCtrl->stop();
        if (m_pCtrl->lineStopped()) {
            m_pCtrl->resetLine();
        }
        QCoreApplication::processEvents();
        // 20261128 ZJH 前面的用例可能停在柱状图（ui.json 记着）：先切回表格（顺手展开）
        click(QStringLiteral("btnMeasureTable"));
        // 20261128 ZJH 工位A：表在自己框里、在图块下面、和框差不多宽，只有这一项
        auto* pTableA = find<QTableWidget>(QStringLiteral("measureTable_%1").arg(nIdA));
        auto* pStackA = find<QStackedWidget>(QStringLiteral("measureStack_%1").arg(nIdA));
        QVERIFY(pTableA && pStackA);
        QTRY_VERIFY2(pStackA->isVisible() && pStackA->currentWidget() == pTableA && pTableA->isVisible(),
                     qPrintable(QStringLiteral("列数 %1，表那块可见 %2，当前页是表 %3")
                                    .arg(pTableA->columnCount())
                                    .arg(pStackA->isVisible())
                                    .arg(pStackA->currentWidget() == pTableA)));
        QTRY_VERIFY2(!pTableA->verticalScrollBar()->isVisible(), "工位A 的表出了竖滚动条：8 行没放全");
        QVERIFY(pA->isAncestorOf(pTableA) && !pB->isAncestorOf(pTableA));
        QCOMPARE(pTableA->columnCount(), 1);
        QVERIFY2(pTableA->horizontalHeaderItem(0)->text().contains(QStringLiteral("测量A")),
                 qPrintable(pTableA->horizontalHeaderItem(0)->text()));
        QVERIFY2(pStackA->width() >= pA->width() - 16,
                 qPrintable(QStringLiteral("%1 / %2").arg(pStackA->width()).arg(pA->width())));
        const QWidget* pTileA = find(QStringLiteral("tile_%1").arg(nShotA));
        QVERIFY(pStackA->mapTo(pA, QPoint(0, 0)).y() >= pTileA->mapTo(pA, QPoint(0, pTileA->height())).y());
        // 20261128 ZJH 工位B 没有尺寸测量项：框里有这张表但不显示
        auto* pStackB = find(QStringLiteral("measureStack_%1").arg(nIdB));
        QVERIFY(pStackB && pB->isAncestorOf(pStackB) && !pStackB->isVisible());
        QVERIFY(find("measurePanel")->isVisible());  // 20261128 ZJH 底下那条切换、收起还在
        // 20261128 ZJH 收起：工位A 的表也收
        click(QStringLiteral("btnMeasureFold"));
        QVERIFY(!pStackA->isVisible() && !pStackB->isVisible());
        click(QStringLiteral("btnMeasureFold"));
        QVERIFY(pStackA->isVisible() && !pStackB->isVisible());
        if (!qEnvironmentVariableIsEmpty("GW_UI_SHOTS")) {
            m_pWindow->grab().save(QStringLiteral("%1/prod_two_stations.png").arg(qEnvironmentVariable("GW_UI_SHOTS")));
        }
    }
};

QTEST_MAIN(TstUiProdPanels)
#include "tst_ui_prodpanels.moc"
