// 20261119 ZJH 线程用例（docs/04 P0“线程”）：显示慢 10 倍时检测节拍不受影响；记录队列溢出只丢最旧且计数正确；
// 连续跑 10 万拍无泄漏（夜间用例，设环境变量 GW_NIGHTLY=1 才跑）。另测序号连续、取图失败、不认识的拍照号
#include <QtTest>
#include <atomic>
#include <mutex>
#include <thread>

#include "TestTools.h"
#include "gw/core/Burst.h"
#include "gw/core/ModelEdit.h"
#include "gw/core/ProcessStats.h"
#include "gw/core/RecordWriter.h"
#include "gw/core/StationRunner.h"

using namespace gw;
using namespace gw::test;

namespace {

// 20261119 ZJH 测试用取图：每次给同一张图；可设成失败
class TestSource : public IImageSource {
public:
    std::atomic<bool> bFail{false};      // 20261119 ZJH 下一次起取图失败
    std::atomic<int> nGrabs{0};          // 20261119 ZJH 取图次数
    std::atomic<int> nLastTimeoutMs{0};  // 20261123 ZJH 上一次取图给的超时
    bool grab(const Shot&, const ParamSet*, int nTimeoutMs, ShotImages& imagesOut, QString& strErr) override {
        ++nGrabs;
        nLastTimeoutMs = nTimeoutMs;
        // 20261119 ZJH 模拟相机掉线
        if (bFail) {
            strErr = QStringLiteral("相机掉线");
            return false;
        }
        imagesOut = {m_frame};
        return true;
    }

private:
    Frame m_frame = grayFrame();  // 20261119 ZJH 共享同一块像素
};

// 20261124 ZJH 测试用连拍取图：用例往里放帧（带相机帧号），nextBurstFrame 按顺序取，等不到就超时
class BurstSource : public IImageSource {
public:
    bool grab(const Shot&, const ParamSet*, int, ShotImages& imagesOut, QString&) override {
        imagesOut = {grayFrame()};
        return true;
    }
    bool beginBurst(const Shot&, const ParamSet*, int, QString&) override {
        ++nBegins;
        return true;
    }
    std::optional<Frame> nextBurstFrame(const Shot&, const ParamSet*, int nTimeoutMs, QString& strErr) override {
        ++nNextCalls;
        // 20261129 ZJH 掉线了：马上返回空（和真相机关了时一样，不等）
        if (bBroken) {
            strErr = QStringLiteral("相机1 掉线了");
            return std::nullopt;
        }
        std::unique_lock<std::mutex> lock(m_mutex);
        if (!m_cv.wait_for(lock, std::chrono::milliseconds(nTimeoutMs), [&] { return !m_deque.empty(); })) {
            return std::nullopt;
        }
        Frame frame = m_deque.front();
        m_deque.pop_front();
        return frame;
    }
    void endBurst(const Shot&) override { ++nEnds; }
    bool burstAlive(const Shot&, const ParamSet*, QString& strErr) override {
        if (bBroken) {
            strErr = QStringLiteral("相机1 连拍中掉线了");
            return false;
        }
        return true;
    }
    // 20261124 ZJH 相机出一帧（帧号 nSeq）
    void push(quint64 nSeq) {
        Frame frame = grayFrame();
        frame.nSeq = nSeq;
        frame.dtTime = QDateTime::currentDateTime();
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_deque.push_back(frame);
        }
        m_cv.notify_all();
    }
    std::atomic<int> nBegins{0};
    std::atomic<int> nEnds{0};
    std::atomic<bool> bBroken{false};  // 20261129 ZJH 模拟连拍中相机掉线
    std::atomic<int> nNextCalls{0};    // 20261129 ZJH nextBurstFrame 调了几次（看有没有空转）

private:
    std::mutex m_mutex;
    std::condition_variable m_cv;
    std::deque<Frame> m_deque;
};

// 20261124 ZJH 收连拍结果：每张回调的张号、码，整串的结果
struct BurstSink {
    std::mutex mutex;
    QList<QPair<int, int>> listFrames;  // 20261124 ZJH (张号, 码)
    std::optional<ShotOutput> optDone;
    StationRunner::BurstFrameCallback onFrame() {
        return [this](const BurstFrame& frame) {
            std::lock_guard<std::mutex> lock(mutex);
            listFrames.append({frame.nNo, frame.nCode});
        };
    }
    StationRunner::DoneCallback onDone() {
        return [this](const ShotOutput* pOutput) {
            std::lock_guard<std::mutex> lock(mutex);
            optDone = *pOutput;
        };
    }
    bool done() {
        std::lock_guard<std::mutex> lock(mutex);
        return optDone.has_value();
    }
    QList<QPair<int, int>> frames() {
        std::lock_guard<std::mutex> lock(mutex);
        return listFrames;
    }
};

// 20261124 ZJH 连拍拍照位：图像源 + 假测量（值 1）+ 判定（0~2，OK）；张数 nCount、张间超时 nGapMs
Document burstDoc(int nCount, int nGapMs, int& nShotNo) {
    int nShot = 0, nSource = 0;
    Document doc = oneShotDoc(nShot, nSource);
    Shot* pShot = findShot(doc.project, nShot);
    pShot->acquire.strMode = QStringLiteral("burst");
    pShot->acquire.nCount = nCount;
    pShot->acquire.nGapMs = nGapMs;
    const int nFake = appendTool(doc, nShot, "fake", "测量", JsonNode::object({{"value", JsonNode::number(1)}}));
    appendTool(doc, nShot, "judge", "判定",
               JsonNode::object({{"limits", JsonNode::object({{QStringLiteral("%1.value").arg(nFake),
                                                               JsonNode::object({{"lo", JsonNode::number(0)},
                                                                                 {"hi", JsonNode::number(2)}})}})}}));
    nShotNo = findShot(doc.project, nShot)->nNo;
    return doc;
}

// 20261119 ZJH 一个拍照位，带一个指定耗时的假工具
Document docWithDelay(int nDelayMs, int& nShotNo) {
    int nShot = 0, nSource = 0;
    Document doc = oneShotDoc(nShot, nSource);
    appendTool(doc, nShot, "fake", "测量",
               JsonNode::object({{"delayMs", JsonNode::number(nDelayMs)}, {"value", JsonNode::number(1)}}));
    nShotNo = findShot(doc.project, nShot)->nNo;
    return doc;
}

