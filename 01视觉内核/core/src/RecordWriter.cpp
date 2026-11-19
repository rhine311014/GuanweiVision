// 20261119 ZJH 生产记录实现
#include "gw/core/RecordWriter.h"

#include <QDate>
#include <QDir>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QThread>

#include "gw/core/Log.h"

namespace gw {

RecordWriter::RecordWriter(const QString& strDir, std::size_t nCapacity) : m_strDir(strDir), m_queue(nCapacity) {
    QDir().mkpath(m_strDir);                           // 20261119 ZJH 目录不存在则创建
    m_thread = std::thread([this] { writerLoop(); });  // 20261119 ZJH 写盘线程
}

RecordWriter::~RecordWriter() {
    // 20261119 ZJH 尽量写完；写不完要留下痕迹
    if (!flush(5000)) {
        qCCritical(lcCore).noquote() << "退出时生产记录 5 秒内没写完，可能丢了最后几行";
    }
    m_bStop = true;  // 20261119 ZJH 再停线程
    if (m_thread.joinable()) {
        m_thread.join();
    }
}

// 20261119 ZJH 入队
void RecordWriter::add(const ShotResult& result) {
    const QByteArray baLine = QJsonDocument(result.toRecordJson()).toJson(QJsonDocument::Compact);  // 20261119 ZJH 一行
    ++m_nAdded;
    // 20261119 ZJH 满了丢最旧：第一次丢时报警
    if (m_queue.push(baLine) && !m_bDropAlarmed.exchange(true)) {
        const QString strAlarm = QStringLiteral("记录队列满了，最早的记录被丢掉（磁盘太慢或满了）");
        qCWarning(lcCore).noquote() << strAlarm;
        if (m_fnAlarm) {
            m_fnAlarm(strAlarm);
        }
    }
}

// 20261119 ZJH 等写空
bool RecordWriter::flush(int nTimeoutMs) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < nTimeoutMs) {
        // 20261119 ZJH 每一行都有了着落（写了、失败、被丢）；按计数判断，不会漏掉已出队还没写完的那行
        if (m_nWritten + m_nFailed + m_queue.droppedCount() >= m_nAdded) {
            return true;
        }
        QThread::msleep(2);
    }
    return false;  // 20261119 ZJH 超时
}

// 20261119 ZJH 写盘线程
void RecordWriter::writerLoop() {
    while (!m_bStop) {
        const std::optional<QByteArray> optLine = m_queue.pop(50);  // 20261119 ZJH 最多等 50 ms
        // 20261119 ZJH 没有新行
        if (!optLine) {
            continue;
        }
        // 20261119 ZJH 测试用：模拟磁盘慢
        if (m_nDelayMs > 0) {
            QThread::msleep(m_nDelayMs);
        }
        writeLine(*optLine);
    }
    m_file.close();
}

// 20261119 ZJH 写盘失败报警（只报一次，之后只计数）
void RecordWriter::alarmWriteFailure(const QString& strWhy) {
    if (!m_bFailAlarmed.exchange(true) && m_fnAlarm) {
        m_fnAlarm(strWhy);
    }
}

// 20261119 ZJH 写一行
void RecordWriter::writeLine(const QByteArray& baLine) {
    const QString strToday = QDate::currentDate().toString(QStringLiteral("yyyyMMdd"));
    // 20261119 ZJH 跨天或首次：换文件
    if (!m_file.isOpen() || m_strFileDate != strToday) {
        m_file.close();
        m_file.setFileName(QDir(m_strDir).filePath(strToday + QStringLiteral(".jsonl")));
        // 20261119 ZJH 打不开：这一行算失败，下一行再试
        if (!m_file.open(QIODevice::WriteOnly | QIODevice::Append)) {
            ++m_nFailed;
            qCCritical(lcCore).noquote() << "打不开记录文件" << m_file.fileName() << m_file.errorString();
            alarmWriteFailure(
                QStringLiteral("打不开生产记录文件 %1（%2）").arg(m_file.fileName(), m_file.errorString()));
            return;
        }
        m_strFileDate = strToday;
    }
    // 20261119 ZJH 写一行并刷出；失败计数
    if (m_file.write(baLine + '\n') != baLine.size() + 1 || !m_file.flush()) {
        ++m_nFailed;
        qCCritical(lcCore).noquote() << "写记录失败" << m_file.errorString();
        alarmWriteFailure(QStringLiteral("写生产记录失败（%1）").arg(m_file.errorString()));
        return;
    }
    ++m_nWritten;
}

}  // namespace gw
