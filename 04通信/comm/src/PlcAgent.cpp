// 20261123 ZJH PLC 握手实现
#include "gw/comm/PlcAgent.h"

#include <QLoggingCategory>
#include <chrono>
#include <cmath>
#include <limits>

#include "gw/core/PlcMap.h"

Q_LOGGING_CATEGORY(lcComm, "gw.comm")

namespace gw::comm {

namespace {

constexpr int s_nReconnectMs = 1000;  // 20261123 ZJH 断开后每隔这么久重连一次
constexpr int s_nBeatMs = 1000;       // 20261123 ZJH 心跳间隔
constexpr int s_nBeatWrap = 32767;    // 20261123 ZJH 心跳计数到这里回 0

// 20261123 ZJH 本期认得、要交出去做的指令
bool isKnownCommand(int nCode) {
    return nCode == plc::s_nCmdReset || nCode == plc::s_nCmdSwitchRecipe || nCode == plc::s_nCmdQueryRecipe ||
           nCode == plc::s_nCmdDetect || nCode == plc::s_nCmdBurstStart || nCode == plc::s_nCmdBurstEnd ||
           nCode == plc::s_nCmdDetectGroup ||  // 20261127 ZJH 一起拍（docs/11 第 11 节）
           // 20261126 ZJH 蓝膜：标定开始、走位完成、拍角、取下一颗、取失败
           nCode == plc::s_nCmdCalibStart || nCode == plc::s_nCmdCalibStep || nCode == plc::s_nCmdCorner ||
           nCode == plc::s_nCmdPickNext || nCode == plc::s_nCmdPickFail ||
           // 20261126 ZJH 对位：对位标定开始、对位走位完成、对位（docs/17）
           plc::isAlignCommand(nCode);
}

// 20261123 ZJH 结果码按有符号 16 位写进一个字
quint16 signedWord(int nValue) {
    return static_cast<quint16>(static_cast<qint16>(nValue));
}

}  // namespace

PlcAgent::PlcAgent(std::unique_ptr<IPlcLink> pLink, const PlcSettings& settings, const QList<PlcStation>& listStations,
                   ICommandSink& sink, int nReplyTimeoutMs)
    : m_pLink(std::move(pLink)),
      m_settings(settings),
      m_sink(sink),
      m_nReplyTimeoutMs(nReplyTimeoutMs),
      m_pShared(std::make_shared<Shared>()) {
    // 20261123 ZJH 每个工位一个状态机
    for (const PlcStation& station : listStations) {
        Slot slot;
        slot.station = station;
        m_vecSlots.push_back(slot);
    }
}

PlcAgent::~PlcAgent() {
    stop();
}

void PlcAgent::setAlarmCallback(AlarmFn fnAlarm) {
    m_fnAlarm = std::move(fnAlarm);
}

void PlcAgent::setLogCallback(LogFn fnLog) {
    m_fnLog = std::move(fnLog);
}

void PlcAgent::setStateCallback(StateFn fnState) {
    m_fnState = std::move(fnState);
}

// 20261123 ZJH 开线程
void PlcAgent::start() {
    // 20261123 ZJH 已经在跑
    if (m_thread.joinable()) {
        return;
    }
    m_bStop = false;
    m_thread = std::thread([this] { loop(); });
}

// 20261123 ZJH 停线程
void PlcAgent::stop() {
    // 20261123 ZJH 没在跑
    if (!m_thread.joinable()) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(m_pShared->mutex);
        m_bStop = true;
        m_pShared->bWake = true;
    }
    m_pShared->cv.notify_all();
    m_thread.join();
}

void PlcAgent::setVisionState(int nState) {
    // 20261123 ZJH 变了就马上写一次心跳（PLC 能及时看到停止）
    if (m_nVisionState.exchange(nState) != nState) {
        m_bBeatNow = true;
        std::lock_guard<std::mutex> lock(m_pShared->mutex);
        m_pShared->bWake = true;
        m_pShared->cv.notify_all();
    }
}

QString PlcAgent::lastError() const {
    std::lock_guard<std::mutex> lock(m_pShared->mutex);
    return m_pShared->strLastError;
}

