// 20261129 ZJH 异常检测后处理实现（算法见头文件；和标注软件 AnomalyPostprocess.cpp 逐条对过）
#include "AnomalyPost.h"

#include <QJsonArray>
#include <QStringList>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <limits>

namespace gw {

namespace {

// 20261129 ZJH 8 连通拆块：只拆 vecMask 里非 0 的像素，返回每块的像素下标（行优先）。用栈不递归，大块不爆栈
std::vector<std::vector<int>> components8(const std::vector<unsigned char>& vecMask, int nW, int nH) {
    std::vector<std::vector<int>> vecComps;
    std::vector<int> vecLabel(vecMask.size(), -1);  // 20261129 ZJH 像素 → 块号（−1 = 还没拆到）
    std::vector<int> vecStack;
    for (int i = 0; i < static_cast<int>(vecMask.size()); ++i) {
        if (!vecMask[static_cast<size_t>(i)] || vecLabel[static_cast<size_t>(i)] >= 0) {
            continue;
        }
        const int nId = static_cast<int>(vecComps.size());
        vecComps.emplace_back();
        vecStack.assign(1, i);
        vecLabel[static_cast<size_t>(i)] = nId;
        while (!vecStack.empty()) {
            const int k = vecStack.back();
            vecStack.pop_back();
            vecComps[static_cast<size_t>(nId)].push_back(k);
            const int x = k % nW;
            const int y = k / nW;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = x + dx;
                    const int ny = y + dy;
                    if ((dx == 0 && dy == 0) || nx < 0 || ny < 0 || nx >= nW || ny >= nH) {
                        continue;
                    }
                    const int n = ny * nW + nx;
                    if (vecMask[static_cast<size_t>(n)] && vecLabel[static_cast<size_t>(n)] < 0) {
                        vecLabel[static_cast<size_t>(n)] = nId;
                        vecStack.push_back(n);
                    }
                }
            }
        }
    }
    return vecComps;
}

// 20261129 ZJH 点在不在多边形里（奇偶规则，和 Qt 的 OddEvenFill 一样）
bool insidePolygon(const QList<QPointF>& listPoly, double dX, double dY) {
    bool bIn = false;
    const qsizetype n = listPoly.size();
    for (qsizetype i = 0, j = n - 1; i < n; j = i++) {
        const QPointF& a = listPoly[i];
        const QPointF& b = listPoly[j];
        if ((a.y() > dY) != (b.y() > dY) && dX < (b.x() - a.x()) * (dY - a.y()) / (b.y() - a.y()) + a.x()) {
            bIn = !bIn;
        }
    }
    return bIn;
}

}  // namespace

// 20261129 ZJH 读 anomaly_post；老包没有这一节 = 只按最大分数判
AnomalyPostParams AnomalyPostParams::fromJson(const QJsonObject& obj, double dClsThreshold) {
    AnomalyPostParams p;
    p.dClsThreshold = dClsThreshold;
    p.dTolerance = obj.value(QStringLiteral("tolerance")).toDouble(0.0);
    p.bHasSegThreshold = obj.contains(QStringLiteral("seg_threshold"));
    if (p.bHasSegThreshold) {
        p.dSegThreshold = obj.value(QStringLiteral("seg_threshold")).toDouble();
    }
    p.nMinArea = obj.value(QStringLiteral("min_area")).toInt(0);
    p.bHasSegLow = obj.contains(QStringLiteral("seg_low_threshold"));
    if (p.bHasSegLow) {
        p.dSegLow = obj.value(QStringLiteral("seg_low_threshold")).toDouble();
    }
    for (const QJsonValue& vPoly : obj.value(QStringLiteral("domain")).toArray()) {
        QList<QPointF> listPoly;
        for (const QJsonValue& vPt : vPoly.toArray()) {
            const QJsonArray arrPt = vPt.toArray();
            if (arrPt.size() == 2) {
                listPoly << QPointF(arrPt[0].toDouble(), arrPt[1].toDouble());
            }
        }
        // 20261129 ZJH 不成形的（少于 3 个点）丢掉
        if (listPoly.size() >= 3) {
            p.listDomain << listPoly;
        }
    }
    return p;
}

// 20261129 ZJH 缺省 = 标注软件那边什么都没设
bool AnomalyPostParams::isDefault() const {
    return !bHasSegThreshold && !bHasSegLow && dTolerance == 0.0 && nMinArea == 0 && listDomain.isEmpty();
}

