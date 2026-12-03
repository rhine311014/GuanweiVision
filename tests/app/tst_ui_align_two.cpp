// 20261127 ZJH 对位：两台相机各看一个对位 Mark（docs/17 第 1 节；拍照位按相机分段，docs/11 Q23）。
// 评审发现“调机状态下第二台相机标不了”，这一组专门盯多相机：
// 标定页给两台相机各训练标定 Mark（抓图要取到选的那一台）；PLC 在调机状态逐台做对位标定（参数 2 = 第几台相机）；
// 两个轮廓匹配各在自己那一段；示教；生产中随机来料偏差两次内到位，实物和示教位置差 < 0.01 mm。
#include <QtTest>

#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QRegularExpression>
#include <QTabWidget>
#include <QTableWidget>

#include "AppController.h"
#include "MainWindow.h"
#include "PlcTestServer.h"
#include "Theme.h"
#include "gw/acq/AlignSimCam.h"
#include "gw/core/Align.h"
#include "gw/core/ModelEdit.h"
#include "gw/core/PlcMap.h"

using namespace gw;
using gw::test::PlcTestServer;

namespace {

constexpr int s_nBase = 100;  // 20261127 ZJH 新建方案的工位 1 基址（缺省 100）

double dist(const QPointF& a, const QPointF& b) {
    return std::hypot(a.x() - b.x(), a.y() - b.y());
}

// 20261127 ZJH 平台的位姿
struct Pose {
    double dX = 0;
    double dY = 0;
    double dT = 0;
};

// 20261127 ZJH 一条指令的回复
struct Reply {
    int nResult = -999;      // 20261127 ZJH 结果码；等不到 −999
    QList<qint32> listData;  // 20261127 ZJH 回复数据四个双字
    Pose pose() const { return {listData.value(0) / 1000.0, listData.value(1) / 1000.0, listData.value(2) / 1000.0}; }
};

// 20261127 ZJH 扮演 PLC：写当前轴位、当前角度、参数，发一条指令并等回复
Reply send(PlcTestServer& server, int nCode, qint32 nParam1, qint32 nParam2, const Pose& pose, int nTimeoutMs = 20000) {
    server.setWord(s_nBase + plc::s_nVisionTrigger, 0);
    server.setDword(s_nBase + plc::s_nAxis, plc::scaledValue(pose.dX, 3));
    server.setDword(s_nBase + plc::s_nAxis + 2, plc::scaledValue(pose.dY, 3));
    server.setDword(s_nBase + plc::s_nAxisTheta, plc::scaledValue(pose.dT, 3));
    server.setDword(s_nBase + plc::s_nParam1, nParam1);
    server.setDword(s_nBase + plc::s_nParam2, nParam2);
    server.setWord(s_nBase + plc::s_nCommand, static_cast<quint16>(nCode));
    server.setWord(s_nBase + plc::s_nPlcTrigger, 1);
    QElapsedTimer timer;
    timer.start();
    Reply reply;
    while (server.word(s_nBase + plc::s_nVisionTrigger) != 1) {
        if (timer.elapsed() > nTimeoutMs) {
            return reply;
        }
        QTest::qWait(2);
    }
    reply.nResult = static_cast<qint16>(server.word(s_nBase + plc::s_nResultCode));
    for (int i = 0; i < 4; ++i) {
        reply.listData.append(server.dword(s_nBase + plc::s_nReplyData + 2 * i));
    }
    if (static_cast<qint16>(server.word(s_nBase + plc::s_nEchoCommand)) != nCode) {
        reply.nResult = -998;  // 20261127 ZJH 回显要对
    }
    server.setWord(s_nBase + plc::s_nVisionTrigger, 0);  // 20261127 ZJH 取走
    return reply;
}

}  // namespace

