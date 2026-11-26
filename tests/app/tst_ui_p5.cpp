// 20261126 ZJH P5 蓝膜（docs/09 第 10、11 节）：用例里的 TCP 假 PLC 扮演机台，相机用蓝膜模拟（跟着 PLC 的当前轴位出图）。
// 调机：拍照位改成阵列（拍角）、品种里填行列数和间距、钉图选角；标定单独一页（左栏〔标定〕），在里面抓图、训练标定 Mark；
// 九点标定：PLC 触发走位，比例和真值差 < 0.02 mm，能撤销；没走到位 −5、Mark 没找到 −6、残差超限 −7，失败不动原来的标定；
// 没标定不让开始生产；拍角定阵列（和真值差 < 0.05 mm）、角号不对 −2、贴边 −6、阵列不规则 −7 不给取、行数填错 −7；
// 取下一颗 200 颗按顺序取完回 3、取失败、阵列没定好 −8；关软件重开接着取、最后给出那颗记不确定；结果文件；生产画面阵列图
#include <QtTest>

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>

#include "AppController.h"
#include "ArrayMapView.h"
#include "ImageCanvas.h"
#include "MainWindow.h"
#include "PlcTestServer.h"
#include "Theme.h"
#include "gw/acq/FilmSim.h"
#include "gw/core/PlcMap.h"

using namespace gw;
using gw::test::PlcTestServer;

namespace {

constexpr int s_nBase = 100;  // 20261126 ZJH 新建方案的工位 1 基址（缺省 100）

double dist(const QPointF& a, const QPointF& b) {
    return std::hypot(a.x() - b.x(), a.y() - b.y());
}

// 20261126 ZJH 一条指令的回复
struct Reply {
    int nResult = -999;      // 20261126 ZJH 结果码；等不到 −999
    QList<qint32> listData;  // 20261126 ZJH 回复数据四个双字
    QPointF point() const { return {listData.value(0) / 1000.0, listData.value(1) / 1000.0}; }
};

// 20261126 ZJH 扮演 PLC：写当前轴位、参数，发一条指令并等回复
Reply send(PlcTestServer& server, int nCode, qint32 nParam1, qint32 nParam2 = 0, const QPointF& ptAxis = {},
           int nTimeoutMs = 20000) {
    server.setWord(s_nBase + plc::s_nVisionTrigger, 0);
    server.setDword(s_nBase + plc::s_nAxis, plc::scaledValue(ptAxis.x(), 3));
    server.setDword(s_nBase + plc::s_nAxis + 2, plc::scaledValue(ptAxis.y(), 3));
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

class TstUiP5 : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_tmp;  // 20261126 ZJH 数据根
    std::unique_ptr<AppController> m_pCtrl;
    std::unique_ptr<MainWindow> m_pWindow;
    std::unique_ptr<PlcTestServer> m_pServer;
    FilmSimSpec m_spec;  // 20261126 ZJH 模拟场景（真值）
    int m_nShot = 0;     // 20261126 ZJH 阵列拍照位 id
    int m_nCamera = 0;   // 20261126 ZJH 相机 id
    int m_nDie = 0;      // 20261126 ZJH 找晶粒的轮廓匹配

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
        QCoreApplication::processEvents();
        m_pWindow->grab().save(QStringLiteral("%1/p5_%2.png").arg(strDir, strWhat));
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

    // 20261126 ZJH 轴位写进假 PLC（调机〔抓一帧〕时软件读它），模拟相机也直接设上
    void moveTo(const QPointF& ptAxis) {
        m_pServer->setDword(s_nBase + plc::s_nAxis, plc::scaledValue(ptAxis.x(), 3));
        m_pServer->setDword(s_nBase + plc::s_nAxis + 2, plc::scaledValue(ptAxis.y(), 3));
        setFilmSimAxis(ptAxis.x(), ptAxis.y());
    }

    // 20261126 ZJH 在钉图正中间画训练框、训练（训练框 nW × nH，定位点在框中心）
    void trainAtCenter(int nToolId, double dW, double dH) {
        QString strErr;
        const QPointF ptCenter((m_spec.nWidth - 1) / 2.0, (m_spec.nHeight - 1) / 2.0);
        QVERIFY2(
            m_pCtrl->setParams(nToolId,
                               {{QStringLiteral("box"), JsonNode::object({{"x", JsonNode::number(ptCenter.x())},
                                                                          {"y", JsonNode::number(ptCenter.y())},
                                                                          {"w", JsonNode::number(dW)},
                                                                          {"h", JsonNode::number(dH)}})},
                                {QStringLiteral("origin"), JsonNode::object({{"x", JsonNode::number(ptCenter.x())},
                                                                             {"y", JsonNode::number(ptCenter.y())}})}},
                               QStringLiteral("画训练框"), strErr, QString()),
            qPrintable(strErr));
        QVERIFY2(m_pCtrl->runAction(nToolId, "train", strErr), qPrintable(strErr));
    }

    // 20261126 ZJH 拍角 nCorner 时相机停在哪：角上那颗往阵列里面偏 1.5 mm（它不在正中间，离视野边也够远）
    QPointF cornerAxis(int nCorner, double dInset = 1.5) const {
        const int nRow = nCorner >= 3 ? m_spec.nRows : 1;
        const int nCol = nCorner % 2 == 0 ? m_spec.nCols : 1;
        return filmSimDie(m_spec, nRow, nCol) + QPointF(nCol == 1 ? dInset : -dInset, nRow == 1 ? -dInset : dInset);
    }
    QPointF cornerTruth(int nCorner) const {
        return filmSimDie(m_spec, nCorner >= 3 ? m_spec.nRows : 1, nCorner % 2 == 0 ? m_spec.nCols : 1);
    }

    // 20261126 ZJH 走一遍九点标定：返回最后一条的结果码；nSkewPoint > 0 时那一点故意走偏 dSkew mm；
    // nBadMarkPoint > 0 时那一点的 Mark 在图里挪开 0.03 mm（3 像素，像 Mark 找偏了）
    int runCalib(int nSkewPoint = 0, double dSkew = 0, int* pPointsOut = nullptr, int nBadMarkPoint = 0) {
        Reply reply = send(*m_pServer, plc::s_nCmdCalibStart, 1, 0, m_spec.ptMark);
        int nPoints = 0;
        while (reply.nResult == plc::s_nResultMoveTo && nPoints < 12) {
            ++nPoints;
            const QPointF ptAxis = reply.point() + (nPoints == nSkewPoint ? QPointF(dSkew, 0) : QPointF());
            if (nPoints == nBadMarkPoint) {
                FilmSimSpec specBad = m_spec;
                specBad.ptMark += QPointF(0.03, 0);
                setFilmSimSpec(specBad);
            }
            reply = send(*m_pServer, plc::s_nCmdCalibStep, 1, 0, ptAxis);
            setFilmSimSpec(m_spec);
        }
        if (pPointsOut) {
            *pPointsOut = nPoints;
        }
        return reply.nResult;
    }

    // 20261126 ZJH 拍该拍的角；返回最后一条的结果码
    int shootCorners(const QList<int>& listCorners = {1, 2, 3, 4}, const QString& strWafer = QString()) {
        const QList<quint16> listSerial = plc::encodeAsciiWords(strWafer, plc::s_nSerialWords);
        for (int i = 0; i < listSerial.size(); ++i) {
            m_pServer->setWord(s_nBase + plc::s_nSerial + i, listSerial[i]);
        }
        int nResult = 0;
        for (const int nCorner : listCorners) {
            const Reply reply = send(*m_pServer, plc::s_nCmdCorner, 1, nCorner, cornerAxis(nCorner));
            nResult = reply.nResult;
            if (nResult != 1) {
                break;
            }
        }
        return nResult;
    }

private Q_SLOTS:
    void initTestCase() {
        QVERIFY(m_tmp.isValid());
        applyTheme(*qApp);
        // 20261126 ZJH 整片歪 3°（docs/09 第 10 节验收 2：歪 3° 照样对），相机相对机台再转 1.5°（标定要把这个转角标出来）
        m_spec.dTiltDeg = 3.0;
        m_spec.dCameraRotDeg = 1.5;
        setFilmSimSpec(m_spec);
        m_pServer = std::make_unique<PlcTestServer>(PlcTestServer::Kind::Mc);
        QVERIFY(m_pServer->listen());
        m_pCtrl = std::make_unique<AppController>(m_tmp.filePath("data"), nullptr, true);
        m_pWindow = std::make_unique<MainWindow>(*m_pCtrl);
        m_pWindow->resize(1440, 860);
        m_pWindow->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_pWindow.get()));
        QString strErr;
        QVERIFY2(m_pCtrl->newProject("蓝膜线", "品种1", {{"工位1", 1}}, strErr), qPrintable(strErr));
        m_nShot = m_pCtrl->currentShotId();
        m_nCamera = m_pCtrl->doc()->project.listCameras.first().nId;
        QVERIFY2(m_pCtrl->setCameraSource(m_nCamera, QStringLiteral("synth:") + filmSimPresetName(), strErr),
                 qPrintable(strErr));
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

