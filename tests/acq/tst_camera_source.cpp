// 20261123 ZJH 取图来源（docs/05 第 14 节“相机”）：硬触发帧先到、指令先到、多一帧、少一帧、留太久；调机切回软触发
// 用合成图模拟相机设成硬触发，simulateHardwareTrigger 代替 PLC 给相机的 IO
#include <QImage>
#include <QTemporaryDir>
#include <QtTest>
#include <mutex>
#include <thread>

#include "gw/acq/CameraImageSource.h"
#include "gw/acq/LineScan.h"
#include "gw/acq/SimCameras.h"
#include "gw/core/ImageOrient.h"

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
    // 20261125 ZJH 按相机分段（docs/11 Q8 / Q23）：两台软触发相机一起取，图按给的顺序、带各自相机号，每台用自己那段的曝光；
    // 有一台不存在：整拍失败，说清是哪台
    void grabSegments() {
        Project project = makeProject();
        project.listCameras[0].strTrigger = QStringLiteral("software");
        Camera camera2 = project.listCameras[0];
        camera2.nId = 2;
        camera2.strName = QStringLiteral("相机2");
        project.listCameras.append(camera2);
        CameraImageSource source;
        QString strErr;
        QVERIFY2(source.open(project, strErr), qPrintable(strErr));
        const Shot& shot = project.listStations[0].listShots[0];
        const ParamSet params1(
            JsonNode::object({{"camera", JsonNode::number(1)}, {"exposureUs", JsonNode::number(3000)}}), {});
        const ParamSet params2(
            JsonNode::object({{"camera", JsonNode::number(2)}, {"exposureUs", JsonNode::number(7000)}}), {});
        ShotImages images;
        QVERIFY2(source.grabSegments(shot, {{2, &params2}, {1, &params1}}, 1000, images, strErr), qPrintable(strErr));
        QCOMPARE(images.size(), 2);
        QCOMPARE(images[0].nCameraId, 2);
        QCOMPARE(images[1].nCameraId, 1);
        QVERIFY(!images[0].image.isNull() && !images[1].image.isNull());
        // 20261125 ZJH 模拟相机曝光长的图亮：相机2（7000 us）比相机1（3000 us）亮
        auto meanOf = [](const Image& img) {
            double dSum = 0;
            for (int y = 0; y < img.height(); ++y) {
                const uchar* pRow = img.constScanLine(y);
                for (int x = 0; x < img.width(); ++x) {
                    dSum += pRow[x];
                }
            }
            return dSum / (double(img.width()) * img.height());
        };
        QVERIFY2(meanOf(images[0].image) > meanOf(images[1].image) + 5,
                 qPrintable(QStringLiteral("%1 %2").arg(meanOf(images[0].image)).arg(meanOf(images[1].image))));
        const ParamSet params9(JsonNode::object({{"camera", JsonNode::number(9)}}), {});
        QVERIFY(!source.grabSegments(shot, {{1, &params1}, {9, &params9}}, 1000, images, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("相机 9")), qPrintable(strErr));
        QVERIFY(images.isEmpty());
    }

    // 20261124 ZJH 连拍（docs/07 第 4 节）：生产时硬触发的帧按到达顺序一张不丢（留多久都不当多余帧），帧号连续；
    // 模拟丢帧时帧号跳号、报“丢了”；软触发的相机生产时连拍开始不了；调机时软触发每取一张现拍一张
    void burstFrames() {
        Project project = makeProject();
        project.listStations[0].listShots[0].acquire.strMode = QStringLiteral("burst");
        CameraImageSource source;
        Alarms alarms;
        source.setAlarmCallback([&alarms](const QString& str) { alarms.add(str); });
        source.setStaleFrameMs(100);
        QString strErr;
        QVERIFY2(source.open(project, strErr), qPrintable(strErr));
        auto* pCamera = dynamic_cast<SimCamera*>(source.camera(1));
        const Shot& shot = project.listStations[0].listShots[0];
        // 20261124 ZJH 调机：软触发，每取一张现拍
        QVERIFY2(source.beginBurst(shot, nullptr, 5, strErr), qPrintable(strErr));
        std::optional<Frame> frameSoft = source.nextBurstFrame(shot, nullptr, 1000, strErr);
        QVERIFY2(frameSoft, qPrintable(strErr));
        source.endBurst(shot);
        // 20261124 ZJH 生产：硬触发，连出 5 帧，过了“留太久”的时间才取，照样按顺序全在
        QVERIFY(source.setProduction(true, strErr));
        QVERIFY2(source.beginBurst(shot, nullptr, 5, strErr), qPrintable(strErr));
        for (int i = 0; i < 5; ++i) {
            if (i == 3) {
                pCamera->simulateLostFrames(1);  // 20261124 ZJH 第 4 帧之前丢一帧
            }
            QVERIFY(pCamera->simulateHardwareTrigger(strErr));
        }
        QTest::qWait(250);
        QList<quint64> listSeq;
        while (std::optional<Frame> frame = source.nextBurstFrame(shot, nullptr, 0, strErr)) {
            listSeq.append(frame->nSeq);
        }
        QCOMPARE(listSeq.size(), 5);
        QCOMPARE(listSeq[3], listSeq[2] + 2);  // 20261124 ZJH 跳了一号
        QCOMPARE(alarms.count(QStringLiteral("多了")), 0);
        QTRY_COMPARE_WITH_TIMEOUT(alarms.count(QStringLiteral("丢了 1 帧")), 1, 2000);
        QVERIFY(!source.nextBurstFrame(shot, nullptr, 50, strErr));  // 20261124 ZJH 没有了：超时
        source.endBurst(shot);
        source.setProduction(false, strErr);
        // 20261124 ZJH 软触发的相机（没接触发线时模拟，用户定）：生产时也能连拍，每取一张现拍一张，帧号连续
        project.listCameras[0].strTrigger = QStringLiteral("software");
        CameraImageSource sourceSoft;
        QVERIFY(sourceSoft.open(project, strErr));
        QVERIFY(sourceSoft.setProduction(true, strErr));
        QVERIFY2(sourceSoft.beginBurst(shot, nullptr, 2, strErr), qPrintable(strErr));
        const std::optional<Frame> frameA = sourceSoft.nextBurstFrame(shot, nullptr, 1000, strErr);
        const std::optional<Frame> frameB = sourceSoft.nextBurstFrame(shot, nullptr, 1000, strErr);
        QVERIFY(frameA && frameB);
        QCOMPARE(frameB->nSeq, frameA->nSeq + 1);
        QVERIFY(!sourceSoft.nextBurstFrame(shot, nullptr, 20, strErr));  // 20261124 ZJH 拍够 2 张就不拍了
        sourceSoft.endBurst(shot);
    }

    // 20261129 ZJH 连拍用的是图像源指定的相机（不是拍照位的第一台）：连拍结束要清这台，不能清错相机——
    // 清错了这台留着连拍时多出来的帧，下一条单拍指令拿到的是连拍的旧帧
    void burstEndsChosenCamera() {
        Project project = makeProject();
        Camera camera2 = project.listCameras[0];
        camera2.nId = 2;
        camera2.strName = QStringLiteral("相机2");
        project.listCameras.append(camera2);
        CameraImageSource source;
        QString strErr;
        QVERIFY2(source.open(project, strErr), qPrintable(strErr));
        QVERIFY(source.setProduction(true, strErr));
        auto* pCamera2 = dynamic_cast<SimCamera*>(source.camera(2));
        QVERIFY(pCamera2);
        const Shot& shot = project.listStations[0].listShots[0];  // 20261129 ZJH 拍照位的相机是 1
        const ParamSet params(JsonNode::object({{"camera", JsonNode::number(2)}}), {});
        QVERIFY2(source.beginBurst(shot, &params, 1, strErr), qPrintable(strErr));
        QVERIFY(pCamera2->simulateHardwareTrigger(strErr));
        QVERIFY(pCamera2->simulateHardwareTrigger(strErr));  // 20261129 ZJH 多出来的一帧
        QVERIFY(source.nextBurstFrame(shot, &params, 1000, strErr));
        source.endBurst(shot);
        ShotImages images;
        QVERIFY(!source.grab(shot, &params, 200, images, strErr));  // 20261129 ZJH 没有新 IO：等到超时
        QVERIFY2(strErr.contains(QStringLiteral("硬触发")), qPrintable(strErr));
    }

    // 20261129 ZJH 连拍中硬触发的相机掉线：取图方说这一串收不下去了（重连上也不算，中间的帧可能丢了），
    // 下一串重新开始才算
    void burstCameraLost() {
        Project project = makeProject();
        project.listStations[0].listShots[0].acquire.strMode = QStringLiteral("burst");
        CameraImageSource source;
        QString strErr;
        QVERIFY2(source.open(project, strErr), qPrintable(strErr));
        QVERIFY(source.setProduction(true, strErr));
        auto* pCamera = dynamic_cast<SimCamera*>(source.camera(1));
        const Shot& shot = project.listStations[0].listShots[0];
        QVERIFY(source.beginBurst(shot, nullptr, 3, strErr));
        QVERIFY(source.burstAlive(shot, nullptr, strErr));
        pCamera->simulateDisconnect();
        QElapsedTimer timer;
        timer.start();
        QVERIFY(!source.nextBurstFrame(shot, nullptr, 2000, strErr));  // 20261129 ZJH 不等到超时
        QVERIFY(timer.elapsed() < 1000);
        QVERIFY(!source.burstAlive(shot, nullptr, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("掉线")) && strErr.contains(QStringLiteral("相机1")),
                 qPrintable(strErr));
        pCamera->simulateReconnect();
        QVERIFY(!source.burstAlive(shot, nullptr, strErr));  // 20261129 ZJH 这一串还是不算
        source.endBurst(shot);
        QVERIFY(source.beginBurst(shot, nullptr, 3, strErr));
        QVERIFY2(source.burstAlive(shot, nullptr, strErr), qPrintable(strErr));
        source.endBurst(shot);
    }

    // 20261129 ZJH 起不了线程（系统资源不够）时分段取图就在当前线程顺着取，结果一样，不让异常穿出去
    void grabSegmentsWithoutThreads() {
        Project project = makeProject();
        project.listCameras[0].strTrigger = QStringLiteral("software");
        Camera camera2 = project.listCameras[0];
        camera2.nId = 2;
        camera2.strName = QStringLiteral("相机2");
        project.listCameras.append(camera2);
        CameraImageSource source;
        QString strErr;
        QVERIFY2(source.open(project, strErr), qPrintable(strErr));
        const Shot& shot = project.listStations[0].listShots[0];
        const ParamSet params1(JsonNode::object({{"camera", JsonNode::number(1)}}), {});
        const ParamSet params2(JsonNode::object({{"camera", JsonNode::number(2)}}), {});
        CameraImageSource::setThreadStartFailForTest(true);
        ShotImages images;
        const bool bOk = source.grabSegments(shot, {{1, &params1}, {2, &params2}}, 1000, images, strErr);
        CameraImageSource::setThreadStartFailForTest(false);
        QVERIFY2(bOk, qPrintable(strErr));
        QCOMPARE(images.size(), 2);
        QCOMPARE(images[0].nCameraId, 1);
        QCOMPARE(images[1].nCameraId, 2);
    }

    // 20261124 ZJH 线扫（docs/07 第 5 节）：模拟线扫相机按块出行，收齐 3 趟往右拼（去掉重叠）和整张场景逐像素一样；
    // 往下拼、重叠太大、块宽不一样明确报错；收不齐（超时）报第几趟缺多少行
    void lineScan() {
        Project project = makeProject();
        project.listCameras[0].strTrigger = QStringLiteral("software");
        project.listCameras[0].strSource = QStringLiteral("synth:") + lineScanPresetName();
        Shot& shot = project.listStations[0].listShots[0];
        shot.acquire.strMode = QStringLiteral("linescan");
        shot.acquire.nLines = 1000;
        shot.acquire.nPasses = 3;
        shot.acquire.strStitch = QStringLiteral("right");
        shot.acquire.nOverlap = 50;
        CameraImageSource source;
        QString strErr;
        QVERIFY2(source.open(project, strErr), qPrintable(strErr));
        auto* pCamera = dynamic_cast<LineScanSimCamera*>(source.camera(1));
        QVERIFY(pCamera);
        ShotImages images;
        QVERIFY2(source.grab(shot, nullptr, 1000, images, strErr), qPrintable(strErr));
        QCOMPARE(images.size(), 1);
        QVERIFY(images[0].image == pCamera->scene());  // 20261124 ZJH 拼好的和整张场景一样
        QCOMPARE(images[0].image.width(), 2900);
        // 20261124 ZJH 每趟 600 行（块 250 行不整除）：多出来的行留给下一趟，照样能拼
        shot.acquire.nLines = 600;
        QVERIFY2(source.grab(shot, nullptr, 1000, images, strErr), qPrintable(strErr));
        QCOMPARE(images[0].image.height(), 600);
        // 20261124 ZJH 往下拼
        QList<Image> listParts{cropRows(pCamera->scene(), 0, 400), cropRows(pCamera->scene(), 380, 620)};
        const Image imgDown = stitchPasses(listParts, false, 20, strErr);
        QVERIFY2(imgDown == pCamera->scene(), qPrintable(strErr));
        QVERIFY(stitchPasses(listParts, false, 400, strErr).isNull());  // 20261124 ZJH 重叠比一趟还高
        QVERIFY2(strErr.contains(QStringLiteral("重叠")), qPrintable(strErr));
        Image imgNarrow = Image::create(10, 5, PixelFormat::Mono8, [](int, uchar*, qsizetype) {});
        QVERIFY(joinRows({listParts[0], imgNarrow}, strErr).isNull());
        QVERIFY2(strErr.contains(QStringLiteral("块大小不一样")), qPrintable(strErr));
        // 20261124 ZJH 生产时硬触发：没有行来，超时报第几趟缺多少行
        project.listCameras[0].strTrigger = QStringLiteral("hardware");
        CameraImageSource sourceHw;
        QVERIFY(sourceHw.open(project, strErr));
        QVERIFY(sourceHw.setProduction(true, strErr));
        shot.acquire.nLines = 1000;
        QVERIFY(!sourceHw.grab(shot, nullptr, 200, images, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("第 1 趟只收到 0 行")), qPrintable(strErr));
    }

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

    // 20261129 ZJH 硬触发等 IO 时相机报一帧取图失败（海康丢包的残帧不交出来也是这样报）：这条指令马上回失败、
    // 说清原因，不等到超时报“触发信号没来”，也不拿后面的帧顶替
    void hardwareGrabFailure() {
        QTemporaryDir tmp;  // 20261129 ZJH 空文件夹：回放相机出不了图，发“取图失败”
        Project project = makeProject();
        project.listCameras[0].strSource = tmp.path();
        CameraImageSource source;
        QString strErr;
        QVERIFY2(source.open(project, strErr), qPrintable(strErr));
        QVERIFY(source.setProduction(true, strErr));
        auto* pCamera = dynamic_cast<SimCamera*>(source.camera(1));
        QVERIFY(pCamera);
        QVERIFY(!pCamera->simulateHardwareTrigger(strErr));  // 20261129 ZJH 相机这一帧失败了
        const Shot& shot = project.listStations[0].listShots[0];
        ShotImages images;
        QElapsedTimer timer;
        timer.start();
        QVERIFY(!source.grab(shot, nullptr, 3000, images, strErr));
        QVERIFY(timer.elapsed() < 2000);
        QVERIFY2(strErr.contains(QStringLiteral("没有图片")) && strErr.contains(QStringLiteral("相机1")),
                 qPrintable(strErr));
        // 20261129 ZJH 报过的失败只顶一条指令：下一条照常等帧（没帧就超时）
        QVERIFY(!source.grab(shot, nullptr, 200, images, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("硬触发")), qPrintable(strErr));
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

    // 20261127 ZJH 图像方向（docs/18）：两台相机读同一张图，一台不变、一台设了方向——单拍、分段、连拍的每一张、
    // 实时取走的每一帧、生产时硬触发的帧，设了方向的那台出来的都是另一台的图照这个方向摆过的；相机号这些不变；
    // 线扫是拼好的整张图摆一次（和整张场景摆过的逐像素一样）；方向不认识时打不开，说清是哪台
    void orientedFrames() {
        QTemporaryDir tmp;
        // 20261127 ZJH 一张左右、上下都不对称的图（宽不是 4 的倍数）
        QImage image(203, 101, QImage::Format_Grayscale8);
        for (int nRow = 0; nRow < image.height(); ++nRow) {
            for (int nCol = 0; nCol < image.width(); ++nCol) {
                image.scanLine(nRow)[nCol] = static_cast<uchar>((nRow * 3 + nCol * 5 + (nCol > 150 ? 90 : 0)) & 0xFF);
            }
        }
        const QString strPath = tmp.filePath(QStringLiteral("part.png"));
        QVERIFY(image.save(strPath));
        for (ImageOrient eOrient : {ImageOrient::LeftRight, ImageOrient::UpDown, ImageOrient::Rot180}) {
            Project project = makeProject();
            project.listCameras[0].strTrigger = QStringLiteral("software");
            project.listCameras[0].strSource = strPath;
            Camera camera2 = project.listCameras[0];
            camera2.nId = 2;
            camera2.strName = QStringLiteral("相机2");
            camera2.strOrient = orient::name(eOrient);
            project.listCameras.append(camera2);
            Shot shot = project.listStations[0].listShots[0];
            CameraImageSource source;
            QString strErr;
            QVERIFY2(source.open(project, strErr), qPrintable(strErr));
            const ParamSet params1(JsonNode::object({{"camera", JsonNode::number(1)}}), {});
            const ParamSet params2(JsonNode::object({{"camera", JsonNode::number(2)}}), {});
            // 20261127 ZJH 单拍
            ShotImages imagesRaw;
            ShotImages imagesOriented;
            QVERIFY2(source.grab(shot, &params1, 1000, imagesRaw, strErr), qPrintable(strErr));
            QVERIFY2(source.grab(shot, &params2, 1000, imagesOriented, strErr), qPrintable(strErr));
            const Image imgRaw = imagesRaw[0].image;
            const Image imgWant = orient::apply(imgRaw, eOrient);
            QCOMPARE(imgRaw.width(), 203);
            QVERIFY(imgWant != imgRaw);
            QVERIFY2(imagesOriented[0].image == imgWant, qPrintable(orient::name(eOrient)));
            QCOMPARE(imagesOriented[0].nCameraId, 2);
            QVERIFY(imagesOriented[0].nSeq >= 1);
            // 20261127 ZJH 按相机分段：两台一起取，各按各的方向
            ShotImages imagesBoth;
            QVERIFY2(source.grabSegments(shot, {{2, &params2}, {1, &params1}}, 1000, imagesBoth, strErr),
                     qPrintable(strErr));
            QVERIFY(imagesBoth[0].image == imgWant);
            QVERIFY(imagesBoth[1].image == imgRaw);
            // 20261127 ZJH 连拍：每一张都摆
            shot.acquire.strMode = QStringLiteral("burst");
            shot.acquire.listCameraIds = {2};
            QVERIFY2(source.beginBurst(shot, nullptr, 2, strErr), qPrintable(strErr));
            for (int i = 0; i < 2; ++i) {
                const std::optional<Frame> frame = source.nextBurstFrame(shot, nullptr, 1000, strErr);
                QVERIFY2(frame, qPrintable(strErr));
                QVERIFY(frame->image == imgWant);
            }
            source.endBurst(shot);
            // 20261127 ZJH 实时：取走的每一帧都是摆过的（相机线程里只留最新一帧，取的时候才摆）；
            // 没开实时、相机不存在取不到；关了实时再单拍还是摆过的
            QVERIFY(!source.takeLiveFrame(2));
            QVERIFY2(source.startLive(2, strErr), qPrintable(strErr));
            int nLive = 0;  // 20261127 ZJH 取到了几帧
            QElapsedTimer timerLive;
            timerLive.start();
            while (nLive < 3 && timerLive.elapsed() < 3000) {
                if (const std::optional<Frame> frame = source.takeLiveFrame(2)) {
                    QVERIFY(frame->image == imgWant);
                    QCOMPARE(frame->nCameraId, 2);
                    ++nLive;
                }
                QTest::qWait(5);
            }
            QCOMPARE(nLive, 3);
            QVERIFY(!source.takeLiveFrame(99));
            source.stopLive(2);
            QVERIFY(!source.takeLiveFrame(2));  // 20261127 ZJH 关了：没取走的那一帧不留
            QVERIFY2(source.grab(shot, &params2, 1000, imagesOriented, strErr), qPrintable(strErr));
            QVERIFY(imagesOriented[0].image == imgWant);
            // 20261127 ZJH 生产、硬触发（帧先到留着，指令到了取）：取到的也是摆过的；硬触发连拍的每一张也是
            Project projectHw = project;
            projectHw.listCameras[1].strTrigger = QStringLiteral("hardware");
            CameraImageSource sourceHw;
            QVERIFY2(sourceHw.open(projectHw, strErr), qPrintable(strErr));
            QVERIFY(sourceHw.setProduction(true, strErr));
            auto* pCameraHw = dynamic_cast<SimCamera*>(sourceHw.camera(2));
            QVERIFY(pCameraHw);
            Shot shotHw = projectHw.listStations[0].listShots[0];
            shotHw.acquire.listCameraIds = {2};
            QVERIFY(pCameraHw->simulateHardwareTrigger(strErr));
            ShotImages imagesHw;
            QVERIFY2(sourceHw.grab(shotHw, nullptr, 1000, imagesHw, strErr), qPrintable(strErr));
            QVERIFY(imagesHw[0].image == imgWant);
            shotHw.acquire.strMode = QStringLiteral("burst");
            QVERIFY2(sourceHw.beginBurst(shotHw, nullptr, 2, strErr), qPrintable(strErr));
            QVERIFY(pCameraHw->simulateHardwareTrigger(strErr));
            QVERIFY(pCameraHw->simulateHardwareTrigger(strErr));
            for (int i = 0; i < 2; ++i) {
                const std::optional<Frame> frame = sourceHw.nextBurstFrame(shotHw, nullptr, 1000, strErr);
                QVERIFY2(frame, qPrintable(strErr));
                QVERIFY(frame->image == imgWant);
            }
            sourceHw.endBurst(shotHw);
        }
        // 20261127 ZJH 线扫：3 趟往右拼，拼好的整张图摆一次（一块一块摆的话上下镜像、转 180° 对不上）
        for (ImageOrient eOrient : {ImageOrient::LeftRight, ImageOrient::UpDown, ImageOrient::Rot180}) {
            Project project = makeProject();
            project.listCameras[0].strTrigger = QStringLiteral("software");
            project.listCameras[0].strSource = QStringLiteral("synth:") + lineScanPresetName();
            project.listCameras[0].strOrient = orient::name(eOrient);
            Shot& shot = project.listStations[0].listShots[0];
            shot.acquire.strMode = QStringLiteral("linescan");
            shot.acquire.nLines = 1000;
            shot.acquire.nPasses = 3;
            shot.acquire.strStitch = QStringLiteral("right");
            shot.acquire.nOverlap = 50;
            CameraImageSource source;
            QString strErr;
            QVERIFY2(source.open(project, strErr), qPrintable(strErr));
            auto* pCamera = dynamic_cast<LineScanSimCamera*>(source.camera(1));
            QVERIFY(pCamera);
            ShotImages images;
            QVERIFY2(source.grab(shot, nullptr, 1000, images, strErr), qPrintable(strErr));
            QCOMPARE(images.size(), 1);
            QVERIFY2(images[0].image == orient::apply(pCamera->scene(), eOrient), qPrintable(orient::name(eOrient)));
            QVERIFY(images[0].image != pCamera->scene());
        }
        // 20261127 ZJH 方案文件里的方向不认识（手改坏了）：打不开，说清是哪台，不悄悄当成不变
        Project projectBad = makeProject();
        projectBad.listCameras[0].strOrient = QStringLiteral("rot90");
        CameraImageSource sourceBad;
        QString strErr;
        QVERIFY(!sourceBad.open(projectBad, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("相机1")) && strErr.contains(QStringLiteral("图像方向")),
                 qPrintable(strErr));
    }

    // 20261128 ZJH 一台打不开（图片文件夹不在）不连累别的：open 报它、别的照常取图；取它报它打不开的原因
    void oneBadCameraKeepsOthers() {
        Project project = makeProject();
        project.listCameras[0].strTrigger = QStringLiteral("software");
        Camera cameraBad = project.listCameras[0];
        cameraBad.nId = 5;
        cameraBad.strName = QStringLiteral("相机5");
        cameraBad.strSource = QStringLiteral("C:/没有这个文件夹/1mark");
        project.listCameras.append(cameraBad);
        Shot shotBad = project.listStations[0].listShots[0];
        shotBad.nId = 4;
        shotBad.strName = QStringLiteral("拍照位2");
        shotBad.acquire.listCameraIds = {5};
        CameraImageSource source;
        QString strErr;
        QVERIFY(!source.open(project, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("相机5")) && strErr.contains(QStringLiteral("不存在")) &&
                     !strErr.contains(QStringLiteral("相机1")),
                 qPrintable(strErr));
        QVERIFY(source.openFailure(1).isEmpty());
        QVERIFY(source.openFailure(5).contains(QStringLiteral("1mark")));
        QVERIFY(source.camera(1));
        QVERIFY(!source.camera(5));
        ShotImages images;
        QVERIFY2(source.grab(project.listStations[0].listShots[0], nullptr, 1000, images, strErr), qPrintable(strErr));
        QCOMPARE(images.size(), 1);
        QVERIFY(!source.grab(shotBad, nullptr, 1000, images, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("相机5")) && strErr.contains(QStringLiteral("不存在")),
                 qPrintable(strErr));
        QVERIFY(images.isEmpty());
        QVERIFY(!source.startLive(5, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("1mark")), qPrintable(strErr));
        // 20261128 ZJH 关了再开：原因跟着这次打开走
        source.close();
        QVERIFY(source.openFailure(5).isEmpty());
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