// 20261127 ZJH 测试用取图（一起拍）：记下每次“几台一起取”要的是哪几台，每台给一张带相机号的图；可设某台取不到
class GroupSource : public IImageSource {
public:
    QList<QList<int>> listCalls;       // 20261127 ZJH 每次一起取的相机（只在运行器的工作线程里写，用例等空闲了再读）
    std::atomic<int> nFailCamera{0};   // 20261127 ZJH 这台相机取不到（0 = 都取得到）
    std::atomic<int> nWrongCamera{0};  // 20261127 ZJH 这台相机交回的图记成了别的相机拍的（0 = 都对）
    bool grab(const Shot& shot, const ParamSet*, int, ShotImages& imagesOut, QString& strErr) override {
        imagesOut.clear();
        for (int nCameraId : shot.acquire.listCameraIds) {
            // 20261127 ZJH 模拟这台掉线
            if (nCameraId == nFailCamera) {
                strErr = QStringLiteral("相机 %1 掉线").arg(nCameraId);
                return false;
            }
            Frame frame = grayFrame();
            frame.nCameraId = nCameraId == nWrongCamera ? nCameraId + 100 : nCameraId;
            imagesOut.append(frame);
        }
        return true;
    }
    bool grabSegments(const Shot& shot, const QList<std::pair<int, const ParamSet*>>& listCameras, int nTimeoutMs,
                      ShotImages& imagesOut, QString& strErr) override {
        QList<int> listIds;
        for (const auto& [nCameraId, pParams] : listCameras) {
            listIds.append(nCameraId);
        }
        listCalls.append(listIds);
        return IImageSource::grabSegments(shot, listCameras, nTimeoutMs, imagesOut, strErr);
    }
};

// 20261127 ZJH 一个工位 nShots 个拍照位，各用一台相机，各带一个要 nDelayMs 的假工具；交回各拍照号、各相机号
Document groupDoc(int nShots, int nDelayMs, QList<int>& listShotNos, QList<int>& listCameraIds) {
    QString strErr;
    Document doc =
        *createProject(QStringLiteral("测试线"), QStringLiteral("品种1"), {{QStringLiteral("工位1"), nShots}}, strErr);
    const int nStation = doc.project.listStations[0].nId;
    listShotNos.clear();
    listCameraIds.clear();
    for (int k = 0; k < nShots; ++k) {
        const int nShot = k == 0 ? doc.project.listStations[0].listShots[0].nId
                                 : addShot(doc, nStation, QStringLiteral("拍照位%1").arg(k + 1), strErr);
        const int nCamera = doc.project.listCameras[k].nId;
        setShotCameras(doc, nShot, {nCamera}, strErr);
        appendTool(doc, nShot, "fake", "测量",
                   JsonNode::object({{"delayMs", JsonNode::number(nDelayMs)}, {"value", JsonNode::number(k + 1)}}));
        listShotNos.append(findShot(doc.project, nShot)->nNo);
        listCameraIds.append(nCamera);
    }
    return doc;
}

// 20261119 ZJH 读 JSONL 文件的全部行
QList<QJsonObject> readJsonl(const QString& strDir) {
    QList<QJsonObject> listRows;
    for (const QString& strName : QDir(strDir).entryList({"*.jsonl"}, QDir::Files, QDir::Name)) {
        QFile file(QDir(strDir).filePath(strName));
        if (!file.open(QIODevice::ReadOnly)) {
            continue;
        }
        for (const QByteArray& baLine : file.readAll().split('\n')) {
            if (!baLine.trimmed().isEmpty()) {
                listRows << QJsonDocument::fromJson(baLine).object();
            }
        }
    }
    return listRows;
}

}  // namespace

// 20261119 ZJH 线程测试类
class TstRunner : public QObject {
    Q_OBJECT

private:
    ToolRegistry m_registry;  // 20261119 ZJH 内置工具 + 测试判定

private Q_SLOTS:
    void initTestCase() { makeRegistry(m_registry); }

    // 20261124 ZJH 张号对应（docs/07 第 4 节）：按到达顺序编号；帧号跳号时跳过的张记漏、后面照样往后排；收满后多的记多；
    // 收尾时没收到的都记漏
    void burstTracker() {
        BurstTracker tracker(5);
        QList<int> listMissed;
        QCOMPARE(tracker.onFrame(101, listMissed), 1);
        QCOMPARE(tracker.onFrame(102, listMissed), 2);
        QCOMPARE(tracker.onFrame(104, listMissed), 4);  // 20261124 ZJH 103 丢了：第 3 张漏，这一帧是第 4 张
        QCOMPARE(listMissed, QList<int>{3});
        QCOMPARE(tracker.onFrame(105, listMissed), 5);
        QVERIFY(tracker.full());
        QCOMPARE(tracker.onFrame(106, listMissed), 0);  // 20261124 ZJH 多了一张
        QCOMPARE(tracker.extra(), 1);
        QCOMPARE(tracker.received(), 4);
        QCOMPARE(tracker.missedNos(), QList<int>{3});
        // 20261124 ZJH 跳号跳过了最后一张：剩下的全记漏，这一帧算多的
        BurstTracker short3(3);
        QCOMPARE(short3.onFrame(1, listMissed), 1);
        QCOMPARE(short3.onFrame(9, listMissed), 0);
        QCOMPARE(listMissed, (QList<int>{2, 3}));
        // 20261124 ZJH 收尾：没收到的都记漏；相机不给帧号（0）时不查跳号
        BurstTracker early(4);
        QCOMPARE(early.onFrame(0, listMissed), 1);
        QCOMPARE(early.onFrame(0, listMissed), 2);
        QCOMPARE(early.finish(), (QList<int>{3, 4}));
        QVERIFY(early.full());
    }