// 20261129 ZJH 参数自查（说法照标注软件的 validateAnomalyPost，改成现场叫法）
QString AnomalyPostParams::validate() const {
    if (!std::isfinite(dClsThreshold)) {
        return QStringLiteral("判异常的分数不是一个数");
    }
    if (!std::isfinite(dTolerance) || dTolerance < 0.0 || dTolerance > 0.5) {
        return QStringLiteral("模型包里的容忍度要在 0 ~ 50% 之间");
    }
    if (bHasSegThreshold && !std::isfinite(dSegThreshold)) {
        return QStringLiteral("异常区域的分数不是一个数");
    }
    if (nMinArea < 0) {
        return QStringLiteral("每块面积下限不能是负数");
    }
    if (nMinArea > 0 && !bHasSegThreshold) {
        return QStringLiteral("有每块面积下限时要有异常区域的分数（先有区域才有面积）");
    }
    if (bHasSegLow) {
        if (!bHasSegThreshold) {
            return QStringLiteral("有“往外长到的分数”时要有异常区域的分数（从区域往外长）");
        }
        if (!std::isfinite(dSegLow)) {
            return QStringLiteral("“往外长到的分数”不是一个数");
        }
        if (dSegLow >= dSegThreshold) {
            return QStringLiteral("“往外长到的分数”%1 要小于异常区域的分数 %2")
                .arg(dSegLow, 0, 'g', 6)
                .arg(dSegThreshold, 0, 'g', 6);
        }
    }
    if (bModelScore) {
        if (!std::isfinite(dModelScore)) {
            return QStringLiteral("模型给的异常分数不是一个数（模型输出坏了）");
        }
        // 20261129 ZJH 设了容忍度、限定域的包要从异常图重算分数，不能用模型给的
        if (dTolerance != 0.0 || !listDomain.isEmpty()) {
            return QStringLiteral("模型包里设了容忍度或限定域，分数要从异常图重算，不能直接用模型给的");
        }
    }
    return QString();
}

// 20261129 ZJH 设了的几项写成人话
QString AnomalyPostParams::summary() const {
    QStringList list;
    if (dTolerance > 0.0) {
        list << QStringLiteral("容忍度 %1%").arg(dTolerance * 100.0, 0, 'g', 4);
    }
    if (bHasSegThreshold) {
        list << QStringLiteral("区域分数 %1").arg(dSegThreshold, 0, 'g', 6);
    }
    if (bHasSegLow) {
        list << QStringLiteral("往外长到 %1").arg(dSegLow, 0, 'g', 6);
    }
    if (nMinArea > 0) {
        list << QStringLiteral("每块至少 %1 像素（异常图上）").arg(nMinArea);
    }
    if (!listDomain.isEmpty()) {
        list << QStringLiteral("限定域 %1 块").arg(listDomain.size());
    }
    return list.join(QStringLiteral("、"));
}

// 20261129 ZJH 归一化多边形 → 异常图上的域
std::vector<unsigned char> rasterizeAnomalyDomain(const QList<QList<QPointF>>& listDomain, int nW, int nH) {
    if (listDomain.isEmpty() || nW <= 0 || nH <= 0) {
        return {};
    }
    std::vector<unsigned char> vecDom(static_cast<size_t>(nW) * nH, 0);
    for (const QList<QPointF>& listNorm : listDomain) {
        QList<QPointF> listPoly;  // 20261129 ZJH 换到异常图的像素坐标
        double dX0 = 1e30, dY0 = 1e30, dX1 = -1e30, dY1 = -1e30;
        for (const QPointF& pt : listNorm) {
            listPoly << QPointF(pt.x() * nW, pt.y() * nH);
            dX0 = std::min(dX0, pt.x() * nW);
            dY0 = std::min(dY0, pt.y() * nH);
            dX1 = std::max(dX1, pt.x() * nW);
            dY1 = std::max(dY1, pt.y() * nH);
        }
        const int nXs = std::max(0, static_cast<int>(std::floor(dX0)));
        const int nYs = std::max(0, static_cast<int>(std::floor(dY0)));
        const int nXe = std::min(nW - 1, static_cast<int>(std::ceil(dX1)));
        const int nYe = std::min(nH - 1, static_cast<int>(std::ceil(dY1)));
        // 20261129 ZJH 只扫外接框里的像素
        for (int y = nYs; y <= nYe; ++y) {
            for (int x = nXs; x <= nXe; ++x) {
                unsigned char& c = vecDom[static_cast<size_t>(y) * nW + x];
                if (!c && insidePolygon(listPoly, x + 0.5, y + 0.5)) {
                    c = 1;
                }
            }
        }
    }
    return vecDom;
}

