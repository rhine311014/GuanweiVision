// 20261126 ZJH 界面控制器的对位部分（docs/17）：品种里的对位参数和示教、PLC 触发的对位标定、「对位」算补偿回 PLC、记录。
// 计算在内核 gw/core/Align 和 gw/tools/AlignSolver 里，这里只管把指令、图、方案、文件接起来。
//
// 线程：三条对位指令在通讯线程里派（和检测、蓝膜一样，界面卡住也照样回）；都要拍图，排给工位运行器，做完在工作线程里回
// （没在生产时的对位标定在界面线程里当场抓图做）。对位标定的过程、最近一次对位的结果由 m_mutexFilm 保护。
// 对位标定的结果存进方案在界面线程里做。
#include "AppController.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QThread>
#include <cmath>

#include "gw/acq/AlignSimCam.h"
#include "gw/core/AtomicFile.h"
#include "gw/core/Log.h"
#include "gw/core/PlcMap.h"
#include "gw/tools/AlignSolver.h"

namespace gw {

namespace {

const QString s_strAlign = QStringLiteral("align");  // 20261126 ZJH 「一张图几件」= 对位

constexpr int s_nStoreMarginMs = 500;  // 20261126 ZJH 存标定要赶在 PLC 等超时之前这么久做完，来不及就不存

// 20261126 ZJH 位姿写成回复数据的三个双字（X、Y 毫米 ×10ⁿ，θ 度 ×10ⁿ）
QList<qint32> poseData(double dX, double dY, double dT, int nDecimals) {
    return {plc::scaledValue(dX, nDecimals), plc::scaledValue(dY, nDecimals), plc::scaledValue(dT, nDecimals)};
}

// 20261126 ZJH 这一拍的图里哪一张是这台相机的；没有返回空
const Frame* frameOfCamera(const ShotImages& images, int nCameraId) {
    for (const Frame& frame : images) {
        if (frame.nCameraId == nCameraId) {
            return &frame;
        }
    }
    return nullptr;
}

// 20261126 ZJH 方案名当文件名用：Windows 文件名不许的字符换成下划线
QString fileStem(const QString& strName) {
    return bluefilm::waferFileStem(strName, QDateTime::currentDateTime());
}

}  // namespace

// ================================================================ 调机：设置和示教

// 20261126 ZJH 当前品种里某个对位拍照位的对位参数
AlignRecipe AppController::alignRecipe(int nShotId) const {
    return doc() ? doc()->mapRecipes.value(currentRecipeNo()).mapAligns.value(nShotId) : AlignRecipe{};
}

// 20261126 ZJH 改当前拍照位、当前品种的容差、最大补偿量、偏置、形状容差
bool AppController::setAlignRecipe(const AlignRecipe& recipe, QString& strErr) {
    const int nShotId = m_nShotId;
    const int nRecipeNo = currentRecipeNo();
    if (!align::checkRecipe(recipe, strErr)) {
        return false;
    }
    return commit(
        QStringLiteral("改对位参数"),
        [&](Document& docEdit, QString& strWhy) {
            const auto it = docEdit.mapRecipes.find(nRecipeNo);
            if (it == docEdit.mapRecipes.end() || !findShot(std::as_const(docEdit.project), nShotId)) {
                strWhy = QStringLiteral("没选中拍照位或品种");
                return false;
            }
            // 20261126 ZJH 示教的目标不从这里改（只有〔把现在这张图记成目标〕能动它）
            AlignRecipe recipeNew = recipe;
            const AlignRecipe recipeOld = it->mapAligns.value(nShotId);
            recipeNew.listTargets = recipeOld.listTargets;
            recipeNew.strTaughtTime = recipeOld.strTaughtTime;
            it->mapAligns.insert(nShotId, recipeNew);
            return true;
        },
        strErr, QStringLiteral("alignRecipe:%1:%2").arg(nRecipeNo).arg(nShotId));
}

// 20261127 ZJH 当前拍照位的对位设置：机构、拍几个位置
bool AppController::setShotAlign(const AlignSetting& setting, QString& strErr) {
    return setShotAlign(m_nShotId, setting, strErr);  // 20261128 ZJH 和指定拍照位走同一条路
}

// 20261128 ZJH 指定拍照位的对位设置（系统设置的平台类型页）
bool AppController::setShotAlign(int nShotId, const AlignSetting& setting, QString& strErr) {
    const int nId = nShotId;
    if ((setting.strMount != QStringLiteral("fixed") && setting.strMount != QStringLiteral("moving")) ||
        setting.nPositions < 1 || setting.nPositions > align::s_nMaxPoints ||
        setting.listToolIds.size() > align::s_nMaxPoints) {
        strErr = QStringLiteral("对位设置不对：机构只认“相机固定”“相机移动”，拍 1 ~ %1 个位置，对位点最多 %1 个")
                     .arg(align::s_nMaxPoints);
        return false;
    }
    // 20261128 ZJH 平台（docs/20 第 2 节）：XYθ 或 UVW；UVW 的三根轴要定得住平台，回什么只认两种
    if (setting.strStage != QStringLiteral("xyt") && setting.strStage != QStringLiteral("uvw")) {
        strErr = QStringLiteral("平台只认“XYθ”“UVW”");
        return false;
    }
    if (setting.strUvwReply != QStringLiteral("delta") && setting.strUvwReply != QStringLiteral("target")) {
        strErr = QStringLiteral("UVW 回什么只认“还要走多少”“走到哪”");
        return false;
    }
    if (setting.strStage == QStringLiteral("uvw") && !uvw::checkAxes(setting.listUvw, strErr)) {
        return false;
    }
    return commit(
        QStringLiteral("改对位设置"),
        [&](Document& docEdit, QString& strWhy) {
            Shot* pShot = findShot(docEdit.project, nId);
            if (!pShot) {
                strWhy = QStringLiteral("没选中拍照位");
                return false;
            }
            pShot->alignment = setting;
            return true;
        },
        strErr, QStringLiteral("alignSetting:%1").arg(nId));
}

// 20261126 ZJH 示教：钉图上各对位点现在的位置记成目标
bool AppController::teachAlignTarget(QString& strErr, int nPosition) {
    const Shot* pShot = currentShot();
    const ShotResult* pResult = result();
    const ShotImages* pImages = pinned();
    if (!pShot || pShot->strPieces != s_strAlign) {
        strErr = QStringLiteral("当前拍照位不是对位拍照位");
        return false;
    }
    if (!pResult || !pImages || pImages->isEmpty()) {
        strErr = QStringLiteral("还没有图：把对好的产品放到位，先〔抓一帧〕");
        return false;
    }
    QList<align::Point> listPoints;
    int nCode = 0;
    // 20261126 ZJH 有对位点没找到：不能拿不全的点当目标
    if (!align::pointsOf(*pShot, *pResult, pImages->first().nCameraId, listPoints, nCode, strErr)) {
        strErr = QStringLiteral("这张图记不了目标：%1").arg(strErr);
        return false;
    }
    const int nShotId = pShot->nId;
    const int nRecipeNo = currentRecipeNo();
    // 20261127 ZJH 各对位点带上工具现在的指纹：以后重新训练、挪了定位点，这次示教就不作数
    align::stampPoints(listPoints, align::toolStamps(doc()->mapRecipes.value(nRecipeNo), align::pointToolIds(*pShot)));
    QList<AlignTarget> listTargets;
    QString strWhat;  // 20261127 ZJH 操作记录里写的
    if (pShot->alignment.isMoving()) {
        // 20261127 ZJH 相机移动的机构：这张图是第几个位置拍的、拍的时候相机停在哪都要知道
        if (nPosition < 1 || nPosition > pShot->alignment.nPositions) {
            strErr = QStringLiteral("位置号要在 1 ~ %1 之间").arg(pShot->alignment.nPositions);
            return false;
        }
        if (listPoints.size() * pShot->alignment.nPositions > align::s_nMaxPoints) {
            strErr = QStringLiteral("对位点一共 %1 个（%2 个位置 × 每个位置 %3 个），最多 %4 个")
                         .arg(listPoints.size() * pShot->alignment.nPositions)
                         .arg(pShot->alignment.nPositions)
                         .arg(listPoints.size())
                         .arg(align::s_nMaxPoints);
            return false;
        }
        const auto itPose = m_mapPinnedPose.constFind(nShotId);
        if (itPose == m_mapPinnedPose.constEnd()) {
            strErr = QStringLiteral(
                "抓这张图的时候没读到 PLC 的当前轴位（相机移动的机构要知道相机停在哪）："
                "连上 PLC、让它把当前轴位写好，再〔抓一帧〕");
            return false;
        }
        listTargets = align::replacePosition(
            alignRecipe(nShotId).listTargets,
            align::targetsOfPosition(listPoints, nPosition, QPointF(itPose->dX, itPose->dY)), nPosition);
        strWhat = QStringLiteral("示教对位目标（%1，位置 %2，%3 个对位点）")
                      .arg(pShot->strName)
                      .arg(nPosition)
                      .arg(listPoints.size());
    } else {
        listTargets = align::targetsOf(listPoints);
        strWhat = QStringLiteral("示教对位目标（%1，%2 个对位点）").arg(pShot->strName).arg(listTargets.size());
    }
    const QString strTime = QDateTime::currentDateTime().toString(Qt::ISODate);
    if (!commit(
            QStringLiteral("示教对位目标"),
            [&](Document& docEdit, QString& strWhy) {
                const auto it = docEdit.mapRecipes.find(nRecipeNo);
                if (it == docEdit.mapRecipes.end()) {
                    strWhy = QStringLiteral("品种不存在");
                    return false;
                }
                AlignRecipe recipe = it->mapAligns.value(nShotId);
                recipe.listTargets = listTargets;
                recipe.strTaughtTime = strTime;
                it->mapAligns.insert(nShotId, recipe);
                return true;
            },
            strErr)) {
        return false;
    }
    logOp(strWhat);
    return true;
}

// 20261126 ZJH 改一台相机对位标定的旋转步距、角度到位容差
bool AppController::setCameraAlign(int nCameraId, double dRotDeg, double dTolDeg, QString& strErr) {
    // 20261127 ZJH 旋转步距不到 0.1°：Mark 转的角度和轮廓匹配量角度的误差一个量级，分不出平台往哪边转（评审发现）
    if (!std::isfinite(dRotDeg) || !std::isfinite(dTolDeg) || dRotDeg < 0.1 || dRotDeg > 45 || dTolDeg <= 0) {
        strErr = QStringLiteral("对位标定设置不对：旋转步距要在 0.1 ~ 45 度之间，角度到位容差要大于 0");
        return false;
    }
    return commit(
        QStringLiteral("改对位标定设置"),
        [&](Document& docEdit, QString& strWhy) {
            Camera* pCamera = findCamera(docEdit.project, nCameraId);
            if (!pCamera) {
                strWhy = QStringLiteral("相机不存在");
                return false;
            }
            pCamera->dAlignRotDeg = dRotDeg;
            pCamera->dAlignTolDeg = dTolDeg;
            return true;
        },
        strErr, QStringLiteral("cameraAlign:%1").arg(nCameraId));
}

// 20261126 ZJH 清掉对位标定
bool AppController::clearAlignCalib(int nCameraId, QString& strErr) {
    return commit(
        QStringLiteral("清掉对位标定"),
        [&](Document& docEdit, QString& strWhy) {
            Camera* pCamera = findCamera(docEdit.project, nCameraId);
            if (!pCamera) {
                strWhy = QStringLiteral("相机不存在");
                return false;
            }
            pCamera->align = AlignCalib{};
            return true;
        },
        strErr);
}

// 20261126 ZJH 从 PLC 读这个工位现在的轴位、角度
bool AppController::readStagePose(const Station& station, align::StagePose& poseOut) const {
    const PlcHandshake& hs = station.plcHandshake;
    // 20261126 ZJH 没设 PLC、工位没设当前轴位：读不了
    if (hs.nAxis < 0 || !plcSettings().isEnabled()) {
        return false;
    }
    QList<quint16> listWords;
    QString strErr;
    if (!readPlcWords(station.nPlcBase + hs.nAxis, plc::s_nAxisWords, listWords, strErr) ||
        listWords.size() < plc::s_nAxisWords) {
        return false;  // 20261126 ZJH PLC 没连上
    }
    const int nDecimals = plcSettings().nDecimals;
    poseOut.dX = plc::unscaledValue(plc::joinDword(listWords[0], listWords[1], hs.bHighWordFirst), nDecimals);
    poseOut.dY = plc::unscaledValue(plc::joinDword(listWords[2], listWords[3], hs.bHighWordFirst), nDecimals);
    poseOut.dT = 0;
    // 20261126 ZJH 角度另有一项（没设就当 0）
    if (hs.nAxisTheta >= 0 &&
        readPlcWords(station.nPlcBase + hs.nAxisTheta, plc::s_nAxisThetaWords, listWords, strErr) &&
        listWords.size() >= plc::s_nAxisThetaWords) {
        poseOut.dT = plc::unscaledValue(plc::joinDword(listWords[0], listWords[1], hs.bHighWordFirst), nDecimals);
    }
    return true;
}

// 20261126 ZJH 调机抓图前：对位拍照位从 PLC 读一次当前轴位、角度，对位模拟相机按它出图
void AppController::syncAlignSimPoseOf(const Shot* pShot, const Station* pStation) {
    m_optGrabPose.reset();  // 20261127 ZJH 上一次抓图读到的不作数了
    // 20261128 ZJH 相机在机器人上的取料拍照位：也要记下抓图那一刻机器人在哪（示教、调机重算用）
    const bool bHand = pShot && pShot->strPieces == QStringLiteral("multi") && pShot->multi.robotOnHand();
    if (!pShot || (pShot->strPieces != s_strAlign && !bHand)) {
        return;
    }
    align::StagePose pose;
    // 20261126 ZJH 读不到：不动（模拟相机照上一次的位姿出图）；20261127 ZJH 这次抓的图就没有“拍的时候轴位在哪”
    if (!pStation || !readStagePose(*pStation, pose)) {
        return;
    }
    // 20261128 ZJH UVW 平台：PLC 写的是 U、V、W，换成平台位姿；换不成当作没读到
    if (pShot->strPieces == s_strAlign && pShot->alignment.isUvw()) {
        align::StagePose poseStage;
        QString strWhy;
        if (!uvw::toPose(pShot->alignment.listUvw, {pose.dX, pose.dY, pose.dT}, poseStage, strWhy)) {
            qCWarning(lcCore).noquote() << pShot->strName << "调机抓图前读到的 U、V、W 换不成平台位置：" << strWhy;
            return;
        }
        pose = poseStage;
    }
    m_optGrabPose = pose;  // 20261127 ZJH 先记在“这次抓图”上；图真的钉上了才配给钉图（pinGrabPose）
    // 20261128 ZJH 对位模拟相机只给对位拍照位用（机器人取料的位姿不动它）
    if (pShot->strPieces == s_strAlign) {
        setAlignSimPose(pose.dX, pose.dY, pose.dT);
    }
}

// 20261127 ZJH 钉图换成刚抓的这张了
void AppController::pinGrabPose(int nShotId) {
    if (m_optGrabPose) {
        m_mapPinnedPose.insert(nShotId, *m_optGrabPose);
    } else {
        m_mapPinnedPose.remove(nShotId);
    }
    m_optGrabPose.reset();
}

// 20261127 ZJH 开始、停止生产
void AppController::clearAlignRuntime() {
    std::lock_guard<std::mutex> lock(m_mutexFilm);
    m_mapAlignShots.clear();
    m_mapRobotPicks.clear();  // 20261128 ZJH 机器人取料：上一轮没取完的件不再给
    for (auto& [nShotId, state] : m_mapAlign) {
        state.nCount = 0;
    }
}

// 20261127 ZJH 只取拍照位里某一台相机的图
bool AppController::grabCameraOfShot(const Shot& shot, int nCameraId, ShotImages& imagesOut, QString& strErr) {
    if (!m_pCameras || !doc()) {
        strErr = QStringLiteral("相机没开");
        return false;
    }
    Shot shotGrab = shot;
    shotGrab.acquire.strMode = QStringLiteral("single");
    shotGrab.acquire.listCameraIds = {nCameraId};
    std::optional<ParamSet> optSource;  // 20261127 ZJH 这台相机的曝光、增益从哪个图像源来
    // 20261127 ZJH 按相机分段：用它那一段的图像源
    for (const auto& [nId, params] : segmentSources(shot)) {
        if (nId == nCameraId) {
            optSource = params;
        }
    }
    // 20261127 ZJH 没分段：第一个图像源没指定相机、或者指定的就是这台，才用它的（指定了别的相机的不能用，会取成那一台）
    if (!optSource) {
        for (const ToolEntry& tool : shot.listTools) {
            if (tool.strType == QStringLiteral("source")) {
                const ParamSet params = paramsOf(tool);
                const int nChosen = static_cast<int>(params.number(QStringLiteral("camera")));
                if (nChosen == 0 || nChosen == nCameraId) {
                    optSource = params;
                }
                break;
            }
        }
    }
    return m_pCameras->grab(shotGrab, optSource ? &*optSource : nullptr,
                            camerasGrabTimeoutMs(doc()->project, {nCameraId}), imagesOut, strErr);
}

// 20261126 ZJH 按钉图上现在这张图算一遍
AppController::AlignPreview AppController::alignPreview() {
    AlignPreview preview;
    const Shot* pShot = currentShot();
    const ShotResult* pResult = result();
    const ShotImages* pImages = pinned();
    if (!pShot || pShot->strPieces != s_strAlign || !pResult || !pImages || pImages->isEmpty() || !doc()) {
        return preview;
    }
    preview.bAlign = true;
    int nCode = 0;
    if (!align::pointsOf(*pShot, *pResult, pImages->first().nCameraId, preview.listPoints, nCode,
                         preview.strPointsWhy)) {
        preview.listPoints.clear();
        return preview;
    }
    const AlignRecipe recipe = alignRecipe(pShot->nId);
    align::stampPoints(preview.listPoints,
                       align::toolStamps(doc()->mapRecipes.value(currentRecipeNo()), align::pointToolIds(*pShot)));
    // 20261127 ZJH 轴位：抓这张图那一刻 PLC 写的
    const auto itPose = m_mapPinnedPose.constFind(pShot->nId);
    preview.bAxisFromPlc = itPose != m_mapPinnedPose.constEnd();
    if (preview.bAxisFromPlc) {
        preview.pose = *itPose;
    }
    if (pShot->alignment.isMoving()) {
        // 20261127 ZJH 相机移动的机构：要拍不止一个位置时一张图算不出来；只拍一个位置的照样算（轴位读不到就算不了）
        if (pShot->alignment.nPositions > 1) {
            preview.bNeedsMore = true;
            return preview;
        }
        const Camera* pCamera = findCamera(doc()->project, preview.listPoints.first().nCameraId);
        if (!preview.bAxisFromPlc) {
            preview.solution.nCode = shot_code::s_nBadParam;
            preview.solution.strWhy = QStringLiteral("抓这张图的时候没读到 PLC 的当前轴位");
        } else {
            preview.solution = align::solveMoving(
                {align::PositionShot{1, QPointF(preview.pose.dX, preview.pose.dY), preview.listPoints}},
                recipe.listTargets, pCamera ? pCamera->calib : CameraCalib{}, recipe);
        }
        preview.bSolved = true;
        return preview;
    }
    QMap<int, AlignCalib> mapCalibs;  // 20261126 ZJH 各对位点那台相机的对位标定
    for (const align::Point& point : std::as_const(preview.listPoints)) {
        if (const Camera* pCamera = findCamera(doc()->project, point.nCameraId)) {
            mapCalibs.insert(point.nCameraId, pCamera->align);
        }
    }
    // 20261126 ZJH 读不到轴位就按第一台相机标定时平台停的位置（九点的中心 = 第 5 个点）
    if (!preview.bAxisFromPlc) {
        const AlignCalib calibFirst = mapCalibs.value(preview.listPoints.first().nCameraId);
        if (calibFirst.listPoints.size() >= 5) {
            preview.pose = {calibFirst.listPoints[4].dAxisX, calibFirst.listPoints[4].dAxisY,
                            calibFirst.listPoints[4].dAxisT};
        }
    }
    preview.solution = align::solve(preview.listPoints, recipe.listTargets, mapCalibs, recipe,
                                    QPointF(preview.pose.dX, preview.pose.dY));
    preview.bSolved = true;
    return preview;
}

// 20261126 ZJH 界面要的一份
AppController::AlignState AppController::alignState(int nShotId) const {
    std::lock_guard<std::mutex> lock(m_mutexFilm);
    const auto it = m_mapAlign.find(nShotId);
    return it == m_mapAlign.end() ? AlignState{} : it->second;
}

// 20261126 ZJH 标定页的一句话
QString AppController::alignCalibNote(int nCameraId) const {
    std::lock_guard<std::mutex> lock(m_mutexFilm);
    if (m_alignRun.bActive && m_alignRun.nCameraId == nCameraId) {
        return QStringLiteral("对位标定中：走完 %1 / %2 点")
            .arg(m_alignRun.listPoints.size())
            .arg(m_alignRun.listTargets.size());
    }
    return m_mapAlignNote.value(nCameraId);
}

// 20261126 ZJH 换方案、换品种
void AppController::resetAlign() {
    {
        std::lock_guard<std::mutex> lock(m_mutexFilm);
        m_mapAlign.clear();
        m_mapAlignShots.clear();  // 20261127 ZJH 拍到一半的位置也不算了
        m_mapRobotPicks.clear();  // 20261128 ZJH 机器人取料的件（换了品种，抓取位按旧示教算的）
        // 20261126 ZJH 对位标定做到一半也不算了
        if (m_alignRun.bActive) {
            m_mapAlignNote.insert(m_alignRun.nCameraId, QStringLiteral("上一次对位标定没做完（换了方案或品种）"));
            m_alignRun.abort();
        }
    }
    filmChanged();
}

// 20261126 ZJH 开始生产前查对位拍照位
bool AppController::alignShotsReady(QString& strWhy) const {
    const Recipe recipe = doc()->mapRecipes.value(currentRecipeNo());
    for (const Station& station : doc()->project.listStations) {
        for (const Shot& shot : station.listShots) {
            if (shot.strPieces != s_strAlign) {
                continue;
            }
            const QString strWho = QStringLiteral("%1 · %2").arg(station.strName, shot.strName);
            const AlignRecipe alignNow = recipe.mapAligns.value(shot.nId);
            // 20261127 ZJH 到位容差不能比发给 PLC 的最小量还小（PLC 小数位 1、容差 0.01 时，0.04 判“没到位”可发出去是 0，
            // PLC 走 0 再复拍，永远到不了位；容差 0 同理。评审发现）
            if (plcSettings().isEnabled()) {
                const double dStep = std::pow(10.0, -plcSettings().nDecimals);  // 20261127 ZJH 发给 PLC 的最小量
                if (alignNow.dTolX < dStep || alignNow.dTolY < dStep || alignNow.dTolT < dStep) {
                    strWhy = QStringLiteral(
                                 "%1 是对位，品种「%2」的到位容差比发给 PLC 的最小量 %3 还小（PLC 设置里小数位是 %4），"
                                 "永远到不了位，不能启动：把到位容差调大或者把小数位调多")
                                 .arg(strWho, recipe.strName)
                                 .arg(dStep)
                                 .arg(plcSettings().nDecimals);
                    return false;
                }
            }
            // 20261126 ZJH 只支持单拍
            if (shot.acquire.strMode != QStringLiteral("single")) {
                strWhy = QStringLiteral("%1 是对位，只能单拍，不能启动").arg(strWho);
                return false;
            }
            // 20261126 ZJH 要有 1 ~ 4 个对位点
            const QList<int> listToolIds = align::pointToolIds(shot);
            if (listToolIds.isEmpty()) {
                strWhy = QStringLiteral("%1 是对位，要先加「轮廓匹配」在产品的对位 Mark 上训练，不能启动").arg(strWho);
                return false;
            }
            if (listToolIds.size() > align::s_nMaxPoints) {
                strWhy = QStringLiteral("%1 是对位，对位点有 %2 个，最多 %3 个，不能启动")
                             .arg(strWho)
                             .arg(listToolIds.size())
                             .arg(align::s_nMaxPoints);
                return false;
            }
            // 20261127 ZJH 相机移动、产品不动的机构：只许一台相机，做过九点标定，每个位置都示教过
            if (shot.alignment.isMoving()) {
                const Camera* pCamera = shot.acquire.listCameraIds.size() == 1
                                            ? findCamera(doc()->project, shot.acquire.listCameraIds.first())
                                            : nullptr;
                if (!pCamera) {
                    strWhy = QStringLiteral("%1 是对位（相机移动），只能用一台相机，不能启动").arg(strWho);
                    return false;
                }
                if (listToolIds.size() * shot.alignment.nPositions > align::s_nMaxPoints) {
                    strWhy =
                        QStringLiteral("%1 是对位（相机移动），%2 个位置 × 每个位置 %3 个对位点超过 %4 个，不能启动")
                            .arg(strWho)
                            .arg(shot.alignment.nPositions)
                            .arg(listToolIds.size())
                            .arg(align::s_nMaxPoints);
                    return false;
                }
                if (!pCamera->calib.isValid()) {
                    strWhy = QStringLiteral(
                                 "%1 是对位（相机移动），%2还没做九点标定，不能启动："
                                 "在调机状态让 PLC 发「标定开始」走完九个点")
                                 .arg(strWho, pCamera->strName);
                    return false;
                }
                QString strTeachMoving;
                if (!align::targetsMatchPositions(alignNow.listTargets, shot.alignment.nPositions, listToolIds,
                                                  strTeachMoving, align::toolStamps(recipe, listToolIds))) {
                    strWhy = QStringLiteral("%1 是对位（相机移动），品种「%2」%3，不能启动")
                                 .arg(strWho, recipe.strName, strTeachMoving);
                    return false;
                }
                QString strHsMoving;
                if (plcSettings().isEnabled() && !plc::checkAlignHandshake(station.plcHandshake, strHsMoving)) {
                    strWhy = QStringLiteral("%1 的寄存器不对，不能启动：%2").arg(station.strName, strHsMoving);
                    return false;
                }
                continue;
            }
            // 20261126 ZJH 用到的每台相机都要做过对位标定
            for (const int nCameraId : shot.acquire.listCameraIds) {
                const Camera* pCamera = findCamera(doc()->project, nCameraId);
                if (!pCamera || !pCamera->align.isValid()) {
                    strWhy = QStringLiteral(
                                 "%1 是对位，%2还没做对位标定，不能启动："
                                 "在调机状态让 PLC 发「对位标定开始」走完 13 个点")
                                 .arg(strWho, pCamera ? pCamera->strName : QStringLiteral("相机"));
                    return false;
                }
            }
            // 20261126 ZJH 当前品种要示教过，且示教的点和现在的对位点对得上
            QString strTeach;
            if (!align::targetsMatchTools(alignNow.listTargets, listToolIds, strTeach,
                                          align::toolStamps(recipe, listToolIds))) {
                strWhy = QStringLiteral("%1 是对位，品种「%2」%3，不能启动").arg(strWho, recipe.strName, strTeach);
                return false;
            }
            // 20261126 ZJH 设了 PLC：当前轴位、当前角度要有地址，回复数据的 4 个双字不能压到别的握手项
            QString strHs;
            if (plcSettings().isEnabled() && !plc::checkAlignHandshake(station.plcHandshake, strHs)) {
                strWhy = QStringLiteral("%1 的寄存器不对，不能启动：%2").arg(station.strName, strHs);
                return false;
            }
        }
    }
    return true;
}

// ================================================================ 指令

// 20261128 ZJH 位姿写成回复数据：UVW 平台换成三根轴的绝对值（标定的“请走到”、起点本来就是绝对位置）
QList<qint32> AppController::alignPoseReply(const FilmJob& job, double dX, double dY, double dT) const {
    if (!job.bUvw) {
        return poseData(dX, dY, dT, job.nDecimals);
    }
    const uvw::Values values = uvw::fromPose(job.shot.alignment.listUvw, {dX, dY, dT});
    return poseData(values.dU, values.dV, values.dW, job.nDecimals);
}

// 20261126 ZJH 备好一条对位指令
bool AppController::prepareAlignJob(const Document& docNow, FilmJob& job) {
    const Recipe recipeNow = docNow.mapRecipes.value(job.nRecipeNo);
    job.alignRecipe = recipeNow.mapAligns.value(job.shot.nId);
    // 20261127 ZJH 「对位」才用得着工具的指纹（要读模板文件算摘要，标定的两条不算）
    if (job.command.nCode == plc::s_nCmdAlign) {
        job.mapToolStamps = align::toolStamps(recipeNow, align::pointToolIds(job.shot));
    }
    for (const int nCameraId : job.shot.acquire.listCameraIds) {
        if (const Camera* pCamera = findCamera(docNow.project, nCameraId)) {
            job.mapAlignCalibs.insert(nCameraId, pCamera->align);
        }
    }
    const int nCode = job.command.nCode;
    if (nCode != plc::s_nCmdAlignCalibStart && nCode != plc::s_nCmdAlignCalibStep) {
        return true;  // 20261126 ZJH 「对位」不挑相机
    }
    int nCameraId = 0;  // 20261126 ZJH 标的是哪台相机
    if (nCode == plc::s_nCmdAlignCalibStart) {
        // 20261126 ZJH 参数 2 = 拍照位里第几台相机（0 或 1 = 第一台）
        const int nIndex = std::max(1, static_cast<int>(job.command.nParam2));
        if (job.command.nParam2 < 0 || nIndex > job.shot.acquire.listCameraIds.size()) {
            qCWarning(lcCore).noquote() << "PLC 发对位标定开始，参数 2（第几台相机）是" << job.command.nParam2
                                        << "，这个拍照位只有" << job.shot.acquire.listCameraIds.size() << "台，回 −2";
            return false;
        }
        nCameraId = job.shot.acquire.listCameraIds[nIndex - 1];
    } else {
        // 20261126 ZJH 走位完成：接着标正在标的那一台（没在标定中的，后面 alignCalibStep 里回 −2）
        std::lock_guard<std::mutex> lock(m_mutexFilm);
        nCameraId = m_alignRun.bActive ? m_alignRun.nCameraId : job.camera.nId;
    }
    const Camera* pCamera = findCamera(docNow.project, nCameraId);
    job.camera = pCamera ? *pCamera : Camera{};
    job.jsonMark = job.camera.jsonCalibMark;
    job.mapMarkModels = pCamera ? calibModelsOf(docNow, pCamera->nId) : QMap<QString, QByteArray>{};
    job.eMark = pCamera ? markStateOf(docNow, pCamera->nId) : MarkState::None;
    return true;
}

// 20261126 ZJH 一条对位指令
void AppController::dispatchAlign(const FilmJob& job, const FilmCapture& fnCapture) {
    // 20261128 ZJH 机器人取料的拍照位也收对位标定 40 / 41（docs/20 第 3.1 节：相机固定标的是对位标定，
    // 相机在机器人上标的是手眼标定），不收「对位」42
    const bool bRobotCalib = job.shot.strPieces == QStringLiteral("multi") && job.shot.multi.isRobot() &&
                             job.command.nCode != plc::s_nCmdAlign;
    // 20261126 ZJH 不是对位拍照位收到对位的指令：参数错（docs/17 第 4.2 节）
    if (job.shot.strPieces != s_strAlign && !bRobotCalib) {
        qCWarning(lcCore).noquote() << "PLC 对不是对位的拍照号" << job.shot.nNo << "发了指令" << job.command.nSiteCode
                                    << "，回 −2";
        replyFilm(job, shot_code::s_nBadParam);
        return;
    }
    // 20261127 ZJH 机构是“相机移动”的对位拍照位用九点标定（20 / 21），不收对位标定这两条（标出来的东西用不上）
    if (job.shot.alignment.isMoving() && job.command.nCode != plc::s_nCmdAlign) {
        qCWarning(lcCore).noquote() << "PLC 对机构是“相机移动”的对位拍照号" << job.shot.nNo << "发了对位标定的指令"
                                    << job.command.nSiteCode
                                    << "，回 −2（这种机构用「标定开始」「走位完成」做九点标定）";
        replyFilm(job, shot_code::s_nBadParam);
        return;
    }
    // 20261128 ZJH UVW 平台：PLC 写的 U、V、W 换不成平台位置（不收敛、没设当前角度）：不能拿 0 去算（硬规则 8）
    if (job.bUvw && !job.strUvwWhy.isEmpty()) {
        postAlarm(QStringLiteral("%1 · %2 收到指令 %3（回 −7）：%4")
                      .arg(job.strStation, job.shot.strName)
                      .arg(job.command.nSiteCode)
                      .arg(job.strUvwWhy));
        replyFilm(job, shot_code::s_nCalcFailed);
        return;
    }
    // 20261126 ZJH 对位模拟相机按 PLC 给的当前轴位、角度出图（真相机不看这个量）
    if (job.command.bHasAxis) {
        setAlignSimPose(job.ptAxis.x(), job.ptAxis.y(), job.dAxisT);
    }
    switch (job.command.nCode) {
        case plc::s_nCmdAlignCalibStart:
            alignCalibStart(job, fnCapture);
            break;
        case plc::s_nCmdAlignCalibStep:
            alignCalibStep(job, fnCapture);
            break;
        case plc::s_nCmdAlign:
            alignRun(job, fnCapture);
            break;
        default:
            replyFilm(job, -9);  // 20261126 ZJH 不该走到这里：不认识的明确回失败
            break;
    }
}

// 20261126 ZJH 对位标定时的一拍：在要标的那台相机的图上找 Mark
bool AppController::alignMark(const FilmJob& job, const ShotResult* pResult, const ShotImages& images, QPointF& ptOut,
                              double& dAngleOut, int& nWidthOut, int& nHeightOut, QString& strWhy, int& nCodeOut) {
    // 20261126 ZJH 没拍成（停了）
    if (!pResult) {
        strWhy = QStringLiteral("没拍成");
        nCodeOut = shot_code::s_nGrabFailed;
        return false;
    }
    // 20261126 ZJH 没有这台相机的图（相机没给）：码照这一拍的
    const Frame* pFrame = frameOfCamera(images, job.camera.nId);
    if (!pFrame || pFrame->isNull()) {
        strWhy =
            pResult->strReason.isEmpty() ? QStringLiteral("%1没给出图").arg(job.camera.strName) : pResult->strReason;
        nCodeOut = pResult->nCode < 0 ? pResult->nCode : shot_code::s_nGrabFailed;
        return false;
    }
    nWidthOut = pFrame->image.width();
    nHeightOut = pFrame->image.height();
    QList<Graphic> listGraphics;
    int nStatus = tool_status::s_nOk;
    const bool bFound =
        findCalibMark(job.jsonMark, job.mapMarkModels, {*pFrame}, ptOut, strWhy, &listGraphics, &nStatus, &dAngleOut);
    // 20261126 ZJH 这张图放到标定页上：人看得到 Mark 找得对不对
    setCalibView(job.camera.nId, *pFrame, listGraphics,
                 bFound ? QStringLiteral("对位标定拍的：Mark 在 (%1, %2) 像素、%3°")
                              .arg(ptOut.x(), 0, 'f', 2)
                              .arg(ptOut.y(), 0, 'f', 2)
                              .arg(dAngleOut, 0, 'f', 2)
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

// 20261126 ZJH 对位标定开始：记下起点、排 13 个目标，拍一张看 Mark 找不找得到，回 101“请走到”第 1 个点
void AppController::alignCalibStart(const FilmJob& job, const FilmCapture& fnCapture) {
    const QString strWho = QStringLiteral("%1 · %2").arg(job.strStation, job.shot.strName);
    // 20261126 ZJH 工位没设当前轴位、当前角度：不知道从哪走起
    if (!job.command.bHasAxis || !job.command.bHasTheta) {
        postAlarm(
            QStringLiteral(
                "%1 收到对位标定开始，可这个工位还没设「当前轴位」「当前角度」的地址（回 −2）：到 PLC 指令清单页填")
                .arg(strWho));
        replyFilm(job, shot_code::s_nBadParam);
        return;
    }
    // 20261126 ZJH 这台相机标定 Mark 的模板要训练过（调机的〔标定〕页）；训练框动过的也不行
    if (job.eMark != MarkState::Trained || job.camera.nId == 0) {
        postAlarm(QStringLiteral(
                      "%1 收到对位标定开始，可%2%3（回 −8）：到调机的〔标定〕页，把框拖到 Mark 上点〔训练标定 Mark〕")
                      .arg(strWho, job.camera.strName,
                           job.eMark == MarkState::Stale ? QStringLiteral("标定 Mark 的模板要重新训练（训练框动过）")
                                                         : QStringLiteral("标定 Mark 的模板还没训练")));
        replyFilm(job, shot_code::s_nNotTrained);
        return;
    }
    const align::StagePose poseStart{job.ptAxis.x(), job.ptAxis.y(), job.dAxisT};
    {
        std::lock_guard<std::mutex> lock(m_mutexFilm);
        // 20261126 ZJH 上一次对位标定还没走完又来了开始：上一次作废，原始点照样存（成功失败都存）
        if (m_alignRun.bActive) {
            saveAlignCalibCsv(m_alignRun, job.strProject, AlignCalib{}, false,
                              QStringLiteral("还没走完又收到对位标定开始"));
            m_mapAlignNote.insert(m_alignRun.nCameraId, QStringLiteral("上一次对位标定没做完：又收到了对位标定开始"));
        }
        m_alignRun.begin(job.command.nStationId, job.shot.nNo, job.camera.nId, poseStart, job.camera.dCalibStepMm,
                         job.camera.dAlignRotDeg);
        m_mapAlignNote.remove(job.camera.nId);
    }
    filmChanged();
    const FilmDone fnDone = [this, job, strWho, poseStart](const ShotResult* pResult, const ShotImages& images) {
        QPointF ptMark;
        double dAngle = 0;
        int nWidth = 0, nHeight = 0;
        QString strWhy;
        int nFailCode = shot_code::s_nGrabFailed;
        // 20261126 ZJH 没拍成（停了）、没图、Mark 没找到：标定不开始
        if (!alignMark(job, pResult, images, ptMark, dAngle, nWidth, nHeight, strWhy, nFailCode)) {
            {
                std::lock_guard<std::mutex> lock(m_mutexFilm);
                m_alignRun.abort();
                m_mapAlignNote.insert(job.camera.nId, QStringLiteral("上一次对位标定没开始：%1").arg(strWhy));
            }
            filmChanged();
            if (pResult) {
                postAlarm(QStringLiteral("%1 对位标定开始：%2（回 %3）").arg(strWho, strWhy).arg(nFailCode));
            }
            replyFilm(job, nFailCode);
            return;
        }
        AlignCalibPoint target;
        {
            std::lock_guard<std::mutex> lock(m_mutexFilm);
            // 20261126 ZJH 拍的这一会儿标定被别的指令作废了
            if (!m_alignRun.bActive || m_alignRun.nShotNo != job.shot.nNo ||
                m_alignRun.nStationId != job.command.nStationId || m_alignRun.nCameraId != job.camera.nId) {
                replyFilm(job, shot_code::s_nBadParam);
                return;
            }
            m_alignRun.nImageWidth = nWidth;
            m_alignRun.nImageHeight = nHeight;
            target = m_alignRun.listTargets.first();
        }
        qCInfo(lcCore).noquote() << strWho << job.camera.strName << "对位标定开始：起点" << poseStart.dX << poseStart.dY
                                 << poseStart.dT << "，步长" << job.camera.dCalibStepMm << "mm，旋转步距"
                                 << job.camera.dAlignRotDeg << "度";
        filmChanged();
        // 20261126 ZJH 101 请走到（X、Y、θ）
        replyFilm(job, plc::s_nResultMoveTo, alignPoseReply(job, target.dTargetX, target.dTargetY, target.dTargetT));
    };
    QString strErr;
    const int nCode = fnCapture(job, fnDone, strErr);
    // 20261126 ZJH 排不进、抓不了图
    if (nCode != 0) {
        {
            std::lock_guard<std::mutex> lock(m_mutexFilm);
            m_alignRun.abort();
            m_mapAlignNote.insert(job.camera.nId, QStringLiteral("上一次对位标定没开始：%1").arg(strErr));
        }
        qCWarning(lcCore).noquote() << strWho << "对位标定开始没拍成：" << strErr;
        filmChanged();
        replyFilm(job, nCode);
    }
}

// 20261126 ZJH 对位走位完成：核对到位、拍一张找 Mark、收一个点；没走完回 101 下一个点，走完了拟合、存进方案、回起点
void AppController::alignCalibStep(const FilmJob& job, const FilmCapture& fnCapture) {
    const QString strWho = QStringLiteral("%1 · %2").arg(job.strStation, job.shot.strName);
    // 20261126 ZJH 标定做不下去了：记原因、存原始点、作废（拿着 m_mutexFilm 调）
    const auto abortLocked = [this, job](const QString& strWhy) {
        saveAlignCalibCsv(m_alignRun, job.strProject, AlignCalib{}, false, strWhy);
        m_mapAlignNote.insert(job.camera.nId, QStringLiteral("上一次对位标定失败：%1").arg(strWhy));
        m_alignRun.abort();
    };
    const align::StagePose poseNow{job.ptAxis.x(), job.ptAxis.y(), job.dAxisT};
    int nPoint = 0;  // 20261126 ZJH 这一次走的是第几点（从 1 起）
    {
        std::lock_guard<std::mutex> lock(m_mutexFilm);
        // 20261126 ZJH 没在对位标定中（或者不是这个拍照号开的）：参数错
        if (!m_alignRun.bActive || m_alignRun.nShotNo != job.shot.nNo ||
            m_alignRun.nStationId != job.command.nStationId || m_alignRun.finished() || !job.command.bHasAxis ||
            !job.command.bHasTheta) {
            qCWarning(lcCore).noquote() << strWho << "没在对位标定中收到对位走位完成，回 −2";
            replyFilm(job, shot_code::s_nBadParam);
            return;
        }
        nPoint = m_alignRun.nextIndex() + 1;
        // 20261126 ZJH 没走到位：标定中止（硬规则 8：不拿没到位的点凑数）
        QString strWhy;
        if (!m_alignRun.inPosition(poseNow, job.camera.dCalibTolMm, job.camera.dAlignTolDeg, strWhy)) {
            abortLocked(strWhy);
            postAlarm(QStringLiteral("%1 对位标定中止（回 −5）：%2").arg(strWho, strWhy));
            replyFilm(job, plc::s_nResultNotInPos);
            filmChanged();
            return;
        }
    }
    const FilmDone fnDone = [this, job, strWho, nPoint, abortLocked, poseNow](const ShotResult* pResult,
                                                                              const ShotImages& images) {
        QPointF ptMark;
        double dAngle = 0;
        int nWidth = 0, nHeight = 0;
        QString strWhy;
        int nFailCode = shot_code::s_nGrabFailed;
        // 20261126 ZJH 先在图上找 Mark（不拿锁：要跑一遍轮廓匹配）
        const bool bMark = alignMark(job, pResult, images, ptMark, dAngle, nWidth, nHeight, strWhy, nFailCode);
        std::unique_lock<std::mutex> lock(m_mutexFilm);
        // 20261126 ZJH 拍的这一会儿标定被别的指令作废了
        if (!m_alignRun.bActive || m_alignRun.nShotNo != job.shot.nNo ||
            m_alignRun.nStationId != job.command.nStationId || m_alignRun.nextIndex() + 1 != nPoint) {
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
            postAlarm(QStringLiteral("%1 对位标定中止（回 %2）：%3").arg(strWho).arg(nCode).arg(strWhy));
            filmChanged();
            replyFilm(job, nCode);
            return;
        }
        // 20261126 ZJH 图的大小中途变了：各点对不上
        if (nWidth != m_alignRun.nImageWidth || nHeight != m_alignRun.nImageHeight) {
            strWhy = QStringLiteral("第 %1 点的图大小和前面的不一样").arg(nPoint);
            abortLocked(strWhy);
            lock.unlock();
            postAlarm(QStringLiteral("%1 对位标定中止（回 −7）：%2").arg(strWho, strWhy));
            filmChanged();
            replyFilm(job, shot_code::s_nCalcFailed);
            return;
        }
        m_alignRun.addPoint(poseNow, ptMark, dAngle);
        // 20261126 ZJH 还没走完：回下一个点
        if (!m_alignRun.finished()) {
            const AlignCalibPoint next = m_alignRun.listTargets[m_alignRun.nextIndex()];
            lock.unlock();
            filmChanged();
            replyFilm(job, plc::s_nResultMoveTo, alignPoseReply(job, next.dTargetX, next.dTargetY, next.dTargetT));
            return;
        }
        // 20261126 ZJH 13 个点走完：拟合；残差超限、分不出 θ 方向说清
        AlignCalib calib;
        // 20261128 ZJH 相机在机器人上（docs/20 第 3.1 节）：Mark 不动、相机跟着法兰走，换成手眼标定的解法
        const bool bHandEye = job.shot.strPieces == QStringLiteral("multi") && job.shot.multi.robotOnHand();
        const bool bFit = bHandEye
                              ? robot::fitHandEye(m_alignRun.listPoints, m_alignRun.nImageWidth,
                                                  m_alignRun.nImageHeight, job.camera.dCalibMaxResPx, calib, strWhy)
                              : align::fitCalib(m_alignRun.listPoints, m_alignRun.nImageWidth, m_alignRun.nImageHeight,
                                                job.camera.dCalibMaxResPx, calib, strWhy);
        calib.strTime = QDateTime::currentDateTime().toString(Qt::ISODate);
        const align::StagePose poseStart = m_alignRun.start;
        saveAlignCalibCsv(m_alignRun, job.strProject, calib, bFit, strWhy);
        m_alignRun.abort();
        if (!bFit) {
            m_mapAlignNote.insert(job.camera.nId, QStringLiteral("上一次对位标定失败：%1").arg(strWhy));
            lock.unlock();
            postAlarm(QStringLiteral("%1 对位标定没过（回 −7，原来的标定没动）：%2").arg(strWho, strWhy));
            filmChanged();
            replyFilm(job, shot_code::s_nCalcFailed);
            return;
        }
        lock.unlock();
        // 20261126 ZJH 存进方案（界面线程里：落盘、进撤销、记操作），存好了才回成功；回复区写起点，PLC 走回去
        const QList<qint32> listStart = alignPoseReply(job, poseStart.dX, poseStart.dY, poseStart.dT);
        const auto fnStored = [this, job, strWho, calib, listStart, bHandEye](bool bOk, const QString& strErr) {
            {
                std::lock_guard<std::mutex> lockNote(m_mutexFilm);
                // 20261128 ZJH 手眼标定和对位标定共用这一句（同一台相机上一次 PLC 触发的是哪种就说哪种）
                const QString strKind = bHandEye ? QStringLiteral("手眼标定") : QStringLiteral("对位标定");
                m_mapAlignNote.insert(job.camera.nId, bOk ? QStringLiteral("%1成功：平移 RMS %2、旋转 RMS %3 像素")
                                                                .arg(strKind)
                                                                .arg(calib.dRmsPx, 0, 'f', 3)
                                                                .arg(calib.dRotRmsPx, 0, 'f', 3)
                                                          : QStringLiteral("上一次%1没存下：%2").arg(strKind, strErr));
            }
            if (!bOk) {
                raiseAlarm(QStringLiteral("%1 对位标定算出来了，但没存进方案（回 −7）：%2").arg(strWho, strErr));
            }
            filmChanged();
            replyFilm(job, bOk ? shot_code::s_nOk : shot_code::s_nCalcFailed, bOk ? listStart : QList<qint32>{});
        };
        const int nCameraId = job.camera.nId;
        // 20261126 ZJH 排到界面线程时 PLC 那边可能已经等超时（界面卡住了）、收到的是 −4：那就不能再悄悄存进方案
        const qint64 nLatestMs = job.nArrivedMs + m_nPlcReplyTimeoutMs.load() - s_nStoreMarginMs;
        const auto fnStore = [this, nCameraId, calib, fnStored, nLatestMs, bHandEye] {
            if (QDateTime::currentMSecsSinceEpoch() > nLatestMs) {
                fnStored(false, QStringLiteral("界面忙，等到 PLC 那边已经按超时处理了，标定没存，重新标定一次"));
                return;
            }
            storeAlignCalibByPlc(nCameraId, calib, fnStored, bHandEye);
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
            if (m_alignRun.bActive) {
                abortLocked(QStringLiteral("第 %1 点没拍成：%2").arg(nPoint).arg(strErr));
            }
        }
        postAlarm(QStringLiteral("%1 对位标定中止（回 %2）：第 %3 点没拍成，%4")
                      .arg(strWho)
                      .arg(nCode)
                      .arg(nPoint)
                      .arg(strErr));
        filmChanged();
        replyFilm(job, nCode);
    }
}

// 20261126 ZJH 对位标定的结果存进方案
void AppController::storeAlignCalibByPlc(int nCameraId, const AlignCalib& calib,
                                         std::function<void(bool, const QString&)> fnDone, bool bHandEye) {
    const QString strWhat = bHandEye ? QStringLiteral("PLC 触发手眼标定") : QStringLiteral("PLC 触发对位标定");
    QString strErr;
    // 20261126 ZJH 不走 commit：PLC 触发的标定是机台动作，生产中也能存、不看登录级别、方案口令锁不拦（同九点标定）；
    // 照样进撤销栈，调机里能撤销
    m_bInCommit = true;  // 20261126 ZJH 文档变化由这里自己收尾（不重开相机：标定不影响取图）
    const bool bOk = hasProject() && m_session.execute(
                                         strWhat,
                                         [&](Document& docEdit, QString& strWhy) {
                                             Camera* pCamera = findCamera(docEdit.project, nCameraId);
                                             if (!pCamera) {
                                                 strWhy = QStringLiteral("相机不存在");
                                                 return false;
                                             }
                                             // 20261128 ZJH 相机在机器人上的取料拍照位标的是手眼标定（docs/20 第 3.1 节）
                                             (bHandEye ? pCamera->handEye : pCamera->align) = calib;
                                             return true;
                                         },
                                         strErr);
    m_bInCommit = false;
    if (!bOk) {
        fnDone(false, strErr.isEmpty() ? QStringLiteral("没有打开方案") : strErr);
        return;
    }
    // 20261126 ZJH 马上落盘：回了成功以后断电，重开要还是新标定。存不下：回失败，内存里的方案也撤回原来的标定
    if (!m_session.flush(strErr)) {
        m_bInCommit = true;
        m_session.undo();
        m_bInCommit = false;
        recompute();
        Q_EMIT changed();
        fnDone(false, QStringLiteral("方案保存失败：%1").arg(strErr));
        return;
    }
    logOp(strWhat);
    if (m_bRunning) {
        // 20261126 ZJH 生产中：各工位、派活表换成新快照，下一次对位就按新标定算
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
    Q_EMIT toast(QStringLiteral("%1存好了：平移 RMS %2、旋转 RMS %3 像素")
                     .arg(bHandEye ? QStringLiteral("手眼标定") : QStringLiteral("对位标定"))
                     .arg(calib.dRmsPx, 0, 'f', 3)
                     .arg(calib.dRotRmsPx, 0, 'f', 3));
    fnDone(true, QString());
}

// 20261126 ZJH 对位标定的原始点存 CSV
void AppController::saveAlignCalibCsv(const align::CalibRun& run, const QString& strProject, const AlignCalib& calib,
                                      bool bOk, const QString& strWhy) {
    const QDateTime dtNow = QDateTime::currentDateTime();
    // 20261126 ZJH <数据根>/calib/<日期>/<方案名>_对位_<拍照号>_<时间>.csv
    const QString strDir =
        QDir(m_strDataRoot).filePath(QStringLiteral("calib/%1").arg(dtNow.toString(QStringLiteral("yyyyMMdd"))));
    const QString strPath = QDir(strDir).filePath(QStringLiteral("%1_对位_%2_%3.csv")
                                                      .arg(fileStem(strProject))
                                                      .arg(run.nShotNo)
                                                      .arg(dtNow.toString(QStringLiteral("HHmmss_zzz"))));
    QString strErr;
    if (!QDir().mkpath(strDir) || !writeFileAtomic(strPath, align::calibCsv(run, calib, bOk, strWhy), strErr)) {
        qCWarning(lcCore).noquote() << "对位标定的原始点没存下：" << strPath << strErr;
    }
}

// 20261126 ZJH 一次对位追加一行记录
void AppController::appendAlignRecord(const FilmJob& job, const align::Solution& solution) {
    const QDateTime dtNow = QDateTime::currentDateTime();
    // 20261126 ZJH <数据根>/align/<日期>/<方案名>_<拍照号>.csv
    const QString strDir =
        QDir(m_strDataRoot).filePath(QStringLiteral("align/%1").arg(dtNow.toString(QStringLiteral("yyyyMMdd"))));
    const QString strPath = QDir(strDir).filePath(
        QStringLiteral("%1_%2_%3.csv").arg(fileStem(job.strProject), fileStem(job.strStation)).arg(job.shot.nNo));
    // 20261127 ZJH 两个工位的工作线程可能同时写（各写各的文件，但“新文件先写表头”这一步要整个锁住才不会写两遍表头）
    std::lock_guard<std::mutex> lockRecord(m_mutexAlignRecord);
    if (!QDir().mkpath(strDir)) {
        qCWarning(lcCore).noquote() << "对位记录没存下：建不了目录" << strDir;
        return;
    }
    QFile file(strPath);
    const bool bNew = !file.exists();  // 20261126 ZJH 新文件先写表头
    if (!file.open(QIODevice::WriteOnly | QIODevice::Append)) {
        qCWarning(lcCore).noquote() << "对位记录没存下：" << strPath << file.errorString();
        return;
    }
    QByteArray baLines = bNew ? align::recordCsvHeader() : QByteArray();
    baLines += align::recordCsvLine(dtNow, job.command.strSerial, job.nRecipeNo, solution,
                                    align::StagePose{job.ptAxis.x(), job.ptAxis.y(), job.dAxisT});
    if (file.write(baLines) != baLines.size()) {
        qCWarning(lcCore).noquote() << "对位记录没写全：" << strPath << file.errorString();
    }
}

// 20261126 ZJH 「对位」：拍一张、取各对位点、算补偿、回 ΔX、ΔY、Δθ、到位
// 20261127 ZJH 相机移动的机构：参数 2 = 第几个位置；没拍全回 102，拍全了才算。
// 分位置拍到一半的点（m_mapAlignShots）什么时候作废：位置 1 重新来、这一件哪个位置没成、没拍成、排不进、位置号不对、
// PLC 那边已经等超时、开始 / 停止生产、换品种换方案——上一件的点绝不能拼到下一件上（硬规则 8、9）
void AppController::alignRun(const FilmJob& job, const FilmCapture& fnCapture) {
    const QString strWho = QStringLiteral("%1 · %2").arg(job.strStation, job.shot.strName);
    const bool bMoving = job.shot.alignment.isMoving();
    const int nShotId = job.shot.nId;
    // 20261127 ZJH 这一件拍到一半的位置作废（相机固定的机构没有这回事）
    const auto dropShots = [this, bMoving, nShotId] {
        if (bMoving) {
            std::lock_guard<std::mutex> lock(m_mutexFilm);
            m_mapAlignShots[nShotId].clear();
        }
    };
    // 20261126 ZJH 工位没设当前轴位：不知道旋转中心（或者相机）现在在哪，算不了
    if (!job.command.bHasAxis) {
        dropShots();
        postAlarm(QStringLiteral("%1 收到对位，可这个工位还没设「当前轴位」的地址（回 −2）：到 PLC 指令清单页填")
                      .arg(strWho));
        replyFilm(job, shot_code::s_nBadParam);
        return;
    }
    const int nPositions = bMoving ? job.shot.alignment.nPositions : 1;  // 20261127 ZJH 一件要拍几个位置
    // 20261127 ZJH 这是第几个位置：只拍一个位置时参数 2 写 0 或 1 都行；拍几个位置时必须写 1 ~ N
    // （漏写成 0 要是当成位置 1，每次都悄悄重开一件、永远回 102；编号从 1 起，0 非法）
    const int nParam2 = static_cast<int>(job.command.nParam2);
    const int nPosition = bMoving ? (nPositions == 1 && nParam2 == 0 ? 1 : nParam2) : 1;
    if (bMoving && (nPosition < 1 || nPosition > nPositions)) {
        dropShots();
        qCWarning(lcCore).noquote() << strWho << "对位的参数 2（第几个位置）是" << job.command.nParam2
                                    << "，这个拍照位拍" << nPositions << "个位置（要写 1 ~" << nPositions
                                    << "），回 −2";
        replyFilm(job, shot_code::s_nBadParam);
        return;
    }
    // 20261127 ZJH 相机移动：相机没做九点标定
    if (bMoving && !job.camera.calib.isValid()) {
        dropShots();
        postAlarm(QStringLiteral("%1 收到对位，可%2还没做九点标定（回 −8）").arg(strWho, job.camera.strName));
        replyFilm(job, shot_code::s_nNotTrained);
        return;
    }
    bool bOrderOk = true;  // 20261127 ZJH 位置是按 1、2、3 接着拍的
    int nKept = 0;         // 20261127 ZJH 顺序不对时已经拍到第几个了（日志用）
    {
        std::lock_guard<std::mutex> lock(m_mutexFilm);
        // 20261126 ZJH 对位标定做到一半来了对位：标定作废（不能拿半截标定接着走）
        if (m_alignRun.bActive && m_alignRun.nStationId == job.command.nStationId) {
            saveAlignCalibCsv(m_alignRun, job.strProject, AlignCalib{}, false, QStringLiteral("对位标定中收到对位"));
            m_mapAlignNote.insert(m_alignRun.nCameraId, QStringLiteral("上一次对位标定没做完：中途收到对位"));
            m_alignRun.abort();
            postAlarm(QStringLiteral("%1 对位标定还没走完就收到对位，标定作废").arg(strWho));
        }
        // 20261127 ZJH 九点标定做到一半来了对位（相机移动的机构用九点）：同样作废
        if (m_calibRun.bActive && m_calibRun.nStationId == job.command.nStationId) {
            saveCalibCsv(m_calibRun, job.strProject, CameraCalib{}, false, QStringLiteral("标定中收到对位"));
            m_mapCalibNote.insert(m_calibRun.nCameraId, QStringLiteral("上一次标定没做完：中途收到对位"));
            m_calibRun.abort();
            postAlarm(QStringLiteral("%1 九点标定还没走完就收到对位，标定作废").arg(strWho));
        }
        if (bMoving) {
            QList<align::PositionShot>& listShots = m_mapAlignShots[nShotId];
            // 20261127 ZJH 位置 1 = 新的一件：前面拍到一半的不要了；别的位置要接着上一个拍，接不上这一件作废
            if (nPosition == 1) {
                listShots.clear();
            } else if (listShots.size() != nPosition - 1) {
                bOrderOk = false;
                nKept = static_cast<int>(listShots.size());
                listShots.clear();
            }
        }
    }
    if (!bOrderOk) {
        qCWarning(lcCore).noquote() << strWho << "对位的位置" << nPosition << "要接在位置" << nPosition - 1
                                    << "后面拍（这一件拍到了第" << nKept << "个），回 −2，这一件从位置 1 重拍";
        replyFilm(job, shot_code::s_nBadParam);
        return;
    }
    const FilmDone fnDone = [this, job, strWho, bMoving, nPositions, nPosition, nShotId, dropShots](
                                const ShotResult* pResult, const ShotImages& images) {
        // 20261126 ZJH 没拍成（停了）：回 −3，不记；20261127 ZJH 拍到一半的位置作废
        if (!pResult) {
            dropShots();
            replyFilm(job, shot_code::s_nGrabFailed);
            return;
        }
        // 20261127 ZJH PLC 那边已经等超时、收到的是 −4：这一拍不能再算数（不记位置、不记成一次对位、不改生产画面），
        // 不然 PLC 以为没成、软件这边却往前走了一步
        if (job.nArrivedMs > 0 && QDateTime::currentMSecsSinceEpoch() > job.nArrivedMs + m_nPlcReplyTimeoutMs.load()) {
            dropShots();
            qCWarning(lcCore).noquote() << strWho << "对位做完时 PLC 那边已经按超时处理了，这一拍不算";
            replyFilm(job, shot_code::s_nTimeout);
            return;
        }
        align::Solution solution;
        QList<align::Point> listPoints;
        bool bMore = false;  // 20261127 ZJH 相机移动：这个位置记下了，还没拍全
        // 20261126 ZJH 取各对位点：哪个没找到、没训练，码和原因照它的
        if (!align::pointsOf(job.shot, *pResult, images.isEmpty() ? 0 : images.first().nCameraId, listPoints,
                             solution.nCode, solution.strWhy)) {
            solution.bOk = false;
        } else {
            align::stampPoints(listPoints, job.mapToolStamps);  // 20261127 ZJH 工具现在的指纹（和示教时的比）
            // 20261126 ZJH 图的大小和标定时不一样：换算不了（硬规则 8，不猜）
            QString strSize;
            for (const align::Point& point : std::as_const(listPoints)) {
                const Frame* pFrame = frameOfCamera(images, point.nCameraId);
                const AlignCalib calibFixed = job.mapAlignCalibs.value(point.nCameraId);
                const bool bCalibOk = bMoving ? job.camera.calib.isValid() : calibFixed.isValid();
                const int nCalibW = bMoving ? job.camera.calib.nImageWidth : calibFixed.nImageWidth;
                const int nCalibH = bMoving ? job.camera.calib.nImageHeight : calibFixed.nImageHeight;
                if (pFrame && bCalibOk && (pFrame->image.width() != nCalibW || pFrame->image.height() != nCalibH)) {
                    strSize = QStringLiteral("图的大小（%1 × %2）和标定时（%3 × %4）不一样，要重新标定")
                                  .arg(pFrame->image.width())
                                  .arg(pFrame->image.height())
                                  .arg(nCalibW)
                                  .arg(nCalibH);
                    break;
                }
            }
            if (!strSize.isEmpty()) {
                solution.nCode = shot_code::s_nCalcFailed;
                solution.strWhy = strSize;
            } else if (!bMoving) {
                solution = align::solve(listPoints, job.alignRecipe.listTargets, job.mapAlignCalibs, job.alignRecipe,
                                        job.ptAxis);
            } else {
                // 20261127 ZJH 相机移动：这个位置的点记下来；拍全了才算
                QList<align::PositionShot> listShots;
                {
                    std::lock_guard<std::mutex> lock(m_mutexFilm);
                    QList<align::PositionShot>& listKept = m_mapAlignShots[nShotId];
                    // 20261127 ZJH 拍的这一会儿被清掉了（换品种、停了又开、PLC 又从位置 1 发了一遍）
                    if (listKept.size() != nPosition - 1) {
                        solution.nCode = shot_code::s_nBadParam;
                        solution.strWhy =
                            QStringLiteral("位置 %1 拍的时候前面几个位置的点被清掉了，从位置 1 重拍").arg(nPosition);
                    } else {
                        listKept.append(align::PositionShot{nPosition, job.ptAxis, listPoints});
                        bMore = nPosition < nPositions;
                        if (!bMore) {
                            listShots = listKept;
                            listKept.clear();
                        }
                    }
                }
                if (!listShots.isEmpty()) {
                    solution =
                        align::solveMoving(listShots, job.alignRecipe.listTargets, job.camera.calib, job.alignRecipe);
                }
            }
        }
        // 20261127 ZJH 相机移动、还没拍全：回 102“接着拍下一个位置”，不记成一次对位
        if (bMore) {
            qCInfo(lcCore).noquote() << strWho << "对位：位置" << nPosition << "/" << nPositions << "记下了";
            replyFilm(job, plc::s_nResultNextPos);
            return;
        }
        // 20261127 ZJH 没成：拍到一半的位置也作废（下一件从位置 1 起）
        if (!solution.bOk) {
            dropShots();
        }
        appendAlignRecord(job, solution);
        {
            std::lock_guard<std::mutex> lock(m_mutexFilm);
            AlignState& state = m_mapAlign[nShotId];
            state.bHas = true;
            state.dtTime = QDateTime::currentDateTime();
            state.solution = solution;
            ++state.nCount;
        }
        filmChanged();
        if (!solution.bOk) {
            postAlarm(QStringLiteral("%1 对位没成（回 %2）：%3").arg(strWho).arg(solution.nCode).arg(solution.strWhy));
            replyFilm(job, solution.nCode);
            return;
        }
        qCInfo(lcCore).noquote() << QStringLiteral("%1 对位：ΔX %2、ΔY %3 mm，Δθ %4°，%5（对拢后最大差 %6 mm）")
                                        .arg(strWho)
                                        .arg(solution.dX, 0, 'f', 4)
                                        .arg(solution.dY, 0, 'f', 4)
                                        .arg(solution.dT, 0, 'f', 4)
                                        .arg(solution.bInPosition ? QStringLiteral("到位") : QStringLiteral("没到位"))
                                        .arg(solution.dMaxResidualMm, 0, 'f', 4);
        // 20261128 ZJH UVW 平台（docs/20 第 2.2 节）：换成 ΔU、ΔV、ΔW（或者目标 U、V、W）、到位
        if (job.bUvw) {
            const align::StagePose poseNow{job.ptAxis.x(), job.ptAxis.y(), job.dAxisT};
            const uvw::Values reply =
                uvw::replyOf(job.shot.alignment.listUvw, poseNow, job.uvwNow, solution.dX, solution.dY, solution.dT,
                             job.shot.alignment.strUvwReply == QStringLiteral("target"));
            qCInfo(lcCore).noquote() << strWho
                                     << (job.shot.alignment.strUvwReply == QStringLiteral("target")
                                             ? QStringLiteral("回 U、V、W 目标：")
                                             : QStringLiteral("回 ΔU、ΔV、ΔW："))
                                     << reply.dU << reply.dV << reply.dW;
            replyFilm(job, shot_code::s_nOk,
                      {plc::scaledValue(reply.dU, job.nDecimals), plc::scaledValue(reply.dV, job.nDecimals),
                       plc::scaledValue(reply.dW, job.nDecimals), solution.bInPosition ? 1 : 0});
            return;
        }
        // 20261126 ZJH 回复区四个双字：ΔX、ΔY、Δθ（×10ⁿ）、到位（1 / 0）
        replyFilm(job, shot_code::s_nOk,
                  {plc::scaledValue(solution.dX, job.nDecimals), plc::scaledValue(solution.dY, job.nDecimals),
                   plc::scaledValue(solution.dT, job.nDecimals), solution.bInPosition ? 1 : 0});
    };
    QString strErr;
    const int nCode = fnCapture(job, fnDone, strErr);
    // 20261126 ZJH 排不进；20261127 ZJH 拍到一半的位置作废
    if (nCode != 0) {
        dropShots();
        qCWarning(lcCore).noquote() << strWho << "对位没拍成：" << strErr;
        replyFilm(job, nCode);
    }
}

}  // namespace gw
