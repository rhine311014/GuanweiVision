// 20261119 ZJH 卡尺、找圆、找线实现
#include "MeasureTools.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <tuple>
#include <utility>

#include "HalconGuard.h"
#include "HalconSupport.h"

namespace gw {

using namespace HalconCpp;

namespace {

constexpr double s_dDegToRad = std::numbers::pi / 180.0;

// 20261119 ZJH 方向单位向量（y 向下时逆时针为正）
QPointF dirOf(double dAngleDeg) {
    return {std::cos(dAngleDeg * s_dDegToRad), -std::sin(dAngleDeg * s_dDegToRad)};
}
// 20261119 ZJH 方向的法向（向右转 90°）
QPointF normalOf(double dAngleDeg) {
    return {std::sin(dAngleDeg * s_dDegToRad), std::cos(dAngleDeg * s_dDegToRad)};
}

// 20261119 ZJH 最强的一条合乎极性的边；没有返回 −1
int strongestEdge(const CaliperScan& scan, const QString& strPolarity) {
    int nBest = -1;
    for (int i = 0; i < scan.listEdges.size(); ++i) {
        const double dAmp = scan.listEdges[i].dAmp;
        if (polarityAccepts(strPolarity, dAmp) &&
            (nBest < 0 || std::abs(dAmp) > std::abs(scan.listEdges[nBest].dAmp))) {
            nBest = i;
        }
    }
    return nBest;
}

// 20261119 ZJH 最强的边对：light = 亮带（先变亮再变暗），dark = 暗带，any 两种都行
// 打分 = 两条边里较弱那条的幅度 ÷ (1 + 宽度/100)：同样强时窄的优先（避免把整个工件当成一对边）
struct EdgePair {
    int nFirst = -1;
    int nSecond = -1;
    double dScore = -1;
};
EdgePair strongestPair(const CaliperScan& scan, const QString& strPolarity) {
    EdgePair best;
    for (int i = 0; i < scan.listEdges.size(); ++i) {
        for (int k = i + 1; k < scan.listEdges.size(); ++k) {
            const double dA = scan.listEdges[i].dAmp;
            const double dB = scan.listEdges[k].dAmp;
            // 20261119 ZJH 两条边方向必须相反
            if (dA * dB >= 0) {
                continue;
            }
            // 20261119 ZJH 亮带：先升后降；暗带：先降后升
            if ((strPolarity == QStringLiteral("light") && dA < 0) ||
                (strPolarity == QStringLiteral("dark") && dA > 0)) {
                continue;
            }
            const double dWidth = scan.listEdges[k].dPos - scan.listEdges[i].dPos;
            const double dScore = std::min(std::abs(dA), std::abs(dB)) / (1.0 + dWidth / 100.0);
            if (dScore > best.dScore) {
                best = {i, k, dScore};
            }
        }
    }
    return best;
}

// 20261120 ZJH 按取边规则挑一条合乎极性的边：strongest 最强、first 沿卡尺方向第一条、last 最后一条；没有返回 −1
int pickEdge(const CaliperScan& scan, const QString& strPolarity, const QString& strSelect) {
    if (strSelect == QStringLiteral("first") || strSelect == QStringLiteral("last")) {
        const bool bFirst = strSelect == QStringLiteral("first");
        for (int k = 0; k < scan.listEdges.size(); ++k) {
            const int i = bFirst ? k : static_cast<int>(scan.listEdges.size()) - 1 - k;  // 20261120 ZJH 从哪头数
            if (polarityAccepts(strPolarity, scan.listEdges[i].dAmp)) {
                return i;
            }
        }
        return -1;
    }
    return strongestEdge(scan, strPolarity);
}

// 20261125 ZJH 两条边模式的取边结果：外边、内边在 scan.listEdges 里的序号，没有为 −1；
// 按亮度取的边没有序号，记沿卡尺的位置（从卡尺起点量）
struct GapEdges {
    int nOuter = -1;
    int nInner = -1;
    std::optional<double> optOuterPos;
    std::optional<double> optInnerPos;
    bool hasOuter() const { return nOuter >= 0 || optOuterPos.has_value(); }
    bool hasInner() const { return nInner >= 0 || optInnerPos.has_value(); }
};

// 20261125 ZJH 取边规则（两条边模式）
struct GapRule {
    QString strPolarity;
    double dOuterThreshold = 0;
    double dOuterLevel = 0;  // 20261125 ZJH > 0：外边按亮度取（亮到几成，0~1）
    double dInnerThreshold = 0;
    QString strInnerSelect;
    double dInnerLevel = 0.85;
    double dMinGap = 0;
    double dSigma = 1;
};

// 20261125 ZJH 灰度曲线高斯平滑（两头按端点值延伸）
QList<double> smoothProfile(const QList<double>& listProfile, double dSigma) {
    if (dSigma <= 0 || listProfile.size() < 3) {
        return listProfile;
    }
    const int nRadius = static_cast<int>(std::ceil(3 * dSigma));
    QList<double> listKernel;
    double dSum = 0;
    for (int k = -nRadius; k <= nRadius; ++k) {
        listKernel.append(std::exp(-k * k / (2 * dSigma * dSigma)));
        dSum += listKernel.back();
    }
    const int nCount = static_cast<int>(listProfile.size());
    QList<double> listOut(nCount, 0.0);
    for (int i = 0; i < nCount; ++i) {
        double dV = 0;
        for (int k = -nRadius; k <= nRadius; ++k) {
            dV += listKernel[k + nRadius] * listProfile[std::clamp(i + k, 0, nCount - 1)];
        }
        listOut[i] = dV / dSum;
    }
    return listOut;
}

// 20261125 ZJH 一把卡尺灰度曲线的亮度：平滑后的曲线（由亮变暗时翻过来，统一当由暗变亮看）、外面暗处、里面亮度。
// 外面暗处 = 曲线最外面三成的最小值；里面亮度 = 最里面三成的 80% 分位（避开点阵里的暗点）
struct ProfileLevels {
    QList<double> listSmooth;
    double dDark = 0;
    double dBright = 0;
    double levelAt(double dFraction) const { return dDark + dFraction * (dBright - dDark); }
};
ProfileLevels profileLevels(const QList<double>& listProfile, double dSigma, bool bFalling) {
    ProfileLevels levels;
    levels.listSmooth = smoothProfile(listProfile, dSigma);
    if (bFalling) {
        for (double& dV : levels.listSmooth) {
            dV = -dV;
        }
    }
    const qsizetype nCount = levels.listSmooth.size();
    if (nCount < 10) {
        return levels;
    }
    levels.dDark = *std::min_element(levels.listSmooth.begin(), levels.listSmooth.begin() + nCount * 3 / 10);
    QList<double> listInside = levels.listSmooth.mid(nCount * 7 / 10);
    std::sort(listInside.begin(), listInside.end());
    levels.dBright = listInside[static_cast<qsizetype>((listInside.size() - 1) * 0.8)];
    return levels;
}

// 20261125 ZJH 从 dFromPos 往里，平滑曲线第一次亮到 dLevel 的位置（线性插值到亚像素）；
// 灰度曲线第 i 个值对应卡尺上离起点 i 像素处（用例里按 50% 对过台阶正中）。到头都没亮到：没有
std::optional<double> firstCrossing(const QList<double>& listSmooth, double dFromPos, double dLevel) {
    const int nCount = static_cast<int>(listSmooth.size());
    for (int i = std::max(1, static_cast<int>(std::ceil(dFromPos))); i < nCount; ++i) {
        if (listSmooth[i] >= dLevel && listSmooth[i - 1] < dLevel) {
            return i - 1 + (dLevel - listSmooth[i - 1]) / (listSmooth[i] - listSmooth[i - 1]);
        }
    }
    return std::nullopt;
}

// 20261125 ZJH 两条边：卡尺从外往里量。外边 = 沿卡尺方向第一条合乎极性、够外边强度的边；
// 内边在外边以内（沿卡尺更靠后），合乎极性、够内边强度：next = 外边往里的下一条，first = 从里往外数第一条，
// strongest = 最强的一条
GapEdges pickGapEdges(const CaliperScan& scan, const GapRule& rule) {
    GapEdges gap;
    const QString& strPolarity = rule.strPolarity;
    const double dInnerThreshold = rule.dInnerThreshold;
    const QString& strInnerSelect = rule.strInnerSelect;
    const double dMinGap = rule.dMinGap;
    const bool bByLevel = rule.dOuterLevel > 0 || strInnerSelect == QStringLiteral("level");
    const ProfileLevels levels =
        bByLevel ? profileLevels(scan.listProfile, rule.dSigma, strPolarity == QStringLiteral("dark"))
                 : ProfileLevels{};
    // 20261125 ZJH 暗处和亮处差不到 20 灰度：曲线上没有像样的明暗变化，按亮度取不了
    const bool bLevelsOk = bByLevel && levels.dBright - levels.dDark >= 20;
    // 20261125 ZJH 外边：按亮度（第一次亮过几成）或按边强度（从外往里第一条够强的）
    if (rule.dOuterLevel > 0) {
        if (bLevelsOk) {
            gap.optOuterPos = firstCrossing(levels.listSmooth, 0, levels.levelAt(rule.dOuterLevel));
        }
    } else {
        for (int i = 0; i < scan.listEdges.size(); ++i) {
            const double dAmp = scan.listEdges[i].dAmp;
            if (polarityAccepts(strPolarity, dAmp) && std::abs(dAmp) >= rule.dOuterThreshold) {
                gap.nOuter = i;
                break;
            }
        }
    }
    if (!gap.hasOuter()) {
        return gap;
    }
    const double dOuterPos = gap.optOuterPos ? *gap.optOuterPos : scan.listEdges[gap.nOuter].dPos;
    // 20261125 ZJH 亮到几成：按灰度曲线找，不看边强度
    if (strInnerSelect == QStringLiteral("level")) {
        if (bLevelsOk) {
            gap.optInnerPos =
                firstCrossing(levels.listSmooth, dOuterPos + std::max(0.5, dMinGap), levels.levelAt(rule.dInnerLevel));
        }
        return gap;
    }
    // 20261125 ZJH 其余取法要外边在边的序列里：外边按亮度取的，内边从它之后的边里挑
    int nAfter = gap.nOuter;
    if (gap.optOuterPos) {
        nAfter = -1;
        while (nAfter + 1 < scan.listEdges.size() && scan.listEdges[nAfter + 1].dPos <= dOuterPos) {
            ++nAfter;
        }
    }
    // 20261125 ZJH 外边往里的下一条：灰带一过就停，碰不到里面的纹理
    if (strInnerSelect == QStringLiteral("next")) {
        for (int k = nAfter + 1; k < scan.listEdges.size(); ++k) {
            const double dAmp = scan.listEdges[k].dAmp;
            if (polarityAccepts(strPolarity, dAmp) && std::abs(dAmp) >= dInnerThreshold &&
                scan.listEdges[k].dPos - dOuterPos >= dMinGap) {
                gap.nInner = k;
                break;
            }
        }
        return gap;
    }
    for (int k = static_cast<int>(scan.listEdges.size()) - 1; k > nAfter; --k) {
        const double dAmp = scan.listEdges[k].dAmp;
        if (!polarityAccepts(strPolarity, dAmp) || std::abs(dAmp) < dInnerThreshold ||
            scan.listEdges[k].dPos - dOuterPos < dMinGap) {
            continue;
        }
        // 20261125 ZJH 从里往外第一条：找到就停
        if (strInnerSelect != QStringLiteral("strongest")) {
            gap.nInner = k;
            break;
        }
        if (gap.nInner < 0 || std::abs(dAmp) > std::abs(scan.listEdges[gap.nInner].dAmp)) {
            gap.nInner = k;
        }
    }
    return gap;
}

// 20261125 ZJH 拟合好的一条线：起止点（行、列）、法向和到原点的距离（nr·row + nc·col = dist）、残差
struct FittedLine {
    double dRb = 0, dCb = 0, dRe = 0, dCe = 0;
    double dNr = 0, dNc = 0, dDist = 0;
    double dRms = 0;
};

// 20261125 ZJH 用边点拟合一条线：稳健（Tukey）/ 较稳健（Huber）/ 不剔除；点数调用方已查过（至少 2 个）
FittedLine fitLinePoints(const HTuple& htRows, const HTuple& htCols, const QString& strFit) {
    FittedLine line;
    HXLDCont hoContour;
    hoContour.GenContourPolygonXld(htRows, htCols);
    const char* pAlgo =
        strFit == QStringLiteral("huber") ? "huber" : (strFit == QStringLiteral("none") ? "regression" : "tukey");
    hoContour.FitLineContourXld(pAlgo, -1, 0, 5, 2, &line.dRb, &line.dCb, &line.dRe, &line.dCe, &line.dNr, &line.dNc,
                                &line.dDist);
    double dSumSq = 0;
    for (Hlong i = 0; i < htRows.Length(); ++i) {
        const double dD = line.dNr * htRows[i].D() + line.dNc * htCols[i].D() - line.dDist;
        dSumSq += dD * dD;
    }
    line.dRms = std::sqrt(dSumSq / static_cast<double>(htRows.Length()));
    return line;
}

// 20261125 ZJH 线方向角（逆时针为正），归到“找线区域的线方向 ± 90°”里（线方向 = 卡尺方向 − 90°）
double normalizedLineAngle(const FittedLine& line, double dCaliperAngleDeg) {
    double dAngle = std::atan2(-(line.dRe - line.dRb), line.dCe - line.dCb) / s_dDegToRad;
    const double dNominal = dCaliperAngleDeg - 90;
    while (dAngle > dNominal + 90) {
        dAngle -= 180;
    }
    while (dAngle <= dNominal - 90) {
        dAngle += 180;
    }
    return dAngle;
}

// 20261120 ZJH 按取对规则挑边对：strongest 最强（原来的打分）、first 最靠前的一对、last 最靠后的一对、widest 最宽的一对
EdgePair pickPair(const CaliperScan& scan, const QString& strPolarity, const QString& strSelect) {
    if (strSelect == QStringLiteral("strongest") || strSelect.isEmpty()) {
        return strongestPair(scan, strPolarity);
    }
    EdgePair best;
    for (int i = 0; i < scan.listEdges.size(); ++i) {
        for (int k = i + 1; k < scan.listEdges.size(); ++k) {
            const double dA = scan.listEdges[i].dAmp;
            const double dB = scan.listEdges[k].dAmp;
            // 20261120 ZJH 方向相反、合乎亮带 / 暗带
            if (dA * dB >= 0 || (strPolarity == QStringLiteral("light") && dA < 0) ||
                (strPolarity == QStringLiteral("dark") && dA > 0)) {
                continue;
            }
            const double dWidth = scan.listEdges[k].dPos - scan.listEdges[i].dPos;
            bool bBetter = best.nFirst < 0;  // 20261120 ZJH 比现在的更合规则
            if (!bBetter && strSelect == QStringLiteral("first")) {
                bBetter = i < best.nFirst || (i == best.nFirst && k < best.nSecond);
            } else if (!bBetter && strSelect == QStringLiteral("last")) {
                bBetter = k > best.nSecond || (k == best.nSecond && i > best.nFirst);
            } else if (!bBetter && strSelect == QStringLiteral("widest")) {
                bBetter = dWidth > best.dScore;
            }
            if (bBetter) {
                best = {i, k, strSelect == QStringLiteral("widest") ? dWidth : 0.0};
            }
        }
    }
    return best;
}

// 20261120 ZJH 没量到边时说清原因：根本没有够强的灰度变化，还是有边但极性不对
QString noEdgeReason(const CaliperScan& scan, double dThreshold, const QString& strWhat) {
    if (scan.listEdges.isEmpty()) {
        double dMaxStep = 0;  // 20261120 ZJH 灰度曲线上最大的相邻变化
        for (int i = 1; i < scan.listProfile.size(); ++i) {
            dMaxStep = std::max(dMaxStep, std::abs(scan.listProfile[i] - scan.listProfile[i - 1]));
        }
        return QStringLiteral("没找到%1：灰度变化最大只有 %2，比边强度 %3 小；把边强度调低，或者把卡尺挪到边上")
            .arg(strWhat)
            .arg(dMaxStep, 0, 'f', 1)
            .arg(dThreshold, 0, 'f', 0);
    }
    // 20261120 ZJH 边对只有一条边：凑不成一对
    if (scan.listEdges.size() == 1 && strWhat == QStringLiteral("边对")) {
        return QStringLiteral("没找到边对：卡尺上只有 1 条边；把卡尺拉长到盖住两条边，或者改量单边");
    }
    return QStringLiteral("没找到%1：有 %2 条边，但极性都不对；看看极性设的是不是反了")
        .arg(strWhat)
        .arg(scan.listEdges.size());
}

// 20261120 ZJH 取边规则的选项
QStringList edgeSelectOptions() {
    return {QStringLiteral("strongest"), QStringLiteral("first"), QStringLiteral("last")};
}

// 20261126 ZJH 找线的取边规则：多一个“最成线的”
QStringList lineEdgeSelectOptions() {
    return edgeSelectOptions() << QStringLiteral("consensus");
}

// 20261130 ZJH 找圆的取边规则：多一个“最成圆的”
QStringList circleEdgeSelectOptions() {
    return edgeSelectOptions() << QStringLiteral("consensus");
}

// 20261127 ZJH 卡尺的取边规则：多一个“亮到几成”（用户 2026-11-27 定，docs/11 第 10 节）
QStringList caliperEdgeSelectOptions() {
    return edgeSelectOptions() << QStringLiteral("level");
}

// 20261127 ZJH 灰度曲线上第 dPos 个点（可带小数）在图上哪里。评审实测 HALCON 的 measure_projection：曲线有
// 2·floor(半长) + 1 个点，正中那个点对在“四舍五入到整像素的卡尺中心”上，不是“中心 − 半长”起每像素一个——
// 卡尺中心、半长带小数时（图上拖出来的、跟随定位的都是）照“起点 + 第几个”算会偏 1 像素上下
// 参数: scan - 这把卡尺扫出来的; dCx / dCy - 卡尺中心; dAngleDeg - 卡尺方向; dPos - 曲线上的位置
// 返回: 图上的点
QPointF profilePoint(const CaliperScan& scan, double dCx, double dCy, double dAngleDeg, double dPos) {
    const double dMid = (scan.listProfile.size() - 1) / 2.0;  // 20261127 ZJH 曲线正中那个点的序号
    return QPointF(std::floor(dCx + 0.5), std::floor(dCy + 0.5)) + dirOf(dAngleDeg) * (dPos - dMid);
}

// 20261127 ZJH 卡尺单边按亮度取边：沿卡尺方向，灰度第一次到“起点那头的暗处 + 几成 ×（终点那头的亮处 − 暗处）”的地方
// （极性由亮变暗时两头反过来，是“暗下去几成”；极性都行时看两头哪头亮）。和找线两条边模式的“亮到几成”是同一套算法
// （profileLevels、firstCrossing），两条边连成一个坡、按边强度只找得到一条边时用它
// 参数: scan - 这把卡尺扫出来的灰度曲线; strPolarity - 极性; dLevel - 几成（0~1）; dSigma - 平滑;
//       dMinContrast - 两头亮暗至少差这么多才算有边（用卡尺的「边强度」）; pWhy - 取不到时填一句原因
// 返回: 取到的地方在灰度曲线上的位置（第几个点，带小数；换图上坐标用 profilePoint）；取不到返回空
std::optional<double> levelEdgePos(const CaliperScan& scan, const QString& strPolarity, double dLevel, double dSigma,
                                   double dMinContrast, QString* pWhy = nullptr) {
    // 20261127 ZJH 取不到：填原因、返回空
    const auto fail = [pWhy](const QString& strReason) -> std::optional<double> {
        if (pWhy) {
            *pWhy = strReason;
        }
        return std::nullopt;  // 20261127 ZJH 没取到
    };
    const qsizetype nCount = scan.listProfile.size();  // 20261127 ZJH 灰度曲线有几个点
    // 20261127 ZJH 卡尺太短：分不出“起点那头”“终点那头”
    if (nCount < 10) {
        return fail(QStringLiteral("没找到边：卡尺太短，按亮到几成取边至少要 10 像素长；把卡尺拉长"));
    }
    // 20261127 ZJH 两头各取三成的平均灰度：极性都行时用它定方向，取不到时用它说原因
    const qsizetype nEnd = std::max<qsizetype>(1, nCount * 3 / 10);
    double dHead = 0, dTail = 0;
    for (qsizetype i = 0; i < nEnd; ++i) {
        dHead += scan.listProfile[i];
        dTail += scan.listProfile[nCount - 1 - i];
    }
    dHead /= nEnd;
    dTail /= nEnd;
    // 20261127 ZJH 沿卡尺方向是由亮变暗：曲线翻过来，统一当由暗变亮找
    const bool bAny = strPolarity == QStringLiteral("any");
    const bool bFalling = strPolarity == QStringLiteral("dark") || (bAny && dHead > dTail);
    const ProfileLevels levels = profileLevels(scan.listProfile, dSigma, bFalling);
    const double dContrast = levels.dBright - levels.dDark;  // 20261127 ZJH 两头亮暗差多少（翻过来以后总是“亮 − 暗”）
    // 20261127 ZJH 两头亮暗差不到「边强度」：没有像样的明暗变化，不硬取一处（失败不能报成成功）
    if (dContrast < dMinContrast) {
        // 20261127 ZJH 评审改：沿要找的方向实际亮了多少（负数 = 方向和设的极性反着）。只在真反着、而且极性是人设的
        // （不是“都行”）时才说反了；原来只看差的大小，边太靠终点、终点那头有亮斑时也会说成反了
        const double dRise = bFalling ? dHead - dTail : dTail - dHead;
        if (!bAny && dRise <= -dMinContrast) {
            return fail(QStringLiteral("没找到边：沿箭头方向灰度是由%1（起点那头 %2，终点那头 %3），和设的极性反了；"
                                       "把极性改过来，或者把卡尺的箭头掉个头")
                            .arg(dTail > dHead ? QStringLiteral("暗变亮") : QStringLiteral("亮变暗"))
                            .arg(dHead, 0, 'f', 0)
                            .arg(dTail, 0, 'f', 0));
        }
        return fail(
            QStringLiteral("没找到边：卡尺两头的亮暗只差 %1（起点那头平均 %2，终点那头平均 %3），比边强度 %4 小；"
                           "把边强度调低，或者把卡尺挪到边上、拉长到两头各伸进暗处和亮处")
                .arg(std::max(0.0, dContrast), 0, 'f', 1)
                .arg(dHead, 0, 'f', 0)
                .arg(dTail, 0, 'f', 0)
                .arg(dMinContrast, 0, 'f', 0));
    }
    // 20261127 ZJH 评审改：边太靠卡尺终点时，“终点那头的亮处”有一部分取在坡上、估低了，取到的位置会往起点偏，
    // 却照样报成功。看曲线第一次升到“终点那头最亮处的八成”的地方：它后面得还剩终点那三成的四成长（至少 3 像素），
    // 不够就明确报，不给一个偏的数
    const qsizetype nTailFrom = nCount * 7 / 10;  // 20261127 ZJH 终点那三成从第几个点起
    const double dTailMax = *std::max_element(levels.listSmooth.begin() + nTailFrom, levels.listSmooth.end());
    const std::optional<double> optTop =
        firstCrossing(levels.listSmooth, 0, levels.dDark + 0.8 * (dTailMax - levels.dDark));
    const double dNeedAfter = std::max(3.0, 0.4 * (nCount - nTailFrom));  // 20261127 ZJH 坡顶后面至少要剩这么长
    if (!optTop || *optTop > nCount - 1 - dNeedAfter) {
        return fail(QStringLiteral("没找到边：边离卡尺终点太近，终点那头伸进%1处不到 %2 像素，亮到几成算不准；"
                                   "把卡尺往终点那头挪一点或拉长")
                        .arg(bFalling ? QStringLiteral("暗") : QStringLiteral("亮"))
                        .arg(std::ceil(dNeedAfter), 0, 'f', 0));
    }
    const std::optional<double> optPos = firstCrossing(levels.listSmooth, 0, levels.levelAt(dLevel));
    // 20261127 ZJH 兜底：亮暗差够、坡顶也在，却没有从下往上过这个亮度的地方（正常填 1 ~ 99 走不到这里）
    if (!optPos) {
        return fail(QStringLiteral("没找到边：沿箭头方向灰度没有升到“亮到 %1%”的地方；把卡尺挪到边上，或者把这个数改小")
                        .arg(dLevel * 100, 0, 'f', 0));
    }
    return optPos;  // 20261127 ZJH 灰度曲线上的位置
}

// 20261126 ZJH 找线“最成线的”：用 HALCON 二维测量模型（apply_metrology_model）取边点。
// 逐把卡尺先定死一个点（最强 / 第一条 / 最后一条）再拟合的办法，纹理、划痕、反光多的图上每把挑到的常是杂边，
// 错点一过半拟合就救不回来。测量模型把每个测量矩形里的候选边全留下，用 RANSAC 找对得上的矩形最多的那条线，
// 杂边再多也排不成一条线，挑不走它。这里只拿它采用的边点，后面的拟合、输出项和别的取法走同一段代码。
// 20261126 ZJH 更正上面“对得上的矩形最多”的说法：HALCON 文档写的是随机取几个边点（线是两个）试一条线，对得上的边点够
// 最低得分就采用，不再往下找对得上更多的；采用的边点是离这条线「成线容差」以内的。所以两种情况会定歪：
// 杂边密到随便一条斜线都凑得够数；划痕贴着边斜穿过去、落在容差以内。本机 100 张一组的干扰图上，有划痕的三组
// 偏超过 1 px 的占 0 ~ 4%，没有划痕的六组一张没有；每把取最强在有划痕、反光带的组里 90% 以上是歪的
// （用例 lineConsensusNoisy）。把「最少边点」调高不解决（试过），设上极性、调小容差能减少
// 参数: pt - 找线区域中心和卡尺方向；nNeed - 至少要对上几把；dTol - 边点离线多远以内算对上
// 输出: htRows / htCols - 采用的边点（沿线方向排好）；nOutside - 出图的卡尺数
// 返回: 空 = 往下走（点不够、全出图由调用方照旧报）；有值 = 没有成线的，直接报这个结果
std::optional<ToolResult> metrologyLinePoints(const HImage& hoImage, int nWidth, int nHeight, const PlacedPoint& pt,
                                              int nCalipers, double dLength, double dHalfLen, double dHalfWidth,
                                              double dSigma, double dThreshold, const QString& strPolarity, double dTol,
                                              Hlong nNeed, HTuple& htRows, HTuple& htCols, int& nOutside) {
    // 20261126 ZJH 线长不是正的（界面上填不出来，只有方案文件被手改）：测量模型的线会倒过来、极性跟着反，明确报
    if (dLength <= 0) {
        return ToolResult::failure(tool_status::s_nCalcFailed,
                                   QStringLiteral("「线长」要大于 0（现在 %1）").arg(dLength));
    }
    const QPointF ptU = dirOf(pt.dAngleDeg);     // 20261126 ZJH 卡尺量的方向
    const QPointF ptV = normalOf(pt.dAngleDeg);  // 20261126 ZJH 沿线方向
    // 20261126 ZJH 测量矩形沿线方向的半长 = 卡尺半宽；HALCON 要求至少 1（「卡尺宽度」最小 1，半宽 0.5 时按 1 量）
    const double dHalfWide = std::max(1.0, dHalfWidth);
    // 20261126 ZJH 和别的取法一样的卡尺位置；四个角都在图里的才量。图是凸的，在图里的卡尺是连着的一段
    int nFirst = -1, nLast = -1, nInside = 0;
    for (int k = 0; k < nCalipers; ++k) {
        const QPointF ptCal = QPointF(pt.dX, pt.dY) + ptV * (-dLength / 2 + dLength * (k + 0.5) / nCalipers);
        bool bInside = true;
        for (int i : {-1, 1}) {
            for (int n : {-1, 1}) {
                const QPointF ptCorner = ptCal + ptU * (i * dHalfLen) + ptV * (n * dHalfWide);
                bInside = bInside && insideImage(ptCorner.x(), ptCorner.y(), nWidth, nHeight);
            }
        }
        if (bInside) {
            nFirst = nFirst < 0 ? k : nFirst;
            nLast = k;
            ++nInside;
        }
    }
    nOutside = nCalipers - nInside;
    // 20261126 ZJH 在图里的不到两把：定不了线，调用方报全出图或点太少
    if (nInside < 2) {
        return std::nullopt;
    }
    // 20261126 ZJH 测量模型的线：从最后一把在图里的卡尺到第一把。测量矩形的量向是“从线的起点看过去从左到右”，
    // 线倒着给（逆着沿线方向），量向才和卡尺方向一致，极性的意思和别的取法一样（本机用例核实过）。
    // HALCON 把测量矩形排在线段以内：头尾两个的中心各离端点一个沿线半长，中间等距（本机实测）。
    // 所以线的两头各比卡尺中心多伸出一个半长，测量矩形的中心才正好落在各把卡尺的中心上
    const QPointF ptBegin =
        QPointF(pt.dX, pt.dY) + ptV * (-dLength / 2 + dLength * (nLast + 0.5) / nCalipers + dHalfWide);
    const QPointF ptEnd =
        QPointF(pt.dX, pt.dY) + ptV * (-dLength / 2 + dLength * (nFirst + 0.5) / nCalipers - dHalfWide);
    // 20261126 ZJH 得分 = 采用的边点数 ÷ 测量矩形数；至少要对上 nNeed 把（减半把免得卡在整数边上）。
    // 只封顶不设下限：nNeed 至少是 2，算出来总大于 0；原来夹到 0.05 以上，卡尺多、「最少边点」设得小时
    // （100 把里要 3 把）实际被抬成 5 把，别的取法够数、这里却报没找到
    const double dMinScore = std::min(1.0, (static_cast<double>(nNeed) - 0.5) / nInside);
    HTuple htNames, htValues;
    const auto setParam = [&](const char* pName, const HTuple& htValue) {
        htNames.Append(pName);
        htValues.Append(htValue);
    };
    setParam("num_measures", nInside);
    setParam("measure_interpolation", "bilinear");  // 20261126 ZJH 和 scanCaliper 一样双线性
    setParam("measure_select", "all");              // 20261126 ZJH 候选边全留
    setParam("measure_transition", strPolarity == QStringLiteral("light")
                                       ? "positive"
                                       : (strPolarity == QStringLiteral("dark") ? "negative" : "all"));
    setParam("min_score", dMinScore);
    setParam("num_instances", 1);
    setParam("distance_threshold", dTol);
    setParam("rand_seed", 42);  // 20261126 ZJH 固定种子：同一张图每次结果一样
    HMetrologyModel hoModel;
    hoModel.CreateMetrologyModel();
    hoModel.SetMetrologyModelImageSize(nWidth, nHeight);
    // 20261126 ZJH 测量矩形：垂直线方向的半长 = 卡尺半长，沿线方向的半长 = 卡尺半宽
    const HTuple htIndex = hoModel.AddMetrologyObjectLineMeasure(
        HTuple(ptBegin.y()), HTuple(ptBegin.x()), HTuple(ptEnd.y()), HTuple(ptEnd.x()), HTuple(dHalfLen),
        HTuple(dHalfWide), HTuple(dSigma), HTuple(dThreshold), htNames, htValues);
    hoModel.ApplyMetrologyModel(hoImage);
    const HTuple htUsedRows =
        hoModel.GetMetrologyObjectResult(htIndex, HTuple("all"), HTuple("used_edges"), HTuple("row"));
    const HTuple htUsedCols =
        hoModel.GetMetrologyObjectResult(htIndex, HTuple("all"), HTuple("used_edges"), HTuple("column"));
    // 20261126 ZJH 没有哪条线对得上够多的卡尺：明确报没找到，不拿凑出来的线顶
    if (htUsedRows.Length() == 0 || htUsedRows.Length() != htUsedCols.Length()) {
        return ToolResult::failure(
            tool_status::s_nNotFound,
            QStringLiteral("没有哪条线对得上够多的卡尺（%1 把里要对上 %2 把%3）；把「边强度」调低让要找的边量得到，"
                           "或把「平滑」「卡尺宽度」调大压掉杂边，再不行把「成线容差」调大（现在 %4）")
                .arg(nInside)
                .arg(nNeed)
                .arg(nOutside > 0 ? QStringLiteral("；另有 %1 把卡尺在图外").arg(nOutside) : QString())
                .arg(dTol));
    }
    // 20261126 ZJH 按沿线方向排好（拟合出的线段从第一把卡尺那头到最后一把那头，和别的取法一样）
    QList<std::pair<double, Hlong>> listOrder;
    for (Hlong i = 0; i < htUsedRows.Length(); ++i) {
        listOrder.append({htUsedCols[i].D() * ptV.x() + htUsedRows[i].D() * ptV.y(), i});
    }
    std::sort(listOrder.begin(), listOrder.end());
    for (const std::pair<double, Hlong>& entry : listOrder) {
        htRows.Append(htUsedRows[entry.second].D());
        htCols.Append(htUsedCols[entry.second].D());
    }
    return std::nullopt;
}

// 20261130 ZJH 找圆“最成圆的”量一次的结果
struct CircleConsensus {
    HTuple htRows, htCols;                   // 20261130 ZJH 采用的边点（从起始角起逆时针排好）
    double dRow = 0, dCol = 0, dRadius = 0;  // 20261130 ZJH 测量模型定的圆（只在〔自动调〕里一轮轮套圆环时用）
    int nOutside = 0;                        // 20261130 ZJH 没量的卡尺数（出图，或不在连着的那一段里）
    int nMeasured = 0;                       // 20261130 ZJH 实际量的卡尺数
    double dPerCaliper = 0;                  // 20261130 ZJH 平均每把卡尺上有几条候选边
};

// 20261130 ZJH 找圆“最成圆的”量一次的几种结局
enum class CircleConsensusState {
    Found,     // 20261130 ZJH 找到了
    TooFewIn,  // 20261130 ZJH 在图里的卡尺不到 3 把（调用方报全出图或点太少）
    TooDense,  // 20261130 ZJH 候选边太密，随便一个圆都凑得够数
    NotFound,  // 20261130 ZJH 没有哪个圆对得上够多的卡尺
};

// 20261130 ZJH 找圆“最成圆的”：用 HALCON 二维测量模型（apply_metrology_model）取边点，和找线“最成线的”同一个思路。
// 逐把卡尺先定死一个点（最强 / 第一条 / 最后一条）再拟合的办法，麻点、纹理多的图上每把挑到的常是杂边；圆只有一段弧时
// 落在弧外的卡尺取到的全是杂边，这些错点离得远，稳健拟合也剔不掉（现场 2026-11-30 那张麻点底半圈圆弧就是这样定歪的）。
// 测量模型把每个测量矩形里的候选边全留下，用 RANSAC 找对得上的矩形够多的那个圆，落在杂边上的卡尺自然不算。
// 本机实测（HALCON 26.05）：测量矩形的量向是从圆心往外，positive = 往外由暗变亮，和别的取法的极性一个意思；
// 整圈时第 i 个矩形在 360·i/N 度；只量一段弧时矩形排在弧以内，头尾两个各离弧端一个“半宽对的角度”，中间等距——
// 所以弧的两头各多伸这么一点，矩形才正好落在各把卡尺的位置上；有矩形出图时整个量不出来，所以只量在图里连着的最长一段。
// RANSAC 不封顶时，候选边一密就要算十几秒（现场图 2 像素宽卡尺 17 秒），封到 1000 轮（20 ms 上下）；候选边密到
// 随便一个圆都凑得够数时结果没有意义，明确报杂边太多（平均每把超过 4 条、而且容差带占了卡尺长度的 15% 以上）
// 参数: ptCenter / dRIn / dROut - 圆环（图像坐标）；dArcStart / dArcSpan - 放卡尺的弧（度）；nNeed - 至少要对上几把；
//       dTol - 边点离圆多远以内算对上
// 输出: out - 采用的边点、测量模型定的圆、量了几把
// 返回: 哪种结局
CircleConsensusState metrologyCirclePoints(const HImage& hoImage, int nWidth, int nHeight, const QPointF& ptCenter,
                                           double dRIn, double dROut, double dArcStart, double dArcSpan, int nCalipers,
                                           double dHalfWidth, double dSigma, double dThreshold,
                                           const QString& strPolarity, double dTol, Hlong nNeed, CircleConsensus& out,
                                           int nMaxRounds = 1000) {
    out = {};
    const double dMid = (dRIn + dROut) / 2;              // 20261130 ZJH 卡尺中心所在的半径
    const double dHalfLen = (dROut - dRIn) / 2;          // 20261130 ZJH 卡尺半长（沿半径方向）
    const double dHalfWide = std::max(1.0, dHalfWidth);  // 20261130 ZJH 测量矩形沿圆周方向的半长，HALCON 要求至少 1
    const bool bFullCircle = dArcSpan >= 359.999;        // 20261130 ZJH 整圈：首尾不重复
    // 20261130 ZJH 卡尺角度：一段弧上和别的取法一样；整圈时 HALCON 把矩形放在 360·i/N 度、不管起始角
    // （评审提：出图也得按这些位置判，不然起始角不是 0 时判成全在图里、实际有矩形出图，整个量不出来）
    const auto phiOf = [&](int i) {
        return bFullCircle ? 360.0 * i / nCalipers : dArcStart + dArcSpan * i / std::max(1, nCalipers - 1);
    };
    // 20261130 ZJH 四个角都在图里的才量
    QList<bool> listInside;
    int nInsideAll = 0;
    for (int i = 0; i < nCalipers; ++i) {
        const QPointF ptU = dirOf(phiOf(i));
        const QPointF ptV = normalOf(phiOf(i));
        const QPointF ptCal = ptCenter + ptU * dMid;
        bool bInside = true;
        for (int a : {-1, 1}) {
            for (int b : {-1, 1}) {
                const QPointF ptCorner = ptCal + ptU * (a * dHalfLen) + ptV * (b * dHalfWide);
                bInside = bInside && insideImage(ptCorner.x(), ptCorner.y(), nWidth, nHeight);
            }
        }
        listInside.append(bInside);
        nInsideAll += bInside ? 1 : 0;
    }
    // 20261130 ZJH 在图里连着的最长一段（整圈时首尾相接着算）
    int nBestFirst = 0, nBestLen = 0;
    const bool bAllInside = nInsideAll == nCalipers;
    if (bAllInside) {
        nBestLen = nCalipers;
    } else {
        const int nScan = bFullCircle ? 2 * nCalipers : nCalipers;  // 20261130 ZJH 整圈多绕一圈，接上跨过 0° 的那段
        int nRunFirst = 0, nRunLen = 0;
        for (int k = 0; k < nScan; ++k) {
            if (listInside[k % nCalipers]) {
                nRunFirst = nRunLen == 0 ? k : nRunFirst;
                ++nRunLen;
                if (nRunLen > nBestLen) {
                    nBestLen = nRunLen;
                    nBestFirst = nRunFirst;
                }
            } else {
                nRunLen = 0;
            }
        }
    }
    out.nMeasured = nBestLen;
    out.nOutside = nCalipers - nBestLen;
    // 20261130 ZJH 在图里的不到 3 把：定不了圆
    if (nBestLen < 3) {
        return CircleConsensusState::TooFewIn;
    }
    // 20261130 ZJH 得分 = 采用的边点数 ÷ 测量矩形数；至少要对上 nNeed 把（减半把免得卡在整数边上）
    const double dMinScore = std::min(1.0, (static_cast<double>(nNeed) - 0.5) / nBestLen);
    HTuple htNames, htValues;
    const auto setParam = [&](const char* pName, const HTuple& htValue) {
        htNames.Append(pName);
        htValues.Append(htValue);
    };
    setParam("num_measures", nBestLen);
    setParam("measure_interpolation", "bilinear");  // 20261130 ZJH 和 scanCaliper 一样双线性
    setParam("measure_select", "all");              // 20261130 ZJH 候选边全留
    setParam("measure_transition", strPolarity == QStringLiteral("light")
                                       ? "positive"
                                       : (strPolarity == QStringLiteral("dark") ? "negative" : "all"));
    setParam("min_score", dMinScore);
    setParam("num_instances", 1);
    setParam("distance_threshold", dTol);
    setParam("rand_seed", 42);  // 20261130 ZJH 固定种子：同一张图每次结果一样
    // 20261130 ZJH RANSAC 封顶，候选边再密也不会卡住。凑不够数时它会一直跑到封顶（1000 轮 16 ms 上下），
    // 所以对得上的本来就该很多的场合（直接量要八成、圆环已经收紧）调用方给小一些
    setParam("max_num_iterations", nMaxRounds);
    const double dPhiFirst = phiOf(nBestFirst % nCalipers);  // 20261130 ZJH 量的第一把卡尺的角度
    // 20261130 ZJH 不是整圈都量：给一段弧，两头各多伸“半宽对的角度”，矩形才落在卡尺位置上
    if (!(bFullCircle && bAllInside)) {
        const double dStep = bFullCircle ? 360.0 / nCalipers : dArcSpan / std::max(1, nCalipers - 1);
        const double dPad = std::asin(std::min(1.0, dHalfWide / dMid)) / s_dDegToRad;
        // 20261130 ZJH 伸完不能绕回来压到自己（留 0.1°）
        const double dSpan = std::min(dStep * (nBestLen - 1) + 2 * dPad, 359.9);
        const double dFrom = dPhiFirst - (dSpan - dStep * (nBestLen - 1)) / 2;
        setParam("start_phi", dFrom * s_dDegToRad);
        setParam("end_phi", (dFrom + dSpan) * s_dDegToRad);
        setParam("point_order", "positive");  // 20261130 ZJH 逆时针，和卡尺的排法一样
    }
    // 20261130 ZJH 先用卡尺数一遍候选边（和测量模型量的是同一批位置、同样的平滑和边强度）：太密就不进测量模型了——
    // 密的时候 RANSAC 要跑满 1000 轮（20 ms 上下），结果还不能用；数一遍只要 1 ms 上下
    qsizetype nCandidates = 0;
    for (int k = 0; k < nBestLen; ++k) {
        const double dPhi = phiOf((nBestFirst + k) % nCalipers);
        const QPointF ptCal = ptCenter + dirOf(dPhi) * dMid;
        CaliperScan scan;
        if (scanCaliper(hoImage, nWidth, nHeight, ptCal.x(), ptCal.y(), dPhi, dHalfLen, dHalfWide, dSigma, dThreshold,
                        scan)) {
            for (const EdgePoint& edge : scan.listEdges) {
                nCandidates += polarityAccepts(strPolarity, edge.dAmp) ? 1 : 0;
            }
        }
    }
    out.dPerCaliper = static_cast<double>(nCandidates) / nBestLen;
    if (out.dPerCaliper > 4 && out.dPerCaliper * 2 * dTol / (2 * dHalfLen) > 0.15) {
        return CircleConsensusState::TooDense;
    }
    HMetrologyModel hoModel;
    hoModel.CreateMetrologyModel();
    hoModel.SetMetrologyModelImageSize(nWidth, nHeight);
    // 20261130 ZJH 测量矩形：沿半径的半长 = 卡尺半长，沿圆周的半长 = 卡尺半宽
    const HTuple htIndex = hoModel.AddMetrologyObjectCircleMeasure(
        HTuple(ptCenter.y()), HTuple(ptCenter.x()), HTuple(dMid), HTuple(dHalfLen), HTuple(dHalfWide), HTuple(dSigma),
        HTuple(dThreshold), htNames, htValues);
    hoModel.ApplyMetrologyModel(hoImage);
    const HTuple htUsedRows =
        hoModel.GetMetrologyObjectResult(htIndex, HTuple("all"), HTuple("used_edges"), HTuple("row"));
    const HTuple htUsedCols =
        hoModel.GetMetrologyObjectResult(htIndex, HTuple("all"), HTuple("used_edges"), HTuple("column"));
    const HTuple htCircle =
        hoModel.GetMetrologyObjectResult(htIndex, HTuple("all"), HTuple("result_type"), HTuple("all_param"));
    // 20261130 ZJH 没有哪个圆对得上够多的卡尺
    if (htUsedRows.Length() == 0 || htUsedRows.Length() != htUsedCols.Length() || htCircle.Length() != 3) {
        return CircleConsensusState::NotFound;
    }
    out.dRow = htCircle[0].D();
    out.dCol = htCircle[1].D();
    out.dRadius = htCircle[2].D();
    // 20261130 ZJH 从量的第一把卡尺起逆时针排好（拟合用的轮廓是顺着圆弧的一串点）
    QList<std::pair<double, Hlong>> listOrder;
    for (Hlong i = 0; i < htUsedRows.Length(); ++i) {
        const double dPhi =
            std::atan2(-(htUsedRows[i].D() - ptCenter.y()), htUsedCols[i].D() - ptCenter.x()) / s_dDegToRad;
        double dTurn = std::fmod(dPhi - dPhiFirst, 360.0);  // 20261130 ZJH 离第一把卡尺逆时针转了多少度
        // 20261130 ZJH 归到 [−1, 359)：第一把卡尺上的点可能略小于 0，不能排到最后去
        while (dTurn < -1) {
            dTurn += 360;
        }
        while (dTurn >= 359) {
            dTurn -= 360;
        }
        listOrder.append({dTurn, i});
    }
    std::sort(listOrder.begin(), listOrder.end());
    for (const std::pair<double, Hlong>& entry : listOrder) {
        out.htRows.Append(htUsedRows[entry.second].D());
        out.htCols.Append(htUsedCols[entry.second].D());
    }
    return CircleConsensusState::Found;
}

// 20261130 ZJH 圆环上一圈卡尺，哪几把“最强的那条边”正落在给定的圆上（〔自动调〕用它给找到的圆打分、看圆弧占了哪一段）。
// 只看最强的一条：真有圆边的地方最强的多半就是它；全是麻点的地方，最强的那条碰巧落在容差带里的机会只有
// “容差带宽 ÷ 卡尺长”（和候选边多少没关系），比“有没有哪条候选边对得上”难凑得多
// 参数: ptCenter / dRIn / dROut - 放卡尺的圆环；dRow / dCol / dRadius - 要对的圆；dTol - 离圆多远以内算在圆上
// 返回: 每把卡尺一个真假（第 i 把在 360·i/N 度；出图的算假）
QList<bool> strongestOnCircle(const HImage& hoImage, int nWidth, int nHeight, const QPointF& ptCenter, double dRIn,
                              double dROut, int nCalipers, double dHalfWidth, double dSigma, double dThreshold,
                              const QString& strPolarity, double dRow, double dCol, double dRadius, double dTol,
                              double dArcStart = 0, double dArcSpan = 360) {
    QList<bool> listHit;
    const bool bFullCircle = dArcSpan >= 359.999;  // 20261130 ZJH 整圈：首尾不重复；一段弧首尾都放
    for (int i = 0; i < nCalipers; ++i) {
        const double dPhi =
            dArcStart + (bFullCircle ? 360.0 * i / nCalipers : dArcSpan * i / std::max(1, nCalipers - 1));
        const QPointF ptCal = ptCenter + dirOf(dPhi) * ((dRIn + dROut) / 2);
        CaliperScan scan;
        bool bHit = false;
        // 20261130 ZJH 出图的不量
        if (scanCaliper(hoImage, nWidth, nHeight, ptCal.x(), ptCal.y(), dPhi, (dROut - dRIn) / 2, dHalfWidth, dSigma,
                        dThreshold, scan)) {
            const int nEdge = pickEdge(scan, strPolarity, QStringLiteral("strongest"));
            bHit = nEdge >= 0 && std::abs(std::hypot(scan.listEdges[nEdge].dX - dCol, scan.listEdges[nEdge].dY - dRow) -
                                          dRadius) <= dTol;
        }
        listHit.append(bHit);
    }
    return listHit;
}

// 20261130 ZJH 在圆环（或一段扇形）里找圆时用的探测卡尺：整圈 72 把（5° 一把），一把挨一把、最宽 40 像素
constexpr int s_nCircleProbe = 72;
// 20261130 ZJH 探测卡尺多宽：按 5° 一把挨着排，最窄 2、最宽 40 像素（宽了才能把麻点平均掉）
double circleProbeWidth(double dRadius) {
    return std::clamp(std::floor(2 * std::numbers::pi * dRadius / s_nCircleProbe), 2.0, 40.0);
}

// 20261130 ZJH 在圆环里粗找到的圆
struct CircleSearch {
    CircleConsensus found;  // 20261130 ZJH 收紧以后的圆（测量模型定的圆、最后一轮采用的边点）
    double dSigma = 0;      // 20261130 ZJH 找到它用的平滑
    QString strPolarity;    // 20261130 ZJH 找到它用的极性
};

// 20261130 ZJH 粗找的几种结局
enum class CircleSearchState {
    Found,     // 20261130 ZJH 找到了
    TooThin,   // 20261130 ZJH 圆环太窄，一个平滑都试不了
    TooDense,  // 20261130 ZJH 没找到，而且有的平滑下候选边太密
    NotFound,  // 20261130 ZJH 没找到成圆的边
};

// 20261130 ZJH 在一个随手摆的圆环（或扇形）里找圆：圆环可以很宽、偏心、套着大片麻点，圆也可以只有一段弧。
// 〔自动调〕和“最成圆的”运行时都用它（用户 2026-11-30 发别家的图：很长的卡尺铺一大片，照样找对；
// “这种怎么也能找出来别人的不会找错”）。两步，都用测量模型：
// ① 粗找：环上一圈 72 把宽卡尺（一段弧按比例少放），listSigmas × listPolarities 挨个试；每次找到的圆按
//    “有几把卡尺最强的那条边正落在它上面”打分，不到八分之一圈（72 把里 8 把）的不算——纯麻点里凑出来的圆过不了这一关。
//    bBestOfAll：全试完，取分够最高分九成的里面最先试的（平滑最小，〔自动调〕用）；不然取第一个过关的（运行时用，省时间）
// ② 收紧：把圆环挪到粗找的圆上、宽度从 ±40 一轮轮收到 ±20 再量，直到圆不再动（最多 12 轮）。随手拖的环偏心时，
//    粗找只对得上离环近的那一小段弧，圆会定小（现场图上小 27 px）；环挪正以后两边的弧也进来，圆才定得准
// 参数: ptCenter / dRIn / dROut / dArcStart / dArcSpan - 随手摆的圆环或扇形（图像坐标）；dTol - 成圆容差
// 输出: out - 找到的圆、用的平滑和极性
// 返回: 哪种结局
CircleSearchState searchCircle(const HImage& hoImage, int nWidth, int nHeight, const QPointF& ptCenter, double dRIn,
                               double dROut, double dArcStart, double dArcSpan, double dThreshold, double dTol,
                               const QList<double>& listSigmas, const QStringList& listPolarities, bool bBestOfAll,
                               CircleSearch& out) {
    const bool bFullCircle = dArcSpan >= 359.999;
    // 20261130 ZJH 探测卡尺几把：整圈 72 把，一段弧按比例（至少 12 把）
    const int nProbe =
        bFullCircle ? s_nCircleProbe
                    : std::clamp(static_cast<int>(std::ceil(s_nCircleProbe * dArcSpan / 360.0)), 12, s_nCircleProbe);
    const Hlong nProbeNeed = std::max(5, nProbe / 6);       // 20261130 ZJH 测量模型至少要对上几把
    const qsizetype nGate = std::max(5, (nProbe + 4) / 9);  // 20261130 ZJH 最强的边在圆上的至少几把才算找到
    struct Probe {
        CircleConsensus found;  // 20261130 ZJH 这次找到的圆
        qsizetype nScore = 0;   // 20261130 ZJH 它的分：几把卡尺最强的边落在这个圆上
        double dSigma = 0;      // 20261130 ZJH 这次的平滑
        QString strPolarity;    // 20261130 ZJH 这次的极性
    };
    QList<Probe> listProbes;
    qsizetype nBestScore = 0;  // 20261130 ZJH 最高分
    bool bDense = false;       // 20261130 ZJH 有没有哪次是候选边太密
    bool bTried = false;       // 20261130 ZJH 有没有哪个平滑试得了
    const double dProbeHalfWidth = circleProbeWidth((dRIn + dROut) / 2) / 2;
    for (const double dTrySigma : listSigmas) {
        // 20261130 ZJH 平滑比卡尺半长的一半还大：这个环用不了这么大的平滑
        if (!badSigma(dTrySigma, (dROut - dRIn) / 2).isEmpty()) {
            continue;
        }
        bTried = true;
        for (const QString& strTry : listPolarities) {
            Probe probe{{}, 0, dTrySigma, strTry};
            const CircleConsensusState eState =
                metrologyCirclePoints(hoImage, nWidth, nHeight, ptCenter, dRIn, dROut, dArcStart, dArcSpan, nProbe,
                                      dProbeHalfWidth, dTrySigma, dThreshold, strTry, dTol, nProbeNeed, probe.found);
            bDense = bDense || eState == CircleConsensusState::TooDense;
            if (eState != CircleConsensusState::Found) {
                continue;
            }
            probe.nScore = strongestOnCircle(hoImage, nWidth, nHeight, ptCenter, dRIn, dROut, nProbe, dProbeHalfWidth,
                                             dTrySigma, dThreshold, strTry, probe.found.dRow, probe.found.dCol,
                                             probe.found.dRadius, dTol, dArcStart, dArcSpan)
                               .count(true);
            nBestScore = std::max(nBestScore, probe.nScore);
            listProbes.append(probe);
            // 20261130 ZJH 运行时：第一个过关的就用
            if (!bBestOfAll && probe.nScore >= nGate) {
                break;
            }
        }
        if (!bBestOfAll && nBestScore >= nGate) {
            break;
        }
    }
    // 20261130 ZJH 圆环太窄，一个平滑都试不了
    if (!bTried) {
        return CircleSearchState::TooThin;
    }
    // 20261130 ZJH 环里没有成圆的边（凑出来的不算）
    if (nBestScore < nGate) {
        return bDense ? CircleSearchState::TooDense : CircleSearchState::NotFound;
    }
    // 20261130 ZJH 分够最高分九成的里面，取最先试的那次（平滑最小）；运行时最后试的那次就是过关的那次
    const auto itPick = std::find_if(listProbes.begin(), listProbes.end(), [&](const Probe& probe) {
        return bBestOfAll ? probe.nScore >= 0.9 * nBestScore : probe.nScore >= nGate;
    });
    CircleConsensus best = itPick->found;  // 20261130 ZJH 现在的圆（下面一轮轮收紧）
    out.dSigma = itPick->dSigma;
    out.strPolarity = itPick->strPolarity;
    // 20261130 ZJH ② 收紧：圆环挪到找到的圆上，宽度从 ±40 一轮轮收到 ±20，每轮还是用测量模型找。
    // 试过每把只取最强的一条再稳健拟合（不用 RANSAC，一轮 1 ms）：弧外面的卡尺取到的是带子里随便一处的麻点，
    // 现场图上圆心收不准（差 5 px），再按距离剔点又会漂到旁边那圈边上去（半径差 36 px），没用
    double dBand = 40;
    for (int nRound = 0; nRound < 12; ++nRound) {
        // 20261130 ZJH 这一轮的半宽：内圈不能收到圆心里去，也不能比平滑的两倍还窄
        const double dHalf = std::max(std::min(dBand, best.dRadius - 2), 2 * out.dSigma);
        if (!(best.dRadius - dHalf >= 1)) {
            break;  // 20261130 ZJH 圆太小，收不了：就用上一轮的
        }
        CircleConsensus found;
        const CircleConsensusState eState =
            metrologyCirclePoints(hoImage, nWidth, nHeight, QPointF(best.dCol, best.dRow), best.dRadius - dHalf,
                                  best.dRadius + dHalf, dArcStart, dArcSpan, nProbe, circleProbeWidth(best.dRadius) / 2,
                                  out.dSigma, dThreshold, out.strPolarity, dTol, nProbeNeed, found);
        // 20261130 ZJH 收紧以后反而找不到：就用上一轮的
        if (eState != CircleConsensusState::Found) {
            break;
        }
        const double dMove = std::hypot(found.dCol - best.dCol, found.dRow - best.dRow) +
                             std::abs(found.dRadius - best.dRadius);  // 20261130 ZJH 这一轮圆动了多少
        best = found;
        // 20261130 ZJH 已经收到最窄、圆也不动了
        if (dBand <= 20 && dMove < 0.3) {
            break;
        }
        dBand = std::max(20.0, dBand - 10);
    }
    // 20261130 ZJH ③ 把关：收紧的环上，最强的边在圆上的卡尺得连成一段（连着空 4 把算断开，最长的一段至少八分之一圈）。
    // 真的圆弧上一把挨一把都对得上；纯麻点里凑出来的圆，对得上的卡尺是东一把西一把的（用例里纯麻点的图上，
    // 平滑加到 4 ~ 8 倍以后候选边稀了，RANSAC 真能凑出 12 把来）
    const double dHalfLast = std::max(std::min(20.0, best.dRadius - 2), 2 * out.dSigma);
    if (best.dRadius - dHalfLast >= 1) {
        const QList<bool> listHit = strongestOnCircle(
            hoImage, nWidth, nHeight, QPointF(best.dCol, best.dRow), best.dRadius - dHalfLast, best.dRadius + dHalfLast,
            nProbe, circleProbeWidth(best.dRadius) / 2, out.dSigma, dThreshold, out.strPolarity, best.dRow, best.dCol,
            best.dRadius, dTol, dArcStart, dArcSpan);
        constexpr int s_nBreak = 4;  // 20261130 ZJH 连着空这么多把算断开
        // 20261130 ZJH 整圈：从一个断开处后面起数（没有断开处就是一整段）；一段弧：从头数
        int nFrom = 0;
        bool bBroken = !bFullCircle;
        for (int i = 0, nMiss = 0; bFullCircle && i < 2 * nProbe && !bBroken; ++i) {
            if (listHit[i % nProbe]) {
                bBroken = nMiss >= s_nBreak;
                nFrom = bBroken ? i % nProbe : 0;
                nMiss = 0;
            } else {
                ++nMiss;
            }
        }
        qsizetype nLongest = bBroken ? 0 : listHit.count(true);  // 20261130 ZJH 最长一段里几把在圆上
        for (int k = 0, nMiss = 0, nRun = 0; bBroken && k < nProbe; ++k) {
            if (listHit[(nFrom + k) % nProbe]) {
                nRun = nMiss >= s_nBreak ? 1 : nRun + 1;
                nMiss = 0;
                nLongest = std::max<qsizetype>(nLongest, nRun);
            } else {
                ++nMiss;
            }
        }
        if (nLongest < nGate) {
            return bDense ? CircleSearchState::TooDense : CircleSearchState::NotFound;
        }
    }
    out.found = best;
    return CircleSearchState::Found;
}

// 20261130 ZJH 圆已经找到了，精量：卡尺放在这个圆上（垂直于它，两边各 dHalf），每把在离圆 dTol 以内、合乎极性的边里
// 取最强的一条（没有就不取）。和测量模型“采用的边点”一个意思，只是圆是定好的、不用再 RANSAC
// 参数: dRow / dCol / dRadius - 找到的圆；dArcStart / dArcSpan / nCalipers - 卡尺放哪、放几把
// 输出: out - 取到的边点（按卡尺顺序）、没量的卡尺数（出图）、量了几把
void edgesOnCircle(const HImage& hoImage, int nWidth, int nHeight, double dRow, double dCol, double dRadius,
                   double dHalf, double dArcStart, double dArcSpan, int nCalipers, double dHalfWidth, double dSigma,
                   double dThreshold, const QString& strPolarity, double dTol, CircleConsensus& out) {
    out = {};
    out.dRow = dRow;
    out.dCol = dCol;
    out.dRadius = dRadius;
    const bool bFullCircle = dArcSpan >= 359.999;  // 20261130 ZJH 整圈：首尾不重复；一段弧首尾都放
    for (int i = 0; i < nCalipers; ++i) {
        const double dPhi =
            dArcStart + (bFullCircle ? 360.0 * i / nCalipers : dArcSpan * i / std::max(1, nCalipers - 1));
        const QPointF ptCal = QPointF(dCol, dRow) + dirOf(dPhi) * dRadius;
        CaliperScan scan;
        // 20261130 ZJH 出图的不量
        if (!scanCaliper(hoImage, nWidth, nHeight, ptCal.x(), ptCal.y(), dPhi, dHalf, dHalfWidth, dSigma, dThreshold,
                         scan)) {
            ++out.nOutside;
            continue;
        }
        ++out.nMeasured;
        int nBest = -1;  // 20261130 ZJH 离圆 dTol 以内最强的那条
        for (int k = 0; k < scan.listEdges.size(); ++k) {
            const EdgePoint& edge = scan.listEdges[k];
            if (polarityAccepts(strPolarity, edge.dAmp) &&
                std::abs(std::hypot(edge.dX - dCol, edge.dY - dRow) - dRadius) <= dTol &&
                (nBest < 0 || std::abs(edge.dAmp) > std::abs(scan.listEdges[nBest].dAmp))) {
                nBest = k;
            }
        }
        if (nBest >= 0) {
            out.htRows.Append(scan.listEdges[nBest].dY);
            out.htCols.Append(scan.listEdges[nBest].dX);
        }
    }
}

// 20261119 ZJH 一条横穿卡尺的短线：标出采用的边
// 20261122 ZJH bLine 为真时沿边的方向（卡尺的法向）画成贯穿整张图的直线（nWidth、nHeight 是图的大小）
Graphic edgeMark(const EdgePoint& edge, double dAngleDeg, double dHalfWidth, bool bLine = false, int nWidth = 0,
                 int nHeight = 0) {
    const QPointF ptN = normalOf(dAngleDeg);
    const QPointF ptEdge(edge.dX, edge.dY);  // 20261122 ZJH 采用的边点
    Graphic graphic;
    graphic.eKind = Graphic::Kind::Line;
    graphic.pt1 = ptEdge - ptN * (dHalfWidth + 4);
    graphic.pt2 = ptEdge + ptN * (dHalfWidth + 4);
    // 20261122 ZJH 画成直线：裁到图里；裁不了（图外）照画短线
    if (bLine) {
        QPointF ptFrom, ptTo;
        if (clipLineToImage(ptEdge, ptN, nWidth, nHeight, ptFrom, ptTo)) {
            graphic.pt1 = ptFrom;
            graphic.pt2 = ptTo;
        }
    }
    return graphic;
}

// 20261122 ZJH 一个卡尺里多个点拟合出的一条边
struct FittedEdge {
    bool bOk = false;   // 20261122 ZJH 拟合成了
    double dAlong = 0;  // 20261122 ZJH 这条边和卡尺中线的交点离卡尺中心多远（沿卡尺方向，带正负）
    QPointF ptOnAxis;   // 20261122 ZJH 交点（图上）
    QPointF ptDir;      // 20261122 ZJH 边的方向（单位向量）
};

// 20261122 ZJH 几个边点稳健拟合（Tukey，偏得远的点剔掉）成一条边，求它和卡尺中线（过 ptCenter、方向 ptU）的交点
// 参数: listPoints - 边点（图上，至少 2 个）; ptCenter - 卡尺中心; ptU - 卡尺方向（单位向量）
// 返回: 拟合结果；点不够、边和卡尺方向平行（交不上）时 bOk 为假
FittedEdge fitEdge(const QList<QPointF>& listPoints, const QPointF& ptCenter, const QPointF& ptU) {
    FittedEdge fitted;
    if (listPoints.size() < 2) {
        return fitted;  // 20261122 ZJH 两点才定一条线
    }
    HTuple htRows, htCols;
    for (const QPointF& pt : listPoints) {
        htRows.Append(pt.y());
        htCols.Append(pt.x());
    }
    HXLDCont hoContour;
    hoContour.GenContourPolygonXld(htRows, htCols);
    double dRb = 0, dCb = 0, dRe = 0, dCe = 0, dNr = 0, dNc = 0, dDist = 0;
    hoContour.FitLineContourXld("tukey", -1, 0, 5, 2, &dRb, &dCb, &dRe, &dCe, &dNr, &dNc, &dDist);
    // 20261122 ZJH 直线 dNr·行 + dNc·列 = dDist 和中线 ptCenter + t·ptU 的交点
    const double dDen = dNr * ptU.y() + dNc * ptU.x();
    if (std::abs(dDen) < 1e-6) {
        return fitted;  // 20261122 ZJH 边和卡尺方向平行，交不上
    }
    fitted.dAlong = (dDist - dNr * ptCenter.y() - dNc * ptCenter.x()) / dDen;
    fitted.ptOnAxis = ptCenter + ptU * fitted.dAlong;
    const double dLen = std::hypot(dCe - dCb, dRe - dRb);
    fitted.ptDir = dLen > 0 ? QPointF((dCe - dCb) / dLen, (dRe - dRb) / dLen) : QPointF(-ptU.y(), ptU.x());
    fitted.bOk = true;
    return fitted;
}

// 20261122 ZJH 自动剔离群点：各点沿卡尺方向的位置和中位数比，偏出 max(1.5 像素, 3 倍稳健标准差) 的算离群。
// 拟合（Tukey）挡不住扎堆的离群点：6 个点里一头 2 个偏 9 像素，拟合线被拽歪、位置偏 3.5 像素；中位数不怕（不到一半就行）
// 参数: listPoints - 边点; ptCenter、ptU - 卡尺中心和方向
// 返回: 每个点是不是离群；剔完剩不到 2 个时一个都不剔
QList<bool> medianOutliers(const QList<QPointF>& listPoints, const QPointF& ptCenter, const QPointF& ptU) {
    QList<bool> listOut(listPoints.size(), false);
    if (listPoints.size() < 3) {
        return listOut;  // 20261122 ZJH 两个点分不出谁离群
    }
    const auto median = [](QList<double> listValues) {
        std::sort(listValues.begin(), listValues.end());
        const qsizetype n = listValues.size();
        return n % 2 ? listValues[n / 2] : (listValues[n / 2 - 1] + listValues[n / 2]) / 2;
    };
    QList<double> listPos;  // 20261122 ZJH 各点沿卡尺方向的位置
    for (const QPointF& pt : listPoints) {
        listPos.append(QPointF::dotProduct(pt - ptCenter, ptU));
    }
    const double dMed = median(listPos);
    QList<double> listDev;  // 20261122 ZJH 各点离中位数多远
    for (double dPos : listPos) {
        listDev.append(std::abs(dPos - dMed));
    }
    const double dLimit = std::max(1.5, 3 * 1.4826 * median(listDev));  // 20261122 ZJH 离群门限（像素）
    int nOut = 0;
    for (int i = 0; i < listPos.size(); ++i) {
        listOut[i] = listDev[i] > dLimit;
        nOut += listOut[i] ? 1 : 0;
    }
    if (listPoints.size() - nOut < 2) {
        return QList<bool>(listPoints.size(), false);
    }
    return listOut;
}

// 20261122 ZJH 忽略离群点：先拿全部点拟合，离拟合边最远的 nIgnore 个点标成忽略，剩下的再拟合一次
// 参数: listPoints - 边点; nIgnore - 忽略几个; ptCenter、ptU - 卡尺中心和方向; listIgnored - 输出，每个点是否被忽略
// 返回: 剩下的点拟合出的边（nIgnore 为 0 时就是全部点拟合的）
FittedEdge fitEdgeIgnoring(const QList<QPointF>& listPoints, int nIgnore, const QPointF& ptCenter, const QPointF& ptU,
                           QList<bool>& listIgnored) {
    listIgnored = QList<bool>(listPoints.size(), false);
    const FittedEdge first = fitEdge(listPoints, ptCenter, ptU);
    if (nIgnore <= 0 || !first.bOk) {
        return first;
    }
    // 20261122 ZJH 每个点到拟合边的距离，按远近排
    QList<QPair<double, int>> listDist;
    for (int i = 0; i < listPoints.size(); ++i) {
        const QPointF ptRel = listPoints[i] - first.ptOnAxis;
        listDist.append({std::abs(ptRel.x() * first.ptDir.y() - ptRel.y() * first.ptDir.x()), i});
    }
    std::sort(listDist.begin(), listDist.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (int k = 0; k < nIgnore && k < listDist.size(); ++k) {
        listIgnored[listDist[k].second] = true;
    }
    QList<QPointF> listKept;  // 20261122 ZJH 剩下的点
    for (int i = 0; i < listPoints.size(); ++i) {
        if (!listIgnored[i]) {
            listKept.append(listPoints[i]);
        }
    }
    return fitEdge(listKept, ptCenter, ptU);
}

// 20261122 ZJH 拟合出的边画成线段（横跨卡尺宽度、两头各多 4 像素）或贯穿整张图的直线
Graphic fittedEdgeMark(const FittedEdge& edge, double dHalfWidth, bool bLine, int nWidth, int nHeight) {
    Graphic graphic;
    graphic.eKind = Graphic::Kind::Line;
    graphic.pt1 = edge.ptOnAxis - edge.ptDir * (dHalfWidth + 4);
    graphic.pt2 = edge.ptOnAxis + edge.ptDir * (dHalfWidth + 4);
    if (bLine) {
        QPointF ptFrom, ptTo;
        if (clipLineToImage(edge.ptOnAxis, edge.ptDir, nWidth, nHeight, ptFrom, ptTo)) {
            graphic.pt1 = ptFrom;
            graphic.pt2 = ptTo;
        }
    }
    return graphic;
}

// 20261119 ZJH 极性选项（卡尺、找线：单边的方向；边对：亮带 / 暗带）
QStringList polarityOptions() {
    return {QStringLiteral("light"), QStringLiteral("dark"), QStringLiteral("any")};
}

}  // namespace

// ================================================================ 卡尺

// 20261119 ZJH 参数声明
QList<ParamDecl> CaliperTool::params() const {
    return {
        {QStringLiteral("frame"),
         QStringLiteral("跟随"),
         QStringLiteral("框跟着哪个定位工具走（自动定，不用改）"),
         QString(),
         ParamKind::Geometry,
         JsonNode::string(QStringLiteral("image")),
         0,
         0,
         {}},
        {QStringLiteral("x"),
         QStringLiteral("中心 X"),
         QStringLiteral("卡尺中心"),
         QStringLiteral("px"),
         ParamKind::Geometry,
         JsonNode::number(450),
         0,
         0,
         {}},
        {QStringLiteral("y"),
         QStringLiteral("中心 Y"),
         QStringLiteral("卡尺中心"),
         QStringLiteral("px"),
         ParamKind::Geometry,
         JsonNode::number(290),
         0,
         0,
         {}},
        {QStringLiteral("angle"),
         QStringLiteral("角度"),
         QStringLiteral("卡尺量的方向，箭头方向"),
         QStringLiteral("°"),
         ParamKind::Number,
         JsonNode::number(0),
         -180,
         180,
         {}},
        {QStringLiteral("halfLen"),
         QStringLiteral("半长"),
         QStringLiteral("卡尺沿量的方向的一半长度"),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(60),
         3,
         5000,
         {}},
        {QStringLiteral("width"),
         QStringLiteral("宽度"),
         QStringLiteral(
             "卡尺横向宽度，越宽越抗噪；在图上拖长边中间的圆点改；取点数大于 1 时这几个点就在这个宽度上排开"),
         QStringLiteral("px"),
         ParamKind::Geometry,  // 20261122 ZJH 用户 2026-11-22 定：宽度只在图上拖（长边中间的圆点），右栏不出格子

         JsonNode::number(10),
         1,
         2000,
         {}},
        // 20261122 ZJH 用户 2026-11-22 要：单个点有找偏的风险，一个卡尺里取多个点
        {QStringLiteral("pointCount"),
         QStringLiteral("取点数"),
         QStringLiteral(
             "1：整个宽度合起来取一个边点（原来的做法）；大于 1：宽度分成这么多段各取一个边点，拟合成一条边，"
             "偏得远的点自动剔掉（毛刺、脏点只影响个别点）；每段至少 3 "
             "像素，宽度不够先把卡尺拉宽；取到的点不到一半报没找到"),
         QString(),
         ParamKind::Integer,
         JsonNode::number(1),
         1,
         50,
         {}},
        // 20261122 ZJH 用户 2026-11-22 要：剔除离群点，右栏能设忽略几个
        {QStringLiteral("ignoreCount"),
         QStringLiteral("忽略点数"),
         QStringLiteral(
             "取点数大于 1 时用：先自动剔掉沿卡尺方向和多数点差得远的点（离群点），再拿剩下的拟合一条边，"
             "离它最远的这么多个点也不参与计算，剩下的再拟合一次；不参与计算的点画成红色。0 = 只自动剔离群点"),
         QString(),
         ParamKind::Integer,
         JsonNode::number(0),
         0,
         49,
         {}},
        {QStringLiteral("mode"),
         QStringLiteral("找什么"),
         QStringLiteral("边对：找一对边量宽度；单边：找一条边量位置"),
         QString(),
         ParamKind::Choice,
         JsonNode::string(QStringLiteral("pair")),
         0,
         0,
         {QStringLiteral("pair"), QStringLiteral("single")},
         {QStringLiteral("边对（量宽度）"), QStringLiteral("单边（量位置）")}},
        {QStringLiteral("polarity"),
         QStringLiteral("极性"),
         QStringLiteral("边对时是亮带还是暗带；单边时沿卡尺方向是由暗变亮还是由亮变暗；都行 = 不管"),
         QString(),
         ParamKind::Choice,
         JsonNode::string(QStringLiteral("light")),
         0,
         0,
         polarityOptions(),
         {QStringLiteral("亮（亮带 / 由暗变亮）"), QStringLiteral("暗（暗带 / 由亮变暗）"), QStringLiteral("都行")}},
        // 20261127 ZJH 加“亮到几成”（用户 2026-11-27 定）：两条边连成一个坡时按边强度只找得到一条
        {QStringLiteral("edgeSelect"),
         QStringLiteral("取哪条边"),
         QStringLiteral(
             "单边时用：最强的一条、沿卡尺方向的第一条、最后一条（旁边有更强的干扰边时选第一条 / 最后一条）；"
             "亮到几成：不找灰度变化最快的地方，沿箭头方向取灰度第一次亮到几成的地方"
             "（边很糊、两条挨着的边连成了一个坡时用它：两把卡尺一把取坡脚、一把取坡顶）"),
         QString(),
         ParamKind::Choice,
         JsonNode::string(QStringLiteral("strongest")),
         0,
         0,
         caliperEdgeSelectOptions(),
         {QStringLiteral("最强"), QStringLiteral("第一条"), QStringLiteral("最后一条"), QStringLiteral("亮到几成")}},
        {QStringLiteral("edgeLevel"),
         QStringLiteral("亮到几成"),
         QStringLiteral(
             "取边选“亮到几成”时用：沿箭头方向从暗到亮这一段里，亮到百分之多少的地方算边；"
             "50 = 明暗正中间，小 = 靠暗的一头（坡脚），大 = 靠亮的一头（坡顶）。极性由亮变暗时是“暗下去百分之多少”，"
             "极性选都行时软件看卡尺两头哪头亮。卡尺两头要各伸进暗处和亮处一段，边别贴着卡尺的头"),
         QStringLiteral("%"),
         ParamKind::Number,
         JsonNode::number(50),
         1,
         99,
         {},
         {},
         false,
         QStringLiteral("edgeSelect=level")},
        {QStringLiteral("pairSelect"),
         QStringLiteral("取哪对边"),
         QStringLiteral("边对时用：最强的一对（同样强时窄的优先）、最靠前的一对、最靠后的一对、最宽的一对"),
         QString(),
         ParamKind::Choice,
         JsonNode::string(QStringLiteral("strongest")),
         0,
         0,
         {QStringLiteral("strongest"), QStringLiteral("first"), QStringLiteral("last"), QStringLiteral("widest")},
         {QStringLiteral("最强"), QStringLiteral("最靠前"), QStringLiteral("最靠后"), QStringLiteral("最宽")}},
        // 20261122 ZJH 用户 2026-11-22 要：卡尺找到的边能画成直线（整图缩着看时短线段看不见、看不出边的走向）
        {QStringLiteral("edgeDisplay"),
         QStringLiteral("找到的边画成"),
         QStringLiteral(
             "线段：只在卡尺宽度上画一小段；直线：顺着边的方向画一条贯穿整张图的直线。只改画法，不改量出来的数"),
         QString(),
         ParamKind::Choice,
         JsonNode::string(QStringLiteral("segment")),
         0,
         0,
         {QStringLiteral("segment"), QStringLiteral("line")},
         {QStringLiteral("线段"), QStringLiteral("直线")}},
        {QStringLiteral("threshold"),
         QStringLiteral("边强度"),
         QStringLiteral("灰度变化小于它的不算边；取边选“亮到几成”时是卡尺两头亮暗至少差这么多才算有边"),
         QString(),
         ParamKind::Number,
         JsonNode::number(20),
         1,
         255,
         {}},
        {QStringLiteral("sigma"),
         QStringLiteral("平滑"),
         QStringLiteral("找边前的平滑程度，噪声大时加大；不能超过半长的一半"),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(1.0),
         0.4,
         25,
         {}},
    };
}

// 20261119 ZJH 输出项
QList<ItemDecl> CaliperTool::items() const {
    return {{QStringLiteral("width"), QStringLiteral("宽度"), QStringLiteral("px")},
            {QStringLiteral("position"), QStringLiteral("位置"), QStringLiteral("px")},
            {QStringLiteral("edgeCount"), QStringLiteral("边数"), QString()},
            {QStringLiteral("points"), QStringLiteral("边点数"), QString()}};  // 20261122 ZJH 取点数大于 1 时才出
}

// 20261119 ZJH 按钮
QList<ToolAction> CaliperTool::actions() const {
    return {{QStringLiteral("autopair"), QStringLiteral("自动找最强边对"),
             QStringLiteral("在钉住的图上沿卡尺方向扫一遍，把卡尺压到最强的一对边上（按极性找亮带或暗带）")}};
}

// 20261119 ZJH 运行
ToolResult CaliperTool::run(const ToolContext& ctx, const ParamSet& params) {
    ToolResult result = guardedHalcon([&]() -> ToolResult {
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult result;
        // 20261119 ZJH 没图
        if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
            return result;
        }
        const PlacedPoint pt =
            toImage(framePose(ctx, params), params.number("x"), params.number("y"), params.number("angle"));
        const double dHalfLen = params.number(QStringLiteral("halfLen"), 60);
        const double dHalfWidth = params.number(QStringLiteral("width"), 10) / 2.0;
        const double dSigma = params.number(QStringLiteral("sigma"), 1.0);
        const double dThreshold = params.number(QStringLiteral("threshold"), 20);
        // 20261120 ZJH 选项值不认识、平滑比半长的一半还大：明确说
        for (const QString& strBad : {badChoice(params, this->params()), badSigma(dSigma, dHalfLen)}) {
            if (!strBad.isEmpty()) {
                return ToolResult::failure(tool_status::s_nCalcFailed, strBad);
            }
        }
        CaliperScan scan;
        // 20261119 ZJH 卡尺出图
        if (!scanCaliper(hoImage, nWidth, nHeight, pt.dX, pt.dY, pt.dAngleDeg, dHalfLen, dHalfWidth, dSigma, dThreshold,
                         scan)) {
            return ToolResult::failure(tool_status::s_nOutOfImage, QStringLiteral("卡尺跑到图外面了"));
        }
        result.listProfile = scan.listProfile;
        for (const EdgePoint& edge : scan.listEdges) {
            result.listEdgeCandidates.append(edge.dPos);
        }
        const QString strPolarity = params.text(QStringLiteral("polarity"), QStringLiteral("light"));
        // 20261122 ZJH 找到的边画成直线（贯穿整张图）还是线段
        const bool bEdgeLine =
            params.text(QStringLiteral("edgeDisplay"), QStringLiteral("segment")) == QStringLiteral("line");
        const bool bSingle = params.text(QStringLiteral("mode")) == QStringLiteral("single");  // 20261122 ZJH 单边
        // 20261127 ZJH 单边按“亮到几成”取：不看边强度，看灰度曲线第一次亮到几成的地方
        const bool bLevel = bSingle && params.text(QStringLiteral("edgeSelect"), QStringLiteral("strongest")) ==
                                           QStringLiteral("level");
        const double dLevel = params.number(QStringLiteral("edgeLevel"), 50) / 100.0;  // 20261127 ZJH 几成（0~1）
        // 20261127 ZJH 评审改：手改方案文件填了 1 ~ 99 以外的数：明确说（界面的格子本来就填不进去）
        if (bLevel && (dLevel < 0.01 || dLevel > 0.99)) {
            return ToolResult::failure(tool_status::s_nCalcFailed,
                                       QStringLiteral("「亮到几成」要在 1 ~ 99 之间，现在是 %1").arg(dLevel * 100));
        }
        // 20261122 ZJH 取点数大于 1：宽度分成 N 段各取一个边点（边对取一对），稳健拟合成边，量交点
        const int nPoints = std::clamp(static_cast<int>(params.number(QStringLiteral("pointCount"), 1)), 1, 50);
        // 20261122 ZJH 每段不到 3 像素：单像素条的灰度噪声大、点散，拟合出的边会歪（用户软件里宽度 10 取 20 个点，
        // 边拟合成了斜线）。不悄悄减点，明确报，说怎么改
        constexpr double s_dMinStripPx = 3.0;
        if (nPoints > 1 && 2 * dHalfWidth / nPoints < s_dMinStripPx) {
            return ToolResult::failure(
                tool_status::s_nCalcFailed,
                QStringLiteral("取点数 %1 太多：宽度 %2 像素分成 %1 段，每段不到 %3 像素，点会很散、拟合出的边会歪；"
                               "把宽度加大到 %4 以上（图上拖卡尺侧边中间的圆点），或者把取点数减到 %5")
                    .arg(nPoints)
                    .arg(2 * dHalfWidth, 0, 'f', 0)
                    .arg(s_dMinStripPx, 0, 'f', 0)
                    .arg(std::ceil(nPoints * s_dMinStripPx), 0, 'f', 0)
                    .arg(std::max(1, static_cast<int>(2 * dHalfWidth / s_dMinStripPx))));
        }
        if (nPoints > 1) {
            const QPointF ptCenter(pt.dX, pt.dY);                         // 20261122 ZJH 卡尺中心
            const QPointF ptU = dirOf(pt.dAngleDeg);                      // 20261122 ZJH 卡尺方向
            const QPointF ptN = normalOf(pt.dAngleDeg);                   // 20261122 ZJH 横向（各段沿它排开）
            const double dSubHalf = std::max(0.5, dHalfWidth / nPoints);  // 20261122 ZJH 每段的半宽
            QList<QPointF> listA, listB;  // 20261122 ZJH 各段取到的边点（边对时 A 是前一条、B 是后一条）
            int nOutside = 0;             // 20261122 ZJH 出图的段
            for (int k = 0; k < nPoints; ++k) {
                const double dS = -dHalfWidth + 2 * dHalfWidth * (k + 0.5) / nPoints;  // 20261122 ZJH 这一段的横向偏移
                const QPointF ptSub = ptCenter + ptN * dS;
                CaliperScan scanSub;
                if (!scanCaliper(hoImage, nWidth, nHeight, ptSub.x(), ptSub.y(), pt.dAngleDeg, dHalfLen, dSubHalf,
                                 dSigma, dThreshold, scanSub)) {
                    ++nOutside;
                    continue;
                }
                if (bLevel) {
                    // 20261127 ZJH 这一段上亮到几成的地方：从这一段的起点沿卡尺方向量过去
                    if (const std::optional<double> optPos =
                            levelEdgePos(scanSub, strPolarity, dLevel, dSigma, dThreshold)) {
                        listA.append(profilePoint(scanSub, ptSub.x(), ptSub.y(), pt.dAngleDeg, *optPos));
                    }
                } else if (bSingle) {
                    const int nEdge = pickEdge(scanSub, strPolarity,
                                               params.text(QStringLiteral("edgeSelect"), QStringLiteral("strongest")));
                    if (nEdge >= 0) {
                        listA.append(QPointF(scanSub.listEdges[nEdge].dX, scanSub.listEdges[nEdge].dY));
                    }
                } else {
                    const EdgePair pairSub = pickPair(
                        scanSub, strPolarity, params.text(QStringLiteral("pairSelect"), QStringLiteral("strongest")));
                    if (pairSub.nFirst >= 0) {
                        listA.append(
                            QPointF(scanSub.listEdges[pairSub.nFirst].dX, scanSub.listEdges[pairSub.nFirst].dY));
                        listB.append(
                            QPointF(scanSub.listEdges[pairSub.nSecond].dX, scanSub.listEdges[pairSub.nSecond].dY));
                    }
                }
            }
            // 20261122 ZJH 整个卡尺都在图外
            if (nOutside == nPoints) {
                return ToolResult::failure(tool_status::s_nOutOfImage, QStringLiteral("卡尺跑到图外面了"));
            }
            const int nNeed = std::max(2, (nPoints + 1) / 2);  // 20261122 ZJH 至少取到一半
            const QString strWhat = bSingle ? QStringLiteral("边") : QStringLiteral("边对");
            if (listA.size() < nNeed) {
                // 20261127 ZJH 按亮到几成取的：原因看整把卡尺的灰度曲线（两头差多少、极性反没反）
                QString strLevelWhy;
                if (bLevel) {
                    levelEdgePos(scan, strPolarity, dLevel, dSigma, dThreshold, &strLevelWhy);
                }
                result.nStatus = tool_status::s_nNotFound;
                result.strReason = QStringLiteral("取到的%1太少（%2/%3，要 %4 个）：%5")
                                       .arg(strWhat)
                                       .arg(listA.size())
                                       .arg(nPoints)
                                       .arg(nNeed)
                                       .arg(!strLevelWhy.isEmpty() ? strLevelWhy
                                            : listA.isEmpty() && !bLevel
                                                ? noEdgeReason(scan, dThreshold, strWhat)
                                                : QStringLiteral("把边强度调低，或者把卡尺挪正、宽度收窄到边上"));
                return result;
            }
            // 20261122 ZJH 先按中位数自动剔离群点，再按「忽略点数」忽略离拟合边最远的几个；剩不到 2 个明确报
            const int nIgnore = std::max(0, static_cast<int>(params.number(QStringLiteral("ignoreCount"), 0)));
            // 20261122 ZJH 一条边：自动剔、忽略、拟合；listRejected 输出每个点有没有被剔掉（画红用），nKept 输出用了几个
            const auto fitOne = [&](const QList<QPointF>& listPts, QList<bool>& listRejected, int& nKept) {
                listRejected = medianOutliers(listPts, ptCenter, ptU);
                QList<QPointF> listKept;   // 20261122 ZJH 自动剔完剩下的
                QList<int> listKeptIndex;  // 20261122 ZJH 它们在原来列表里的序号
                for (int i = 0; i < listPts.size(); ++i) {
                    if (!listRejected[i]) {
                        listKept.append(listPts[i]);
                        listKeptIndex.append(i);
                    }
                }
                nKept = static_cast<int>(listKept.size()) - nIgnore;
                if (nKept < 2) {
                    return FittedEdge{};
                }
                QList<bool> listIgnored;
                const FittedEdge edge = fitEdgeIgnoring(listKept, nIgnore, ptCenter, ptU, listIgnored);
                for (int k = 0; k < listIgnored.size(); ++k) {
                    if (listIgnored[k]) {
                        listRejected[listKeptIndex[k]] = true;
                    }
                }
                return edge;
            };
            QList<bool> listIgnoredA, listIgnoredB;  // 20261122 ZJH 各点是否被剔掉
            int nKeptA = 0, nKeptB = 0;              // 20261122 ZJH 最后用了几个点
            const FittedEdge edgeA = fitOne(listA, listIgnoredA, nKeptA);
            const FittedEdge edgeB = bSingle ? FittedEdge{} : fitOne(listB, listIgnoredB, nKeptB);
            if (nKeptA < 2 || (!bSingle && nKeptB < 2)) {
                return ToolResult::failure(tool_status::s_nCalcFailed,
                                           QStringLiteral("忽略点数 %1 太多：取到 %2 个点，自动剔掉离群的以后，"
                                                          "再忽略 %1 个剩不到 2 个；把忽略点数减小，或者加大取点数")
                                               .arg(nIgnore)
                                               .arg(listA.size()));
            }
            if (!edgeA.bOk || (!bSingle && !edgeB.bOk)) {
                return ToolResult::failure(tool_status::s_nNotFound,
                                           QStringLiteral("取到的点拟合不出和卡尺相交的边（边和卡尺方向差不多平行）"));
            }
            // 20261122 ZJH 各段的边点画小十字（看得出每个点取在哪）；剔掉的（离群、忽略）画成不合格色（红）
            const auto drawPoints = [&](const QList<QPointF>& listPts, const QList<bool>& listIgnored) {
                for (int i = 0; i < listPts.size(); ++i) {
                    Graphic cross;
                    cross.eKind = Graphic::Kind::Cross;
                    cross.pt1 = listPts[i];
                    cross.dRadius = 2;
                    cross.bOk = !(i < listIgnored.size() && listIgnored[i]);
                    result.listGraphics.append(cross);
                }
            };
            drawPoints(listA, listIgnoredA);
            drawPoints(listB, listIgnoredB);
            result.listGraphics.append(fittedEdgeMark(edgeA, dHalfWidth, bEdgeLine, nWidth, nHeight));
            if (bSingle) {
                result.listEdgeChosen.append(edgeA.dAlong + dHalfLen);
                result.listItems.append(
                    {QStringLiteral("position"), edgeA.dAlong, true, QStringLiteral("位置"), QStringLiteral("px")});
                result.measured = Pose2D{edgeA.ptOnAxis.x(), edgeA.ptOnAxis.y(), pt.dAngleDeg};
            } else {
                result.listGraphics.append(fittedEdgeMark(edgeB, dHalfWidth, bEdgeLine, nWidth, nHeight));
                result.listEdgeChosen = {edgeA.dAlong + dHalfLen, edgeB.dAlong + dHalfLen};
                result.listItems.append({QStringLiteral("width"), edgeB.dAlong - edgeA.dAlong, true,
                                         QStringLiteral("宽度"), QStringLiteral("px")});
                result.listItems.append({QStringLiteral("position"), (edgeA.dAlong + edgeB.dAlong) / 2, true,
                                         QStringLiteral("位置"), QStringLiteral("px")});
                const QPointF ptMid = (edgeA.ptOnAxis + edgeB.ptOnAxis) / 2;
                result.measured = Pose2D{ptMid.x(), ptMid.y(), pt.dAngleDeg};
            }
            // 20261126 ZJH 几何结果的线沿拟合出的边（边对取两条边方向的平均）
            {
                QPointF ptDir = edgeA.ptDir;
                if (!bSingle) {
                    // 20261126 ZJH 两条边方向可能反着，先对齐再平均
                    const QPointF ptDirB =
                        QPointF::dotProduct(edgeA.ptDir, edgeB.ptDir) < 0 ? -edgeB.ptDir : edgeB.ptDir;
                    ptDir = (edgeA.ptDir + ptDirB) / 2;
                }
                const double dLen = std::hypot(ptDir.x(), ptDir.y());
                const QPointF ptOn(result.measured->dX, result.measured->dY);
                if (dLen > 1e-9) {
                    const QPointF ptHalf = ptDir / dLen * std::max(1.0, dHalfWidth);
                    result.geo.optLine = QLineF(ptOn - ptHalf, ptOn + ptHalf);
                }
            }
            // 20261122 ZJH 取到几个点（缺省不判）
            result.listItems.append({QStringLiteral("points"), static_cast<double>(nKeptA), true,
                                     QStringLiteral("边点数"), QString(), false});  // 20261122 ZJH 参与计算的点数
            return result;
        }
        // 20261127 ZJH 单边按亮到几成取：没有现成的边点，按离起点的距离算出图上的点，后面和按边强度取的一样处理
        EdgePoint edgeByLevel;
        if (bLevel) {
            QString strWhy;
            const std::optional<double> optPos = levelEdgePos(scan, strPolarity, dLevel, dSigma, dThreshold, &strWhy);
            // 20261127 ZJH 没有像样的明暗变化、极性反了、起点没伸进暗处：明确报
            if (!optPos) {
                result.nStatus = tool_status::s_nNotFound;
                result.strReason = strWhy;
                return result;
            }
            const QPointF ptEdge = profilePoint(scan, pt.dX, pt.dY, pt.dAngleDeg, *optPos);
            // 20261127 ZJH 离卡尺起点多远：和按边强度取的边一样，拿图上的点往卡尺方向上投
            edgeByLevel.dPos = QPointF::dotProduct(ptEdge - QPointF(pt.dX, pt.dY), dirOf(pt.dAngleDeg)) + dHalfLen;
            edgeByLevel.dX = ptEdge.x();
            edgeByLevel.dY = ptEdge.y();
        }
        // 20261119 ZJH 单边：按取边规则挑一条，量它离卡尺中心的位置
        if (bSingle) {
            const int nEdge = bLevel ? -1
                                     : pickEdge(scan, strPolarity,
                                                params.text(QStringLiteral("edgeSelect"), QStringLiteral("strongest")));
            if (!bLevel && nEdge < 0) {
                result.nStatus = tool_status::s_nNotFound;
                result.strReason = noEdgeReason(scan, dThreshold, QStringLiteral("边"));
                return result;
            }
            const EdgePoint& edge = bLevel ? edgeByLevel : scan.listEdges[nEdge];
            result.listEdgeChosen.append(edge.dPos);
            result.listItems.append(
                {QStringLiteral("position"), edge.dPos - dHalfLen, true, QStringLiteral("位置"), QStringLiteral("px")});
            result.listGraphics.append(edgeMark(edge, pt.dAngleDeg, dHalfWidth, bEdgeLine, nWidth, nHeight));
            // 20261120 ZJH 卡尺上一共几条边（缺省不判）
            result.listItems.append({QStringLiteral("edgeCount"), static_cast<double>(scan.listEdges.size()), true,
                                     QStringLiteral("边数"), QString(), false});
            result.measured = Pose2D{edge.dX, edge.dY, pt.dAngleDeg};  // 20261122 ZJH 采用的边点和卡尺方向（测距用）
            return result;
        }
        // 20261119 ZJH 边对：按取对规则挑一对，量宽度
        const EdgePair pair =
            pickPair(scan, strPolarity, params.text(QStringLiteral("pairSelect"), QStringLiteral("strongest")));
        if (pair.nFirst < 0) {
            result.nStatus = tool_status::s_nNotFound;
            result.strReason = noEdgeReason(scan, dThreshold, QStringLiteral("边对"));
            return result;
        }
        const EdgePoint& edgeA = scan.listEdges[pair.nFirst];
        const EdgePoint& edgeB = scan.listEdges[pair.nSecond];
        result.listEdgeChosen = {edgeA.dPos, edgeB.dPos};
        result.listItems.append(
            {QStringLiteral("width"), edgeB.dPos - edgeA.dPos, true, QStringLiteral("宽度"), QStringLiteral("px")});
        result.listItems.append({QStringLiteral("position"), (edgeA.dPos + edgeB.dPos) / 2.0 - dHalfLen, true,
                                 QStringLiteral("位置"), QStringLiteral("px")});
        // 20261120 ZJH 卡尺上一共几条边（缺省不判）：多出来的边说明有毛刺、脏点
        result.listItems.append({QStringLiteral("edgeCount"), static_cast<double>(scan.listEdges.size()), true,
                                 QStringLiteral("边数"), QString(), false});
        result.listGraphics.append(edgeMark(edgeA, pt.dAngleDeg, dHalfWidth, bEdgeLine, nWidth, nHeight));
        result.listGraphics.append(edgeMark(edgeB, pt.dAngleDeg, dHalfWidth, bEdgeLine, nWidth, nHeight));
        // 20261122 ZJH 两条边的中点和卡尺方向（测距用）
        result.measured = Pose2D{(edgeA.dX + edgeB.dX) / 2, (edgeA.dY + edgeB.dY) / 2, pt.dAngleDeg};
        return result;
    });
    // 20261126 ZJH 几何结果（几何运算用）：点 = 采用的边点（边对取中点）；线 = 过这个点、沿边的方向，长一个卡尺宽度。
    // 取多点拟合时边的方向已经按拟合填好；其余按卡尺方向的垂直方向
    if (result.ok() && result.measured) {
        const QPointF ptOn(result.measured->dX, result.measured->dY);
        result.geo.optPoint = ptOn;
        if (!result.geo.optLine) {
            const QPointF ptHalf =
                normalOf(result.measured->dAngleDeg) * std::max(1.0, params.number(QStringLiteral("width"), 10) / 2.0);
            result.geo.optLine = QLineF(ptOn - ptHalf, ptOn + ptHalf);
        }
    }
    return result;  // 20261126 ZJH 卡尺结果
}

// 20261119 ZJH 自动找最强边对
ToolResult CaliperTool::doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                                 const QList<QList<ToolRun>>&) {
    // 20261119 ZJH 不认识的按钮
    if (strKey != QStringLiteral("autopair")) {
        return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("没有“%1”这个按钮").arg(strKey));
    }
    return guardedHalcon([&]() -> ToolResult {
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult result;
        // 20261119 ZJH 没图
        if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
            return result;
        }
        const std::optional<Pose2D> pose = framePose(ctx, params);
        const PlacedPoint pt = toImage(pose, params.number("x"), params.number("y"), params.number("angle"));
        const QPointF ptU = dirOf(pt.dAngleDeg);     // 20261119 ZJH 量的方向
        const QPointF ptV = normalOf(pt.dAngleDeg);  // 20261119 ZJH 扫的方向
        const QString strPolarity = params.text(QStringLiteral("polarity"), QStringLiteral("light"));
        const double dSigma = params.number(QStringLiteral("sigma"), 1.0);
        const double dThreshold = params.number(QStringLiteral("threshold"), 20);
        double dBestScore = -1;                            // 20261119 ZJH 最好的边对得分
        QPointF ptBestCenter;                              // 20261119 ZJH 最好的边对中点
        double dBestWidth = 0;                             // 20261119 ZJH 最好的边对宽度
        const double dSpan = std::hypot(nWidth, nHeight);  // 20261119 ZJH 扫描范围：整幅图
        // 20261119 ZJH 每隔 8 像素一条扫描线，横跨整幅图
        for (double dOffset = -dSpan; dOffset <= dSpan; dOffset += 8) {
            const QPointF ptBase = QPointF(pt.dX, pt.dY) + ptV * dOffset;
            // 20261119 ZJH 求这条线在图里的一段：t 的范围
            double dTMin = -1e9, dTMax = 1e9;
            const auto clip = [&](double dP, double dD, double dLo, double dHi) {
                if (std::abs(dD) < 1e-9) {
                    if (dP < dLo || dP > dHi) {
                        dTMin = 1, dTMax = 0;  // 20261119 ZJH 整条线在图外
                    }
                    return;
                }
                double dT1 = (dLo - dP) / dD, dT2 = (dHi - dP) / dD;
                if (dT1 > dT2) {
                    std::swap(dT1, dT2);
                }
                dTMin = std::max(dTMin, dT1);
                dTMax = std::min(dTMax, dT2);
            };
            const double dMargin = 4;  // 20261119 ZJH 离图边留几像素
            clip(ptBase.x(), ptU.x(), dMargin, nWidth - 1 - dMargin);
            clip(ptBase.y(), ptU.y(), dMargin, nHeight - 1 - dMargin);
            // 20261119 ZJH 太短不扫
            if (dTMax - dTMin < 40) {
                continue;
            }
            const QPointF ptMid = ptBase + ptU * ((dTMin + dTMax) / 2);
            CaliperScan scan;
            if (!scanCaliper(hoImage, nWidth, nHeight, ptMid.x(), ptMid.y(), pt.dAngleDeg, (dTMax - dTMin) / 2 - 2, 2,
                             dSigma, dThreshold, scan)) {
                continue;
            }
            const EdgePair pair = strongestPair(scan, strPolarity);
            // 20261119 ZJH 更好的边对；同分时取离原来卡尺近的
            if (pair.nFirst >= 0 && pair.dScore > dBestScore + 1e-6) {
                const EdgePoint& edgeA = scan.listEdges[pair.nFirst];
                const EdgePoint& edgeB = scan.listEdges[pair.nSecond];
                dBestScore = pair.dScore;
                ptBestCenter = QPointF((edgeA.dX + edgeB.dX) / 2, (edgeA.dY + edgeB.dY) / 2);
                dBestWidth = edgeB.dPos - edgeA.dPos;
            }
        }
        // 20261119 ZJH 整幅图都没有合乎极性的边对
        if (dBestScore < 0) {
            return ToolResult::failure(tool_status::s_nNotFound, QStringLiteral("图上没找到合乎极性的边对"));
        }
        const PlacedPoint ptLocal = fromImage(pose, ptBestCenter.x(), ptBestCenter.y(), pt.dAngleDeg);
        params.set(QStringLiteral("x"), JsonNode::number(ptLocal.dX));
        params.set(QStringLiteral("y"), JsonNode::number(ptLocal.dY));
        params.set(QStringLiteral("halfLen"),
                   JsonNode::number(std::ceil(dBestWidth / 2 + 15)));  // 20261119 ZJH 两边各留 15 像素
        params.set(QStringLiteral("mode"), JsonNode::string(QStringLiteral("pair")));
        return run(ctx, params);
    });
}

