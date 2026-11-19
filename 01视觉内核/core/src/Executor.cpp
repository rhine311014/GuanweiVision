// 20261119 ZJH 执行器实现
#include "gw/core/Executor.h"

#include <QElapsedTimer>
#include <exception>

#include "gw/core/Follow.h"
#include "gw/core/Log.h"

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
                             const Deadline& deadline) {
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
    // 20261119 ZJH 连拍、线扫、料盘、散布本版本不支持：明确报，不崩
    if (pShot->acquire.strMode != QStringLiteral("single")) {
        return fail(shot_code::s_nBadParam,
                    QStringLiteral("%1：取图方式 %2 本版本不支持").arg(pShot->strName, pShot->acquire.strMode));
    }
    if (pShot->strPieces != QStringLiteral("single")) {
        return fail(shot_code::s_nBadParam,
                    QStringLiteral("%1：%2 本版本不支持").arg(pShot->strName, pShot->strPieces));
    }
    // 20261119 ZJH 逐件跑。单件时恒为 1 件；料盘、散布（P3、P5）在这里按件循环
    const int nPieces = 1;
    for (int nPiece = 1; nPiece <= nPieces; ++nPiece) {
        result.listPieces.append(runPiece(*pShot, nPlcBase, itRecipe.value(), images, nPiece, deadline));
    }
    // 20261119 ZJH 汇总：有判定工具才有 OK / NG
    bool bHasJudge = false;
    for (const ToolEntry& tool : pShot->listTools) {
        if (tool.strType == QStringLiteral("judge")) {
            bHasJudge = true;
        }
    }
    result.eVerdict = bHasJudge ? Verdict::Ok : Verdict::None;
    result.nCode = bHasJudge ? shot_code::s_nOk : shot_code::s_nNone;
    // 20261119 ZJH 逐件看：任一件 NG 整拍 NG；超时不论有没有判定工具都算失败
    for (const PieceResult& piece : result.listPieces) {
        // 20261119 ZJH 原因取第一条
        if (result.strReason.isEmpty() && !piece.strReason.isEmpty()) {
            result.strReason = piece.strReason;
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
            for (const ToolRun& run : piece.listTools) {
                // 20261119 ZJH 第一个失败的工具决定汇总码（定位失败、未训练等）
                if (!run.result.ok() && run.strType != QStringLiteral("judge")) {
                    ITool* pImpl =
                        m_mapInstances.count(run.nToolId) ? m_mapInstances[run.nToolId].second.get() : nullptr;
                    result.nCode = summaryCodeOf(run.result.nStatus, pImpl && pImpl->isLocator());
                    break;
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

// 20261119 ZJH 跑一件
PieceResult ShotExecutor::runPiece(const Shot& shot, int nPlcBase, const Recipe& recipe, const ShotImages& images,
                                   int nPieceIndex, const Deadline& deadline) {
    PieceResult piece;
    piece.nIndex = nPieceIndex;
    const Calib calib{recipe.dMmPerPxX, recipe.dMmPerPxY};  // 20261119 ZJH 标定
    std::optional<Pose2D> optPose;                          // 20261119 ZJH 前面最近一个定位工具在这一件上的位姿
    bool bTimedOut = false;                                 // 20261119 ZJH 已经超时：后面的工具不再跑
    // 20261119 ZJH 按顺序跑工具
    for (const ToolEntry& tool : shot.listTools) {
        ToolRun run{tool.nId, tool.strType, tool.strName, {}};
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
            const ParamSet params = paramsOf(recipe, tool, *pImpl);
            const int nFrameId = frameToolId(params);
            const ToolRun* pFrameRun = nFrameId ? findRun(piece.listTools, nFrameId) : nullptr;
            // 20261119 ZJH 框跟随的定位工具这一件上没找到：不计算，直接 −104
            if (nFrameId && (!pFrameRun || !pFrameRun->result.ok() || !pFrameRun->result.pose)) {
                const QString strLocName = pFrameRun ? pFrameRun->strName : QStringLiteral("定位工具");
                run.result = ToolResult::failure(tool_status::s_nNoLocator,
                                                 QStringLiteral("%1没找到，框没法跟随").arg(strLocName));
            } else {
                // 20261119 ZJH 跟随的工具拿它 frame 指的那个定位工具的位姿（不是“最近跑的那个”——中间夹一个失败的定位工具时，
                // 那样会拿到空位姿，把局部坐标当成图像坐标量错地方）；不跟随的给最近一个成功的定位位姿，仅供参考
                const Pose2D* pPose = pFrameRun ? &*pFrameRun->result.pose : (optPose ? &*optPose : nullptr);
                const ToolContext ctx{images, pPose, calib, nPieceIndex, deadline, piece.listTools, nPlcBase, shot.nNo};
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
                    if (run.result.ok() && run.result.pose) {
                        optPose = run.result.pose;
                    }
                }
            }
        }
        run.result.dMs = timerTool.elapsed();
        // 20261119 ZJH 判定工具的逐项判定挂到件上
        if (tool.strType == QStringLiteral("judge")) {
            piece.listItems = run.result.listJudged;
        }
        // 20261119 ZJH 第一条失败原因
        if (!run.result.ok() && piece.strReason.isEmpty()) {
            piece.strReason = reasonWithTool(run);
        }
        piece.listTools.append(run);
    }
    piece.pose = optPose;
    // 20261119 ZJH 这一件：所有工具都成功（含判定）才算 OK
    piece.eState = PieceState::Ok;
    for (const ToolRun& run : piece.listTools) {
        if (!run.result.ok()) {
            piece.eState = PieceState::Ng;
        }
    }
    return piece;
}

}  // namespace gw
