// 20261123 ZJH PLC 握手（docs/05 第 13 节验收 1、2，第 14 节“握手”“指令”“连接”）
// 用例里的假 PLC 是 TCP 服务端（PlcTestServer），MC 3E 二进制和上位链路各跑一遍；进程内假 PLC 跑一遍
#include <QtTest>
#include <cmath>
#include <deque>
#include <mutex>
#include <thread>

#include "PlcTestServer.h"
#include "gw/comm/PlcAgent.h"
#include "gw/core/FakePlc.h"
#include "gw/core/PlcMap.h"

using namespace gw;
using namespace gw::comm;
using gw::test::PlcTestServer;

namespace {

constexpr int s_nBase = 100;        // 20261123 ZJH 工位 1 的基址
constexpr int s_nBase2 = 300;       // 20261123 ZJH 工位 2 的基址
constexpr int s_nMultiBase = 1000;  // 20261124 ZJH 工位 1 的多件结果区

// 20261123 ZJH 假的指令执行方：按指令码给回复；可设成过一会儿再回、或者不回
class TestSink : public ICommandSink {
public:
    void onCommand(const PlcCommand& command, ReplyFn fnReply) override {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_listCommands.append(command);
        // 20261123 ZJH 不回（测等回复超时）
        if (m_bSilent) {
            return;
        }
        PlcReply reply;
        reply.nResult = 1;
        // 20261123 ZJH 检测：回拍照号和两项数值
        if (command.nCode == plc::s_nCmdDetect) {
            reply.nResult = command.nParam1 == 1 ? 1 : -2;
            reply.optData = command.nParam1;
            reply.listValues = {4.012, -1.5, std::nan("")};
            reply.listMultiWords = m_listMultiWords;  // 20261124 ZJH 一图多件：多件结果区的字
            // 20261123 ZJH 写出去以后报用时（记录库补“受理到写回”用）
            reply.fnWritten = [this](double dMsTotal, double dMsWrite) {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_listWritten.append({dMsTotal, dMsWrite});
            };
        } else if (command.nCode == plc::s_nCmdQueryRecipe) {
            reply.optData = 7;  // 20261123 ZJH 当前品种 7
        } else if (command.nCode == plc::s_nCmdPickNext) {
            // 20261126 ZJH 取下一颗：回复数据四个双字（晶粒号、X、Y、剩几颗）
            reply.listData = {12, 34567, -8901, 188};
        } else if (command.nCode == plc::s_nCmdCorner) {
            reply.listData = {command.nAxisX + 1, command.nAxisY - 1};  // 20261126 ZJH 拍角：把收到的轴位加减 1 回去
        } else if (command.nCode == plc::s_nCmdCalibStart) {
            reply.nResult = plc::s_nResultMoveTo;  // 20261126 ZJH 101 请走到
            reply.listData = {8000, 38000};
        } else if (command.nCode == plc::s_nCmdAlignCalibStart) {
            reply.nResult = plc::s_nResultMoveTo;  // 20261126 ZJH 对位标定：101 请走到 X、Y、θ
            reply.listData = {4200, -3800, 2000};
        } else if (command.nCode == plc::s_nCmdAlign) {
            // 20261126 ZJH 对位：ΔX、ΔY、Δθ、到位（把收到的角度放在 Δθ 里回去）
            reply.listData = {123, -456, command.nAxisT, 1};
        } else if (command.nCode == plc::s_nCmdAlignCalibStep) {
            reply.nResult = -5;  // 20261126 ZJH 没到位：不带数据
        }
        // 20261123 ZJH 过一会儿在别的线程回（像检测线程那样）
        if (m_nDelayMs > 0) {
            const int nDelay = m_nDelayMs;
            m_vecThreads.emplace_back([fnReply, reply, nDelay] {
                std::this_thread::sleep_for(std::chrono::milliseconds(nDelay));
                fnReply(reply);
            });
            return;
        }
        fnReply(reply);  // 20261123 ZJH 当场回
    }
    ~TestSink() override {
        for (std::thread& thread : m_vecThreads) {
            thread.join();
        }
    }
    QList<PlcCommand> commands() {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_listCommands;
    }
    QList<QPair<double, double>> written() {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_listWritten;
    }

    bool m_bSilent = false;           // 20261123 ZJH 不回
    int m_nDelayMs = 0;               // 20261123 ZJH 过多久回
    QList<quint16> m_listMultiWords;  // 20261124 ZJH 检测回复带的多件结果区

private:
    std::mutex m_mutex;
    QList<PlcCommand> m_listCommands;
    std::vector<std::thread> m_vecThreads;
    QList<QPair<double, double>> m_listWritten;  // 20261123 ZJH 写出去的回复报的用时（总、回写）
};

// 20261123 ZJH 报警收集（通讯线程里调用）
struct Alarms {
    std::mutex mutex;
    QStringList list;
    void add(const QString& strText) {
        std::lock_guard<std::mutex> lock(mutex);
        list.append(strText);
    }
    int count(const QString& strPart) {
        std::lock_guard<std::mutex> lock(mutex);
        int n = 0;
        for (const QString& str : list) {
            n += str.contains(strPart) ? 1 : 0;
        }
        return n;
    }
};

// 20261123 ZJH 设置：连本机某端口
PlcSettings settingsFor(PlcTestServer::Kind eKind, quint16 nPort) {
    PlcSettings settings;
    // 20261126 ZJH 协议、软元件按假 PLC 的种类
    switch (eKind) {
        case PlcTestServer::Kind::Mc:
            settings.strKind = QStringLiteral("mc3e");
            settings.strDevice = QStringLiteral("D");
            break;
        case PlcTestServer::Kind::Kv:
            settings.strKind = QStringLiteral("kvlink");
            settings.strDevice = QStringLiteral("DM");
            break;
        case PlcTestServer::Kind::McAscii:
            settings.strKind = QStringLiteral("mc3eascii");
            settings.strDevice = QStringLiteral("D");
            break;
        case PlcTestServer::Kind::Modbus:
            settings.strKind = QStringLiteral("modbus");
            settings.strDevice = QStringLiteral("HR");
            break;
    }
    settings.strHost = QStringLiteral("127.0.0.1");
    settings.nPort = nPort;
    settings.nTimeoutMs = 300;
    settings.nAckTimeoutMs = 800;
    return settings;
}

// 20261123 ZJH 扮演 PLC：写参数、指令码，置触发
void issue(PlcTestServer& server, int nBase, int nCode, qint32 nParam1) {
    server.setDword(nBase + plc::s_nParam1, nParam1);
    server.setWord(nBase + plc::s_nCommand, static_cast<quint16>(static_cast<qint16>(nCode)));
    server.setWord(nBase + plc::s_nPlcTrigger, 1);
}

// 20261123 ZJH 扮演 PLC：等视觉触发，读回显和结果码，清视觉触发；超时返回 false
bool waitReply(PlcTestServer& server, int nBase, int& nEcho, int& nResult, int nTimeoutMs = 3000) {
    QElapsedTimer timer;
    timer.start();
    while (server.word(nBase + plc::s_nVisionTrigger) != 1) {
        if (timer.elapsed() > nTimeoutMs) {
            return false;
        }
        QTest::qWait(2);
    }
    nEcho = static_cast<qint16>(server.word(nBase + plc::s_nEchoCommand));
    nResult = static_cast<qint16>(server.word(nBase + plc::s_nResultCode));
    server.setWord(nBase + plc::s_nVisionTrigger, 0);  // 20261123 ZJH 取走
    return true;
}

}  // namespace

