// 20261119 ZJH gw-cli 入口：按子命令分派；不认识的子命令明确回失败（硬规则 8）
#include <QCoreApplication>
#include <QStringList>
#include <cstdio>

#include "gw/core/CrashHandler.h"
#include "gw/core/Log.h"
#include "gw/core/Paths.h"

namespace {

// 20261119 ZJH 退出码约定：0 成功；1 运行失败；2 用法错误
constexpr int s_nExitOk = 0;
constexpr int s_nExitUsage = 2;

// 20261119 ZJH 打印用法到标准输出
void printUsage() {
    std::fputs(
        "用法: gw-cli <子命令> [参数]\n"
        "  help                 显示本说明\n"
        "  version              显示版本\n",
        stdout);
}

}  // namespace

// 20261119 ZJH 程序入口
// 返回: 见上面的退出码约定
int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);  // 20261119 ZJH 无界面应用对象
    QCoreApplication::setApplicationName(QStringLiteral("gw-cli"));
    QCoreApplication::setApplicationVersion(QStringLiteral(GW_VERSION_STRING));

    gw::LogConfig cfgLog;  // 20261119 ZJH 命令行只写控制台，P0-5 的 run 再按 --data 写文件
    gw::installLogHandler(cfgLog);
    gw::installCrashHandler(gw::logsDir(gw::defaultDataRoot()));  // 20261119 ZJH 崩溃记录放缺省数据根

    const QStringList listArgs = QCoreApplication::arguments().mid(1);  // 20261119 ZJH 去掉程序名
    // 20261119 ZJH 没给子命令：打印用法，按用法错误返回
    if (listArgs.isEmpty()) {
        printUsage();
        return s_nExitUsage;
    }
    const QString strCmd = listArgs.first();  // 20261119 ZJH 子命令
    // 20261119 ZJH help：用法
    if (strCmd == QStringLiteral("help")) {
        printUsage();
        return s_nExitOk;
    }
    // 20261119 ZJH version：版本号
    if (strCmd == QStringLiteral("version")) {
        std::printf("gw-cli %s\n", GW_VERSION_STRING);
        return s_nExitOk;
    }
    // 20261119 ZJH 不认识的子命令：明确报错
    std::fprintf(stderr, "不认识的子命令: %s\n", strCmd.toLocal8Bit().constData());
    printUsage();
    return s_nExitUsage;  // 20261119 ZJH 用法错误
}
