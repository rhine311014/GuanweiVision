// 20261126 ZJH 蓝膜和 AlignSim 联调（docs/09 第 9、10 节）：AlignSim 当 PLC 和 X、Y 轴跑 scripts/观微_蓝膜.lua，
// 观微的相机用蓝膜模拟（跟着 AlignSim 写的当前轴位出图）。脚本走：九点标定（观微在调机状态）→ 等观微进生产 →
// 拍四个角 → 取下一颗取到完（每隔几颗报一次取失败），逐条核对结果码、晶粒号、剩几颗，坐标和真值比。
// 只在设了环境变量 GW_ALIGNSIM_DIR（AlignSim.exe 所在目录）时跑，没设跳过。
// AlignSim 的协议、端口改它的 config/app_config.json：跑前备份，跑完原样还回去。
// GW_ALIGNSIM_FILM_SCRIPT 指定脚本（缺省 AlignSim 目录下 scripts/观微_蓝膜.lua）。
#include <QtTest>

#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>

#include "AppController.h"
#include "gw/acq/FilmSim.h"

using namespace gw;

class TstAlignSimFilm : public QObject {
    Q_OBJECT

private:
    FilmSimSpec m_spec;  // 20261126 ZJH 模拟场景（真值）
    int m_nShot = 0;     // 20261126 ZJH 阵列拍照位
    int m_nCamera = 0;   // 20261126 ZJH 相机

    // 20261126 ZJH 在钉图正中间画训练框、训练
    void trainAtCenter(AppController& ctrl, int nToolId, double dW, double dH) {
        QString strErr;
        const QPointF ptCenter((m_spec.nWidth - 1) / 2.0, (m_spec.nHeight - 1) / 2.0);
        QVERIFY2(ctrl.setParams(nToolId,
                                {{QStringLiteral("box"), JsonNode::object({{"x", JsonNode::number(ptCenter.x())},
                                                                           {"y", JsonNode::number(ptCenter.y())},
                                                                           {"w", JsonNode::number(dW)},
                                                                           {"h", JsonNode::number(dH)}})},
                                 {QStringLiteral("origin"), JsonNode::object({{"x", JsonNode::number(ptCenter.x())},
                                                                              {"y", JsonNode::number(ptCenter.y())}})}},
                                QStringLiteral("画训练框"), strErr, QString()),
                 qPrintable(strErr));
        QVERIFY2(ctrl.runAction(nToolId, "train", strErr), qPrintable(strErr));
    }

