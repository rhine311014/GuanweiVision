// 20261123 ZJH PLC 报文编解码（docs/05 第 2 节）：只管字节，不管连接，用例能逐字节核对
// 视觉是客户端：编请求（批量读、批量写一段字软元件），从收到的字节里切出一帧回复并解析。
// 半包：回复没收全时返回 Incomplete，调用方接着收；回复错（结束码不对、格式不认识）返回 Bad 并填中文原因。
#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <memory>

namespace gw::comm {

class IPlcCodec {
public:
    // 20261123 ZJH 解析一帧回复的结果
    enum class Parse {
        Incomplete,  // 20261123 ZJH 还没收全，接着收
        Done,        // 20261123 ZJH 切出一帧并解析成功；nLen 是这一帧的长度
        Bad,         // 20261123 ZJH 回复格式不对（流可能错位），strErr 是原因
        Rejected,    // 20261123 ZJH 回复是完整的一帧，但 PLC 说这次请求不行（结束码、E0 等）；nLen 是这一帧的长度
    };

    virtual ~IPlcCodec() = default;

    // 20261123 ZJH 界面和日志用的协议名
    virtual QString name() const = 0;
    // 20261123 ZJH 一次请求最多读、写几个字（超过由调用方拆成几次）
    virtual int maxWords() const = 0;
    // 20261129 ZJH 从 nAddress 起 nCount 个字在不在这个协议、软元件能读写的范围里；不在时 strErr 说清
    // （编请求前要先查：MC 首地址只有 3 字节，超了会被截断，写到别的地址上）
    virtual bool checkRange(int nAddress, int nCount, QString& strErr) const = 0;
    // 20261123 ZJH 批量读 nCount 个字，从 nAddress 起
    virtual QByteArray readRequest(int nAddress, int nCount) const = 0;
    // 20261123 ZJH 批量写，从 nAddress 起
    virtual QByteArray writeRequest(int nAddress, const QList<quint16>& listWords) const = 0;
    // 20261123 ZJH 解析回复：bRead 表示等的是读的回复，nCount 是读了几个字；读的数据放进 listOut
    virtual Parse parseReply(const QByteArray& baBuffer, bool bRead, int nCount, int& nLen, QList<quint16>& listOut,
                             QString& strErr) const = 0;
};

// 20261123 ZJH 三菱 MC 3E 帧二进制（QnA 兼容 3E 帧，批量读 0401、批量写 1401，字单位）
class McBinaryCodec : public IPlcCodec {
public:
    // 20261123 ZJH strDevice：D、W、R、ZR
    explicit McBinaryCodec(const QString& strDevice);

    QString name() const override { return QStringLiteral("三菱 MC 3E 二进制"); }
    int maxWords() const override { return 960; }  // 20261123 ZJH 手册：一次最多 960 点
    bool checkRange(int nAddress, int nCount, QString& strErr) const override;
    QByteArray readRequest(int nAddress, int nCount) const override;
    QByteArray writeRequest(int nAddress, const QList<quint16>& listWords) const override;
    Parse parseReply(const QByteArray& baBuffer, bool bRead, int nCount, int& nLen, QList<quint16>& listOut,
                     QString& strErr) const override;

    // 20261123 ZJH 软元件代码（D = 0xA8 等）；不认识的为 0
    static quint8 deviceCode(const QString& strDevice);

private:
    QByteArray header(quint16 nCommand, int nAddress, int nCount, int nDataBytes) const;  // 20261123 ZJH 请求头

    quint8 m_nDeviceCode = 0xA8;  // 20261123 ZJH 软元件代码
    QString m_strDevice;          // 20261129 ZJH 软元件名（报错用）
};

// 20261123 ZJH 基恩士上位链路（以太网，RDS / WRS 连续读写，.U 无符号 16 位）
class KvLinkCodec : public IPlcCodec {
public:
    // 20261123 ZJH strDevice：DM、EM、FM、ZF、W
    explicit KvLinkCodec(const QString& strDevice);