class TestPlcAgent : public QObject {
    Q_OBJECT

private:
    // 20261123 ZJH 建一个连到 server 的握手对象
    std::unique_ptr<PlcAgent> makeAgent(PlcTestServer& server, PlcTestServer::Kind eKind, TestSink& sink,
                                        Alarms& alarms, int nReplyTimeoutMs = 10000, int nMultiWords = 0,
                                        const QMap<int, int>& mapCommandCodes = {}, const PlcHandshake& hs = {}) {
        PlcSettings settings = settingsFor(eKind, server.port());
        settings.mapCommandCodes = mapCommandCodes;  // 20261125 ZJH 现场改过的指令码
        QString strErr;
        std::unique_ptr<IPlcLink> pLink = makePlcLink(settings, strErr);
        if (!pLink) {
            qWarning() << strErr;
            return nullptr;
        }
        auto pAgent = std::make_unique<PlcAgent>(
            std::move(pLink), settings,
            QList<PlcStation>{{1, s_nBase, QStringLiteral("工位1"), s_nMultiBase, nMultiWords, hs},
                              {2, s_nBase2, QStringLiteral("工位2")}},
            sink, nReplyTimeoutMs);
        pAgent->setAlarmCallback([&alarms](const QString& strText) { alarms.add(strText); });
        pAgent->start();
        return pAgent;
    }

private Q_SLOTS:
    // 20261123 ZJH 两种协议都跑同一套
    void detect_data() {
        QTest::addColumn<int>("kind");
        QTest::newRow("mc3e") << int(PlcTestServer::Kind::Mc);
        QTest::newRow("kvlink") << int(PlcTestServer::Kind::Kv);
        QTest::newRow("mc3eascii") << int(PlcTestServer::Kind::McAscii);  // 20261126 ZJH 第二批
        QTest::newRow("modbus") << int(PlcTestServer::Kind::Modbus);
    }

    // 20261123 ZJH 检测：受理清 +0；先写数据后置 +50；数值、回复数据、回显、结果码都对
    void detect() {
        QFETCH(int, kind);
        const auto eKind = static_cast<PlcTestServer::Kind>(kind);
        PlcTestServer server(eKind);
        QVERIFY(server.listen());
        TestSink sink;
        Alarms alarms;
        auto pAgent = makeAgent(server, eKind, sink, alarms);
        QVERIFY(pAgent);
        QTRY_VERIFY_WITH_TIMEOUT(pAgent->isConnected(), 3000);
        server.clearWriteLog();
        issue(server, s_nBase, plc::s_nCmdDetect, 1);
        int nEcho = 0;
        int nResult = 0;
        // 20261123 ZJH 先看结果写完前 +0 已被清（受理）
        QTRY_COMPARE_WITH_TIMEOUT(int(server.word(s_nBase + plc::s_nPlcTrigger)), 0, 3000);
        QVERIFY(waitReply(server, s_nBase, nEcho, nResult));
        QCOMPARE(nEcho, plc::s_nCmdDetect);
        QCOMPARE(nResult, 1);
        QCOMPARE(server.dword(s_nBase + plc::s_nReplyData), 1);       // 20261123 ZJH 回拍照号
        QCOMPARE(server.dword(s_nBase + plc::s_nValues), 4012);       // 20261123 ZJH 4.012 ×1000
        QCOMPARE(server.dword(s_nBase + plc::s_nValues + 2), -1500);  // 20261123 ZJH 负数
        QCOMPARE(server.dword(s_nBase + plc::s_nValues + 4), 0);      // 20261123 ZJH 无效项发 0
        // 20261123 ZJH 写的顺序：受理清 +50、清 +0 → 数值（写满 20 项）→ 回复数据 → 回显和结果码 → 最后置 +50
        QList<QPair<int, int>> listWrites;
        for (const auto& pair : server.writeLog()) {
            // 20261123 ZJH 心跳（+48、+49）不算
            if (pair.first != s_nBase + plc::s_nStatus && pair.first != s_nBase2 + plc::s_nStatus) {
                listWrites.append(pair);
            }
        }
        const QList<QPair<int, int>> listWant{
            {s_nBase + plc::s_nVisionTrigger, 1}, {s_nBase + plc::s_nPlcTrigger, 1},
            {s_nBase + plc::s_nValues, 40},       {s_nBase + plc::s_nReplyData, 2},
            {s_nBase + plc::s_nEchoCommand, 3},   {s_nBase + plc::s_nVisionTrigger, 1}};
        QCOMPARE(listWrites, listWant);
        // 20261123 ZJH 交出去的指令
        QCOMPARE(sink.commands().size(), 1);
        QCOMPARE(sink.commands()[0].nStationId, 1);
        QCOMPARE(sink.commands()[0].nParam1, 1);
        QVERIFY(sink.commands()[0].strSerial.isEmpty());  // 20261125 ZJH PLC 没写序列号
        QTRY_COMPARE_WITH_TIMEOUT(pAgent->stats().nAcked, quint64(1), 2000);
        QCOMPARE(alarms.count(QString()), 0);  // 20261123 ZJH 没有报警
    }

    // 20261124 ZJH 一图多件（docs/06 第 7 节）：检测的回复最先写满多件结果区（回复给的字、不足补 0），再写主区；
    // 执行方不回（−4）时整块清 0；查品种等别的指令不碰这块区
    void detectMulti() {
        PlcTestServer server(PlcTestServer::Kind::Mc);
        QVERIFY(server.listen());
        TestSink sink;
        sink.m_listMultiWords = {2, 0, 1, 0, 0x2710, 0, 0x2AF8, 0, 0, 0, 2, 0};
        Alarms alarms;
        const int nWords = 2 + 8 * 3;  // 20261124 ZJH 最多 3 件
        auto pAgent = makeAgent(server, PlcTestServer::Kind::Mc, sink, alarms, 400, nWords);
        QTRY_VERIFY_WITH_TIMEOUT(pAgent->isConnected(), 3000);
        for (int i = 0; i < nWords; ++i) {
            server.setWord(s_nMultiBase + i, 0x5555);  // 20261124 ZJH 上一拍留下的
        }
        server.clearWriteLog();
        issue(server, s_nBase, plc::s_nCmdDetect, 1);
        int nEcho = 0;
        int nResult = 0;
        QVERIFY(waitReply(server, s_nBase, nEcho, nResult));
        QCOMPARE(int(server.word(s_nMultiBase)), 2);
        QCOMPARE(server.dword(s_nMultiBase + 4), 10000);
        QCOMPARE(server.dword(s_nMultiBase + 6), 11000);
        QCOMPARE(int(server.word(s_nMultiBase + 10)), 2);
        QCOMPARE(int(server.word(s_nMultiBase + 12)), 0);  // 20261124 ZJH 回复没给的补 0
        QCOMPARE(int(server.word(s_nMultiBase + nWords - 1)), 0);
        QCOMPARE(int(server.word(s_nMultiBase + nWords)), 0);  // 20261124 ZJH 区外不碰（没写过）
        QList<QPair<int, int>> listWrites;
        for (const auto& pair : server.writeLog()) {
            if (pair.first != s_nBase + plc::s_nStatus && pair.first != s_nBase2 + plc::s_nStatus) {
                listWrites.append(pair);
            }
        }
        QCOMPARE(listWrites.value(2), (QPair<int, int>{s_nMultiBase, nWords}));  // 20261124 ZJH 受理后最先写
        QCOMPARE(listWrites.value(3).first, s_nBase + plc::s_nValues);
        // 20261124 ZJH 查当前品种：不碰多件结果区
        server.clearWriteLog();
        issue(server, s_nBase, plc::s_nCmdQueryRecipe, 0);
        QVERIFY(waitReply(server, s_nBase, nEcho, nResult));
        for (const auto& pair : server.writeLog()) {
            QVERIFY(pair.first != s_nMultiBase);
        }
        // 20261124 ZJH 执行方不回：−4，整块清 0
        sink.m_bSilent = true;
        issue(server, s_nBase, plc::s_nCmdDetect, 1);
        QVERIFY(waitReply(server, s_nBase, nEcho, nResult));
        QCOMPARE(nResult, -4);
        for (int i = 0; i < nWords; ++i) {
            QCOMPARE(int(server.word(s_nMultiBase + i)), 0);
        }
    }

