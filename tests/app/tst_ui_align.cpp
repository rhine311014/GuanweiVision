// 20261126 ZJH 对位（docs/17 第 8 节）：用例里的 TCP 假 PLC 扮演机台和对位平台，相机用对位模拟（跟着 PLC 的当前轴位、角度出图）。
// 调机：拍照位改成对位，工位自动配上当前轴位、当前角度的地址；标定页训练标定 Mark；
// 对位标定：PLC 触发走 13 个点，换算和真值差 < 0.01 mm、θ 方向标对、能撤销；没走到位 −5、失败不动原来的标定；
// 两个对位点各一个轮廓匹配、示教；没标定、没示教不让开始生产；
// 生产：随机来料偏差，照回的 ΔX、ΔY、Δθ 走，两三次内到位，到位后实物和示教的位置差 < 0.01 mm；
// 对位点没找到 −6、补偿超限 −7、不是对位拍照位 −2；记录文件；生产画面写出补偿量。
#include <QtTest>

#include <QComboBox>
#include <QDirIterator>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QTableWidget>

#include "AppController.h"
#include "MainWindow.h"
#include "PlcTestServer.h"
#include "Theme.h"
#include "gw/acq/AlignSimCam.h"
#include "gw/core/Align.h"
#include "gw/core/ImageOrient.h"
#include "gw/core/PlcMap.h"

using namespace gw;
using gw::test::PlcTestServer;

namespace {

constexpr int s_nBase = 100;  // 20261126 ZJH 新建方案的工位 1 基址（缺省 100）

double dist(const QPointF& a, const QPointF& b) {
    return std::hypot(a.x() - b.x(), a.y() - b.y());
}

// 20261126 ZJH 平台的位姿
struct Pose {
    double dX = 0;
    double dY = 0;
    double dT = 0;
};

// 20261126 ZJH 一条指令的回复
struct Reply {
    int nResult = -999;      // 20261126 ZJH 结果码；等不到 −999
    QList<qint32> listData;  // 20261126 ZJH 回复数据四个双字
    Pose pose() const { return {listData.value(0) / 1000.0, listData.value(1) / 1000.0, listData.value(2) / 1000.0}; }
};

// 20261126 ZJH 扮演 PLC：写当前轴位、当前角度、参数，发一条指令并等回复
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
    // 20261126 ZJH 回显要对
    if (static_cast<qint16>(server.word(s_nBase + plc::s_nEchoCommand)) != nCode) {
        reply.nResult = -998;
    }
    server.setWord(s_nBase + plc::s_nVisionTrigger, 0);  // 20261126 ZJH 取走
    return reply;
}

int countAlarms(const AppController& ctrl, const QString& strPart) {
    int n = 0;
    for (const AppController::Alarm& alarm : ctrl.alarms()) {
        n += alarm.strText.contains(strPart) ? 1 : 0;
    }
    return n;
}

// 20261126 ZJH 目录下（含子目录）的文件
QStringList filesUnder(const QString& strDir, const QString& strSuffix) {
    QStringList listFiles;
    QDirIterator it(strDir, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString strPath = it.next();
        if (strPath.endsWith(strSuffix)) {
            listFiles << strPath;
        }
    }
    listFiles.sort();
    return listFiles;
}

}  // namespace

class TstUiAlign : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_tmp;  // 20261126 ZJH 数据根
    std::unique_ptr<AppController> m_pCtrl;
    std::unique_ptr<MainWindow> m_pWindow;
    std::unique_ptr<PlcTestServer> m_pServer;
    AlignSimSpec m_specCalib;    // 20261126 ZJH 标定时的场景：平台上只有一个标定 Mark
    AlignSimSpec m_specProduct;  // 20261126 ZJH 生产时的场景：产品上两个对位 Mark（没有来料偏差）
    int m_nShot = 0;             // 20261126 ZJH 对位抓点的拍照位 id
    int m_nStation = 0;          // 20261202 ZJH 工位 id（对位按工位配：示教的目标、容差、最近一次结果都按它存）
    int m_nCamera = 0;           // 20261126 ZJH 相机 id
    int m_nLeft = 0;             // 20261126 ZJH 找左边那个 Mark 的轮廓匹配
    int m_nRight = 0;            // 20261126 ZJH 找右边那个 Mark 的轮廓匹配
    const Pose m_poseHome{2.0, -1.0, 0.5};  // 20261126 ZJH 平台拍照时停的位置（标定的起点、示教时的位置）
    // 20261127 ZJH 相机的图像方向（docs/18）：设了 GW_TEST_ORIENT=leftright / updown / rot180 时，相机一开始就设成这个方向，
    // 整套（标定、示教、对位、重开）在摆过的图上走一遍——真值位置跟着摆，别的一行不改
    ImageOrient m_eOrient = ImageOrient::None;

    template <typename W = QWidget>
    W* find(const QString& strName) {
        return m_pWindow->findChild<W*>(strName);
    }

    // 20261126 ZJH 下拉选某个数据（触发 activated，和人点一样）
    void choose(const QString& strCombo, const QVariant& data) {
        auto* pCombo = find<QComboBox>(strCombo);
        QVERIFY2(pCombo, qPrintable(strCombo));
        const int nIndex = pCombo->findData(data);
        QVERIFY2(nIndex >= 0, qPrintable(QStringLiteral("%1 没有 %2").arg(strCombo, data.toString())));
        pCombo->setCurrentIndex(nIndex);
        Q_EMIT pCombo->activated(nIndex);
        QCoreApplication::processEvents();
    }

    // 20261126 ZJH 设了 GW_UI_SHOTS=<目录> 时截一张主窗口，方便人看布局
    void snap(const QString& strWhat) {
        const QString strDir = qEnvironmentVariable("GW_UI_SHOTS");
        if (strDir.isEmpty()) {
            return;
        }
        QDir().mkpath(strDir);
        // 20261203 ZJH 前面留下的提示条不进截图（操作卡用这些图）
        if (QWidget* pToast = find("toast")) {
            pToast->hide();
        }
        QTest::qWait(200);  // 20261127 ZJH 等右栏排完版再截（折行的字要多排一两轮才到位，只转一轮事件截出来是被裁的）
        m_pWindow->grab().save(QStringLiteral("%1/align_%2.png").arg(strDir, strWhat));
    }

    // 20261126 ZJH 这些控件都要有悬停说明
    void checkTips(const QStringList& listNames) {
        for (const QString& strName : listNames) {
            QWidget* pWidget = find(strName);
            QVERIFY2(pWidget, qPrintable(QStringLiteral("找不到 %1").arg(strName)));
            QVERIFY2(!pWidget->toolTip().trimmed().isEmpty(),
                     qPrintable(QStringLiteral("%1 没有悬停说明").arg(strName)));
        }
    }

    const Camera& camera() const { return *findCamera(m_pCtrl->doc()->project, m_nCamera); }

    // 20261126 ZJH 位姿写进假 PLC（调机〔抓一帧〕时软件读它），模拟相机也直接设上
    void moveTo(const Pose& pose) {
        m_pServer->setDword(s_nBase + plc::s_nAxis, plc::scaledValue(pose.dX, 3));
        m_pServer->setDword(s_nBase + plc::s_nAxis + 2, plc::scaledValue(pose.dY, 3));
        m_pServer->setDword(s_nBase + plc::s_nAxisTheta, plc::scaledValue(pose.dT, 3));
        setAlignSimPose(pose.dX, pose.dY, pose.dT);
    }

    // 20261126 ZJH 第 nMark 个 Mark 现在在图里的位置（真值）
    QPointF markPx(const AlignSimSpec& spec, int nMark, const Pose& pose) const {
        return worldPx(spec, alignSimMark(spec, nMark, pose.dX, pose.dY, pose.dT));
    }

    // 20261127 ZJH 机台上一点在图里的位置（真值）：模拟相机画在原图上的位置，再照相机的图像方向摆过去
    QPointF worldPx(const AlignSimSpec& spec, const QPointF& ptWorld) const {
        return orient::mapPoint(alignSimToPixel(spec, 0, ptWorld), m_eOrient, spec.nWidth, spec.nHeight);
    }

    // 20261127 ZJH 这一点所在的那半张图（左半 / 右半）：两个 Mark 长得一样，各在各的那一半里找
    QRectF halfOf(const AlignSimSpec& spec, const QPointF& ptPx) const {
        const double dMidX = (spec.nWidth - 1) / 2.0;
        return ptPx.x() < dMidX ? QRectF(0, 0, dMidX, spec.nHeight) : QRectF(dMidX, 0, dMidX, spec.nHeight);
    }

    // 20261126 ZJH 在钉图上 ptCenter 处画训练框、训练；搜索范围限在 rcSearch（两个 Mark 长得一样，各找各的那一半）
    void trainAt(int nToolId, const QPointF& ptCenter, double dSize, const QRectF& rcSearch) {
        QString strErr;
        QVERIFY2(
            m_pCtrl->setParams(
                nToolId,
                {// 20261127 ZJH 下面给的都是图像坐标（重新训练时这个工具可能正跟着前一个定位工具，框存的是那个坐标系里的）
                 {QStringLiteral("frame"), JsonNode::string(QStringLiteral("image"))},
                 {QStringLiteral("box"), JsonNode::object({{"x", JsonNode::number(ptCenter.x())},
                                                           {"y", JsonNode::number(ptCenter.y())},
                                                           {"w", JsonNode::number(dSize)},
                                                           {"h", JsonNode::number(dSize)}})},
                 {QStringLiteral("origin"),
                  JsonNode::object({{"x", JsonNode::number(ptCenter.x())}, {"y", JsonNode::number(ptCenter.y())}})},
                 {QStringLiteral("search"), JsonNode::object({{"x", JsonNode::number(rcSearch.center().x())},
                                                              {"y", JsonNode::number(rcSearch.center().y())},
                                                              {"w", JsonNode::number(rcSearch.width())},
                                                              {"h", JsonNode::number(rcSearch.height())},
                                                              {"a", JsonNode::number(0)}})}},
                QStringLiteral("画训练框"), strErr, QString()),
            qPrintable(strErr));
        QVERIFY2(m_pCtrl->runAction(nToolId, "train", strErr), qPrintable(strErr));
    }

    // 20261126 ZJH 走一遍对位标定：返回最后一条回复；nSkewPoint > 0 时那一点故意走偏 dSkew mm（或角度偏 dSkewDeg 度）
    Reply runCalib(int nSkewPoint = 0, double dSkew = 0, double dSkewDeg = 0, int* pPointsOut = nullptr) {
        Reply reply = send(*m_pServer, plc::s_nCmdAlignCalibStart, 1, 0, m_poseHome);
        int nPoints = 0;
        while (reply.nResult == plc::s_nResultMoveTo && nPoints < 20) {
            ++nPoints;
            Pose pose = reply.pose();
            if (nPoints == nSkewPoint) {
                pose.dX += dSkew;
                pose.dT += dSkewDeg;
            }
            reply = send(*m_pServer, plc::s_nCmdAlignCalibStep, 1, 0, pose);
        }
        if (pPointsOut) {
            *pPointsOut = nPoints;
        }
        return reply;
    }

