// 20261119 ZJH 模拟相机用例（docs/04 P0“回放”）：循环、间隔、空文件夹、混入非图片文件、图片尺寸中途变化；
// 另测触发方式、掉线、取图超时、曝光倍率、合成图相机、单张本地图片、按方案设置造相机
#include <QtTest>
#include <atomic>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#include "gw/acq/FilmSim.h"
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

// 20261129 ZJH 出帧慢的软触发相机（像真相机传大图）：每次触发按给定的延时在另一个线程出一帧；
// 帧号照相机自己的计数（触发时就定了），lastFrameSeq 报最后交出去的那一帧
class SlowCamera : public gw::ICamera {
public:
    explicit SlowCamera(QList<int> listDelaysMs) : m_listDelaysMs(std::move(listDelaysMs)) {}
    ~SlowCamera() override {
        for (std::thread& th : m_listThreads) {
            th.join();
        }
    }
    int cameraId() const override { return 8; }
    bool open(QString&) override { return true; }
    void close() override {}
    bool isOpen() const override { return true; }
    bool setTriggerMode(gw::TriggerMode, QString&) override { return true; }
    gw::TriggerMode triggerMode() const override { return gw::TriggerMode::Software; }
    bool setExposureUs(double, QString&) override { return true; }
    bool setGainDb(double, QString&) override { return true; }
    bool start(QString&) override { return true; }
    void stop() override {}
    bool trigger(QString&) override {
        const quint64 nSeq = ++m_nTriggers;
        const int nDelay = m_listDelaysMs.value(static_cast<int>(nSeq) - 1, 0);
        m_listThreads.emplace_back([this, nSeq, nDelay] {
            std::this_thread::sleep_for(std::chrono::milliseconds(nDelay));
            gw::Frame frame;
            frame.nSeq = nSeq;
            frame.strSourceName = QStringLiteral("第 %1 次触发").arg(nSeq);
            frame.image = gw::Image::create(4, 4, gw::PixelFormat::Mono8, [](int, uchar*, qsizetype) {});
            FrameCallback fn;
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_nDelivered = std::max(m_nDelivered, nSeq);
                fn = m_fnFrame;
            }
            if (fn) {
                fn(frame);
            }
        });
        return true;
    }
    void setFrameCallback(FrameCallback fnFrame) override {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_fnFrame = std::move(fnFrame);
    }
    void setEventCallback(EventCallback) override {}
    std::optional<quint64> lastFrameSeq() const override {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_nDelivered;
    }