    // 20261124 ZJH 连拍正常一串：逐张检、逐张回调（张号 1..N），连拍结束回整串 OK；开始、结束各调一次取图方
    void burstNormal() {
        int nShotNo = 0;
        auto pDoc = std::make_shared<const Document>(burstDoc(5, 2000, nShotNo));
        BurstSource source;
        StationRunner runner(m_registry, source, pDoc->project.listStations[0].nId);
        runner.setDocument(pDoc, 1);
        BurstSink sink;
        QString strErr;
        QVERIFY2(runner.startBurst(nShotNo, 0, strErr, sink.onFrame()), qPrintable(strErr));
        QVERIFY(runner.burstActive());
        QVERIFY(!runner.startBurst(nShotNo, 0, strErr));  // 20261124 ZJH 上一串没结束
        QVERIFY2(strErr.contains(QStringLiteral("还没结束")), qPrintable(strErr));
        for (quint64 n = 11; n <= 15; ++n) {
            source.push(n);
        }
        QTRY_COMPARE_WITH_TIMEOUT(sink.frames().size(), 5, 3000);
        QVERIFY2(runner.endBurst(nShotNo, strErr, sink.onDone()), qPrintable(strErr));
        QTRY_VERIFY_WITH_TIMEOUT(sink.done(), 3000);
        QCOMPARE(sink.frames(), (QList<QPair<int, int>>{{1, 1}, {2, 1}, {3, 1}, {4, 1}, {5, 1}}));
        const ShotResult& series = *sink.optDone->pResult;
        QVERIFY(series.bBurst);
        QCOMPARE(series.nCode, shot_code::s_nOk);
        QCOMPARE(series.nBurstReceived, 5);
        QCOMPARE(series.listFrames.size(), 5);
        QCOMPARE(sink.optDone->listBurstImages.size(), 5);
        QVERIFY(!sink.optDone->listBurstImages[4].isEmpty());
        QVERIFY(!runner.burstActive());
        QCOMPARE(source.nBegins.load(), 1);
        QCOMPARE(source.nEnds.load(), 1);
        QVERIFY(!runner.endBurst(nShotNo, strErr));  // 20261124 ZJH 没有在收的
    }

    // 20261124 ZJH 漏一张（帧号跳号）：第 3 张记漏（−3），第 4、5 张照样是第 4、5 张；整串 −3，原因说第 3 张
    void burstMissing() {
        int nShotNo = 0;
        auto pDoc = std::make_shared<const Document>(burstDoc(5, 2000, nShotNo));
        BurstSource source;
        StationRunner runner(m_registry, source, pDoc->project.listStations[0].nId);
        runner.setDocument(pDoc, 1);
        QList<QString> listAlarms;
        std::mutex mutexAlarms;
        runner.setAlarmCallback([&](const QString& strText) {
            std::lock_guard<std::mutex> lock(mutexAlarms);
            listAlarms.append(strText);
        });
        BurstSink sink;
        QString strErr;
        QVERIFY(runner.startBurst(nShotNo, 0, strErr, sink.onFrame()));
        for (quint64 n : {1, 2, 4, 5}) {
            source.push(n);
        }
        QTRY_COMPARE_WITH_TIMEOUT(sink.frames().size(), 5, 3000);  // 20261124 ZJH 4 帧 + 记漏的第 3 张
        QVERIFY(runner.endBurst(nShotNo, strErr, sink.onDone()));
        QTRY_VERIFY_WITH_TIMEOUT(sink.done(), 3000);
        QCOMPARE(sink.frames(), (QList<QPair<int, int>>{{1, 1}, {2, 1}, {3, -3}, {4, 1}, {5, 1}}));
        const ShotResult& series = *sink.optDone->pResult;
        QCOMPARE(series.nCode, shot_code::s_nGrabFailed);
        QVERIFY2(series.strReason.startsWith(QStringLiteral("第 3 张")), qPrintable(series.strReason));
        QCOMPARE(series.listFrames[3].nNo, 4);
        QVERIFY(series.listFrames[3].pResult);
        QVERIFY(series.listFrames[4].pResult);  // 20261124 ZJH 帧号 5 是第 5 张
        QVERIFY(sink.optDone->listBurstImages[2].isEmpty());
        std::lock_guard<std::mutex> lock(mutexAlarms);
        QVERIFY(std::any_of(listAlarms.begin(), listAlarms.end(),
                            [](const QString& s) { return s.contains(QStringLiteral("漏了 1 张")); }));
    }

    // 20261124 ZJH 多一张：收满后又来一帧，整串 −3（“多了 1 张”），多的帧留着备查
    void burstExtra() {
        int nShotNo = 0;
        auto pDoc = std::make_shared<const Document>(burstDoc(3, 2000, nShotNo));
        BurstSource source;
        StationRunner runner(m_registry, source, pDoc->project.listStations[0].nId);
        runner.setDocument(pDoc, 1);
        BurstSink sink;
        QString strErr;
        QVERIFY(runner.startBurst(nShotNo, 0, strErr, sink.onFrame()));
        for (quint64 n = 1; n <= 4; ++n) {
            source.push(n);
        }
        QTRY_COMPARE_WITH_TIMEOUT(sink.frames().size(), 3, 3000);
        QTest::qWait(200);  // 20261124 ZJH 让第 4 帧也被收走
        QVERIFY(runner.endBurst(nShotNo, strErr, sink.onDone()));
        QTRY_VERIFY_WITH_TIMEOUT(sink.done(), 3000);
        const ShotResult& series = *sink.optDone->pResult;
        QCOMPARE(series.nCode, shot_code::s_nGrabFailed);
        QCOMPARE(series.nBurstExtra, 1);
        QVERIFY2(series.strReason.contains(QStringLiteral("多了 1 张")), qPrintable(series.strReason));
        QCOMPARE(sink.optDone->listExtraFrames.size(), 1);
        QCOMPARE(sink.optDone->listExtraFrames[0].nSeq, quint64(4));
    }

