// 20261119 ZJH 统一日志：各模块用 Qt 日志分类（QLoggingCategory）打日志，gw_core 安装同一个消息处理器
// 统一格式写控制台和按日期分文件；界面等可以挂接收器（sink）实时拿到日志
//
// 用法：
//   模块头文件里声明分类：Q_DECLARE_LOGGING_CATEGORY(lcDevices)
//   模块源文件里定义分类：Q_LOGGING_CATEGORY(lcDevices, "gw.devices")
//   打日志：qCInfo(lcDevices) << "camera opened" << strSerial;
//   主程序启动时：gw::installLogHandler(cfg);
#pragma once

#include <QDateTime>
#include <QLoggingCategory>
#include <QString>
#include <functional>

#include "gw/core/GwCoreExport.h"

// 20261119 ZJH gw_core 自己的日志分类 "gw.core"
Q_DECLARE_EXPORTED_LOGGING_CATEGORY(lcCore, GW_CORE_EXPORT)

namespace gw {
// 20261119 ZJH 一条日志
struct LogRecord {
    QDateTime dtTime;       // 20261119 ZJH 本地时间，精确到毫秒
    QtMsgType eType;        // 20261119 ZJH 级别：Debug / Info / Warning / Critical / Fatal
    QString strCategory;    // 20261119 ZJH 分类名，例如 "gw.core"
    QString strMessage;     // 20261119 ZJH 正文
    quint64 nThreadId = 0;  // 20261119 ZJH 打日志的线程 id
};

// 20261119 ZJH 日志处理器配置
struct LogConfig {
    QString strDir;                    // 20261119 ZJH 日志目录；为空则不写文件
    QString strFilePrefix = "gw";      // 20261119 ZJH 文件名前缀，文件名为 <前缀>_YYYYMMDD.log
    bool bConsole = true;              // 20261119 ZJH 是否同时写到标准错误
    QtMsgType eMinLevel = QtDebugMsg;  // 20261119 ZJH 低于此级别的丢弃（顺序 Debug<Info<Warning<Critical<Fatal）
};

// 20261119 ZJH 把一条日志格式化成单行文本：
// "2026-11-19 12:00:00.123 I gw.core [1a2b] message"
GW_CORE_EXPORT QString formatLogRecord(const LogRecord& record);

// 20261119 ZJH 安装统一消息处理器（进程内一次；重复调用会替换配置）
GW_CORE_EXPORT void installLogHandler(const LogConfig& cfg);
// 20261119 ZJH 卸载处理器，恢复 Qt 默认行为并关闭日志文件
GW_CORE_EXPORT void uninstallLogHandler();

// 20261119 ZJH 日志接收器：处理器每收到一条（过滤后）日志就回调一次。回调在打日志的线程里同步执行，要快
using LogSink = std::function<void(const LogRecord&)>;
// 20261119 ZJH 挂接收器，返回句柄用于摘除
GW_CORE_EXPORT int addLogSink(LogSink fnSink);
// 20261119 ZJH 摘除接收器
GW_CORE_EXPORT void removeLogSink(int nHandle);

}  // namespace gw
