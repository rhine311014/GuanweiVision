// 20261119 ZJH 数据根目录：方案、日志、记录都放在它下面（见 docs/01 第 2 节磁盘布局）
// 缺省 %ProgramData%/Guanwei；主程序和命令行用 --data <目录> 覆盖，不写死路径
#pragma once

#include <QString>

namespace gw {

// 20261119 ZJH 缺省数据根：环境变量 ProgramData 下的 Guanwei；取不到环境变量时用当前目录下的 GuanweiData
QString defaultDataRoot();

// 20261119 ZJH 子目录（不负责创建）
QString projectsDir(const QString& strDataRoot);  // 20261119 ZJH <数据根>/projects
QString logsDir(const QString& strDataRoot);      // 20261119 ZJH <数据根>/logs
QString recordsDir(const QString& strDataRoot);   // 20261119 ZJH <数据根>/records

}  // namespace gw
