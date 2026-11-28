// 20261124 ZJH P6a 权限界面（docs/08 第 3~5 节，验收 2、3）：没建账号时顶栏红字、谁都能改；在顶栏建第一个管理员、
// 加工程师；退出登录后是操作员，调机按钮标灰、改不了；工程师登录能调机，但存储、开机自动开始标灰；方案锁了工程师改结构要
// 先解锁，改品种参数不用；不动太久退回操作员（生产中不退）；连错 5 次锁；操作页签列出谁做了什么、能导出；新控件都有悬停说明
#include <QtTest>

#include <QAbstractButton>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTextBrowser>

#include "AppController.h"
#include "Dialogs.h"
#include "MainWindow.h"
#include "ProductionView.h"
#include "SetupView.h"
#include "Theme.h"

using namespace gw;

class TstUiP6a : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_tmp;  // 20261124 ZJH 数据根
    std::unique_ptr<AppController> m_pCtrl;
    std::unique_ptr<MainWindow> m_pWindow;

    template <typename W = QWidget>
    W* find(const QString& strName) {
        return m_pWindow->findChild<W*>(strName);
    }

    // 20261124 ZJH 现在开着的那个小框（关掉的还没删时跳过）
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

    // 20261124 ZJH 在小框里填字、点按钮
    static void fill(QWidget* pDlg, const QString& strName, const QString& strText) {
        auto* pEdit = pDlg->findChild<QLineEdit*>(strName);
        QVERIFY2(pEdit, qPrintable(strName));
        pEdit->setText(strText);
    }
    static void click(QWidget* pDlg, const QString& strName) {
        auto* pButton = pDlg->findChild<QPushButton*>(strName);
        QVERIFY2(pButton, qPrintable(strName));
        pButton->click();
        QCoreApplication::processEvents();
    }

    // 20261124 ZJH 从顶栏登录
    void loginByUi(const QString& strName, const QString& strPassword) {
        find<QPushButton>("btnLogin")->click();
        auto* pDlg = openDialog<LoginDialog>();
        QVERIFY(pDlg);
        auto* pUser = pDlg->findChild<QComboBox*>("dlgLoginUser");
        pUser->setCurrentIndex(pUser->findData(strName));
        fill(pDlg, "dlgLoginPassword", strPassword);
        click(pDlg, "btnDoLogin");
    }

    void checkTips(QWidget* pRoot, const QStringList& listNames) {
        for (const QString& strName : listNames) {
            QWidget* pWidget = pRoot->findChild<QWidget*>(strName);
            QVERIFY2(pWidget, qPrintable(QStringLiteral("找不到 %1").arg(strName)));
            QVERIFY2(!pWidget->toolTip().trimmed().isEmpty(),
                     qPrintable(QStringLiteral("%1 没有悬停说明").arg(strName)));
        }
    }

    // 20261124 ZJH 设了 GW_UI_SHOTS=<目录> 时截一张主窗口
    void snap(const QString& strWhat, QWidget* pWidget = nullptr) {
        const QString strDir = qEnvironmentVariable("GW_UI_SHOTS");
        if (strDir.isEmpty()) {
            return;
        }
        QDir().mkpath(strDir);
        QCoreApplication::processEvents();
        (pWidget ? pWidget : m_pWindow.get())->grab().save(QStringLiteral("%1/p6a_%2.png").arg(strDir, strWhat));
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
        QVERIFY2(m_pCtrl->newProject("权限线", "品种1", {{"工位1", 1}}, strErr), qPrintable(strErr));
    }

    // 20261124 ZJH 没建账号：顶栏红字、有〔建管理员〕，谁都能调机、改方案
    void noUsers() {
        QVERIFY(!m_pCtrl->permissionsOn());
        QCOMPARE(m_pCtrl->level(), UserLevel::Admin);
        QVERIFY(find<QLabel>("userLabel")->text().contains(QStringLiteral("还没建管理员")));
        QVERIFY(find("btnFirstAdmin")->isVisible());
        QVERIFY(!find("btnLogin")->isVisible());
        QVERIFY(find("btnModeSetup")->isEnabled());
        checkTips(m_pWindow.get(), {"userLabel", "btnFirstAdmin", "btnLogin", "btnLogout", "btnUsers", "btnUnlock"});
        snap("no_users");
    }

    // 20261124 ZJH 点顶栏左上角的图标看版本和开机自检；HALCON 能用时没有红字（用例环境里 HALCON 在）
    void about() {
        QVERIFY(find("halconWarn"));
        QCOMPARE(find("halconWarn")->isVisible(), !m_pCtrl->halconProblem().isEmpty());
        checkTips(m_pWindow.get(), {"appName", "halconWarn"});
        find<QPushButton>("appName")->click();
        auto* pDlg = openDialog<AboutDialog>();
        QVERIFY(pDlg);
        const QString strText = pDlg->findChild<QLabel*>("aboutText")->text();
        QVERIFY2(strText.contains(QStringLiteral(GW_VERSION_STRING)), qPrintable(strText));
        QVERIFY2(strText.contains(QStringLiteral("HALCON：")), qPrintable(strText));
        QVERIFY2(strText.contains(QStringLiteral("海康相机运行库")), qPrintable(strText));
        click(pDlg, "aboutClose");
    }

    // 20261124 ZJH 〔帮助〕看操作卡：目录和三张卡都在，卡里的截图读得出来
    void help() {
        checkTips(m_pWindow.get(), {"btnHelp"});
        find<QPushButton>("btnHelp")->click();
        auto* pDlg = openDialog<HelpDialog>();
        QVERIFY(pDlg);
        auto* pCards = pDlg->findChild<QComboBox*>("helpCards");
        // 20261126 ZJH 目录 + 10 张卡（卡 5 斑点查孔、卡 6 点胶；卡 7 量尺寸、卡 8 先处理图再量、卡 9 查外观；卡 10 蓝膜取料）
        // 20261127 ZJH 卡 11 对位
        QCOMPARE(pCards->count(), 12);
        // 20261126 ZJH 卡号到了两位数：按卡号排，卡 10 在最后（按文件名排会跑到卡 2 前面）
        QCOMPARE(pCards->itemText(2), QStringLiteral("2-一图多件"));
        QCOMPARE(pCards->itemText(10), QStringLiteral("10-蓝膜取料"));
        auto* pView = pDlg->findChild<QTextBrowser*>("helpView");
        pCards->setCurrentIndex(1);
        QCoreApplication::processEvents();
        QVERIFY2(pView->toPlainText().contains(QStringLiteral("单拍单件")), qPrintable(pView->toPlainText().left(200)));
        snap("help", pDlg);
        const QVariant varImage =
            pView->document()->resource(QTextDocument::ImageResource, QUrl(QStringLiteral("img/c1_01.png")));
        QVERIFY(varImage.isValid());
        click(pDlg, "helpClose");
    }

    // 20261124 ZJH 顶栏建第一个管理员：两遍口令不一样不建；建好就是管理员登录着
    void firstAdmin() {
        find<QPushButton>("btnFirstAdmin")->click();
        auto* pDlg = openDialog<FirstAdminDialog>();
        QVERIFY(pDlg);
        checkTips(pDlg, {"dlgAdminName", "dlgAdminPassword", "dlgAdminPassword2", "btnCreateAdmin", "dlgAdminCancel"});
        fill(pDlg, "dlgAdminName", QStringLiteral("老王"));
        fill(pDlg, "dlgAdminPassword", QStringLiteral("admin-pw"));
        fill(pDlg, "dlgAdminPassword2", QStringLiteral("admin-xx"));
        click(pDlg, "btnCreateAdmin");
        QVERIFY(!m_pCtrl->permissionsOn());  // 20261124 ZJH 两遍不一样：没建
        QVERIFY(pDlg->isVisible());
        fill(pDlg, "dlgAdminPassword2", QStringLiteral("admin-pw"));
        click(pDlg, "btnCreateAdmin");
        QVERIFY(m_pCtrl->permissionsOn());
        QCOMPARE(m_pCtrl->level(), UserLevel::Admin);
        QCOMPARE(m_pCtrl->userName(), QStringLiteral("老王"));
        QVERIFY(!find("btnFirstAdmin")->isVisible());
        QVERIFY(find("btnUsers")->isVisible());
        QVERIFY(find("btnLogout")->isVisible());
        QVERIFY(find<QLabel>("userLabel")->text().contains(QStringLiteral("老王")));
    }

    // 20261124 ZJH 用户框：加工程师、加操作员；改不动最后一个管理员；设不动多久退回
    void usersDialog() {
        find<QPushButton>("btnUsers")->click();
        auto* pDlg = openDialog<UsersDialog>();
        QVERIFY(pDlg);
        checkTips(pDlg, {"dlgUsersTable", "dlgUserNewPassword", "btnUserSetPassword", "dlgUserLevel", "btnUserSetLevel",
                         "btnUserRemove", "dlgAddUserName", "dlgAddUserLevel", "dlgAddUserPassword", "btnAddUser",
                         "dlgIdleMinutes", "dlgLockPassword", "btnLockProject", "btnClearLock", "dlgUsersClose"});
        auto* pLevel = pDlg->findChild<QComboBox*>("dlgAddUserLevel");
        fill(pDlg, "dlgAddUserName", QStringLiteral("张三"));
        pLevel->setCurrentIndex(pLevel->findData(static_cast<int>(UserLevel::Engineer)));
        fill(pDlg, "dlgAddUserPassword", QStringLiteral("eng-pw"));
        click(pDlg, "btnAddUser");
        fill(pDlg, "dlgAddUserName", QStringLiteral("小李"));
        pLevel->setCurrentIndex(pLevel->findData(static_cast<int>(UserLevel::Operator)));
        fill(pDlg, "dlgAddUserPassword", QStringLiteral("op-pw1"));
        click(pDlg, "btnAddUser");
        auto* pTable = pDlg->findChild<QTableWidget*>("dlgUsersTable");
        QCOMPARE(pTable->rowCount(), 3);
        // 20261124 ZJH 选中老王（唯一的管理员）删：不让
        QSignalSpy spyToast(m_pCtrl.get(), &AppController::toast);
        pTable->setCurrentCell(0, 0);
        click(pDlg, "btnUserRemove");
        QCOMPARE(pTable->rowCount(), 3);
        QVERIFY(!spyToast.isEmpty());
        QVERIFY2(spyToast.last().first().toString().contains(QStringLiteral("至少要留一个管理员")),
                 qPrintable(spyToast.last().first().toString()));
        snap("users", pDlg);
        click(pDlg, "dlgUsersClose");
        QCOMPARE(m_pCtrl->users().size(), 3);
    }

    // 20261124 ZJH 退出登录：操作员，调机按钮标灰，改方案、切调机都不让，说清要谁登录
    void operatorCannotSetup() {
        find<QPushButton>("btnLogout")->click();
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->level(), UserLevel::Operator);
        QCOMPARE(m_pCtrl->mode(), AppController::Mode::Production);
        QVERIFY(!find("btnModeSetup")->isEnabled());
        QVERIFY(find("btnLogin")->isVisible());
        QString strErr;
        QVERIFY(!m_pCtrl->setMode(AppController::Mode::Setup, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("工程师")), qPrintable(strErr));
        QVERIFY(!m_pCtrl->addTool("judge", strErr));
        QVERIFY2(strErr.contains(QStringLiteral("工程师")), qPrintable(strErr));
        // 20261124 ZJH 开始、停止生产不管级别
        QVERIFY(find("btnStart")->isEnabled());
    }

    // 20261124 ZJH 工程师登录：能调机；存储、开机自动开始标灰，直接调也不让
    void engineerSetup() {
        loginByUi(QStringLiteral("张三"), QStringLiteral("eng-pw"));
        QCOMPARE(m_pCtrl->level(), UserLevel::Engineer);
        QVERIFY(find("btnModeSetup")->isEnabled());
        QVERIFY(!find("btnUsers")->isVisible());
        QString strErr;
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Setup, strErr), qPrintable(strErr));
        m_pCtrl->setView(AppController::View::Shot);
        QCoreApplication::processEvents();
        // 20261128 ZJH 开机自动开始挪到了顶栏〔系统设置〕：工程师开得了框，这一项标灰并说清要管理员
        QTest::mouseClick(find<QAbstractButton>("btnSystemSettings"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(find("systemSettingsDialog") && find("systemSettingsDialog")->isVisible(), 3000);
        QVERIFY(!find("autoStart")->isEnabled());
        QVERIFY(find("storageKeepDays") && !find("storageKeepDays")->isEnabled());
        QVERIFY(find("plcKind")->isEnabled());  // 20261128 ZJH 通信工程师就能改
        QVERIFY2(find<QLabel>("sysLockNote")->text().contains(QStringLiteral("管理员")),
                 qPrintable(find<QLabel>("sysLockNote")->text()));
        QTest::mouseClick(find<QAbstractButton>("btnSysClose"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(!find("systemSettingsDialog"), 3000);
        QVERIFY(!m_pCtrl->setAutoStart(true, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("管理员")), qPrintable(strErr));
        QVERIFY2(m_pCtrl->addTool("judge", strErr), qPrintable(strErr));
        QVERIFY(m_pCtrl->undo());
        snap("engineer_setup");
    }

    // 20261124 ZJH 方案口令：管理员锁上；工程师改结构不让、改品种参数可以；输错不解，输对就能改；管理员不受锁
    void projectLock() {
        m_pCtrl->logout();
        loginByUi(QStringLiteral("老王"), QStringLiteral("admin-pw"));
        QCOMPARE(m_pCtrl->level(), UserLevel::Admin);
        find<QPushButton>("btnUsers")->click();
        auto* pUsers = openDialog<UsersDialog>();
        QVERIFY(pUsers);
        fill(pUsers, "dlgLockPassword", QStringLiteral("lock-pw"));
        click(pUsers, "btnLockProject");
        click(pUsers, "dlgUsersClose");
        QVERIFY(m_pCtrl->projectLocked());
        QString strErr;
        QVERIFY2(m_pCtrl->addTool("judge", strErr), qPrintable(strErr));  // 20261124 ZJH 管理员不受锁
        QVERIFY(m_pCtrl->undo());
        m_pCtrl->logout();
        loginByUi(QStringLiteral("张三"), QStringLiteral("eng-pw"));
        QVERIFY(find("btnUnlock")->isVisible());
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Setup, strErr), qPrintable(strErr));
        QVERIFY(!m_pCtrl->addTool("judge", strErr));
        QVERIFY2(strErr.contains(QStringLiteral("方案锁了")), qPrintable(strErr));
        QVERIFY2(m_pCtrl->setCalib(0.02, 0.02, strErr), qPrintable(strErr));  // 20261124 ZJH 品种参数不管锁
        find<QPushButton>("btnUnlock")->click();
        auto* pDlg = openDialog<UnlockDialog>();
        QVERIFY(pDlg);
        checkTips(pDlg, {"dlgUnlockPassword", "btnDoUnlock", "dlgUnlockCancel"});
        fill(pDlg, "dlgUnlockPassword", QStringLiteral("wrong"));
        click(pDlg, "btnDoUnlock");
        QVERIFY(!m_pCtrl->projectUnlocked());
        fill(pDlg, "dlgUnlockPassword", QStringLiteral("lock-pw"));
        click(pDlg, "btnDoUnlock");
        QVERIFY(m_pCtrl->projectUnlocked());
        QVERIFY(!find("btnUnlock")->isVisible());
        QVERIFY2(m_pCtrl->addTool("judge", strErr), qPrintable(strErr));
        // 20261124 ZJH 重新登录要重输
        m_pCtrl->logout();
        QVERIFY(!m_pCtrl->projectUnlocked());
    }

    // 20261124 ZJH 撤销、重做照修改一样查：方案锁着撤不了结构的步；工程师撤不了管理员设的方案口令
    void undoFollowsRules() {
        QString strErr;
        QVERIFY(m_pCtrl->login(QStringLiteral("张三"), QStringLiteral("eng-pw"), strErr));
        QVERIFY(m_pCtrl->setMode(AppController::Mode::Setup, strErr));
        const int nUndo = m_pCtrl->session().undoCount();
        QSignalSpy spyToast(m_pCtrl.get(), &AppController::toast);
        QVERIFY(!m_pCtrl->undo());  // 20261124 ZJH 最上面一步是加工具（结构），没解锁
        QCOMPARE(m_pCtrl->session().undoCount(), nUndo);
        QVERIFY2(spyToast.last().first().toString().contains(QStringLiteral("方案锁了")),
                 qPrintable(spyToast.last().first().toString()));
        QVERIFY(m_pCtrl->unlockProject(QStringLiteral("lock-pw"), strErr));
        QVERIFY(m_pCtrl->undo());  // 20261124 ZJH 加工具
        QVERIFY(m_pCtrl->undo());  // 20261124 ZJH 标定（品种参数）
        QVERIFY(m_pCtrl->projectLocked());
        QVERIFY(!m_pCtrl->undo());  // 20261124 ZJH 设方案口令：要管理员
        QVERIFY2(spyToast.last().first().toString().contains(QStringLiteral("管理员")),
                 qPrintable(spyToast.last().first().toString()));
        QVERIFY(m_pCtrl->projectLocked());
        QVERIFY(m_pCtrl->redo());
        QVERIFY(m_pCtrl->redo());
        m_pCtrl->logout();
        // 20261124 ZJH 方案口令连错 5 次锁
        QVERIFY(m_pCtrl->login(QStringLiteral("张三"), QStringLiteral("eng-pw"), strErr));
        for (int i = 0; i < 5; ++i) {
            QVERIFY(!m_pCtrl->unlockProject(QStringLiteral("bad"), strErr));
        }
        QVERIFY2(strErr.contains(QStringLiteral("锁 5 分钟")), qPrintable(strErr));
        QVERIFY(!m_pCtrl->unlockProject(QStringLiteral("lock-pw"), strErr));
        QVERIFY2(strErr.contains(QStringLiteral("锁到")), qPrintable(strErr));
        m_pCtrl->logout();
    }

    // 20261124 ZJH 不动太久退回操作员，从调机退回生产；生产中不退
    void idleLogout() {
        QString strErr;
        QVERIFY(m_pCtrl->login(QStringLiteral("张三"), QStringLiteral("eng-pw"), strErr));
        QVERIFY(m_pCtrl->setMode(AppController::Mode::Setup, strErr));
        const QDateTime dtNow = QDateTime::currentDateTime();
        QVERIFY(!m_pCtrl->checkIdle(dtNow.addSecs(60)));
        QVERIFY(m_pCtrl->checkIdle(dtNow.addSecs(m_pCtrl->idleMinutes() * 60 + 5)));
        QCOMPARE(m_pCtrl->level(), UserLevel::Operator);
        QCOMPARE(m_pCtrl->mode(), AppController::Mode::Production);
        // 20261124 ZJH 生产中不退
        QVERIFY(m_pCtrl->login(QStringLiteral("张三"), QStringLiteral("eng-pw"), strErr));
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        QVERIFY(!m_pCtrl->checkIdle(dtNow.addSecs(3600)));
        QCOMPARE(m_pCtrl->level(), UserLevel::Engineer);
        m_pCtrl->stop();
        // 20261124 ZJH 有人动就重新算
        m_pCtrl->noteActivity();
        QVERIFY(!m_pCtrl->checkIdle(QDateTime::currentDateTime().addSecs(60)));
        m_pCtrl->logout();
    }

    // 20261124 ZJH 连错 5 次锁 5 分钟，锁着时口令对了也不行
    void loginLockout() {
        QString strErr;
        for (int i = 0; i < 5; ++i) {
            QVERIFY(!m_pCtrl->login(QStringLiteral("小李"), QStringLiteral("bad"), strErr));
        }
        QVERIFY2(strErr.contains(QStringLiteral("锁 5 分钟")), qPrintable(strErr));
        QVERIFY(!m_pCtrl->login(QStringLiteral("小李"), QStringLiteral("op-pw1"), strErr));
        QVERIFY2(strErr.contains(QStringLiteral("锁到")), qPrintable(strErr));
        QCOMPARE(m_pCtrl->level(), UserLevel::Operator);
    }

    // 20261124 ZJH 操作页签：列出谁做了什么，能导出
    void opsTab() {
        QTabWidget* pTabs = nullptr;
        auto* pOps = find("opsPage");
        QVERIFY(pOps);
        checkTips(m_pWindow.get(), {"opsTable", "btnOpsExport"});
        for (QTabWidget* pTab : m_pWindow->findChildren<QTabWidget*>()) {
            if (pTab->indexOf(pOps) >= 0) {
                pTabs = pTab;
            }
        }
        QVERIFY(pTabs);
        pTabs->setCurrentWidget(pOps);
        QCoreApplication::processEvents();
        auto* pTable = find<QTableWidget>("opsTable");
        QVERIFY(pTable->rowCount() >= 10);
        QStringList listActions;
        for (int i = 0; i < pTable->rowCount(); ++i) {
            listActions << pTable->item(i, 1)->text() + QLatin1Char(' ') + pTable->item(i, 2)->text();
        }
        const QString strAll = listActions.join('\n');
        for (const QString& strWant :
             {QStringLiteral("建第一个管理员"), QStringLiteral("加用户 张三（工程师）"), QStringLiteral("设方案口令"),
              QStringLiteral("解锁方案失败"), QStringLiteral("登录失败：小李"), QStringLiteral("张三 退出登录")}) {
            QVERIFY2(strAll.contains(strWant), qPrintable(strWant + QStringLiteral("\n---\n") + strAll));
        }
        // 20261124 ZJH 改了工具：撤销栈里的步名进操作记录
        QVERIFY2(strAll.contains(QStringLiteral("加工具")) || strAll.contains(QStringLiteral("judge")) ||
                     strAll.contains(QStringLiteral("判定")),
                 qPrintable(strAll));
        snap("ops", pOps);
        const QString strCsv = m_tmp.filePath("ops.csv");
        m_pWindow->findChild<ProductionView*>()->setSavePicker([strCsv](const QString&) { return strCsv; });
        find<QPushButton>("btnOpsExport")->click();
        QFile file(strCsv);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QString strText = QString::fromUtf8(file.readAll());
        QVERIFY(strText.contains(QStringLiteral("时间,用户,级别,做了什么,方案,品种")));
        QVERIFY(strText.contains(QStringLiteral("权限线")));
    }

    // 20261124 ZJH PLC 寄存器表导出（docs/08 第 7 节）：连接设置、指令码（含连拍 11、12）、拍照号、每个拍照位的寄存器
    void plcExport() {
        auto* pCommands = find<QTableWidget>("plcCommands");
        QVERIFY(pCommands);
        QCOMPARE(pCommands->rowCount(), 15);  // 20261126 ZJH 加了蓝膜的五条；20261127 ZJH 对位的三条、一起拍
        checkTips(m_pWindow.get(), {"btnPlcExport"});
        const QString strCsv = m_tmp.filePath("plc.csv");
        m_pWindow->findChild<SetupView*>()->setPathPicker([strCsv](bool, const QString&) { return strCsv; });
        find<QPushButton>("btnPlcExport")->click();
        QFile file(strCsv);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray baText = file.readAll();
        QVERIFY(baText.startsWith("\xEF\xBB\xBF"));
        const QString strText = QString::fromUtf8(baText.mid(3));
        for (const QString& strWant :
             {QStringLiteral("观微 PLC 寄存器表,权限线"), QStringLiteral("连拍开始,11,拍照号"),
              QStringLiteral("连拍结束,12,拍照号"), QStringLiteral("检测,10,拍照号"), QStringLiteral("1,工位1,拍照位1"),
              QStringLiteral("工位1 / 拍照位1（拍照号 1，基址 D100）"), QStringLiteral("谁写,地址,含义")}) {
            QVERIFY2(strText.contains(strWant), qPrintable(strWant + QStringLiteral("\n---\n") + strText));
        }
        QVERIFY2(strText.contains(QStringLiteral("PLC 写,D100,")), qPrintable(strText));
    }

    // 20261124 ZJH 重开：用户还在，开出来是操作员
    void reopen() {
        m_pWindow.reset();
        m_pCtrl.reset();
        AppController ctrl(m_tmp.filePath("data"), nullptr, true);
        QVERIFY(ctrl.permissionsOn());
        QCOMPARE(ctrl.level(), UserLevel::Operator);
        QCOMPARE(ctrl.users().size(), 3);
    }
};

QTEST_MAIN(TstUiP6a)
#include "tst_ui_p6a.moc"