class TstUiAlignTwo : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_tmp;  // 20261127 ZJH 数据根
    std::unique_ptr<AppController> m_pCtrl;
    std::unique_ptr<MainWindow> m_pWindow;
    std::unique_ptr<PlcTestServer> m_pServer;
    AlignSimSpec m_spec;  // 20261127 ZJH 场景：两台相机隔 40 mm，各看产品上的一个 Mark（标定也用这两个 Mark）
    int m_nShot = 0;      // 20261127 ZJH 对位抓点的拍照位 id
    int m_nStation = 0;   // 20261202 ZJH 工位 id（对位按工位配）
    int m_nCam1 = 0;      // 20261127 ZJH 两台相机
    int m_nCam2 = 0;
    int m_nLeft = 0;  // 20261127 ZJH 两个轮廓匹配（各在自己那一段）
    int m_nRight = 0;
    const Pose m_poseHome{1.0, -0.5, 0.2};  // 20261127 ZJH 平台拍照时停的位置

    template <typename W = QWidget>
    W* find(const QString& strName) {
        return m_pWindow->findChild<W*>(strName);
    }

    const Camera& camera(int nId) const { return *findCamera(m_pCtrl->doc()->project, nId); }

    // 20261203 ZJH 设了 GW_UI_SHOTS=<目录> 时截一张主窗口（操作卡 11 的图从这里来）；系统设置开着时另截一张它
    void snap(const QString& strWhat) {
        const QString strDir = qEnvironmentVariable("GW_UI_SHOTS");  // 20261203 ZJH 截图放哪；没设就不截
        if (strDir.isEmpty()) {
            return;  // 20261203 ZJH 平时跑用例不截图
        }
        QDir().mkpath(strDir);
        // 20261203 ZJH 前面留下的提示条不进截图（操作卡用这些图）
        if (QWidget* pToast = find("toast")) {
            pToast->hide();
        }
        QTest::qWait(200);  // 20261203 ZJH 等右栏排完版再截（折行的字要多排一两轮才到位）
        m_pWindow->grab().save(QStringLiteral("%1/align_two_%2.png").arg(strDir, strWhat));
        // 20261203 ZJH 系统设置是单独的窗口，截主窗口截不到
        if (QWidget* pDlg = find("systemSettingsDialog"); pDlg && pDlg->isVisible()) {
            pDlg->grab().save(QStringLiteral("%1/align_two_%2_dialog.png").arg(strDir, strWhat));
        }
    }

    // 20261127 ZJH 位姿写进假 PLC（调机〔抓一帧〕时软件读它），模拟相机也直接设上
    void moveTo(const Pose& pose) {
        m_pServer->setDword(s_nBase + plc::s_nAxis, plc::scaledValue(pose.dX, 3));
        m_pServer->setDword(s_nBase + plc::s_nAxis + 2, plc::scaledValue(pose.dY, 3));
        m_pServer->setDword(s_nBase + plc::s_nAxisTheta, plc::scaledValue(pose.dT, 3));
        setAlignSimPose(pose.dX, pose.dY, pose.dT);
    }

    // 20261127 ZJH 第 nMark 个 Mark 在第 nCameraIndex 台相机的图里的位置（真值）
    QPointF markPx(int nMark, int nCameraIndex, const Pose& pose) const {
        return alignSimToPixel(m_spec, nCameraIndex, alignSimMark(m_spec, nMark, pose.dX, pose.dY, pose.dT));
    }

    // 20261127 ZJH 走一遍对位标定：标拍照位里第 nCameraNo 台相机；返回最后一条回复
    Reply runCalib(int nCameraNo, int* pPointsOut) {
        Reply reply = send(*m_pServer, plc::s_nCmdAlignCalibStart, 1, nCameraNo, m_poseHome);
        int nPoints = 0;
        while (reply.nResult == plc::s_nResultMoveTo && nPoints < 20) {
            ++nPoints;
            reply = send(*m_pServer, plc::s_nCmdAlignCalibStep, 1, 0, reply.pose());
        }
        *pPointsOut = nPoints;
        return reply;
    }

    // 20261127 ZJH 在钉图上 ptCenter 处画训练框、训练
    void trainAt(int nToolId, const QPointF& ptCenter, double dSize) {
        QString strErr;
        m_pCtrl->selectTool(nToolId);
        QVERIFY2(
            m_pCtrl->setParams(nToolId,
                               {{QStringLiteral("box"), JsonNode::object({{"x", JsonNode::number(ptCenter.x())},
                                                                          {"y", JsonNode::number(ptCenter.y())},
                                                                          {"w", JsonNode::number(dSize)},
                                                                          {"h", JsonNode::number(dSize)}})},
                                {QStringLiteral("origin"), JsonNode::object({{"x", JsonNode::number(ptCenter.x())},
                                                                             {"y", JsonNode::number(ptCenter.y())}})}},
                               QStringLiteral("画训练框"), strErr, QString()),
            qPrintable(strErr));
        QVERIFY2(m_pCtrl->runAction(nToolId, "train", strErr), qPrintable(strErr));
    }

