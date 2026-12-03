// 20261123 ZJH PLC 连接实现：Winsock 非阻塞套接字 + select 超时（本软件只跑 Windows 10/11 x64）
#include "gw/comm/PlcLink.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <QElapsedTimer>
#include <algorithm>
#include <mutex>

#include "gw/core/FakePlc.h"

namespace gw::comm {

namespace {

constexpr quintptr s_nNoSocket = ~quintptr(0);  // 20261123 ZJH 没连时的套接字值

// 20261123 ZJH 进程里初始化一次 Winsock（不调 WSACleanup：交给进程退出回收）
bool ensureWinsock(QString& strErr) {
    static std::once_flag s_once;  // 20261123 ZJH 只初始化一次
    static int s_nResult = 0;      // 20261123 ZJH 初始化结果
    std::call_once(s_once, [] {
        WSADATA data{};
        s_nResult = WSAStartup(MAKEWORD(2, 2), &data);  // 20261123 ZJH 要 Winsock 2.2
    });
    // 20261123 ZJH 初始化失败
    if (s_nResult != 0) {
        strErr = QStringLiteral("Windows 网络初始化失败（WSAStartup %1）").arg(s_nResult);
        return false;
    }
    return true;
}

// 20261123 ZJH 等套接字可读或可写，最多 nMs 毫秒；返回 1 好了、0 超时、-1 出错
int waitSocket(SOCKET nSocket, bool bWrite, int nMs) {
    fd_set setFds;
    FD_ZERO(&setFds);
    FD_SET(nSocket, &setFds);
    fd_set setErr;  // 20261123 ZJH 非阻塞 connect 失败时 Windows 报在异常集里
    FD_ZERO(&setErr);
    FD_SET(nSocket, &setErr);
    timeval tv{};
    tv.tv_sec = std::max(0, nMs) / 1000;
    tv.tv_usec = (std::max(0, nMs) % 1000) * 1000;
    const int nRet = select(0, bWrite ? nullptr : &setFds, bWrite ? &setFds : nullptr, &setErr, &tv);
    // 20261123 ZJH 出错或异常集里有它
    if (nRet < 0 || FD_ISSET(nSocket, &setErr)) {
        return -1;
    }
    return nRet > 0 ? 1 : 0;  // 20261123 ZJH 1 好了、0 超时
}

}  // namespace

// ================================================================ TCP

TcpPlcLink::TcpPlcLink(std::unique_ptr<IPlcCodec> pCodec, const QString& strHost, int nPort, int nTimeoutMs)
    : m_pCodec(std::move(pCodec)), m_strHost(strHost), m_nPort(nPort), m_nTimeoutMs(nTimeoutMs) {}

TcpPlcLink::~TcpPlcLink() {
    close();
}

// 20261123 ZJH 日志用的说明
QString TcpPlcLink::describe() const {
    return QStringLiteral("%1 %2:%3").arg(m_pCodec->name(), m_strHost).arg(m_nPort);
}

bool TcpPlcLink::isOpen() const {
    return m_nSocket != s_nNoSocket;
}

// 20261123 ZJH 关连接
void TcpPlcLink::close() {
    // 20261123 ZJH 连着才关
    if (m_nSocket != s_nNoSocket) {
        closesocket(static_cast<SOCKET>(m_nSocket));
        m_nSocket = s_nNoSocket;
    }
}

// 20261123 ZJH 连上：解析地址 → 非阻塞 connect → select 等到可写或超时
bool TcpPlcLink::open(QString& strErr) {
    close();  // 20261123 ZJH 先断开旧的
    // 20261123 ZJH Winsock 不可用
    if (!ensureWinsock(strErr)) {
        return false;
    }
    addrinfo hints{};
    hints.ai_family = AF_INET;        // 20261123 ZJH PLC 都是 IPv4
    hints.ai_socktype = SOCK_STREAM;  // 20261123 ZJH TCP
    hints.ai_protocol = IPPROTO_TCP;
    // 20261129 ZJH 只认数字地址、数字端口：不去查域名（getaddrinfo 查域名是同步的，没有超时，DNS 不通能卡很久）
    hints.ai_flags = AI_NUMERICHOST | AI_NUMERICSERV;
    addrinfo* pInfo = nullptr;  // 20261123 ZJH 解析出的地址
    const QByteArray baHost = m_strHost.toLatin1();
    const QByteArray baPort = QByteArray::number(m_nPort);
    // 20261123 ZJH IP 写错
    if (getaddrinfo(baHost.constData(), baPort.constData(), &hints, &pInfo) != 0 || !pInfo) {
        strErr = QStringLiteral("PLC 的 IP“%1”不对（要写成 192.168.0.10 这样的四段数字）").arg(m_strHost);
        return false;
    }
    const SOCKET nSocket = socket(pInfo->ai_family, pInfo->ai_socktype, pInfo->ai_protocol);
    // 20261123 ZJH 建不了套接字
    if (nSocket == INVALID_SOCKET) {
        freeaddrinfo(pInfo);
        strErr = QStringLiteral("建不了网络连接（%1）").arg(WSAGetLastError());
        return false;
    }
    u_long nNonBlock = 1;  // 20261123 ZJH 非阻塞：connect、send、recv 都由 select 控制等多久
    ioctlsocket(nSocket, FIONBIO, &nNonBlock);
    const int nNoDelay = 1;  // 20261123 ZJH 关 Nagle：请求一般几十字节，不攒包
    setsockopt(nSocket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&nNoDelay), sizeof(nNoDelay));
    const int nRet = ::connect(nSocket, pInfo->ai_addr, static_cast<int>(pInfo->ai_addrlen));
    freeaddrinfo(pInfo);
    // 20261123 ZJH 非阻塞 connect 一般返回 WSAEWOULDBLOCK，等它连上
    if (nRet != 0 && WSAGetLastError() != WSAEWOULDBLOCK) {
        closesocket(nSocket);
        strErr = QStringLiteral("连不上 %1（%2）").arg(describe()).arg(WSAGetLastError());
        return false;
    }
    const int nWait = nRet == 0 ? 1 : waitSocket(nSocket, true, m_nTimeoutMs);  // 20261123 ZJH 等可写 = 连上
    // 20261123 ZJH 超时：对方不在或网线没接
    if (nWait == 0) {
        closesocket(nSocket);
        strErr = QStringLiteral("连 %1 超时（%2 ms）").arg(describe()).arg(m_nTimeoutMs);
        return false;
    }
    // 20261123 ZJH 被拒绝：IP 对但端口没开
    if (nWait < 0) {
        closesocket(nSocket);
        strErr = QStringLiteral("连不上 %1（对方拒绝连接，端口不对或 PLC 没开这个端口）").arg(describe());
        return false;
    }
    m_nSocket = static_cast<quintptr>(nSocket);  // 20261123 ZJH 连上了
    return true;
}

