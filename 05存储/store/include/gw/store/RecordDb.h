// 20261123 ZJH 记录库（docs/05 第 8 节）：每拍一条，能按时间、工位、拍照号、品种、结果筛，能导出 CSV
// SQLite（Qt Sql 的 qsqlite 驱动，待确认 209）。写在自己的线程里，按批一个事务；队列定长，满了丢最旧并报警一次。
// 查询、导出在调用方线程里另开一个连接（WAL 模式，写的时候也能读）。
// 打不开或库坏了：报警，旧文件改名留着（records.db.bad-<时间>），另起一个新库。
// P0 的按天 JSONL 照旧写（RecordWriter），这里是另外一份能查的（待确认 216）。
#pragma once

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>
#include <atomic>
#include <functional>
#include <mutex>
#include <thread>

#include "gw/core/Queues.h"
#include "gw/core/ShotResult.h"

namespace gw {

// 20261123 ZJH 一条记录
struct RecordRow {
    qint64 nId = 0;           // 20261123 ZJH 库里的编号（写入后才有）
    QDateTime dtTime;         // 20261123 ZJH 拍的时间
    int nStationId = 0;       // 20261123 ZJH 工位 id
    QString strStation;       // 20261123 ZJH 工位名
    int nShotNo = 0;          // 20261123 ZJH 拍照号
    QString strShot;          // 20261123 ZJH 拍照位名
    int nRecipeNo = 0;        // 20261123 ZJH 品种号
    QString strRecipe;        // 20261123 ZJH 品种名
    quint64 nSeq = 0;         // 20261123 ZJH 本工位第几拍
    QString strResult;        // 20261123 ZJH OK / NG / —
    int nCode = 0;            // 20261123 ZJH 汇总码
    QString strReason;        // 20261123 ZJH 第一条原因
    double dMsGrab = 0;       // 20261123 ZJH 取图用时
    double dMsInspect = 0;    // 20261123 ZJH 检测用时
    double dMsWrite = 0;      // 20261123 ZJH PLC 回写用时（检测做完到回复写进 PLC）；没有 PLC 为 0
    double dMsTotal = 0;      // 20261123 ZJH PLC 受理到写回的总用时；没有 PLC 为 0
    bool bTimesOnly = false;  // 20261123 ZJH 内部用：这一项只补回写用时（按工位、序号、时间找已记的那一拍）
    QString strItems;         // 20261123 ZJH 各判定项（JSON 数组：label、value、lo、hi、pass）
    int nPieces = -1;         // 20261124 ZJH 一图多件：这一拍几件；单件的拍照位为 −1
    QString strPieces;        // 20261124 ZJH 一图多件：每件“号:结论(X,Y mm,角度°)”，空格隔开；单件为空
    int nCavity = 0;          // 20261125 ZJH 腔体号（PLC 给的）；0 = 没给
    QString strSerial;        // 20261125 ZJH 序列号（PLC 给的）；空 = 没给
    QString strText;          // 20261126 ZJH 码：读码、字符识别读到的内容（docs/12 第 6 节）；空 = 没读到 / 老记录
    QString strProject;       // 20261125 ZJH 方案名（记录库按数据根共用）；老记录为空
    QStringList listImages;   // 20261123 ZJH 存下的图

    // 20261123 ZJH 从一拍的结果建（名字由调用方给）
    static RecordRow fromResult(const ShotResult& result, const QString& strStation, const QString& strShot,
                                const QString& strRecipe, const QStringList& listImages);
};

// 20261124 ZJH 一条操作记录（docs/08 第 5 节）：谁、什么时候、做了什么
struct OpRow {
    QDateTime dtTime;    // 20261124 ZJH 时间
    QString strUser;     // 20261124 ZJH 用户名（没建账号时写“未登录”）
    QString strLevel;    // 20261124 ZJH 级别
    QString strAction;   // 20261124 ZJH 做了什么（撤销栈里的那一步的名字、登录、开始……）
    QString strProject;  // 20261124 ZJH 方案名
    QString strRecipe;   // 20261124 ZJH 品种名
};

// 20261123 ZJH 筛选条件；0 / 空表示不限
struct RecordFilter {
    QDateTime dtFrom;    // 20261123 ZJH 起（含）
    QDateTime dtTo;      // 20261123 ZJH 止（含）
    int nStationId = 0;  // 20261123 ZJH 工位
    int nShotNo = 0;     // 20261123 ZJH 拍照号
    int nRecipeNo = 0;   // 20261123 ZJH 品种
    QString strResult;   // 20261123 ZJH OK / NG
    int nCavity = 0;     // 20261125 ZJH 腔体号；0 = 不按它筛
    QString strSerial;   // 20261125 ZJH 序列号里含这段（不分大小写）；空 = 不按它筛
    QString strProject;  // 20261125 ZJH 方案名（完全一样）；空 = 不按它筛
    int nLimit = 200;    // 20261123 ZJH 最多几条（最新的在前）；0 不限
};

class RecordDb {
public:
    using AlarmCallback = std::function<void(const QString& strAlarm)>;  // 20261123 ZJH 任何线程里都可能调

