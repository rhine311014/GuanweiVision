// 20261123 ZJH 取图来源（docs/05 第 14 节“相机”）：硬触发帧先到、指令先到、多一帧、少一帧、留太久；调机切回软触发
// 用合成图模拟相机设成硬触发，simulateHardwareTrigger 代替 PLC 给相机的 IO
#include <QtTest>
#include <mutex>
#include <thread>

#include "gw/acq/CameraImageSource.h"
#include "gw/acq/SimCameras.h"

using namespace gw;

namespace {

// 20261123 ZJH 一台硬触发的合成图相机、一个用它的拍照位
Project makeProject() {
    Project project;
    Camera camera;
    camera.nId = 1;
    camera.strName = QStringLiteral("相机1");
    camera.strKind = QStringLiteral("sim");
    camera.strSource = QStringLiteral("synth:φ8 小件");
    camera.strTrigger = QStringLiteral("hardware");
    project.listCameras.append(camera);
    Station station;
    station.nId = 2;
    Shot shot;
    shot.nId = 3;
    shot.nNo = 1;
    shot.strName = QStringLiteral("拍照位1");
    shot.acquire.listCameraIds = {1};
    station.listShots.append(shot);
    project.listStations.append(station);
    return project;
}

struct Alarms {
    std::mutex mutex;
    QStringList list;
    void add(const QString& str) {
        std::lock_guard<std::mutex> lock(mutex);
        list << str;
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

}  // namespace

class TstCameraSource : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261123 ZJH 硬触发：帧先到、指令先到、没帧、多一帧、留太久
    void hardwareTrigger() {
        const Project project = makeProject();
        CameraImageSource source;
        Alarms alarms;
        source.setAlarmCallback([&alarms](const QString& str) { alarms.add(str); });
        source.setStaleFrameMs(300);
        QString strErr;
        QVERIFY2(source.open(project, strErr), qPrintable(strErr));
        auto* pCamera = dynamic_cast<SimCamera*>(source.camera(1));
        QVERIFY(pCamera);
        const Shot& shot = project.listStations[0].listShots[0];
        ShotImages images;
        // 20261123 ZJH 调机：软触发能拍（硬触发的相机调机时也能〔抓一帧〕）
        QVERIFY2(source.grab(shot, nullptr, 1000, images, strErr), qPrintable(strErr));
        QCOMPARE(images.size(), 1);
        QVERIFY(source.setProduction(true, strErr));
        QCOMPARE(pCamera->triggerMode(), TriggerMode::Hardware);
        // 20261123 ZJH 帧先到：留着，指令来了马上取到
        QVERIFY(pCamera->simulateHardwareTrigger(strErr));
        QElapsedTimer timer;
        timer.start();
        QVERIFY2(source.grab(shot, nullptr, 1000, images, strErr), qPrintable(strErr));
        QVERIFY(timer.elapsed() < 200);
        const quint64 nFirst = images[0].nSeq;
        // 20261123 ZJH 指令先到：等帧
        std::thread threadIo([pCamera] {
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            QString strIgnored;
            pCamera->simulateHardwareTrigger(strIgnored);
        });
        timer.restart();
        QVERIFY2(source.grab(shot, nullptr, 2000, images, strErr), qPrintable(strErr));
        threadIo.join();
        QVERIFY(timer.elapsed() >= 100);
        QCOMPARE(images[0].nSeq, nFirst + 1);
        // 20261123 ZJH 少一帧（IO 没来）：超时说清原因
        QVERIFY(!source.grab(shot, nullptr, 200, images, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("硬触发")), qPrintable(strErr));
        // 20261123 ZJH 多一帧：用最新的，报警
        QVERIFY(pCamera->simulateHardwareTrigger(strErr));
        QVERIFY(pCamera->simulateHardwareTrigger(strErr));
        QVERIFY(source.grab(shot, nullptr, 1000, images, strErr));
        QCOMPARE(images[0].nSeq, nFirst + 3);
        QCOMPARE(alarms.count(QStringLiteral("多了 1 帧")), 1);
        // 20261123 ZJH 留太久：丢掉、报警，这一条等新帧（超时）
        QVERIFY(pCamera->simulateHardwareTrigger(strErr));
        QTest::qWait(400);
        QVERIFY(!source.grab(shot, nullptr, 200, images, strErr));
        QCOMPARE(alarms.count(QStringLiteral("多了 1 帧")), 2);
        // 20261123 ZJH 回到调机：软触发
        QVERIFY(source.setProduction(false, strErr));
        QCOMPARE(pCamera->triggerMode(), TriggerMode::Software);
        QVERIFY2(source.grab(shot, nullptr, 1000, images, strErr), qPrintable(strErr));
    }

    // 20261123 ZJH 软触发相机：生产、调机都一样；掉线、重连报警
    void softwareAndEvents() {
        Project project = makeProject();
        project.listCameras[0].strTrigger = QStringLiteral("software");
        CameraImageSource source;
        Alarms alarms;
        source.setAlarmCallback([&alarms](const QString& str) { alarms.add(str); });
        Alarms drops;  // 20261123 ZJH 掉线回调（上层据此停线）
        source.setDisconnectCallback([&drops](const QString& str) { drops.add(str); });
        QString strErr;
        QVERIFY(source.open(project, strErr));
        QVERIFY(source.setProduction(true, strErr));
        ShotImages images;
        const Shot& shot = project.listStations[0].listShots[0];
        QVERIFY2(source.grab(shot, nullptr, 1000, images, strErr), qPrintable(strErr));
        auto* pCamera = dynamic_cast<SimCamera*>(source.camera(1));
        pCamera->simulateDisconnect();
        QCOMPARE(alarms.count(QStringLiteral("掉线")), 1);
        QCOMPARE(drops.count(QStringLiteral("相机1")), 1);
        QVERIFY(!source.grab(shot, nullptr, 500, images, strErr));
        pCamera->simulateReconnect();
        QCOMPARE(alarms.count(QStringLiteral("相机1")), 2);
        QVERIFY2(source.grab(shot, nullptr, 1000, images, strErr), qPrintable(strErr));
    }

    // 20261123 ZJH 方案里是海康相机：编译时没带或机器上没装运行库时，打开明确报原因（不卡、不崩）
    void hikWithoutRuntimeReportsReason() {
        Project project = makeProject();
        project.listCameras[0].strKind = QStringLiteral("hik");
        project.listCameras[0].strSource = QStringLiteral("NO-SUCH-SERIAL");
        CameraImageSource source;
        QString strErr;
        QElapsedTimer timer;
        timer.start();
        QVERIFY(!source.open(project, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("相机1")) &&
                     (strErr.contains(QStringLiteral("海康")) || strErr.contains(QStringLiteral("NO-SUCH-SERIAL"))),
                 qPrintable(strErr));
        QVERIFY(timer.elapsed() < 10000);
    }
};

QTEST_GUILESS_MAIN(TstCameraSource)
#include "tst_camera_source.moc"