// 20261123 ZJH 发请求、收回复
bool TcpPlcLink::exchange(const QByteArray& baRequest, bool bRead, int nCount, QList<quint16>& listOut,
                          QString& strErr) {
    // 20261123 ZJH 没连
    if (!isOpen()) {
        strErr = QStringLiteral("PLC 没连上");
        return false;
    }
    const SOCKET nSocket = static_cast<SOCKET>(m_nSocket);
    QElapsedTimer timer;  // 20261123 ZJH 这一次读写的总用时，超过 m_nTimeoutMs 算超时
    timer.start();
    char buf[4096];  // 20261123 ZJH 收数据的缓冲
    // 20261123 ZJH 先清掉上一次剩下的字节（粘包、迟到的回复），免得当成这一次的回复
    while (waitSocket(nSocket, false, 0) > 0) {
        // 20261203 ZJH 对方不停地发、清不完：到读写超时就断开重连，不能一直在这里转（所有等待都有超时；评审指出）
        if (timer.elapsed() >= m_nTimeoutMs) {
            close();
            strErr = QStringLiteral("PLC 一直在发数据，上一次剩下的清不完");
            return false;
        }
        const int nGot = recv(nSocket, buf, sizeof(buf), 0);
        // 20261123 ZJH 对方关了
        if (nGot <= 0) {
            close();
            strErr = QStringLiteral("PLC 断开了连接");
            return false;
        }
    }
    int nSent = 0;  // 20261123 ZJH 已发的字节
    // 20261123 ZJH 发完整个请求
    while (nSent < baRequest.size()) {
        const int nLeft = m_nTimeoutMs - static_cast<int>(timer.elapsed());  // 20261123 ZJH 还能等多久
        // 20261123 ZJH 发不出去（对方不收）
        if (nLeft <= 0 || waitSocket(nSocket, true, nLeft) <= 0) {
            close();
            strErr = QStringLiteral("向 PLC 发请求超时（%1 ms）").arg(m_nTimeoutMs);
            return false;
        }
        const int nRet = send(nSocket, baRequest.constData() + nSent, static_cast<int>(baRequest.size()) - nSent, 0);
        // 20261123 ZJH 发失败：连接断了
        if (nRet <= 0) {
            close();
            strErr = QStringLiteral("PLC 断开了连接（发请求时）");
            return false;
        }
        nSent += nRet;
    }
    QByteArray baReply;  // 20261123 ZJH 收到的回复字节
    // 20261123 ZJH 收到能切出一帧为止（半包就接着收）
    while (true) {
        int nLen = 0;  // 20261123 ZJH 切出的一帧的长度
        const IPlcCodec::Parse eParse = m_pCodec->parseReply(baReply, bRead, nCount, nLen, listOut, strErr);
        // 20261123 ZJH 一帧收齐且正确
        if (eParse == IPlcCodec::Parse::Done) {
            return true;  // 20261123 ZJH 多出来的字节下一次请求前清掉
        }
        // 20261123 ZJH 回复格式不对：断开重连（流里可能已经错位）
        if (eParse == IPlcCodec::Parse::Bad) {
            close();
            return false;
        }
        // 20261123 ZJH PLC 拒了这次请求（地址超范围等）：这一次失败，连接照用（一帧收齐了，流没错位）
        if (eParse == IPlcCodec::Parse::Rejected) {
            return false;
        }
        const int nLeft = m_nTimeoutMs - static_cast<int>(timer.elapsed());  // 20261123 ZJH 还能等多久
        const int nWait = nLeft > 0 ? waitSocket(nSocket, false, nLeft) : 0;
        // 20261123 ZJH 等不到回复
        if (nWait <= 0) {
            close();
            strErr = baReply.isEmpty() ? QStringLiteral("PLC 回复超时（%1 ms）").arg(m_nTimeoutMs)
                                       : QStringLiteral("PLC 回复没收全就超时了（%1 ms，收到 %2 字节）")
                                             .arg(m_nTimeoutMs)
                                             .arg(baReply.size());
            return false;
        }
        const int nGot = recv(nSocket, buf, sizeof(buf), 0);
        // 20261123 ZJH 对方关了连接
        if (nGot <= 0) {
            close();
            strErr = QStringLiteral("PLC 断开了连接（等回复时）");
            return false;
        }
        baReply.append(buf, nGot);
    }
}

