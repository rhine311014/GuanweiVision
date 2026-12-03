// 20261123 ZJH P2 界面（docs/05 第 5、7、8、10 节，验收 8）：PLC 指令清单页（连接设置立即生效、可撤销，手动发指令走通，
// 寄存器读写，生产中不能写）；拍照位设置里的存图、存储；生产画面 PLC 状态、记录页签（筛选、看一条、导出）；
// 新加的控件都有悬停说明
#include <QtTest>

#include <QAbstractButton>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>

#include "AppController.h"
#include "MainWindow.h"
#include "ProductionView.h"
#include "Theme.h"
#include "gw/core/FakePlc.h"
#include "gw/core/PlcMap.h"
#include "gw/core/Uvw.h"

using namespace gw;

class TstUiP2 : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_tmp;  // 20261123 ZJH 数据根
    std::unique_ptr<AppController> m_pCtrl;
    std::unique_ptr<MainWindow> m_pWindow;

    template <typename W = QWidget>
    W* find(const QString& strName) {
        return m_pWindow->findChild<W*>(strName);
    }

    // 20261123 ZJH 下拉选某个数据（触发 activated，和人点一样）
    void choose(const QString& strCombo, const QVariant& data) {
        auto* pCombo = find<QComboBox>(strCombo);
        QVERIFY2(pCombo, qPrintable(strCombo));
        const int nIndex = pCombo->findData(data);
        QVERIFY2(nIndex >= 0, qPrintable(QStringLiteral("%1 没有 %2").arg(strCombo, data.toString())));
        pCombo->setCurrentIndex(nIndex);
        Q_EMIT pCombo->activated(nIndex);
        QCoreApplication::processEvents();
    }

    // 20261123 ZJH 设了 GW_UI_SHOTS=<目录> 时截一张主窗口，方便人看布局
    void snap(const QString& strWhat) {
        const QString strDir = qEnvironmentVariable("GW_UI_SHOTS");
        if (strDir.isEmpty()) {
            return;
        }
        QDir().mkpath(strDir);
        QCoreApplication::processEvents();
        m_pWindow->grab().save(QStringLiteral("%1/p2_%2.png").arg(strDir, strWhat));
        // 20261128 ZJH 系统设置开着时另截一张它（它是单独的窗口，截主窗口截不到）
        if (QWidget* pDlg = find("systemSettingsDialog"); pDlg && pDlg->isVisible()) {
            pDlg->grab().save(QStringLiteral("%1/p2_%2_dialog.png").arg(strDir, strWhat));
        }
    }

    // 20261123 ZJH 这些控件都要看得见、有悬停说明
    void checkTips(const QStringList& listNames) {
        for (const QString& strName : listNames) {
            QWidget* pWidget = find(strName);
            QVERIFY2(pWidget, qPrintable(QStringLiteral("找不到 %1").arg(strName)));
            QVERIFY2(!pWidget->toolTip().trimmed().isEmpty(),
                     qPrintable(QStringLiteral("%1 没有悬停说明").arg(strName)));
        }
    }

    // 20261128 ZJH 点一个按钮开系统设置，等它露出来
    void openSettings(const QString& strButton) {
        QTest::mouseClick(find<QAbstractButton>(strButton), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(find("systemSettingsDialog") && find("systemSettingsDialog")->isVisible(), 3000);
    }

    // 20261128 ZJH 点〔关闭〕关掉系统设置，等它删掉（开着时主窗口点不动）
    void closeSettings() {
        QTest::mouseClick(find<QAbstractButton>("btnSysClose"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(!find("systemSettingsDialog"), 3000);
    }

private Q_SLOTS:
    void initTestCase() {
        QVERIFY(m_tmp.isValid());
        applyTheme(*qApp);
        FakePlc::instance().clear();
        m_pCtrl = std::make_unique<AppController>(m_tmp.filePath("data"), nullptr, true);
        m_pWindow = std::make_unique<MainWindow>(*m_pCtrl);
        m_pWindow->resize(1440, 860);
        m_pWindow->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_pWindow.get()));
        QString strErr;
        QVERIFY2(m_pCtrl->newProject("界面线", "品种1", {{"工位1", 1}}, strErr), qPrintable(strErr));
        QVERIFY(m_pCtrl->grab(strErr));
    }

    // 20261123 ZJH PLC 指令清单页：选进程内假 PLC → 连上；手动发“查当前品种”走通；寄存器读写；撤销回到没设
    // 20261128 ZJH 协议、IP、端口挪到了系统设置的通信页：从指令清单的〔连接设置…〕点过去
    void plcPage() {
        m_pCtrl->setView(AppController::View::PlcList);
        QCoreApplication::processEvents();
        checkTips({"plcState", "btnPlcConnSettings", "plcManualCmd", "plcManualParam", "btnPlcSend", "plcRwAddr",
                   "plcRwType", "plcRwValue", "btnPlcRead", "btnPlcWrite", "btnPlcTest", "plcTable"});
        QVERIFY(!find("plcHost"));  // 20261128 ZJH 指令清单页上没有连接设置了
        QVERIFY(find<QLabel>("plcState")->text().contains(QStringLiteral("没设")));
        openSettings("btnPlcConnSettings");
        QCOMPARE(find<QTabWidget>("sysTabs")->currentIndex(), 1);  // 20261128 ZJH 直接翻到通信页
        checkTips({"plcKind", "plcHost", "plcPort", "plcDevice", "plcUnit", "plcDecimals", "plcTimeout", "plcPoll",
                   "plcAck", "sysPlcState", "btnSysClose", "sysTabs"});
        QVERIFY(find<QLabel>("sysPlcState")->text().contains(QStringLiteral("没设")));
        QVERIFY(!find("plcHost")->isEnabled());  // 20261123 ZJH 没设 PLC：IP 不用填
        const int nUndo = m_pCtrl->session().undoCount();
        choose("plcKind", QStringLiteral("fake"));
        QCOMPARE(m_pCtrl->plcSettings().strKind, QStringLiteral("fake"));
        QCOMPARE(m_pCtrl->session().undoCount(), nUndo + 1);  // 20261123 ZJH 进了撤销
        QTRY_VERIFY_WITH_TIMEOUT(find<QLabel>("sysPlcState")->text().contains(QStringLiteral("已连接")), 3000);
        snap("settings_comm");
        closeSettings();
        QTRY_VERIFY_WITH_TIMEOUT(find<QLabel>("plcState")->text().contains(QStringLiteral("已连接")), 3000);
        // 20261123 ZJH 寄存器表的实时值：+48 视觉状态是 2（停止）
        const int nBase = m_pCtrl->currentStation()->nPlcBase;
        auto* pTable = find<QTableWidget>("plcTable");
        int nStatusRow = -1;
        for (int i = 0; i < pTable->rowCount(); ++i) {
            if (pTable->item(i, 1)->data(Qt::UserRole).toInt() == nBase + plc::s_nStatus) {
                nStatusRow = i;
            }
        }
        QVERIFY(nStatusRow >= 0);
        QTRY_COMPARE_WITH_TIMEOUT(pTable->item(nStatusRow, 3)->text(), QStringLiteral("2"), 3000);
        // 20261123 ZJH 手动发“查当前品种”：回显 6、结果码 1、回复数据 1
        choose("plcManualCmd", plc::s_nCmdQueryRecipe);
        QTest::mouseClick(find<QAbstractButton>("btnPlcSend"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(find<QLabel>("plcManualResult")->text().contains(QStringLiteral("回显 6，结果码 1")),
                                 5000);
        QVERIFY(find<QLabel>("plcManualResult")->text().contains(QStringLiteral("回复数据 1")));
        // 20261123 ZJH 调机时发检测：回 −3（没在生产）
        choose("plcManualCmd", plc::s_nCmdDetect);
        QTest::mouseClick(find<QAbstractButton>("btnPlcSend"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(find<QLabel>("plcManualResult")->text().contains(QStringLiteral("结果码 -3")), 5000);
        // 20261125 ZJH 查当前品种改成现场码 66：手动发写 66、回显 66（评审发现：原来照写内部码 6）
        {
            QString strErr;
            QVERIFY2(m_pCtrl->setPlcCommandCode(plc::s_nCmdQueryRecipe, 66, strErr), qPrintable(strErr));
            choose("plcManualCmd", plc::s_nCmdQueryRecipe);
            QTest::mouseClick(find<QAbstractButton>("btnPlcSend"), Qt::LeftButton);
            QTRY_VERIFY_WITH_TIMEOUT(
                find<QLabel>("plcManualResult")->text().contains(QStringLiteral("回显 66，结果码 1")), 5000);
            QVERIFY(m_pCtrl->undo());
        }
        // 20261123 ZJH 寄存器写 32 位、读回来
        find<QSpinBox>("plcRwAddr")->setValue(3000);
        choose("plcRwType", 32);
        find<QLineEdit>("plcRwValue")->setText(QStringLiteral("-70000"));
        QTest::mouseClick(find<QAbstractButton>("btnPlcWrite"), Qt::LeftButton);
        QCOMPARE(plc::joinWords(static_cast<quint16>(FakePlc::instance().read(3000)),
                                static_cast<quint16>(FakePlc::instance().read(3001))),
                 -70000);
        find<QLineEdit>("plcRwValue")->clear();
        QTest::mouseClick(find<QAbstractButton>("btnPlcRead"), Qt::LeftButton);
        QCOMPARE(find<QLineEdit>("plcRwValue")->text(), QStringLiteral("-70000"));
        // 20261123 ZJH 选三菱：IP、端口、软元件能填了，软元件缺省 D；没填 IP 时状态说原因
        openSettings("btnPlcConnSettings");
        choose("plcKind", QStringLiteral("mc3e"));
        QVERIFY(find("plcHost")->isEnabled());
        QCOMPARE(find<QComboBox>("plcDevice")->currentData().toString(), QStringLiteral("D"));
        QVERIFY2(find<QLabel>("plcState")->text().contains(QStringLiteral("IP")),
                 qPrintable(find<QLabel>("plcState")->text()));
        QVERIFY(!find("plcUnit")->isEnabled());  // 20261126 ZJH 三菱没有站号
        // 20261126 ZJH 选 Modbus TCP（待确认 B2、B3）：端口缺省 502、寄存器 HR、站号能填；改站号进撤销；撤两步回三菱
        choose("plcKind", QStringLiteral("modbus"));
        QCOMPARE(m_pCtrl->plcSettings().nPort, 502);
        // 20261203 ZJH 端口还是上一种协议自动填的缺省值时，换协议跟着换（502 不带到基恩士去）；撤销回 Modbus
        choose("plcKind", QStringLiteral("kvlink"));
        QCOMPARE(m_pCtrl->plcSettings().nPort, 8501);
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->plcSettings().strKind, QStringLiteral("modbus"));
        QCOMPARE(m_pCtrl->plcSettings().nPort, 502);
        QCOMPARE(find<QComboBox>("plcDevice")->currentData().toString(), QStringLiteral("HR"));
        QVERIFY(find("plcUnit")->isEnabled());
        QCOMPARE(find<QSpinBox>("plcUnit")->value(), 1);
        find<QSpinBox>("plcUnit")->setValue(5);
        QCOMPARE(m_pCtrl->plcSettings().nUnitId, 5);
        snap("plc_modbus");
        QVERIFY(m_pCtrl->undo());
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->plcSettings().strKind, QStringLiteral("mc3e"));
        QCOMPARE(m_pCtrl->plcSettings().nUnitId, 1);
        QVERIFY(!find("plcUnit")->isEnabled());
        // 20261123 ZJH 撤销两步：回到没设
        QVERIFY(m_pCtrl->undo());
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->plcSettings().strKind, QStringLiteral("none"));
        QCOMPARE(find<QComboBox>("plcKind")->currentData().toString(), QStringLiteral("none"));
        choose("plcKind", QStringLiteral("fake"));
        closeSettings();
        QTRY_VERIFY_WITH_TIMEOUT(find<QLabel>("plcState")->text().contains(QStringLiteral("已连接")), 3000);
        snap("plc");
        QVERIFY(m_pCtrl->undo());
    }

    // 20261123 ZJH 拍照位设置：存图、存储；改了就生效、能撤销
    void savePanel() {
        m_pCtrl->setView(AppController::View::Shot);
        QCoreApplication::processEvents();
        checkTips({"saveMode", "storageMovedNote"});
        QVERIFY(!find("storageRoot"));             // 20261128 ZJH 整个方案的存储挪到了系统设置
        QVERIFY(!find("saveEvery")->isVisible());  // 20261123 ZJH 缺省只存 NG：抽样间隔藏着
        choose("saveMode", QStringLiteral("sample"));
        QCOMPARE(m_pCtrl->currentShot()->save.strMode, QStringLiteral("sample"));
        QVERIFY(find("saveEvery")->isVisible());
        checkTips({"saveEvery", "saveNgAll", "saveResultJpg"});
        // 20261123 ZJH 画结果的 jpg：勾上落进方案、能撤销；不存图时藏起来
        find<QCheckBox>("saveResultJpg")->setChecked(true);
        QVERIFY(m_pCtrl->currentShot()->save.bResultJpg);
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        QVERIFY(!m_pCtrl->currentShot()->save.bResultJpg);
        QVERIFY(!find<QCheckBox>("saveResultJpg")->isChecked());
        find<QSpinBox>("saveEvery")->setValue(5);
        QCOMPARE(m_pCtrl->currentShot()->save.nEvery, 5);
        // 20261128 ZJH 系统设置的存图和记录页：整个方案的存储改了就生效、能撤销
        openSettings("btnSystemSettings");
        QCOMPARE(find<QTabWidget>("sysTabs")->currentIndex(), 0);
        checkTips({"autoStart", "storageRoot", "btnStorageRoot", "storageMinFree", "storageKeepDays",
                   "storageRecordDays", "sysSaveTable", "sysHint"});
        find<QSpinBox>("storageKeepDays")->setValue(7);
        QCOMPARE(m_pCtrl->doc()->project.storage.nKeepDays, 7);
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->doc()->project.storage.nKeepDays, 30);
        QCOMPARE(find<QSpinBox>("storageKeepDays")->value(), 30);
        // 20261128 ZJH 按拍照位列的存图：和拍照位设置是同一份，这边改了那边跟着变
        const int nShotId = m_pCtrl->currentShotId();
        const QString strId = QString::number(nShotId);
        checkTips({"sysSaveMode_" + strId, "sysSaveEvery_" + strId, "sysSaveNgAll_" + strId, "sysSaveJpg_" + strId});
        QCOMPARE(find<QComboBox>("sysSaveMode_" + strId)->currentData().toString(), QStringLiteral("sample"));
        QCOMPARE(find<QSpinBox>("sysSaveEvery_" + strId)->value(), 5);
        QVERIFY(find("sysSaveEvery_" + strId)->isEnabled());  // 20261128 ZJH 抽样才能填每几张
        choose("sysSaveMode_" + strId, QStringLiteral("none"));
        QCOMPARE(m_pCtrl->currentShot()->save.strMode, QStringLiteral("none"));
        QVERIFY(!find("sysSaveEvery_" + strId)->isEnabled());
        QVERIFY(!find("sysSaveJpg_" + strId)->isEnabled());  // 20261128 ZJH 不存图时结果图没意义
        QCOMPARE(find<QComboBox>("saveMode")->currentData().toString(), QStringLiteral("none"));
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        QCOMPARE(find<QComboBox>("sysSaveMode_" + strId)->currentData().toString(), QStringLiteral("sample"));
        snap("settings_storage");
        closeSettings();
        choose("saveMode", QStringLiteral("all"));
        snap("shot");
    }

    // 20261128 ZJH 系统设置的平台类型页：每个拍照位在这里就能改用途；一图多件选机器人取料。
    // 20261202 ZJH 对位按工位配（用户 2026-12-02 定）：上面一张表一个工位一行，选对位方式、算法、目标、平台类型；
    // 选中的工位下面填 UVW 排法、三根轴、回什么。和调机里是同一份、改了就生效、能撤销
    void stagePage() {
        QString strErr;
        const int nUndo = m_pCtrl->session().undoCount();
        const int nShotA = m_pCtrl->currentShotId();  // 20261128 ZJH 改成对位抓点的那个拍照位
        QVERIFY2(m_pCtrl->addShot(strErr), qPrintable(strErr));
        const int nShotM = m_pCtrl->currentShotId();  // 20261128 ZJH 新加的、改成一图多件的拍照位
        QVERIFY(nShotM != nShotA);
        m_pCtrl->selectShot(nShotA);
        QCoreApplication::processEvents();
        openSettings("btnSystemSettings");
        find<QTabWidget>("sysTabs")->setCurrentIndex(2);
        QCoreApplication::processEvents();
        const QString strA = QString::number(nShotA);  // 20261128 ZJH 对位抓点那一行的控件名后缀
        const QString strM = QString::number(nShotM);  // 20261128 ZJH 一图多件那一行的控件名后缀
        const int nStationId = findStationOfShot(m_pCtrl->doc()->project, nShotA)->nId;
        const QString strS = QString::number(nStationId);  // 20261202 ZJH 工位那一行的控件名后缀
        checkTips({"sysAlignTable", "sysAlignMode_" + strS, "sysAlignMethod_" + strS, "sysAlignTarget_" + strS,
                   "sysAlignStage_" + strS, "sysStageTable", "sysPieces_" + strA, "sysStageType_" + strA,
                   "sysPieces_" + strM, "sysStageDetailTitle", "sysStageDetailNote"});
        const auto shotOf = [this](int nShotId) { return *findShot(m_pCtrl->doc()->project, nShotId); };
        const auto stationAlign = [this, nStationId] {
            return findStation(m_pCtrl->doc()->project, nStationId)->align;
        };
        // 20261128 ZJH 单件检测：细项没得选；20261202 ZJH 工位里没有抓点的拍照位：工位那一行灰着，写着“不对位”
        QCOMPARE(find<QComboBox>("sysPieces_" + strA)->currentData().toString(), QStringLiteral("single"));
        QVERIFY(!find("sysStageType_" + strA)->isEnabled());
        QVERIFY(!find("sysAlignMode_" + strS)->isEnabled());
        auto* pAlignTable = find<QTableWidget>("sysAlignTable");
        QCOMPARE(pAlignTable->rowCount(), 1);  // 20261202 ZJH 一个工位一行（工位里有两个拍照位）
        QVERIFY(pAlignTable->item(0, 5)->text().contains(QStringLiteral("不对位")));
        // 20261128 ZJH 在这里把拍照位的用途改成对位抓点：工位那一行能选了，缺省 2V2、最小二乘、示教、XYθ；拍照位缺省抓对象
        choose("sysPieces_" + strA, QStringLiteral("align"));
        QCOMPARE(shotOf(nShotA).strPieces, QStringLiteral("align"));
        QVERIFY(find("sysAlignMode_" + strS)->isEnabled());
        QCOMPARE(find<QComboBox>("sysAlignMode_" + strS)->currentData().toInt(), 2);
        QCOMPARE(find<QComboBox>("sysAlignMethod_" + strS)->currentData().toString(), QStringLiteral("lsq"));
        QCOMPARE(find<QComboBox>("sysAlignTarget_" + strS)->currentData().toString(), QStringLiteral("teach"));
        QCOMPARE(find<QComboBox>("sysAlignStage_" + strS)->currentData().toString(), QStringLiteral("xyt"));
        QVERIFY(find("sysStageType_" + strA)->isEnabled());
        QCOMPARE(find<QComboBox>("sysStageType_" + strA)->currentData().toString(), QStringLiteral("object"));
        QVERIFY(pAlignTable->item(0, 5)->text().contains(QStringLiteral("对象")));
        QVERIFY(find<QLabel>("sysStageDetailTitle")
                    ->text()
                    .contains(findStation(m_pCtrl->doc()->project, nStationId)->strName));
        QVERIFY(!find("sysUvwPreset")->isVisible());  // 20261128 ZJH XYθ 不用填三根轴
        // 20261202 ZJH 对位方式改成 4V4、算法选对角线交点；再改回 3V3：对角线交点用不了，算法跟着退回最小二乘
        choose("sysAlignMode_" + strS, 4);
        QCOMPARE(stationAlign().nPairs, 4);
        choose("sysAlignMethod_" + strS, QStringLiteral("diag"));
        QCOMPARE(stationAlign().strMethod, QStringLiteral("diag"));
        choose("sysAlignMode_" + strS, 3);
        QCOMPARE(stationAlign().nPairs, 3);
        QCOMPARE(stationAlign().strMethod, QStringLiteral("lsq"));
        // 20261202 ZJH 3V3 选对角线交点：不改，说原因，下拉改回去
        choose("sysAlignMethod_" + strS, QStringLiteral("diag"));
        QCOMPARE(stationAlign().strMethod, QStringLiteral("lsq"));
        QCOMPARE(find<QComboBox>("sysAlignMethod_" + strS)->currentData().toString(), QStringLiteral("lsq"));
        QVERIFY2(find<QLabel>("sysError")->text().contains(QStringLiteral("4V4")),
                 qPrintable(find<QLabel>("sysError")->text()));
        // 20261202 ZJH 目标改成现拍；这个拍照位改成抓目标的点
        choose("sysAlignTarget_" + strS, QStringLiteral("live"));
        QVERIFY(stationAlign().isLive());
        choose("sysStageType_" + strA, QStringLiteral("target"));
        QVERIFY(shotOf(nShotA).alignment.isTarget());
        choose("sysStageType_" + strA, QStringLiteral("object"));
        choose("sysAlignTarget_" + strS, QStringLiteral("teach"));
        QVERIFY(!stationAlign().isLive() && !shotOf(nShotA).alignment.isTarget());
        // 20261128 ZJH 选 UVW 平台：下面出来三根轴（缺省 XXY、支点 50 mm）、回什么
        choose("sysAlignStage_" + strS, QStringLiteral("uvw"));
        QVERIFY(stationAlign().isUvw());
        checkTips(
            {"sysUvwPreset", "sysUvwRadius", "btnSysUvwPreset", "sysUvw0X", "sysUvw0Y", "sysUvw0Dir", "sysUvwReply"});
        QVERIFY(find("sysUvwPreset")->isVisible());
        QCOMPARE(find<QDoubleSpinBox>("sysUvw0X")->value(), -50.0);
        QCOMPARE(find<QDoubleSpinBox>("sysUvwRadius")->value(), 50.0);
        // 20261128 ZJH 按排法填：XYY、支点 80 mm
        choose("sysUvwPreset", QStringLiteral("xyy"));
        find<QDoubleSpinBox>("sysUvwRadius")->setValue(80);
        QTest::mouseClick(find<QAbstractButton>("btnSysUvwPreset"), Qt::LeftButton);
        QCOMPARE(stationAlign().listUvw, uvw::preset(QStringLiteral("xyy"), 80));
        QCOMPARE(find<QDoubleSpinBox>("sysUvw1Y")->value(), 80.0);
        // 20261128 ZJH 逐根改：W 轴方向 60°（45° 在这种排法下刚好定不住转角）
        find<QDoubleSpinBox>("sysUvw2Dir")->setValue(60);
        QCOMPARE(stationAlign().listUvw[2].dDirDeg, 60.0);
        // 20261128 ZJH 三根都推 X 定不住平台：不改，说原因，格子改回去
        find<QDoubleSpinBox>("sysUvw1Dir")->setValue(0);
        find<QDoubleSpinBox>("sysUvw2Dir")->setValue(0);
        QCOMPARE(stationAlign().listUvw[2].dDirDeg, 60.0);
        QCOMPARE(find<QDoubleSpinBox>("sysUvw2Dir")->value(), 60.0);
        QVERIFY(!find<QLabel>("sysError")->text().isEmpty());
        // 20261128 ZJH 回什么：走到哪
        choose("sysUvwReply", QStringLiteral("target"));
        QCOMPARE(stationAlign().strUvwReply, QStringLiteral("target"));
        // 20261128 ZJH 相机随轴走：三根轴收起来（一个位置一个拍照位，不再填“拍几个位置”）
        choose("sysAlignStage_" + strS, QStringLiteral("moving"));
        QVERIFY(stationAlign().isMoving());
        QVERIFY(!find("sysUvwPreset")->isVisible());
        QVERIFY(find<QLabel>("sysStageDetailNote")->text().contains(QStringLiteral("一个位置一个拍照位")));
        // 20261128 ZJH 另一个拍照位：用途改成一图多件，接机器人、相机固定
        choose("sysPieces_" + strM, QStringLiteral("multi"));
        QCOMPARE(shotOf(nShotM).strPieces, QStringLiteral("multi"));
        choose("sysStageType_" + strM, QStringLiteral("fixed"));
        QCOMPARE(shotOf(nShotM).multi.strRobot, QStringLiteral("fixed"));
        // 20261128 ZJH 改哪行选哪行：下面那句话里说到这个拍照位接了机器人、要做九点标定
        QVERIFY(find<QLabel>("sysStageDetailNote")->text().contains(shotOf(nShotM).strName));
        QVERIFY(find<QLabel>("sysStageDetailNote")->text().contains(QStringLiteral("九点")));
        // 20261128 ZJH 撤销一步：机器人取料退回不接，表跟着变
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        QVERIFY(shotOf(nShotM).multi.strRobot.isEmpty());
        QCOMPARE(find<QComboBox>("sysStageType_" + strM)->currentData().toString(), QString());
        snap("settings_stage");
        // 20261128 ZJH 标定页：调机〔标定〕那一页借过来，关框后放回去
        find<QTabWidget>("sysTabs")->setCurrentIndex(3);
        QCoreApplication::processEvents();
        QVERIFY(find("calibCamera") && find("calibCamera")->isVisible());
        QVERIFY(find("calibStandIn"));
        snap("settings_calib");
        closeSettings();
        QVERIFY(!find("calibStandIn"));
        m_pCtrl->setView(AppController::View::Calib);
        QCoreApplication::processEvents();
        QVERIFY(find("calibCamera")->isVisible());
        m_pCtrl->setView(AppController::View::Shot);
        // 20261128 ZJH 退回到这个用例之前
        while (m_pCtrl->session().undoCount() > nUndo) {
            QVERIFY(m_pCtrl->undo());
        }
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->currentShot()->strPieces, QStringLiteral("single"));
    }

    // 20261123 ZJH 图像源：有〔实时〕；海康那几项在下拉里（本机没接相机时是一句原因）；模拟相机藏着触发设置
    void sourcePanel() {
        const Shot* pShot = m_pCtrl->currentShot();
        m_pCtrl->selectTool(pShot->listTools.first().nId);
        m_pCtrl->setView(AppController::View::Tool);
        QCoreApplication::processEvents();
        checkTips({"btnLive", "cameraSource", "cameraTrigger", "cameraLine", "cameraEdge", "cameraGrabTimeout"});
        // 20261123 ZJH 取图超时：改了就落进方案、能撤销
        auto* pTimeout = find<QSpinBox>("cameraGrabTimeout");
        QCOMPARE(pTimeout->value(), 1000);
        pTimeout->setValue(2500);
        Q_EMIT pTimeout->editingFinished();
        QCOMPARE(m_pCtrl->doc()->project.listCameras.first().nGrabTimeoutMs, 2500);
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->doc()->project.listCameras.first().nGrabTimeoutMs, 1000);
        QCOMPARE(find<QSpinBox>("cameraGrabTimeout")->value(), 1000);
        auto* pSource = find<QComboBox>("cameraSource");
        bool bHasHik = false;
        for (int i = 0; i < pSource->count(); ++i) {
            bHasHik = bHasHik || pSource->itemText(i).startsWith(QStringLiteral("海康"));
        }
        QVERIFY(bHasHik);
        QVERIFY(!find("triggerRow")->isVisible());
        // 20261127 ZJH 图像方向（docs/18）：模拟相机也有这一行、有悬停说明；选了就落进方案、钉着的图作废、提示说清要重做什么；
        // 重新抓得到图；能撤销，撤销后下拉跟着回去
        checkTips({"orientLabel", "cameraOrient"});
        QVERIFY(find("orientRow")->isVisible());
        QCOMPARE(find<QComboBox>("cameraOrient")->count(), 4);
        QCOMPARE(find<QComboBox>("cameraOrient")->currentData().toString(), QStringLiteral("none"));
        QVERIFY(m_pCtrl->pinned() && !m_pCtrl->pinned()->isEmpty());
        const int nUndoOrient = m_pCtrl->session().undoCount();
        QSignalSpy spyToast(m_pCtrl.get(), &AppController::toast);
        choose("cameraOrient", QStringLiteral("rot180"));
        QCOMPARE(m_pCtrl->doc()->project.listCameras.first().strOrient, QStringLiteral("rot180"));
        QCOMPARE(m_pCtrl->session().undoCount(), nUndoOrient + 1);
        QVERIFY(!m_pCtrl->pinned() || m_pCtrl->pinned()->isEmpty());
        QVERIFY(!spyToast.isEmpty());
        QVERIFY2(spyToast.last().first().toString().contains(QStringLiteral("转 180°")) &&
                     spyToast.last().first().toString().contains(QStringLiteral("重新抓一帧")),
                 qPrintable(spyToast.last().first().toString()));
        QString strOrientErr;
        QVERIFY2(m_pCtrl->grab(strOrientErr), qPrintable(strOrientErr));
        QVERIFY(m_pCtrl->pinned() && !m_pCtrl->pinned()->isEmpty());
        snap("source_orient");
        choose("cameraOrient", QStringLiteral("rot180"));  // 20261127 ZJH 再选一样的：没变，不多出一步
        QCOMPARE(m_pCtrl->session().undoCount(), nUndoOrient + 1);
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->doc()->project.listCameras.first().strOrient, QStringLiteral("none"));
        QCOMPARE(find<QComboBox>("cameraOrient")->currentData().toString(), QStringLiteral("none"));
        QVERIFY2(m_pCtrl->grab(strOrientErr), qPrintable(strOrientErr));
        snap("source");
        // 20261123 ZJH 实时：合成图相机连续出帧，钉图跟着换；再点停
        const quint64 nSeqBefore = m_pCtrl->pinned()->first().nSeq;
        QTest::mouseClick(find<QAbstractButton>("btnLive"), Qt::LeftButton);
        QVERIFY(m_pCtrl->live());
        QTRY_VERIFY_WITH_TIMEOUT(m_pCtrl->pinned()->first().nSeq > nSeqBefore + 2, 5000);
        QTest::mouseClick(find<QAbstractButton>("btnLive"), Qt::LeftButton);
        QVERIFY(!m_pCtrl->live());
        QString strErr;
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));  // 20261123 ZJH 关了实时还能抓一帧
    }

    // 20261123 ZJH 生产画面：PLC 状态、记录页签（每拍一条、筛选、看一条、导出）
    void productionRecords() {
        QString strErr;
        // 20261125 ZJH 新拍照位自带判定（docs/11 Q1a）：选中它
        m_pCtrl->gotoStep(QStringLiteral("判定"));
        QCOMPARE(m_pCtrl->currentTool()->strType, QStringLiteral("judge"));
        m_pCtrl->setProductionIntervalMs(60);
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        checkTips({"plcStatus", "recRange", "recResult", "recRecipe", "recShot", "recTable", "recCount", "recDetail",
                   "btnRecOpen", "btnRecExport", "recSerial", "recCavity"});
        QVERIFY(find<QLabel>("plcStatus")->text().contains(QStringLiteral("没设")));
        const int nShot = m_pCtrl->currentShotId();
        QTRY_VERIFY_WITH_TIMEOUT(m_pCtrl->stat(nShot).nOk + m_pCtrl->stat(nShot).nNg >= 5, 10000);
        m_pCtrl->stop();
        const int nShots = m_pCtrl->stat(nShot).nOk + m_pCtrl->stat(nShot).nNg;
        auto* pTabs = find<QTabWidget>("prodTabs");
        pTabs->setCurrentIndex(2);  // 20261123 ZJH 记录
        QCoreApplication::processEvents();
        auto* pTable = find<QTableWidget>("recTable");
        QCOMPARE(pTable->rowCount(), nShots);
        QVERIFY(find<QLabel>("recCount")->text().contains(QString::number(nShots)));
        QVERIFY(find<QLabel>("recDetail")->text().contains(QStringLiteral("品种1")));
        QVERIFY(find<QAbstractButton>("btnRecOpen")->isEnabled());  // 20261123 ZJH 全部存：每条都有图
        snap("records");
        choose("recResult", QStringLiteral("NG"));
        QCOMPARE(pTable->rowCount(), m_pCtrl->stat(nShot).nNg);
        choose("recResult", QString());
        // 20261125 ZJH 序列号、腔体号筛选（模拟生产没有 PLC，都没给）：按腔体 3 筛一条都没有，改回全部照旧
        auto* pCavity = find<QSpinBox>("recCavity");
        pCavity->setValue(3);
        QCoreApplication::processEvents();
        QCOMPARE(pTable->rowCount(), 0);
        pCavity->setValue(0);
        auto* pSerial = find<QLineEdit>("recSerial");
        pSerial->setText(QStringLiteral("SN"));
        Q_EMIT pSerial->editingFinished();
        QCOMPARE(pTable->rowCount(), 0);
        pSerial->clear();
        Q_EMIT pSerial->editingFinished();
        QCOMPARE(pTable->rowCount(), nShots);
        // 20261123 ZJH 导出
        auto* pProduction = m_pWindow->findChild<ProductionView*>();
        const QString strCsv = m_tmp.filePath("out.csv");
        pProduction->setSavePicker([strCsv](const QString&) { return strCsv; });
        QTest::mouseClick(find<QAbstractButton>("btnRecExport"), Qt::LeftButton);
        QFile file(strCsv);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(file.readAll()).count(QStringLiteral("\r\n")), nShots + 1);
    }
};

QTEST_MAIN(TstUiP2)
#include "tst_ui_p2.moc"
