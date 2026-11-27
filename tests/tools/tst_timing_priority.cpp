// 20261127 ZJH 轮廓匹配训练、运行期间把本进程优先级提到“高”（机器忙时量“找一次要多久”才不被别的程序拖慢，待确认 M9）：
// 作用域里是“高”，出来改回原来的；嵌套、几条线程同时用时最后一个走了才改回；本来就高的不动
#include <QtTest>

#include <thread>

#include <windows.h>

#include "../../06检测工具/tools/src/TimingPriority.h"

using namespace gw;

namespace {

// 20261127 ZJH 本进程现在的优先级
DWORD priorityNow() {
    return GetPriorityClass(GetCurrentProcess());
}

}  // namespace

class TstTimingPriority : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261127 ZJH 每条用例前后都回到“普通”，互不连累
    void init() { QVERIFY(SetPriorityClass(GetCurrentProcess(), NORMAL_PRIORITY_CLASS)); }
    void cleanup() { QVERIFY(SetPriorityClass(GetCurrentProcess(), NORMAL_PRIORITY_CLASS)); }

    // 20261127 ZJH 作用域里是“高”，出了作用域改回原来的（原来是“普通”）
    void raisesAndRestores() {
        QCOMPARE(priorityNow(), DWORD(NORMAL_PRIORITY_CLASS));
        QVERIFY(!TimingPriority::active());
        {
            const TimingPriority boost;
            QCOMPARE(priorityNow(), DWORD(HIGH_PRIORITY_CLASS));
            QVERIFY(TimingPriority::active());
        }
        QCOMPARE(priorityNow(), DWORD(NORMAL_PRIORITY_CLASS));
        QVERIFY(!TimingPriority::active());
    }

    // 20261127 ZJH 用过几次记得住（轮廓匹配的用例拿它确认训练走到了这里）
    void countsUses() {
        const int nBefore = TimingPriority::uses();
        {
            const TimingPriority boost;
        }
        {
            const TimingPriority boost;
        }
        QCOMPARE(TimingPriority::uses(), nBefore + 2);
    }

    // 20261127 ZJH 原来不是“普通”（比如被人调成了“低于普通”）：改回的是原来那个，不是一律“普通”
    void restoresWhateverItWas() {
        QVERIFY(SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS));
        {
            const TimingPriority boost;
            QCOMPARE(priorityNow(), DWORD(HIGH_PRIORITY_CLASS));
        }
        QCOMPARE(priorityNow(), DWORD(BELOW_NORMAL_PRIORITY_CLASS));
    }

    // 20261127 ZJH 嵌套（训练里又调到别的训练）：里面那个走了还是“高”，最外面的走了才改回
    void nestedRestoresAtLast() {
        {
            const TimingPriority outer;
            {
                const TimingPriority inner;
                QCOMPARE(priorityNow(), DWORD(HIGH_PRIORITY_CLASS));
            }
            QCOMPARE(priorityNow(), DWORD(HIGH_PRIORITY_CLASS));
        }
        QCOMPARE(priorityNow(), DWORD(NORMAL_PRIORITY_CLASS));
    }

    // 20261127 ZJH 两条线程同时训练：先走的那条不能把另一条还在用的优先级改回去
    void twoThreads() {
        auto pFirst = std::make_unique<TimingPriority>();
        std::thread([] {
            const TimingPriority other;  // 20261127 ZJH 另一条线程来了又走
            QCOMPARE(priorityNow(), DWORD(HIGH_PRIORITY_CLASS));
        }).join();
        QCOMPARE(priorityNow(), DWORD(HIGH_PRIORITY_CLASS));
        pFirst.reset();
        QCOMPARE(priorityNow(), DWORD(NORMAL_PRIORITY_CLASS));
    }

    // 20261127 ZJH 本来就是“高”（现场有人特意调的）：不动，走的时候也不降
    void alreadyHighStaysHigh() {
        QVERIFY(SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS));
        {
            const TimingPriority boost;
            QCOMPARE(priorityNow(), DWORD(HIGH_PRIORITY_CLASS));
            QVERIFY(TimingPriority::active());
        }
        QCOMPARE(priorityNow(), DWORD(HIGH_PRIORITY_CLASS));
    }

    // 20261127 ZJH 提上去以后中间被别人改成了别的：听别人的，走的时候不改回去
    void changedMeanwhileIsLeftAlone() {
        {
            const TimingPriority boost;
            QVERIFY(SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS));
        }
        QCOMPARE(priorityNow(), DWORD(ABOVE_NORMAL_PRIORITY_CLASS));
        // 20261127 ZJH 之后再用还是好的（上一次没留下“还提着”的状态）
        {
            const TimingPriority boost;
            QCOMPARE(priorityNow(), DWORD(HIGH_PRIORITY_CLASS));
        }
        QCOMPARE(priorityNow(), DWORD(ABOVE_NORMAL_PRIORITY_CLASS));
    }
};

QTEST_GUILESS_MAIN(TstTimingPriority)
#include "tst_timing_priority.moc"
