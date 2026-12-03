// 20261123 ZJH PLC 报文编解码、设置读写、数值换算（docs/05 第 14 节“协议编码”）
#include <QtTest>
#include <cmath>
#include <cstring>

#include "gw/comm/PlcCodec.h"
#include "gw/comm/PlcLink.h"
#include "gw/core/PlcMap.h"
#include "gw/core/PlcSettings.h"

using namespace gw;
using namespace gw::comm;

class TestPlcCodec : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261123 ZJH MC 批量读请求逐字节对手册：D100 读 8 点
    void mcReadRequestBytes() {
        McBinaryCodec codec(QStringLiteral("D"));
        const QByteArray baWant = QByteArray::fromHex("500000FFFF03000C00040001040000640000A80800");
        QCOMPARE(codec.readRequest(100, 8).toHex(), baWant.toHex());
    }

    // 20261123 ZJH MC 批量写请求：D70000（3 字节地址）写两个字
    void mcWriteRequestBytes() {
        McBinaryCodec codec(QStringLiteral("D"));
        const QByteArray baWant = QByteArray::fromHex("500000FFFF03001000040001140000701101A802000100FFFF");
        QCOMPARE(codec.writeRequest(70000, {1, 0xFFFF}).toHex(), baWant.toHex());
    }

    // 20261123 ZJH 软元件代码
    void mcDeviceCodes() {
        QCOMPARE(McBinaryCodec::deviceCode(QStringLiteral("D")), quint8(0xA8));
        QCOMPARE(McBinaryCodec::deviceCode(QStringLiteral("w")), quint8(0xB4));
        QCOMPARE(McBinaryCodec::deviceCode(QStringLiteral("R")), quint8(0xAF));
        QCOMPARE(McBinaryCodec::deviceCode(QStringLiteral("ZR")), quint8(0xB0));
        QCOMPARE(McBinaryCodec::deviceCode(QStringLiteral("M")), quint8(0));  // 20261123 ZJH 位软元件不认
        QString strErr;
        QVERIFY(!makeCodec(QStringLiteral("mc3e"), QStringLiteral("X"), strErr));
        QVERIFY(strErr.contains(QStringLiteral("X")));
    }

    // 20261123 ZJH MC 读回复：整帧、半包、粘包、结束码错、副头错、数据长度错
    void mcParseReply() {
        McBinaryCodec codec(QStringLiteral("D"));
        const QByteArray baOk = QByteArray::fromHex("D00000FFFF030006000000010002FF");  // 20261123 ZJH 两个字 1、0xFF02
        QList<quint16> listOut;
        QString strErr;
        int nLen = 0;
        QCOMPARE(codec.parseReply(baOk, true, 2, nLen, listOut, strErr), IPlcCodec::Parse::Done);
        QCOMPARE(nLen, int(baOk.size()));
        QCOMPARE(listOut, QList<quint16>({1, 0xFF02}));
        // 20261123 ZJH 半包：每个前缀都要 Incomplete
        for (int i = 0; i < baOk.size(); ++i) {
            QCOMPARE(codec.parseReply(baOk.left(i), true, 2, nLen, listOut, strErr), IPlcCodec::Parse::Incomplete);
        }
        // 20261123 ZJH 粘包：后面多的字节不算进这一帧
        QCOMPARE(codec.parseReply(baOk + "\x01\x02", true, 2, nLen, listOut, strErr), IPlcCodec::Parse::Done);
        QCOMPARE(nLen, int(baOk.size()));
        // 20261123 ZJH 结束码 C056：报错并带码
        const QByteArray baErr = QByteArray::fromHex("D00000FFFF03000B0056C000FFFF030001040000");
        QCOMPARE(codec.parseReply(baErr, true, 2, nLen, listOut, strErr), IPlcCodec::Parse::Rejected);
        QCOMPARE(nLen, int(baErr.size()));  // 20261123 ZJH 一帧是完整的：连接不用断
        QVERIFY2(strErr.contains(QStringLiteral("C056")) && strErr.contains(QStringLiteral("地址")),
                 qPrintable(strErr));
        // 20261123 ZJH 副头不对（对方回 ASCII）：不用等收全就判错
        QCOMPARE(codec.parseReply(QByteArray("D000"), true, 2, nLen, listOut, strErr), IPlcCodec::Parse::Bad);
        // 20261123 ZJH 读 3 个却回 2 个
        QCOMPARE(codec.parseReply(baOk, true, 3, nLen, listOut, strErr), IPlcCodec::Parse::Bad);
        // 20261123 ZJH 写的回复：只有结束码
        const QByteArray baWriteOk = QByteArray::fromHex("D00000FFFF030002000000");
        QCOMPARE(codec.parseReply(baWriteOk, false, 0, nLen, listOut, strErr), IPlcCodec::Parse::Done);
    }

    // 20261123 ZJH 上位链路请求文本
    void kvRequestText() {
        KvLinkCodec codec(QStringLiteral("DM"));
        QCOMPARE(codec.readRequest(100, 8), QByteArray("RDS DM100.U 8\r"));
        QCOMPARE(codec.writeRequest(150, {1, 0, 65535}), QByteArray("WRS DM150.U 3 1 0 65535\r"));
        KvLinkCodec codecW(QStringLiteral("W"));  // 20261123 ZJH 链接寄存器地址是十六进制
        QCOMPARE(codecW.readRequest(26, 1), QByteArray("RDS W1A.U 1\r"));
    }

    // 20261123 ZJH 上位链路回复：读、写、错误码、半包、个数不对、值不对
    void kvParseReply() {
        KvLinkCodec codec(QStringLiteral("DM"));
        QList<quint16> listOut;
        QString strErr;
        int nLen = 0;
        QCOMPARE(codec.parseReply("00001 65535 00000\r\n", true, 3, nLen, listOut, strErr), IPlcCodec::Parse::Done);
        QCOMPARE(listOut, QList<quint16>({1, 65535, 0}));
        QCOMPARE(nLen, 19);
        QCOMPARE(codec.parseReply("00001 655", true, 3, nLen, listOut, strErr), IPlcCodec::Parse::Incomplete);
        QCOMPARE(codec.parseReply("OK\r\n", false, 0, nLen, listOut, strErr), IPlcCodec::Parse::Done);
        QCOMPARE(codec.parseReply("E0\r\n", true, 3, nLen, listOut, strErr), IPlcCodec::Parse::Rejected);
        QVERIFY(strErr.contains(QStringLiteral("E0")));
        QCOMPARE(codec.parseReply("E1\r\n", false, 0, nLen, listOut, strErr), IPlcCodec::Parse::Rejected);
        QCOMPARE(codec.parseReply("00001 00002\r\n", true, 3, nLen, listOut, strErr), IPlcCodec::Parse::Bad);
        QCOMPARE(codec.parseReply("00001 70000 00003\r\n", true, 3, nLen, listOut, strErr), IPlcCodec::Parse::Bad);
        QCOMPARE(codec.parseReply("00001\r\n", false, 0, nLen, listOut, strErr), IPlcCodec::Parse::Bad);
        // 20261123 ZJH 只有回车没换行也算一帧
        QCOMPARE(codec.parseReply("OK\r", false, 0, nLen, listOut, strErr), IPlcCodec::Parse::Done);
        QCOMPARE(nLen, 3);
    }

    // 20261123 ZJH ×10ⁿ 整数化、拆字、拼字往返；负数；超出 32 位截到边上
    void scaledWords() {
        QCOMPARE(plc::scaledValue(4.012, 3), 4012);
        QCOMPARE(plc::scaledValue(-1.5, 3), -1500);
        QCOMPARE(plc::scaledValue(0.0004, 3), 0);
        QCOMPARE(plc::scaledValue(12.34567, 2), 1235);
        QCOMPARE(plc::scaledValue(1e12, 3), INT_MAX);
        QCOMPARE(plc::scaledValue(-1e12, 3), INT_MIN);
        QCOMPARE(plc::scaledValue(std::nan(""), 3), 0);
        // 20261123 ZJH 低字在前，往返相等
        for (const qint32 nValue : {0, 1, -1, 65535, 65536, -1500, INT_MAX, INT_MIN, 123456789}) {
            QCOMPARE(plc::joinWords(plc::lowWord(nValue), plc::highWord(nValue)), nValue);
        }
        QCOMPARE(plc::lowWord(-1500), quint16(0xFA24));
        QCOMPARE(plc::highWord(-1500), quint16(0xFFFF));
        QCOMPARE(plc::lowWord(70000), quint16(70000 - 65536));
        QCOMPARE(plc::highWord(70000), quint16(1));
    }

    // 20261123 ZJH 设置读写：缺省、往返、不认识的协议和软元件、超范围
    void settingsJson() {
        PlcSettings settings;
        QString strErr;
        QVERIFY(plcSettingsFromJson(
            JsonNode::object({{QStringLiteral("kind"), JsonNode::string(QStringLiteral("none"))}}), settings, strErr));
        QVERIFY(!settings.isEnabled());
        // 20261123 ZJH 三菱：软元件缺省 D
        JsonNode node = JsonNode::object({{QStringLiteral("kind"), JsonNode::string(QStringLiteral("mc3e"))},
                                          {QStringLiteral("host"), JsonNode::string(QStringLiteral("192.168.0.10"))},
                                          {QStringLiteral("port"), JsonNode::number(7110)}});
        QVERIFY2(plcSettingsFromJson(node, settings, strErr), qPrintable(strErr));
        QCOMPARE(settings.strDevice, QStringLiteral("D"));
        QCOMPARE(settings.nPollMs, 10);
        QCOMPARE(settings.nTimeoutMs, 500);
        QCOMPARE(settings.nDecimals, 3);
        QCOMPARE(settings.nAckTimeoutMs, 5000);
        PlcSettings settingsBack;
        QVERIFY(plcSettingsFromJson(plcSettingsToJson(settings), settingsBack, strErr));
        QCOMPARE(settingsBack, settings);
        // 20261123 ZJH 基恩士：软元件缺省 DM，小写也认
        node.set(QStringLiteral("kind"), JsonNode::string(QStringLiteral("kvlink")));
        QVERIFY(plcSettingsFromJson(node, settings, strErr));
        QCOMPARE(settings.strDevice, QStringLiteral("DM"));
        node.set(QStringLiteral("device"), JsonNode::string(QStringLiteral("em")));
        QVERIFY(plcSettingsFromJson(node, settings, strErr));
        QCOMPARE(settings.strDevice, QStringLiteral("EM"));
        // 20261123 ZJH 错的都拒绝，原因说清是哪一项，不改输出
        const PlcSettings settingsBefore = settings;
        node.set(QStringLiteral("device"), JsonNode::string(QStringLiteral("D")));  // 20261123 ZJH 基恩士没有 D
        QVERIFY(!plcSettingsFromJson(node, settings, strErr));
        QVERIFY(strErr.contains(QStringLiteral("软元件")));
        QCOMPARE(settings, settingsBefore);
        node.set(QStringLiteral("device"), JsonNode::string(QStringLiteral("DM")));
        node.set(QStringLiteral("port"), JsonNode::number(70000));
        QVERIFY(!plcSettingsFromJson(node, settings, strErr));
        QVERIFY(strErr.contains(QStringLiteral("端口")));
        node.set(QStringLiteral("port"), JsonNode::number(8501));
        node.set(QStringLiteral("pollMs"), JsonNode::number(0));
        QVERIFY(!plcSettingsFromJson(node, settings, strErr));
        QVERIFY(strErr.contains(QStringLiteral("轮询")));
        node.set(QStringLiteral("pollMs"), JsonNode::number(10));
        node.set(QStringLiteral("kind"),
                 JsonNode::string(QStringLiteral("s7")));  // 20261126 ZJH modbus 认了，换个不认的
        QVERIFY(!plcSettingsFromJson(node, settings, strErr));
        QVERIFY(strErr.contains(QStringLiteral("s7")));
        QVERIFY(!plcSettingsFromJson(JsonNode::string(QStringLiteral("mc3e")), settings, strErr));
    }

    // 20261126 ZJH MC ASCII 请求文本逐字符对手册（待确认 B1）：D 十进制地址、W / ZR 十六进制地址
    void mcAsciiRequestText() {
        McAsciiCodec codec(QStringLiteral("D"));
        QCOMPARE(codec.readRequest(100, 8), QByteArray("500000FF03FF00001800040401"
                                                       "0000D*0001000008"));
        McAsciiCodec codecW(QStringLiteral("w"));
        QCOMPARE(codecW.writeRequest(26, {1, 0xFFFF}), QByteArray("500000FF03FF00002000041401"
                                                                  "0000W*00001A00020001FFFF"));
        McAsciiCodec codecZr(QStringLiteral("ZR"));
        QCOMPARE(codecZr.readRequest(70000, 1), QByteArray("500000FF03FF00001800040401"
                                                           "0000ZR0111700001"));
        QString strErr;
        QVERIFY(!makeCodec(QStringLiteral("mc3eascii"), QStringLiteral("X"), strErr));
        QVERIFY2(strErr.contains(QStringLiteral("X")), qPrintable(strErr));
        QVERIFY(makeCodec(QStringLiteral("mc3eascii"), QStringLiteral("r"), strErr));
    }

    // 20261126 ZJH MC ASCII 回复：整帧、半包、粘包、结束码错、对方回二进制、个数不对、不是十六进制
    void mcAsciiParseReply() {
        McAsciiCodec codec(QStringLiteral("D"));
        const QByteArray baOk = "D00000FF03FF00000C00000001FF02";  // 20261126 ZJH 两个字 1、0xFF02
        QList<quint16> listOut;
        QString strErr;
        int nLen = 0;
        QCOMPARE(codec.parseReply(baOk, true, 2, nLen, listOut, strErr), IPlcCodec::Parse::Done);
        QCOMPARE(nLen, int(baOk.size()));
        QCOMPARE(listOut, QList<quint16>({1, 0xFF02}));
        // 20261126 ZJH 半包：每个前缀都要 Incomplete
        for (int i = 0; i < baOk.size(); ++i) {
            QCOMPARE(codec.parseReply(baOk.left(i), true, 2, nLen, listOut, strErr), IPlcCodec::Parse::Incomplete);
        }
        // 20261126 ZJH 粘包
        QCOMPARE(codec.parseReply(baOk + "D000", true, 2, nLen, listOut, strErr), IPlcCodec::Parse::Done);
        QCOMPARE(nLen, int(baOk.size()));
        // 20261126 ZJH 小写十六进制也认
        QCOMPARE(codec.parseReply("D00000FF03FF00000C00000001ff02", true, 2, nLen, listOut, strErr),
                 IPlcCodec::Parse::Done);
        QCOMPARE(listOut, QList<quint16>({1, 0xFF02}));
        // 20261126 ZJH 结束码 C056 + 错误信息：整帧收齐，连接不断
        const QByteArray baErr = "D00000FF03FF000016C05600FF03FF0004010000";
        QCOMPARE(codec.parseReply(baErr, true, 2, nLen, listOut, strErr), IPlcCodec::Parse::Rejected);
        QCOMPARE(nLen, int(baErr.size()));
        QVERIFY2(strErr.contains(QStringLiteral("C056")) && strErr.contains(QStringLiteral("地址")),
                 qPrintable(strErr));
        // 20261203 ZJH C050：PLC 在 ASCII 模式下收到了转不成数的字符（不是“PLC 设成了二进制”——那样它回不出 ASCII 帧）
        QCOMPARE(codec.parseReply("D00000FF03FF000016C05000FF03FF0004010000", true, 2, nLen, listOut, strErr),
                 IPlcCodec::Parse::Rejected);
        QVERIFY2(strErr.contains(QStringLiteral("C050")) && strErr.contains(QStringLiteral("转不成数")) &&
                     !strErr.contains(QStringLiteral("改成 ASCII")),
                 qPrintable(strErr));
        // 20261203 ZJH 长度字段比一次最多能读的还长：当场判错，不等它“收全”
        QCOMPARE(codec.parseReply("D00000FF03FF00FFFF0000", true, 2, nLen, listOut, strErr), IPlcCodec::Parse::Bad);
        QVERIFY2(strErr.contains(QStringLiteral("长度")), qPrintable(strErr));
        QCOMPARE(codec.maxWords(), 480);  // 20261203 ZJH 照 FX5 的上限取小的
        // 20261126 ZJH 对方回二进制：第一个字节就判错
        QCOMPARE(codec.parseReply(QByteArray::fromHex("D000"), true, 2, nLen, listOut, strErr), IPlcCodec::Parse::Bad);
        QVERIFY2(strErr.contains(QStringLiteral("二进制")), qPrintable(strErr));
        QCOMPARE(codec.parseReply("X", true, 2, nLen, listOut, strErr), IPlcCodec::Parse::Bad);
        // 20261126 ZJH 读 3 个却回 2 个
        QCOMPARE(codec.parseReply(baOk, true, 3, nLen, listOut, strErr), IPlcCodec::Parse::Bad);
        // 20261126 ZJH 数据里有不是十六进制的字符、长度字段不是十六进制
        QCOMPARE(codec.parseReply("D00000FF03FF00000C0000000GFF02", true, 2, nLen, listOut, strErr),
                 IPlcCodec::Parse::Bad);
        QCOMPARE(codec.parseReply("D00000FF03FF0000ZZ0000", false, 0, nLen, listOut, strErr), IPlcCodec::Parse::Bad);
        // 20261126 ZJH 写的回复：只有结束码
        QCOMPARE(codec.parseReply("D00000FF03FF0000040000", false, 0, nLen, listOut, strErr), IPlcCodec::Parse::Done);
        QCOMPARE(nLen, 22);
    }

    // 20261126 ZJH Modbus TCP 请求逐字节对规范（待确认 B2）：事务号每次加 1、寄存器高字节在前
    void modbusRequestBytes() {
        ModbusTcpCodec codec(1);
        QCOMPARE(codec.readRequest(100, 8).toHex(), QByteArray("000100000006010300640008"));
        QCOMPARE(codec.writeRequest(300, {1, 0xFFFF}).toHex(), QByteArray("00020000000b0110012c0002040001ffff"));
        ModbusTcpCodec codec7(7);
        QCOMPARE(codec7.readRequest(0, 1).toHex(), QByteArray("000100000006070300000001"));
        QString strErr;
        QVERIFY(makeCodec(QStringLiteral("modbus"), QStringLiteral("hr"), strErr, 255));
        QVERIFY(!makeCodec(QStringLiteral("modbus"), QStringLiteral("D"), strErr));
        QVERIFY2(strErr.contains(QStringLiteral("HR")), qPrintable(strErr));
        QVERIFY(!makeCodec(QStringLiteral("modbus"), QStringLiteral("HR"), strErr, 256));
        QVERIFY2(strErr.contains(QStringLiteral("站号")), qPrintable(strErr));
    }

    // 20261126 ZJH Modbus 回复：整帧、半包、粘包、异常码、事务号 / 站号 / 功能码 / 协议号对不上、写的回显
    void modbusParseReply() {
        ModbusTcpCodec codec(1);
        codec.readRequest(100, 2);  // 20261126 ZJH 事务号 1
        const QByteArray baOk = QByteArray::fromHex(
            "000100000007010304"
            "0001FF02");
        QList<quint16> listOut;
        QString strErr;
        int nLen = 0;
        QCOMPARE(codec.parseReply(baOk, true, 2, nLen, listOut, strErr), IPlcCodec::Parse::Done);
        QCOMPARE(nLen, int(baOk.size()));
        QCOMPARE(listOut, QList<quint16>({1, 0xFF02}));
        for (int i = 0; i < baOk.size(); ++i) {
            QCOMPARE(codec.parseReply(baOk.left(i), true, 2, nLen, listOut, strErr), IPlcCodec::Parse::Incomplete);
        }
        QCOMPARE(codec.parseReply(baOk + QByteArray::fromHex("0001"), true, 2, nLen, listOut, strErr),
                 IPlcCodec::Parse::Done);
        QCOMPARE(nLen, int(baOk.size()));
        // 20261126 ZJH 异常：地址超范围
        const QByteArray baExc = QByteArray::fromHex("000100000003018302");
        QCOMPARE(codec.parseReply(baExc, true, 2, nLen, listOut, strErr), IPlcCodec::Parse::Rejected);
        QCOMPARE(nLen, int(baExc.size()));
        QVERIFY2(strErr.contains(QStringLiteral("02")) && strErr.contains(QStringLiteral("地址")), qPrintable(strErr));
        // 20261126 ZJH 事务号不对（迟到的回复）、站号不对、功能码不对、协议号不是 0、个数不对
        QCOMPARE(codec.parseReply(QByteArray::fromHex("0005000000070103040001FF02"), true, 2, nLen, listOut, strErr),
                 IPlcCodec::Parse::Bad);
        QVERIFY2(strErr.contains(QStringLiteral("事务号")), qPrintable(strErr));
        QCOMPARE(codec.parseReply(QByteArray::fromHex("0001000000070203040001FF02"), true, 2, nLen, listOut, strErr),
                 IPlcCodec::Parse::Bad);
        QVERIFY2(strErr.contains(QStringLiteral("站号")), qPrintable(strErr));
        QCOMPARE(codec.parseReply(QByteArray::fromHex("0001000000070104040001FF02"), true, 2, nLen, listOut, strErr),
                 IPlcCodec::Parse::Bad);
        QCOMPARE(codec.parseReply(QByteArray::fromHex("00010001"), true, 2, nLen, listOut, strErr),
                 IPlcCodec::Parse::Bad);  // 20261126 ZJH 协议号不是 0：不用等收全
        QCOMPARE(codec.parseReply(baOk, true, 3, nLen, listOut, strErr), IPlcCodec::Parse::Bad);
        QCOMPARE(codec.parseReply(QByteArray::fromHex("000100000007"), true, 2, nLen, listOut, strErr),
                 IPlcCodec::Parse::Incomplete);  // 20261126 ZJH 还没到功能码（长度字段像话）
        // 20261203 ZJH 长度字段到了就看：0 不像话，当场判错，不等后面的字节（等不到会拖到超时）
        QCOMPARE(codec.parseReply(QByteArray::fromHex("000100000000"), true, 2, nLen, listOut, strErr),
                 IPlcCodec::Parse::Bad);
        QVERIFY2(strErr.contains(QStringLiteral("长度")), qPrintable(strErr));
        QCOMPARE(codec.parseReply(QByteArray::fromHex("0001000001000103"), true, 2, nLen, listOut, strErr),
                 IPlcCodec::Parse::Bad);  // 20261126 ZJH 长度 256 不像话
        // 20261126 ZJH 写：回显首地址和个数
        codec.writeRequest(300, {1, 0xFFFF});  // 20261126 ZJH 事务号 2
        QCOMPARE(codec.parseReply(QByteArray::fromHex("000200000006"
                                                      "0110012C0002"),
                                  false, 0, nLen, listOut, strErr),
                 IPlcCodec::Parse::Done);
        QCOMPARE(nLen, 12);
        QCOMPARE(codec.parseReply(QByteArray::fromHex("000200000006"
                                                      "0110012D0002"),
                                  false, 0, nLen, listOut, strErr),
                 IPlcCodec::Parse::Bad);
        QCOMPARE(codec.parseReply(QByteArray::fromHex("000200000003"
                                                      "019003"),
                                  false, 0, nLen, listOut, strErr),
                 IPlcCodec::Parse::Rejected);
    }

    // 20261126 ZJH 地址写不进请求的不发：Modbus 16 位、MC ASCII 6 位、MC 二进制 3 字节
    void addressRangeSecondBatch() {
        QString strErr;
        const ModbusTcpCodec mb(1);
        QVERIFY(mb.checkRange(65535, 1, strErr));
        QVERIFY(!mb.checkRange(65535, 2, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("65535")), qPrintable(strErr));
        QVERIFY(!mb.checkRange(-1, 1, strErr));
        const McAsciiCodec ascD(QStringLiteral("D"));
        QVERIFY(ascD.checkRange(999999, 1, strErr));
        QVERIFY(!ascD.checkRange(999999, 2, strErr));
        const McAsciiCodec ascW(QStringLiteral("W"));
        QVERIFY(ascW.checkRange(0xFFFFFF, 1, strErr));
        QVERIFY(!ascW.checkRange(0xFFFFFF, 2, strErr));
        const McBinaryCodec bin(QStringLiteral("D"));
        QVERIFY(bin.checkRange(0xFFFFFF, 1, strErr));
        QVERIFY(!bin.checkRange(0x1000000, 1, strErr));
        const KvLinkCodec kv(QStringLiteral("DM"));
        QVERIFY(kv.checkRange(100, 1, strErr));  // 20261126 ZJH 上位链路写的是文字，不截断
    }

    // 20261126 ZJH 第二批协议的设置：缺省软元件、Modbus 缺省站号 1、站号往返、超范围拒绝、别的协议不写站号
    void settingsJsonSecondBatch() {
        PlcSettings settings;
        QString strErr;
        JsonNode node = JsonNode::object({{QStringLiteral("kind"), JsonNode::string(QStringLiteral("modbus"))},
                                          {QStringLiteral("host"), JsonNode::string(QStringLiteral("192.168.0.20"))},
                                          {QStringLiteral("port"), JsonNode::number(502)}});
        QVERIFY2(plcSettingsFromJson(node, settings, strErr), qPrintable(strErr));
        QVERIFY(settings.isNetwork());
        QCOMPARE(settings.strDevice, QStringLiteral("HR"));
        QCOMPARE(settings.nUnitId, 1);
        QCOMPARE(settings.kindText(), QStringLiteral("Modbus TCP"));
        node.set(QStringLiteral("unitId"), JsonNode::number(7));
        QVERIFY(plcSettingsFromJson(node, settings, strErr));
        QCOMPARE(settings.nUnitId, 7);
        PlcSettings settingsBack;
        QVERIFY(plcSettingsFromJson(plcSettingsToJson(settings), settingsBack, strErr));
        QCOMPARE(settingsBack, settings);
        node.set(QStringLiteral("unitId"), JsonNode::number(256));
        QVERIFY(!plcSettingsFromJson(node, settings, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("站号")), qPrintable(strErr));
        QCOMPARE(settings.nUnitId, 7);  // 20261126 ZJH 失败不改输出
        node.set(QStringLiteral("unitId"), JsonNode::number(1));
        node.set(QStringLiteral("device"), JsonNode::string(QStringLiteral("D")));  // 20261126 ZJH Modbus 没有 D
        QVERIFY(!plcSettingsFromJson(node, settings, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("软元件")), qPrintable(strErr));
        // 20261126 ZJH 三菱 ASCII：软元件缺省 D；不写站号
        JsonNode nodeAscii = JsonNode::object({{QStringLiteral("kind"), JsonNode::string(QStringLiteral("mc3eascii"))},
                                               {QStringLiteral("host"), JsonNode::string(QStringLiteral("10.0.0.2"))},
                                               {QStringLiteral("port"), JsonNode::number(5000)}});
        QVERIFY2(plcSettingsFromJson(nodeAscii, settings, strErr), qPrintable(strErr));
        QCOMPARE(settings.strDevice, QStringLiteral("D"));
        QCOMPARE(settings.kindText(), QStringLiteral("三菱 MC 3E ASCII"));
        QVERIFY(!plcSettingsToJson(settings).find(QStringLiteral("unitId")));
        QVERIFY(plc_kind::all().contains(QStringLiteral("modbus")));
        QCOMPARE(plc_kind::all().mid(0, 4), QStringList({QStringLiteral("none"), QStringLiteral("fake"),
                                                         QStringLiteral("mc3e"), QStringLiteral("kvlink")}));
    }

    // 20261125 ZJH 指令码可改（docs/11 Q5c）：没改不写进文件；改过的往返相等；重号、0、不认识的键都拒绝
    void commandCodes() {
        PlcSettings settings;
        settings.strKind = QStringLiteral("fake");
        QVERIFY(!plcSettingsToJson(settings).find(QStringLiteral("commands")));
        QCOMPARE(plc_cmd::siteCode(settings, plc::s_nCmdDetect), plc::s_nCmdDetect);
        settings.mapCommandCodes.insert(plc::s_nCmdDetect, 1);
        settings.mapCommandCodes.insert(plc::s_nCmdReset, 99);
        QString strErr;
        QVERIFY2(plc_cmd::checkCodes(settings, strErr), qPrintable(strErr));
        QCOMPARE(plc_cmd::internalCode(settings, 1), plc::s_nCmdDetect);
        QCOMPARE(plc_cmd::internalCode(settings, 99), plc::s_nCmdReset);
        QCOMPARE(plc_cmd::internalCode(settings, 10), 0);  // 20261125 ZJH 原来的 10 不认了
        PlcSettings settingsBack;
        QVERIFY2(plcSettingsFromJson(plcSettingsToJson(settings), settingsBack, strErr), qPrintable(strErr));
        QCOMPARE(settingsBack, settings);
        // 20261125 ZJH 重号：检测改成 5，和换品种撞了
        settings.mapCommandCodes.insert(plc::s_nCmdDetect, plc::s_nCmdSwitchRecipe);
        QVERIFY(!plc_cmd::checkCodes(settings, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("不能重号")), qPrintable(strErr));
        QVERIFY(!plcSettingsFromJson(plcSettingsToJson(settings), settingsBack, strErr));
        settings.mapCommandCodes.insert(plc::s_nCmdDetect, 0);
        QVERIFY(!plc_cmd::checkCodes(settings, strErr));
        JsonNode node = plcSettingsToJson(PlcSettings{});
        node.set(QStringLiteral("commands"), JsonNode::object({{QStringLiteral("calib"), JsonNode::number(3)}}));
        QVERIFY(!plcSettingsFromJson(node, settingsBack, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("calib")), qPrintable(strErr));
    }

    // 20261125 ZJH 握手区布局（docs/11 Q5b / Q5d）：缺省就是原来的地址；重叠、超出 64 个字一次读不完、序列号字数不对都拒绝，
    // 说清是哪两项；改过的写进 project.json、往返相等；寄存器表地址跟着走；工位区按布局算大小
    void handshakeLayout() {
        PlcHandshake hs;
        QString strErr;
        QVERIFY2(plc::checkHandshake(hs, strErr), qPrintable(strErr));
        QCOMPARE(plc::plcReadSpan(hs), (std::pair<int, int>{0, 18}));
        QCOMPARE(plc::stationAreaWords(hs), plc::s_nWordsPerStation);
        QVERIFY(plc::setHandshakeOffset(hs, QStringLiteral("visionTrigger"), 48));  // 20261125 ZJH 撞状态
        QVERIFY(!plc::checkHandshake(hs, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("视觉触发")) && strErr.contains(QStringLiteral("视觉状态")),
                 qPrintable(strErr));
        hs = PlcHandshake{};
        QVERIFY(plc::setHandshakeOffset(hs, QStringLiteral("serial"), 200));  // 20261125 ZJH PLC 写的隔太远
        QVERIFY(!plc::checkHandshake(hs, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("64")), qPrintable(strErr));
        hs = PlcHandshake{};
        hs.nSerialWords = 40;
        QVERIFY(!plc::checkHandshake(hs, strErr));
        QVERIFY(!plc::setHandshakeOffset(hs, QStringLiteral("nope"), 3));
        // 20261125 ZJH 挪到 +200 起、高字在前：往返、寄存器表、区大小
        hs = PlcHandshake{};
        hs.nStatus = 200;
        hs.nHeartbeat = 201;
        hs.nValues = 210;
        hs.bHighWordFirst = true;
        QVERIFY2(plc::checkHandshake(hs, strErr), qPrintable(strErr));
        QCOMPARE(plc::stationAreaWords(hs), 250);
        const QList<plc::RegisterRow> listRows = plc::registerPlan(1000, {}, 3, false, hs);
        bool bStatus = false;
        for (const plc::RegisterRow& row : listRows) {
            bStatus = bStatus || (row.strField == QStringLiteral("status") && row.nAddress == 1200);
        }
        QVERIFY(bStatus);
        QCOMPARE(listRows.last().nAddress, 1210);
        QVERIFY(listRows[2].strMeaning.contains(QStringLiteral("高字在前")));
        QCOMPARE(plc::splitDword(0x00012345, true), (QList<quint16>{0x0001, 0x2345}));
        QCOMPARE(plc::joinDword(0x0001, 0x2345, true), 0x00012345);
        QCOMPARE(plc::joinDword(0x2345, 0x0001, false), 0x00012345);
    }

    // 20261125 ZJH 结果区逐行定（docs/11 Q5a / Q5d）：单字 / 双字 / 浮点、有无符号截到边上、行自己的字序和倍率、
    // 没值写 0、已就绪和腔体号不乘倍率、挨着的行并成一块；冲突逐行说清；缺省表和自动排的一样；寄存器表按行列
    void valueRows() {
        const QList<PlcValueRow> listRows{
            {QStringLiteral("item:7.gap"), 60},                                    // 20261125 ZJH 双字 ×1000
            {QStringLiteral("item:7.gap"), 62, QStringLiteral("word"), 2, true},   // 20261125 ZJH 单字 ×100
            {QStringLiteral("item:8.big"), 63, QStringLiteral("word"), 0, false},  // 20261125 ZJH 无符号截到 0
            {QStringLiteral("item:7.gap"), 64, QStringLiteral("float"), 0, true, QStringLiteral("high")},
            {QStringLiteral("cpkReady"), 70, QStringLiteral("word")},
            {QStringLiteral("cavity"), 71, QStringLiteral("word")},
            {QStringLiteral("cpk:7.gap"), 72},  // 20261125 ZJH 没有 CPK：写 0
        };
        const auto fnValue = [](const QString& strSource) -> std::optional<double> {
            if (strSource == QStringLiteral("item:7.gap")) {
                return 0.0656;
            }
            if (strSource == QStringLiteral("item:8.big")) {
                return -5.0;
            }
            if (strSource == QStringLiteral("cpkReady")) {
                return 1.0;
            }
            if (strSource == QStringLiteral("cavity")) {
                return 4.0;
            }
            return std::nullopt;
        };
        const QList<std::pair<int, QList<quint16>>> listBlocks = plc::packRows(listRows, 3, false, fnValue);
        QCOMPARE(listBlocks.size(), 2);  // 20261125 ZJH 60 ~ 65 一块、70 ~ 73 一块
        QCOMPARE(listBlocks[0].first, 60);
        const QList<quint16>& listA = listBlocks[0].second;
        QCOMPARE(listA.size(), 6);
        QCOMPARE(plc::joinDword(listA[0], listA[1], false), 66);  // 20261125 ZJH 0.0656 ×1000 四舍五入
        QCOMPARE(int(listA[2]), 7);                               // 20261125 ZJH ×100
        QCOMPARE(int(listA[3]), 0);                               // 20261125 ZJH 无符号负数截到 0
        float fBack = 0;
        const quint32 nBits = static_cast<quint32>(plc::joinDword(listA[4], listA[5], true));
        std::memcpy(&fBack, &nBits, sizeof(fBack));
        QVERIFY(std::abs(fBack - 0.0656f) < 1e-7);
        QCOMPARE(listBlocks[1].first, 70);
        QCOMPARE(listBlocks[1].second, (QList<quint16>{1, 4, 0, 0}));
        // 20261125 ZJH 单字有符号截到 32767
        const auto fnBig = [](const QString&) -> std::optional<double> { return 1e9; };
        QCOMPARE(int(plc::packRows({{QStringLiteral("item:7.gap"), 60, QStringLiteral("word")}}, 3, false, fnBig)
                         .value(0)
                         .second.value(0)),
                 32767);
        // 20261125 ZJH 冲突：第 1、2 行重叠；第 3 行压到视觉触发（+50）；测量值起始那块不算
        const QList<PlcValueRow> listBad{{QStringLiteral("item:7.gap"), 60},
                                         {QStringLiteral("cavity"), 61, QStringLiteral("word")},
                                         {QStringLiteral("cpkReady"), 50, QStringLiteral("word")},
                                         {QStringLiteral("item:7.gap"), 80}};
        const QStringList listWhy = plc::rowConflicts(listBad, PlcHandshake{});
        QVERIFY2(listWhy[0].contains(QStringLiteral("第 2 行")), qPrintable(listWhy[0]));
        QVERIFY(listWhy[1].contains(QStringLiteral("第 1 行")));
        QVERIFY2(listWhy[2].contains(QStringLiteral("视觉触发")), qPrintable(listWhy[2]));
        QVERIFY(listWhy[3].isEmpty());
        QString strErr;
        QVERIFY(!plc::checkRow({QStringLiteral("item:x"), 60}, strErr));
        QVERIFY(!plc::checkRow({QStringLiteral("cavity"), 60, QStringLiteral("text")}, strErr));
        QVERIFY(plc::checkRow({QStringLiteral("cpkReady"), 9999, QStringLiteral("word")}, strErr));
        QVERIFY(!plc::checkRow({QStringLiteral("cpkReady"), 9999}, strErr));  // 20261125 ZJH 双字超出
        // 20261126 ZJH 码内容（docs/12 问题 4）：ASCII 一字两个字符、低字节在前、不足补 0、超长截掉；字数 1 ~ 32；
        // ASCII 只给码内容、码内容只能 ASCII；挨着别的行照样并成一块；没给文字写 0
        PlcValueRow rowCode{QStringLiteral("code:9"), 80, QStringLiteral("ascii")};
        rowCode.nWords = 3;
        QVERIFY2(plc::checkRow(rowCode, strErr), qPrintable(strErr));
        QCOMPARE(plc::rowWords(rowCode), 3);
        QVERIFY(plc::rowFormatText(rowCode, 3, false).contains(QStringLiteral("6 个字符")));
        const auto fnText = [](const QString& strSource) {
            return strSource == QStringLiteral("code:9") ? QStringLiteral("AB1") : QString();
        };
        const QList<std::pair<int, QList<quint16>>> listCode =
            plc::packRows({rowCode, {QStringLiteral("cavity"), 83, QStringLiteral("word")}}, 3, false, fnValue, fnText);
        QCOMPARE(listCode.size(), 1);
        QCOMPARE(listCode[0].first, 80);
        QCOMPARE(listCode[0].second, (QList<quint16>{0x4241, 0x0031, 0, 4}));
        QCOMPARE(plc::decodeAsciiWords(listCode[0].second, 0, 3), QStringLiteral("AB1"));
        QCOMPARE(plc::packRows({rowCode}, 3, false, fnValue, [](const QString&) { return QStringLiteral("1234567"); })
                     .value(0)
                     .second,
                 plc::encodeAsciiWords(QStringLiteral("123456"), 3));  // 20261126 ZJH 超长截掉
        QCOMPARE(plc::packRows({rowCode}, 3, false, fnValue).value(0).second, (QList<quint16>{0, 0, 0}));
        PlcValueRow rowBad = rowCode;
        rowBad.nWords = 33;
        QVERIFY(!plc::checkRow(rowBad, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("字数")), qPrintable(strErr));
        rowBad = rowCode;
        rowBad.strType = QStringLiteral("dword");
        QVERIFY(!plc::checkRow(rowBad, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("ASCII")), qPrintable(strErr));
        QVERIFY(!plc::checkRow({QStringLiteral("cavity"), 80, QStringLiteral("ascii")}, strErr));
        QVERIFY(!plc::checkRow({QStringLiteral("code:x"), 80, QStringLiteral("ascii")}, strErr));
        rowBad = rowCode;
        rowBad.nOffset = 9998;
        QVERIFY(!plc::checkRow(rowBad, strErr));  // 20261126 ZJH 3 个字超出
        // 20261126 ZJH 冲突按字数算：80 ~ 82 和 82 重叠
        const QStringList listCodeWhy =
            plc::rowConflicts({rowCode, {QStringLiteral("cavity"), 82, QStringLiteral("word")}}, PlcHandshake{});
        QVERIFY2(listCodeWhy[0].contains(QStringLiteral("第 2 行")), qPrintable(listCodeWhy[0]));
        // 20261126 ZJH 寄存器表：说明里写码内容和工具名
        JudgedItem itemCount;
        itemCount.nToolId = 9;
        itemCount.strKey = QStringLiteral("count");
        itemCount.strLabel = QStringLiteral("读码 · 读到个数");
        const QList<PlcValueRow> listCodePlan{rowCode};
        const QList<plc::RegisterRow> listPlanRows = plc::registerPlan(100, {itemCount}, 3, false, {}, &listCodePlan);
        QVERIFY2(listPlanRows.last().strMeaning.contains(QStringLiteral("码内容：读码")),
                 qPrintable(listPlanRows.last().strMeaning));
        QCOMPARE(listPlanRows.last().nAddress, 180);
        // 20261125 ZJH 负数：有符号双字照写、无符号双字截到 0；行上高字在前；浮点“按 PLC 设置”不乘倍率（评审发现）
        const auto fnNeg = [](const QString&) -> std::optional<double> { return -1.5; };
        const QList<PlcValueRow> listNeg{
            {QStringLiteral("item:7.gap"), 0},
            {QStringLiteral("item:7.gap"), 2, QStringLiteral("dword"), -1, false},
            {QStringLiteral("item:7.gap"), 4, QStringLiteral("dword"), -1, true, QStringLiteral("high")},
            {QStringLiteral("item:7.gap"), 6, QStringLiteral("float")}};
        const QList<quint16> listN = plc::packRows(listNeg, 3, false, fnNeg).value(0).second;
        QCOMPARE(listN.size(), 8);
        QCOMPARE(plc::joinDword(listN[0], listN[1], false), -1500);
        QCOMPARE(plc::joinDword(listN[2], listN[3], false), 0);
        QCOMPARE(plc::joinDword(listN[4], listN[5], true), -1500);
        float fNeg = 0;
        const quint32 nNegBits = static_cast<quint32>(plc::joinDword(listN[6], listN[7], false));
        std::memcpy(&fNeg, &nNegBits, sizeof(fNeg));
        QCOMPARE(fNeg, -1.5f);
        // 20261125 ZJH 回显、结果码连写时中间那格（+53）会被清 0：算冲突（评审发现）
        const QStringList listMid =
            plc::rowConflicts({{QStringLiteral("cavity"), 53, QStringLiteral("word")}}, PlcHandshake{});
        QVERIFY2(listMid[0].contains(QStringLiteral("回显后面")), qPrintable(listMid[0]));
        // 20261125 ZJH 行写进别的工位的区：开始前查得出，说是哪个拍照位第几行；同工位的行和握手区不在这里报
        Project project;
        Station st1;
        st1.nId = 1;
        st1.strName = QStringLiteral("工位1");
        st1.nPlcBase = 100;
        Shot shotRows;
        shotRows.strName = QStringLiteral("拍照位1");
        shotRows.bPlcRowsCustom = true;
        shotRows.listPlcRows = {{QStringLiteral("cavity"), 52, QStringLiteral("word")},
                                {QStringLiteral("cavity"), 120, QStringLiteral("word")}};
        st1.listShots = {shotRows};
        Station st2;
        st2.nId = 2;
        st2.strName = QStringLiteral("工位2");
        st2.nPlcBase = 200;
        project.listStations = {st1, st2};
        QString strArea;
        QVERIFY(!plc::checkPlcAreas(project, strArea));
        QVERIFY2(strArea.contains(QStringLiteral("结果区第 2 行")) && strArea.contains(QStringLiteral("工位2")),
                 qPrintable(strArea));
        project.listStations[0].listShots[0].listPlcRows.removeLast();
        QVERIFY2(plc::checkPlcAreas(project, strArea), qPrintable(strArea));
        // 20261125 ZJH 缺省表：启用的项从 +60 每项双字，开了 CPK 接 CPK（定了上下限的）和已就绪
        JudgedItem itemA;
        itemA.nToolId = 7;
        itemA.strKey = QStringLiteral("gap");
        itemA.strLabel = QStringLiteral("位置1上边 · 两边距离");
        JudgedItem itemOff = itemA;
        itemOff.strKey = QStringLiteral("rms");
        itemOff.bOn = false;
        const QList<PlcValueRow> listDefault = plc::defaultRows({itemA, itemOff}, PlcHandshake{}, true);
        QCOMPARE(listDefault.size(), 3);
        QCOMPARE(listDefault[0], (PlcValueRow{QStringLiteral("item:7.gap"), 60}));
        QCOMPARE(listDefault[1], (PlcValueRow{QStringLiteral("cpk:7.gap"), 62}));
        QCOMPARE(listDefault[2], (PlcValueRow{QStringLiteral("cpkReady"), 64}));
        // 20261125 ZJH 寄存器表按行列：项名、写法
        const QList<plc::RegisterRow> listPlan = plc::registerPlan(100, {itemA}, 3, false, PlcHandshake{}, &listRows);
        bool bFloat = false;
        for (const plc::RegisterRow& row : listPlan) {
            bFloat = bFloat || (row.nAddress == 164 && row.strMeaning.contains(QStringLiteral("位置1上边")) &&
                                row.strMeaning.contains(QStringLiteral("浮点")) &&
                                row.strMeaning.contains(QStringLiteral("高字在前")));
        }
        QVERIFY(bFloat);
        // 20261125 ZJH 工位区大小算上逐行定的行
        Station station;
        Shot shot;
        shot.bPlcRowsCustom = true;
        shot.listPlcRows = {{QStringLiteral("cavity"), 150, QStringLiteral("word")}};
        station.listShots = {shot};
        QCOMPARE(plc::stationAreaWords(station), 151);
    }

    // 20261123 ZJH 寄存器表里有 P2 加的几行，倍率跟小数位走
    void registerPlanRows() {
        const QList<plc::RegisterRow> listRows = plc::registerPlan(200, {}, 2);
        QList<int> listAddr;
        for (const plc::RegisterRow& row : listRows) {
            listAddr.append(row.nAddress);
        }
        // 20261125 ZJH 208：序列号（+8 ~ +17）
        QCOMPARE(listAddr, QList<int>({200, 202, 204, 206, 208, 248, 249, 250, 252, 254, 256, 260}));
        QVERIFY(listRows.back().strMeaning.contains(QStringLiteral("×100")));
    }

    // 20261129 ZJH 地址超出协议能写的范围：编请求前就拒绝并说清（原来 MC 首地址只有 3 字节，超了被截断，写到别处去了）
    void addressRange() {
        QString strErr;
        McBinaryCodec mc(QStringLiteral("D"));
        QVERIFY2(mc.checkRange(0xFFFFFF, 1, strErr), qPrintable(strErr));
        QVERIFY(!mc.checkRange(0xFFFFFF, 2, strErr));  // 20261129 ZJH 最后一个字超了
        QVERIFY2(strErr.contains(QStringLiteral("D16777216")) && strErr.contains(QStringLiteral("16777215")),
                 qPrintable(strErr));
        QVERIFY(!mc.checkRange(0x1000000, 1, strErr));
        QVERIFY(!mc.checkRange(-1, 1, strErr));
        QVERIFY(!mc.checkRange(0, -1, strErr));
        // 20261129 ZJH 基恩士按软元件（KV-8000 的范围）：DM / EM 0 ~ 65534，FM 0 ~ 32767，ZF 0 ~ 524287，W 0 ~ 7FFF
        QVERIFY(KvLinkCodec(QStringLiteral("DM")).checkRange(65530, 5, strErr));
        QVERIFY(!KvLinkCodec(QStringLiteral("DM")).checkRange(65530, 6, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("DM65535")) && strErr.contains(QStringLiteral("65534")),
                 qPrintable(strErr));
        QVERIFY(!KvLinkCodec(QStringLiteral("EM")).checkRange(65535, 1, strErr));
        QVERIFY(KvLinkCodec(QStringLiteral("FM")).checkRange(32767, 1, strErr));
        QVERIFY(!KvLinkCodec(QStringLiteral("FM")).checkRange(32768, 1, strErr));
        QVERIFY(KvLinkCodec(QStringLiteral("ZF")).checkRange(524287, 1, strErr));
        QVERIFY(!KvLinkCodec(QStringLiteral("ZF")).checkRange(524288, 1, strErr));
        QVERIFY(KvLinkCodec(QStringLiteral("W")).checkRange(0x7FFF, 1, strErr));
        QVERIFY(!KvLinkCodec(QStringLiteral("W")).checkRange(0x7FFF, 2, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("W8000")), qPrintable(strErr));  // 20261129 ZJH W 按十六进制写
        // 20261129 ZJH 连接上读写超范围：不发请求，直接回失败（没连也先报范围）
        TcpPlcLink link(std::make_unique<McBinaryCodec>(QStringLiteral("D")), QStringLiteral("127.0.0.1"), 1, 100);
        QList<quint16> listOut;
        QVERIFY(!link.readWords(0xFFFFFF, 2, listOut, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("超出")), qPrintable(strErr));
        QVERIFY(!link.writeWords(0x1000000, {1}, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("超出")), qPrintable(strErr));
    }

    // 20261129 ZJH 工位的寄存器区放不进所选软元件的地址范围：开始生产前的检查说清是哪块、上限多少
    void plcAreasWithinDevice() {
        Project project;
        Station station;
        station.nId = 1;
        station.strName = QStringLiteral("工位1");
        station.nPlcBase = 32760;  // 20261129 ZJH FM 最大 32767，寄存器区放不下
        project.listStations = {station};
        project.plc = JsonNode::object({{"kind", JsonNode::string("kvlink")},
                                        {"host", JsonNode::string("192.168.0.10")},
                                        {"port", JsonNode::number(8501)},
                                        {"device", JsonNode::string("FM")}});
        QString strErr;
        QVERIFY(!plc::checkPlcAreas(project, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("工位1")) && strErr.contains(QStringLiteral("32767")),
                 qPrintable(strErr));
        project.plc.set("device", JsonNode::string("DM"));
        QVERIFY2(plc::checkPlcAreas(project, strErr), qPrintable(strErr));
        // 20261203 ZJH 第二批协议同样查：Modbus 地址 16 位，基址 65500 时握手区放不下；三菱 ASCII 的 D 最大 999999
        project.plc = JsonNode::object({{"kind", JsonNode::string("modbus")},
                                        {"host", JsonNode::string("192.168.0.10")},
                                        {"port", JsonNode::number(502)}});
        project.listStations[0].nPlcBase = 65500;
        QVERIFY(!plc::checkPlcAreas(project, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("65535")), qPrintable(strErr));
        project.listStations[0].nPlcBase = 60000;
        QVERIFY2(plc::checkPlcAreas(project, strErr), qPrintable(strErr));
        project.plc = JsonNode::object({{"kind", JsonNode::string("mc3eascii")},
                                        {"host", JsonNode::string("192.168.0.10")},
                                        {"port", JsonNode::number(5000)},
                                        {"device", JsonNode::string("D")}});
        project.listStations[0].nPlcBase = 999990;
        QVERIFY(!plc::checkPlcAreas(project, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("999999")), qPrintable(strErr));
        project.plc.set("device", JsonNode::string("W"));  // 20261203 ZJH W 写十六进制，6 位放得下
        QVERIFY2(plc::checkPlcAreas(project, strErr), qPrintable(strErr));
        // 20261129 ZJH 不接 PLC 时不查
        project.plc = JsonNode::object({{"kind", JsonNode::string("none")}});
        project.listStations[0].nPlcBase = 0xFFFFFF;
        QVERIFY2(plc::checkPlcAreas(project, strErr), qPrintable(strErr));
    }

    // 20261129 ZJH PLC 的 IP 只认点分十进制的 IPv4（连 PLC 时不查域名，查域名没有超时）：
    // 主机名、段数不对、超 255、补了前导 0（有的系统按八进制读）都拒绝，说清是哪一项
    void hostMustBeIpv4_data() {
        QTest::addColumn<QString>("strHost");
        QTest::addColumn<bool>("bOk");
        QTest::newRow("正常") << QStringLiteral("192.168.0.10") << true;
        QTest::newRow("全 0") << QStringLiteral("0.0.0.0") << true;
        QTest::newRow("最大") << QStringLiteral("255.255.255.255") << true;
        QTest::newRow("没填") << QString() << true;  // 20261129 ZJH 没填 IP 允许存（连的时候报没填）
        QTest::newRow("主机名") << QStringLiteral("plc1.local") << false;
        QTest::newRow("localhost") << QStringLiteral("localhost") << false;
        QTest::newRow("三段") << QStringLiteral("192.168.0") << false;
        QTest::newRow("五段") << QStringLiteral("1.2.3.4.5") << false;
        QTest::newRow("超 255") << QStringLiteral("192.168.0.256") << false;
        QTest::newRow("前导 0") << QStringLiteral("192.168.0.010") << false;
        QTest::newRow("空段") << QStringLiteral("192..0.1") << false;
        QTest::newRow("带端口") << QStringLiteral("192.168.0.10:7110") << false;
        QTest::newRow("正号") << QStringLiteral("+1.2.3.4") << false;
        QTest::newRow("全角数字") << QStringLiteral("１.2.3.4") << false;
    }
    void hostMustBeIpv4() {
        QFETCH(QString, strHost);
        QFETCH(bool, bOk);
        QCOMPARE(isIpv4Text(strHost) || strHost.isEmpty(), bOk);
        JsonNode node = JsonNode::object({{"kind", JsonNode::string("mc3e")},
                                          {"host", JsonNode::string(strHost)},
                                          {"port", JsonNode::number(7110)}});
        PlcSettings settings;
        QString strErr;
        QCOMPARE(plcSettingsFromJson(node, settings, strErr), bOk);
        if (!bOk) {
            QVERIFY2(strErr.contains(QStringLiteral("「IP」")), qPrintable(strErr));
        }
    }

    // 20261129 ZJH 连接只按数字地址连，不查域名（查域名同步、没有超时）：给了主机名马上回失败
    void linkNumericHostOnly() {
        TcpPlcLink link(std::make_unique<McBinaryCodec>(QStringLiteral("D")), QStringLiteral("localhost"), 7110, 200);
        QString strErr;
        QElapsedTimer timer;
        timer.start();
        QVERIFY(!link.open(strErr));
        QVERIFY(timer.elapsed() < 1000);
        QVERIFY2(strErr.contains(QStringLiteral("localhost")) && strErr.contains(QStringLiteral("四段数字")),
                 qPrintable(strErr));
    }
};

QTEST_GUILESS_MAIN(TestPlcCodec)
#include "tst_plc_codec.moc"
