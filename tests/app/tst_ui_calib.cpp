// 20261126 ZJH 标定页的标定板手动标定（用户 2026-11-26 定：标定单独一页；除了 PLC 九点，还要棋盘格、圆点手动标定，
// 只出 X、Y 像素当量和每点残差）。相机读一张画出来的标定板（比例已知），在页面上选方式、填间距、〔抓一帧〕、〔标定〕：
// 像素当量和真值比、填进相机、能撤销；结果和各点残差显示出来；板不对说原因、不动原来的；清掉；关软件重开还在。
// PLC 九点标定那一半（Mark 模板、走九个点）在 tst_ui_p5 里。
#include <QtTest>

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QTableWidget>

#include "AppController.h"
#include "ImageCanvas.h"
#include "MainWindow.h"
#include "Theme.h"
#include "gw/tools/Builtin.h"

#ifdef GW_HAVE_HALCON
#include <halconcpp/HalconCpp.h>
#endif

using namespace gw;

namespace {

// 20261126 ZJH 棋盘格：10 × 8 格、一格 50 像素、歪 3°
QImage chessImage() {
    QImage img(800, 600, QImage::Format_Grayscale8);
    img.fill(235);
    QPainter painter(&img);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(400, 300);
    painter.rotate(3.0);
    painter.translate(-250, -200);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(25, 25, 25));
    for (int nRow = 0; nRow < 8; ++nRow) {
        for (int nCol = 0; nCol < 10; ++nCol) {
            if ((nRow + nCol) % 2 == 0) {
                painter.drawRect(QRectF(nCol * 50.0, nRow * 50.0, 50.0, 50.0));
            }
        }
    }
    return img;
}

// 20261126 ZJH 圆点板：9 × 7 个点、圆心距 60 像素、歪 −4°
QImage dotsImage() {
    QImage img(800, 600, QImage::Format_Grayscale8);
    img.fill(230);
    QPainter painter(&img);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(400, 300);
    painter.rotate(-4.0);
    painter.translate(-240, -180);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(30, 30, 30));
    for (int nRow = 0; nRow < 7; ++nRow) {
        for (int nCol = 0; nCol < 9; ++nCol) {
            painter.drawEllipse(QPointF(nCol * 60.0, nRow * 60.0), 17, 17);
        }
    }
    return img;
}

}  // namespace

class TstUiCalib : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_tmp;
    std::unique_ptr<AppController> m_pCtrl;
    std::unique_ptr<MainWindow> m_pWindow;
    int m_nCamera = 0;  // 20261126 ZJH 相机 id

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

    void click(const QString& strButton) {
        auto* pButton = find<QPushButton>(strButton);
        QVERIFY2(pButton, qPrintable(strButton));
        QTest::mouseClick(pButton, Qt::LeftButton);
        QCoreApplication::processEvents();
    }

    const Camera& camera() const { return *findCamera(m_pCtrl->doc()->project, m_nCamera); }

    // 20261126 ZJH 设了 GW_UI_SHOTS=<目录> 时截一张主窗口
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
        QCoreApplication::processEvents();
        m_pWindow->grab().save(QStringLiteral("%1/calib_%2.png").arg(strDir, strWhat));
    }