// 20261129 ZJH 后处理一张异常图（步骤见头文件）
bool postprocessAnomaly(const float* pScores, int nW, int nH, const std::vector<unsigned char>& vecMask,
                        const AnomalyPostParams& params, AnomalyPostResult& out, QString& strErr) {
    if (!pScores || nW <= 0 || nH <= 0) {
        strErr = QStringLiteral("异常图是空的");
        return false;
    }
    const size_t nN = static_cast<size_t>(nW) * nH;
    if (!vecMask.empty() && vecMask.size() != nN) {
        strErr = QStringLiteral("掩模和异常图不一样大");
        return false;
    }
    strErr = params.validate();
    if (!strErr.isEmpty()) {
        return false;
    }
    // 20261129 ZJH ① 限定域：包里的多边形和区域的掩模取交（都空 = 整张）
    std::vector<unsigned char> vecDom = rasterizeAnomalyDomain(params.listDomain, nW, nH);
    if (!vecMask.empty()) {
        if (vecDom.empty()) {
            vecDom = vecMask;
        } else {
            for (size_t i = 0; i < nN; ++i) {
                vecDom[i] = vecDom[i] && vecMask[i];
            }
        }
    }
    const auto inDom = [&](size_t i) { return vecDom.empty() || vecDom[i] != 0; };
    // 20261129 ZJH ② 图分数：去掉最大的 floor(容忍度 × n) 个，剩下最大的
    std::vector<float> vecIn;
    vecIn.reserve(nN);
    for (size_t i = 0; i < nN; ++i) {
        if (inDom(i)) {
            // 20261129 ZJH 不是数的分数（模型坏了）：不能当 0 算合格
            if (!std::isfinite(pScores[i])) {
                strErr = QStringLiteral("异常图里有不是数的分数（模型输出坏了）");
                return false;
            }
            vecIn.push_back(pScores[i]);
        }
    }
    if (vecIn.empty()) {
        strErr = QStringLiteral("要看的地方一个像素都没有（模型包的限定域和区域的掩模不相交）");
        return false;
    }
    const size_t nDrop =
        std::min(vecIn.size() - 1,
                 static_cast<size_t>(std::floor(params.dTolerance * static_cast<double>(vecIn.size()) + 1e-9)));
    std::nth_element(vecIn.begin(), vecIn.begin() + static_cast<std::ptrdiff_t>(nDrop), vecIn.end(),
                     std::greater<float>());
    double dScore = params.bModelScore ? params.dModelScore : static_cast<double>(vecIn[nDrop]);
    // 20261129 ZJH ③ 分割阈值：域内分数 ≥ 它的像素是异常区域
    std::vector<unsigned char> vecReg;
    int nRegions = 0;
    if (params.bHasSegThreshold) {
        // 20261129 ZJH 双阈值时先按低的切、拆块，只留含有 ≥ 分割阈值像素的块（种子往外长）
        const double dCut = params.bHasSegLow ? params.dSegLow : params.dSegThreshold;
        vecReg.assign(nN, 0);
        for (size_t i = 0; i < nN; ++i) {
            vecReg[i] = inDom(i) && pScores[i] >= dCut ? 1 : 0;
        }
        std::vector<std::vector<int>> vecComps = components8(vecReg, nW, nH);
        if (params.bHasSegLow) {
            std::vector<std::vector<int>> vecSeeded;
            vecReg.assign(nN, 0);
            for (std::vector<int>& comp : vecComps) {
                const bool bSeed = std::any_of(comp.begin(), comp.end(), [&](int k) {
                    return pScores[k] >= params.dSegThreshold;
                });
                if (!bSeed) {
                    continue;  // 20261129 ZJH 没有种子的一片（只是偏亮）不算异常区域
                }
                for (const int k : comp) {
                    vecReg[static_cast<size_t>(k)] = 1;
                }
                vecSeeded.push_back(std::move(comp));
            }
            vecComps.swap(vecSeeded);
        }
        // 20261129 ZJH ④ 最小面积：只在图分数超过分割阈值时做（DLT、标注软件同）；用模型分数时尺子不同，有区域就做
        if (params.nMinArea > 0 && (params.bModelScore || dScore > params.dSegThreshold)) {
            std::vector<unsigned char> vecKeep(nN, 0);
            double dSegScore = -std::numeric_limits<double>::infinity();  // 20261129 ZJH 留下的块里的最大分数
            int nKept = 0;
            for (const std::vector<int>& comp : vecComps) {
                if (static_cast<int>(comp.size()) < params.nMinArea) {
                    continue;
                }
                ++nKept;
                for (const int k : comp) {
                    vecKeep[static_cast<size_t>(k)] = 1;
                    dSegScore = std::max(dSegScore, static_cast<double>(pScores[k]));
                }
            }
            if (nKept == 0) {
                // 20261129 ZJH 一块都不剩：压到线下（判好），区域清空
                dSegScore = params.bModelScore ? params.dClsThreshold - 1e-7
                                               : std::min(params.dSegThreshold, params.dClsThreshold - 1e-7);
                vecReg.assign(nN, 0);
                dScore = std::min(dScore, dSegScore);
            } else {
                vecReg.swap(vecKeep);
                if (!params.bModelScore) {
                    dScore = std::min(dScore, dSegScore);  // 20261129 ZJH 模型分数和像素分数不混比
                }
            }
            nRegions = nKept;
        } else {
            nRegions = static_cast<int>(vecComps.size());
        }
    }
    // 20261129 ZJH ⑤ 图分数大于分类阈值判异常（等于算好）
    out.dScore = dScore;
    out.bNok = dScore > params.dClsThreshold;
    out.nRegions = nRegions;
    out.vecRegion = std::move(vecReg);
    return true;
}