    QString name() const override { return QStringLiteral("基恩士上位链路"); }
    int maxWords() const override { return 1000; }  // 20261123 ZJH 手册：RDS / WRS 一次最多 1000 个
    bool checkRange(int nAddress, int nCount, QString& strErr) const override;
    QByteArray readRequest(int nAddress, int nCount) const override;
    QByteArray writeRequest(int nAddress, const QList<quint16>& listWords) const override;
    Parse parseReply(const QByteArray& baBuffer, bool bRead, int nCount, int& nLen, QList<quint16>& listOut,
                     QString& strErr) const override;

private:
    QString m_strDevice;  // 20261123 ZJH 软元件前缀
};

// 20261126 ZJH 三菱 MC 3E 帧 ASCII（第二批协议，待确认 B1）：和二进制同一套指令（批量读 0401、批量写 1401，字单位），
// 每个字节写成两个十六进制字符；软元件写成两个字符（D*、W*、R*、ZR），地址 6 位：D、R 十进制，W、ZR 十六进制
class McAsciiCodec : public IPlcCodec {
public:
    // 20261126 ZJH strDevice：D、W、R、ZR
    explicit McAsciiCodec(const QString& strDevice);

    QString name() const override { return QStringLiteral("三菱 MC 3E ASCII"); }
    // 20261203 ZJH 一次最多 480 点：Q / L / iQ-R 的 ASCII 字单位是 960，FX5（iQ-F）的 SLMP ASCII 只有 480；
    // 取小的，哪种都不会被 PLC 拒（握手区一共几十个字，多拆一次的代价碰不上）
    int maxWords() const override { return 480; }
    QByteArray readRequest(int nAddress, int nCount) const override;
    QByteArray writeRequest(int nAddress, const QList<quint16>& listWords) const override;
    Parse parseReply(const QByteArray& baBuffer, bool bRead, int nCount, int& nLen, QList<quint16>& listOut,
                     QString& strErr) const override;

    // 20261126 ZJH 首地址 6 位：十进制最大 999999，十六进制最大 FFFFFF
    bool checkRange(int nAddress, int nCount, QString& strErr) const override;

    // 20261126 ZJH 认不认得这个软元件（D/W/R/ZR，不分大小写）
    static bool knowsDevice(const QString& strDevice);

private:
    QByteArray header(const char* pCommand, int nAddress, int nCount, int nDataChars) const;  // 20261126 ZJH 请求头

    QString m_strDevice;  // 20261126 ZJH 软元件，大写
};

// 20261126 ZJH Modbus TCP（第二批协议，待确认 B2）：读保持寄存器 03、写多个寄存器 16；
// 地址是协议地址（从 0 起，手册写 4xxxx 的减 40001）；寄存器高字节在前（Modbus 规定），32 位数仍是低字在前（全局约定）
// 每次请求带一个事务号，回复的事务号、站号、功能码对不上算错（流可能错位）
class ModbusTcpCodec : public IPlcCodec {
public:
    // 20261126 ZJH nUnitId：站号（单元标识），0 ~ 255
    explicit ModbusTcpCodec(int nUnitId);

    QString name() const override { return QStringLiteral("Modbus TCP"); }
    int maxWords() const override { return 123; }  // 20261126 ZJH 规范：读最多 125、写最多 123，取小的
    QByteArray readRequest(int nAddress, int nCount) const override;
    QByteArray writeRequest(int nAddress, const QList<quint16>& listWords) const override;
    Parse parseReply(const QByteArray& baBuffer, bool bRead, int nCount, int& nLen, QList<quint16>& listOut,
                     QString& strErr) const override;
    // 20261126 ZJH 地址 16 位：0 ~ 65535，一段不能跨过 65535
    bool checkRange(int nAddress, int nCount, QString& strErr) const override;

private:
    QByteArray frame(const QByteArray& baPdu) const;  // 20261126 ZJH MBAP 头 + PDU；事务号加 1

    // 20261126 ZJH 下面几个 mutable：请求、回复一问一答，只在通讯线程里用
    quint8 m_nUnitId = 1;                // 20261126 ZJH 站号
    mutable quint16 m_nTransaction = 0;  // 20261126 ZJH 上一个请求的事务号
    mutable int m_nLastAddress = 0;      // 20261126 ZJH 上一个请求的首地址（写的回复要回显）
    mutable int m_nLastCount = 0;        // 20261126 ZJH 上一个请求的个数
};

// 20261123 ZJH 按协议名和软元件建编解码；不认识的返回空并填原因
// 20261126 ZJH nUnitId 只有 Modbus TCP 用
std::unique_ptr<IPlcCodec> makeCodec(const QString& strKind, const QString& strDevice, QString& strErr,
                                     int nUnitId = 1);

}  // namespace gw::comm
