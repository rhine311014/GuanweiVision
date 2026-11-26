// 20261119 ZJH 数据根目录：方案、日志、记录、用户都放在它下面（见 docs/01 第 2 节磁盘布局）
// 20261126 ZJH 缺省程序目录（用户 2026-11-26：全都跟着软件文件夹走）；主程序和命令行用 --data <目录> 覆盖，不写死路径
#pragma once

#include <QString>

namespace gw {

// 20261126 ZJH 缺省数据根：程序所在目录；还没有应用对象时用当前目录
QString defaultDataRoot();

// 20261126 ZJH 老版本的缺省数据根：环境变量 ProgramData 下的 Guanwei（开机从这里搬老数据）；取不到环境变量回空
QString legacyDataRoot();

// 20261119 ZJH 子目录（不负责创建）
QString projectsDir(const QString& strDataRoot);  // 20261119 ZJH <数据根>/projects
QString logsDir(const QString& strDataRoot);      // 20261119 ZJH <数据根>/logs
QString recordsDir(const QString& strDataRoot);   // 20261119 ZJH <数据根>/records

}  // namespace gw