// ================================================================ 找圆

// 20261119 ZJH 参数声明
QList<ParamDecl> CircleTool::params() const {
    return {
        // 20261120 ZJH 两个现场问题（缺省组合这一版做，另外两个选项后面的版本做）
        {QStringLiteral("where"),
         QStringLiteral("圆在哪"),
         QStringLiteral("圆环里找：在图上摆圆环，圆就在环里（有定位工具在前时都用它）；"
                        "整片找：只给一个范围和半径范围，后面的版本做"),
         QString(),
         ParamKind::Choice,
         JsonNode::string(QStringLiteral("ring")),
         0,
         0,
         {QStringLiteral("ring"), QStringLiteral("area")},
         {QStringLiteral("圆环里找"), QStringLiteral("整片找")},
         false,
         QString(),
         {QStringLiteral("area")}},
        {QStringLiteral("edgeBy"),
         QStringLiteral("边怎么认"),
         QStringLiteral(
             "看明暗变化：按灰度变化找边（缺省）；看黑白分界：背光、高对比时按自动阈值的分界线，后面的版本做"),
         QString(),
         ParamKind::Choice,
         JsonNode::string(QStringLiteral("gradient")),
         0,
         0,
         {QStringLiteral("gradient"), QStringLiteral("threshold")},
         {QStringLiteral("看明暗变化"), QStringLiteral("看黑白分界")},
         false,
         QString(),
         {QStringLiteral("threshold")}},
        {QStringLiteral("frame"),
         QStringLiteral("跟随"),
         QStringLiteral("框跟着哪个定位工具走（自动定，不用改）"),
         QString(),
         ParamKind::Geometry,
         JsonNode::string(QStringLiteral("image")),
         0,
         0,
         {}},
        {QStringLiteral("cx"),
         QStringLiteral("圆心 X"),
         QStringLiteral("圆环中心"),
         QStringLiteral("px"),
         ParamKind::Geometry,
         JsonNode::number(450),
         0,
         0,
         {}},
        {QStringLiteral("cy"),
         QStringLiteral("圆心 Y"),
         QStringLiteral("圆环中心"),
         QStringLiteral("px"),
         ParamKind::Geometry,
         JsonNode::number(290),
         0,
         0,
         {}},
        // 20261130 ZJH 内外半径、起始角、弧长只在图上拖，右栏不出数字框（用户 2026-11-30 定：按自己拖的大小来；
        // 和卡尺的宽度一个做法）。数还是存在品种里，上下限照旧
        {QStringLiteral("rIn"),
         QStringLiteral("内半径"),
         QStringLiteral("圆环内圈，圆的边要落在内外圈之间；在图上拖内圈上的小方块"),
         QStringLiteral("px"),
         ParamKind::Geometry,
         JsonNode::number(30),
         1,
         5000,
         {}},
        {QStringLiteral("rOut"),
         QStringLiteral("外半径"),
         QStringLiteral("圆环外圈；在图上拖外圈上的小方块"),
         QStringLiteral("px"),
         ParamKind::Geometry,
         JsonNode::number(50),
         2,
         5000,
         {}},
        {QStringLiteral("polarity"),
         QStringLiteral("极性"),
         QStringLiteral("从圆心往外看边是由暗变亮（暗孔）还是由亮变暗（亮柱）；都行 = 不管"),
         QString(),
         ParamKind::Choice,
         JsonNode::string(QStringLiteral("any")),
         0,
         0,
         polarityOptions(),
         {QStringLiteral("由暗变亮（暗孔）"), QStringLiteral("由亮变暗（亮柱）"), QStringLiteral("都行")}},
        {QStringLiteral("edgeSelect"),
         QStringLiteral("取哪条边"),
         // 20261130 ZJH 加“最成圆的”：候选边全留，找一个对得上够多卡尺的圆（HALCON 二维测量模型）
         QStringLiteral(
             "每把卡尺上取最强的边、按搜索方向的第一条、最后一条（圆环里有两圈边时选第一条 / 最后一条）；"
             "最成圆的（缺省）：每把卡尺的边全留下，取一个对得上够多卡尺的圆；圆环摆得宽、偏，底面有麻点、纹理，"
             "或者圆只有一段弧时，先在整片圆环里找到成圆的边，再自动收到边上精量"),
         QString(),
         ParamKind::Choice,
         // 20261130 ZJH 缺省改成“最成圆的”（用户 2026-11-30：别家的圆环随手一摆就找对，不会找错；待确认 Y10）
         JsonNode::string(QStringLiteral("consensus")),
         0,
         0,
         circleEdgeSelectOptions(),
         {QStringLiteral("最强"), QStringLiteral("第一条"), QStringLiteral("最后一条"), QStringLiteral("最成圆的")}},
        {QStringLiteral("consensusTol"),
         QStringLiteral("成圆容差"),
         QStringLiteral(
             "取“最成圆的”时：边点离圆这么远以内算对得上；边本身毛糙、圆不太圆就调大，旁边紧挨着另一圈边就调小"),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(3.5),
         0.5,
         50,
         {},
         {},
         false,
         QStringLiteral("edgeSelect=consensus")},
        {QStringLiteral("searchDir"),
         QStringLiteral("搜索方向"),
         QStringLiteral("“第一条 / 最后一条”从哪边数：由内往外，或由外往内"),
         QString(),
         ParamKind::Choice,
         JsonNode::string(QStringLiteral("out")),
         0,
         0,
         {QStringLiteral("out"), QStringLiteral("in")},
         {QStringLiteral("由内往外"), QStringLiteral("由外往内")}},
        {QStringLiteral("arcStart"),
         QStringLiteral("起始角"),
         QStringLiteral("只在一段圆弧上放卡尺时，从哪个角度开始（0° 朝右，逆时针为正）；缺口、被挡住的圆用。"
                        "跟随定位工具时是相对定位方向的角度，件转了它跟着转；在图上拖弧的起点（青色圆点）"),
         QStringLiteral("°"),
         ParamKind::Geometry,
         JsonNode::number(0),
         // 20261130 ZJH 范围放宽到 ±720：换定位工具时起始角按转角改写，会到 360 以上（差整圈是同一个方向）
         -720,
         720,
         {}},
        {QStringLiteral("arcSpan"),
         QStringLiteral("弧长"),
         QStringLiteral("放卡尺的圆弧有多少度；360 = 整圈；在图上拖弧的终点（红色圆点）"),
         QStringLiteral("°"),
         ParamKind::Geometry,
         JsonNode::number(360),
         10,
         360,
         {}},
        {QStringLiteral("calipers"),
         QStringLiteral("卡尺数"),
         QStringLiteral("一圈放几把卡尺"),
         QString(),
         ParamKind::Integer,
         JsonNode::number(36),
         3,
         360,
         {}},
        {QStringLiteral("width"),
         QStringLiteral("卡尺宽度"),
         QStringLiteral("每把卡尺的横向宽度；圆边是弯的，卡尺越宽量出的边越往里偏，小孔用窄卡尺"),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(2),
         1,
         200,
         {}},
        {QStringLiteral("threshold"),
         QStringLiteral("边强度"),
         QStringLiteral("灰度变化小于它的不算边"),
         QString(),
         ParamKind::Number,
         JsonNode::number(20),
         1,
         255,
         {}},
        {QStringLiteral("sigma"),
         QStringLiteral("平滑"),
         QStringLiteral("找边前的平滑程度"),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(1.0),
         0.4,
         25,
         {}},
        {QStringLiteral("fitMode"),
         QStringLiteral("剔除离群点"),
         QStringLiteral("拟合时怎么对待离得远的边点（毛刺、脏点）：稳健 = 剔除；较稳健 = 压低权重；不剔除 = 全算"),
         QString(),
         ParamKind::Choice,
         JsonNode::string(QStringLiteral("tukey")),
         0,
         0,
         {QStringLiteral("tukey"), QStringLiteral("huber"), QStringLiteral("none")},
         {QStringLiteral("稳健"), QStringLiteral("较稳健"), QStringLiteral("不剔除")},
         true},
        {QStringLiteral("minPoints"),
         QStringLiteral("最少边点"),
         QStringLiteral("找到的边点少于它就算没找到；0 = 自动（最成圆的：卡尺数的五分之一，至少 5；"
                        "别的取法：卡尺数的一半，至少 3）"),
         QString(),
         ParamKind::Integer,
         JsonNode::number(0),
         0,
         360,
         {},
         {},
         true},
    };
}

