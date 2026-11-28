// 20261125 ZJH CPK 统计实现
#include "gw/core/Cpk.h"

#include <algorithm>
#include <cmath>

namespace gw {

// 20261125 ZJH 一串值的 CPK
std::optional<double> cpkOf(const QList<double>& listValues, double dLo, double dHi, int nMin, double* pMean,
                            double* pStd) {
    const qsizetype nCount = listValues.size();  // 20261125 ZJH 几个值
    double dSum = 0;
    for (double dValue : listValues) {
        dSum += dValue;
    }
    const double dMean = nCount > 0 ? dSum / nCount : 0;  // 20261125 ZJH 均值
    double dVar = 0;
    for (double dValue : listValues) {
        dVar += (dValue - dMean) * (dValue - dMean);
    }
    const double dStd = nCount > 1 ? std::sqrt(dVar / (nCount - 1)) : 0;  // 20261125 ZJH 样本标准差
    if (pMean) {
        *pMean = dMean;
    }
    if (pStd) {
        *pStd = dStd;
    }
    // 20261125 ZJH 样本不够、σ 为 0（算出来是无穷大，没意义）、上下限反了：没有 CPK
    if (nCount < nMin || !(dStd > 0) || dLo > dHi) {
        return std::nullopt;
    }
    return std::min(dHi - dMean, dMean - dLo) / (3 * dStd);  // 20261125 ZJH 离近的那个规格限
}

// 20261125 ZJH 一件进一个窗口
void CpkTracker::addTo(Window& window, const QList<JudgedItem>& listItems) {
    for (const JudgedItem& item : listItems) {
        // 20261125 ZJH 关掉的、没算出来的（测量失败，Q21 不算）、没定上下限的不进；
        // 20261128 ZJH 用缺省上下限的对 / 不对项也不进（只有 0、1，算不出 CPK）
        if (!item.bOn || !item.bValid || !item.bHasLimits || item.bDefaultLimits) {
            continue;
        }
        const QString strKey = QStringLiteral("%1.%2").arg(item.nToolId).arg(item.strKey);
        // 20261125 ZJH 第一次见：记顺序
        if (!window.mapSeries.count(strKey)) {
            window.listOrder.append(strKey);
        }
        Series& series = window.mapSeries[strKey];
        series.strLabel = item.strLabel;  // 20261125 ZJH 名字、单位、上下限按最近一件（改了上下限按新的算）
        series.strUnit = item.strUnit;
        series.dLo = item.dLo;
        series.dHi = item.dHi;
        series.values.push_back(item.dValue);
        // 20261125 ZJH 超过最多留的：丢最旧的
        while (series.values.size() > static_cast<size_t>(s_nCpkMaxWindow)) {
            series.values.pop_front();
        }
    }
}

// 20261125 ZJH 一件进窗口
void CpkTracker::add(int nShotId, int nRecipeNo, int nCavity, const QList<JudgedItem>& listItems) {
    std::lock_guard<std::mutex> lock(m_mutex);
    addTo(m_mapWindows[{nShotId, nRecipeNo, 0}], listItems);  // 20261125 ZJH 不分腔体的
    // 20261125 ZJH 给了腔体号：这个腔体的也记
    if (nCavity > 0) {
        addTo(m_mapWindows[{nShotId, nRecipeNo, nCavity}], listItems);
    }
}

// 20261125 ZJH 某窗口每项的统计
QList<CpkRow> CpkTracker::rows(int nShotId, int nRecipeNo, int nCavity, int nWindow) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    QList<CpkRow> listRows;
    const auto it = m_mapWindows.find({nShotId, nRecipeNo, nCavity});
    // 20261125 ZJH 还没有这个窗口
    if (it == m_mapWindows.end()) {
        return listRows;
    }
    const int nTake = std::clamp(nWindow, 1, s_nCpkMaxWindow);  // 20261125 ZJH 取最近几件
    for (const QString& strKey : it->second.listOrder) {
        const Series& series = it->second.mapSeries.at(strKey);
        QList<double> listValues;
        const size_t nFrom = series.values.size() > static_cast<size_t>(nTake) ? series.values.size() - nTake : 0;
        for (size_t i = nFrom; i < series.values.size(); ++i) {
            listValues.append(series.values[i]);
        }
        CpkRow row;
        row.strKey = strKey;
        row.strLabel = series.strLabel;
        row.strUnit = series.strUnit;
        row.nCount = static_cast<int>(listValues.size());
        row.dLo = series.dLo;
        row.dHi = series.dHi;
        row.optCpk = cpkOf(listValues, series.dLo, series.dHi, s_nCpkMinSamples, &row.dMean, &row.dStd);
        row.listValues = listValues;
        listRows.append(row);
    }
    return listRows;
}

// 20261125 ZJH 进过哪些腔体号
QList<int> CpkTracker::cavities(int nShotId, int nRecipeNo) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    QList<int> listCavities;
    for (const auto& [key, window] : m_mapWindows) {
        if (std::get<0>(key) == nShotId && std::get<1>(key) == nRecipeNo && std::get<2>(key) > 0) {
            listCavities.append(std::get<2>(key));
        }
    }
    return listCavities;  // 20261125 ZJH map 按键排好了，腔体号从小到大
}

// 20261125 ZJH 进过件没有
bool CpkTracker::hasWindow(int nShotId, int nRecipeNo) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_mapWindows.count({nShotId, nRecipeNo, 0}) > 0;
}

// 20261125 ZJH 全清
void CpkTracker::clear() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_mapWindows.clear();
}

}  // namespace gw