// 20261123 ZJH 读：超过一次的上限拆开读
bool TcpPlcLink::readWords(int nAddress, int nCount, QList<quint16>& listOut, QString& strErr) {
    // 20261129 ZJH 地址超出协议、软元件的范围：不发（发了会被截断成别的地址）
    if (!m_pCodec->checkRange(nAddress, nCount, strErr)) {
        return false;
    }
    QList<quint16> listAll;  // 20261123 ZJH 全部读到的字
    // 20261123 ZJH 一段一段读
    for (int nDone = 0; nDone < nCount;) {
        const int nPart = std::min(nCount - nDone, m_pCodec->maxWords());  // 20261123 ZJH 这一段几个字
        QList<quint16> listPart;
        // 20261123 ZJH 某段失败：整次失败（连接已关）
        if (!exchange(m_pCodec->readRequest(nAddress + nDone, nPart), true, nPart, listPart, strErr)) {
            return false;
        }
        listAll.append(listPart);
        nDone += nPart;
    }
    listOut = listAll;
    return true;
}

// 20261123 ZJH 写：超过一次的上限拆开写
bool TcpPlcLink::writeWords(int nAddress, const QList<quint16>& listWords, QString& strErr) {
    const int nCount = static_cast<int>(listWords.size());  // 20261123 ZJH 一共几个字
    // 20261129 ZJH 地址超出协议、软元件的范围：不发（发了会被截断成别的地址）
    if (!m_pCodec->checkRange(nAddress, nCount, strErr)) {
        return false;
    }
    // 20261123 ZJH 一段一段写
    for (int nDone = 0; nDone < nCount;) {
        const int nPart = std::min(nCount - nDone, m_pCodec->maxWords());  // 20261123 ZJH 这一段几个字
        QList<quint16> listIgnored;
        // 20261123 ZJH 某段失败：整次失败（连接已关）
        if (!exchange(m_pCodec->writeRequest(nAddress + nDone, listWords.mid(nDone, nPart)), false, 0, listIgnored,
                      strErr)) {
            return false;
        }
        nDone += nPart;
    }
    return true;
}

