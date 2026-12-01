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
    // 20261125 ZJH 一个拍照位按相机分段（docs/11 Q23）：逐台相机按各自那一段图像源的参数取，图按段的顺序接起来。
    // 缺省实现逐台调 grab（拍照位里只放这一台、参数是这一段的图像源参数）
    virtual bool grabSegments(const Shot& shot, const QList<std::pair<int, const ParamSet*>>& listCameras,
                              int nTimeoutMs, ShotImages& imagesOut, QString& strErr) {
        imagesOut.clear();
        for (const auto& [nCameraId, pParams] : listCameras) {
            Shot one = shot;
            one.acquire.listCameraIds = {nCameraId};
            ShotImages part;
            if (!grab(one, pParams, nTimeoutMs, part, strErr)) {
                return false;
            }
            imagesOut.append(part);
        }
        return true;
    }
    // 20261124 ZJH 连拍（docs/07）：开始一串（硬触发的相机清掉留着的旧帧，这一串的帧按到达顺序留着，不按“多了一帧”丢）；
    // nCount：这一串几张（软触发模拟时只拍这么多张，拍够了 nextBurstFrame 就等不到了）
    virtual bool beginBurst(const Shot& shot, const ParamSet* pSourceParams, int nCount, QString& strErr) {
        (void)shot;
        (void)pSourceParams;
        (void)nCount;
        (void)strErr;
        return true;
    }
    // 20261124 ZJH 取这一串的下一帧（按到达顺序；硬触发等 IO，软触发时现拍一张）；nTimeoutMs 内没有返回空。
    // 缺省：照单拍取一张
    virtual std::optional<Frame> nextBurstFrame(const Shot& shot, const ParamSet* pSourceParams, int nTimeoutMs,
                                                QString& strErr) {
        ShotImages images;
        if (!grab(shot, pSourceParams, nTimeoutMs, images, strErr) || images.isEmpty()) {
            return std::nullopt;
        }
        return images.first();
    }
    // 20261124 ZJH 这一串完了：回到平常的取图
    virtual void endBurst(const Shot& shot) { (void)shot; }
    // 20261129 ZJH 这一串还收得下去吗：相机掉线、取图失败等收不下去时返回 false 并填中文原因，运行器马上收尾
    // （没收到的张记漏），不空转等到超时。nextBurstFrame 返回空时问。缺省收得下去
    virtual bool burstAlive(const Shot& shot, const ParamSet* pSourceParams, QString& strErr) {
        (void)shot;
        (void)pSourceParams;
        (void)strErr;
        return true;
    }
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
    ShotImages images;                  // 20261119 ZJH 图（像素共享，不拷）；20261124 ZJH 连拍：最后收到的那一张
    QList<ShotImages> listBurstImages;  // 20261124 ZJH 连拍：每一张的图（按张号，漏的为空）
    QList<Frame> listExtraFrames;       // 20261124 ZJH 连拍：多出来的帧（存下来备查）
};

// 20261125 ZJH 一拍带的产品标记（docs/11 Q19）：PLC 给的腔体号、序列号，记进结果、记录、存图文件名
struct ShotTag {
    int nCavity = 0;    // 20261125 ZJH 腔体号；0 = 没给
    QString strSerial;  // 20261125 ZJH 序列号；空 = 没给
    // 20261127 ZJH 这一拍只取图、不跑工具（对位拍照位上做标定：图里是标定 Mark，产品的工具必然找不到，
    // 跑了只会留一串 NG 记录和 NG 图，跑到超时还会停线）。结果的码是 0、不判好坏
    bool bImagesOnly = false;
    // 20261128 ZJH 拍照时机器人的位姿（PLC 写在当前轴位、当前角度里；相机装在机器人上的取料拍照位要，docs/20 第 3 节）
    std::optional<align::StagePose> optRobotPose;
};

// 20261127 ZJH 一次触发几个拍照位一起拍（docs/11 第 11 节）：这个工位的这几个拍照号能不能一起拍。
// 能一起拍的拍照位：单拍、单件、只用一台相机，几个拍照位用的相机互不相同。不能时返回 false，strErr 说清是哪个拍照号、为什么
// （运行器排队前问一遍，PLC 指令、界面也用它先问）
bool shotsCanGroup(const Project& project, int nStationId, const QList<int>& listShotNos, QString& strErr);