    // 20261123 ZJH 各种指令：参数错、查当前品种、不认识的码、后面几期的码、负数码
    void commands() {
        PlcTestServer server(PlcTestServer::Kind::Mc);
        QVERIFY(server.listen());
        TestSink sink;
        Alarms alarms;
        auto pAgent = makeAgent(server, PlcTestServer::Kind::Mc, sink, alarms);
        QTRY_VERIFY_WITH_TIMEOUT(pAgent->isConnected(), 3000);
        int nEcho = 0;
        int nResult = 0;
        // 20261123 ZJH 拍照号 3 不存在：执行方回 −2
        issue(server, s_nBase, plc::s_nCmdDetect, 3);
        QVERIFY(waitReply(server, s_nBase, nEcho, nResult));
        QCOMPARE(nResult, -2);
        // 20261123 ZJH 查当前品种：+56 写品种号
        issue(server, s_nBase, plc::s_nCmdQueryRecipe, 0);
        QVERIFY(waitReply(server, s_nBase, nEcho, nResult));
        QCOMPARE(nEcho, plc::s_nCmdQueryRecipe);
        QCOMPARE(nResult, 1);
        QCOMPARE(server.dword(s_nBase + plc::s_nReplyData), 7);
        const int nSinkBefore = static_cast<int>(sink.commands().size());
        // 20261123 ZJH 不认识的码、负数码：当场回 −9，不交给执行方
        // 20261126 ZJH 20、30 等蓝膜的码现在认得了（见 filmCommands），这里换成别的没人用的码；
        // 40 ~ 42 是对位的（见 alignCommands）；20261202 ZJH 43 成了对位（全拍），换成 44
        for (const int nCode : {77, 0, -5, 23, 44}) {
            issue(server, s_nBase, nCode, 1);
            QVERIFY(waitReply(server, s_nBase, nEcho, nResult));
            QCOMPARE(nEcho, nCode);
            QCOMPARE(nResult, -9);
        }
        QCOMPARE(int(sink.commands().size()), nSinkBefore);
        // 20261123 ZJH 第二个工位按自己的基址
        issue(server, s_nBase2, plc::s_nCmdReset, 0);
        QVERIFY(waitReply(server, s_nBase2, nEcho, nResult));
        QCOMPARE(nEcho, plc::s_nCmdReset);
        QCOMPARE(sink.commands().back().nStationId, 2);
    }

    // 20261125 ZJH 序列号、腔体号（docs/11 Q19）：检测前 PLC 在 +8 起写 ASCII、参数 2 写腔体号，交出去的指令带着；
    // 写满 20 个字符没有 0 也认；不可打印的字节换成 ?
    void serialAndCavity() {
        PlcTestServer server(PlcTestServer::Kind::Mc);
        QVERIFY(server.listen());
        TestSink sink;
        Alarms alarms;
        auto pAgent = makeAgent(server, PlcTestServer::Kind::Mc, sink, alarms);
        QTRY_VERIFY_WITH_TIMEOUT(pAgent->isConnected(), 3000);
        const QList<quint16> listSerial = plc::encodeAsciiWords(QStringLiteral("W62CPF206A0202"), plc::s_nSerialWords);
        for (int i = 0; i < listSerial.size(); ++i) {
            server.setWord(s_nBase + plc::s_nSerial + i, listSerial[i]);
        }
        server.setDword(s_nBase + plc::s_nParam2, 4);
        issue(server, s_nBase, plc::s_nCmdDetect, 1);
        int nEcho = 0;
        int nResult = 0;
        QVERIFY(waitReply(server, s_nBase, nEcho, nResult));
        QCOMPARE(sink.commands().back().strSerial, QStringLiteral("W62CPF206A0202"));
        QCOMPARE(sink.commands().back().nParam2, 4);
        // 20261125 ZJH 编解码：写满不带 0、首尾空格去掉、不可打印的换 ?
        QCOMPARE(plc::decodeAsciiWords(plc::encodeAsciiWords(QStringLiteral("ABCDEFGHIJKLMNOPQRST"), 10), 0, 10),
                 QStringLiteral("ABCDEFGHIJKLMNOPQRST"));
        QCOMPARE(plc::decodeAsciiWords(plc::encodeAsciiWords(QStringLiteral("  AB  "), 10), 0, 10),
                 QStringLiteral("AB"));
        QCOMPARE(plc::decodeAsciiWords({quint16(0x0141), quint16(0x0042)}, 0, 2), QStringLiteral("A?B"));
    }

    // 20261125 ZJH 指令码改过（检测 10 → 1）：PLC 发 1 交出去的是检测，回显写 1；再发 10 不认识回 −9
    void siteCommandCodes() {
        PlcTestServer server(PlcTestServer::Kind::Mc);
        QVERIFY(server.listen());
        TestSink sink;
        Alarms alarms;
        const QMap<int, int> mapCodes{{plc::s_nCmdDetect, 1}, {plc::s_nCmdReset, 77}};
        auto pAgent = makeAgent(server, PlcTestServer::Kind::Mc, sink, alarms, 10000, 0, mapCodes);
        QTRY_VERIFY_WITH_TIMEOUT(pAgent->isConnected(), 3000);
        int nEcho = 0;
        int nResult = 0;
        issue(server, s_nBase, 1, 1);
        QVERIFY(waitReply(server, s_nBase, nEcho, nResult));
        QCOMPARE(nEcho, 1);
        QCOMPARE(nResult, 1);
        QCOMPARE(sink.commands().back().nCode, plc::s_nCmdDetect);
        QCOMPARE(sink.commands().back().nSiteCode, 1);
        const int nSinkBefore = static_cast<int>(sink.commands().size());
        issue(server, s_nBase, plc::s_nCmdDetect, 1);
        QVERIFY(waitReply(server, s_nBase, nEcho, nResult));
        QCOMPARE(nEcho, plc::s_nCmdDetect);
        QCOMPARE(nResult, -9);
        QCOMPARE(int(sink.commands().size()), nSinkBefore);
    }

