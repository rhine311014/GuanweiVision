// 20261127 ZJH 限时等一件事（gw/core/Bounded.h）：按时做完的拿到结果；到时没做完的不再等、调用的人马上往下走，
// 那件事留在自己的线程里做完也不出事；做的过程中抛的异常原样抛给调用的人
#include <QtTest>

#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <stdexcept>
#include <thread>

#include "gw/core/Bounded.h"

using namespace gw;

class TstBounded : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261127 ZJH 按时做完：拿到结果
    void finishesInTime() {
        const std::optional<int> optValue = runBounded<int>([] { return 42; }, 2000);
        QVERIFY(optValue.has_value());
        QCOMPARE(*optValue, 42);
    }

    // 20261127 ZJH 到时没做完：没有结果，而且等的时间就是给的那么长（不是等到那件事做完）
    void timesOut() {
        // 20261127 ZJH 那件事用到的东西都放在堆上、按值带进线程：用例先返回了它们也还在（断言不过提前返回时也一样）
        const auto pDone = std::make_shared<std::atomic<bool>>(false);  // 20261127 ZJH 那件事做完没有
        const auto pRelease = std::make_shared<std::promise<void>>();   // 20261127 ZJH 放行：用例说“可以做完了”
        const std::shared_future<void> futRelease = pRelease->get_future().share();
        QElapsedTimer timer;  // 20261127 ZJH 量调用的人等了多久
        timer.start();
        const std::optional<int> optValue = runBounded<int>(
            [pDone, futRelease] {
                futRelease.wait();  // 20261127 ZJH 一直卡着，等用例放行（不靠睡多久，机器忙也不会提前做完）
                *pDone = true;
                return 7;
            },
            100);
        const qint64 nWaited = timer.elapsed();
        const bool bDoneEarly = pDone->load();  // 20261127 ZJH 放行之前它不该做完
        pRelease->set_value();                  // 20261127 ZJH 先放行再断言：不过也不留一条卡死的线程
        QVERIFY(!optValue.has_value());
        QVERIFY(!bDoneEarly);
        // 20261127 ZJH 等的就是给的那么长：不少于 100 ms（留 10 ms 的计时误差），也没有一直等下去
        QVERIFY2(nWaited >= 90 && nWaited < 5000, qPrintable(QStringLiteral("等了 %1 ms").arg(nWaited)));
        // 20261127 ZJH 那件事在自己的线程里做完：不崩、不卡
        QTRY_VERIFY_WITH_TIMEOUT(pDone->load(), 3000);
    }

    // 20261127 ZJH 做的过程中抛了异常：原样抛给调用的人
    void rethrows() {
        bool bCaught = false;  // 20261127 ZJH 接到没有
        try {
            runBounded<int>([]() -> int { throw std::runtime_error("boom"); }, 2000);
        } catch (const std::runtime_error& ex) {
            bCaught = QByteArray(ex.what()) == "boom";
        }
        QVERIFY(bCaught);
    }

    // 20261127 ZJH 等的时间给 0 或负数：按“不等”算，没有结果
    void zeroTimeout() {
        const std::optional<int> optValue = runBounded<int>(
            [] {
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
                return 1;
            },
            0);
        QVERIFY(!optValue.has_value());
        QTest::qWait(400);  // 20261127 ZJH 让那条线程做完再退出用例
    }
};

QTEST_GUILESS_MAIN(TstBounded)
#include "tst_bounded.moc"