class StationRunner {
public:
    using OutputCallback =
        std::function<void(const ShotOutput& output)>;                   // 20261119 ZJH 每拍结束在工作线程里调用，要快
    using AlarmCallback = std::function<void(const QString& strAlarm)>;  // 20261119 ZJH 报警
    // 20261123 ZJH 某一次触发做完（PLC 握手要回这一条）：在工作线程里调用；没做就停了（运行器析构）时给空指针
    using DoneCallback = std::function<void(const ShotOutput* pOutput)>;
    // 20261124 ZJH 连拍一张检完或记漏时调一次（逐张回用），在工作线程里调用，要快
    using BurstFrameCallback = std::function<void(const BurstFrame& frame)>;
    // 20261127 ZJH 一起拍做完（PLC 合起来回一次）：各拍照位的结果按触发时给的拍照号顺序；在工作线程里调用；
    // 没做就停了（运行器析构）时给空指针
    using GroupDoneCallback = std::function<void(const QList<ShotOutput>* pOutputs)>;

    StationRunner(const ToolRegistry& registry, IImageSource& source, int nStationId, RunnerOptions options = {});
    ~StationRunner();  // 20261119 ZJH 停线程

    // 20261119 ZJH 换方案快照和品种（换品种、改参数后调）；下一拍生效
    void setDocument(std::shared_ptr<const Document> pDoc, int nRecipeNo);
    // 20261126 ZJH 预热（待确认 320）：排进工作线程（执行器只在那里用），按给的快照、品种把本工位的工具预热一遍，
    // 做完在工作线程里调 fnDone(成功, 原因)。不改当前快照、品种（成功后调用方再 setDocument）；排不进去返回 false
    using WarmCallback = std::function<void(bool bOk, const QString& strErr)>;
    bool warmUp(std::shared_ptr<const Document> pDoc, int nRecipeNo, WarmCallback fnDone, QString& strErr);
    // 20261119 ZJH 触发一次：按拍照号排队。拍照号不存在、排队满了返回 false（不认识的输入、做不了的要明确回失败）
    // 20261123 ZJH fnDone：这一拍做完时调（返回 false 时不调）
    // 20261125 ZJH tag：这一拍的腔体号、序列号
    bool trigger(int nShotNo, QString& strErr, DoneCallback fnDone = {}, const ShotTag& tag = {});
    // 20261127 ZJH 一次触发几个拍照位一起拍（docs/11 第 11 节，用户 2026-11-27 定）：这几个拍照位的相机一起取图、
    // 各拍照位同时算，都做完调一次 fnDone（返回 false 时不调）。每个拍照位照样各出一份结果（记录、存图、显示都按拍照位），
    // 腔体号、序列号几个拍照位共用。不能一起拍（见 shotsCanGroup）、排队满了返回 false 并说原因
    bool triggerGroup(const QList<int>& listShotNos, QString& strErr, GroupDoneCallback fnDone = {},
                      const ShotTag& tag = {});
    // 20261124 ZJH 连拍开始（docs/07 第 3 节）：拍照号必须是连拍；nCount 为 0 用方案里的张数（1 ~ 100）；
    // 上一串还没结束时失败。之后工作线程按到达顺序收图、逐张检，每张调 fnFrame
    bool startBurst(int nShotNo, int nCount, QString& strErr, BurstFrameCallback fnFrame = {});
    // 20261124 ZJH 连拍结束：没收齐的记漏，整串做完调 fnDone（整串的结果）。没有在收的一串时失败；
    // 这一串已经自己收完（收满后等结束等太久）时当场用收完的结果调 fnDone
    bool endBurst(int nShotNo, QString& strErr, DoneCallback fnDone = {});
    // 20261124 ZJH 现在有没有在收的一串
    bool burstActive() const;
    // 20261119 ZJH 每拍结束的回调（记录、存图入队用）
    void setOutputCallback(OutputCallback fnOutput);
    void setAlarmCallback(AlarmCallback fnAlarm);
    // 20261119 ZJH 显示取最新一拍
    LatestSlot<ShotOutput>& display() { return m_slotDisplay; }

