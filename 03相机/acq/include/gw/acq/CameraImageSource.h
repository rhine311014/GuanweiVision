// 20261119 ZJH 用方案里的相机取图：实现 core 的 IImageSource（运行器经它取图）
// 按方案建好全部相机并打开；取图时按图像源参数设曝光、增益，再逐台软触发取一帧。
// 同一台相机同一时刻只给一个工位用（每台相机一把锁）。
// 20261123 ZJH 硬触发（docs/05 第 6 节、问题 3）：生产时硬触发的相机一直在采，等 IO 出帧；帧先到就留着，指令到了取最新
//              一帧；指令先到就等帧（取图超时内）；留着超过 1 秒还没等来指令的帧丢掉并报警“多了一帧”。
//              调机时一律软触发（〔抓一帧〕要能拍）。相机丢帧、掉线、重连都经报警回调报出去。
// 20261127 ZJH 图像方向（docs/18）：相机设了左右镜像、上下镜像、转 180° 的，图从这里出去之前先摆正——单拍、分段、连拍的
//              每一张、实时取走的每一帧都摆；线扫是把几趟拼好的整张图摆一次（一块一块摆的话上下镜像会把块里的行反了、
//              块的先后却没反）。后面的工具、标定、对位、存图、生产画面看到的都是摆正以后的图。
//              都在来取图的线程里摆，不在相机出帧的线程里摆（那条线程慢了相机会丢帧）。
#pragma once

#include <QMap>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>

#include "gw/acq/Camera.h"
#include "gw/core/ImageOrient.h"
#include "gw/core/Queues.h"
#include "gw/core/StationRunner.h"

namespace gw {

class CameraImageSource : public IImageSource {
public:
    using AlarmCallback = std::function<void(const QString& strAlarm)>;  // 20261123 ZJH 任何线程里都可能调

    ~CameraImageSource() override;  // 20261123 ZJH 关相机

    // 20261119 ZJH 按方案建相机并打开；任何一台失败返回 false 并说明是哪台
    // 20261128 ZJH 打不开的那台不连累别的：打得开的照常能取图，取打不开那台时报它打不开的原因
    bool open(const Project& project, QString& strErr);
    // 20261128 ZJH 这台相机为什么没打开；打开了、或方案里没有这台，返回空
    QString openFailure(int nCameraId) const;
    void close();
    bool grab(const Shot& shot, const ParamSet* pSourceParams, int nTimeoutMs, ShotImages& imagesOut,
              QString& strErr) override;
    // 20261125 ZJH 按相机分段（docs/11 Q8 / Q23）：各台同时取（软触发也一起拍），每台按自己那段图像源的参数；
    // 图按 listCameras 的顺序放；任何一台失败整拍失败，说清是哪台
    bool grabSegments(const Shot& shot, const QList<std::pair<int, const ParamSet*>>& listCameras, int nTimeoutMs,
                      ShotImages& imagesOut, QString& strErr) override;
    // 20261124 ZJH 连拍（docs/07）：用拍照位的第一台相机；硬触发等 IO 时帧按到达顺序留着（不按“多了一帧”丢），
    // 软触发（调机、没接触发线时模拟，生产也一样）每取一张现拍一张
    bool beginBurst(const Shot& shot, const ParamSet* pSourceParams, int nCount, QString& strErr) override;
    std::optional<Frame> nextBurstFrame(const Shot& shot, const ParamSet* pSourceParams, int nTimeoutMs,
                                        QString& strErr) override;
    void endBurst(const Shot& shot) override;
    // 20261129 ZJH 这一串还收得下去吗：开始以后相机掉过线（重连上也不算）、软触发现拍失败、硬触发的相机现在掉着线，
    // 都返回 false 并说清是哪台
    bool burstAlive(const Shot& shot, const ParamSet* pSourceParams, QString& strErr) override;
    // 20261129 ZJH 用例用：假装起不了线程（分段取图退为在当前线程顺着取）
    static void setThreadStartFailForTest(bool bFail);
    // 20261119 ZJH 取某台相机（界面“来一件不良”、调试用）；没有返回 nullptr
    ICamera* camera(int nCameraId);

