// 20261127 ZJH 真相机上的图像方向（docs/18，用户 2026-11-27 接好相机要真机测）：只在设了 GW_HIK_SERIAL 时跑，没设跳过。
// 相机要对着一个不动、左右上下都不对称的画面。GW_HIK_ORIENT_OUT 指定存图目录；GW_HIK_ORIENT_EXPOSURE 设曝光（微秒，缺省 5000）。
//   grabs ：不变时抓几帧做底（两帧之间有多像 = 噪声底）；左右镜像、上下镜像、转 180° 各重开相机抓一帧，
//           和“不变的那帧照这个方向摆过”一样像（不低于噪声底多少），和没摆的那帧明显不像；图大小不变、不丢帧
//   live  ：转 180° 开实时 3 秒，取到的帧都是摆过的，相机不丢帧、不报警；量单拍多花多少时间；软触发连拍 5 张帧号连着
//   window：在真窗口里从「图像方向」下拉选转 180°，重新抓一帧，图是摆过的；开一会儿实时不报警；截图
#include <QtTest>

#include <QAbstractButton>
#include <QComboBox>
#include <QElapsedTimer>
#include <QLabel>
#include <cmath>
#include <mutex>

#include "AppController.h"
#include "MainWindow.h"
#include "Theme.h"
#include "gw/acq/CameraImageSource.h"
#include "gw/acq/ImageFile.h"
#include "gw/core/ImageOrient.h"

using namespace gw;

namespace {

// 20261127 ZJH 两张一样大的 8 位灰度图有多像（归一化相关系数，−1 ~ 1；每 4 个像素取一个，1200 万像素也只要几毫秒）。
// 大小、格式不一样返回 −2
double similarity(const Image& imgA, const Image& imgB) {
    if (imgA.isNull() || imgB.isNull() || imgA.width() != imgB.width() || imgA.height() != imgB.height() ||
        imgA.format() != PixelFormat::Mono8 || imgB.format() != PixelFormat::Mono8) {
        return -2.0;
    }
    double dSumA = 0, dSumB = 0, dSumAA = 0, dSumBB = 0, dSumAB = 0;
    qint64 nCount = 0;
    for (int nRow = 0; nRow < imgA.height(); nRow += 4) {
        const uchar* pA = imgA.constScanLine(nRow);
        const uchar* pB = imgB.constScanLine(nRow);
        for (int nCol = 0; nCol < imgA.width(); nCol += 4) {
            const double dA = pA[nCol];
            const double dB = pB[nCol];
            dSumA += dA;
            dSumB += dB;
            dSumAA += dA * dA;
            dSumBB += dB * dB;
            dSumAB += dA * dB;
            ++nCount;
        }
    }
    const double dVarA = dSumAA - dSumA * dSumA / nCount;
    const double dVarB = dSumBB - dSumB * dSumB / nCount;
    // 20261127 ZJH 有一张是一片平的（全黑、全白）：比不出来
    if (dVarA <= 0 || dVarB <= 0) {
        return 0.0;
    }
    return (dSumAB - dSumA * dSumB / nCount) / std::sqrt(dVarA * dVarB);
}

// 20261127 ZJH 平均灰度（看曝光合不合适）
double meanGray(const Image& img) {
    double dSum = 0;
    qint64 nCount = 0;
    for (int nRow = 0; nRow < img.height(); nRow += 4) {
        const uchar* pRow = img.constScanLine(nRow);
        for (int nCol = 0; nCol < img.width(); nCol += 4) {
            dSum += pRow[nCol];
            ++nCount;
        }
    }
    return nCount > 0 ? dSum / nCount : 0;
}

struct Alarms {
    std::mutex mutex;
    QStringList list;
    void add(const QString& str) {
        std::lock_guard<std::mutex> lock(mutex);
        list << str;
    }
    QStringList all() {
        std::lock_guard<std::mutex> lock(mutex);
        return list;
    }
};

}  // namespace

