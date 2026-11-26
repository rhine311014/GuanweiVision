// 20261119 ZJH 模拟相机（docs/02）：①图片文件夹回放 ②合成图发生器 ③单张本地图片（每次都给这一张）
// 两者共用 SimCamera 基类：触发方式、连续采集线程、曝光倍率、模拟硬触发和掉线都在基类里。
// 曝光、增益只按倍率改亮度：倍率 = (曝光 / 5000 µs) × 10^(增益 / 20)。
#pragma once

#include <QString>
#include <QStringList>
#include <atomic>
#include <memory>
#include <thread>

#include "gw/acq/Camera.h"
#include "gw/acq/Synth.h"
#include "gw/core/Model.h"

namespace gw {

class SimCamera : public ICamera {
public:
    explicit SimCamera(int nCameraId);
    ~SimCamera() override;

    int cameraId() const override { return m_nCameraId; }
    bool open(QString& strErr) override;
    void close() override;
    bool isOpen() const override { return m_bOpen; }
    bool setTriggerMode(TriggerMode eMode, QString& strErr) override;
    TriggerMode triggerMode() const override { return m_eMode; }
    bool setExposureUs(double dUs, QString& strErr) override;
    bool setGainDb(double dDb, QString& strErr) override;
    bool start(QString& strErr) override;
    void stop() override;
    bool trigger(QString& strErr) override;
    void setFrameCallback(FrameCallback fnFrame) override;
    void setEventCallback(EventCallback fnEvent) override;

    // 20261119 ZJH 连续采集的出帧间隔（毫秒，>= 1），缺省 100
    void setIntervalMs(int nMs) { m_nIntervalMs = std::max(1, nMs); }
    // 20261119 ZJH 硬触发模式下模拟收到一次外部触发信号
    bool simulateHardwareTrigger(QString& strErr);
    // 20261119 ZJH 模拟掉线 / 重连（发事件；掉线期间触发都失败）
    void simulateDisconnect();
    void simulateReconnect();
    // 20261124 ZJH 模拟丢帧：下一帧的帧号多跳 nFrames 号，并发“丢了帧”事件（和海康一样），连拍按跳号记漏
    void simulateLostFrames(int nFrames) { m_nSkipNext += std::max(0, nFrames); }
    quint64 framesLost() const override { return m_nLost; }
    // 20261126 ZJH 下一帧不照常往下出，把 strReplay 这个记号指的那一帧的内容再出一遍（记号取自那一帧的 Frame::strReplay），
    // 只按现在的曝光、增益重算亮度；相机自己的游标（回放到第几张、合成到第几件）不动。传空是取消。
    // 调机时改了曝光自动再抓一帧用：钉着的还是那一件。按内容认帧，相机重开过、中间别处取过图都不影响。
    // 记号这台相机认不得（别的预设的、文件已经不在）时那一次取图失败并说原因，不拿别的图顶替
    void setReplayNext(const QString& strReplay);

    static constexpr double s_dReferenceExposureUs = 5000.0;  // 20261119 ZJH 倍率为 1 的曝光

protected:
    // 20261126 ZJH 子类出图时问：这一帧要不要重出指定的那一帧；不用重出返回空。基类在出图锁下取走请求后放在这里，
    // 只管这一次出图。子类认不得这个记号、或者根本不会重出（线扫）时要返回失败，不能照常出一帧顶替（硬规则 8）
    const QString& replayRequest() const { return m_strReplayIn; }
    // 20261126 ZJH 子类出图时报：这一帧的记号（以后凭它能重出这一帧）；不报就是这一帧不能重出。在基类出图锁下调用
    void noteReplay(const QString& strReplay) { m_strReplayOut = strReplay; }
    // 20261119 ZJH 子类出一张图；失败返回 false 并填原因。在基类加锁下调用，不会并发
    virtual bool produce(Image& imgOut, QString& strSourceName, QString& strErr) = 0;
    // 20261119 ZJH 子类打开时的检查（文件夹是否存在等）
    virtual bool onOpen(QString& strErr) = 0;
    // 20261119 ZJH 当前亮度倍率
    double brightnessFactor() const;

private:
    bool produceAndDeliver(QString& strErr);  // 20261119 ZJH 出一帧并交给回调
    void continuousLoop();                    // 20261119 ZJH 连续采集线程
    void emitEvent(CameraEvent eEvent, const QString& strReason);

