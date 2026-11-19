// 20261119 ZJH 模拟相机用例（docs/04 P0“回放”）：循环、间隔、空文件夹、混入非图片文件、图片尺寸中途变化；
// 另测触发方式、掉线、取图超时、曝光倍率、合成图相机、按方案设置造相机
#include <QtTest>
#include <atomic>

#include "gw/acq/ImageFile.h"
#include "gw/acq/SimCameras.h"

namespace {

// 20261119 ZJH 写一张纯色灰度图
void writeGray(const QString& strPath, int nWidth, int nHeight, int nGray) {
    const gw::Image img =
        gw::Image::create(nWidth, nHeight, gw::PixelFormat::Mono8, [&](int, uchar* p, qsizetype nStride) {
            for (int y = 0; y < nHeight; ++y) {
                std::memset(p + y * nStride, nGray, nWidth);
            }
        });
    QString strErr;
    QVERIFY2(gw::writeImageFile(img, strPath, strErr), qPrintable(strErr));
}

// 20261119 ZJH 写文本文件
void writeText(const QString& strPath, const QByteArray& baText) {
    QFile file(strPath);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(baText);
}

// 20261119 ZJH 永远不出帧的相机：测 grabOne 的超时
class NeverCamera : public gw::ICamera {
public:
    int cameraId() const override { return 9; }
    bool open(QString&) override { return true; }
    void close() override {}
    bool isOpen() const override { return true; }
    bool setTriggerMode(gw::TriggerMode, QString&) override { return true; }
    gw::TriggerMode triggerMode() const override { return gw::TriggerMode::Software; }
    bool setExposureUs(double, QString&) override { return true; }
    bool setGainDb(double, QString&) override { return true; }
    bool start(QString&) override { return true; }
    void stop() override {}
    bool trigger(QString&) override { return true; }  // 20261119 ZJH 说触发了，但永远不出帧
    void setFrameCallback(FrameCallback) override {}
    void setEventCallback(EventCallback) override {}
};

}  // namespace