// 20261119 ZJH 输出项
QList<ItemDecl> CircleTool::items() const {
    return {{QStringLiteral("diameter"), QStringLiteral("直径"), QStringLiteral("px")},
            {QStringLiteral("centerX"), QStringLiteral("圆心 X"), QStringLiteral("px.x")},
            {QStringLiteral("centerY"), QStringLiteral("圆心 Y"), QStringLiteral("px.y")},
            {QStringLiteral("roundness"), QStringLiteral("圆度"), QStringLiteral("px")},
            {QStringLiteral("radius"), QStringLiteral("半径"), QStringLiteral("px")},
            {QStringLiteral("rms"), QStringLiteral("拟合残差"), QStringLiteral("px")},
            {QStringLiteral("points"), QStringLiteral("边点数"), QString()},
            {QStringLiteral("ratio"), QStringLiteral("取到点的比例"), QString()}};
}

// 20261119 ZJH 按钮
QList<ToolAction> CircleTool::actions() const {
    return {
        {QStringLiteral("snap"), QStringLiteral("套到孔上"), QStringLiteral("在圆环附近找最明显的圆，把圆环套上去")},
        // 20261130 ZJH 麻点底、半圈圆弧这类图：按图把圆环和取边的几项一起调好
        {QStringLiteral("auto"), QStringLiteral("自动调"),
         QStringLiteral(
             "圆环大致套住要找的圆或圆弧后点它：在环里找最成圆的那圈边，把圆环收紧套上去，"
             "起始角、弧长、极性、卡尺宽度、平滑一起调好，取边改成“最成圆的”（底面有麻点、圆只有一段弧时用）")}};
}

