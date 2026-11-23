// 20261119 ZJH 工位运行器实现
#include "gw/core/StationRunner.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QThread>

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
    }
}

// 20261119 ZJH 换方案快照
void StationRunner::setDocument(std::shared_ptr<const Document> pDoc, int nRecipeNo) {
    std::lock_guard<std::mutex> lock(m_mutexDoc);
    m_pDoc = std::move(pDoc);
    m_nRecipeNo = nRecipeNo;
}

// 20261119 ZJH 触发
bool StationRunner::trigger(int nShotNo, QString& strErr, DoneCallback fnDone) {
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
    if (!m_queueTrigger.tryPush(Job{nShotNo, std::move(fnDone)})) {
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
        if (!m_bBusy && m_nDone >= m_nQueued && m_queueTrigger.size() == 0) {
            return true;
        }
        QThread::msleep(2);
    }
    return false;  // 20261119 ZJH 超时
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
        const ShotOutput output = runOne(optJob->nShotNo);
        // 20261123 ZJH 有人等这一拍（PLC 握手）
        if (optJob->fnDone) {
            optJob->fnDone(&output);
        }
        ++m_nDone;
        m_bBusy = false;
    }
}

// 20261119 ZJH 做一拍
ShotOutput StationRunner::runOne(int nShotNo) {
    std::shared_ptr<const Document> pDoc;  // 20261119 ZJH 这一拍用的快照：做的过程中换方案不影响这一拍
    int nRecipeNo = 0;
    {
        std::lock_guard<std::mutex> lock(m_mutexDoc);
        pDoc = m_pDoc;
        nRecipeNo = m_nRecipeNo;
    }
    auto pResult = std::make_shared<ShotResult>();  // 20261119 ZJH 结果
    pResult->dtTime = QDateTime::currentDateTime();
    pResult->nSeq = ++m_nSeq;  // 20261119 ZJH 每拍都占序号，失败的也占，序号连续
    pResult->nStationId = m_nStationId;
    pResult->nShotNo = nShotNo;
    pResult->nRecipeNo = nRecipeNo;
    ShotImages images;
    const Shot* pShot = pDoc ? findShotByNo(pDoc->project, m_nStationId, nShotNo) : nullptr;
    // 20261119 ZJH 拍照号在排队期间被删了
    if (!pShot) {
        pResult->nCode = shot_code::s_nBadParam;
        pResult->strReason = QStringLiteral("工位 %1 没有拍照号 %2").arg(m_nStationId).arg(nShotNo);
    } else {
        pResult->nShotId = pShot->nId;
        // 20261119 ZJH 图像源的参数（曝光等）交给取图方
        std::optional<ParamSet> optSourceParams;
        const auto itRecipe = pDoc->mapRecipes.constFind(nRecipeNo);
        for (const ToolEntry& tool : pShot->listTools) {
            // 20261119 ZJH 第一个图像源
            if (tool.strType == QStringLiteral("source") && itRecipe != pDoc->mapRecipes.cend()) {
                QString strErr;
                if (ITool* pImpl = m_executor.instance(tool, strErr)) {
                    optSourceParams = ShotExecutor::paramsOf(itRecipe.value(), tool, *pImpl);
                } else {
                    // 20261119 ZJH 图像源造不出来：取图照相机缺省参数来，执行时这个工具会明确报失败；这里留一行日志
                    qCWarning(lcCore).noquote()
                        << "工位" << m_nStationId << "拍照号" << nShotNo << "图像源用不了：" << strErr;
                }
                break;
            }
        }
        QElapsedTimer timerGrab;
        timerGrab.start();
        QString strErr;
        // 20261123 ZJH 取图超时：运行设置给了按它；否则按这一拍用的相机设的（图像源指定了相机只看那台）
        int nGrabTimeoutMs = m_options.nGrabTimeoutMs;
        if (nGrabTimeoutMs <= 0) {
            const int nChosen =
                optSourceParams ? static_cast<int>(optSourceParams->number(QStringLiteral("camera"))) : 0;
            nGrabTimeoutMs =
                camerasGrabTimeoutMs(pDoc->project, nChosen > 0 ? QList<int>{nChosen} : pShot->acquire.listCameraIds);
        }
        const bool bGrabbed =
            m_source.grab(*pShot, optSourceParams ? &*optSourceParams : nullptr, nGrabTimeoutMs, images, strErr);
        const double dMsGrab = timerGrab.elapsed();
        // 20261119 ZJH 取图失败或超时：这一拍 −3（数据可能有错，停线由上层按报警处理）
        if (!bGrabbed) {
            pResult->nCode = shot_code::s_nGrabFailed;
            pResult->strReason = QStringLiteral("%1：取图失败（%2）").arg(pShot->strName, strErr);
            pResult->dMsGrab = dMsGrab;
            alarm(pResult->strReason);
        } else {
            const Deadline deadline(m_options.nShotTimeoutMs);  // 20261119 ZJH 整拍检测预算
            ShotResult resultRun = m_executor.run(*pDoc, nRecipeNo, pShot->nId, images, deadline);
            resultRun.dtTime = pResult->dtTime;
            resultRun.nSeq = pResult->nSeq;
            resultRun.dMsGrab = dMsGrab;
            *pResult = std::move(resultRun);
            // 20261119 ZJH 检测超时要报警
            if (pResult->nCode == shot_code::s_nTimeout) {
                alarm(QStringLiteral("%1：检测超时（%2）").arg(pShot->strName, pResult->strReason));
            }
        }
    }
    // 20261119 ZJH 失败的拍不能报成成功
    if (pResult->nCode == shot_code::s_nBadParam || pResult->nCode == shot_code::s_nGrabFailed) {
        pResult->eVerdict = Verdict::Ng;
        pResult->bOk = false;
    }
    const ShotOutput output{pResult, images};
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
    return output;  // 20261123 ZJH 交给等这一拍的一方
}

}  // namespace gw