// 20261119 ZJH 模拟相机测试类
class TstSimCamera : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261119 ZJH 文件夹回放：只认图片、按自然顺序、循环；不循环时放完报失败
    void folderOrderAndLoop() {
        QTemporaryDir tmp;
        writeGray(tmp.filePath("img10.png"), 8, 6, 10);
        writeGray(tmp.filePath("img2.png"), 8, 6, 2);
        writeGray(tmp.filePath("img1.bmp"), 8, 6, 1);
        writeText(tmp.filePath("readme.txt"), "not an image");  // 20261119 ZJH 混入非图片文件
        writeText(tmp.filePath("0001.truth.json"), "{}");
        gw::FolderCamera cam(1, tmp.path(), true);
        QString strErr;
        QVERIFY(cam.open(strErr));
        QCOMPARE(cam.files(), (QStringList{"img1.bmp", "img2.png", "img10.png"}));
        QList<int> listGray;  // 20261119 ZJH 依次取到的图的灰度
        for (int i = 0; i < 5; ++i) {
            const auto frame = cam.grabOne(1000, strErr);
            QVERIFY2(frame, qPrintable(strErr));
            listGray << frame->image.constScanLine(0)[0];
            QCOMPARE(frame->nSeq, quint64(i + 1));  // 20261119 ZJH 帧序号从 1 连续
            QCOMPARE(frame->nCameraId, 1);
        }
        QCOMPARE(listGray, (QList<int>{1, 2, 10, 1, 2}));  // 20261119 ZJH 循环
        gw::FolderCamera camOnce(1, tmp.path(), false);
        QVERIFY(camOnce.open(strErr));
        for (int i = 0; i < 3; ++i) {
            QVERIFY(camOnce.grabOne(1000, strErr));
        }
        QVERIFY(!camOnce.grabOne(1000, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("回放完了")), qPrintable(strErr));
    }

    // 20261119 ZJH 空文件夹：取图失败并说明；文件夹不存在：打开失败
    void folderEmptyOrMissing() {
        QTemporaryDir tmp;
        writeText(tmp.filePath("readme.txt"), "x");
        gw::FolderCamera cam(1, tmp.path());
        QString strErr;
        QVERIFY(cam.open(strErr));
        QVERIFY(!cam.grabOne(1000, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("没有图片")), qPrintable(strErr));
        // 20261119 ZJH 后来放进图片：能取到
        writeGray(tmp.filePath("a.png"), 4, 4, 7);
        QVERIFY(cam.grabOne(1000, strErr));
        gw::FolderCamera camMissing(1, tmp.filePath("nope"));
        QVERIFY(!camMissing.open(strErr));
        QVERIFY2(strErr.contains(QStringLiteral("不存在")), qPrintable(strErr));
    }

    // 20261119 ZJH 尺寸中途变化：照常出帧，尺寸如实；坏图报原因，下一次取下一张
    void folderSizeChangeAndCorrupt() {
        QTemporaryDir tmp;
        writeGray(tmp.filePath("1.png"), 8, 6, 1);
        writeText(tmp.filePath("2.png"), "broken png");
        writeGray(tmp.filePath("3.png"), 16, 12, 3);
        gw::FolderCamera cam(1, tmp.path());
        QString strErr;
        QVERIFY(cam.open(strErr));
        auto frame = cam.grabOne(1000, strErr);
        QCOMPARE(frame->image.width(), 8);
        QVERIFY(!cam.grabOne(1000, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("2.png")), qPrintable(strErr));
        frame = cam.grabOne(1000, strErr);
        QVERIFY(frame);
        QCOMPARE(frame->image.width(), 16);  // 20261119 ZJH 尺寸变了照样给，由工具报“图不对”
        QCOMPARE(frame->strSourceName, QString("3.png"));
    }

    // 20261119 ZJH 连续采集按间隔出帧；停止后不再出帧
    void continuousInterval() {
        gw::SynthSeries series;
        series.part = *gw::synthPreset(QStringLiteral("φ8 小件"));
        gw::SynthCamera cam(2, series);
        QString strErr;
        QVERIFY(cam.open(strErr));
        QVERIFY(cam.setTriggerMode(gw::TriggerMode::Continuous, strErr));
        cam.setIntervalMs(20);
        std::atomic<int> nFrames{0};
        cam.setFrameCallback([&](const gw::Frame&) { ++nFrames; });
        QVERIFY(cam.start(strErr));
        QVERIFY(!cam.setTriggerMode(gw::TriggerMode::Software, strErr));  // 20261119 ZJH 采集中不能改
        QTest::qWait(400);
        cam.stop();
        const int nAtStop = nFrames;
        QVERIFY2(nAtStop >= 5 && nAtStop <= 30,
                 qPrintable(QString::number(nAtStop)));  // 20261119 ZJH 约 20 ms 一帧（合成图本身要几毫秒）
        QTest::qWait(100);
        QCOMPARE(int(nFrames), nAtStop);
    }

    // 20261119 ZJH 硬触发：开始采集后每次外部信号出一帧；软触发在硬触发模式下被拒
    void hardwareTrigger() {
        gw::SynthSeries series;
        series.part = *gw::synthPreset(QStringLiteral("φ8 小件"));
        gw::SynthCamera cam(2, series);
        QString strErr;
        QVERIFY(cam.open(strErr));
        QVERIFY(cam.setTriggerMode(gw::TriggerMode::Hardware, strErr));
        int nFrames = 0;
        cam.setFrameCallback([&](const gw::Frame&) { ++nFrames; });
        QVERIFY(!cam.simulateHardwareTrigger(strErr));  // 20261119 ZJH 还没开始采集
        QVERIFY(cam.start(strErr));
        QVERIFY(cam.simulateHardwareTrigger(strErr));
        QVERIFY(cam.simulateHardwareTrigger(strErr));
        QCOMPARE(nFrames, 2);
        QVERIFY(!cam.trigger(strErr));
        QVERIFY(!cam.grabOne(100, strErr));  // 20261119 ZJH 硬触发模式不能单取
    }

    // 20261119 ZJH 掉线：发事件，取图失败；重连后恢复
    void disconnect() {
        gw::SynthSeries series;
        series.part = *gw::synthPreset(QStringLiteral("φ8 小件"));
        gw::SynthCamera cam(3, series);
        QString strErr;
        QVERIFY(cam.open(strErr));
        QList<gw::CameraEvent> listEvents;
        cam.setEventCallback([&](gw::CameraEvent e, const QString&) { listEvents << e; });
        cam.simulateDisconnect();
        QCOMPARE(listEvents, QList<gw::CameraEvent>{gw::CameraEvent::Disconnected});
        QVERIFY(!cam.grabOne(1000, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("掉线")), qPrintable(strErr));
        cam.simulateReconnect();
        QVERIFY(cam.grabOne(1000, strErr));
    }

    // 20261119 ZJH 取图有超时：相机不出帧时到点返回失败
    void grabTimeout() {
        NeverCamera cam;
        QString strErr;
        QElapsedTimer timer;
        timer.start();
        QVERIFY(!cam.grabOne(150, strErr));
        QVERIFY(timer.elapsed() >= 140 && timer.elapsed() < 2000);
        QVERIFY2(strErr.contains(QStringLiteral("超时")), qPrintable(strErr));
    }

    // 20261119 ZJH 曝光、增益按倍率改亮度（文件夹回放和合成图都是）
    void exposureFactor() {
        QTemporaryDir tmp;
        writeGray(tmp.filePath("a.png"), 4, 4, 100);
        gw::FolderCamera cam(1, tmp.path());
        QString strErr;
        QVERIFY(cam.open(strErr));
        QVERIFY(cam.setExposureUs(7500, strErr));  // 20261119 ZJH 1.5 倍
        QCOMPARE(int(cam.grabOne(1000, strErr)->image.constScanLine(0)[0]), 150);
        QVERIFY(cam.setGainDb(6.0206, strErr));  // 20261119 ZJH 再 ×2，截到 255
        QCOMPARE(int(cam.grabOne(1000, strErr)->image.constScanLine(0)[0]), 255);
        QVERIFY(!cam.setExposureUs(0, strErr));
        QVERIFY(!cam.setGainDb(-1, strErr));
    }

    // 20261119 ZJH 合成图相机：“来一件不良”只影响下一帧；真值随帧更新
    void synthBadNext() {
        gw::SynthSeries series;
        series.part = *gw::synthPreset(QStringLiteral("φ8 小件"));
        gw::SynthCamera cam(2, series);
        QString strErr;
        QVERIFY(cam.open(strErr));
        QVERIFY(cam.grabOne(1000, strErr));
        QVERIFY(!cam.lastTruth().bBad);
        cam.requestBadNext();
        const auto frame = cam.grabOne(1000, strErr);
        QVERIFY(cam.lastTruth().bBad);
        QCOMPARE(frame->strSourceName, QStringLiteral("合成图 #2"));
        QVERIFY(cam.grabOne(1000, strErr));
        QVERIFY(!cam.lastTruth().bBad);
    }

    // 20261119 ZJH 按方案里的相机设置造相机
    void factory() {
        QString strErr;
        gw::Camera cfg{5, QStringLiteral("相机1"), QStringLiteral("sim"), QStringLiteral("synth:φ12 大件")};
        auto pCam = gw::createCamera(cfg, strErr);
        QVERIFY(pCam);
        QCOMPARE(pCam->cameraId(), 5);
        QVERIFY(pCam->open(strErr));
        QCOMPARE(pCam->grabOne(1000, strErr)->image.width(), 900);
        cfg.strSource = QStringLiteral("synth:φ99");
        QVERIFY(!gw::createCamera(cfg, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("φ99")), qPrintable(strErr));
        cfg.strSource.clear();
        QVERIFY(!gw::createCamera(cfg, strErr));
        cfg.strKind = QStringLiteral("hik");
        QVERIFY(!gw::createCamera(cfg, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("不支持")), qPrintable(strErr));
    }
};

QTEST_GUILESS_MAIN(TstSimCamera)
#include "tst_sim_camera.moc"
