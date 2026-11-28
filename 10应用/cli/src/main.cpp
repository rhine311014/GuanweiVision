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
#include "gw/tools/BoardFinder.h"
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
                       "  check [--out <文件>] [--timeout-ms N]\n"
                       "                       自检：HALCON 运行时和许可、海康相机运行库（HALCON 用不了返回 1）；\n"
                       "                       HALCON 最多等 N 毫秒（缺省 30000），到时没回应算用不了\n"
                       "  help                 显示本说明\n"
                       "  version              显示版本"));
}

// 20261119 ZJH 按子命令分派；返回时应用对象已经收掉
// 返回: 0 成功；1 运行失败；2 用法错误
int runCli(int argc, char* argv[]) {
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
        // 20261127 ZJH 参数只认 --out <文件>、--timeout-ms <毫秒>，各给一次；拼错的、写成 --timeout-ms=5000 的、
        // 给了两次的、后面没跟值的都明确报用法错误，不悄悄按缺省值跑（硬规则 8）
        QString strOutFile;     // 20261127 ZJH --out 后面的文件
        bool bOut = false;      // 20261127 ZJH 给没给 --out
        bool bTimeout = false;  // 20261127 ZJH 给没给 --timeout-ms
        for (qsizetype i = 0; i < listRest.size(); ++i) {
            const QString& strArg = listRest[i];             // 20261127 ZJH 这一个参数
            const bool bHasValue = i + 1 < listRest.size();  // 20261127 ZJH 后面还有没有值
            if (strArg == QStringLiteral("--out") && !bOut && bHasValue) {
                bOut = true;
                strOutFile = listRest[++i];  // 20261127 ZJH 取走后面的文件名
            } else if (strArg == QStringLiteral("--timeout-ms") && !bTimeout && bHasValue) {
                // 20261127 ZJH HALCON 自检最多等多久（待确认 260 ②）；不给用缺省的 30 秒
                bTimeout = true;
                bool bNumber = false;                             // 20261127 ZJH 后面跟的是不是整数
                const QString strValue = listRest[++i];           // 20261127 ZJH 取走后面的值
                const int nTimeoutMs = strValue.toInt(&bNumber);  // 20261127 ZJH 溢出、带别的字符都算不是整数
                // 20261127 ZJH 不是正整数：用法错误
                if (!bNumber || nTimeoutMs <= 0) {
                    gw::cli::printErr(QStringLiteral("--timeout-ms 后面要跟一个正整数（毫秒）：%1").arg(strValue));
                    return gw::cli::s_nExitUsage;
                }
                gw::setHalconProbeTimeoutMs(nTimeoutMs);  // 20261127 ZJH 要在头一次自检之前设
            } else {
                gw::cli::printErr(
                    QStringLiteral("check 的参数不对：%1（只认 --out <文件>、--timeout-ms <毫秒>，各给一次）")
                        .arg(strArg));
                return gw::cli::s_nExitUsage;
            }
        }
        QStringList listLines{QStringLiteral("观微 %1").arg(QStringLiteral(GW_VERSION_STRING))};
        QString strWhy;
        const bool bHalcon = gw::halconRuntimeOk(strWhy);
        listLines << (bHalcon ? QStringLiteral("HALCON：%1，能用").arg(gw::halconRuntimeVersion())
                              : QStringLiteral("HALCON：用不了。%1").arg(strWhy));
        // 20261127 ZJH HALCON 能用时再查两样“用到才知道缺”的：字符识别的自带字库、HALCON 深度学习的设备。
        // 包里只带两个 HALCON 的 DLL、机器上没装完整 HALCON 时可能没有；只写出来，不影响退出码
        if (bHalcon) {
            const gw::HalconExtras extras = gw::halconExtras();
            listLines << (extras.bOcrFonts
                              ? QStringLiteral("字符识别自带字库：在")
                              : QStringLiteral("字符识别自带字库：读不到（「字符识别」选自带字库时不能用；字库在完整的 "
                                               "HALCON 26.05 运行时的 ocr 目录里）。%1")
                                    .arg(extras.strOcrWhy));
            listLines << (extras.bDlCpu
                              ? QStringLiteral("HALCON 深度学习：CPU 能跑，%1")
                                    .arg(extras.nDlGpus > 0 ? QStringLiteral("认到 %1 个 GPU").arg(extras.nDlGpus)
                                                            : QStringLiteral("没认到 GPU"))
                              : QStringLiteral("HALCON 深度学习：用不了（HALCON 格式的模型包不能用）。%1")
                                    .arg(extras.strDlWhy));
            listLines << (extras.bDeepOcr
                              ? QStringLiteral("Deep OCR 预训练模型：在")
                              : QStringLiteral("Deep OCR 预训练模型：没有（「字符识别」选 Deep OCR 时不能用）。%1")
                                    .arg(extras.strDeepOcrWhy));
            listLines << (extras.bAiLine
                              ? QStringLiteral("AI 找线的边缘模型：在")
                              : QStringLiteral("AI 找线的边缘模型：没有（「AI 找线」用自带的通用边缘模型时不能用）。%1")
                                    .arg(extras.strAiLineWhy));
            listLines
                << (extras.bAiMatch
                        ? QStringLiteral("AI 匹配的模型：在")
                        : QStringLiteral("AI 匹配的模型：没有（「AI 匹配」不能用）。%1").arg(extras.strAiMatchWhy));
            // 20261128 ZJH 标定板描述文件（HALCON calib 目录下的 .cpd / .descr）：HALCON 标定板、镜头畸变标定要
            const int nPlates = static_cast<int>(gw::halconPlateFiles().size());
            listLines << (nPlates > 0 ? QStringLiteral("标定板描述文件：在（%1 个）").arg(nPlates)
                                      : QStringLiteral("标定板描述文件：没有（HALCON 标定板、镜头畸变标定不能用；"
                                                       "描述文件在 HALCON 26.05 的 calib 目录里）"));
        }
        QString strMvsErr;
        const bool bMvs = gw::hik::compiledIn() && gw::hik::loadRuntime(strMvsErr);
        listLines << (bMvs ? QStringLiteral("海康相机运行库（MVS）：能用")
                           : QStringLiteral("海康相机运行库（MVS）：用不了（只在用海康相机时需要）。%1")
                                 .arg(gw::hik::compiledIn() ? strMvsErr : QStringLiteral("本版本没带海康相机支持")));
        for (const QString& strLine : listLines) {
            gw::cli::printOut(strLine);
        }
        // 20261124 ZJH --out <文件>：再写一份 UTF-8（带 BOM）给安装包最后一页读
        if (bOut) {
            QFile file(strOutFile);
            if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                gw::cli::printErr(QStringLiteral("--out 写不了：%1").arg(strOutFile));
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

}  // namespace

// 20261119 ZJH 程序入口
// 返回: 0 成功；1 运行失败；2 用法错误
int main(int argc, char* argv[]) {
    const int nRet = runCli(argc, argv);  // 20261127 ZJH 结果已经打印、文件已经写完关好
    // 20261127 ZJH HALCON 自检到时没回话（check 查的，或者 run 登记工具时查的）：那条线程还卡在 HALCON 里，
    // 正常退出可能被它卡住，直接结束进程。安装包最后一页等的就是这个进程退出。自检正常时这一句什么也不做
    gw::hardExitIfHalconProbeStuck(nRet);
    return nRet;  // 20261127 ZJH 照常退出
}
