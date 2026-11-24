// 20261119 ZJH 崩溃记录：未处理异常和 std::terminate 时写 minidump 并记一条错误日志
// 主程序和命令行启动时各调用一次 installCrashHandler；只在 Windows 上生效，其他平台什么也不做
#pragma once

#include <QString>
#include <QStringList>

namespace gw {

// 20261119 ZJH 安装崩溃处理器
// 参数: strDumpDir - dump 文件目录（不存在会创建），文件名 crash_YYYYMMDD_HHMMSS_<进程号>.dmp
void installCrashHandler(const QString& strDumpDir);

// 20261119 ZJH 当前设置的 dump 目录；未安装时为空
QString crashDumpDir();

// 20261124 ZJH 崩了自己重开（docs/08 第 1 节）：写完崩溃记录后用 listArgs 再起一个本程序。
// 开起来不到 nMinUptimeSec 秒就崩的不重开（多半一开就崩，重开也是死循环）。要先 installCrashHandler
void setRestartOnCrash(const QStringList& listArgs, int nMinUptimeSec = 60);

}  // namespace gw
