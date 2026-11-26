// 20261125 ZJH 开着方案时换方案、新建方案（顶栏方案下拉）：原来只有“还没有方案”时的欢迎页能新建，开着方案后
// 既不能新建也不能换。下拉列出数据根下的方案和“新建方案…”，选中就换（不弹确定，硬规则 2）；换方案不进撤销栈；
// 生产中、不是管理员不让换；打不开留在原方案并说清原因；换完记成上次的方案
#include <QtTest>

#include <QComboBox>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>

#include "AppController.h"
#include "Dialogs.h"
#include "MainWindow.h"
#include "Theme.h"
#include "gw/core/Paths.h"

using namespace gw;

class TstUiProjectSwitch : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_tmp;  // 20261125 ZJH 数据根
    std::unique_ptr<AppController> m_pCtrl;
    std::unique_ptr<MainWindow> m_pWindow;
    QString m_strDirA;  // 20261125 ZJH 甲线方案目录
    QString m_strDirB;  // 20261125 ZJH 乙线方案目录

    QComboBox* combo() { return m_pWindow->findChild<QComboBox*>(QStringLiteral("projectCombo")); }

    // 20261125 ZJH 下拉里某个方案名在第几项；没有为 −1
    int indexOf(const QString& strName) {
        QComboBox* pCombo = combo();
        for (int i = 0; i < pCombo->count(); ++i) {
            if (pCombo->itemText(i) == strName) {
                return i;
            }
        }
        return -1;
    }

    // 20261125 ZJH 像人在下拉里选一项
    void choose(int nIndex) {
        QComboBox* pCombo = combo();
        QVERIFY(nIndex >= 0 && nIndex < pCombo->count());
        pCombo->setCurrentIndex(nIndex);
        Q_EMIT pCombo->activated(nIndex);
        QCoreApplication::processEvents();
    }

    // 20261125 ZJH 现在开着的那个小框（关掉的还没删时跳过）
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

    // 20261125 ZJH app-state.json 里记的上次方案
    QString lastProject() {
        QFile file(QDir(m_tmp.filePath("data")).filePath("app-state.json"));
        if (!file.open(QIODevice::ReadOnly)) {
            return {};
        }
        const QString strLast = QJsonDocument::fromJson(file.readAll()).object().value("lastProject").toString();
        // 20261126 ZJH 方案根下的记相对路径
        return QDir(projectsDir(m_tmp.filePath("data"))).filePath(strLast);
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
        QVERIFY2(m_pCtrl->newProject("甲线", "品种1", {{"工位1", 1}}, strErr), qPrintable(strErr));
        m_strDirA = m_pCtrl->currentProjectDir();
    }

    // 20261125 ZJH 开着方案时顶栏有方案下拉：当前方案选中、最后一项“新建方案…”、每项都有悬停说明
    void comboShowsProjects() {
        m_pWindow->refresh();
        QComboBox* pCombo = combo();
        QVERIFY(pCombo);
        QVERIFY(pCombo->isVisible());
        QVERIFY(pCombo->isEnabled());
        QVERIFY(!pCombo->toolTip().trimmed().isEmpty());
        QCOMPARE(pCombo->count(), 2);
        QCOMPARE(pCombo->currentText(), QStringLiteral("甲线"));
        QVERIFY(pCombo->itemText(1).contains(QStringLiteral("新建方案")));
        // 20261125 ZJH 下拉和欢迎页用同一份方案目录（AppController::projectDirs）；新建的方案落盘后才算在里面
        QString strErr;
        QVERIFY2(m_pCtrl->session().flush(strErr), qPrintable(strErr));
        m_pWindow->refresh();
        QCOMPARE(m_pCtrl->projectDirs().size(), 1);
        QVERIFY(QFileInfo(pCombo->itemData(0).toString()) == QFileInfo(m_pCtrl->projectDirs().first()));
        for (int i = 0; i < pCombo->count(); ++i) {
            QVERIFY2(!pCombo->itemData(i, Qt::ToolTipRole).toString().isEmpty(), qPrintable(pCombo->itemText(i)));
        }
    }

    // 20261125 ZJH 开着方案时从下拉新建：弹现有的新建小框，建好就换过去
    void newFromCombo() {
        choose(combo()->count() - 1);
        auto* pDlg = openDialog<NewProjectDialog>();
        QVERIFY(pDlg);
        pDlg->findChild<QLineEdit*>("dlgProjectName")->setText(QStringLiteral("乙线"));
        pDlg->findChild<QSpinBox*>("dlgStations")->setValue(2);
        pDlg->findChild<QPushButton*>("btnCreateProject")->click();
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->doc()->project.strName, QStringLiteral("乙线"));
        QCOMPARE(m_pCtrl->doc()->project.listStations.size(), 2);
        m_strDirB = m_pCtrl->currentProjectDir();
        QVERIFY(QFileInfo(m_strDirB) != QFileInfo(m_strDirA));
        QCOMPARE(combo()->count(), 3);
        QCOMPARE(combo()->currentText(), QStringLiteral("乙线"));
    }

    // 20261125 ZJH 选甲线：换过去，内容是甲线的；撤销栈清空；记成上次的方案；乙线落了盘再换回来内容还在
    void switchByCombo() {
        choose(indexOf(QStringLiteral("甲线")));
        QCOMPARE(m_pCtrl->doc()->project.strName, QStringLiteral("甲线"));
        QCOMPARE(m_pCtrl->doc()->project.listStations.size(), 1);
        QVERIFY(QFileInfo(m_pCtrl->currentProjectDir()) == QFileInfo(m_strDirA));
        QVERIFY(!m_pCtrl->session().canUndo());
        QCOMPARE(combo()->currentText(), QStringLiteral("甲线"));
        QVERIFY(QFileInfo(lastProject()) == QFileInfo(m_strDirA));
        QVERIFY(m_pCtrl->currentShot());  // 20261125 ZJH 选中了一个拍照位，画面能画

        choose(indexOf(QStringLiteral("乙线")));
        QCOMPARE(m_pCtrl->doc()->project.strName, QStringLiteral("乙线"));
        QCOMPARE(m_pCtrl->doc()->project.listStations.size(), 2);
        QVERIFY(QFileInfo(lastProject()) == QFileInfo(m_strDirB));
    }

    // 20261125 ZJH 选的就是当前方案：不重开，钉图还在
    void sameProjectKeepsPinned() {
        QString strErr;
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        QVERIFY(m_pCtrl->pinned());
        choose(indexOf(QStringLiteral("乙线")));
        QVERIFY(m_pCtrl->pinned());
        QVERIFY2(m_pCtrl->switchProject(m_strDirB, strErr), qPrintable(strErr));
        QVERIFY(m_pCtrl->pinned());
    }

    // 20261125 ZJH 生产中：下拉标灰，控制器也拒绝，生产不被悄悄停掉
    void refuseWhileRunning() {
        QString strErr;
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        m_pWindow->refresh();
        QVERIFY(!combo()->isEnabled());
        QVERIFY(combo()->toolTip().contains(QStringLiteral("生产中")));
        QVERIFY(!m_pCtrl->switchProject(m_strDirA, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("先停止")), qPrintable(strErr));
        QVERIFY(m_pCtrl->running());
        QCOMPARE(m_pCtrl->doc()->project.strName, QStringLiteral("乙线"));
        // 20261125 ZJH 从别的路径新建也一样拦
        QVERIFY(!m_pCtrl->newProject("丙线", "品种1", {{"工位1", 1}}, strErr));
        QVERIFY(m_pCtrl->running());
        m_pCtrl->stop();
        m_pWindow->refresh();
        QVERIFY(combo()->isEnabled());
    }

    // 20261125 ZJH 方案文件坏了：列得出来（用目录名），选它报原因，留在原方案
    void brokenProjectStays() {
        const QString strBad = QDir(projectsDir(m_tmp.filePath("data"))).filePath(QStringLiteral("坏方案"));
        QVERIFY(QDir().mkpath(strBad));
        QFile file(QDir(strBad).filePath("project.json"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("{ 不是 json");
        file.close();
        // 20261125 ZJH 没有 project.json 的目录不列
        QVERIFY(QDir().mkpath(QDir(projectsDir(m_tmp.filePath("data"))).filePath(QStringLiteral("空目录"))));
        m_pWindow->refresh();
        QVERIFY(indexOf(QStringLiteral("坏方案")) >= 0);
        QCOMPARE(indexOf(QStringLiteral("空目录")), -1);
        QString strErr;
        QVERIFY(!m_pCtrl->switchProject(strBad, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("还是原来的方案")), qPrintable(strErr));
        QCOMPARE(m_pCtrl->doc()->project.strName, QStringLiteral("乙线"));
        QVERIFY(QFileInfo(lastProject()) == QFileInfo(m_strDirB));
        // 20261125 ZJH 从界面选也一样，下拉回到当前方案
        choose(indexOf(QStringLiteral("坏方案")));
        QCOMPARE(m_pCtrl->doc()->project.strName, QStringLiteral("乙线"));
        QCOMPARE(combo()->currentText(), QStringLiteral("乙线"));
        QVERIFY(QDir(strBad).removeRecursively());
    }

    // 20261125 ZJH 建了账号后：工程师换不了方案（下拉标灰、控制器拒绝），管理员能换
    void needsAdmin() {
        QString strErr;
        QVERIFY2(m_pCtrl->createFirstAdmin(QStringLiteral("老王"), QStringLiteral("admin-pw"), strErr),
                 qPrintable(strErr));
        QVERIFY2(m_pCtrl->addUser(QStringLiteral("张三"), UserLevel::Engineer, QStringLiteral("eng-pw"), strErr),
                 qPrintable(strErr));
        m_pCtrl->logout();
        QVERIFY2(m_pCtrl->login(QStringLiteral("张三"), QStringLiteral("eng-pw"), strErr), qPrintable(strErr));
        m_pWindow->refresh();
        QVERIFY(!combo()->isEnabled());
        QVERIFY(combo()->toolTip().contains(QStringLiteral("管理员")));
        QVERIFY(!m_pCtrl->switchProject(m_strDirA, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("管理员")), qPrintable(strErr));
        QCOMPARE(m_pCtrl->doc()->project.strName, QStringLiteral("乙线"));
        m_pCtrl->logout();
        QVERIFY2(m_pCtrl->login(QStringLiteral("老王"), QStringLiteral("admin-pw"), strErr), qPrintable(strErr));
        m_pWindow->refresh();
        QVERIFY(combo()->isEnabled());
        QVERIFY2(m_pCtrl->switchProject(m_strDirA, strErr), qPrintable(strErr));
        QCOMPARE(m_pCtrl->doc()->project.strName, QStringLiteral("甲线"));
    }

    // 20261125 ZJH 重开软件打开的是最后换到的方案
    void reopenOpensLastSwitched() {
        QString strErr;
        QVERIFY2(m_pCtrl->session().flush(strErr), qPrintable(strErr));
        AppController ctrl(m_tmp.filePath("data"), nullptr, true);
        QVERIFY2(ctrl.openLastProject(strErr), qPrintable(strErr));
        QCOMPARE(ctrl.doc()->project.strName, QStringLiteral("甲线"));
    }

    void cleanupTestCase() {
        m_pWindow.reset();
        m_pCtrl.reset();
    }
};

QTEST_MAIN(TstUiProjectSwitch)
#include "tst_ui_project_switch.moc"
