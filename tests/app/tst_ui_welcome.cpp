// 20261125 ZJH 没有方案时的欢迎页（用户 2026-11-25 现场：方案拷进了 projects，打开观微还是“还没有方案”，只有〔新建方案〕）：
// 数据根 projects 下有的方案一个一个列出来，点了就打开；上次的方案打不开时原因一直写在页上，不只闪一下
#include <QtTest>

#include <QAbstractButton>
#include <QJsonDocument>
#include <QJsonObject>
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

    // 20261126 ZJH 缺省数据根就是程序目录（不再是 ProgramData）；老位置只用来搬老数据
    void defaultRootIsAppFolder() {
        QCOMPARE(QFileInfo(defaultDataRoot()), QFileInfo(QCoreApplication::applicationDirPath()));
        QCOMPARE(QFileInfo(projectsDir(defaultDataRoot())),
                 QFileInfo(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("projects"))));
        const QString strProgramData = qEnvironmentVariable("ProgramData");
        // 20261126 ZJH 正常 Windows 都有 ProgramData；没有时没有老数据可搬
        if (strProgramData.isEmpty()) {
            QVERIFY(legacyDataRoot().isEmpty());
        } else {
            QCOMPARE(QFileInfo(legacyDataRoot()), QFileInfo(QDir(strProgramData).filePath(QStringLiteral("Guanwei"))));
            QVERIFY(QFileInfo(legacyDataRoot()) != QFileInfo(defaultDataRoot()));
        }
    }

    // 20261126 ZJH 方案、用户都跟着软件文件夹走（用户 2026-11-26）：都在数据根（缺省程序目录）下，上次的方案记相对路径，
    // 整个软件文件夹挪个地方（换盘符、拷到别的机器）开机照样打开、用户照样在
    void dataFollowsAppFolder() {
        const QString strApp = m_tmp.filePath(QStringLiteral("portable/软件甲"));
        {
            AppController ctrl(strApp);
            QString strErr;
            QVERIFY2(ctrl.newProject(QStringLiteral("甲方案"), QStringLiteral("品种1"), {{QStringLiteral("工位1"), 1}},
                                     strErr),
                     qPrintable(strErr));
            QVERIFY2(ctrl.session().flush(strErr), qPrintable(strErr));
            QVERIFY2(ctrl.createFirstAdmin(QStringLiteral("老王"), QStringLiteral("abc12345"), strErr),
                     qPrintable(strErr));
        }
        QFile fileState(QDir(strApp).filePath(QStringLiteral("app-state.json")));
        QVERIFY(fileState.open(QIODevice::ReadOnly));
        QCOMPARE(QJsonDocument::fromJson(fileState.readAll()).object().value("lastProject").toString(),
                 QStringLiteral("甲方案"));
        fileState.close();
        // 20261126 ZJH 整个软件文件夹改名（等于拷到别处）：照样打开，用户还在
        const QString strMoved = m_tmp.filePath(QStringLiteral("portable/软件乙"));
        QVERIFY(QDir().rename(strApp, strMoved));
        AppController ctrl(strMoved);
        QString strErr;
        QVERIFY2(ctrl.openLastProject(strErr), qPrintable(strErr));
        QCOMPARE(ctrl.doc()->project.strName, QStringLiteral("甲方案"));
        QVERIFY(ctrl.currentProjectDir().contains(QStringLiteral("软件乙")));
        QVERIFY(ctrl.permissionsOn());
        QVERIFY2(ctrl.login(QStringLiteral("老王"), QStringLiteral("abc12345"), strErr), qPrintable(strErr));
    }

    // 20261126 ZJH 老版本的数据在 %ProgramData%/Guanwei：开机复制到软件目录（老的不删），上次的方案换成新位置、
    // 用户照样能登录；只搬一次（软件目录里删掉的方案不再冒出来）；软件目录已有同名的不盖
    void adoptOldData() {
        const QString strOld = m_tmp.filePath(QStringLiteral("adopt/ProgramData/Guanwei"));
        makeProject(strOld, QStringLiteral("老方案"));
        makeProject(strOld, QStringLiteral("同名方案"));
        {
            AppController ctrl(strOld);
            QString strErr;
            QVERIFY2(ctrl.createFirstAdmin(QStringLiteral("老王"), QStringLiteral("abc12345"), strErr),
                     qPrintable(strErr));
        }
        QVERIFY(QDir().mkpath(QDir(strOld).filePath(QStringLiteral("records"))));
        for (const QString& strFile : {QStringLiteral("20261125.jsonl"), QStringLiteral("20261126.jsonl")}) {
            QFile file(QDir(strOld).filePath(QStringLiteral("records/") + strFile));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("老的\n");
        }
        const QString strApp = m_tmp.filePath(QStringLiteral("adopt/软件"));
        // 20261126 ZJH 软件目录里已经有一个同名方案和一天的记录（内容不同）：不能被老的盖掉
        QVERIFY(QDir().mkpath(QDir(strApp).filePath(QStringLiteral("projects/同名方案"))));
        QVERIFY(QDir().mkpath(QDir(strApp).filePath(QStringLiteral("records"))));
        for (const QString& strFile :
             {QStringLiteral("projects/同名方案/project.json"), QStringLiteral("records/20261126.jsonl")}) {
            QFile file(QDir(strApp).filePath(strFile));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("新的");
        }
        {
            AppController ctrl(strApp);
            QVERIFY(!ctrl.permissionsOn());  // 20261126 ZJH 搬之前软件目录里还没有用户
            QStringList listCopied, listWarnings;
            ctrl.adoptOldData(strOld, listCopied, listWarnings);
            const QString strCopied = listCopied.join('|');
            QVERIFY2(strCopied.contains(QStringLiteral("老方案")) && !strCopied.contains(QStringLiteral("同名方案")),
                     qPrintable(strCopied));
            QVERIFY2(strCopied.contains(QStringLiteral("用户")), qPrintable(strCopied));
            // 20261126 ZJH 个数不卡死：老位置建管理员时还记了一条操作记录（记录库也在 records 下）
            QVERIFY2(strCopied.contains(QStringLiteral("records 里")), qPrintable(strCopied));
            QCOMPARE(listWarnings.size(), 1);  // 20261126 ZJH 同名的记录没盖，说一声
            QVERIFY2(listWarnings.front().contains(QStringLiteral("20261126.jsonl")), qPrintable(listWarnings.front()));
            QVERIFY(ctrl.permissionsOn());  // 20261126 ZJH 用户搬过来就生效
            QString strErr;
            QVERIFY2(ctrl.login(QStringLiteral("老王"), QStringLiteral("abc12345"), strErr), qPrintable(strErr));
            // 20261126 ZJH 老的上次方案是同名方案（最后建的）：记成软件目录下那个（假的，打不开，原因里有名字）
            QVERIFY(!ctrl.openLastProject(strErr));
            QVERIFY2(strErr.contains(QStringLiteral("同名方案")), qPrintable(strErr));
        }
        // 20261126 ZJH 老的都还在；同名的没被盖
        QVERIFY(QFileInfo::exists(QDir(strOld).filePath(QStringLiteral("projects/老方案/project.json"))));
        QVERIFY(QFileInfo::exists(QDir(strOld).filePath(QStringLiteral("users.json"))));
        for (const QString& strFile :
             {QStringLiteral("projects/同名方案/project.json"), QStringLiteral("records/20261126.jsonl")}) {
            QFile file(QDir(strApp).filePath(strFile));
            QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(file.readAll(), QByteArray("新的"));
        }
        QVERIFY(QFileInfo::exists(QDir(strApp).filePath(QStringLiteral("records/20261125.jsonl"))));
        QVERIFY(!QFileInfo::exists(QDir(strApp).filePath(QStringLiteral("projects/老方案.copying"))));
        AppController ctrl(strApp);
        QString strErr;
        QVERIFY2(ctrl.openProject(QDir(strApp).filePath(QStringLiteral("projects/老方案")), strErr),
                 qPrintable(strErr));
        QCOMPARE(ctrl.doc()->project.strName, QStringLiteral("老方案"));
        // 20261126 ZJH 软件目录里删掉老方案：下次开机不再搬回来
        QVERIFY(QDir(QDir(strApp).filePath(QStringLiteral("projects/老方案"))).removeRecursively());
        AppController ctrlAgain(strApp);
        QStringList listCopied, listWarnings;
        ctrlAgain.adoptOldData(strOld, listCopied, listWarnings);
        QVERIFY(listCopied.isEmpty());
        QVERIFY(listWarnings.isEmpty());
        QVERIFY(!QFileInfo::exists(QDir(strApp).filePath(QStringLiteral("projects/老方案"))));
    }

    // 20261126 ZJH 老的上次方案搬过来了：开机打开的是软件目录下那份；老位置就是数据根时什么也不做
    void adoptOpensNewCopy() {
        const QString strOld = m_tmp.filePath(QStringLiteral("adopt2/ProgramData/Guanwei"));
        makeProject(strOld, QStringLiteral("现场方案"));
        {
            AppController ctrl(strOld);
            QStringList listCopied, listWarnings;
            ctrl.adoptOldData(strOld, listCopied, listWarnings);
            QVERIFY(listCopied.isEmpty() && listWarnings.isEmpty());
        }
        const QString strApp = m_tmp.filePath(QStringLiteral("adopt2/软件"));
        AppController ctrl(strApp);
        QStringList listCopied, listWarnings;
        ctrl.adoptOldData(strOld, listCopied, listWarnings);
        QCOMPARE(listCopied.size(), 1);
        QString strErr;
        QVERIFY2(ctrl.openLastProject(strErr), qPrintable(strErr));
        QCOMPARE(QFileInfo(ctrl.currentProjectDir()),
                 QFileInfo(QDir(strApp).filePath(QStringLiteral("projects/现场方案"))));
    }
};

QTEST_MAIN(TstUiWelcome)
#include "tst_ui_welcome.moc"
