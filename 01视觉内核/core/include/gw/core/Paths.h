// 20261119 ZJH 数据根目录：日志、记录、用户都放在它下面；方案 2026-11-26 起放程序目录（见 docs/01 第 2 节磁盘布局）
// 缺省 %ProgramData%/Guanwei；主程序和命令行用 --data <目录> 覆盖，不写死路径
#pragma once

#include <QString>

namespace gw {

// 20261119 ZJH 缺省数据根：环境变量 ProgramData 下的 Guanwei；取不到环境变量时用当前目录下的 GuanweiData
QString defaultDataRoot();

// 20261126 ZJH 缺省方案根：程序所在目录下的 projects（用户 2026-11-26：方案跟着软件目录走，整个文件夹拷走方案一起带走）
// 还没有应用对象时用当前目录下的 projects
QString defaultProjectsRoot();

// 20261119 ZJH 子目录（不负责创建）
QString projectsDir(const QString& strDataRoot);  // 20261119 ZJH <数据根>/projects（老位置，开机时从这里搬方案）
QString logsDir(const QString& strDataRoot);      // 20261119 ZJH <数据根>/logs
QString recordsDir(const QString& strDataRoot);   // 20261119 ZJH <数据根>/records

}  // namespace gw