// 20261119 ZJH 运行
ToolResult CircleTool::run(const ToolContext& ctx, const ParamSet& params) {
    return guardedHalcon([&]() -> ToolResult {
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult result;
        // 20261119 ZJH 没图
        if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
            return result;
        }
        // 20261130 ZJH 起始角和圆心一起换到图上：跟随定位时件转了，放卡尺的那段弧跟着转（待确认 Y5）
        const PlacedPoint ptC = toImage(framePose(ctx, params), params.number("cx"), params.number("cy"),
                                        params.number(QStringLiteral("arcStart"), 0));
        const double dRIn = params.number(QStringLiteral("rIn"), 30);
        const double dROut = params.number(QStringLiteral("rOut"), 50);
        // 20261119 ZJH 内外圈不对
        if (!(dROut > dRIn + 1)) {
            return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("外半径要比内半径大"));
        }
        // 20261120 ZJH 选项值不认识、平滑比卡尺半长（圆环宽的一半）的一半还大：明确说
        for (const QString& strBad : {badChoice(params, this->params()),
                                      badSigma(params.number(QStringLiteral("sigma"), 1.0), (dROut - dRIn) / 2)}) {
            if (!strBad.isEmpty()) {
                return ToolResult::failure(tool_status::s_nCalcFailed, strBad);
            }
        }
        const int nCalipers = static_cast<int>(params.number(QStringLiteral("calipers"), 36));
        const QString strPolarity = params.text(QStringLiteral("polarity"), QStringLiteral("any"));
        // 20261120 ZJH 取边规则；由外往内数时“第一条 / 最后一条”反过来（卡尺始终朝外量，极性的含义不变）
        QString strSelect = params.text(QStringLiteral("edgeSelect"), QStringLiteral("strongest"));
        if (params.text(QStringLiteral("searchDir"), QStringLiteral("out")) == QStringLiteral("in")) {
            strSelect = strSelect == QStringLiteral("first")
                            ? QStringLiteral("last")
                            : (strSelect == QStringLiteral("last") ? QStringLiteral("first") : strSelect);
        }
        const double dArcStart = ptC.dAngleDeg;  // 20261130 ZJH 起始角（图上的方向，带上了定位的转角）
        const double dArcSpan = std::clamp(params.number(QStringLiteral("arcSpan"), 360), 1.0, 360.0);
        const bool bFullCircle = dArcSpan >= 359.999;  // 20261120 ZJH 整圈：首尾不重复
        HTuple htRows, htCols;                         // 20261119 ZJH 边点
        int nOutside = 0;                              // 20261120 ZJH 出图的卡尺（跳过不量）
        // 20261130 ZJH 点太少的界限（提到取边前面算；最成圆的另有自己的界限）
        const int nMinPoints = static_cast<int>(params.number(QStringLiteral("minPoints")));
        const Hlong nNeed = nMinPoints > 0 ? std::max(3, nMinPoints) : std::max<Hlong>(3, nCalipers / 2);
        Hlong nNeedPoints = nNeed;  // 20261130 ZJH 实际按几个点判（最成圆的有自己的界限，下面改）
        // 20261130 ZJH 最成圆的：边点由 HALCON 二维测量模型取（候选边全留，找一个对得上够多卡尺的圆）
        const bool bConsensus = strSelect == QStringLiteral("consensus");
        if (bConsensus) {
            const double dTol = params.number(QStringLiteral("consensusTol"), 3.5);
            // 20261130 ZJH 容差不在范围里（界面上填不出来，只有方案文件被手改）：明确报
            if (!(dTol >= 0.5 && dTol <= 50)) {
                return ToolResult::failure(tool_status::s_nCalcFailed,
                                           QStringLiteral("「成圆容差」要在 0.5 ~ 50 之间（现在 %1）").arg(dTol));
            }
            // 20261130 ZJH 评审提：只要对上三四把时，随便三条候选边就凑得出一个圆、还报成功。至少要对上 5 把
            if (nCalipers < 5) {
                return ToolResult::failure(
                    tool_status::s_nCalcFailed,
                    QStringLiteral("取“最成圆的”至少要 5 把卡尺（现在 %1 把）；把「卡尺数」调大").arg(nCalipers));
            }
            const double dWidthSet = params.number(QStringLiteral("width"), 2);        // 20261130 ZJH 设的卡尺宽度
            const double dSigmaSet = params.number(QStringLiteral("sigma"), 1.0);      // 20261130 ZJH 设的平滑
            const double dThreshold = params.number(QStringLiteral("threshold"), 20);  // 20261130 ZJH 设的边强度
            // 20261130 ZJH 至少要对上几把：「最少边点」填了就按它（不少于 5）；自动时圆可以只有一段弧，
            // 按卡尺数的五分之一（不少于 5）——别的取法自动是一半，那是每把都得取到边的算法
            const Hlong nAgree = nMinPoints > 0 ? std::max<Hlong>(5, nMinPoints) : std::max<Hlong>(5, nCalipers / 5);
            CircleConsensus found;
            // 20261130 ZJH 第一步，直接量：就在摆的圆环上、用设的卡尺量一次，八成以上的卡尺都对得上一个圆就用它。
            // 圆环套得准、图干净时就是这样（1 ms 上下），和原来一样快
            CircleConsensusState eState = metrologyCirclePoints(
                hoImage, nWidth, nHeight, QPointF(ptC.dX, ptC.dY), dRIn, dROut, dArcStart, dArcSpan, nCalipers,
                dWidthSet / 2, dSigmaSet, dThreshold, strPolarity, dTol,
                std::max<Hlong>(nAgree, static_cast<Hlong>(std::ceil(0.8 * nCalipers))), found, 60);
            nOutside = found.nOutside;
            nNeedPoints = nAgree;
            // 20261130 ZJH 没量的卡尺（出图的，或在图里但不在连着的最长那一段上的）有几把：报错里带上
            const auto skippedNote = [&] {
                return nOutside > 0 ? QStringLiteral("；另有 %1 把卡尺没量（在图外，或不在图里连着的最长那一段上）")
                                          .arg(nOutside)
                                    : QString();
            };
            const bool bDenseAtSet = eState == CircleConsensusState::TooDense;  // 20261130 ZJH 设的卡尺下杂边太密
            double dUsedSigma = dSigmaSet;          // 20261130 ZJH 找到时用的平滑（下面往细里收从它起）
            double dUsedHalfWidth = dWidthSet / 2;  // 20261130 ZJH 找到时用的卡尺半宽
            QString strUsedPolarity = strPolarity;  // 20261130 ZJH 找到时用的极性
            // 20261130 ZJH 第二步，直接量不成（圆环摆得宽、偏，套着大片麻点，或者圆只有一段弧）：先在整片圆环里粗找成圆的边、
            // 把圆环收到它上面，再精量。用户 2026-11-30：别家很长的卡尺铺一大片照样找对，“不会找错”
            if (eState == CircleConsensusState::NotFound || eState == CircleConsensusState::TooDense) {
                // 20261130 ZJH 粗找的平滑：从设的起，找不到就加倍（麻点密时小平滑下全是杂边），到 8 倍为止。
                // 极性设的“都行”时两种分开试（先由暗变亮）、找到哪种后面就只认哪种：两种混着认，候选边多一倍，
                // RANSAC 慢好几倍；紧挨着的一暗一亮两圈边（现场图内边是一条暗线再亮起来）也会一把取这圈、一把取那圈
                const QStringList listTryPolarity = strPolarity == QStringLiteral("any")
                                                        ? QStringList{QStringLiteral("light"), QStringLiteral("dark")}
                                                        : QStringList{strPolarity};
                CircleSearch search;
                const CircleSearchState eSearch = searchCircle(
                    hoImage, nWidth, nHeight, QPointF(ptC.dX, ptC.dY), dRIn, dROut, dArcStart, dArcSpan, dThreshold,
                    dTol, {dSigmaSet, 2 * dSigmaSet, 4 * dSigmaSet, 8 * dSigmaSet}, listTryPolarity, false, search);
                if (eSearch != CircleSearchState::Found) {
                    return ToolResult::failure(
                        tool_status::s_nNotFound,
                        QStringLiteral(
                            "圆环里没找到成圆的边%1%3；让要找的圆（圆弧）的边夹在内外圈之间，圆环可以摆宽一些；"
                            "边不明显就把「边强度」调低（现在 %2），也可以点〔自动调〕")
                            .arg(eSearch == CircleSearchState::TooDense ? QStringLiteral("（杂边太多）") : QString())
                            .arg(dThreshold)
                            .arg(skippedNote()));
                }
                // 20261130 ZJH 精量：卡尺放到找到的圆上（垂直于它），圆的两边各留 20 像素（设的圆环更窄就按设的；
                // 不能比平滑的两倍还窄、内圈不能到圆心），角度范围、卡尺数照设的。图干净（粗找用设的平滑就找到了）时
                // 先用设的卡尺宽度、平滑量（窄卡尺最准），量不成再用粗找时的宽卡尺和平滑；有麻点（设的卡尺下杂边太密，
                // 或者粗找把平滑加大了才找到）时反过来——窄卡尺在麻点上也凑得够数，但取到的是容差带里的杂边，
                // 圆心会偏几个像素
                const CircleConsensus& coarse = search.found;
                const bool bTextured = bDenseAtSet || search.dSigma > dSigmaSet;
                eState = CircleConsensusState::NotFound;
                for (const bool bWide : {bTextured, !bTextured}) {
                    const double dSigma = bWide ? search.dSigma : dSigmaSet;
                    const double dHalfWidth =
                        bWide ? std::max(dWidthSet, circleProbeWidth(coarse.dRadius)) / 2 : dWidthSet / 2;
                    const double dHalf =
                        std::min(std::max(std::min((dROut - dRIn) / 2, 20.0), 2 * dSigma), coarse.dRadius - 1);
                    // 20261130 ZJH 圆小得放不下这么大的平滑：这一档不量
                    if (!badSigma(dSigma, dHalf).isEmpty()) {
                        continue;
                    }
                    // 20261130 ZJH 每把卡尺在离找到的圆「成圆容差」以内的边里取最强的一条（圆已经定了，不用再 RANSAC）
                    edgesOnCircle(hoImage, nWidth, nHeight, coarse.dRow, coarse.dCol, coarse.dRadius, dHalf, dArcStart,
                                  dArcSpan, nCalipers, dHalfWidth, dSigma, dThreshold, search.strPolarity, dTol, found);
                    nOutside = found.nOutside;
                    // 20261130 ZJH 在图里的卡尺不到 3 把：下面照旧报全出图或点太少
                    eState = found.nMeasured < 3 ? CircleConsensusState::TooFewIn
                                                 : (found.htRows.Length() >= nAgree ? CircleConsensusState::Found
                                                                                    : CircleConsensusState::NotFound);
                    if (eState != CircleConsensusState::NotFound) {
                        dUsedSigma = dSigma;
                        dUsedHalfWidth = dHalfWidth;
                        strUsedPolarity = search.strPolarity;
                        break;
                    }
                }
            }
            // 20261130 ZJH 粗找找到了圆，精量时对得上的卡尺却不够数：不拿凑出来的圆顶
            if (eState == CircleConsensusState::NotFound || eState == CircleConsensusState::TooDense) {
                return ToolResult::failure(
                    tool_status::s_nNotFound,
                    QStringLiteral(
                        "没有哪个圆对得上够多的卡尺（%1 把里要对上 %2 把%3%4）；圆只有一小段弧就把「最少边点」调小，"
                        "或在图上拖弧两端的圆点、只在有弧的那段放卡尺；边毛糙就把「成圆容差」调大（现在 %5）；"
                        "也可以点〔自动调〕")
                        .arg(found.nMeasured)
                        .arg(nAgree)
                        .arg(skippedNote())
                        .arg(eState == CircleConsensusState::TooDense ? QStringLiteral("；杂边太多") : QString())
                        .arg(dTol));
            }
            // 20261130 ZJH 第三步，往细里收：平滑设得大（用户为了压麻点调到过 7）时边找得到，但位置会偏——现场图的边是
            // 一条暗线紧挨着亮起来，平滑 7 时量出的边比平滑 3 时往外偏 3 ~ 5 像素，放大看圆落在条纹上（用户 2026-11-30：
            // “抓错了”）。所以找到以后把平滑一次次减半（不小于 1）再量：卡尺放在刚拟合的圆上，取离它「成圆容差」
            // 加上平滑减掉的那一截以内最强的边，重新拟合。取到的点没少（九成以上、够数）、残差没变大才认这一级，
            // 不然到此为止（平滑小到麻点、细条纹又冒出来时，残差会变大，自然停住）
            if (eState == CircleConsensusState::Found && found.htRows.Length() >= 3) {
                // 20261130 ZJH 拟合一下：圆和残差
                const auto fitOf = [](const CircleConsensus& points, double& dRow, double& dCol, double& dRadius) {
                    double dStart = 0, dEnd = 0;
                    HString hsOrder;
                    HXLDCont hoPoints;
                    hoPoints.GenContourPolygonXld(points.htRows, points.htCols);
                    hoPoints.FitCircleContourXld("geotukey", -1, 0, 0, 3, 2, &dRow, &dCol, &dRadius, &dStart, &dEnd,
                                                 &hsOrder);
                    double dSumSq = 0;
                    for (Hlong i = 0; i < points.htRows.Length(); ++i) {
                        const double dOff =
                            std::hypot(points.htRows[i].D() - dRow, points.htCols[i].D() - dCol) - dRadius;
                        dSumSq += dOff * dOff;
                    }
                    return std::sqrt(dSumSq / points.htRows.Length());  // 20261130 ZJH 残差
                };
                double dRow = 0, dCol = 0, dRadius = 0;
                double dRmsNow = fitOf(found, dRow, dCol, dRadius);
                for (double dSigma = dUsedSigma; dSigma > 1.5;) {
                    const double dFiner = std::max(1.0, dSigma / 2);       // 20261130 ZJH 这一级的平滑
                    const double dGate = dTol + (dSigma - dFiner);         // 20261130 ZJH 离圆多远以内的边算数
                    const double dHalf = std::max(dGate + 2, 4 * dFiner);  // 20261130 ZJH 卡尺半长
                    if (!(dRadius - dHalf >= 1)) {
                        break;  // 20261130 ZJH 圆太小，放不下
                    }
                    CircleConsensus finer;
                    edgesOnCircle(hoImage, nWidth, nHeight, dRow, dCol, dRadius, dHalf, dArcStart, dArcSpan, nCalipers,
                                  dUsedHalfWidth, dFiner, dThreshold, strUsedPolarity, dGate, finer);
                    // 20261130 ZJH 点少了：这一级不认
                    if (finer.htRows.Length() < nAgree || finer.htRows.Length() < 0.9 * found.htRows.Length()) {
                        break;
                    }
                    double dFinerRow = 0, dFinerCol = 0, dFinerRadius = 0;
                    const double dFinerRms = fitOf(finer, dFinerRow, dFinerCol, dFinerRadius);
                    // 20261130 ZJH 残差变大了：这一级不认
                    if (dFinerRms > dRmsNow) {
                        break;
                    }
                    finer.nOutside = found.nOutside;
                    finer.nMeasured = found.nMeasured;
                    found = finer;
                    dRow = dFinerRow;
                    dCol = dFinerCol;
                    dRadius = dFinerRadius;
                    dRmsNow = dFinerRms;
                    dSigma = dFiner;
                }
            }
            // 20261130 ZJH 找到了：用它采用的边点；在图里的卡尺不到 3 把时边点是空的，下面照旧报全出图或点太少
            htRows = found.htRows;
            htCols = found.htCols;
        }
        // 20261119 ZJH 一圈（或一段弧上）卡尺，方向朝外
        for (int i = 0; i < nCalipers && !bConsensus; ++i) {
            const double dPhi =
                dArcStart + (bFullCircle ? 360.0 * i / nCalipers : dArcSpan * i / std::max(1, nCalipers - 1));
            const QPointF ptCal = QPointF(ptC.dX, ptC.dY) + dirOf(dPhi) * ((dRIn + dROut) / 2);
            CaliperScan scan;
            // 20261120 ZJH 这一把出图：跳过，接着量别的（件稍偏时整个工具不至于失败）
            if (!scanCaliper(hoImage, nWidth, nHeight, ptCal.x(), ptCal.y(), dPhi, (dROut - dRIn) / 2,
                             params.number(QStringLiteral("width"), 2) / 2, params.number(QStringLiteral("sigma"), 1.0),
                             params.number(QStringLiteral("threshold"), 20), scan)) {
                ++nOutside;
                continue;
            }
            const int nEdge = pickEdge(scan, strPolarity, strSelect);
            if (nEdge >= 0) {
                htRows.Append(scan.listEdges[nEdge].dY);
                htCols.Append(scan.listEdges[nEdge].dX);
            }
        }
        // 20261120 ZJH 整个圆环都在图外
        if (nOutside == nCalipers) {
            return ToolResult::failure(tool_status::s_nOutOfImage, QStringLiteral("圆环跑到图外面了"));
        }
        // 20261119 ZJH 点太少拟合不了
        if (htRows.Length() < nNeedPoints) {
            return ToolResult::failure(
                tool_status::s_nNotFound,
                QStringLiteral("取到的边太少（%1/%4，要 %2 个%3），不够拟合圆")
                    .arg(htRows.Length())
                    .arg(nNeedPoints)
                    .arg(nOutside > 0 ? QStringLiteral("；%1 把卡尺在图外").arg(nOutside) : QString())
                    .arg(nCalipers));
        }
        HXLDCont hoContour;
        hoContour.GenContourPolygonXld(htRows, htCols);
        double dRow = 0, dCol = 0, dRadius = 0, dStart = 0, dEnd = 0;
        HString hsOrder;
        // 20261119 ZJH 几何拟合：稳健（Tukey，剔除离群点）/ 较稳健（Huber）/ 不剔除
        const QString strFit = params.text(QStringLiteral("fitMode"), QStringLiteral("tukey"));
        const char* pAlgo = strFit == QStringLiteral("huber")
                                ? "geohuber"
                                : (strFit == QStringLiteral("none") ? "geometric" : "geotukey");
        hoContour.FitCircleContourXld(pAlgo, -1, 0, 0, 3, 2, &dRow, &dCol, &dRadius, &dStart, &dEnd, &hsOrder);
        double dMin = 1e18, dMax = -1e18;  // 20261119 ZJH 边点到圆心距离的最小、最大
        double dSumSq = 0;                 // 20261120 ZJH 边点到圆的距离平方和
        for (Hlong i = 0; i < htRows.Length(); ++i) {
            const double dDist = std::hypot(htRows[i].D() - dRow, htCols[i].D() - dCol);
            dMin = std::min(dMin, dDist);
            dMax = std::max(dMax, dDist);
            dSumSq += (dDist - dRadius) * (dDist - dRadius);
        }
        // 20261130 ZJH 每把取最强定出来的圆不像样（残差比「成圆容差」还大：各把取到的不是同一圈边）：自动按“最成圆的”
        // 再找一遍，找得到就用它。用户 2026-11-30 那份方案存的是“最强”、平滑 7，每把最强的边有的在圆弧的边上、
        // 有的在条纹上，残差 16.7 照样报找到（“抓错了”）。第一条 / 最后一条是有意挑里圈外圈的，不改
        if (strSelect == QStringLiteral("strongest") &&
            std::sqrt(dSumSq / htRows.Length()) >
                std::clamp(params.number(QStringLiteral("consensusTol"), 3.5), 0.5, 50.0) &&
            nCalipers >= 5) {
            ParamSet robust = params;
            robust.set(QStringLiteral("edgeSelect"), JsonNode::string(QStringLiteral("consensus")));
            const ToolResult retry = run(ctx, robust);
            if (retry.ok()) {
                return retry;
            }
        }
        result.listItems = {
            {QStringLiteral("diameter"), 2 * dRadius, true, QStringLiteral("直径"), QStringLiteral("px")},
            {QStringLiteral("centerX"), dCol, true, QStringLiteral("圆心 X"), QStringLiteral("px.x")},
            {QStringLiteral("centerY"), dRow, true, QStringLiteral("圆心 Y"), QStringLiteral("px.y")},
            {QStringLiteral("roundness"), dMax - dMin, true, QStringLiteral("圆度"), QStringLiteral("px")},
            // 20261120 ZJH 以下缺省不判（判定表里打勾才判）
            {QStringLiteral("radius"), dRadius, true, QStringLiteral("半径"), QStringLiteral("px"), false},
            {QStringLiteral("rms"), std::sqrt(dSumSq / htRows.Length()), true, QStringLiteral("拟合残差"),
             QStringLiteral("px"), false},
            {QStringLiteral("points"), static_cast<double>(htRows.Length()), true, QStringLiteral("边点数"), QString(),
             false},
            // 20261120 ZJH 取到点的比例 = 边点数 / 卡尺数（缺省不判）
            {QStringLiteral("ratio"), static_cast<double>(htRows.Length()) / nCalipers, true,
             QStringLiteral("取到点的比例"), QString(), false},
        };
        Graphic circle;
        circle.eKind = Graphic::Kind::Circle;
        circle.pt1 = QPointF(dCol, dRow);
        circle.dRadius = dRadius;
        Graphic cross;
        cross.eKind = Graphic::Kind::Cross;
        cross.pt1 = circle.pt1;
        cross.dRadius = 6;
        result.listGraphics = {circle, cross};
        // 20261130 ZJH 把每把卡尺取到的边点也画出来（小十字），调的时候看得出圆是凭哪些点定的、哪把取错了
        // （用户 2026-11-30：别家的卡尺找圆看得见每把卡尺找到的点）；圆、圆心照旧排前两个。
        // 最成圆的画的是它采用的边点；别的取法画每把取到的那一条（稳健拟合压低、剔掉的也画，一眼看得出离群）
        for (Hlong i = 0; i < htRows.Length(); ++i) {
            Graphic mark;
            mark.eKind = Graphic::Kind::Cross;
            mark.pt1 = QPointF(htCols[i].D(), htRows[i].D());
            mark.dRadius = 2;
            result.listGraphics.append(mark);
        }
        // 20261126 ZJH 几何结果：圆、圆心
        result.geo.optCircle = GeoCircle{circle.pt1, dRadius};
        result.geo.optPoint = circle.pt1;
        return result;
    });
}

