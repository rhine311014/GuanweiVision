// 20261119 ZJH 线程用例（docs/04 P0“线程”）：显示慢 10 倍时检测节拍不受影响；记录队列溢出只丢最旧且计数正确；
// 连续跑 10 万拍无泄漏（夜间用例，设环境变量 GW_NIGHTLY=1 才跑）。另测序号连续、取图失败、不认识的拍照号
#include <QtTest>
#include <atomic>

#include "TestTools.h"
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

// 20261119 ZJH 一个拍照位，带一个指定耗时的假工具
Document docWithDelay(int nDelayMs, int& nShotNo) {
    int nShot = 0, nSource = 0;
    Document doc = oneShotDoc(nShot, nSource);
    appendTool(doc, nShot, "fake", "测量",
               JsonNode::object({{"delayMs", JsonNode::number(nDelayMs)}, {"value", JsonNode::number(1)}}));
    nShotNo = findShot(doc.project, nShot)->nNo;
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
