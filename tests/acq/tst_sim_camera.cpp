// 20261119 ZJH 模拟相机用例（docs/04 P0“回放”）：循环、间隔、空文件夹、混入非图片文件、图片尺寸中途变化；
// 另测触发方式、掉线、取图超时、曝光倍率、合成图相机、单张本地图片、按方案设置造相机
#include <QtTest>
#include <atomic>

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

    // 20261126 ZJH 重出上一帧（调机时改了曝光自动再抓一帧用）：合成图还是那一件、良 / 不良照旧，“下一件不良”的请求留给下一帧；
    // 文件夹还是那一张（放到最后一张时也是）；还没出过图时照常出第一帧；记号用一次就清；出图次数成不成都算、每个相机对象记号不同
    void repeatNext() {
        gw::SynthSeries series;
        series.part = *gw::synthPreset(QStringLiteral("φ8 小件"));
        gw::SynthCamera cam(2, series);
        gw::SynthCamera camOther(2, series);
        QVERIFY(cam.instanceId() != camOther.instanceId());
        QString strErr;
        QVERIFY(cam.open(strErr));
        QCOMPARE(cam.produceCount(), quint64(0));
        // 20261126 ZJH 还没出过图：记号不起作用，照常出第 1 帧
        cam.setRepeatNext(true);
        auto frame = cam.grabOne(1000, strErr);
        QCOMPARE(frame->strSourceName, QStringLiteral("合成图 #1"));
        cam.requestBadNext();
        frame = cam.grabOne(1000, strErr);  // 20261126 ZJH 第 2 帧：不良
        QVERIFY(cam.lastTruth().bBad);
        const gw::SynthTruth truthBad = cam.lastTruth();
        // 20261126 ZJH 重出：还是第 2 帧、还是不良、位置一样；这时来的“下一件不良”请求不被吃掉
        cam.setRepeatNext(true);
        cam.requestBadNext();
        frame = cam.grabOne(1000, strErr);
        QCOMPARE(frame->strSourceName, QStringLiteral("合成图 #2"));
        QVERIFY(cam.lastTruth().bBad);
        QCOMPARE(cam.lastTruth().dCenterX, truthBad.dCenterX);
        QCOMPARE(cam.lastTruth().dAngleDeg, truthBad.dAngleDeg);
        frame = cam.grabOne(1000, strErr);  // 20261126 ZJH 记号用过一次就清了：第 3 帧，留着的不良请求用在这里
        QCOMPARE(frame->strSourceName, QStringLiteral("合成图 #3"));
        QVERIFY(cam.lastTruth().bBad);
        QCOMPARE(cam.produceCount(), quint64(4));
        // 20261126 ZJH 文件夹：放到第 2 张（也是最后一张）时重出还是它，再出才循环回第 1 张
        QTemporaryDir tmp;
        writeGray(tmp.filePath("a.png"), 8, 6, 10);
        writeGray(tmp.filePath("b.png"), 8, 6, 20);
        gw::FolderCamera folder(1, tmp.path(), true);
        QVERIFY(folder.open(strErr));
        QCOMPARE(folder.grabOne(1000, strErr)->strSourceName, QStringLiteral("a.png"));
        QCOMPARE(folder.grabOne(1000, strErr)->strSourceName, QStringLiteral("b.png"));
        folder.setRepeatNext(true);
        QCOMPARE(folder.grabOne(1000, strErr)->strSourceName, QStringLiteral("b.png"));
        QCOMPARE(folder.grabOne(1000, strErr)->strSourceName, QStringLiteral("a.png"));
        // 20261126 ZJH 没取成（坏图）也算一次出图：调用方靠次数认“相机最近出的是不是我手上那一帧”
        writeText(tmp.filePath("b.png"), "broken");
        const quint64 nBefore = folder.produceCount();
        QVERIFY(!folder.grabOne(1000, strErr));
        QCOMPARE(folder.produceCount(), nBefore + 1);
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