// 20261119 ZJH 套到孔上
ToolResult CircleTool::doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                                const QList<QList<ToolRun>>&) {
    // 20261130 ZJH 自动调
    if (strKey == QStringLiteral("auto")) {
        return autoTune(ctx, params);
    }
    // 20261119 ZJH 不认识的按钮
    if (strKey != QStringLiteral("snap")) {
        return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("没有“%1”这个按钮").arg(strKey));
    }
    return guardedHalcon([&]() -> ToolResult {
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult result;
        // 20261119 ZJH 没图
        if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
            return result;
        }
        const std::optional<Pose2D> pose = framePose(ctx, params);
        const PlacedPoint ptC = toImage(pose, params.number("cx"), params.number("cy"));
        const double dWindow =
            std::max(100.0, 2 * params.number(QStringLiteral("rOut"), 50));  // 20261119 ZJH 在这么大的圆里找
        HRegion hoWindow;
        hoWindow.GenCircle(ptC.dY, ptC.dX, dWindow);
        const HImage hoReduced = hoImage.ReduceDomain(hoWindow);
        double dBestDist = 1e18;  // 20261119 ZJH 离原圆心最近的候选
        double dRow = 0, dCol = 0, dRadius = 0;
        // 20261119 ZJH 先找暗的圆（孔），再找亮的圆（柱）
        for (const char* pLightDark : {"dark", "light"}) {
            Hlong nUsed = 0;
            const HRegion hoParts = hoReduced.BinaryThreshold("max_separability", pLightDark, &nUsed).Connection();
            const HRegion hoRound =
                hoParts.SelectShape("circularity", "and", 0.75, 1.0).SelectShape("area", "and", 50, 1e9);
            for (Hlong i = 1; i <= hoRound.CountObj(); ++i) {
                double dR = 0, dC = 0, dRad = 0;
                hoRound.SelectObj(i).SmallestCircle(&dR, &dC, &dRad);
                const double dDist = std::hypot(dR - ptC.dY, dC - ptC.dX);
                if (dDist < dBestDist) {
                    dBestDist = dDist;
                    dRow = dR;
                    dCol = dC;
                    dRadius = dRad;
                }
            }
            // 20261119 ZJH 暗的找到了就不再找亮的
            if (dBestDist < 1e17) {
                break;
            }
        }
        // 20261119 ZJH 附近没有圆
        if (dBestDist > 1e17) {
            return ToolResult::failure(tool_status::s_nNotFound, QStringLiteral("圆环附近没找到明显的圆"));
        }
        const double dBand = std::max(6.0, 0.25 * dRadius);  // 20261119 ZJH 圆环宽度的一半
        const PlacedPoint ptLocal = fromImage(pose, dCol, dRow);
        params.set(QStringLiteral("cx"), JsonNode::number(ptLocal.dX));
        params.set(QStringLiteral("cy"), JsonNode::number(ptLocal.dY));
        params.set(QStringLiteral("rIn"), JsonNode::number(std::max(2.0, std::floor(dRadius - dBand))));
        params.set(QStringLiteral("rOut"), JsonNode::number(std::ceil(dRadius + dBand)));
        return run(ctx, params);
    });
}