class TstHikOrient : public QObject {
    Q_OBJECT

private:
    QString m_strSerial;        // 20261127 ZJH 相机序列号
    QString m_strOut;           // 20261127 ZJH 存图目录
    double m_dExposure = 5000;  // 20261127 ZJH 曝光（微秒）
    Image m_imgRaw;             // 20261127 ZJH 不变时抓的一帧（后面几条拿它比）
    double m_dNoiseFloor = 0;   // 20261127 ZJH 不变时两帧之间有多像

    // 20261127 ZJH 一台海康相机（方向 strOrient）、一个用它的拍照位
    Project makeProject(const QString& strOrient) const {
        Project project;
        Camera camera;
        camera.nId = 1;
        camera.strName = QStringLiteral("相机1");
        camera.strKind = QStringLiteral("hik");
        camera.strSource = m_strSerial;
        camera.strOrient = strOrient;
        camera.nGrabTimeoutMs = 3000;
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

    ParamSet sourceParams() const {
        return ParamSet(JsonNode::object({{"exposureUs", JsonNode::number(m_dExposure)}}), {});
    }

    void save(const Image& img, const QString& strName) {
        QString strErr;
        QVERIFY2(writeImageFile(img, m_strOut + QLatin1Char('/') + strName, strErr), qPrintable(strErr));
    }

private Q_SLOTS:
    void initTestCase() {
        m_strSerial = qEnvironmentVariable("GW_HIK_SERIAL");
        if (m_strSerial.isEmpty()) {
            QSKIP("没设 GW_HIK_SERIAL");
        }
        m_strOut = qEnvironmentVariable("GW_HIK_ORIENT_OUT", QDir::tempPath() + "/gw_hik_orient");
        QDir().mkpath(m_strOut);
        if (qEnvironmentVariableIntValue("GW_HIK_ORIENT_EXPOSURE") > 0) {
            m_dExposure = qEnvironmentVariableIntValue("GW_HIK_ORIENT_EXPOSURE");
        }
        applyTheme(*qApp);
    }

    // 20261127 ZJH 三种方向各抓一帧，和不变的那帧照着摆过的一样像
    void grabs() {
        QString strErr;
        const ParamSet params = sourceParams();
        Project project = makeProject(QStringLiteral("none"));
        const Shot shot = project.listStations[0].listShots[0];
        {
            CameraImageSource source;
            QVERIFY2(source.open(project, strErr), qPrintable(strErr));
            ShotImages images;
            QVERIFY2(source.grab(shot, &params, 3000, images, strErr),
                     qPrintable(strErr));  // 20261127 ZJH 头一帧曝光刚设，不用
            QVERIFY2(source.grab(shot, &params, 3000, images, strErr), qPrintable(strErr));
            m_imgRaw = images[0].image;
            QVERIFY2(source.grab(shot, &params, 3000, images, strErr), qPrintable(strErr));
            m_dNoiseFloor = similarity(m_imgRaw, images[0].image);
            QCOMPARE(source.camera(1)->framesLost(), quint64(0));
        }
        save(m_imgRaw, QStringLiteral("none.png"));
        qInfo().noquote() << QStringLiteral("相机出图 %1 x %2，平均灰度 %3，不变时两帧之间相似 %4")
                                 .arg(m_imgRaw.width())
                                 .arg(m_imgRaw.height())
                                 .arg(meanGray(m_imgRaw), 0, 'f', 1)
                                 .arg(m_dNoiseFloor, 0, 'f', 4);
        QCOMPARE(m_imgRaw.format(), PixelFormat::Mono8);
        // 20261127 ZJH 画面在动、太暗太亮（全是噪声）：比不出来，明说
        QVERIFY2(m_dNoiseFloor > 0.9,
                 "不变时两帧之间都不像：画面在动，或者太暗太亮只剩噪声，调好曝光（GW_HIK_ORIENT_EXPOSURE）再跑");
        for (ImageOrient eOrient : {ImageOrient::LeftRight, ImageOrient::UpDown, ImageOrient::Rot180}) {
            project.listCameras[0].strOrient = orient::name(eOrient);
            CameraImageSource source;
            QVERIFY2(source.open(project, strErr), qPrintable(strErr));
            ShotImages images;
            QVERIFY2(source.grab(shot, &params, 3000, images, strErr), qPrintable(strErr));
            QVERIFY2(source.grab(shot, &params, 3000, images, strErr), qPrintable(strErr));
            const Image img = images[0].image;
            save(img, orient::name(eOrient) + QStringLiteral(".png"));
            QCOMPARE(img.width(), m_imgRaw.width());
            QCOMPARE(img.height(), m_imgRaw.height());
            const double dMapped = similarity(img, orient::apply(m_imgRaw, eOrient));  // 20261127 ZJH 和照着摆过的比
            const double dPlain = similarity(img, m_imgRaw);                           // 20261127 ZJH 和没摆的比
            qInfo().noquote() << QStringLiteral("%1：和不变那帧照着摆过的相似 %2，和没摆的相似 %3")
                                     .arg(orient::label(eOrient))
                                     .arg(dMapped, 0, 'f', 4)
                                     .arg(dPlain, 0, 'f', 4);
            // 20261127 ZJH 和照着摆过的一样像（比噪声底低不了 0.02）
            QVERIFY2(dMapped > m_dNoiseFloor - 0.02, qPrintable(orient::name(eOrient)));
            // 20261127 ZJH 和没摆的明显不像；画面本身对称（差不到 0.05）就分不出来，明说
            QVERIFY2(
                dPlain < dMapped - 0.05,
                qPrintable(
                    QStringLiteral("%1：画面太对称，摆没摆分不出来，换个不对称的画面").arg(orient::label(eOrient))));
            QCOMPARE(source.camera(1)->framesLost(), quint64(0));
        }
    }

    // 20261127 ZJH 转 180°：实时不丢帧、取到的都是摆过的；单拍多花多少时间；连拍帧号连着
    void live() {
        QVERIFY2(!m_imgRaw.isNull(), "要先跑 grabs");
        QString strErr;
        const ParamSet params = sourceParams();
        const Image imgWant = orient::apply(m_imgRaw, ImageOrient::Rot180);
        // 20261127 ZJH 单拍 10 次的平均用时：不变、转 180° 各量一遍
        double arrGrabMs[2] = {0, 0};
        for (int k = 0; k < 2; ++k) {
            Project project = makeProject(k == 0 ? QStringLiteral("none") : QStringLiteral("rot180"));
            const Shot shot = project.listStations[0].listShots[0];
            CameraImageSource source;
            QVERIFY2(source.open(project, strErr), qPrintable(strErr));
            ShotImages images;
            QVERIFY2(source.grab(shot, &params, 3000, images, strErr), qPrintable(strErr));
            QElapsedTimer timer;
            timer.start();
            for (int i = 0; i < 10; ++i) {
                QVERIFY2(source.grab(shot, &params, 3000, images, strErr), qPrintable(strErr));
            }
            arrGrabMs[k] = timer.nsecsElapsed() / 1e7;
        }
        qInfo().noquote() << QStringLiteral("单拍平均用时：不变 %1 ms，转 180° %2 ms")
                                 .arg(arrGrabMs[0], 0, 'f', 1)
                                 .arg(arrGrabMs[1], 0, 'f', 1);
        Project project = makeProject(QStringLiteral("rot180"));
        Shot shot = project.listStations[0].listShots[0];
        CameraImageSource source;
        Alarms alarms;
        source.setAlarmCallback([&alarms](const QString& str) { alarms.add(str); });
        QVERIFY2(source.open(project, strErr), qPrintable(strErr));
        ShotImages images;
        QVERIFY2(source.grab(shot, &params, 3000, images, strErr), qPrintable(strErr));  // 20261127 ZJH 先把曝光设下去
        // 20261127 ZJH 实时 3 秒，像界面那样隔一会儿取一次
        QVERIFY2(source.startLive(1, strErr), qPrintable(strErr));
        int nTaken = 0;         // 20261127 ZJH 取到几帧
        quint64 nFirstSeq = 0;  // 20261127 ZJH 头一帧、末一帧的相机帧号（相机这段时间一共出了几帧）
        quint64 nLastSeq = 0;
        double dWorst = 1.0;    // 20261127 ZJH 取到的帧里最不像的一帧
        qint64 nTakeMaxUs = 0;  // 20261127 ZJH 取一帧（含摆正）最长花多久
        QElapsedTimer timerLive;
        timerLive.start();
        while (timerLive.elapsed() < 3000) {
            QElapsedTimer timerTake;
            timerTake.start();
            const std::optional<Frame> frame = source.takeLiveFrame(1);
            if (frame) {
                nTakeMaxUs = std::max(nTakeMaxUs, timerTake.nsecsElapsed() / 1000);
                ++nTaken;
                nFirstSeq = nFirstSeq == 0 ? frame->nSeq : nFirstSeq;
                nLastSeq = frame->nSeq;
                dWorst = std::min(dWorst, similarity(frame->image, imgWant));
            }
            QTest::qWait(20);
        }
        source.stopLive(1);
        qInfo().noquote() << QStringLiteral(
                                 "实时 3 秒：取到 %1 帧，相机出了 %2 帧，取一帧（含摆正）最长 %3 ms，最不像的一帧相似 "
                                 "%4，相机丢帧 %5")
                                 .arg(nTaken)
                                 .arg(nLastSeq - nFirstSeq + 1)
                                 .arg(nTakeMaxUs / 1000.0, 0, 'f', 1)
                                 .arg(dWorst, 0, 'f', 4)
                                 .arg(source.camera(1)->framesLost());
        QVERIFY(nTaken >= 5);
        QVERIFY2(dWorst > m_dNoiseFloor - 0.02, "实时取到的帧不是摆过的");
        QCOMPARE(source.camera(1)->framesLost(), quint64(0));
        QVERIFY2(alarms.all().isEmpty(), qPrintable(alarms.all().join(QLatin1Char('\n'))));
        // 20261127 ZJH 关了实时回软触发：连拍 5 张，都是摆过的，帧号一张接一张
        shot.acquire.strMode = QStringLiteral("burst");
        QVERIFY2(source.beginBurst(shot, &params, 5, strErr), qPrintable(strErr));
        quint64 nPrevSeq = 0;
        for (int i = 0; i < 5; ++i) {
            const std::optional<Frame> frame = source.nextBurstFrame(shot, &params, 3000, strErr);
            QVERIFY2(frame, qPrintable(strErr));
            QVERIFY(similarity(frame->image, imgWant) > m_dNoiseFloor - 0.02);
            if (i > 0) {
                QCOMPARE(frame->nSeq, nPrevSeq + 1);
            }
            nPrevSeq = frame->nSeq;
        }
        source.endBurst(shot);
        QCOMPARE(source.camera(1)->framesLost(), quint64(0));
        QVERIFY2(alarms.all().isEmpty(), qPrintable(alarms.all().join(QLatin1Char('\n'))));
    }

    // 20261127 ZJH 真窗口里走一遍：选海康相机、抓一帧、下拉选转 180°、再抓一帧、开一会儿实时、撤销
    void window() {
        QVERIFY2(!m_imgRaw.isNull(), "要先跑 grabs");
        QTemporaryDir tmp;
        AppController ctrl(tmp.filePath("data"), nullptr, true);
        MainWindow window(ctrl);
        window.resize(1440, 860);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QString strErr;
        QVERIFY2(ctrl.newProject("真相机方向", "品种1", {{"工位1", 1}}, strErr), qPrintable(strErr));
        Camera cfg = ctrl.doc()->project.listCameras.first();
        cfg.strKind = QStringLiteral("hik");
        cfg.strSource = m_strSerial;
        cfg.nGrabTimeoutMs = 3000;
        QVERIFY2(ctrl.setCameraConfig(cfg.nId, cfg, strErr), qPrintable(strErr));
        const int nSource = ctrl.currentShot()->listTools.first().nId;
        QVERIFY2(ctrl.setParam(nSource, "exposureUs", JsonNode::number(m_dExposure), strErr), qPrintable(strErr));
        ctrl.selectTool(nSource);
        ctrl.setView(AppController::View::Tool);
        QVERIFY2(ctrl.grab(strErr), qPrintable(strErr));
        QVERIFY2(ctrl.grab(strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        const Image imgNone = ctrl.pinned()->first().image;
        QVERIFY(similarity(imgNone, m_imgRaw) > m_dNoiseFloor - 0.02);
        // 20261127 ZJH 真相机抓到了图：面板上写的是“当前图：相机第几帧”，不是“还没抓图”
        auto* pFrameName = window.findChild<QLabel*>(QStringLiteral("sourceFrame"));
        QVERIFY(pFrameName);
        QVERIFY2(pFrameName->text().startsWith(QStringLiteral("当前图：相机第")), qPrintable(pFrameName->text()));
        window.grab().save(m_strOut + QStringLiteral("/window_none.png"));
        // 20261127 ZJH 下拉里选转 180°（和人点一样）
        auto* pCombo = window.findChild<QComboBox*>(QStringLiteral("cameraOrient"));
        QVERIFY(pCombo && pCombo->isVisible());
        const int nIndex = pCombo->findData(QStringLiteral("rot180"));
        QVERIFY(nIndex >= 0);
        pCombo->setCurrentIndex(nIndex);
        Q_EMIT pCombo->activated(nIndex);
        QCoreApplication::processEvents();
        QCOMPARE(ctrl.doc()->project.listCameras.first().strOrient, QStringLiteral("rot180"));
        QVERIFY(!ctrl.pinned() || ctrl.pinned()->isEmpty());  // 20261127 ZJH 钉图作废
        QVERIFY2(ctrl.grab(strErr), qPrintable(strErr));
        QVERIFY2(ctrl.grab(strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        const Image imgRot = ctrl.pinned()->first().image;
        const double dMapped = similarity(imgRot, orient::apply(imgNone, ImageOrient::Rot180));
        const double dPlain = similarity(imgRot, imgNone);
        qInfo().noquote() << QStringLiteral("真窗口里转 180°：和照着摆过的相似 %1，和没摆的相似 %2")
                                 .arg(dMapped, 0, 'f', 4)
                                 .arg(dPlain, 0, 'f', 4);
        QVERIFY(dMapped > m_dNoiseFloor - 0.02);
        QVERIFY(dPlain < dMapped - 0.05);
        window.grab().save(m_strOut + QStringLiteral("/window_rot180.png"));
        // 20261127 ZJH 实时 2 秒：钉图跟着换、还是摆过的，没有报警
        const int nAlarmsBefore = static_cast<int>(ctrl.alarms().size());
        const QDateTime dtBefore =
            ctrl.pinned()->first().dtTime;  // 20261127 ZJH 相机重新开始采集帧号会从头数，按时间看
        QTest::mouseClick(window.findChild<QAbstractButton*>(QStringLiteral("btnLive")), Qt::LeftButton);
        QVERIFY(ctrl.live());
        QTest::qWait(2000);
        QVERIFY(ctrl.pinned()->first().dtTime > dtBefore.addMSecs(1000));
        QVERIFY(similarity(ctrl.pinned()->first().image, orient::apply(imgNone, ImageOrient::Rot180)) >
                m_dNoiseFloor - 0.02);
        QTest::mouseClick(window.findChild<QAbstractButton*>(QStringLiteral("btnLive")), Qt::LeftButton);
        QVERIFY(!ctrl.live());
        QStringList listNewAlarms;
        for (qsizetype i = nAlarmsBefore; i < ctrl.alarms().size(); ++i) {
            listNewAlarms << ctrl.alarms()[i].strText;
        }
        QVERIFY2(listNewAlarms.isEmpty(), qPrintable(listNewAlarms.join(QLatin1Char('\n'))));
        // 20261127 ZJH 撤销回不变：再抓到的是没摆的
        QVERIFY(ctrl.undo());
        QCoreApplication::processEvents();
        QCOMPARE(ctrl.doc()->project.listCameras.first().strOrient, QStringLiteral("none"));
        QVERIFY2(ctrl.grab(strErr), qPrintable(strErr));
        QVERIFY(similarity(ctrl.pinned()->first().image, imgNone) > m_dNoiseFloor - 0.02);
    }
};

QTEST_MAIN(TstHikOrient)
#include "tst_hik_orient.moc"