private Q_SLOTS:
    void initTestCase() {
        QVERIFY(m_tmp.isValid());
        applyTheme(*qApp);
        m_spec.listCameraCenters = {QPointF(-20.0, 30.0), QPointF(20.0, 30.0)};
        m_spec.ptRotCenter = QPointF(2.0, -3.0);
        m_spec.nThetaSign = 1;
        m_spec.dCameraRotDeg = -1.0;
        // 20261127 ZJH 平台停在拍照位置时，两个 Mark 各在自己那台相机的视野中间附近
        m_spec.listMarks = {QPointF(0.0, 0.0), QPointF(0.0, 0.0)};
        const QList<QPointF> listWant{QPointF(-20.3, 30.1), QPointF(20.2, 29.8)};
        for (int i = 0; i < 2; ++i) {
            // 20261127 ZJH 两个 Mark 的中心和来料偏差无关（偏差是 0），逐个反推原点状态下的位置
            AlignSimSpec specOne = m_spec;
            specOne.listMarks = {QPointF(0.0, 0.0)};
            m_spec.listMarks[i] =
                listWant[i] - alignSimMark(specOne, 0, m_poseHome.dX, m_poseHome.dY, m_poseHome.dT) + QPointF(0, 0);
        }
        // 20261127 ZJH 上面按“转过以后落在哪”减了一次平移，还差旋转：直接解一遍核对，不对就再修一次
        for (int nRound = 0; nRound < 20; ++nRound) {
            for (int i = 0; i < 2; ++i) {
                m_spec.listMarks[i] +=
                    listWant[i] - alignSimMark(m_spec, i, m_poseHome.dX, m_poseHome.dY, m_poseHome.dT);
            }
        }
        for (int i = 0; i < 2; ++i) {
            QVERIFY(dist(alignSimMark(m_spec, i, m_poseHome.dX, m_poseHome.dY, m_poseHome.dT), listWant[i]) < 1e-6);
        }
        setAlignSimSpec(m_spec);
        m_pServer = std::make_unique<PlcTestServer>(PlcTestServer::Kind::Mc);
        QVERIFY(m_pServer->listen());
        m_pCtrl = std::make_unique<AppController>(m_tmp.filePath("data"), nullptr, true);
        m_pWindow = std::make_unique<MainWindow>(*m_pCtrl);
        m_pWindow->resize(1440, 860);
        m_pWindow->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_pWindow.get()));
        QString strErr;
        QVERIFY2(m_pCtrl->newProject("双相机对位", "品种1", {{"工位1", 2}}, strErr), qPrintable(strErr));
        m_nShot = m_pCtrl->currentShotId();
        m_nStation = findStationOfShot(m_pCtrl->doc()->project, m_nShot)->nId;
        QCOMPARE(m_pCtrl->doc()->project.listCameras.size(), 2);
        m_nCam1 = m_pCtrl->doc()->project.listCameras[0].nId;
        m_nCam2 = m_pCtrl->doc()->project.listCameras[1].nId;
        for (const int nCameraId : {m_nCam1, m_nCam2}) {
            QVERIFY2(m_pCtrl->setCameraSource(nCameraId, QStringLiteral("synth:") + alignSimPresetName(), strErr),
                     qPrintable(strErr));
        }
        PlcSettings settings;
        settings.strKind = QStringLiteral("mc3e");
        settings.strHost = QStringLiteral("127.0.0.1");
        settings.nPort = m_pServer->port();
        settings.strDevice = QStringLiteral("D");
        settings.nAckTimeoutMs = 2000;
        QVERIFY2(m_pCtrl->setPlcSettings(settings, strErr), qPrintable(strErr));
        QTRY_COMPARE_WITH_TIMEOUT(m_pCtrl->plcState(), AppController::PlcState::Connected, 3000);
    }

    void cleanupTestCase() {
        if (m_pCtrl && m_pCtrl->running()) {
            m_pCtrl->stop();
        }
        m_pWindow.reset();
        m_pCtrl.reset();
        setAlignSimSpec(AlignSimSpec{});  // 20261127 ZJH 进程内共用，改回缺省
    }

    // 20261127 ZJH 拍照位改成对位、分成两段：图像源（相机 1）、轮廓匹配、图像源（相机 2）、轮廓匹配
    void setupSegments() {
        QString strErr;
        QVERIFY2(m_pCtrl->setShotPieces(QStringLiteral("align"), strErr), qPrintable(strErr));
        QVERIFY(m_pCtrl->session().execute(
            "分两段",
            [&](Document& doc, QString& e) {
                const int nSource1 = findShot(doc.project, m_nShot)->listTools[0].nId;
                m_nLeft = insertTool(doc, m_nShot, nSource1, "shape", "左 Mark", e);
                const int nSource2 = insertTool(doc, m_nShot, m_nLeft, "source", "图像源2", e);
                m_nRight = insertTool(doc, m_nShot, nSource2, "shape", "右 Mark", e);
                return m_nRight > 0 &&
                       setToolParams(doc, 1, nSource1, JsonNode::object({{"camera", JsonNode::number(m_nCam1)}}), e) &&
                       setToolParams(doc, 1, nSource2, JsonNode::object({{"camera", JsonNode::number(m_nCam2)}}), e);
            },
            strErr));
        QCOMPARE(align::pointToolIds(*m_pCtrl->currentShot()), (QList<int>{m_nLeft, m_nRight}));
        QCOMPARE(m_pCtrl->segmentSources(*m_pCtrl->currentShot()).size(), 2);
    }

    // 20261127 ZJH 标定页：两台相机各抓一帧（取到的是选的那一台，不是第一个图像源那一台）、各训练标定 Mark；
    // PLC 在调机状态逐台做对位标定，第二台也标得了；两台标出来的换算和真值差 < 0.01 mm
    void calibrateBoth() {
        QString strErr;
        moveTo(m_poseHome);
        m_pCtrl->setView(AppController::View::Calib);
        const QList<int> listCameras{m_nCam1, m_nCam2};
        for (int i = 0; i < 2; ++i) {
            const int nCameraId = listCameras[i];
            m_pCtrl->setCalibCamera(nCameraId);
            QCoreApplication::processEvents();
            QVERIFY2(m_pCtrl->setCameraFilm(nCameraId, 0, 0, 0.8, 0.01, 0.5, strErr), qPrintable(strErr));
            QVERIFY2(m_pCtrl->calibGrab(strErr), qPrintable(strErr));
            QCOMPARE(m_pCtrl->calibView(nCameraId).frame.nCameraId, nCameraId);
            AppController::MarkBox box = m_pCtrl->calibMarkBox(nCameraId);
            box.ptCenter = markPx(i, i, m_poseHome);
            box.dW = box.dH = m_spec.dMarkSize / m_spec.dMmPerPx + 40;
            box.ptOrigin = box.ptCenter;
            QVERIFY2(m_pCtrl->setCalibMarkBox(nCameraId, box, strErr), qPrintable(strErr));
            QVERIFY2(m_pCtrl->trainCalibMark(strErr), qPrintable(strErr));
            QVERIFY(m_pCtrl->calibMarkTrained(nCameraId));
        }
        for (int i = 0; i < 2; ++i) {
            int nPoints = 0;
            const Reply reply = runCalib(i + 1, &nPoints);
            QVERIFY2(reply.nResult == 1,
                     qPrintable(
                         QStringLiteral("相机 %1：结果码 %2，走了 %3 点").arg(i + 1).arg(reply.nResult).arg(nPoints)));
            QCOMPARE(nPoints, 13);
            QCoreApplication::processEvents();
            const AlignCalib calib = camera(listCameras[i]).align;
            QVERIFY(calib.isValid());
            QCOMPARE(calib.nThetaSign, 1);
            // 20261127 ZJH 这台相机视野里几个位置换成平台坐标，和真值（机台坐标 − 旋转中心）差 < 0.01 mm
            for (const QPointF& ptOff : {QPointF(-4, -3), QPointF(4, 3), QPointF(0, 0)}) {
                const QPointF ptWorld = m_spec.listCameraCenters[i] + ptOff;
                const double dErr =
                    dist(align::pixelToStage(calib, alignSimToPixel(m_spec, i, ptWorld)), ptWorld - m_spec.ptRotCenter);
                QVERIFY2(dErr < 0.01, qPrintable(QStringLiteral("相机 %1 差 %2 mm").arg(i + 1).arg(dErr)));
            }
        }
    }

    // 20261127 ZJH 两个轮廓匹配各在自己那台相机的图上训练；示教；生产中来料偏差两次内到位
    void teachAndAlign() {
        QString strErr;
        moveTo(m_poseHome);
        m_pCtrl->setView(AppController::View::Tool);
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        QCOMPARE(m_pCtrl->pinned()->size(), 2);
        const double dBox = m_spec.dMarkSize / m_spec.dMmPerPx + 40;
        trainAt(m_nLeft, markPx(0, 0, m_poseHome), dBox);
        trainAt(m_nRight, markPx(1, 1, m_poseHome), dBox);
        QVERIFY(m_pCtrl->toolRun(m_nLeft) && m_pCtrl->toolRun(m_nLeft)->result.ok());
        QVERIFY(m_pCtrl->toolRun(m_nRight) && m_pCtrl->toolRun(m_nRight)->result.ok());
        QCOMPARE(m_pCtrl->toolRun(m_nLeft)->nCameraId, m_nCam1);
        QCOMPARE(m_pCtrl->toolRun(m_nRight)->nCameraId, m_nCam2);
        QVERIFY2(m_pCtrl->teachAlignTarget(strErr), qPrintable(strErr));
        const AlignRecipe recipe = m_pCtrl->alignRecipe(m_nStation);
        QCOMPARE(recipe.listTargets.size(), 2);
        QCOMPARE(recipe.listTargets[0].nCameraId, m_nCam1);
        QCOMPARE(recipe.listTargets[1].nCameraId, m_nCam2);
        QVERIFY(!recipe.listTargets[0].strStamp.isEmpty());
        QVERIFY2(m_pCtrl->canStart(strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Production, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        struct Part {
            double dX, dY, dDeg;
        };
        for (const Part& part : {Part{0.6, -0.4, 0.5}, Part{-0.5, 0.7, -0.6}}) {
            AlignSimSpec specNow = m_spec;
            specNow.dOffsetX = part.dX;
            specNow.dOffsetY = part.dY;
            specNow.dOffsetDeg = part.dDeg;
            setAlignSimSpec(specNow);
            Pose pose = m_poseHome;
            bool bInPosition = false;
            int nTries = 0;
            while (!bInPosition && nTries < 4) {
                ++nTries;
                const Reply reply = send(*m_pServer, plc::s_nCmdAlign, 1, 0, pose);
                QCOMPARE(reply.nResult, 1);
                bInPosition = reply.listData.value(3) == 1;
                if (!bInPosition) {
                    pose.dX += reply.listData.value(0) / 1000.0;
                    pose.dY += reply.listData.value(1) / 1000.0;
                    pose.dT += reply.listData.value(2) / 1000.0;
                }
            }
            QVERIFY2(bInPosition && nTries <= 3, qPrintable(QString::number(nTries)));
            // 20261127 ZJH 实物：两个 Mark 和示教时的机台位置差 < 0.01 mm（两台相机的标定在同一套平台坐标里才对得拢）
            for (int nMark = 0; nMark < 2; ++nMark) {
                const double dErr = dist(alignSimMark(specNow, nMark, pose.dX, pose.dY, pose.dT),
                                         alignSimMark(m_spec, nMark, m_poseHome.dX, m_poseHome.dY, m_poseHome.dT));
                QVERIFY2(dErr < 0.01, qPrintable(QStringLiteral("Mark %1 对完还差 %2 mm").arg(nMark + 1).arg(dErr)));
            }
        }
        setAlignSimSpec(m_spec);
        QVERIFY(!m_pCtrl->lineStopped());
        m_pCtrl->stop();
    }

    // 20261202 ZJH 目标现拍的 2V2（用户 2026-12-02：“一个拍照位拍对象的两点、另一个拍目标的两点”）：
    // 拍照号小的先拍——拍照位 1 抓目标（拍一次），拍照位 2 抓对象（平台走完补偿只重拍它）；
    // 分次拍（「对位」带拍照号，没拍全回 102）和全拍（「对位（全拍）」一条指令）都走一遍
    void liveTarget() {
        QString strErr;
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Setup, strErr), qPrintable(strErr));
        m_pCtrl->selectShot(m_nShot);
        // 20261202 ZJH 照抄一个拍照位（同样两台相机、两个训练好的轮廓匹配），用途选成对位抓点；它的拍照号是 2
        QVERIFY2(m_pCtrl->addShot(strErr), qPrintable(strErr));
        const int nShot2 = m_pCtrl->currentShotId();
        QVERIFY(nShot2 != m_nShot);
        QVERIFY2(m_pCtrl->setShotPieces(nShot2, QStringLiteral("align"), strErr), qPrintable(strErr));
        QCOMPARE(m_pCtrl->currentShot()->nNo, 2);
        // 20261202 ZJH 拍照位 1 改成抓目标：目标还是示教的，用不上抓目标的拍照位，不让开始生产，说清怎么改
        QVERIFY2(m_pCtrl->setShotAlignRole(m_nShot, QStringLiteral("target"), strErr), qPrintable(strErr));
        QVERIFY(!m_pCtrl->setShotAlignRole(m_nShot, QStringLiteral("both"), strErr));
        QString strWhy;
        QVERIFY(!m_pCtrl->canStart(strWhy));
        QVERIFY2(strWhy.contains(QStringLiteral("抓目标")), qPrintable(strWhy));
        // 20261202 ZJH 工位的目标改成现拍：不用示教，能开始
        StationAlign setting = findStation(m_pCtrl->doc()->project, m_nStation)->align;
        QCOMPARE(setting.nPairs, 2);
        setting.strTarget = QStringLiteral("live");
        QVERIFY2(m_pCtrl->setStationAlign(m_nStation, setting, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->canStart(strWhy), qPrintable(strWhy));
        // 20261202 ZJH 设置不对的改不进去：对位方式 1 个点、2V2 配对角线交点
        StationAlign settingBad = setting;
        settingBad.nPairs = 1;
        QVERIFY(!m_pCtrl->setStationAlign(m_nStation, settingBad, strErr));
        settingBad = setting;
        settingBad.strMethod = QStringLiteral("diag");
        QVERIFY(!m_pCtrl->setStationAlign(m_nStation, settingBad, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("4V4")), qPrintable(strErr));
        // 20261202 ZJH 调机画面：点一览里对象点、目标点各 2 个；目标现拍不用示教，〔记成目标〕收起来
        m_pCtrl->setView(AppController::View::Shot);
        QCoreApplication::processEvents();
        const QString strPoints = find<QLabel>("alignPoints")->text();
        QVERIFY2(strPoints.contains(QStringLiteral("对象点（2 个）：")) &&
                     strPoints.contains(QStringLiteral("目标点（2 个）：")),
                 qPrintable(strPoints));
        QVERIFY2(find<QLabel>("alignTaught")->text().contains(QStringLiteral("不用示教")),
                 qPrintable(find<QLabel>("alignTaught")->text()));
        QVERIFY(!find("btnAlignTeach")->isVisible());
        QCOMPARE(find<QComboBox>("alignRole")->currentData().toString(), QStringLiteral("object"));
        QCOMPARE(find<QComboBox>("alignTargetFrom")->currentData().toString(), QStringLiteral("live"));
        QVERIFY(!m_pCtrl->teachAlignTarget(strErr));
        QVERIFY2(strErr.contains(QStringLiteral("不用示教")), qPrintable(strErr));
        snap(QStringLiteral("shot_panel"));
        // 20261203 ZJH 系统设置 · 平台类型：这个工位一行（2V2、现拍），两个拍照位各一行（抓目标、抓对象）
        QTest::mouseClick(find<QAbstractButton>("btnSystemSettings"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(find("systemSettingsDialog") && find("systemSettingsDialog")->isVisible(), 3000);
        // 20261203 ZJH 按页名找“平台类型”那一页（页序变了是失败，不是崩）
        auto* pSysTabs = find<QTabWidget>("sysTabs");
        QVERIFY(pSysTabs);
        int nStagePage = -1;
        for (int i = 0; i < pSysTabs->count(); ++i) {
            if (pSysTabs->tabText(i) == QStringLiteral("平台类型")) {
                nStagePage = i;
            }
        }
        QVERIFY(nStagePage >= 0);
        pSysTabs->setCurrentIndex(nStagePage);
        QCoreApplication::processEvents();
        auto* pSysMode = find<QComboBox>(QStringLiteral("sysAlignMode_%1").arg(m_nStation));
        auto* pSysTarget = find<QComboBox>(QStringLiteral("sysAlignTarget_%1").arg(m_nStation));
        auto* pSysType1 = find<QComboBox>(QStringLiteral("sysStageType_%1").arg(m_nShot));
        auto* pSysType2 = find<QComboBox>(QStringLiteral("sysStageType_%1").arg(nShot2));
        QVERIFY(pSysMode && pSysTarget && pSysType1 && pSysType2);
        QCOMPARE(pSysMode->currentData().toInt(), 2);
        QCOMPARE(pSysTarget->currentData().toString(), QStringLiteral("live"));
        QCOMPARE(pSysType1->currentData().toString(), QStringLiteral("target"));
        QCOMPARE(pSysType2->currentData().toString(), QStringLiteral("object"));
        snap(QStringLiteral("stage"));
        QTest::mouseClick(find<QAbstractButton>("btnSysClose"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(!find("systemSettingsDialog"), 3000);
        // 20261202 ZJH 按两个拍照位钉着的图算一遍：两张是同一张图（照抄带过来的），对象就在目标上，到位
        const AppController::AlignPreview preview = m_pCtrl->alignPreview();
        QVERIFY2(preview.bSolved && preview.solution.bOk && preview.solution.bInPosition,
                 qPrintable(preview.strNeeds + preview.solution.strWhy));
        // ---- 生产
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Production, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        // 20261202 ZJH 没拍目标就拍对象（拍照号 2）：−2，要从拍照号最小的那个拍起
        QCOMPARE(send(*m_pServer, plc::s_nCmdAlign, 2, 0, m_poseHome).nResult, -2);
        const quint64 nCountBefore = m_pCtrl->alignState(m_nStation).nCount;
        struct Part {
            double dX, dY, dDeg;
        };
        int nSolved = 0;  // 20261202 ZJH 算出过几次补偿（生产画面上的次数）
        for (const Part& part : {Part{0.5, 0.3, -0.4}, Part{-0.7, -0.2, 0.6}}) {
            // 20261202 ZJH 目标：产品放得正时两个 Mark 在的地方（模拟里就是平台在示教位置、没有来料偏差时拍一张）
            setAlignSimSpec(m_spec);
            QCOMPARE(send(*m_pServer, plc::s_nCmdAlign, 1, 0, m_poseHome).nResult, plc::s_nResultNextPos);
            // 20261202 ZJH 对象：来料偏了；拍对象、走补偿、只重拍对象，直到到位
            AlignSimSpec specNow = m_spec;
            specNow.dOffsetX = part.dX;
            specNow.dOffsetY = part.dY;
            specNow.dOffsetDeg = part.dDeg;
            setAlignSimSpec(specNow);
            Pose pose = m_poseHome;
            bool bInPosition = false;
            int nTries = 0;
            while (!bInPosition && nTries < 4) {
                ++nTries;
                const Reply reply = send(*m_pServer, plc::s_nCmdAlign, 2, 0, pose);
                QCOMPARE(reply.nResult, 1);
                ++nSolved;
                bInPosition = reply.listData.value(3) == 1;
                if (!bInPosition) {
                    pose.dX += reply.listData.value(0) / 1000.0;
                    pose.dY += reply.listData.value(1) / 1000.0;
                    pose.dT += reply.listData.value(2) / 1000.0;
                }
            }
            QVERIFY2(bInPosition && nTries >= 2 && nTries <= 3, qPrintable(QString::number(nTries)));
            // 20261202 ZJH 实物：对象的两个 Mark 到了目标的机台位置（差 < 0.01 mm）
            for (int nMark = 0; nMark < 2; ++nMark) {
                const double dErr = dist(alignSimMark(specNow, nMark, pose.dX, pose.dY, pose.dT),
                                         alignSimMark(m_spec, nMark, m_poseHome.dX, m_poseHome.dY, m_poseHome.dT));
                QVERIFY2(dErr < 0.01, qPrintable(QStringLiteral("Mark %1 对完还差 %2 mm").arg(nMark + 1).arg(dErr)));
            }
            // 20261202 ZJH 到位了这一件就完了：再单发拍对象是 −2（上一件的目标不能拼到下一件上）
            QCOMPARE(send(*m_pServer, plc::s_nCmdAlign, 2, 0, pose).nResult, -2);
        }
        // 20261202 ZJH 没拍全（回 102）不算一次对位；算出来的每次都算
        QTRY_VERIFY_WITH_TIMEOUT(m_pCtrl->alignState(m_nStation).nCount == nCountBefore + nSolved, 3000);
        // 20261202 ZJH 拍完对象以后平台又动了才拍目标（把顺序反过来发做不到，这里用全拍之外的办法造）：
        // 目标拍照位 1 → 对象拍照位 2 之间没问题；对位（全拍）一条指令两个都拍——对象就在目标上，到位、补偿接近 0
        setAlignSimSpec(m_spec);
        Reply replyAll = send(*m_pServer, plc::s_nCmdAlignAll, 0, 0, m_poseHome);
        QCOMPARE(replyAll.nResult, 1);
        QCOMPARE(replyAll.listData.value(3), 1);
        QVERIFY(std::abs(replyAll.listData.value(0)) <= 5 && std::abs(replyAll.listData.value(1)) <= 5 &&
                std::abs(replyAll.listData.value(2)) <= 10);
        // 20261203 ZJH 生产画面：按相机分成的每一块标题写“找到”，不写 NG——对位的拍不判好坏，
        // 新建拍照位自带的「判定」（没定上下限）不能把每块都标成 NG；右栏检查项列的是 4 个对位点，都找到
        {
            const QList<QLabel*> listSegTitles =
                m_pWindow->findChildren<QLabel*>(QRegularExpression(QStringLiteral("^tileSegTitle_%1_").arg(nShot2)));
            QCOMPARE(listSegTitles.size(), 2);
            for (QLabel* pSegTitle : listSegTitles) {
                QTRY_VERIFY2_WITH_TIMEOUT(pSegTitle->text().contains(QStringLiteral("找到")) &&
                                              !pSegTitle->text().contains(QStringLiteral("没找到")) &&
                                              !pSegTitle->text().contains(QStringLiteral("NG")),
                                          qPrintable(pSegTitle->text()), 3000);
            }
            auto* pItems = find<QTableWidget>("itemTable");
            QVERIFY(pItems);
            QTRY_COMPARE_WITH_TIMEOUT(pItems->rowCount(), 4, 3000);
            // 20261203 ZJH 点号按工位排、分对象和目标：拍照位 1 抓目标点 1、2，拍照位 2 抓对象点 1、2
            const QStringList listWant{QStringLiteral("目标点 1 · "), QStringLiteral("目标点 2 · "),
                                       QStringLiteral("对象点 1 · "), QStringLiteral("对象点 2 · ")};
            for (int nRow = 0; nRow < 4; ++nRow) {
                QCOMPARE(pItems->item(nRow, 3)->text(), QStringLiteral("找到"));
                QVERIFY2(pItems->item(nRow, 1)->text().startsWith(listWant[nRow]),
                         qPrintable(pItems->item(nRow, 1)->text()));
            }
            const QLabel* pTileTitle2 = find<QLabel>(QStringLiteral("tileTitle_%1").arg(nShot2));
            QVERIFY(pTileTitle2);
            QTRY_VERIFY2_WITH_TIMEOUT(pTileTitle2->text().contains(QStringLiteral("到位")) &&
                                          !pTileTitle2->text().contains(QStringLiteral("没到位")),
                                      qPrintable(pTileTitle2->text()), 3000);
        }
        snap(QStringLiteral("production"));
        // 20261202 ZJH 全拍：对象点找不到（平台走远了，Mark 出了视野）→ −6，不是成功
        replyAll = send(*m_pServer, plc::s_nCmdAlignAll, 0, 0, Pose{m_poseHome.dX + 30, m_poseHome.dY, m_poseHome.dT});
        QCOMPARE(replyAll.nResult, -6);
        QCOMPARE(replyAll.listData, (QList<qint32>{0, 0, 0, 0}));
        // 20261203 ZJH 界面上也要看得出（全拍从拍照号最小的拍起，目标拍照位 1 先没找到，后面的不拍了）：它的每块标题红字“没找到”，检查项里有“没找到”的行（不能还是上一拍的“找到”）
        {
            const QList<QLabel*> listSegTitles =
                m_pWindow->findChildren<QLabel*>(QRegularExpression(QStringLiteral("^tileSegTitle_%1_").arg(m_nShot)));
            QCOMPARE(listSegTitles.size(), 2);
            for (QLabel* pSegTitle : listSegTitles) {
                QTRY_VERIFY2_WITH_TIMEOUT(pSegTitle->text().contains(QStringLiteral("没找到")),
                                          qPrintable(pSegTitle->text()), 3000);
            }
            auto* pItems = find<QTableWidget>("itemTable");
            int nMissing = 0;  // 20261203 ZJH 检查项里“没找到”的行数
            for (int nRow = 0; nRow < pItems->rowCount(); ++nRow) {
                nMissing += pItems->item(nRow, 3)->text() == QStringLiteral("没找到") ? 1 : 0;
            }
            QVERIFY2(nMissing >= 2, qPrintable(QString::number(nMissing)));
        }
        // 20261202 ZJH 生产画面：两个拍照位的标题上写着抓的是哪一边、这个工位的对位方式
        auto* pTitle1 = find<QLabel>(QStringLiteral("tileTitle_%1").arg(m_nShot));
        auto* pTitle2 = find<QLabel>(QStringLiteral("tileTitle_%1").arg(nShot2));
        QVERIFY(pTitle1 && pTitle2);
        QTRY_VERIFY2_WITH_TIMEOUT(pTitle1->text().contains(QStringLiteral("抓目标点")) &&
                                      pTitle1->text().contains(QStringLiteral("2V2 对位")),
                                  qPrintable(pTitle1->text()), 3000);
        QVERIFY2(pTitle2->text().contains(QStringLiteral("抓对象点")), qPrintable(pTitle2->text()));
        // 20261202 ZJH 记录：一个工位一个文件
        const QString strDir = m_tmp.filePath(
            QStringLiteral("data/align/%1").arg(QDate::currentDate().toString(QStringLiteral("yyyyMMdd"))));
        const QStringList listCsv = QDir(strDir).entryList({QStringLiteral("*.csv")}, QDir::Files);
        QVERIFY2(listCsv.size() == 1 && listCsv.first().contains(QStringLiteral("工位")),
                 qPrintable(listCsv.join(QLatin1Char(' '))));
        QVERIFY(!m_pCtrl->lineStopped());
        m_pCtrl->stop();
        setAlignSimSpec(m_spec);
    }

    // 20261202 ZJH 相机映射（docs/17 第 2.5 节）：相机 2 不做对位标定，靠从相机 1 映射过来的换算对位——
    // 映射取“和相机 2 自己那份对位标定等价”的那一个（相机 2 像素 → 平台坐标 → 相机 1 像素），对出来要和原来一样准；
    // 来源相机的对位标定没了就不让开始生产
    void mappedCamera() {
        QString strErr;
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Setup, strErr), qPrintable(strErr));
        const AlignCalib calib1 = findCamera(m_pCtrl->doc()->project, m_nCam1)->align;
        const AlignCalib calib2 = findCamera(m_pCtrl->doc()->project, m_nCam2)->align;
        QVERIFY(calib1.isValid() && calib2.isValid());
        // 20261202 ZJH 相机 2 的像素 p → 平台坐标 A2·p + t2 → 相机 1 的像素 A1⁻¹·(A2·p + t2 − t1)
        const double dDet = calib1.dA * calib1.dE - calib1.dB * calib1.dD;
        const double arrInv[2][2] = {{calib1.dE / dDet, -calib1.dB / dDet}, {-calib1.dD / dDet, calib1.dA / dDet}};
        CameraMap map;
        map.nFromCameraId = m_nCam1;
        map.dA = arrInv[0][0] * calib2.dA + arrInv[0][1] * calib2.dD;
        map.dB = arrInv[0][0] * calib2.dB + arrInv[0][1] * calib2.dE;
        map.dC = arrInv[0][0] * (calib2.dC - calib1.dC) + arrInv[0][1] * (calib2.dF - calib1.dF);
        map.dD = arrInv[1][0] * calib2.dA + arrInv[1][1] * calib2.dD;
        map.dE = arrInv[1][0] * calib2.dB + arrInv[1][1] * calib2.dE;
        map.dF = arrInv[1][0] * (calib2.dC - calib1.dC) + arrInv[1][1] * (calib2.dF - calib1.dF);
        map.nImageWidth = calib2.nImageWidth;
        map.nImageHeight = calib2.nImageHeight;
        map.nFromWidth = calib1.nImageWidth;
        map.nFromHeight = calib1.nImageHeight;
        map.nPoints = 9;
        map.strPlate = QStringLiteral("calplate_40mm.cpd");
        map.strTime = QStringLiteral("2026-12-02T15:00:00");
        // 20261202 ZJH 相机 2 的对位标定清掉、换成映射（界面上是标定页〔清掉对位标定〕+〔算映射〕；这里直接改方案）
        const auto editCamera = [&](int nCameraId, const std::function<void(Camera&)>& fnEdit) {
            QString strWhy;
            return m_pCtrl->session().execute(
                QStringLiteral("用例改相机"),
                [&](Document& docEdit, QString&) {
                    fnEdit(*findCamera(docEdit.project, nCameraId));
                    return true;
                },
                strWhy);
        };
        QVERIFY(editCamera(m_nCam2, [&](Camera& camera) {
            camera.align = AlignCalib{};
            camera.alignMap = map;
        }));
        QString strWhy;
        QVERIFY2(m_pCtrl->canStart(strWhy), qPrintable(strWhy));
        // 20261202 ZJH 调机里对位那一栏：不再说相机 2 没标定
        m_pCtrl->selectShot(m_nShot);
        m_pCtrl->setView(AppController::View::Shot);
        QCoreApplication::processEvents();
        QVERIFY2(!find<QLabel>("alignNote")->text().contains(QStringLiteral("对位标定")),
                 qPrintable(find<QLabel>("alignNote")->text()));
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Production, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        // 20261202 ZJH 目标（拍照位 1）拍一次，对象（拍照位 2）来料偏了：走补偿、重拍对象直到到位
        setAlignSimSpec(m_spec);
        QCOMPARE(send(*m_pServer, plc::s_nCmdAlign, 1, 0, m_poseHome).nResult, plc::s_nResultNextPos);
        AlignSimSpec specNow = m_spec;
        specNow.dOffsetX = -0.45;
        specNow.dOffsetY = 0.35;
        specNow.dOffsetDeg = 0.5;
        setAlignSimSpec(specNow);
        Pose pose = m_poseHome;
        bool bInPosition = false;
        int nTries = 0;
        while (!bInPosition && nTries < 4) {
            ++nTries;
            const Reply reply = send(*m_pServer, plc::s_nCmdAlign, 2, 0, pose);
            QCOMPARE(reply.nResult, 1);
            bInPosition = reply.listData.value(3) == 1;
            if (!bInPosition) {
                pose.dX += reply.listData.value(0) / 1000.0;
                pose.dY += reply.listData.value(1) / 1000.0;
                pose.dT += reply.listData.value(2) / 1000.0;
            }
        }
        QVERIFY2(bInPosition && nTries >= 2 && nTries <= 3, qPrintable(QString::number(nTries)));
        for (int nMark = 0; nMark < 2; ++nMark) {
            const double dErr = dist(alignSimMark(specNow, nMark, pose.dX, pose.dY, pose.dT),
                                     alignSimMark(m_spec, nMark, m_poseHome.dX, m_poseHome.dY, m_poseHome.dT));
            QVERIFY2(dErr < 0.01, qPrintable(QStringLiteral("Mark %1 对完还差 %2 mm").arg(nMark + 1).arg(dErr)));
        }
        m_pCtrl->stop();
        setAlignSimSpec(m_spec);
        // 20261202 ZJH 来源相机（相机 1）的对位标定没了：相机 1 自己没标定，相机 2 的映射也用不了，不让开始生产
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Setup, strErr), qPrintable(strErr));
        QVERIFY(editCamera(m_nCam1, [](Camera& camera) { camera.align = AlignCalib{}; }));
        QVERIFY(!m_pCtrl->canStart(strWhy));
        QVERIFY2(strWhy.contains(QStringLiteral("还没做对位标定")), qPrintable(strWhy));
        // 20261202 ZJH 相机 1 的标定放回去、映射清掉：相机 2 什么都没有，说清可以做相机映射
        QVERIFY(m_pCtrl->undo());
        QVERIFY(editCamera(m_nCam2, [](Camera& camera) { camera.alignMap = CameraMap{}; }));
        QVERIFY(!m_pCtrl->canStart(strWhy));
        QVERIFY2(strWhy.contains(QStringLiteral("相机映射")), qPrintable(strWhy));
    }
};

QTEST_MAIN(TstUiAlignTwo)
#include "tst_ui_align_two.moc"