    // 20261126 ZJH 调机：在一颗晶粒上训练轮廓匹配；拍照位改成阵列（拍角）；品种里填行列数、间距；改了就生效、能撤销
    void setupArray() {
        QString strErr;
        // 20261126 ZJH 相机对着第 3 行第 4 列：那颗在图正中间
        setFilmSimAxis(filmSimDie(m_spec, 3, 4).x(), filmSimDie(m_spec, 3, 4).y());
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        m_pCtrl->selectTool(m_pCtrl->currentShot()->listTools.first().nId);
        QVERIFY2(m_pCtrl->addTool("shape", strErr), qPrintable(strErr));
        m_nDie = m_pCtrl->currentToolId();
        trainAtCenter(m_nDie, m_spec.dDieW / m_spec.dMmPerPx + 14, m_spec.dDieH / m_spec.dMmPerPx + 14);
        QVERIFY(m_pCtrl->toolRun(m_nDie) && m_pCtrl->toolRun(m_nDie)->result.ok());
        // 20261126 ZJH 拍照位设置：改成阵列（拍角）
        m_pCtrl->setView(AppController::View::Shot);
        QCoreApplication::processEvents();
        QVERIFY(!find("arrayBox")->isVisible());  // 20261126 ZJH 单件：不显示
        QVERIFY(!find("pinCorner")->isVisible());
        const int nUndo = m_pCtrl->session().undoCount();
        choose("shotPieces", QStringLiteral("array"));
        QCOMPARE(m_pCtrl->currentShot()->strPieces, QStringLiteral("array"));
        QCOMPARE(m_pCtrl->session().undoCount(), nUndo + 1);
        // 20261126 ZJH 工位自动配上当前轴位的地址（缺省 +18）
        QCOMPARE(m_pCtrl->currentStation()->plcHandshake.nAxis, plc::s_nAxis);
        QVERIFY(find("arrayBox")->isVisible());
        QVERIFY(find("pinCorner")->isVisible());
        checkTips({"shotPieces", "arraySizeTitle", "arrayRows", "arrayCols", "arrayPitchRow", "arrayPitchCol",
                   "arrayTol", "arrayOrigin", "arrayAlong", "arrayPickTitle", "arrayStart", "arrayOrder", "arrayCheck4",
                   "arrayCheckTol", "arrayMaxFind", "arrayNote", "pinCorner"});
        QVERIFY(!find("arrayCalibTool"));  // 20261126 ZJH 标定 Mark 不在拍照位设置里选了（在标定页做）
        QVERIFY2(find<QLabel>("arrayNote")->text().contains(QStringLiteral("填行数")),
                 qPrintable(find<QLabel>("arrayNote")->text()));
        // 20261126 ZJH 撤销回单件、重做
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->currentShot()->strPieces, QStringLiteral("single"));
        QVERIFY(!find("arrayBox")->isVisible());
        QVERIFY(m_pCtrl->redo());
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->currentShot()->strPieces, QStringLiteral("array"));
        // 20261126 ZJH 品种里的阵列尺寸：行 10、列 20、行距 1.0、列距 1.2
        const int nUndoSize = m_pCtrl->session().undoCount();
        find<QSpinBox>("arrayRows")->setValue(m_spec.nRows);
        find<QSpinBox>("arrayCols")->setValue(m_spec.nCols);
        find<QDoubleSpinBox>("arrayPitchRow")->setValue(m_spec.dPitchRow);
        find<QDoubleSpinBox>("arrayPitchCol")->setValue(m_spec.dPitchCol);
        const ArrayRecipe recipe = m_pCtrl->arrayRecipe(m_nShot);
        QCOMPARE(recipe.nRows, 10);
        QCOMPARE(recipe.nCols, 20);
        QCOMPARE(recipe.dPitchRow, 1.0);
        QCOMPARE(recipe.dPitchCol, 1.2);
        QVERIFY(recipe.isSet());
        QCOMPARE(m_pCtrl->doc()->mapRecipes.value(1).mapArrays.value(m_nShot), recipe);
        // 20261126 ZJH 能撤销回没填、重做回来（连着填得快会合成一步，慢了是几步，都行）
        const int nSteps = m_pCtrl->session().undoCount() - nUndoSize;
        QVERIFY(nSteps >= 1 && nSteps <= 4);
        for (int i = 0; i < nSteps; ++i) {
            QVERIFY(m_pCtrl->undo());
        }
        QCoreApplication::processEvents();
        QVERIFY(!m_pCtrl->arrayRecipe(m_nShot).isSet());
        QCOMPARE(find<QSpinBox>("arrayRows")->value(), 0);
        for (int i = 0; i < nSteps; ++i) {
            QVERIFY(m_pCtrl->redo());
        }
        QCoreApplication::processEvents();
        QCOMPARE(find<QSpinBox>("arrayCols")->value(), 20);
        QCOMPARE(m_pCtrl->arrayRecipe(m_nShot), recipe);
        // 20261126 ZJH 取料设置：从角 2 起、先列后行，再改回来
        choose("arrayStart", 2);
        choose("arrayOrder", false);
        QCOMPARE(m_pCtrl->currentShot()->array.nStartCorner, 2);
        QVERIFY(!m_pCtrl->currentShot()->array.bRowFirst);
        choose("arrayStart", 1);
        choose("arrayOrder", true);
        QCOMPARE(m_pCtrl->currentShot()->array, ArraySetting{});
        // 20261126 ZJH 钉图上：找全部，图里的晶粒都找出来了（视野 10 × 8 mm，整颗在图里的有 8 列 × 8 行左右）
        const ShotResult* pResult = m_pCtrl->result();
        QVERIFY(pResult && pResult->bArray);
        QVERIFY2(pResult->listArrayDice.size() >= 30, qPrintable(QString::number(pResult->listArrayDice.size())));
        QCOMPARE(pResult->eVerdict, Verdict::None);
        snap("array");
    }

    // 20261126 ZJH 标定单独一页（用户定）：左栏〔标定〕进去，把标定 Mark 走到视野里〔抓一帧〕，框拖到 Mark 上，〔训练标定 Mark〕。
    // 模板存在相机下面（方案目录 calib/），不进拍照位的工具列表；能撤销；框动过提醒重新训练
    void setupMark() {
        QString strErr;
        // 20261126 ZJH 模板还没训练就收到标定开始：−8，报警说到标定页去训练
        QCOMPARE(send(*m_pServer, plc::s_nCmdCalibStart, 1, 0, m_spec.ptMark).nResult, -8);
        QTRY_VERIFY_WITH_TIMEOUT(countAlarms(*m_pCtrl, QStringLiteral("标定 Mark 的模板还没训练")) >= 1, 3000);
        moveTo(m_spec.ptMark);
        const qsizetype nTools = m_pCtrl->currentShot()->listTools.size();
        QTest::mouseClick(find<QPushButton>("btnCalib"), Qt::LeftButton);
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->view(), AppController::View::Calib);
        QVERIFY(find("calibPage")->isVisible());
        checkTips({"btnCalib", "calibCamera", "calibMethod", "btnCalibGrab", "calibCanvas", "calibScale",
                   "calibMarkState", "btnTrainMark", "calibState", "calibTable", "nozzleLabel", "nozzleX", "nozzleY",
                   "calibSetLabel", "calibStep", "calibTol", "calibMaxRes", "btnClearCalib", "calibHow"});
        QVERIFY(find("calibNineBox")->isVisible());
        QVERIFY(!find("calibBoardBox")->isVisible());
        // 20261126 ZJH 还没有图：不能训练
        QVERIFY(!find<QPushButton>("btnTrainMark")->isEnabled());
        QVERIFY2(find<QLabel>("calibMarkState")->text().contains(QStringLiteral("还没训练")),
                 qPrintable(find<QLabel>("calibMarkState")->text()));
        // 20261126 ZJH 抓一帧（抓图前从 PLC 读当前轴位，模拟相机按它出图）：Mark 在图正中间；图上有一个能拖的框
        QTest::mouseClick(find<QPushButton>("btnCalibGrab"), Qt::LeftButton);
        QCoreApplication::processEvents();
        QVERIFY(!m_pCtrl->calibView(m_nCamera).frame.isNull());
        QVERIFY(find<ImageCanvas>("calibCanvas")->hasImage());
        QCOMPARE(find<ImageCanvas>("calibCanvas")->editShape().eKind, EditShape::Kind::Rect);
        QVERIFY(find<QPushButton>("btnTrainMark")->isEnabled());
        // 20261126 ZJH 在图上真拖一下框（按住框中间往右下拖 10 个像素）：框跟着动、进撤销，相机不重开（帧序号没从头数）
        {
            auto* pCanvas = find<ImageCanvas>("calibCanvas");
            const AppController::MarkBox boxDefault = m_pCtrl->calibMarkBox(m_nCamera);
            const quint64 nSeq = m_pCtrl->calibView(m_nCamera).frame.nSeq;
            const int nUndoDrag = m_pCtrl->session().undoCount();
            // 20261126 ZJH 按在框里偏一点的地方（正中间是定位点，拖它只动定位点）
            const QPoint ptFrom =
                pCanvas->toWidget(boxDefault.ptCenter + QPointF(boxDefault.dW / 4, boxDefault.dH / 4)).toPoint();
            QTest::mousePress(pCanvas, Qt::LeftButton, {}, ptFrom);
            QTest::mouseMove(pCanvas, ptFrom + QPoint(5, 5));
            QTest::mouseMove(pCanvas, ptFrom + QPoint(10, 10));
            QTest::mouseRelease(pCanvas, Qt::LeftButton, {}, ptFrom + QPoint(10, 10));
            QCoreApplication::processEvents();
            const AppController::MarkBox boxDragged = m_pCtrl->calibMarkBox(m_nCamera);
            QVERIFY(boxDragged.bSet);
            QVERIFY2(
                boxDragged.ptCenter.x() > boxDefault.ptCenter.x() && boxDragged.ptCenter.y() > boxDefault.ptCenter.y(),
                "框没跟着拖动");
            // 20261126 ZJH 一次拖动并成一步（合并看时间，机器忙、Debug 慢的时候会是两步，都行）
            const int nDragSteps = m_pCtrl->session().undoCount() - nUndoDrag;
            QVERIFY2(nDragSteps >= 1 && nDragSteps <= 2, qPrintable(QString::number(nDragSteps)));
            QTest::mouseClick(find<QPushButton>("btnCalibGrab"), Qt::LeftButton);
            QCoreApplication::processEvents();
            QCOMPARE(m_pCtrl->calibView(m_nCamera).frame.nSeq, nSeq + 1);
            for (int i = 0; i < nDragSteps; ++i) {
                QVERIFY(m_pCtrl->undo());
            }
            QVERIFY(!m_pCtrl->calibMarkBox(m_nCamera).bSet);
        }
        // 20261126 ZJH 框拖到 Mark 上（比 Mark 大一圈）：进撤销
        AppController::MarkBox box = m_pCtrl->calibMarkBox(m_nCamera);
        QVERIFY(!box.bSet);
        box.ptCenter = QPointF((m_spec.nWidth - 1) / 2.0, (m_spec.nHeight - 1) / 2.0);
        box.dW = box.dH = m_spec.dMarkSize / m_spec.dMmPerPx + 20;
        box.ptOrigin = box.ptCenter;
        const int nUndo = m_pCtrl->session().undoCount();
        QVERIFY2(m_pCtrl->setCalibMarkBox(m_nCamera, box, strErr), qPrintable(strErr));
        QCOMPARE(m_pCtrl->session().undoCount(), nUndo + 1);
        QVERIFY(m_pCtrl->calibMarkBox(m_nCamera).bSet);
        QVERIFY(!m_pCtrl->calibMarkTrained(m_nCamera));
        // 20261126 ZJH 训练：模板存进方案，这张图上马上找一遍
        QTest::mouseClick(find<QPushButton>("btnTrainMark"), Qt::LeftButton);
        QCoreApplication::processEvents();
        QVERIFY(m_pCtrl->calibMarkTrained(m_nCamera));
        QTRY_VERIFY_WITH_TIMEOUT(find<QLabel>("calibImageNote")->text().contains(QStringLiteral("找到了标定 Mark")),
                                 3000);
        QVERIFY2(find<QLabel>("calibMarkState")->text().contains(QStringLiteral("训练过了")),
                 qPrintable(find<QLabel>("calibMarkState")->text()));
        QVERIFY(!m_pCtrl->calibView(m_nCamera).listGraphics.isEmpty());
        // 20261126 ZJH 不进拍照位的工具列表；模板文件在方案目录的 calib/ 下
        QCOMPARE(m_pCtrl->currentShot()->listTools.size(), nTools);
        QVERIFY2(m_pCtrl->session().flush(strErr), qPrintable(strErr));
        const QDir dirCalib(QDir(m_pCtrl->currentProjectDir()).filePath("calib"));
        const QStringList listModelFiles =
            dirCalib.entryList({QStringLiteral("camera%1.*").arg(m_nCamera)}, QDir::Files);
        QVERIFY(!listModelFiles.isEmpty());
        for (const QString& strFile : listModelFiles) {
            // 20261126 ZJH 没有空文件（工具用空内容表示“这个文件不要了”，不能存成 0 字节的文件；评审发现）
            QVERIFY2(QFileInfo(dirCalib.filePath(strFile)).size() > 0, qPrintable(strFile));
        }
        // 20261126 ZJH 能撤销、重做
        QVERIFY(m_pCtrl->undo());
        QVERIFY(!m_pCtrl->calibMarkTrained(m_nCamera));
        QVERIFY(m_pCtrl->redo());
        QVERIFY(m_pCtrl->calibMarkTrained(m_nCamera));
        // 20261126 ZJH 框动过：原来的模板不能用了（轮廓匹配会拒用），页面提醒重新训练；这时 PLC 发标定开始回 −8、
        // 报警说要重新训练（不是拍完图才回“没找到”）；撤销拖框又能用了；再训练一次就好了
        box.dW += 6;
        QVERIFY2(m_pCtrl->setCalibMarkBox(m_nCamera, box, strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->calibMarkState(m_nCamera), AppController::MarkState::Stale);
        QVERIFY(!m_pCtrl->calibMarkTrained(m_nCamera));
        QVERIFY2(find<QLabel>("calibMarkState")->text().contains(QStringLiteral("框动过")),
                 qPrintable(find<QLabel>("calibMarkState")->text()));
        QCOMPARE(send(*m_pServer, plc::s_nCmdCalibStart, 1, 0, m_spec.ptMark).nResult, -8);
        QTRY_VERIFY_WITH_TIMEOUT(countAlarms(*m_pCtrl, QStringLiteral("要重新训练（训练框动过）")) >= 1, 3000);
        QVERIFY(m_pCtrl->undo());
        QCOMPARE(m_pCtrl->calibMarkState(m_nCamera), AppController::MarkState::Trained);
        QVERIFY(m_pCtrl->redo());
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->calibMarkState(m_nCamera), AppController::MarkState::Stale);
        QTest::mouseClick(find<QPushButton>("btnTrainMark"), Qt::LeftButton);
        QCoreApplication::processEvents();
        QVERIFY2(find<QLabel>("calibMarkState")->text().contains(QStringLiteral("训练过了")),
                 qPrintable(find<QLabel>("calibMarkState")->text()));
        snap("mark");
        // 20261126 ZJH 回到拍照位：还没标定，说明里写还差九点标定；开始生产被拦
        m_pCtrl->setView(AppController::View::Shot);
        QCoreApplication::processEvents();
        QVERIFY(!find("calibPage")->isVisible());
        QVERIFY2(find<QLabel>("arrayNote")->text().contains(QStringLiteral("九点标定")),
                 qPrintable(find<QLabel>("arrayNote")->text()));
        QVERIFY(!m_pCtrl->canStart(strErr));
        QVERIFY2(strErr.contains(QStringLiteral("九点标定")), qPrintable(strErr));
    }

    // 20261126 ZJH 九点标定（调机状态由 PLC 触发）：走完 9 个点回 1；比例和真值差 < 0.02 mm；存进方案、能撤销；标定页
    void calibrate() {
        QString strErr;
        // 20261126 ZJH 没在标定中收到走位完成：−2
        QCOMPARE(send(*m_pServer, plc::s_nCmdCalibStep, 1, 0, m_spec.ptMark).nResult, -2);
        const int nUndo = m_pCtrl->session().undoCount();
        // 20261126 ZJH 标定开始：回 101，第 1 个目标是起点左下一步
        Reply reply = send(*m_pServer, plc::s_nCmdCalibStart, 1, 0, m_spec.ptMark);
        QCOMPARE(reply.nResult, 101);
        QVERIFY(dist(reply.point(), m_spec.ptMark + QPointF(-2, -2)) < 1e-9);
        QVERIFY(m_pCtrl->calibNote(m_nCamera).contains(QStringLiteral("标定中")));
        int nPoints = 0;
        while (reply.nResult == 101 && nPoints < 12) {
            ++nPoints;
            reply = send(*m_pServer, plc::s_nCmdCalibStep, 1, 0, reply.point());
        }
        QCOMPARE(nPoints, 9);
        QCOMPARE(reply.nResult, 1);
        // 20261126 ZJH 存进方案了：一步撤销；比例、换算和真值比
        const CameraCalib calib = camera().calib;
        QVERIFY(calib.isValid());
        QCOMPARE(m_pCtrl->session().undoCount(), nUndo + 1);
        QCOMPARE(calib.listPoints.size(), 9);
        QCOMPARE(calib.nImageWidth, m_spec.nWidth);
        QVERIFY2(calib.dRmsPx < 0.5, qPrintable(QString::number(calib.dRmsPx)));
        const auto [dScaleX, dScaleY] = bluefilm::calibScale(calib);
        qInfo().noquote() << QStringLiteral("九点标定：比例 X %1 Y %2 mm/像素，RMS %3 像素")
                                 .arg(dScaleX, 0, 'f', 6)
                                 .arg(dScaleY, 0, 'f', 6)
                                 .arg(calib.dRmsPx, 0, 'f', 4);
        QVERIFY(std::abs(dScaleX - m_spec.dMmPerPx) < 1e-4 && std::abs(dScaleY - m_spec.dMmPerPx) < 1e-4);
        // 20261126 ZJH 视野四个角附近（相对视野中心 ±4.9、±3.9 mm）的点：按标定换出来的和真值差 < 0.02 mm（docs/09 第 10 节验收 1）
        const QPointF ptAxis(50, 50);
        for (const QPointF& ptOff : {QPointF(-4.9, 3.9), QPointF(4.9, 3.9), QPointF(-4.9, -3.9), QPointF(4.9, -3.9)}) {
            const QPointF ptPx = filmSimToPixel(m_spec, ptAxis, ptAxis + ptOff);
            const double dErr = dist(bluefilm::pixelToCamera(calib, ptPx), ptOff);
            QVERIFY2(dErr < 0.02,
                     qPrintable(QStringLiteral("(%1, %2) 差 %3 mm").arg(ptOff.x()).arg(ptOff.y()).arg(dErr)));
        }
        QVERIFY(m_pCtrl->calibNote(m_nCamera).contains(QStringLiteral("成功")));
        // 20261126 ZJH 原始点文件存了一份
        QCOMPARE(filesUnder(m_tmp.filePath("data/calib"), QStringLiteral(".csv")).size(), 1);
        // 20261126 ZJH 能撤销、重做
        QVERIFY(m_pCtrl->undo());
        QVERIFY(!camera().calib.isValid());
        QVERIFY(m_pCtrl->redo());
        QCOMPARE(camera().calib, calib);
        // 20261126 ZJH PLC 触发标定拍的图显示在标定页上，不钉到拍照位上（拍照位的钉图还是原来那张晶粒的）
        QVERIFY2(m_pCtrl->calibView(m_nCamera).strNote.contains(QStringLiteral("PLC 触发标定拍的")),
                 qPrintable(m_pCtrl->calibView(m_nCamera).strNote));
        QVERIFY(m_pCtrl->result() && !m_pCtrl->result()->listArrayDice.isEmpty());
        // 20261126 ZJH 图像源面板：像素当量那两格标灰
        m_pCtrl->selectTool(m_pCtrl->currentShot()->listTools.first().nId);
        m_pCtrl->setView(AppController::View::Tool);
        QCoreApplication::processEvents();
        QVERIFY(!find("cameraMmX")->isEnabled());
        QVERIFY(find("cameraMmX")->toolTip().contains(QStringLiteral("已做九点标定")));
        // 20261126 ZJH 标定页：状态、九个点、吸嘴偏移
        m_pCtrl->setView(AppController::View::Calib);
        QCoreApplication::processEvents();
        QVERIFY2(find<QLabel>("calibState")->text().contains(QStringLiteral("已做九点标定")),
                 qPrintable(find<QLabel>("calibState")->text()));
        QVERIFY2(find<QLabel>("calibScale")->text().contains(QStringLiteral("按九点标定换算")),
                 qPrintable(find<QLabel>("calibScale")->text()));
        QCOMPARE(find<QTableWidget>("calibTable")->rowCount(), 9);
        find<QDoubleSpinBox>("nozzleX")->setValue(1.25);
        QCOMPARE(camera().dNozzleX, 1.25);
        find<QDoubleSpinBox>("nozzleX")->setValue(0);
        QCOMPARE(camera().dNozzleX, 0.0);
        QCOMPARE(camera().calib, calib);  // 20261126 ZJH 改吸嘴偏移不动标定
        snap("calib");
    }

    // 20261126 ZJH 标定失败不动原来的标定：没走到位 −5、Mark 没找到 −6、残差超限 −7 说出第几点
    void calibFailures() {
        QString strErr;
        const CameraCalib calibBefore = camera().calib;
        const int nUndo = m_pCtrl->session().undoCount();
        // 20261126 ZJH 第 3 点走偏 0.05 mm（到位容差 0.01）：−5，标定中止
        int nPoints = 0;
        QCOMPARE(runCalib(3, 0.05, &nPoints), -5);
        QCOMPARE(nPoints, 3);
        QTRY_VERIFY_WITH_TIMEOUT(countAlarms(*m_pCtrl, QStringLiteral("第 3 点没走到位")) >= 1, 3000);
        QCOMPARE(send(*m_pServer, plc::s_nCmdCalibStep, 1, 0, m_spec.ptMark).nResult, -2);  // 20261126 ZJH 已经中止了
        // 20261126 ZJH Mark 不在视野里：标定开始就回 −6
        QCOMPARE(send(*m_pServer, plc::s_nCmdCalibStart, 1, 0, QPointF(100, 100)).nResult, -6);
        // 20261126 ZJH 第 5 点的 Mark 找偏了 3 像素：九个点走完回 −7，说出第几点离群
        QCOMPARE(runCalib(0, 0, &nPoints, 5), -7);
        QCOMPARE(nPoints, 9);
        QTRY_VERIFY_WITH_TIMEOUT(countAlarms(*m_pCtrl, QStringLiteral("第 5 点离群")) >= 1, 3000);
        QVERIFY(m_pCtrl->calibNote(m_nCamera).contains(QStringLiteral("失败")));
        // 20261126 ZJH 三次都没动原来的标定、没进撤销栈；失败的也存了原始点文件
        QCOMPARE(camera().calib, calibBefore);
        QCOMPARE(m_pCtrl->session().undoCount(), nUndo);
        QVERIFY(filesUnder(m_tmp.filePath("data/calib"), QStringLiteral(".csv")).size() >= 3);
        // 20261126 ZJH Mark 没找到的那张图也显示在标定页上，写了原因
        QVERIFY(!m_pCtrl->calibView(m_nCamera).frame.isNull());
        m_pCtrl->setView(AppController::View::Shot);
    }

    // 20261126 ZJH 钉图选角：钉一张角 1 的图，选“这是角 1”挑中左上那颗；选“这是角 4”挑的那颗贴着视野边，标黄写原因
    void pinCorner() {
        QString strErr;
        moveTo(cornerAxis(1));
        m_pCtrl->selectTool(m_nDie);
        m_pCtrl->setView(AppController::View::Tool);
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        choose("pinCorner", 1);
        std::optional<AppController::CornerView> optView = m_pCtrl->pinCornerView();
        QVERIFY(optView);
        QCOMPARE(optView->pick.eStatus, bluefilm::CornerStatus::Ok);
        // 20261126 ZJH 挑中的就是第 1 行第 1 列那颗（真值在图里的位置）
        const QPointF ptTruthPx = filmSimToPixel(m_spec, cornerAxis(1), cornerTruth(1));
        QVERIFY2(dist(optView->pick.ptPx, ptTruthPx) < 1.0,
                 qPrintable(QStringLiteral("差 %1 像素").arg(dist(optView->pick.ptPx, ptTruthPx))));
        QList<Graphic> listGraphics = AppController::cornerGraphics(*optView);
        QCOMPARE(listGraphics.size(), optView->listDice.size() + 1);
        QCOMPARE(listGraphics.last().strText, QStringLiteral("角 1"));
        choose("pinCorner", 4);
        optView = m_pCtrl->pinCornerView();
        QCOMPARE(optView->pick.eStatus, bluefilm::CornerStatus::NearEdge);
        listGraphics = AppController::cornerGraphics(*optView);
        QVERIFY(listGraphics.last().bWarn);
        QVERIFY2(listGraphics.last().strText.contains(QStringLiteral("贴着视野边")),
                 qPrintable(listGraphics.last().strText));
        choose("pinCorner", 1);
        snap("corner");
    }

    // 20261126 ZJH 生产：没定阵列取下一颗 −8；角号不对、没按角 1 起拍 −2；拍四个角定阵列，每个角和真值差 < 0.05 mm
    void corners() {
        QString strErr;
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        checkTips({QStringLiteral("arrayInfo_%1").arg(m_nShot), QStringLiteral("arrayMap_%1").arg(m_nShot),
                   QStringLiteral("arrayDetail_%1").arg(m_nShot), QStringLiteral("arrayCorner_%1_1").arg(m_nShot),
                   QStringLiteral("arrayCorner_%1_4").arg(m_nShot)});
        QCOMPARE(send(*m_pServer, plc::s_nCmdPickNext, 1).nResult, -8);
        QCOMPARE(send(*m_pServer, plc::s_nCmdPickFail, 1, 1).nResult, -8);
        QCOMPARE(send(*m_pServer, plc::s_nCmdCorner, 1, 2, cornerAxis(2)).nResult, -2);  // 20261126 ZJH 先拍角 2
        QCOMPARE(send(*m_pServer, plc::s_nCmdCorner, 1, 5, cornerAxis(1)).nResult, -2);  // 20261126 ZJH 没有角 5
        QCOMPARE(send(*m_pServer, plc::s_nCmdCorner, 9, 1, cornerAxis(1)).nResult, -2);  // 20261126 ZJH 没有拍照号 9
        // 20261126 ZJH 片号写在序列号区
        const QList<quint16> listSerial = plc::encodeAsciiWords(QStringLiteral("LOT-001"), plc::s_nSerialWords);
        for (int i = 0; i < listSerial.size(); ++i) {
            m_pServer->setWord(s_nBase + plc::s_nSerial + i, listSerial[i]);
        }
        double dMaxErr = 0;
        for (int nCorner = 1; nCorner <= 4; ++nCorner) {
            const Reply reply = send(*m_pServer, plc::s_nCmdCorner, 1, nCorner, cornerAxis(nCorner));
            QCOMPARE(reply.nResult, 1);
            const double dErr = dist(reply.point(), cornerTruth(nCorner));
            dMaxErr = std::max(dMaxErr, dErr);
            QVERIFY2(dErr < 0.05, qPrintable(QStringLiteral("角 %1 差 %2 mm").arg(nCorner).arg(dErr)));
            QCOMPARE(m_pCtrl->filmState(m_nShot).wafer.ready(), nCorner == 4);
        }
        qInfo().noquote() << QStringLiteral("四个角的吸嘴轴位和真值最多差 %1 mm").arg(dMaxErr, 0, 'f', 4);
        const AppController::FilmState state = m_pCtrl->filmState(m_nShot);
        QCOMPARE(state.wafer.id(), QStringLiteral("LOT-001"));
        QCOMPARE(state.wafer.dice().size(), 200);
        QCOMPARE(state.mapCorners.size(), 4);
        QVERIFY(!state.mapCorners.value(3).frame.isNull());
        QVERIFY(state.wafer.solve().dCorner4Diff >= 0 && state.wafer.solve().dCorner4Diff < 0.05);
        // 20261126 ZJH 推出的 200 颗坐标和真值差 < 0.05 mm（docs/09 第 10 节验收 2）
        for (const bluefilm::Die& die : state.wafer.dice()) {
            QVERIFY(dist(die.ptAxis, filmSimDie(m_spec, die.nRow, die.nCol)) < 0.05);
        }
        // 20261126 ZJH 阵列定好了：再拍角 3 不认（要重拍从角 1 起）；落盘文件写了
        QCOMPARE(send(*m_pServer, plc::s_nCmdCorner, 1, 3, cornerAxis(3)).nResult, -2);
        QCOMPARE(filesUnder(m_tmp.filePath("data/wafers/state"), QStringLiteral(".jrn")).size(), 1);
        // 20261126 ZJH 阵列的拍不进 OK / NG 统计、不报连续 NG
        QTRY_VERIFY_WITH_TIMEOUT(m_pCtrl->lastOutput(m_nShot), 3000);
        QCOMPARE(m_pCtrl->stat(m_nShot).nOk + m_pCtrl->stat(m_nShot).nNg, 0);
        QCOMPARE(countAlarms(*m_pCtrl, QStringLiteral("连续")), 0);
        // 20261126 ZJH 生产画面：阵列图画出来了，一行汇总
        QCoreApplication::processEvents();
        QTRY_VERIFY_WITH_TIMEOUT(
            find<QLabel>(QStringLiteral("arrayInfo_%1").arg(m_nShot))->text().contains(QStringLiteral("LOT-001")),
            3000);
        QVERIFY2(find<QLabel>(QStringLiteral("arrayInfo_%1").arg(m_nShot))->text().contains(QStringLiteral("10 × 20")),
                 qPrintable(find<QLabel>(QStringLiteral("arrayInfo_%1").arg(m_nShot))->text()));
        QVERIFY(find<ImageCanvas>(QStringLiteral("arrayCorner_%1_2").arg(m_nShot))->hasImage());
        snap("ready");
    }

    // 20261126 ZJH 取料：200 颗按蛇形顺序取完回 3；隐式确认；取失败只认最近给出的；回复区是晶粒号、X、Y、剩几颗；结果文件
    void picking() {
        double dMaxErr = 0;
        for (int nNo = 1; nNo <= 200; ++nNo) {
            const Reply reply = send(*m_pServer, plc::s_nCmdPickNext, 1);
            QCOMPARE(reply.nResult, 1);
            QCOMPARE(reply.listData[0], nNo);
            QCOMPARE(reply.listData[3], 200 - nNo);
            // 20261126 ZJH 真值：先行后列、蛇形，从角 1 起
            const int nRow = (nNo - 1) / m_spec.nCols + 1;
            const int nK = (nNo - 1) % m_spec.nCols + 1;
            const int nCol = nRow % 2 == 1 ? nK : m_spec.nCols - nK + 1;
            const QPointF ptGiven(reply.listData[1] / 1000.0, reply.listData[2] / 1000.0);
            const double dErr = dist(ptGiven, filmSimDie(m_spec, nRow, nCol));
            dMaxErr = std::max(dMaxErr, dErr);
            QVERIFY2(dErr < 0.05, qPrintable(QStringLiteral("第 %1 颗差 %2 mm").arg(nNo).arg(dErr)));
            if (nNo == 5) {
                QCOMPARE(send(*m_pServer, plc::s_nCmdPickFail, 1, 3).nResult, -2);  // 20261126 ZJH 第 3 颗早就确认了
                QCOMPARE(send(*m_pServer, plc::s_nCmdPickFail, 1, 5).nResult, 1);
                QCOMPARE(send(*m_pServer, plc::s_nCmdPickFail, 1, 5).nResult, -2);  // 20261126 ZJH 已经记过了
            }
        }
        qInfo().noquote() << QStringLiteral("200 颗的吸嘴轴位和真值最多差 %1 mm").arg(dMaxErr, 0, 'f', 4);
        // 20261126 ZJH 取完了：回 3，回复区清 0；再问还是 3
        Reply reply = send(*m_pServer, plc::s_nCmdPickNext, 1);
        QCOMPARE(reply.nResult, 3);
        QCOMPARE(reply.listData, (QList<qint32>{0, 0, 0, 0}));
        QCOMPARE(send(*m_pServer, plc::s_nCmdPickNext, 1).nResult, 3);
        const bluefilm::Wafer::Counts counts = m_pCtrl->filmState(m_nShot).wafer.counts();
        QCOMPARE(counts.nPicked, 199);
        QCOMPARE(counts.nFailed, 1);
        QCOMPARE(counts.nPending + counts.nGiven + counts.nUnsure, 0);
        // 20261126 ZJH 结果文件：<数据根>/wafers/<日期>/<片号>.csv，带 BOM，有四个角、表头、汇总
        const QStringList listCsv = filesUnder(m_tmp.filePath("data/wafers"), QStringLiteral("LOT-001.csv"));
        QCOMPARE(listCsv.size(), 1);
        QFile file(listCsv.first());
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray baCsv = file.readAll();
        QVERIFY(baCsv.startsWith("\xEF\xBB\xBF"));
        const QString strCsv = QString::fromUtf8(baCsv);
        QVERIFY(strCsv.contains(QStringLiteral("# 角4实测,")));
        QVERIFY(strCsv.contains(QStringLiteral("片号,时间,晶粒号,行,列,X,Y,取料状态,取的时间")));
        QVERIFY2(strCsv.contains(QStringLiteral("汇总,共 200 颗,已取 199,取失败 1,不确定 0,没取 0")),
                 qPrintable(strCsv.right(200)));
        // 20261126 ZJH 生产画面：汇总那一行、点一格看那一颗
        QCoreApplication::processEvents();
        auto* pInfo = find<QLabel>(QStringLiteral("arrayInfo_%1").arg(m_nShot));
        QTRY_VERIFY_WITH_TIMEOUT(pInfo->text().contains(QStringLiteral("已取 199")), 3000);
        QVERIFY2(pInfo->text().contains(QStringLiteral("取失败 1")) && pInfo->text().contains(QStringLiteral("剩 0")),
                 qPrintable(pInfo->text()));
        auto* pMap = find<ArrayMapWidget>(QStringLiteral("arrayMap_%1").arg(m_nShot));
        QVERIFY(pMap);
        QTest::mouseClick(pMap, Qt::LeftButton, Qt::NoModifier, pMap->dieCenterWidget(5).toPoint());
        const QString strDetail = find<QLabel>(QStringLiteral("arrayDetail_%1").arg(m_nShot))->text();
        QVERIFY2(strDetail.contains(QStringLiteral("第 5 颗")) &&
                     strDetail.contains(QStringLiteral("第 1 行第 5 列")) &&
                     strDetail.contains(QStringLiteral("取失败")),
                 qPrintable(strDetail));
        snap("done");
    }

    // 20261126 ZJH 角上那颗贴着视野边：−6；阵列不规则：角 4 核对回 −7、这片不给取；行数填错：−7
    void rejects() {
        QString strErr;
        // 20261126 ZJH 角 1 那颗离图的左边只有 0.5 mm（不到一个列距）
        Reply reply = send(*m_pServer, plc::s_nCmdCorner, 1, 1, cornerTruth(1) + QPointF(4.5, -1.5));
        QCOMPARE(reply.nResult, -6);
        QTRY_VERIFY_WITH_TIMEOUT(countAlarms(*m_pCtrl, QStringLiteral("贴着视野边")) >= 1, 3000);
        QCOMPARE(send(*m_pServer, plc::s_nCmdPickNext, 1).nResult, -8);  // 20261126 ZJH 新的一片开始了，阵列还没定
        // 20261126 ZJH 空图（相机走到没有晶粒的地方）：−6
        QCOMPARE(send(*m_pServer, plc::s_nCmdCorner, 1, 1, QPointF(100, 100)).nResult, -6);
        // 20261126 ZJH 阵列拉得不规则：第 4 个角沿对角线多出 0.6 mm（容差 0.25）
        FilmSimSpec specBad = m_spec;
        specBad.dIrregularMm = 0.6;
        setFilmSimSpec(specBad);
        QCOMPARE(shootCorners({1, 2, 3}), 1);
        reply = send(*m_pServer, plc::s_nCmdCorner, 1, 4, cornerAxis(4));
        QCOMPARE(reply.nResult, -7);
        QTRY_VERIFY_WITH_TIMEOUT(countAlarms(*m_pCtrl, QStringLiteral("角 4 差")) >= 1, 3000);
        QCOMPARE(send(*m_pServer, plc::s_nCmdPickNext, 1).nResult, -8);
        QVERIFY(!m_pCtrl->filmState(m_nShot).wafer.ready());
        setFilmSimSpec(m_spec);
        // 20261126 ZJH 行数填成 9（实际 10 行）：拍完角回 −7，说行
        m_pCtrl->stop();
        ArrayRecipe recipe = m_pCtrl->arrayRecipe(m_nShot);
        recipe.nRows = 9;
        m_pCtrl->setView(AppController::View::Shot);
        m_pCtrl->selectShot(m_nShot);
        QVERIFY2(m_pCtrl->setArrayRecipe(recipe, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        QCOMPARE(shootCorners({1, 2, 3, 4}), -7);
        QTRY_VERIFY_WITH_TIMEOUT(countAlarms(*m_pCtrl, QStringLiteral("有 10 行")) >= 1, 3000);
        // 20261126 ZJH 列数填成 21（实际 20 列，列距只差 5%）：按图里量的间距数得出来
        m_pCtrl->stop();
        recipe.nRows = 10;
        recipe.nCols = 21;
        QVERIFY2(m_pCtrl->setArrayRecipe(recipe, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        QCOMPARE(shootCorners({1, 2, 3, 4}), -7);
        QTRY_VERIFY_WITH_TIMEOUT(countAlarms(*m_pCtrl, QStringLiteral("21 列")) >= 1, 3000);
        m_pCtrl->stop();
        recipe.nCols = 20;
        QVERIFY2(m_pCtrl->setArrayRecipe(recipe, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
    }

    // 20261126 ZJH 关软件重开接着取：最后给出没确认的那颗记“不确定”、不再给、报警一次；标定中途来拍角，标定作废
    void resume() {
        QString strErr;
        QCOMPARE(shootCorners({1, 2, 3, 4}, QStringLiteral("LOT-002")), 1);
        for (int nNo = 1; nNo <= 3; ++nNo) {
            QCOMPARE(send(*m_pServer, plc::s_nCmdPickNext, 1).listData.value(0), nNo);
        }
        const QString strDir = m_pCtrl->currentProjectDir();
        // 20261126 ZJH 关软件（第 3 颗给出去了还没确认）
        m_pWindow.reset();
        m_pCtrl.reset();
        m_pCtrl = std::make_unique<AppController>(m_tmp.filePath("data"), nullptr, true);
        m_pWindow = std::make_unique<MainWindow>(*m_pCtrl);
        m_pWindow->resize(1440, 860);
        m_pWindow->show();
        QVERIFY2(m_pCtrl->openProject(strDir, strErr), qPrintable(strErr));
        QTRY_COMPARE_WITH_TIMEOUT(m_pCtrl->plcState(), AppController::PlcState::Connected, 5000);
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        // 20261126 ZJH 接上了：第 1、2 颗已取，第 3 颗不确定，报警一次
        bluefilm::Wafer wafer = m_pCtrl->filmState(m_nShot).wafer;
        QVERIFY(wafer.ready());
        QCOMPARE(wafer.id(), QStringLiteral("LOT-002"));
        QCOMPARE(wafer.dice()[0].eState, bluefilm::DieState::Picked);
        QCOMPARE(wafer.dice()[1].eState, bluefilm::DieState::Picked);
        QCOMPARE(wafer.dice()[2].eState, bluefilm::DieState::Unsure);
        QCOMPARE(countAlarms(*m_pCtrl, QStringLiteral("不确定")), 1);
        // 20261126 ZJH 接着取：给第 4 颗，剩 196；第 3 颗不能再报失败
        Reply reply = send(*m_pServer, plc::s_nCmdPickNext, 1);
        QCOMPARE(reply.nResult, 1);
        QCOMPARE(reply.listData[0], 4);
        QCOMPARE(reply.listData[3], 196);
        QCOMPARE(send(*m_pServer, plc::s_nCmdPickFail, 1, 3).nResult, -2);
        // 20261126 ZJH 停止再开始（软件没关）：照内存里的接着取，第 4 颗不记不确定
        m_pCtrl->stop();
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        QCOMPARE(m_pCtrl->filmState(m_nShot).wafer.dice()[3].eState, bluefilm::DieState::Given);
        QCOMPARE(send(*m_pServer, plc::s_nCmdPickNext, 1).listData.value(0), 5);
        QCOMPARE(countAlarms(*m_pCtrl, QStringLiteral("不确定")), 1);
        // 20261126 ZJH 生产中标定：这片作废（写结果文件）；标定走到一半来了拍角：标定作废，拍角照做
        const CameraCalib calibBefore = camera().calib;
        reply = send(*m_pServer, plc::s_nCmdCalibStart, 1, 0, m_spec.ptMark);
        QCOMPARE(reply.nResult, 101);
        QVERIFY(!m_pCtrl->filmState(m_nShot).wafer.started());
        QCOMPARE(filesUnder(m_tmp.filePath("data/wafers"), QStringLiteral("LOT-002.csv")).size(), 1);
        QCOMPARE(send(*m_pServer, plc::s_nCmdPickNext, 1).nResult, -8);
        QCOMPARE(send(*m_pServer, plc::s_nCmdCalibStep, 1, 0, reply.point()).nResult, 101);
        QCOMPARE(send(*m_pServer, plc::s_nCmdCorner, 1, 1, cornerAxis(1)).nResult, 1);
        QTRY_VERIFY_WITH_TIMEOUT(countAlarms(*m_pCtrl, QStringLiteral("标定作废")) >= 1, 3000);
        QCOMPARE(send(*m_pServer, plc::s_nCmdCalibStep, 1, 0, m_spec.ptMark).nResult, -2);
        QCOMPARE(camera().calib, calibBefore);
        // 20261126 ZJH 生产中走完一遍标定：存进方案，接着拍角用新标定
        QCOMPARE(runCalib(), 1);
        QVERIFY(camera().calib.isValid());
        QVERIFY(camera().calib.strTime >= calibBefore.strTime);
        QCOMPARE(shootCorners({1, 2, 3, 4}), 1);
        QCOMPARE(send(*m_pServer, plc::s_nCmdPickNext, 1).listData.value(0), 1);
        // 20261126 ZJH 换品种：清掉这一片
        m_pCtrl->stop();
        QVERIFY2(m_pCtrl->newRecipe("品种2", true, strErr), qPrintable(strErr));
        QVERIFY(!m_pCtrl->filmState(m_nShot).wafer.started());
        QVERIFY(m_pCtrl->arrayRecipe(m_nShot).isSet());  // 20261126 ZJH 照抄的品种带着阵列尺寸
    }

    // 20261126 ZJH 评审发现的：片没取完时改了吸嘴偏移、重新标定过，剩下的颗不能再按旧坐标给（硬规则 9）。
    // 软件没关（片在内存里）和关了重开（片在落盘文件里）两种都要拦住、报警、要求重新拍角
    void stale() {
        QString strErr;
        const QString strStateDir = m_tmp.filePath("data/wafers/state");
        const auto setNozzle = [&](double dX) {
            const Camera cam = camera();
            QVERIFY2(m_pCtrl->setCameraFilm(m_nCamera, dX, cam.dNozzleY, cam.dCalibStepMm, cam.dCalibTolMm,
                                            cam.dCalibMaxResPx, strErr),
                     qPrintable(strErr));
        };
        const double dNozzleX = camera().dNozzleX;
        // 20261126 ZJH 关软件重开（片只在落盘文件里）
        const auto reopen = [&] {
            const QString strDir = m_pCtrl->currentProjectDir();
            m_pWindow.reset();
            m_pCtrl.reset();
            m_pCtrl = std::make_unique<AppController>(m_tmp.filePath("data"), nullptr, true);
            m_pWindow = std::make_unique<MainWindow>(*m_pCtrl);
            m_pWindow->resize(1440, 860);
            m_pWindow->show();
            QVERIFY2(m_pCtrl->openProject(strDir, strErr), qPrintable(strErr));
            QTRY_COMPARE_WITH_TIMEOUT(m_pCtrl->plcState(), AppController::PlcState::Connected, 5000);
        };
        // 20261126 ZJH 上一条用例换到了品种 2（模板是品种 1 上训的）：换回去
        QVERIFY2(m_pCtrl->switchRecipe(1, strErr), qPrintable(strErr));
        // ---- 1. 软件没关：停下来改吸嘴偏移，再开始
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        QCOMPARE(shootCorners({1, 2, 3, 4}, QStringLiteral("LOT-101")), 1);
        QCOMPARE(send(*m_pServer, plc::s_nCmdPickNext, 1).listData.value(0), 1);
        QCOMPARE(send(*m_pServer, plc::s_nCmdPickNext, 1).listData.value(0), 2);
        m_pCtrl->stop();
        setNozzle(dNozzleX + 0.1);
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        QVERIFY(!m_pCtrl->filmState(m_nShot).wafer.started());
        QCOMPARE(countAlarms(*m_pCtrl, QStringLiteral("LOT-101 还没取完，可吸嘴偏移改过了")), 1);
        // 20261126 ZJH 不给取，回复区不留上一颗的坐标；结果文件写了，落盘文件删了
        Reply reply = send(*m_pServer, plc::s_nCmdPickNext, 1);
        QCOMPARE(reply.nResult, -8);
        QCOMPARE(reply.listData, (QList<qint32>{0, 0, 0, 0}));
        QCOMPARE(filesUnder(m_tmp.filePath("data/wafers"), QStringLiteral("LOT-101.csv")).size(), 1);
        QCOMPARE(filesUnder(strStateDir, QStringLiteral(".jrn")).size(), 0);
        // 20261126 ZJH 没改东西的停止再开始不受影响（resume 里验过），这里只再确认改回去以后新的一片照常
        m_pCtrl->stop();
        setNozzle(dNozzleX);
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        // ---- 2. 关了重开：还在调机时 PLC 触发了标定，再开始生产
        QCOMPARE(shootCorners({1, 2, 3, 4}, QStringLiteral("LOT-102")), 1);
        QCOMPARE(send(*m_pServer, plc::s_nCmdPickNext, 1).listData.value(0), 1);
        QCOMPARE(filesUnder(strStateDir, QStringLiteral(".jrn")).size(), 1);
        reopen();
        if (QTest::currentTestFailed()) {
            return;
        }
        // 20261126 ZJH 只发一条标定开始（没走完）：这片照样作废，落盘文件当场删掉
        reply = send(*m_pServer, plc::s_nCmdCalibStart, 1, 0, m_spec.ptMark);
        QCOMPARE(reply.nResult, 101);
        QCOMPARE(filesUnder(strStateDir, QStringLiteral(".jrn")).size(), 0);
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        QVERIFY(!m_pCtrl->filmState(m_nShot).wafer.started());
        QCOMPARE(send(*m_pServer, plc::s_nCmdPickNext, 1).nResult, -8);
        // ---- 3. 关了重开：还在调机时改了吸嘴偏移，再开始生产
        QCOMPARE(shootCorners({1, 2, 3, 4}, QStringLiteral("LOT-103")), 1);
        QCOMPARE(send(*m_pServer, plc::s_nCmdPickNext, 1).listData.value(0), 1);
        reopen();
        if (QTest::currentTestFailed()) {
            return;
        }
        setNozzle(dNozzleX + 0.1);
        const int nUnsureAlarms = countAlarms(*m_pCtrl, QStringLiteral("不确定"));
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        QVERIFY(!m_pCtrl->filmState(m_nShot).wafer.started());
        QCOMPARE(countAlarms(*m_pCtrl, QStringLiteral("LOT-103（还剩 199 颗）不接着取：吸嘴偏移改过了")), 1);
        QCOMPARE(countAlarms(*m_pCtrl, QStringLiteral("不确定")), nUnsureAlarms);
        QCOMPARE(filesUnder(strStateDir, QStringLiteral(".jrn")).size(), 0);
        QCOMPARE(send(*m_pServer, plc::s_nCmdPickNext, 1).nResult, -8);
        // ---- 4. 失败的回复不留上一条的数：先拍成一个角（回复区有坐标），再拍一个贴边的角
        QCOMPARE(send(*m_pServer, plc::s_nCmdCorner, 1, 1, cornerAxis(1)).nResult, 1);
        reply = send(*m_pServer, plc::s_nCmdCorner, 1, 2, cornerTruth(2) + QPointF(-4.5, -1.5));
        QCOMPARE(reply.nResult, -6);
        QCOMPARE(reply.listData, (QList<qint32>{0, 0, 0, 0}));
        m_pCtrl->stop();
        setNozzle(dNozzleX);
    }

    void cleanupTestCase() {
        m_pWindow.reset();
        m_pCtrl.reset();
        m_pServer.reset();
        setFilmSimSpec(FilmSimSpec{});
    }
};

QTEST_MAIN(TstUiP5)
#include "tst_ui_p5.moc"
