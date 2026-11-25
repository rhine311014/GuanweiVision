// 20261123 ZJH PLC 报文编解码、设置读写、数值换算（docs/05 第 14 节“协议编码”）
#include <QtTest>
#include <cmath>

#include "gw/comm/PlcCodec.h"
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
        node.set(QStringLiteral("kind"), JsonNode::string(QStringLiteral("modbus")));
        QVERIFY(!plcSettingsFromJson(node, settings, strErr));
        QVERIFY(strErr.contains(QStringLiteral("modbus")));
        QVERIFY(!plcSettingsFromJson(JsonNode::string(QStringLiteral("mc3e")), settings, strErr));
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
};

QTEST_GUILESS_MAIN(TestPlcCodec)
#include "tst_plc_codec.moc"
