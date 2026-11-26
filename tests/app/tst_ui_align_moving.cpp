// 20261127 ZJH 对位的第二种机构（docs/17 第 11 节）：相机装在 X、Y 轴上跟着走、产品放着不动。
// 用例里的 TCP 假 PLC 扮演机台，相机用对位模拟（相机移动的场景：视野跟着 PLC 的当前轴位走）。
// 调机：机构选“相机移动”、拍 2 个位置；九点标定（PLC 发标定开始 / 走位完成，对位拍照位也受理）；
// 一个轮廓匹配找 Mark；相机走到两个位置各示教一次，没示教全不让开始生产；
// 生产：PLC 逐个位置发「对位」，位置 1 回 102、位置 2 回产品挪了多少（和真值差 < 0.01 mm、0.02°）；
// 位置号不对 −2、没按顺序 −2、Mark 没找到 −6（下一件要从位置 1 重拍）、产品没动回到位。
#include <QtTest>

#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>

#include "AppController.h"
#include "MainWindow.h"
#include "PlcTestServer.h"
#include "Theme.h"
#include "gw/acq/AlignSimCam.h"
#include "gw/core/Align.h"
#include "gw/core/BlueFilm.h"
#include "gw/core/PlcMap.h"

using namespace gw;
using gw::test::PlcTestServer;

namespace {

constexpr int s_nBase = 100;  // 20261127 ZJH 新建方案的工位 1 基址（缺省 100）

// 20261127 ZJH 一条指令的回复
struct Reply {
    int nResult = -999;      // 20261127 ZJH 结果码；等不到 −999
    QList<qint32> listData;  // 20261127 ZJH 回复数据四个双字
    QPointF point() const { return {listData.value(0) / 1000.0, listData.value(1) / 1000.0}; }
};

// 20261127 ZJH 扮演 PLC：写当前轴位、参数，发一条指令并等回复
Reply send(PlcTestServer& server, int nCode, qint32 nParam1, qint32 nParam2, const QPointF& ptAxis,
           int nTimeoutMs = 20000) {
    server.setWord(s_nBase + plc::s_nVisionTrigger, 0);
    server.setDword(s_nBase + plc::s_nAxis, plc::scaledValue(ptAxis.x(), 3));
    server.setDword(s_nBase + plc::s_nAxis + 2, plc::scaledValue(ptAxis.y(), 3));
    server.setDword(s_nBase + plc::s_nAxisTheta, 0);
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
    // 20261127 ZJH 回显要对
    if (static_cast<qint16>(server.word(s_nBase + plc::s_nEchoCommand)) != nCode) {
        reply.nResult = -998;
    }
    server.setWord(s_nBase + plc::s_nVisionTrigger, 0);  // 20261127 ZJH 取走
    return reply;
}

int countAlarms(const AppController& ctrl, const QString& strPart) {
    int n = 0;
    for (const AppController::Alarm& alarm : ctrl.alarms()) {
        n += alarm.strText.contains(strPart) ? 1 : 0;
    }
    return n;
}

}  // namespace

