// 20261125 ZJH CPK 统计（docs/11 Q18）：公式和手算一致；样本不够、σ 为 0、上下限反了没有 CPK；
// 只收启用、算出来了、定了上下限的项；窗口取最近 N 件；按腔体号分开；多线程同时加不乱
#include <QtTest>
#include <cmath>
#include <thread>

#include "gw/core/Cpk.h"

using namespace gw;

namespace {

// 20261125 ZJH 一项判定结果
JudgedItem itemOf(int nToolId, const QString& strKey, double dValue, double dLo, double dHi, bool bValid = true) {
    JudgedItem item;
    item.nToolId = nToolId;
    item.strKey = strKey;
    item.strLabel = QStringLiteral("工具%1 · %2").arg(nToolId).arg(strKey);
    item.strUnit = QStringLiteral("mm");
    item.dValue = dValue;
    item.bValid = bValid;
    item.dLo = dLo;
    item.dHi = dHi;
    return item;
}

}  // namespace

class TstCpk : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261125 ZJH 30 个值 9.9 / 10.1 交替：均值 10，σ = √(0.3/29)，规格 9.4 ~ 10.6 → CPK = 0.6 / 3σ
    void formula() {
        QList<double> listValues;
        for (int i = 0; i < 30; ++i) {
            listValues.append(i % 2 == 0 ? 9.9 : 10.1);
        }
        double dMean = 0;
        double dStd = 0;
        const std::optional<double> optCpk = cpkOf(listValues, 9.4, 10.6, 30, &dMean, &dStd);
        QVERIFY(optCpk);
        const double dSigma = std::sqrt(0.3 / 29);
        QVERIFY(std::abs(dMean - 10) < 1e-12);
        QVERIFY(std::abs(dStd - dSigma) < 1e-12);
        QVERIFY(std::abs(*optCpk - 0.6 / (3 * dSigma)) < 1e-9);
        // 20261125 ZJH 偏到上限那边：按离得近的上限算
        QVERIFY(std::abs(*cpkOf(listValues, 9.0, 10.3, 30) - 0.3 / (3 * dSigma)) < 1e-9);
        // 20261125 ZJH 均值跑出规格：CPK 是负的
        QVERIFY(*cpkOf(listValues, 10.5, 11, 30) < 0);
        // 20261125 ZJH 样本不够、σ 为 0、上下限反了：没有
        QVERIFY(!cpkOf(listValues.mid(0, 29), 9.4, 10.6, 30));
        QVERIFY(!cpkOf(QList<double>(40, 10.0), 9.4, 10.6, 30));
        QVERIFY(!cpkOf(listValues, 10.6, 9.4, 30));
    }

    // 20261125 ZJH 跟踪：只收该收的项；窗口取最近 N 件；按腔体分开；不分腔体的收全部
    void tracker() {
        CpkTracker tracker;
        for (int i = 0; i < 60; ++i) {
            // 20261125 ZJH 前 30 件都是 5.0 / 5.2，后 30 件 5.0 / 5.4（σ 变大）；腔体 1、2 轮流
            const double dValue = i < 30 ? (i % 2 == 0 ? 5.0 : 5.2) : (i % 2 == 0 ? 5.0 : 5.4);
            JudgedItem off = itemOf(8, QStringLiteral("score"), 0.9, 0, 1);
            off.bOn = false;  // 20261125 ZJH 关掉的不收
            JudgedItem noLimit = itemOf(8, QStringLiteral("angle"), 1, 0, 0);
            noLimit.bHasLimits = false;  // 20261125 ZJH 没定上下限的不收
            tracker.add(1, 1, i % 2 + 1,
                        {itemOf(7, QStringLiteral("gap"), dValue, 4.0, 6.0),
                         itemOf(9, QStringLiteral("gap"), 0, 4.0, 6.0, false), off, noLimit});
        }
        const QList<CpkRow> listAll = tracker.rows(1, 1, 0, 50);
        QCOMPARE(listAll.size(), 1);
        QCOMPARE(listAll[0].strKey, QStringLiteral("7.gap"));
        QCOMPARE(listAll[0].nCount, 50);
        QVERIFY(listAll[0].optCpk);
        // 20261125 ZJH 窗口 30：只看后 30 件（5.0 / 5.4）
        const QList<CpkRow> listLast30 = tracker.rows(1, 1, 0, 30);
        QVERIFY(std::abs(listLast30[0].dMean - 5.2) < 1e-9);
        // 20261125 ZJH 腔体 1 只有偶数件（全是 5.0）：σ 为 0，没有 CPK；腔体 2 全是奇数件
        const QList<CpkRow> listCav1 = tracker.rows(1, 1, 1, 50);
        QCOMPARE(listCav1[0].nCount, 30);
        QVERIFY(!listCav1[0].optCpk);
        QCOMPARE(tracker.cavities(1, 1), (QList<int>{1, 2}));
        QVERIFY(tracker.rows(1, 2, 0, 50).isEmpty());  // 20261125 ZJH 别的品种没有
        tracker.clear();
        QVERIFY(tracker.rows(1, 1, 0, 50).isEmpty());
    }

    // 20261125 ZJH 4 个线程各加 500 件、同时读：不乱、不崩，件数对得上（窗口上限 1000）
    void threads() {
        CpkTracker tracker;
        std::vector<std::thread> vecThreads;
        for (int t = 0; t < 4; ++t) {
            vecThreads.emplace_back([&tracker, t] {
                for (int i = 0; i < 500; ++i) {
                    tracker.add(1, 1, t + 1, {itemOf(7, QStringLiteral("gap"), 5.0 + (i % 7) * 0.01, 4, 6)});
                    if (i % 50 == 0) {
                        tracker.rows(1, 1, 0, 50);
                    }
                }
            });
        }
        for (std::thread& thread : vecThreads) {
            thread.join();
        }
        QCOMPARE(tracker.rows(1, 1, 0, 2000)[0].nCount, s_nCpkMaxWindow);
        QCOMPARE(tracker.rows(1, 1, 3, 2000)[0].nCount, 500);
    }
};

QTEST_GUILESS_MAIN(TstCpk)
#include "tst_cpk.moc"