    // 20261124 ZJH 张间超时：后面的张记漏，自己收尾；之后来的连拍结束当场用收完的结果回。结束得早：没收到的记漏
    void burstTimeoutAndEarlyEnd() {
        int nShotNo = 0;
        auto pDoc = std::make_shared<const Document>(burstDoc(4, 300, nShotNo));
        BurstSource source;
        StationRunner runner(m_registry, source, pDoc->project.listStations[0].nId);
        runner.setDocument(pDoc, 1);
        BurstSink sink;
        QString strErr;
        QVERIFY(runner.startBurst(nShotNo, 0, strErr, sink.onFrame()));
        source.push(1);
        source.push(2);
        QTRY_COMPARE_WITH_TIMEOUT(sink.frames().size(), 4, 3000);  // 20261124 ZJH 300 ms 后第 3、4 张记漏
        QCOMPARE(sink.frames()[2], (QPair<int, int>{3, -3}));
        QVERIFY(runner.endBurst(nShotNo, strErr, sink.onDone()));  // 20261124 ZJH 收满了还在等结束，或已自己收尾
        QTRY_VERIFY_WITH_TIMEOUT(sink.done(), 8000);
        QCOMPARE(sink.optDone->pResult->nCode, shot_code::s_nGrabFailed);
        QVERIFY2(sink.optDone->pResult->listFrames[2].strReason.contains(QStringLiteral("300 ms")),
                 qPrintable(sink.optDone->pResult->listFrames[2].strReason));
        // 20261124 ZJH 结束得早：收了 2 张就结束，第 3、4 张“连拍结束时还没收到”
        BurstSink sink2;
        QVERIFY(runner.startBurst(nShotNo, 0, strErr, sink2.onFrame()));
        source.push(3);
        source.push(4);
        QTRY_COMPARE_WITH_TIMEOUT(sink2.frames().size(), 2, 3000);
        QVERIFY(runner.endBurst(nShotNo, strErr, sink2.onDone()));
        QTRY_VERIFY_WITH_TIMEOUT(sink2.done(), 3000);
        QCOMPARE(sink2.frames().size(), 4);
        QVERIFY2(sink2.optDone->pResult->listFrames[3].strReason.contains(QStringLiteral("连拍结束时")),
                 qPrintable(sink2.optDone->pResult->listFrames[3].strReason));
        // 20261124 ZJH 不是连拍的拍照号、张数超范围：开始不了
        auto pSingle = std::make_shared<Document>(*pDoc);
        pSingle->project.listStations[0].listShots[0].acquire.strMode = QStringLiteral("single");
        runner.setDocument(pSingle, 1);
        QVERIFY(!runner.startBurst(nShotNo, 0, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("不是连拍")), qPrintable(strErr));
        runner.setDocument(pDoc, 1);
        QVERIFY(!runner.startBurst(nShotNo, 101, strErr));
        QVERIFY(!runner.startBurst(99, 0, strErr));
    }

    // 20261129 ZJH 连拍中相机掉线：取图方说收不下去了，运行器马上收尾（没收到的记漏、原因写掉线），
    // 不空转到张间超时（这里张间超时 10 秒）
    void burstCameraLost() {
        int nShotNo = 0;
        auto pDoc = std::make_shared<const Document>(burstDoc(5, 10000, nShotNo));
        BurstSource source;
        StationRunner runner(m_registry, source, pDoc->project.listStations[0].nId);
        runner.setDocument(pDoc, 1);
        BurstSink sink;
        QString strErr;
        QVERIFY(runner.startBurst(nShotNo, 0, strErr, sink.onFrame()));
        source.push(1);
        source.push(2);
        QTRY_COMPARE_WITH_TIMEOUT(sink.frames().size(), 2, 3000);
        QElapsedTimer timer;
        timer.start();
        source.bBroken = true;
        QTRY_COMPARE_WITH_TIMEOUT(sink.frames().size(), 5, 3000);
        QVERIFY(timer.elapsed() < 3000);
        QVERIFY(runner.endBurst(nShotNo, strErr, sink.onDone()));
        QTRY_VERIFY_WITH_TIMEOUT(sink.done(), 3000);
        const ShotResult& series = *sink.optDone->pResult;
        QCOMPARE(series.nCode, shot_code::s_nGrabFailed);
        QCOMPARE(sink.frames()[2], (QPair<int, int>{3, -3}));
        QVERIFY2(series.listFrames[2].strReason.contains(QStringLiteral("掉线")),
                 qPrintable(series.listFrames[2].strReason));
        QVERIFY2(source.nNextCalls.load() < 50, qPrintable(QString::number(source.nNextCalls.load())));  // 没空转
    }

    // 20261119 ZJH 200 拍：序号 1..200 连续，记录行数相同
    void sequenceAndRecords() {
        QTemporaryDir tmp;
        int nShotNo = 0;
        TestSource source;
        StationRunner runner(m_registry, source, 1, {});
        runner.setDocument(std::make_shared<const Document>(docWithDelay(0, nShotNo)), 1);
        RecordWriter writer(tmp.path());
        runner.setOutputCallback([&](const ShotOutput& out) { writer.add(*out.pResult); });
        QString strErr;
        // 20261119 ZJH 每 50 拍等一次空闲，不超过排队上限
        for (int i = 1; i <= 200; ++i) {
            QVERIFY2(runner.trigger(nShotNo, strErr), qPrintable(strErr));
            if (i % 50 == 0) {
                QVERIFY(runner.waitIdle(10000));
            }
        }
        QVERIFY(runner.waitIdle(20000));
        QCOMPARE(runner.shotsDone(), quint64(200));
        QVERIFY(writer.flush(5000));
        const QList<QJsonObject> listRows = readJsonl(tmp.path());
        QCOMPARE(listRows.size(), 200);
        for (int i = 0; i < 200; ++i) {
            QCOMPARE(listRows[i]["seq"].toInt(), i + 1);  // 20261119 ZJH 序号连续
        }
    }

    // 20261126 ZJH 预热（待确认 320）：排进工位的工作线程做（不在调用线程）、做完回调成功；工具说不行时回失败、
    // 原因带工位、拍照位、工具名；预热不算拍数，排在它前面的拍照先做完
    void warmUpInWorker() {
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        appendTool(doc, nShot, "twarm", "深度学习1");
        const int nShotNo = findShot(doc.project, nShot)->nNo;
        TestSource source;
        StationRunner runner(m_registry, source, doc.project.listStations[0].nId, {});
        runner.setDocument(std::make_shared<const Document>(doc), 1);
        QString strErr;
        QVERIFY(runner.trigger(nShotNo, strErr));
        std::atomic<int> nResult{-1};
        QString strWarmErr;
        std::mutex mutexErr;
        const int nBefore = TestWarmTool::s_nWarms;
        QVERIFY(runner.warmUp(
            std::make_shared<const Document>(doc), 1,
            [&](bool bOk, const QString& strWhy) {
                std::lock_guard<std::mutex> lock(mutexErr);
                strWarmErr = strWhy;
                nResult = bOk ? 1 : 0;
            },
            strErr));
        QTRY_VERIFY_WITH_TIMEOUT(nResult >= 0, 5000);
        QCOMPARE(nResult.load(), 1);
        QCOMPARE(TestWarmTool::s_nWarms.load(), nBefore + 1);
        QVERIFY(TestWarmTool::s_idThread.load() != std::this_thread::get_id());
        QVERIFY(runner.waitIdle(5000));
        QCOMPARE(runner.shotsDone(), quint64(1));  // 20261126 ZJH 预热不算一拍
        // 20261126 ZJH 工具说不行：回失败，说清是哪个工具
        Document docBad = doc;
        const ToolEntry& warmTool = findShot(docBad.project, nShot)->listTools.last();
        QVERIFY(setToolParams(docBad, 1, warmTool.nId, JsonNode::object({{"fail", JsonNode::boolean(true)}}), strErr));
        nResult = -1;
        QVERIFY(runner.warmUp(
            std::make_shared<const Document>(docBad), 1,
            [&](bool bOk, const QString& strWhy) {
                std::lock_guard<std::mutex> lock(mutexErr);
                strWarmErr = strWhy;
                nResult = bOk ? 1 : 0;
            },
            strErr));
        QTRY_VERIFY_WITH_TIMEOUT(nResult >= 0, 5000);
        QCOMPARE(nResult.load(), 0);
        std::lock_guard<std::mutex> lock(mutexErr);
        QVERIFY2(
            strWarmErr.contains(QStringLiteral("「深度学习1」")) && strWarmErr.contains(QStringLiteral("模型包坏了")),
            qPrintable(strWarmErr));
    }