PlcAgent::Stats PlcAgent::stats() const {
    std::lock_guard<std::mutex> lock(m_pShared->mutex);
    return m_pShared->stats;
}

QString PlcAgent::describe() const {
    return m_pLink ? m_pLink->describe() : QString();
}

// 20261123 ZJH 某项统计加 1
void PlcAgent::countStat(quint64 Stats::* pField) {
    std::lock_guard<std::mutex> lock(m_pShared->mutex);
    ++(m_pShared->stats.*pField);
}

qint64 PlcAgent::nowMs() const {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

void PlcAgent::alarm(const QString& strText) {
    qCWarning(lcComm).noquote() << strText;
    // 20261123 ZJH 有人要报警
    if (m_fnAlarm) {
        m_fnAlarm(strText);
    }
}

void PlcAgent::log(const QString& strText) {
    qCInfo(lcComm).noquote() << strText;
    // 20261123 ZJH 有人要日志
    if (m_fnLog) {
        m_fnLog(strText);
    }
}

// ================================================================ 通讯线程

void PlcAgent::loop() {
    // 20261123 ZJH 没停就一直转：连、手动读写、心跳、各工位
    while (!m_bStop) {
        runManuals();
        // 20261123 ZJH 连着才轮询
        if (ensureConnected()) {
            bool bOk = true;  // 20261123 ZJH 这一轮连接没出错
            // 20261123 ZJH 到点写心跳
            if (m_bBeatNow.exchange(false) || nowMs() - m_nLastBeatMs >= s_nBeatMs) {
                bOk = heartbeat();
            }
            // 20261123 ZJH 各工位推进一步；连接出错就停这一轮（已报断开）
            for (Slot& slot : m_vecSlots) {
                if (!bOk || !step(slot)) {
                    break;
                }
            }
        }
        std::unique_lock<std::mutex> lock(m_pShared->mutex);
        // 20261123 ZJH 等一个轮询间隔；有回复、手动读写、停止时提前醒
        m_pShared->cv.wait_for(lock, std::chrono::milliseconds(m_settings.nPollMs),
                               [this] { return m_bStop.load() || m_pShared->bWake; });
        m_pShared->bWake = false;
    }
    // 20261123 ZJH 退出前：交出去还没回的回 −3，待写的写出去（PLC 不能等不到回复）；再告诉 PLC 视觉退出了
    if (m_pLink && m_pLink->isOpen()) {
        for (Slot& slot : m_vecSlots) {
            // 20261123 ZJH 还在做：回 −3（视觉停了）
            if (slot.ePhase == Phase::Busy) {
                finishWithCode(slot, -3);
            }
            // 20261123 ZJH 待写：写一次（写不进就算了）
            if (slot.ePhase == Phase::Reply && m_pLink->isOpen()) {
                writeReply(slot);
            }
        }
        QString strIgnored;
        for (const Slot& slot : m_vecSlots) {
            m_pLink->writeWords(slot.station.nBase + slot.station.hs.nStatus, {signedWord(plc::s_nStateExit)},
                                strIgnored);
        }
        m_pLink->close();
    }
    m_bConnected = false;
    runManuals();  // 20261123 ZJH 还排着的手动读写都回失败（没连了）
}

// 20261123 ZJH 没连就按间隔重连
bool PlcAgent::ensureConnected() {
    // 20261123 ZJH 没有连接对象（设置不全时不会建 PlcAgent，这里防一手）
    if (!m_pLink) {
        return false;
    }
    // 20261123 ZJH 连着
    if (m_pLink->isOpen()) {
        return true;
    }
    // 20261123 ZJH 上一次连接是好的、刚发现断了（例如假 PLC 模拟断开）
    if (m_bConnected) {
        lost(QStringLiteral("连接断了"));
    }
    // 20261123 ZJH 离上次尝试不到 1 秒
    if (nowMs() - m_nLastTryMs < s_nReconnectMs) {
        return false;
    }
    m_nLastTryMs = nowMs();
    QString strErr;
    // 20261123 ZJH 连不上；或者连上了但写不进心跳（对方收连接却不回）：都不算连上，不报“重连上”
    if (!m_pLink->open(strErr) || !writeBeat(strErr)) {
        lost(strErr);
        return false;
    }
    m_bConnected = true;
    // 20261123 ZJH 告诉界面连上了
    if (m_fnState) {
        m_fnState(true);
    }
    // 20261123 ZJH 断开过又连上：报一次
    if (m_bEverConnected) {
        countStat(&Stats::nReconnects);
        alarm(QStringLiteral("PLC 重连上了：%1").arg(m_pLink->describe()));
    } else {
        log(QStringLiteral("PLC 连上了：%1").arg(m_pLink->describe()));
    }
    m_bEverConnected = true;
    m_bLostAlarmed = false;
    return true;
}

// 20261123 ZJH 连接断了（或连不上）：关掉、记原因、报一次警
void PlcAgent::lost(const QString& strWhy) {
    // 20261123 ZJH 一律关一次（重连时重新打开）；看起来已经断了的也关，免得对方回来时不重连就当连着
    if (m_pLink) {
        m_pLink->close();
    }
    const bool bWasConnected = m_bConnected.exchange(false);  // 20261123 ZJH 之前是不是连着
    {
        std::lock_guard<std::mutex> lock(m_pShared->mutex);
        m_pShared->strLastError = strWhy;
    }
    // 20261123 ZJH 从连着变成断开、或第一次连不上：告诉界面
    if (m_fnState && (bWasConnected || !m_bLostAlarmed)) {
        m_fnState(false);
    }
    // 20261123 ZJH 一次断开只报一次（重连失败不重复报）
    if (!m_bLostAlarmed) {
        m_bLostAlarmed = true;
        alarm(m_bEverConnected ? QStringLiteral("PLC 断开：%1（每秒重连一次）").arg(strWhy)
                               : QStringLiteral("PLC 连不上：%1（每秒重连一次）").arg(strWhy));
    }
}

// 20261123 ZJH 写一次心跳：各工位 +48 状态、+49 计数
bool PlcAgent::writeBeat(QString& strErr) {
    m_nLastBeatMs = nowMs();
    m_nBeat = m_nBeat >= s_nBeatWrap ? 0 : m_nBeat + 1;  // 20261123 ZJH 每秒加 1，到 32767 回 0
    // 20261123 ZJH 每个工位都写
    for (const Slot& slot : m_vecSlots) {
        const PlcHandshake& hs = slot.station.hs;
        const int nBase = slot.station.nBase;
        // 20261125 ZJH 心跳紧挨着状态：一次写两个字；挪开了就分开写
        const bool bOk =
            hs.nHeartbeat == hs.nStatus + 1
                ? m_pLink->writeWords(nBase + hs.nStatus,
                                      {signedWord(m_nVisionState.load()), static_cast<quint16>(m_nBeat)}, strErr)
                : m_pLink->writeWords(nBase + hs.nStatus, {signedWord(m_nVisionState.load())}, strErr) &&
                      m_pLink->writeWords(nBase + hs.nHeartbeat, {static_cast<quint16>(m_nBeat)}, strErr);
        // 20261123 ZJH 写不进
        if (!bOk) {
            return false;
        }
    }
    return true;
}

// 20261123 ZJH 到点的心跳：写不进就是断开
bool PlcAgent::heartbeat() {
    QString strErr;
    // 20261123 ZJH 写不进：断开
    if (!writeBeat(strErr)) {
        lost(strErr);
        return false;
    }
    return true;
}

// 20261123 ZJH 推进一个工位：一次最多走几步（同步回复的指令一轮就能写完）
bool PlcAgent::step(Slot& slot) {
    // 20261123 ZJH 空闲 → 受理中 → 执行中 → 待写 → 等取走，最多五步
    for (int i = 0; i < 5; ++i) {
        const Phase eBefore = slot.ePhase;  // 20261123 ZJH 这一步之前在哪
        // 20261123 ZJH 连接出错
        if (!stepOnce(slot)) {
            return false;
        }
        // 20261123 ZJH 没往前走：等下一轮
        if (slot.ePhase == eBefore) {
            break;
        }
    }
    return true;
}

// 20261123 ZJH 推进一步
bool PlcAgent::stepOnce(Slot& slot) {
    const int nBase = slot.station.nBase;  // 20261123 ZJH 工位基址
    QString strErr;
    switch (slot.ePhase) {
        case Phase::Idle: {
            const PlcHandshake& hs = slot.station.hs;
            const auto [nFrom, nSpan] = plc::plcReadSpan(hs);  // 20261125 ZJH PLC 写的几项一次读完
            QList<quint16> listWords;                          // 20261123 ZJH 缺省 +0 ~ +17
            // 20261123 ZJH 读不了：断开
            if (!m_pLink->readWords(nBase + nFrom, nSpan, listWords, strErr)) {
                lost(strErr);
                return false;
            }
            // 20261125 ZJH 某项在读回来的字里的下标
            const auto at = [nFrom](int nOffset) { return nOffset - nFrom; };
            // 20261123 ZJH PLC 没置触发
            if (listWords.value(at(hs.nTrigger)) != 1) {
                return true;
            }
            PlcCommand command;
            command.nStationId = slot.station.nStationId;
            command.nSiteCode = static_cast<qint16>(listWords.value(at(hs.nCommand)));  // 20261123 ZJH 指令码按有符号读
            command.nCode = plc_cmd::internalCode(m_settings, command.nSiteCode);       // 20261125 ZJH 现场码 -> 内部码
            // 20261125 ZJH 双字按工位的字序
            command.nParam1 =
                plc::joinDword(listWords.value(at(hs.nParam1)), listWords.value(at(hs.nParam1) + 1), hs.bHighWordFirst);
            command.nParam2 =
                plc::joinDword(listWords.value(at(hs.nParam2)), listWords.value(at(hs.nParam2) + 1), hs.bHighWordFirst);
            command.strSerial = plc::decodeAsciiWords(listWords, at(hs.nSerial), hs.nSerialWords);
            // 20261126 ZJH 当前轴位（这个工位设了才有）：X、Y 两个双字，和别的 PLC 写的项一起读回来的
            if (hs.nAxis >= 0) {
                command.bHasAxis = true;
                command.nAxisX =
                    plc::joinDword(listWords.value(at(hs.nAxis)), listWords.value(at(hs.nAxis) + 1), hs.bHighWordFirst);
                command.nAxisY = plc::joinDword(listWords.value(at(hs.nAxis) + 2), listWords.value(at(hs.nAxis) + 3),
                                                hs.bHighWordFirst);
            }
            // 20261126 ZJH 当前角度（有对位拍照位的工位才有）：一个双字
            if (hs.nAxisTheta >= 0) {
                command.bHasTheta = true;
                command.nAxisT = plc::joinDword(listWords.value(at(hs.nAxisTheta)),
                                                listWords.value(at(hs.nAxisTheta) + 1), hs.bHighWordFirst);
            }
            command.nSeq = ++slot.nSeq;
            slot.command = command;
            slot.nAcceptMs = nowMs();
            // 20261123 ZJH 先记下指令再清触发：清的时候断了，重连上接着清、接着做，这一条不丢
            slot.ePhase = Phase::Accept;
            return true;
        }
        case Phase::Accept: {
            // 20261123 ZJH 受理：先清 +50（上一条的视觉触发），再清 +0
            if (!m_pLink->writeWords(nBase + slot.station.hs.nVisionTrigger, {0}, strErr) ||
                !m_pLink->writeWords(nBase + slot.station.hs.nTrigger, {0}, strErr)) {
                lost(strErr);
                return false;
            }
            const PlcCommand command = slot.command;
            countStat(&Stats::nAccepted);
            log(QStringLiteral("%1 受理第 %2 条：指令 %3，参数 %4、%5")
                    .arg(slot.station.strName)
                    .arg(command.nSeq)
                    .arg(command.nSiteCode)
                    .arg(command.nParam1)
                    .arg(command.nParam2));
            // 20261123 ZJH 不认识的指令码：当场回 −9
            if (!isKnownCommand(command.nCode)) {
                log(QStringLiteral("%1 指令 %2 本版本还没有这条指令，回 −9")
                        .arg(slot.station.strName)
                        .arg(command.nSiteCode));
                finishWithCode(slot, -9);
                return true;
            }
            const quint64 nToken = m_nNextToken++;  // 20261123 ZJH 这一条的令牌
            slot.nToken = nToken;
            slot.ePhase = Phase::Busy;
            slot.nDeadlineMs = nowMs() + m_nReplyTimeoutMs;
            std::weak_ptr<Shared> pWeak = m_pShared;  // 20261123 ZJH 回复回调只持弱引用：本对象没了就丢
            m_sink.onCommand(command, [pWeak, nToken](const PlcReply& reply) {
                // 20261123 ZJH 本对象已析构
                if (std::shared_ptr<Shared> pShared = pWeak.lock()) {
                    {
                        std::lock_guard<std::mutex> lock(pShared->mutex);
                        pShared->mapArrived[nToken] = reply;
                        pShared->bWake = true;
                    }
                    pShared->cv.notify_all();
                }
            });
            return true;
        }
        case Phase::Busy: {
            std::optional<PlcReply> optReply;  // 20261123 ZJH 回来的回复
            {
                std::lock_guard<std::mutex> lock(m_pShared->mutex);
                const auto it = m_pShared->mapArrived.find(slot.nToken);
                // 20261123 ZJH 回来了：取走
                if (it != m_pShared->mapArrived.end()) {
                    optReply = it->second;
                    m_pShared->mapArrived.erase(it);
                }
                // 20261123 ZJH 顺手清掉对不上任何工位的迟到回复（超时后才回来的）
                for (auto itOld = m_pShared->mapArrived.begin(); itOld != m_pShared->mapArrived.end();) {
                    bool bWanted = false;
                    for (const Slot& other : m_vecSlots) {
                        bWanted = bWanted || (other.ePhase == Phase::Busy && other.nToken == itOld->first);
                    }
                    itOld = bWanted ? std::next(itOld) : m_pShared->mapArrived.erase(itOld);
                }
            }
            // 20261123 ZJH 回来了：去写
            if (optReply) {
                slot.reply = *optReply;
                slot.nToken = 0;
                slot.nReplyMs = nowMs();
                slot.ePhase = Phase::Reply;
                return true;
            }
            // 20261123 ZJH 等太久：回 −4（检测超时），之后回来的丢掉
            if (nowMs() > slot.nDeadlineMs) {
                alarm(QStringLiteral("%1 指令 %2 做了 %3 ms 还没做完，回 −4")
                          .arg(slot.station.strName)
                          .arg(slot.command.nSiteCode)
                          .arg(m_nReplyTimeoutMs));
                slot.nToken = 0;
                finishWithCode(slot, -4);
            }
            return true;
        }
        case Phase::Reply: {
            // 20261123 ZJH 写不进：断开，重连上再写
            if (!writeReply(slot)) {
                return false;
            }
            countStat(&Stats::nReplied);
            log(QStringLiteral("%1 第 %2 条回复：指令 %3，结果码 %4，用时 %5 ms")
                    .arg(slot.station.strName)
                    .arg(slot.command.nSeq)
                    .arg(slot.command.nSiteCode)
                    .arg(slot.reply.nResult)
                    .arg(nowMs() - slot.nAcceptMs));
            // 20261123 ZJH 报用时（记录库补“受理到写回”）；只报一次
            if (slot.reply.fnWritten) {
                const qint64 nNow = nowMs();
                slot.reply.fnWritten(static_cast<double>(nNow - slot.nAcceptMs),
                                     static_cast<double>(nNow - (slot.nReplyMs > 0 ? slot.nReplyMs : nNow)));
                slot.reply.fnWritten = nullptr;
            }
            slot.ePhase = Phase::WaitAck;
            slot.nDeadlineMs = nowMs() + m_settings.nAckTimeoutMs;
            return true;
        }
        case Phase::WaitAck: {
            QList<quint16> listWords;  // 20261123 ZJH +50
            // 20261123 ZJH 读不了：断开（重连上接着等）
            if (!m_pLink->readWords(nBase + slot.station.hs.nVisionTrigger, 1, listWords, strErr)) {
                lost(strErr);
                return false;
            }
            // 20261123 ZJH PLC 清了：取走了
            if (listWords.value(0) == 0) {
                countStat(&Stats::nAcked);
                slot.ePhase = Phase::Idle;
                return true;
            }
            // 20261123 ZJH 等太久：报警，回空闲（不卡住后面的指令；受理下一条时会清 +50）
            if (nowMs() > slot.nDeadlineMs) {
                countStat(&Stats::nAckTimeouts);
                alarm(QStringLiteral("%1 PLC 没取走结果：视觉触发（D%2）等了 %3 ms 还是 1")
                          .arg(slot.station.strName)
                          .arg(nBase + slot.station.hs.nVisionTrigger)
                          .arg(m_settings.nAckTimeoutMs));
                slot.ePhase = Phase::Idle;
            }
            return true;
        }
    }
    return true;
}

// 20261123 ZJH 直接回一个码（不交出去的指令、等回复超时）
void PlcAgent::finishWithCode(Slot& slot, int nResult) {
    slot.reply = PlcReply{};
    slot.reply.nResult = nResult;
    // 20261123 ZJH 检测失败也回拍照号（+56 不留上一条的）；20261127 ZJH 一起拍回选的那几位
    if (slot.command.nCode == plc::s_nCmdDetect || slot.command.nCode == plc::s_nCmdDetectGroup) {
        slot.reply.optData = slot.command.nParam1;
    }
    slot.nReplyMs = nowMs();  // 20261123 ZJH 回写用时从这里算
    slot.ePhase = Phase::Reply;
}

// 20261123 ZJH 写回复：（20261124 ZJH 多件结果区、）数值、回复数据、回显和结果码，最后置视觉触发
bool PlcAgent::writeReply(Slot& slot) {
    const int nBase = slot.station.nBase;  // 20261123 ZJH 工位基址
    QString strErr;
    // 20261124 ZJH 检测、工位有多件结果区：最先写满整块（回复没给的、没检成的都写 0，PLC 不会读到上一拍的数）
    // 20261124 ZJH 连拍结束的回复也写这块区（逐张结果）
    if ((slot.command.nCode == plc::s_nCmdDetect || slot.command.nCode == plc::s_nCmdBurstEnd) &&
        slot.station.nMultiWords > 0) {
        QList<quint16> listWords = slot.reply.listMultiWords.mid(0, slot.station.nMultiWords);
        while (listWords.size() < slot.station.nMultiWords) {
            listWords.append(0);
        }
        if (!m_pLink->writeWords(slot.station.nMultiBase, listWords, strErr)) {
            lost(strErr);
            return false;
        }
    }
    const int nValues = std::min(static_cast<int>(slot.reply.listValues.size()), plc::s_nMaxValues);
    // 20261123 ZJH 超过 20 项：只发前 20 项（调机时就该报错，这里防一手）
    if (slot.reply.listValues.size() > plc::s_nMaxValues) {
        log(QStringLiteral("%1 判定项 %2 项，超过 %3 项的没发")
                .arg(slot.station.strName)
                .arg(slot.reply.listValues.size())
                .arg(plc::s_nMaxValues));
    }
    // 20261123 ZJH 检测（或带了数值的回复）：+60 起写满 20 项，每项两个字，低字在前；没有的项写 0
    // （失败的、项少的一拍不能留着上一拍的数）
    const PlcHandshake& hs = slot.station.hs;  // 20261125 ZJH 这个工位的布局
    // 20261125 ZJH 结果区逐行定：按块写（每行都写，没值的写 0）；这个拍照号逐行定、回复没带块（没检成）：写全 0 的块
    const auto itZero = slot.station.mapZeroRows.constFind(slot.command.nParam1);
    const bool bRowsShot = slot.command.nCode == plc::s_nCmdDetect && itZero != slot.station.mapZeroRows.cend();
    const QList<std::pair<int, QList<quint16>>> listBlocks =
        slot.reply.bCustomRows ? slot.reply.listBlocks
                               : (bRowsShot ? itZero.value() : QList<std::pair<int, QList<quint16>>>());
    for (const auto& [nOffset, listBlock] : listBlocks) {
        if (!m_pLink->writeWords(nBase + nOffset, listBlock, strErr)) {
            lost(strErr);
            return false;
        }
    }
    // 20261127 ZJH 一起拍和检测一样：没检成、项少的也写满（不留上一次的数）
    if (!slot.reply.bCustomRows && !bRowsShot &&
        (nValues > 0 || slot.command.nCode == plc::s_nCmdDetect || slot.command.nCode == plc::s_nCmdDetectGroup)) {
        QList<quint16> listWords;
        for (int i = 0; i < plc::s_nMaxValues; ++i) {
            const double dValue = i < nValues ? slot.reply.listValues[i] : 0.0;
            const qint32 nScaled = std::isfinite(dValue) ? plc::scaledValue(dValue, m_settings.nDecimals) : 0;
            listWords << plc::splitDword(nScaled, hs.bHighWordFirst);  // 20261125 ZJH 按工位的字序
        }
        if (!m_pLink->writeWords(nBase + hs.nValues, listWords, strErr)) {
            lost(strErr);
            return false;
        }
    }
    // 20261126 ZJH 回复数据不止一个双字（请走到、拍角、取下一颗）：从回复数据的地址起连着写。
    // 设了「当前轴位」的工位（有阵列拍照位）上，标定、拍角、取下一颗、取失败的回复总是写满 4 个双字，没给的写 0——
    // 失败的、只带两个数的回复不能留着上一条的坐标（等超时回 −4、不认识回 −9 这些不经过上层的也一样）
    QList<qint32> listData = slot.reply.listData;
    const int nCode = slot.command.nCode;
    const bool bFilm = nCode == plc::s_nCmdCalibStart || nCode == plc::s_nCmdCalibStep || nCode == plc::s_nCmdCorner ||
                       nCode == plc::s_nCmdPickNext || nCode == plc::s_nCmdPickFail;
    if (bFilm && hs.nAxis >= 0) {
        while (listData.size() < plc::s_nArrayReplyDwords) {
            listData.append(0);
        }
    }
    // 20261126 ZJH 对位的三条指令同理（docs/17 第 4.1 节）：设了「当前角度」的工位上回复总是写满 4 个双字，
    // 失败的回复不留着上一次的补偿量
    if (plc::isAlignCommand(nCode) && hs.nAxisTheta >= 0) {
        while (listData.size() < plc::s_nAlignReplyDwords) {
            listData.append(0);
        }
    }
    if (!listData.isEmpty()) {
        QList<quint16> listWords;
        for (const qint32 nData : std::as_const(listData)) {
            listWords << plc::splitDword(nData, hs.bHighWordFirst);
        }
        if (!m_pLink->writeWords(nBase + hs.nReplyData, listWords, strErr)) {
            lost(strErr);
            return false;
        }
    } else if (slot.reply.optData) {
        // 20261123 ZJH 有回复数据：缺省 +56、+57
        const qint32 nData = *slot.reply.optData;
        if (!m_pLink->writeWords(nBase + hs.nReplyData, plc::splitDword(nData, hs.bHighWordFirst), strErr)) {
            lost(strErr);
            return false;
        }
    }
    // 20261123 ZJH 回显指令码 +52、+53 清 0、结果码 +54；20261125 ZJH 挪开了就分开写（中间那个字不碰）
    const bool bEchoTogether = plc::echoWrittenWithResult(hs);
    const bool bEchoOk =
        bEchoTogether
            ? m_pLink->writeWords(nBase + hs.nEcho,
                                  {signedWord(slot.command.nSiteCode), 0, signedWord(slot.reply.nResult)}, strErr)
            : m_pLink->writeWords(nBase + hs.nEcho, {signedWord(slot.command.nSiteCode)}, strErr) &&
                  m_pLink->writeWords(nBase + hs.nResult, {signedWord(slot.reply.nResult)}, strErr);
    if (!bEchoOk) {
        lost(strErr);
        return false;
    }
    // 20261123 ZJH 最后置视觉触发
    if (!m_pLink->writeWords(nBase + hs.nVisionTrigger, {1}, strErr)) {
        lost(strErr);
        return false;
    }
    return true;
}

// ================================================================ 手动读写

// 20261123 ZJH 做排进来的手动读写（在通讯线程里）
void PlcAgent::runManuals() {
    std::deque<Manual> dequeWork;  // 20261123 ZJH 这一轮要做的
    {
        std::lock_guard<std::mutex> lock(m_pShared->mutex);
        dequeWork.swap(m_pShared->dequeManual);
    }
    for (Manual& work : dequeWork) {
        QString strErr;
        bool bOk = false;
        // 20261123 ZJH 连着才做
        if (m_pLink && m_pLink->isOpen() && !m_bStop) {
            bOk = work.fnWork(*m_pLink, strErr);
            // 20261123 ZJH 做的时候连接断了
            if (!bOk && !m_pLink->isOpen()) {
                lost(strErr);
            }
        } else {
            strErr = QStringLiteral("PLC 没连上");
        }
        work.pPromise->set_value({bOk, strErr});
    }
}

// 20261123 ZJH 排一次手动读写并等结果
bool PlcAgent::manual(std::function<bool(IPlcLink&, QString&)> fnWork, QString& strErr, int nWaitMs) {
    // 20261123 ZJH 没连上：不排队，直接失败
    if (!m_bConnected || !m_thread.joinable()) {
        strErr = QStringLiteral("PLC 没连上");
        return false;
    }
    Manual work;
    work.fnWork = std::move(fnWork);
    work.pPromise = std::make_shared<std::promise<std::pair<bool, QString>>>();
    std::future<std::pair<bool, QString>> future = work.pPromise->get_future();
    {
        std::lock_guard<std::mutex> lock(m_pShared->mutex);
        m_pShared->dequeManual.push_back(std::move(work));
        m_pShared->bWake = true;
    }
    m_pShared->cv.notify_all();
    // 20261123 ZJH 等不到：通讯线程卡在别的读写上
    if (future.wait_for(std::chrono::milliseconds(nWaitMs)) != std::future_status::ready) {
        strErr = QStringLiteral("PLC 读写等了 %1 ms 没做完").arg(nWaitMs);
        return false;
    }
    const auto [bOk, strWhy] = future.get();
    strErr = strWhy;
    return bOk;
}

// 20261124 ZJH 排一次写、不等
bool PlcAgent::postWords(int nAddress, const QList<quint16>& listWords) {
    if (!m_bConnected || !m_thread.joinable()) {
        return false;  // 20261124 ZJH 没连上
    }
    Manual work;
    work.fnWork = [this, nAddress, listWords](IPlcLink& link, QString& strWhy) {
        const bool bOk = link.writeWords(nAddress, listWords, strWhy);
        if (!bOk) {
            log(QStringLiteral("写 %1 起 %2 个字没写进：%3").arg(nAddress).arg(listWords.size()).arg(strWhy));
        }
        return bOk;
    };
    work.pPromise = std::make_shared<std::promise<std::pair<bool, QString>>>();  // 20261124 ZJH 没人等它
    {
        std::lock_guard<std::mutex> lock(m_pShared->mutex);
        m_pShared->dequeManual.push_back(std::move(work));
        m_pShared->bWake = true;
    }
    m_pShared->cv.notify_all();
    return true;
}

// 20261123 ZJH 手动读
bool PlcAgent::readWords(int nAddress, int nCount, QList<quint16>& listOut, QString& strErr, int nWaitMs) {
    auto pResult = std::make_shared<QList<quint16>>();  // 20261123 ZJH 通讯线程读到的（等超时后它还可能写）
    const bool bOk =
        manual([nAddress, nCount, pResult](
                   IPlcLink& link, QString& strWhy) { return link.readWords(nAddress, nCount, *pResult, strWhy); },
               strErr, nWaitMs);
    // 20261123 ZJH 读到了才交出
    if (bOk) {
        listOut = *pResult;
    }
    return bOk;
}

// 20261123 ZJH 手动写
bool PlcAgent::writeWords(int nAddress, const QList<quint16>& listWords, QString& strErr, int nWaitMs) {
    return manual(
        [nAddress, listWords](IPlcLink& link, QString& strWhy) { return link.writeWords(nAddress, listWords, strWhy); },
        strErr, nWaitMs);
}

}  // namespace gw::comm
