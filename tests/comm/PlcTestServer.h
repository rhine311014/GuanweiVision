// 20261123 ZJH 用例里的假 PLC（TCP 服务端）：MC 3E 二进制、上位链路各一种
// 20261126 ZJH 加第二批：MC 3E ASCII、Modbus TCP（待确认 400、401）
// 切帧、结束码、错误回复照用户的 AlignSim（通信对位模拟）src/comm 的服务端写（用户 2026-11-23 同意，待确认 208）。
// 自己一个线程跑事件循环；寄存器表加锁，用例线程能随时读写。
// 能造的故障：回复拆成两半发（半包）、回复前加延迟（超时）、下一次回错误码、把连上的客户端踢掉、停止监听。
#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QPair>
#include <QThread>
#include <QVector>
#include <atomic>
#include <memory>
#include <mutex>

class QTcpServer;
class QTcpSocket;

namespace gw::test {

class PlcTestServer : public QObject {
    Q_OBJECT

public:
    enum class Kind { Mc, Kv, McAscii, Modbus };  // 20261123 ZJH 协议

    explicit PlcTestServer(Kind eKind);
    ~PlcTestServer() override;  // 20261123 ZJH 停线程

    // 20261123 ZJH 开始监听本机端口；nPort = 0 时随便挑一个空闲端口（port() 取）
    bool listen(quint16 nPort = 0);
    // 20261123 ZJH 停止监听并踢掉所有客户端（模拟 PLC 关机）
    void close();
    quint16 port() const { return m_nPort; }
    int clientCount() const { return m_nClients.load(); }

    // 20261123 ZJH 寄存器（D 区，65536 个字）
    quint16 word(int nAddress) const;
    void setWord(int nAddress, quint16 nValue);
    qint32 dword(int nAddress) const;  // 20261123 ZJH 两个字，低字在前
    void setDword(int nAddress, qint32 nValue);

    // 20261123 ZJH 故障
    void setSplitReplies(bool bSplit) { m_bSplit = bSplit; }  // 20261123 ZJH 回复拆两半，中间隔 20 ms
    void setReplyDelayMs(int nMs) { m_nDelayMs = nMs; }       // 20261123 ZJH 每个回复前等这么久
    void failNextRequest() { m_bFailNext = true; }            // 20261123 ZJH 下一个请求回错误码
    void kickClients();                                       // 20261123 ZJH 踢掉连上的客户端（不停监听）
    void setStickyGarbage(bool bOn) { m_bGarbage = bOn; }     // 20261123 ZJH 回复后面多跟几个垃圾字节（粘包）
    // 20261126 ZJH 只有前 n 个寄存器（像小 PLC）：超出的读写回地址超范围；只对 MC ASCII、Modbus 起作用
    void setRegisterLimit(int nLimit) { m_nLimit = nLimit; }

    // 20261123 ZJH 按顺序记下的每次写：(首地址, 字数)
    QList<QPair<int, int>> writeLog() const;
    void clearWriteLog();
    int requestCount() const { return m_nRequests.load(); }

private:
    void onNewConnection();                          // 20261123 ZJH 服务端线程里
    void onReadyRead(QTcpSocket* pSocket);           // 20261123 ZJH 服务端线程里
    QByteArray handleMc(const QByteArray& baFrame);  // 20261123 ZJH 处理一帧 MC 请求，返回回复
    QByteArray handleKv(const QByteArray& baFrame);  // 20261123 ZJH 处理一行上位链路请求，返回回复

    // 20261126 ZJH 第二批协议
    QByteArray handleMcAscii(const QByteArray& baFrame);  // 20261126 ZJH 处理一帧 MC ASCII 请求
    QByteArray handleModbus(const QByteArray& baFrame);   // 20261126 ZJH 处理一帧 Modbus TCP 请求
    void sendReply(QTcpSocket* pSocket, const QByteArray& baReply);

    const Kind m_eKind;                           // 20261123 ZJH 协议
    QThread m_thread;                             // 20261123 ZJH 服务端线程
    QObject* m_pContext = nullptr;                // 20261123 ZJH 住在服务端线程里，往那个线程派活用
    QTcpServer* m_pServer = nullptr;              // 20261123 ZJH 在服务端线程里建
    QHash<QTcpSocket*, QByteArray> m_mapBuffers;  // 20261123 ZJH 每个连接收到的字节（只在服务端线程里用）
    quint16 m_nPort = 0;                          // 20261123 ZJH 监听的端口
    mutable std::mutex m_mutex;                   // 20261123 ZJH 保护寄存器和写记录
    QVector<quint16> m_vecRegs;                   // 20261123 ZJH 寄存器
    QList<QPair<int, int>> m_listWrites;          // 20261123 ZJH 写记录
    std::atomic<bool> m_bSplit{false};            // 20261123 ZJH 拆两半
    std::atomic<int> m_nDelayMs{0};               // 20261123 ZJH 回复延迟
    std::atomic<bool> m_bFailNext{false};         // 20261123 ZJH 下一个请求回错
    std::atomic<bool> m_bGarbage{false};          // 20261123 ZJH 粘包
    std::atomic<int> m_nClients{0};               // 20261123 ZJH 连上的客户端数
    std::atomic<int> m_nRequests{0};              // 20261123 ZJH 收到的请求数
    std::atomic<int> m_nLimit{65536};             // 20261126 ZJH 有几个寄存器
};

}  // namespace gw::test
