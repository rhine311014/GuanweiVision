// 20261119 ZJH 观微主程序入口：装日志和崩溃记录，打开全屏主窗口
#include <QApplication>
#include <QCommandLineParser>
#include <QDir>

#include "MainWindow.h"
#include "gw/core/CrashHandler.h"
#include "gw/core/Log.h"
#include "gw/core/Paths.h"

// 20261119 ZJH 程序入口
// 参数: argc/argv - 命令行；--data <目录> 指定数据根
// 返回: 事件循环退出码
int main(int argc, char* argv[]) {
    QApplication app(argc, argv);  // 20261119 ZJH Widgets 应用对象，必须先于任何窗口创建
    QApplication::setApplicationName(QStringLiteral("Guanwei"));

    QCommandLineParser parser;  // 20261119 ZJH 解析 --data
    const QCommandLineOption optData(QStringLiteral("data"), QStringLiteral("数据根目录"), QStringLiteral("目录"));
    parser.addOption(optData);
    parser.process(app);  // 20261119 ZJH 不认识的参数由 Qt 报错退出
    // 20261119 ZJH 给了 --data 用它，否则用缺省数据根
    const QString strDataRoot = parser.isSet(optData) ? parser.value(optData) : gw::defaultDataRoot();

    gw::LogConfig cfgLog;  // 20261119 ZJH 日志写到 <数据根>/logs，前缀 guanwei
    cfgLog.strDir = gw::logsDir(strDataRoot);
    cfgLog.strFilePrefix = QStringLiteral("guanwei");
    cfgLog.bConsole = false;  // 20261119 ZJH 窗口程序没有控制台
    gw::installLogHandler(cfgLog);
    gw::installCrashHandler(gw::logsDir(strDataRoot));  // 20261119 ZJH dump 和日志放一起，现场一次拷走
    qCInfo(lcCore).noquote() << "观微启动，数据根" << QDir::toNativeSeparators(strDataRoot);

    gw::MainWindow mainWindow;    // 20261119 ZJH 主窗口
    mainWindow.showFullScreen();  // 20261119 ZJH 打开即全屏（硬规则 1）
    const int nRet = app.exec();  // 20261119 ZJH 进入事件循环
    qCInfo(lcCore) << "观微退出，退出码" << nRet;
    return nRet;  // 20261119 ZJH 返回退出码
}
