// 20261129 ZJH 海康出帧的判断（不要 SDK 也能测）：像素格式转黑白还是彩色（Bayer 也带 MONO 位，要当彩色）、
// 丢包的帧当取图失败、相机帧号跳了几号
#include <QtTest>

#include "HikFrameRules.h"

class TstHikRules : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261129 ZJH 黑白格式转 Mono8；Bayer、RGB、YUV 转 RGB8（格式码照 GigE Vision / PFNC）
    void pixelKind_data() {
        QTest::addColumn<uint>("nType");
        QTest::addColumn<bool>("bMono");
        QTest::newRow("Mono8") << 0x01080001u << true;
        QTest::newRow("Mono10") << 0x01100003u << true;
        QTest::newRow("Mono10Packed") << 0x010C0004u << true;
        QTest::newRow("Mono12") << 0x01100005u << true;
        QTest::newRow("Mono12Packed") << 0x010C0006u << true;
        QTest::newRow("Mono16") << 0x01100007u << true;
        QTest::newRow("Mono10p") << 0x010A0046u << true;  // 20261129 ZJH 和海康 RBGG8 编号相同、位数不同
        QTest::newRow("BayerGR8") << 0x01080008u << false;
        QTest::newRow("BayerRG8") << 0x01080009u << false;
        QTest::newRow("BayerGB8") << 0x0108000Au << false;
        QTest::newRow("BayerBG8") << 0x0108000Bu << false;
        QTest::newRow("BayerGR10") << 0x0110000Cu << false;
        QTest::newRow("BayerBG12") << 0x01100013u << false;
        QTest::newRow("BayerRG10Packed") << 0x010C0027u << false;
        QTest::newRow("BayerBG12Packed") << 0x010C002Du << false;
        QTest::newRow("BayerGB16") << 0x01100030u << false;
        QTest::newRow("BayerRG10p") << 0x010A0058u << false;
        QTest::newRow("BayerGR12p") << 0x010C0057u << false;
        QTest::newRow("BayerRBGG8") << 0x01080046u << false;
        QTest::newRow("RGB8") << 0x02180014u << false;
        QTest::newRow("BGR8") << 0x02180015u << false;
        QTest::newRow("YUV422") << 0x0210001Fu << false;
        QTest::newRow("YUV422_YUYV") << 0x02100032u << false;
        QTest::newRow("HB_Mono8") << 0x81080001u << true;  // 20261129 ZJH 海康无损压缩：去掉自定义位照样判
        QTest::newRow("HB_BayerRG8") << 0x81080009u << false;
    }
    void pixelKind() {
        QFETCH(uint, nType);
        QFETCH(bool, bMono);
        QCOMPARE(gw::hik::convertsToMono(nType), bMono);
    }

    // 20261129 ZJH 丢了包的帧：给一句中文原因（哪台相机、第几帧、丢了几个包）；没丢包为空
    void lostPackets() {
        QVERIFY(gw::hik::lostPacketReason(QStringLiteral("DA1234"), 7, 0).isEmpty());
        const QString strWhy = gw::hik::lostPacketReason(QStringLiteral("DA1234"), 7, 3);
        QVERIFY2(strWhy.contains(QStringLiteral("DA1234")) && strWhy.contains(QStringLiteral("丢了 3 个包")) &&
                     strWhy.contains(QStringLiteral("第 7 帧")),
                 qPrintable(strWhy));
    }

    // 20261129 ZJH 相机帧号跳了几号：刚开始采（上一帧 −1）、连着、跳号、变小（回绕、重开）
    void framesSkipped() {
        QCOMPARE(gw::hik::framesSkipped(-1, 100), quint64(0));
        QCOMPARE(gw::hik::framesSkipped(5, 6), quint64(0));
        QCOMPARE(gw::hik::framesSkipped(5, 9), quint64(3));
        QCOMPARE(gw::hik::framesSkipped(9, 2), quint64(0));
        QCOMPARE(gw::hik::framesSkipped(9, 9), quint64(0));
    }
};

QTEST_GUILESS_MAIN(TstHikRules)
#include "tst_hik_rules.moc"