// 20261130 ZJH 自动调：圆环大致套住要找的圆（或一段圆弧）后，按图把圆环和取边的几项一起调好。
// 现场那张麻点底半圈圆弧上，圆环是随手拖的（偏心几十像素、宽 200 像素、整圈放卡尺），要手调对得改极性、起始角、弧长、
// 卡尺宽度、平滑五项。这里分三步（都用“最成圆的”那套测量模型）：
// ① 粗找：环上一圈 72 把宽卡尺（一把挨一把，宽到 40 像素为止，把麻点平均掉），平滑 1 ~ 5、两种极性挨个试；
//    每次找到的圆按“有几把卡尺最强的那条边正落在它上面”打分，取分够最高分九成的里面平滑最小的
//    （平滑越小边的位置越准；同一个平滑先取由暗变亮的）；
//    候选边太密的不要，不到 8 把的不算找到（纯麻点里凑出来的圆过不了这一关）
// ② 收紧：把圆环挪到粗找的圆上、宽度一轮轮收到 ±20 像素再量，直到圆不再动（最多 12 轮）。随手拖的环偏心时，
//    粗找只对得上离环近的那一小段弧，圆会定小；环挪正以后两边的弧也进来，圆才定得准
// ③ 看圆弧在圆上占了哪一段：收紧的环上哪几把卡尺最强的边在圆上，连着空 4 把（20°）以上算断开，
//    取在圆上的卡尺最多的那一段；这一段不到 315° 就只在它上面放卡尺
// 调好的参数先在副本上照常跑一遍，跑得通才写回去；跑不通报原因、参数一个不动
ToolResult CircleTool::autoTune(const ToolContext& ctx, ParamSet& params) {
    return guardedHalcon([&]() -> ToolResult {
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult result;
        // 20261130 ZJH 没图
        if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
            return result;
        }
        const std::optional<Pose2D> pose = framePose(ctx, params);
        const PlacedPoint ptC = toImage(pose, params.number("cx"), params.number("cy"));
        const double dRIn = params.number(QStringLiteral("rIn"), 30);
        const double dROut = params.number(QStringLiteral("rOut"), 50);
        // 20261130 ZJH 内外圈不对
        if (!(dROut > dRIn + 1)) {
            return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("外半径要比内半径大"));
        }
        const double dThreshold = params.number(QStringLiteral("threshold"), 20);
        // 20261130 ZJH 容差用现在设的（方案文件被手改出范围时夹回来）
        const double dTol = std::clamp(params.number(QStringLiteral("consensusTol"), 3.5), 0.5, 50.0);
        constexpr int s_nProbe = s_nCircleProbe;  // 20261130 ZJH 找的时候一圈放几把卡尺（5° 一把）
        const auto probeWidth = [](double dRadius) { return circleProbeWidth(dRadius); };
        // 20261130 ZJH ①② 粗找、收紧（和“最成圆的”运行时是同一段，这里平滑 1 ~ 5、两种极性全试完挑最好的）
        CircleSearch search;
        const CircleSearchState eSearch =
            searchCircle(hoImage, nWidth, nHeight, QPointF(ptC.dX, ptC.dY), dRIn, dROut, 0, 360, dThreshold, dTol,
                         {1.0, 2.0, 3.0, 4.0, 5.0}, {QStringLiteral("light"), QStringLiteral("dark")}, true, search);
        // 20261130 ZJH 圆环太窄，一个平滑都试不了（评审提：原来报成“没找到成圆的边”，原因不对）
        if (eSearch == CircleSearchState::TooThin) {
            return ToolResult::failure(
                tool_status::s_nCalcFailed,
                QStringLiteral("圆环太窄（内外圈只差 %1 像素），自动调至少要 4 像素宽；把外圈拖大一些再点")
                    .arg(dROut - dRIn, 0, 'f', 1));
        }
        // 20261130 ZJH 环里没有成圆的边（不到 8 把卡尺最强的边在圆上：凑出来的不算）
        if (eSearch != CircleSearchState::Found) {
            return ToolResult::failure(
                tool_status::s_nNotFound,
                QStringLiteral("圆环里没找到成圆的边%1；把圆环挪到要找的圆（圆弧）上，让它的边夹在内外圈之间再点；"
                               "边不明显就把「边强度」调低（现在 %2）")
                    .arg(eSearch == CircleSearchState::TooDense ? QStringLiteral("（杂边太多）") : QString())
                    .arg(dThreshold));
        }
        const CircleConsensus& best = search.found;      // 20261130 ZJH 收紧以后的圆
        const double dSigma = search.dSigma;             // 20261130 ZJH 定下来的平滑
        const QString strPolarity = search.strPolarity;  // 20261130 ZJH 定下来的极性
        // 20261130 ZJH 圆环收到圆的两边各 20 像素（小圆按半径的四分之一，至少 6；不能比平滑的两倍还窄）
        const double dFinalHalf = std::max({6.0, std::min(20.0, 0.25 * best.dRadius), 2 * dSigma});
        const double dFinalIn = std::max(1.0, std::floor(best.dRadius - dFinalHalf));
        const double dFinalOut = std::ceil(best.dRadius + dFinalHalf);
        // 20261130 ZJH ③ 圆弧在圆上占了哪一段：收紧的环上哪几把卡尺最强的边在圆上
        const QList<bool> listHit = strongestOnCircle(
            hoImage, nWidth, nHeight, QPointF(best.dCol, best.dRow), dFinalIn, dFinalOut, s_nProbe,
            probeWidth(best.dRadius) / 2, dSigma, dThreshold, strPolarity, best.dRow, best.dCol, best.dRadius, dTol);
        constexpr int s_nBreak = 4;  // 20261130 ZJH 连着空这么多把（20°）算断开；零星丢几把、中间有个小缺口不算
        // 20261130 ZJH 从一个断开的地方后面起绕一圈，把圆分成几段；没有断开的地方就是整圈
        int nFrom = -1;  // 20261130 ZJH 某个断开处后面第一把在圆上的卡尺
        for (int i = 0, nMiss = 0; i < 2 * s_nProbe && nFrom < 0; ++i) {
            if (listHit[i % s_nProbe]) {
                nFrom = nMiss >= s_nBreak ? i % s_nProbe : nFrom;
                nMiss = 0;
            } else {
                ++nMiss;
            }
        }
        int nArcFirst = 0, nArcLast = s_nProbe - 1;  // 20261130 ZJH 选中的那一段从第几把到第几把（从 nFrom 起数）
        qsizetype nArcHits = listHit.count(true);    // 20261130 ZJH 选中的那一段里几把在圆上（整圈就是全部）
        if (nFrom >= 0) {
            int nSegFirst = 0, nSegLast = 0, nSegHits = 0, nBestHits = 0, nMiss = 0;
            for (int k = 0; k < s_nProbe; ++k) {
                if (listHit[(nFrom + k) % s_nProbe]) {
                    // 20261130 ZJH 前面断开过：新起一段
                    if (nMiss >= s_nBreak) {
                        nSegFirst = k;
                        nSegHits = 0;
                    }
                    nMiss = 0;
                    nSegLast = k;
                    ++nSegHits;
                    if (nSegHits > nBestHits) {
                        nBestHits = nSegHits;
                        nArcHits = nSegHits;
                        nArcFirst = nSegFirst;
                        nArcLast = nSegLast;
                    }
                } else {
                    ++nMiss;
                }
            }
        }
        const double dProbeStep = 360.0 / s_nProbe;                  // 20261130 ZJH 探测卡尺隔几度一把
        const double dArcDeg = (nArcLast - nArcFirst) * dProbeStep;  // 20261130 ZJH 选中的那一段有多少度
        const bool bArc = nFrom >= 0 && dArcDeg < 315;               // 20261130 ZJH 不到 315° 才算一段弧
        const double dArcFrom = std::fmod((nFrom + nArcFirst) * dProbeStep, 360.0);  // 20261130 ZJH 这一段从几度起
        // 20261130 ZJH 评审提：选中的那一段里不到 8 把在圆上（零零星星几把，或者一把都没有）连不成一段弧，
        // 不能拿它写参数——很短的一截真边上照常运行可能跑得通，把歪的圆写回去
        if (nArcHits < 8) {
            return ToolResult::failure(
                tool_status::s_nNotFound,
                QStringLiteral("自动调没调出来：圆环收紧以后只有 %1 把卡尺（72 把里）最强的边还在圆上，连不成一段弧；"
                               "把圆环摆得离要找的圆近一些再点")
                    .arg(nArcHits));
        }
        // 20261130 ZJH 调好的参数先写在副本上；圆心、起始角换回框所在的坐标系（跟随定位时是相对定位的）
        ParamSet tuned = params;
        const PlacedPoint ptLocal = fromImage(pose, best.dCol, best.dRow, dArcFrom);
        tuned.set(QStringLiteral("cx"), JsonNode::number(ptLocal.dX));
        tuned.set(QStringLiteral("cy"), JsonNode::number(ptLocal.dY));
        tuned.set(QStringLiteral("rIn"), JsonNode::number(dFinalIn));
        tuned.set(QStringLiteral("rOut"), JsonNode::number(dFinalOut));
        tuned.set(QStringLiteral("polarity"), JsonNode::string(strPolarity));
        tuned.set(QStringLiteral("edgeSelect"), JsonNode::string(QStringLiteral("consensus")));
        tuned.set(QStringLiteral("width"), JsonNode::number(probeWidth(best.dRadius)));
        tuned.set(QStringLiteral("sigma"), JsonNode::number(dSigma));
        // 20261130 ZJH 一段弧才写起始角（归到 [0, 360)）；整圈时起始角用不着，不动它
        if (bArc) {
            const double dLocalStart = std::fmod(ptLocal.dAngleDeg, 360.0);
            tuned.set(QStringLiteral("arcStart"), JsonNode::number(dLocalStart < 0 ? dLocalStart + 360 : dLocalStart));
        }
        tuned.set(QStringLiteral("arcSpan"), JsonNode::number(bArc ? std::max(10.0, dArcDeg) : 360.0));
        // 20261130 ZJH 照常跑一遍：跑得通才写回去
        const ToolResult tunedRun = run(ctx, tuned);
        if (!tunedRun.ok()) {
            return ToolResult::failure(tunedRun.nStatus,
                                       QStringLiteral("自动调没调出来（找到一圈像圆的边，收紧圆环以后：%1）；"
                                                      "把圆环摆得离要找的圆近一些再点")
                                           .arg(tunedRun.strReason));
        }
        params = tuned;
        return tunedRun;
    });
}

