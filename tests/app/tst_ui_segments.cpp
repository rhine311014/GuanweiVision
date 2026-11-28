// 20261125 ZJH 一个拍照位多台相机、工具列表按相机分段（docs/11 Q8 / Q14 / Q23 / Q24）的界面：
// 两个图像源各指定一台相机 -> 〔抓一帧〕两台都取；选哪段的工具画面就钉哪台的图；工具列表的图像源行标相机名；
// 图像源面板改的是本段那台相机（像素当量填一个方向另一个照抄、换成毫米、能撤销）；生产画面一台相机一块图
#include <QAbstractButton>
#include <QTabWidget>
#include <QTableWidget>
#include <QtTest>

#include <QDoubleSpinBox>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QSpinBox>

#include "AppController.h"
#include "ImageCanvas.h"
#include "MainWindow.h"
#include "ProductionView.h"
#include "Theme.h"
#include "gw/core/ModelEdit.h"

using namespace gw;

class TstUiSegments : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_tmp;  // 20261125 ZJH 数据根
    std::unique_ptr<AppController> m_pCtrl;
    std::unique_ptr<MainWindow> m_pWindow;
    int m_nShot = 0, m_nCam1 = 0, m_nCam2 = 0, m_nFake1 = 0, m_nSource2 = 0, m_nFake2 = 0;

    template <typename W = QWidget>
    W* find(const QString& strName) {
        return m_pWindow->findChild<W*>(strName);
    }

    // 20261125 ZJH 当前品种里某工具的第一个测量值
    ItemValue itemOf(int nToolId) {
        const ToolRun* pRun = m_pCtrl->toolRun(nToolId);
        return pRun ? pRun->result.listItems.value(0) : ItemValue{};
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
        QVERIFY2(m_pCtrl->newProject("两相机", "品种1", {{"工位1", 2}}, strErr), qPrintable(strErr));
        m_nShot = m_pCtrl->currentShotId();
        m_nCam1 = m_pCtrl->doc()->project.listCameras[0].nId;
        m_nCam2 = m_pCtrl->doc()->project.listCameras[1].nId;
        QVERIFY2(m_pCtrl->setShotCameras({m_nCam1, m_nCam2}, strErr), qPrintable(strErr));
        // 20261125 ZJH 段1：图像源（相机1）、假测量 100 px；段2：图像源（相机2）、假测量 50 px；最后判定
        QVERIFY(m_pCtrl->session().execute(
            "分两段",
            [&](Document& doc, QString& e) {
                const int nSource1 = findShot(doc.project, m_nShot)->listTools[0].nId;
                m_nFake1 = insertTool(doc, m_nShot, nSource1, "fake", "测量1", e);
                m_nSource2 = insertTool(doc, m_nShot, m_nFake1, "source", "图像源2", e);
                m_nFake2 = insertTool(doc, m_nShot, m_nSource2, "fake", "测量2", e);
                return m_nFake2 > 0 &&
                       setToolParams(doc, 1, nSource1, JsonNode::object({{"camera", JsonNode::number(m_nCam1)}}), e) &&
                       setToolParams(doc, 1, m_nSource2, JsonNode::object({{"camera", JsonNode::number(m_nCam2)}}),
                                     e) &&
                       setToolParams(
                           doc, 1, m_nFake1,
                           JsonNode::object({{"value", JsonNode::number(100)}, {"unit", JsonNode::string("px")}}), e) &&
                       setToolParams(
                           doc, 1, m_nFake2,
                           JsonNode::object({{"value", JsonNode::number(50)}, {"unit", JsonNode::string("px")}}), e);
            },
            strErr));
        m_pCtrl->selectTool(m_nFake2);
        // 20261125 ZJH 新拍照位自带判定（docs/11 Q1a）：选中它
        m_pCtrl->gotoStep(QStringLiteral("判定"));
        QCOMPARE(m_pCtrl->currentTool()->strType, QStringLiteral("judge"));
    }

    // 20261125 ZJH 抓一帧两台都取；选哪段的工具钉哪台的图；拍照位说明、工具列表标出分段
    void grabAndSwitch() {
        QString strErr;
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->pinned()->size(), 2);
        QCOMPARE(m_pCtrl->shotCameraIds(*m_pCtrl->currentShot()), (QList<int>{m_nCam1, m_nCam2}));
        QVERIFY(m_pCtrl->result() && m_pCtrl->result()->bSegments);
        m_pCtrl->selectTool(m_nFake1);
        QCOMPARE(m_pCtrl->pinnedFrame()->nCameraId, m_nCam1);
        m_pCtrl->selectTool(m_nFake2);
        QCOMPARE(m_pCtrl->pinnedFrame()->nCameraId, m_nCam2);
        QCOMPARE(m_pCtrl->toolRun(m_nFake2)->nCameraId, m_nCam2);
        // 20261125 ZJH 工具列表：图像源那一行标相机名
        QCoreApplication::processEvents();
        auto* pList = m_pWindow->findChild<QListWidget*>();
        bool bLabel = false;
        for (QListWidget* pTools : m_pWindow->findChildren<QListWidget*>()) {
            for (int i = 0; i < pTools->count(); ++i) {
                bLabel =
                    bLabel || pTools->item(i)->text().contains(
                                  QStringLiteral("【%1】图像源2").arg(m_pCtrl->doc()->project.listCameras[1].strName));
            }
        }
        QVERIFY(pList && bLabel);
        // 20261125 ZJH 拍照位面板：说清分了几段
        m_pCtrl->setView(AppController::View::Shot);
        QCoreApplication::processEvents();
        QVERIFY2(find<QLabel>("shotCamNote")->text().contains(QStringLiteral("分成 2 段")),
                 qPrintable(find<QLabel>("shotCamNote")->text()));
    }

    // 20261125 ZJH 选段2 的图像源，填像素当量 X：Y 照抄；改的是相机2；段2 换成毫米、段1 不变；能撤销
    void mmPerPx() {
        m_pCtrl->selectTool(m_nSource2);
        m_pCtrl->setView(AppController::View::Tool);
        QCoreApplication::processEvents();
        auto* pMmX = find<QDoubleSpinBox>("cameraMmX");
        QVERIFY(pMmX && !pMmX->toolTip().isEmpty() && !find("cameraMmY")->toolTip().isEmpty());
        const int nUndo = m_pCtrl->session().undoCount();
        pMmX->setValue(0.01);
        Q_EMIT pMmX->editingFinished();
        QCoreApplication::processEvents();
        const Camera* pCam2 = findCamera(m_pCtrl->doc()->project, m_nCam2);
        QCOMPARE(pCam2->dMmPerPxX, 0.01);
        QCOMPARE(pCam2->dMmPerPxY, 0.01);
        QCOMPARE(findCamera(m_pCtrl->doc()->project, m_nCam1)->dMmPerPxX, 0.0);
        QCOMPARE(m_pCtrl->session().undoCount(), nUndo + 1);
        QCOMPARE(itemOf(m_nFake2).strUnit, QStringLiteral("mm"));
        QVERIFY(std::abs(itemOf(m_nFake2).dValue - 0.5) < 1e-9);
        QCOMPARE(itemOf(m_nFake1).strUnit, QStringLiteral("px"));
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        QCOMPARE(findCamera(m_pCtrl->doc()->project, m_nCam2)->dMmPerPxX, 0.0);
        QCOMPARE(itemOf(m_nFake2).strUnit, QStringLiteral("px"));
        // 20261125 ZJH 负数：拒绝（控件下限 0，直接调控制器）
        Camera bad = *findCamera(m_pCtrl->doc()->project, m_nCam2);
        bad.dMmPerPxX = -1;
        QString strErr;
        QVERIFY(!m_pCtrl->setCameraConfig(m_nCam2, bad, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("像素当量")), qPrintable(strErr));
    }

    // 20261125 ZJH 对第 2 段的工具点按钮：只给相机2 的图、只有本段前面的工具（图像源2）、用相机2 的像素当量（评审发现）
    void segmentButtons() {
        QString strErr;
        Camera cam2 = *findCamera(m_pCtrl->doc()->project, m_nCam2);
        cam2.dMmPerPxX = 0.02;
        cam2.dMmPerPxY = 0.02;
        QVERIFY2(m_pCtrl->setCameraConfig(m_nCam2, cam2, strErr), qPrintable(strErr));
        m_pCtrl->selectTool(m_nFake2);
        QVERIFY2(m_pCtrl->runAction(m_nFake2, "seen", strErr), qPrintable(strErr));
        const ParamSet params2 = m_pCtrl->paramsOf(*m_pCtrl->currentTool());
        QCOMPARE(int(params2.number("seenCamera")), m_nCam2);
        QCOMPARE(int(params2.number("seenEarlier")), 1);
        QCOMPARE(params2.number("seenMm"), 0.02);
        m_pCtrl->selectTool(m_nFake1);
        QVERIFY2(m_pCtrl->runAction(m_nFake1, "seen", strErr), qPrintable(strErr));
        const ParamSet params1 = m_pCtrl->paramsOf(*m_pCtrl->currentTool());
        QCOMPARE(int(params1.number("seenCamera")), m_nCam1);
        QCOMPARE(int(params1.number("seenEarlier")), 1);
        QVERIFY(m_pCtrl->undo());
        QVERIFY(m_pCtrl->undo());
        QVERIFY(m_pCtrl->undo());
        QCOMPARE(findCamera(m_pCtrl->doc()->project, m_nCam2)->dMmPerPxX, 0.0);
    }

    // 20261125 ZJH C 段（docs/11 Q1a / Q20）：新拍照位末尾自带判定、发送结果；选着发送结果从工具库加测量，插到判定前面；
    // 拍照位设“超限 2 项及以上判 NG”：只超 1 项这一拍算合格、那一项照样标不过；改回 1 判 NG；能撤销
    void tailAndNgItems() {
        const QList<ToolEntry>& listTools = m_pCtrl->currentShot()->listTools;
        QCOMPARE(listTools[listTools.size() - 2].strType, QStringLiteral("judge"));
        QCOMPARE(listTools.last().strType, QStringLiteral("send"));
        QString strErr;
        m_pCtrl->selectTool(listTools.last().nId);
        QVERIFY2(m_pCtrl->addTool("fake", strErr), qPrintable(strErr));
        const QList<ToolEntry>& listNow = m_pCtrl->currentShot()->listTools;
        QCOMPARE(listNow[listNow.size() - 3].nId, m_pCtrl->currentToolId());
        QVERIFY(m_pCtrl->undo());
        // 20261125 ZJH 判定：测量1（100 px）上限 50 超了，测量2（50 px）合格
        m_pCtrl->gotoStep(QStringLiteral("判定"));
        const int nJudge = m_pCtrl->currentToolId();
        auto limit = [](double dLo, double dHi) {
            return JsonNode::object({{"lo", JsonNode::number(dLo)}, {"hi", JsonNode::number(dHi)}});
        };
        QVERIFY2(m_pCtrl->setParam(nJudge, "limits",
                                   JsonNode::object({{QStringLiteral("%1.value").arg(m_nFake1), limit(0, 50)},
                                                     {QStringLiteral("%1.value").arg(m_nFake2), limit(0, 60)}}),
                                   strErr),
                 qPrintable(strErr));
        QVERIFY(m_pCtrl->result() && !m_pCtrl->result()->bOk);
        m_pCtrl->setView(AppController::View::Shot);
        QCoreApplication::processEvents();
        auto* pNgItems = find<QSpinBox>("shotNgItems");
        QVERIFY(pNgItems && !pNgItems->toolTip().isEmpty());
        const int nUndo = m_pCtrl->session().undoCount();
        pNgItems->setValue(2);
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->currentShot()->nNgItems, 2);
        QCOMPARE(m_pCtrl->session().undoCount(), nUndo + 1);
        QVERIFY2(m_pCtrl->result() && m_pCtrl->result()->bOk,
                 qPrintable(m_pCtrl->result() ? m_pCtrl->result()->strReason : QString()));
        const ToolRun* pJudge = m_pCtrl->toolRun(nJudge);
        QVERIFY(pJudge && !pJudge->result.listJudged.isEmpty() && !pJudge->result.listJudged[0].bPass);
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->currentShot()->nNgItems, 1);
        QCOMPARE(pNgItems->value(), 1);
        QVERIFY(m_pCtrl->result() && !m_pCtrl->result()->bOk);
        QVERIFY(!m_pCtrl->setShotNgItems(0, strErr));
    }

    // 20261125 ZJH 生产画面：这个拍照位一台相机一块图，各块都出图
    void productionTiles() {
        QString strErr;
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        QTRY_VERIFY_WITH_TIMEOUT(m_pCtrl->lastOutput(m_nShot) && m_pCtrl->lastOutput(m_nShot)->pResult->bSegments,
                                 5000);
        QCOMPARE(m_pCtrl->lastOutput(m_nShot)->images.size(), 2);
        QCoreApplication::processEvents();
        QVERIFY(find<ImageCanvas>(QStringLiteral("tileCanvas_%1").arg(m_nShot)));
        QVERIFY(find<ImageCanvas>(QStringLiteral("tileCanvas_%1_2").arg(m_nShot)));
        // 20261125 ZJH 标题写全两台相机
        const QString strTitle = find<QLabel>(QStringLiteral("tileTitle_%1").arg(m_nShot))->text();
        for (const Camera& camera : m_pCtrl->doc()->project.listCameras) {
            QVERIFY2(strTitle.contains(camera.strName), qPrintable(strTitle));
        }
        auto* pTile2 = find<ImageCanvas>(QStringLiteral("tileCanvas_%1_2").arg(m_nShot));
        QTRY_VERIFY_WITH_TIMEOUT(pTile2->hasImage(), 3000);
        // 20261128 ZJH 用户 2026-11-28：每台相机一块，各有一个框、块之间留缝；每块顶上单独一条写工位 · 拍照位 · 相机和 OK / NG
        {
            auto* pCell1 = find(QStringLiteral("tileCell_%1_1").arg(m_nShot));
            auto* pCell2 = find(QStringLiteral("tileCell_%1_2").arg(m_nShot));
            QVERIFY(pCell1 && pCell2 && pCell1->property("tileCell").toBool() && pCell2->property("tileCell").toBool());
            QVERIFY2(pCell2->x() - pCell1->geometry().right() >= 4,
                     qPrintable(QStringLiteral("%1 %2").arg(pCell1->geometry().right()).arg(pCell2->x())));
            QCOMPARE(find(QStringLiteral("tileTitle_%1").arg(m_nShot))->property("tileHead").toString(),
                     QStringLiteral("group"));
            const Shot* pShot = findShot(m_pCtrl->doc()->project, m_nShot);
            const QString strWhere = QStringLiteral("%1 · %2 · %3")
                                         .arg(m_pCtrl->doc()->project.listStations[0].strName, pShot->strName,
                                              findCamera(m_pCtrl->doc()->project, m_nCam2)->strName);
            auto* pSeg2 = find<QLabel>(QStringLiteral("tileSegTitle_%1_2").arg(m_nShot));
            QTRY_VERIFY2(pSeg2->text().startsWith(strWhere) && pSeg2->text().contains(QStringLiteral(">OK<")),
                         qPrintable(pSeg2->text()));
            QCOMPARE(pSeg2->property("tileHead").toString(), QStringLiteral("bar"));
            QVERIFY(pCell2->isAncestorOf(pSeg2) && pSeg2->geometry().bottom() < pTile2->y());
            // 20261128 ZJH 双击每块的标题栏弹这个工位拍照位的报警和记录；双击图不弹
            QTest::mouseDClick(pTile2, Qt::LeftButton);
            QCoreApplication::processEvents();
            QVERIFY(!find("shotDetail"));
            QTest::mouseDClick(pSeg2, Qt::LeftButton);
            QCoreApplication::processEvents();
            auto* pDetail = find("shotDetail");
            QVERIFY(pDetail && pDetail->isVisible());
            QVERIFY2(find<QLabel>("shotDetailHead")->text().contains(pShot->strName),
                     qPrintable(find<QLabel>("shotDetailHead")->text()));
            QTest::mouseClick(find<QAbstractButton>("shotDetailClose"), Qt::LeftButton);
            QTRY_VERIFY(!find("shotDetail"));
        }
        m_pCtrl->stop();
        // 20261125 ZJH 这一拍没检成（分段和一图多件一起用，参数错）：第 2 块图清掉上一拍的，写没检成（评审发现）
        QVERIFY2(m_pCtrl->setShotPieces(QStringLiteral("multi"), strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        QTRY_VERIFY_WITH_TIMEOUT(
            m_pCtrl->lastOutput(m_nShot) && m_pCtrl->lastOutput(m_nShot)->pResult->nCode == shot_code::s_nBadParam,
            5000);
        QTRY_VERIFY_WITH_TIMEOUT(!pTile2->hasImage(), 3000);
        QVERIFY2(pTile2->placeholder().contains(QStringLiteral("没检成")), qPrintable(pTile2->placeholder()));
        m_pCtrl->stop();
        QVERIFY(m_pCtrl->undo());
    }

    // 20261125 ZJH E 段统计页签（docs/11 Q18）：拍照位设置里改 CPK 按最近 30 件（能撤销）；模拟生产 32 拍以后，统计页签
    // 每项一行：抖动的测量2 有 CPK、不变的测量1 没有（σ 为 0）；导出 CSV 有这两项
    void statsTab() {
        QString strErr;
        QVERIFY(m_pCtrl->setParam(m_nFake2, "spread", JsonNode::number(5), strErr));
        m_pCtrl->gotoStep(QStringLiteral("判定"));
        auto limit = [](double dLo, double dHi) {
            return JsonNode::object({{"lo", JsonNode::number(dLo)}, {"hi", JsonNode::number(dHi)}});
        };
        QVERIFY(m_pCtrl->setParam(m_pCtrl->currentToolId(), "limits",
                                  JsonNode::object({{QStringLiteral("%1.value").arg(m_nFake1), limit(0, 200)},
                                                    {QStringLiteral("%1.value").arg(m_nFake2), limit(0, 100)}}),
                                  strErr));
        m_pCtrl->setView(AppController::View::Shot);
        QCoreApplication::processEvents();
        auto* pWindow = find<QSpinBox>("shotCpkWindow");
        QVERIFY(pWindow && !pWindow->toolTip().isEmpty() && !find("shotCpkByCavity")->toolTip().isEmpty() &&
                !find("shotCpkToPlc")->toolTip().isEmpty());
        pWindow->setValue(30);
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->currentShot()->nCpkWindow, 30);
        m_pCtrl->setProductionIntervalMs(30);
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        QTRY_VERIFY_WITH_TIMEOUT(m_pCtrl->stat(m_nShot).nOk + m_pCtrl->stat(m_nShot).nNg >= 32, 20000);
        m_pCtrl->stop();
        // 20261125 ZJH 图下方的测量值和 CPK 表（用户要生产画面上同时看到）：两项各一列，本件值、上下限、结论、CPK 都在
        // 20261128 ZJH 用户 2026-11-28：表在这个拍照位自己的卡片里（几台相机的图下面），不在底下一字排开
        {
            QCoreApplication::processEvents();
            auto* pMeasure = find<QTableWidget>(QStringLiteral("measureTable_%1").arg(m_nShot));
            QVERIFY(pMeasure && pMeasure->isVisible() && !pMeasure->toolTip().isEmpty());
            QVERIFY(find(QStringLiteral("tile_%1").arg(m_nShot))->isAncestorOf(pMeasure));
            // 20261128 ZJH 转过来排：每项一列，4 行是本件值、上下限、结论、CPK（件数、均值、标准差悬停看）
            QCOMPARE(pMeasure->columnCount(), 2);
            QCOMPARE(pMeasure->rowCount(), 4);
            QCOMPARE(pMeasure->verticalHeaderItem(3)->text(), QStringLiteral("CPK"));
            QVERIFY2(pMeasure->horizontalHeaderItem(1)->text().contains(QStringLiteral("测量2")),
                     qPrintable(pMeasure->horizontalHeaderItem(1)->text()));
            QVERIFY2(pMeasure->item(0, 1)->text().endsWith(QStringLiteral("px")),
                     qPrintable(pMeasure->item(0, 1)->text()));
            QCOMPARE(pMeasure->item(1, 1)->text(), QStringLiteral("0.0000 ~ 100.0000"));
            QCOMPARE(pMeasure->item(2, 1)->text(), QStringLiteral("OK"));
            bool bCpkNumber = false;
            pMeasure->item(3, 1)->text().toDouble(&bCpkNumber);
            QVERIFY2(bCpkNumber, qPrintable(pMeasure->item(3, 1)->text()));
            QVERIFY(pMeasure->item(3, 0)->text().startsWith(QStringLiteral("—")));  // 20261125 ZJH 测量1 值不变，σ 为 0
            QVERIFY(pMeasure->item(3, 1)->toolTip().contains(QStringLiteral("均值")));
            // 20261125 ZJH 实机截图看不清（用户 2026-11-25）：表头、行名要深底；每行行名有自己的悬停说明
            for (int r = 0; r < 4; ++r) {
                QVERIFY2(!pMeasure->verticalHeaderItem(r)->toolTip().isEmpty(), qPrintable(QString::number(r)));
            }
            for (QHeaderView* pHead : {pMeasure->horizontalHeader(), pMeasure->verticalHeader()}) {
                const QColor color = pHead->grab().toImage().pixelColor(3, 3);
                QVERIFY2(color.lightness() < 90, qPrintable(color.name()));
            }
            // 20261125 ZJH 右边检查项表：不出横向滚动条，四列都在看得见的宽度里，不要行号
            auto* pItems = find<QTableWidget>("itemTable");
            QVERIFY(pItems && pItems->rowCount() > 0 && !pItems->verticalHeader()->isVisible());
            QCOMPARE(pItems->horizontalScrollBarPolicy(), Qt::ScrollBarAlwaysOff);
            int nSum = 0;
            for (int k = 0; k < pItems->columnCount(); ++k) {
                nSum += pItems->columnWidth(k);
            }
            QVERIFY2(nSum <= pItems->viewport()->width() + 1,
                     qPrintable(QStringLiteral("%1 > %2").arg(nSum).arg(pItems->viewport()->width())));
            // 20261125 ZJH 每块小图上方：相机名和这个位置的 OK / NG
            const QString strSeg2 = find<QLabel>(QStringLiteral("tileSegTitle_%1_2").arg(m_nShot))->text();
            QVERIFY2(strSeg2.contains(findCamera(m_pCtrl->doc()->project, m_nCam2)->strName) &&
                         strSeg2.contains(QStringLiteral(">OK<")),
                     qPrintable(strSeg2));
        }
        auto* pTabs = find<QTabWidget>("prodTabs");
        pTabs->setCurrentIndex(pTabs->count() - 1);  // 20261125 ZJH 统计（最后一个）
        QCOMPARE(pTabs->tabText(pTabs->currentIndex()), QStringLiteral("统计"));
        QCoreApplication::processEvents();
        auto* pTable = find<QTableWidget>("statsTable");
        QCOMPARE(pTable->rowCount(), 2);
        QVERIFY2(pTable->item(0, 1)->text().startsWith(QStringLiteral("—")), qPrintable(pTable->item(0, 1)->text()));
        bool bNumber = false;
        pTable->item(1, 1)->text().toDouble(&bNumber);
        QVERIFY2(bNumber, qPrintable(pTable->item(1, 1)->text()));
        QCOMPARE(pTable->item(1, 2)->text(), QStringLiteral("30"));  // 20261125 ZJH 窗口 30 件
        const QString strCsv = m_tmp.filePath("stats.csv");
        m_pWindow->findChild<ProductionView*>()->setSavePicker([strCsv](const QString&) { return strCsv; });
        QTest::mouseClick(find<QAbstractButton>("btnStatsExport"), Qt::LeftButton);
        QFile file(strCsv);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QString strText = QString::fromUtf8(file.readAll());
        QVERIFY2(strText.contains(QStringLiteral("测量2")) && strText.contains(QStringLiteral(",CPK")),
                 qPrintable(strText));
    }

    // 20261125 ZJH 图上的字块（OK 标记、测距标注）挤在一起时后写的挪开，不叠（用户 2026-11-25 实机截图：相机2 左上角重叠）
    void textBlocksApart() {
        QList<QRectF> listPlaced;
        QRectF rc1(0, 0, 120, 16), rc2(0, 0, 30, 16), rc3(10, 5, 60, 16);
        ImageCanvas::placeTextBlock(rc1, listPlaced, 200);
        ImageCanvas::placeTextBlock(rc2, listPlaced, 200);
        ImageCanvas::placeTextBlock(rc3, listPlaced, 200);
        QCOMPARE(rc1.topLeft(), QPointF(0, 0));  // 20261125 ZJH 第一块不动
        QVERIFY(!rc2.intersects(rc1));
        QVERIFY(!rc3.intersects(rc1) && !rc3.intersects(rc2));
        QCOMPARE(rc2.left(), 0.0);  // 20261125 ZJH 只上下挪
        // 20261125 ZJH 贴着底边的：往下没地方，往上挪
        QList<QRectF> listBottom;
        QRectF rcA(0, 184, 50, 16), rcB(0, 184, 50, 16);
        ImageCanvas::placeTextBlock(rcA, listBottom, 200);
        ImageCanvas::placeTextBlock(rcB, listBottom, 200);
        QVERIFY(!rcB.intersects(rcA) && rcB.top() >= 0 && rcB.bottom() <= 200);
    }

    // 20261125 ZJH 现场图（docs/11 B 段）：设了 GW_SEG_PROJECT（tst_gap_real fourCameras 存的四相机方案）和 GW_UI_SHOTS 才跑：
    // 打开方案、抓一帧（4 台一起）、依次选每段的第一个找线截一张调机画面，再模拟生产截一张生产画面；现场图不进仓库
    void realProject() {
        const QString strProject = qEnvironmentVariable("GW_SEG_PROJECT");
        const QString strShots = qEnvironmentVariable("GW_UI_SHOTS");
        if (strProject.isEmpty() || strShots.isEmpty()) {
            QSKIP("GW_SEG_PROJECT / GW_UI_SHOTS 没设，跳过四相机现场图截图");
        }
        QDir().mkpath(strShots);
        QString strErr;
        QVERIFY2(m_pCtrl->openProject(strProject, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        QCOMPARE(m_pCtrl->pinned()->size(), 4);
        const Shot& shot = *m_pCtrl->currentShot();
        int nSegment = 0;  // 20261125 ZJH 第几段
        bool bAfterSource = false;
        for (const ToolEntry& tool : shot.listTools) {
            if (tool.strType == QStringLiteral("source")) {
                ++nSegment;
                bAfterSource = true;
                continue;
            }
            // 20261125 ZJH 每段的第一个找线：选它，画面换成这一段相机的图
            if (tool.strType == QStringLiteral("line") && bAfterSource) {
                bAfterSource = false;
                m_pCtrl->selectTool(tool.nId);
                m_pCtrl->setView(AppController::View::Tool);
                QCoreApplication::processEvents();
                QCOMPARE(m_pCtrl->pinnedFrame()->nCameraId, m_pCtrl->doc()->project.listCameras[nSegment - 1].nId);
                QVERIFY2(m_pCtrl->toolRun(tool.nId) && m_pCtrl->toolRun(tool.nId)->result.ok(),
                         qPrintable(m_pCtrl->toolRun(tool.nId) ? m_pCtrl->toolRun(tool.nId)->result.strReason : ""));
                m_pWindow->grab().save(QStringLiteral("%1/seg_setup_%2.png").arg(strShots).arg(nSegment));
            }
        }
        QCOMPARE(nSegment, 4);
        m_pCtrl->setProductionIntervalMs(150);
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        const int nShot = m_pCtrl->currentShotId();
        QTRY_VERIFY_WITH_TIMEOUT(m_pCtrl->lastOutput(nShot) && m_pCtrl->lastOutput(nShot)->pResult->bSegments, 10000);
        QTest::qWait(300);
        QCoreApplication::processEvents();
        m_pWindow->grab().save(QStringLiteral("%1/seg_production.png").arg(strShots));
        // 20261125 ZJH 跑到 35 件，截统计页签（方案里判定定了上下限才有 CPK）
        QTRY_VERIFY_WITH_TIMEOUT(m_pCtrl->stat(nShot).nOk + m_pCtrl->stat(nShot).nNg >= 35, 60000);
        auto* pTabs = find<QTabWidget>("prodTabs");
        pTabs->setCurrentIndex(pTabs->count() - 1);
        QTest::qWait(1200);
        QCoreApplication::processEvents();
        m_pWindow->grab().save(QStringLiteral("%1/seg_stats.png").arg(strShots));
        m_pCtrl->stop();
    }

    void cleanupTestCase() {
        m_pWindow.reset();
        m_pCtrl.reset();
    }
};

QTEST_MAIN(TstUiSegments)
#include "tst_ui_segments.moc"
