// 20261123 ZJH PLC 报文编解码实现
// MC 3E 二进制的帧格式照三菱《MELSEC 通信协议参考手册》3E 帧；上位链路照基恩士《KV 上位链路通信》手册
#include "gw/comm/PlcCodec.h"

#include <QStringList>
#include <algorithm>

#include "gw/core/PlcSettings.h"

namespace gw::comm {

namespace {

constexpr int s_nMcHeaderLen = 9;         // 20261123 ZJH 回复里数据长度字段之前（含）的固定头：副头 2 + 路由 5 + 长度 2
constexpr quint16 s_nMcCmdRead = 0x0401;  // 20261123 ZJH 批量读
constexpr quint16 s_nMcCmdWrite = 0x1401;  // 20261123 ZJH 批量写
constexpr quint16 s_nMcTimer = 0x0004;     // 20261123 ZJH 监视定时器，单位 250 ms：PLC 内部最多等 1 秒
constexpr int s_nKvMaxLine = 8192;         // 20261123 ZJH 上位链路一行回复的最大长度，超了当错

// 20261123 ZJH 小端追加 16 位
void appendU16(QByteArray& ba, quint16 nValue) {
    ba.append(static_cast<char>(nValue & 0xFF));
    ba.append(static_cast<char>(nValue >> 8));
}

// 20261123 ZJH 小端读 16 位
quint16 readU16(const QByteArray& ba, int nPos) {
    return static_cast<quint16>(static_cast<quint8>(ba[nPos]) | (static_cast<quint8>(ba[nPos + 1]) << 8));
}

// 20261123 ZJH MC 结束码的中文说明（常见几个，其余只给码）
QString mcEndCodeText(quint16 nCode) {
    // 20261123 ZJH 按手册常见的结束码
    switch (nCode) {
        case 0xC050:
            return QStringLiteral("PLC 设成了 ASCII 通信，要改成二进制");
        case 0xC051:
        case 0xC052:
        case 0xC053:
        case 0xC054:
            return QStringLiteral("一次读写的点数超范围");
        case 0xC056:
            return QStringLiteral("地址超出软元件范围");
        case 0xC058:
        case 0xC061:
            return QStringLiteral("请求长度不对");
        case 0xC059:
            return QStringLiteral("PLC 不支持这条指令");
        case 0xC05B:
            return QStringLiteral("软元件不能这样读写");
        default:
            return QStringLiteral("PLC 回了错误");
    }
}

// 20261129 ZJH 地址范围检查（两种协议共用）；fnName 把地址写成报错里的样子（W 十六进制）
template <typename Fn>
bool checkAddressRange(const QString& strProtocol, int nMax, int nAddress, int nCount, const Fn& fnName,
                       QString& strErr) {
    if (nAddress < 0 || nCount < 0) {
        strErr = QStringLiteral("%1 读写的地址 %2、字数 %3 不对").arg(strProtocol).arg(nAddress).arg(nCount);
        return false;
    }
    const qint64 nLast = static_cast<qint64>(nAddress) + std::max(nCount, 1) - 1;  // 20261129 ZJH 最后一个字
    if (nLast > nMax) {
        strErr = QStringLiteral("%1 到 %2 超出 %3 能读写的范围（最大 %4）")
                     .arg(fnName(nAddress), fnName(nLast), strProtocol, fnName(nMax));
        return false;
    }
    return true;
}

}  // namespace

// ================================================================ MC 3E 二进制

McBinaryCodec::McBinaryCodec(const QString& strDevice)
    : m_nDeviceCode(deviceCode(strDevice)), m_strDevice(strDevice.toUpper()) {}

// 20261129 ZJH 首地址 3 字节：最大 16777215
bool McBinaryCodec::checkRange(int nAddress, int nCount, QString& strErr) const {
    const auto fnName = [this](qint64 nAddr) { return m_strDevice + QString::number(nAddr); };
    return checkAddressRange(name(), plc_kind::maxAddress(QStringLiteral("mc3e"), m_strDevice), nAddress, nCount,
                             fnName, strErr);
}

// 20261123 ZJH 软元件代码（手册“软元件代码一览”，二进制）
quint8 McBinaryCodec::deviceCode(const QString& strDevice) {
    const QString strUpper = strDevice.toUpper();  // 20261123 ZJH 不分大小写
    // 20261123 ZJH 认得的几个字软元件
    if (strUpper == QStringLiteral("D")) {
        return 0xA8;
    }
    if (strUpper == QStringLiteral("W")) {
        return 0xB4;
    }
    if (strUpper == QStringLiteral("R")) {
        return 0xAF;
    }
    if (strUpper == QStringLiteral("ZR")) {
        return 0xB0;
    }
    return 0;  // 20261123 ZJH 不认识
}

// 20261123 ZJH 请求头：副头、路由、长度、定时器、指令、子指令、首地址、软元件、点数
QByteArray McBinaryCodec::header(quint16 nCommand, int nAddress, int nCount, int nDataBytes) const {
    QByteArray ba;
    ba.append('\x50');  // 20261123 ZJH 副头 50 00：3E 帧请求
    ba.append('\x00');
    ba.append('\x00');                                     // 20261123 ZJH 网络号 0：本站
    ba.append('\xFF');                                     // 20261123 ZJH PC 号 FF：本站
    appendU16(ba, 0x03FF);                                 // 20261123 ZJH 请求目标模块 I/O 号 03FF：CPU
    ba.append('\x00');                                     // 20261123 ZJH 请求目标模块站号 0
    appendU16(ba, static_cast<quint16>(12 + nDataBytes));  // 20261123 ZJH 数据长度：定时器起到帧尾
    appendU16(ba, s_nMcTimer);                             // 20261123 ZJH 监视定时器
    appendU16(ba, nCommand);                               // 20261123 ZJH 指令
    appendU16(ba, 0x0000);                                 // 20261123 ZJH 子指令 0000：字单位
    ba.append(static_cast<char>(nAddress & 0xFF));         // 20261123 ZJH 首地址 3 字节，低字节在前
    ba.append(static_cast<char>((nAddress >> 8) & 0xFF));
    ba.append(static_cast<char>((nAddress >> 16) & 0xFF));
    ba.append(static_cast<char>(m_nDeviceCode));  // 20261123 ZJH 软元件代码
    appendU16(ba, static_cast<quint16>(nCount));  // 20261123 ZJH 点数
    return ba;                                    // 20261123 ZJH 21 字节
}

// 20261123 ZJH 批量读
QByteArray McBinaryCodec::readRequest(int nAddress, int nCount) const {
    return header(s_nMcCmdRead, nAddress, nCount, 0);
}

// 20261123 ZJH 批量写：头后面跟每个字，低字节在前
QByteArray McBinaryCodec::writeRequest(int nAddress, const QList<quint16>& listWords) const {
    QByteArray ba =
        header(s_nMcCmdWrite, nAddress, static_cast<int>(listWords.size()), static_cast<int>(listWords.size()) * 2);
    for (quint16 nWord : listWords) {
        appendU16(ba, nWord);
    }
    return ba;
}

// 20261123 ZJH 解析回复：D0 00 + 路由 5 + 长度 2 + 结束码 2 + 数据
IPlcCodec::Parse McBinaryCodec::parseReply(const QByteArray& baBuffer, bool bRead, int nCount, int& nLen,
                                           QList<quint16>& listOut, QString& strErr) const {
    // 20261123 ZJH 固定头没收全
    if (baBuffer.size() < s_nMcHeaderLen) {
        // 20261123 ZJH 已收到的开头就不是 D0 00：不是 MC 3E 二进制的回复
        if ((!baBuffer.isEmpty() && static_cast<quint8>(baBuffer[0]) != 0xD0) ||
            (baBuffer.size() >= 2 && static_cast<quint8>(baBuffer[1]) != 0x00)) {
            strErr = QStringLiteral("回复开头不是 D0 00（对方可能不是三菱 MC 3E 二进制，或设成了 ASCII）");
            return Parse::Bad;
        }
        return Parse::Incomplete;
    }
    // 20261123 ZJH 副头不对
    if (static_cast<quint8>(baBuffer[0]) != 0xD0 || static_cast<quint8>(baBuffer[1]) != 0x00) {
        strErr = QStringLiteral("回复开头不是 D0 00（对方可能不是三菱 MC 3E 二进制，或设成了 ASCII）");
        return Parse::Bad;
    }
    const int nDataLen = readU16(baBuffer, 7);  // 20261123 ZJH 结束码起到帧尾的字节数
    // 20261123 ZJH 连结束码都放不下
    if (nDataLen < 2) {
        strErr = QStringLiteral("回复长度字段 %1 不对").arg(nDataLen);
        return Parse::Bad;
    }
    // 20261123 ZJH 数据没收全
    if (baBuffer.size() < s_nMcHeaderLen + nDataLen) {
        return Parse::Incomplete;
    }
    nLen = s_nMcHeaderLen + nDataLen;               // 20261123 ZJH 这一帧的长度
    const quint16 nEndCode = readU16(baBuffer, 9);  // 20261123 ZJH 结束码
    // 20261123 ZJH 结束码不是 0：PLC 报错
    if (nEndCode != 0) {
        strErr = QStringLiteral("%1（结束码 %2）")
                     .arg(mcEndCodeText(nEndCode), QStringLiteral("%1").arg(nEndCode, 4, 16, QChar('0')).toUpper());
        return Parse::Rejected;
    }
    const int nWant = bRead ? nCount * 2 : 0;  // 20261123 ZJH 应有的数据字节数
    // 20261123 ZJH 数据字节数和请求的点数对不上
    if (nDataLen - 2 != nWant) {
        strErr = QStringLiteral("回复数据 %1 字节，应为 %2 字节").arg(nDataLen - 2).arg(nWant);
        return Parse::Bad;
    }
    listOut.clear();
    // 20261123 ZJH 逐字取出
    for (int i = 0; i < nCount && bRead; ++i) {
        listOut.append(readU16(baBuffer, 11 + 2 * i));
    }
    return Parse::Done;
}

// ================================================================ 上位链路

KvLinkCodec::KvLinkCodec(const QString& strDevice) : m_strDevice(strDevice.toUpper()) {}

// 20261129 ZJH 按软元件范围（W 的地址十六进制）
bool KvLinkCodec::checkRange(int nAddress, int nCount, QString& strErr) const {
    const int nMax = plc_kind::maxAddress(QStringLiteral("kvlink"), m_strDevice);
    if (nMax < 0) {
        strErr = QStringLiteral("%1 不认识软元件 %2").arg(name(), m_strDevice);
        return false;
    }
    const bool bHex = m_strDevice == QStringLiteral("W");
    const auto fnName = [&](qint64 nAddr) {
        return m_strDevice + (bHex ? QString::number(nAddr, 16).toUpper() : QString::number(nAddr));
    };
    return checkAddressRange(name(), nMax, nAddress, nCount, fnName, strErr);
}

namespace {

// 20261123 ZJH 软元件写法：W 用十六进制地址，其余十进制；.U 无符号 16 位
QByteArray kvDevice(const QString& strDevice, int nAddress) {
    const QString strAddr =
        strDevice == QStringLiteral("W") ? QString::number(nAddress, 16).toUpper() : QString::number(nAddress);
    return (strDevice + strAddr + QStringLiteral(".U")).toLatin1();
}

// 20261123 ZJH 上位链路错误码的中文说明
QString kvErrorText(const QByteArray& baCode) {
    // 20261123 ZJH 手册里的几种错误回复
    if (baCode == "E0") {
        return QStringLiteral("软元件编号超范围（E0）");
    }
    if (baCode == "E1") {
        return QStringLiteral("PLC 不认这条指令（E1）");
    }
    if (baCode == "E4") {
        return QStringLiteral("PLC 禁止写入（E4）");
    }
    return QStringLiteral("PLC 回了错误（%1）").arg(QString::fromLatin1(baCode));
}

}  // namespace

// 20261123 ZJH RDS DM100.U 8\r
QByteArray KvLinkCodec::readRequest(int nAddress, int nCount) const {
    return "RDS " + kvDevice(m_strDevice, nAddress) + ' ' + QByteArray::number(nCount) + '\r';
}

// 20261123 ZJH WRS DM100.U 3 1 2 3\r
QByteArray KvLinkCodec::writeRequest(int nAddress, const QList<quint16>& listWords) const {
    QByteArray ba = "WRS " + kvDevice(m_strDevice, nAddress) + ' ' + QByteArray::number(listWords.size());
    for (quint16 nWord : listWords) {
        ba += ' ' + QByteArray::number(nWord);
    }
    return ba + '\r';
}

// 20261123 ZJH 解析一行回复：读回 “值 值 …\r\n”，写回 “OK\r\n”，出错 “E0\r\n” 等
IPlcCodec::Parse KvLinkCodec::parseReply(const QByteArray& baBuffer, bool bRead, int nCount, int& nLen,
                                         QList<quint16>& listOut, QString& strErr) const {
    const int nCr = static_cast<int>(baBuffer.indexOf('\r'));  // 20261123 ZJH 行尾
    // 20261123 ZJH 一行没收全
    if (nCr < 0) {
        // 20261123 ZJH 太长还没行尾：对方不是上位链路
        if (baBuffer.size() > s_nKvMaxLine) {
            strErr = QStringLiteral("回复超过 %1 字节还没有行尾（对方可能不是基恩士上位链路）").arg(s_nKvMaxLine);
            return Parse::Bad;
        }
        return Parse::Incomplete;
    }
    // 20261123 ZJH 回车后面已经收到的换行一起算进这一帧；没收到不等（下一次请求前会清掉剩的字节）
    nLen = nCr + 1 < baBuffer.size() && baBuffer[nCr + 1] == '\n' ? nCr + 2 : nCr + 1;  // 20261123 ZJH 这一帧的长度
    const QByteArray baLine = baBuffer.left(nCr).trimmed();  // 20261123 ZJH 去掉行尾和首尾空白
    // 20261123 ZJH 错误回复
    if (baLine.size() == 2 && baLine[0] == 'E') {
        strErr = kvErrorText(baLine);
        return Parse::Rejected;
    }
    // 20261123 ZJH 写：只认 OK
    if (!bRead) {
        if (baLine != "OK") {
            strErr = QStringLiteral("写的回复应为 OK，收到“%1”").arg(QString::fromLatin1(baLine.left(40)));
            return Parse::Bad;
        }
        listOut.clear();
        return Parse::Done;
    }
    const QList<QByteArray> listTokens = baLine.simplified().split(' ');  // 20261123 ZJH 空格分开的各个值
    // 20261123 ZJH 个数不对
    if (listTokens.size() != nCount) {
        strErr = QStringLiteral("读回 %1 个值，应为 %2 个").arg(listTokens.size()).arg(nCount);
        return Parse::Bad;
    }
    QList<quint16> listWords;  // 20261123 ZJH 解析出的字
    for (const QByteArray& baToken : listTokens) {
        bool bOk = false;
        const uint nValue = baToken.toUInt(&bOk);  // 20261123 ZJH .U：无符号十进制
        // 20261123 ZJH 不是数或超 16 位
        if (!bOk || nValue > 0xFFFF) {
            strErr = QStringLiteral("读回的值“%1”不是 0~65535 的数").arg(QString::fromLatin1(baToken.left(20)));
            return Parse::Bad;
        }
        listWords.append(static_cast<quint16>(nValue));
    }
    listOut = listWords;
    return Parse::Done;
}

// ================================================================ 工厂

// 20261123 ZJH 按协议建编解码
std::unique_ptr<IPlcCodec> makeCodec(const QString& strKind, const QString& strDevice, QString& strErr) {
    // 20261123 ZJH 三菱
    if (strKind == QStringLiteral("mc3e")) {
        // 20261123 ZJH 软元件不认识
        if (McBinaryCodec::deviceCode(strDevice) == 0) {
            strErr = QStringLiteral("三菱 MC 不认识软元件 %1（只认 D/W/R/ZR）").arg(strDevice);
            return nullptr;
        }
        return std::make_unique<McBinaryCodec>(strDevice);
    }
    // 20261123 ZJH 基恩士
    if (strKind == QStringLiteral("kvlink")) {
        static const QStringList s_listDevices{QStringLiteral("DM"), QStringLiteral("EM"), QStringLiteral("FM"),
                                               QStringLiteral("ZF"), QStringLiteral("W")};
        // 20261123 ZJH 软元件不认识
        if (!s_listDevices.contains(strDevice.toUpper())) {
            strErr = QStringLiteral("基恩士上位链路不认识软元件 %1（只认 %2）").arg(strDevice, s_listDevices.join('/'));
            return nullptr;
        }
        return std::make_unique<KvLinkCodec>(strDevice);
    }
    strErr = QStringLiteral("没有“%1”这种 PLC 协议").arg(strKind);
    return nullptr;
}

}  // namespace gw::comm