// ================================================================ 好件底图

namespace {
const char s_szNormalMagic[] = "QDLNMAP1";  // 20261129 ZJH 文件头 8 字节
constexpr qsizetype s_nNormalHeader = 16;   // 20261129 ZJH 头 + 宽 + 高
}  // namespace

// 20261129 ZJH 读包里的 normal_map 一节和文件
bool AnomalyNormalMap::parse(const QJsonObject& objSection, const QByteArray& baFile, AnomalyNormalMap& out,
                             QString& strErr) {
    out = AnomalyNormalMap();
    const double dFloor = objSection.value(QStringLiteral("std_floor")).toDouble(0.0);
    if (!std::isfinite(dFloor) || dFloor <= 0.0) {
        strErr = QStringLiteral("模型包的好件底图没写波动下限（std_floor 要大于 0）：在标注软件里重新导出");
        return false;
    }
    if (baFile.size() < s_nNormalHeader || std::memcmp(baFile.constData(), s_szNormalMagic, 8) != 0) {
        strErr = QStringLiteral("模型包的好件底图文件坏了（文件头不对）：在标注软件里重新导出");
        return false;
    }
    const auto* pBytes = reinterpret_cast<const uchar*>(baFile.constData());
    const quint32 nW = qFromLittleEndian<quint32>(pBytes + 8);
    const quint32 nH = qFromLittleEndian<quint32>(pBytes + 12);
    if (nW == 0 || nH == 0 || nW > 100000 || nH > 100000) {
        strErr = QStringLiteral("模型包的好件底图尺寸 %1 × %2 不对：在标注软件里重新导出").arg(nW).arg(nH);
        return false;
    }
    const qint64 nN = static_cast<qint64>(nW) * nH;
    if (baFile.size() != s_nNormalHeader + nN * 8) {
        strErr = QStringLiteral("模型包的好件底图文件长度不对（%1 × %2 应有 %3 字节，实际 %4）：在标注软件里重新导出")
                     .arg(nW)
                     .arg(nH)
                     .arg(s_nNormalHeader + nN * 8)
                     .arg(baFile.size());
        return false;
    }
    out.nWidth = static_cast<int>(nW);
    out.nHeight = static_cast<int>(nH);
    out.vecMean.resize(static_cast<size_t>(nN));
    out.vecStd.resize(static_cast<size_t>(nN));
    const uchar* pMean = pBytes + s_nNormalHeader;
    const uchar* pStd = pMean + nN * 4;
    for (qint64 i = 0; i < nN; ++i) {
        const float fMean = qFromLittleEndian<float>(pMean + i * 4);
        const float fStd = qFromLittleEndian<float>(pStd + i * 4);
        if (!std::isfinite(fMean) || !std::isfinite(fStd) || fStd < 0.0f) {
            out = AnomalyNormalMap();
            strErr = QStringLiteral("模型包的好件底图里有不是数（或负的波动）的值：在标注软件里重新导出");
            return false;
        }
        out.vecMean[static_cast<size_t>(i)] = fMean;
        out.vecStd[static_cast<size_t>(i)] = fStd;
    }
    out.dStdFloor = dFloor;
    out.nImages = objSection.value(QStringLiteral("images")).toInt(0);
    return true;
}

