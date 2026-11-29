// 20261126 ZJH 上位机接口的结果队列和缓冲区小工具：满了丢最旧、缓冲区不够不取走、等待有上限、字符串和图的拷贝
#include <QtTest>
#include <atomic>
#include <string>
#include <thread>
#include <vector>

#include "HostUtil.h"
#include "ResultQueue.h"

using gw::host::ResultQueue;

class TstHostQueue : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261126 ZJH 满了丢最旧的并计数；按先后取
    void dropOldest() {
        ResultQueue<int> queue(3);
        for (int i = 1; i <= 5; ++i) {
            queue.push(i);
        }
        QCOMPARE(queue.size(), std::size_t(3));
        QCOMPARE(queue.droppedCount(), 2ULL);
        std::optional<int> opt;
        QVERIFY(queue.take(0, {}, opt) == ResultQueue<int>::Take::Taken);
        QCOMPARE(*opt, 3);
        queue.setCapacity(1);  // 20261126 ZJH 改短：丢最旧
        QCOMPARE(queue.size(), std::size_t(1));
        QCOMPARE(queue.droppedCount(), 3ULL);
        QVERIFY(queue.take(0, {}, opt) == ResultQueue<int>::Take::Taken);
        QCOMPARE(*opt, 5);
    }

    // 20261126 ZJH 调用方不收（缓冲区不够）：留在队列里，下次还是它
    void rejectKeeps() {
        ResultQueue<std::string> queue;
        queue.push("abc");
        std::optional<std::string> opt;
        QVERIFY(
            queue.take(0, [](const std::string&) { return false; }, opt) == ResultQueue<std::string>::Take::Rejected);
        QVERIFY(!opt);
        QCOMPARE(queue.size(), std::size_t(1));
        QVERIFY(queue.take(0, [](const std::string&) { return true; }, opt) == ResultQueue<std::string>::Take::Taken);
        QCOMPARE(*opt, std::string("abc"));
    }

    // 20261126 ZJH 空队列等到超时回 Empty；别的线程放进来能马上取到
    void waitAndWake() {
        ResultQueue<int> queue;
        std::optional<int> opt;
        QElapsedTimer timer;
        timer.start();
        QVERIFY(queue.take(100, {}, opt) == ResultQueue<int>::Take::Empty);
        QVERIFY(timer.elapsed() >= 90);
        std::thread producer([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            queue.push(7);
        });
        timer.restart();
        QVERIFY(queue.take(5000, {}, opt) == ResultQueue<int>::Take::Taken);
        QVERIFY(timer.elapsed() < 4000);
        QCOMPARE(*opt, 7);
        producer.join();
        // 20261126 ZJH 叫醒：不等到超时
        std::thread waker([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            queue.wakeAll();
        });
        timer.restart();
        QVERIFY(queue.take(5000, {}, opt) == ResultQueue<int>::Take::Empty);
        QVERIFY(timer.elapsed() < 4000);
        waker.join();
    }

    // 20261126 ZJH 多线程放：总数 = 留下的 + 丢掉的
    void concurrentPush() {
        ResultQueue<int> queue(8);
        std::vector<std::thread> listThreads;
        for (int t = 0; t < 4; ++t) {
            listThreads.emplace_back([&queue] {
                for (int i = 0; i < 1000; ++i) {
                    queue.push(i);
                }
            });
        }
        for (std::thread& th : listThreads) {
            th.join();
        }
        QCOMPARE(static_cast<unsigned long long>(queue.size()) + queue.droppedCount(), 4000ULL);
    }

    // 20261126 ZJH 字符串拷贝：先问大小、不够不写、够了带结尾 0；参数不对明确失败
    void copyText() {
        int nNeed = 0;
        QCOMPARE(gw::host::copyText("观微", nullptr, 0, &nNeed), GW_HOST_ERR_BUFFER);
        QCOMPARE(nNeed, 7);  // 20261126 ZJH 两个汉字 6 字节 + 结尾 0
        char szBuf[8] = {'x', 'x', 'x', 'x', 'x', 'x', 'x', 'x'};
        QCOMPARE(gw::host::copyText("观微", szBuf, 6, &nNeed), GW_HOST_ERR_BUFFER);
        QCOMPARE(szBuf[0], 'x');  // 20261126 ZJH 不够时什么都不写
        QCOMPARE(gw::host::copyText("观微", szBuf, 8, &nNeed), GW_HOST_OK);
        QCOMPARE(QString::fromUtf8(szBuf), QStringLiteral("观微"));
        QCOMPARE(gw::host::copyText("a", nullptr, 4, &nNeed), GW_HOST_ERR_PARAM);
        QCOMPARE(gw::host::copyText("a", szBuf, -1, &nNeed), GW_HOST_ERR_PARAM);
        QCOMPARE(gw::host::copyText("", szBuf, 1, nullptr), GW_HOST_OK);
        QCOMPARE(szBuf[0], '\0');
    }

    // 20261126 ZJH 按行拷（源有行填充）、RGB 平面拼交错；等待时间收进 0 ~ 60000
    void packAndClamp() {
        const unsigned char aSrc[] = {1, 2, 3, 0, 4, 5, 6, 0};  // 20261126 ZJH 宽 3、行跨度 4
        unsigned char aDst[6] = {};
        gw::host::packRows(aSrc, 4, 3, 2, aDst);
        const unsigned char aWant[] = {1, 2, 3, 4, 5, 6};
        QVERIFY(std::memcmp(aDst, aWant, 6) == 0);
        const unsigned char aR[] = {10, 11, 0, 12, 13, 0};
        const unsigned char aG[] = {20, 21, 22, 23};
        const unsigned char aB[] = {30, 31, 32, 33};
        unsigned char aRgb[12] = {};
        gw::host::packPlanarRgb(aR, 3, aG, 2, aB, 2, 2, 2, aRgb);
        const unsigned char aRgbWant[] = {10, 20, 30, 11, 21, 31, 12, 22, 32, 13, 23, 33};
        QVERIFY(std::memcmp(aRgb, aRgbWant, 12) == 0);
        QCOMPARE(gw::host::clampWaitMs(-5), 0);
        QCOMPARE(gw::host::clampWaitMs(500), 500);
        QCOMPARE(gw::host::clampWaitMs(999999), 60000);
    }

    // 20261129 ZJH 关掉：所有正在等的都马上回“关了”（不是只叫醒一个），之后再取也是“关了”，不再等
    void closeWakesEveryWaiter() {
        ResultQueue<int> queue(4);
        std::atomic<int> nClosed{0};
        std::vector<std::thread> listWaiters;
        for (int i = 0; i < 3; ++i) {
            listWaiters.emplace_back([&] {
                std::optional<int> opt;
                if (queue.take(20000, {}, opt) == ResultQueue<int>::Take::Closed) {
                    ++nClosed;
                }
            });
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        QElapsedTimer timer;
        timer.start();
        queue.close();
        for (std::thread& th : listWaiters) {
            th.join();
        }
        QVERIFY(timer.elapsed() < 5000);
        QCOMPARE(nClosed.load(), 3);
        queue.push(1);  // 20261129 ZJH 关了以后检测线程还可能放（停线时的“没做”），不取
        std::optional<int> opt;
        QVERIFY(queue.take(5000, {}, opt) == ResultQueue<int>::Take::Closed);
        QVERIFY(timer.elapsed() < 5000);
    }
};

QTEST_GUILESS_MAIN(TstHostQueue)
#include "tst_host_queue.moc"
