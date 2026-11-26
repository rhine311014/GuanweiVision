// 20261123 ZJH PLC 握手（docs/05 第 3、4 节）：一个通讯线程，一条连接，所有工位共用，各工位按自己的基址读写
//
// 每个工位一个状态机：
//   空闲 → 每 pollMs 读一次 +0 ~ +7，看到 +0 = 1：清 +0（受理）、清 +50，把指令交给 ICommandSink
//   执行中 → 等回复（最多 replyTimeoutMs，等不到回 −4）；不认识的指令码不交出去，当场回 −9
//   回复 → 先写 +60 起的数值、+56 回复数据，再写 +52 回显、+54 结果码，最后置 +50 = 1
//          20261124 ZJH 工位有多件结果区时，检测的回复最先写满这块区（回复没给的字写 0，没检成的一拍也清掉）
//   等取走 → 读 +50，PLC 清 0 就回空闲；ackTimeoutMs 等不到报警“PLC 没取走结果”，回空闲
// 一个工位同时只处理一条：上一条没回完时 PLC 又置了 +0，不清它，回完再受理（不丢）。
// 心跳：每秒写各工位 +48 视觉状态、+49 计数。
// 断开（超时、对方关、回复错）：报警一次，每 1 秒重连；重连上报一次。断开时还没写出去的回复，重连上接着写。
// 界面手动读写寄存器经同一个线程做（连接只在这个线程里用）。
#pragma once

#include <QList>
#include <QMap>
#include <QString>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

#include "gw/comm/PlcLink.h"
#include "gw/core/Model.h"
#include "gw/core/PlcSettings.h"

namespace gw::comm {

// 20261123 ZJH 受理的一条指令
struct PlcCommand {
    int nStationId = 0;  // 20261123 ZJH 工位 id
    int nCode = 0;       // 20261123 ZJH 指令码（+2）；20261125 ZJH 翻成内部码（plc::s_nCmd*），不认识为 0
    int nSiteCode = 0;   // 20261125 ZJH PLC 实际发的码（现场可改，回显写它）
    qint32 nParam1 = 0;  // 20261123 ZJH 参数 1（+4、+5）
    qint32 nParam2 = 0;  // 20261123 ZJH 参数 2（+6、+7）
    QString strSerial;   // 20261125 ZJH 序列号（+8 ~ +17 的 ASCII）；空 = PLC 没写
    // 20261126 ZJH 当前轴位 X、Y（docs/09 第 7.1 节，缺省 +18、+20；×10ⁿ 的原始数，按工位字序拼好）；
    // 工位没设当前轴位时 bHasAxis 为 false
    bool bHasAxis = false;
    qint32 nAxisX = 0;
    qint32 nAxisY = 0;
    // 20261126 ZJH 当前角度 θ（docs/17 第 4.1 节，缺省 +22；×10ⁿ 的原始数）；工位没设当前角度时 bHasTheta 为 false
    bool bHasTheta = false;
    qint32 nAxisT = 0;
    quint64 nSeq = 0;  // 20261123 ZJH 这个工位第几条，从 1 起
};

// 20261123 ZJH 一条指令的回复
struct PlcReply {
    int nResult = 0;                // 20261123 ZJH 结果码（+54）：1 成功 / OK，2 NG，负数失败
    std::optional<qint32> optData;  // 20261123 ZJH 回复数据 1（+56、+57）；空表示不写
    // 20261126 ZJH 回复数据不止一个双字时用它（docs/09：请走到 / 拍角 = X、Y；取下一颗 = 晶粒号、X、Y、剩几颗），
    // 从回复数据的地址起连着写；不空时不看 optData
    QList<qint32> listData;
    QList<double> listValues;       // 20261123 ZJH 数值（+60 起，每项 ×10ⁿ 双字）；NaN 表示无效、发 0
    QList<quint16> listMultiWords;  // 20261124 ZJH 多件结果区要写的字（docs/06 第 7 节）；不足区大小的补 0
    // 20261125 ZJH 结果区逐行定（docs/11 Q5a）：要写的块（相对工位基址的偏移、字）；bCustomRows 时不写测量值区
    QList<std::pair<int, QList<quint16>>> listBlocks;
    bool bCustomRows = false;
    // 20261123 ZJH 回复写进 PLC 以后调一次（通讯线程里）：受理到写回的总用时、回复交来到写完的用时；可不设
    std::function<void(double dMsTotal, double dMsWrite)> fnWritten;
};

// 20261123 ZJH 指令交给谁做（软件里是 AppController）
class ICommandSink {
public:
    using ReplyFn = std::function<void(const PlcReply& reply)>;  // 20261123 ZJH 做完调一次，任何线程都行
    virtual ~ICommandSink() = default;
    // 20261123 ZJH 在通讯线程里调用，要快（不能在这里等检测做完）；做完调 fnReply
    virtual void onCommand(const PlcCommand& command, ReplyFn fnReply) = 0;
};

// 20261123 ZJH 一个工位用哪块寄存器
struct PlcStation {
    int nStationId = 0;   // 20261123 ZJH 工位 id
    int nBase = 0;        // 20261123 ZJH 基址
    QString strName;      // 20261123 ZJH 工位名（报警用）
    int nMultiBase = 0;   // 20261124 ZJH 多件结果区基址
    int nMultiWords = 0;  // 20261124 ZJH 多件结果区几个字；0 表示没有（工位里没有一图多件的拍照位）
    PlcHandshake hs;      // 20261125 ZJH 握手区布局（各项偏移、序列号字数、字序；docs/11 Q5b / Q5d）
    // 20261125 ZJH 逐行定的拍照号 -> 全 0 的块：这一拍没检成（停了、排不进、超时、参数错）时写它，不写测量值区
    QMap<int, QList<std::pair<int, QList<quint16>>>> mapZeroRows;
};

class PlcAgent {
public:
    using AlarmFn = std::function<void(const QString& strText)>;  // 20261123 ZJH 报警；在通讯线程里调用
    using LogFn = std::function<void(const QString& strText)>;    // 20261123 ZJH 一条指令的来回（日志用）
    using StateFn = std::function<void(bool bConnected)>;         // 20261123 ZJH 连上、断开时；在通讯线程里调用