private:
    QList<int> m_listDelaysMs;            // 20261129 ZJH 第几次触发出帧要多久
    std::atomic<quint64> m_nTriggers{0};  // 20261129 ZJH 触发了几次（= 相机帧号）
    mutable std::mutex m_mutex;           // 20261129 ZJH 保护下面两项
    FrameCallback m_fnFrame;
    quint64 m_nDelivered = 0;  // 20261129 ZJH 交出去的最大帧号
    std::vector<std::thread> m_listThreads;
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
        // 20261127 ZJH 原来是“固定等 400 ms，数出来要有 5 ~ 30 帧”：Debug 下合成图画得慢，机器一忙（同时有别的编译、用例）
        // 400 ms 里只出 1 ~ 4 帧，用例就不过，和被测的东西没关系（16 核全占满时 20 次里有 11 次不过，机器闲时 20 次全过）。
        // 改成不靠机器快慢的两头：下限 = 等到陆续出了 5 帧（最多等 10 秒，出不来才是真毛病）；
        // 上限 = 不会比设的间隔更快（实际用了多久 ÷ 20 ms，再放 2 帧的余量）
        QElapsedTimer timerRun;  // 20261127 ZJH 从开始采集到停下用了多久
        timerRun.start();
        QTRY_VERIFY2_WITH_TIMEOUT(nFrames.load() >= 5, qPrintable(QString::number(nFrames.load())), 10000);
        cam.stop();
        const qint64 nRunMs = timerRun.elapsed();  // 20261127 ZJH 停下以后再读：这段时间里出的帧都算进去了
        const int nAtStop = nFrames;               // 20261127 ZJH 停下那一刻一共出了几帧
        QVERIFY2(nAtStop <= nRunMs / 20 + 2,
                 qPrintable(QStringLiteral("%1 ms 出了 %2 帧，比 20 ms 一帧还快").arg(nRunMs).arg(nAtStop)));
        QTest::qWait(100);
        QCOMPARE(int(nFrames), nAtStop);  // 20261119 ZJH 停止后不再出帧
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

    // 20261129 ZJH 上一次取图超时、那一帧晚到：下一次取图不能把它当成这次触发拍的（只认触发之后的帧号）
    void grabOneSkipsLateFrame() {
        SlowCamera cam({300, 400});  // 20261129 ZJH 第 1 帧 300 ms 才到，第 2 帧 400 ms
        QString strErr;
        QVERIFY(!cam.grabOne(100, strErr));  // 20261129 ZJH 第 1 次：等 100 ms 超时
        QVERIFY2(strErr.contains(QStringLiteral("超时")), qPrintable(strErr));
        const auto frame = cam.grabOne(2000, strErr);  // 20261129 ZJH 第 2 次：等的中间第 1 帧先到
        QVERIFY2(frame, qPrintable(strErr));
        QCOMPARE(frame->nSeq, quint64(2));
        QCOMPARE(frame->strSourceName, QStringLiteral("第 2 次触发"));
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

    // 20261126 ZJH 按内容重出指定的一帧（调机时改了曝光自动再抓一帧用）：凭那一帧带的记号（Frame::strReplay）让相机再出一遍，
    // 合成图还是那一件、良 / 不良照旧，文件夹还是那一张；相机自己出到第几帧不动，“下一件不良”的请求留给下一帧；
    // 请求只管一次；相机重开（换了对象）以后凭记号照样重出；亮度按现在的曝光算；记号认不得、文件不在就失败并说原因
    void replayNext() {
        gw::SynthSeries series;
        series.part = *gw::synthPreset(QStringLiteral("φ8 小件"));
        gw::SynthCamera cam(2, series);
        QString strErr;
        QVERIFY(cam.open(strErr));
        auto frame = cam.grabOne(1000, strErr);
        QCOMPARE(frame->strReplay, QStringLiteral("synth:1:0"));
        cam.requestBadNext();
        frame = cam.grabOne(1000, strErr);  // 20261126 ZJH 第 2 帧：不良
        QVERIFY(cam.lastTruth().bBad);
        const gw::SynthTruth truthBad = cam.lastTruth();
        const QString strReplayBad = frame->strReplay;
        const gw::Image imgBad = frame->image;
        QCOMPARE(strReplayBad, QStringLiteral("synth:2:1"));
        QCOMPARE(cam.grabOne(1000, strErr)->strSourceName, QStringLiteral("合成图 #3"));
        // 20261126 ZJH 重出第 2 帧：名字、真值、像素都一样，记号也还是它；这时来的“下一件不良”请求不被吃掉
        cam.setReplayNext(strReplayBad);
        cam.requestBadNext();
        frame = cam.grabOne(1000, strErr);
        QVERIFY2(frame, qPrintable(strErr));
        QCOMPARE(frame->strSourceName, QStringLiteral("合成图 #2"));
        QCOMPARE(frame->strReplay, strReplayBad);
        QVERIFY(cam.lastTruth().bBad);
        QCOMPARE(cam.lastTruth().dCenterX, truthBad.dCenterX);
        QCOMPARE(cam.lastTruth().dAngleDeg, truthBad.dAngleDeg);
        QCOMPARE(frame->image.width(), imgBad.width());
        QCOMPARE(QByteArray(reinterpret_cast<const char*>(frame->image.constScanLine(frame->image.height() / 2)),
                            frame->image.width()),
                 QByteArray(reinterpret_cast<const char*>(imgBad.constScanLine(imgBad.height() / 2)), imgBad.width()));
        // 20261126 ZJH 请求只管一次：下一帧接着自己的序号出第 4 帧，留着的不良请求用在这里
        frame = cam.grabOne(1000, strErr);
        QCOMPARE(frame->strSourceName, QStringLiteral("合成图 #4"));
        QVERIFY(cam.lastTruth().bBad);
        // 20261126 ZJH 曝光加倍后重出：还是那一件，中间那一行整体更亮
        QVERIFY(cam.setExposureUs(gw::SimCamera::s_dReferenceExposureUs * 2, strErr));
        cam.setReplayNext(strReplayBad);
        frame = cam.grabOne(1000, strErr);
        QCOMPARE(frame->strSourceName, QStringLiteral("合成图 #2"));
        QVERIFY2(frame, qPrintable(strErr));
        // 20261126 ZJH 比中间那一行的灰度和（一个像素可能本来就是 0 或者已经饱和）
        const auto rowSum = [](const gw::Image& img) {
            qint64 nSum = 0;
            const uchar* pLine = img.constScanLine(img.height() / 2);
            for (int nCol = 0; nCol < img.width(); ++nCol) {
                nSum += pLine[nCol];
            }
            return nSum;
        };
        QVERIFY(rowSum(frame->image) > rowSum(imgBad));
        // 20261126 ZJH 相机重开过（换了对象、从头数）：凭记号照样重出第 2 帧，位置一样
        gw::SynthCamera camNew(2, series);
        QVERIFY(camNew.open(strErr));
        camNew.setReplayNext(strReplayBad);
        frame = camNew.grabOne(1000, strErr);
        QVERIFY2(frame, qPrintable(strErr));
        QCOMPARE(frame->strSourceName, QStringLiteral("合成图 #2"));
        QCOMPARE(camNew.lastTruth().dCenterX, truthBad.dCenterX);
        QCOMPARE(camNew.grabOne(1000, strErr)->strSourceName,
                 QStringLiteral("合成图 #1"));  // 20261126 ZJH 自己的序号没被带跑
        // 20261126 ZJH 记号认不得：这一次取图失败并说原因，不拿别的件顶替；失败以后请求也清了
        for (const char* pBad : {"file:a.png", "synth:0:0", "synth:x:1", "synth:3:2", "nonsense"}) {
            camNew.setReplayNext(QString::fromUtf8(pBad));
            QVERIFY2(!camNew.grabOne(1000, strErr), pBad);
            QVERIFY2(strErr.contains(QString::fromUtf8(pBad)), qPrintable(strErr));
        }
        QCOMPARE(camNew.grabOne(1000, strErr)->strSourceName, QStringLiteral("合成图 #2"));
        // 20261126 ZJH 文件夹：出了 a、b 以后重出 a，下一张还是接着出 c（回放到第几张不动）
        QTemporaryDir tmp;
        writeGray(tmp.filePath("a.png"), 8, 6, 10);
        writeGray(tmp.filePath("b.png"), 8, 6, 20);
        writeGray(tmp.filePath("c.png"), 8, 6, 30);
        gw::FolderCamera folder(1, tmp.path(), true);
        QVERIFY(folder.open(strErr));
        frame = folder.grabOne(1000, strErr);
        QCOMPARE(frame->strReplay, QStringLiteral("file:a.png"));
        QCOMPARE(folder.grabOne(1000, strErr)->strSourceName, QStringLiteral("b.png"));
        folder.setReplayNext(QStringLiteral("file:a.png"));
        frame = folder.grabOne(1000, strErr);
        QCOMPARE(frame->strSourceName, QStringLiteral("a.png"));
        QCOMPARE(int(frame->image.constScanLine(0)[0]), 10);
        QCOMPARE(folder.grabOne(1000, strErr)->strSourceName, QStringLiteral("c.png"));
        // 20261126 ZJH 要重出的文件不在文件夹里、记号不是图片的：失败并说是哪张；取消请求（传空）以后照常出
        folder.setReplayNext(QStringLiteral("file:zzz.png"));
        QVERIFY(!folder.grabOne(1000, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("zzz.png")), qPrintable(strErr));
        folder.setReplayNext(QStringLiteral("synth:1:0"));
        QVERIFY(!folder.grabOne(1000, strErr));
        folder.setReplayNext(QStringLiteral("file:b.png"));
        folder.setReplayNext(QString());
        QCOMPARE(folder.grabOne(1000, strErr)->strSourceName, QStringLiteral("a.png"));  // 20261126 ZJH c 之后循环回 a
        // 20261126 ZJH 单张图片：记号是它自己，重出就是再读一遍
        gw::FileCamera file(3, tmp.filePath("b.png"));
        QVERIFY(file.open(strErr));
        frame = file.grabOne(1000, strErr);
        QCOMPARE(frame->strReplay, QStringLiteral("file:b.png"));
        file.setReplayNext(frame->strReplay);
        frame = file.grabOne(1000, strErr);
        QVERIFY2(frame, qPrintable(strErr));
        QCOMPARE(int(frame->image.constScanLine(0)[0]), 20);
        // 20261126 ZJH 要重出的不是它这张（别的文件、合成图的记号）：失败并说原因，不拿自己这张顶替；之后照常出
        for (const char* pBad : {"file:a.png", "synth:1:0"}) {
            file.setReplayNext(QString::fromUtf8(pBad));
            QVERIFY2(!file.grabOne(1000, strErr), pBad);
            QVERIFY2(strErr.contains(QString::fromUtf8(pBad)), qPrintable(strErr));
        }
        QVERIFY(file.grabOne(1000, strErr));
    }

    // 20261119 ZJH 单张本地图片：每次都给这一张；文件不在、不是图片都打不开；文件换了内容下一帧就变
    void singleFile() {
        QTemporaryDir tmp;
        writeGray(tmp.filePath("one.png"), 8, 6, 33);
        gw::FileCamera cam(3, tmp.filePath("one.png"));
        QString strErr;
        QVERIFY2(cam.open(strErr), qPrintable(strErr));
        for (int i = 0; i < 3; ++i) {
            const auto frame = cam.grabOne(1000, strErr);
            QVERIFY2(frame, qPrintable(strErr));
            QCOMPARE(int(frame->image.constScanLine(0)[0]), 33);
            QCOMPARE(frame->strSourceName, QStringLiteral("one.png"));
            QCOMPARE(frame->nSeq, quint64(i + 1));
        }
        writeGray(tmp.filePath("one.png"), 8, 6, 44);  // 20261119 ZJH 换了内容
        QCOMPARE(int(cam.grabOne(1000, strErr)->image.constScanLine(0)[0]), 44);
        // 20261119 ZJH 打开以后文件被删：取图失败并说原因
        QVERIFY(QFile::remove(tmp.filePath("one.png")));
        QVERIFY(!cam.grabOne(1000, strErr));
        QVERIFY(!strErr.isEmpty());
        gw::FileCamera camMissing(3, tmp.filePath("none.png"));
        QVERIFY(!camMissing.open(strErr));
        QVERIFY2(strErr.contains(QStringLiteral("不存在")), qPrintable(strErr));
        writeText(tmp.filePath("note.txt"), "x");
        gw::FileCamera camText(3, tmp.filePath("note.txt"));
        QVERIFY(!camText.open(strErr));
        QVERIFY2(strErr.contains(QStringLiteral("不是认得的图片")), qPrintable(strErr));
    }

    // 20261126 ZJH 蓝膜模拟相机（docs/09 第 9 节）：跟着当前轴位出图；晶粒、Mark 画在真值的位置上；缺颗、歪斜、不规则
    void filmSim() {
        gw::FilmSimSpec spec;
        gw::setFilmSimSpec(spec);
        QString strErr;
        gw::Camera cfg{7, QStringLiteral("相机1"), QStringLiteral("sim"),
                       QStringLiteral("synth:") + gw::filmSimPresetName()};
        QVERIFY(gw::synthPresetNames().contains(gw::filmSimPresetName()));
        auto pCam = gw::createCamera(cfg, strErr);
        QVERIFY2(pCam, qPrintable(strErr));
        QVERIFY(pCam->open(strErr));
        // 20261126 ZJH 相机对着第 3 行第 4 列：它的中心在图正中间，是晶粒的灰度；中心偏半个行距的地方是底色
        const QPointF ptDie = gw::filmSimDie(spec, 3, 4);
        QCOMPARE(ptDie, QPointF(30 + 3 * 1.2, 40 - 2 * 1.0));
        gw::setFilmSimAxis(ptDie.x(), ptDie.y());
        QCOMPARE(gw::filmSimAxis(), ptDie);
        std::optional<gw::Frame> frame = pCam->grabOne(2000, strErr);
        QVERIFY2(frame, qPrintable(strErr));
        QCOMPARE(frame->image.width(), spec.nWidth);
        QCOMPARE(frame->image.height(), spec.nHeight);
        const auto gray = [&](const gw::Image& img, const QPointF& ptPx) {
            return int(img.constScanLine(qRound(ptPx.y()))[qRound(ptPx.x())]);
        };
        const QPointF ptCenter((spec.nWidth - 1) / 2.0, (spec.nHeight - 1) / 2.0);
        QVERIFY(gray(frame->image, ptCenter) > 120);
        QVERIFY(gray(frame->image, ptCenter + QPointF(0, 50)) < 60);  // 20261126 ZJH 两行之间（行距 100 像素）
        // 20261126 ZJH 右边一颗在 +120 像素（列距 1.2 mm）、下面一颗在 +100 像素（行距 1.0 mm，行号往 −Y 增 = 图上往下）
        QCOMPARE(gw::filmSimToPixel(spec, ptDie, gw::filmSimDie(spec, 3, 5)), ptCenter + QPointF(120, 0));
        QVERIFY(gray(frame->image, ptCenter + QPointF(120, 0)) > 120);
        QCOMPARE(gw::filmSimToPixel(spec, ptDie, gw::filmSimDie(spec, 4, 4)), ptCenter + QPointF(0, 100));
        QVERIFY(gray(frame->image, ptCenter + QPointF(0, 100)) > 120);
        // 20261126 ZJH 轴往 +X 走 0.5 mm：图里的东西往左挪 50 像素
        gw::setFilmSimAxis(ptDie.x() + 0.5, ptDie.y());
        frame = pCam->grabOne(2000, strErr);
        QVERIFY(gray(frame->image, ptCenter - QPointF(50, 0)) > 120);
        QVERIFY(gray(frame->image, ptCenter + QPointF(10, 0)) < 60);
        // 20261126 ZJH 相机对着标定 Mark：圆环上亮、环和十字之间是底色
        gw::setFilmSimAxis(spec.ptMark.x(), spec.ptMark.y());
        frame = pCam->grabOne(2000, strErr);
        QVERIFY(gray(frame->image, ptCenter) > 200);  // 20261126 ZJH 十字中心
        QVERIFY(gray(frame->image, ptCenter + QPointF(95, 0)) >
                200);  // 20261126 ZJH 圆环（外径 1 mm = 100 像素，环宽 24）
        QVERIFY(gray(frame->image, ptCenter + QPointF(40, 40)) < 60);  // 20261126 ZJH 环里十字外
        QVERIFY(gray(frame->image, ptCenter + QPointF(150, 0)) < 60);  // 20261126 ZJH 环外
        // 20261126 ZJH 缺颗：那一格是底色
        spec.listMissing = {(3 - 1) * spec.nCols + 4};
        gw::setFilmSimSpec(spec);
        gw::setFilmSimAxis(ptDie.x(), ptDie.y());
        frame = pCam->grabOne(2000, strErr);
        QVERIFY(gray(frame->image, ptCenter) < 60);
        QVERIFY(gray(frame->image, ptCenter + QPointF(120, 0)) > 120);
        // 20261126 ZJH 歪 3°、不规则 0.4 mm：三个角不动，第 4 个角沿对角线多出 0.4 mm
        spec = gw::FilmSimSpec{};
        spec.dTiltDeg = 3;
        const QPointF ptCorner4 = gw::filmSimDie(spec, spec.nRows, spec.nCols);
        spec.dIrregularMm = 0.4;
        QCOMPARE(gw::filmSimDie(spec, 1, spec.nCols), gw::filmSimDie(gw::FilmSimSpec{.dTiltDeg = 3}, 1, spec.nCols));
        const QPointF ptMoved = gw::filmSimDie(spec, spec.nRows, spec.nCols) - ptCorner4;
        QVERIFY(std::abs(std::hypot(ptMoved.x(), ptMoved.y()) - 0.4) < 1e-9);
        // 20261126 ZJH 相机转 5°：真值换算往返
        spec.dCameraRotDeg = 5;
        const QPointF ptPx = gw::filmSimToPixel(spec, {31, 39}, {32.5, 38.2});
        QVERIFY(ptPx.x() > 0 && ptPx.x() < spec.nWidth && ptPx.y() > 0 && ptPx.y() < spec.nHeight);
        gw::setFilmSimSpec(gw::FilmSimSpec{});  // 20261126 ZJH 进程内共用，改回缺省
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
        // 20261119 ZJH 路径是图片文件：单张图片相机；是文件夹：文件夹回放
        QTemporaryDir tmp;
        writeGray(tmp.filePath("a.png"), 8, 6, 1);
        cfg.strSource = tmp.filePath("a.png");
        auto pFile = gw::createCamera(cfg, strErr);
        QVERIFY(dynamic_cast<gw::FileCamera*>(pFile.get()));
        cfg.strSource = tmp.path();
        auto pFolder = gw::createCamera(cfg, strErr);
        QVERIFY(dynamic_cast<gw::FolderCamera*>(pFolder.get()));
        cfg.strSource = tmp.filePath("later.bmp");  // 20261119 ZJH 还不在的图片：按扩展名算单张，打开时报不存在
        auto pLater = gw::createCamera(cfg, strErr);
        QVERIFY(dynamic_cast<gw::FileCamera*>(pLater.get()));
        QVERIFY(!pLater->open(strErr));
        cfg.strKind = QStringLiteral("basler");  // 20261123 ZJH P2 起认海康（hik），别的品牌还不认
        QVERIFY(!gw::createCamera(cfg, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("不支持")), qPrintable(strErr));
    }
};

QTEST_GUILESS_MAIN(TstSimCamera)
#include "tst_sim_camera.moc"
