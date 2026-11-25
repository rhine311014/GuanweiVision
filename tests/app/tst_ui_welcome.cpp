// 20261125 ZJH 没有方案时的欢迎页（用户 2026-11-25 现场：方案拷进了 projects，打开观微还是“还没有方案”，只有〔新建方案〕）：
// 数据根 projects 下有的方案一个一个列出来，点了就打开；上次的方案打不开时原因一直写在页上，不只闪一下
#include <QtTest>

#include <QAbstractButton>
#include <QLabel>

#include "AppController.h"
#include "MainWindow.h"
#include "Theme.h"
#include "gw/core/Paths.h"

using namespace gw;

class TstUiWelcome : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_tmp;  // 20261125 ZJH 临时目录（每条用例各用一个数据根）

    // 20261125 ZJH 在数据根里建一个方案（用一个临时的控制器建好就关）
    static void makeProject(const QString& strDataRoot, const QString& strName) {
        AppController ctrl(strDataRoot);
        QString strErr;
        QVERIFY2(ctrl.newProject(strName, QStringLiteral("品种1"), {{QStringLiteral("工位1"), 1}}, strErr),
                 qPrintable(strErr));
        QVERIFY2(ctrl.session().flush(strErr), qPrintable(strErr));
    }

    // 20261125 ZJH 忘掉上次的方案（像装完第一次打开）
    static void forgetLast(const QString& strDataRoot) {
        QFile::remove(QDir(strDataRoot).filePath(QStringLiteral("app-state.json")));
        QFile::remove(QDir(strDataRoot).filePath(QStringLiteral("app-state.json.bak")));
    }

    // 20261125 ZJH 欢迎页上列出来的打开方案按钮
    static QList<QAbstractButton*> openButtons(QWidget* pRoot) {
        QList<QAbstractButton*> listButtons;
        for (QAbstractButton* pButton : pRoot->findChildren<QAbstractButton*>()) {
            if (pButton->objectName().startsWith(QStringLiteral("btnOpenProject_")) && pButton->isVisible()) {
                listButtons << pButton;
            }
        }
        return listButtons;
    }

private Q_SLOTS:
    void initTestCase() {
        QVERIFY(m_tmp.isValid());
        applyTheme(*qApp);
    }

    // 20261125 ZJH projects 下有两个方案、没记上次的：欢迎页列出两个，点一个就打开它，下次开机就是它
    void pickProject() {
        const QString strData = m_tmp.filePath(QStringLiteral("pick"));
        makeProject(strData, QStringLiteral("甲方案"));
        makeProject(strData, QStringLiteral("乙方案"));
        forgetLast(strData);
        AppController ctrl(strData);
        QString strErr;
        QVERIFY(!ctrl.openLastProject(strErr));
        QVERIFY2(strErr.isEmpty(), qPrintable(strErr));  // 20261125 ZJH 第一次用：不算错
        MainWindow window(ctrl);
        window.resize(1440, 860);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVERIFY(window.findChild<QWidget*>(QStringLiteral("btnNewProject"))->isVisible());
        const QList<QAbstractButton*> listButtons = openButtons(&window);
        QCOMPARE(listButtons.size(), 2);
        QStringList listTexts;
        for (QAbstractButton* pButton : listButtons) {
            listTexts << pButton->text();
            QVERIFY2(!pButton->toolTip().isEmpty(), qPrintable(pButton->objectName()));  // 20261125 ZJH 硬规则 12
        }
        QVERIFY2(listTexts.join('|').contains(QStringLiteral("乙方案")), qPrintable(listTexts.join('|')));
        QAbstractButton* pYi = nullptr;  // 20261125 ZJH 乙方案那个按钮
        for (QAbstractButton* pButton : listButtons) {
            pYi = pButton->text().contains(QStringLiteral("乙方案")) ? pButton : pYi;
        }
        QVERIFY(pYi);
        QTest::mouseClick(pYi, Qt::LeftButton);
        QVERIFY(ctrl.hasProject());
        QCOMPARE(ctrl.doc()->project.strName, QStringLiteral("乙方案"));
        QVERIFY(!window.findChild<QWidget*>(QStringLiteral("btnNewProject"))->isVisible());
        // 20261125 ZJH 记成上次的方案：重开就是它
        AppController ctrlAgain(strData);
        QVERIFY2(ctrlAgain.openLastProject(strErr), qPrintable(strErr));
        QCOMPARE(ctrlAgain.doc()->project.strName, QStringLiteral("乙方案"));
    }

    // 20261125 ZJH 上次的方案被挪走了：打不开要说清，原因一直写在欢迎页上；别的方案照样列出来
    void lastGone() {
        const QString strData = m_tmp.filePath(QStringLiteral("gone"));
        makeProject(strData, QStringLiteral("丙方案"));
        forgetLast(strData);
        QDir().mkpath(strData);
        QFile file(QDir(strData).filePath(QStringLiteral("app-state.json")));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QStringLiteral("{\"lastProject\": \"%1\"}").arg(QDir(strData).filePath("projects/挪走了")).toUtf8());
        file.close();
        AppController ctrl(strData);
        QString strErr;
        QVERIFY(!ctrl.openLastProject(strErr));
        QVERIFY2(strErr.contains(QStringLiteral("挪走了")), qPrintable(strErr));
        MainWindow window(ctrl);
        window.setOpenError(strErr);
        window.resize(1440, 860);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto* pErr = window.findChild<QLabel*>(QStringLiteral("welcomeError"));
        QVERIFY(pErr && pErr->isVisible());
        QVERIFY2(pErr->text().contains(QStringLiteral("挪走了")), qPrintable(pErr->text()));
        QCOMPARE(openButtons(&window).size(), 1);
    }

    // 20261125 ZJH 列出来的方案坏了：点了打不开，停在欢迎页，原因写在页上（不能装作打开了）
    void brokenProject() {
        const QString strData = m_tmp.filePath(QStringLiteral("broken"));
        makeProject(strData, QStringLiteral("丁方案"));
        forgetLast(strData);
        const QString strDir = QDir(projectsDir(strData)).filePath(QStringLiteral("丁方案"));
        for (const QString& strFile : {QStringLiteral("project.json"), QStringLiteral("project.json.bak")}) {
            QFile file(QDir(strDir).filePath(strFile));
            if (strFile == QStringLiteral("project.json") || file.exists()) {
                QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
                file.write("{ 坏了");
            }
        }
        AppController ctrl(strData);
        MainWindow window(ctrl);
        window.resize(1440, 860);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const QList<QAbstractButton*> listButtons = openButtons(&window);
        QCOMPARE(listButtons.size(), 1);
        QTest::mouseClick(listButtons.front(), Qt::LeftButton);
        QVERIFY(!ctrl.hasProject());
        auto* pErr = window.findChild<QLabel*>(QStringLiteral("welcomeError"));
        QVERIFY(pErr && pErr->isVisible());
        QVERIFY2(!pErr->text().isEmpty(), "没写原因");
    }

    // 20261125 ZJH projects 下什么都没有：只有〔新建方案〕，不显示原因
    void empty() {
        const QString strData = m_tmp.filePath(QStringLiteral("empty"));
        AppController ctrl(strData);
        MainWindow window(ctrl);
        window.resize(1440, 860);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVERIFY(openButtons(&window).isEmpty());
        QVERIFY(window.findChild<QWidget*>(QStringLiteral("btnNewProject"))->isVisible());
        QVERIFY(!window.findChild<QWidget*>(QStringLiteral("welcomeError"))->isVisible());
    }
};

QTEST_MAIN(TstUiWelcome)
#include "tst_ui_welcome.moc"
