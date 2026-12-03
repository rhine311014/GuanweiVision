// 20261123 ZJH 用例里的假 PLC 实现（切帧和回复照 AlignSim 的 McBinaryProtocol、KeyenceLinkProtocol）
#include "PlcTestServer.h"

#include <QHash>
#include <QHostAddress>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <algorithm>

namespace gw::test {

namespace {

constexpr int s_nRegs = 65536;  // 20261123 ZJH D0 ~ D65535

// 20261123 ZJH 小端读 16 位
quint16 readU16(const QByteArray& ba, int nPos) {
    return static_cast<quint16>(static_cast<quint8>(ba[nPos]) | (static_cast<quint8>(ba[nPos + 1]) << 8));
}

// 20261123 ZJH 小端追加 16 位
void appendU16(QByteArray& ba, quint16 nValue) {
    ba.append(static_cast<char>(nValue & 0xFF));
    ba.append(static_cast<char>(nValue >> 8));
}

// 20261123 ZJH MC 回复：D0 00 + 原样回传路由 + 长度 + 结束码 + 数据
QByteArray mcAnswer(const QByteArray& baReq, quint16 nEndCode, const QByteArray& baData) {
    QByteArray ba;
    ba.append('\xD0');
    ba.append('\x00');
    ba.append(baReq.mid(2, 5));
    appendU16(ba, static_cast<quint16>(2 + baData.size()));
    appendU16(ba, nEndCode);
    ba.append(baData);
    return ba;
}

// 20261126 ZJH 定长大写十六进制
QByteArray hexText(int nValue, int nWidth) {
    return QByteArray::number(nValue, 16).toUpper().rightJustified(nWidth, '0');
}

// 20261126 ZJH MC ASCII 回复：D000 + 路由 + 长度 + 结束码 + 数据（出错时数据是错误信息）
QByteArray mcAsciiAnswer(int nEndCode, const QByteArray& baData) {
    return "D00000FF03FF00" + hexText(4 + static_cast<int>(baData.size()), 4) + hexText(nEndCode, 4) + baData;
}

// 20261126 ZJH 大端读、追加 16 位
quint16 readU16Be(const QByteArray& ba, int nPos) {
    return static_cast<quint16>((static_cast<quint8>(ba[nPos]) << 8) | static_cast<quint8>(ba[nPos + 1]));
}
void appendU16Be(QByteArray& ba, quint16 nValue) {
    ba.append(static_cast<char>(nValue >> 8));
    ba.append(static_cast<char>(nValue & 0xFF));
}

// 20261126 ZJH Modbus 回复：原样回传事务号、站号，协议号 0，长度按 PDU
QByteArray modbusAnswer(const QByteArray& baReq, const QByteArray& baPdu) {
    QByteArray ba = baReq.left(2);
    appendU16Be(ba, 0);
    appendU16Be(ba, static_cast<quint16>(1 + baPdu.size()));
    ba.append(baReq[6]);
    ba.append(baPdu);
    return ba;
}

// 20261126 ZJH Modbus 异常回复
QByteArray modbusException(const QByteArray& baReq, quint8 nCode) {
    QByteArray baPdu;
    baPdu.append(static_cast<char>(static_cast<quint8>(baReq[7]) | 0x80));
    baPdu.append(static_cast<char>(nCode));
    return modbusAnswer(baReq, baPdu);
}

}  // namespace

PlcTestServer::PlcTestServer(Kind eKind) : m_eKind(eKind), m_vecRegs(s_nRegs, 0) {
    m_pContext = new QObject();  // 20261123 ZJH 服务端线程里的对象都挂在它下面
    m_pContext->moveToThread(&m_thread);
    QObject::connect(&m_thread, &QThread::finished, m_pContext, &QObject::deleteLater);
    m_thread.start();  // 20261123 ZJH 服务端线程跑自己的事件循环
}

PlcTestServer::~PlcTestServer() {
    close();
    // 20261123 ZJH 服务端对象在它自己的线程里删
    QMetaObject::invokeMethod(
        m_pContext,
        [this] {
            delete m_pServer;
            m_pServer = nullptr;
        },
        Qt::BlockingQueuedConnection);
    m_thread.quit();
    m_thread.wait(3000);
}

// 20261123 ZJH 在服务端线程里建 QTcpServer 并监听
bool PlcTestServer::listen(quint16 nPort) {
    bool bOk = false;
    QMetaObject::invokeMethod(
        m_pContext,
        [this, nPort, &bOk] {
            // 20261123 ZJH 第一次：建服务端
            if (!m_pServer) {
                m_pServer = new QTcpServer(m_pContext);
                QObject::connect(m_pServer, &QTcpServer::newConnection, m_pServer, [this] { onNewConnection(); });
            }
            bOk = m_pServer->listen(QHostAddress::LocalHost, nPort);
            m_nPort = m_pServer->serverPort();
        },
        Qt::BlockingQueuedConnection);
    return bOk;
}

// 20261123 ZJH 停止监听并踢掉客户端
void PlcTestServer::close() {
    // 20261123 ZJH 线程已停
    if (!m_thread.isRunning()) {
        return;
    }
    QMetaObject::invokeMethod(
        m_pContext,
        [this] {
            // 20261123 ZJH 没建过
            if (!m_pServer) {
                return;
            }
            m_pServer->close();
            for (QTcpSocket* pSocket : m_pServer->findChildren<QTcpSocket*>()) {
                pSocket->abort();
            }
        },
        Qt::BlockingQueuedConnection);
    kickClients();
}

// 20261123 ZJH 踢掉客户端
void PlcTestServer::kickClients() {
    QMetaObject::invokeMethod(
        m_pContext,
        [this] {
            const QList<QTcpSocket*> listSockets = m_mapBuffers.keys();
            for (QTcpSocket* pSocket : listSockets) {
                pSocket->abort();
            }
        },
        Qt::BlockingQueuedConnection);
}

// 20261123 ZJH 新客户端
void PlcTestServer::onNewConnection() {
    while (QTcpSocket* pSocket = m_pServer->nextPendingConnection()) {
        m_mapBuffers.insert(pSocket, {});
        ++m_nClients;
        QObject::connect(pSocket, &QTcpSocket::readyRead, pSocket, [this, pSocket] { onReadyRead(pSocket); });
        QObject::connect(pSocket, &QTcpSocket::disconnected, pSocket, [this, pSocket] {
            m_mapBuffers.remove(pSocket);
            --m_nClients;
            pSocket->deleteLater();
        });
    }
}

// 20261123 ZJH 收到数据：切帧、处理、回复
void PlcTestServer::onReadyRead(QTcpSocket* pSocket) {
    QByteArray& baBuf = m_mapBuffers[pSocket];
    baBuf.append(pSocket->readAll());
    // 20261123 ZJH 切出所有完整的帧
    while (true) {
        QByteArray baFrame;  // 20261123 ZJH 切出的一帧
        if (m_eKind == Kind::Mc) {
            // 20261123 ZJH 副头不对：丢 1 字节重新同步
            if (baBuf.size() >= 2 && (static_cast<quint8>(baBuf[0]) != 0x50 || baBuf[1] != 0)) {
                baBuf.remove(0, 1);
                continue;
            }
            // 20261123 ZJH 头没收全
            if (baBuf.size() < 9) {
                return;
            }
            const int nLen = 9 + readU16(baBuf, 7);  // 20261123 ZJH 整帧长度
            // 20261123 ZJH 数据没收全
            if (baBuf.size() < nLen) {
                return;
            }
            baFrame = baBuf.left(nLen);
            baBuf.remove(0, nLen);
        } else if (m_eKind == Kind::McAscii) {
            // 20261126 ZJH 副头不是 5000：丢 1 字节重新同步
            if (baBuf.size() >= 4 && !baBuf.startsWith("5000")) {
                baBuf.remove(0, 1);
                continue;
            }
            // 20261126 ZJH 头没收全（到长度字段）
            if (baBuf.size() < 18) {
                return;
            }
            bool bOk = false;
            const int nLen = 18 + baBuf.mid(14, 4).toInt(&bOk, 16);  // 20261126 ZJH 整帧长度
            // 20261126 ZJH 长度不是十六进制：丢 1 字节重新同步
            if (!bOk) {
                baBuf.remove(0, 1);
                continue;
            }
            if (baBuf.size() < nLen) {
                return;
            }
            baFrame = baBuf.left(nLen);
            baBuf.remove(0, nLen);
        } else if (m_eKind == Kind::Modbus) {
            // 20261126 ZJH MBAP 头没收全
            if (baBuf.size() < 6) {
                return;
            }
            const int nLen = 6 + readU16Be(baBuf, 4);  // 20261126 ZJH 整帧长度
            if (baBuf.size() < nLen) {
                return;
            }
            baFrame = baBuf.left(nLen);
            baBuf.remove(0, nLen);
        } else {
            const int nCr = static_cast<int>(baBuf.indexOf('\r'));
            // 20261123 ZJH 一行没收全
            if (nCr < 0) {
                return;
            }
            baFrame = baBuf.left(nCr + 1);
            baBuf.remove(0, nCr + 1);
        }
        ++m_nRequests;
        QByteArray baReply;  // 20261126 ZJH 按协议处理
        switch (m_eKind) {
            case Kind::Mc:
                baReply = handleMc(baFrame);
                break;
            case Kind::Kv:
                baReply = handleKv(baFrame);
                break;
            case Kind::McAscii:
                baReply = handleMcAscii(baFrame);
                break;
            case Kind::Modbus:
                baReply = handleModbus(baFrame);
                break;
        }
        sendReply(pSocket, baReply);
    }
}

// 20261123 ZJH 发回复：可延迟、可拆两半、可加垃圾
void PlcTestServer::sendReply(QTcpSocket* pSocket, const QByteArray& baReply) {
    const QByteArray baSend = m_bGarbage ? baReply + QByteArray("\x55\xAA\x55", 3) : baReply;
    QPointer<QTcpSocket> pGuard(pSocket);  // 20261123 ZJH 延迟期间客户端可能断开
    auto fnSend = [this, pGuard, baSend] {
        // 20261123 ZJH 客户端已断
        if (!pGuard) {
            return;
        }
        // 20261123 ZJH 半包：先发一半，20 ms 后发剩下的
        if (m_bSplit && baSend.size() > 1) {
            const int nHalf = static_cast<int>(baSend.size()) / 2;
            pGuard->write(baSend.left(nHalf));
            pGuard->flush();
            QTimer::singleShot(20, pGuard, [pGuard, baSend, nHalf] {
                if (pGuard) {
                    pGuard->write(baSend.mid(nHalf));
                }
            });
            return;
        }
        pGuard->write(baSend);
    };
    // 20261123 ZJH 要延迟
    if (m_nDelayMs > 0) {
        QTimer::singleShot(m_nDelayMs.load(), pSocket, fnSend);
    } else {
        fnSend();
    }
}

// 20261123 ZJH MC 3E 二进制：批量读 0401、批量写 1401（字单位），只认 D
QByteArray PlcTestServer::handleMc(const QByteArray& baFrame) {
    // 20261123 ZJH 帧太短
    if (baFrame.size() < 21) {
        return mcAnswer(baFrame.leftJustified(21, '\0'), 0xC061, baFrame.mid(2, 5) + QByteArray(4, '\0'));
    }
    // 20261123 ZJH 造的故障：回地址超范围
    if (m_bFailNext.exchange(false)) {
        return mcAnswer(baFrame, 0xC056, baFrame.mid(2, 5) + baFrame.mid(11, 4));
    }
    const quint16 nCmd = readU16(baFrame, 11);  // 20261123 ZJH 指令
    const int nAddr = static_cast<quint8>(baFrame[15]) | (static_cast<quint8>(baFrame[16]) << 8) |
                      (static_cast<quint8>(baFrame[17]) << 16);  // 20261123 ZJH 首地址
    const quint8 nDevice = static_cast<quint8>(baFrame[18]);     // 20261123 ZJH 软元件
    const int nPoints = readU16(baFrame, 19);                    // 20261123 ZJH 点数
    // 20261123 ZJH 只认 D、字单位的批量读写
    if ((nCmd != 0x0401 && nCmd != 0x1401) || readU16(baFrame, 13) != 0 || nDevice != 0xA8) {
        return mcAnswer(baFrame, 0xC059, baFrame.mid(2, 5) + baFrame.mid(11, 4));
    }
    // 20261123 ZJH 点数、地址超范围
    if (nPoints <= 0 || nPoints > 960 || nAddr + nPoints > s_nRegs) {
        return mcAnswer(baFrame, 0xC056, baFrame.mid(2, 5) + baFrame.mid(11, 4));
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    // 20261123 ZJH 读
    if (nCmd == 0x0401) {
        QByteArray baData;
        for (int i = 0; i < nPoints; ++i) {
            appendU16(baData, m_vecRegs[nAddr + i]);
        }
        return mcAnswer(baFrame, 0, baData);
    }
    // 20261123 ZJH 写：数据长度要对
    if (baFrame.size() != 21 + nPoints * 2) {
        return mcAnswer(baFrame, 0xC061, baFrame.mid(2, 5) + baFrame.mid(11, 4));
    }
    for (int i = 0; i < nPoints; ++i) {
        m_vecRegs[nAddr + i] = readU16(baFrame, 21 + 2 * i);
    }
    m_listWrites.append({nAddr, nPoints});
    return mcAnswer(baFrame, 0, {});
}

// 20261123 ZJH 上位链路：RDS / WRS，DM 或 D，.U
QByteArray PlcTestServer::handleKv(const QByteArray& baFrame) {
    const QList<QByteArray> listTokens = baFrame.trimmed().simplified().split(' ');
    const QByteArray baCmd = listTokens.value(0).toUpper();
    // 20261123 ZJH 造的故障
    if (m_bFailNext.exchange(false)) {
        return "E0\r\n";
    }
    // 20261123 ZJH 只认 RDS / WRS
    if ((baCmd != "RDS" && baCmd != "WRS") || listTokens.size() < 3) {
        return "E1\r\n";
    }
    QByteArray baDev = listTokens[1].toUpper();
    // 20261123 ZJH 只认 .U 或不带后缀
    if (baDev.endsWith(".U")) {
        baDev.chop(2);
    }
    // 20261123 ZJH 只认 DM
    if (!baDev.startsWith("DM")) {
        return "E0\r\n";
    }
    bool bOk = false;
    const int nAddr = baDev.mid(2).toInt(&bOk);
    const int nCount = listTokens[2].toInt(&bOk) * (bOk ? 1 : 0);
    // 20261123 ZJH 地址、个数不对
    if (nCount <= 0 || nCount > 1000 || nAddr < 0 || nAddr + nCount > s_nRegs) {
        return "E0\r\n";
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    // 20261123 ZJH 读
    if (baCmd == "RDS") {
        QByteArray baAns;
        for (int i = 0; i < nCount; ++i) {
            baAns += (i ? " " : "") + QByteArray::number(m_vecRegs[nAddr + i]).rightJustified(5, '0');
        }
        return baAns + "\r\n";
    }
    // 20261123 ZJH 写：个数要对
    if (listTokens.size() != 3 + nCount) {
        return "E1\r\n";
    }
    for (int i = 0; i < nCount; ++i) {
        m_vecRegs[nAddr + i] = static_cast<quint16>(listTokens[3 + i].toUInt());
    }
    m_listWrites.append({nAddr, nCount});
    return "OK\r\n";
}

// 20261126 ZJH MC 3E ASCII：批量读 0401、批量写 1401（字单位），只认 D*，地址十进制 6 位
QByteArray PlcTestServer::handleMcAscii(const QByteArray& baFrame) {
    // 20261126 ZJH 帧太短（到点数为止 42 个字符）
    if (baFrame.size() < 42) {
        return mcAsciiAnswer(0xC061, "00FF03FF0000000000");
    }
    const QByteArray baInfo = "00FF03FF00" + baFrame.mid(22, 8);  // 20261126 ZJH 出错时回的信息：路由 + 指令 + 子指令
    // 20261126 ZJH 造的故障
    if (m_bFailNext.exchange(false)) {
        return mcAsciiAnswer(0xC056, baInfo);
    }
    const QByteArray baCmd = baFrame.mid(22, 4);  // 20261126 ZJH 指令
    bool bAddrOk = false;
    bool bPointsOk = false;
    const int nAddr = baFrame.mid(32, 6).toInt(&bAddrOk, 10);      // 20261126 ZJH 首地址
    const int nPoints = baFrame.mid(38, 4).toInt(&bPointsOk, 16);  // 20261126 ZJH 点数
    // 20261126 ZJH 只认 D*、字单位的批量读写
    if ((baCmd != "0401" && baCmd != "1401") || baFrame.mid(26, 4) != "0000" || baFrame.mid(30, 2) != "D*" ||
        !bAddrOk || !bPointsOk) {
        return mcAsciiAnswer(0xC059, baInfo);
    }
    // 20261126 ZJH 点数、地址超范围
    if (nPoints <= 0 || nPoints > 960 || nAddr + nPoints > std::min(s_nRegs, m_nLimit.load())) {
        return mcAsciiAnswer(0xC056, baInfo);
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    // 20261126 ZJH 读
    if (baCmd == "0401") {
        QByteArray baData;
        for (int i = 0; i < nPoints; ++i) {
            baData += hexText(m_vecRegs[nAddr + i], 4);
        }
        return mcAsciiAnswer(0, baData);
    }
    // 20261126 ZJH 写：数据长度要对
    if (baFrame.size() != 42 + nPoints * 4) {
        return mcAsciiAnswer(0xC061, baInfo);
    }
    for (int i = 0; i < nPoints; ++i) {
        m_vecRegs[nAddr + i] = static_cast<quint16>(baFrame.mid(42 + 4 * i, 4).toUInt(nullptr, 16));
    }
    m_listWrites.append({nAddr, nPoints});
    return mcAsciiAnswer(0, {});
}

// 20261126 ZJH Modbus TCP：读保持寄存器 03、写多个寄存器 16
QByteArray PlcTestServer::handleModbus(const QByteArray& baFrame) {
    // 20261126 ZJH 帧太短（MBAP + 功能码 + 地址 + 个数）
    if (baFrame.size() < 12) {
        return baFrame.size() >= 8 ? modbusException(baFrame, 0x03) : QByteArray();
    }
    // 20261126 ZJH 造的故障：地址超范围
    if (m_bFailNext.exchange(false)) {
        return modbusException(baFrame, 0x02);
    }
    const quint8 nFunction = static_cast<quint8>(baFrame[7]);  // 20261126 ZJH 功能码
    const int nAddr = readU16Be(baFrame, 8);                   // 20261126 ZJH 首地址
    const int nCount = readU16Be(baFrame, 10);                 // 20261126 ZJH 个数
    // 20261126 ZJH 只认 03、16
    if (nFunction != 0x03 && nFunction != 0x10) {
        return modbusException(baFrame, 0x01);
    }
    // 20261126 ZJH 个数超规范
    if (nCount < 1 || nCount > (nFunction == 0x03 ? 125 : 123)) {
        return modbusException(baFrame, 0x03);
    }
    // 20261126 ZJH 地址超范围
    if (nAddr + nCount > std::min(s_nRegs, m_nLimit.load())) {
        return modbusException(baFrame, 0x02);
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    // 20261126 ZJH 读
    if (nFunction == 0x03) {
        QByteArray baPdu;
        baPdu.append('\x03');
        baPdu.append(static_cast<char>(nCount * 2));
        for (int i = 0; i < nCount; ++i) {
            appendU16Be(baPdu, m_vecRegs[nAddr + i]);
        }
        return modbusAnswer(baFrame, baPdu);
    }
    // 20261126 ZJH 写：字节数、帧长要对
    if (baFrame.size() != 13 + nCount * 2 || static_cast<quint8>(baFrame[12]) != nCount * 2) {
        return modbusException(baFrame, 0x03);
    }
    for (int i = 0; i < nCount; ++i) {
        m_vecRegs[nAddr + i] = readU16Be(baFrame, 13 + 2 * i);
    }
    m_listWrites.append({nAddr, nCount});
    return modbusAnswer(baFrame, baFrame.mid(7, 5));  // 20261126 ZJH 回显功能码、首地址、个数
}

// ================================================================ 寄存器

quint16 PlcTestServer::word(int nAddress) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_vecRegs.value(nAddress);
}

void PlcTestServer::setWord(int nAddress, quint16 nValue) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_vecRegs[nAddress] = nValue;
}

qint32 PlcTestServer::dword(int nAddress) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return static_cast<qint32>(static_cast<quint32>(m_vecRegs.value(nAddress)) |
                               (static_cast<quint32>(m_vecRegs.value(nAddress + 1)) << 16));
}

void PlcTestServer::setDword(int nAddress, qint32 nValue) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_vecRegs[nAddress] = static_cast<quint16>(static_cast<quint32>(nValue) & 0xFFFF);
    m_vecRegs[nAddress + 1] = static_cast<quint16>(static_cast<quint32>(nValue) >> 16);
}

QList<QPair<int, int>> PlcTestServer::writeLog() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_listWrites;
}

void PlcTestServer::clearWriteLog() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_listWrites.clear();
}

}  // namespace gw::test
