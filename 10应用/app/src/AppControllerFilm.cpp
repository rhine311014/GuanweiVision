// 20261126 ZJH 界面控制器的蓝膜部分（docs/09）：阵列拍照位的设置、PLC 触发九点标定、拍角定阵列、取下一颗 / 取失败、
// 断电续取、整片结果文件。计算都在内核 gw/core/BlueFilm 里，这里只管把指令、图、方案、文件接起来。
//
// 线程：拍角、取下一颗、取失败在通讯线程里派（和检测一样，界面卡住也照样回）；要拍图的指令排给工位运行器，
// 做完在工作线程里回。片的状态、标定过程由 m_mutexFilm 保护。标定结果存进方案在界面线程里做。
#include "AppController.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QThread>
#include <cmath>

#include "gw/acq/AlignSimCam.h"
#include "gw/acq/FilmSim.h"
#include "gw/core/AtomicFile.h"
#include "gw/core/Log.h"
#include "gw/core/PlcMap.h"

namespace gw {

namespace {

const QString s_strArray = QStringLiteral("array");  // 20261126 ZJH 「一张图几件」= 阵列（拍角）

// 20261126 ZJH 轴位、坐标写成回复数据的双字（×10ⁿ）
QList<qint32> axisData(const QPointF& ptAxis, int nDecimals) {
    return {plc::scaledValue(ptAxis.x(), nDecimals), plc::scaledValue(ptAxis.y(), nDecimals)};
}

// 20261126 ZJH 这一拍没检成时回什么码：执行器给了负数码就用它，否则 nFallback
int failCodeOf(const ShotResult& result, int nFallback) {
    return result.nCode < 0 ? result.nCode : nFallback;
}

// 20261126 ZJH 一个阵列拍照位现在的“指纹”：它那台相机的标定和吸嘴偏移、这个品种的阵列尺寸、取料顺序
QString stampOf(const Document& docNow, int nRecipeNo, const Shot& shot) {
    const Camera* pCamera =
        shot.acquire.listCameraIds.isEmpty() ? nullptr : findCamera(docNow.project, shot.acquire.listCameraIds.first());
    return bluefilm::waferStamp(pCamera ? *pCamera : Camera{},
                                docNow.mapRecipes.value(nRecipeNo).mapArrays.value(shot.nId), shot.array);
}

constexpr int s_nStoreMarginMs = 500;  // 20261126 ZJH 存标定要赶在 PLC 等超时之前这么久做完，来不及就不存

}  // namespace

// ================================================================ 调机：设置

// 20261126 ZJH 当前拍照位的阵列设置
bool AppController::setShotArray(const ArraySetting& setting, QString& strErr) {
    const int nId = m_nShotId;
    // 20261126 ZJH 超范围
    if (setting.nStartCorner < 1 || setting.nStartCorner > 4 || setting.nMaxFind < 1 || setting.nMaxFind > 100 ||
        !std::isfinite(setting.dCheckTolMm) || setting.dCheckTolMm < 0) {
        strErr = QStringLiteral("阵列设置不对：起点角 1~4，一张图最多找 1~100 颗，核对容差不能为负");
        return false;
    }
    return commit(
        QStringLiteral("改阵列（拍角）设置"),
        [&](Document& docEdit, QString& strWhy) {
            Shot* pShot = findShot(docEdit.project, nId);
            if (!pShot) {
                strWhy = QStringLiteral("没选中拍照位");
                return false;
            }
            pShot->array = setting;
            return true;
        },
        strErr, QStringLiteral("array:%1").arg(nId));
}

// 20261126 ZJH 当前品种里某个阵列拍照位的阵列尺寸
ArrayRecipe AppController::arrayRecipe(int nShotId) const {
    return doc() ? doc()->mapRecipes.value(currentRecipeNo()).mapArrays.value(nShotId) : ArrayRecipe{};
}

// 20261126 ZJH 改当前拍照位、当前品种的阵列尺寸
bool AppController::setArrayRecipe(const ArrayRecipe& recipe, QString& strErr) {
    const int nShotId = m_nShotId;
    const int nRecipeNo = currentRecipeNo();
    // 20261126 ZJH 超范围
    if (recipe.nRows < 0 || recipe.nRows > 1000 || recipe.nCols < 0 || recipe.nCols > 1000) {
        strErr = QStringLiteral("行数、列数要在 1 ~ 1000 之间");
        return false;
    }
    if (!std::isfinite(recipe.dPitchRow) || !std::isfinite(recipe.dPitchCol) || recipe.dPitchRow < 0 ||
        recipe.dPitchCol < 0 || !std::isfinite(recipe.dTolPct) || recipe.dTolPct < 0 || recipe.dTolPct > 100) {
        strErr = QStringLiteral("行距、列距不能为负，间距容差要在 0 ~ 100% 之间");
        return false;
    }
    if (!QStringList{QStringLiteral("ul"), QStringLiteral("ur"), QStringLiteral("ll"), QStringLiteral("lr")}.contains(
            recipe.strOrigin)) {
        strErr = QStringLiteral("第 1 行第 1 列在哪个角只认左上、右上、左下、右下");
        return false;
    }
    return commit(
        QStringLiteral("改阵列尺寸"),
        [&](Document& docEdit, QString& strWhy) {
            const auto it = docEdit.mapRecipes.find(nRecipeNo);
            if (it == docEdit.mapRecipes.end() || !findShot(std::as_const(docEdit.project), nShotId)) {
                strWhy = QStringLiteral("没选中拍照位或品种");
                return false;
            }
            it->mapArrays.insert(nShotId, recipe);
            return true;
        },
        strErr, QStringLiteral("arrayRecipe:%1:%2").arg(nRecipeNo).arg(nShotId));
}

// 20261126 ZJH 改一台相机的吸嘴偏移和标定走位设置
bool AppController::setCameraFilm(int nCameraId, double dNozzleX, double dNozzleY, double dStepMm, double dTolMm,
                                  double dMaxResPx, QString& strErr) {
    if (!std::isfinite(dNozzleX) || !std::isfinite(dNozzleY) || !std::isfinite(dStepMm) || !std::isfinite(dTolMm) ||
        !std::isfinite(dMaxResPx) || dStepMm <= 0 || dStepMm > 1000 || dTolMm <= 0 || dMaxResPx <= 0) {
        strErr = QStringLiteral("标定设置不对：步长、到位容差、残差上限都要大于 0（步长最大 1000 mm）");
        return false;
    }
    return commit(
        QStringLiteral("改吸嘴偏移 / 标定设置"),
        [&](Document& docEdit, QString& strWhy) {
            Camera* pCamera = findCamera(docEdit.project, nCameraId);
            if (!pCamera) {
                strWhy = QStringLiteral("相机不存在");
                return false;
            }
            pCamera->dNozzleX = dNozzleX;
            pCamera->dNozzleY = dNozzleY;
            pCamera->dCalibStepMm = dStepMm;
            pCamera->dCalibTolMm = dTolMm;
            pCamera->dCalibMaxResPx = dMaxResPx;
            return true;
        },
        strErr, QStringLiteral("cameraFilm:%1").arg(nCameraId));
}

// 20261126 ZJH 清掉九点标定
bool AppController::clearCameraCalib(int nCameraId, QString& strErr) {
    return commit(
        QStringLiteral("清掉九点标定"),
        [&](Document& docEdit, QString& strWhy) {
            Camera* pCamera = findCamera(docEdit.project, nCameraId);
            if (!pCamera) {
                strWhy = QStringLiteral("相机不存在");
                return false;
            }
            pCamera->calib = CameraCalib{};
            return true;
        },
        strErr);
}

// 20261126 ZJH 钉图选角
void AppController::setPinCorner(int nCorner) {
    const int nClamped = std::clamp(nCorner, 1, 4);
    if (nClamped != m_nPinCorner) {
        m_nPinCorner = nClamped;
        Q_EMIT changed();
    }
}

// 20261126 ZJH 钉图上按“这是角几”挑角上那颗
std::optional<AppController::CornerView> AppController::pinCornerView() const {
    const Shot* pShot = currentShot();
    const ShotResult* pResult = result();
    // 20261126 ZJH 不是阵列拍照位、钉图上还没有结果
    if (!pShot || pShot->strPieces != s_strArray || !pResult || !pResult->bArray || !doc()) {
        return std::nullopt;
    }
    CornerView view;
    view.nCorner = m_nPinCorner;
    view.listDice = pResult->listArrayDice;
    const Camera* pCamera = pShot->acquire.listCameraIds.isEmpty()
                                ? nullptr
                                : findCamera(doc()->project, pShot->acquire.listCameraIds.first());
    // 20261126 ZJH 轴位用 (0, 0)：调机时只看挑的是哪一颗，不看坐标
    view.pick = bluefilm::pickCornerDie(view.listDice, pResult->nImageWidth, pResult->nImageHeight,
                                        pCamera ? *pCamera : Camera{}, arrayRecipe(pShot->nId), m_nPinCorner, QPointF(),
                                        pShot->array.nMaxFind);
    return view;
}

// 20261126 ZJH 一个角上一张图要画的东西
QList<Graphic> AppController::cornerGraphics(const CornerView& view) {
    QList<Graphic> listGraphics;
    const bool bPicked = view.pick.nIndex >= 0;  // 20261126 ZJH 挑出了一颗（贴边的也算挑出来了，只是不敢认）
    for (int i = 0; i < view.listDice.size(); ++i) {
        Graphic mark;
        mark.pt1 = view.listDice[i];
        // 20261126 ZJH 角上那颗画圈，别的画小十字
        if (bPicked && i == view.pick.nIndex) {
            mark.eKind = Graphic::Kind::Circle;
            mark.dRadius = 14;
            mark.bWarn = view.pick.eStatus == bluefilm::CornerStatus::NearEdge;  // 20261126 ZJH 贴边：黄
        } else {
            mark.eKind = Graphic::Kind::Cross;
            mark.dRadius = 5;
        }
        listGraphics << mark;
    }
    Graphic label;  // 20261126 ZJH 一句话：角几，或者为什么挑不出来
    label.eKind = Graphic::Kind::Text;
    if (view.pick.eStatus == bluefilm::CornerStatus::Ok) {
        label.pt1 = view.pick.ptPx + QPointF(18, -18);
        label.strText = QStringLiteral("角 %1").arg(view.nCorner);
    } else {
        label.pt1 = bPicked ? view.pick.ptPx + QPointF(18, -18) : QPointF(20, 30);
        label.strText = view.pick.strWhy;
        label.bWarn = view.pick.eStatus == bluefilm::CornerStatus::NearEdge;
        label.bOk = label.bWarn;  // 20261126 ZJH 没找到、换算不了：红
    }
    listGraphics << label;
    return listGraphics;
}

// 20261126 ZJH 调机抓图前：阵列拍照位从 PLC 的「当前轴位」读一次，模拟蓝膜相机按它出图
void AppController::syncFilmSimAxis() {
    syncFilmSimAxisOf(currentShot(), currentStation());
}

void AppController::syncFilmSimAxisOf(const Shot* pShot, const Station* pStation) {
    // 20261126 ZJH 不是阵列拍照位、工位没设当前轴位、没设 PLC：不动（模拟相机照上一次的轴位出图）
    if (!pShot || !pStation || pShot->strPieces != s_strArray || pStation->plcHandshake.nAxis < 0 ||
        !plcSettings().isEnabled()) {
        return;
    }
    QList<quint16> listWords;
    QString strErr;
    if (!readPlcWords(pStation->nPlcBase + pStation->plcHandshake.nAxis, plc::s_nAxisWords, listWords, strErr) ||
        listWords.size() < plc::s_nAxisWords) {
        return;  // 20261126 ZJH PLC 没连上：不动
    }
    const bool bHigh = pStation->plcHandshake.bHighWordFirst;
    const int nDecimals = plcSettings().nDecimals;
    setFilmSimAxis(plc::unscaledValue(plc::joinDword(listWords[0], listWords[1], bHigh), nDecimals),
                   plc::unscaledValue(plc::joinDword(listWords[2], listWords[3], bHigh), nDecimals));
}

// 20261126 ZJH 界面要的一份
AppController::FilmState AppController::filmState(int nShotId) const {
    std::lock_guard<std::mutex> lock(m_mutexFilm);
    const auto it = m_mapFilm.find(nShotId);
    return it == m_mapFilm.end() ? FilmState{} : FilmState{it->second.wafer, it->second.mapCorners};
}

// 20261126 ZJH 标定页的一句话
QString AppController::calibNote(int nCameraId) const {
    std::lock_guard<std::mutex> lock(m_mutexFilm);
    if (m_calibRun.bActive && m_calibRun.nCameraId == nCameraId) {
        return QStringLiteral("标定中：走完 %1 / %2 点")
            .arg(m_calibRun.listPoints.size())
            .arg(m_calibRun.listTargets.size());
    }
    return m_mapCalibNote.value(nCameraId);
}

// ================================================================ 小工具

bool AppController::isFilmCommand(int nCode) {
    return nCode == plc::s_nCmdCalibStart || nCode == plc::s_nCmdCalibStep || nCode == plc::s_nCmdCorner ||
           nCode == plc::s_nCmdPickNext || nCode == plc::s_nCmdPickFail;
}

void AppController::postAlarm(const QString& strText) {
    QMetaObject::invokeMethod(this, [this, strText] { raiseAlarm(strText); }, Qt::QueuedConnection);
}

void AppController::filmChanged() {
    ++m_nFilmVersion;
    QMetaObject::invokeMethod(
        this,
        [this] {
            Q_EMIT productionUpdated();
            // 20261126 ZJH 调机状态下 PLC 触发的标定走到哪了、中止了：标定页那句话要跟着变（调机画面只听 changed）
            if (m_eMode == Mode::Setup) {
                Q_EMIT changed();
            }
        },
        Qt::QueuedConnection);
}

void AppController::replyFilm(const FilmJob& job, int nResult, const QList<qint32>& listData) {
    comm::PlcReply reply;
    reply.nResult = nResult;
    reply.listData = listData;
    job.fnReply(reply);
}

// 20261126 ZJH 备好一条蓝膜指令
bool AppController::makeFilmJob(const Document& docNow, int nRecipeNo, int nDecimals, const comm::PlcCommand& command,
                                const comm::ICommandSink::ReplyFn& fnReply, FilmJob& jobOut) {
    const Shot* pShot =
        command.nParam1 > 0 ? findShotByNo(docNow.project, command.nStationId, command.nParam1) : nullptr;
    const Station* pStation = findStation(docNow.project, command.nStationId);
    // 20261126 ZJH 拍照号为 0、负数、这个工位没有
    if (!pShot || !pStation) {
        return false;
    }
    jobOut.command = command;
    jobOut.fnReply = fnReply;
    jobOut.strProject = docNow.project.strName;
    jobOut.strStation = pStation->strName;
    jobOut.shot = *pShot;
    const Camera* pCamera = pShot->acquire.listCameraIds.isEmpty()
                                ? nullptr
                                : findCamera(docNow.project, pShot->acquire.listCameraIds.first());
    jobOut.camera = pCamera ? *pCamera : Camera{};
    // 20261126 ZJH 这台相机标定 Mark 的模板（标定页上训练的）
    jobOut.jsonMark = jobOut.camera.jsonCalibMark;
    jobOut.mapMarkModels = pCamera ? calibModelsOf(docNow, pCamera->nId) : QMap<QString, QByteArray>{};
    jobOut.eMark = pCamera ? markStateOf(docNow, pCamera->nId) : MarkState::None;
    jobOut.recipe = docNow.mapRecipes.value(nRecipeNo).mapArrays.value(pShot->nId);
    jobOut.nRecipeNo = nRecipeNo;
    jobOut.nDecimals = nDecimals;
    jobOut.ptAxis = command.bHasAxis ? QPointF(plc::unscaledValue(command.nAxisX, nDecimals),
                                               plc::unscaledValue(command.nAxisY, nDecimals))
                                     : QPointF();
    // 20261126 ZJH 当前角度（对位，docs/17；工位没设时为 0）
    jobOut.dAxisT = command.bHasTheta ? plc::unscaledValue(command.nAxisT, nDecimals) : 0.0;
    // 20261128 ZJH UVW 平台（docs/20 第 2.2 节）：PLC 在当前轴位、当前角度三格里写的是当前 U、V、W，换成平台位姿；
    // 换不成（没设当前角度、算不收敛）记下原因，派的时候回 −7
    jobOut.stationAlign = pStation->align;  // 20261202 ZJH 对位按工位配
    if (pShot->strPieces == QStringLiteral("align") && pStation->align.isUvw() && command.bHasAxis) {
        jobOut.bUvw = true;
        jobOut.uvwNow = {jobOut.ptAxis.x(), jobOut.ptAxis.y(), jobOut.dAxisT};
        align::StagePose pose;
        if (!command.bHasTheta) {
            jobOut.strUvwWhy =
                QStringLiteral("UVW 平台要三根轴的当前值，可这个工位没设「当前角度」的地址（W 写在那里）");
        } else if (uvw::toPose(pStation->align.listUvw, jobOut.uvwNow, pose, jobOut.strUvwWhy)) {
            jobOut.ptAxis = QPointF(pose.dX, pose.dY);
            jobOut.dAxisT = pose.dT;
        }
    }
    return true;
}

QString AppController::filmJournalPath(const QString& strProject, const QString& strProjectDir, int nStationId,
                                       int nShotId) const {
    // 20261126 ZJH <数据根>/wafers/state/<方案名>_<方案目录的摘要>_<工位 id>_<拍照位 id>.jrn
    // （方案名里文件名不许的字符换成下划线；带目录的摘要是防复制出来的同名方案接上别人的片）
    const QByteArray baDir = QDir::cleanPath(QFileInfo(strProjectDir).absoluteFilePath()).toLower().toUtf8();
    const QString strDirTag =
        QString::fromLatin1(QCryptographicHash::hash(baDir, QCryptographicHash::Sha1).toHex().left(8));
    return QDir(m_strDataRoot)
        .filePath(QStringLiteral("wafers/state/%1_%2_%3_%4.jrn")
                      .arg(bluefilm::waferFileStem(strProject, QDateTime::currentDateTime()), strDirTag)
                      .arg(nStationId)
                      .arg(nShotId));
}

// 20261126 ZJH 追加落盘
void AppController::appendFilmJournalLocked(FilmRun& run, const QByteArray& baLines) {
    if (baLines.isEmpty() || run.strJournal.isEmpty()) {
        return;
    }
    QString strErr;
    // 20261126 ZJH 写不进：取料照常（坐标没错），这片的落盘文件作废
    if (!bluefilm::appendJournal(run.strJournal, baLines, strErr)) {
        voidFilmJournalLocked(run, strErr);
    }
}

// 20261126 ZJH 落盘文件作废
void AppController::voidFilmJournalLocked(FilmRun& run, const QString& strErr) {
    if (!run.bJournalAlarmed) {
        run.bJournalAlarmed = true;
        postAlarm(QStringLiteral("%1 · %2 的取料状态存不下（%3）：这片照常取，但这时候断电重开接不上，要重新拍角")
                      .arg(run.strStation, run.strShot, strErr));
    }
    if (run.strJournal.isEmpty()) {
        return;
    }
    // 20261126 ZJH 缺了行的文件不能留：删掉；删不掉改个名（重开时不认 .bad）；都不行记日志
    if (QFile::exists(run.strJournal) && !QFile::remove(run.strJournal)) {
        QFile::remove(run.strJournal + QStringLiteral(".bad"));
        if (!QFile::rename(run.strJournal, run.strJournal + QStringLiteral(".bad"))) {
            qCWarning(lcCore).noquote() << "取料状态文件写不进，也删不掉、改不了名：" << run.strJournal
                                        << "，软件重开前请手工删掉它";
        }
    }
    run.strJournal.clear();  // 20261126 ZJH 之后不再写
}

// 20261126 ZJH 写这一片的结果文件
void AppController::writeWaferCsvLocked(FilmRun& run) {
    // 20261126 ZJH 阵列定好过的片才有结果文件；写过了不再写
    if (!run.wafer.ready() || run.bCsvWritten) {
        return;
    }
    run.bCsvWritten = true;
    const QDateTime dtNow = QDateTime::currentDateTime();
    const QString strDir =
        QDir(m_strDataRoot).filePath(QStringLiteral("wafers/%1").arg(dtNow.toString(QStringLiteral("yyyyMMdd"))));
    const QString strStem = bluefilm::waferFileStem(run.wafer.id(), dtNow);
    QString strPath = QDir(strDir).filePath(strStem + QStringLiteral(".csv"));
    // 20261126 ZJH 同一个片号当天已经有文件（同一片又上了一次）：加序号，不盖掉前一份
    for (int nSuffix = 2; QFile::exists(strPath) && nSuffix < 1000; ++nSuffix) {
        strPath = QDir(strDir).filePath(QStringLiteral("%1_%2.csv").arg(strStem).arg(nSuffix));
    }
    QString strErr;
    if (!QDir().mkpath(strDir) || !writeFileAtomic(strPath, run.wafer.resultCsv(), strErr)) {
        postAlarm(QStringLiteral("%1 · %2 片 %3 的结果文件存不下：%4")
                      .arg(run.strStation, run.strShot, run.wafer.id(),
                           strErr.isEmpty() ? QStringLiteral("建不了目录 %1").arg(strDir) : strErr));
    } else {
        qCInfo(lcCore).noquote() << "片" << run.wafer.id() << "的结果文件：" << strPath;
    }
}

// 20261126 ZJH 一片结束
void AppController::endWaferLocked(FilmRun& run, const QString& strWhy) {
    if (!run.wafer.started()) {
        return;
    }
    const bluefilm::Wafer::Counts counts = run.wafer.counts();
    writeWaferCsvLocked(run);
    qCInfo(lcCore).noquote() << QStringLiteral(
                                    "%1 · %2 片 %3 结束（%4）：共 %5 颗，已取 %6，取失败 %7，不确定 %8，剩 %9 颗没取")
                                    .arg(run.strStation, run.strShot, run.wafer.id(), strWhy)
                                    .arg(counts.nTotal)
                                    .arg(counts.nPicked)
                                    .arg(counts.nFailed)
                                    .arg(counts.nUnsure)
                                    .arg(counts.nPending + counts.nGiven);
    // 20261126 ZJH 落盘文件不要了（这一片不再接着取）
    if (!run.strJournal.isEmpty()) {
        QFile::remove(run.strJournal);
    }
    run.wafer.clear();
    run.mapCorners.clear();
    run.bCsvWritten = false;
    run.bJournalAlarmed = false;
}

// 20261126 ZJH 所有片都结束
void AppController::endAllWafers(const QString& strWhy) {
    {
        std::lock_guard<std::mutex> lock(m_mutexFilm);
        for (auto& [nShotId, run] : m_mapFilm) {
            endWaferLocked(run, strWhy);
        }
        m_mapFilm.clear();
        // 20261126 ZJH 标定做到一半也不算了
        if (m_calibRun.bActive) {
            m_mapCalibNote.insert(m_calibRun.nCameraId, QStringLiteral("上一次标定没做完（%1）").arg(strWhy));
            m_calibRun.abort();
        }
    }
    filmChanged();
}

// 20261126 ZJH 开始生产前查阵列拍照位
bool AppController::arrayShotsReady(QString& strWhy) const {
    const Recipe recipe = doc()->mapRecipes.value(currentRecipeNo());
    for (const Station& station : doc()->project.listStations) {
        for (const Shot& shot : station.listShots) {
            if (shot.strPieces != s_strArray) {
                continue;
            }
            const QString strWho = QStringLiteral("%1 · %2").arg(station.strName, shot.strName);
            // 20261126 ZJH 只许一台相机、单拍（docs/09 B8）
            if (shot.acquire.listCameraIds.size() != 1 || shot.acquire.strMode != QStringLiteral("single")) {
                strWhy = QStringLiteral("%1 是阵列（拍角），只能用一台相机、单拍，不能启动").arg(strWho);
                return false;
            }
            // 20261126 ZJH 要有一个找晶粒的定位工具
            bool bLocator = false;
            for (const ToolEntry& tool : shot.listTools) {
                bLocator = bLocator || tool.strType == QStringLiteral("shape");
            }
            if (!bLocator) {
                strWhy =
                    QStringLiteral("%1 是阵列（拍角），要先加一个「轮廓匹配」在一颗晶粒上训练，不能启动").arg(strWho);
                return false;
            }
            // 20261126 ZJH 品种里行列数、间距要填好
            if (!recipe.mapArrays.value(shot.nId).isSet()) {
                strWhy = QStringLiteral("%1 是阵列（拍角），品种「%2」里行数、列数、行距、列距还没填好，不能启动")
                             .arg(strWho, recipe.strName);
                return false;
            }
            // 20261126 ZJH 没做九点标定：只有像素当量，推不出吸嘴轴位（docs/09 第 2 节）
            const Camera* pCamera = findCamera(doc()->project, shot.acquire.listCameraIds.first());
            if (!pCamera || !pCamera->calib.isValid()) {
                strWhy = QStringLiteral(
                             "%1 是阵列（拍角），%2还没做九点标定，不能启动："
                             "在调机状态让 PLC 发「标定开始」走完九个点")
                             .arg(strWho, pCamera ? pCamera->strName : QStringLiteral("相机"));
                return false;
            }
            // 20261126 ZJH 设了 PLC：当前轴位要有地址、回复数据的 4 个双字不能压到别的握手项
            QString strHs;
            if (plcSettings().isEnabled() && !plc::checkArrayHandshake(station.plcHandshake, strHs)) {
                strWhy = QStringLiteral("%1 的寄存器不对，不能启动：%2").arg(station.strName, strHs);
                return false;
            }
        }
    }
    return true;
}

// 20261126 ZJH 开始生产时把上次没取完的片接上
void AppController::restoreWafers() {
    if (!doc()) {
        return;
    }
    QStringList listAlarms;  // 20261126 ZJH 要报的警：放开锁以后再报（报警会叫界面刷新，界面回头要取片的状态）
    for (const Station& station : doc()->project.listStations) {
        for (const Shot& shot : station.listShots) {
            if (shot.strPieces != s_strArray) {
                continue;
            }
            const QString strPath =
                filmJournalPath(doc()->project.strName, m_session.projectDir(), station.nId, shot.nId);
            // 20261126 ZJH 现在的标定、吸嘴偏移、阵列尺寸、取料顺序：片是按哪一份算的要和它一样才接着给
            const QString strStampNow = stampOf(*doc(), currentRecipeNo(), shot);
            std::lock_guard<std::mutex> lock(m_mutexFilm);
            FilmRun& run = m_mapFilm[shot.nId];
            run.strProject = doc()->project.strName;
            run.strStation = station.strName;
            run.strShot = shot.strName;
            // 20261126 ZJH 软件没关过、片还在内存里：照内存里的接着取（最后给出的那颗不用记不确定）。
            // 停下来这一会儿在调机里改过标定、吸嘴偏移、阵列尺寸的：剩下的颗不能再按旧的给，这片结束（硬规则 9）
            if (run.wafer.started()) {
                if (run.wafer.stamp() != strStampNow) {
                    listAlarms << QStringLiteral(
                                      "%1 · %2 片 %3 还没取完，可%4改过了：剩下的不能再按原来的坐标给，"
                                      "这片结束，重新拍角")
                                      .arg(station.strName, shot.strName, run.wafer.id(),
                                           bluefilm::stampDiffText(run.wafer.stamp(), strStampNow));
                    endWaferLocked(run, QStringLiteral("标定、吸嘴偏移或阵列设置改过"));
                }
                continue;
            }
            if (!QFile::exists(strPath)) {
                continue;
            }
            QFile file(strPath);
            bluefilm::Wafer wafer;
            QList<int> listUnsure;
            QByteArray baRewrite;
            QString strErr;
            const bool bRead = file.open(QIODevice::ReadOnly);
            const QByteArray baJournal = bRead ? file.readAll() : QByteArray();
            file.close();
            if (!bRead || !wafer.restore(baJournal, listUnsure, baRewrite, strErr)) {
                // 20261126 ZJH 读不出来：这片接不上，文件改名留着备查，要重新拍角（不能猜）
                QFile::remove(strPath + QStringLiteral(".bad"));
                QFile::rename(strPath, strPath + QStringLiteral(".bad"));
                listAlarms << QStringLiteral("%1 · %2 上次没取完的片接不上（取料状态文件读不出来：%3）：重新拍角")
                                  .arg(station.strName, shot.strName, bRead ? strErr : file.errorString());
                continue;
            }
            // 20261126 ZJH 关着软件的时候换了品种：那一片不是现在这个品种的，不接
            if (wafer.recipeNo() != currentRecipeNo()) {
                qCInfo(lcCore).noquote() << station.strName << shot.strName << "上次的片" << wafer.id()
                                         << "是别的品种的，不接着取";
                QFile::remove(strPath);
                continue;
            }
            // 20261126 ZJH 关着软件前后（或者重开后还在调机时）重新标定过、改过吸嘴偏移、阵列尺寸：
            // 那一片是按旧的算的，不接（硬规则 9），报警让人知道要重新拍角
            if (wafer.stamp() != strStampNow) {
                listAlarms << QStringLiteral(
                                  "%1 · %2 上次没取完的片 %3（还剩 %4 颗）不接着取：%5改过了，"
                                  "原来的坐标不能再用，重新拍角")
                                  .arg(station.strName, shot.strName, wafer.id())
                                  .arg(wafer.remaining())
                                  .arg(bluefilm::stampDiffText(wafer.stamp(), strStampNow));
                QFile::remove(strPath);
                continue;
            }
            run.wafer = wafer;
            run.strJournal = strPath;
            run.nCameraId = shot.acquire.listCameraIds.value(0);
            // 20261126 ZJH 文件整个重写成读得出的样子（新记的不确定、去掉残行）；写不进这片的落盘文件作废
            QString strWriteErr;
            if (!baRewrite.isEmpty() && !bluefilm::writeJournalHeader(strPath, baRewrite, strWriteErr)) {
                voidFilmJournalLocked(run, strWriteErr);
            }
            const bluefilm::Wafer::Counts counts = wafer.counts();
            qCInfo(lcCore).noquote() << QStringLiteral("%1 · %2 接着取片 %3：已取 %4，取失败 %5，剩 %6 颗")
                                            .arg(station.strName, shot.strName, wafer.id())
                                            .arg(counts.nPicked)
                                            .arg(counts.nFailed)
                                            .arg(counts.nPending);
            // 20261126 ZJH 最后给出没确认的那颗（落盘文件最后一行没写完时还有下一颗）：记不确定、不再给，报警一次（硬规则 9）
            if (!listUnsure.isEmpty()) {
                QStringList listWhich;
                for (const int nUnsure : listUnsure) {
                    const bluefilm::Die& die = wafer.dice()[nUnsure - 1];
                    listWhich
                        << QStringLiteral("第 %1 颗（第 %2 行第 %3 列）").arg(nUnsure).arg(die.nRow).arg(die.nCol);
                }
                listAlarms << QStringLiteral(
                                  "%1 · %2 片 %3：软件重开前最后给出的%4不知道取没取走，"
                                  "记“不确定”、不再给，请人看一下")
                                  .arg(station.strName, shot.strName, wafer.id(), listWhich.join(QStringLiteral("、")));
            }
        }
    }
    for (const QString& strAlarm : listAlarms) {
        raiseAlarm(strAlarm);
    }
    filmChanged();
}

// ================================================================ 指令

// 20261126 ZJH 一条蓝膜指令
void AppController::dispatchFilm(const FilmJob& job, const FilmCapture& fnCapture) {
    // 20261128 ZJH 机器人取料的拍照位（docs/20 第 3.3 节）：取下一颗、取失败按件给；标定开始、拍角不收
    if (job.shot.strPieces == QStringLiteral("multi") && job.shot.multi.isRobot()) {
        if (job.command.nCode == plc::s_nCmdPickNext) {
            robotPickNext(job);
        } else if (job.command.nCode == plc::s_nCmdPickFail) {
            robotPickFail(job);
        } else {
            qCWarning(lcCore).noquote() << "PLC 对机器人取料的拍照号" << job.shot.nNo << "发了指令"
                                        << job.command.nSiteCode << "，回 −2（标定用对位标定 40 / 41）";
            replyFilm(job, shot_code::s_nBadParam);
        }
        return;
    }
    // 20261126 ZJH 不是阵列拍照位收到标定、拍角、取下一颗、取失败：参数错（docs/09 第 7.2 节）
    // 20261127 ZJH 例外：对位拍照位、机构是“相机移动”的，也用这套九点平移标定（docs/17 第 11 节），标定开始、走位完成照做
    const bool bAlignNine = job.shot.strPieces == QStringLiteral("align") && job.stationAlign.isMoving() &&
                            (job.command.nCode == plc::s_nCmdCalibStart || job.command.nCode == plc::s_nCmdCalibStep);
    if (job.shot.strPieces != s_strArray && !bAlignNine) {
        qCWarning(lcCore).noquote() << "PLC 对不是阵列（拍角）的拍照号" << job.shot.nNo << "发了指令"
                                    << job.command.nSiteCode << "，回 −2";
        replyFilm(job, shot_code::s_nBadParam);
        return;
    }
    // 20261126 ZJH 模拟蓝膜相机按 PLC 给的当前轴位出图（真相机不看这个量）
    if (job.command.bHasAxis) {
        setFilmSimAxis(job.ptAxis.x(), job.ptAxis.y());
        setAlignSimPose(job.ptAxis.x(), job.ptAxis.y(), job.dAxisT);  // 20261127 ZJH 对位模拟相机同理
    }
    switch (job.command.nCode) {
        case plc::s_nCmdCalibStart:
            filmCalibStart(job, fnCapture);
            break;
        case plc::s_nCmdCalibStep:
            filmCalibStep(job, fnCapture);
            break;
        case plc::s_nCmdCorner:
            filmCorner(job, fnCapture);
            break;
        case plc::s_nCmdPickNext:
            filmPickNext(job);
            break;
        case plc::s_nCmdPickFail:
            filmPickFail(job);
            break;
        default:
            replyFilm(job, -9);  // 20261126 ZJH 不该走到这里：不认识的明确回失败
            break;
    }
}

// 20261126 ZJH 标定开始：记下起点、排 9 个目标，拍一张看 Mark 找不找得到，回 101“请走到”第 1 个点
void AppController::filmCalibStart(const FilmJob& job, const FilmCapture& fnCapture) {
    const QString strWho = QStringLiteral("%1 · %2").arg(job.strStation, job.shot.strName);
    // 20261126 ZJH 工位没设当前轴位：不知道从哪走起
    if (!job.command.bHasAxis) {
        postAlarm(QStringLiteral("%1 收到标定开始，可这个工位还没设「当前轴位」的地址（回 −2）：到 PLC 指令清单页填")
                      .arg(strWho));
        replyFilm(job, shot_code::s_nBadParam);
        return;
    }
    // 20261126 ZJH 这台相机标定 Mark 的模板要训练过（调机的〔标定〕页）
    // 20261126 ZJH 训练过、之后又动了训练框的也不行（轮廓匹配会拒用过期的模板）：一样回 −8，说清要重新训练
    if (job.eMark != MarkState::Trained || job.camera.nId == 0) {
        postAlarm(
            QStringLiteral("%1 收到标定开始，可%2%3（回 −8）：到调机的〔标定〕页，把框拖到 Mark 上点〔训练标定 Mark〕")
                .arg(strWho, job.camera.strName,
                     job.eMark == MarkState::Stale ? QStringLiteral("标定 Mark 的模板要重新训练（训练框动过）")
                                                   : QStringLiteral("标定 Mark 的模板还没训练")));
        replyFilm(job, shot_code::s_nNotTrained);
        return;
    }
    {
        std::lock_guard<std::mutex> lock(m_mutexFilm);
        // 20261126 ZJH 上一次标定还没走完又来了标定开始：上一次作废，原始点照样存（成功失败都存）
        if (m_calibRun.bActive) {
            saveCalibCsv(m_calibRun, job.strProject, CameraCalib{}, false, QStringLiteral("还没走完又收到标定开始"));
            m_mapCalibNote.insert(m_calibRun.nCameraId, QStringLiteral("上一次标定没做完：又收到了标定开始"));
        }
        // 20261126 ZJH 有片正在取：先作废这片（日志写剩几颗没取）。用同一台相机的别的阵列拍照位上的片也一样
        for (auto& [nShotId, run] : m_mapFilm) {
            if (nShotId == job.shot.nId || (run.nCameraId != 0 && run.nCameraId == job.camera.nId)) {
                endWaferLocked(run, QStringLiteral("PLC 触发标定，这片作废"));
            }
        }
        // 20261126 ZJH 软件重开后还没开始生产：没取完的片只在落盘文件里，也作废（不然再开始生产会照旧标定接着给）
        const QString strJournal =
            filmJournalPath(job.strProject, job.strProjectDir, job.command.nStationId, job.shot.nId);
        if (QFile::exists(strJournal)) {
            qCInfo(lcCore).noquote() << strWho << "收到标定开始：上次没取完的片作废，落盘文件删掉";
            QFile::remove(strJournal);
        }
        m_calibRun.begin(job.command.nStationId, job.shot.nNo, job.camera.nId, job.ptAxis, job.camera.dCalibStepMm);
        m_mapCalibNote.remove(job.camera.nId);
    }
    filmChanged();
    const FilmDone fnDone = [this, job, strWho](const ShotResult* pResult, const ShotImages& images) {
        QPointF ptMark;
        QString strWhy;
        int nFailCode = shot_code::s_nGrabFailed;
        // 20261126 ZJH 没拍成（停了）、没图、Mark 没找到：标定不开始
        if (!filmMark(job, pResult, images, ptMark, strWhy, nFailCode)) {
            {
                std::lock_guard<std::mutex> lock(m_mutexFilm);
                m_calibRun.abort();
                m_mapCalibNote.insert(job.camera.nId, QStringLiteral("上一次标定没开始：%1").arg(strWhy));
            }
            filmChanged();
            if (pResult) {
                postAlarm(QStringLiteral("%1 标定开始：%2（回 %3）").arg(strWho, strWhy).arg(nFailCode));
            }
            replyFilm(job, nFailCode);
            return;
        }
        QPointF ptTarget;
        {
            std::lock_guard<std::mutex> lock(m_mutexFilm);
            // 20261126 ZJH 拍的这一会儿标定被别的指令作废了
            if (!m_calibRun.bActive || m_calibRun.nShotNo != job.shot.nNo ||
                m_calibRun.nStationId != job.command.nStationId) {
                replyFilm(job, shot_code::s_nBadParam);
                return;
            }
            m_calibRun.nImageWidth = images.first().image.width();
            m_calibRun.nImageHeight = images.first().image.height();
            ptTarget = m_calibRun.listTargets.first();
        }
        qCInfo(lcCore).noquote() << strWho << "九点标定开始：起点" << job.ptAxis.x() << job.ptAxis.y() << "，步长"
                                 << job.camera.dCalibStepMm << "mm";
        filmChanged();
        replyFilm(job, plc::s_nResultMoveTo, axisData(ptTarget, job.nDecimals));  // 20261126 ZJH 101 请走到
    };
    QString strErr;
    const int nCode = fnCapture(job, fnDone, strErr);
    // 20261126 ZJH 排不进、抓不了图
    if (nCode != 0) {
        {
            std::lock_guard<std::mutex> lock(m_mutexFilm);
            m_calibRun.abort();
            m_mapCalibNote.insert(job.camera.nId, QStringLiteral("上一次标定没开始：%1").arg(strErr));
        }
        qCWarning(lcCore).noquote() << strWho << "标定开始没拍成：" << strErr;
        filmChanged();
        replyFilm(job, nCode);
    }
}

// 20261126 ZJH 走位完成：核对到位、拍一张找 Mark、收一个点；没走完回 101 下一个点，走完了拟合、存进方案
void AppController::filmCalibStep(const FilmJob& job, const FilmCapture& fnCapture) {
    const QString strWho = QStringLiteral("%1 · %2").arg(job.strStation, job.shot.strName);
    // 20261126 ZJH 标定做不下去了：记原因、存原始点、作废（拿着 m_mutexFilm 调）
    const auto abortLocked = [this, job](const QString& strWhy) {
        saveCalibCsv(m_calibRun, job.strProject, CameraCalib{}, false, strWhy);
        m_mapCalibNote.insert(job.camera.nId, QStringLiteral("上一次标定失败：%1").arg(strWhy));
        m_calibRun.abort();
    };
    int nPoint = 0;  // 20261126 ZJH 这一次走的是第几点（从 1 起）
    {
        std::lock_guard<std::mutex> lock(m_mutexFilm);
        // 20261126 ZJH 没在标定中（或者不是这个拍照号开的标定）：参数错
        if (!m_calibRun.bActive || m_calibRun.nShotNo != job.shot.nNo ||
            m_calibRun.nStationId != job.command.nStationId || m_calibRun.finished() || !job.command.bHasAxis) {
            qCWarning(lcCore).noquote() << strWho << "没在标定中收到走位完成，回 −2";
            replyFilm(job, shot_code::s_nBadParam);
            return;
        }
        nPoint = m_calibRun.nextIndex() + 1;
        // 20261126 ZJH 没走到位：标定中止（硬规则 8：不拿没到位的点凑数）
        const double dOff = m_calibRun.offTarget(job.ptAxis);
        if (dOff > job.camera.dCalibTolMm) {
            const QPointF ptTarget = m_calibRun.listTargets[nPoint - 1];
            const QString strWhy =
                QStringLiteral("第 %1 点没走到位：该到 (%2, %3)，实到 (%4, %5)，差 %6 mm，超过到位容差 %7 mm")
                    .arg(nPoint)
                    .arg(ptTarget.x(), 0, 'f', 4)
                    .arg(ptTarget.y(), 0, 'f', 4)
                    .arg(job.ptAxis.x(), 0, 'f', 4)
                    .arg(job.ptAxis.y(), 0, 'f', 4)
                    .arg(dOff, 0, 'f', 4)
                    .arg(job.camera.dCalibTolMm);
            abortLocked(strWhy);
            postAlarm(QStringLiteral("%1 九点标定中止（回 −5）：%2").arg(strWho, strWhy));
            replyFilm(job, plc::s_nResultNotInPos);
            filmChanged();
            return;
        }
    }
    const FilmDone fnDone = [this, job, strWho, nPoint, abortLocked](const ShotResult* pResult,
                                                                     const ShotImages& images) {
        QPointF ptMark;
        QString strWhy;
        int nFailCode = shot_code::s_nGrabFailed;
        // 20261126 ZJH 先在图上找 Mark（不拿锁：要跑一遍轮廓匹配）
        const bool bMark = filmMark(job, pResult, images, ptMark, strWhy, nFailCode);
        std::unique_lock<std::mutex> lock(m_mutexFilm);
        // 20261126 ZJH 拍的这一会儿标定被别的指令作废了
        if (!m_calibRun.bActive || m_calibRun.nShotNo != job.shot.nNo ||
            m_calibRun.nStationId != job.command.nStationId || m_calibRun.nextIndex() + 1 != nPoint) {
            lock.unlock();
            replyFilm(job, shot_code::s_nBadParam);
            return;
        }
        // 20261126 ZJH 没拍成、Mark 没找到：标定中止
        if (!bMark) {
            const int nCode = nFailCode;
            strWhy = QStringLiteral("第 %1 点：%2").arg(nPoint).arg(strWhy);
            abortLocked(strWhy);
            lock.unlock();
            postAlarm(QStringLiteral("%1 九点标定中止（回 %2）：%3").arg(strWho).arg(nCode).arg(strWhy));
            filmChanged();
            replyFilm(job, nCode);
            return;
        }
        // 20261126 ZJH 图的大小中途变了：各点对不上
        if (images.first().image.width() != m_calibRun.nImageWidth ||
            images.first().image.height() != m_calibRun.nImageHeight) {
            strWhy = QStringLiteral("第 %1 点的图大小和前面的不一样").arg(nPoint);
            abortLocked(strWhy);
            lock.unlock();
            postAlarm(QStringLiteral("%1 九点标定中止（回 −7）：%2").arg(strWho, strWhy));
            filmChanged();
            replyFilm(job, shot_code::s_nCalcFailed);
            return;
        }
        m_calibRun.addPoint(job.ptAxis, ptMark);
        // 20261126 ZJH 还没走完：回下一个点
        if (!m_calibRun.finished()) {
            const QPointF ptNext = m_calibRun.listTargets[m_calibRun.nextIndex()];
            lock.unlock();
            filmChanged();
            replyFilm(job, plc::s_nResultMoveTo, axisData(ptNext, job.nDecimals));
            return;
        }
        // 20261126 ZJH 九个点走完：拟合；残差超限说清第几点
        CameraCalib calib;
        const bool bFit = bluefilm::fitCalib(m_calibRun.listPoints, m_calibRun.nImageWidth, m_calibRun.nImageHeight,
                                             job.camera.dCalibMaxResPx, calib, strWhy);
        calib.strTime = QDateTime::currentDateTime().toString(Qt::ISODate);
        saveCalibCsv(m_calibRun, job.strProject, calib, bFit, strWhy);
        m_calibRun.abort();
        if (!bFit) {
            m_mapCalibNote.insert(job.camera.nId, QStringLiteral("上一次标定失败：%1").arg(strWhy));
            lock.unlock();
            postAlarm(QStringLiteral("%1 九点标定没过（回 −7，原来的标定没动）：%2").arg(strWho, strWhy));
            filmChanged();
            replyFilm(job, shot_code::s_nCalcFailed);
            return;
        }
        lock.unlock();
        // 20261126 ZJH 存进方案（界面线程里：落盘、进撤销、记操作），存好了才回成功
        const auto fnStored = [this, job, strWho, calib](bool bOk, const QString& strErr) {
            {
                std::lock_guard<std::mutex> lockNote(m_mutexFilm);
                m_mapCalibNote.insert(
                    job.camera.nId,
                    bOk ? QStringLiteral("PLC 触发标定成功：整体 RMS %1 像素").arg(calib.dRmsPx, 0, 'f', 3)
                        : QStringLiteral("上一次标定没存下：%1").arg(strErr));
            }
            if (!bOk) {
                raiseAlarm(QStringLiteral("%1 九点标定算出来了，但没存进方案（回 −7）：%2").arg(strWho, strErr));
            }
            filmChanged();
            replyFilm(job, bOk ? shot_code::s_nOk : shot_code::s_nCalcFailed);
        };
        const int nCameraId = job.camera.nId;
        // 20261126 ZJH 排到界面线程时 PLC 那边可能已经等超时（界面卡住了）、收到的是 −4：那就不能再悄悄存进方案
        const qint64 nLatestMs = job.nArrivedMs + m_nPlcReplyTimeoutMs.load() - s_nStoreMarginMs;
        const auto fnStore = [this, nCameraId, calib, fnStored, nLatestMs] {
            if (QDateTime::currentMSecsSinceEpoch() > nLatestMs) {
                fnStored(false, QStringLiteral("界面忙，等到 PLC 那边已经按超时处理了，标定没存，重新标定一次"));
                return;
            }
            storeCalibByPlc(nCameraId, calib, fnStored);
        };
        if (QThread::currentThread() == thread()) {
            fnStore();
        } else {
            QMetaObject::invokeMethod(this, fnStore, Qt::QueuedConnection);
        }
    };
    QString strErr;
    const int nCode = fnCapture(job, fnDone, strErr);
    // 20261126 ZJH 排不进、抓不了图：标定中止
    if (nCode != 0) {
        {
            std::lock_guard<std::mutex> lock(m_mutexFilm);
            if (m_calibRun.bActive) {
                abortLocked(QStringLiteral("第 %1 点没拍成：%2").arg(nPoint).arg(strErr));
            }
        }
        postAlarm(QStringLiteral("%1 九点标定中止（回 %2）：第 %3 点没拍成，%4")
                      .arg(strWho)
                      .arg(nCode)
                      .arg(nPoint)
                      .arg(strErr));
        filmChanged();
        replyFilm(job, nCode);
    }
}

// 20261126 ZJH 标定结果存进方案
void AppController::storeCalibByPlc(int nCameraId, const CameraCalib& calib,
                                    std::function<void(bool, const QString&)> fnDone) {
    QString strErr;
    // 20261126 ZJH 不走 commit：PLC 触发的标定是机台动作，生产中也能存、不看登录级别、方案口令锁不拦（docs/09 第 2 节）；
    // 照样进撤销栈，调机里能撤销
    m_bInCommit = true;  // 20261126 ZJH 文档变化由这里自己收尾（不重开相机：标定不影响取图）
    const bool bOk = hasProject() && m_session.execute(
                                         QStringLiteral("PLC 触发标定"),
                                         [&](Document& docEdit, QString& strWhy) {
                                             Camera* pCamera = findCamera(docEdit.project, nCameraId);
                                             if (!pCamera) {
                                                 strWhy = QStringLiteral("相机不存在");
                                                 return false;
                                             }
                                             pCamera->calib = calib;
                                             return true;
                                         },
                                         strErr);
    m_bInCommit = false;
    if (!bOk) {
        fnDone(false, strErr.isEmpty() ? QStringLiteral("没有打开方案") : strErr);
        return;
    }
    // 20261126 ZJH 马上落盘：回了成功以后断电，重开要还是新标定。
    // 存不下：回的是失败，内存里的方案也撤回原来的标定（“失败不动原来的标定”）
    if (!m_session.flush(strErr)) {
        m_bInCommit = true;
        m_session.undo();
        m_bInCommit = false;
        recompute();
        Q_EMIT changed();
        fnDone(false, QStringLiteral("方案保存失败：%1").arg(strErr));
        return;
    }
    logOp(QStringLiteral("PLC 触发标定"));
    if (m_bRunning) {
        // 20261126 ZJH 生产中：各工位、派活表换成新快照，下一拍（拍角）就按新标定算
        const auto pSnapshot = m_session.snapshot();
        for (auto& [nStationId, pRunner] : m_mapRunners) {
            pRunner->setDocument(pSnapshot, currentRecipeNo());
        }
        {
            std::lock_guard<std::mutex> lockRoute(m_mutexRoute);
            if (m_pRoute) {
                m_pRoute->pDoc = pSnapshot;
            }
        }
        m_bChangedWhileRunning = true;
    } else {
        recompute();
    }
    Q_EMIT changed();
    Q_EMIT toast(QStringLiteral("九点标定存好了：整体 RMS %1 像素").arg(calib.dRmsPx, 0, 'f', 3));
    fnDone(true, QString());
}

// 20261126 ZJH PLC 触发标定时的一拍：找 Mark
bool AppController::filmMark(const FilmJob& job, const ShotResult* pResult, const ShotImages& images, QPointF& ptOut,
                             QString& strWhy, int& nCodeOut) {
    // 20261126 ZJH 没拍成（停了）
    if (!pResult) {
        strWhy = QStringLiteral("没拍成");
        nCodeOut = shot_code::s_nGrabFailed;
        return false;
    }
    // 20261126 ZJH 没有图（相机没给）：码照这一拍的
    if (images.isEmpty() || images.first().isNull()) {
        strWhy = pResult->strReason.isEmpty() ? QStringLiteral("相机没给出图") : pResult->strReason;
        nCodeOut = failCodeOf(*pResult, shot_code::s_nGrabFailed);
        return false;
    }
    QList<Graphic> listGraphics;
    int nStatus = tool_status::s_nOk;
    const bool bFound = findCalibMark(job.jsonMark, job.mapMarkModels, images, ptOut, strWhy, &listGraphics, &nStatus);
    // 20261126 ZJH 这张图放到标定页上：人看得到 Mark 找得对不对
    setCalibView(job.camera.nId, images.first(), listGraphics,
                 bFound ? QStringLiteral("PLC 触发标定拍的：Mark 在 (%1, %2) 像素")
                              .arg(ptOut.x(), 0, 'f', 2)
                              .arg(ptOut.y(), 0, 'f', 2)
                        : strWhy);
    if (!bFound) {
        // 20261126 ZJH 模板没训练 / 过期 −8、超时 −4、算错了 −7，其余是没找到 −6
        nCodeOut = nStatus == tool_status::s_nNotTrained
                       ? shot_code::s_nNotTrained
                       : (nStatus == tool_status::s_nTimeout
                              ? shot_code::s_nTimeout
                              : (nStatus == tool_status::s_nCalcFailed ? shot_code::s_nCalcFailed
                                                                       : shot_code::s_nLocateFailed));
    }
    return bFound;
}

// 20261126 ZJH 标定的原始点存 CSV
void AppController::saveCalibCsv(const bluefilm::CalibRun& run, const QString& strProject, const CameraCalib& calib,
                                 bool bOk, const QString& strWhy) {
    const QDateTime dtNow = QDateTime::currentDateTime();
    // 20261126 ZJH <数据根>/calib/<日期>/<方案名>_<拍照号>_<时间>.csv
    const QString strDir =
        QDir(m_strDataRoot).filePath(QStringLiteral("calib/%1").arg(dtNow.toString(QStringLiteral("yyyyMMdd"))));
    const QString strPath = QDir(strDir).filePath(QStringLiteral("%1_%2_%3.csv")
                                                      .arg(bluefilm::waferFileStem(strProject, dtNow))
                                                      .arg(run.nShotNo)
                                                      .arg(dtNow.toString(QStringLiteral("HHmmss_zzz"))));
    QString strErr;
    if (!QDir().mkpath(strDir) || !writeFileAtomic(strPath, bluefilm::calibCsv(run, calib, bOk, strWhy), strErr)) {
        qCWarning(lcCore).noquote() << "标定的原始点没存下：" << strPath << strErr;
    }
}

// 20261126 ZJH 拍角：角 1 开始新的一片；找角上那颗、换成吸嘴轴位；该拍的角拍全了就定阵列、核对
void AppController::filmCorner(const FilmJob& job, const FilmCapture& fnCapture) {
    const QString strWho = QStringLiteral("%1 · %2").arg(job.strStation, job.shot.strName);
    const int nCorner = job.command.nParam2;  // 20261126 ZJH 角号
    // 20261126 ZJH 角号不对、这个阵列用不着这个角（只有 1 行不拍角 3、没开核对不拍角 4）：参数错
    if (nCorner < 1 || nCorner > 4 || !job.command.bHasAxis ||
        (job.recipe.isSet() && !bluefilm::cornersNeeded(job.recipe, job.shot.array).contains(nCorner))) {
        qCWarning(lcCore).noquote() << strWho << "拍角的角号" << nCorner << "不对（或者这个工位没设当前轴位），回 −2";
        replyFilm(job, shot_code::s_nBadParam);
        return;
    }
    // 20261126 ZJH 品种里阵列没填、相机没做九点标定：定不了阵列（开始生产时拦过，这里防一手）
    if (!job.recipe.isSet() || !job.camera.calib.isValid()) {
        postAlarm(QStringLiteral("%1 收到拍角，可%2（回 −8）")
                      .arg(strWho, !job.recipe.isSet() ? QStringLiteral("品种里行数、列数、间距还没填好")
                                                       : QStringLiteral("相机还没做九点标定")));
        replyFilm(job, shot_code::s_nNotTrained);
        return;
    }
    const QDateTime dtNow = QDateTime::currentDateTime();
    {
        std::lock_guard<std::mutex> lock(m_mutexFilm);
        // 20261126 ZJH 标定做到一半来了拍角：标定作废（不能拿半截标定接着走）
        if (m_calibRun.bActive && m_calibRun.nStationId == job.command.nStationId) {
            saveCalibCsv(m_calibRun, job.strProject, CameraCalib{}, false, QStringLiteral("标定中收到拍角"));
            m_mapCalibNote.insert(m_calibRun.nCameraId, QStringLiteral("上一次标定没做完：中途收到拍角"));
            m_calibRun.abort();
            postAlarm(QStringLiteral("%1 九点标定还没走完就收到拍角，标定作废").arg(strWho));
        }
        FilmRun& run = m_mapFilm[job.shot.nId];
        if (nCorner == 1) {
            // 20261126 ZJH 角 1 = 新的一片：上一片清掉（没取完的日志写剩几颗）；片号读序列号，没给用“日期_时间”
            endWaferLocked(run, QStringLiteral("新的一片开始"));
            run = FilmRun{};
            run.strProject = job.strProject;
            run.strStation = job.strStation;
            run.strShot = job.shot.strName;
            run.nCameraId = job.camera.nId;
            run.strJournal = filmJournalPath(job.strProject, job.strProjectDir, job.command.nStationId, job.shot.nId);
            run.wafer.begin(job.command.strSerial.isEmpty() ? bluefilm::waferIdFromTime(dtNow) : job.command.strSerial,
                            dtNow, job.nRecipeNo, job.recipe, job.shot.array);
            // 20261126 ZJH 这一片按哪一份标定、吸嘴偏移、阵列尺寸算的：再开始生产、软件重开时拿来比
            run.wafer.setStamp(bluefilm::waferStamp(job.camera, job.recipe, job.shot.array));
        } else if (!run.wafer.started() || run.wafer.ready()) {
            // 20261126 ZJH 角没按 1 起拍；或者这片已经定好了（要重拍从角 1 起）
            qCWarning(lcCore).noquote() << strWho << "拍角" << nCorner
                                        << (run.wafer.ready() ? "：这片阵列已经定好，要重拍从角 1 起，回 −2"
                                                              : "：要先拍角 1，回 −2");
            replyFilm(job, shot_code::s_nBadParam);
            return;
        }
    }
    filmChanged();
    const FilmDone fnDone =
        [this, job, strWho, nCorner](const ShotResult* pResult, const ShotImages& images) {
            // 20261126 ZJH 没拍成（停了）、没检成（没训练、超时、没图）
            if (!pResult || pResult->nCode < 0 || !pResult->bArray) {
                const int nCode = pResult ? failCodeOf(*pResult, shot_code::s_nCalcFailed) : shot_code::s_nGrabFailed;
                qCWarning(lcCore).noquote() << strWho << "拍角" << nCorner << "没检成，回" << nCode
                                            << (pResult ? pResult->strReason : QStringLiteral("停了"));
                replyFilm(job, nCode);
                return;
            }
            std::unique_lock<std::mutex> lock(m_mutexFilm);
            const auto it = m_mapFilm.find(job.shot.nId);
            // 20261126 ZJH 拍的这一会儿片被清掉了（换品种、标定）
            if (it == m_mapFilm.end() || !it->second.wafer.started() || it->second.wafer.ready()) {
                lock.unlock();
                replyFilm(job, shot_code::s_nBadParam);
                return;
            }
            FilmRun& run = it->second;
            CornerView view;
            view.nCorner = nCorner;
            view.listDice = pResult->listArrayDice;
            view.frame = images.isEmpty() ? Frame{} : images.first();
            view.pick = bluefilm::pickCornerDie(view.listDice, pResult->nImageWidth, pResult->nImageHeight, job.camera,
                                                run.wafer.recipe(), nCorner, job.ptAxis, job.shot.array.nMaxFind);
            run.mapCorners.insert(nCorner, view);
            // 20261126 ZJH 一颗都没找到、角上那颗贴着视野边、找到的到了上限（可能没找全）：回 −6；图大小和标定时不一样：回 −7
            if (view.pick.eStatus != bluefilm::CornerStatus::Ok) {
                const int nCode = view.pick.eStatus == bluefilm::CornerStatus::BadImage ? shot_code::s_nCalcFailed
                                                                                        : shot_code::s_nLocateFailed;
                lock.unlock();
                postAlarm(QStringLiteral("%1 拍角 %2 没成（回 %3）：%4")
                              .arg(strWho)
                              .arg(nCorner)
                              .arg(nCode)
                              .arg(view.pick.strWhy));
                filmChanged();
                replyFilm(job, nCode);
                return;
            }
            run.wafer.setCorner(nCorner, view.pick.ptNozzle, view.pick.ptLocalPitch);
            const QList<qint32> listData =
                axisData(view.pick.ptNozzle, job.nDecimals);  // 20261126 ZJH 这个角的吸嘴轴位
            int nCode = shot_code::s_nOk;
            QString strAlarm;
            // 20261126 ZJH 该拍的角拍全了：三点定阵列、核对
            if (run.wafer.cornersComplete()) {
                const bluefilm::ArraySolve solve = run.wafer.finalize();
                if (!solve.bOk) {
                    nCode = shot_code::s_nCalcFailed;
                    strAlarm = QStringLiteral("%1 片 %2 的阵列核对没过（回 −7），这片不给取：%3")
                                   .arg(strWho, run.wafer.id(), solve.strWhy);
                } else {
                    // 20261126 ZJH 阵列定好：落盘一次（断电重开接着取）
                    QString strErr;
                    if (!QDir().mkpath(QFileInfo(run.strJournal).absolutePath()) ||
                        !bluefilm::writeJournalHeader(run.strJournal, run.wafer.journalHeader(), strErr)) {
                        voidFilmJournalLocked(run, strErr.isEmpty() ? QStringLiteral("建不了目录") : strErr);
                    }
                    qCInfo(lcCore).noquote()
                        << QStringLiteral(
                               "%1 片 %2 阵列定好了：%3 行 × %4 列，行距 %5、列距 %6 mm，夹角 %7°，角 4 差 %8 mm")
                               .arg(strWho, run.wafer.id())
                               .arg(solve.grid.nRows)
                               .arg(solve.grid.nCols)
                               .arg(solve.dPitchRow, 0, 'f', 4)
                               .arg(solve.dPitchCol, 0, 'f', 4)
                               .arg(solve.dAngleDeg, 0, 'f', 2)
                               .arg(solve.dCorner4Diff, 0, 'f', 4);
                }
            }
            lock.unlock();
            if (!strAlarm.isEmpty()) {
                postAlarm(strAlarm);
            }
            filmChanged();
            replyFilm(job, nCode, listData);
        };
    QString strErr;
    const int nCode = fnCapture(job, fnDone, strErr);
    // 20261126 ZJH 排不进
    if (nCode != 0) {
        qCWarning(lcCore).noquote() << strWho << "拍角" << nCorner << "没拍成：" << strErr;
        replyFilm(job, nCode);
    }
}

// 20261126 ZJH 取下一颗
void AppController::filmPickNext(const FilmJob& job) {
    const QDateTime dtNow = QDateTime::currentDateTime();
    bluefilm::Die die;
    int nRemain = 0;
    int nCode = bluefilm::pick_code::s_nNotReady;  // 20261126 ZJH 没有片：阵列没定好
    {
        std::lock_guard<std::mutex> lock(m_mutexFilm);
        const auto it = m_mapFilm.find(job.shot.nId);
        if (it != m_mapFilm.end()) {
            FilmRun& run = it->second;
            QByteArray baJournal;
            nCode = run.wafer.next(dtNow, die, nRemain, baJournal);
            appendFilmJournalLocked(run, baJournal);
            // 20261126 ZJH 取完了：这一片的结果文件现在就写（片和落盘文件留着，界面还要看；下一片开始时清）
            if (nCode == bluefilm::pick_code::s_nDone && !run.bCsvWritten) {
                const bluefilm::Wafer::Counts counts = run.wafer.counts();
                writeWaferCsvLocked(run);
                qCInfo(lcCore).noquote() << QStringLiteral(
                                                "%1 · %2 片 %3 取完了：共 %4 颗，已取 %5，取失败 %6，不确定 %7")
                                                .arg(run.strStation, run.strShot, run.wafer.id())
                                                .arg(counts.nTotal)
                                                .arg(counts.nPicked)
                                                .arg(counts.nFailed)
                                                .arg(counts.nUnsure);
            }
        }
    }
    filmChanged();
    // 20261126 ZJH 回复区四个双字：晶粒号、X、Y、剩几颗（没给出时全 0，PLC 不会读到上一颗的坐标）
    QList<qint32> listData{0, 0, 0, 0};
    if (nCode == bluefilm::pick_code::s_nOk) {
        listData = {die.nNo, plc::scaledValue(die.ptAxis.x(), job.nDecimals),
                    plc::scaledValue(die.ptAxis.y(), job.nDecimals), nRemain};
    }
    replyFilm(job, nCode, listData);
}

// 20261126 ZJH 取失败
void AppController::filmPickFail(const FilmJob& job) {
    int nCode = bluefilm::pick_code::s_nNotReady;
    {
        std::lock_guard<std::mutex> lock(m_mutexFilm);
        const auto it = m_mapFilm.find(job.shot.nId);
        if (it != m_mapFilm.end()) {
            QByteArray baJournal;
            nCode = it->second.wafer.fail(job.command.nParam2, QDateTime::currentDateTime(), baJournal);
            appendFilmJournalLocked(it->second, baJournal);
        }
    }
    if (nCode != bluefilm::pick_code::s_nOk) {
        qCWarning(lcCore).noquote() << job.strStation << job.shot.strName << "取失败的晶粒号" << job.command.nParam2
                                    << "不是最近给出的那颗（或者阵列没定好），回" << nCode;
    }
    filmChanged();
    replyFilm(job, nCode);
}

// 20261126 ZJH 没在生产时的标定：界面线程里当场抓、当场算
void AppController::handleFilmSetup(const comm::PlcCommand& command, const comm::ICommandSink::ReplyFn& fnReply,
                                    qint64 nArrivedMs) {
    comm::PlcReply reply;
    reply.nResult = shot_code::s_nGrabFailed;
    // 20261126 ZJH 排过来这一会儿开始生产了（或者正在开始）、停线没复位、正在训练、没有方案，或者不是标定指令：回 −3
    // 20261126 ZJH 对位标定的两条指令（docs/17）同样在调机状态受理
    const bool bAlignCalib = command.nCode == plc::s_nCmdAlignCalibStart || command.nCode == plc::s_nCmdAlignCalibStep;
    if (m_bRunning || m_bStarting || lineStopped() || m_bBusy || !doc() ||
        (command.nCode != plc::s_nCmdCalibStart && command.nCode != plc::s_nCmdCalibStep && !bAlignCalib)) {
        fnReply(reply);
        return;
    }
    // 20261126 ZJH 界面卡住了，排到这里时 PLC 那边已经等超时、收到了 −4：这一步不能再做
    // （不然标定在 PLC 不知道的情况下往前走了一点）
    if (QDateTime::currentMSecsSinceEpoch() > nArrivedMs + m_nPlcReplyTimeoutMs.load() - s_nStoreMarginMs) {
        qCWarning(lcCore).noquote() << "PLC 触发的标定指令" << command.nSiteCode << "排到界面线程时已经超时，没做";
        reply.nResult = shot_code::s_nTimeout;
        fnReply(reply);
        return;
    }
    FilmJob job;
    if (!makeFilmJob(*doc(), currentRecipeNo(), plcSettings().nDecimals, command, fnReply, job)) {
        reply.nResult = shot_code::s_nBadParam;  // 20261126 ZJH 拍照号不存在
        fnReply(reply);
        return;
    }
    job.strProjectDir = m_session.projectDir();
    job.nArrivedMs = nArrivedMs;
    const FilmCapture fnCapture = [this](const FilmJob& jobNow, FilmDone fnDone, QString& strErr) {
        QString strIgnored;
        setLive(false, strIgnored);  // 20261126 ZJH 实时开着就关掉（相机要软触发拍一张）
        // 20261128 ZJH 只看这个拍照位用的相机
        if (!ensureCameras(shotCameraIds(jobNow.shot), strErr)) {
            return shot_code::s_nGrabFailed;
        }
        std::optional<ParamSet> optSource;  // 20261126 ZJH 图像源参数（曝光、增益）
        for (const ToolEntry& tool : jobNow.shot.listTools) {
            if (tool.strType == QStringLiteral("source")) {
                optSource = paramsOf(tool);
                break;
            }
        }
        ShotImages images;
        // 20261127 ZJH 对位拍照位：只取要标的那一台相机（按相机分段的拍照位，第一个图像源只管第一台，
        // 照老办法取不到第二台的图，第二台就标不了；评审发现）
        if (jobNow.shot.strPieces == QStringLiteral("align")) {
            if (!grabCameraOfShot(jobNow.shot, jobNow.camera.nId, images, strErr)) {
                return shot_code::s_nGrabFailed;
            }
        } else if (!m_pCameras->grab(jobNow.shot, optSource ? &*optSource : nullptr,
                                     camerasGrabTimeoutMs(doc()->project, jobNow.shot.acquire.listCameraIds), images,
                                     strErr)) {
            return shot_code::s_nGrabFailed;
        }
        // 20261126 ZJH 只要图：拍照位的工具不跑、图也不钉到拍照位上（找 Mark 用相机下面的模板，图显示在标定页）
        ShotResult result;
        result.nCode = shot_code::s_nOk;
        fnDone(&result, images);
        return 0;
    };
    // 20261126 ZJH 对位标定：补上对位要用的东西（标的是哪台相机）再派
    if (bAlignCalib) {
        if (!prepareAlignJob(*doc(), job)) {
            reply.nResult = shot_code::s_nBadParam;  // 20261126 ZJH 相机号不对
            fnReply(reply);
            return;
        }
        dispatchAlign(job, fnCapture);
        return;
    }
    dispatchFilm(job, fnCapture);
}

}  // namespace gw
