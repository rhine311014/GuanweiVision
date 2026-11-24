// 20261119 ZJH 崩溃记录用例的辅助程序：装上崩溃处理器后按参数故意崩溃
// 用法: gw_crash_helper <dump 目录> av|throw|av-restart|av-restart-young|mark
// 20261124 ZJH av-restart：设了崩了重开（重开时跑 mark）再崩；av-restart-young：要求开了 60 秒才重开，马上崩不该重开；
// mark：在 dump 目录写 restarted.txt（证明被重开了）
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <stdexcept>

#include "gw/core/CrashHandler.h"

// 20261119 ZJH 程序入口
int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);
    // 20261119 ZJH 参数不够：用法错误
    if (argc < 3) {
        return 2;
    }
    gw::installCrashHandler(QString::fromLocal8Bit(argv[1]));  // 20261119 ZJH dump 写到指定目录
    const QByteArray baMode(argv[2]);                          // 20261119 ZJH 崩溃方式
    // 20261124 ZJH 被重开的那一次：留个记号
    if (baMode == "mark") {
        QFile file(QDir(QString::fromLocal8Bit(argv[1])).filePath(QStringLiteral("restarted.txt")));
        return file.open(QIODevice::WriteOnly) ? 0 : 3;
    }
    // 20261124 ZJH 崩了重开
    if (baMode == "av-restart" || baMode == "av-restart-young") {
        gw::setRestartOnCrash({QString::fromLocal8Bit(argv[1]), QStringLiteral("mark")},
                              baMode == "av-restart" ? 0 : 60);
        volatile int* pNull = nullptr;
        *pNull = 1;
    }
    // 20261119 ZJH av：访问违例（结构化异常路径）
    if (baMode == "av") {
        volatile int* pNull = nullptr;
        *pNull = 1;
    }
    // 20261119 ZJH throw：未捕获的 C++ 异常（std::terminate 路径）
    if (baMode == "throw") {
        throw std::runtime_error("crash test");
    }
    return 0;  // 20261119 ZJH 不认识的方式：正常退出，用例会因为没有 dump 而失败
}
