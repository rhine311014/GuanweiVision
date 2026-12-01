// 20261119 ZJH 相机抽象的公共实现
#include "gw/acq/Camera.h"

#include <algorithm>
#include <chrono>
#include <memory>

namespace gw {

// 20261119 ZJH 软触发一次并等帧
std::optional<Frame> ICamera::grabOne(int nTimeoutMs, QString& strErr) {
    // 20261119 ZJH 只在软触发模式下有意义
    if (triggerMode() != TriggerMode::Software) {
        strErr = QStringLiteral("相机 %1 不是软触发模式，不能单取一帧").arg(cameraId());
        return std::nullopt;
    }
    // 20261119 ZJH 等待状态放在共享指针里：超时返回后回调可能还会来，不能让它访问已销毁的栈变量
    struct Waiter {
        std::mutex mutex;
        std::condition_variable cv;
        std::optional<Frame> frame;  // 20261119 ZJH 收到的帧
        QString strFailure;          // 20261119 ZJH 收到的失败事件原因
        bool bDone = false;
    };
    auto pWaiter = std::make_shared<Waiter>();
    // 20261129 ZJH 这次触发拍的帧，帧号一定大于它：触发前最后交出去的帧、以前超时没等到的那几次触发的帧都不认
    const std::optional<quint64> optLastSeq = lastFrameSeq();
    const quint64 nSeqBefore = optLastSeq ? std::max(*optLastSeq, m_nStaleSeqFloor.load()) : 0;
    setFrameCallback([pWaiter, nSeqBefore](const Frame& frame) {
        // 20261129 ZJH 以前触发的帧（晚到的）：丢掉，接着等这次的
        if (nSeqBefore > 0 && frame.nSeq <= nSeqBefore) {
            return;
        }
        std::lock_guard<std::mutex> lock(pWaiter->mutex);
        // 20261119 ZJH 只要第一帧
        if (!pWaiter->bDone) {
            pWaiter->frame = frame;
            pWaiter->bDone = true;
            pWaiter->cv.notify_all();
        }
    });
    setEventCallback([pWaiter](CameraEvent eEvent, const QString& strReason) {
        // 20261119 ZJH 取图失败、掉线都结束等待（20261123 ZJH 丢帧不算：这一帧照样会来）
        if (eEvent == CameraEvent::Reconnected || eEvent == CameraEvent::FramesLost) {
            return;
        }
        std::lock_guard<std::mutex> lock(pWaiter->mutex);
        if (!pWaiter->bDone) {
            pWaiter->strFailure = strReason;
            pWaiter->bDone = true;
            pWaiter->cv.notify_all();
        }
    });
    QString strTriggerErr;
    const bool bTriggered = trigger(strTriggerErr);  // 20261119 ZJH 软触发
    std::optional<Frame> result;                     // 20261119 ZJH 返回值
    // 20261119 ZJH 触发失败：直接报原因
    if (!bTriggered) {
        strErr = strTriggerErr;
    } else {
        std::unique_lock<std::mutex> lock(pWaiter->mutex);
        const bool bGot =
            pWaiter->cv.wait_for(lock, std::chrono::milliseconds(nTimeoutMs), [&] { return pWaiter->bDone; });
        // 20261119 ZJH 超时
        if (!bGot) {
            strErr = QStringLiteral("相机 %1 取图超时（%2 ms）").arg(cameraId()).arg(nTimeoutMs);
            // 20261129 ZJH 这次触发的帧可能晚到：它的帧号最多是触发前的下一号，以后的 grabOne 不认它
            if (optLastSeq && nSeqBefore + 1 > m_nStaleSeqFloor.load()) {
                m_nStaleSeqFloor = nSeqBefore + 1;
            }
        } else if (pWaiter->frame) {
            result = pWaiter->frame;
        } else {
            strErr = pWaiter->strFailure;
        }
    }
    setFrameCallback({});  // 20261119 ZJH 还回回调
    setEventCallback({});
    return result;
}

}  // namespace gw
