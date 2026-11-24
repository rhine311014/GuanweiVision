// 20261119 ZJH 观微主程序入口：装日志和崩溃记录，打开上次的方案，全屏显示
#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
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
    parser.process(app);
    const QString strDataRoot = parser.isSet(optData) ? parser.value(optData) : gw::defaultDataRoot();

    gw::LogConfig cfgLog;  // 20261119 ZJH 日志写到 <数据根>/logs
    cfgLog.strDir = gw::logsDir(strDataRoot);
    cfgLog.strFilePrefix = QStringLiteral("guanwei");
    cfgLog.bConsole = false;
    cfgLog.eMinLevel = QtInfoMsg;
    gw::installLogHandler(cfgLog);
    gw::installCrashHandler(gw::logsDir(strDataRoot));
    qCInfo(lcCore).noquote() << "观微启动，数据根" << QDir::toNativeSeparators(strDataRoot);

    gw::applyTheme(app);
    gw::AppController controller(strDataRoot);
    QString strErr;
    controller.openLastProject(strErr);  // 20261119 ZJH 打不开就停在“新建方案”
    gw::MainWindow mainWindow(controller);
    if (!strErr.isEmpty()) {
        mainWindow.showToast(strErr);
    }
    mainWindow.showFullScreen();  // 20261119 ZJH 打开即全屏（硬规则 1）
    // 20261124 ZJH 方案里勾了开机自动开始生产：窗口出来后开始（打开时有报警就不开，报警说清）
    QTimer::singleShot(0, &controller, [&controller] { controller.autoStartAfterLaunch(); });
    const int nRet = app.exec();
    qCInfo(lcCore) << "观微退出，退出码" << nRet;
    return nRet;
}