    // 20261119 ZJH 已完成的触发数（20261127 ZJH 一起拍一次算一个）；等排队的全部做完，最多等 nTimeoutMs
    quint64 shotsDone() const { return m_nDone; }
    bool waitIdle(int nTimeoutMs) const;
    // 20261128 ZJH 现在空着：排过的触发都做完了、手上也没有在做的（软件自己触发时等它空了再发下一次）
    bool idle() const;

private:
    // 20261124 ZJH 一串的收尾控制（连拍结束指令和工作线程共用）
    struct BurstControl {
        int nShotNo = 0;     // 20261124 ZJH 拍照号
        bool bEnd = false;   // 20261124 ZJH 收到连拍结束了
        DoneCallback fnEnd;  // 20261124 ZJH 连拍结束要的回复
    };
    // 20261123 ZJH 排队的一次触发
    struct Job {
        int nShotNo = 0;             // 20261123 ZJH 拍照号
        DoneCallback fnDone;         // 20261123 ZJH 做完调谁
        int nBurstCount = 0;         // 20261124 ZJH 连拍：这一串几张；0 表示不是连拍
        BurstFrameCallback fnFrame;  // 20261124 ZJH 连拍：每张调谁
        ShotTag tag;                 // 20261125 ZJH 腔体号、序列号
        // 20261127 ZJH 一起拍：listGroup 不空时这一条是几个拍照位一起拍（nShotNo 不用）
        QList<int> listGroup;
        GroupDoneCallback fnGroupDone;
        // 20261126 ZJH 预热：有 fnWarm 时这一条是预热，不是拍照
        std::shared_ptr<const Document> pWarmDoc;
        int nWarmRecipe = 0;
        WarmCallback fnWarm;
    };
    // 20261124 ZJH 做一拍要先备好的：方案快照、拍照位、品种号、图像源参数、取图超时
    struct Prepared {
        std::shared_ptr<const Document> pDoc;
        const Shot* pShot = nullptr;
        int nRecipeNo = 0;
        std::optional<ParamSet> optSourceParams;
        // 20261125 ZJH 按相机分段（两个以上图像源各指定了相机）：每段的相机和它的图像源参数，按工具列表顺序；不分段为空
        QList<std::pair<int, ParamSet>> listSegmentSources;
        int nGrabTimeoutMs = 0;
    };

    void workerLoop();                                        // 20261119 ZJH 工作线程
    ShotOutput runOne(int nShotNo, const ShotTag& tag = {});  // 20261119 ZJH 做一拍；20261125 ZJH 带腔体号、序列号
    void prepare(int nShotNo,
                 Prepared& prepared);     // 20261124 ZJH 备好方案、拍照位、图像源参数（拍照位没了时 pShot 为空）
    ShotOutput runBurst(const Job& job);  // 20261124 ZJH 收一串、逐张检
    // 20261127 ZJH 几个拍照位一起拍：一起取图、同时算，按 listShotNos 的顺序交回
    QList<ShotOutput> runGroup(const QList<int>& listShotNos, const ShotTag& tag);
    void publish(const ShotOutput& output);  // 20261127 ZJH 一拍的结果交出去：显示取最新的，记录、存图入队
    bool burstEndRequested() const;          // 20261124 ZJH 这一串收到连拍结束了没有
    void alarm(const QString& strText);

    const ToolRegistry& m_registry;  // 20261119 ZJH 工具注册表
    IImageSource& m_source;          // 20261119 ZJH 取图
    const int m_nStationId;          // 20261119 ZJH 工位 id
    const RunnerOptions m_options;   // 20261119 ZJH 设置
    // 20261119 ZJH 执行器（只在工作线程里用；20261127 ZJH 一起拍时工作线程先把实例造齐，再让几个拍照位同时跑）
    ShotExecutor m_executor;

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
    mutable std::mutex m_mutexBurst;          // 20261124 ZJH 保护下面两项
    std::optional<BurstControl> m_optBurst;   // 20261124 ZJH 在收的一串
    std::optional<std::pair<int, ShotOutput>>
        m_optBurstDone;  // 20261124 ZJH 自己收完、还没等来连拍结束的一串（拍照号, 结果）
};

}  // namespace gw