// ================================================================ 找线

// 20261119 ZJH 参数声明
QList<ParamDecl> LineTool::params() const {
    return {
        // 20261125 ZJH 两条边模式（docs/11 Q13 / Q17）：AA 区边到黑框内边这类窄带，一个工具出两线距离
        {QStringLiteral("measure"),
         QStringLiteral("量什么"),
         QStringLiteral("一条线：拟合一条边。两条边的距离：同一排卡尺上，从外往里取第一条边当外边、从里往外取内边，"
                        "各拟合一条线，输出内边中点到外边那条线的垂直距离（例如 AA 区边到黑框内边）；"
                        "这时卡尺要从外往里量（箭头指向里面）"),
         QString(),
         ParamKind::Choice,
         JsonNode::string(QStringLiteral("line")),
         0,
         0,
         {QStringLiteral("line"), QStringLiteral("gap")},
         {QStringLiteral("一条线"), QStringLiteral("两条边的距离")}},
        // 20261120 ZJH 两个现场问题（缺省组合这一版做，另外两个选项后面的版本做）
        {QStringLiteral("where"),
         QStringLiteral("线在哪"),
         QStringLiteral("框里找：在图上摆一个框，线就在框里（有定位工具在前时都用它）；"
                        "整片找：只给一个大范围，线在里面哪里不确定，后面的版本做"),
         QString(),
         ParamKind::Choice,
         JsonNode::string(QStringLiteral("box")),
         0,
         0,
         {QStringLiteral("box"), QStringLiteral("area")},
         {QStringLiteral("框里找"), QStringLiteral("整片找")},
         false,
         QString(),
         {QStringLiteral("area")}},
        {QStringLiteral("edgeBy"),
         QStringLiteral("边怎么认"),
         QStringLiteral(
             "看明暗变化：按灰度变化找边（缺省）；看黑白分界：背光、高对比时按自动阈值的分界线，后面的版本做"),
         QString(),
         ParamKind::Choice,
         JsonNode::string(QStringLiteral("gradient")),
         0,
         0,
         {QStringLiteral("gradient"), QStringLiteral("threshold")},
         {QStringLiteral("看明暗变化"), QStringLiteral("看黑白分界")},
         false,
         QString(),
         {QStringLiteral("threshold")}},
        {QStringLiteral("frame"),
         QStringLiteral("跟随"),
         QStringLiteral("框跟着哪个定位工具走（自动定，不用改）"),
         QString(),
         ParamKind::Geometry,
         JsonNode::string(QStringLiteral("image")),
         0,
         0,
         {}},
        {QStringLiteral("x"),
         QStringLiteral("中心 X"),
         QStringLiteral("找线区域中心"),
         QStringLiteral("px"),
         ParamKind::Geometry,
         JsonNode::number(450),
         0,
         0,
         {}},
        {QStringLiteral("y"),
         QStringLiteral("中心 Y"),
         QStringLiteral("找线区域中心"),
         QStringLiteral("px"),
         ParamKind::Geometry,
         JsonNode::number(290),
         0,
         0,
         {}},
        {QStringLiteral("angle"),
         QStringLiteral("角度"),
         QStringLiteral("卡尺量的方向（与要找的线大致垂直）"),
         QStringLiteral("°"),
         ParamKind::Number,
         JsonNode::number(90),
         -180,
         180,
         {}},
        {QStringLiteral("halfLen"),
         QStringLiteral("半长"),
         QStringLiteral("每把卡尺沿量的方向的一半长度"),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(30),
         3,
         5000,
         {}},
        {QStringLiteral("length"),
         QStringLiteral("线长"),
         QStringLiteral("沿线方向排卡尺的总长"),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(160),
         4,
         10000,
         {}},
        {QStringLiteral("calipers"),
         QStringLiteral("卡尺数"),
         QStringLiteral("沿线放几把卡尺"),
         QString(),
         ParamKind::Integer,
         JsonNode::number(8),
         2,
         200,
         {}},
        {QStringLiteral("width"),
         QStringLiteral("卡尺宽度"),
         QStringLiteral("每把卡尺的横向宽度"),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(6),
         1,
         200,
         {}},
        {QStringLiteral("polarity"),
         QStringLiteral("极性"),
         QStringLiteral("沿卡尺方向边是由暗变亮还是由亮变暗；都行 = 不管"),
         QString(),
         ParamKind::Choice,
         JsonNode::string(QStringLiteral("any")),
         0,
         0,
         polarityOptions(),
         {QStringLiteral("由暗变亮"), QStringLiteral("由亮变暗"), QStringLiteral("都行")}},
        {QStringLiteral("threshold"),
         QStringLiteral("边强度"),
         QStringLiteral("灰度变化小于它的不算边"),
         QString(),
         ParamKind::Number,
         JsonNode::number(20),
         1,
         255,
         {}},
        {QStringLiteral("sigma"),
         QStringLiteral("平滑"),
         QStringLiteral("找边前的平滑程度"),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(1.0),
         0.4,
         25,
         {}},
        // 20261126 ZJH 加“最成线的”：候选边全留，找一条对得上够多卡尺的线（HALCON 二维测量模型）
        {QStringLiteral("edgeSelect"),
         QStringLiteral("取哪条边"),
         QStringLiteral(
             "每把卡尺上取最强的边、沿卡尺方向的第一条、最后一条（旁边有更强的干扰边时选第一条 / 最后一条）；"
             "最成线的：每把卡尺的边全留下，取一条对得上够多卡尺的线（纹理、划痕、反光多，"
             "每把卡尺上最强的不一定是要找的边时用它；卡尺数建议 20 把以上，知道极性就把「极性」设上）"),
         QString(),
         ParamKind::Choice,
         JsonNode::string(QStringLiteral("strongest")),
         0,
         0,
         lineEdgeSelectOptions(),
         {QStringLiteral("最强"), QStringLiteral("第一条"), QStringLiteral("最后一条"), QStringLiteral("最成线的")},
         false,
         QStringLiteral("measure=line")},
        {QStringLiteral("consensusTol"),
         QStringLiteral("成线容差"),
         QStringLiteral("取“最成线的”时：边点离线这么远以内算对得上；边本身毛糙就调大，旁边紧挨着另一条边就调小"),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(3.5),
         0.5,
         50,
         {},
         {},
         false,
         QStringLiteral("edgeSelect=consensus")},
        // 20261125 ZJH 两条边模式：外边用「边强度」、从外往里第一条；内边单独设强度和取法
        {QStringLiteral("outerLevel"),
         QStringLiteral("外边亮到几成"),
         QStringLiteral(
             "两条边模式：填数（缺省 8）= 外边按亮度取：从外往里，灰度第一次亮过“外面暗处 + 几成 ×（里面亮度 − "
             "外面暗处）”的地方（外边是缓坡也取得准）；0 = 按边强度取（从外往里第一条够「边强度」的边）"),
         QStringLiteral("%"),
         ParamKind::Number,
         JsonNode::number(8),
         0,
         60,
         {},
         {},
         false,
         QStringLiteral("measure=gap")},
        {QStringLiteral("innerThreshold"),
         QStringLiteral("内边强度"),
         QStringLiteral("两条边模式：内边的灰度变化小于它的不算边（外边用上面的「边强度」）；"
                        "内边比外边弱时把它调低"),
         QString(),
         ParamKind::Number,
         JsonNode::number(10),
         1,
         255,
         {},
         {},
         false,
         QStringLiteral("measure=gap")},
        {QStringLiteral("innerSelect"),
         QStringLiteral("内边取哪条"),
         QStringLiteral("两条边模式：外边往里的下一条（两条边挨着时）；亮到几成（缺省）：从外边往里，灰度第一次亮到"
                        "“外面暗处 + 几成 ×（里面亮度 − 外面暗处）”的地方（中间夹着几层灰、里面有纹理时用它）；"
                        "从里往外数第一条；外边以内最强的一条"),
         QString(),
         ParamKind::Choice,
         JsonNode::string(QStringLiteral("level")),
         0,
         0,
         {QStringLiteral("next"), QStringLiteral("level"), QStringLiteral("first"), QStringLiteral("strongest")},
         {QStringLiteral("外边往里下一条"), QStringLiteral("亮到几成"), QStringLiteral("从里往外第一条"),
          QStringLiteral("最强")},
         false,
         QStringLiteral("measure=gap")},
        {QStringLiteral("innerLevel"),
         QStringLiteral("亮到几成"),
         QStringLiteral("内边按“亮到几成”取时：从外边往里，亮到外面暗处和里面亮度之间的这么多成就算内边；"
                        "中间那层灰越亮，这个数要越大"),
         QStringLiteral("%"),
         ParamKind::Number,
         JsonNode::number(85),
         10,
         99,
         {},
         {},
         false,
         QStringLiteral("innerSelect=level")},
        {QStringLiteral("minGap"),
         QStringLiteral("内外边最少隔"),
         QStringLiteral("两条边模式：内边离外边至少这么远才算（外边是一段缓坡时，坡上会冒出第二个峰，"
                        "把它当成内边距离就偏小）；0 = 不限"),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(0),
         0,
         500,
         {},
         {},
         false,
         QStringLiteral("measure=gap")},
        {QStringLiteral("fitMode"),
         QStringLiteral("剔除离群点"),
         QStringLiteral("拟合时怎么对待离得远的边点（毛刺、缺口）：稳健 = 剔除；较稳健 = 压低权重；不剔除 = 全算"),
         QString(),
         ParamKind::Choice,
         JsonNode::string(QStringLiteral("tukey")),
         0,
         0,
         {QStringLiteral("tukey"), QStringLiteral("huber"), QStringLiteral("none")},
         {QStringLiteral("稳健"), QStringLiteral("较稳健"), QStringLiteral("不剔除")},
         true},
        {QStringLiteral("minPoints"),
         QStringLiteral("最少边点"),
         QStringLiteral("找到的边点少于它就算没找到；0 = 自动（卡尺数的一半，至少 2）"),
         QString(),
         ParamKind::Integer,
         JsonNode::number(0),
         0,
         200,
         {},
         {},
         true},
    };
}

