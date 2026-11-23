// 20261119 ZJH 工位运行器（docs/02 线程）：每个工位一个检测工作线程
// 触发（PLC 或模拟相机）→ 排队 → 工作线程：取图 → 执行器跑工具 → 结果交出去：
//   显示：放进 LatestSlot，界面只取最新的，来不及就丢，不拖检测；
//   记录、存图：经回调放进各自的定长队列（RecordWriter 等），由它们自己的线程写盘。
// 取图经 IImageSource，core 不依赖具体相机。
#pragma once

#include <QString>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

#include "gw/core/Executor.h"
#include "gw/core/Queues.h"

namespace gw {

// 20261119 ZJH 取图来源：给一个拍照位取齐它的图。实现方（gw_acq）负责按图像源参数设曝光等
class IImageSource {
public:
    virtual ~IImageSource() = default;
    // 20261119 ZJH 参数: shot - 拍照位; pSourceParams - 图像源工具的参数（没有图像源工具时为空）;
    //       nTimeoutMs - 取图超时; imagesOut - 取到的图
    // 返回: 成功 true；失败或超时 false 并填中文原因
    virtual bool grab(const Shot& shot, const ParamSet* pSourceParams, int nTimeoutMs, ShotImages& imagesOut,
                      QString& strErr) = 0;
};

// 20261119 ZJH 运行设置
struct RunnerOptions {
    int nShotTimeoutMs = 2000;  // 20261119 ZJH 整拍总超时（检测部分）
    int nGrabTimeoutMs = 0;     // 20261119 ZJH 取图超时；20261123 ZJH 0 = 按拍照位用的相机设的（方案里 grabTimeoutMs）
    int nTriggerQueue = 64;     // 20261119 ZJH 触发排队上限；满了新触发当场回失败并报警（不悄悄丢）
};

// 20261119 ZJH 交给显示的一份：结果加图
struct ShotOutput {
    std::shared_ptr<const ShotResult> pResult;  // 20261119 ZJH 结果（只读共享）
    ShotImages images;                          // 20261119 ZJH 图（像素共享，不拷）
};

class StationRunner {
public:
    using OutputCallback =
        std::function<void(const ShotOutput& output)>;                   // 20261119 ZJH 每拍结束在工作线程里调用，要快
    using AlarmCallback = std::function<void(const QString& strAlarm)>;  // 20261119 ZJH 报警
    // 20261123 ZJH 某一次触发做完（PLC 握手要回这一条）：在工作线程里调用；没做就停了（运行器析构）时给空指针
    using DoneCallback = std::function<void(const ShotOutput* pOutput)>;

    StationRunner(const ToolRegistry& registry, IImageSource& source, int nStationId, RunnerOptions options = {});
    ~StationRunner();  // 20261119 ZJH 停线程

    // 20261119 ZJH 换方案快照和品种（换品种、改参数后调）；下一拍生效
    void setDocument(std::shared_ptr<const Document> pDoc, int nRecipeNo);
    // 20261119 ZJH 触发一次：按拍照号排队。拍照号不存在、排队满了返回 false（不认识的输入、做不了的要明确回失败）
    // 20261123 ZJH fnDone：这一拍做完时调（返回 false 时不调）
    bool trigger(int nShotNo, QString& strErr, DoneCallback fnDone = {});
    // 20261119 ZJH 每拍结束的回调（记录、存图入队用）
    void setOutputCallback(OutputCallback fnOutput);
    void setAlarmCallback(AlarmCallback fnAlarm);
    // 20261119 ZJH 显示取最新一拍
    LatestSlot<ShotOutput>& display() { return m_slotDisplay; }

    // 20261119 ZJH 已完成的拍数；等排队的拍全部做完，最多等 nTimeoutMs
    quint64 shotsDone() const { return m_nDone; }
    bool waitIdle(int nTimeoutMs) const;

private:
    // 20261123 ZJH 排队的一次触发
    struct Job {
        int nShotNo = 0;      // 20261123 ZJH 拍照号
        DoneCallback fnDone;  // 20261123 ZJH 做完调谁
    };

    void workerLoop();               // 20261119 ZJH 工作线程
    ShotOutput runOne(int nShotNo);  // 20261119 ZJH 做一拍
    void alarm(const QString& strText);

    const ToolRegistry& m_registry;  // 20261119 ZJH 工具注册表
    IImageSource& m_source;          // 20261119 ZJH 取图
    const int m_nStationId;          // 20261119 ZJH 工位 id
    const RunnerOptions m_options;   // 20261119 ZJH 设置
    ShotExecutor m_executor;         // 20261119 ZJH 执行器（只在工作线程里用）

    mutable std::mutex m_mutexDoc;           // 20261119 ZJH 保护方案快照和品种号
    std::shared_ptr<const Document> m_pDoc;  // 20261119 ZJH 方案快照
    int m_nRecipeNo = 0;                     // 20261119 ZJH 品种号
    std::mutex m_mutexCallback;              // 20261119 ZJH 保护回调
    OutputCallback m_fnOutput;               // 20261119 ZJH 每拍结束回调
    AlarmCallback m_fnAlarm;                 // 20261119 ZJH 报警回调

    BoundedQueue<Job> m_queueTrigger;         // 20261119 ZJH 触发队列：拍照号（20261123 ZJH 带做完的回调）
    LatestSlot<ShotOutput> m_slotDisplay;     // 20261119 ZJH 显示用最新一拍
    std::atomic<bool> m_bStop{false};         // 20261119 ZJH 停止标志
    std::atomic<bool> m_bBusy{false};         // 20261119 ZJH 正在做一拍
    std::atomic<quint64> m_nQueued{0};        // 20261119 ZJH 已排队
    std::atomic<quint64> m_nDone{0};          // 20261119 ZJH 已完成
    quint64 m_nSeq = 0;                       // 20261119 ZJH 拍序号（只在工作线程里改）
    std::atomic<bool> m_bDropAlarmed{false};  // 20261119 ZJH 触发排满已报过警
    std::thread m_thread;                     // 20261119 ZJH 工作线程
};

}  // namespace gw
