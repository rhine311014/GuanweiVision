// 20261123 ZJH 海康真相机（docs/05 第 6 节）：机器上没装运行库或没接相机时跳过；接了就按序列号打开，软触发连拍，帧号连续
// 指定哪台：环境变量 GW_HIK_SERIAL；没指定用枚举到的第一台
#include <QtTest>
#include <atomic>

#include "gw/acq/HikCamera.h"

using namespace gw;

class TstHikCamera : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261123 ZJH 枚举、打开、软触发 20 拍、改曝光、关
    void softTrigger() {
        QString strErr;
        // 20261123 ZJH 没装运行库
        if (!hik::loadRuntime(strErr)) {
            QSKIP(qPrintable(strErr));
        }
        const QList<HikDeviceInfo> listDevices = hik::enumerate(strErr);
        // 20261123 ZJH 没接相机
        if (listDevices.isEmpty()) {
            QSKIP("没有接海康相机");
        }
        for (const HikDeviceInfo& info : listDevices) {
            qInfo().noquote() << "枚举到：" << info.label() << info.strInterface << info.strIp;
            QVERIFY(!info.strSerial.isEmpty());
        }
        const QString strSerial = qEnvironmentVariableIsSet("GW_HIK_SERIAL") ? qEnvironmentVariable("GW_HIK_SERIAL")
                                                                             : listDevices.front().strSerial;
        HikCamera::Settings settings;
        settings.strSerial = strSerial;
        HikCamera camera(1, settings);
        QVERIFY2(camera.open(strErr), qPrintable(strErr));
        QVERIFY(camera.isOpen());
        QVERIFY2(camera.setExposureUs(5000, strErr), qPrintable(strErr));
        // 20261123 ZJH 软触发 20 拍：每拍都出帧，相机帧号不跳
        for (int i = 0; i < 20; ++i) {
            const std::optional<Frame> frame = camera.grabOne(2000, strErr);
            QVERIFY2(frame, qPrintable(strErr));
            QVERIFY(frame->image.width() > 0 && frame->image.height() > 0);
            QCOMPARE(frame->nSeq, quint64(i + 1));
        }
        QCOMPARE(camera.framesLost(), quint64(0));
        // 20261123 ZJH 序列号不对：打不开，说是哪个序列号
        HikCamera::Settings settingsBad;
        settingsBad.strSerial = QStringLiteral("NO-SUCH-SERIAL");
        HikCamera cameraBad(2, settingsBad);
        QVERIFY(!cameraBad.open(strErr));
        QVERIFY2(strErr.contains(QStringLiteral("NO-SUCH-SERIAL")), qPrintable(strErr));
        camera.close();
        QVERIFY(!camera.isOpen());
        // 20261123 ZJH 关了再开（DLL 不卸载，重开照样能用）
        QVERIFY2(camera.open(strErr), qPrintable(strErr));
        QVERIFY2(camera.grabOne(2000, strErr), qPrintable(strErr));
    }
};

QTEST_GUILESS_MAIN(TstHikCamera)
#include "tst_hik_camera.moc"