    // 20261126 ZJH 方案：蓝膜模拟相机、阵列拍照位（找晶粒的轮廓匹配）、相机下面的标定 Mark 模板、品种里 10 行 20 列、
    // 吸嘴偏移 (0.8, −0.6)
    void makeProject(AppController& ctrl) {
        QString strErr;
        QVERIFY2(ctrl.newProject("蓝膜联调线", "品种1", {{"工位1", 1}}, strErr), qPrintable(strErr));
        m_nShot = ctrl.currentShotId();
        m_nCamera = ctrl.doc()->project.listCameras.first().nId;
        QVERIFY2(ctrl.setCameraSource(m_nCamera, QStringLiteral("synth:") + filmSimPresetName(), strErr),
                 qPrintable(strErr));
        // 20261126 ZJH 在一颗晶粒上训练
        setFilmSimAxis(filmSimDie(m_spec, 3, 4).x(), filmSimDie(m_spec, 3, 4).y());
        QVERIFY2(ctrl.grab(strErr), qPrintable(strErr));
        ctrl.selectTool(ctrl.currentShot()->listTools.first().nId);
        QVERIFY2(ctrl.addTool("shape", strErr), qPrintable(strErr));
        const int nDie = ctrl.currentToolId();
        trainAtCenter(ctrl, nDie, m_spec.dDieW / m_spec.dMmPerPx + 14, m_spec.dDieH / m_spec.dMmPerPx + 14);
        // 20261126 ZJH 标定 Mark 的模板在标定页做（存在相机下面，不进工具列表）：Mark 走到视野中间抓一帧、框住、训练
        setFilmSimAxis(m_spec.ptMark.x(), m_spec.ptMark.y());
        ctrl.setCalibCamera(m_nCamera);
        QVERIFY2(ctrl.calibGrab(strErr), qPrintable(strErr));
        AppController::MarkBox box;
        box.ptCenter = QPointF((m_spec.nWidth - 1) / 2.0, (m_spec.nHeight - 1) / 2.0);
        box.dW = box.dH = m_spec.dMarkSize / m_spec.dMmPerPx + 20;
        box.ptOrigin = box.ptCenter;
        QVERIFY2(ctrl.setCalibMarkBox(m_nCamera, box, strErr), qPrintable(strErr));
        QVERIFY2(ctrl.trainCalibMark(strErr), qPrintable(strErr));
        QVERIFY(ctrl.calibMarkTrained(m_nCamera));
        // 20261126 ZJH 阵列（拍角）、品种里的阵列尺寸、标定 Mark 的工具、吸嘴偏移
        QVERIFY2(ctrl.setShotPieces(QStringLiteral("array"), strErr), qPrintable(strErr));
        ArrayRecipe recipe;
        recipe.nRows = m_spec.nRows;
        recipe.nCols = m_spec.nCols;
        recipe.dPitchRow = m_spec.dPitchRow;
        recipe.dPitchCol = m_spec.dPitchCol;
        QVERIFY2(ctrl.setArrayRecipe(recipe, strErr), qPrintable(strErr));
        QVERIFY2(ctrl.setCameraFilm(m_nCamera, 0.8, -0.6, 2.0, 0.01, 0.5, strErr), qPrintable(strErr));
        QCOMPARE(ctrl.doc()->project.listStations[0].nPlcBase, 100);  // 20261126 ZJH 脚本按 D100 起
        QCOMPARE(ctrl.doc()->project.listStations[0].plcHandshake.nAxis, 18);
    }

private Q_SLOTS:
    void run() {
        const QString strDir = qEnvironmentVariable("GW_ALIGNSIM_DIR");
        // 20261126 ZJH 没设：跳过
        if (strDir.isEmpty() || !QFileInfo::exists(QDir(strDir).filePath("AlignSim.exe"))) {
            QSKIP("没设 GW_ALIGNSIM_DIR（AlignSim.exe 所在目录）");
        }
        const int nPort = 7110;
        // 20261126 ZJH AlignSim 的配置：备份，改协议、端口，跑完还原
        const QString strConfig = QDir(strDir).filePath("config/app_config.json");
        QFile fileConfig(strConfig);
        QVERIFY(fileConfig.open(QIODevice::ReadOnly));
        const QByteArray baBackup = fileConfig.readAll();
        fileConfig.close();
        auto restore = qScopeGuard([&] {
            QFile fileBack(strConfig);
            if (fileBack.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                fileBack.write(baBackup);
            }
        });
        QJsonObject objRoot = QJsonDocument::fromJson(baBackup).object();
        QJsonObject objComm = objRoot.value("comm").toObject();
        objComm["protocol"] = 0;  // 20261126 ZJH MC 3E 二进制
        objComm["port"] = nPort;
        objComm["clientMode"] = false;
        objComm["autoStart"] = true;
        objRoot["comm"] = objComm;
        QVERIFY(fileConfig.open(QIODevice::WriteOnly | QIODevice::Truncate));
        fileConfig.write(QJsonDocument(objRoot).toJson());
        fileConfig.close();
        // 20261126 ZJH 模拟场景：整片歪 3°，相机相对机台转 1.5°
        m_spec.dTiltDeg = 3.0;
        m_spec.dCameraRotDeg = 1.5;
        setFilmSimSpec(m_spec);
        auto resetSpec = qScopeGuard([] { setFilmSimSpec(FilmSimSpec{}); });
        // 20261126 ZJH 脚本：开头写上和模拟场景、方案一致的参数（--run 传不了参数）
        const QString strScript = qEnvironmentVariableIsSet("GW_ALIGNSIM_FILM_SCRIPT")
                                      ? qEnvironmentVariable("GW_ALIGNSIM_FILM_SCRIPT")
                                      : QDir(strDir).filePath("scripts/观微_蓝膜.lua");
        QFile fileScript(strScript);
        QVERIFY2(fileScript.open(QIODevice::ReadOnly), qPrintable(strScript));
        const int nFailEvery = 37;
        const QByteArray baScript =
            QStringLiteral(
                "GW_TILT_DEG = %1\nGW_NOZZLE_X = 0.8\nGW_NOZZLE_Y = -0.6\nGW_FAIL_EVERY = %2\n"
                "GW_WAFER = \"ALIGNSIM-1\"\nGW_MARK_X = %3\nGW_MARK_Y = %4\nGW_FIRST_X = %5\nGW_FIRST_Y = %6\n")
                .arg(m_spec.dTiltDeg)
                .arg(nFailEvery)
                .arg(m_spec.ptMark.x())
                .arg(m_spec.ptMark.y())
                .arg(m_spec.ptFirst.x())
                .arg(m_spec.ptFirst.y())
                .toUtf8() +
            fileScript.readAll();
        const QString strScriptCopy = QDir(strDir).filePath("scripts/观微_蓝膜_用例.lua");
        QFile fileCopy(strScriptCopy);
        QVERIFY(fileCopy.open(QIODevice::WriteOnly | QIODevice::Truncate));
        fileCopy.write(baScript);
        fileCopy.close();
        const QString strCsv = QDir(strDir).filePath("guanwei_bluefilm.csv");
        QFile::remove(strCsv);
        auto cleanFiles = qScopeGuard([&] {
            QFile::remove(strScriptCopy);
            QFile::remove(strCsv);
        });
        // 20261126 ZJH 观微：方案、PLC 设置；先留在调机状态（没标定开始不了生产）
        QTemporaryDir tmp;
        AppController ctrl(tmp.filePath("data"), nullptr, true);
        makeProject(ctrl);
        QString strErr;
        QVERIFY(!ctrl.canStart(strErr));
        QVERIFY2(strErr.contains(QStringLiteral("九点标定")), qPrintable(strErr));
        PlcSettings settings;
        settings.strKind = QStringLiteral("mc3e");
        settings.strHost = QStringLiteral("127.0.0.1");
        settings.nPort = nPort;
        QVERIFY2(ctrl.setPlcSettings(settings, strErr), qPrintable(strErr));
        // 20261126 ZJH AlignSim：自动监听，启动后跑脚本
        QProcess procSim;
        procSim.setWorkingDirectory(strDir);
        procSim.start(QDir(strDir).filePath("AlignSim.exe"),
                      {QStringLiteral("--run"), QStringLiteral("观微_蓝膜_用例")});
        QVERIFY(procSim.waitForStarted(10000));
        auto killSim = qScopeGuard([&] {
            procSim.kill();
            procSim.waitForFinished(5000);
        });
        QTRY_COMPARE_WITH_TIMEOUT(ctrl.plcState(), AppController::PlcState::Connected, 30000);
        // 20261126 ZJH 脚本先做九点标定（观微在调机状态受理）：等标定存进方案，再开始生产（脚本等着视觉状态变 1）
        QTRY_VERIFY_WITH_TIMEOUT(findCamera(ctrl.doc()->project, m_nCamera)->calib.isValid(), 60000);
        const CameraCalib calib = findCamera(ctrl.doc()->project, m_nCamera)->calib;
        const auto [dScaleX, dScaleY] = bluefilm::calibScale(calib);
        qInfo().noquote() << QStringLiteral("九点标定：比例 X %1 Y %2 mm/像素，RMS %3 像素")
                                 .arg(dScaleX, 0, 'f', 6)
                                 .arg(dScaleY, 0, 'f', 6)
                                 .arg(calib.dRmsPx, 0, 'f', 4);
        QVERIFY(std::abs(dScaleX - m_spec.dMmPerPx) < 1e-4 && std::abs(dScaleY - m_spec.dMmPerPx) < 1e-4);
        QVERIFY2(ctrl.start(strErr), qPrintable(strErr));
        // 20261126 ZJH 等脚本跑完（结果文件最后一行是汇总）
        QString strSummary;
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 240000) {
            QTest::qWait(500);
            QFile fileCsv(strCsv);
            if (fileCsv.open(QIODevice::ReadOnly)) {
                const QString strAll = QString::fromUtf8(fileCsv.readAll());
                const qsizetype nAt = strAll.indexOf(QStringLiteral("# 汇总"));
                if (nAt >= 0) {
                    strSummary = strAll.mid(nAt).trimmed();
                    break;
                }
            }
        }
        qInfo().noquote() << strSummary;
        QVERIFY2(!strSummary.isEmpty(), "AlignSim 脚本没跑完");
        QVERIFY2(strSummary.contains(QStringLiteral("标定 成功（9 点）")), qPrintable(strSummary));
        QVERIFY2(strSummary.contains(QStringLiteral("拍角 定好")), qPrintable(strSummary));
        QVERIFY2(strSummary.contains(QStringLiteral("取了 200 / 200 颗")), qPrintable(strSummary));
        QVERIFY2(strSummary.contains(QStringLiteral("取完了")), qPrintable(strSummary));
        QVERIFY2(strSummary.endsWith(QStringLiteral("不对 0")), qPrintable(strSummary));
        // 20261126 ZJH 观微这边：片号、每颗的状态、结果文件；没报 PLC 断开
        const bluefilm::Wafer wafer = ctrl.filmState(m_nShot).wafer;
        QCOMPARE(wafer.id(), QStringLiteral("ALIGNSIM-1"));
        const bluefilm::Wafer::Counts counts = wafer.counts();
        QCOMPARE(counts.nFailed, 200 / nFailEvery);
        QCOMPARE(counts.nPicked, 200 - 200 / nFailEvery);
        QCOMPARE(counts.nPending + counts.nGiven + counts.nUnsure, 0);
        // 20261126 ZJH 每颗的吸嘴轴位 = 这颗的位置 − 吸嘴偏移，和真值差 < 0.05 mm（docs/09 第 10 节验收 2）
        double dMaxErr = 0;
        for (const bluefilm::Die& die : wafer.dice()) {
            const QPointF ptTruth = filmSimDie(m_spec, die.nRow, die.nCol) - QPointF(0.8, -0.6);
            dMaxErr = std::max(dMaxErr, std::hypot(die.ptAxis.x() - ptTruth.x(), die.ptAxis.y() - ptTruth.y()));
        }
        qInfo().noquote() << QStringLiteral("200 颗的吸嘴轴位和真值最多差 %1 mm").arg(dMaxErr, 0, 'f', 4);
        QVERIFY(dMaxErr < 0.05);
        QDirIterator it(tmp.filePath("data/wafers"), {QStringLiteral("ALIGNSIM-1.csv")}, QDir::Files,
                        QDirIterator::Subdirectories);
        QVERIFY(it.hasNext());
        for (const AppController::Alarm& alarm : ctrl.alarms()) {
            QVERIFY2(!alarm.strText.contains(QStringLiteral("PLC 断开")) &&
                         !alarm.strText.contains(QStringLiteral("没取走")),
                     qPrintable(alarm.strText));
        }
        ctrl.stop();
    }

    // 20261126 ZJH 生成一份蓝膜演示方案（只在设了 GW_FILM_DEMO_DATA=<数据根目录> 时做，没设跳过）：给人看着跑用。
    // 生成以后拿 guanwei.exe --data <数据根目录> 打开，AlignSim 跑 scripts/观微_蓝膜.lua 当 PLC
    // （MC 3E 二进制，端口 GW_FILM_DEMO_PORT，缺省 7110；脚本里 GW_NOZZLE_X = 0.8、GW_NOZZLE_Y = -0.6）。
    // 这里只做方案（模板训好、阵列填好、PLC 设好），九点标定留给 PLC 触发
    void demoProject() {
        const QString strRoot = qEnvironmentVariable("GW_FILM_DEMO_DATA");
        if (strRoot.isEmpty()) {
            QSKIP("没设 GW_FILM_DEMO_DATA（演示方案放哪个数据根目录）");
        }
        m_spec = FilmSimSpec{};  // 20261126 ZJH 界面程序里的模拟场景是缺省的（不歪、相机不转）
        setFilmSimSpec(m_spec);
        AppController ctrl(strRoot, nullptr, true);
        makeProject(ctrl);
        if (QTest::currentTestFailed()) {
            return;
        }
        QString strErr;
        PlcSettings settings;
        settings.strKind = QStringLiteral("mc3e");
        settings.strHost = QStringLiteral("127.0.0.1");
        settings.nPort = qEnvironmentVariableIntValue("GW_FILM_DEMO_PORT") > 0
                             ? qEnvironmentVariableIntValue("GW_FILM_DEMO_PORT")
                             : 7110;
        QVERIFY2(ctrl.setPlcSettings(settings, strErr), qPrintable(strErr));
        QVERIFY2(ctrl.session().flush(strErr), qPrintable(strErr));
        qInfo().noquote() << "演示方案：" << ctrl.currentProjectDir();
    }
};

QTEST_MAIN(TstAlignSimFilm)
#include "tst_alignsim_film.moc"