private Q_SLOTS:
    void initTestCase() {
        QString strWhy;
        if (!halconRuntimeOk(strWhy)) {
            QSKIP("本机没有 HALCON");
        }
        QVERIFY(m_tmp.isValid());
        applyTheme(*qApp);
        QVERIFY(chessImage().save(m_tmp.filePath("chess.png")));
        QVERIFY(dotsImage().save(m_tmp.filePath("dots.png")));
        m_pCtrl = std::make_unique<AppController>(m_tmp.filePath("data"), nullptr, true);
        m_pWindow = std::make_unique<MainWindow>(*m_pCtrl);
        m_pWindow->resize(1440, 860);
        m_pWindow->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_pWindow.get()));
        QString strErr;
        QVERIFY2(m_pCtrl->newProject("标定线", "品种1", {{"工位1", 1}}, strErr), qPrintable(strErr));
        m_nCamera = m_pCtrl->doc()->project.listCameras.first().nId;
        QVERIFY2(m_pCtrl->setCameraSource(m_nCamera, m_tmp.filePath("chess.png"), strErr), qPrintable(strErr));
    }

    // 20261126 ZJH 棋盘格：一格 2 mm、画的是一格 50 像素 → 每像素 0.04 mm
    void chess() {
        QString strErr;
        click("btnCalib");
        QCOMPARE(m_pCtrl->view(), AppController::View::Calib);
        QVERIFY(find("calibPage")->isVisible());
        QVERIFY(find("calibNineBox")->isVisible());  // 20261126 ZJH 缺省方式是 PLC 九点
        choose("calibMethod", QStringLiteral("chess"));
        QCOMPARE(camera().strCalibMethod, QStringLiteral("chess"));
        QVERIFY(!find("calibNineBox")->isVisible());
        QVERIFY(find("calibBoardBox")->isVisible());
        for (const char* pName :
             {"calibCamera", "calibMethod", "btnCalibGrab", "calibCanvas", "calibScale", "boardPitch", "btnBoardCalib",
              "boardState", "boardTable", "btnClearBoard", "boardHow"}) {
            QVERIFY2(find(pName) && !find(pName)->toolTip().trimmed().isEmpty(), pName);
        }
        QVERIFY2(find<QLabel>("calibScale")->text().contains(QStringLiteral("还没有像素当量")),
                 qPrintable(find<QLabel>("calibScale")->text()));
        // 20261126 ZJH 没图、没填间距：〔标定〕点不了；直接调也说原因
        QVERIFY(!find<QPushButton>("btnBoardCalib")->isEnabled());
        QVERIFY(!m_pCtrl->runBoardCalib(strErr));
        QVERIFY2(strErr.contains(QStringLiteral("一格的边长")), qPrintable(strErr));
        find<QDoubleSpinBox>("boardPitch")->setValue(2.0);
        QCOMPARE(camera().dBoardPitchMm, 2.0);
        QVERIFY(!m_pCtrl->runBoardCalib(strErr));
        QVERIFY2(strErr.contains(QStringLiteral("还没有图")), qPrintable(strErr));
        click("btnCalibGrab");
        QVERIFY(find<ImageCanvas>("calibCanvas")->hasImage());
        // 20261126 ZJH 标定板方式下图上没有 Mark 的训练框
        QCOMPARE(find<ImageCanvas>("calibCanvas")->editShape().eKind, EditShape::Kind::None);
        QVERIFY(find<QPushButton>("btnBoardCalib")->isEnabled());
        const int nUndo = m_pCtrl->session().undoCount();
        click("btnBoardCalib");
        const BoardCalib board = camera().board;
        QVERIFY(board.isValid());
        QCOMPARE(m_pCtrl->session().undoCount(), nUndo + 1);
        QCOMPARE(board.strKind, QStringLiteral("chess"));
        QCOMPARE(board.nCols, 9);
        QCOMPARE(board.nRows, 7);
        QCOMPARE(board.nPoints, 63);
        QVERIFY(std::abs(board.dMmPerPxX - 0.04) < 0.04 * 0.002 && std::abs(board.dMmPerPxY - 0.04) < 0.04 * 0.002);
        QVERIFY(board.dRmsPx < 0.2);
        // 20261126 ZJH 相机的像素当量跟着改了
        QCOMPARE(camera().dMmPerPxX, board.dMmPerPxX);
        QCOMPARE(camera().dMmPerPxY, board.dMmPerPxY);
        // 20261126 ZJH 页面上：结果一句话、各点残差的表、图上每个点一个十字、现在按什么换算
        QVERIFY2(find<QLabel>("boardState")->text().contains(QStringLiteral("已做标定板标定（棋盘格")) &&
                     find<QLabel>("boardState")->text().contains(QStringLiteral("63 个点")),
                 qPrintable(find<QLabel>("boardState")->text()));
        QCOMPARE(find<QTableWidget>("boardTable")->rowCount(), 63);
        QCOMPARE(m_pCtrl->calibView(m_nCamera).listGraphics.size(), 63);
        QVERIFY2(find<QLabel>("calibImageNote")->text().contains(QStringLiteral("9 列 × 7 行")),
                 qPrintable(find<QLabel>("calibImageNote")->text()));
        QVERIFY2(find<QLabel>("calibScale")->text().contains(QStringLiteral("标定板标的")),
                 qPrintable(find<QLabel>("calibScale")->text()));
        snap("chess");
        // 20261126 ZJH 撤销：标定和像素当量都回去，页面上的点表、图上的十字、那句话也跟着没了（评审发现原来还留着）；重做回来
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        QVERIFY(!camera().board.isValid());
        QCOMPARE(camera().dMmPerPxX, 0.0);
        QVERIFY2(find<QLabel>("boardState")->text().contains(QStringLiteral("还没做")),
                 qPrintable(find<QLabel>("boardState")->text()));
        QCOMPARE(find<QTableWidget>("boardTable")->rowCount(), 0);
        QVERIFY(m_pCtrl->boardPoints(m_nCamera).isEmpty());
        QVERIFY(!find<QLabel>("calibImageNote")->isVisible());
        QVERIFY(m_pCtrl->redo());
        QCoreApplication::processEvents();
        QCOMPARE(camera().board, board);
        QCOMPARE(find<QTableWidget>("boardTable")->rowCount(), 63);
        // 20261126 ZJH 标定页上的这些操作不重开相机（评审发现：原来拖一下框、标一次就把所有相机关开一遍）：
        // 模拟相机重开以后帧序号从头数，这里看它接着往上数
        click("btnCalibGrab");
        const quint64 nSeqBefore = m_pCtrl->calibView(m_nCamera).frame.nSeq;
        find<QDoubleSpinBox>("boardPitch")->setValue(2.5);
        find<QDoubleSpinBox>("boardPitch")->setValue(2.0);
        click("btnBoardCalib");
        click("btnCalibGrab");
        QCOMPARE(m_pCtrl->calibView(m_nCamera).frame.nSeq, nSeqBefore + 1);
        // 20261126 ZJH 撤销、重做这些操作也不重开相机（撤销的不是取图的设置）
        click("btnBoardCalib");
        QVERIFY(m_pCtrl->undo());
        QVERIFY(m_pCtrl->redo());
        click("btnCalibGrab");
        QCOMPARE(m_pCtrl->calibView(m_nCamera).frame.nSeq, nSeqBefore + 2);
        click("btnBoardCalib");
        // 20261126 ZJH 标出来的像素当量马上用上：这个拍照位只用这一台相机，拍照位设置里写按相机的换算、品种那两格标灰
        m_pCtrl->setView(AppController::View::Shot);
        QCoreApplication::processEvents();
        QVERIFY2(find<QLabel>("calibHint")->text().contains(QStringLiteral("按相机的换算")),
                 qPrintable(find<QLabel>("calibHint")->text()));
        QVERIFY(!find("calibX")->isEnabled());
        // 20261126 ZJH 到图像源面板改一下取图超时：像素当量那两格只显示 6 位小数，不能把标出来的数截短
        const double dExact = camera().dMmPerPxX;
        m_pCtrl->selectTool(m_pCtrl->currentShot()->listTools.first().nId);
        m_pCtrl->setView(AppController::View::Tool);
        QCoreApplication::processEvents();
        find<QSpinBox>("cameraGrabTimeout")->setValue(camera().nGrabTimeoutMs + 100);
        QCoreApplication::processEvents();
        QCOMPARE(camera().dMmPerPxX, dExact);
        QCOMPARE(camera().board.dMmPerPxX, dExact);
        m_pCtrl->setView(AppController::View::Calib);
        QCoreApplication::processEvents();
    }

    // 20261126 ZJH 圆点：圆心距 3 mm、画的是 60 像素 → 每像素 0.05 mm；方式选错（圆点板当棋盘格标）说原因、不动原来的
    void dots() {
        QString strErr;
        QVERIFY2(m_pCtrl->setCameraSource(m_nCamera, m_tmp.filePath("dots.png"), strErr), qPrintable(strErr));
        const BoardCalib boardChess = camera().board;
        click("btnCalibGrab");
        // 20261126 ZJH 还是棋盘格方式：圆点板上找不出棋盘格的角点，标不了；原来的结果不动
        QVERIFY(!m_pCtrl->runBoardCalib(strErr));
        QVERIFY(!strErr.isEmpty());
        QCOMPARE(camera().board, boardChess);
        QTRY_VERIFY_WITH_TIMEOUT(!find<QLabel>("calibImageNote")->text().isEmpty(), 3000);
        choose("calibMethod", QStringLiteral("dots"));
        find<QDoubleSpinBox>("boardPitch")->setValue(3.0);
        QVERIFY2(find<QDoubleSpinBox>("boardPitch")->prefix().contains(QStringLiteral("圆心距")),
                 qPrintable(find<QDoubleSpinBox>("boardPitch")->prefix()));
        click("btnBoardCalib");
        const BoardCalib board = camera().board;
        QCOMPARE(board.strKind, QStringLiteral("dots"));
        QCOMPARE(board.nPoints, 63);
        QVERIFY(std::abs(board.dMmPerPxX - 0.05) < 0.05 * 0.002 && std::abs(board.dMmPerPxY - 0.05) < 0.05 * 0.002);
        QCOMPARE(camera().dMmPerPxX, board.dMmPerPxX);
        QVERIFY2(find<QLabel>("boardState")->text().contains(QStringLiteral("圆点")),
                 qPrintable(find<QLabel>("boardState")->text()));
        snap("dots");
    }

    // 20261126 ZJH 关软件重开：标定方式、间距、结果、像素当量都还在；清掉标定板标定像素当量一起清，能撤销
    void reopenAndClear() {
        QString strErr;
        const Camera cameraBefore = camera();
        const QString strDir = m_pCtrl->currentProjectDir();
        m_pWindow.reset();
        m_pCtrl.reset();
        m_pCtrl = std::make_unique<AppController>(m_tmp.filePath("data"), nullptr, true);
        m_pWindow = std::make_unique<MainWindow>(*m_pCtrl);
        m_pWindow->resize(1440, 860);
        m_pWindow->show();
        QVERIFY2(m_pCtrl->openProject(strDir, strErr), qPrintable(strErr));
        // 20261201 ZJH 开机进生产画面（待确认 R1c），标定页在调机里：先切到调机
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Setup, strErr), qPrintable(strErr));
        QCOMPARE(camera().board, cameraBefore.board);
        QCOMPARE(camera().strCalibMethod, QStringLiteral("dots"));
        QCOMPARE(camera().dBoardPitchMm, 3.0);
        QCOMPARE(camera().dMmPerPxX, cameraBefore.dMmPerPxX);
        click("btnCalib");
        QVERIFY(find("calibBoardBox")->isVisible());
        QVERIFY2(find<QLabel>("boardState")->text().contains(QStringLiteral("已做标定板标定（圆点")),
                 qPrintable(find<QLabel>("boardState")->text()));
        // 20261126 ZJH 关软件重开以后那一次用到的点不在了（只有结果在）：表是空的
        QCOMPARE(find<QTableWidget>("boardTable")->rowCount(), 0);
        QVERIFY(find<QPushButton>("btnClearBoard")->isEnabled());
        click("btnClearBoard");
        QVERIFY(!camera().board.isValid());
        QCOMPARE(camera().dMmPerPxX, 0.0);
        QCOMPARE(camera().dMmPerPxY, 0.0);
        QVERIFY(!find<QPushButton>("btnClearBoard")->isEnabled());
        QVERIFY(m_pCtrl->undo());
        QCOMPARE(camera().board, cameraBefore.board);
        QCOMPARE(camera().dMmPerPxX, cameraBefore.dMmPerPxX);
        // 20261126 ZJH 标完以后手改过像素当量：清掉标定板标定时留着手改的数（评审发现原来一起清掉）
        Camera cfg = camera();
        cfg.dMmPerPxX = 0.06;
        cfg.dMmPerPxY = 0.06;
        QVERIFY2(m_pCtrl->setCameraConfig(m_nCamera, cfg, strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        QVERIFY2(find<QLabel>("calibScale")->text().contains(QStringLiteral("手填的")),
                 qPrintable(find<QLabel>("calibScale")->text()));
        click("btnClearBoard");
        QVERIFY(!camera().board.isValid());
        QCOMPARE(camera().dMmPerPxX, 0.06);
        QVERIFY(m_pCtrl->undo());
        QVERIFY(m_pCtrl->undo());
        QCOMPARE(camera().board, cameraBefore.board);
        QCOMPARE(camera().dMmPerPxX, cameraBefore.dMmPerPxX);
        // 20261126 ZJH 换回 PLC 九点：标定板那一块收起来，九点那一块出来
        choose("calibMethod", QStringLiteral("nine"));
        QVERIFY(find("calibNineBox")->isVisible());
        QVERIFY(!find("calibBoardBox")->isVisible());
    }

    // 20261126 ZJH HALCON 标定板（用户：“按照 halcon 支持的去做”）：方式选“HALCON 标定板”，选描述文件，〔抓一帧〕，〔标定〕。
    // 图是用 HALCON 的 sim_caltab 造的六角圆点板（calplate_40mm.cpd），每像素 0.03 mm
    void halconPlate() {
#ifndef GW_HAVE_HALCON
        QSKIP("本机没有 HALCON");
#else
        QString strErr;
        // 20261126 ZJH 造图：焦距 12 mm、像元 4.8 微米，板在 75 mm 远、转 12° → 每像素 0.03 mm
        {
            using namespace HalconCpp;
            HTuple htCam;
            htCam.Append("area_scan_division");
            htCam.Append(0.012);
            htCam.Append(0.0);
            htCam.Append(4.8e-6);
            htCam.Append(4.8e-6);
            htCam.Append(800.0);
            htCam.Append(600.0);
            htCam.Append(1600);
            htCam.Append(1200);
            HTuple htPose;
            CreatePose(0, 0, 0.075, 0, 0, 12.0, "Rp+T", "gba", "point", &htPose);
            HObject hoSim;
            SimCaltab(&hoSim, "calplate_40mm.cpd", htCam, htPose, 128, 60, 230, 1.0);
            WriteImage(hoSim, "png", 0, HTuple(m_tmp.filePath("plate.png").toLocal8Bit().constData()));
        }
        QVERIFY2(m_pCtrl->setCameraSource(m_nCamera, m_tmp.filePath("plate.png"), strErr), qPrintable(strErr));
        const BoardCalib boardBefore = camera().board;
        choose("calibMethod", QStringLiteral("plate"));
        QCOMPARE(camera().strCalibMethod, QStringLiteral("plate"));
        QVERIFY(find("calibBoardBox")->isVisible());
        // 20261126 ZJH 这种板不用填间距（描述文件里有），要选描述文件
        QVERIFY(!find("boardPitch")->isVisible());
        QVERIFY(find("boardPlate")->isVisible());
        QVERIFY(!find("boardPlate")->toolTip().trimmed().isEmpty());
        QVERIFY(find<QComboBox>("boardPlate")->findData(QStringLiteral("calplate_40mm.cpd")) > 0);
        QVERIFY(find<QComboBox>("boardPlate")->findData(QStringLiteral("caltab_30mm.descr")) > 0);
        click("btnCalibGrab");
        // 20261126 ZJH 还没选描述文件：〔标定〕点不了，直接调也说原因
        QVERIFY(!find<QPushButton>("btnBoardCalib")->isEnabled());
        QVERIFY(!m_pCtrl->runBoardCalib(strErr));
        QVERIFY2(strErr.contains(QStringLiteral("描述文件")), qPrintable(strErr));
        // 20261126 ZJH 选错了板（方阵板的描述文件）：找不到，原来的结果不动
        choose("boardPlate", QStringLiteral("caltab_30mm.descr"));
        QCOMPARE(camera().strPlateFile, QStringLiteral("caltab_30mm.descr"));
        QVERIFY(find<QPushButton>("btnBoardCalib")->isEnabled());
        QVERIFY(!m_pCtrl->runBoardCalib(strErr));
        QVERIFY2(strErr.contains(QStringLiteral("没找到标定板")), qPrintable(strErr));
        QCOMPARE(camera().board, boardBefore);
        // 20261126 ZJH 选对了：标出来 0.03 mm/像素，填进相机的像素当量，能撤销
        choose("boardPlate", QStringLiteral("calplate_40mm.cpd"));
        click("btnBoardCalib");
        const BoardCalib board = camera().board;
        QCOMPARE(board.strKind, QStringLiteral("plate"));
        QCOMPARE(board.strPlate, QStringLiteral("calplate_40mm.cpd"));
        QVERIFY2(board.nPoints >= 200, qPrintable(QString::number(board.nPoints)));
        QVERIFY(std::abs(board.dMmPerPxX - 0.03) < 0.03 * 0.003 && std::abs(board.dMmPerPxY - 0.03) < 0.03 * 0.003);
        QCOMPARE(camera().dMmPerPxX, board.dMmPerPxX);
        QVERIFY2(find<QLabel>("boardState")->text().contains(QStringLiteral("HALCON 标定板 calplate_40mm.cpd")),
                 qPrintable(find<QLabel>("boardState")->text()));
        QVERIFY2(find<QLabel>("calibImageNote")->text().contains(QStringLiteral("认出标定板 calplate_40mm.cpd")),
                 qPrintable(find<QLabel>("calibImageNote")->text()));
        QVERIFY(find<QTableWidget>("boardTable")->rowCount() > 0);
        QVERIFY(find<QTableWidget>("boardTable")->item(0, 0)->text().startsWith(QStringLiteral("第 ")));
        QCOMPARE(m_pCtrl->calibView(m_nCamera).listGraphics.size(), board.nPoints);
        snap("plate");
        QVERIFY(m_pCtrl->undo());
        QCOMPARE(camera().board, boardBefore);
        QVERIFY(m_pCtrl->redo());
        QCOMPARE(camera().board, board);
        // 20261126 ZJH 关软件重开：方式、描述文件、结果都还在
        const QString strDir = m_pCtrl->currentProjectDir();
        m_pWindow.reset();
        m_pCtrl.reset();
        m_pCtrl = std::make_unique<AppController>(m_tmp.filePath("data"), nullptr, true);
        m_pWindow = std::make_unique<MainWindow>(*m_pCtrl);
        m_pWindow->resize(1440, 860);
        m_pWindow->show();
        QVERIFY2(m_pCtrl->openProject(strDir, strErr), qPrintable(strErr));
        QCOMPARE(camera().strCalibMethod, QStringLiteral("plate"));
        QCOMPARE(camera().strPlateFile, QStringLiteral("calplate_40mm.cpd"));
        QCOMPARE(camera().board, board);
#endif
    }

    void cleanupTestCase() {
        m_pWindow.reset();
        m_pCtrl.reset();
    }

    // 20261202 ZJH 相机映射（docs/17 第 2.5 节；用户 2026-12-02：抓目标的相机下面的机构动不了，从拍对象的相机映射过去）：
    // 标定页上选第二台相机，选来源相机、标定板，点〔两台各抓一帧，算映射〕；存进方案、能撤销、能清掉；
    // 第二台相机是从背面看板的（图是镜像的）也认得出
    void cameraMap() {
#ifndef GW_HAVE_HALCON
        QSKIP("本机没有 HALCON");
#else
        QString strErr;
        // 20261202 ZJH 第一台相机（来源）看到的板：halconPlate 那条用例造的 plate.png；
        // 第二台相机从背面看同一块板：换个位置、转个角度，再左右镜像
        {
            using namespace HalconCpp;
            HTuple htCam;
            htCam.Append("area_scan_division");
            htCam.Append(0.012);
            htCam.Append(0.0);
            htCam.Append(4.8e-6);
            htCam.Append(4.8e-6);
            htCam.Append(800.0);
            htCam.Append(600.0);
            htCam.Append(1600);
            htCam.Append(1200);
            HTuple htPose;
            CreatePose(0.002, -0.001, 0.085, 0, 0, -20.0, "Rp+T", "gba", "point", &htPose);
            HObject hoSim, hoMirror;
            SimCaltab(&hoSim, "calplate_40mm.cpd", htCam, htPose, 128, 60, 230, 1.0);
            MirrorImage(hoSim, &hoMirror, "column");
            WriteImage(hoMirror, "png", 0, HTuple(m_tmp.filePath("plate_back.png").toLocal8Bit().constData()));
        }
        // 20261202 ZJH 上一条用例重开过方案，开机进的是生产画面：先切到调机
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Setup, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->setCameraSource(m_nCamera, m_tmp.filePath("plate.png"), strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->addStation(QStringLiteral("工位2"), 0, strErr), qPrintable(strErr));
        QCOMPARE(m_pCtrl->doc()->project.listCameras.size(), 2);
        const int nCamera2 = m_pCtrl->doc()->project.listCameras.last().nId;
        QVERIFY2(m_pCtrl->setCameraSource(nCamera2, m_tmp.filePath("plate_back.png"), strErr), qPrintable(strErr));
        const auto camera2 = [&] { return *findCamera(m_pCtrl->doc()->project, nCamera2); };
        m_pCtrl->setView(AppController::View::Calib);
        QCoreApplication::processEvents();
        QVERIFY(find("calibPage")->isVisible());
        choose("calibCamera", nCamera2);
        QCOMPARE(m_pCtrl->calibCameraId(), nCamera2);
        for (const char* pName :
             {"camMapState", "camMapFrom", "camMapPlate", "camMapRelation", "btnCamMap", "btnClearCamMap"}) {
            QVERIFY2(find(pName) && !find(pName)->toolTip().trimmed().isEmpty(), pName);
        }
        QVERIFY2(find<QLabel>("camMapState")->text().contains(QStringLiteral("没做")),
                 qPrintable(find<QLabel>("camMapState")->text()));
        // 20261202 ZJH 来源相机只有另一台可选；还没选标定板：按钮点不了，直接调也说原因
        QCOMPARE(find<QComboBox>("camMapFrom")->count(), 1);
        QCOMPARE(find<QComboBox>("camMapFrom")->currentData().toInt(), m_nCamera);
        QVERIFY(!find<QPushButton>("btnCamMap")->isEnabled());
        QVERIFY(!find<QPushButton>("btnClearCamMap")->isEnabled());
        QVERIFY(!m_pCtrl->mapCameraFrom(m_nCamera, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("哪种标定片")), qPrintable(strErr));
        QVERIFY(!m_pCtrl->mapCameraFrom(nCamera2, strErr));  // 20261202 ZJH 不能从自己映射
        // 20261202 ZJH 标定片有棋盘格、圆点片和 HALCON 的各种板可选；两台相机的图怎么对应缺省是左右相反（上下对拍）
        QVERIFY(find<QComboBox>("camMapPlate")->findData(QStringLiteral("chess")) > 0);
        QVERIFY(find<QComboBox>("camMapPlate")->findData(QStringLiteral("dots")) > 0);
        QVERIFY(find<QComboBox>("camMapPlate")->findData(QStringLiteral("calplate_40mm.cpd")) > 0);
        QCOMPARE(find<QComboBox>("camMapRelation")->currentData().toString(), QStringLiteral("leftright"));
        choose("camMapRelation", QStringLiteral("updown"));
        QCOMPARE(camera2().strMapRelation, QStringLiteral("updown"));
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        QCOMPARE(find<QComboBox>("camMapRelation")->currentData().toString(), QStringLiteral("leftright"));
        QVERIFY(!m_pCtrl->setCameraMapSetup(nCamera2, QStringLiteral("no_such_plate.cpd"), QStringLiteral("leftright"),
                                            strErr));
        QVERIFY(!m_pCtrl->setCameraMapSetup(nCamera2, QStringLiteral("chess"), QStringLiteral("sideways"), strErr));
        // 20261202 ZJH 选成棋盘格：图里是 HALCON 的圆点板，认不出棋盘格，说清是哪台，方案不动
        choose("camMapPlate", QStringLiteral("chess"));
        QCOMPARE(camera2().strMapBoard, QStringLiteral("chess"));
        QVERIFY(!m_pCtrl->mapCameraFrom(m_nCamera, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("棋盘格")), qPrintable(strErr));
        QVERIFY(!camera2().alignMap.isValid());
        // 20261202 ZJH 选错了板：找不到，说清是哪台，方案不动
        choose("camMapPlate", QStringLiteral("caltab_30mm.descr"));
        QCOMPARE(camera2().strMapBoard, QStringLiteral("caltab_30mm.descr"));
        QCOMPARE(camera2().strPlateFile, QString());  // 20261202 ZJH 和标定板标定选的板是两项，互不影响
        QVERIFY(find<QPushButton>("btnCamMap")->isEnabled());
        QVERIFY(!m_pCtrl->mapCameraFrom(m_nCamera, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("没找到标定板")), qPrintable(strErr));
        QVERIFY(!camera2().alignMap.isValid());
        // 20261202 ZJH 选对了，点按钮：映射存进方案（带镜像），两台相机的图都放到标定页上
        choose("camMapPlate", QStringLiteral("calplate_40mm.cpd"));
        const int nUndo = m_pCtrl->session().undoCount();
        click("btnCamMap");
        const CameraMap map = camera2().alignMap;
        QVERIFY2(map.isValid(), qPrintable(find<QLabel>("camMapState")->text()));
        QCOMPARE(m_pCtrl->session().undoCount(), nUndo + 1);
        QCOMPARE(map.nFromCameraId, m_nCamera);
        QCOMPARE(map.strPlate, QStringLiteral("calplate_40mm.cpd"));
        QVERIFY2(map.nPoints >= 20 && map.dRmsPx < 0.3,
                 qPrintable(QStringLiteral("%1 点 RMS %2").arg(map.nPoints).arg(map.dRmsPx)));
        QVERIFY(map.dA * map.dE - map.dB * map.dD < 0);
        QCOMPARE(map.nImageWidth, 1600);
        QVERIFY(!m_pCtrl->calibView(nCamera2).listGraphics.isEmpty());
        QVERIFY(!m_pCtrl->calibView(m_nCamera).listGraphics.isEmpty());
        // 20261202 ZJH 两张图上各有一个黄色大圈的点（片上的同一个点，给人核对）；那句话里也说了
        for (const int nId : {nCamera2, m_nCamera}) {
            const QList<Graphic> listMarks = m_pCtrl->calibView(nId).listGraphics;
            QCOMPARE(listMarks.size(), map.nPoints + 2);  // 20261202 ZJH 各点一个十字，加核对点的圈和字
            const Graphic& ring = listMarks[listMarks.size() - 2];
            QVERIFY(ring.bWarn && ring.eKind == Graphic::Kind::Circle);
            QCOMPARE(ring.pt1, listMarks.first().pt1);  // 20261202 ZJH 圈住的是第一对点
            QCOMPARE(listMarks.last().strText, QStringLiteral("核对点"));
        }
        // 20261202 ZJH 这台相机图上的核对点按映射换过去，就是来源相机图上的核对点
        {
            const QPointF ptSelf = m_pCtrl->calibView(nCamera2).listGraphics.first().pt1;
            const QPointF ptFrom = m_pCtrl->calibView(m_nCamera).listGraphics.first().pt1;
            const QPointF ptMapped(map.dA * ptSelf.x() + map.dB * ptSelf.y() + map.dC,
                                   map.dD * ptSelf.x() + map.dE * ptSelf.y() + map.dF);
            QVERIFY2(std::hypot(ptMapped.x() - ptFrom.x(), ptMapped.y() - ptFrom.y()) < 0.5,
                     qPrintable(QStringLiteral("%1,%2 对 %3,%4")
                                    .arg(ptMapped.x())
                                    .arg(ptMapped.y())
                                    .arg(ptFrom.x())
                                    .arg(ptFrom.y())));
        }
        QVERIFY2(m_pCtrl->calibView(nCamera2).strNote.contains(QStringLiteral("核对点")),
                 qPrintable(m_pCtrl->calibView(nCamera2).strNote));
        // 20261202 ZJH 来源相机还没做对位标定：映射存下了，但说清现在还用不了
        const QString strState = find<QLabel>("camMapState")->text();
        QVERIFY2(strState.contains(QStringLiteral("已做相机映射")) && strState.contains(QStringLiteral("现在还用不了")),
                 qPrintable(strState));
        QVERIFY(find<QPushButton>("btnClearCamMap")->isEnabled());
        // 20261203 ZJH 映射一栏在右栏最下面，窗口矮时滚在看不见的地方：截图前滚到它（操作卡 11 用这张图）
        for (QWidget* pUp = find("btnClearCamMap")->parentWidget(); pUp; pUp = pUp->parentWidget()) {
            if (auto* pScroll = qobject_cast<QScrollArea*>(pUp)) {
                pScroll->ensureWidgetVisible(find("btnClearCamMap"));
                pScroll->ensureWidgetVisible(find("camMapState"));
                pScroll->ensureWidgetVisible(find("btnClearCamMap"));
                break;
            }
        }
        snap("camera_map");
        // 20261202 ZJH 撤销、重做、清掉
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        QVERIFY(!camera2().alignMap.isValid());
        QVERIFY(m_pCtrl->redo());
        QCoreApplication::processEvents();
        QCOMPARE(camera2().alignMap, map);
        click("btnClearCamMap");
        QVERIFY(!camera2().alignMap.isValid());
        QVERIFY(m_pCtrl->undo());
        QCOMPARE(camera2().alignMap, map);
        // 20261202 ZJH 评审改：图上的点、那句话是那一次映射的——撤销了就不画、不写，重做了又出来
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        QVERIFY(!camera2().alignMap.isValid());
        QVERIFY(!find("calibImageNote")->isVisible());
        QVERIFY(m_pCtrl->redo());
        QCoreApplication::processEvents();
        QCOMPARE(camera2().alignMap, map);
        QVERIFY(find("calibImageNote")->isVisible());
        QVERIFY2(find<QLabel>("calibImageNote")->text().contains(QStringLiteral("相机映射")),
                 qPrintable(find<QLabel>("calibImageNote")->text()));
        // 20261202 ZJH 评审改：来源相机开了去畸变（图的几何变了）：从它映射过来的那份也作废；撤销回来
        {
            QString strWhy;
            QVERIFY(m_pCtrl->session().execute(
                QStringLiteral("用例给相机一份镜头标定"),
                [&](Document& docEdit, QString&) {
                    LensCalib& lens = findCamera(docEdit.project, m_nCamera)->lens;
                    lens.strCamType = QStringLiteral("area_scan_division");
                    lens.listCamParam = {0.012, 0.0, 4.8e-6, 4.8e-6, 800.0, 600.0, 1600.0, 1200.0};
                    lens.nImageWidth = 1600;
                    lens.nImageHeight = 1200;
                    lens.nImages = 5;
                    lens.strPlate = QStringLiteral("calplate_40mm.cpd");
                    lens.strTime = QStringLiteral("2026-12-02T15:10:00");
                    return true;
                },
                strWhy));
            QVERIFY2(m_pCtrl->setLensEnabled(m_nCamera, true, strErr), qPrintable(strErr));
            QVERIFY(!camera2().alignMap.isValid());
            QVERIFY(m_pCtrl->undo());
            QCOMPARE(camera2().alignMap, map);
        }
        // 20261202 ZJH 评审改：现在选的片和做这份映射时不一样了：状态里提醒再做一次才生效；选回去就不提醒。
        // 六角圆点板的映射不靠“两台相机的图”那一项，改它不提醒
        {
            const auto stateNow = [this] { return find<QLabel>("camMapState")->text(); };
            QVERIFY2(!stateNow().contains(QStringLiteral("再做一次才生效")), qPrintable(stateNow()));
            QCOMPARE(map.strRelation, QString());
            choose("camMapRelation", QStringLiteral("updown"));
            QVERIFY2(!stateNow().contains(QStringLiteral("再做一次才生效")), qPrintable(stateNow()));
            choose("camMapPlate", QStringLiteral("chess"));
            QVERIFY2(stateNow().contains(QStringLiteral("再做一次才生效")), qPrintable(stateNow()));
            choose("camMapPlate", QStringLiteral("calplate_40mm.cpd"));
            QVERIFY2(!stateNow().contains(QStringLiteral("再做一次才生效")), qPrintable(stateNow()));
            // 20261202 ZJH 评审改：方案里存的片这台电脑上没有（方案是拷来的）：下拉照样显示它、写明没有；
            // 这时候改“两台相机的图”只改那一项，片不动
            QString strWhy;
            QVERIFY(m_pCtrl->session().execute(
                QStringLiteral("用例把映射的片改成这台电脑上没有的"),
                [&](Document& docEdit, QString&) {
                    findCamera(docEdit.project, nCamera2)->strMapBoard = QStringLiteral("gone_plate.cpd");
                    return true;
                },
                strWhy));
            QCoreApplication::processEvents();
            QCOMPARE(find<QComboBox>("camMapPlate")->currentData().toString(), QStringLiteral("gone_plate.cpd"));
            QVERIFY2(find<QComboBox>("camMapPlate")->currentText().contains(QStringLiteral("这台电脑上没有")),
                     qPrintable(find<QComboBox>("camMapPlate")->currentText()));
            choose("camMapRelation", QStringLiteral("rot180"));
            QCOMPARE(camera2().strMapRelation, QStringLiteral("rot180"));
            QCOMPARE(camera2().strMapBoard, QStringLiteral("gone_plate.cpd"));
            QVERIFY(!m_pCtrl->mapCameraFrom(m_nCamera, strErr));  // 20261202 ZJH 真去做：找不到描述文件，明确失败
            QCOMPARE(camera2().alignMap, map);
            choose("camMapPlate", QStringLiteral("calplate_40mm.cpd"));
            QCOMPARE(find<QComboBox>("camMapPlate")->findData(QStringLiteral("gone_plate.cpd")), -1);
        }
        // 20261202 ZJH 来源相机改了图像方向：映射作废
        Camera cfgOrient = camera();
        cfgOrient.strOrient = QStringLiteral("leftright");
        QVERIFY2(m_pCtrl->setCameraConfig(m_nCamera, cfgOrient, strErr), qPrintable(strErr));
        QVERIFY(!camera2().alignMap.isValid());
#endif
    }
};

QTEST_MAIN(TstUiCalib)
#include "tst_ui_calib.moc"
