// 20261119 ZJH 用方案里的相机取图实现
#include "gw/acq/CameraImageSource.h"

#include <QScopeGuard>
#include <atomic>
#include <future>
#include <system_error>
#include <thread>

#include "gw/acq/LineScan.h"

#include <chrono>

#include "gw/acq/SimCameras.h"
#include "gw/core/Log.h"

namespace gw {

namespace {
std::atomic<bool> s_bThreadStartFailForTest{false};  // 20261129 ZJH 用例：假装起不了线程
}  // namespace

void CameraImageSource::setThreadStartFailForTest(bool bFail) {
    s_bThreadStartFailForTest = bFail;
}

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
// 20261128 ZJH 一台打不开不再连累别的：原来任何一台失败就全关，方案从别的电脑拷来、一台的图片文件夹在这台电脑上不在，
// 别的相机换了文件夹也抓不了图，报的还是那一台的错（工控机上选了新文件夹“不生效”就是这个）。现在打得开的照常用，
// 打不开的记下原因，取它的图时报这个原因；返回 false 并把打不开的都列出来（生产启动另外查）
bool CameraImageSource::open(const Project& project, QString& strErr) {
    close();
    QStringList listFailed;  // 20261128 ZJH 打不开的各台的原因
    // 20261119 ZJH 逐台建
    for (const Camera& cfg : project.listCameras) {
        // 20261128 ZJH 这一台打不开：记下原因，接着开下一台
        const auto fail = [&](const QString& strWhy) {
            m_mapFailed[cfg.nId] = strWhy;
            listFailed << strWhy;
        };
        auto pSlot = std::make_unique<Slot>();
        QString strWhy;
        pSlot->pCamera = createCamera(cfg, strWhy);
        // 20261119 ZJH 建不了（种类不支持、来源没设）
        if (!pSlot->pCamera) {
            fail(strWhy.contains(cfg.strName) ? strWhy : QStringLiteral("%1：%2").arg(cfg.strName, strWhy));
            continue;
        }
        // 20261119 ZJH 打不开（文件夹不存在等）
        if (!pSlot->pCamera->open(strWhy)) {
            fail(QStringLiteral("%1：%2").arg(cfg.strName, strWhy));
            continue;
        }
        pSlot->strName = cfg.strName;
        pSlot->bHardware = cfg.strTrigger == QStringLiteral("hardware");
        bool bOrientKnown = false;
        pSlot->eOrient = orient::fromName(cfg.strOrient, &bOrientKnown);
        // 20261127 ZJH 图像方向不认识：不能悄悄当成不变（图是反的，量出来的位置全错）
        if (!bOrientKnown) {
            pSlot->pCamera->close();
            fail(QStringLiteral("%1：图像方向 %2 不认识").arg(cfg.strName, cfg.strOrient));
            continue;
        }
        // 20261128 ZJH 去畸变（设了才有）
        if (const auto itFix = m_mapFixes.find(cfg.nId); itFix != m_mapFixes.end()) {
            pSlot->fnFix = itFix->second;
        }
        // 20261123 ZJH 调机时一律软触发（相机上电默认可能是硬触发）
        if (!pSlot->pCamera->setTriggerMode(TriggerMode::Software, strWhy)) {
            pSlot->pCamera->close();
            fail(QStringLiteral("%1：%2").arg(cfg.strName, strWhy));
            continue;
        }
        installCallbacks(*pSlot);
        m_mapSlots[cfg.nId] = std::move(pSlot);
    }
    m_bProduction = false;
    if (!listFailed.isEmpty()) {
        strErr = listFailed.join(QStringLiteral("；"));
        return false;
    }
    return true;
}

// 20261128 ZJH 这台相机为什么没打开；打开了或方案里没有这台返回空
QString CameraImageSource::openFailure(int nCameraId) const {
    const auto it = m_mapFailed.find(nCameraId);
    return it == m_mapFailed.end() ? QString() : it->second;
}

// 20261128 ZJH 找不到这台相机的槽时说什么：没打开的说没打开的原因，否则说不存在
QString CameraImageSource::missingReason(int nCameraId) const {
    const QString strFailure = openFailure(nCameraId);
    return strFailure.isEmpty() ? QStringLiteral("相机 %1 不存在").arg(nCameraId) : strFailure;
}

// 20261119 ZJH 关闭全部相机
void CameraImageSource::close() {
    for (auto& [nId, pSlot] : m_mapSlots) {
        pSlot->pCamera->setFrameCallback({});
        pSlot->pCamera->setEventCallback({});
        pSlot->pCamera->close();
    }
    m_mapSlots.clear();
    m_mapFailed.clear();  // 20261128 ZJH 打不开的原因跟着这次打开走
}

// 20261127 ZJH 照相机的图像方向把一帧摆正
bool CameraImageSource::orientFrame(const Slot& slot, Frame& frame, QString& strErr) {
    const bool bHadImage = !frame.image.isNull();
    frame.image = orient::apply(frame.image, slot.eOrient);  // 20261127 ZJH 没设方向时是同一块像素
    // 20261127 ZJH 原来有图、摆完没了（分配不出来）：明确报，不当成取到了
    if (bHadImage && frame.image.isNull()) {
        strErr = QStringLiteral("%1：图像方向（%2）摆不出来").arg(slot.strName, orient::label(slot.eOrient));
        return false;
    }
    // 20261128 ZJH 摆正以后去畸变（docs/20 第 4 节）：做不成这一帧当没取到（不能把没校正的图当校正过的给后面）
    if (slot.fnFix && bHadImage) {
        Image imageFixed;
        QString strWhy;
        if (!slot.fnFix(frame.image, imageFixed, strWhy)) {
            strErr = QStringLiteral("%1：%2").arg(slot.strName, strWhy);
            return false;
        }
        frame.image = imageFixed;
    }
    return true;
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
            // 20261124 ZJH 连拍、线扫收行中：按顺序留着，一帧都不丢
            if (pSlot->bBurst) {
                pSlot->dequeFrames.push_back(frame);
                pSlot->cvFrames.notify_all();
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
        // 20261129 ZJH 记下掉没掉线（海康掉线后 isOpen 还是 true，在重连，不能靠它）；连拍中掉过线这一串就不算了
        if (eEvent == CameraEvent::Disconnected || eEvent == CameraEvent::Reconnected) {
            std::lock_guard<std::mutex> lock(pSlot->mutexFrames);
            pSlot->bDisconnected = eEvent == CameraEvent::Disconnected;
            if (pSlot->bDisconnected && pSlot->bBurst) {
                pSlot->strBurstBroken = QStringLiteral("%1 连拍中掉线了（这一串中间的帧可能丢了）").arg(pSlot->strName);
            }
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
        // 20261129 ZJH 硬触发等 IO 时一帧取图失败（丢包的残帧没交出来等）：单拍记下来，等这一帧的指令马上报失败、
        // 说清原因（不是等到超时报“触发信号没来”）；连拍里这一张由帧号跳号记漏，这里报警说清为什么漏
        if (eEvent == CameraEvent::GrabFailed) {
            bool bBurst = false;
            {
                std::lock_guard<std::mutex> lock(pSlot->mutexFrames);
                if (!pSlot->bWaitIo) {
                    return;
                }
                bBurst = pSlot->bBurst;
                if (!bBurst) {
                    pSlot->strFailure = strReason;
                    pSlot->dtFailure = QDateTime::currentDateTime();
                }
            }
            pSlot->cvFrames.notify_all();
            if (bBurst) {
                alarm(QStringLiteral("%1：%2").arg(pSlot->strName, strReason));
            }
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
            pSlot->strFailure.clear();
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
bool CameraImageSource::startLive(int nCameraId, QString& strErr) {
    const auto it = m_mapSlots.find(nCameraId);
    // 20261123 ZJH 相机不存在；20261128 ZJH 没打开的说原因
    if (it == m_mapSlots.end()) {
        strErr = missingReason(nCameraId);
        return false;
    }
    Slot& slot = *it->second;
    std::lock_guard<std::mutex> lock(slot.mutex);
    ICamera& camera = *slot.pCamera;
    camera.stop();  // 20261123 ZJH 模拟相机采集中不能换触发方式
    // 20261127 ZJH 相机线程里只把最新一帧留下（原样）；摆正留到 takeLiveFrame。槽和相机同寿命，回调在关相机前先摘掉
    slot.slotLive.take(0);  // 20261127 ZJH 上一次实时剩下的不要
    Slot* pSlot = &slot;
    camera.setFrameCallback([pSlot](const Frame& frame) { pSlot->slotLive.put(frame); });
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
    slot.slotLive.take(0);  // 20261127 ZJH 关了实时：没取走的那一帧不留
}

// 20261127 ZJH 取走实时的最新一帧，照图像方向摆正
std::optional<Frame> CameraImageSource::takeLiveFrame(int nCameraId) {
    const auto it = m_mapSlots.find(nCameraId);
    // 20261127 ZJH 相机不存在
    if (it == m_mapSlots.end()) {
        return std::nullopt;
    }
    Slot& slot = *it->second;
    std::optional<Frame> frame = slot.slotLive.take(0);
    QString strWhy;
    // 20261127 ZJH 有新帧：摆正；摆不出来这一帧不要（报一声，下一帧再来）
    if (frame && !orientFrame(slot, *frame, strWhy)) {
        alarm(strWhy);
        return std::nullopt;
    }
    return frame;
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
    // 20261129 ZJH 留太久的取图失败也作废（和多余帧一样：等不来指令）
    if (!slot.strFailure.isEmpty() && slot.dtFailure.msecsTo(dtNow) > m_nStaleMs) {
        slot.strFailure.clear();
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
    if (slot.dequeFrames.empty() && slot.strFailure.isEmpty()) {
        const bool bGot = slot.cvFrames.wait_for(lock, std::chrono::milliseconds(nTimeoutMs), [&] {
            return !slot.dequeFrames.empty() || !slot.strFailure.isEmpty() || slot.bDisconnected ||
                   !slot.pCamera->isOpen();
        });
        // 20261123 ZJH 掉线了
        if (slot.bDisconnected || !slot.pCamera->isOpen()) {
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
    // 20261129 ZJH 相机报过取图失败（丢包等）：这条指令对应的帧可能就是那一帧，不拿别的帧顶替，报失败
    if (!slot.strFailure.isEmpty()) {
        strErr = QStringLiteral("%1：%2").arg(slot.strName, slot.strFailure);
        slot.strFailure.clear();
        slot.dequeFrames.clear();
        return std::nullopt;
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

// 20261124 ZJH 拍照位实际用的相机
QList<int> CameraImageSource::cameraIdsOf(const Shot& shot, const ParamSet* pSourceParams) const {
    const int nChosen = pSourceParams ? static_cast<int>(pSourceParams->number(QStringLiteral("camera"))) : 0;
    return nChosen > 0 ? QList<int>{nChosen} : shot.acquire.listCameraIds;
}

// 20261124 ZJH 设曝光、增益
bool CameraImageSource::applyParams(Slot& slot, const ParamSet* pSourceParams, QString& strErr) {
    const double dExposure = pSourceParams ? pSourceParams->number(QStringLiteral("exposureUs"), 5000) : 5000;
    const double dGain = pSourceParams ? pSourceParams->number(QStringLiteral("gain"), 0) : 0;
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
    return true;
}

// 20261124 ZJH 按顺序取下一帧
std::optional<Frame> CameraImageSource::nextFrameInOrder(Slot& slot, int nTimeoutMs, QString& strErr) {
    bool bWaitIo = false;
    {
        std::lock_guard<std::mutex> lockFrames(slot.mutexFrames);
        bWaitIo = slot.bWaitIo;
    }
    // 20261124 ZJH 软触发：现拍一张；模拟连拍拍够了就不拍了（像 PLC 不再给触发），等满这段时间返回空
    if (!bWaitIo) {
        if (slot.nSoftLeft == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(std::max(0, nTimeoutMs)));
            strErr = QStringLiteral("%1 这一串已经拍够了").arg(slot.strName);
            return std::nullopt;
        }
        // 20261124 ZJH 软触发是现拍：至少等 2 秒把这一张等到（真相机 1200 万像素传一张要几十毫秒，按调用方的 50 ms
        // 切片等会超时，这一帧晚到被扔掉、帧号白跳一号，连拍里就成了“漏一张”）
        std::optional<Frame> frame = slot.pCamera->grabOne(std::max(2000, nTimeoutMs), strErr);
        installCallbacks(slot);  // 20261123 ZJH grabOne 临时换了回调，装回来
        if (frame && slot.nSoftLeft > 0) {
            --slot.nSoftLeft;
        }
        // 20261129 ZJH 连拍中现拍失败（掉线、相机出不了图）：这一串收不下去了（再拍就把后面的张号错开了）
        if (!frame) {
            std::lock_guard<std::mutex> lockFrames(slot.mutexFrames);
            if (slot.bBurst && slot.strBurstBroken.isEmpty()) {
                slot.strBurstBroken = QStringLiteral("%1 连拍中现拍失败：%2").arg(slot.strName, strErr);
            }
        }
        return frame;
    }
    // 20261124 ZJH 硬触发：取最早留着的
    std::unique_lock<std::mutex> lock(slot.mutexFrames);
    if (!slot.cvFrames.wait_for(lock, std::chrono::milliseconds(std::max(0, nTimeoutMs)), [&] {
            return !slot.dequeFrames.empty() || slot.bDisconnected || !slot.pCamera->isOpen();
        })) {
        strErr = QStringLiteral("%1 等硬触发出帧超时（%2 ms）").arg(slot.strName).arg(nTimeoutMs);
        return std::nullopt;
    }
    if (slot.dequeFrames.empty()) {
        strErr = QStringLiteral("%1 掉线了").arg(slot.strName);
        return std::nullopt;
    }
    Frame frame = slot.dequeFrames.front();
    slot.dequeFrames.pop_front();
    return frame;
}

// 20261124 ZJH 连拍开始
bool CameraImageSource::beginBurst(const Shot& shot, const ParamSet* pSourceParams, int nCount, QString& strErr) {
    const QList<int> listIds = cameraIdsOf(shot, pSourceParams);
    const auto it = listIds.isEmpty() ? m_mapSlots.end() : m_mapSlots.find(listIds.first());
    // 20261128 ZJH 设了相机但没打开：说没打开的原因
    if (it == m_mapSlots.end()) {
        strErr = listIds.isEmpty() ? QStringLiteral("%1 没有设相机").arg(shot.strName) : missingReason(listIds.first());
        return false;
    }
    Slot& slot = *it->second;
    // 20261124 ZJH 软触发的相机（调机、没接触发线时，用户 2026-11-24 定）：每取一张现拍一张，连取模拟连拍
    std::lock_guard<std::mutex> lock(slot.mutex);
    if (!applyParams(slot, pSourceParams, strErr)) {
        return false;
    }
    {
        std::lock_guard<std::mutex> lockFrames(slot.mutexFrames);
        slot.dequeFrames.clear();  // 20261124 ZJH 连拍开始前留着的旧帧不算
        slot.bBurst = true;
        slot.nSoftLeft = std::max(0, nCount);  // 20261124 ZJH 软触发模拟：只拍这么多张
        slot.strBurstBroken.clear();
    }
    // 20261129 ZJH 记下这一串用的是哪台：结束时清它（图像源可能指定了不是拍照位第一台的相机）
    std::lock_guard<std::mutex> lockBursts(m_mutexBursts);
    m_mapBurstCameras[shot.nId] = it->first;
    return true;
}

// 20261129 ZJH 这一串还收得下去吗
bool CameraImageSource::burstAlive(const Shot& shot, const ParamSet* pSourceParams, QString& strErr) {
    const QList<int> listIds = cameraIdsOf(shot, pSourceParams);
    const auto it = listIds.isEmpty() ? m_mapSlots.end() : m_mapSlots.find(listIds.first());
    if (it == m_mapSlots.end()) {
        strErr = QStringLiteral("%1 没有设相机").arg(shot.strName);
        return false;
    }
    Slot& slot = *it->second;
    std::lock_guard<std::mutex> lockFrames(slot.mutexFrames);
    // 20261129 ZJH 开始以后掉过线、现拍失败过
    if (!slot.strBurstBroken.isEmpty()) {
        strErr = slot.strBurstBroken;
        return false;
    }
    // 20261129 ZJH 硬触发的相机现在掉着线、关了
    if (slot.bWaitIo && (slot.bDisconnected || !slot.pCamera->isOpen())) {
        strErr = QStringLiteral("%1 掉线了，连拍收不下去").arg(slot.strName);
        return false;
    }
    return true;
}

// 20261124 ZJH 这一串的下一帧
std::optional<Frame> CameraImageSource::nextBurstFrame(const Shot& shot, const ParamSet* pSourceParams, int nTimeoutMs,
                                                       QString& strErr) {
    const QList<int> listIds = cameraIdsOf(shot, pSourceParams);
    const auto it = listIds.isEmpty() ? m_mapSlots.end() : m_mapSlots.find(listIds.first());
    // 20261128 ZJH 设了相机但没打开：说没打开的原因
    if (it == m_mapSlots.end()) {
        strErr = listIds.isEmpty() ? QStringLiteral("%1 没有设相机").arg(shot.strName) : missingReason(listIds.first());
        return std::nullopt;
    }
    Slot& slot = *it->second;
    std::lock_guard<std::mutex> lock(slot.mutex);
    std::optional<Frame> frame = nextFrameInOrder(slot, nTimeoutMs, strErr);
    // 20261127 ZJH 取到了：照图像方向摆正；摆不出来算没取到
    if (frame && !orientFrame(slot, *frame, strErr)) {
        return std::nullopt;
    }
    return frame;
}

// 20261124 ZJH 连拍结束
// 20261129 ZJH 清开始时记下的那台（原来按拍照位的相机清，图像源指定了别的相机时清错，那台一直留在连拍状态）
void CameraImageSource::endBurst(const Shot& shot) {
    int nCameraId = 0;
    {
        std::lock_guard<std::mutex> lockBursts(m_mutexBursts);
        const auto itBurst = m_mapBurstCameras.find(shot.nId);
        if (itBurst == m_mapBurstCameras.end()) {
            return;  // 20261129 ZJH 没开始过（或开始不了）：没有要清的
        }
        nCameraId = itBurst->second;
        m_mapBurstCameras.erase(itBurst);
    }
    const auto it = m_mapSlots.find(nCameraId);
    if (it == m_mapSlots.end()) {
        return;
    }
    std::lock_guard<std::mutex> lockFrames(it->second->mutexFrames);
    it->second->bBurst = false;
    it->second->nSoftLeft = -1;
    it->second->dequeFrames.clear();
    it->second->strBurstBroken.clear();
}

// 20261124 ZJH 线扫：按顺序收块，凑满一趟的行切一趟，几趟收齐拼成一张
bool CameraImageSource::grabLineScan(const Shot& shot, Slot& slot, int nTimeoutMs, ShotImages& imagesOut,
                                     QString& strErr) {
    const AcquireSetting& acq = shot.acquire;
    {
        std::lock_guard<std::mutex> lockFrames(slot.mutexFrames);
        slot.dequeFrames.clear();  // 20261124 ZJH 检测指令之前出的行不算
        slot.bBurst = true;
    }
    auto restore = qScopeGuard([&] {
        std::lock_guard<std::mutex> lockFrames(slot.mutexFrames);
        slot.bBurst = false;
        slot.dequeFrames.clear();
        slot.strBurstBroken.clear();  // 20261129 ZJH 收行时记的“收不下去”只管这一拍
    });
    QList<Image> listPasses;  // 20261124 ZJH 收齐的各趟
    QList<Image> listBlocks;  // 20261124 ZJH 这一趟收到的块
    int nRows = 0;            // 20261124 ZJH 这一趟收了几行
    Frame frameLast;          // 20261124 ZJH 最后一块（帧号、时间给拼好的图用）
    while (listPasses.size() < acq.nPasses) {
        QString strWhy;
        std::optional<Frame> frame = nextFrameInOrder(slot, nTimeoutMs, strWhy);
        // 20261124 ZJH 块与块之间等不到：这一拍没收齐
        if (!frame) {
            strErr = QStringLiteral("线扫第 %1 趟只收到 %2 行（要 %3 行）：%4")
                         .arg(listPasses.size() + 1)
                         .arg(nRows)
                         .arg(acq.nLines)
                         .arg(strWhy);
            return false;
        }
        frameLast = *frame;
        listBlocks.append(frame->image);
        nRows += frame->image.height();
        // 20261124 ZJH 凑满一趟：多出来的行留给下一趟
        while (nRows >= acq.nLines && listPasses.size() < acq.nPasses) {
            const Image imgAll = joinRows(listBlocks, strErr);
            if (imgAll.isNull()) {
                return false;
            }
            listPasses.append(cropRows(imgAll, 0, acq.nLines));
            nRows -= acq.nLines;
            listBlocks.clear();
            if (nRows > 0) {
                listBlocks.append(cropRows(imgAll, acq.nLines, nRows));
            }
        }
    }
    const Image imgStitched = stitchPasses(listPasses, acq.strStitch == QStringLiteral("right"), acq.nOverlap, strErr);
    if (imgStitched.isNull()) {
        return false;
    }
    // 20261127 ZJH 图像方向：拼好的整张图摆一次（不能一块一块摆，见头文件）
    frameLast.image = imgStitched;
    if (!orientFrame(slot, frameLast, strErr)) {
        return false;
    }
    frameLast.strReplay.clear();  // 20261126 ZJH 拼出来的图不是相机直接出的哪一帧：最后一块的记号不能带着（评审改）
    frameLast.strSourceName = QStringLiteral("线扫 %1 趟拼成").arg(acq.nPasses);
    imagesOut.append(frameLast);
    return true;
}

// 20261119 ZJH 给拍照位取图
// 20261125 ZJH 按相机分段：各台同时取
bool CameraImageSource::grabSegments(const Shot& shot, const QList<std::pair<int, const ParamSet*>>& listCameras,
                                     int nTimeoutMs, ShotImages& imagesOut, QString& strErr) {
    imagesOut.clear();
    // 20261125 ZJH 每台一份结果：图、成没成、失败原因
    struct Part {
        ShotImages images;
        bool bOk = false;
        QString strErr;
    };
    std::vector<Part> vecParts(static_cast<size_t>(listCameras.size()));
    std::vector<std::future<void>> vecTasks;  // 20261125 ZJH 每台一个线程（各台相机各有自己的锁，互不等）
    for (qsizetype i = 0; i < listCameras.size(); ++i) {
        const auto fnPart = [&, i] {
            Shot one = shot;
            one.acquire.listCameraIds = {listCameras[i].first};  // 20261125 ZJH 只取这一台
            Part& part = vecParts[static_cast<size_t>(i)];
            part.bOk = grab(one, listCameras[i].second, nTimeoutMs, part.images, part.strErr);
        };
        // 20261129 ZJH 起不了线程（系统资源不够，std::async 抛 system_error）：就在这里顺着取，慢一点但结果一样，
        // 不让异常穿出工位线程（照 Executor 分段的写法）
        try {
            if (s_bThreadStartFailForTest) {
                throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again));
            }
            vecTasks.push_back(std::async(std::launch::async, fnPart));
        } catch (const std::system_error&) {
            fnPart();
        }
    }
    // 20261125 ZJH 等齐（每台都有取图超时，不会一直等）
    for (std::future<void>& task : vecTasks) {
        task.get();
    }
    for (qsizetype i = 0; i < listCameras.size(); ++i) {
        const Part& part = vecParts[static_cast<size_t>(i)];
        // 20261125 ZJH 有一台没取到：整拍失败，原因带上是哪台
        if (!part.bOk) {
            const auto it = m_mapSlots.find(listCameras[i].first);
            const QString strName =
                it == m_mapSlots.end() ? QStringLiteral("相机 %1").arg(listCameras[i].first) : it->second->strName;
            strErr = part.strErr.contains(strName) ? part.strErr : QStringLiteral("%1：%2").arg(strName, part.strErr);
            imagesOut.clear();
            return false;
        }
        imagesOut.append(part.images);
    }
    return true;
}

// 20261119 ZJH 给拍照位取图：图像源指定了相机只取那台，否则拍照位的每台逐台取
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
        // 20261119 ZJH 相机不存在；20261128 ZJH 没打开的说没打开的原因（比如图片文件夹在这台电脑上不在）
        if (it == m_mapSlots.end()) {
            strErr = missingReason(nId);
            return false;
        }
        Slot& slot = *it->second;
        std::lock_guard<std::mutex> lock(slot.mutex);  // 20261119 ZJH 一台相机同一时刻只给一个工位用
        // 20261124 ZJH 线扫：这台相机收齐几趟拼成一张（只用第一台相机）
        if (shot.acquire.strMode == QStringLiteral("linescan")) {
            return applyParams(slot, pSourceParams, strErr) && grabLineScan(shot, slot, nTimeoutMs, imagesOut, strErr);
        }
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
        // 20261127 ZJH 照图像方向摆正；摆不出来整拍失败
        if (!orientFrame(slot, *frame, strErr)) {
            imagesOut.clear();
            return false;
        }
        imagesOut.append(*frame);
    }
    return true;
}

}  // namespace gw