    const int m_nCameraId;                                      // 20261119 ZJH 相机 id
    std::atomic<bool> m_bOpen{false};                           // 20261119 ZJH 已打开
    std::atomic<bool> m_bStarted{false};                        // 20261119 ZJH 已开始采集
    std::atomic<bool> m_bConnected{true};                       // 20261119 ZJH 未掉线
    std::atomic<TriggerMode> m_eMode{TriggerMode::Software};    // 20261119 ZJH 触发方式
    std::atomic<double> m_dExposureUs{s_dReferenceExposureUs};  // 20261119 ZJH 曝光
    std::atomic<double> m_dGainDb{0.0};                         // 20261119 ZJH 增益
    std::atomic<int> m_nIntervalMs{100};                        // 20261119 ZJH 连续采集间隔
    std::mutex m_mutexProduce;                                  // 20261119 ZJH 出图互斥（子类状态如回放序号）
    std::mutex m_mutexCallback;                                 // 20261119 ZJH 保护回调
    FrameCallback m_fnFrame;                                    // 20261119 ZJH 出帧回调
    EventCallback m_fnEvent;                                    // 20261119 ZJH 事件回调
    quint64 m_nSeq = 0;                                         // 20261119 ZJH 帧序号（受 m_mutexProduce 保护）
    std::atomic<int> m_nSkipNext{0};                            // 20261124 ZJH 下一帧多跳几号（模拟丢帧）
    std::mutex m_mutexReplay;                                   // 20261126 ZJH 保护 m_strReplayNext
    QString m_strReplayNext;           // 20261126 ZJH 下一帧要重出的那一帧的记号（空 = 照常出）
    QString m_strReplayOut;            // 20261126 ZJH 子类报的本帧记号（受 m_mutexProduce 保护）
    QString m_strReplayIn;             // 20261126 ZJH 这一次出图要重出的记号（受 m_mutexProduce 保护）
    QString takeReplayNext();          // 20261126 ZJH 取走“下一帧重出哪一帧”的请求
    std::atomic<quint64> m_nLost{0};   // 20261124 ZJH 累计丢了几帧
    std::thread m_threadContinuous;    // 20261119 ZJH 连续采集线程
    std::mutex m_mutexLoop;            // 20261119 ZJH 连续线程的等待锁
    std::condition_variable m_cvLoop;  // 20261119 ZJH 停止时唤醒连续线程
    bool m_bLoopStop = false;          // 20261119 ZJH 连续线程退出标志（受 m_mutexLoop 保护）
};

// 20261119 ZJH ①图片文件夹回放：按文件名顺序，只认图片扩展名，可循环
class FolderCamera : public SimCamera {
public:
    FolderCamera(int nCameraId, const QString& strFolder, bool bLoop = true);
    ~FolderCamera() override { stop(); }  // 20261119 ZJH 先停连续线程：基类析构时子类已不在，线程不能再调 produce

    // 20261119 ZJH 当前文件列表（打开时和列表为空时会重新扫描）
    QStringList files() const;

protected:
    bool onOpen(QString& strErr) override;
    bool produce(Image& imgOut, QString& strSourceName, QString& strErr) override;

private:
    void rescan();  // 20261119 ZJH 重新列文件

    QString m_strFolder;      // 20261119 ZJH 文件夹
    bool m_bLoop = true;      // 20261119 ZJH 到头是否从头再来
    QStringList m_listFiles;  // 20261119 ZJH 图片文件名（排好序）
    int m_nNext = 0;          // 20261119 ZJH 下一张的下标
};

// 20261119 ZJH ③单张本地图片：每次取图都重新读这张（换了文件内容下一帧就生效）
class FileCamera : public SimCamera {
public:
    FileCamera(int nCameraId, const QString& strPath);
    ~FileCamera() override { stop(); }  // 20261119 ZJH 同上

protected:
    bool onOpen(QString& strErr) override;
    bool produce(Image& imgOut, QString& strSourceName, QString& strErr) override;

private:
    QString m_strPath;  // 20261119 ZJH 图片文件
};

// 20261119 ZJH ②合成图：每帧一张随机件（位姿、偏差由种子和帧序号决定）
class SynthCamera : public SimCamera {
public:
    SynthCamera(int nCameraId, const SynthSeries& series);
    ~SynthCamera() override { stop(); }  // 20261119 ZJH 同上