// 20261119 ZJH 输出项
QList<ItemDecl> LineTool::items() const {
    return {{QStringLiteral("gap"), QStringLiteral("两边距离"), QStringLiteral("px")},
            {QStringLiteral("angle"), QStringLiteral("角度"), QStringLiteral("°")},
            {QStringLiteral("distance"), QStringLiteral("到定位点的距离"), QStringLiteral("px")},
            {QStringLiteral("straightness"), QStringLiteral("直线度"), QStringLiteral("px")},
            {QStringLiteral("rms"), QStringLiteral("拟合残差"), QStringLiteral("px")},
            {QStringLiteral("length"), QStringLiteral("长度"), QStringLiteral("px")},
            {QStringLiteral("points"), QStringLiteral("边点数"), QString()},
            {QStringLiteral("ratio"), QStringLiteral("取到点的比例"), QString()}};
}

// 20261119 ZJH 运行
ToolResult LineTool::run(const ToolContext& ctx, const ParamSet& params) {
    return guardedHalcon([&]() -> ToolResult {
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult result;
        // 20261119 ZJH 没图
        if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
            return result;
        }
        const std::optional<Pose2D> pose = framePose(ctx, params);
        const PlacedPoint pt = toImage(pose, params.number("x"), params.number("y"), params.number("angle"));
        const QPointF ptV = normalOf(pt.dAngleDeg);  // 20261119 ZJH 沿线方向
        const int nCalipers = static_cast<int>(params.number(QStringLiteral("calipers"), 8));
        const double dLength = params.number(QStringLiteral("length"), 160);
        const QString strPolarity = params.text(QStringLiteral("polarity"), QStringLiteral("any"));
        const QString strSelect = params.text(QStringLiteral("edgeSelect"), QStringLiteral("strongest"));
        // 20261120 ZJH 选项值不认识、平滑比卡尺半长的一半还大：明确说
        for (const QString& strBad :
             {badChoice(params, this->params()),
              badSigma(params.number(QStringLiteral("sigma"), 1.0), params.number(QStringLiteral("halfLen"), 30))}) {
            if (!strBad.isEmpty()) {
                return ToolResult::failure(tool_status::s_nCalcFailed, strBad);
            }
        }
        const bool bGap = params.text(QStringLiteral("measure"), QStringLiteral("line")) == QStringLiteral("gap");
        const double dThreshold = params.number(QStringLiteral("threshold"), 20);  // 20261125 ZJH 外边 / 一条线
        const double dInnerThreshold = params.number(QStringLiteral("innerThreshold"), 10);  // 20261125 ZJH 内边
        HTuple htRows, htCols;            // 20261119 ZJH 一条线模式的边点；两条边模式是外边
        HTuple htInnerRows, htInnerCols;  // 20261125 ZJH 两条边模式的内边
        int nOutside = 0;                 // 20261120 ZJH 出图的卡尺（跳过不量）
        // 20261125 ZJH 两条边模式的取边规则
        const GapRule gapRule{strPolarity,
                              dThreshold,
                              params.number(QStringLiteral("outerLevel"), 8) / 100.0,
                              dInnerThreshold,
                              params.text(QStringLiteral("innerSelect"), QStringLiteral("level")),
                              params.number(QStringLiteral("innerLevel"), 85) / 100.0,
                              params.number(QStringLiteral("minGap"), 0),
                              params.number(QStringLiteral("sigma"), 1.0)};
        // 20261126 ZJH 点太少的界限（提到取边前面算：最成线的要拿它定最低得分）
        const int nMinPoints = static_cast<int>(params.number(QStringLiteral("minPoints")));
        const Hlong nNeed = nMinPoints > 0 ? std::max(2, nMinPoints) : std::max<Hlong>(2, nCalipers / 2);
        const QString strFit = params.text(QStringLiteral("fitMode"), QStringLiteral("tukey"));
        // 20261126 ZJH 最成线的：边点由 HALCON 二维测量模型取（候选边全留，找一条对得上够多卡尺的线）
        const bool bConsensus = !bGap && strSelect == QStringLiteral("consensus");
        if (bConsensus) {
            if (const std::optional<ToolResult> failed = metrologyLinePoints(
                    hoImage, nWidth, nHeight, pt, nCalipers, dLength, params.number(QStringLiteral("halfLen"), 30),
                    params.number(QStringLiteral("width"), 6) / 2, params.number(QStringLiteral("sigma"), 1.0),
                    dThreshold, strPolarity, params.number(QStringLiteral("consensusTol"), 3.5), nNeed, htRows, htCols,
                    nOutside)) {
                return *failed;
            }
        }
        // 20261119 ZJH 沿线等距放卡尺
        for (int k = 0; k < nCalipers && !bConsensus; ++k) {
            const double dS = -dLength / 2 + dLength * (k + 0.5) / nCalipers;
            const QPointF ptCal = QPointF(pt.dX, pt.dY) + ptV * dS;
            CaliperScan scan;
            // 20261120 ZJH 这一把出图：跳过，接着量别的
            // 20261125 ZJH 两条边模式按两个强度里小的那个量，取边时再各自按自己的强度筛
            if (!scanCaliper(hoImage, nWidth, nHeight, ptCal.x(), ptCal.y(), pt.dAngleDeg,
                             params.number(QStringLiteral("halfLen"), 30),
                             params.number(QStringLiteral("width"), 6) / 2, params.number(QStringLiteral("sigma"), 1.0),
                             bGap ? std::min(dThreshold, dInnerThreshold) : dThreshold, scan)) {
                ++nOutside;
                continue;
            }
            if (!bGap) {
                const int nEdge = pickEdge(scan, strPolarity, strSelect);
                if (nEdge >= 0) {
                    htRows.Append(scan.listEdges[nEdge].dY);
                    htCols.Append(scan.listEdges[nEdge].dX);
                }
                continue;
            }
            // 20261125 ZJH 两条边：外边 = 从外往里第一条够强的边（或第一次亮过几成）；内边在它以内
            const GapEdges gap = pickGapEdges(scan, gapRule);
            // 20261125 ZJH 按亮度取的边：沿卡尺从起点量这么远的点
            const QPointF ptDir = dirOf(pt.dAngleDeg);
            const QPointF ptStart = ptCal - ptDir * params.number(QStringLiteral("halfLen"), 30);
            if (gap.nOuter >= 0) {
                htRows.Append(scan.listEdges[gap.nOuter].dY);
                htCols.Append(scan.listEdges[gap.nOuter].dX);
            } else if (gap.optOuterPos) {
                const QPointF ptOuter = ptStart + ptDir * *gap.optOuterPos;
                htRows.Append(ptOuter.y());
                htCols.Append(ptOuter.x());
            }
            if (gap.nInner >= 0) {
                htInnerRows.Append(scan.listEdges[gap.nInner].dY);
                htInnerCols.Append(scan.listEdges[gap.nInner].dX);
            } else if (gap.optInnerPos) {
                const QPointF ptInner = ptStart + ptDir * *gap.optInnerPos;
                htInnerRows.Append(ptInner.y());
                htInnerCols.Append(ptInner.x());
            }
        }
        // 20261120 ZJH 整个找线区域都在图外
        if (nOutside == nCalipers) {
            return ToolResult::failure(tool_status::s_nOutOfImage, QStringLiteral("找线区域跑到图外面了"));
        }
        // 20261125 ZJH 两条边的距离
        if (bGap) {
            // 20261125 ZJH 哪条边点太少：说清是外边还是内边
            const bool bOuterLevel = gapRule.dOuterLevel > 0;
            const bool bInnerLevel = gapRule.strInnerSelect == QStringLiteral("level");
            for (const auto& [pRows, strWhich, bLevel, dThr] :
                 {std::tuple{&htRows, QStringLiteral("外边"), bOuterLevel,
                             bOuterLevel ? gapRule.dOuterLevel * 100 : dThreshold},
                  std::tuple{&htInnerRows, QStringLiteral("内边"), bInnerLevel,
                             bInnerLevel ? gapRule.dInnerLevel * 100 : dInnerThreshold}}) {
                // 20261125 ZJH 边没取到回计算失败（−7），不当不良件（docs/11 Q21：测量失败一律回失败码，不算“超限几项”）
                if (pRows->Length() < nNeed) {
                    return ToolResult::failure(
                        tool_status::s_nCalcFailed,
                        QStringLiteral("%1取到的边太少（%2/%3，要 %4 个%5）；看看%1%6（现在 %7）和卡尺方向"
                                       "（要从外往里量）%8")
                            .arg(strWhich)
                            .arg(pRows->Length())
                            .arg(nCalipers)
                            .arg(nNeed)
                            .arg(nOutside > 0 ? QStringLiteral("；%1 把卡尺在图外").arg(nOutside) : QString())
                            .arg(bLevel ? QStringLiteral("亮到几成") : QStringLiteral("强度"))
                            .arg(dThr, 0, 'f', 0)
                            .arg(strWhich == QStringLiteral("内边") && !bLevel && !bOuterLevel
                                     ? QStringLiteral("；也可能外边强度太高，外边没量到、把内边当成了外边")
                                     : QString()));
                }
            }
            const FittedLine lineOuter = fitLinePoints(htRows, htCols, strFit);
            const FittedLine lineInner = fitLinePoints(htInnerRows, htInnerCols, strFit);
            // 20261125 ZJH 内边那段线的中点到外边那条线的垂直距离（docs/11 Q16）
            const double dMidRow = (lineInner.dRb + lineInner.dRe) / 2;
            const double dMidCol = (lineInner.dCb + lineInner.dCe) / 2;
            const double dGap = std::abs(lineOuter.dNr * dMidRow + lineOuter.dNc * dMidCol - lineOuter.dDist);
            result.listItems.append(
                {QStringLiteral("gap"), dGap, true, QStringLiteral("两边距离"), QStringLiteral("px")});
            result.listItems.append({QStringLiteral("angle"), normalizedLineAngle(lineInner, pt.dAngleDeg), true,
                                     QStringLiteral("角度"), QStringLiteral("°"), false});
            result.listItems.append({QStringLiteral("rms"), std::max(lineOuter.dRms, lineInner.dRms), true,
                                     QStringLiteral("拟合残差"), QStringLiteral("px"), false});
            result.listItems.append({QStringLiteral("points"),
                                     static_cast<double>(std::min(htRows.Length(), htInnerRows.Length())), true,
                                     QStringLiteral("边点数"), QString(), false});
            result.listItems.append({QStringLiteral("ratio"),
                                     static_cast<double>(std::min(htRows.Length(), htInnerRows.Length())) / nCalipers,
                                     true, QStringLiteral("取到点的比例"), QString(), false});
            for (const QString& strKey :
                 {QStringLiteral("distance"), QStringLiteral("straightness"), QStringLiteral("length")}) {
                result.listItems.append({strKey, 0, false, QString(), QString(), false});
            }
            for (const FittedLine* pLine : {&lineOuter, &lineInner}) {
                Graphic line;
                line.eKind = Graphic::Kind::Line;
                line.pt1 = QPointF(pLine->dCb, pLine->dRb);
                line.pt2 = QPointF(pLine->dCe, pLine->dRe);
                result.listGraphics.append(line);
            }
            // 20261126 ZJH 几何结果给内边那条（docs/12 第 5 节）
            result.geo.optLine = QLineF(lineInner.dCb, lineInner.dRb, lineInner.dCe, lineInner.dRe);
            result.geo.optPoint = result.geo.optLine->center();
            return result;
        }
        if (htRows.Length() < nNeed) {
            return ToolResult::failure(
                tool_status::s_nNotFound,
                QStringLiteral("取到的边太少（%1/%4，要 %2 个%3），不够拟合直线")
                    .arg(htRows.Length())
                    .arg(nNeed)
                    .arg(nOutside > 0 ? QStringLiteral("；%1 把卡尺在图外").arg(nOutside) : QString())
                    .arg(nCalipers));
        }
        HXLDCont hoContour;
        hoContour.GenContourPolygonXld(htRows, htCols);
        double dRb = 0, dCb = 0, dRe = 0, dCe = 0, dNr = 0, dNc = 0, dDist = 0;
        // 20261119 ZJH 拟合直线：稳健（Tukey）/ 较稳健（Huber）/ 不剔除
        const char* pAlgo =
            strFit == QStringLiteral("huber") ? "huber" : (strFit == QStringLiteral("none") ? "regression" : "tukey");
        hoContour.FitLineContourXld(pAlgo, -1, 0, 5, 2, &dRb, &dCb, &dRe, &dCe, &dNr, &dNc, &dDist);
        double dAngle = std::atan2(-(dRe - dRb), dCe - dCb) / s_dDegToRad;  // 20261119 ZJH 线方向角（逆时针为正）
        // 20261120 ZJH 归到“找线区域的线方向 ± 90°”里：线方向 = 卡尺方向 − 90°。以前归到 (−90, 90]，
        // 近竖直的线会在 +89.9° 和 −89.9° 之间来回跳，按上下限判角度时会误判；现在围着设的方向连续变化
        const double dNominal = pt.dAngleDeg - 90;
        while (dAngle > dNominal + 90) {
            dAngle -= 180;
        }
        while (dAngle <= dNominal - 90) {
            dAngle += 180;
        }
        result.listItems.append({QStringLiteral("angle"), dAngle, true, QStringLiteral("角度"), QStringLiteral("°")});
        // 20261125 ZJH 两边距离只在两条边模式才有；这里不判（已有方案的判定不会因此多出一项）
        result.listItems.append(
            {QStringLiteral("gap"), 0, false, QStringLiteral("两边距离"), QStringLiteral("px"), false});
        // 20261120 ZJH 直线度（边点到拟合线有向距离的最大 − 最小）、残差、长度、点数：缺省不判
        double dLo = 1e18, dHi = -1e18, dSumSq = 0;
        for (Hlong i = 0; i < htRows.Length(); ++i) {
            const double dD = dNr * htRows[i].D() + dNc * htCols[i].D() - dDist;  // 20261120 ZJH 有向距离
            dLo = std::min(dLo, dD);
            dHi = std::max(dHi, dD);
            dSumSq += dD * dD;
        }
        const double dRms = std::sqrt(dSumSq / htRows.Length());
        const double dLineLen = std::hypot(dRe - dRb, dCe - dCb);
        result.listItems.append(
            {QStringLiteral("straightness"), dHi - dLo, true, QStringLiteral("直线度"), QStringLiteral("px"), false});
        result.listItems.append(
            {QStringLiteral("rms"), dRms, true, QStringLiteral("拟合残差"), QStringLiteral("px"), false});
        result.listItems.append(
            {QStringLiteral("length"), dLineLen, true, QStringLiteral("长度"), QStringLiteral("px"), false});
        result.listItems.append({QStringLiteral("points"), static_cast<double>(htRows.Length()), true,
                                 QStringLiteral("边点数"), QString(), false});
        // 20261120 ZJH 取到点的比例 = 边点数 / 卡尺数（缺省不判）
        result.listItems.append({QStringLiteral("ratio"), static_cast<double>(htRows.Length()) / nCalipers, true,
                                 QStringLiteral("取到点的比例"), QString(), false});
        // 20261119 ZJH 到定位点的距离：跟随定位时才有
        if (pose) {
            const double dD = std::abs(dNr * pose->dY + dNc * pose->dX - dDist);
            result.listItems.append(
                {QStringLiteral("distance"), dD, true, QStringLiteral("到定位点的距离"), QStringLiteral("px")});
        } else {
            result.listItems.append(
                {QStringLiteral("distance"), 0, false, QStringLiteral("到定位点的距离"), QStringLiteral("px")});
        }
        Graphic line;
        line.eKind = Graphic::Kind::Line;
        line.pt1 = QPointF(dCb, dRb);
        line.pt2 = QPointF(dCe, dRe);
        result.listGraphics.append(line);
        // 20261126 ZJH 最成线的：把采用的边点也画出来（小十字），调的时候看得出线是凭哪些点定的；线照旧排第一个
        for (Hlong i = 0; bConsensus && i < htRows.Length(); ++i) {
            Graphic cross;
            cross.eKind = Graphic::Kind::Cross;
            cross.pt1 = QPointF(htCols[i].D(), htRows[i].D());
            cross.dRadius = 2;
            result.listGraphics.append(cross);
        }
        // 20261126 ZJH 几何结果：拟合的线、线段中点
        result.geo.optLine = QLineF(line.pt1, line.pt2);
        result.geo.optPoint = result.geo.optLine->center();
        return result;
    });
}

}  // namespace gw