// 20261129 ZJH 写成文件内容
QByteArray AnomalyNormalMap::toBytes() const {
    const qsizetype nN = static_cast<qsizetype>(nWidth) * nHeight;
    QByteArray ba(s_nNormalHeader + nN * 8, '\0');
    auto* p = reinterpret_cast<uchar*>(ba.data());
    std::memcpy(p, s_szNormalMagic, 8);
    qToLittleEndian<quint32>(static_cast<quint32>(nWidth), p + 8);
    qToLittleEndian<quint32>(static_cast<quint32>(nHeight), p + 12);
    for (qsizetype i = 0; i < nN; ++i) {
        qToLittleEndian<float>(vecMean[static_cast<size_t>(i)], p + s_nNormalHeader + i * 4);
        qToLittleEndian<float>(vecStd[static_cast<size_t>(i)], p + s_nNormalHeader + (nN + i) * 4);
    }
    return ba;
}

// 20261129 ZJH 从好件的异常图算底图
bool AnomalyNormalMap::fromSamples(const std::vector<std::vector<float>>& vecMaps, int nW, int nH,
                                   const std::vector<unsigned char>& vecValid, AnomalyNormalMap& out,
                                   QString& strErr) {
    out = AnomalyNormalMap();
    if (nW <= 0 || nH <= 0) {
        strErr = QStringLiteral("异常图是空的");
        return false;
    }
    if (vecMaps.size() < 2) {
        strErr = QStringLiteral("算好件底图至少要 2 张好件");
        return false;
    }
    const size_t nN = static_cast<size_t>(nW) * nH;
    if (!vecValid.empty() && vecValid.size() != nN) {
        strErr = QStringLiteral("要算的地方和异常图不一样大");
        return false;
    }
    for (const std::vector<float>& vecMap : vecMaps) {
        if (vecMap.size() != nN) {
            strErr = QStringLiteral("好件的异常图不一样大");
            return false;
        }
    }
    out.nWidth = nW;
    out.nHeight = nH;
    out.vecMean.assign(nN, 0.0f);
    out.vecStd.assign(nN, 0.0f);
    const double dCount = static_cast<double>(vecMaps.size());
    std::vector<float> vecForMedian;
    vecForMedian.reserve(nN);
    for (size_t i = 0; i < nN; ++i) {
        double dSum = 0;
        for (const std::vector<float>& vecMap : vecMaps) {
            dSum += vecMap[i];
        }
        const double dMean = dSum / dCount;
        double dSq = 0;
        for (const std::vector<float>& vecMap : vecMaps) {
            dSq += (vecMap[i] - dMean) * (vecMap[i] - dMean);
        }
        const double dStd = std::sqrt(dSq / (dCount - 1.0));
        if (!std::isfinite(dMean) || !std::isfinite(dStd)) {
            out = AnomalyNormalMap();
            strErr = QStringLiteral("好件的异常图里有不是数的分数");
            return false;
        }
        out.vecMean[i] = static_cast<float>(dMean);
        out.vecStd[i] = static_cast<float>(dStd);
        if (vecValid.empty() || vecValid[i]) {
            vecForMedian.push_back(static_cast<float>(dStd));
        }
    }
    if (vecForMedian.empty()) {
        out = AnomalyNormalMap();
        strErr = QStringLiteral("要算的地方一个像素都没有");
        return false;
    }
    const auto itMid = vecForMedian.begin() + static_cast<std::ptrdiff_t>(vecForMedian.size() / 2);
    std::nth_element(vecForMedian.begin(), itMid, vecForMedian.end());
    out.dStdFloor = std::max(1e-6, 0.5 * static_cast<double>(*itMid));
    out.nImages = static_cast<int>(vecMaps.size());
    return true;
}

// 20261129 ZJH 按好件底图把异常图换成 z
bool applyAnomalyNormalMap(const float* pScores, int nW, int nH, const AnomalyNormalMap& map,
                           std::vector<float>& vecOut, QString& strErr) {
    if (!pScores || nW <= 0 || nH <= 0) {
        strErr = QStringLiteral("异常图是空的");
        return false;
    }
    if (map.nWidth != nW || map.nHeight != nH) {
        strErr = QStringLiteral("模型包的好件底图 %1 × %2 和异常图 %3 × %4 不一样大（分块的包：训练用的图要和现场区域一样大）")
                     .arg(map.nWidth)
                     .arg(map.nHeight)
                     .arg(nW)
                     .arg(nH);
        return false;
    }
    if (!(map.dStdFloor > 0.0)) {
        strErr = QStringLiteral("好件底图的波动下限要大于 0");
        return false;
    }
    const size_t nN = static_cast<size_t>(nW) * nH;
    vecOut.resize(nN);
    for (size_t i = 0; i < nN; ++i) {
        const double dStd = std::max(static_cast<double>(map.vecStd[i]), map.dStdFloor);
        vecOut[i] = static_cast<float>((pScores[i] - map.vecMean[i]) / dStd);
    }
    return true;
}

}  // namespace gw