    // 20261125 ZJH 触发带的腔体号、序列号记进这一拍的结果（docs/11 Q19）
    void tagCarried() {
        int nShotNo = 0;
        TestSource source;
        StationRunner runner(m_registry, source, 1, {});
        runner.setDocument(std::make_shared<const Document>(docWithDelay(0, nShotNo)), 1);
        std::mutex mutexOut;
        QList<std::shared_ptr<const ShotResult>> listResults;
        runner.setOutputCallback([&](const ShotOutput& out) {
            std::lock_guard<std::mutex> lock(mutexOut);
            listResults.append(out.pResult);
        });
        QString strErr;
        QVERIFY2(runner.trigger(nShotNo, strErr, {}, ShotTag{3, QStringLiteral("SN001")}), qPrintable(strErr));
        QVERIFY2(runner.trigger(nShotNo, strErr), qPrintable(strErr));
        QVERIFY(runner.waitIdle(10000));
        QCOMPARE(listResults.size(), 2);
        QCOMPARE(listResults[0]->nCavity, 3);
        QCOMPARE(listResults[0]->strSerial, QStringLiteral("SN001"));
        QCOMPARE(listResults[1]->nCavity, 0);
        QVERIFY(listResults[1]->strSerial.isEmpty());
    }

    // 20261119 ZJH 显示慢 10 倍：检测照常，显示来不及的被覆盖
    void slowDisplayDoesNotSlowInspection() {
        int nShotNo = 0;
        TestSource source;
        StationRunner runner(m_registry, source, 1, {});
        runner.setDocument(std::make_shared<const Document>(docWithDelay(10, nShotNo)),
                           1);  // 20261119 ZJH 每拍约 10 ms
        std::atomic<bool> bStop{false};
        std::atomic<int> nShown{0};
        // 20261119 ZJH 显示线程：每显示一份要 100 ms（比检测慢 10 倍）
        std::thread threadDisplay([&] {
            while (!bStop) {
                if (runner.display().take(20)) {
                    ++nShown;
                    QThread::msleep(100);
                }
            }
        });
        QString strErr;
        QElapsedTimer timer;
        timer.start();
        for (int i = 0; i < 40; ++i) {
            QVERIFY(runner.trigger(nShotNo, strErr));
        }
        QVERIFY(runner.waitIdle(20000));
        const qint64 nElapsed = timer.elapsed();
        bStop = true;
        threadDisplay.join();
        // 20261119 ZJH 40 拍 × 10 ms ≈ 400 ms；显示要是拖住检测就得 4 秒以上
        QVERIFY2(nElapsed < 1500, qPrintable(QString::number(nElapsed)));
        QVERIFY(nShown < 40);                              // 20261119 ZJH 显示只看到一部分
        QVERIFY(runner.display().overwrittenCount() > 0);  // 20261119 ZJH 来不及的被覆盖
    }

    // 20261119 ZJH 记录队列溢出：只丢最旧，计数正确，报警一次
    void recordOverflow() {
        QTemporaryDir tmp;
        RecordWriter writer(tmp.path(), 5);  // 20261119 ZJH 队列只能放 5 行
        writer.setWriteDelayForTest(30);     // 20261119 ZJH 每行写 30 ms，模拟磁盘慢
        int nAlarms = 0;
        writer.setAlarmCallback([&](const QString&) { ++nAlarms; });
        for (int i = 1; i <= 50; ++i) {
            ShotResult result;
            result.nSeq = i;
            writer.add(result);
        }
        QVERIFY(writer.flush(10000));
        QCOMPARE(writer.written() + writer.dropped(), quint64(50));  // 20261119 ZJH 每一行要么写了要么丢了
        QVERIFY(writer.dropped() > 0);
        QCOMPARE(nAlarms, 1);  // 20261119 ZJH 只报一次
        const QList<QJsonObject> listRows = readJsonl(tmp.path());
        QCOMPARE(quint64(listRows.size()), writer.written());
        QCOMPARE(listRows.last()["seq"].toInt(), 50);  // 20261119 ZJH 最新的留下了
        for (int i = 1; i < listRows.size(); ++i) {
            QVERIFY(listRows[i]["seq"].toInt() > listRows[i - 1]["seq"].toInt());  // 20261119 ZJH 顺序不乱
        }
    }

    // 20261119 ZJH 取图失败：这一拍 −3、NG、报警；下一拍恢复后照常
    void grabFailure() {
        int nShotNo = 0;
        TestSource source;
        StationRunner runner(m_registry, source, 1, {});
        runner.setDocument(std::make_shared<const Document>(docWithDelay(0, nShotNo)), 1);
        QStringList listAlarms;
        std::mutex mutex;
        runner.setAlarmCallback([&](const QString& s) {
            std::lock_guard<std::mutex> lock(mutex);
            listAlarms << s;
        });
        QList<std::shared_ptr<const ShotResult>> listResults;
        runner.setOutputCallback([&](const ShotOutput& out) {
            std::lock_guard<std::mutex> lock(mutex);
            listResults << out.pResult;
        });
        QString strErr;
        source.bFail = true;
        QVERIFY(runner.trigger(nShotNo, strErr));
        QVERIFY(runner.waitIdle(5000));
        source.bFail = false;
        QVERIFY(runner.trigger(nShotNo, strErr));
        QVERIFY(runner.waitIdle(5000));
        QCOMPARE(listResults.size(), 2);
        QCOMPARE(listResults[0]->nCode, shot_code::s_nGrabFailed);
        QCOMPARE(listResults[0]->eVerdict, Verdict::Ng);  // 20261119 ZJH 失败不能报成成功
        QVERIFY(listResults[0]->strReason.contains(QStringLiteral("相机掉线")));
        QCOMPARE(listAlarms.size(), 1);
        QCOMPARE(listResults[1]->nSeq, quint64(2));
        QVERIFY(listResults[1]->listPieces[0].listTools[1].result.ok());
    }