class TstUiAlignMoving : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_tmp;  // 20261127 ZJH 数据根
    std::unique_ptr<AppController> m_pCtrl;
    std::unique_ptr<MainWindow> m_pWindow;
    std::unique_ptr<PlcTestServer> m_pServer;
    AlignSimSpec m_specCalib;    // 20261127 ZJH 标定时的场景：机台上一个固定的标定 Mark
    AlignSimSpec m_specProduct;  // 20261127 ZJH 生产时的场景：产品上两个对位 Mark（隔 50 mm，一个视野看不全）
    int m_nShot = 0;             // 20261127 ZJH 对位拍照位 id
    int m_nCamera = 0;           // 20261127 ZJH 相机 id
    int m_nMark = 0;             // 20261127 ZJH 找对位 Mark 的轮廓匹配
    // 20261127 ZJH 拍两个位置时相机停在哪（Mark 不在正中间，偏一点）
    const QPointF m_ptAxis1{30.25, 19.9};
    const QPointF m_ptAxis2{79.8, 23.15};

    template <typename W = QWidget>
    W* find(const QString& strName) {
        return m_pWindow->findChild<W*>(strName);
    }

    // 20261127 ZJH 下拉选某个数据（触发 activated，和人点一样）
    void choose(const QString& strCombo, const QVariant& data) {
        auto* pCombo = find<QComboBox>(strCombo);
        QVERIFY2(pCombo, qPrintable(strCombo));
        const int nIndex = pCombo->findData(data);
        QVERIFY2(nIndex >= 0, qPrintable(QStringLiteral("%1 没有 %2").arg(strCombo, data.toString())));
        pCombo->setCurrentIndex(nIndex);
        Q_EMIT pCombo->activated(nIndex);
        QCoreApplication::processEvents();
    }

    // 20261127 ZJH 设了 GW_UI_SHOTS=<目录> 时截一张主窗口，方便人看布局
    void snap(const QString& strWhat) {
        const QString strDir = qEnvironmentVariable("GW_UI_SHOTS");
        if (strDir.isEmpty()) {
            return;
        }
        QDir().mkpath(strDir);
        QTest::qWait(200);  // 20261127 ZJH 等右栏排完版再截（折行的字要多排一两轮才到位，只转一轮事件截出来是被裁的）
        m_pWindow->grab().save(QStringLiteral("%1/align_moving_%2.png").arg(strDir, strWhat));
    }

    const Camera& camera() const { return *findCamera(m_pCtrl->doc()->project, m_nCamera); }

    // 20261127 ZJH 相机的轴位写进假 PLC（调机〔抓一帧〕时软件读它），模拟相机也直接设上
    void moveTo(const QPointF& ptAxis) {
        m_pServer->setDword(s_nBase + plc::s_nAxis, plc::scaledValue(ptAxis.x(), 3));
        m_pServer->setDword(s_nBase + plc::s_nAxis + 2, plc::scaledValue(ptAxis.y(), 3));
        m_pServer->setDword(s_nBase + plc::s_nAxisTheta, 0);
        setAlignSimPose(ptAxis.x(), ptAxis.y(), 0);
    }

    // 20261127 ZJH 一件产品：PLC 带着相机走两个位置各发一次对位；返回第二条的回复，pFirst 带回第一条的结果码
    // 20261127 ZJH 相机这次停的位置故意和示教时差一点（ptJitter）：按当时的轴位算，结果不该变
    Reply alignOnce(int* pFirst = nullptr, const QPointF& ptJitter = QPointF(0.3, -0.2)) {
        const Reply first = send(*m_pServer, plc::s_nCmdAlign, 1, 1, m_ptAxis1 + ptJitter);
        if (pFirst) {
            *pFirst = first.nResult;
        }
        if (first.nResult != plc::s_nResultNextPos) {
            return first;
        }
        return send(*m_pServer, plc::s_nCmdAlign, 1, 2, m_ptAxis2 - ptJitter);
    }

