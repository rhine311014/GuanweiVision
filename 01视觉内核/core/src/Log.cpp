// 20261119 ZJH 统一日志实现
#include "gw/core/Log.h"

#include <QDir>
#include <QFile>
#include <QMap>
#include <QMutex>
#include <QMutexLocker>
#include <QThread>
#include <cstdio>

// 20261119 ZJH gw_core 的日志分类定义
Q_LOGGING_CATEGORY(lcCore, "gw.core")

namespace gw {

namespace {

// 20261119 ZJH 处理器的全部状态；由 s_mutex 保护
struct LogState {
    LogConfig cfg;                // 20261119 ZJH 当前配置
    bool bInstalled = false;      // 20261119 ZJH 是否已安装
    QFile file;                   // 20261119 ZJH 当前日志文件
    QDate dateOpened;             // 20261119 ZJH 当前文件对应的日期，跨天时换文件
    QMap<int, LogSink> mapSinks;  // 20261119 ZJH 接收器表：句柄 -> 回调
    int nNextSinkHandle = 1;      // 20261119 ZJH 下一个接收器句柄
};

// 20261119 ZJH 函数内静态变量，避免静态初始化顺序问题
LogState& logState() {
    static LogState s_state;  // 20261119 ZJH 进程内唯一
    return s_state;
}
QMutex& logMutex() {
    static QMutex s_mutex;  // 20261119 ZJH 保护 LogState
    return s_mutex;
}

// 20261119 ZJH 防重入：接收器里再打日志时不再分发，避免死递归
thread_local bool t_bInHandler = false;

// 20261119 ZJH 级别排序值，用于和 eMinLevel 比较（QtMsgType 的枚举值本身不是按严重程度排的）
int levelRank(QtMsgType eType) {
    // 20261119 ZJH 按严重程度从低到高映射
    switch (eType) {
        case QtDebugMsg:
            return 0;
        case QtInfoMsg:
            return 1;
        case QtWarningMsg:
            return 2;
        case QtCriticalMsg:
            return 3;
        case QtFatalMsg:
            return 4;
    }
    return 4;  // 20261119 ZJH 未知类型按最严重处理
}

// 20261119 ZJH 级别的中文名（开发包要求日志中文，级别为信息、警告、错误）
QString levelName(QtMsgType eType) {
    // 20261119 ZJH 按级别取两个汉字，日志对齐
    switch (eType) {
        case QtDebugMsg:
            return QStringLiteral("调试");
        case QtInfoMsg:
            return QStringLiteral("信息");
        case QtWarningMsg:
            return QStringLiteral("警告");
        case QtCriticalMsg:
            return QStringLiteral("错误");
        case QtFatalMsg:
            return QStringLiteral("致命");
    }
    return QStringLiteral("未知");  // 20261119 ZJH 未知类型
}

// 20261119 ZJH 删掉超过保留天数的旧日志文件。调用方已持锁
// 只认 <前缀>_YYYYMMDD.log 这种名字，目录里的其他文件不动
void purgeOldFiles(const LogConfig& cfg, const QDate& dateToday) {
    // 20261119 ZJH 保留天数 <= 0 表示不清理
    if (cfg.nKeepDays <= 0) {
        return;
    }
    const QDate dateOldest =
        dateToday.addDays(-(cfg.nKeepDays - 1));  // 20261119 ZJH 最早保留的日期（含今天共 nKeepDays 天）
    const QString strPrefix = cfg.strFilePrefix + QLatin1Char('_');  // 20261119 ZJH 文件名前缀
    const QDir dir(cfg.strDir);
    // 20261119 ZJH 遍历目录下的 .log 文件
    for (const QString& strName : dir.entryList({strPrefix + QStringLiteral("*.log")}, QDir::Files)) {
        const QString strDate = strName.mid(strPrefix.size(), 8);  // 20261119 ZJH 取 YYYYMMDD
        const QDate dateFile = QDate::fromString(strDate, QStringLiteral("yyyyMMdd"));
        // 20261119 ZJH 名字长度不对或日期解析失败的不认，跳过
        if (strName.size() != strPrefix.size() + 12 || !dateFile.isValid()) {
            continue;
        }
        // 20261119 ZJH 早于保留期的删掉
        if (dateFile < dateOldest) {
            QFile::remove(dir.filePath(strName));
        }
    }
}

// 20261119 ZJH 确保日志文件对应今天；跨天或首次时打开新文件。调用方已持锁
void ensureFileForToday(LogState& state, const QDate& dateToday) {
    // 20261119 ZJH 没配置目录就不写文件
    if (state.cfg.strDir.isEmpty()) {
        return;
    }
    // 20261119 ZJH 文件已开且是今天的，直接用
    if (state.file.isOpen() && state.dateOpened == dateToday) {
        return;
    }
    state.file.close();               // 20261119 ZJH 关掉昨天的文件
    QDir().mkpath(state.cfg.strDir);  // 20261119 ZJH 目录不存在则创建
    const QString strName =
        QStringLiteral("%1_%2.log").arg(state.cfg.strFilePrefix, dateToday.toString(QStringLiteral("yyyyMMdd")));
    state.file.setFileName(QDir(state.cfg.strDir).filePath(strName));  // 20261119 ZJH 按日期命名
    // 20261119 ZJH 追加方式打开；失败时下次再试，不影响程序运行
    if (state.file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        state.dateOpened = dateToday;  // 20261119 ZJH 记下文件日期
    }
    purgeOldFiles(state.cfg, dateToday);  // 20261119 ZJH 换文件时顺便按保留天数清理旧文件
}

// 20261119 ZJH Qt 消息处理器：所有 qDebug/qCInfo/qWarning 都汇到这里
void gwMessageHandler(QtMsgType eType, const QMessageLogContext& context, const QString& strMsg) {
    LogRecord record;                              // 20261119 ZJH 组装日志记录
    record.dtTime = QDateTime::currentDateTime();  // 20261119 ZJH 时间戳
    record.eType = eType;                          // 20261119 ZJH 级别
    record.strCategory = QString::fromLatin1(context.category ? context.category : "default");  // 20261119 ZJH 分类
    record.strMessage = strMsg;                                                                 // 20261119 ZJH 正文
    record.nThreadId = reinterpret_cast<quint64>(QThread::currentThreadId());                   // 20261119 ZJH 线程

    const QString strLine = formatLogRecord(record);  // 20261119 ZJH 统一格式的一行
    QMap<int, LogSink> mapSinksCopy;                  // 20261119 ZJH 锁外回调接收器，先复制一份

    {
        QMutexLocker locker(&logMutex());  // 20261119 ZJH 写文件和读配置要加锁
        LogState& state = logState();
        // 20261119 ZJH 低于最低级别的丢弃（Fatal 永不丢）
        if (levelRank(eType) < levelRank(state.cfg.eMinLevel) && eType != QtFatalMsg) {
            return;
        }
        // 20261119 ZJH 写控制台
        if (state.cfg.bConsole) {
            std::fprintf(stderr, "%s\n", strLine.toLocal8Bit().constData());
            std::fflush(stderr);  // 20261119 ZJH 立即刷出，崩溃前的日志不丢
        }
        ensureFileForToday(state, record.dtTime.date());  // 20261119 ZJH 必要时换文件
        // 20261119 ZJH 写文件（UTF-8）
        if (state.file.isOpen()) {
            state.file.write(strLine.toUtf8());
            state.file.write("\n");
            state.file.flush();  // 20261119 ZJH 每条都刷盘，牺牲少量性能换取不丢日志
        }
        mapSinksCopy = state.mapSinks;  // 20261119 ZJH 复制接收器表
    }

    // 20261119 ZJH 分发给接收器；正在处理器里（接收器又打了日志）时不再分发
    if (!t_bInHandler) {
        t_bInHandler = true;  // 20261119 ZJH 标记进入
        for (const LogSink& fnSink : mapSinksCopy) {
            fnSink(record);  // 20261119 ZJH 同步回调
        }
        t_bInHandler = false;  // 20261119 ZJH 标记退出
    }

    // 20261119 ZJH Fatal 按 Qt 约定终止进程
    if (eType == QtFatalMsg) {
        std::abort();
    }
}

}  // namespace

// 20261119 ZJH 单行格式：时间 级别 分类 [线程] 正文
QString formatLogRecord(const LogRecord& record) {
    return QStringLiteral("%1 %2 %3 [%4] %5")
        .arg(record.dtTime.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")))
        .arg(levelName(record.eType))
        .arg(record.strCategory)
        .arg(QString::number(record.nThreadId, 16))
        .arg(record.strMessage);
}

// 20261119 ZJH 安装处理器
void installLogHandler(const LogConfig& cfg) {
    {
        QMutexLocker locker(&logMutex());  // 20261119 ZJH 改配置加锁
        LogState& state = logState();
        state.file.close();          // 20261119 ZJH 配置可能换了目录，关掉旧文件
        state.dateOpened = QDate();  // 20261119 ZJH 让下一条日志重新打开文件
        state.cfg = cfg;             // 20261119 ZJH 保存新配置
        state.bInstalled = true;     // 20261119 ZJH 标记已安装
    }
    qInstallMessageHandler(gwMessageHandler);  // 20261119 ZJH 接管 Qt 全部日志输出
}

// 20261119 ZJH 卸载处理器
void uninstallLogHandler() {
    qInstallMessageHandler(nullptr);  // 20261119 ZJH 恢复 Qt 默认处理器
    QMutexLocker locker(&logMutex());
    LogState& state = logState();
    state.file.close();        // 20261119 ZJH 关闭文件，释放句柄
    state.bInstalled = false;  // 20261119 ZJH 标记未安装
}

// 20261119 ZJH 挂接收器
int addLogSink(LogSink fnSink) {
    QMutexLocker locker(&logMutex());
    LogState& state = logState();
    const int nHandle = state.nNextSinkHandle++;  // 20261119 ZJH 分配句柄，单调递增不复用
    state.mapSinks.insert(nHandle, std::move(fnSink));
    return nHandle;  // 20261119 ZJH 返回句柄
}

// 20261119 ZJH 摘除接收器；句柄不存在时什么也不做
void removeLogSink(int nHandle) {
    QMutexLocker locker(&logMutex());
    logState().mapSinks.remove(nHandle);
}

}  // namespace gw
