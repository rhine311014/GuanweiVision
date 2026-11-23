// 20261123 ZJH PLC 连接（docs/05 第 2 节）：同步读写一段字，每次都有超时；只在通讯线程里用（不加锁）
// TcpPlcLink：以太网 TCP 客户端，按编解码收发；超时、断开、回复格式错都关掉连接并返回 false（由调用方重连）；
//   PLC 拒了某次请求（结束码、E0 等，一帧是完整的）只这一次返回 false，连接照用（isOpen 仍为 true）。
//   用 Winsock 加 select 超时，不用 QTcpSocket 的 waitFor*（Qt 文档说那几个在 Windows 上可能随机失败）。
// FakePlcLink：进程内的假 PLC（gw::FakePlc），用例和没接 PLC 时用。
#pragma once

#include <QList>
#include <QString>
#include <memory>

#include "gw/comm/PlcCodec.h"
#include "gw/core/PlcSettings.h"

namespace gw::comm {

class IPlcLink {
public:
    virtual ~IPlcLink() = default;

    virtual bool open(QString& strErr) = 0;  // 20261123 ZJH 连上；最多等读写超时
    virtual void close() = 0;                // 20261123 ZJH 断开
    virtual bool isOpen() const = 0;
    // 20261123 ZJH 从 nAddress 起读 nCount 个字；超过一次的上限自动拆开
    virtual bool readWords(int nAddress, int nCount, QList<quint16>& listOut, QString& strErr) = 0;
    // 20261123 ZJH 从 nAddress 起写；超过一次的上限自动拆开
    virtual bool writeWords(int nAddress, const QList<quint16>& listWords, QString& strErr) = 0;
    // 20261123 ZJH 日志和界面用，例如“三菱 MC 3E 二进制 192.168.0.10:7110”
    virtual QString describe() const = 0;
};

// 20261123 ZJH 以太网 TCP 客户端
class TcpPlcLink : public IPlcLink {
public:
    TcpPlcLink(std::unique_ptr<IPlcCodec> pCodec, const QString& strHost, int nPort, int nTimeoutMs);
    ~TcpPlcLink() override;  // 20261123 ZJH 关连接

    bool open(QString& strErr) override;
    void close() override;
    bool isOpen() const override;
    bool readWords(int nAddress, int nCount, QList<quint16>& listOut, QString& strErr) override;
    bool writeWords(int nAddress, const QList<quint16>& listWords, QString& strErr) override;
    QString describe() const override;

private:
    // 20261123 ZJH 发一个请求、收一帧回复；失败关连接
    bool exchange(const QByteArray& baRequest, bool bRead, int nCount, QList<quint16>& listOut, QString& strErr);

    std::unique_ptr<IPlcCodec> m_pCodec;  // 20261123 ZJH 编解码
    QString m_strHost;                    // 20261123 ZJH PLC 的 IP
    int m_nPort = 0;                      // 20261123 ZJH 端口
    int m_nTimeoutMs = 500;               // 20261123 ZJH 连接、每次读写的超时
    quintptr m_nSocket = ~quintptr(0);    // 20261123 ZJH Winsock 套接字；全 1 表示没连
};

// 20261123 ZJH 进程内假 PLC：字存成有符号 16 位（结果码等负数在寄存器表里直接显示负数）
class FakePlcLink : public IPlcLink {
public:
    bool open(QString& strErr) override;
    void close() override { m_bOpen = false; }
    bool isOpen() const override;
    bool readWords(int nAddress, int nCount, QList<quint16>& listOut, QString& strErr) override;
    bool writeWords(int nAddress, const QList<quint16>& listWords, QString& strErr) override;
    QString describe() const override { return QStringLiteral("进程内假 PLC"); }

private:
    bool m_bOpen = false;  // 20261123 ZJH 调过 open 且当时在线
};

// 20261123 ZJH 按设置建连接（不连）；none 或设置不全（没填 IP、端口）返回空并填原因
std::unique_ptr<IPlcLink> makePlcLink(const PlcSettings& settings, QString& strErr);

}  // namespace gw::comm