    // 20261123 ZJH strPath：库文件；nKeepDays：保留天数；nQueue：队列长度
    RecordDb(const QString& strPath, int nKeepDays, std::size_t nQueue = 2000);
    ~RecordDb();  // 20261123 ZJH 写完队列里剩下的再停（最多等 5 秒）

    // 20261123 ZJH 报警回调；要在建好后马上设（打开时的报警在 openWarning 里取）
    void setAlarmCallback(AlarmCallback fnAlarm);  // 20261123 ZJH 报警回调（任何时候设都行）
    // 20261123 ZJH 打开时出的事（库坏了另起新库等）；没事为空
    QString openWarning() const { return m_strOpenWarning; }
    bool isOpen() const { return m_bOpen; }

    void add(const RecordRow& row);  // 20261123 ZJH 记一拍（只入队）
    // 20261123 ZJH PLC 回复写出去以后补这一拍的回写用时、受理到写回的总用时（只入队，排在这一拍后面写）
    void setReplyTimes(int nStationId, quint64 nSeq, const QDateTime& dtTime, double dMsTotal, double dMsWrite);
    bool flush(int nTimeoutMs);  // 20261123 ZJH 等队列写空

    // 20261123 ZJH 查（最新的在前）
    QList<RecordRow> query(const RecordFilter& filter, QString& strErr) const;
    // 20261123 ZJH 数一共多少条（不受 nLimit 限制）；出错返回 −1
    qint64 count(const RecordFilter& filter, QString& strErr) const;
    // 20261123 ZJH 导出 CSV（UTF-8 带 BOM，Excel 直接开不乱码）；导出全部符合的，不受 nLimit 限制
    bool exportCsv(const RecordFilter& filter, const QString& strCsvPath, QString& strErr) const;
    // 20261124 ZJH 操作记录：人点的操作不多，当场写；最近 nLimit 条（新的在前）；导出 CSV（旧的在前）
    bool addOp(const OpRow& row, QString& strErr);
    QList<OpRow> queryOps(int nLimit, QString& strErr) const;
    bool exportOpsCsv(const QString& strCsvPath, QString& strErr) const;
    // 20261123 ZJH 删掉超过保留天数的（写线程每小时做一次，用例可直接调）；返回删了几条，出错 −1
    qint64 purgeNow();

    quint64 written() const { return m_nWritten; }
    quint64 dropped() const { return m_queue.droppedCount(); }
    quint64 failed() const { return m_nFailed; }

private:
    void writerLoop();                                  // 20261123 ZJH 写线程
    bool openOrRecover();                               // 20261123 ZJH 打开；坏了改名另起
    QString connectionName(const char* pszWhat) const;  // 20261123 ZJH 连接名（每个线程、每次查询各用各的）
    void alarm(const QString& strText);

    const QString m_strPath;                  // 20261123 ZJH 库文件
    const int m_nKeepDays;                    // 20261123 ZJH 保留天数
    const std::size_t m_nQueue;               // 20261123 ZJH 队列长度
    AlarmCallback m_fnAlarm;                  // 20261123 ZJH 报警
    std::mutex m_mutexAlarm;                  // 20261123 ZJH 保护 m_fnAlarm
    QString m_strOpenWarning;                 // 20261123 ZJH 打开时出的事
    bool m_bOpen = false;                     // 20261123 ZJH 打开成功
    BoundedQueue<RecordRow> m_queue;          // 20261123 ZJH 待写
    std::atomic<bool> m_bStop{false};         // 20261123 ZJH 停止
    std::atomic<bool> m_bPurgeNow{false};     // 20261123 ZJH 马上清理
    std::atomic<qint64> m_nPurged{-2};        // 20261123 ZJH 上一次清理删了几条（−2 还没做完）
    std::atomic<quint64> m_nAdded{0};         // 20261123 ZJH 入过队的
    std::atomic<quint64> m_nWritten{0};       // 20261123 ZJH 写进去的
    std::atomic<quint64> m_nFailed{0};        // 20261123 ZJH 写失败的
    std::atomic<quint64> m_nTimesAdded{0};    // 20261123 ZJH 入过队的补用时
    std::atomic<quint64> m_nTimesDone{0};     // 20261123 ZJH 做完（或丢了）的补用时
    std::atomic<bool> m_bDropAlarmed{false};  // 20261123 ZJH 队列满已报过
    std::atomic<bool> m_bFailAlarmed{false};  // 20261123 ZJH 写失败已报过
    std::thread m_thread;                     // 20261123 ZJH 写线程
};

}  // namespace gw
