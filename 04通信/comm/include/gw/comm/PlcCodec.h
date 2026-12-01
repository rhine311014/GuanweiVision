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

// 20261123 ZJH 按协议名和软元件建编解码；不认识的返回空并填原因
std::unique_ptr<IPlcCodec> makeCodec(const QString& strKind, const QString& strDevice, QString& strErr);

}  // namespace gw::comm
