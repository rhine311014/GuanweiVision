// 20261119 ZJH gw-cli 入口：按子命令分派；不认识的子命令明确回失败（硬规则 8）
#include <QCoreApplication>
#include <QFile>
#include <QStringList>
#include <cstdio>

#include "CliCommon.h"
#include "gw/acq/HikCamera.h"
#include "gw/core/CrashHandler.h"
#include "gw/core/Log.h"
#include "gw/core/Paths.h"
#include "gw/tools/Builtin.h"

// 20261119 ZJH Windows 控制台按 UTF-8 输出中文
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace gw::cli {

// 20261119 ZJH 输出到标准输出
void printOut(const QString& strLine) {
    std::fputs(strLine.toUtf8().constData(), stdout);
    std::fputs("\n", stdout);
    std::fflush(stdout);
}

// 20261119 ZJH 输出到标准错误
void printErr(const QString& strLine) {
    std::fputs(strLine.toUtf8().constData(), stderr);
    std::fputs("\n", stderr);
    std::fflush(stderr);
}

}  // namespace gw::cli

namespace {

// 20261119 ZJH 用法
void printUsage() {
    gw::cli::printOut(
        QStringLiteral("用法: gw-cli <子命令> [参数]\n"
                       "  run --project <目录> --shot <工位>/<拍照号> [--count N] [--recipe N] [--data <目录>]\n"
                       "                       无界面跑一个拍照位，每拍一行记录（gw-cli run --help 看全部参数）\n"
                       "  gen --preset <预设> --out <目录> [--count N] [--seed N] [--bad-ratio x] [--noise x] ...\n"
                       "                       生成合成图和真值（gw-cli gen --help 看全部参数）\n"
                       "  check [--out <文件>]  自检：HALCON 运行时和许可、海康相机运行库（HALCON 用不了返回 1）\n"
                       "  help                 显示本说明\n"
                       "  version              显示版本"));
}

}  // namespace

// 20261119 ZJH 程序入口
// 返回: 0 成功；1 运行失败；2 用法错误
int main(int argc, char* argv[]) {
#ifdef Q_OS_WIN
    SetConsoleOutputCP(CP_UTF8);  // 20261119 ZJH 中文输出不乱码
#endif
    QCoreApplication app(argc, argv);  // 20261119 ZJH 无界面应用对象
    QCoreApplication::setApplicationName(QStringLiteral("gw-cli"));
    QCoreApplication::setApplicationVersion(QStringLiteral(GW_VERSION_STRING));

    gw::LogConfig cfgLog;             // 20261119 ZJH 命令行只写控制台，run 再按 --data 写文件
    cfgLog.eMinLevel = QtWarningMsg;  // 20261119 ZJH 控制台只显示警告以上，正常输出不被日志淹没
    gw::installLogHandler(cfgLog);
    gw::installCrashHandler(gw::logsDir(gw::defaultDataRoot()));  // 20261119 ZJH 崩溃记录放缺省数据根

    const QStringList listArgs = QCoreApplication::arguments().mid(1);  // 20261119 ZJH 去掉程序名
    // 20261119 ZJH 没给子命令：打印用法，按用法错误返回
    if (listArgs.isEmpty()) {
        printUsage();
        return gw::cli::s_nExitUsage;
    }
    const QString strCmd = listArgs.first();       // 20261119 ZJH 子命令
    const QStringList listRest = listArgs.mid(1);  // 20261119 ZJH 子命令的参数
    // 20261119 ZJH run：跑拍照位
    if (strCmd == QStringLiteral("run")) {
        return gw::cli::runRun(listRest);
    }
    // 20261119 ZJH gen：合成图
    if (strCmd == QStringLiteral("gen")) {
        return gw::cli::runGen(listRest);
    }
    // 20261124 ZJH check：自检（安装包最后一页、现场排查用；docs/08 第 2 节）
    if (strCmd == QStringLiteral("check")) {
        QStringList listLines{QStringLiteral("观微 %1").arg(QStringLiteral(GW_VERSION_STRING))};
        QString strWhy;
        const bool bHalcon = gw::halconRuntimeOk(strWhy);
        listLines << (bHalcon ? QStringLiteral("HALCON：%1，能用").arg(gw::halconRuntimeVersion())
                              : QStringLiteral("HALCON：用不了。%1").arg(strWhy));
        QString strMvsErr;
        const bool bMvs = gw::hik::compiledIn() && gw::hik::loadRuntime(strMvsErr);
        listLines << (bMvs ? QStringLiteral("海康相机运行库（MVS）：能用")
                           : QStringLiteral("海康相机运行库（MVS）：用不了（只在用海康相机时需要）。%1")
                                 .arg(gw::hik::compiledIn() ? strMvsErr : QStringLiteral("本版本没带海康相机支持")));
        for (const QString& strLine : listLines) {
            gw::cli::printOut(strLine);
        }
        // 20261124 ZJH --out <文件>：再写一份 UTF-8（带 BOM）给安装包最后一页读
        const qsizetype nOut = listRest.indexOf(QStringLiteral("--out"));
        if (nOut >= 0) {
            QFile file(listRest.value(nOut + 1));
            if (nOut + 1 >= listRest.size() || !file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                gw::cli::printErr(QStringLiteral("--out 写不了：%1").arg(listRest.value(nOut + 1)));
                return gw::cli::s_nExitUsage;
            }
            const QByteArray baOut =
                QByteArray("\xEF\xBB\xBF") + listLines.join(QStringLiteral("\r\n")).toUtf8() + "\r\n";
            if (file.write(baOut) != baOut.size() || !file.flush()) {
                gw::cli::printErr(QStringLiteral("--out 写不了：%1").arg(file.errorString()));
                return gw::cli::s_nExitFail;
            }
        }
        return bHalcon ? gw::cli::s_nExitOk : gw::cli::s_nExitFail;
    }
    // 20261119 ZJH help：用法
    if (strCmd == QStringLiteral("help")) {
        printUsage();
        return gw::cli::s_nExitOk;
    }
    // 20261119 ZJH version：版本号
    if (strCmd == QStringLiteral("version")) {
        gw::cli::printOut(QStringLiteral("gw-cli %1").arg(QStringLiteral(GW_VERSION_STRING)));
        return gw::cli::s_nExitOk;
    }
    // 20261119 ZJH 不认识的子命令：明确报错
    gw::cli::printErr(QStringLiteral("不认识的子命令: %1").arg(strCmd));
    printUsage();
    return gw::cli::s_nExitUsage;  // 20261119 ZJH 用法错误
}