    // 20261123 ZJH 取图超时按拍照位用的相机设（docs/05 第 6 节 grabTimeoutMs）；运行设置里给了就按运行设置
    void grabTimeoutPerCamera() {
        int nShotNo = 0;
        Document doc = docWithDelay(0, nShotNo);
        QVERIFY(!findShotByNo(doc.project, 1, nShotNo)->acquire.listCameraIds.isEmpty());
        doc.project.listCameras[0].nGrabTimeoutMs = 2500;
        TestSource source;
        QString strErr;
        {
            StationRunner runner(m_registry, source, 1, {});
            runner.setDocument(std::make_shared<const Document>(doc), 1);
            QVERIFY(runner.trigger(nShotNo, strErr));
            QVERIFY(runner.waitIdle(5000));
            QCOMPARE(source.nLastTimeoutMs.load(), 2500);
        }
        RunnerOptions options;
        options.nGrabTimeoutMs = 400;
        StationRunner runner(m_registry, source, 1, options);
        runner.setDocument(std::make_shared<const Document>(doc), 1);
        QVERIFY(runner.trigger(nShotNo, strErr));
        QVERIFY(runner.waitIdle(5000));
        QCOMPARE(source.nLastTimeoutMs.load(), 400);
    }

    // 20261127 ZJH 一次触发几个拍照位一起拍（docs/11 第 11 节，用户 2026-11-27 定）：3 个拍照位各用一台相机、各有一个
    // 要 150 ms 的工具。一起触发：三台相机一次取齐（一次 grabSegments，带齐三台），三个拍照位同时算（总用时远小于
    // 3 × 150），做完按给的拍照号顺序交回三个结果，每个结果是自己那台相机的图，序号连续，腔体号、序列号三个都带上
    void groupTrigger() {
        QList<int> listShotNos, listCameraIds;
        GroupSource source;
        StationRunner runner(m_registry, source, 1, {});
        runner.setDocument(std::make_shared<const Document>(groupDoc(3, 150, listShotNos, listCameraIds)), 1);
        std::mutex mutexOut;
        QList<std::shared_ptr<const ShotResult>> listOutputs;  // 20261127 ZJH 每拍结束回调收到的
        runner.setOutputCallback([&](const ShotOutput& out) {
            std::lock_guard<std::mutex> lock(mutexOut);
            listOutputs.append(out.pResult);
        });
        QList<ShotOutput> listDone;  // 20261127 ZJH 一起拍做完交回的
        std::atomic<int> nDoneCalls{0};
        QString strErr;
        QElapsedTimer timer;
        timer.start();
        QVERIFY2(runner.triggerGroup(
                     listShotNos, strErr,
                     [&](const QList<ShotOutput>* pOutputs) {
                         listDone = pOutputs ? *pOutputs : QList<ShotOutput>{};
                         ++nDoneCalls;
                     },
                     ShotTag{7, QStringLiteral("SN9")}),
                 qPrintable(strErr));
        QVERIFY(runner.waitIdle(10000));
        const qint64 nMs = timer.elapsed();
        QCOMPARE(nDoneCalls.load(), 1);
        QCOMPARE(listDone.size(), 3);
        QCOMPARE(listOutputs.size(), 3);
        // 20261127 ZJH 评审改：机器忙时线程起得慢，界限放到 430（一个个算是 450，同时算正常 150 ~ 200）
        QVERIFY2(nMs < 430, qPrintable(QStringLiteral("三个拍照位一起算用了 %1 ms，没比一个个算（450）快").arg(nMs)));
        // 20261127 ZJH 相机是一次取齐的：只调了一次，三台都在、顺序和拍照号一样
        QCOMPARE(source.listCalls.size(), 1);
        QCOMPARE(source.listCalls[0], listCameraIds);
        for (int i = 0; i < 3; ++i) {
            const ShotOutput& out = listDone[i];
            QVERIFY(out.pResult);
            QCOMPARE(out.pResult->nShotNo, listShotNos[i]);
            QCOMPARE(out.pResult->nSeq, quint64(i + 1));
            QCOMPARE(out.pResult->nCavity, 7);
            QCOMPARE(out.pResult->strSerial, QStringLiteral("SN9"));
            QCOMPARE(out.images.size(), 1);
            QCOMPARE(out.images[0].nCameraId, listCameraIds[i]);
            QVERIFY2(out.pResult->nCode >= 0, qPrintable(out.pResult->strReason));
            QVERIFY2(out.pResult->dMsInspect >= 140, qPrintable(QString::number(out.pResult->dMsInspect)));
        }
        // 20261127 ZJH 只选其中两个（用户：现场会选拍哪几个位置），顺序照给的；接着单独触发一拍，序号接着往下排
        QVERIFY2(runner.triggerGroup(
                     {listShotNos[2], listShotNos[0]}, strErr,
                     [&](const QList<ShotOutput>* pOutputs) { listDone = pOutputs ? *pOutputs : QList<ShotOutput>{}; }),
                 qPrintable(strErr));
        QVERIFY2(runner.trigger(listShotNos[1], strErr), qPrintable(strErr));
        QVERIFY(runner.waitIdle(10000));
        QCOMPARE(listDone.size(), 2);
        QCOMPARE(listDone[0].pResult->nShotNo, listShotNos[2]);
        QCOMPARE(listDone[1].pResult->nShotNo, listShotNos[0]);
        QCOMPARE(source.listCalls.last(), (QList<int>{listCameraIds[2], listCameraIds[0]}));
        QCOMPARE(listOutputs.size(), 6);
        QCOMPARE(listOutputs.last()->nSeq, quint64(6));
        QCOMPARE(listOutputs.last()->nShotNo, listShotNos[1]);
    }