    // 20261119 ZJH 下一帧出一件不良（调机画面“来一件不良”）
    void requestBadNext() { m_bBadNext = true; }
    // 20261119 ZJH 换预设几何（换品种时）
    void setPart(const SynthPart& part);
    // 20261119 ZJH 最近一帧的真值
    SynthTruth lastTruth() const;
    // 20261124 ZJH 最近一帧每一件的真值（一图多件；单件时一项）
    QList<SynthTruth> lastTruths() const;

protected:
    bool onOpen(QString& strErr) override;
    bool produce(Image& imgOut, QString& strSourceName, QString& strErr) override;

private:
    SynthSeries m_series;                 // 20261119 ZJH 随机件设置（受基类出图锁保护）
    quint64 m_nIndex = 0;                 // 20261119 ZJH 已出的张数
    std::atomic<bool> m_bBadNext{false};  // 20261119 ZJH 下一张强制不良
    mutable std::mutex m_mutexTruth;      // 20261119 ZJH 保护真值
    SynthTruth m_truthLast;               // 20261119 ZJH 最近一帧的真值
    QList<SynthTruth> m_listTruthsLast;   // 20261124 ZJH 最近一帧每一件的真值
};

// 20261124 ZJH ④线扫模拟（docs/07 第 5 节）：一张合成的大场景按趟、按块出行，每帧一块；出完一遍从头再来。
// 往右拼：第 p 趟是场景里从第 p × (趟宽 − 重叠) 列起、趟宽那么宽的一条
class LineScanSimCamera : public SimCamera {
public:
    struct Spec {
        int nPassWidth = 1000;  // 20261124 ZJH 一趟多宽
        int nPassLines = 1000;  // 20261124 ZJH 一趟多少行
        int nPasses = 3;        // 20261124 ZJH 几趟
        int nBlockLines = 250;  // 20261124 ZJH 每帧（一块）多少行
        int nOverlap = 50;      // 20261124 ZJH 相邻两趟重叠多少列
    };
    LineScanSimCamera(int nCameraId, const SynthPart& part, const Spec& spec);
    ~LineScanSimCamera() override { stop(); }  // 20261124 ZJH 同上

    const Image& scene() const { return m_scene; }  // 20261124 ZJH 整张场景（用例拿拼好的图比）
    const Spec& spec() const { return m_spec; }
    QList<SynthTruth> truths() const { return m_listTruths; }  // 20261124 ZJH 场景里每一件的真值

protected:
    bool onOpen(QString& strErr) override;
    bool produce(Image& imgOut, QString& strSourceName, QString& strErr) override;

private:
    Spec m_spec;                     // 20261124 ZJH 几何
    Image m_scene;                   // 20261124 ZJH 整张场景
    QList<SynthTruth> m_listTruths;  // 20261124 ZJH 每件的真值
    int m_nBlock = 0;                // 20261124 ZJH 下一块是第几块（从 0 起，出完一遍回 0）
};

// 20261124 ZJH 线扫模拟的预设名（合成图下拉里列出来）；拍照位设置要配：每趟 1000 行、3 趟、往右接、重叠 50
QString lineScanPresetName();

// 20261119 ZJH 按方案里的相机设置造相机。kind = sim：source 为 "synth:<预设名>" 时是合成图；
// 是图片文件（已有的文件，或扩展名是图片）时是单张图片；否则是图片文件夹
// 不认识的种类返回空并填原因
std::unique_ptr<ICamera> createCamera(const Camera& cameraCfg, QString& strErr);

}  // namespace gw
