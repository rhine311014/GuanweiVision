// 20261119 ZJH 相机抽象（docs/02“模拟相机”：要能容纳软触发、硬触发、连续采集、掉线事件）
// 出帧和事件经回调送出，回调在相机自己的线程里调用（模拟相机软触发时在调用 trigger 的线程里），要快、不能阻塞。
// 所有等待都有超时（硬规则 8）：grabOne 到点返回失败。
#pragma once

#include <QString>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>

#include "gw/core/Frame.h"

namespace gw {

// 20261119 ZJH 触发方式
enum class TriggerMode {
    Software,    // 20261119 ZJH 软触发：调 trigger() 出一帧
    Hardware,    // 20261119 ZJH 硬触发：相机收到外部信号出帧（模拟相机用 simulateHardwareTrigger 代替）
    Continuous,  // 20261119 ZJH 连续采集：按间隔自己出帧
};

// 20261119 ZJH 相机事件
enum class CameraEvent {
    Disconnected,  // 20261119 ZJH 掉线
    Reconnected,   // 20261119 ZJH 重连上
    GrabFailed,    // 20261119 ZJH 一次取图失败（读不了图、回放完了等），原因在文字里
    FramesLost,    // 20261123 ZJH 相机帧号跳号（丢了帧），这一帧本身是好的；原因里写丢了几帧
};

class ICamera {
public:
    using FrameCallback = std::function<void(const Frame& frame)>;
    using EventCallback = std::function<void(CameraEvent eEvent, const QString& strReason)>;

    virtual ~ICamera() = default;

    virtual int cameraId() const = 0;        // 20261119 ZJH 方案里的相机 id
    virtual bool open(QString& strErr) = 0;  // 20261119 ZJH 打开
    virtual void close() = 0;                // 20261119 ZJH 关闭（停采集）
    virtual bool isOpen() const = 0;
    virtual bool setTriggerMode(TriggerMode eMode, QString& strErr) = 0;
    virtual TriggerMode triggerMode() const = 0;
    virtual bool setExposureUs(double dUs, QString& strErr) = 0;  // 20261119 ZJH 曝光（微秒）
    virtual bool setGainDb(double dDb, QString& strErr) = 0;      // 20261119 ZJH 增益（分贝）
    virtual bool start(QString& strErr) = 0;    // 20261119 ZJH 开始采集（连续模式开始出帧；触发模式开始接受触发）
    virtual void stop() = 0;                    // 20261119 ZJH 停止采集
    virtual bool trigger(QString& strErr) = 0;  // 20261119 ZJH 软触发一次

    // 20261119 ZJH 设回调；传空函数表示不要
    virtual void setFrameCallback(FrameCallback fnFrame) = 0;
    virtual void setEventCallback(EventCallback fnEvent) = 0;

    // 20261123 ZJH 累计丢了几帧（按相机帧号跳号数；模拟相机没有，恒为 0）
    virtual quint64 framesLost() const { return 0; }
    // 20261129 ZJH 最后交出去的一帧的帧序号（相机帧号跳号时跟着跳）；不知道返回空。
    // grabOne 靠它认出“上次超时晚到的那一帧”：只认触发之后的帧号。软触发出帧是同步的相机（模拟相机）不用报
    virtual std::optional<quint64> lastFrameSeq() const { return std::nullopt; }

    // 20261119 ZJH 便捷：软触发一次并等这一帧，最多等 nTimeoutMs。失败返回空并填原因
    // 只能在软触发模式下用；会临时占用帧回调，调用期间别处收不到帧
    // 20261129 ZJH 相机报得出帧序号时，触发之前出的帧、上次超时晚到的帧都不认（不能把上一次的图当这一次的）
    std::optional<Frame> grabOne(int nTimeoutMs, QString& strErr);

private:
    std::atomic<quint64> m_nStaleSeqFloor{0};  // 20261129 ZJH 帧号不大于它的帧是以前触发的（grabOne 超时后抬高）
};

}  // namespace gw