    // 20261128 ZJH 一起拍时每个拍照位那条线程开头调一次“预留并行线程”的钩子（docs/11 第 12 节），给的条数是核数平分：
    // 3 个拍照位一起拍调 3 次、每次核数 / 3（至少 1）；单独触发不调
    void groupThreadShare() {
        ToolRegistry registry;
        makeRegistry(registry);
        std::mutex mutexShare;
        QList<int> listShares;  // 20261128 ZJH 每次调钩子给的条数
        registry.setThreadShareHook([&](int nThreads) {
            std::lock_guard<std::mutex> lock(mutexShare);
            listShares.append(nThreads);
        });
        QList<int> listShotNos, listCameraIds;
        GroupSource source;
        StationRunner runner(registry, source, 1, {});
        runner.setDocument(std::make_shared<const Document>(groupDoc(3, 0, listShotNos, listCameraIds)), 1);
        QString strErr;
        QVERIFY2(runner.trigger(listShotNos[0], strErr), qPrintable(strErr));
        QVERIFY(runner.waitIdle(10000));
        QVERIFY(listShares.isEmpty());
        QVERIFY2(runner.triggerGroup(listShotNos, strErr), qPrintable(strErr));
        QVERIFY(runner.waitIdle(10000));
        const int nWant = std::max(1, static_cast<int>(std::thread::hardware_concurrency()) / 3);
        QCOMPARE(listShares, (QList<int>{nWant, nWant, nWant}));
    }

    // 20261127 ZJH 一起拍时有一台相机没取到：这几个拍照位都回 −3（不能有的报成功），原因说是哪台，报警一次
    void groupGrabFailure() {
        QList<int> listShotNos, listCameraIds;
        GroupSource source;
        source.nFailCamera = 0;
        StationRunner runner(m_registry, source, 1, {});
        runner.setDocument(std::make_shared<const Document>(groupDoc(3, 0, listShotNos, listCameraIds)), 1);
        source.nFailCamera = listCameraIds[1];
        std::atomic<int> nAlarms{0};
        runner.setAlarmCallback([&](const QString&) { ++nAlarms; });
        QList<ShotOutput> listDone;
        QString strErr;
        QVERIFY2(runner.triggerGroup(
                     listShotNos, strErr,
                     [&](const QList<ShotOutput>* pOutputs) { listDone = pOutputs ? *pOutputs : QList<ShotOutput>{}; }),
                 qPrintable(strErr));
        QVERIFY(runner.waitIdle(10000));
        QCOMPARE(listDone.size(), 3);
        for (const ShotOutput& out : listDone) {
            QCOMPARE(out.pResult->nCode, shot_code::s_nGrabFailed);
            QVERIFY(!out.pResult->bOk);
            QVERIFY2(out.pResult->strReason.contains(QStringLiteral("掉线")), qPrintable(out.pResult->strReason));
        }
        QCOMPARE(nAlarms.load(), 1);
        // 20261127 ZJH 评审改：取回的图不是这个拍照位那台相机拍的（图上记着相机号）：也当取图失败，不拿错的图去检
        source.nFailCamera = 0;
        source.nWrongCamera = listCameraIds[2];
        QVERIFY2(runner.triggerGroup(
                     listShotNos, strErr,
                     [&](const QList<ShotOutput>* pOutputs) { listDone = pOutputs ? *pOutputs : QList<ShotOutput>{}; }),
                 qPrintable(strErr));
        QVERIFY(runner.waitIdle(10000));
        QCOMPARE(listDone.size(), 3);
        for (const ShotOutput& out : listDone) {
            QCOMPARE(out.pResult->nCode, shot_code::s_nGrabFailed);
            QVERIFY2(out.pResult->strReason.contains(QStringLiteral("取回的是相机")),
                     qPrintable(out.pResult->strReason));
            QVERIFY(out.images.isEmpty());
        }
    }

    // 20261127 ZJH 不能一起拍的要明确回失败、说原因：没选、选重了、拍照号不存在、两个拍照位用同一台相机、
    // 一个拍照位用两台相机、连拍的拍照位、一图多件的拍照位。运行器还没做就停了：等结果的一方收到空（PLC 要回失败）
    void groupBadTriggers() {
        QList<int> listShotNos, listCameraIds;
        Document doc = groupDoc(3, 0, listShotNos, listCameraIds);
        QString strErr;
        // 20261127 ZJH 第 4 个拍照位和第 1 个用同一台相机；第 5 个用两台；第 6 个连拍；第 7 个一图多件
        const int nStation = doc.project.listStations[0].nId;
        const int nShared = addShot(doc, nStation, QStringLiteral("同相机"), strErr);
        QVERIFY(setShotCameras(doc, nShared, {listCameraIds[0]}, strErr));
        const int nTwoCams = addShot(doc, nStation, QStringLiteral("两台"), strErr);
        QVERIFY(setShotCameras(doc, nTwoCams, {listCameraIds[1], listCameraIds[2]}, strErr));
        const int nBurst = addShot(doc, nStation, QStringLiteral("连拍"), strErr);
        QVERIFY(setShotCameras(doc, nBurst, {listCameraIds[2]}, strErr));
        findShot(doc.project, nBurst)->acquire.strMode = QStringLiteral("burst");
        const int nMulti = addShot(doc, nStation, QStringLiteral("多件"), strErr);
        QVERIFY(setShotCameras(doc, nMulti, {listCameraIds[2]}, strErr));
        findShot(doc.project, nMulti)->strPieces = QStringLiteral("multi");
        const auto noOf = [&](int nShotId) { return findShot(doc.project, nShotId)->nNo; };
        GroupSource source;
        {
            StationRunner runner(m_registry, source, 1, {});
            // 20261127 ZJH 还没有方案
            QVERIFY(!runner.triggerGroup(listShotNos, strErr));
            runner.setDocument(std::make_shared<const Document>(doc), 1);
            const QList<std::pair<QList<int>, QString>> listBad{
                {{}, QStringLiteral("没选")},
                {{listShotNos[0], listShotNos[0]}, QStringLiteral("选了两次")},
                {{listShotNos[0], 99}, QStringLiteral("没有拍照号 99")},
                {{listShotNos[0], noOf(nShared)}, QStringLiteral("同一台相机")},
                {{listShotNos[0], noOf(nTwoCams)}, QStringLiteral("只能用一台相机")},
                {{listShotNos[0], noOf(nBurst)}, QStringLiteral("连拍")},
                {{listShotNos[0], noOf(nMulti)}, QStringLiteral("一图多件")},
            };
            for (const auto& [listNos, strWant] : listBad) {
                strErr.clear();
                QVERIFY2(!runner.triggerGroup(listNos, strErr), qPrintable(strWant));
                QVERIFY2(strErr.contains(strWant),
                         qPrintable(QStringLiteral("要说“%1”，说的是：%2").arg(strWant, strErr)));
                // 20261127 ZJH 不用运行器也能先问（PLC 指令先问一遍）
                QString strAsk;
                QVERIFY(!shotsCanGroup(doc.project, nStation, listNos, strAsk));
                QCOMPARE(strAsk, strErr);
            }
            QCOMPARE(source.listCalls.size(), 0);  // 20261127 ZJH 一张图都没去取
            // 20261127 ZJH 只选一个也行（等于单独触发这一个）
            QVERIFY2(runner.triggerGroup({listShotNos[1]}, strErr), qPrintable(strErr));
            QVERIFY(runner.waitIdle(10000));
        }
        // 20261127 ZJH 排着没做运行器就停了：等结果的一方收到空
        std::atomic<int> nNull{0}, nCalls{0};
        {
            QList<int> listSlowNos, listSlowCams;
            StationRunner runner(m_registry, source, 1, {});
            runner.setDocument(std::make_shared<const Document>(groupDoc(2, 800, listSlowNos, listSlowCams)), 1);
            for (int i = 0; i < 3; ++i) {
                QVERIFY2(runner.triggerGroup(listSlowNos, strErr,
                                             [&](const QList<ShotOutput>* pOutputs) {
                                                 ++nCalls;
                                                 nNull += pOutputs ? 0 : 1;
                                             }),
                         qPrintable(strErr));
            }
            QThread::msleep(50);  // 20261127 ZJH 第一次已经在做，后两次还排着
        }
        QCOMPARE(nCalls.load(), 3);
        QVERIFY2(nNull.load() >= 1, qPrintable(QString::number(nNull.load())));
    }

