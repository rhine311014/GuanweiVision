// 20261119 ZJH 工位运行器实现
#include "gw/core/StationRunner.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QThread>
#include <algorithm>
#include <future>
#include <thread>
#include <vector>

#include "gw/core/Burst.h"
#include "gw/core/Log.h"

namespace gw {

StationRunner::StationRunner(const ToolRegistry& registry, IImageSource& source, int nStationId, RunnerOptions options)
    : m_registry(registry),
      m_source(source),
      m_nStationId(nStationId),
      m_options(options),
      m_executor(registry),
      m_queueTrigger(static_cast<std::size_t>(std::max(1, options.nTriggerQueue))) {
    m_thread = std::thread([this] { workerLoop(); });  // 20261119 ZJH 检测工作线程
}

StationRunner::~StationRunner() {
    m_bStop = true;  // 20261119 ZJH 工作线程最多再等一个取队列的超时就退出
    if (m_thread.joinable()) {
        m_thread.join();
    }
    // 20261123 ZJH 还排着没做的：告诉等结果的一方没做（PLC 那边要回失败，不能不回）
    while (std::optional<Job> optJob = m_queueTrigger.pop(0)) {
        if (optJob->fnDone) {
            optJob->fnDone(nullptr);
        }
        // 20261127 ZJH 一起拍的也一样
        if (optJob->fnGroupDone) {
            optJob->fnGroupDone(nullptr);
        }
    }
}

// 20261127 ZJH 这几个拍照号能不能一起拍
bool shotsCanGroup(const Project& project, int nStationId, const QList<int>& listShotNos, QString& strErr) {
    // 20261127 ZJH 一个都没选
    if (listShotNos.isEmpty()) {
        strErr = QStringLiteral("一起拍：没选拍照位");
        return false;
    }
    QList<int> listCameras;  // 20261127 ZJH 前面的拍照位已经占了的相机
    QList<int> listOwners;   // 20261127 ZJH 各是哪个拍照号占的
    for (qsizetype i = 0; i < listShotNos.size(); ++i) {
        const int nShotNo = listShotNos[i];
        // 20261127 ZJH 同一个拍照号选了两次
        if (listShotNos.indexOf(nShotNo) != i) {
            strErr = QStringLiteral("一起拍：拍照号 %1 选了两次").arg(nShotNo);
            return false;
        }
        const Shot* pShot = findShotByNo(project, nStationId, nShotNo);
        // 20261127 ZJH 拍照号不存在
        if (!pShot) {
            strErr = QStringLiteral("一起拍：工位 %1 没有拍照号 %2").arg(nStationId).arg(nShotNo);
            return false;
        }
        // 20261127 ZJH 只收单拍：连拍、线扫有自己的指令和收图办法
        if (pShot->acquire.strMode != QStringLiteral("single")) {
            strErr = QStringLiteral("一起拍：拍照号 %1（%2）%3，不能一起拍，只有单拍的拍照位可以")
                         .arg(nShotNo)
                         .arg(pShot->strName, pShot->acquire.strMode == QStringLiteral("burst")
                                                  ? QStringLiteral("是连拍")
                                                  : QStringLiteral("不是单拍"));
            return false;
        }
        // 20261127 ZJH 只收单件：一图多件、阵列、对位各有自己的结果区和指令
        if (pShot->strPieces != QStringLiteral("single")) {
            strErr =
                QStringLiteral("一起拍：拍照号 %1（%2）%3，不能一起拍，只有单件的拍照位可以")
                    .arg(nShotNo)
                    .arg(pShot->strName, pShot->strPieces == QStringLiteral("multi")   ? QStringLiteral("是一图多件")
                                         : pShot->strPieces == QStringLiteral("array") ? QStringLiteral("是阵列")
                                         : pShot->strPieces == QStringLiteral("align") ? QStringLiteral("是对位")
                                                                                       : QStringLiteral("不是单件"));
            return false;
        }
        // 20261127 ZJH 一个拍照位只能用一台相机（几台相机一个拍照位的，本来就是一次触发一起拍）
        if (pShot->acquire.listCameraIds.size() != 1) {
            strErr = QStringLiteral("一起拍：拍照号 %1（%2）用了 %3 台相机，一起拍的拍照位每个只能用一台相机")
                         .arg(nShotNo)
                         .arg(pShot->strName)
                         .arg(pShot->acquire.listCameraIds.size());
            return false;
        }
        const int nCameraId = pShot->acquire.listCameraIds.first();
        const qsizetype nTaken = listCameras.indexOf(nCameraId);
        // 20261127 ZJH 两个拍照位用同一台相机：一台相机一次只能拍一张
        if (nTaken >= 0) {
            strErr = QStringLiteral("一起拍：拍照号 %1 和拍照号 %2 用的是同一台相机，不能一起拍")
                         .arg(listOwners[nTaken])
                         .arg(nShotNo);
            return false;
        }
        listCameras.append(nCameraId);
        listOwners.append(nShotNo);
    }
    return true;  // 20261127 ZJH 能一起拍
}

// 20261119 ZJH 换方案快照
void StationRunner::setDocument(std::shared_ptr<const Document> pDoc, int nRecipeNo) {
    std::lock_guard<std::mutex> lock(m_mutexDoc);
    m_pDoc = std::move(pDoc);
    m_nRecipeNo = nRecipeNo;
}

// 20261119 ZJH 触发
bool StationRunner::trigger(int nShotNo, QString& strErr, DoneCallback fnDone, const ShotTag& tag) {
    {
        std::lock_guard<std::mutex> lock(m_mutexDoc);
        // 20261119 ZJH 没有方案
        if (!m_pDoc) {
            strErr = QStringLiteral("还没有方案，不能触发");
            return false;
        }
        // 20261119 ZJH 拍照号不存在：明确回失败
        if (!findShotByNo(m_pDoc->project, m_nStationId, nShotNo)) {
            strErr = QStringLiteral("工位 %1 没有拍照号 %2").arg(m_nStationId).arg(nShotNo);
            return false;
        }
    }
    ++m_nQueued;
    // 20261119 ZJH 排队；满了不悄悄丢（PLC 会等不到回复），当场回失败并报警一次
    if (!m_queueTrigger.tryPush(Job{nShotNo, std::move(fnDone), 0, {}, tag})) {
        --m_nQueued;
        strErr = QStringLiteral("工位 %1 触发太快，检测跟不上（已排队 %2 拍）")
                     .arg(m_nStationId)
                     .arg(m_options.nTriggerQueue);
        // 20261119 ZJH 第一次拒绝时报警
        if (!m_bDropAlarmed.exchange(true)) {
            alarm(strErr);
        }
        return false;
    }
    return true;
}

// 20261127 ZJH 一起拍：先问能不能，再排队
bool StationRunner::triggerGroup(const QList<int>& listShotNos, QString& strErr, GroupDoneCallback fnDone,
                                 const ShotTag& tag) {
    {
        std::lock_guard<std::mutex> lock(m_mutexDoc);
        // 20261127 ZJH 没有方案
        if (!m_pDoc) {
            strErr = QStringLiteral("还没有方案，不能触发");
            return false;
        }
        // 20261127 ZJH 不能一起拍：明确回失败
        if (!shotsCanGroup(m_pDoc->project, m_nStationId, listShotNos, strErr)) {
            return false;
        }
    }
    Job job;
    job.listGroup = listShotNos;
    job.fnGroupDone = std::move(fnDone);
    job.tag = tag;
    ++m_nQueued;
    // 20261127 ZJH 排队；满了不悄悄丢，当场回失败并报警一次（和单独触发一样）
    if (!m_queueTrigger.tryPush(std::move(job))) {
        --m_nQueued;
        strErr = QStringLiteral("工位 %1 触发太快，检测跟不上（已排队 %2 拍）")
                     .arg(m_nStationId)
                     .arg(m_options.nTriggerQueue);
        // 20261127 ZJH 第一次拒绝时报警
        if (!m_bDropAlarmed.exchange(true)) {
            alarm(strErr);
        }
        return false;
    }
    return true;  // 20261127 ZJH 排上了
}

// 20261126 ZJH 预热排进工作线程
bool StationRunner::warmUp(std::shared_ptr<const Document> pDoc, int nRecipeNo, WarmCallback fnDone, QString& strErr) {
    Job job;
    job.pWarmDoc = std::move(pDoc);
    job.nWarmRecipe = nRecipeNo;
    job.fnWarm = std::move(fnDone);
    // 20261126 ZJH 排队满了：明确回失败
    if (!m_queueTrigger.tryPush(std::move(job))) {
        strErr = QStringLiteral("工位 %1 排队满了，排不进预热").arg(m_nStationId);
        return false;
    }
    return true;
}

// 20261119 ZJH 设回调
void StationRunner::setOutputCallback(OutputCallback fnOutput) {
    std::lock_guard<std::mutex> lock(m_mutexCallback);
    m_fnOutput = std::move(fnOutput);
}

void StationRunner::setAlarmCallback(AlarmCallback fnAlarm) {
    std::lock_guard<std::mutex> lock(m_mutexCallback);
    m_fnAlarm = std::move(fnAlarm);
}

// 20261119 ZJH 报警：日志 + 回调
void StationRunner::alarm(const QString& strText) {
    qCWarning(lcCore).noquote() << strText;
    AlarmCallback fnAlarm;
    {
        std::lock_guard<std::mutex> lock(m_mutexCallback);
        fnAlarm = m_fnAlarm;
    }
    if (fnAlarm) {
        fnAlarm(strText);
    }
}

// 20261119 ZJH 等空闲
bool StationRunner::waitIdle(int nTimeoutMs) const {
    QElapsedTimer timer;
    timer.start();
    // 20261119 ZJH 完成数 = 排过队的，且没在做：空闲
    while (timer.elapsed() < nTimeoutMs) {
        if (idle()) {
            return true;
        }
        QThread::msleep(2);
    }
    return false;  // 20261119 ZJH 超时
}

// 20261128 ZJH 完成数 = 排过队的，且没在做、队里也没有（预热不算拍数，但排着时也不算空）：空闲
bool StationRunner::idle() const {
    return !m_bBusy && m_nDone >= m_nQueued && m_queueTrigger.size() == 0;
}

// 20261119 ZJH 工作线程：取触发，做一拍
void StationRunner::workerLoop() {
    while (!m_bStop) {
        std::optional<Job> optJob = m_queueTrigger.pop(50);  // 20261119 ZJH 最多等 50 ms，便于及时响应停止
        // 20261119 ZJH 没有触发
        if (!optJob) {
            continue;
        }
        m_bBusy = true;  // 20261119 ZJH 取到之后才算忙；取到与置忙之间完成数仍小于排队数，waitIdle 不会误判
        // 20261126 ZJH 预热：不算拍数
        if (optJob->fnWarm) {
            QString strErr;
            const bool bOk =
                optJob->pWarmDoc && m_executor.warmUp(*optJob->pWarmDoc, optJob->nWarmRecipe, m_nStationId, strErr);
            if (!optJob->pWarmDoc) {
                strErr = QStringLiteral("还没有方案");
            }
            optJob->fnWarm(bOk, strErr);
            m_bBusy = false;
            continue;
        }
        // 20261127 ZJH 一起拍：几个拍照位的结果一起交回
        if (!optJob->listGroup.isEmpty()) {
            const QList<ShotOutput> listOutputs = runGroup(optJob->listGroup, optJob->tag);
            if (optJob->fnGroupDone) {
                optJob->fnGroupDone(&listOutputs);
            }
            ++m_nDone;
            m_bBusy = false;
            continue;
        }
        // 20261124 ZJH 连拍：收一串（连拍结束的回复在 runBurst 里回）
        const ShotOutput output = optJob->nBurstCount > 0 ? runBurst(*optJob) : runOne(optJob->nShotNo, optJob->tag);
        // 20261123 ZJH 有人等这一拍（PLC 握手）
        if (optJob->fnDone) {
            optJob->fnDone(&output);
        }
        ++m_nDone;
        m_bBusy = false;
    }
}

// 20261124 ZJH 备好一拍要用的
void StationRunner::prepare(int nShotNo, Prepared& prepared) {
    {
        std::lock_guard<std::mutex> lock(m_mutexDoc);
        prepared.pDoc = m_pDoc;  // 20261119 ZJH 这一拍用的快照：做的过程中换方案不影响这一拍
        prepared.nRecipeNo = m_nRecipeNo;
    }
    prepared.pShot = prepared.pDoc ? findShotByNo(prepared.pDoc->project, m_nStationId, nShotNo) : nullptr;
    // 20261119 ZJH 拍照号在排队期间被删了
    if (!prepared.pShot) {
        return;
    }
    const Document& doc = *prepared.pDoc;
    const Shot& shot = *prepared.pShot;
    // 20261119 ZJH 图像源的参数（曝光等）交给取图方
    const auto itRecipe = doc.mapRecipes.constFind(prepared.nRecipeNo);
    for (const ToolEntry& tool : shot.listTools) {
        // 20261119 ZJH 第一个图像源；20261125 ZJH 指定了相机的图像源都记下（按相机分段用）
        if (tool.strType == QStringLiteral("source") && itRecipe != doc.mapRecipes.cend()) {
            QString strErr;
            if (ITool* pImpl = m_executor.instance(tool, strErr)) {
                const ParamSet params = ShotExecutor::paramsOf(itRecipe.value(), tool, *pImpl);
                if (!prepared.optSourceParams) {
                    prepared.optSourceParams = params;
                }
                const int nCameraId = static_cast<int>(params.number(QStringLiteral("camera")));
                if (nCameraId > 0) {
                    prepared.listSegmentSources.append({nCameraId, params});
                }
            } else if (!prepared.optSourceParams) {
                // 20261119 ZJH 图像源造不出来：取图照相机缺省参数来，执行时这个工具会明确报失败；这里留一行日志
                qCWarning(lcCore).noquote()
                    << "工位" << m_nStationId << "拍照号" << nShotNo << "图像源用不了：" << strErr;
            }
        }
    }
    // 20261125 ZJH 不到两段：不分段；两个图像源用了同一台相机：也不按段取（执行器会明确报参数错，不在取图时等超时）
    bool bDuplicate = false;
    for (qsizetype i = 0; i < prepared.listSegmentSources.size(); ++i) {
        for (qsizetype k = i + 1; k < prepared.listSegmentSources.size(); ++k) {
            bDuplicate = bDuplicate || prepared.listSegmentSources[i].first == prepared.listSegmentSources[k].first;
        }
    }
    if (prepared.listSegmentSources.size() < 2 || bDuplicate) {
        prepared.listSegmentSources.clear();
    }
    // 20261123 ZJH 取图超时：运行设置给了按它；否则按这一拍用的相机设的（图像源指定了相机只看那台）
    prepared.nGrabTimeoutMs = m_options.nGrabTimeoutMs;
    if (prepared.nGrabTimeoutMs <= 0) {
        const int nChosen =
            prepared.optSourceParams ? static_cast<int>(prepared.optSourceParams->number(QStringLiteral("camera"))) : 0;
        QList<int> listIds = nChosen > 0 ? QList<int>{nChosen} : shot.acquire.listCameraIds;
        // 20261125 ZJH 分段：按各段相机里最长的
        if (!prepared.listSegmentSources.isEmpty()) {
            listIds.clear();
            for (const auto& [nCameraId, params] : prepared.listSegmentSources) {
                listIds.append(nCameraId);
            }
        }
        prepared.nGrabTimeoutMs = camerasGrabTimeoutMs(doc.project, listIds);
    }
}

// 20261119 ZJH 做一拍
ShotOutput StationRunner::runOne(int nShotNo, const ShotTag& tag) {
    Prepared prepared;
    prepare(nShotNo, prepared);
    auto pResult = std::make_shared<ShotResult>();  // 20261119 ZJH 结果
    pResult->dtTime = QDateTime::currentDateTime();
    pResult->nSeq = ++m_nSeq;  // 20261119 ZJH 每拍都占序号，失败的也占，序号连续
    pResult->nStationId = m_nStationId;
    pResult->nShotNo = nShotNo;
    pResult->nRecipeNo = prepared.nRecipeNo;
    ShotImages images;
    // 20261119 ZJH 拍照号在排队期间被删了
    if (!prepared.pShot) {
        pResult->nCode = shot_code::s_nBadParam;
        pResult->strReason = QStringLiteral("工位 %1 没有拍照号 %2").arg(m_nStationId).arg(nShotNo);
    } else {
        const Shot& shot = *prepared.pShot;
        pResult->nShotId = shot.nId;
        QElapsedTimer timerGrab;
        timerGrab.start();
        QString strErr;
        bool bGrabbed = false;
        // 20261125 ZJH 按相机分段：逐台按各自图像源的参数取
        if (!prepared.listSegmentSources.isEmpty()) {
            QList<std::pair<int, const ParamSet*>> listCameras;
            for (const auto& [nCameraId, params] : prepared.listSegmentSources) {
                listCameras.append({nCameraId, &params});
            }
            bGrabbed = m_source.grabSegments(shot, listCameras, prepared.nGrabTimeoutMs, images, strErr);
        } else {
            bGrabbed = m_source.grab(shot, prepared.optSourceParams ? &*prepared.optSourceParams : nullptr,
                                     prepared.nGrabTimeoutMs, images, strErr);
        }
        const double dMsGrab = timerGrab.elapsed();
        // 20261119 ZJH 取图失败或超时：这一拍 −3（数据可能有错，停线由上层按报警处理）
        if (!bGrabbed) {
            pResult->nCode = shot_code::s_nGrabFailed;
            pResult->strReason = QStringLiteral("%1：取图失败（%2）").arg(shot.strName, strErr);
            pResult->dMsGrab = dMsGrab;
            alarm(pResult->strReason);
        } else if (tag.bImagesOnly) {
            // 20261127 ZJH 只要图（对位拍照位上的标定）：不跑工具，码 0、不判好坏、不进 OK / NG 统计
            pResult->dMsGrab = dMsGrab;
            pResult->nCode = shot_code::s_nNone;
            pResult->eVerdict = Verdict::None;
            pResult->bAlign = true;
        } else {
            const Deadline deadline(m_options.nShotTimeoutMs);  // 20261119 ZJH 整拍检测预算
            ShotResult resultRun =
                m_executor.run(*prepared.pDoc, prepared.nRecipeNo, shot.nId, images, deadline, tag.optRobotPose);
            resultRun.dtTime = pResult->dtTime;
            resultRun.nSeq = pResult->nSeq;
            resultRun.dMsGrab = dMsGrab;
            *pResult = std::move(resultRun);
            // 20261119 ZJH 检测超时要报警
            if (pResult->nCode == shot_code::s_nTimeout) {
                alarm(QStringLiteral("%1：检测超时（%2）").arg(shot.strName, pResult->strReason));
            }
        }
    }
    // 20261119 ZJH 失败的拍不能报成成功
    if (pResult->nCode == shot_code::s_nBadParam || pResult->nCode == shot_code::s_nGrabFailed) {
        pResult->eVerdict = Verdict::Ng;
        pResult->bOk = false;
    }
    // 20261125 ZJH 腔体号、序列号（执行器的结果覆盖了前面的，这里补上）
    pResult->nCavity = tag.nCavity;
    pResult->strSerial = tag.strSerial;
    const ShotOutput output{pResult, images, {}, {}};
    publish(output);
    return output;  // 20261123 ZJH 交给等这一拍的一方
}

// 20261127 ZJH 一拍的结果交出去（单独触发、一起拍共用）
void StationRunner::publish(const ShotOutput& output) {
    m_slotDisplay.put(output);  // 20261119 ZJH 显示只取最新的
    OutputCallback fnOutput;
    {
        std::lock_guard<std::mutex> lock(m_mutexCallback);
        fnOutput = m_fnOutput;
    }
    // 20261119 ZJH 记录、存图入队
    if (fnOutput) {
        fnOutput(output);
    }
}

// 20261127 ZJH 几个拍照位一起拍（docs/11 第 11 节）：相机一次取齐，各拍照位同时算
QList<ShotOutput> StationRunner::runGroup(const QList<int>& listShotNos, const ShotTag& tag) {
    const qsizetype nCount = listShotNos.size();  // 20261127 ZJH 几个拍照位
    std::vector<Prepared> vecPrepared(static_cast<size_t>(nCount));
    // 20261127 ZJH 几个拍照位得用同一份方案快照：备的过程中正好换了方案就重备（最多三回）
    bool bSame = false;  // 20261127 ZJH 这一回几个拍照位备到的是同一份快照、同一个品种
    for (int nTry = 0; nTry < 3 && !bSame; ++nTry) {
        bSame = true;
        for (qsizetype i = 0; i < nCount; ++i) {
            vecPrepared[static_cast<size_t>(i)] = Prepared{};
            prepare(listShotNos[i], vecPrepared[static_cast<size_t>(i)]);
            bSame = bSame && vecPrepared[static_cast<size_t>(i)].pDoc == vecPrepared[0].pDoc &&
                    vecPrepared[static_cast<size_t>(i)].nRecipeNo == vecPrepared[0].nRecipeNo;
        }
    }
    const QDateTime dtNow = QDateTime::currentDateTime();  // 20261127 ZJH 这几拍是同一刻触发的
    QList<std::shared_ptr<ShotResult>> listResults;
    bool bAllShots = true;  // 20261127 ZJH 选的拍照号都还在
    for (qsizetype i = 0; i < nCount; ++i) {
        auto pResult = std::make_shared<ShotResult>();
        pResult->dtTime = dtNow;
        pResult->nSeq = ++m_nSeq;  // 20261127 ZJH 每个拍照位各占一个序号，失败的也占
        pResult->nStationId = m_nStationId;
        pResult->nShotNo = listShotNos[i];
        pResult->nRecipeNo = vecPrepared[static_cast<size_t>(i)].nRecipeNo;
        if (const Shot* pShot = vecPrepared[static_cast<size_t>(i)].pShot) {
            pResult->nShotId = pShot->nId;
        } else {
            bAllShots = false;
        }
        listResults.append(pResult);
    }
    // 20261127 ZJH 这几拍都没检成：码、原因一样
    const auto failAll = [&](int nCode, const QString& strReason, double dMsGrab) {
        for (const std::shared_ptr<ShotResult>& pResult : listResults) {
            pResult->nCode = nCode;
            pResult->strReason = strReason;
            pResult->eVerdict = Verdict::Ng;
            pResult->bOk = false;
            pResult->dMsGrab = dMsGrab;
        }
    };
    ShotImages images;  // 20261127 ZJH 每个拍照位一张，顺序和 listShotNos 一样
    QString strWhy;     // 20261127 ZJH 不能一起拍的原因
    // 20261127 ZJH 各拍照位实际取图的相机：图像源指定了相机用它的，否则用拍照位那一台（和单独触发取图一个口径）。
    // 评审发现：拍照位设的相机不一样、图像源却指到了同一台时，两个拍照位会先后各拍一张同一台相机，谁也不报错
    QList<int> listCameraIds;
    for (qsizetype i = 0; i < nCount && bAllShots; ++i) {
        const Prepared& prepared = vecPrepared[static_cast<size_t>(i)];
        const int nChosen =
            prepared.optSourceParams ? static_cast<int>(prepared.optSourceParams->number(QStringLiteral("camera"))) : 0;
        const int nCameraId = nChosen > 0 ? nChosen : prepared.pShot->acquire.listCameraIds.value(0);
        const qsizetype nTaken = listCameraIds.indexOf(nCameraId);
        if (nTaken >= 0 && strWhy.isEmpty()) {
            strWhy = QStringLiteral("一起拍：拍照号 %1 和拍照号 %2 的图像源用的是同一台相机，不能一起拍")
                         .arg(listShotNos[nTaken])
                         .arg(listShotNos[i]);
        }
        listCameraIds.append(nCameraId);
    }
    if (!bSame || !vecPrepared[0].pDoc) {
        // 20261127 ZJH 备了三回方案还在换，或者没有方案：这一次不拍（不拿两份快照拼着跑）
        failAll(shot_code::s_nBadParam,
                vecPrepared[0].pDoc ? QStringLiteral("一起拍：方案正在换，这一次没拍") : QStringLiteral("还没有方案"),
                0);
    } else if (!shotsCanGroup(vecPrepared[0].pDoc->project, m_nStationId, listShotNos, strWhy) || !strWhy.isEmpty() ||
               !bAllShots) {
        // 20261127 ZJH 排队期间方案改了：拍照号没了，或者这几个不能一起拍了
        failAll(shot_code::s_nBadParam, strWhy.isEmpty() ? QStringLiteral("一起拍：选的拍照号不在了") : strWhy, 0);
    } else {
        // 20261127 ZJH 评审改：同时算之前先在这里把各拍照位的工具实例造齐。执行器 run 末尾定汇总码时不加锁地查实例表，
        // 别的拍照位这时正好头一回造实例往表里插，就是一边查一边改（按相机分段也是先造齐再并行）
        for (qsizetype i = 0; i < nCount; ++i) {
            for (const ToolEntry& tool : vecPrepared[static_cast<size_t>(i)].pShot->listTools) {
                QString strIgnored;  // 20261127 ZJH 造不出来的工具跑的时候自己会明确报
                m_executor.instance(tool, strIgnored);
            }
        }
        // 20261127 ZJH 各拍照位那台相机、它的图像源参数；取图超时按各台里最长的
        QList<std::pair<int, const ParamSet*>> listCameras;
        int nGrabTimeoutMs = 0;
        for (qsizetype i = 0; i < nCount; ++i) {
            const Prepared& prepared = vecPrepared[static_cast<size_t>(i)];
            listCameras.append({listCameraIds[i], prepared.optSourceParams ? &*prepared.optSourceParams : nullptr});
            nGrabTimeoutMs = std::max(nGrabTimeoutMs, prepared.nGrabTimeoutMs);
        }
        QElapsedTimer timerGrab;  // 20261127 ZJH 取图耗时
        timerGrab.start();
        QString strErr;  // 20261127 ZJH 取图失败的原因
        bool bGrabbed = m_source.grabSegments(*vecPrepared[0].pShot, listCameras, nGrabTimeoutMs, images, strErr);
        // 20261127 ZJH 取到的张数对不上（每台该给一张）：当取图失败，不拿错位的图去检
        if (bGrabbed && images.size() != nCount) {
            bGrabbed = false;
            strErr = QStringLiteral("%1 台相机取回 %2 张图").arg(nCount).arg(images.size());
        }
        // 20261127 ZJH 评审改：图上记着是哪台相机拍的（0 = 没记）就核对一遍，不是这个拍照位那台的当取图失败
        for (qsizetype i = 0; bGrabbed && i < nCount; ++i) {
            const int nGot = std::as_const(images)[i].nCameraId;
            if (nGot != 0 && nGot != listCameraIds[i]) {
                bGrabbed = false;
                strErr = QStringLiteral("拍照号 %1 该是相机 %2 的图，取回的是相机 %3 的")
                             .arg(listShotNos[i])
                             .arg(listCameraIds[i])
                             .arg(nGot);
            }
        }
        const double dMsGrab = timerGrab.elapsed();
        if (!bGrabbed) {
            // 20261127 ZJH 有一台没取到：这几个拍照位都 −3（数据可能有错，停线由上层按报警处理），报警一次
            images.clear();
            failAll(shot_code::s_nGrabFailed, QStringLiteral("一起拍取图失败（%1）").arg(strErr), dMsGrab);
            alarm(listResults.first()->strReason);
        } else {
            // 20261127 ZJH 一个拍照位的检测：工具抛出的异常执行器里已经接了，这里是最后一道——
            // 异常穿出工作线程整个软件就退了，PLC 也等不到回复
            // 20261128 ZJH 每个拍照位那条线程可以占几条并行线程：核数平分（16 核 4 个拍照位各 4 条），至少 1 条
            const int nShare =
                std::max(1, static_cast<int>(std::thread::hardware_concurrency()) / static_cast<int>(nCount));
            const auto runShot = [&, nShare](qsizetype i) -> ShotResult {
                const Prepared& prepared = vecPrepared[static_cast<size_t>(i)];
                QString strCaught;  // 20261127 ZJH 接住的异常
                // 20261128 ZJH 这条线程先预留好并行线程再算（见 ToolRegistry::setThreadShareHook）。线程是系统线程池的，
                // 下一回不管是谁用到这条线程都会重新设，这里不改回去
                if (const ToolRegistry::ThreadShareHook& fnShare = m_registry.threadShareHook()) {
                    fnShare(nShare);
                }
                try {
                    const Deadline deadline(m_options.nShotTimeoutMs);  // 20261127 ZJH 每个拍照位各有整拍检测预算
                    return m_executor.run(*prepared.pDoc, prepared.nRecipeNo, prepared.pShot->nId,
                                          {std::as_const(images)[i]}, deadline);
                } catch (const std::exception& e) {
                    strCaught = QString::fromLocal8Bit(e.what());
                } catch (...) {
                    strCaught = QStringLiteral("不认识的异常");
                }
                ShotResult failed;  // 20261127 ZJH 这个拍照位没检成：−7，不报成成功
                failed.nStationId = m_nStationId;
                failed.nShotId = prepared.pShot->nId;
                failed.nRecipeNo = prepared.nRecipeNo;
                failed.nCode = shot_code::s_nCalcFailed;
                failed.eVerdict = Verdict::Ng;
                failed.bOk = false;
                failed.strReason = QStringLiteral("%1：检测时出了异常（%2）").arg(prepared.pShot->strName, strCaught);
                return failed;
            };
            // 20261127 ZJH 各拍照位同时算：同一个执行器，不同拍照位的工具是不同的实例（和按相机分段并行一个道理）
            std::vector<std::future<ShotResult>> vecTasks;
            for (qsizetype i = 0; i < nCount; ++i) {
                // 20261127 ZJH 线程起不来（系统资源不够）：这一个留到取结果时就地算，慢一点但不丢
                try {
                    vecTasks.push_back(std::async(std::launch::async, runShot, i));
                } catch (const std::system_error&) {
                    vecTasks.push_back(std::async(std::launch::deferred, runShot, i));
                }
            }
            for (qsizetype i = 0; i < nCount; ++i) {
                ShotResult resultRun = vecTasks[static_cast<size_t>(i)].get();
                resultRun.dtTime = dtNow;
                resultRun.nSeq = listResults[i]->nSeq;
                resultRun.nShotNo = listShotNos[i];
                resultRun.dMsGrab = dMsGrab;
                *listResults[i] = std::move(resultRun);
                // 20261127 ZJH 检测超时要报警
                if (listResults[i]->nCode == shot_code::s_nTimeout) {
                    alarm(QStringLiteral("%1：检测超时（%2）")
                              .arg(vecPrepared[static_cast<size_t>(i)].pShot->strName, listResults[i]->strReason));
                }
            }
        }
    }
    QList<ShotOutput> listOutputs;
    for (qsizetype i = 0; i < nCount; ++i) {
        // 20261127 ZJH 腔体号、序列号几个拍照位共用（一件产品）
        listResults[i]->nCavity = tag.nCavity;
        listResults[i]->strSerial = tag.strSerial;
        const ShotOutput output{
            listResults[i], i < images.size() ? ShotImages{std::as_const(images)[i]} : ShotImages{}, {}, {}};
        publish(output);
        listOutputs.append(output);
    }
    return listOutputs;  // 20261127 ZJH 交给等这一次的一方
}

// ================================================================ 连拍

// 20261124 ZJH 连拍开始
bool StationRunner::startBurst(int nShotNo, int nCount, QString& strErr, BurstFrameCallback fnFrame) {
    int nUse = nCount;  // 20261124 ZJH 这一串几张
    {
        std::lock_guard<std::mutex> lock(m_mutexDoc);
        const Shot* pShot = m_pDoc ? findShotByNo(m_pDoc->project, m_nStationId, nShotNo) : nullptr;
        // 20261124 ZJH 拍照号不存在、不是连拍：明确回失败
        if (!pShot) {
            strErr = QStringLiteral("工位 %1 没有拍照号 %2").arg(m_nStationId).arg(nShotNo);
            return false;
        }
        if (pShot->acquire.strMode != QStringLiteral("burst")) {
            strErr = QStringLiteral("%1 不是连拍（拍照位设置「图怎么来」）").arg(pShot->strName);
            return false;
        }
        nUse = nCount == 0 ? pShot->acquire.nCount : nCount;
    }
    // 20261124 ZJH 张数超范围
    if (nUse < 1 || nUse > 100) {
        strErr = QStringLiteral("连拍张数 %1 超出 1 ~ 100").arg(nUse);
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(m_mutexBurst);
        // 20261124 ZJH 上一串没结束：不打断它
        if (m_optBurst) {
            strErr = QStringLiteral("拍照号 %1 的上一串连拍还没结束").arg(m_optBurst->nShotNo);
            return false;
        }
        m_optBurst = BurstControl{nShotNo, false, {}};
        m_optBurstDone.reset();  // 20261124 ZJH 上一串自己收完没等来结束的：作废
    }
    ++m_nQueued;
    // 20261124 ZJH 排进工作线程（前面的拍做完才开始收）
    if (!m_queueTrigger.tryPush(Job{nShotNo, {}, nUse, std::move(fnFrame)})) {
        --m_nQueued;
        std::lock_guard<std::mutex> lock(m_mutexBurst);
        m_optBurst.reset();
        strErr = QStringLiteral("工位 %1 触发太快，检测跟不上").arg(m_nStationId);
        return false;
    }
    return true;
}

// 20261124 ZJH 连拍结束
bool StationRunner::endBurst(int nShotNo, QString& strErr, DoneCallback fnDone) {
    std::optional<ShotOutput> optDone;  // 20261124 ZJH 已经自己收完的
    {
        std::lock_guard<std::mutex> lock(m_mutexBurst);
        if (m_optBurst && m_optBurst->nShotNo == nShotNo) {
            m_optBurst->bEnd = true;
            m_optBurst->fnEnd = std::move(fnDone);
            return true;  // 20261124 ZJH 工作线程收尾后回
        }
        if (m_optBurstDone && m_optBurstDone->first == nShotNo) {
            optDone = m_optBurstDone->second;
            m_optBurstDone.reset();
        }
    }
    // 20261124 ZJH 这一串已经收完（等结束等太久自己收了尾）：当场回
    if (optDone) {
        if (fnDone) {
            fnDone(&*optDone);
        }
        return true;
    }
    strErr = QStringLiteral("拍照号 %1 没有在收的连拍（先发连拍开始）").arg(nShotNo);
    return false;
}

bool StationRunner::burstActive() const {
    std::lock_guard<std::mutex> lock(m_mutexBurst);
    return m_optBurst.has_value();
}

bool StationRunner::burstEndRequested() const {
    std::lock_guard<std::mutex> lock(m_mutexBurst);
    return m_optBurst && m_optBurst->bEnd;
}

// 20261124 ZJH 收一串、逐张检
ShotOutput StationRunner::runBurst(const Job& job) {
    Prepared prepared;
    prepare(job.nShotNo, prepared);
    auto pSeries = std::make_shared<ShotResult>();  // 20261124 ZJH 整串的结果
    pSeries->dtTime = QDateTime::currentDateTime();
    pSeries->nSeq = ++m_nSeq;
    pSeries->nStationId = m_nStationId;
    pSeries->nShotNo = job.nShotNo;
    pSeries->nRecipeNo = prepared.nRecipeNo;
    pSeries->bBurst = true;
    pSeries->nBurstCount = job.nBurstCount;
    ShotOutput output;
    output.listBurstImages.resize(job.nBurstCount);
    const ParamSet* pParams = prepared.optSourceParams ? &*prepared.optSourceParams : nullptr;
    // 20261124 ZJH 记一张（检完的或漏的），逐张回的一方马上知道
    const auto emitFrame = [&](const BurstFrame& frame) {
        pSeries->listFrames.append(frame);
        if (job.fnFrame) {
            job.fnFrame(frame);
        }
    };
    const auto emitMissing = [&](int nNo, const QString& strWhy) {
        emitFrame(BurstFrame{nNo, shot_code::s_nGrabFailed, strWhy, nullptr});
    };
    QString strErr;
    QElapsedTimer timerSeries;  // 20261124 ZJH 整串从开始收到收完多久（记成取图用时）
    timerSeries.start();
    if (!prepared.pShot) {
        pSeries->strReason = QStringLiteral("工位 %1 没有拍照号 %2").arg(m_nStationId).arg(job.nShotNo);
    } else if (!m_source.beginBurst(*prepared.pShot, pParams, job.nBurstCount, strErr)) {
        pSeries->strReason = QStringLiteral("%1：连拍开始不了（%2）").arg(prepared.pShot->strName, strErr);
    }
    // 20261124 ZJH 开不了：整串没检成
    if (!pSeries->strReason.isEmpty()) {
        alarm(pSeries->strReason);
        BurstTracker tracker(job.nBurstCount);
        for (int nNo : tracker.finish()) {
            emitMissing(nNo, QStringLiteral("没收图（%1）").arg(pSeries->strReason));
        }
    } else {
        const Shot& shot = *prepared.pShot;
        pSeries->nShotId = shot.nId;
        const int nGapMs = shot.acquire.nGapMs;  // 20261124 ZJH 张间最多等多久
        constexpr int s_nFirstWaitMs = 60000;    // 20261124 ZJH 第一张最多等一分钟（PLC 开始后可能还要走位）
        constexpr int s_nSliceMs = 50;           // 20261124 ZJH 每次等一小段，好看连拍结束、停止
        BurstTracker tracker(job.nBurstCount);
        QElapsedTimer timerWait;  // 20261124 ZJH 这一张等了多久
        timerWait.start();
        qint64 nEndSeenMs = -1;  // 20261124 ZJH 收到连拍结束时已等了多久（之后只再等一小会儿）
        // 20261124 ZJH 收到满或等不到为止
        while (!tracker.full() && !m_bStop) {
            const bool bEnd = burstEndRequested();
            if (bEnd && nEndSeenMs < 0) {
                nEndSeenMs = timerWait.elapsed();
            }
            const int nLimit = tracker.received() + tracker.missed() == 0 ? s_nFirstWaitMs : nGapMs;
            // 20261124 ZJH 连拍结束了还没收齐：再等 300 ms（或张间超时，取小的）收在路上的帧
            const bool bTimeUp =
                timerWait.elapsed() >= nLimit || (bEnd && timerWait.elapsed() - nEndSeenMs >= std::min(nGapMs, 300));
            if (bTimeUp) {
                const QString strWhy =
                    bEnd ? QStringLiteral("连拍结束时还没收到") : QStringLiteral("等了 %1 ms 没收到").arg(nLimit);
                for (int nNo : tracker.finish()) {
                    emitMissing(nNo, strWhy);
                }
                break;
            }
            QString strFrameErr;
            std::optional<Frame> optFrame = m_source.nextBurstFrame(shot, pParams, s_nSliceMs, strFrameErr);
            if (!optFrame) {
                // 20261129 ZJH 收不下去了（相机掉线等）：没收到的记漏、原因说清，马上收尾（不空转到超时）
                QString strBroken;
                if (!m_source.burstAlive(shot, pParams, strBroken)) {
                    for (int nNo : tracker.finish()) {
                        emitMissing(nNo, strBroken);
                    }
                    break;
                }
                continue;  // 20261124 ZJH 这一小段没来
            }
            timerWait.restart();
            nEndSeenMs = burstEndRequested() ? 0 : -1;
            QList<int> listMissed;
            const int nNo = tracker.onFrame(optFrame->nSeq, listMissed);
            // 20261124 ZJH 相机帧号跳号：跳过的张记漏，后面的张号照样往后排
            for (int nMissed : listMissed) {
                emitMissing(nMissed, QStringLiteral("相机丢了这一张（帧号跳号）"));
            }
            if (nNo == 0) {
                output.listExtraFrames.append(*optFrame);  // 20261124 ZJH 跳号把剩下的都记漏了，这一帧算多的
                continue;
            }
            // 20261124 ZJH 逐张检：按单拍跑工具列表
            const ShotImages images{*optFrame};
            const Deadline deadline(m_options.nShotTimeoutMs);
            auto pFrameResult = std::make_shared<ShotResult>(
                m_executor.run(*prepared.pDoc, prepared.nRecipeNo, shot.nId, images, deadline));
            pFrameResult->dtTime = optFrame->dtTime;
            pFrameResult->nSeq = pSeries->nSeq;
            output.listBurstImages[nNo - 1] = images;
            output.images = images;
            emitFrame(BurstFrame{nNo, pFrameResult->nCode, pFrameResult->strReason, pFrameResult});
        }
        // 20261124 ZJH 收满了：等连拍结束；这期间来的帧都是多的。等太久（张间超时的 2 倍，至少 5 秒）自己收尾
        QElapsedTimer timerEnd;
        timerEnd.start();
        while (!burstEndRequested() && !m_bStop && timerEnd.elapsed() < std::max(5000, 2 * nGapMs)) {
            QString strFrameErr;
            if (std::optional<Frame> optFrame = m_source.nextBurstFrame(shot, pParams, s_nSliceMs, strFrameErr)) {
                QList<int> listIgnored;
                tracker.onFrame(optFrame->nSeq, listIgnored);
                output.listExtraFrames.append(*optFrame);
            } else if (QString strBroken; !m_source.burstAlive(shot, pParams, strBroken)) {
                break;  // 20261129 ZJH 收不下去了：不再空等连拍结束（收满的张已经检完）
            }
        }
        // 20261124 ZJH 连拍结束后在路上的帧也收一下（多的照样记）
        if (burstEndRequested()) {
            QString strFrameErr;
            while (std::optional<Frame> optFrame = m_source.nextBurstFrame(shot, pParams, 0, strFrameErr)) {
                QList<int> listIgnored;
                tracker.onFrame(optFrame->nSeq, listIgnored);
                output.listExtraFrames.append(*optFrame);
            }
        }
        m_source.endBurst(shot);
        pSeries->nBurstExtra = tracker.extra();
        // 20261124 ZJH 漏张、多张都要报警（不能悄悄当成好的）
        if (tracker.missed() > 0) {
            alarm(QStringLiteral("%1 连拍漏了 %2 张（应收 %3 张）")
                      .arg(shot.strName)
                      .arg(tracker.missed())
                      .arg(tracker.count()));
        }
        if (tracker.extra() > 0) {
            alarm(QStringLiteral("%1 连拍多了 %2 张（应收 %3 张），整串回 −3")
                      .arg(shot.strName)
                      .arg(tracker.extra())
                      .arg(tracker.count()));
        }
    }
    std::sort(pSeries->listFrames.begin(), pSeries->listFrames.end(),
              [](const BurstFrame& a, const BurstFrame& b) { return a.nNo < b.nNo; });
    summarizeBurst(*pSeries);
    pSeries->dMsGrab = timerSeries.elapsed();
    // 20261124 ZJH 检测用时：各张加起来
    for (const BurstFrame& frame : pSeries->listFrames) {
        pSeries->dMsInspect += frame.pResult ? frame.pResult->dMsInspect : 0;
    }
    if (!prepared.pShot || pSeries->nBurstReceived == 0) {
        pSeries->eVerdict = Verdict::Ng;
        pSeries->bOk = false;
        if (pSeries->nCode >= 0) {
            pSeries->nCode = shot_code::s_nGrabFailed;
        }
    }
    output.pResult = pSeries;
    m_slotDisplay.put(output);  // 20261124 ZJH 显示：最后一张和整串结论
    OutputCallback fnOutput;
    {
        std::lock_guard<std::mutex> lock(m_mutexCallback);
        fnOutput = m_fnOutput;
    }
    if (fnOutput) {
        fnOutput(output);  // 20261124 ZJH 记录、存图（一串一条）
    }
    // 20261124 ZJH 收尾：收到连拍结束就回它；没收到（自己收的尾）就留着，等连拍结束来了当场回
    DoneCallback fnEnd;
    {
        std::lock_guard<std::mutex> lock(m_mutexBurst);
        if (m_optBurst && m_optBurst->bEnd) {
            fnEnd = std::move(m_optBurst->fnEnd);
        } else {
            m_optBurstDone = std::make_pair(job.nShotNo, output);
        }
        m_optBurst.reset();
    }
    if (fnEnd) {
        fnEnd(&output);
    }
    return output;
}

}  // namespace gw