private Q_SLOTS:
    void initTestCase() {
        QVERIFY(m_tmp.isValid());
        applyTheme(*qApp);
        // 20261127 ZJH 相机跟着轴走：视野中心 = 轴位；相机相对机台转了 1.5°（九点标定要标出来）
        m_specCalib.bCameraMoves = true;
        m_specCalib.dCameraRotDeg = 1.5;
        m_specCalib.listCameraCenters = {QPointF(0.0, 0.0)};
        m_specProduct = m_specCalib;
        m_specCalib.listMarks = {QPointF(10.0, 40.0)};
        m_specProduct.listMarks = {QPointF(30.0, 20.0), QPointF(80.0, 23.0)};
        setAlignSimSpec(m_specCalib);
        m_pServer = std::make_unique<PlcTestServer>(PlcTestServer::Kind::Mc);
        QVERIFY(m_pServer->listen());
        m_pCtrl = std::make_unique<AppController>(m_tmp.filePath("data"), nullptr, true);
        m_pWindow = std::make_unique<MainWindow>(*m_pCtrl);
        m_pWindow->resize(1440, 860);
        m_pWindow->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_pWindow.get()));
        QString strErr;
        QVERIFY2(m_pCtrl->newProject("贴装线", "品种1", {{"工位1", 1}}, strErr), qPrintable(strErr));
        m_nShot = m_pCtrl->currentShotId();
        m_nCamera = m_pCtrl->doc()->project.listCameras.first().nId;
        QVERIFY2(m_pCtrl->setCameraSource(m_nCamera, QStringLiteral("synth:") + alignSimPresetName(), strErr),
                 qPrintable(strErr));
        // 20261127 ZJH 接假 PLC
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

    // 20261127 ZJH 调机：拍照位改成对位、机构选“相机移动”、拍 2 个位置；进方案、能撤销；控件有悬停说明
    void setupMoving() {
        m_pCtrl->setView(AppController::View::Shot);
        QCoreApplication::processEvents();
        choose("shotPieces", QStringLiteral("align"));
        QCOMPARE(m_pCtrl->currentShot()->strPieces, QStringLiteral("align"));
        // 20261127 ZJH 缺省是相机固定：拍几个位置、这是位置几都不显示
        QVERIFY(!m_pCtrl->currentShot()->alignment.isMoving());
        QVERIFY(find("alignMount")->isVisible());
        QVERIFY(!find("alignPositions")->isVisible());
        QVERIFY(!find("alignTeachPos")->isVisible());
        for (const QString& strName :
             {QStringLiteral("alignMount"), QStringLiteral("alignPositions"), QStringLiteral("alignTeachPos")}) {
            QVERIFY2(!find(strName)->toolTip().trimmed().isEmpty(), qPrintable(strName));
        }
        const int nUndo = m_pCtrl->session().undoCount();
        choose("alignMount", QStringLiteral("moving"));
        QVERIFY(m_pCtrl->currentShot()->alignment.isMoving());
        QCOMPARE(m_pCtrl->session().undoCount(), nUndo + 1);
        QVERIFY(find("alignPositions")->isVisible());
        QVERIFY(!find("alignTeachPos")->isVisible());  // 20261127 ZJH 只拍 1 个位置：不用选
        find<QSpinBox>("alignPositions")->setValue(2);
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->currentShot()->alignment.nPositions, 2);
        QVERIFY(find("alignTeachPos")->isVisible());
        QVERIFY2(find<QLabel>("alignNote")->text().contains(QStringLiteral("九点标定")),
                 qPrintable(find<QLabel>("alignNote")->text()));
        // 20261127 ZJH 撤销回 1 个位置、重做
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->currentShot()->alignment.nPositions, 1);
        QVERIFY(m_pCtrl->redo());
        QCoreApplication::processEvents();
        QCOMPARE(find<QSpinBox>("alignPositions")->value(), 2);
        // 20261127 ZJH 还没有对位点、没标定：不让开始生产
        QString strWhy;
        QVERIFY(!m_pCtrl->canStart(strWhy));
        QVERIFY2(strWhy.contains(QStringLiteral("是对位")), qPrintable(strWhy));
    }

    // 20261127 ZJH 九点标定：对位（相机移动）的拍照位也受理「标定开始」「走位完成」；标出来的比例和相机转角对
    void ninePoint() {
        QString strErr;
        moveTo(m_specCalib.listMarks.first());
        m_pCtrl->setView(AppController::View::Calib);
        QCoreApplication::processEvents();
        QVERIFY2(m_pCtrl->setCameraFilm(m_nCamera, 0, 0, 0.8, 0.01, 0.5, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->calibGrab(strErr), qPrintable(strErr));
        AppController::MarkBox box = m_pCtrl->calibMarkBox(m_nCamera);
        box.ptCenter = QPointF((m_specCalib.nWidth - 1) / 2.0, (m_specCalib.nHeight - 1) / 2.0);
        box.dW = box.dH = m_specCalib.dMarkSize / m_specCalib.dMmPerPx + 40;
        box.ptOrigin = box.ptCenter;
        QVERIFY2(m_pCtrl->setCalibMarkBox(m_nCamera, box, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->trainCalibMark(strErr), qPrintable(strErr));
        QVERIFY(m_pCtrl->calibMarkTrained(m_nCamera));
        // 20261127 ZJH PLC 走九点
        Reply reply = send(*m_pServer, plc::s_nCmdCalibStart, 1, 0, m_specCalib.listMarks.first());
        int nPoints = 0;
        while (reply.nResult == plc::s_nResultMoveTo && nPoints < 12) {
            ++nPoints;
            reply = send(*m_pServer, plc::s_nCmdCalibStep, 1, 0, reply.point());
        }
        QCOMPARE(reply.nResult, 1);
        QCOMPARE(nPoints, 9);
        QCoreApplication::processEvents();
        QVERIFY(camera().calib.isValid());
        const auto [dScaleX, dScaleY] = bluefilm::calibScale(camera().calib);
        QVERIFY2(std::abs(dScaleX - 0.01) < 5e-5 && std::abs(dScaleY - 0.01) < 5e-5,
                 qPrintable(QStringLiteral("%1 %2").arg(dScaleX).arg(dScaleY)));
        // 20261127 ZJH 图里朝右的方向在机台上转了 1.5°（相机的转角）
        QVERIFY(std::abs(align::wrapDeg(align::pixelAngleToMachine(camera().calib, 0) - 1.5)) < 0.05);
        // 20261127 ZJH 相机固定那套对位标定的指令在这个拍照位上照样能发（两套标定互不影响）；这里只验九点没被它动
        QVERIFY(!camera().align.isValid());
    }

    // 20261127 ZJH 一个轮廓匹配找 Mark；相机走到两个位置各示教一次；没示教全不让开始生产
    void teach() {
        QString strErr;
        setAlignSimSpec(m_specProduct);
        moveTo(m_ptAxis1);
        m_pCtrl->setView(AppController::View::Tool);
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        m_pCtrl->selectTool(m_pCtrl->currentShot()->listTools.first().nId);
        QVERIFY2(m_pCtrl->addTool("shape", strErr), qPrintable(strErr));
        m_nMark = m_pCtrl->currentToolId();
        const QPointF ptMarkPx = alignSimToPixel(m_specProduct, 0, m_specProduct.listMarks[0], m_ptAxis1);
        const double dBox = m_specProduct.dMarkSize / m_specProduct.dMmPerPx + 40;
        QVERIFY2(
            m_pCtrl->setParams(m_nMark,
                               {{QStringLiteral("box"), JsonNode::object({{"x", JsonNode::number(ptMarkPx.x())},
                                                                          {"y", JsonNode::number(ptMarkPx.y())},
                                                                          {"w", JsonNode::number(dBox)},
                                                                          {"h", JsonNode::number(dBox)}})},
                                {QStringLiteral("origin"), JsonNode::object({{"x", JsonNode::number(ptMarkPx.x())},
                                                                             {"y", JsonNode::number(ptMarkPx.y())}})}},
                               QStringLiteral("画训练框"), strErr, QString()),
            qPrintable(strErr));
        QVERIFY2(m_pCtrl->runAction(m_nMark, "train", strErr), qPrintable(strErr));
        QVERIFY(m_pCtrl->toolRun(m_nMark) && m_pCtrl->toolRun(m_nMark)->result.ok());
        m_pCtrl->setView(AppController::View::Shot);
        QCoreApplication::processEvents();
        // 20261127 ZJH 有对位点了、还没示教：不让开始生产，说的是相机移动这种机构的话
        QString strNotTaught;
        QVERIFY(!m_pCtrl->canStart(strNotTaught));
        QVERIFY2(strNotTaught.contains(QStringLiteral("相机移动")) && strNotTaught.contains(QStringLiteral("还没示教")),
                 qPrintable(strNotTaught));
        // 20261127 ZJH 一张图算不出补偿：写清要两个位置都拍
        QVERIFY2(find<QLabel>("alignPreview")->text().contains(QStringLiteral("2 个位置都拍了")),
                 qPrintable(find<QLabel>("alignPreview")->text()));
        QVERIFY2(find<QLabel>("alignTaught")->text().contains(QStringLiteral("还没示教")),
                 qPrintable(find<QLabel>("alignTaught")->text()));
        // 20261127 ZJH 示教位置 1
        choose("alignTeachPos", 1);
        find<QPushButton>("btnAlignTeach")->click();
        QCoreApplication::processEvents();
        AlignRecipe recipe = m_pCtrl->alignRecipe(m_nShot);
        QCOMPARE(recipe.listTargets.size(), 1);
        QCOMPARE(recipe.listTargets[0].nPosition, 1);
        QCOMPARE(recipe.listTargets[0].dAxisX, m_ptAxis1.x());
        QCOMPARE(recipe.listTargets[0].dAxisY, m_ptAxis1.y());
        // 20261127 ZJH 只示教了一个位置：不让开始生产，说清差位置 2
        QString strWhy;
        QVERIFY(!m_pCtrl->canStart(strWhy));
        QVERIFY2(strWhy.contains(QStringLiteral("位置 2 还没示教")), qPrintable(strWhy));
        // 20261127 ZJH 相机走到位置 2、抓一帧、示教位置 2
        moveTo(m_ptAxis2);
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        choose("alignTeachPos", 2);
        find<QPushButton>("btnAlignTeach")->click();
        QCoreApplication::processEvents();
        recipe = m_pCtrl->alignRecipe(m_nShot);
        QCOMPARE(recipe.listTargets.size(), 2);
        QCOMPARE(recipe.listTargets[1].nPosition, 2);
        QCOMPARE(recipe.listTargets[1].dAxisX, m_ptAxis2.x());
        QVERIFY2(find<QLabel>("alignTaught")->text().contains(QStringLiteral("示教过了")),
                 qPrintable(find<QLabel>("alignTaught")->text()));
        // 20261127 ZJH 示教的两个点换成机台坐标，就是两个 Mark 的真值（差 < 0.01 mm）
        for (int i = 0; i < 2; ++i) {
            const QPointF ptMachine =
                align::pixelToMachine(camera().calib, QPointF(recipe.listTargets[i].dPxX, recipe.listTargets[i].dPxY),
                                      QPointF(recipe.listTargets[i].dAxisX, recipe.listTargets[i].dAxisY));
            const QPointF ptErr = ptMachine - m_specProduct.listMarks[i];
            QVERIFY2(std::hypot(ptErr.x(), ptErr.y()) < 0.01,
                     qPrintable(QStringLiteral("Mark %1 差 (%2, %3)").arg(i + 1).arg(ptErr.x()).arg(ptErr.y())));
        }
        snap(QStringLiteral("shot_panel"));
        QVERIFY2(m_pCtrl->canStart(strWhy), qPrintable(strWhy));
    }

    // 20261127 ZJH 生产：逐个位置发「对位」，位置 1 回 102、位置 2 回产品挪了多少、转了多少
    void production() {
        QString strErr;
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Production, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        // 20261127 ZJH 产品没动：到位，补偿接近 0
        int nFirst = 0;
        Reply reply = alignOnce(&nFirst);
        QCOMPARE(nFirst, plc::s_nResultNextPos);
        QCOMPARE(reply.nResult, 1);
        QCOMPARE(reply.listData.value(3), 1);
        QVERIFY(std::abs(reply.listData.value(0)) <= 5 && std::abs(reply.listData.value(1)) <= 5 &&
                std::abs(reply.listData.value(2)) <= 10);
        // 20261127 ZJH 三件来料：挪了多少、转了多少各不相同（模拟相机里来料偏差是绕两个 Mark 的中心转再平移，
        // 和算法的基准点 = 示教时各点的中心是同一个点，所以回的就该是这几个数）
        struct Part {
            double dX, dY, dDeg;
        };
        for (const Part& part : {Part{0.5, -0.3, 0.6}, Part{-0.8, 0.4, -0.9}, Part{0.2, 0.7, 0.3}}) {
            AlignSimSpec specNow = m_specProduct;
            specNow.dOffsetX = part.dX;
            specNow.dOffsetY = part.dY;
            specNow.dOffsetDeg = part.dDeg;
            setAlignSimSpec(specNow);
            reply = alignOnce(&nFirst);
            QCOMPARE(nFirst, plc::s_nResultNextPos);
            QCOMPARE(reply.nResult, 1);
            const double dX = reply.listData.value(0) / 1000.0;
            const double dY = reply.listData.value(1) / 1000.0;
            const double dT = reply.listData.value(2) / 1000.0;
            QVERIFY2(std::abs(dX - part.dX) < 0.01 && std::abs(dY - part.dY) < 0.01 && std::abs(dT - part.dDeg) < 0.02,
                     qPrintable(QStringLiteral("回 (%1, %2, %3)，真值 (%4, %5, %6)")
                                    .arg(dX)
                                    .arg(dY)
                                    .arg(dT)
                                    .arg(part.dX)
                                    .arg(part.dY)
                                    .arg(part.dDeg)));
            QCOMPARE(reply.listData.value(3), 0);
        }
        QTRY_VERIFY_WITH_TIMEOUT(m_pCtrl->alignState(m_nShot).nCount == 4, 3000);  // 20261127 ZJH 拍全了才算一次
        QCOMPARE(m_pCtrl->stat(m_nShot).nOk + m_pCtrl->stat(m_nShot).nNg, 0);
        auto* pTitle = find<QLabel>(QStringLiteral("tileTitle_%1").arg(m_nShot));
        QVERIFY(pTitle);
        QTRY_VERIFY2_WITH_TIMEOUT(pTitle->text().contains(QStringLiteral("对位")), qPrintable(pTitle->text()), 3000);
        snap(QStringLiteral("production"));
        setAlignSimSpec(m_specProduct);
        // 20261127 ZJH 位置号不对（3 > 2）：−2；没拍位置 1 就拍位置 2：−2
        QCOMPARE(send(*m_pServer, plc::s_nCmdAlign, 1, 3, m_ptAxis1).nResult, -2);
        QCOMPARE(send(*m_pServer, plc::s_nCmdAlign, 1, 2, m_ptAxis2).nResult, -2);
        // 20261127 ZJH 位置 2 相机走偏了、Mark 不在视野里：−6；这一件作废，再发位置 2 是 −2，要从位置 1 重拍
        QCOMPARE(send(*m_pServer, plc::s_nCmdAlign, 1, 1, m_ptAxis1).nResult, plc::s_nResultNextPos);
        reply = send(*m_pServer, plc::s_nCmdAlign, 1, 2, m_ptAxis2 + QPointF(20, 0));
        QCOMPARE(reply.nResult, -6);
        QCOMPARE(reply.listData, (QList<qint32>{0, 0, 0, 0}));
        QTRY_VERIFY_WITH_TIMEOUT(countAlarms(*m_pCtrl, QStringLiteral("对位没成（回 -6）")) >= 1, 3000);
        QCOMPARE(send(*m_pServer, plc::s_nCmdAlign, 1, 2, m_ptAxis2).nResult, -2);
        reply = alignOnce(&nFirst);
        QCOMPARE(nFirst, plc::s_nResultNextPos);
        QCOMPARE(reply.nResult, 1);
        QCOMPARE(reply.listData.value(3), 1);
        // 20261127 ZJH 参数 2 漏写（0）而要拍 2 个位置：−2（不能当成位置 1，那样每次都悄悄重开一件）
        QCOMPARE(send(*m_pServer, plc::s_nCmdAlign, 1, 0, m_ptAxis1).nResult, -2);
        // 20261127 ZJH 位置 1 之后误发位置号 3（回 −2）：这一件作废，再发位置 2 也是 −2
        QCOMPARE(send(*m_pServer, plc::s_nCmdAlign, 1, 1, m_ptAxis1).nResult, plc::s_nResultNextPos);
        QCOMPARE(send(*m_pServer, plc::s_nCmdAlign, 1, 3, m_ptAxis1).nResult, -2);
        QCOMPARE(send(*m_pServer, plc::s_nCmdAlign, 1, 2, m_ptAxis2).nResult, -2);
        // 20261127 ZJH 机构是相机移动的拍照位不收对位标定（40 / 41）：−2
        QCOMPARE(send(*m_pServer, plc::s_nCmdAlignCalibStart, 1, 0, m_ptAxis1).nResult, -2);
        QCOMPARE(send(*m_pServer, plc::s_nCmdAlignCalibStep, 1, 0, m_ptAxis1).nResult, -2);
        // 20261127 ZJH 拍完位置 1 停止生产、换了一件再开始：上一件的位置 1 不能拼到这一件上，位置 2 回 −2
        QCOMPARE(send(*m_pServer, plc::s_nCmdAlign, 1, 1, m_ptAxis1).nResult, plc::s_nResultNextPos);
        m_pCtrl->stop();
        AlignSimSpec specNext = m_specProduct;
        specNext.dOffsetX = 0.9;
        setAlignSimSpec(specNext);
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        QCOMPARE(send(*m_pServer, plc::s_nCmdAlign, 1, 2, m_ptAxis2).nResult, -2);
        reply = alignOnce(&nFirst);
        QCOMPARE(nFirst, plc::s_nResultNextPos);
        QCOMPARE(reply.nResult, 1);
        QVERIFY2(std::abs(reply.listData.value(0) / 1000.0 - 0.9) < 0.01,
                 qPrintable(QString::number(reply.listData.value(0))));
        setAlignSimSpec(m_specProduct);
        // 20261127 ZJH 生产中做九点标定（只取图不跑工具）：照样成，不停线；之后对位照样对
        setAlignSimSpec(m_specCalib);
        Reply replyCalib = send(*m_pServer, plc::s_nCmdCalibStart, 1, 0, m_specCalib.listMarks.first());
        int nCalibPoints = 0;
        while (replyCalib.nResult == plc::s_nResultMoveTo && nCalibPoints < 12) {
            ++nCalibPoints;
            replyCalib = send(*m_pServer, plc::s_nCmdCalibStep, 1, 0, replyCalib.point());
        }
        QCOMPARE(replyCalib.nResult, 1);
        QCOMPARE(nCalibPoints, 9);
        QCoreApplication::processEvents();
        QVERIFY(m_pCtrl->running() && !m_pCtrl->lineStopped());
        setAlignSimSpec(m_specProduct);
        reply = alignOnce(&nFirst);
        QCOMPARE(reply.nResult, 1);
        QCOMPARE(reply.listData.value(3), 1);
        // 20261127 ZJH 位置 1 重发一遍（PLC 重来）：从头算，照样对
        QCOMPARE(send(*m_pServer, plc::s_nCmdAlign, 1, 1, m_ptAxis1).nResult, plc::s_nResultNextPos);
        reply = alignOnce(&nFirst);
        QCOMPARE(reply.nResult, 1);
        QVERIFY(!m_pCtrl->lineStopped());
        m_pCtrl->stop();
    }
};

QTEST_MAIN(TstUiAlignMoving)
#include "tst_ui_align_moving.moc"