// ================================================================ 进程内假 PLC

// 20261123 ZJH 打开：看假 PLC 在不在线（用例能模拟断开）
bool FakePlcLink::open(QString& strErr) {
    m_bOpen = FakePlc::instance().isOnline();
    // 20261123 ZJH 模拟断开中
    if (!m_bOpen) {
        strErr = QStringLiteral("进程内假 PLC 不在线");
    }
    return m_bOpen;
}

// 20261123 ZJH 在线：打开过且假 PLC 现在还在线
bool FakePlcLink::isOpen() const {
    return m_bOpen && FakePlc::instance().isOnline();
}

// 20261123 ZJH 读
bool FakePlcLink::readWords(int nAddress, int nCount, QList<quint16>& listOut, QString& strErr) {
    // 20261123 ZJH 掉线了
    if (!isOpen()) {
        m_bOpen = false;
        strErr = QStringLiteral("进程内假 PLC 不在线");
        return false;
    }
    listOut.clear();
    // 20261123 ZJH 逐个读，按 16 位截
    for (int i = 0; i < nCount; ++i) {
        listOut.append(static_cast<quint16>(FakePlc::instance().read(nAddress + i)));
    }
    return true;
}

// 20261123 ZJH 写：按有符号 16 位存
bool FakePlcLink::writeWords(int nAddress, const QList<quint16>& listWords, QString& strErr) {
    // 20261123 ZJH 掉线了
    if (!isOpen()) {
        m_bOpen = false;
        strErr = QStringLiteral("进程内假 PLC 不在线");
        return false;
    }
    // 20261123 ZJH 逐个写
    for (int i = 0; i < listWords.size(); ++i) {
        FakePlc::instance().write(nAddress + i, static_cast<qint16>(listWords[i]));
    }
    return true;
}

// ================================================================ 工厂

// 20261123 ZJH 按设置建连接
std::unique_ptr<IPlcLink> makePlcLink(const PlcSettings& settings, QString& strErr) {
    // 20261123 ZJH 进程内假 PLC
    if (settings.strKind == QStringLiteral("fake")) {
        return std::make_unique<FakePlcLink>();
    }
    // 20261123 ZJH 没设 PLC
    if (!settings.isNetwork()) {
        strErr = QStringLiteral("没设 PLC");
        return nullptr;
    }
    // 20261123 ZJH 没填 IP 或端口
    if (settings.strHost.isEmpty() || settings.nPort <= 0) {
        strErr = QStringLiteral("PLC 设置里没填 IP 或端口");
        return nullptr;
    }
    std::unique_ptr<IPlcCodec> pCodec = makeCodec(settings.strKind, settings.strDevice, strErr, settings.nUnitId);
    // 20261123 ZJH 协议或软元件不认识：原因已填
    if (!pCodec) {
        return nullptr;
    }
    return std::make_unique<TcpPlcLink>(std::move(pCodec), settings.strHost, settings.nPort, settings.nTimeoutMs);
}

}  // namespace gw::comm
