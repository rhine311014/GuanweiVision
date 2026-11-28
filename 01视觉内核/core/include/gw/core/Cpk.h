// 20261125 ZJH CPK 统计（docs/11 Q18 / Q22）：每个判定项一个 CPK，规格限用判定的上下限，样本是同一拍照位、同一品种
// （可再按腔体号分开）最近 N 件里算出来了的值；样本不够、没定上下限、标准差为 0 时没有 CPK
#pragma once

#include <QList>
#include <QString>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <tuple>

#include "gw/core/Tool.h"

namespace gw {

constexpr int s_nCpkMinSamples = 30;   // 20261125 ZJH 少于这么多件不算 CPK（Q18：最少 30）
constexpr int s_nCpkMaxWindow = 1000;  // 20261125 ZJH 窗口最多多少件（每项最多留这么多值）

// 20261125 ZJH 一项的统计
struct CpkRow {
    QString strKey;                // 20261125 ZJH 判定项键 "工具id.输出项"
    QString strLabel;              // 20261125 ZJH 项名，例如“位置1上边 · 两边距离”
    QString strUnit;               // 20261125 ZJH 单位
    int nCount = 0;                // 20261125 ZJH 窗口里几件
    double dMean = 0;              // 20261125 ZJH 均值
    double dStd = 0;               // 20261125 ZJH 标准差（n−1）
    double dLo = 0;                // 20261125 ZJH 下限（最近一件判定时的）
    double dHi = 0;                // 20261125 ZJH 上限
    std::optional<double> optCpk;  // 20261125 ZJH CPK；样本不够、标准差为 0 为空
    QList<double> listValues;      // 20261128 ZJH 窗口里的值，旧的在前（画折线、柱状图用）
};

// 20261125 ZJH 一串值的 CPK = min(上限 − 均值, 均值 − 下限) / 3σ（σ 用 n−1）；少于 nMin 个、σ 为 0、下限大于上限回空
// pMean / pStd 给了就填均值、标准差（样本够不够都填）
std::optional<double> cpkOf(const QList<double>& listValues, double dLo, double dHi, int nMin, double* pMean = nullptr,
                            double* pStd = nullptr);

// 20261125 ZJH 按（拍照位、品种、腔体号）记最近的值；生产的工作线程和界面线程都会调，内部有锁
class CpkTracker {
public:
    // 20261125 ZJH 一件的判定项进窗口：启用、算出来了、定了上下限的才进；腔体号 > 0 时同时进“不分腔体”和这个腔体的窗口
    void add(int nShotId, int nRecipeNo, int nCavity, const QList<JudgedItem>& listItems);
    // 20261125 ZJH 某窗口每项的统计（按第一次进来的顺序）；nCavity 为 0 是不分腔体；nWindow 取最近几件
    QList<CpkRow> rows(int nShotId, int nRecipeNo, int nCavity, int nWindow) const;
    // 20261125 ZJH 这个拍照位、品种进过哪些腔体号（从小到大，不含 0）
    QList<int> cavities(int nShotId, int nRecipeNo) const;
    bool hasWindow(int nShotId, int nRecipeNo) const;  // 20261125 ZJH 这个拍照位、品种进过件没有
    void clear();                                      // 20261125 ZJH 全清（换方案时）

private:
    // 20261125 ZJH 一项的值
    struct Series {
        QString strLabel;
        QString strUnit;
        double dLo = 0;
        double dHi = 0;
        std::deque<double> values;  // 20261125 ZJH 最近的在后，最多 s_nCpkMaxWindow 个
    };
    // 20261125 ZJH 一个窗口：项的顺序、各项
    struct Window {
        QList<QString> listOrder;
        std::map<QString, Series> mapSeries;
    };
    void addTo(Window& window, const QList<JudgedItem>& listItems);
    mutable std::mutex m_mutex;
    std::map<std::tuple<int, int, int>, Window> m_mapWindows;  // 20261125 ZJH (拍照位, 品种, 腔体号) -> 窗口
};

}  // namespace gw