    // 20261128 ZJH 空着才算空：排着的、正在做的都不算（软件自己触发靠它等上一轮做完）
    void idleWhileWorking() {
        int nShotNo = 0;
        TestSource source;
        StationRunner runner(m_registry, source, 1, {});
        runner.setDocument(std::make_shared<const Document>(docWithDelay(150, nShotNo)), 1);
        QVERIFY(runner.idle());
        QString strErr;
        QVERIFY2(runner.trigger(nShotNo, strErr), qPrintable(strErr));
        QVERIFY(!runner.idle());  // 20261128 ZJH 刚排上
        QThread::msleep(60);
        QVERIFY(!runner.idle());  // 20261128 ZJH 正在做（150 ms）
        QVERIFY(runner.waitIdle(5000));
        QVERIFY(runner.idle());
        QCOMPARE(runner.shotsDone(), quint64(1));
    }

    // 20261119 ZJH 触发太快排满：新触发当场回失败，不悄悄丢；报警一次
    void triggerQueueFull() {
        int nShotNo = 0;
        TestSource source;
        RunnerOptions options;
        options.nTriggerQueue = 3;
        StationRunner runner(m_registry, source, 1, options);
        runner.setDocument(std::make_shared<const Document>(docWithDelay(50, nShotNo)), 1);
        int nAlarms = 0;
        runner.setAlarmCallback([&](const QString&) { ++nAlarms; });
        QString strErr;
        int nAccepted = 0;
        for (int i = 0; i < 10; ++i) {
            if (runner.trigger(nShotNo, strErr)) {
                ++nAccepted;
            }
        }
        QVERIFY(nAccepted >= 3 && nAccepted <= 4);  // 20261119 ZJH 排队 3 拍（工作线程可能已取走 1 拍）
        QVERIFY2(strErr.contains(QStringLiteral("跟不上")), qPrintable(strErr));
        QCOMPARE(nAlarms, 1);
        QVERIFY(runner.waitIdle(5000));
        QCOMPARE(runner.shotsDone(), quint64(nAccepted));  // 20261119 ZJH 收下的都做了
    }

    // 20261119 ZJH 不认识的拍照号、没有方案：触发明确失败
    void badTriggers() {
        TestSource source;
        StationRunner runner(m_registry, source, 1, {});
        QString strErr;
        QVERIFY(!runner.trigger(1, strErr));  // 20261119 ZJH 还没有方案
        int nShotNo = 0;
        runner.setDocument(std::make_shared<const Document>(docWithDelay(0, nShotNo)), 1);
        QVERIFY(!runner.trigger(99, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("没有拍照号 99")), qPrintable(strErr));
    }

    // 20261119 ZJH 夜间用例：连续 10 万拍，序号连续，内存不涨（首尾差 < 5%）
    void nightly100k() {
        if (!qEnvironmentVariableIsSet("GW_NIGHTLY")) {
            QSKIP("夜间用例：设 GW_NIGHTLY=1 才跑");
        }
        QTemporaryDir tmp;
        int nShotNo = 0;
        TestSource source;
        StationRunner runner(m_registry, source, 1, {});
        runner.setDocument(std::make_shared<const Document>(docWithDelay(0, nShotNo)), 1);
        RecordWriter writer(tmp.path(), 10000);
        runner.setOutputCallback([&](const ShotOutput& out) { writer.add(*out.pResult); });
        QString strErr;
        qint64 nMemFirst = 0;
        for (int i = 1; i <= 100000; ++i) {
            QVERIFY(runner.trigger(nShotNo, strErr));
            // 20261119 ZJH 每 100 拍等一次，避免触发队列溢出
            if (i % 100 == 0) {
                QVERIFY(runner.waitIdle(60000));
            }
            if (i == 1000) {
                QVERIFY(writer.flush(60000));
                nMemFirst = processPrivateBytes();
            }
        }
        QVERIFY(runner.waitIdle(60000));
        QVERIFY(writer.flush(60000));
        const qint64 nMemLast = processPrivateBytes();
        QCOMPARE(runner.shotsDone(), quint64(100000));
        QCOMPARE(writer.written(), quint64(100000));
        QVERIFY2(nMemLast < nMemFirst * 1.05, qPrintable(QStringLiteral("首 %1 尾 %2").arg(nMemFirst).arg(nMemLast)));
    }
};

QTEST_GUILESS_MAIN(TstRunner)
#include "tst_runner.moc"
