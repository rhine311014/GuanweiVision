// 20261119 ZJH 执行器实现
#include "gw/core/Executor.h"

#include <future>
#include <system_error>
#include <thread>

#include <QElapsedTimer>
#include <algorithm>
#include <cmath>
#include <exception>
#include <tuple>

#include "gw/core/BlueFilm.h"
#include "gw/core/Follow.h"
#include "gw/core/Log.h"
#include "gw/core/Robot.h"

namespace gw {

namespace {

// 20261119 ZJH 读工具参数里的 frame：返回它跟随的定位工具 id；"image" 或没有返回 0（与 FrameRef 同一套解析）
int frameToolId(const ParamSet& params) {
    return FrameRef::fromParam(params.text(QStringLiteral("frame"))).nLocatorId;
}

// 20261119 ZJH 在已跑过的工具里找某 id
const ToolRun* findRun(const QList<ToolRun>& listRuns, int nToolId) {
    for (const ToolRun& run : listRuns) {
        if (run.nToolId == nToolId) {
            return &run;
        }
    }
    return nullptr;
}

// 20261119 ZJH 一个工具结果的原因前面加工具名，说清是哪个工具（硬规则 12）
QString reasonWithTool(const ToolRun& run) {
    const QString strWhy = run.result.strReason.isEmpty() ? toolStatusText(run.result.nStatus) : run.result.strReason;
    return QStringLiteral("%1：%2").arg(run.strName, strWhy);
}

}  // namespace

ShotExecutor::ShotExecutor(const ToolRegistry& registry) : m_registry(registry) {}

// 20261119 ZJH 取工具实例
ITool* ShotExecutor::instance(const ToolEntry& tool, QString& strErr) {
    std::lock_guard<std::mutex> lock(m_mutexInstances);  // 20261125 ZJH 分段并行时几段同时来取
    auto it = m_mapInstances.find(tool.nId);
    // 20261119 ZJH 缓存里有且类型没变
    if (it != m_mapInstances.end() && it->second.first == tool.strType) {
        return it->second.second.get();
    }
    std::unique_ptr<ITool> pTool = m_registry.create(tool.strType, strErr);
    // 20261119 ZJH 造不出来：类型不认识或本版本不可用
    if (!pTool) {
        return nullptr;
    }
    ITool* pRaw = pTool.get();
    m_mapInstances[tool.nId] = {tool.strType, std::move(pTool)};
    return pRaw;
}

// 20261126 ZJH 预热
bool ShotExecutor::warmUp(const Document& doc, int nRecipeNo, int nStationId, QString& strErr) {
    const auto itRecipe = doc.mapRecipes.constFind(nRecipeNo);
    // 20261126 ZJH 品种不存在
    if (itRecipe == doc.mapRecipes.cend()) {
        strErr = QStringLiteral("没有品种号 %1").arg(nRecipeNo);
        return false;
    }
    for (const Station& station : doc.project.listStations) {
        if (nStationId > 0 && station.nId != nStationId) {
            continue;
        }
        for (const Shot& shot : station.listShots) {
            for (const ToolEntry& tool : shot.listTools) {
                QString strWhy;
                ITool* pImpl = instance(tool, strWhy);
                // 20261126 ZJH 本版本没有的工具：跑的时候会明确报，这里不拦
                if (!pImpl) {
                    continue;
                }
                bool bOk = false;
                try {
                    bOk = pImpl->warmUp(paramsOf(itRecipe.value(), tool, *pImpl), strWhy);
                } catch (const std::exception& ex) {
                    strWhy = QStringLiteral("预热出错（%1）").arg(QString::fromLocal8Bit(ex.what()));
                } catch (...) {
                    strWhy = QStringLiteral("预热出错（未知异常）");
                }
                if (!bOk) {
                    strErr = QStringLiteral("%1 · %2 · 「%3」准备不好：%4")
                                 .arg(station.strName, shot.strName, tool.strName, strWhy);
                    return false;
                }
            }
        }
    }
    return true;  // 20261126 ZJH 都准备好了
}

// 20261119 ZJH 工具参数集
ParamSet ShotExecutor::paramsOf(const Recipe& recipe, const ToolEntry& tool, const ITool& impl) {
    QMap<QString, QByteArray> mapModels;  // 20261119 ZJH 这个工具的模板：扩展名 -> 内容
    const QString strPrefix = QStringLiteral("tool%1.").arg(tool.nId);
    for (auto it = recipe.mapModels.cbegin(); it != recipe.mapModels.cend(); ++it) {
        if (it.key().startsWith(strPrefix)) {
            mapModels.insert(it.key().mid(strPrefix.size()), it.value());
        }
    }
    // 20261119 ZJH 品种里没有这个工具的参数：全用缺省值，不报错
    const JsonNode stored = recipe.mapToolParams.value(tool.nId, JsonNode::object());
    return ParamSet(stored, impl.params(), mapModels);
}

// 20261119 ZJH 跑一个拍照位
ShotResult ShotExecutor::run(const Document& doc, int nRecipeNo, int nShotId, const ShotImages& images,
                             const Deadline& deadline, const std::optional<align::StagePose>& optRobotPose) {
    QElapsedTimer timer;  // 20261119 ZJH 检测耗时
    timer.start();
    ShotResult result;
    result.nShotId = nShotId;
    result.nRecipeNo = nRecipeNo;
    // 20261119 ZJH 出错收尾：一件也没检，按 NG 报
    const auto fail = [&](int nCode, const QString& strReason) {
        result.eVerdict = Verdict::Ng;
        result.bOk = false;
        result.nCode = nCode;
        result.strReason = strReason;
        result.dMsInspect = timer.elapsed();
        return result;
    };
    const Shot* pShot = findShot(doc.project, nShotId);
    // 20261119 ZJH 拍照位不存在
    if (!pShot) {
        return fail(shot_code::s_nBadParam, QStringLiteral("拍照位 %1 不存在").arg(nShotId));
    }
    int nPlcBase = 0;  // 20261119 ZJH 所在工位的 PLC 基址
    // 20261119 ZJH 找工位
    for (const Station& station : doc.project.listStations) {
        for (const Shot& shot : station.listShots) {
            if (shot.nId == nShotId) {
                result.nStationId = station.nId;
                nPlcBase = station.nPlcBase;
            }
        }
    }
    result.nShotNo = pShot->nNo;
    const auto itRecipe = doc.mapRecipes.constFind(nRecipeNo);
    // 20261119 ZJH 品种不存在
    if (itRecipe == doc.mapRecipes.cend()) {
        return fail(shot_code::s_nBadParam, QStringLiteral("品种 %1 不存在").arg(nRecipeNo));
    }
    // 20261119 ZJH 散布本版本不支持；固定穴位的料盘（tray）用户 2026-11-24 定不做：明确报，不崩
    // 20261124 ZJH 连拍的每一张、线扫拼好的大图都按单拍跑（收图、拼图在取图那一层做）
    if (pShot->acquire.strMode != QStringLiteral("single") && pShot->acquire.strMode != QStringLiteral("burst") &&
        pShot->acquire.strMode != QStringLiteral("linescan")) {
        return fail(shot_code::s_nBadParam,
                    QStringLiteral("%1：取图方式 %2 本版本不支持").arg(pShot->strName, pShot->acquire.strMode));
    }
    const bool bMulti = pShot->strPieces == QStringLiteral("multi");  // 20261124 ZJH 一图多件
    const bool bArray = pShot->strPieces == QStringLiteral("array");  // 20261126 ZJH 阵列（拍角）
    // 20261126 ZJH 对位（docs/17）：工具照单件跑一遍（可以按相机分段），对位点怎么取、补偿怎么算在收到「对位」那一步做
    const bool bAlign = pShot->strPieces == QStringLiteral("align");
    if (pShot->strPieces != QStringLiteral("single") && !bMulti && !bArray && !bAlign) {
        return fail(shot_code::s_nBadParam,
                    QStringLiteral("%1：%2 本版本不支持").arg(pShot->strName, pShot->strPieces));
    }
    // 20261125 ZJH 按相机分段（两个以上指定了相机的图像源）
    const QList<CameraSegment> listSegments = cameraSegments(*pShot, [&](const ToolEntry& tool) {
        QString strErr;
        ITool* pImpl = instance(tool, strErr);
        return pImpl ? static_cast<int>(paramsOf(itRecipe.value(), tool, *pImpl).number(QStringLiteral("camera"))) : 0;
    });
    // 20261125 ZJH 两个图像源用了同一台相机：每台相机只能开一段
    for (qsizetype i = 0; i < listSegments.size(); ++i) {
        for (qsizetype k = i + 1; k < listSegments.size(); ++k) {
            if (listSegments[i].nCameraId == listSegments[k].nCameraId) {
                const Camera* pCamera = findCamera(doc.project, listSegments[i].nCameraId);
                return fail(
                    shot_code::s_nBadParam,
                    QStringLiteral("%1：%2被两个图像源用了，每台相机只能开一段")
                        .arg(pShot->strName,
                             pCamera ? pCamera->strName : QStringLiteral("相机 %1").arg(listSegments[i].nCameraId)));
            }
        }
    }
    if (!listSegments.isEmpty() && bMulti) {
        return fail(
            shot_code::s_nBadParam,
            QStringLiteral("%1：一图多件和按相机分段（几个图像源各用一台相机）这一版不能一起用").arg(pShot->strName));
    }
    if (!listSegments.isEmpty() && pShot->acquire.strMode != QStringLiteral("single")) {
        return fail(shot_code::s_nBadParam,
                    QStringLiteral("%1：按相机分段（几个图像源各用一台相机）只支持单拍").arg(pShot->strName));
    }
    // 20261126 ZJH 阵列（拍角）：只许一台相机、单拍（docs/09 B8）
    if (bArray && (!listSegments.isEmpty() || pShot->acquire.strMode != QStringLiteral("single"))) {
        return fail(shot_code::s_nBadParam, QStringLiteral("%1：阵列（拍角）只支持一台相机、单拍").arg(pShot->strName));
    }
    // 20261126 ZJH 换毫米的比例：只用一台相机的拍照位，这台相机标定过（九点、标定板、手填的像素当量）就按相机的，
    // 没有才按品种里填的（docs/待确认 393）。做法是这一拍用的品种副本里把比例换掉，下面各条路（单件、多件、阵列）就都一致
    Recipe recipeRun = itRecipe.value();
    std::tie(recipeRun.dMmPerPxX, recipeRun.dMmPerPxY) = bluefilm::shotMmPerPx(doc.project, recipeRun, *pShot);
    // 20261119 ZJH 单件恒为 1 件；20261124 ZJH 一图多件：找到几件算几件
    if (!listSegments.isEmpty()) {
        result.bSegments = true;
        result.listPieces.append(runSegments(*pShot, nPlcBase, doc.project, recipeRun, images, deadline, listSegments));
    } else if (bMulti) {
        QString strWhy;
        int nCode = 0;
        // 20261124 ZJH 整拍没检成（没有定位工具、没填比例、定位工具出错）
        if (!runMulti(*pShot, nPlcBase, recipeRun, images, deadline, result, strWhy, nCode)) {
            return fail(nCode, strWhy);
        }
        // 20261128 ZJH 机器人取料（docs/20 第 3 节）：每件的坐标换成机器人的抓取位；没标定、没示教整拍没检成
        if (pShot->multi.isRobot()) {
            if (!images.isEmpty()) {
                result.nImageWidth = images.first().image.width();
                result.nImageHeight = images.first().image.height();
            }
            // 20261128 ZJH 件留着（调机时要在钉图上点件示教），整拍的码是负数：PLC 的多件结果区全写 0，不会拿图上的毫米当抓取位
            if (!robot::applyPicks(doc.project, recipeRun, *pShot, optRobotPose, result, nCode, strWhy)) {
                return fail(nCode, strWhy);
            }
        }
    } else if (bArray) {
        QString strWhy;
        int nCode = 0;
        // 20261126 ZJH 整拍没检成（没有定位工具、没图、定位工具出错）
        if (!runArray(*pShot, nPlcBase, recipeRun, images, deadline, result, strWhy, nCode)) {
            return fail(nCode, strWhy);
        }
    } else {
        result.listPieces.append(runPiece(*pShot, nPlcBase, recipeRun, images, 1, deadline));
    }
    // 20261119 ZJH 汇总：有判定工具才有 OK / NG
    bool bHasJudge = false;
    for (const ToolEntry& tool : pShot->listTools) {
        if (tool.strType == QStringLiteral("judge")) {
            bHasJudge = true;
        }
    }
    // 20261126 ZJH 阵列（拍角）不判好坏（docs/09 问题 A4）：有判定工具也按没有算，结果是“—”
    // 20261126 ZJH 对位（docs/17）同样不判好坏
    bHasJudge = bHasJudge && !bArray && !bAlign;
    result.bAlign = bAlign;
    result.eVerdict = bHasJudge ? Verdict::Ok : Verdict::None;
    result.nCode = bHasJudge ? shot_code::s_nOk : shot_code::s_nNone;
    // 20261124 ZJH 一图多件的件数不对（空盘、超过最多几件、不等于应有件数）：不论有没有判定工具都是 NG
    if (bMulti && !result.strReason.isEmpty()) {
        result.eVerdict = Verdict::Ng;
        result.nCode = shot_code::s_nNg;
    }
    // 20261119 ZJH 逐件看：任一件 NG 整拍 NG；超时不论有没有判定工具都算失败
    for (const PieceResult& piece : result.listPieces) {
        // 20261119 ZJH 原因取第一条；20261124 ZJH 多件时前面加第几件
        if (result.strReason.isEmpty() && !piece.strReason.isEmpty()) {
            result.strReason =
                bMulti ? QStringLiteral("件 %1：%2").arg(piece.nIndex).arg(piece.strReason) : piece.strReason;
        }
        for (const ToolRun& run : piece.listTools) {
            // 20261119 ZJH 超时：整拍 −4
            if (run.result.nStatus == tool_status::s_nTimeout) {
                result.eVerdict = Verdict::Ng;
                result.nCode = shot_code::s_nTimeout;
            }
        }
        // 20261119 ZJH 有判定工具时这一件 NG 就整拍 NG；码取第一件 NG 的
        if (bHasJudge && piece.eState != PieceState::Ok && result.eVerdict != Verdict::Ng) {
            result.eVerdict = Verdict::Ng;
            result.nCode = shot_code::s_nNg;
            // 20261124 ZJH 多件时某一件没找到边、超限都回 2：PLC 按件看状态，不能当成整拍没检（docs/06 第 6 节）
            for (const ToolRun& run : piece.listTools) {
                // 20261119 ZJH 第一个失败的工具决定汇总码（定位失败、未训练等）
                if (!bMulti && !run.result.ok() && run.strType != QStringLiteral("judge")) {
                    ITool* pImpl =
                        m_mapInstances.count(run.nToolId) ? m_mapInstances[run.nToolId].second.get() : nullptr;
                    result.nCode = summaryCodeOf(run.result.nStatus, pImpl && pImpl->isLocator());
                    break;
                }
            }
        }
    }
    // 20261126 ZJH 对位的拍没有判定，但有工具失败（对位点没找到、没训练）时不能算“没事”：汇总码取第一个失败的工具的，
    // 存图按它当 NG 存、记录里看得到（补偿算不算得出来另由「对位」那一步回给 PLC）
    if (bAlign && result.nCode == shot_code::s_nNone) {
        for (const PieceResult& piece : result.listPieces) {
            for (const ToolRun& run : piece.listTools) {
                // 20261127 ZJH 判定工具不算（对位的拍不判好坏，新建拍照位自带的判定没定上下限时是“不合格”，和对位无关）
                if (!run.result.ok() && run.strType != QStringLiteral("judge") && result.nCode == shot_code::s_nNone) {
                    ITool* pImpl =
                        m_mapInstances.count(run.nToolId) ? m_mapInstances[run.nToolId].second.get() : nullptr;
                    const int nCode = summaryCodeOf(run.result.nStatus, pImpl && pImpl->isLocator());
                    // 20261126 ZJH 测量工具没找到边（汇总成 2）在对位的拍上也算没检成
                    result.nCode = nCode < 0 ? nCode : shot_code::s_nCalcFailed;
                    result.eVerdict = Verdict::Ng;
                }
            }
        }
    }
    result.bOk = result.eVerdict == Verdict::Ok;
    // 20261119 ZJH 合格时不带原因
    if (result.bOk) {
        result.strReason.clear();
    }
    result.dMsInspect = timer.elapsed();
    return result;
}

// 20261124 ZJH 发送顺序
QList<int> multiPieceOrder(const QList<FoundPiece>& listFound, const MultiSetting& setting) {
    const bool bFirstX = setting.strFirstAxis == QStringLiteral("x");  // 20261124 ZJH 先按 X
    const auto first = [&](const FoundPiece& piece) { return bFirstX ? piece.pose.dX : piece.pose.dY; };
    const auto second = [&](const FoundPiece& piece) { return bFirstX ? piece.pose.dY : piece.pose.dX; };
    const auto extent = [&](const FoundPiece& piece) { return bFirstX ? piece.dWidth : piece.dHeight; };
    QList<int> listIndex;  // 20261124 ZJH 下标
    for (int i = 0; i < listFound.size(); ++i) {
        listIndex.append(i);
    }
    // 20261124 ZJH 先按第一个轴排
    std::stable_sort(listIndex.begin(), listIndex.end(), [&](int a, int b) {
        return setting.bFirstDesc ? first(listFound[a]) > first(listFound[b])
                                  : first(listFound[a]) < first(listFound[b]);
    });
    // 20261124 ZJH 分行：和这一行头一件在第一个轴上差不到半件的算同一行
    QList<QList<int>> listRows;
    for (int nIndex : listIndex) {
        if (!listRows.isEmpty()) {
            const FoundPiece& head = listFound[listRows.back().front()];
            if (std::abs(first(listFound[nIndex]) - first(head)) < 0.5 * extent(head)) {
                listRows.back().append(nIndex);
                continue;
            }
        }
        listRows.append({nIndex});
    }
    // 20261124 ZJH 每一行里按第二个轴排，再连起来
    QList<int> listOrder;
    for (QList<int>& row : listRows) {
        std::stable_sort(row.begin(), row.end(), [&](int a, int b) {
            return setting.bSecondDesc ? second(listFound[a]) > second(listFound[b])
                                       : second(listFound[a]) < second(listFound[b]);
        });
        listOrder.append(row);
    }
    return listOrder;
}

// 20261124 ZJH 一图多件
bool ShotExecutor::runMulti(const Shot& shot, int nPlcBase, const Recipe& recipe, const ShotImages& images,
                            const Deadline& deadline, ShotResult& result, QString& strReason, int& nCode) {
    // 20261124 ZJH 坐标要换毫米：品种里没填比例时不能发（不能拿像素冒充毫米）
    if (recipe.dMmPerPxX <= 0 || recipe.dMmPerPxY <= 0) {
        strReason =
            QStringLiteral("%1：一图多件要发毫米坐标，品种「%2」还没填毫米 / 像素比例（或者到〔标定〕页给相机标定）")
                .arg(shot.strName, recipe.strName);
        nCode = shot_code::s_nNotTrained;
        return false;
    }
    // 20261124 ZJH 第一个定位工具
    int nLoc = -1;
    for (int i = 0; i < shot.listTools.size() && nLoc < 0; ++i) {
        QString strErr;
        const ITool* pImpl = instance(shot.listTools[i], strErr);
        if (pImpl && pImpl->isLocator()) {
            nLoc = i;
        }
    }
    // 20261124 ZJH 没有定位工具：找不出件
    if (nLoc < 0) {
        strReason = QStringLiteral("%1：一图多件要先加一个定位工具（轮廓匹配），软件才找得到每一件").arg(shot.strName);
        nCode = shot_code::s_nNotTrained;
        return false;
    }
    // 20261126 ZJH 评审改：图像预处理排在定位工具后面的话，每一件都要把整张图再处理一遍、各留一张整图
    // （几十件、大图时又慢又占内存），而它本来和件无关：明确报，让人挪到定位工具前面（只处理一次，各件共用）
    for (int i = nLoc + 1; i < shot.listTools.size(); ++i) {
        if (shot.listTools[i].strType == QStringLiteral("preprocess")) {
            strReason = QStringLiteral("%1：一图多件时「%2」要排在定位工具「%3」前面（整张图只处理一次，每一件共用）")
                            .arg(shot.strName, shot.listTools[i].strName, shot.listTools[nLoc].strName);
            nCode = shot_code::s_nNotTrained;
            return false;
        }
    }
    // 20261126 ZJH 评审改：圆环展开排在定位工具前面的话，定位是在展开后的图上找件，件的坐标就不是拍到的图上的了
    // （画不到原图上，换成毫米发给 PLC 也是错的）：明确报。排在定位后面可以（每一件各展一次）
    for (int i = 0; i < nLoc; ++i) {
        if (toolReshapesImage(shot.listTools[i].strType)) {
            strReason = QStringLiteral("%1：一图多件时「%2」不能排在定位工具「%3」前面（件的坐标要按拍到的图给）")
                            .arg(shot.strName, shot.listTools[i].strName, shot.listTools[nLoc].strName);
            nCode = shot_code::s_nNotTrained;
            return false;
        }
    }
    const MultiSetting& setting = shot.multi;
    result.bMulti = true;
    // 20261124 ZJH 定位工具之前的工具（图像源）和定位工具本身只跑一次；多要一件，好知道有没有超过最多几件
    PieceResult common;
    std::optional<Pose2D> optPoseCommon;
    runTools(shot, nPlcBase, recipe, images, 1, deadline, 0, nLoc + 1, common, optPoseCommon, shot.listTools[nLoc].nId,
             std::min(setting.nMaxCount + 1, 100));
    // 20261124 ZJH 前面的工具（图像源）失败：没图可找
    for (int i = 0; i < nLoc; ++i) {
        const ToolRun& runBad = common.listTools[i];
        if (!runBad.result.ok()) {
            strReason = reasonWithTool(runBad);
            nCode = runBad.result.nStatus == tool_status::s_nTimeout ? shot_code::s_nTimeout
                                                                     : summaryCodeOf(runBad.result.nStatus, false);
            return false;
        }
    }
    const ToolRun runLoc = common.listTools.back();  // 20261124 ZJH 定位工具这一次
    QList<FoundPiece> listFound;                     // 20261124 ZJH 找到的各件（按分数从高到低）
    if (runLoc.result.ok()) {
        listFound = runLoc.result.listFound;
        // 20261124 ZJH 定位工具没报每一件（只有一个位姿）：当一件
        if (listFound.isEmpty() && runLoc.result.pose) {
            listFound.append({*runLoc.result.pose, 0, 0, 0, 0, runLoc.result.listGraphics.size()});
        }
    } else if (runLoc.result.nStatus != tool_status::s_nNotFound) {
        // 20261124 ZJH 没训练、超时、算不出：整拍没检成（没找到才是空盘）
        strReason = reasonWithTool(runLoc);
        nCode = runLoc.result.nStatus == tool_status::s_nTimeout ? shot_code::s_nTimeout
                                                                 : summaryCodeOf(runLoc.result.nStatus, true);
        return false;
    }
    const int nFound = static_cast<int>(listFound.size());  // 20261124 ZJH 实际找到几件
    // 20261124 ZJH 件数不对：整拍 NG，原因在这里先定（汇总时不论有没有判定工具都 NG）
    if (nFound == 0) {
        result.strReason = QStringLiteral("一件都没找到（空盘）");
    } else if (nFound > setting.nMaxCount) {
        result.strReason = QStringLiteral("找到的件超过最多几件（%1）").arg(setting.nMaxCount);
        listFound = listFound.mid(0, setting.nMaxCount);  // 20261124 ZJH 按分数留最高的那些
    } else if (setting.nExpectCount > 0 && nFound != setting.nExpectCount) {
        result.strReason = QStringLiteral("应有 %1 件，找到 %2 件").arg(setting.nExpectCount).arg(nFound);
    }
    // 20261124 ZJH 按发送顺序逐件跑后面的工具
    const QList<int> listOrder = multiPieceOrder(listFound, setting);
    for (int k = 0; k < listOrder.size(); ++k) {
        const FoundPiece& found = listFound[listOrder[k]];
        PieceResult piece;
        piece.nIndex = k + 1;
        piece.dWidth = found.dWidth;
        piece.dHeight = found.dHeight;
        piece.listTools = common.listTools.mid(0, nLoc);
        // 20261124 ZJH 定位工具在这一件上的结果：位姿、分数、只画这一件
        ToolRun runOne = runLoc;
        runOne.result.pose = found.pose;
        runOne.result.geo.optPoint =
            QPointF(found.pose.dX, found.pose.dY);  // 20261126 ZJH 几何结果的定位点也换成这一件的
        runOne.result.listGraphics = runLoc.result.listGraphics.mid(found.nFrom, found.nTo - found.nFrom);
        runOne.result.listFound.clear();
        for (ItemValue& item : runOne.result.listItems) {
            // 20261124 ZJH 分数换成这一件的（报每一件的定位工具才有）
            if (item.strKey == QStringLiteral("score") && found.dScore > 0) {
                item.dValue = found.dScore;
            }
        }
        piece.listTools.append(runOne);
        std::optional<Pose2D> optPose = found.pose;  // 20261124 ZJH 后面的工具跟随这一件
        runTools(shot, nPlcBase, recipe, images, piece.nIndex, deadline, nLoc + 1,
                 static_cast<int>(shot.listTools.size()), piece, optPose);
        finishPiece(piece, optPose);
        // 20261124 ZJH 毫米坐标：图像左上角为原点，乘品种比例
        if (piece.pose) {
            piece.poseMm =
                Pose2D{piece.pose->dX * recipe.dMmPerPxX, piece.pose->dY * recipe.dMmPerPxY, piece.pose->dAngleDeg};
        }
        result.listPieces.append(piece);
    }
    return true;
}

// 20261126 ZJH 阵列（拍角）
bool ShotExecutor::runArray(const Shot& shot, int nPlcBase, const Recipe& recipe, const ShotImages& images,
                            const Deadline& deadline, ShotResult& result, QString& strReason, int& nCode) {
    // 20261126 ZJH 第一个定位工具：它找晶粒
    int nLoc = -1;
    for (int i = 0; i < shot.listTools.size() && nLoc < 0; ++i) {
        QString strErr;
        const ITool* pImpl = instance(shot.listTools[i], strErr);
        if (pImpl && pImpl->isLocator()) {
            nLoc = i;
        }
    }
    // 20261126 ZJH 没有定位工具：找不出晶粒
    if (nLoc < 0) {
        strReason =
            QStringLiteral("%1：阵列（拍角）要先加一个定位工具（轮廓匹配），在一颗晶粒上训练，软件才找得到图里的晶粒")
                .arg(shot.strName);
        nCode = shot_code::s_nNotTrained;
        return false;
    }
    result.bArray = true;
    // 20261126 ZJH 没图：换不了坐标
    if (images.isEmpty() || images.first().isNull()) {
        strReason = QStringLiteral("%1：没有图").arg(shot.strName);
        nCode = shot_code::s_nGrabFailed;
        return false;
    }
    result.nImageWidth = images.first().image.width();
    result.nImageHeight = images.first().image.height();
    // 20261126 ZJH 工具列表照单件跑一遍，定位工具这一次找全部（后面的工具照常跟着分数最高的那颗，不参与判好坏）
    PieceResult piece;
    piece.nIndex = 1;
    std::optional<Pose2D> optPose;
    runTools(shot, nPlcBase, recipe, images, 1, deadline, 0, static_cast<int>(shot.listTools.size()), piece, optPose,
             shot.listTools[nLoc].nId, std::clamp(shot.array.nMaxFind, 1, 100));
    // 20261126 ZJH 定位工具前面的工具（图像源）失败：没图可找
    for (int i = 0; i < nLoc; ++i) {
        const ToolRun& runBad = piece.listTools[i];
        if (!runBad.result.ok()) {
            strReason = reasonWithTool(runBad);
            nCode = runBad.result.nStatus == tool_status::s_nTimeout ? shot_code::s_nTimeout
                                                                     : summaryCodeOf(runBad.result.nStatus, false);
            return false;
        }
    }
    const ToolRun& runLoc = piece.listTools[nLoc];  // 20261126 ZJH 定位工具这一次
    if (runLoc.result.ok()) {
        for (const FoundPiece& found : runLoc.result.listFound) {
            result.listArrayDice.append(QPointF(found.pose.dX, found.pose.dY));
        }
        // 20261126 ZJH 定位工具没报每一颗（只有一个位姿）：当一颗
        if (result.listArrayDice.isEmpty() && runLoc.result.pose) {
            result.listArrayDice.append(QPointF(runLoc.result.pose->dX, runLoc.result.pose->dY));
        }
    } else if (runLoc.result.nStatus != tool_status::s_nNotFound) {
        // 20261126 ZJH 没训练、超时、算不出：整拍没检成（没找到是“图里一颗都没有”，由拍角那一步回 −6）
        strReason = reasonWithTool(runLoc);
        nCode = runLoc.result.nStatus == tool_status::s_nTimeout ? shot_code::s_nTimeout
                                                                 : summaryCodeOf(runLoc.result.nStatus, true);
        return false;
    }
    finishPiece(piece, optPose);
    result.listPieces.append(piece);
    return true;
}

// 20261124 ZJH 一件跑完
void ShotExecutor::finishPiece(PieceResult& piece, const std::optional<Pose2D>& optPose) {
    piece.pose = optPose;
    // 20261119 ZJH 这一件：所有工具都成功（含判定）才算 OK
    piece.eState = PieceState::Ok;
    for (const ToolRun& run : piece.listTools) {
        if (!run.result.ok()) {
            piece.eState = PieceState::Ng;
        }
        // 20261119 ZJH 第一条失败原因
        if (!run.result.ok() && piece.strReason.isEmpty()) {
            piece.strReason = reasonWithTool(run);
        }
    }
}

// 20261119 ZJH 跑一件
PieceResult ShotExecutor::runPiece(const Shot& shot, int nPlcBase, const Recipe& recipe, const ShotImages& images,
                                   int nPieceIndex, const Deadline& deadline) {
    PieceResult piece;
    piece.nIndex = nPieceIndex;
    std::optional<Pose2D> optPose;  // 20261119 ZJH 前面最近一个定位工具在这一件上的位姿
    runTools(shot, nPlcBase, recipe, images, nPieceIndex, deadline, 0, static_cast<int>(shot.listTools.size()), piece,
             optPose);
    finishPiece(piece, optPose);
    return piece;
}

// 20261124 ZJH 按顺序跑一段工具
void ShotExecutor::runTools(const Shot& shot, int nPlcBase, const Recipe& recipe, const ShotImages& images,
                            int nPieceIndex, const Deadline& deadline, int nFrom, int nTo, PieceResult& piece,
                            std::optional<Pose2D>& optPose, int nCountToolId, int nCount) {
    QList<int> listIdx;
    for (int i = nFrom; i < nTo; ++i) {
        listIdx.append(i);
    }
    runToolList(shot, nPlcBase, recipe, images, nPieceIndex, deadline, listIdx, piece, optPose, nCountToolId, nCount);
}

// 20261126 ZJH 会交出处理后的图的工具
bool toolProducesImage(const QString& strType) {
    return strType == QStringLiteral("preprocess") || strType == QStringLiteral("unwrap");
}

// 20261126 ZJH 把图的形状也改了的工具
bool toolReshapesImage(const QString& strType) {
    return strType == QStringLiteral("unwrap");
}

// 20261126 ZJH 一个工具是在哪张图的坐标里量的（见头文件）
int imageSpaceAfter(const QList<ToolRun>& listEarlier) {
    for (qsizetype i = listEarlier.size() - 1; i >= 0; --i) {
        const ToolRun& run = listEarlier[i];
        // 20261126 ZJH 图像源：从这里起又是拍到的图
        if (run.strType == QStringLiteral("source")) {
            break;
        }
        if (toolReshapesImage(run.strType)) {
            return run.nToolId;
        }
    }
    return 0;
}

// 20261126 ZJH 两个工具是不是在同一张图的坐标里量的（见头文件）
bool sameImageSpace(const ToolRun& runOther, const QList<ToolRun>& listEarlier) {
    return runOther.nSpaceId == imageSpaceAfter(listEarlier);
}

// 20261126 ZJH 一个工具该用哪张图（见头文件）
ShotImages imagesAfter(const ShotImages& images, const QList<ToolRun>& listEarlier) {
    // 20261126 ZJH 从后往前找：先碰到图像源说明后面没有图像预处理；先碰到图像预处理就按它的
    for (qsizetype i = listEarlier.size() - 1; i >= 0; --i) {
        const ToolRun& run = listEarlier[i];
        if (run.strType == QStringLiteral("source")) {
            break;
        }
        if (!toolProducesImage(run.strType)) {
            continue;
        }
        // 20261126 ZJH 没处理成、没给出图，或者本来就没有图：后面的工具没有图可用
        if (!run.result.ok() || !run.result.optImage || images.isEmpty()) {
            return {};
        }
        ShotImages imagesOut = images;
        imagesOut[0].image = *run.result.optImage;
        return imagesOut;
    }
    return images;
}

// 20261125 ZJH 按下标跑一串工具
void ShotExecutor::runToolList(const Shot& shot, int nPlcBase, const Recipe& recipe, const ShotImages& images,
                               int nPieceIndex, const Deadline& deadline, const QList<int>& listIdx, PieceResult& piece,
                               std::optional<Pose2D>& optPose, int nCountToolId, int nCount, int nCameraId,
                               const Calib* pCalib) {
    // 20261119 ZJH 标定；20261125 ZJH 分段时用这台相机的像素当量（填了的话）
    const bool bCameraCalib = pCalib && pCalib->isValid();
    const Calib calib = bCameraCalib ? *pCalib : Calib{recipe.dMmPerPxX, recipe.dMmPerPxY};
    bool bTimedOut = false;  // 20261119 ZJH 已经超时：后面的工具不再跑
    // 20261119 ZJH 按顺序跑工具
    for (const int nTool : listIdx) {
        const ToolEntry& tool = shot.listTools[nTool];
        ToolRun run{tool.nId, tool.strType, tool.strName, {}, nCameraId};
        // 20261126 ZJH 它是在哪张图的坐标里量的（图像源总在拍到的图上）
        run.nSpaceId = tool.strType == QStringLiteral("source") ? 0 : imageSpaceAfter(piece.listTools);
        QElapsedTimer timerTool;
        timerTool.start();
        QString strErr;
        ITool* pImpl = instance(tool, strErr);
        // 20261119 ZJH 已超时：直接记 −4
        if (bTimedOut || deadline.expired()) {
            bTimedOut = true;
            run.result = ToolResult::failure(tool_status::s_nTimeout, QStringLiteral("整拍超时，没来得及跑"));
        } else if (!pImpl) {
            // 20261119 ZJH 本版本没有这个工具
            run.result = ToolResult::failure(tool_status::s_nCalcFailed, strErr);
        } else {
            ParamSet params = paramsOf(recipe, tool, *pImpl);
            // 20261124 ZJH 一图多件找全部：「找几个」临时改成最多几件
            if (nCountToolId != 0 && tool.nId == nCountToolId) {
                params.set(QStringLiteral("count"), JsonNode::number(nCount));
            }
            const int nFrameId = frameToolId(params);
            const ToolRun* pFrameRun = nFrameId ? findRun(piece.listTools, nFrameId) : nullptr;
            // 20261126 ZJH 评审改：跟随的定位和这个工具不在同一张图上（中间隔着圆环展开；界面不会这样挂，
            // 品种文件手改、老文件可能会）：位姿对不上，不能跟
            const bool bFrameOtherSpace = pFrameRun && pFrameRun->nSpaceId != run.nSpaceId;
            // 20261119 ZJH 框跟随的定位工具这一件上没找到：不计算，直接 −104
            if (bFrameOtherSpace) {
                run.result = ToolResult::failure(
                    tool_status::s_nNoLocator,
                    QStringLiteral("跟随的「%1」和它中间隔着圆环展开，不是同一张图上的位置，框没法跟随；"
                                   "在圆环展开后面另加一个定位工具")
                        .arg(pFrameRun->strName));
            } else if (nFrameId && (!pFrameRun || !pFrameRun->result.ok() || !pFrameRun->result.pose)) {
                const QString strLocName = pFrameRun ? pFrameRun->strName : QStringLiteral("定位工具");
                run.result = ToolResult::failure(tool_status::s_nNoLocator,
                                                 QStringLiteral("%1没找到，框没法跟随").arg(strLocName));
                // 20261125 ZJH 按相机分段：跟的定位在别的相机那段（本段看不到它），说清楚
                const ToolEntry* pFrameTool = nullptr;
                for (const ToolEntry& entry : shot.listTools) {
                    pFrameTool = entry.nId == nFrameId ? &entry : pFrameTool;
                }
                if (!pFrameRun && nCameraId > 0 && pFrameTool) {
                    run.result.strReason =
                        QStringLiteral("跟随的「%1」在别的相机那段，看不到；换成跟本段的定位").arg(pFrameTool->strName);
                }
            } else {
                // 20261119 ZJH 跟随的工具拿它 frame 指的那个定位工具的位姿（不是“最近跑的那个”——中间夹一个失败的定位工具时，
                // 那样会拿到空位姿，把局部坐标当成图像坐标量错地方）；不跟随的给最近一个成功的定位位姿，仅供参考
                const Pose2D* pPose = pFrameRun ? &*pFrameRun->result.pose : (optPose ? &*optPose : nullptr);
                // 20261126 ZJH 前面有图像预处理：这个工具用处理后的图（它没处理成就没有图）
                // 20261126 ZJH 图像源自己总是看拍到的原图（它是新的一段的开头）
                const ShotImages imagesTool =
                    tool.strType == QStringLiteral("source") ? images : imagesAfter(images, piece.listTools);
                const ToolContext ctx{imagesTool, pPose,    calib, nPieceIndex,   deadline, piece.listTools,
                                      nPlcBase,   shot.nNo, {},    shot.nNgItems, &images};
                // 20261119 ZJH 接住一切异常：工具不许把异常抛到外面
                try {
                    run.result = pImpl->run(ctx, params);
                } catch (const std::exception& ex) {
                    qCCritical(lcCore).noquote() << tool.strName << "抛出异常：" << ex.what();
                    run.result =
                        ToolResult::failure(tool_status::s_nCalcFailed,
                                            QStringLiteral("计算失败（%1）").arg(QString::fromLocal8Bit(ex.what())));
                } catch (...) {
                    qCCritical(lcCore).noquote() << tool.strName << "抛出未知异常";
                    run.result =
                        ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("计算失败（未知异常）"));
                }
                // 20261119 ZJH 跑完已过截止时间：结果作废，按超时报
                if (deadline.expired()) {
                    bTimedOut = true;
                    run.result = ToolResult::failure(tool_status::s_nTimeout, QStringLiteral("整拍超时"));
                }
                // 20261119 ZJH 定位工具成功：更新跟随用的位姿；失败：后面的工具没有位姿可跟
                if (pImpl->isLocator()) {
                    // 20261119 ZJH 只记成功的；失败的定位工具不清掉前面成功的位姿
                    // 20261126 ZJH 评审改：在圆环展开后的图上找到的位姿只给它后面的工具跟随用，不当成件的位姿
                    // （件的位姿要画在原图上、一图多件时还要换成毫米发给 PLC，展开图上的坐标不能混进去）
                    if (run.result.ok() && run.result.pose && run.nSpaceId == 0) {
                        optPose = run.result.pose;
                    }
                }
            }
        }
        run.result.dMs = timerTool.elapsed();
        // 20261125 ZJH 相机有自己的像素当量：输出项当场换成毫米（判定看到 mm 不再换）
        if (bCameraCalib) {
            itemsToMm(run.result.listItems, calib);
        }
        // 20261119 ZJH 判定工具的逐项判定挂到件上
        if (tool.strType == QStringLiteral("judge")) {
            piece.listItems = run.result.listJudged;
        }
        piece.listTools.append(run);
    }
}