    // 20261126 ZJH 对位的指令（docs/17 第 4 节）：工位设了当前角度才读它；三条指令的回复总是写满 4 个双字
    // （失败的回复不留着上一次的补偿量）；没设当前角度的工位照样交出去（bHasTheta 为 false）
    void alignCommands() {
        PlcTestServer server(PlcTestServer::Kind::Mc);
        QVERIFY(server.listen());
        TestSink sink;
        Alarms alarms;
        PlcHandshake hs;
        hs.nAxis = plc::s_nAxis;
        hs.nAxisTheta = plc::s_nAxisTheta;
        auto pAgent = makeAgent(server, PlcTestServer::Kind::Mc, sink, alarms, 10000, 0, {}, hs);
        QTRY_VERIFY_WITH_TIMEOUT(pAgent->isConnected(), 3000);
        int nEcho = 0;
        int nResult = 0;
        // 20261126 ZJH 对位：当前轴位 (1.5, −2.25)、当前角度 0.75° ×1000
        server.setDword(s_nBase + plc::s_nAxis, 1500);
        server.setDword(s_nBase + plc::s_nAxis + 2, -2250);
        server.setDword(s_nBase + plc::s_nAxisTheta, 750);
        issue(server, s_nBase, plc::s_nCmdAlign, 1);
        QVERIFY(waitReply(server, s_nBase, nEcho, nResult));
        QCOMPARE(nEcho, plc::s_nCmdAlign);
        QCOMPARE(nResult, 1);
        PlcCommand command = sink.commands().back();
        QCOMPARE(command.nCode, plc::s_nCmdAlign);
        QVERIFY(command.bHasAxis && command.bHasTheta);
        QCOMPARE(command.nAxisX, 1500);
        QCOMPARE(command.nAxisY, -2250);
        QCOMPARE(command.nAxisT, 750);
        QCOMPARE(server.dword(s_nBase + plc::s_nReplyData), 123);
        QCOMPARE(server.dword(s_nBase + plc::s_nReplyData + 2), -456);
        QCOMPARE(server.dword(s_nBase + plc::s_nReplyData + 4), 750);
        QCOMPARE(server.dword(s_nBase + plc::s_nReplyData + 6), 1);
        // 20261126 ZJH 对位标定开始：101、三个双字，第四个写 0（不留上一条的“到位”）
        server.setDword(s_nBase + plc::s_nParam2, 2);
        issue(server, s_nBase, plc::s_nCmdAlignCalibStart, 1);
        QVERIFY(waitReply(server, s_nBase, nEcho, nResult));
        QCOMPARE(nEcho, plc::s_nCmdAlignCalibStart);
        QCOMPARE(nResult, 101);
        QCOMPARE(sink.commands().back().nParam2, 2);
        QCOMPARE(server.dword(s_nBase + plc::s_nReplyData), 4200);
        QCOMPARE(server.dword(s_nBase + plc::s_nReplyData + 2), -3800);
        QCOMPARE(server.dword(s_nBase + plc::s_nReplyData + 4), 2000);
        QCOMPARE(server.dword(s_nBase + plc::s_nReplyData + 6), 0);
        // 20261126 ZJH 对位走位完成回 −5、不带数据：回复区四个双字全清成 0
        issue(server, s_nBase, plc::s_nCmdAlignCalibStep, 1);
        QVERIFY(waitReply(server, s_nBase, nEcho, nResult));
        QCOMPARE(nEcho, plc::s_nCmdAlignCalibStep);
        QCOMPARE(nResult, -5);
        for (int i = 0; i < 4; ++i) {
            QCOMPARE(server.dword(s_nBase + plc::s_nReplyData + 2 * i), 0);
        }
        // 20261126 ZJH 工位 2 没设当前轴位、当前角度：对位照样交出去，bHasAxis / bHasTheta 为 false
        server.setDword(s_nBase2 + plc::s_nAxisTheta, 999);
        issue(server, s_nBase2, plc::s_nCmdAlign, 1);
        QVERIFY(waitReply(server, s_nBase2, nEcho, nResult));
        command = sink.commands().back();
        QCOMPARE(command.nStationId, 2);
        QVERIFY(!command.bHasAxis && !command.bHasTheta);
        QCOMPARE(command.nAxisT, 0);
    }

    // 20261126 ZJH 蓝膜的指令（docs/09 第 7 节）：工位设了当前轴位才读它；回复数据几个双字连着写；
    // 没设当前轴位的工位照样交出去（bHasAxis 为 false）；高字在前的工位轴位、回复数据都按高字在前
    void filmCommands() {
        PlcTestServer server(PlcTestServer::Kind::Mc);
        QVERIFY(server.listen());
        TestSink sink;
        Alarms alarms;
        PlcHandshake hs;
        hs.nAxis = plc::s_nAxis;
        auto pAgent = makeAgent(server, PlcTestServer::Kind::Mc, sink, alarms, 10000, 0, {}, hs);
        QTRY_VERIFY_WITH_TIMEOUT(pAgent->isConnected(), 3000);
        int nEcho = 0;
        int nResult = 0;
        // 20261126 ZJH 拍角：参数 2 = 角号，当前轴位 (30.123, −4.5) ×1000
        server.setDword(s_nBase + plc::s_nAxis, 30123);
        server.setDword(s_nBase + plc::s_nAxis + 2, -4500);
        server.setDword(s_nBase + plc::s_nParam2, 3);
        issue(server, s_nBase, plc::s_nCmdCorner, 1);
        QVERIFY(waitReply(server, s_nBase, nEcho, nResult));
        QCOMPARE(nEcho, plc::s_nCmdCorner);
        QCOMPARE(nResult, 1);
        PlcCommand command = sink.commands().back();
        QCOMPARE(command.nCode, plc::s_nCmdCorner);
        QCOMPARE(command.nParam2, 3);
        QVERIFY(command.bHasAxis);
        QCOMPARE(command.nAxisX, 30123);
        QCOMPARE(command.nAxisY, -4500);
        QCOMPARE(server.dword(s_nBase + plc::s_nReplyData), 30124);
        QCOMPARE(server.dword(s_nBase + plc::s_nReplyData + 2), -4501);
        // 20261126 ZJH 取下一颗：+56 ~ +63 四个双字
        issue(server, s_nBase, plc::s_nCmdPickNext, 1);
        QVERIFY(waitReply(server, s_nBase, nEcho, nResult));
        QCOMPARE(nResult, 1);
        QCOMPARE(server.dword(s_nBase + plc::s_nReplyData), 12);
        QCOMPARE(server.dword(s_nBase + plc::s_nReplyData + 2), 34567);
        QCOMPARE(server.dword(s_nBase + plc::s_nReplyData + 4), -8901);
        QCOMPARE(server.dword(s_nBase + plc::s_nReplyData + 6), 188);
        // 20261126 ZJH 标定开始：结果码 101、目标两个双字
        issue(server, s_nBase, plc::s_nCmdCalibStart, 1);
        QVERIFY(waitReply(server, s_nBase, nEcho, nResult));
        QCOMPARE(nResult, 101);
        QCOMPARE(server.dword(s_nBase + plc::s_nReplyData), 8000);
        QCOMPARE(server.dword(s_nBase + plc::s_nReplyData + 2), 38000);
        // 20261126 ZJH 走位完成、取失败也交出去（不回 −9）
        for (const int nCode : {plc::s_nCmdCalibStep, plc::s_nCmdPickFail}) {
            issue(server, s_nBase, nCode, 1);
            QVERIFY(waitReply(server, s_nBase, nEcho, nResult));
            QCOMPARE(nEcho, nCode);
            QCOMPARE(nResult, 1);
            QCOMPARE(sink.commands().back().nCode, nCode);
        }
        // 20261126 ZJH 工位 2 没设当前轴位：不读它
        server.setDword(s_nBase2 + plc::s_nAxis, 777);
        issue(server, s_nBase2, plc::s_nCmdPickNext, 1);
        QVERIFY(waitReply(server, s_nBase2, nEcho, nResult));
        command = sink.commands().back();
        QCOMPARE(command.nStationId, 2);
        QVERIFY(!command.bHasAxis);
        QCOMPARE(command.nAxisX, 0);
        pAgent.reset();
        // 20261126 ZJH 高字在前、轴位挪到 +30
        PlcHandshake hsHigh;
        hsHigh.nAxis = 30;
        hsHigh.bHighWordFirst = true;
        auto pAgentHigh = makeAgent(server, PlcTestServer::Kind::Mc, sink, alarms, 10000, 0, {}, hsHigh);
        QTRY_VERIFY_WITH_TIMEOUT(pAgentHigh->isConnected(), 3000);
        server.setWord(s_nBase + 30, 0x0001);  // 20261126 ZJH X = 0x00012345，高字在前
        server.setWord(s_nBase + 31, 0x2345);
        server.setWord(s_nBase + 32, 0xFFFF);  // 20261126 ZJH Y = −2
        server.setWord(s_nBase + 33, 0xFFFE);
        server.setWord(s_nBase + plc::s_nParam1, 0);  // 20261126 ZJH 参数 1 = 1，高字在前
        server.setWord(s_nBase + plc::s_nParam1 + 1, 1);
        server.setWord(s_nBase + plc::s_nCommand, plc::s_nCmdCorner);
        server.setWord(s_nBase + plc::s_nPlcTrigger, 1);
        QVERIFY(waitReply(server, s_nBase, nEcho, nResult));
        command = sink.commands().back();
        QCOMPARE(command.nParam1, 1);
        QCOMPARE(command.nAxisX, 0x00012345);
        QCOMPARE(command.nAxisY, -2);
        QCOMPARE(int(server.word(s_nBase + plc::s_nReplyData)), 0x0001);      // 20261126 ZJH X + 1 = 0x00012346 的高字
        QCOMPARE(int(server.word(s_nBase + plc::s_nReplyData + 1)), 0x2346);  // 20261126 ZJH 低字
    }