    // 20261123 ZJH 统计（界面、用例看）
    struct Stats {
        quint64 nAccepted = 0;     // 20261123 ZJH 受理的指令数
        quint64 nReplied = 0;      // 20261123 ZJH 写出回复的指令数
        quint64 nAcked = 0;        // 20261123 ZJH PLC 取走了的
        quint64 nAckTimeouts = 0;  // 20261123 ZJH PLC 没取走的
        quint64 nReconnects = 0;   // 20261123 ZJH 断开后重连上的次数
    };

    // 20261123 ZJH pLink 由本对象持有；nReplyTimeoutMs：交出去的指令最多等多久回复
    PlcAgent(std::unique_ptr<IPlcLink> pLink, const PlcSettings& settings, const QList<PlcStation>& listStations,
             ICommandSink& sink, int nReplyTimeoutMs = 10000);
    ~PlcAgent();  // 20261123 ZJH 停线程（写一次“退出”状态）

    void setAlarmCallback(AlarmFn fnAlarm);  // 20261123 ZJH 要在 start 之前设
    void setLogCallback(LogFn fnLog);        // 20261123 ZJH 要在 start 之前设
    void setStateCallback(StateFn fnState);  // 20261123 ZJH 要在 start 之前设
    void start();                            // 20261123 ZJH 开通讯线程（连、轮询）
    void stop();                             // 20261123 ZJH 停线程；连着就先写“退出”状态

    void setVisionState(int nState);  // 20261123 ZJH +48：1 运行、2 停止
    bool isConnected() const { return m_bConnected.load(); }
    QString lastError() const;  // 20261123 ZJH 最近一次断开的原因
    Stats stats() const;
    QString describe() const;  // 20261123 ZJH 连接说明

    // 20261123 ZJH 界面手动读写：排进通讯线程做，最多等 nWaitMs。没连上直接失败
    bool readWords(int nAddress, int nCount, QList<quint16>& listOut, QString& strErr, int nWaitMs = 2000);
    bool writeWords(int nAddress, const QList<quint16>& listWords, QString& strErr, int nWaitMs = 2000);
    // 20261124 ZJH 排一次写、不等它做完（连拍逐张回在检测线程里调，不能卡住检测）；没连上返回 false。
    // 写不进记日志（断线照常报警、重连）
    bool postWords(int nAddress, const QList<quint16>& listWords);

private:
    // 20261123 ZJH 空闲、受理中（指令已记下，正在清触发）、执行中、待写回复、等 PLC 取走
    enum class Phase { Idle, Accept, Busy, Reply, WaitAck };

    // 20261123 ZJH 一个工位的状态（只在通讯线程里改）
    struct Slot {
        PlcStation station;          // 20261123 ZJH 工位
        Phase ePhase = Phase::Idle;  // 20261123 ZJH 现在在哪一步
        PlcCommand command;          // 20261123 ZJH 正在处理的指令
        PlcReply reply;              // 20261123 ZJH 要写的回复
        qint64 nDeadlineMs = 0;      // 20261123 ZJH 这一步的截止时间
        qint64 nAcceptMs = 0;        // 20261123 ZJH 受理的时间（日志写用了多久）
        qint64 nReplyMs = 0;         // 20261123 ZJH 回复交来的时间（算回写用时）
        quint64 nSeq = 0;            // 20261123 ZJH 受理过几条
        quint64 nToken = 0;          // 20261123 ZJH 交出去的那一条的令牌（迟到的回复对不上就丢）
    };