// 20261125 ZJH 按相机分段
QList<CameraSegment> cameraSegments(const Shot& shot, const std::function<int(const ToolEntry&)>& fnCameraOf) {
    QList<CameraSegment> listSegments;
    for (int i = 0; i < shot.listTools.size(); ++i) {
        if (shot.listTools[i].strType != QStringLiteral("source")) {
            continue;
        }
        const int nCameraId = fnCameraOf(shot.listTools[i]);
        if (nCameraId > 0) {
            listSegments.append({nCameraId, i});
        }
    }
    return listSegments.size() >= 2 ? listSegments : QList<CameraSegment>{};
}

// 20261125 ZJH 按相机分段跑一件：第一段之前的工具照旧；各段并行（只用自己相机的图、只跟本段的定位、用自己的像素当量）；
// 判定、发送结果最后跑，看得到所有段的结果
PieceResult ShotExecutor::runSegments(const Shot& shot, int nPlcBase, const Project& project, const Recipe& recipe,
                                      const ShotImages& images, const Deadline& deadline,
                                      const QList<CameraSegment>& listSegments) {
    PieceResult piece;  // 20261125 ZJH 分段时整拍只有一件
    piece.nIndex = 1;
    const int nToolCount = static_cast<int>(shot.listTools.size());  // 20261125 ZJH 工具总数
    // 20261125 ZJH 判定、发送结果：不论排在哪都最后跑
    // 20261126 ZJH 评审改：变量计算也最后跑（它不用图，要取各段工具量到的数：两台相机各量一个宽度再相减）；
    // 最后这几个之间还是按列表里的先后
    const auto isTail = [&](int i) {
        const QString& strType = shot.listTools[i].strType;
        return strType == QStringLiteral("judge") || strType == QStringLiteral("send") ||
               strType == QStringLiteral("calc");
    };
    // 20261125 ZJH 先把所有工具实例造好，并行时只取缓存（instance() 有锁，这里先造免得各段抢着造）
    for (const ToolEntry& tool : shot.listTools) {
        QString strErr;  // 20261125 ZJH 造不出来的工具跑的时候会报，这里不管
        instance(tool, strErr);
    }
    std::optional<Pose2D> optPose;  // 20261125 ZJH 件的位姿（取第一段的定位）
    QList<int> listHead;            // 20261125 ZJH 第一段之前的工具
    for (int i = 0; i < listSegments.first().nSourceIndex; ++i) {
        // 20261125 ZJH 判定、发送结果留到最后
        if (!isTail(i)) {
            listHead.append(i);
        }
    }
    runToolList(shot, nPlcBase, recipe, images, 1, deadline, listHead, piece, optPose);
    // 20261125 ZJH 每段一份结果：这段跑出来的工具、这段定位的位姿
    struct SegmentPart {
        PieceResult piece;
        std::optional<Pose2D> optPose;
    };
    std::vector<SegmentPart> vecParts(static_cast<size_t>(listSegments.size()));
    std::vector<std::future<void>> vecFutures;  // 20261125 ZJH 每段一个线程
    for (qsizetype s = 0; s < listSegments.size(); ++s) {
        // 20261125 ZJH 这一段到下一段的图像源为止（最后一段到列表末尾）
        const int nEnd = s + 1 < listSegments.size() ? listSegments[s + 1].nSourceIndex : nToolCount;
        QList<int> listIdx;  // 20261125 ZJH 这一段的工具下标
        for (int i = listSegments[s].nSourceIndex; i < nEnd; ++i) {
            if (!isTail(i)) {
                listIdx.append(i);
            }
        }
        const int nCameraId = listSegments[s].nCameraId;  // 20261125 ZJH 这一段的相机
        ShotImages imagesSeg;                             // 20261125 ZJH 只要这台相机的图
        for (const Frame& frame : images) {
            if (frame.nCameraId == nCameraId) {
                imagesSeg.append(frame);
            }
        }
        const Camera* pCamera = findCamera(project, nCameraId);
        // 20261125 ZJH 这台相机的像素当量（没填为 0，runToolList 里退回品种比例）
        // 20261126 ZJH 做过九点标定的相机用标定的比例（盖过手填的像素当量，docs/09 第 2 节）
        const auto [dCamMmX, dCamMmY] = pCamera ? bluefilm::cameraMmPerPx(*pCamera) : std::pair{0.0, 0.0};
        const Calib calib{dCamMmX, dCamMmY};
        const QString strCamera = pCamera ? pCamera->strName : QStringLiteral("相机 %1").arg(nCameraId);
        const int nSourceId = shot.listTools[listSegments[s].nSourceIndex].nId;  // 20261125 ZJH 这一段的图像源
        const QString strSourceName = shot.listTools[listSegments[s].nSourceIndex].strName;
        SegmentPart& part = vecParts[static_cast<size_t>(s)];
        // 20261125 ZJH 一段的活：跑这段的工具；出了工具接不住的异常（内存不够之类）记成这段图像源失败，不能当成功
        // 20261128 ZJH 各段同时算时每段那条线程可以占几条并行线程：核数平分（和一起拍一样，docs/11 第 12 节）
        const int nShare =
            std::max(1, static_cast<int>(std::thread::hardware_concurrency()) / static_cast<int>(listSegments.size()));
        auto fnSegment = [this, &shot, nPlcBase, &recipe, imagesSeg, &deadline, listIdx, &part, nCameraId, calib,
                          strCamera, nSourceId, strSourceName, nShare]() {
            // 20261128 ZJH 这条线程先预留好并行线程再算（见 ToolRegistry::setThreadShareHook）
            if (const ToolRegistry::ThreadShareHook& fnShare = m_registry.threadShareHook()) {
                fnShare(nShare);
            }
            try {
                runToolList(shot, nPlcBase, recipe, imagesSeg, 1, deadline, listIdx, part.piece, part.optPose, 0, 0,
                            nCameraId, &calib);
            } catch (const std::exception& ex) {
                ToolRun run{nSourceId, QStringLiteral("source"), strSourceName, {}, nCameraId};
                run.result = ToolResult::failure(
                    tool_status::s_nCalcFailed,
                    QStringLiteral("%1那段没跑完（%2）").arg(strCamera, QString::fromLocal8Bit(ex.what())));
                part.piece.listTools.append(run);
            }
            // 20261125 ZJH 这台相机没出图：图像源的原因说清是哪台
            if (imagesSeg.isEmpty()) {
                for (ToolRun& run : part.piece.listTools) {
                    if (run.strType == QStringLiteral("source") && !run.result.ok()) {
                        run.result.strReason = QStringLiteral("%1没出图").arg(strCamera);
                    }
                }
            }
        };
        // 20261125 ZJH 起不了线程（系统资源不够）：就在这里顺着跑，慢一点但结果一样
        try {
            vecFutures.push_back(std::async(std::launch::async, fnSegment));
        } catch (const std::system_error&) {
            fnSegment();
        }
    }
    // 20261125 ZJH 等各段跑完（各段工具都按同一个截止时间收手）
    for (std::future<void>& future : vecFutures) {
        future.get();
    }
    // 20261125 ZJH 按段的顺序拼回这一件
    for (SegmentPart& part : vecParts) {
        piece.listTools.append(part.piece.listTools);
        // 20261125 ZJH 件的位姿取第一段的定位（画图用；分段时各段各有各的定位）
        if (!optPose && part.optPose) {
            optPose = part.optPose;
        }
    }
    // 20261125 ZJH 判定、发送结果：所有段跑完再跑
    QList<int> listTail;
    for (int i = 0; i < nToolCount; ++i) {
        if (isTail(i)) {
            listTail.append(i);
        }
    }
    runToolList(shot, nPlcBase, recipe, images, 1, deadline, listTail, piece, optPose);
    finishPiece(piece, optPose);
    return piece;  // 20261125 ZJH 所有工具（含判定）都成功才 OK
}

}  // namespace gw