    // 20261125 ZJH 握手区整套挪开、双字高字在前（docs/11 Q5b / Q5d）：按新地址收指令、拆参数、读序列号，
    // 按新地址回数值、回复数据、回显、结果码、视觉触发；心跳写到新状态位
    void movedHandshake() {
        PlcTestServer server(PlcTestServer::Kind::Mc);
        QVERIFY(server.listen());
        TestSink sink;
        Alarms alarms;
        PlcHandshake hs;
        hs.nTrigger = 10;
        hs.nCommand = 11;
        hs.nParam1 = 12;
        hs.nParam2 = 14;
        hs.nSerial = 16;
        hs.nSerialWords = 4;
        hs.nStatus = 30;
        hs.nHeartbeat = 35;
        hs.nVisionTrigger = 31;
        hs.nEcho = 32;
        hs.nResult = 33;
        hs.nReplyData = 36;
        hs.nValues = 40;
        hs.bHighWordFirst = true;
        QString strErr;
        QVERIFY2(plc::checkHandshake(hs, strErr), qPrintable(strErr));
        auto pAgent = makeAgent(server, PlcTestServer::Kind::Mc, sink, alarms, 10000, 0, {}, hs);
        QTRY_VERIFY_WITH_TIMEOUT(pAgent->isConnected(), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(server.word(s_nBase + 30) != 0, 3000);  // 20261125 ZJH 心跳写到新状态位
        const QList<quint16> listSerial = plc::encodeAsciiWords(QStringLiteral("AB12"), 4);
        for (int i = 0; i < 4; ++i) {
            server.setWord(s_nBase + 16 + i, listSerial[i]);
        }
        // 20261125 ZJH 参数 1 = 1（高字在前：+12 = 0、+13 = 1），参数 2 = 0x00020003
        server.setWord(s_nBase + 12, 0);
        server.setWord(s_nBase + 13, 1);
        server.setWord(s_nBase + 14, 0x0002);
        server.setWord(s_nBase + 15, 0x0003);
        server.setWord(s_nBase + 11, plc::s_nCmdDetect);
        server.setWord(s_nBase + 10, 1);
        QTRY_COMPARE_WITH_TIMEOUT(int(server.word(s_nBase + 31)), 1, 3000);
        QCOMPARE(sink.commands().back().nParam1, 1);
        QCOMPARE(sink.commands().back().nParam2, 0x00020003);
        QCOMPARE(sink.commands().back().strSerial, QStringLiteral("AB12"));
        QCOMPARE(int(server.word(s_nBase + 10)), 0);                  // 20261125 ZJH 受理清了新触发位
        QCOMPARE(int(server.word(s_nBase + 32)), plc::s_nCmdDetect);  // 20261125 ZJH 回显
        QCOMPARE(int(server.word(s_nBase + 33)), 1);                  // 20261125 ZJH 结果码
        QCOMPARE(plc::joinDword(server.word(s_nBase + 36), server.word(s_nBase + 37), true), 1);  // 20261125 ZJH 回复
        QCOMPARE(plc::joinDword(server.word(s_nBase + 40), server.word(s_nBase + 41), true), 4012);
        QCOMPARE(plc::joinDword(server.word(s_nBase + 42), server.word(s_nBase + 43), true), -1500);
        QCOMPARE(int(server.word(s_nBase + plc::s_nVisionTrigger)), 0);  // 20261125 ZJH 老地址没碰
    }

    // 20261123 ZJH 执行方一直不回：到点回 −4 并报警；迟到的回复丢掉，不影响下一条
    void replyTimeout() {
        PlcTestServer server(PlcTestServer::Kind::Mc);
        QVERIFY(server.listen());
        TestSink sink;
        sink.m_bSilent = true;
        Alarms alarms;
        auto pAgent = makeAgent(server, PlcTestServer::Kind::Mc, sink, alarms, 300);
        QTRY_VERIFY_WITH_TIMEOUT(pAgent->isConnected(), 3000);
        issue(server, s_nBase, plc::s_nCmdDetect, 1);
        int nEcho = 0;
        int nResult = 0;
        QVERIFY(waitReply(server, s_nBase, nEcho, nResult));
        QCOMPARE(nResult, -4);
        QCOMPARE(alarms.count(QStringLiteral("没做完")), 1);
    }

    // 20261123 ZJH 回复写出去以后报一次用时：受理到写回的总用时（含执行方做的 80 ms）、回写那一段
    void writtenTimes() {
        PlcTestServer server(PlcTestServer::Kind::Mc);
        QVERIFY(server.listen());
        TestSink sink;
        sink.m_nDelayMs = 80;
        Alarms alarms;
        auto pAgent = makeAgent(server, PlcTestServer::Kind::Mc, sink, alarms);
        QTRY_VERIFY_WITH_TIMEOUT(pAgent->isConnected(), 3000);
        issue(server, s_nBase, plc::s_nCmdDetect, 1);
        int nEcho = 0;
        int nResult = 0;
        QVERIFY(waitReply(server, s_nBase, nEcho, nResult));
        QCOMPARE(nResult, 1);
        QTRY_VERIFY_WITH_TIMEOUT(!sink.written().isEmpty(), 2000);
        const QList<QPair<double, double>> listWritten = sink.written();
        QCOMPARE(listWritten.size(), 1);
        QVERIFY2(listWritten[0].first >= 80, qPrintable(QString::number(listWritten[0].first)));
        QVERIFY(listWritten[0].second >= 0);
        QVERIFY(listWritten[0].second <= listWritten[0].first - 80);
    }

    // 20261123 ZJH 回复不留上一条的数：失败的检测 +56 照样回拍照号，+60 起 20 项都写 0
    void noStaleReply() {
        PlcTestServer server(PlcTestServer::Kind::Mc);
        QVERIFY(server.listen());
        TestSink sink;
        sink.m_bSilent = true;
        Alarms alarms;
        auto pAgent = makeAgent(server, PlcTestServer::Kind::Mc, sink, alarms, 300);
        QTRY_VERIFY_WITH_TIMEOUT(pAgent->isConnected(), 3000);
        server.setDword(s_nBase + plc::s_nReplyData, 77);  // 20261123 ZJH 上一条留下的
        server.setDword(s_nBase + plc::s_nValues, 999);
        server.setDword(s_nBase + plc::s_nValues + 38, 999);  // 20261123 ZJH 第 20 项
        issue(server, s_nBase, plc::s_nCmdDetect, 3);
        int nEcho = 0;
        int nResult = 0;
        QVERIFY(waitReply(server, s_nBase, nEcho, nResult));
        QCOMPARE(nResult, -4);
        QCOMPARE(server.dword(s_nBase + plc::s_nReplyData), 3);
        QCOMPARE(server.dword(s_nBase + plc::s_nValues), 0);
        QCOMPARE(server.dword(s_nBase + plc::s_nValues + 38), 0);
    }

    // 20261126 ZJH 第二批协议（待确认 B1、B2）的连接层：半包加粘包照常握手；PLC 拒一次连接照用；
    // 超出一次上限自动拆开（Modbus 一次 123 个）；地址写不进请求的不发、连接照用
    void secondBatchLink_data() {
        QTest::addColumn<int>("kind");
        QTest::newRow("mc3eascii") << int(PlcTestServer::Kind::McAscii);
        QTest::newRow("modbus") << int(PlcTestServer::Kind::Modbus);
    }

    void secondBatchLink() {
        QFETCH(int, kind);
        const auto eKind = static_cast<PlcTestServer::Kind>(kind);
        PlcTestServer server(eKind);
        QVERIFY(server.listen());
        TestSink sink;
        Alarms alarms;
        auto pAgent = makeAgent(server, eKind, sink, alarms);
        QVERIFY(pAgent);
        QTRY_VERIFY_WITH_TIMEOUT(pAgent->isConnected(), 3000);
        // 20261126 ZJH 半包 + 粘包：检测照常回
        server.setSplitReplies(true);
        server.setStickyGarbage(true);
        issue(server, s_nBase, plc::s_nCmdDetect, 1);
        int nEcho = 0;
        int nResult = 0;
        QVERIFY(waitReply(server, s_nBase, nEcho, nResult));
        QCOMPARE(nEcho, plc::s_nCmdDetect);
        QCOMPARE(nResult, 1);
        QCOMPARE(server.dword(s_nBase + plc::s_nValues + 2), -1500);
        server.setSplitReplies(false);
        server.setStickyGarbage(false);
        // 20261126 ZJH PLC 拒一次（只有 60000 个寄存器）：这一次失败、原因带码，连接照用
        QList<quint16> listOut;
        QString strErr;
        server.setRegisterLimit(60000);
        QVERIFY(!pAgent->readWords(59990, 20, listOut, strErr));
        QVERIFY2(strErr.contains(eKind == PlcTestServer::Kind::Modbus ? QStringLiteral("异常码 02")
                                                                      : QStringLiteral("C056")),
                 qPrintable(strErr));
        QVERIFY(pAgent->isConnected());
        QVERIFY2(pAgent->readWords(59980, 20, listOut, strErr), qPrintable(strErr));
        // 20261126 ZJH 大块读写：拆开
        QList<quint16> listBig;
        for (int i = 0; i < 1000; ++i) {
            listBig.append(static_cast<quint16>(i * 61));
        }
        QVERIFY2(pAgent->writeWords(10000, listBig, strErr), qPrintable(strErr));
        QVERIFY2(pAgent->readWords(10000, 1000, listOut, strErr), qPrintable(strErr));
        QCOMPARE(listOut, listBig);
        QCOMPARE(server.word(10999), quint16(999 * 61));
        // 20261126 ZJH Modbus 地址超 65535：不发，原因说清，连接照用
        if (eKind == PlcTestServer::Kind::Modbus) {
            QVERIFY(!pAgent->readWords(65530, 10, listOut, strErr));
            // 20261203 ZJH 原因是这边查出来的（“超出……范围”、写着最后一个地址 HR65539），不是发出去以后 PLC 回的异常码：
            // 发了的话假 PLC 回的是异常 02，原因里是“异常码”
            QVERIFY2(strErr.contains(QStringLiteral("超出")) && strErr.contains(QStringLiteral("HR65539")) &&
                         strErr.contains(QStringLiteral("65535")) && !strErr.contains(QStringLiteral("异常码")),
                     qPrintable(strErr));
            QVERIFY(pAgent->isConnected());
        }
        QCOMPARE(alarms.count(QStringLiteral("断开")), 0);
    }

    // 20261123 ZJH 停掉通讯线程时还有指令在做：回 −3，PLC 不会等不到
    void stopAnswersPending() {
        PlcTestServer server(PlcTestServer::Kind::Kv);
        QVERIFY(server.listen());
        TestSink sink;
        sink.m_bSilent = true;
        Alarms alarms;
        auto pAgent = makeAgent(server, PlcTestServer::Kind::Kv, sink, alarms);
        QTRY_VERIFY_WITH_TIMEOUT(pAgent->isConnected(), 3000);
        issue(server, s_nBase, plc::s_nCmdDetect, 1);
        QTRY_COMPARE_WITH_TIMEOUT(sink.commands().size(), 1, 3000);
        pAgent->stop();
        QCOMPARE(int(server.word(s_nBase + plc::s_nVisionTrigger)), 1);
        QCOMPARE(int(static_cast<qint16>(server.word(s_nBase + plc::s_nResultCode))), -3);
    }

    // 20261123 ZJH PLC 拒了一次读（结束码）：这一次失败，连接照用，不报断开
    void rejectedKeepsLink() {
        PlcTestServer server(PlcTestServer::Kind::Mc);
        QVERIFY(server.listen());
        TestSink sink;
        Alarms alarms;
        auto pAgent = makeAgent(server, PlcTestServer::Kind::Mc, sink, alarms);
        QTRY_VERIFY_WITH_TIMEOUT(pAgent->isConnected(), 3000);
        QList<quint16> listOut;
        QString strErr;
        QVERIFY(!pAgent->readWords(65530, 20, listOut, strErr));  // 20261123 ZJH 超出 D 区
        QVERIFY2(strErr.contains(QStringLiteral("C056")), qPrintable(strErr));
        QVERIFY(pAgent->isConnected());
        QCOMPARE(alarms.count(QStringLiteral("断开")), 0);
        QVERIFY(pAgent->readWords(5000, 2, listOut, strErr));
    }

    // 20261123 ZJH PLC 不清 +50：ackTimeoutMs 后报警，下一条照常受理
    void ackTimeout() {
        PlcTestServer server(PlcTestServer::Kind::Kv);
        QVERIFY(server.listen());
        TestSink sink;
        Alarms alarms;
        auto pAgent = makeAgent(server, PlcTestServer::Kind::Kv, sink, alarms);
        QTRY_VERIFY_WITH_TIMEOUT(pAgent->isConnected(), 3000);
        issue(server, s_nBase, plc::s_nCmdReset, 0);
        QTRY_COMPARE_WITH_TIMEOUT(int(server.word(s_nBase + plc::s_nVisionTrigger)), 1, 3000);
        // 20261123 ZJH 不取走
        QTRY_COMPARE_WITH_TIMEOUT(alarms.count(QStringLiteral("没取走")), 1, 3000);
        QCOMPARE(pAgent->stats().nAckTimeouts, quint64(1));
        // 20261123 ZJH 下一条照常
        issue(server, s_nBase, plc::s_nCmdQueryRecipe, 0);
        QTRY_COMPARE_WITH_TIMEOUT(int(server.word(s_nBase + plc::s_nEchoCommand)), plc::s_nCmdQueryRecipe, 3000);
    }

    // 20261123 ZJH 上一条还在做时 PLC 又置了触发：不清它，回完再受理，不丢
    void queuedTrigger() {
        PlcTestServer server(PlcTestServer::Kind::Mc);
        QVERIFY(server.listen());
        TestSink sink;
        sink.m_nDelayMs = 200;
        Alarms alarms;
        auto pAgent = makeAgent(server, PlcTestServer::Kind::Mc, sink, alarms);
        QTRY_VERIFY_WITH_TIMEOUT(pAgent->isConnected(), 3000);
        issue(server, s_nBase, plc::s_nCmdDetect, 1);
        QTRY_COMPARE_WITH_TIMEOUT(int(server.word(s_nBase + plc::s_nPlcTrigger)), 0,
                                  3000);                    // 20261123 ZJH 第一条受理了
        issue(server, s_nBase, plc::s_nCmdQueryRecipe, 0);  // 20261123 ZJH 第一条还在做
        QTest::qWait(80);
        QCOMPARE(int(server.word(s_nBase + plc::s_nPlcTrigger)), 1);  // 20261123 ZJH 没受理第二条
        int nEcho = 0;
        int nResult = 0;
        QVERIFY(waitReply(server, s_nBase, nEcho, nResult));
        // 20261123 ZJH 回的是第一条（第二条的指令码已覆盖 +2，但受理时读的是第一条）
        QCOMPARE(nEcho, plc::s_nCmdDetect);
        QVERIFY(waitReply(server, s_nBase, nEcho, nResult));
        QCOMPARE(nEcho, plc::s_nCmdQueryRecipe);
        QCOMPARE(sink.commands().size(), 2);
    }

    // 20261123 ZJH 协议故障：半包、粘包、错误码、回复超时、PLC 中途断开、PLC 关了再开；都报失败、自动重连
    void faults() {
        PlcTestServer server(PlcTestServer::Kind::Mc);
        QVERIFY(server.listen());
        TestSink sink;
        Alarms alarms;
        auto pAgent = makeAgent(server, PlcTestServer::Kind::Mc, sink, alarms);
        QTRY_VERIFY_WITH_TIMEOUT(pAgent->isConnected(), 3000);
        int nEcho = 0;
        int nResult = 0;
        // 20261123 ZJH 半包：回复拆两半照样能用
        server.setSplitReplies(true);
        issue(server, s_nBase, plc::s_nCmdDetect, 1);
        QVERIFY(waitReply(server, s_nBase, nEcho, nResult));
        QCOMPARE(nResult, 1);
        server.setSplitReplies(false);
        // 20261123 ZJH 粘包：回复后面带垃圾，下一次请求前清掉
        server.setStickyGarbage(true);
        issue(server, s_nBase, plc::s_nCmdQueryRecipe, 0);
        QVERIFY(waitReply(server, s_nBase, nEcho, nResult));
        QCOMPARE(nEcho, plc::s_nCmdQueryRecipe);
        server.setStickyGarbage(false);
        QCOMPARE(alarms.count(QStringLiteral("断开")), 0);
        // 20261123 ZJH 错误码：断开、报警、1 秒内重连
        server.failNextRequest();
        QTRY_COMPARE_WITH_TIMEOUT(alarms.count(QStringLiteral("断开")), 1, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(pAgent->isConnected(), 3000);
        QCOMPARE(alarms.count(QStringLiteral("重连上")), 1);
        // 20261123 ZJH 回复超时：超过 300 ms 才回
        server.setReplyDelayMs(600);
        QTRY_COMPARE_WITH_TIMEOUT(alarms.count(QStringLiteral("断开")), 2, 3000);
        QVERIFY(pAgent->lastError().contains(QStringLiteral("超时")));
        server.setReplyDelayMs(0);
        QTRY_COMPARE_WITH_TIMEOUT(alarms.count(QStringLiteral("重连上")), 2, 3000);
        // 20261123 ZJH PLC 中途断开（踢掉客户端）
        server.kickClients();
        QTRY_COMPARE_WITH_TIMEOUT(alarms.count(QStringLiteral("断开")), 3, 3000);
        QTRY_COMPARE_WITH_TIMEOUT(alarms.count(QStringLiteral("重连上")), 3, 3000);
        // 20261123 ZJH PLC 关了：一直连不上，只报一次；开了再连上
        const quint16 nPort = server.port();
        server.close();
        QTRY_COMPARE_WITH_TIMEOUT(alarms.count(QStringLiteral("断开")), 4, 3000);
        QTest::qWait(2500);  // 20261123 ZJH 重连失败两次
        QCOMPARE(alarms.count(QStringLiteral("断开")), 4);
        QVERIFY(!pAgent->isConnected());
        QVERIFY(server.listen(nPort));
        QTRY_COMPARE_WITH_TIMEOUT(alarms.count(QStringLiteral("重连上")), 4, 3000);
        // 20261123 ZJH 重连后照常
        issue(server, s_nBase, plc::s_nCmdDetect, 1);
        QVERIFY(waitReply(server, s_nBase, nEcho, nResult));
        QCOMPARE(nResult, 1);
        QCOMPARE(pAgent->stats().nReconnects, quint64(4));
    }

    // 20261123 ZJH 断开时还没写出去的回复：重连上接着写
    void replyAfterReconnect() {
        PlcTestServer server(PlcTestServer::Kind::Mc);
        QVERIFY(server.listen());
        TestSink sink;
        sink.m_nDelayMs = 400;
        Alarms alarms;
        auto pAgent = makeAgent(server, PlcTestServer::Kind::Mc, sink, alarms);
        QTRY_VERIFY_WITH_TIMEOUT(pAgent->isConnected(), 3000);
        issue(server, s_nBase, plc::s_nCmdDetect, 1);
        QTRY_COMPARE_WITH_TIMEOUT(int(server.word(s_nBase + plc::s_nPlcTrigger)), 0, 3000);
        const quint16 nPort = server.port();
        server.close();  // 20261123 ZJH 执行中 PLC 掉了
        QTRY_COMPARE_WITH_TIMEOUT(alarms.count(QStringLiteral("断开")), 1, 3000);
        QTest::qWait(500);  // 20261123 ZJH 回复已回来，写不出去
        QVERIFY(server.listen(nPort));
        int nEcho = 0;
        int nResult = 0;
        QVERIFY(waitReply(server, s_nBase, nEcho, nResult));
        QCOMPARE(nEcho, plc::s_nCmdDetect);
        QCOMPARE(nResult, 1);
    }

    // 20261123 ZJH PLC 不在线时建立、停止都不卡（停止不超过 1 秒）
    void noPlcDoesNotBlock() {
        PlcTestServer server(PlcTestServer::Kind::Kv);
        QVERIFY(server.listen());
        const quint16 nPort = server.port();
        server.close();  // 20261123 ZJH 端口没人听
        TestSink sink;
        Alarms alarms;
        QElapsedTimer timer;
        timer.start();
        {
            const PlcSettings settings = settingsFor(PlcTestServer::Kind::Kv, nPort);
            QString strErr;
            PlcAgent agent(makePlcLink(settings, strErr), settings, {{1, s_nBase, QStringLiteral("工位1")}}, sink);
            agent.setAlarmCallback([&alarms](const QString& strText) { alarms.add(strText); });
            agent.start();
            QTRY_COMPARE_WITH_TIMEOUT(alarms.count(QStringLiteral("连不上")), 1, 3000);
            QList<quint16> listOut;
            QVERIFY(!agent.readWords(s_nBase, 1, listOut, strErr));  // 20261123 ZJH 手动读：直接失败
            QVERIFY(strErr.contains(QStringLiteral("没连上")));
        }
        QVERIFY2(timer.elapsed() < 3000, qPrintable(QString::number(timer.elapsed())));
    }

    // 20261123 ZJH 心跳：+49 每秒加 1；+48 跟视觉状态；停止时写“退出”
    void heartbeat() {
        PlcTestServer server(PlcTestServer::Kind::Kv);
        QVERIFY(server.listen());
        TestSink sink;
        Alarms alarms;
        auto pAgent = makeAgent(server, PlcTestServer::Kind::Kv, sink, alarms);
        QTRY_VERIFY_WITH_TIMEOUT(pAgent->isConnected(), 3000);
        QTRY_COMPARE_WITH_TIMEOUT(int(server.word(s_nBase + plc::s_nStatus)), plc::s_nStateStopped, 2000);
        const int nBeat = server.word(s_nBase + plc::s_nHeartbeat);
        QTRY_VERIFY_WITH_TIMEOUT(server.word(s_nBase + plc::s_nHeartbeat) >= nBeat + 2, 3500);
        QCOMPARE(server.word(s_nBase2 + plc::s_nHeartbeat), server.word(s_nBase + plc::s_nHeartbeat));
        pAgent->setVisionState(plc::s_nStateRunning);
        QTRY_COMPARE_WITH_TIMEOUT(int(server.word(s_nBase + plc::s_nStatus)), plc::s_nStateRunning, 500);
        pAgent->stop();
        QCOMPARE(int(server.word(s_nBase + plc::s_nStatus)), plc::s_nStateExit);
        QCOMPARE(int(server.word(s_nBase2 + plc::s_nStatus)), plc::s_nStateExit);
    }

    // 20261123 ZJH 界面手动读写走通讯线程
    void manualReadWrite() {
        PlcTestServer server(PlcTestServer::Kind::Mc);
        QVERIFY(server.listen());
        TestSink sink;
        Alarms alarms;
        auto pAgent = makeAgent(server, PlcTestServer::Kind::Mc, sink, alarms);
        QTRY_VERIFY_WITH_TIMEOUT(pAgent->isConnected(), 3000);
        QString strErr;
        QVERIFY2(pAgent->writeWords(5000, {11, 22, 33}, strErr), qPrintable(strErr));
        QCOMPARE(int(server.word(5001)), 22);
        server.setWord(5003, 44);
        QList<quint16> listOut;
        QVERIFY(pAgent->readWords(5000, 4, listOut, strErr));
        QCOMPARE(listOut, QList<quint16>({11, 22, 33, 44}));
        // 20261123 ZJH 一次超过 960 点：自动拆开
        QList<quint16> listBig;
        for (int i = 0; i < 2000; ++i) {
            listBig.append(static_cast<quint16>(i));
        }
        QVERIFY(pAgent->writeWords(10000, listBig, strErr));
        QVERIFY(pAgent->readWords(10000, 2000, listOut, strErr));
        QCOMPARE(listOut, listBig);
    }

    // 20261123 ZJH 进程内假 PLC 也走同一套握手；假 PLC 掉线、上线
    void fakePlc() {
        FakePlc::instance().clear();
        FakePlc::instance().setOnlineForTest(true);
        PlcSettings settings;
        settings.strKind = QStringLiteral("fake");
        QString strErr;
        TestSink sink;
        Alarms alarms;
        PlcAgent agent(makePlcLink(settings, strErr), settings, {{1, s_nBase, QStringLiteral("工位1")}}, sink);
        agent.setAlarmCallback([&alarms](const QString& strText) { alarms.add(strText); });
        agent.start();
        QTRY_VERIFY_WITH_TIMEOUT(agent.isConnected(), 2000);
        FakePlc::instance().write(s_nBase + plc::s_nParam1, 1);
        FakePlc::instance().write(s_nBase + plc::s_nCommand, plc::s_nCmdDetect);
        FakePlc::instance().write(s_nBase + plc::s_nPlcTrigger, 1);
        QTRY_COMPARE_WITH_TIMEOUT(FakePlc::instance().read(s_nBase + plc::s_nVisionTrigger), 1, 2000);
        QCOMPARE(FakePlc::instance().read(s_nBase + plc::s_nResultCode), 1);
        QCOMPARE(FakePlc::instance().read(s_nBase + plc::s_nValues), 4012);
        QCOMPARE(FakePlc::instance().read(s_nBase + plc::s_nValues + 2),
                 qint32(static_cast<qint16>(quint16(0xFA24))));  // 20261123 ZJH −1500 的低字按有符号存
        FakePlc::instance().setOnlineForTest(false);
        QTRY_COMPARE_WITH_TIMEOUT(alarms.count(QStringLiteral("断开")), 1, 2000);
        FakePlc::instance().setOnlineForTest(true);
        QTRY_COMPARE_WITH_TIMEOUT(alarms.count(QStringLiteral("重连上")), 1, 3000);
        agent.stop();
        FakePlc::instance().clear();
    }
};

QTEST_GUILESS_MAIN(TestPlcAgent)
#include "tst_plc_agent.moc"