private Q_SLOTS:
    void initTestCase() {
        QVERIFY(m_tmp.isValid());
        applyTheme(*qApp);
        // 20261126 ZJH 平台 θ 增大是顺时针转、相机相对机台转了 1.5°、旋转中心离视野 40 mm：这些都要标定出来
        m_specCalib.nThetaSign = -1;
        m_specCalib.dCameraRotDeg = 1.5;
        m_specCalib.ptRotCenter = QPointF(4.0, -10.0);
        m_specCalib.listCameraCenters = {QPointF(0.0, 30.0)};
        m_specProduct = m_specCalib;
        // 20261126 ZJH 标定 Mark：平台停在拍照位置时它在视野中间偏一点
        m_specCalib.listMarks = {QPointF(0.0, 30.0)};
        m_specCalib.listMarks[0] -=
            alignSimMark(m_specCalib, 0, m_poseHome.dX, m_poseHome.dY, m_poseHome.dT) - QPointF(0.3, 30.2);
        // 20261126 ZJH 产品的两个对位 Mark：平台停在拍照位置时一左一右，隔 5 mm 多
        m_specProduct.listMarks = {QPointF(0.0, 30.0), QPointF(0.0, 30.0)};
        m_specProduct.listMarks[0] -=
            alignSimMark(m_specProduct, 0, m_poseHome.dX, m_poseHome.dY, m_poseHome.dT) - QPointF(-2.6, 29.8);
        m_specProduct.listMarks[1] = m_specProduct.listMarks[0] + QPointF(5.2, 0.5);
        setAlignSimSpec(m_specCalib);
        m_pServer = std::make_unique<PlcTestServer>(PlcTestServer::Kind::Mc);
        QVERIFY(m_pServer->listen());
        m_pCtrl = std::make_unique<AppController>(m_tmp.filePath("data"), nullptr, true);
        m_pWindow = std::make_unique<MainWindow>(*m_pCtrl);
        m_pWindow->resize(1440, 860);
        m_pWindow->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_pWindow.get()));
        QString strErr;
        QVERIFY2(m_pCtrl->newProject("对位线", "品种1", {{"工位1", 1}}, strErr), qPrintable(strErr));
        m_nShot = m_pCtrl->currentShotId();
        m_nStation = findStationOfShot(m_pCtrl->doc()->project, m_nShot)->nId;
        m_nCamera = m_pCtrl->doc()->project.listCameras.first().nId;
        QVERIFY2(m_pCtrl->setCameraSource(m_nCamera, QStringLiteral("synth:") + alignSimPresetName(), strErr),
                 qPrintable(strErr));
        // 20261127 ZJH 要在摆过的图上走：相机先设好图像方向
        bool bOrientKnown = false;
        m_eOrient = orient::fromName(qEnvironmentVariable("GW_TEST_ORIENT", QStringLiteral("none")), &bOrientKnown);
        QVERIFY2(bOrientKnown, "GW_TEST_ORIENT 只认 none / leftright / updown / rot180");
        if (m_eOrient != ImageOrient::None) {
            Camera cfg = camera();
            cfg.strOrient = orient::name(m_eOrient);
            QVERIFY2(m_pCtrl->setCameraConfig(m_nCamera, cfg, strErr), qPrintable(strErr));
            QCOMPARE(camera().strOrient, orient::name(m_eOrient));
        }
        // 20261126 ZJH 接假 PLC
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
        setAlignSimSpec(AlignSimSpec{});  // 20261126 ZJH 进程内共用，改回缺省
    }

    // 20261126 ZJH 调机：拍照位改成对位，工位自动配上当前轴位、当前角度的地址；对位那一栏出来、每个控件有悬停说明；能撤销
    void setupAlign() {
        m_pCtrl->setView(AppController::View::Shot);
        QCoreApplication::processEvents();
        QVERIFY(find("alignBox"));
        QVERIFY(!find("alignBox")->isVisible());  // 20261126 ZJH 单件：不显示
        const int nUndo = m_pCtrl->session().undoCount();
        choose("shotPieces", QStringLiteral("align"));
        QCOMPARE(m_pCtrl->currentShot()->strPieces, QStringLiteral("align"));
        QCOMPARE(m_pCtrl->session().undoCount(), nUndo + 1);
        QCOMPARE(m_pCtrl->currentStation()->plcHandshake.nAxis, plc::s_nAxis);
        QCOMPARE(m_pCtrl->currentStation()->plcHandshake.nAxisTheta, plc::s_nAxisTheta);
        QVERIFY(find("alignBox")->isVisible());
        QVERIFY(!find("arrayBox")->isVisible());
        checkTips({"alignTitle", "alignPoints", "btnAlignTeach", "alignTaught", "alignTolLabel", "alignTolX",
                   "alignTolY", "alignTolT", "alignMaxLabel", "alignMaxX", "alignMaxY", "alignMaxT", "alignOffLabel",
                   "alignOffX", "alignOffY", "alignOffT", "alignShapeTol", "alignPreview", "alignNote"});
        QVERIFY2(find<QLabel>("alignNote")->text().contains(QStringLiteral("加一个「轮廓匹配」")),
                 qPrintable(find<QLabel>("alignNote")->text()));
        QVERIFY(!find<QPushButton>("btnAlignTeach")->isEnabled());  // 20261126 ZJH 还没有对位点
        // 20261126 ZJH 撤销回单件（握手区也回去）、重做
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->currentShot()->strPieces, QStringLiteral("single"));
        QCOMPARE(m_pCtrl->currentStation()->plcHandshake.nAxisTheta, -1);
        QVERIFY(!find("alignBox")->isVisible());
        QVERIFY(m_pCtrl->redo());
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->currentShot()->strPieces, QStringLiteral("align"));
        // 20261126 ZJH 品种参数：到位容差、最大补偿量改得动、落进当前品种、能撤销
        find<QDoubleSpinBox>("alignMaxT")->setValue(3.0);
        QCOMPARE(m_pCtrl->alignRecipe(m_nStation).dMaxT, 3.0);
        QCOMPARE(m_pCtrl->doc()->mapRecipes.value(1).mapAligns.value(m_nStation).dMaxT, 3.0);
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        QCOMPARE(find<QDoubleSpinBox>("alignMaxT")->value(), 5.0);
        // 20261126 ZJH PLC 指令清单页：指令表里有对位的三条，寄存器表有当前角度那一行
        m_pCtrl->setView(AppController::View::PlcList);
        QCoreApplication::processEvents();
        snap(QStringLiteral("plc"));
        m_pCtrl->setView(AppController::View::Shot);
        QCoreApplication::processEvents();
        // 20261126 ZJH 没标定、没对位点：不让开始生产，说清差什么
        QString strWhy;
        QVERIFY(!m_pCtrl->canStart(strWhy));
        QVERIFY2(strWhy.contains(QStringLiteral("的对位")), qPrintable(strWhy));
    }

    // 20261126 ZJH 标定页：抓图、训练标定 Mark；对位标定那一块有悬停说明，旋转步距改得动
    void setupMark() {
        QString strErr;
        // 20261126 ZJH 模板还没训练就收到对位标定开始：−8，报警说到标定页去训练
        QCOMPARE(send(*m_pServer, plc::s_nCmdAlignCalibStart, 1, 0, m_poseHome).nResult, -8);
        QTRY_VERIFY_WITH_TIMEOUT(countAlarms(*m_pCtrl, QStringLiteral("标定 Mark 的模板还没训练")) >= 1, 3000);
        moveTo(m_poseHome);
        QTest::mouseClick(find<QPushButton>("btnCalib"), Qt::LeftButton);
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->view(), AppController::View::Calib);
        checkTips({"alignCalibTitle", "alignCalibState", "alignRotDeg", "alignTolDeg", "btnClearAlignCalib",
                   "alignCalibHow"});
        QVERIFY2(find<QLabel>("alignCalibState")->text().contains(QStringLiteral("还没做对位标定")),
                 qPrintable(find<QLabel>("alignCalibState")->text()));
        // 20261203 ZJH 标定页右栏横向滚不了：里面的内容不能比看得到的那一块宽，右栏自己也不能伸到窗口外面
        // （真软件 1920 × 1080 上右边被切掉一截，待确认 W15）。几种窗口宽度都查
        {
            QScrollArea* pCalibScroll = nullptr;  // 20261203 ZJH 标定页右边那一栏
            for (QWidget* pUp = find("alignCalibState")->parentWidget(); pUp && !pCalibScroll;
                 pUp = pUp->parentWidget()) {
                pCalibScroll = qobject_cast<QScrollArea*>(pUp);
            }
            QVERIFY(pCalibScroll);
            const QSize sizeBefore = m_pWindow->size();
            // 20261203 ZJH 真软件里是这么出来的：开一次〔系统设置〕再关掉（标定页借给它的「标定」页签、关了还回来），
            // 回到调机的标定页，右栏里的东西比看得到的宽、右边一截被切掉
            QTest::mouseClick(find<QAbstractButton>("btnSystemSettings"), Qt::LeftButton);
            QTRY_VERIFY_WITH_TIMEOUT(find("systemSettingsDialog") && find("systemSettingsDialog")->isVisible(), 3000);
            QTest::mouseClick(find<QAbstractButton>("btnSysClose"), Qt::LeftButton);
            QTRY_VERIFY_WITH_TIMEOUT(!find("systemSettingsDialog"), 3000);
            QCOMPARE(m_pCtrl->view(), AppController::View::Calib);
            for (QWidget* pUp = find("alignCalibState")->parentWidget(); pUp; pUp = pUp->parentWidget()) {
                if (auto* pScroll = qobject_cast<QScrollArea*>(pUp)) {
                    pCalibScroll = pScroll;  // 20261203 ZJH 借出去再还回来，还是同一个滚动区；重新找一遍防它被重建
                    break;
                }
            }
            for (const QSize& size : {QSize(1920, 1080), QSize(1440, 860), QSize(1024, 700)}) {
                m_pWindow->resize(size);
                QCoreApplication::processEvents();
                QTest::qWait(50);
                const int nRight = pCalibScroll->mapTo(m_pWindow.get(), QPoint(pCalibScroll->width(), 0)).x();
                QVERIFY2(pCalibScroll->widget()->width() <= pCalibScroll->viewport()->width() &&
                             nRight <= m_pWindow->width(),
                         qPrintable(QStringLiteral("窗口 %1 宽：内容宽 %2、看得到 %3、右栏右边到 %4")
                                        .arg(size.width())
                                        .arg(pCalibScroll->widget()->width())
                                        .arg(pCalibScroll->viewport()->width())
                                        .arg(nRight)));
            }
            m_pWindow->resize(sizeBefore);
            QCoreApplication::processEvents();
        }
        QVERIFY(!find<QPushButton>("btnClearAlignCalib")->isEnabled());
        // 20261126 ZJH 旋转步距改成 1.2°：进方案、能撤销；再改回 1°
        find<QDoubleSpinBox>("alignRotDeg")->setValue(1.2);
        QCOMPARE(camera().dAlignRotDeg, 1.2);
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        QCOMPARE(camera().dAlignRotDeg, 1.0);
        QCOMPARE(find<QDoubleSpinBox>("alignRotDeg")->value(), 1.0);
        // 20261126 ZJH 九点的步长改小一点（Mark 走 ±0.8 mm 还在视野里）
        QVERIFY2(m_pCtrl->setCameraFilm(m_nCamera, 0, 0, 0.8, 0.01, 0.5, strErr), qPrintable(strErr));
        // 20261126 ZJH 抓一帧（抓图前从 PLC 读当前轴位、角度，模拟相机按它出图）、把框拖到 Mark 上、训练
        QTest::mouseClick(find<QPushButton>("btnCalibGrab"), Qt::LeftButton);
        QCoreApplication::processEvents();
        QVERIFY(!m_pCtrl->calibView(m_nCamera).frame.isNull());
        // 20261203 ZJH 框故意画得比 Mark 宽、Mark 偏在框的右半边（现场随手一框就是这样）：定位点缺省在框正中，离 Mark 好几十个像素。
        // 定位点离 Mark 远时，找到的角度差一点、乘上这段距离就是零点几个像素，对位标定旋转点的残差被放大
        // （2026-12-03 真相机拍屏联调第一次标定因此超限，待确认 W15）——训练完要自动把定位点放到 Mark 上
        const QPointF ptMark = markPx(m_specCalib, 0, m_poseHome);            // 20261203 ZJH Mark 在图上的真值
        const double dMarkPx = m_specCalib.dMarkSize / m_specCalib.dMmPerPx;  // 20261203 ZJH Mark 多大（像素）
        AppController::MarkBox box = m_pCtrl->calibMarkBox(m_nCamera);
        box.ptCenter = ptMark + QPointF(-70, 0);
        box.dW = dMarkPx + 180;
        box.dH = dMarkPx + 40;
        box.ptOrigin = box.ptCenter;
        QVERIFY2(m_pCtrl->setCalibMarkBox(m_nCamera, box, strErr), qPrintable(strErr));
        const int nUndoTrain = m_pCtrl->session().undoCount();
        QTest::mouseClick(find<QPushButton>("btnTrainMark"), Qt::LeftButton);
        QCoreApplication::processEvents();
        QVERIFY(m_pCtrl->calibMarkTrained(m_nCamera));
        QCOMPARE(m_pCtrl->session().undoCount(), nUndoTrain + 1);  // 20261203 ZJH 训练和挪定位点是一步，撤销一次都回去
        AppController::MarkBox boxTrained = m_pCtrl->calibMarkBox(m_nCamera);
        QVERIFY2(dist(boxTrained.ptOrigin, ptMark) < dMarkPx * 0.5,
                 qPrintable(QStringLiteral("定位点 (%1, %2) 离 Mark (%3, %4) 还有 %5 像素")
                                .arg(boxTrained.ptOrigin.x())
                                .arg(boxTrained.ptOrigin.y())
                                .arg(ptMark.x())
                                .arg(ptMark.y())
                                .arg(dist(boxTrained.ptOrigin, ptMark))));
        QVERIFY(dist(boxTrained.ptOrigin, boxTrained.ptCenter) > 40);  // 20261203 ZJH 不在框正中了
        QCOMPARE(boxTrained.ptCenter, box.ptCenter);                   // 20261203 ZJH 框没动（框动了模板要重训）
        QVERIFY2(m_pCtrl->calibView(m_nCamera).strNote.contains(QStringLiteral("定位点")),
                 qPrintable(m_pCtrl->calibView(m_nCamera).strNote));
        // 20261203 ZJH 这张图上找到的 Mark 位置就是新的定位点（训练图上找回自己）
        {
            const QList<Graphic> listFound = m_pCtrl->calibView(m_nCamera).listGraphics;
            QVERIFY(!listFound.isEmpty());
        }
        // 20261203 ZJH 整个框拖走再训练：定位点跟着框走，训练完又回到 Mark 上（没人单独拖过定位点，还是自动的）
        AppController::MarkBox boxMoved = boxTrained;
        boxMoved.ptCenter += QPointF(30, 5);
        boxMoved.ptOrigin += QPointF(30, 5);
        QVERIFY2(m_pCtrl->setCalibMarkBox(m_nCamera, boxMoved, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->trainCalibMark(strErr), qPrintable(strErr));
        QVERIFY(dist(m_pCtrl->calibMarkBox(m_nCamera).ptOrigin, boxTrained.ptOrigin) < 1.0);
        // 20261203 ZJH 人单独拖了定位点（框没动）：以后训练不再替他挪
        AppController::MarkBox boxManual = m_pCtrl->calibMarkBox(m_nCamera);
        boxManual.ptOrigin = ptMark + QPointF(-25, 12);
        QVERIFY2(m_pCtrl->setCalibMarkBox(m_nCamera, boxManual, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->trainCalibMark(strErr), qPrintable(strErr));
        QVERIFY(dist(m_pCtrl->calibMarkBox(m_nCamera).ptOrigin, boxManual.ptOrigin) < 1e-6);
        // 20261203 ZJH 撤销回到自动放的那一步，后面的标定照自动放的定位点做
        QVERIFY(m_pCtrl->undo());  // 20261203 ZJH 撤掉“拖过定位点以后的训练”
        QVERIFY(m_pCtrl->undo());  // 20261203 ZJH 撤掉“单独拖定位点”
        QCoreApplication::processEvents();
        QVERIFY(m_pCtrl->calibMarkTrained(m_nCamera));
        QVERIFY(dist(m_pCtrl->calibMarkBox(m_nCamera).ptOrigin, boxTrained.ptOrigin) < 1.0);
        snap(QStringLiteral("calib_page"));
    }

    // 20261126 ZJH 对位标定：没走到位 −5（原来的不动）；走完 13 个点存进方案，换算、θ 方向和真值对得上；能撤销；有原始点文件
    void calibrate() {
        // 20261126 ZJH 第 4 点走偏 0.05 mm：−5，标定中止
        int nPoints = 0;
        Reply reply = runCalib(4, 0.05, 0, &nPoints);
        QCOMPARE(reply.nResult, -5);
        QCOMPARE(nPoints, 4);
        QVERIFY(!camera().align.isValid());
        QTRY_VERIFY_WITH_TIMEOUT(countAlarms(*m_pCtrl, QStringLiteral("对位标定中止（回 −5）")) >= 1, 3000);
        // 20261126 ZJH 第 11 点（旋转点）角度差 0.05°：也是 −5
        reply = runCalib(11, 0, 0.05, &nPoints);
        QCOMPARE(reply.nResult, -5);
        QCOMPARE(nPoints, 11);
        QVERIFY(!camera().align.isValid());
        // 20261126 ZJH 没在标定中发走位完成：−2
        QCOMPARE(send(*m_pServer, plc::s_nCmdAlignCalibStep, 1, 0, m_poseHome).nResult, -2);
        // 20261126 ZJH 参数 2（第几台相机）超了：−2
        QCOMPARE(send(*m_pServer, plc::s_nCmdAlignCalibStart, 1, 3, m_poseHome).nResult, -2);
        // 20261126 ZJH 好好走一遍：13 个点，最后回 1，回复区是起点
        const int nUndo = m_pCtrl->session().undoCount();
        reply = runCalib(0, 0, 0, &nPoints);
        QCOMPARE(reply.nResult, 1);
        QCOMPARE(nPoints, 13);
        QVERIFY(std::abs(reply.pose().dX - m_poseHome.dX) < 1e-9 && std::abs(reply.pose().dY - m_poseHome.dY) < 1e-9 &&
                std::abs(reply.pose().dT - m_poseHome.dT) < 1e-9);
        QCoreApplication::processEvents();
        const AlignCalib calib = camera().align;
        QVERIFY(calib.isValid());
        QCOMPARE(calib.nThetaSign, -1);
        QCOMPARE(calib.listPoints.size(), 13);
        QVERIFY2(calib.dRmsPx < 0.2 && calib.dRotRmsPx < 0.2,
                 qPrintable(QStringLiteral("%1 %2").arg(calib.dRmsPx).arg(calib.dRotRmsPx)));
        QCOMPARE(m_pCtrl->session().undoCount(), nUndo + 1);
        // 20261126 ZJH 图上几个位置换成平台坐标，和真值（机台坐标 − 旋转中心）差 < 0.01 mm（旋转中心离视野 40 mm）
        for (const QPointF& ptWorld : {QPointF(-4, 27), QPointF(4, 33), QPointF(0, 30), QPointF(-3, 33)}) {
            const QPointF ptPx = worldPx(m_specCalib, ptWorld);
            const double dErr = dist(align::pixelToStage(calib, ptPx), ptWorld - m_specCalib.ptRotCenter);
            QVERIFY2(dErr < 0.01,
                     qPrintable(QStringLiteral("(%1, %2) 差 %3 mm").arg(ptWorld.x()).arg(ptWorld.y()).arg(dErr)));
        }
        // 20261126 ZJH 标定页写出来了；原始点文件存了（成功、失败各有）
        QVERIFY2(find<QLabel>("alignCalibState")->text().contains(QStringLiteral("已做对位标定")),
                 qPrintable(find<QLabel>("alignCalibState")->text()));
        QVERIFY(find<QPushButton>("btnClearAlignCalib")->isEnabled());
        const QStringList listCsv = filesUnder(m_tmp.filePath("data/calib"), QStringLiteral(".csv"));
        QVERIFY2(listCsv.size() >= 3, qPrintable(listCsv.join('\n')));
        snap(QStringLiteral("calib_done"));
        // 20261126 ZJH 能撤销、重做；方案文件里有
        QVERIFY(m_pCtrl->undo());
        QVERIFY(!camera().align.isValid());
        QVERIFY(m_pCtrl->redo());
        QCOMPARE(camera().align, calib);
        QString strErr;
        QVERIFY2(m_pCtrl->session().flush(strErr), qPrintable(strErr));
        QFile file(QDir(m_pCtrl->currentProjectDir()).filePath("project.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(file.readAll().contains("thetaSign"));
    }

    // 20261126 ZJH 两个对位点各一个轮廓匹配；示教；钉图上算一遍补偿是 0；偏一点再抓图，算出来的补偿把它拉回去
    void teach() {
        QString strErr;
        setAlignSimSpec(m_specProduct);
        moveTo(m_poseHome);
        m_pCtrl->setView(AppController::View::Tool);
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        m_pCtrl->selectTool(m_pCtrl->currentShot()->listTools.first().nId);
        QVERIFY2(m_pCtrl->addTool("shape", strErr), qPrintable(strErr));
        m_nLeft = m_pCtrl->currentToolId();
        const double dBox = m_specProduct.dMarkSize / m_specProduct.dMmPerPx + 40;
        trainAt(m_nLeft, markPx(m_specProduct, 0, m_poseHome), dBox,
                halfOf(m_specProduct, markPx(m_specProduct, 0, m_poseHome)));
        QVERIFY(m_pCtrl->toolRun(m_nLeft) && m_pCtrl->toolRun(m_nLeft)->result.ok());
        QVERIFY2(m_pCtrl->addTool("shape", strErr), qPrintable(strErr));
        m_nRight = m_pCtrl->currentToolId();
        trainAt(m_nRight, markPx(m_specProduct, 1, m_poseHome), dBox,
                halfOf(m_specProduct, markPx(m_specProduct, 1, m_poseHome)));
        QVERIFY(m_pCtrl->toolRun(m_nRight) && m_pCtrl->toolRun(m_nRight)->result.ok());
        // 20261126 ZJH 两个工具各找各的：位置和真值差不到 0.3 像素
        const QPointF ptLeft(m_pCtrl->toolRun(m_nLeft)->result.pose->dX, m_pCtrl->toolRun(m_nLeft)->result.pose->dY);
        const QPointF ptRight(m_pCtrl->toolRun(m_nRight)->result.pose->dX, m_pCtrl->toolRun(m_nRight)->result.pose->dY);
        QVERIFY(dist(ptLeft, markPx(m_specProduct, 0, m_poseHome)) < 0.3);
        QVERIFY(dist(ptRight, markPx(m_specProduct, 1, m_poseHome)) < 0.3);
        QCOMPARE(align::pointToolIds(*m_pCtrl->currentShot()), (QList<int>{m_nLeft, m_nRight}));
        // 20261126 ZJH 没示教：不让开始生产；拍照位那一栏写“还没示教”
        QString strWhy;
        QVERIFY(!m_pCtrl->canStart(strWhy));
        QVERIFY2(strWhy.contains(QStringLiteral("还没示教")), qPrintable(strWhy));
        m_pCtrl->setView(AppController::View::Shot);
        QCoreApplication::processEvents();
        QVERIFY2(find<QLabel>("alignPoints")->text().contains(QStringLiteral("点 2 =")),
                 qPrintable(find<QLabel>("alignPoints")->text()));
        QVERIFY2(find<QLabel>("alignTaught")->text().contains(QStringLiteral("还没示教")),
                 qPrintable(find<QLabel>("alignTaught")->text()));
        QVERIFY2(find<QLabel>("alignPreview")->text().contains(QStringLiteral("还没示教")),
                 qPrintable(find<QLabel>("alignPreview")->text()));
        // 20261126 ZJH 示教：点按钮，目标存进当前品种，能撤销
        QVERIFY(find<QPushButton>("btnAlignTeach")->isEnabled());
        const int nUndo = m_pCtrl->session().undoCount();
        // 20261127 ZJH 这一栏在右栏靠下，窗口矮时按钮滚在看不见的地方，按坐标点会点到别的东西上：直接让按钮点一下
        find<QPushButton>("btnAlignTeach")->click();
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->session().undoCount(), nUndo + 1);
        AlignRecipe recipe = m_pCtrl->alignRecipe(m_nStation);
        QCOMPARE(recipe.listTargets.size(), 2);
        QCOMPARE(recipe.listTargets[0].nToolId, m_nLeft);
        QCOMPARE(recipe.listTargets[1].nToolId, m_nRight);
        QCOMPARE(recipe.listTargets[0].nCameraId, m_nCamera);
        QVERIFY(dist(QPointF(recipe.listTargets[1].dPxX, recipe.listTargets[1].dPxY), ptRight) < 1e-9);
        QVERIFY(m_pCtrl->undo());
        QVERIFY(!m_pCtrl->alignRecipe(m_nStation).isTaught());
        QVERIFY(m_pCtrl->redo());
        QCoreApplication::processEvents();
        QVERIFY2(find<QLabel>("alignTaught")->text().contains(QStringLiteral("示教过了")),
                 qPrintable(find<QLabel>("alignTaught")->text()));
        // 20261126 ZJH 钉图就是示教的那张：补偿是 0、到位
        AppController::AlignPreview preview = m_pCtrl->alignPreview();
        QVERIFY(preview.bAlign && preview.bSolved);
        QVERIFY2(preview.solution.bOk, qPrintable(preview.solution.strWhy));
        QVERIFY(preview.bAxisFromPlc);
        QVERIFY(preview.solution.bInPosition);
        QVERIFY(std::abs(preview.solution.dX) < 1e-6 && std::abs(preview.solution.dT) < 1e-6);
        QVERIFY2(find<QLabel>("alignPreview")->text().contains(QStringLiteral("到位")) &&
                     !find<QLabel>("alignPreview")->text().contains(QStringLiteral("没到位")),
                 qPrintable(find<QLabel>("alignPreview")->text()));
        // 20261203 ZJH 对位抓点的拍照位不判好坏：新建拍照位自带的「判定」（没定上下限）那一行不能还红着叫人去定上下限，
        // 写明对位用不上它；悬停说清可以删
        {
            auto* pToolList = find<QListWidget>("toolList");
            QVERIFY(pToolList);
            QListWidgetItem* pJudgeRow = nullptr;  // 20261203 ZJH 工具列表里「判定」那一行
            for (int i = 0; i < pToolList->count(); ++i) {
                const ToolEntry* pTool =
                    findTool(m_pCtrl->doc()->project, pToolList->item(i)->data(Qt::UserRole).toInt());
                if (pTool && pTool->strType == QStringLiteral("judge")) {
                    pJudgeRow = pToolList->item(i);
                }
            }
            QVERIFY(pJudgeRow);
            QVERIFY2(pJudgeRow->text().contains(QStringLiteral("对位不判好坏")), qPrintable(pJudgeRow->text()));
            QVERIFY2(!pJudgeRow->text().contains(QStringLiteral("还没定上下限")), qPrintable(pJudgeRow->text()));
            QVERIFY(pJudgeRow->foreground().color() != QColor(255, 92, 92));
            QVERIFY2(pJudgeRow->toolTip().contains(QStringLiteral("删")), qPrintable(pJudgeRow->toolTip()));
        }
        snap(QStringLiteral("shot_panel"));
        // 20261126 ZJH 来料偏 (0.4, −0.3) mm、歪 0.6°，再抓一帧：算出来的补偿走完以后，两个 Mark 回到示教的位置
        AlignSimSpec specOff = m_specProduct;
        specOff.dOffsetX = 0.4;
        specOff.dOffsetY = -0.3;
        specOff.dOffsetDeg = 0.6;
        setAlignSimSpec(specOff);
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        preview = m_pCtrl->alignPreview();
        QVERIFY2(preview.solution.bOk, qPrintable(preview.solution.strWhy));
        QVERIFY(!preview.solution.bInPosition);
        const Pose poseMoved{m_poseHome.dX + preview.solution.dX, m_poseHome.dY + preview.solution.dY,
                             m_poseHome.dT + preview.solution.dT};
        for (int nMark = 0; nMark < 2; ++nMark) {
            const double dErr = dist(alignSimMark(specOff, nMark, poseMoved.dX, poseMoved.dY, poseMoved.dT),
                                     alignSimMark(m_specProduct, nMark, m_poseHome.dX, m_poseHome.dY, m_poseHome.dT));
            QVERIFY2(dErr < 0.01, qPrintable(QStringLiteral("Mark %1 走完还差 %2 mm").arg(nMark + 1).arg(dErr)));
        }
        setAlignSimSpec(m_specProduct);
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->canStart(strWhy), qPrintable(strWhy));
        // 20261127 ZJH 示教以后把左边那个工具的定位点挪了 15 像素、重新训练：找到的点整体挪了，原来的目标不能再用——
        // 不让开始生产、钉图上也算不出补偿，都说要重新示教；撤销回去又能用了
        const int nUndoRetrain = m_pCtrl->session().undoCount();
        const QPointF ptLeftNow = markPx(m_specProduct, 0, m_poseHome);
        QVERIFY2(m_pCtrl->setParams(
                     m_nLeft,
                     {{QStringLiteral("origin"), JsonNode::object({{"x", JsonNode::number(ptLeftNow.x() + 15)},
                                                                   {"y", JsonNode::number(ptLeftNow.y())}})}},
                     QStringLiteral("挪定位点"), strErr, QString()),
                 qPrintable(strErr));
        QVERIFY2(m_pCtrl->runAction(m_nLeft, "train", strErr), qPrintable(strErr));
        QVERIFY(!m_pCtrl->canStart(strWhy));
        QVERIFY2(strWhy.contains(QStringLiteral("重新训练过")), qPrintable(strWhy));
        preview = m_pCtrl->alignPreview();
        QVERIFY(!preview.solution.bOk);
        QCOMPARE(preview.solution.nCode, -8);
        while (m_pCtrl->session().undoCount() > nUndoRetrain) {
            QVERIFY(m_pCtrl->undo());
        }
        QVERIFY2(m_pCtrl->canStart(strWhy), qPrintable(strWhy));
        // 20261127 ZJH 到位容差比发给 PLC 的最小量（小数位 3 → 0.001）还小：永远到不了位，不让开始
        AlignRecipe recipeTight = m_pCtrl->alignRecipe(m_nStation);
        recipeTight.dTolY = 0.0005;
        QVERIFY2(m_pCtrl->setAlignRecipe(recipeTight, strErr), qPrintable(strErr));
        QVERIFY(!m_pCtrl->canStart(strWhy));
        QVERIFY2(strWhy.contains(QStringLiteral("到位容差")), qPrintable(strWhy));
        QVERIFY(m_pCtrl->undo());
        QVERIFY2(m_pCtrl->canStart(strWhy), qPrintable(strWhy));
    }

    // 20261126 ZJH 生产：PLC 发「对位」，照回的补偿走，两三次内到位；实物和示教的位置差 < 0.01 mm；有记录；生产画面写出来
    void production() {
        QString strErr;
        // 20261126 ZJH 没在生产时发对位：−3
        QCOMPARE(send(*m_pServer, plc::s_nCmdAlign, 1, 0, m_poseHome).nResult, -3);
        QVERIFY2(m_pCtrl->canStart(strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Production, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        // 20261126 ZJH 三件来料，偏差各不相同（有一件平台停的位置也不在示教的位置）
        struct Part {
            double dOffX, dOffY, dOffDeg;
            Pose poseStart;
        };
        const QList<Part> listParts{{0.8, -0.5, 0.7, m_poseHome},
                                    {-0.6, 0.4, -0.9, m_poseHome},
                                    {0.3, 0.6, 0.4, {m_poseHome.dX + 0.5, m_poseHome.dY - 0.4, m_poseHome.dT + 0.3}}};
        int nShots = 0;  // 20261126 ZJH 一共对了几次
        for (const Part& part : listParts) {
            AlignSimSpec specNow = m_specProduct;
            specNow.dOffsetX = part.dOffX;
            specNow.dOffsetY = part.dOffY;
            specNow.dOffsetDeg = part.dOffDeg;
            setAlignSimSpec(specNow);
            Pose pose = part.poseStart;
            bool bInPosition = false;
            int nTries = 0;
            while (!bInPosition && nTries < 4) {
                ++nTries;
                ++nShots;
                const Reply reply = send(*m_pServer, plc::s_nCmdAlign, 1, 0, pose);
                QCOMPARE(reply.nResult, 1);
                bInPosition = reply.listData.value(3) == 1;
                // 20261126 ZJH 没到位：平台照补偿走
                if (!bInPosition) {
                    pose.dX += reply.listData.value(0) / 1000.0;
                    pose.dY += reply.listData.value(1) / 1000.0;
                    pose.dT += reply.listData.value(2) / 1000.0;
                }
            }
            QVERIFY2(bInPosition, qPrintable(QStringLiteral("对了 %1 次还没到位").arg(nTries)));
            QVERIFY2(nTries >= 2 && nTries <= 3, qPrintable(QString::number(nTries)));
            // 20261126 ZJH 实物：两个 Mark 和示教时的机台位置差 < 0.01 mm
            for (int nMark = 0; nMark < 2; ++nMark) {
                const double dErr =
                    dist(alignSimMark(specNow, nMark, pose.dX, pose.dY, pose.dT),
                         alignSimMark(m_specProduct, nMark, m_poseHome.dX, m_poseHome.dY, m_poseHome.dT));
                QVERIFY2(dErr < 0.01, qPrintable(QStringLiteral("Mark %1 对完还差 %2 mm").arg(nMark + 1).arg(dErr)));
            }
        }
        // 20261126 ZJH 生产画面的标题写出最近一次的补偿量和到位；对位的拍不进 OK / NG 统计，不报连续 NG
        QCoreApplication::processEvents();
        QTRY_VERIFY_WITH_TIMEOUT(m_pCtrl->alignState(m_nStation).nCount == static_cast<quint64>(nShots), 3000);
        QVERIFY(m_pCtrl->alignState(m_nStation).solution.bInPosition);
        auto* pTitle = find<QLabel>(QStringLiteral("tileTitle_%1").arg(m_nShot));
        QVERIFY(pTitle);
        QTRY_VERIFY2_WITH_TIMEOUT(pTitle->text().contains(QStringLiteral("对位")) &&
                                      pTitle->text().contains(QStringLiteral("到位")) &&
                                      !pTitle->text().contains(QStringLiteral("没到位")),
                                  qPrintable(pTitle->text()), 3000);
        QCOMPARE(m_pCtrl->stat(m_nShot).nNg, 0);
        QCOMPARE(m_pCtrl->stat(m_nShot).nOk, 0);
        QCOMPARE(countAlarms(*m_pCtrl, QStringLiteral("连续")), 0);
        QVERIFY(!m_pCtrl->lineStopped());
        // 20261203 ZJH 右栏「检查项」：对位的拍不判好坏，不列判定项（没定上下限的会是一排红的 NG，和“到位”对不上）；
        // 列的是每个对位点找到没有、在图上哪儿
        auto* pItems = find<QTableWidget>("itemTable");
        QVERIFY(pItems);
        QTRY_COMPARE_WITH_TIMEOUT(pItems->rowCount(), 2, 3000);
        for (int nRow = 0; nRow < 2; ++nRow) {
            QVERIFY2(pItems->item(nRow, 1)->text().startsWith(QStringLiteral("对象点 %1 · ").arg(nRow + 1)),
                     qPrintable(pItems->item(nRow, 1)->text()));
            // 20261203 ZJH 悬停写全（项名在表里会被截断）
            QVERIFY2(pItems->item(nRow, 1)->toolTip().contains(QStringLiteral("在图上")),
                     qPrintable(pItems->item(nRow, 1)->toolTip()));
            QVERIFY2(pItems->item(nRow, 2)->text().contains(QStringLiteral("像素")),
                     qPrintable(pItems->item(nRow, 2)->text()));
            QCOMPARE(pItems->item(nRow, 3)->text(), QStringLiteral("找到"));
        }
        snap(QStringLiteral("production"));
        // 20261126 ZJH 右边那个 Mark 不见了：−6，回复区全 0，报警说清是哪个对位点
        AlignSimSpec specMissing = m_specProduct;
        specMissing.listMarks.removeLast();
        setAlignSimSpec(specMissing);
        Reply reply = send(*m_pServer, plc::s_nCmdAlign, 1, 0, m_poseHome);
        QCOMPARE(reply.nResult, -6);
        QCOMPARE(reply.listData, (QList<qint32>{0, 0, 0, 0}));
        QTRY_VERIFY_WITH_TIMEOUT(countAlarms(*m_pCtrl, QStringLiteral("对位点 2")) >= 1, 3000);
        QVERIFY(!m_pCtrl->lineStopped());
        // 20261203 ZJH 检查项里第 2 个对位点写“没找到”、红字，悬停是原因；第 1 个还是找到
        QTRY_VERIFY2_WITH_TIMEOUT(pItems->rowCount() == 2 && pItems->item(1, 3)->text() == QStringLiteral("没找到"),
                                  qPrintable(pItems->rowCount() == 2 ? pItems->item(1, 3)->text() : QString()), 3000);
        QCOMPARE(pItems->item(0, 3)->text(), QStringLiteral("找到"));
        QCOMPARE(pItems->item(1, 2)->text(), QStringLiteral("—"));
        QCOMPARE(pItems->item(1, 3)->foreground().color(), QColor(255, 92, 92));
        // 20261203 ZJH 悬停要有“没找到：”后面的原因，不能只是项名
        const QString strMissTip = pItems->item(1, 3)->toolTip();
        QVERIFY2(strMissTip.contains(QStringLiteral("没找到：")) &&
                     !strMissTip.section(QStringLiteral("没找到："), 1).trimmed().isEmpty(),
                 qPrintable(strMissTip));
        // 20261126 ZJH 偏得太多（6 mm 超出视野找不到是 −6；这里把最大补偿量收到 0.2 mm、偏 0.5 mm）：−7 不给补偿
        m_pCtrl->stop();
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Setup, strErr), qPrintable(strErr));
        AlignRecipe recipe = m_pCtrl->alignRecipe(m_nStation);
        recipe.dMaxX = 0.2;
        QVERIFY2(m_pCtrl->setAlignRecipe(recipe, strErr), qPrintable(strErr));
        QCOMPARE(m_pCtrl->alignRecipe(m_nStation).listTargets.size(), 2);  // 20261126 ZJH 改容差不动示教的目标
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Production, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        AlignSimSpec specFar = m_specProduct;
        specFar.dOffsetX = 0.5;
        setAlignSimSpec(specFar);
        reply = send(*m_pServer, plc::s_nCmdAlign, 1, 0, m_poseHome);
        QCOMPARE(reply.nResult, -7);
        QCOMPARE(reply.listData, (QList<qint32>{0, 0, 0, 0}));
        QTRY_VERIFY_WITH_TIMEOUT(countAlarms(*m_pCtrl, QStringLiteral("超过最大补偿量")) >= 1, 3000);
        // 20261126 ZJH 拍照号不存在：−2；对位拍照位发「检测」：照常跑（结果是“—”，码 0），不当成对位
        QCOMPARE(send(*m_pServer, plc::s_nCmdAlign, 9, 0, m_poseHome).nResult, -2);
        setAlignSimSpec(m_specProduct);
        QCOMPARE(send(*m_pServer, plc::s_nCmdDetect, 1, 0, m_poseHome).nResult, 0);
        QCOMPARE(m_pCtrl->stat(m_nShot).nOk + m_pCtrl->stat(m_nShot).nNg, 0);
        // 20261127 ZJH 生产中做对位标定（只取图不跑工具）：走完 13 点照样成，不停线、不进 OK / NG 统计；
        // 标定存进方案，下一次对位按新标定算、照样对
        setAlignSimSpec(m_specCalib);
        int nCalibPoints = 0;
        const Reply replyCalib = runCalib(0, 0, 0, &nCalibPoints);
        QCOMPARE(replyCalib.nResult, 1);
        QCOMPARE(nCalibPoints, 13);
        QCoreApplication::processEvents();
        QVERIFY(m_pCtrl->running());
        QVERIFY(!m_pCtrl->lineStopped());
        // 20261203 ZJH 标定的拍只取图、不找对位点：检查项里一行都不列，不能是一排红的“没找到”（评审指出）
        QTRY_COMPARE_WITH_TIMEOUT(pItems->rowCount(), 0, 3000);
        QCOMPARE(m_pCtrl->stat(m_nShot).nOk + m_pCtrl->stat(m_nShot).nNg, 0);
        setAlignSimSpec(m_specProduct);
        reply = send(*m_pServer, plc::s_nCmdAlign, 1, 0, m_poseHome);
        QCOMPARE(reply.nResult, 1);
        QCOMPARE(reply.listData.value(3), 1);
        m_pCtrl->stop();
        // 20261126 ZJH 记录文件：表头 + 每次对位一行（成功的、没成的都有）
        const QStringList listCsv = filesUnder(m_tmp.filePath("data/align"), QStringLiteral(".csv"));
        QCOMPARE(listCsv.size(), 1);
        QFile file(listCsv.first());
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QStringList listLines =
            QString::fromUtf8(file.readAll()).split(QStringLiteral("\r\n"), Qt::SkipEmptyParts);
        QCOMPARE(listLines.size(), 1 + nShots + 2 + 1);  // 20261127 ZJH 表头、到位的几次、两次没成、标定后的一次
        QVERIFY2(listCsv.first().contains(QStringLiteral("工位1")), qPrintable(listCsv.first()));
        QVERIFY(listLines.first().contains(QStringLiteral("ΔX(mm)")));
        QVERIFY(listLines[listLines.size() - 2].contains(QStringLiteral("超过最大补偿量")));
    }

    // 20261126 ZJH 重开软件：对位标定、示教的目标、握手区都还在，直接能开始生产、对得上
    void reopen() {
        QString strErr;
        const QString strDir = m_pCtrl->currentProjectDir();
        const AlignCalib calibBefore = camera().align;
        const AlignRecipe recipeBefore = m_pCtrl->alignRecipe(m_nStation);
        m_pWindow.reset();
        m_pCtrl.reset();
        m_pCtrl = std::make_unique<AppController>(m_tmp.filePath("data"), nullptr, true);
        m_pWindow = std::make_unique<MainWindow>(*m_pCtrl);
        m_pWindow->resize(1440, 860);
        m_pWindow->show();
        QVERIFY2(m_pCtrl->openProject(strDir, strErr), qPrintable(strErr));
        QCOMPARE(camera().align, calibBefore);
        QCOMPARE(m_pCtrl->alignRecipe(m_nStation), recipeBefore);
        QCOMPARE(m_pCtrl->doc()->project.listStations.first().plcHandshake.nAxisTheta, plc::s_nAxisTheta);
        QTRY_COMPARE_WITH_TIMEOUT(m_pCtrl->plcState(), AppController::PlcState::Connected, 5000);
        // 20261126 ZJH 把最大补偿量放回 5 mm，开始生产，偏 0.5 mm 的来料对得回来
        AlignRecipe recipe = recipeBefore;
        recipe.dMaxX = 5.0;
        m_pCtrl->selectShot(m_nShot);
        QVERIFY2(m_pCtrl->setAlignRecipe(recipe, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Production, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        AlignSimSpec specFar = m_specProduct;
        specFar.dOffsetX = 0.5;
        setAlignSimSpec(specFar);
        const Reply reply = send(*m_pServer, plc::s_nCmdAlign, 1, 0, m_poseHome);
        QCOMPARE(reply.nResult, 1);
        QVERIFY2(std::abs(reply.listData.value(0) / 1000.0 + 0.5) < 0.01,
                 qPrintable(QString::number(reply.listData.value(0))));
        QVERIFY(std::abs(reply.listData.value(1) / 1000.0) < 0.01);
        QVERIFY(std::abs(reply.listData.value(2) / 1000.0) < 0.01);
        QCOMPARE(reply.listData.value(3), 0);
        m_pCtrl->stop();
    }

    // 20261127 ZJH 标定、示教都做完以后再改相机的图像方向（docs/18）：对位标定自动换到新的图像坐标——机台上同一点
    // 在新图上的位置换出来还是那个平台坐标；示教的目标清掉、模板标成没训练，不让开始生产并说清；钉图作废，
    // 重新抓到的图就是原来那张照新方向摆过的；撤销一步全回来、又能开始生产。
    // 再重做回新方向：只重新训练、重新示教（不重新标定），偏 0.5 mm 的来料照样对得回来——换过去的标定是真能用的
    void changeOrientAfterCalib() {
        QString strErr;
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Setup, strErr), qPrintable(strErr));
        m_pCtrl->selectShot(m_nShot);
        setAlignSimSpec(m_specProduct);
        moveTo(m_poseHome);
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        const Image imgBefore = m_pCtrl->pinned()->first().image;  // 20261127 ZJH 原方向下的图
        QVERIFY(m_pCtrl->toolRun(m_nLeft) && m_pCtrl->toolRun(m_nLeft)->result.ok());
        const AlignCalib calibBefore = camera().align;
        const AlignRecipe recipeBefore = m_pCtrl->alignRecipe(m_nStation);
        QVERIFY(calibBefore.isValid() && recipeBefore.isTaught());
        QString strWhy;
        QVERIFY2(m_pCtrl->canStart(strWhy), qPrintable(strWhy));
        const ImageOrient eBefore = m_eOrient;
        // 20261127 ZJH 换成另一种方向（原来不变就转 180°，原来设了方向就改回不变）
        const ImageOrient eAfter = eBefore == ImageOrient::None ? ImageOrient::Rot180 : ImageOrient::None;
        // 20261127 ZJH 对位标定走到一半改方向：这一轮作废并报警（前几个点是旧方向的图上找的，不能和后面的混着拟合），
        // PLC 接着发走位完成收到“没在标定中”；原来的标定不动。撤销回去接着往下验
        {
            setAlignSimSpec(m_specCalib);
            QCOMPARE(send(*m_pServer, plc::s_nCmdAlignCalibStart, 1, 0, m_poseHome).nResult, plc::s_nResultMoveTo);
            Camera cfgMid = camera();
            cfgMid.strOrient = orient::name(eAfter);
            QVERIFY2(m_pCtrl->setCameraConfig(m_nCamera, cfgMid, strErr), qPrintable(strErr));
            QTRY_VERIFY_WITH_TIMEOUT(countAlarms(*m_pCtrl, QStringLiteral("走到一半的对位标定作废")) >= 1, 3000);
            QCOMPARE(send(*m_pServer, plc::s_nCmdAlignCalibStep, 1, 0, m_poseHome).nResult, -2);
            QVERIFY(m_pCtrl->undo());
            QCoreApplication::processEvents();
            QCOMPARE(camera().align, calibBefore);
            QCOMPARE(m_pCtrl->alignRecipe(m_nStation), recipeBefore);
            setAlignSimSpec(m_specProduct);
        }
        const int nUndo = m_pCtrl->session().undoCount();
        Camera cfg = camera();
        cfg.strOrient = orient::name(eAfter);
        QVERIFY2(m_pCtrl->setCameraConfig(m_nCamera, cfg, strErr), qPrintable(strErr));
        QCOMPARE(m_pCtrl->session().undoCount(), nUndo + 1);
        QCOMPARE(camera().strOrient, orient::name(eAfter));
        const AlignCalib calibAfter = camera().align;
        QVERIFY(calibAfter.isValid());
        QVERIFY(calibAfter != calibBefore);
        QCOMPARE(calibAfter.nThetaSign, calibBefore.nThetaSign);
        m_eOrient = eAfter;  // 20261127 ZJH 真值位置照新方向摆
        for (const QPointF& ptWorld : {QPointF(-4, 27), QPointF(4, 33), QPointF(0, 30), QPointF(-3, 33)}) {
            const double dErr =
                dist(align::pixelToStage(calibAfter, worldPx(m_specCalib, ptWorld)), ptWorld - m_specCalib.ptRotCenter);
            QVERIFY2(dErr < 0.01,
                     qPrintable(QStringLiteral("(%1, %2) 差 %3 mm").arg(ptWorld.x()).arg(ptWorld.y()).arg(dErr)));
        }
        QVERIFY(!m_pCtrl->alignRecipe(m_nStation).isTaught());
        QCOMPARE(m_pCtrl->alignRecipe(m_nStation).dMaxX, recipeBefore.dMaxX);  // 20261127 ZJH 人填的容差、上限留着
        QVERIFY(!m_pCtrl->canStart(strWhy));
        // 20261127 ZJH 钉图作废；重新抓到的就是原来那张照新方向摆过的（模拟相机同一个位姿出同一张图）
        QVERIFY(!m_pCtrl->pinned() || m_pCtrl->pinned()->isEmpty());
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        QVERIFY(m_pCtrl->pinned()->first().image == orient::apply(imgBefore, orient::between(eBefore, eAfter)));
        QVERIFY(m_pCtrl->pinned()->first().image != imgBefore);
        // 20261127 ZJH 两个轮廓匹配的模板标成了没训练：明确报，不带着旧模板在摆过的图上找
        for (int nToolId : {m_nLeft, m_nRight}) {
            QVERIFY(m_pCtrl->toolRun(nToolId));
            QVERIFY(!m_pCtrl->toolRun(nToolId)->result.ok());
            // 20261127 ZJH 原因说得出来（“还没训练”，或者跟着的那个定位工具没找到）
            QVERIFY(!m_pCtrl->toolRun(nToolId)->result.strReason.isEmpty());
        }
        // 20261127 ZJH 撤销：方向、对位标定、示教的目标、模板一步全回来
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        m_eOrient = eBefore;
        QCOMPARE(camera().strOrient, orient::name(eBefore));
        QCOMPARE(camera().align, calibBefore);
        QCOMPARE(m_pCtrl->alignRecipe(m_nStation), recipeBefore);
        QVERIFY2(m_pCtrl->canStart(strWhy), qPrintable(strWhy));
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        QVERIFY(m_pCtrl->pinned()->first().image == imgBefore);
        QVERIFY(m_pCtrl->toolRun(m_nLeft) && m_pCtrl->toolRun(m_nLeft)->result.ok());
        // 20261127 ZJH 重做回新方向；不重新标定，只重新训练、重新示教
        QVERIFY(m_pCtrl->redo());
        QCoreApplication::processEvents();
        m_eOrient = eAfter;
        QCOMPARE(camera().align, calibAfter);
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        const double dBox = m_specProduct.dMarkSize / m_specProduct.dMmPerPx + 40;
        for (int nMark : {0, 1}) {
            const int nToolId = nMark == 0 ? m_nLeft : m_nRight;
            const QPointF ptMark = markPx(m_specProduct, nMark, m_poseHome);
            trainAt(nToolId, ptMark, dBox, halfOf(m_specProduct, ptMark));
            QVERIFY(m_pCtrl->toolRun(nToolId) && m_pCtrl->toolRun(nToolId)->result.ok());
            const QPointF ptFound(m_pCtrl->toolRun(nToolId)->result.pose->dX,
                                  m_pCtrl->toolRun(nToolId)->result.pose->dY);
            QVERIFY(dist(ptFound, ptMark) < 0.3);
        }
        QVERIFY(!m_pCtrl->canStart(strWhy));
        QVERIFY2(strWhy.contains(QStringLiteral("示教")), qPrintable(strWhy));
        QVERIFY2(m_pCtrl->teachAlignTarget(strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->canStart(strWhy), qPrintable(strWhy));
        // 20261127 ZJH 生产：偏 0.5 mm 的来料，回的补偿把它拉回去（用的是换过去的标定）
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Production, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        AlignSimSpec specFar = m_specProduct;
        specFar.dOffsetX = 0.5;
        setAlignSimSpec(specFar);
        const Reply reply = send(*m_pServer, plc::s_nCmdAlign, 1, 0, m_poseHome);
        QCOMPARE(reply.nResult, 1);
        QVERIFY2(std::abs(reply.listData.value(0) / 1000.0 + 0.5) < 0.01,
                 qPrintable(QString::number(reply.listData.value(0))));
        QVERIFY(std::abs(reply.listData.value(1) / 1000.0) < 0.01);
        QVERIFY(std::abs(reply.listData.value(2) / 1000.0) < 0.01);
        m_pCtrl->stop();
    }
};

QTEST_MAIN(TstUiAlign)
#include "tst_ui_align.moc"
