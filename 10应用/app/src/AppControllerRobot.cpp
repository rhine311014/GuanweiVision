// 20261128 ZJH 界面控制器的机器人取料部分（docs/20 第 3 节）：拍照位设成机器人取料、品种里示教标准抓取、
// 开始生产前的检查、PLC「取下一颗」「取失败」逐件给抓取位。
// 换算在内核 gw/core/Robot 里（检测时 Executor 已经把每件的位姿换成了抓取位），这里只管示教、存、逐件回。
//
// 线程：示教、改设置在界面线程；「取下一颗」「取失败」在通讯线程里派；一拍的件在工作线程里交过来。
// 逐件取的状态由 m_mutexFilm 保护。
#include <cmath>

#include "AppController.h"
#include "gw/core/Log.h"
#include "gw/core/PlcMap.h"

namespace gw {

namespace {

const QString s_strMulti = QStringLiteral("multi");  // 20261128 ZJH 「一张图几件」= 多件

// 20261128 ZJH 「取下一颗」的回复码（docs/20 第 3.3 节）
constexpr int s_nPickOk = 1;    // 20261128 ZJH 这件 OK
constexpr int s_nPickNg = 2;    // 20261128 ZJH 这件 NG（PLC 跳过）
constexpr int s_nPickDone = 3;  // 20261128 ZJH 这一拍的件都给完了

// 20261128 ZJH 是不是机器人取料的拍照位
bool isRobotShot(const Shot& shot) {
    return shot.strPieces == s_strMulti && shot.multi.isRobot();
}

}  // namespace

// ================================================================ 调机：设置和示教

// 20261128 ZJH 当前品种里某个机器人取料拍照位的示教和参数
RobotRecipe AppController::robotRecipe(int nShotId) const {
    return doc() ? doc()->mapRecipes.value(currentRecipeNo()).mapRobots.value(nShotId) : RobotRecipe{};
}

// 20261128 ZJH 当前拍照位是不是机器人取料
bool AppController::setShotRobot(const QString& strRobot, QString& strErr) {
    return setShotRobot(m_nShotId, strRobot, strErr);  // 20261128 ZJH 和指定拍照位走同一条路
}

// 20261128 ZJH 指定拍照位是不是机器人取料（系统设置的平台类型页）
bool AppController::setShotRobot(int nShotId, const QString& strRobot, QString& strErr) {
    const int nId = nShotId;
    if (!strRobot.isEmpty() && strRobot != QStringLiteral("fixed") && strRobot != QStringLiteral("onRobot")) {
        strErr = QStringLiteral("机器人取料只认“不是”“相机固定”“相机在机器人上”");
        return false;
    }
    const Shot* pShot = doc() ? findShot(doc()->project, nId) : nullptr;  // 20261128 ZJH 要改的那个拍照位
    if (!pShot || pShot->strPieces != s_strMulti) {
        strErr = QStringLiteral("机器人取料要先把「一张图几件」设成多件");
        return false;
    }
    if (pShot->multi.strRobot == strRobot) {
        return true;
    }
    const QString strOld = pShot->multi.strRobot;
    return commit(
        QStringLiteral("改机器人取料"),
        [&](Document& docEdit, QString& strWhy) {
            Shot* pEdit = findShot(docEdit.project, nId);
            if (!pEdit) {
                strWhy = QStringLiteral("没选中拍照位");
                return false;
            }
            pEdit->multi.strRobot = strRobot;
            // 20261128 ZJH 所在工位配上「当前轴位」「当前角度」的缺省地址（同改成对位）；回复数据 4 个双字压着别的握手项当场报
            if (!strRobot.isEmpty()) {
                for (Station& station : docEdit.project.listStations) {
                    if (!hasRobotShot(station)) {
                        continue;
                    }
                    plc::placeAxisDefault(station.plcHandshake);
                    plc::placeAxisThetaDefault(station.plcHandshake);
                    if (!plc::checkAlignHandshake(station.plcHandshake, strWhy)) {
                        strWhy = QStringLiteral("%1 的寄存器地址和机器人取料对不上：%2").arg(station.strName, strWhy);
                        return false;
                    }
                }
            }
            // 20261128 ZJH 相机固定 ↔ 相机在机器人上：示教的那一件换算的坐标系不一样了，各品种的示教作废（参数留着）
            if (!strOld.isEmpty() && !strRobot.isEmpty()) {
                for (Recipe& recipe : docEdit.mapRecipes) {
                    const auto it = recipe.mapRobots.find(nId);
                    if (it != recipe.mapRobots.end()) {
                        it->bPieceTaught = false;
                        it->bGripTaught = false;
                    }
                }
            }
            return true;
        },
        strErr);
}

// 20261128 ZJH 改当前拍照位、当前品种的对称、偏置、最大移动量
bool AppController::setRobotRecipe(const RobotRecipe& recipe, QString& strErr) {
    const int nShotId = m_nShotId;
    const int nRecipeNo = currentRecipeNo();
    if (!robot::checkRecipe(recipe, strErr)) {
        return false;
    }
    return commit(
        QStringLiteral("改机器人取料参数"),
        [&](Document& docEdit, QString& strWhy) {
            const auto it = docEdit.mapRecipes.find(nRecipeNo);
            if (it == docEdit.mapRecipes.end() || !findShot(std::as_const(docEdit.project), nShotId)) {
                strWhy = QStringLiteral("没选中拍照位或品种");
                return false;
            }
            // 20261128 ZJH 示教的东西不从这里改（只有两个示教按钮能动）
            const RobotRecipe recipeOld = it->mapRobots.value(nShotId);
            RobotRecipe recipeNew = recipeOld;
            recipeNew.nSymmetry = recipe.nSymmetry;
            recipeNew.dOffsetX = recipe.dOffsetX;
            recipeNew.dOffsetY = recipe.dOffsetY;
            recipeNew.dOffsetT = recipe.dOffsetT;
            recipeNew.dMaxMoveMm = recipe.dMaxMoveMm;
            recipeNew.dMaxMoveDeg = recipe.dMaxMoveDeg;
            it->mapRobots.insert(nShotId, recipeNew);
            return true;
        },
        strErr, QStringLiteral("robotRecipe:%1:%2").arg(nRecipeNo).arg(nShotId));
}

// 20261128 ZJH 示教第一步：钉图上当前件的像素位置、角度
bool AppController::teachRobotPiece(QString& strErr) {
    const Shot* pShot = currentShot();
    const ShotResult* pResult = result();
    const ShotImages* pImages = pinned();
    if (!pShot || !isRobotShot(*pShot)) {
        strErr = QStringLiteral("当前拍照位不是机器人取料");
        return false;
    }
    if (pShot->acquire.listCameraIds.size() != 1) {
        strErr = QStringLiteral("机器人取料只能用一台相机");
        return false;
    }
    if (!pResult || !pImages || pImages->isEmpty()) {
        strErr = QStringLiteral("还没有图：放一件，先〔抓一帧〕");
        return false;
    }
    const int nPiece = currentPieceIndex();
    if (nPiece < 0 || nPiece >= pResult->listPieces.size() || !pResult->listPieces[nPiece].pose) {
        strErr = QStringLiteral("钉图上没有找到件（或者没选中）：在图上点一下要示教的那一件");
        return false;
    }
    const Pose2D posePx = *pResult->listPieces[nPiece].pose;
    const int nShotId = pShot->nId;
    const int nRecipeNo = currentRecipeNo();
    RobotRecipe recipe = robotRecipe(nShotId);
    recipe.nCameraId = pShot->acquire.listCameraIds.first();
    recipe.dPxX = posePx.dX;
    recipe.dPxY = posePx.dY;
    recipe.dPxAngle = posePx.dAngleDeg;
    recipe.dShotX = 0;
    recipe.dShotY = 0;
    recipe.dShotT = 0;
    // 20261128 ZJH 相机在机器人上：还要知道拍这张图时机器人在哪
    if (pShot->multi.robotOnHand()) {
        const auto itPose = m_mapPinnedPose.constFind(nShotId);
        if (itPose == m_mapPinnedPose.constEnd()) {
            strErr = QStringLiteral(
                "抓这张图的时候没读到 PLC 写的机器人位姿（相机在机器人上，要知道拍照时机器人在哪）："
                "连上 PLC、让它把当前轴位和当前角度写好，再〔抓一帧〕");
            return false;
        }
        recipe.dShotX = itPose->dX;
        recipe.dShotY = itPose->dY;
        recipe.dShotT = itPose->dT;
    }
    recipe.bPieceTaught = true;
    recipe.bGripTaught = false;  // 20261128 ZJH 换了示教的那一件，原来的抓取位对不上了，要重新记
    recipe.strTaughtTime = QDateTime::currentDateTime().toString(Qt::ISODate);
    const QString strWhat = QStringLiteral("示教机器人取料的那一件（%1，第 %2 件）")
                                .arg(pShot->strName)
                                .arg(pResult->listPieces[nPiece].nIndex);
    if (!commit(
            QStringLiteral("示教机器人取料的那一件"),
            [&](Document& docEdit, QString& strWhy) {
                const auto it = docEdit.mapRecipes.find(nRecipeNo);
                if (it == docEdit.mapRecipes.end()) {
                    strWhy = QStringLiteral("品种不存在");
                    return false;
                }
                it->mapRobots.insert(nShotId, recipe);
                return true;
            },
            strErr)) {
        return false;
    }
    logOp(strWhat);
    return true;
}

// 20261128 ZJH 示教第二步：抓起那一件时机器人的位姿记成抓取位
bool AppController::teachRobotGrip(const align::StagePose& pose, QString& strErr) {
    const Shot* pShot = currentShot();
    if (!pShot || !isRobotShot(*pShot)) {
        strErr = QStringLiteral("当前拍照位不是机器人取料");
        return false;
    }
    if (!std::isfinite(pose.dX) || !std::isfinite(pose.dY) || !std::isfinite(pose.dT)) {
        strErr = QStringLiteral("抓取位的 X、Y、θ 要填数");
        return false;
    }
    const int nShotId = pShot->nId;
    const int nRecipeNo = currentRecipeNo();
    RobotRecipe recipe = robotRecipe(nShotId);
    if (!recipe.bPieceTaught) {
        strErr = QStringLiteral("先〔记下这一件〕，再把机器人走到抓得起它的位置记抓取位");
        return false;
    }
    recipe.dGripX = pose.dX;
    recipe.dGripY = pose.dY;
    recipe.dGripT = pose.dT;
    recipe.bGripTaught = true;
    recipe.strTaughtTime = QDateTime::currentDateTime().toString(Qt::ISODate);
    const QString strWhat = QStringLiteral("示教机器人抓取位（%1，X %2、Y %3、θ %4）")
                                .arg(pShot->strName)
                                .arg(pose.dX, 0, 'f', 3)
                                .arg(pose.dY, 0, 'f', 3)
                                .arg(pose.dT, 0, 'f', 3);
    if (!commit(
            QStringLiteral("示教机器人抓取位"),
            [&](Document& docEdit, QString& strWhy) {
                const auto it = docEdit.mapRecipes.find(nRecipeNo);
                if (it == docEdit.mapRecipes.end()) {
                    strWhy = QStringLiteral("品种不存在");
                    return false;
                }
                it->mapRobots.insert(nShotId, recipe);
                return true;
            },
            strErr)) {
        return false;
    }
    logOp(strWhat);
    return true;
}

// 20261128 ZJH 从 PLC 读当前拍照位所在工位现在的机器人位姿
bool AppController::readRobotPose(align::StagePose& poseOut) const {
    const Station* pStation = currentStation();
    return pStation && readStagePose(*pStation, poseOut);
}

// 20261128 ZJH 手眼标定的一句话（和对位标定共用：同一台相机上一次 PLC 触发的标定）
QString AppController::handEyeNote(int nCameraId) const {
    return alignCalibNote(nCameraId);
}

// 20261128 ZJH 清掉手眼标定
bool AppController::clearHandEye(int nCameraId, QString& strErr) {
    return commit(
        QStringLiteral("清掉手眼标定"),
        [&](Document& docEdit, QString& strWhy) {
            Camera* pCamera = findCamera(docEdit.project, nCameraId);
            if (!pCamera) {
                strWhy = QStringLiteral("相机不存在");
                return false;
            }
            pCamera->handEye = AlignCalib{};
            return true;
        },
        strErr);
}

// 20261128 ZJH 调机重算时这个拍照位抓图那一刻的机器人位姿
std::optional<align::StagePose> AppController::pinnedPoseOf(int nShotId) const {
    const auto it = m_mapPinnedPose.constFind(nShotId);
    if (it == m_mapPinnedPose.constEnd()) {
        return std::nullopt;
    }
    return *it;
}

// ================================================================ 开始生产前

// 20261128 ZJH 机器人取料的拍照位：一台相机、单拍、做过标定、示教过；相机在机器人上的工位要能读机器人位姿
bool AppController::robotShotsReady(QString& strWhy) const {
    const Recipe recipe = doc()->mapRecipes.value(currentRecipeNo());
    for (const Station& station : doc()->project.listStations) {
        for (const Shot& shot : station.listShots) {
            if (!isRobotShot(shot)) {
                continue;
            }
            const QString strWho = QStringLiteral("%1 · %2").arg(station.strName, shot.strName);
            if (shot.acquire.listCameraIds.size() != 1 || shot.acquire.strMode != QStringLiteral("single")) {
                strWhy = QStringLiteral("%1 是机器人取料，只能一台相机、单拍，不能启动").arg(strWho);
                return false;
            }
            robot::Mount mount;
            QString strMount;
            if (!robot::mountOf(doc()->project, shot, mount, strMount)) {
                strWhy = QStringLiteral("%1 是机器人取料，%2，不能启动").arg(strWho, strMount);
                return false;
            }
            const RobotRecipe robotNow = recipe.mapRobots.value(shot.nId);
            if (!robotNow.isTaught()) {
                strWhy = QStringLiteral(
                             "%1 是机器人取料，品种「%2」还没示教抓取（放一件〔记下这一件〕，"
                             "再把机器人走到抓得起它的位置〔记下抓取位〕），不能启动")
                             .arg(strWho, recipe.strName);
                return false;
            }
            if (robotNow.nCameraId != shot.acquire.listCameraIds.first()) {
                strWhy =
                    QStringLiteral("%1 是机器人取料，品种「%2」示教时用的相机和现在的不是同一台，要重新示教，不能启动")
                        .arg(strWho, recipe.strName);
                return false;
            }
            // 20261128 ZJH 相机在机器人上：每拍都要 PLC 写当时的机器人位姿
            if (shot.multi.robotOnHand()) {
                if (!plcSettings().isEnabled() || station.plcHandshake.nAxis < 0 ||
                    station.plcHandshake.nAxisTheta < 0) {
                    strWhy = QStringLiteral(
                                 "%1 是机器人取料（相机在机器人上），每拍要知道机器人在哪：设好 PLC，"
                                 "工位「%2」设当前轴位和当前角度的地址，不能启动")
                                 .arg(strWho, station.strName);
                    return false;
                }
            }
            // 20261128 ZJH 设了 PLC：回复数据的 4 个双字（「取下一颗」、标定走位）不能压到别的握手项
            QString strHs;
            if (plcSettings().isEnabled() && !plc::checkAlignHandshake(station.plcHandshake, strHs)) {
                strWhy = QStringLiteral("%1 的寄存器不对，不能启动：%2").arg(station.strName, strHs);
                return false;
            }
        }
    }
    return true;
}

// ================================================================ 逐件取

// 20261128 ZJH 一拍机器人取料的结果交给逐件取（工作线程里调）
void AppController::noteRobotPicks(const ShotResult& result) {
    {
        std::lock_guard<std::mutex> lock(m_mutexFilm);
        // 20261128 ZJH 这一拍没换成抓取位（没标定、没示教、缺位姿）：上一拍的件不能再给出去
        if (!result.bRobotGrip) {
            m_mapRobotPicks.erase(result.nShotId);
            return;
        }
        RobotPicks picks;
        picks.nSeq = result.nSeq;
        for (const PieceResult& piece : result.listPieces) {
            if (piece.eState == PieceState::Empty) {
                continue;  // 20261128 ZJH 空穴位不给
            }
            RobotPick pick;
            pick.nIndex = piece.nIndex;
            pick.bOk = piece.eState == PieceState::Ok && piece.poseMm.has_value();
            if (piece.poseMm) {
                pick.dX = piece.poseMm->dX;
                pick.dY = piece.poseMm->dY;
                pick.dT = piece.poseMm->dAngleDeg;
            }
            picks.listPicks.append(pick);
        }
        m_mapRobotPicks[result.nShotId] = picks;
    }
    filmChanged();
}

// 20261128 ZJH 「取下一颗」：件号、X、Y、θ
void AppController::robotPickNext(const FilmJob& job) {
    int nCode = shot_code::s_nNotTrained;  // 20261128 ZJH 这个拍照号还没拍（或者最近一拍没换成抓取位）
    QList<qint32> listData{0, 0, 0, 0};    // 20261128 ZJH 没给出时全 0，PLC 不会读到上一件的坐标
    {
        std::lock_guard<std::mutex> lock(m_mutexFilm);
        const auto it = m_mapRobotPicks.find(job.shot.nId);
        if (it != m_mapRobotPicks.end()) {
            RobotPicks& picks = it->second;
            if (picks.nNext >= picks.listPicks.size()) {
                nCode = s_nPickDone;
            } else {
                const RobotPick& pick = picks.listPicks[picks.nNext++];
                nCode = pick.bOk ? s_nPickOk : s_nPickNg;
                listData = {pick.nIndex, plc::scaledValue(pick.dX, job.nDecimals),
                            plc::scaledValue(pick.dY, job.nDecimals), plc::scaledValue(pick.dT, job.nDecimals)};
            }
        }
    }
    filmChanged();
    replyFilm(job, nCode, listData);
}

// 20261128 ZJH 「取失败」：参数 2 是件号，要是这一拍已经给出去的那几件之一
void AppController::robotPickFail(const FilmJob& job) {
    int nCode = shot_code::s_nBadParam;
    {
        std::lock_guard<std::mutex> lock(m_mutexFilm);
        const auto it = m_mapRobotPicks.find(job.shot.nId);
        if (it != m_mapRobotPicks.end()) {
            RobotPicks& picks = it->second;
            for (int i = 0; i < picks.nNext && i < picks.listPicks.size(); ++i) {
                if (picks.listPicks[i].nIndex == job.command.nParam2) {
                    picks.listPicks[i].bFailed = true;
                    nCode = shot_code::s_nOk;
                    break;
                }
            }
        }
    }
    if (nCode == shot_code::s_nOk) {
        qCInfo(lcCore).noquote() << job.strStation << job.shot.strName << "机器人取失败：第" << job.command.nParam2
                                 << "件";
    } else {
        qCWarning(lcCore).noquote() << job.strStation << job.shot.strName << "取失败的件号" << job.command.nParam2
                                    << "不是这一拍给出去的件，回" << nCode;
    }
    filmChanged();
    replyFilm(job, nCode);
}

}  // namespace gw
