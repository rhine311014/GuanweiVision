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
// 20261203 ZJH bAscii：这边发的是 ASCII。这时收到 C050 不是“PLC 设成了二进制”（设成二进制的 PLC 回不出 ASCII 帧）：
// 手册对 C050 的定义是“通信数据代码设成 ASCII 时，收到了转不成二进制的 ASCII 数据”，即请求里有它不认的字符（评审改）
QString mcEndCodeText(quint16 nCode, bool bAscii = false) {
    // 20261123 ZJH 按手册常见的结束码
    switch (nCode) {
        case 0xC050:
            return bAscii ? QStringLiteral("PLC 说请求里有它转不成数的字符")
                          : QStringLiteral("PLC 设成了 ASCII 通信，要改成二进制");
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

// 20261129 ZJH 地址范围检查（各协议共用）；fnName 把地址写成报错里的样子（W 十六进制）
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
    // 20261203 ZJH 报错里地址照编程软件的写法：W 十六进制，其余十进制（和基恩士 W、三菱 ASCII 一个写法）
    const bool bHexName = m_strDevice == QStringLiteral("W");
    const auto fnName = [&](qint64 nAddr) {
        return m_strDevice + (bHexName ? QString::number(nAddr, 16).toUpper() : QString::number(nAddr));
    };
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

// ================================================================ MC 3E ASCII

namespace {

// 20261126 ZJH 回复里长度字段之前（含）的字符数：副头 4 + 网络 2 + PC 2 + I/O 4 + 站 2 + 长度 4
constexpr int s_nMcAsciiHeaderLen = 18;

// 20261126 ZJH 一个数写成定长大写十六进制
QByteArray hexText(int nValue, int nWidth) {
    return QByteArray::number(nValue, 16).toUpper().rightJustified(nWidth, '0');
}

// 20261126 ZJH 从 nPos 起读 nWidth 个十六进制字符；有不是十六进制的字符返回 -1
int readHex(const QByteArray& ba, int nPos, int nWidth) {
    int nValue = 0;
    for (int i = 0; i < nWidth; ++i) {
        const char c = ba[nPos + i];
        int nDigit = -1;  // 20261126 ZJH 这一位
        if (c >= '0' && c <= '9') {
            nDigit = c - '0';
        } else if (c >= 'A' && c <= 'F') {
            nDigit = c - 'A' + 10;
        } else if (c >= 'a' && c <= 'f') {
            nDigit = c - 'a' + 10;
        }
        // 20261126 ZJH 不是十六进制
        if (nDigit < 0) {
            return -1;
        }
        nValue = nValue * 16 + nDigit;
    }
    return nValue;
}

}  // namespace

McAsciiCodec::McAsciiCodec(const QString& strDevice) : m_strDevice(strDevice.toUpper()) {}

// 20261126 ZJH 认得的软元件：和二进制一样四种
bool McAsciiCodec::knowsDevice(const QString& strDevice) {
    return McBinaryCodec::deviceCode(strDevice) != 0;
}

// 20261126 ZJH 请求头：副头 5000、网络 00、PC FF、I/O 03FF、站 00、长度、定时器、指令、子指令、软元件、首地址、点数
QByteArray McAsciiCodec::header(const char* pCommand, int nAddress, int nCount, int nDataChars) const {
    // 20261126 ZJH 软元件两个字符：单字母的后面补 *
    const QByteArray baDevice = m_strDevice.size() == 1 ? m_strDevice.toLatin1() + '*' : m_strDevice.toLatin1();
    // 20261126 ZJH 地址 6 位：W、ZR 是十六进制软元件，D、R 十进制
    const bool bHexAddr = m_strDevice == QStringLiteral("W") || m_strDevice == QStringLiteral("ZR");
    const QByteArray baAddr = bHexAddr ? hexText(nAddress, 6) : QByteArray::number(nAddress).rightJustified(6, '0');
    QByteArray ba = "500000FF03FF00";
    // 20261126 ZJH 长度：定时器起到帧尾的字符数（定时器 4 指令 4 子指令 4 软元件 2 地址 6 点数 4，再加数据）
    ba += hexText(24 + nDataChars, 4);
    ba += hexText(s_nMcTimer, 4);  // 20261126 ZJH 监视定时器，同二进制
    ba += pCommand;                // 20261126 ZJH 指令
    ba += "0000";                  // 20261126 ZJH 子指令：字单位
    ba += baDevice + baAddr;
    ba += hexText(nCount, 4);  // 20261126 ZJH 点数
    return ba;
}

// 20261126 ZJH 批量读
QByteArray McAsciiCodec::readRequest(int nAddress, int nCount) const {
    return header("0401", nAddress, nCount, 0);
}

// 20261126 ZJH 批量写：头后面跟每个字，4 个十六进制字符，高位在前
QByteArray McAsciiCodec::writeRequest(int nAddress, const QList<quint16>& listWords) const {
    QByteArray ba =
        header("1401", nAddress, static_cast<int>(listWords.size()), static_cast<int>(listWords.size()) * 4);
    for (quint16 nWord : listWords) {
        ba += hexText(nWord, 4);
    }
    return ba;
}

// 20261126 ZJH 地址：6 位能写下（十进制 999999，十六进制 FFFFFF）、不为负
// 20261203 ZJH 上限和别的协议一样从 plc_kind::maxAddress 取（开始生产前查寄存器区用的也是它），报错的写法也统一
bool McAsciiCodec::checkRange(int nAddress, int nCount, QString& strErr) const {
    // 20261203 ZJH 报错里地址照编程软件的写法：W 十六进制；ZR 在报文里写十六进制，编程软件里是十进制编号，报错写十进制
    const bool bHexName = m_strDevice == QStringLiteral("W");
    const auto fnName = [&](qint64 nAddr) {
        return m_strDevice + (bHexName ? QString::number(nAddr, 16).toUpper() : QString::number(nAddr));
    };
    return checkAddressRange(name(), plc_kind::maxAddress(QStringLiteral("mc3eascii"), m_strDevice), nAddress, nCount,
                             fnName, strErr);
}

// 20261126 ZJH 解析回复：D000 + 路由 + 长度 4 + 结束码 4 + 数据（每字 4 个十六进制字符）
IPlcCodec::Parse McAsciiCodec::parseReply(const QByteArray& baBuffer, bool bRead, int nCount, int& nLen,
                                          QList<quint16>& listOut, QString& strErr) const {
    static const QByteArray s_baHead = "D000";  // 20261126 ZJH 3E 帧回复的副头
    const int nHead = static_cast<int>(std::min<qsizetype>(baBuffer.size(), s_baHead.size()));
    // 20261126 ZJH 已收到的开头就不对：不用等收全
    if (baBuffer.left(nHead) != s_baHead.left(nHead)) {
        // 20261126 ZJH 第一个字节是 0xD0：对方回的是二进制
        strErr =
            !baBuffer.isEmpty() && static_cast<quint8>(baBuffer[0]) == 0xD0
                ? QStringLiteral("回复是二进制（PLC 设成了二进制通信，要改成 ASCII，或协议改选“三菱 MC 3E 二进制”）")
                : QStringLiteral("回复开头不是 D000（对方可能不是三菱 MC 3E ASCII）");
        return Parse::Bad;
    }
    // 20261126 ZJH 固定头没收全
    if (baBuffer.size() < s_nMcAsciiHeaderLen) {
        return Parse::Incomplete;
    }
    const int nDataLen = readHex(baBuffer, 14, 4);  // 20261126 ZJH 结束码起到帧尾的字符数
    // 20261126 ZJH 长度不是十六进制，或连结束码都放不下；
    // 20261203 ZJH 比一次最多能读的还长（结束码 4 + 每字 4 个字符）也不认，不等它“收全”
    if (nDataLen < 4 || nDataLen > 4 + maxWords() * 4) {
        strErr = QStringLiteral("回复长度字段“%1”不对").arg(QString::fromLatin1(baBuffer.mid(14, 4)));
        return Parse::Bad;
    }
    // 20261126 ZJH 数据没收全
    if (baBuffer.size() < s_nMcAsciiHeaderLen + nDataLen) {
        return Parse::Incomplete;
    }
    nLen = s_nMcAsciiHeaderLen + nDataLen;          // 20261126 ZJH 这一帧的长度
    const int nEndCode = readHex(baBuffer, 18, 4);  // 20261126 ZJH 结束码
    // 20261126 ZJH 结束码不是十六进制
    if (nEndCode < 0) {
        strErr = QStringLiteral("回复结束码“%1”不对").arg(QString::fromLatin1(baBuffer.mid(18, 4)));
        return Parse::Bad;
    }
    // 20261126 ZJH 结束码不是 0：PLC 报错
    if (nEndCode != 0) {
        strErr =
            QStringLiteral("%1（结束码 %2）")
                .arg(mcEndCodeText(static_cast<quint16>(nEndCode), true), QString::fromLatin1(hexText(nEndCode, 4)));
        return Parse::Rejected;
    }
    const int nWant = bRead ? nCount * 4 : 0;  // 20261126 ZJH 应有的数据字符数
    // 20261126 ZJH 数据字符数和请求的点数对不上
    if (nDataLen - 4 != nWant) {
        strErr = QStringLiteral("回复数据 %1 个字符，应为 %2 个").arg(nDataLen - 4).arg(nWant);
        return Parse::Bad;
    }
    QList<quint16> listWords;  // 20261126 ZJH 解析出的字
    for (int i = 0; i < nCount && bRead; ++i) {
        const int nValue = readHex(baBuffer, 22 + 4 * i, 4);
        // 20261126 ZJH 不是十六进制
        if (nValue < 0) {
            strErr = QStringLiteral("回复第 %1 个字“%2”不是十六进制")
                         .arg(i + 1)
                         .arg(QString::fromLatin1(baBuffer.mid(22 + 4 * i, 4)));
            return Parse::Bad;
        }
        listWords.append(static_cast<quint16>(nValue));
    }
    listOut = listWords;
    return Parse::Done;
}

// ================================================================ Modbus TCP

namespace {

constexpr quint8 s_nMbRead = 0x03;   // 20261126 ZJH 读保持寄存器
constexpr quint8 s_nMbWrite = 0x10;  // 20261126 ZJH 写多个寄存器
constexpr int s_nMbMaxLen = 254;     // 20261126 ZJH MBAP 长度字段最大（ADU 最多 260 字节）

// 20261126 ZJH 大端追加 16 位（Modbus 高字节在前）
void appendU16Be(QByteArray& ba, quint16 nValue) {
    ba.append(static_cast<char>(nValue >> 8));
    ba.append(static_cast<char>(nValue & 0xFF));
}

// 20261126 ZJH 大端读 16 位
quint16 readU16Be(const QByteArray& ba, int nPos) {
    return static_cast<quint16>((static_cast<quint8>(ba[nPos]) << 8) | static_cast<quint8>(ba[nPos + 1]));
}

// 20261126 ZJH 异常码的中文说明
QString mbExceptionText(quint8 nCode) {
    switch (nCode) {
        case 0x01:
            return QStringLiteral("PLC 不支持这个功能码");
        case 0x02:
            return QStringLiteral("地址超出 PLC 的寄存器范围");
        case 0x03:
            return QStringLiteral("一次读写的个数 PLC 不接受");
        case 0x04:
            return QStringLiteral("PLC 内部出错");
        case 0x06:
            return QStringLiteral("PLC 忙");
        case 0x0A:
        case 0x0B:
            return QStringLiteral("网关找不到目标站（站号不对或下面的设备没上线）");
        default:
            return QStringLiteral("PLC 回了异常");
    }
}

}  // namespace

ModbusTcpCodec::ModbusTcpCodec(int nUnitId) : m_nUnitId(static_cast<quint8>(nUnitId)) {}

// 20261126 ZJH MBAP：事务号、协议号 0、长度（站号 + PDU）、站号
QByteArray ModbusTcpCodec::frame(const QByteArray& baPdu) const {
    ++m_nTransaction;  // 20261126 ZJH 每个请求换一个号，回复要对上
    QByteArray ba;
    appendU16Be(ba, m_nTransaction);
    appendU16Be(ba, 0x0000);
    appendU16Be(ba, static_cast<quint16>(1 + baPdu.size()));
    ba.append(static_cast<char>(m_nUnitId));
    ba.append(baPdu);
    return ba;
}

// 20261126 ZJH 读保持寄存器：03 地址 个数
QByteArray ModbusTcpCodec::readRequest(int nAddress, int nCount) const {
    QByteArray baPdu;
    baPdu.append(static_cast<char>(s_nMbRead));
    appendU16Be(baPdu, static_cast<quint16>(nAddress));
    appendU16Be(baPdu, static_cast<quint16>(nCount));
    m_nLastAddress = nAddress;
    m_nLastCount = nCount;
    return frame(baPdu);
}

// 20261126 ZJH 写多个寄存器：10 地址 个数 字节数 数据（每个字高字节在前）
QByteArray ModbusTcpCodec::writeRequest(int nAddress, const QList<quint16>& listWords) const {
    QByteArray baPdu;
    baPdu.append(static_cast<char>(s_nMbWrite));
    appendU16Be(baPdu, static_cast<quint16>(nAddress));
    appendU16Be(baPdu, static_cast<quint16>(listWords.size()));
    baPdu.append(static_cast<char>(listWords.size() * 2));
    for (quint16 nWord : listWords) {
        appendU16Be(baPdu, nWord);
    }
    m_nLastAddress = nAddress;
    m_nLastCount = static_cast<int>(listWords.size());
    return frame(baPdu);
}

// 20261126 ZJH 地址是 16 位：0 ~ 65535，一段不能跨过 65535
// 20261203 ZJH 上限从 plc_kind::maxAddress 取，报错的写法和别的协议统一
bool ModbusTcpCodec::checkRange(int nAddress, int nCount, QString& strErr) const {
    const auto fnName = [](qint64 nAddr) { return QStringLiteral("HR") + QString::number(nAddr); };
    return checkAddressRange(name(), plc_kind::maxAddress(QStringLiteral("modbus"), QStringLiteral("HR")), nAddress,
                             nCount, fnName, strErr);
}

// 20261126 ZJH 解析回复：MBAP 7 字节 + 功能码 + 数据；异常回复功能码最高位置 1
IPlcCodec::Parse ModbusTcpCodec::parseReply(const QByteArray& baBuffer, bool bRead, int nCount, int& nLen,
                                            QList<quint16>& listOut, QString& strErr) const {
    // 20261126 ZJH 协议号已收到但不是 0：对方不是 Modbus TCP
    if ((baBuffer.size() >= 3 && baBuffer[2] != 0) || (baBuffer.size() >= 4 && baBuffer[3] != 0)) {
        strErr = QStringLiteral("回复的协议号不是 0（对方可能不是 Modbus TCP）");
        return Parse::Bad;
    }
    // 20261203 ZJH 长度字段（第 5、6 字节）到了就先看：不像话的当场判错，不等后面的字节（等不到会拖到超时）
    if (baBuffer.size() >= 6) {
        const int nLenField = readU16Be(baBuffer, 4);  // 20261203 ZJH 站号起到帧尾的字节数
        if (nLenField < 3 || nLenField > s_nMbMaxLen) {
            strErr = QStringLiteral("回复长度字段 %1 不对").arg(nLenField);
            return Parse::Bad;
        }
    }
    // 20261126 ZJH MBAP 头加功能码没收全
    if (baBuffer.size() < 8) {
        return Parse::Incomplete;
    }
    const int nMbapLen = readU16Be(baBuffer, 4);  // 20261126 ZJH 站号起到帧尾的字节数（上面查过范围）
    // 20261126 ZJH 没收全
    if (baBuffer.size() < 6 + nMbapLen) {
        return Parse::Incomplete;
    }
    nLen = 6 + nMbapLen;                                  // 20261126 ZJH 这一帧的长度
    const quint16 nTransaction = readU16Be(baBuffer, 0);  // 20261126 ZJH 回复的事务号
    // 20261126 ZJH 事务号对不上：迟到的回复或别的请求的
    if (nTransaction != m_nTransaction) {
        strErr = QStringLiteral("回复的事务号 %1 不是这次请求的 %2（可能是迟到的回复）")
                     .arg(int(nTransaction))
                     .arg(int(m_nTransaction));
        return Parse::Bad;
    }
    // 20261126 ZJH 站号对不上
    if (static_cast<quint8>(baBuffer[6]) != m_nUnitId) {
        strErr =
            QStringLiteral("回复的站号 %1 不是设的 %2").arg(int(static_cast<quint8>(baBuffer[6]))).arg(int(m_nUnitId));
        return Parse::Bad;
    }
    const quint8 nWantFunction = bRead ? s_nMbRead : s_nMbWrite;  // 20261126 ZJH 应回的功能码
    const quint8 nFunction = static_cast<quint8>(baBuffer[7]);    // 20261126 ZJH 回的功能码
    // 20261126 ZJH 异常回复：功能码 | 0x80 + 异常码
    if (nFunction == (nWantFunction | 0x80)) {
        // 20261126 ZJH 异常回复只有 3 字节 PDU 前的站号 + 功能码 + 异常码
        if (nMbapLen != 3) {
            strErr = QStringLiteral("异常回复长度 %1 不对").arg(nMbapLen);
            return Parse::Bad;
        }
        const quint8 nCode = static_cast<quint8>(baBuffer[8]);
        strErr = QStringLiteral("%1（异常码 %2）")
                     .arg(mbExceptionText(nCode), QStringLiteral("%1").arg(int(nCode), 2, 16, QChar('0')).toUpper());
        return Parse::Rejected;
    }
    // 20261126 ZJH 功能码对不上
    if (nFunction != nWantFunction) {
        strErr = QStringLiteral("回复的功能码 %1 不是 %2")
                     .arg(QStringLiteral("%1").arg(int(nFunction), 2, 16, QChar('0')).toUpper(),
                          QStringLiteral("%1").arg(int(nWantFunction), 2, 16, QChar('0')).toUpper());
        return Parse::Bad;
    }
    // 20261126 ZJH 写：回显首地址和个数
    if (!bRead) {
        if (nMbapLen != 6 || readU16Be(baBuffer, 8) != static_cast<quint16>(m_nLastAddress) ||
            readU16Be(baBuffer, 10) != static_cast<quint16>(m_nLastCount)) {
            strErr = QStringLiteral("写的回复没有回显这次的首地址 %1 和个数 %2").arg(m_nLastAddress).arg(m_nLastCount);
            return Parse::Bad;
        }
        listOut.clear();
        return Parse::Done;
    }
    const int nBytes = static_cast<quint8>(baBuffer[8]);  // 20261126 ZJH 数据字节数
    // 20261126 ZJH 字节数和请求的个数、长度字段对不上
    if (nBytes != nCount * 2 || nMbapLen != 3 + nBytes) {
        strErr = QStringLiteral("回复数据 %1 字节，应为 %2 字节").arg(nBytes).arg(nCount * 2);
        return Parse::Bad;
    }
    QList<quint16> listWords;  // 20261126 ZJH 解析出的字
    for (int i = 0; i < nCount; ++i) {
        listWords.append(readU16Be(baBuffer, 9 + 2 * i));
    }
    listOut = listWords;
    return Parse::Done;
}

// ================================================================ 工厂

// 20261123 ZJH 按协议建编解码
std::unique_ptr<IPlcCodec> makeCodec(const QString& strKind, const QString& strDevice, QString& strErr, int nUnitId) {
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
    // 20261126 ZJH 三菱 ASCII
    if (strKind == QStringLiteral("mc3eascii")) {
        // 20261126 ZJH 软元件不认识
        if (!McAsciiCodec::knowsDevice(strDevice)) {
            strErr = QStringLiteral("三菱 MC ASCII 不认识软元件 %1（只认 D/W/R/ZR）").arg(strDevice);
            return nullptr;
        }
        return std::make_unique<McAsciiCodec>(strDevice);
    }
    // 20261126 ZJH Modbus TCP：只有保持寄存器
    if (strKind == QStringLiteral("modbus")) {
        // 20261126 ZJH 软元件只认 HR
        if (strDevice.toUpper() != QStringLiteral("HR")) {
            strErr = QStringLiteral("Modbus TCP 不认识寄存器 %1（只认 HR 保持寄存器）").arg(strDevice);
            return nullptr;
        }
        // 20261126 ZJH 站号超一个字节
        if (nUnitId < 0 || nUnitId > 255) {
            strErr = QStringLiteral("Modbus 站号 %1 不对（要在 0 ~ 255 之间）").arg(nUnitId);
            return nullptr;
        }
        return std::make_unique<ModbusTcpCodec>(nUnitId);
    }
    strErr = QStringLiteral("没有“%1”这种 PLC 协议").arg(strKind);
    return nullptr;
}

}  // namespace gw::comm
