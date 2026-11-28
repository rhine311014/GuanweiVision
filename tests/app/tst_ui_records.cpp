// 20261128 ZJH 生产画面「记录」页签在记录多、生产一直在出记录时不卡（用户现场：四个拍照位一起拍、表里一千多条，点一条很卡）
// 量三样：记录页签重查一次多久；生产中开着记录页签时界面线程最长被占多久；点一条之后表一刷新，选中的还是不是同一条
#include <QtTest>

#include <QComboBox>
#include <QElapsedTimer>
#include <QLabel>
#include <QTabWidget>
#include <QTableWidget>

#include "AppController.h"
#include "MainWindow.h"
#include "ProductionView.h"
#include "Theme.h"

using namespace gw;

class TstUiRecords : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_tmp;  // 20261128 ZJH 数据根
    std::unique_ptr<AppController> m_pCtrl;
    std::unique_ptr<MainWindow> m_pWindow;

    template <typename W = QWidget>
    W* find(const QString& strName) {
        return m_pWindow->findChild<W*>(strName);
    }

    // 20261128 ZJH 下拉选某个数据（触发 activated，和人点一样）
    void choose(const QString& strCombo, const QVariant& data) {
        auto* pCombo = find<QComboBox>(strCombo);
        QVERIFY2(pCombo, qPrintable(strCombo));
        const int nIndex = pCombo->findData(data);
        QVERIFY2(nIndex >= 0, qPrintable(strCombo));
        pCombo->setCurrentIndex(nIndex);
        Q_EMIT pCombo->activated(nIndex);
        QCoreApplication::processEvents();
    }

    // 20261128 ZJH 切到记录页签
    void showRecordsTab() {
        auto* pTabs = find<QTabWidget>("prodTabs");
        QVERIFY(pTabs);
        for (int i = 0; i < pTabs->count(); ++i) {
            // 20261128 ZJH 按页签字找，不靠序号
            if (pTabs->tabText(i) == QStringLiteral("记录")) {
                pTabs->setCurrentIndex(i);
            }
        }
        QCoreApplication::processEvents();
        QVERIFY(find("recTable")->isVisible());
    }

    // 20261128 ZJH 往记录库里塞 nCount 条像现场的记录（8 个判定项、一张图、有的 NG 带原因），时间往前每条隔 1 ms
    void seed(int nCount) {
        const Document* pDoc = m_pCtrl->doc();
        QVERIFY(pDoc);
        const Station& station = pDoc->project.listStations.first();
        const QDateTime dtNow = QDateTime::currentDateTime();
        for (int i = 0; i < nCount; ++i) {
            RecordRow row;
            row.dtTime = dtNow.addMSecs(-1LL * (nCount - i));  // 20261128 ZJH 最后塞的最新；比之前塞的都新
            row.nStationId = station.nId;
            row.strStation = station.strName;
            row.nShotNo = 1 + i % 4;
            row.strShot = QStringLiteral("拍照位%1").arg(row.nShotNo);
            row.nRecipeNo = 1;
            row.strRecipe = QStringLiteral("品种1");
            row.nSeq = static_cast<quint64>(i + 1);
            const bool bNg = i % 7 == 0;  // 20261128 ZJH 七条里一条 NG
            row.strResult = bNg ? QStringLiteral("NG") : QStringLiteral("OK");
            row.nCode = bNg ? 2 : 1;
            row.strReason = bNg ? QStringLiteral("卡尺3 边距 超上限") : QString();
            row.dMsGrab = 12.5;
            row.dMsInspect = 63.2;
            QJsonArray arrItems;  // 20261128 ZJH 8 个判定项
            for (int k = 1; k <= 8; ++k) {
                arrItems.append(QJsonObject{{"label", QStringLiteral("边距%1").arg(k)},
                                            {"value", 0.5 + 0.001 * k},
                                            {"lo", 0.4},
                                            {"hi", 0.6},
                                            {"pass", !(bNg && k == 3)},
                                            {"key", QStringLiteral("%1.gap").arg(k)},
                                            {"limits", true},
                                            {"unit", QStringLiteral("mm")}});
            }
            row.strItems = QString::fromUtf8(QJsonDocument(arrItems).toJson(QJsonDocument::Compact));
            row.listImages << m_tmp.filePath(QStringLiteral("images/%1.png").arg(i));
            m_pCtrl->recordDb().add(row);
        }
        QVERIFY(m_pCtrl->recordDb().flush(20000));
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
        QVERIFY2(m_pCtrl->newProject("记录线", "品种1", {{"工位1", 1}}, strErr), qPrintable(strErr));
        QVERIFY(m_pCtrl->grab(strErr));
        m_pCtrl->gotoStep(QStringLiteral("判定"));  // 20261128 ZJH 新拍照位自带判定，能开始生产
        seed(3000);
    }

    // 20261128 ZJH 停着、开着记录页签：重查一次多久（每秒一次，超过几十毫秒人就觉得点不动）
    void refreshCost() {
        QString strErr;
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));  // 20261128 ZJH 进生产画面
        m_pCtrl->stop();
        QCoreApplication::processEvents();
        showRecordsTab();
        auto* pProduction = m_pWindow->findChild<ProductionView*>();
        QVERIFY(pProduction);
        pProduction->refreshRecords();  // 20261128 ZJH 第一次（建格子）不算
        QCoreApplication::processEvents();
        QElapsedTimer timer;
        double dMax = 0.0;  // 20261128 ZJH 最慢一次 ms
        double dSum = 0.0;  // 20261128 ZJH 合计 ms
        const int nRounds = 20;
        for (int i = 0; i < nRounds; ++i) {
            timer.start();
            pProduction->refreshRecords();
            QCoreApplication::processEvents();  // 20261128 ZJH 连带重排、重画
            const double dMs = timer.nsecsElapsed() / 1e6;
            dMax = std::max(dMax, dMs);
            dSum += dMs;
        }
        qInfo("refreshRecords: avg %.1f ms, max %.1f ms (%d rows in table)", dSum / nRounds, dMax,
              find<QTableWidget>("recTable")->rowCount());
        QCOMPARE(find<QTableWidget>("recTable")->rowCount(), 200);
        QVERIFY(find<QLabel>("recCount")->text().contains(QStringLiteral("3000")));
        // 20261128 ZJH 改前 3000 条时一次 1.86 s；改后十几毫秒。卡线放宽到 200 ms，防止又改回按内容自动定宽
        QVERIFY2(dMax < 200.0, qPrintable(QStringLiteral("记录页签重查一次 %1 ms").arg(dMax)));
        // 20261128 ZJH 时间、结果两列量过宽：字放得下
        auto* pTable = find<QTableWidget>("recTable");
        const QFontMetrics fm(pTable->font());
        QVERIFY(pTable->columnWidth(0) >= fm.horizontalAdvance(QStringLiteral("00:00:00")));
        QVERIFY(pTable->columnWidth(3) >= fm.horizontalAdvance(QStringLiteral("NG")));
    }

    // 20261128 ZJH 没人点过：选中跟着最新的那一条，说明也是最新那一条
    void followsNewestWhenNotPicked() {
        showRecordsTab();
        auto* pProduction = m_pWindow->findChild<ProductionView*>();
        auto* pTable = find<QTableWidget>("recTable");
        choose("recResult", QStringLiteral("NG"));  // 20261128 ZJH 换筛选：之前点的不再跟
        choose("recResult", QString());
        QCOMPARE(pTable->currentRow(), 0);
        seed(1);
        pProduction->refreshRecords();
        QCOMPARE(pTable->currentRow(), 0);
        QVERIFY2(find<QLabel>("recDetail")->text().contains(QStringLiteral("第 %1 拍").arg(1)),
                 qPrintable(find<QLabel>("recDetail")->text()));  // 20261128 ZJH 最新塞的一条序号是 1
    }

    // 20261128 ZJH 点一条以后来了新记录：选中的还是那一条、下面的说明也还是那一条，不跟着行号跑到别的记录上
    void selectionStaysOnRecord() {
        showRecordsTab();
        auto* pProduction = m_pWindow->findChild<ProductionView*>();
        auto* pTable = find<QTableWidget>("recTable");
        pProduction->refreshRecords();
        pTable->setCurrentCell(5, 0);  // 20261128 ZJH 人点了第 6 行
        QCoreApplication::processEvents();
        const QString strDetail = find<QLabel>("recDetail")->text();
        const QString strTime = pTable->item(5, 0)->text();
        QVERIFY(!strDetail.isEmpty());
        seed(3);  // 20261128 ZJH 又来了 3 条更新的
        pProduction->refreshRecords();
        QCoreApplication::processEvents();
        QCOMPARE(find<QLabel>("recDetail")->text(), strDetail);
        QCOMPARE(pTable->currentRow(), 8);  // 20261128 ZJH 上面多了 3 条，那一条往下挪 3 行
        QCOMPARE(pTable->item(8, 0)->text(), strTime);
        // 20261128 ZJH 再来 200 条：点的那一条挤出最近 200 条了，表里不选，说明还是那一条（不跳到别的记录）
        seed(200);
        pProduction->refreshRecords();
        QCoreApplication::processEvents();
        QCOMPARE(pTable->currentRow(), -1);
        QCOMPARE(find<QLabel>("recDetail")->text(), strDetail);
        seed(1);  // 20261128 ZJH 后面再来新记录也不跳
        pProduction->refreshRecords();
        QCOMPARE(pTable->currentRow(), -1);
        QCOMPARE(find<QLabel>("recDetail")->text(), strDetail);
        // 20261128 ZJH 人再点一条：跟新点的
        pTable->setCurrentCell(2, 0);
        const QString strDetail2 = find<QLabel>("recDetail")->text();
        QVERIFY(strDetail2 != strDetail);
        seed(2);
        pProduction->refreshRecords();
        QCOMPARE(pTable->currentRow(), 4);
        QCOMPARE(find<QLabel>("recDetail")->text(), strDetail2);
    }

    // 20261128 ZJH 生产中开着记录页签：界面线程最长被占多久（每 5 ms 打一次点，量两次点之间最长隔多久）
    void productionStall_data() {
        QTest::addColumn<bool>("bRecords");
        QTest::newRow("other tab") << false;
        QTest::newRow("records tab") << true;
    }

    void productionStall() {
        QFETCH(bool, bRecords);
        QString strErr;
        m_pCtrl->setProductionIntervalMs(50);
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        // 20261128 ZJH 对照：开着第一个页签（检查项）时一样跑，看记录页签多占了多少
        if (bRecords) {
            showRecordsTab();
        } else {
            find<QTabWidget>("prodTabs")->setCurrentIndex(0);
            QCoreApplication::processEvents();
        }
        QElapsedTimer timerGap;
        timerGap.start();
        double dMaxGap = 0.0;  // 20261128 ZJH 最长一次没轮到界面线程 ms
        QTimer probe;
        probe.setInterval(5);
        connect(&probe, &QTimer::timeout, this, [&] {
            dMaxGap = std::max(dMaxGap, timerGap.nsecsElapsed() / 1e6);
            timerGap.restart();
        });
        probe.start();
        const int nShot = m_pCtrl->currentShotId();
        const int nBefore = m_pCtrl->stat(nShot).nOk + m_pCtrl->stat(nShot).nNg;
        QTest::qWait(6000);  // 20261128 ZJH 跑 6 秒：记录页签每秒重查 6 次
        probe.stop();
        const int nShots = m_pCtrl->stat(nShot).nOk + m_pCtrl->stat(nShot).nNg - nBefore;
        m_pCtrl->stop();
        qInfo("production 6 s, %s: %d shots, longest UI stall %.1f ms", bRecords ? "records tab" : "other tab", nShots,
              dMaxGap);
        QVERIFY(nShots > 0);
        // 20261128 ZJH 改前开着记录页签一次卡 1.9 秒、6 秒只出 9 拍；卡线放宽到 500 ms
        QVERIFY2(dMaxGap < 500.0, qPrintable(QStringLiteral("界面线程一次被占 %1 ms").arg(dMaxGap)));
    }
};

QTEST_MAIN(TstUiRecords)
#include "tst_ui_records.moc"
