// 20261123 ZJH 存图（docs/05 第 7 节）：按拍照位的存图设置决定存不存，自己一个线程写盘，不拖检测
// 存哪：<存图根>/<日期>/<工位名>/<拍照位名>/<时分秒毫秒>_<序号>_<OK|NG>.png（一拍几张图时序号后加 _<第几张>）
// 队列定长，满了丢最旧的并计数、报警一次。写不进（盘满、没权限）报警一次，不停线（问题 7）。
// 清理：图保留天数，过期的日期目录整个删；磁盘剩余低于下限时从最旧的日期删起（当天的不删），报警一次。
#pragma once

#include <QString>
#include <QStringList>
#include <atomic>
#include <functional>
#include <map>
#include <mutex>
#include <thread>

#include "gw/core/Frame.h"
#include "gw/core/Model.h"
#include "gw/core/Queues.h"
#include "gw/core/ShotResult.h"

namespace gw {

class ImageSaver {
public:
    using AlarmCallback = std::function<void(const QString& strAlarm)>;  // 20261123 ZJH 任何线程里都可能调

    // 20261123 ZJH 设置
    struct Options {
        QString strRoot;                    // 20261123 ZJH 存图根
        qint64 nMinFreeBytes = 10LL << 30;  // 20261123 ZJH 磁盘剩余下限（缺省 10 GB）
        int nKeepDays = 30;                 // 20261123 ZJH 保留天数
        std::size_t nQueue = 64;            // 20261123 ZJH 队列长度（拍数）
        int nCleanupEveryMs = 60000;        // 20261123 ZJH 多久查一次磁盘、过期
    };

    explicit ImageSaver(const Options& options);
    ~ImageSaver();  // 20261123 ZJH 写完队列里剩下的再停（最多等 5 秒）

    void setAlarmCallback(AlarmCallback fnAlarm);  // 20261123 ZJH 报警回调（任何时候设都行）

    // 20261123 ZJH 一拍结束时调：按设置决定存不存；存就排队，返回要存的文件（记录库记这个），不存返回空。
    // 设置里开了“画结果的 jpg”：再存一张画了结果的第一张图（文件名加“_结果”），排在返回列表最后
    QStringList add(
        const ShotResult& result, const ShotImages& images, const ImageSaveSetting& setting,
        const QString& strStationName, const QString& strShotName,
        const QStringList& listSuffixes = {});  // 20261124 ZJH 给了就按它给每张图的文件名加后缀（连拍“张k”）
    // 20261123 ZJH 等队列写空，最多等 nTimeoutMs
    bool flush(int nTimeoutMs);
    // 20261123 ZJH 马上查一次过期和磁盘（用例用；平时写盘线程定时查）
    void cleanupNow();

    quint64 saved() const { return m_nSaved; }                  // 20261123 ZJH 写成功的张数
    quint64 failed() const { return m_nFailed; }                // 20261123 ZJH 写失败的张数
    quint64 dropped() const { return m_queue.droppedCount(); }  // 20261123 ZJH 队列满丢掉的拍数
    quint64 deletedDays() const { return m_nDeletedDays; }      // 20261123 ZJH 清理删掉的日期目录数

    // 20261123 ZJH 用例：假装磁盘剩余多少字节（负数表示用真的）
    void setFreeBytesForTest(qint64 nBytes) { m_nFakeFree = nBytes; }
    // 20261123 ZJH 用例：每写一拍前睡一会儿，模拟磁盘慢
    void setWriteDelayForTest(int nMs) { m_nDelayMs = nMs; }
    // 20261123 ZJH 某设置下第 nCount 拍（从 1 起）存不存
    static bool shouldSave(const ImageSaveSetting& setting, bool bOk, quint64 nCount);
    // 20261123 ZJH 目录名里不能有的字符换成 _
    static QString safeName(const QString& strName);
    // 20261123 ZJH 把结果画到图上存成 jpg（20261124 ZJH 公开：真相机用例存结果图也用它）
    static bool writeResultJpg(const Image& img, const QList<Graphic>& listGraphics, const QString& strPath,
                               QString& strErr);

private:
    // 20261123 ZJH 排队的一拍
    struct Job {
        ShotImages images;      // 20261123 ZJH 图（共享像素，不拷）
        QStringList listPaths;  // 20261123 ZJH 每张图存哪
        // 20261123 ZJH 画了结果的 jpg：画在第几张原图上、存哪、画什么；不存为空
        // 20261125 ZJH 按相机分段时每台相机一张，否则只一张（画在第一张图上）
        struct ResultJpg {
            int nImage = 0;
            QString strPath;
            QList<Graphic> listGraphics;
        };
        QList<ResultJpg> listResults;
    };

    void writerLoop();              // 20261123 ZJH 写盘线程
    void writeJob(const Job& job);  // 20261123 ZJH 写一拍
    void cleanup();                 // 20261123 ZJH 删过期、磁盘不够时删最旧
    qint64 freeBytes() const;       // 20261123 ZJH 存图根所在盘剩余
    void alarm(const QString& strText);

    const Options m_options;                  // 20261123 ZJH 设置
    AlarmCallback m_fnAlarm;                  // 20261123 ZJH 报警
    std::mutex m_mutexAlarm;                  // 20261123 ZJH 保护 m_fnAlarm
    BoundedQueue<Job> m_queue;                // 20261123 ZJH 待写
    std::mutex m_mutexCount;                  // 20261123 ZJH 保护抽样计数
    std::map<int, quint64> m_mapCount;        // 20261123 ZJH 拍照位 id -> 第几拍（抽样用）
    std::atomic<bool> m_bStop{false};         // 20261123 ZJH 停止
    std::atomic<bool> m_bCleanupNow{false};   // 20261123 ZJH 马上清理
    std::atomic<quint64> m_nAdded{0};         // 20261123 ZJH 入过队的拍数
    std::atomic<quint64> m_nDone{0};          // 20261123 ZJH 写完（成功或失败）的拍数
    std::atomic<quint64> m_nSaved{0};         // 20261123 ZJH 写成功的张数
    std::atomic<quint64> m_nFailed{0};        // 20261123 ZJH 写失败的张数
    std::atomic<quint64> m_nDeletedDays{0};   // 20261123 ZJH 删掉的日期目录数
    std::atomic<qint64> m_nFakeFree{-1};      // 20261123 ZJH 用例假装的剩余
    std::atomic<int> m_nDelayMs{0};           // 20261123 ZJH 用例模拟磁盘慢
    std::atomic<bool> m_bDropAlarmed{false};  // 20261123 ZJH 队列满已报过
    bool m_bFailAlarmed = false;              // 20261123 ZJH 写不进已报过（写成功一次后重新能报；只在写盘线程里用）
    bool m_bDiskAlarmed = false;              // 20261123 ZJH 磁盘不够已报过（够了之后重新能报；只在写盘线程里用）
    std::thread m_thread;                     // 20261123 ZJH 写盘线程
};

}  // namespace gw