    // 20261123 ZJH 界面排进来的一次手动读写
    struct Manual {
        std::function<bool(IPlcLink& link, QString& strErr)> fnWork;       // 20261123 ZJH 在通讯线程里做
        std::shared_ptr<std::promise<std::pair<bool, QString>>> pPromise;  // 20261123 ZJH 交回结果
    };

    // 20261123 ZJH 和回复线程、界面线程共用的部分；回复回调持有它，本对象析构后回复来了也不会碰野指针
    struct Shared {
        std::mutex mutex;                        // 20261123 ZJH 保护下面几项
        std::condition_variable cv;              // 20261123 ZJH 有回复、手动读写、停止时叫醒通讯线程
        std::map<quint64, PlcReply> mapArrived;  // 20261123 ZJH 令牌 -> 回来的回复
        std::deque<Manual> dequeManual;          // 20261123 ZJH 排进来的手动读写
        QString strLastError;                    // 20261123 ZJH 最近一次断开的原因
        Stats stats;                             // 20261123 ZJH 统计
        bool bWake = false;                      // 20261123 ZJH 有事要通讯线程马上醒
    };

    void loop();                                   // 20261123 ZJH 通讯线程
    bool ensureConnected();                        // 20261123 ZJH 没连就按 1 秒一次重连
    bool step(Slot& slot);                         // 20261123 ZJH 推进一个工位的状态机；连接出错返回 false
    bool stepOnce(Slot& slot);                     // 20261123 ZJH 推进一步
    bool writeReply(Slot& slot);                   // 20261123 ZJH 按顺序写回复
    void finishWithCode(Slot& slot, int nResult);  // 20261123 ZJH 不交出去，直接回一个码
    bool heartbeat();                              // 20261123 ZJH 到点写心跳；写不进当断开
    bool writeBeat(QString& strErr);               // 20261123 ZJH 写各工位 +48、+49
    void lost(const QString& strWhy);              // 20261123 ZJH 连接断了
    void runManuals();                             // 20261123 ZJH 做排进来的手动读写
    bool manual(std::function<bool(IPlcLink&, QString&)> fnWork, QString& strErr, int nWaitMs);
    void countStat(quint64 Stats::* pField);  // 20261123 ZJH 某项统计加 1
    void alarm(const QString& strText);
    void log(const QString& strText);
    qint64 nowMs() const;

    std::unique_ptr<IPlcLink> m_pLink;  // 20261123 ZJH 连接（只在通讯线程里用）
    const PlcSettings m_settings;       // 20261123 ZJH 设置
    ICommandSink& m_sink;               // 20261123 ZJH 指令交给谁
    const int m_nReplyTimeoutMs;        // 20261123 ZJH 等回复的上限
    std::vector<Slot> m_vecSlots;       // 20261123 ZJH 各工位
    AlarmFn m_fnAlarm;                  // 20261123 ZJH 报警
    LogFn m_fnLog;                      // 20261123 ZJH 日志
    StateFn m_fnState;                  // 20261123 ZJH 连上、断开

    std::shared_ptr<Shared> m_pShared;      // 20261123 ZJH 跨线程共用的部分
    std::atomic<bool> m_bStop{false};       // 20261123 ZJH 停止
    std::atomic<bool> m_bConnected{false};  // 20261123 ZJH 连着
    std::atomic<int> m_nVisionState{2};     // 20261123 ZJH +48 视觉状态，缺省停止
    std::atomic<bool> m_bBeatNow{false};    // 20261123 ZJH 视觉状态变了，马上写一次心跳
    bool m_bEverConnected = false;          // 20261123 ZJH 连上过（第一次连上不报“重连上”）
    bool m_bLostAlarmed = false;            // 20261123 ZJH 这次断开已报过警
    qint64 m_nLastTryMs = -1000000;         // 20261123 ZJH 上次尝试连接的时间
    qint64 m_nLastBeatMs = -1000000;        // 20261123 ZJH 上次写心跳的时间
    int m_nBeat = 0;                        // 20261123 ZJH 心跳计数
    quint64 m_nNextToken = 1;               // 20261123 ZJH 下一个令牌
    std::thread m_thread;                   // 20261123 ZJH 通讯线程
};

}  // namespace gw::comm
