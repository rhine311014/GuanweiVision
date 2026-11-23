// 20261119 ZJH 用方案里的相机取图实现
#include "gw/acq/CameraImageSource.h"

#include <chrono>

#include "gw/acq/SimCameras.h"
#include "gw/core/Log.h"

namespace gw {

CameraImageSource::~CameraImageSource() {
    close();
}

void CameraImageSource::alarm(const QString& strText) {
    qCWarning(lcCore).noquote() << strText;
    // 20261123 ZJH 有人要报警
    if (m_fnAlarm) {
        m_fnAlarm(strText);
    }
}

// 20261119 ZJH 建相机并打开
bool CameraImageSource::open(const Project& project, QString& strErr) {
    close();
    // 20261119 ZJH 逐台建
    for (const Camera& cfg : project.listCameras) {
        auto pSlot = std::make_unique<Slot>();
        pSlot->pCamera = createCamera(cfg, strErr);
        // 20261119 ZJH 建不了（种类不支持、来源没设）
        if (!pSlot->pCamera) {
            close();
            return false;
        }
        QString strWhy;
        // 20261119 ZJH 打不开（文件夹不存在等）
        if (!pSlot->pCamera->open(strWhy)) {
            strErr = QStringLiteral("%1：%2").arg(cfg.strName, strWhy);
            close();
            return false;
        }
        pSlot->strName = cfg.strName;
        pSlot->bHardware = cfg.strTrigger == QStringLiteral("hardware");
        // 20261123 ZJH 调机时一律软触发（相机上电默认可能是硬触发）
        if (!pSlot->pCamera->setTriggerMode(TriggerMode::Software, strWhy)) {
            strErr = QStringLiteral("%1：%2").arg(cfg.strName, strWhy);
            close();
            return false;
        }
        installCallbacks(*pSlot);
        m_mapSlots[cfg.nId] = std::move(pSlot);
    }
    m_bProduction = false;
    return true;
}

// 20261119 ZJH 关闭全部相机
void CameraImageSource::close() {
    for (auto& [nId, pSlot] : m_mapSlots) {
        pSlot->pCamera->setFrameCallback({});
        pSlot->pCamera->setEventCallback({});
        pSlot->pCamera->close();
    }
    m_mapSlots.clear();
}

// 20261119 ZJH 取相机
ICamera* CameraImageSource::camera(int nCameraId) {
    const auto it = m_mapSlots.find(nCameraId);
    return it == m_mapSlots.end() ? nullptr : it->second->pCamera.get();
}

// 20261123 ZJH 长期的回调：硬触发的帧留着；丢帧、掉线、重连报警
void CameraImageSource::installCallbacks(Slot& slot) {
    Slot* pSlot = &slot;
    const int nStaleMs = m_nStaleMs;
    pSlot->pCamera->setFrameCallback([this, pSlot, nStaleMs](const Frame& frame) {
        int nStale = 0;  // 20261123 ZJH 这次丢掉的过期帧
        {
            std::lock_guard<std::mutex> lock(pSlot->mutexFrames);
            // 20261123 ZJH 不在等 IO（调机、软触发）：不留
            if (!pSlot->bWaitIo) {
                return;
            }
            // 20261123 ZJH 先丢掉留太久的（等不来指令的多余帧）
            const QDateTime dtNow = QDateTime::currentDateTime();
            while (!pSlot->dequeFrames.empty() && pSlot->dequeFrames.front().dtTime.msecsTo(dtNow) > nStaleMs) {
                pSlot->dequeFrames.pop_front();
                ++nStale;
            }
            pSlot->dequeFrames.push_back(frame);
        }
        pSlot->cvFrames.notify_all();
        // 20261123 ZJH 丢了多余帧：报警
        if (nStale > 0) {
            alarm(QStringLiteral("%1 多了 %2 帧：出帧后 %3 ms 没等来检测指令，丢掉了（看 PLC 是不是给了 IO 没发指令）")
                      .arg(pSlot->strName)
                      .arg(nStale)
                      .arg(nStaleMs));
        }
    });
    pSlot->pCamera->setEventCallback([this, pSlot](CameraEvent eEvent, const QString& strReason) {
        // 20261123 ZJH 丢帧、掉线、重连上都报（取图失败由取图的一方报）
        if (eEvent == CameraEvent::FramesLost || eEvent == CameraEvent::Disconnected ||
            eEvent == CameraEvent::Reconnected) {
            alarm(QStringLiteral("%1：%2").arg(pSlot->strName, strReason));
        }
        // 20261123 ZJH 掉线：叫醒等帧的一方（让它马上报失败，不等到超时），告诉上层停线
        if (eEvent == CameraEvent::Disconnected) {
            pSlot->cvFrames.notify_all();
            if (m_fnDisconnect) {
                m_fnDisconnect(QStringLiteral("%1：%2").arg(pSlot->strName, strReason));
            }
        }
        // 20261123 ZJH 丢帧已经报了：记下计数，取图后不再重复报
        if (eEvent == CameraEvent::FramesLost) {
            pSlot->nLostSeen = pSlot->pCamera->framesLost();
        }
    });
}

// 20261123 ZJH 生产 / 调机切换
bool CameraImageSource::setProduction(bool bProduction, QString& strErr) {
    m_bProduction = bProduction;
    for (auto& [nId, pSlot] : m_mapSlots) {
        // 20261123 ZJH 软触发的相机不用切
        if (!pSlot->bHardware) {
            continue;
        }
        std::lock_guard<std::mutex> lock(pSlot->mutex);
        ICamera& camera = *pSlot->pCamera;
        camera.stop();  // 20261123 ZJH 模拟相机采集中不能换触发方式
        {
            std::lock_guard<std::mutex> lockFrames(pSlot->mutexFrames);
            pSlot->dequeFrames.clear();
            pSlot->bWaitIo = bProduction;
        }
        QString strWhy;
        // 20261123 ZJH 生产：硬触发并开始采集；调机：软触发
        const bool bOk = camera.setTriggerMode(bProduction ? TriggerMode::Hardware : TriggerMode::Software, strWhy) &&
                         (!bProduction || camera.start(strWhy));
        if (!bOk) {
            strErr = QStringLiteral("%1：%2").arg(pSlot->strName, strWhy);
            return false;
        }
    }
    return true;
}

// 20261123 ZJH 实时：连续采集
bool CameraImageSource::startLive(int nCameraId, ICamera::FrameCallback fnFrame, QString& strErr) {
    const auto it = m_mapSlots.find(nCameraId);
    // 20261123 ZJH 相机不存在
    if (it == m_mapSlots.end()) {
        strErr = QStringLiteral("相机 %1 不存在").arg(nCameraId);
        return false;
    }
    Slot& slot = *it->second;
    std::lock_guard<std::mutex> lock(slot.mutex);
    ICamera& camera = *slot.pCamera;
    camera.stop();  // 20261123 ZJH 模拟相机采集中不能换触发方式
    camera.setFrameCallback(std::move(fnFrame));
    QString strWhy;
    // 20261123 ZJH 切连续、开始；不行就回软触发
    if (!camera.setTriggerMode(TriggerMode::Continuous, strWhy) || !camera.start(strWhy)) {
        strErr = QStringLiteral("%1 开不了实时：%2").arg(slot.strName, strWhy);
        camera.stop();
        camera.setTriggerMode(TriggerMode::Software, strWhy);
        installCallbacks(slot);
        return false;
    }
    return true;
}

// 20261123 ZJH 关实时：停、回软触发、装回长期的回调
void CameraImageSource::stopLive(int nCameraId) {
    const auto it = m_mapSlots.find(nCameraId);
    // 20261123 ZJH 相机不存在
    if (it == m_mapSlots.end()) {
        return;
    }
    Slot& slot = *it->second;
    std::lock_guard<std::mutex> lock(slot.mutex);
    slot.pCamera->stop();
    QString strIgnored;
    slot.pCamera->setTriggerMode(TriggerMode::Software, strIgnored);
    installCallbacks(slot);
}

// 20261123 ZJH 硬触发取一帧
std::optional<Frame> CameraImageSource::takeHardwareFrame(Slot& slot, int nTimeoutMs, QString& strErr) {
    std::unique_lock<std::mutex> lock(slot.mutexFrames);
    const QDateTime dtNow = QDateTime::currentDateTime();
    int nStale = 0;  // 20261123 ZJH 留太久的
    while (!slot.dequeFrames.empty() && slot.dequeFrames.front().dtTime.msecsTo(dtNow) > m_nStaleMs) {
        slot.dequeFrames.pop_front();
        ++nStale;
    }
    // 20261123 ZJH 留太久的先报（下面等帧可能超时返回）
    if (nStale > 0) {
        lock.unlock();
        alarm(QStringLiteral("%1 多了 %2 帧：出帧后 %3 ms 没等来检测指令，丢掉了（看 PLC 是不是给了 IO 没发指令）")
                  .arg(slot.strName)
                  .arg(nStale)
                  .arg(m_nStaleMs));
        nStale = 0;
        lock.lock();
    }
    // 20261123 ZJH 没有留着的：等下一帧（指令先到）
    if (slot.dequeFrames.empty()) {
        const bool bGot = slot.cvFrames.wait_for(lock, std::chrono::milliseconds(nTimeoutMs),
                                                 [&] { return !slot.dequeFrames.empty() || !slot.pCamera->isOpen(); });
        // 20261123 ZJH 掉线了
        if (!slot.pCamera->isOpen()) {
            strErr = QStringLiteral("%1 掉线了").arg(slot.strName);
            return std::nullopt;
        }
        // 20261123 ZJH 等不到：PLC 给相机的 IO 没来
        if (!bGot) {
            strErr = QStringLiteral("%1 等硬触发出帧超时（%2 ms）：PLC 给相机的触发信号没来，或者接线、输入线设得不对")
                         .arg(slot.strName)
                         .arg(nTimeoutMs);
            return std::nullopt;
        }
    }
    Frame frame = slot.dequeFrames.back();                             // 20261123 ZJH 取最新一帧
    const int nExtra = static_cast<int>(slot.dequeFrames.size()) - 1;  // 20261123 ZJH 比它早的都是多出来的
    slot.dequeFrames.clear();
    lock.unlock();
    // 20261123 ZJH 有多出来的帧：报警（照样用最新一帧）
    if (nStale + nExtra > 0) {
        alarm(QStringLiteral("%1 多了 %2 帧：一条检测指令之前来了不止一帧，用了最新的一帧")
                  .arg(slot.strName)
                  .arg(nStale + nExtra));
    }
    return frame;
}

// 20261119 ZJH 给拍照位取图
bool CameraImageSource::grab(const Shot& shot, const ParamSet* pSourceParams, int nTimeoutMs, ShotImages& imagesOut,
                             QString& strErr) {
    imagesOut.clear();
    QList<int> listIds = shot.acquire.listCameraIds;  // 20261119 ZJH 拍照位用的相机
    const int nChosen = pSourceParams ? static_cast<int>(pSourceParams->number(QStringLiteral("camera"))) : 0;
    // 20261119 ZJH 图像源里指定了某台相机：只用它
    if (nChosen > 0) {
        listIds = {nChosen};
    }
    // 20261119 ZJH 拍照位没有相机
    if (listIds.isEmpty()) {
        strErr = QStringLiteral("%1 没有设相机").arg(shot.strName);
        return false;
    }
    const double dExposure = pSourceParams ? pSourceParams->number(QStringLiteral("exposureUs"), 5000) : 5000;
    const double dGain = pSourceParams ? pSourceParams->number(QStringLiteral("gain"), 0) : 0;
    // 20261119 ZJH 逐台取
    for (int nId : listIds) {
        const auto it = m_mapSlots.find(nId);
        // 20261119 ZJH 相机不存在
        if (it == m_mapSlots.end()) {
            strErr = QStringLiteral("相机 %1 不存在").arg(nId);
            return false;
        }
        Slot& slot = *it->second;
        std::lock_guard<std::mutex> lock(slot.mutex);  // 20261119 ZJH 一台相机同一时刻只给一个工位用
        // 20261119 ZJH 曝光、增益变了才下发
        if (slot.dExposureUs != dExposure) {
            if (!slot.pCamera->setExposureUs(dExposure, strErr)) {
                return false;
            }
            slot.dExposureUs = dExposure;
        }
        if (slot.dGainDb != dGain) {
            if (!slot.pCamera->setGainDb(dGain, strErr)) {
                return false;
            }
            slot.dGainDb = dGain;
        }
        std::optional<Frame> frame;
        // 20261123 ZJH 硬触发等 IO 中：取留着的或等下一帧
        bool bWaitIo = false;
        {
            std::lock_guard<std::mutex> lockFrames(slot.mutexFrames);
            bWaitIo = slot.bWaitIo;
        }
        if (bWaitIo) {
            frame = takeHardwareFrame(slot, nTimeoutMs, strErr);
        } else {
            frame = slot.pCamera->grabOne(nTimeoutMs, strErr);
            installCallbacks(slot);  // 20261123 ZJH grabOne 临时换了回调，装回来
            // 20261123 ZJH grabOne 期间来的丢帧事件被它接走了：按计数补报
            const quint64 nLost = slot.pCamera->framesLost();
            if (nLost > slot.nLostSeen) {
                alarm(QStringLiteral("%1 丢了 %2 帧（相机帧号跳号）").arg(slot.strName).arg(nLost - slot.nLostSeen));
                slot.nLostSeen = nLost;
            }
        }
        // 20261119 ZJH 取不到：失败或超时
        if (!frame) {
            return false;
        }
        imagesOut.append(*frame);
    }
    return true;
}

}  // namespace gw
