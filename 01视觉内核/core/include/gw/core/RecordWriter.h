// 20261119 ZJH 生产记录（docs/02 记录）：每拍一行 JSONL，按天一个文件 <记录目录>/YYYYMMDD.jsonl
// 自己一个线程写盘；队列定长，满了丢最旧的并计数，报警一次（磁盘慢不拖检测）
#pragma once

#include <QByteArray>
#include <QFile>
#include <QString>
#include <atomic>
#include <functional>
#include <thread>

#include "gw/core/Queues.h"
#include "gw/core/ShotResult.h"

namespace gw {

class RecordWriter {
public:
    using AlarmCallback = std::function<void(const QString& strAlarm)>;

    // 20261119 ZJH 参数: strDir - 记录目录（不存在会创建）; nCapacity - 队列长度
    explicit RecordWriter(const QString& strDir, std::size_t nCapacity = 1000);
    ~RecordWriter();  // 20261119 ZJH 写完队列里剩下的再停

    // 20261119 ZJH 记一拍（只入队，立即返回）
    void add(const ShotResult& result);
    // 20261119 ZJH 报警回调：队列满了丢记录、写盘失败各报一次。要在开始 add 之前设；回调可能在任何线程里调用
    void setAlarmCallback(AlarmCallback fnAlarm) { m_fnAlarm = std::move(fnAlarm); }
    // 20261119 ZJH 已写的行数、丢弃的行数、写失败的行数
    quint64 written() const { return m_nWritten; }
    quint64 dropped() const { return m_queue.droppedCount(); }
    quint64 failed() const { return m_nFailed; }
    // 20261119 ZJH 等队列写空，最多等 nTimeoutMs
    bool flush(int nTimeoutMs);
    // 20261119 ZJH 测试用：每写一行前睡一会儿，模拟磁盘慢
    void setWriteDelayForTest(int nMs) { m_nDelayMs = nMs; }

private:
    void writerLoop();                         // 20261119 ZJH 写盘线程
    void writeLine(const QByteArray& baLine);  // 20261119 ZJH 写一行到当天的文件
    void alarmWriteFailure(const QString& strWhy);

    QString m_strDir;                         // 20261119 ZJH 记录目录
    BoundedQueue<QByteArray> m_queue;         // 20261119 ZJH 待写的行
    AlarmCallback m_fnAlarm;                  // 20261119 ZJH 报警（在 add 的线程里调用）
    std::atomic<bool> m_bDropAlarmed{false};  // 20261119 ZJH 溢出已报过警（几个工位线程同时 add）
    std::atomic<bool> m_bFailAlarmed{false};  // 20261119 ZJH 写盘失败已报过警
    QFile m_file;                             // 20261119 ZJH 当天的文件（只在写盘线程里用）
    QString m_strFileDate;                    // 20261119 ZJH 当前文件的日期
    std::atomic<bool> m_bStop{false};         // 20261119 ZJH 停止标志
    std::atomic<quint64> m_nAdded{0};    // 20261119 ZJH 入过队的行数（flush 用：写了 + 失败 + 丢了 = 入队，才算写空）
    std::atomic<quint64> m_nWritten{0};  // 20261119 ZJH 已写行数
    std::atomic<quint64> m_nFailed{0};   // 20261119 ZJH 写失败行数
    std::atomic<int> m_nDelayMs{0};      // 20261119 ZJH 测试用延迟
    std::thread m_thread;                // 20261119 ZJH 写盘线程
};

}  // namespace gw
