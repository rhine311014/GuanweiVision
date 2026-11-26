// 20261119 ZJH 观微主程序入口：装日志和崩溃记录，打开上次的方案，全屏显示
#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QSettings>
#include <QTimer>

#include "AppController.h"
#include "MainWindow.h"
#include "Theme.h"
#include "gw/core/CrashHandler.h"
#include "gw/core/Log.h"
#include "gw/core/Paths.h"

// 20261119 ZJH 程序入口
// 参数: --data <目录> 指定数据根
// 返回: 事件循环退出码
int main(int argc, char* argv[]) {
    QApplication app(argc, argv);  // 20261119 ZJH Widgets 应用对象，必须先于任何窗口创建
    QApplication::setApplicationName(QStringLiteral("Guanwei"));

    QCommandLineParser parser;  // 20261119 ZJH 解析 --data
    const QCommandLineOption optData(QStringLiteral("data"), QStringLiteral("数据根目录"), QStringLiteral("目录"));
    parser.addOption(optData);
    // 20261126 ZJH 方案根：缺省程序目录下的 projects（用户 2026-11-26：方案跟着软件文件夹走）
    const QCommandLineOption optProjects(QStringLiteral("projects"), QStringLiteral("方案目录"),
                                         QStringLiteral("目录"));
    parser.addOption(optProjects);
    // 20261124 ZJH 崩了自己重开时带上，开起来说一声
    const QCommandLineOption optAfterCrash(QStringLiteral("after-crash"), QStringLiteral("上次崩了，自动重开的"));
    parser.addOption(optAfterCrash);
    parser.process(app);
    const QString strDataRoot = parser.isSet(optData) ? parser.value(optData) : gw::defaultDataRoot();
    const QString strProjectsRoot =
        parser.isSet(optProjects) ? parser.value(optProjects) : gw::defaultProjectsRoot();  // 20261126 ZJH 方案根

    gw::LogConfig cfgLog;  // 20261119 ZJH 日志写到 <数据根>/logs
    cfgLog.strDir = gw::logsDir(strDataRoot);
    cfgLog.strFilePrefix = QStringLiteral("guanwei");
    cfgLog.bConsole = false;
    cfgLog.eMinLevel = QtInfoMsg;
    gw::installLogHandler(cfgLog);
    gw::installCrashHandler(gw::logsDir(strDataRoot));
    qCInfo(lcCore).noquote() << "观微" << GW_VERSION_STRING << "启动，数据根" << QDir::toNativeSeparators(strDataRoot)
                             << (parser.isSet(optAfterCrash) ? "（上次崩了，自动重开）" : "");
    // 20261124 ZJH 崩了自己重开：安装包里勾的（写在注册表，缺省开）；开了不到 1 分钟就崩的不重开（docs/08 问题 9）
    const QSettings settingsInstall(QStringLiteral("HKEY_LOCAL_MACHINE\\SOFTWARE\\Guanwei"), QSettings::NativeFormat);
    if (settingsInstall.value(QStringLiteral("RestartOnCrash"), 1).toInt() != 0) {
        QStringList listRestartArgs{QStringLiteral("--after-crash")};
        if (parser.isSet(optData)) {
            listRestartArgs << QStringLiteral("--data") << strDataRoot;
        }
        // 20261126 ZJH 指了方案根：重开时照样带上
        if (parser.isSet(optProjects)) {
            listRestartArgs << QStringLiteral("--projects") << strProjectsRoot;
        }
        gw::setRestartOnCrash(listRestartArgs, 60);
    }

    gw::applyTheme(app);
    gw::AppController controller(strDataRoot, nullptr, false, strProjectsRoot);
    qCInfo(lcCore).noquote() << "方案目录" << QDir::toNativeSeparators(strProjectsRoot);
    // 20261126 ZJH 老版本把方案存在 <数据根>/projects：第一次开机复制到软件目录（老的不删）
    QStringList listCopied, listAdoptWarnings;
    controller.adoptOldProjects(listCopied, listAdoptWarnings);
    QString strErr;
    controller.openLastProject(strErr);  // 20261119 ZJH 打不开就停在欢迎页（列出 projects 下的方案、写原因）
    gw::MainWindow mainWindow(controller);
    // 20261126 ZJH 复制过来了：说一声在哪（没复制成的 adoptOldProjects 自己报警）
    if (!listCopied.isEmpty()) {
        mainWindow.showToast(QStringLiteral("老方案 %1 个已复制到软件目录 %2（原来的还在 %3）")
                                 .arg(listCopied.size())
                                 .arg(QDir::toNativeSeparators(strProjectsRoot),
                                      QDir::toNativeSeparators(gw::projectsDir(strDataRoot))));
    }
    if (!strErr.isEmpty()) {
        mainWindow.setOpenError(strErr);  // 20261125 ZJH 原因一直写在欢迎页上（提示条几秒就没了）
        mainWindow.showToast(strErr);
    }
    // 20261124 ZJH 崩了重开的：报警，开机自动开始生产就不开
    if (parser.isSet(optAfterCrash)) {
        controller.noteRestartedAfterCrash(gw::logsDir(strDataRoot));
    }
    mainWindow.showFullScreen();  // 20261119 ZJH 打开即全屏（硬规则 1）
    // 20261124 ZJH 方案里勾了开机自动开始生产：窗口出来后开始（打开时有报警就不开，报警说清）
    QTimer::singleShot(0, &controller, [&controller] { controller.autoStartAfterLaunch(); });
    const int nRet = app.exec();
    qCInfo(lcCore) << "观微退出，退出码" << nRet;
    return nRet;
}