    // 20261123 ZJH 报警回调：丢帧、多了一帧、掉线、重连上；要在 open 之前设
    void setAlarmCallback(AlarmCallback fnAlarm) { m_fnAlarm = std::move(fnAlarm); }
    // 20261123 ZJH 相机掉线回调（要停线：掉线 = 采集失败）；要在 open 之前设
    void setDisconnectCallback(AlarmCallback fnDisconnect) { m_fnDisconnect = std::move(fnDisconnect); }
    // 20261123 ZJH 生产 / 调机：生产时硬触发的相机按设置等 IO；调机时一律软触发
    bool setProduction(bool bProduction, QString& strErr);
    // 20261123 ZJH 实时：这台相机连续采集；stopLive 回到软触发
    // 20261127 ZJH 帧不再经回调交出去：相机线程里只留最新一帧，takeLiveFrame 来取的时候才照图像方向摆正
    // （界面一秒只取十来帧，相机每一帧都摆是白摆，还拖慢相机出帧的线程、惹出丢帧）
    bool startLive(int nCameraId, QString& strErr);
    void stopLive(int nCameraId);
    // 20261127 ZJH 取走实时的最新一帧（摆正了的）：没有新帧、没开实时、相机不存在返回空，不等
    std::optional<Frame> takeLiveFrame(int nCameraId);
    // 20261128 ZJH 摆正以后再做的一步（镜头去畸变，docs/20 第 4 节）：相机 id -> 把图换成处理过的；做不成返回 false 说原因
    // （这一帧当取图失败）。要在 open 之前设；会在相机线程、工位线程里调，函数自己要能并发
    using FrameFix = std::function<bool(const Image& imageIn, Image& imageOut, QString& strErr)>;
    void setFrameFixes(std::map<int, FrameFix> mapFixes) { m_mapFixes = std::move(mapFixes); }
    // 20261123 ZJH 帧留多久还没等来指令算多出来的（用例可改短）
    void setStaleFrameMs(int nMs) { m_nStaleMs = nMs; }

private:
    // 20261119 ZJH 一台相机和它的锁、上次设下去的曝光增益（没变就不重设）
    struct Slot {
        std::unique_ptr<ICamera> pCamera;
        std::mutex mutex;
        double dExposureUs = -1;
        double dGainDb = -1;
        QString strName;                          // 20261123 ZJH 相机名（报警用）
        bool bHardware = false;                   // 20261123 ZJH 方案里设的是硬触发
        ImageOrient eOrient = ImageOrient::None;  // 20261127 ZJH 方案里设的图像方向（图出去之前照它摆正）
        FrameFix fnFix;                           // 20261128 ZJH 摆正以后再做的一步（去畸变）；空 = 不做
        bool bWaitIo = false;                     // 20261123 ZJH 现在是硬触发、在等 IO 出帧（生产中）
        std::mutex mutexFrames;                   // 20261123 ZJH 保护下面两项（出帧回调里用，不拿 mutex）
        std::condition_variable cvFrames;         // 20261123 ZJH 来帧了
        std::deque<Frame> dequeFrames;            // 20261123 ZJH 硬触发出了、还没被取走的帧

        QString strFailure;          // 20261129 ZJH 等 IO 时相机报的取图失败；空 = 没有
        QDateTime dtFailure;         // 20261129 ZJH 什么时候报的（留太久的和多余帧一样丢掉）
        bool bDisconnected = false;  // 20261129 ZJH 掉着线（掉线事件到重连上事件之间）
        QString strBurstBroken;      // 20261129 ZJH 这一串收不下去的原因；空 = 还好

        quint64 nLostSeen = 0;       // 20261123 ZJH 已报过的丢帧数（软触发时丢帧事件被 grabOne 接走，按计数报）
        bool bBurst = false;         // 20261124 ZJH 连拍、线扫收行中：帧按顺序留着，不丢
        int nSoftLeft = -1;          // 20261124 ZJH 软触发模拟连拍：还能拍几张；−1 不限（线扫）
        LatestSlot<Frame> slotLive;  // 20261127 ZJH 实时：相机线程放、来取的线程拿，只留最新一帧（原样，没摆）
    };

    void installCallbacks(Slot& slot);  // 20261123 ZJH 装长期的出帧、事件回调（grabOne 会临时换掉，用完再装回）
    // 20261123 ZJH 硬触发取一帧：先看留着的，没有就等
    std::optional<Frame> takeHardwareFrame(Slot& slot, int nTimeoutMs, QString& strErr);
    void alarm(const QString& strText);
    // 20261127 ZJH 照这台相机的图像方向把一帧摆正（没设方向的原样，不复制像素）；摆不出来返回 false 并说清是哪台
    // （不能把一张空图当成取到了交给后面）
    static bool orientFrame(const Slot& slot, Frame& frame, QString& strErr);
    // 20261124 ZJH 拍照位实际用的相机（图像源里指定了就只用它）
    QList<int> cameraIdsOf(const Shot& shot, const ParamSet* pSourceParams) const;
    // 20261124 ZJH 按图像源参数设曝光、增益（变了才下发）；要在拿着 slot.mutex 时调
    bool applyParams(Slot& slot, const ParamSet* pSourceParams, QString& strErr);
    // 20261124 ZJH 按顺序取下一帧：硬触发等 IO 时取最早留着的（等 nTimeoutMs），软触发现拍一张；要在拿着 slot.mutex 时调
    std::optional<Frame> nextFrameInOrder(Slot& slot, int nTimeoutMs, QString& strErr);
    // 20261124 ZJH 线扫：收齐几趟的行、拼成一张
    bool grabLineScan(const Shot& shot, Slot& slot, int nTimeoutMs, ShotImages& imagesOut, QString& strErr);

    // 20261128 ZJH 找不到槽时的原因：没打开的说为什么，否则“不存在”
    QString missingReason(int nCameraId) const;

    std::map<int, std::unique_ptr<Slot>> m_mapSlots;  // 20261119 ZJH 相机 id -> 槽
    std::map<int, QString> m_mapFailed;               // 20261128 ZJH 相机 id -> 打不开的原因（带相机名）
    AlarmCallback m_fnAlarm;                          // 20261123 ZJH 报警
    AlarmCallback m_fnDisconnect;                     // 20261123 ZJH 掉线
    int m_nStaleMs = 1000;                            // 20261123 ZJH 帧留多久算多出来的
    std::map<int, FrameFix> m_mapFixes;               // 20261128 ZJH 相机 id -> 摆正以后再做的一步
    bool m_bProduction = false;                       // 20261123 ZJH 生产中

    std::mutex m_mutexBursts;              // 20261129 ZJH 保护 m_mapBurstCameras（各工位线程都会用）
    std::map<int, int> m_mapBurstCameras;  // 20261129 ZJH 拍照位 id -> 连拍开始时用的相机 id（结束时清它）
};

}  // namespace gw
