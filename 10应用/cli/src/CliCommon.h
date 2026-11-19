// 20261119 ZJH gw-cli 各子命令共用的约定
#pragma once

#include <QStringList>

namespace gw::cli {

// 20261119 ZJH 退出码：0 成功；1 运行失败；2 用法错误
constexpr int s_nExitOk = 0;
constexpr int s_nExitFail = 1;
constexpr int s_nExitUsage = 2;

// 20261119 ZJH 输出一行到标准输出 / 标准错误（UTF-8）
void printOut(const QString& strLine);
void printErr(const QString& strLine);

// 20261119 ZJH 子命令：参数不含程序名和子命令名
int runGen(const QStringList& listArgs);
int runRun(const QStringList& listArgs);

}  // namespace gw::cli
