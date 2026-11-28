// 20261128 ZJH 生产画面底部的测量图表
#include "MeasureChart.h"

#include <QFontMetrics>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>
#include <utility>

namespace gw {

namespace {

// 20261128 ZJH 画图用的颜色（自己画，样式表管不到；和 Theme.cpp 的配色表同一套值）
const QColor s_colorBack(0x10, 0x14, 0x1a);   // 20261128 ZJH 整块的底
const QColor s_colorCell(0x16, 0x1b, 0x22);   // 20261128 ZJH 每格的底
const QColor s_colorLine(0x2b, 0x33, 0x3f);   // 20261128 ZJH 格子边、网格
const QColor s_colorTitle(0xaa, 0xb6, 0xc6);  // 20261128 ZJH 格子标题
const QColor s_colorMuted(0x8d, 0x9a, 0xad);  // 20261128 ZJH 刻度字、没数据的提示、均值线
const QColor s_colorData(0x4a, 0x86, 0xe8);   // 20261128 ZJH 折线、柱子
const QColor s_colorOk(0x40, 0xd6, 0x8c);     // 20261128 ZJH CPK 够了
const QColor s_colorWarn(0xff, 0xc8, 0x50);   // 20261128 ZJH CPK < 1.33
const QColor s_colorNg(0xff, 0x5c, 0x5c);     // 20261128 ZJH 超上下限的点、柱子，上下限线，CPK < 1.0
constexpr int s_nCellMinWidth = 240;          // 20261128 ZJH 一格最窄（再窄一行少放几格）
constexpr int s_nCellGap = 4;                 // 20261128 ZJH 格子之间留白
constexpr int s_nAxisWidth = 48;              // 20261128 ZJH 左边写刻度的宽度
constexpr int s_nMinBins = 5;                 // 20261128 ZJH 柱状图最少几根柱子
constexpr int s_nMaxBins = 16;                // 20261128 ZJH 柱状图最多几根柱子
constexpr int s_nDotsUpTo = 60;               // 20261128 ZJH 件数不超过这个时每个点都画个小圆点
constexpr double s_dRangePad = 0.08;          // 20261128 ZJH 纵向（柱状图是横向）上下各多留这么多
constexpr double s_dCpkGood = 1.33;           // 20261128 ZJH CPK 够了（和测量表同一条线）
constexpr double s_dCpkBad = 1.0;             // 20261128 ZJH CPK 不够

// 20261128 ZJH CPK 的颜色：没有灰、< 1.0 红、< 1.33 黄、够了绿
QColor cpkColor(const std::optional<double>& optCpk) {
    if (!optCpk) {
        return s_colorMuted;
    }
    return *optCpk < s_dCpkBad ? s_colorNg : (*optCpk < s_dCpkGood ? s_colorWarn : s_colorOk);
}

// 20261128 ZJH 数值范围：值和上下限都包进去，上下各留一点；全一样时撑开一点
std::pair<double, double> rangeOf(const ChartSeries& series) {
    double dMin = *std::min_element(series.listValues.begin(), series.listValues.end());
    double dMax = *std::max_element(series.listValues.begin(), series.listValues.end());
    if (series.bLimits) {
        dMin = std::min(dMin, series.dLo);
        dMax = std::max(dMax, series.dHi);
    }
    double dSpan = dMax - dMin;
    // 20261128 ZJH 只有一个值、或者值全一样又没上下限：按值的大小撑开（值是 0 时撑开 1）
    if (dSpan <= 0) {
        dSpan = std::abs(dMax) > 0 ? std::abs(dMax) * 0.1 : 1.0;
        dMin -= dSpan / 2;
        dMax += dSpan / 2;
    }
    return {dMin - dSpan * s_dRangePad, dMax + dSpan * s_dRangePad};
}

// 20261128 ZJH 刻度上的数：和测量表一样 4 位小数
QString numText(double dValue) {
    return QString::number(dValue, 'f', 4);
}

// 20261128 ZJH 一条水平虚线（折线图的上下限、均值）和它左边的刻度字
void drawLevel(QPainter& painter, const QRectF& rectPlot, double dY, const QColor& color, const QString& strText) {
    painter.setPen(QPen(color, 1, Qt::DashLine));
    painter.drawLine(QPointF(rectPlot.left(), dY), QPointF(rectPlot.right(), dY));
    painter.setPen(color);
    const QRectF rectText(rectPlot.left() - s_nAxisWidth, dY - 8, s_nAxisWidth - 4, 16);
    painter.drawText(rectText, Qt::AlignRight | Qt::AlignVCenter, strText);
}

// 20261128 ZJH 折线图：横向是第几件（旧的在左），纵向是值
void drawLine(QPainter& painter, const QRectF& rectPlot, const ChartSeries& series) {
    const std::pair<double, double> range = rangeOf(series);
    const double dLo = range.first;   // 20261128 ZJH 画的范围下头
    const double dHi = range.second;  // 20261128 ZJH 画的范围上头
    const auto mapY = [&](double dValue) {
        return rectPlot.bottom() - (dValue - dLo) / (dHi - dLo) * rectPlot.height();
    };
    const qsizetype nCount = series.listValues.size();
    const auto mapX = [&](qsizetype i) {
        return nCount <= 1 ? rectPlot.center().x() : rectPlot.left() + rectPlot.width() * i / (nCount - 1);
    };
    // 20261128 ZJH 上下限（红虚线）、均值（灰虚线）；没定上下限时左边写最大、最小值
    double dSum = 0;
    for (const double dValue : series.listValues) {
        dSum += dValue;
    }
    const double dMean = dSum / nCount;
    if (series.bLimits) {
        drawLevel(painter, rectPlot, mapY(series.dHi), s_colorNg, numText(series.dHi));
        drawLevel(painter, rectPlot, mapY(series.dLo), s_colorNg, numText(series.dLo));
    } else {
        const auto [itMin, itMax] = std::minmax_element(series.listValues.begin(), series.listValues.end());
        drawLevel(painter, rectPlot, mapY(*itMax), s_colorLine, numText(*itMax));
        drawLevel(painter, rectPlot, mapY(*itMin), s_colorLine, numText(*itMin));
    }
    drawLevel(painter, rectPlot, mapY(dMean), s_colorMuted, QString());
    // 20261128 ZJH 折线
    QPainterPath path;
    for (qsizetype i = 0; i < nCount; ++i) {
        const QPointF pt(mapX(i), mapY(series.listValues[i]));
        if (i == 0) {
            path.moveTo(pt);
        } else {
            path.lineTo(pt);
        }
    }
    painter.setPen(QPen(s_colorData, 1.5));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(path);
    // 20261128 ZJH 点：超上下限的红点一直画；件数不多时每个点都画
    painter.setPen(Qt::NoPen);
    for (qsizetype i = 0; i < nCount; ++i) {
        const double dValue = series.listValues[i];
        const bool bOut = series.bLimits && (dValue < series.dLo || dValue > series.dHi);
        if (bOut || nCount <= s_nDotsUpTo) {
            painter.setBrush(bOut ? s_colorNg : s_colorData);
            painter.drawEllipse(QPointF(mapX(i), mapY(dValue)), bOut ? 3.0 : 2.0, bOut ? 3.0 : 2.0);
        }
    }
}

// 20261128 ZJH 柱状图（分布）：横向是值，纵向是落在这一段里的件数；超上下限那一段的柱子红
void drawBar(QPainter& painter, const QRectF& rectPlot, const ChartSeries& series) {
    const std::pair<double, double> range = rangeOf(series);
    const double dLo = range.first;   // 20261128 ZJH 画的范围下头
    const double dHi = range.second;  // 20261128 ZJH 画的范围上头
    const qsizetype nCount = series.listValues.size();
    const int nBins = std::clamp(static_cast<int>(std::sqrt(static_cast<double>(nCount))) + 1, s_nMinBins, s_nMaxBins);
    QList<int> listBins(nBins, 0);
    for (const double dValue : series.listValues) {
        const int nBin = std::clamp(static_cast<int>((dValue - dLo) / (dHi - dLo) * nBins), 0, nBins - 1);
        ++listBins[nBin];
    }
    const int nMaxBin = *std::max_element(listBins.begin(), listBins.end());
    const auto mapX = [&](double dValue) { return rectPlot.left() + (dValue - dLo) / (dHi - dLo) * rectPlot.width(); };
    const double dBinWidth = rectPlot.width() / nBins;
    painter.setPen(Qt::NoPen);
    for (int k = 0; k < nBins; ++k) {
        if (listBins[k] == 0) {
            continue;
        }
        const double dCenter = dLo + (dHi - dLo) * (k + 0.5) / nBins;
        const bool bOut = series.bLimits && (dCenter < series.dLo || dCenter > series.dHi);
        const double dH = rectPlot.height() * listBins[k] / nMaxBin;
        painter.setBrush(bOut ? s_colorNg : s_colorData);
        painter.drawRect(QRectF(rectPlot.left() + dBinWidth * k + 1, rectPlot.bottom() - dH, dBinWidth - 2, dH));
    }
    // 20261128 ZJH 上下限（红虚线竖着画），顶上写数；左边写最高那根是几件
    painter.setPen(s_colorMuted);
    painter.drawText(QRectF(rectPlot.left() - s_nAxisWidth, rectPlot.top() - 8, s_nAxisWidth - 4, 16),
                     Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("%1 件").arg(nMaxBin));
    if (series.bLimits) {
        for (const double dLimit : {series.dLo, series.dHi}) {
            const double dX = mapX(dLimit);
            painter.setPen(QPen(s_colorNg, 1, Qt::DashLine));
            painter.drawLine(QPointF(dX, rectPlot.top()), QPointF(dX, rectPlot.bottom()));
        }
    }
    // 20261128 ZJH 底下一条基线
    painter.setPen(s_colorLine);
    painter.drawLine(rectPlot.bottomLeft(), rectPlot.bottomRight());
}

}  // namespace

MeasureChart::MeasureChart(QWidget* pParent) : QWidget(pParent) {
    setAttribute(Qt::WA_OpaquePaintEvent);
    setMinimumHeight(120);
}

void MeasureChart::setKind(Kind eKind) {
    m_eKind = eKind;
    update();
}

void MeasureChart::setSeries(const QList<ChartSeries>& listSeries) {
    m_listSeries = listSeries;
    update();
}

void MeasureChart::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillRect(rect(), s_colorBack);
    QFont fontSmall = font();
    fontSmall.setPixelSize(11);
    painter.setFont(fontSmall);
    // 20261128 ZJH 一项都没有
    if (m_listSeries.isEmpty()) {
        painter.setPen(s_colorMuted);
        painter.drawText(rect(), Qt::AlignCenter, QStringLiteral("还没有测量项"));
        return;
    }
    // 20261128 ZJH 排格子：一行放得下几格就放几格，放不下换行
    const int nCount = static_cast<int>(m_listSeries.size());
    const int nCols = std::clamp(width() / s_nCellMinWidth, 1, nCount);
    const int nRows = (nCount + nCols - 1) / nCols;
    const double dCellW = static_cast<double>(width() - s_nCellGap) / nCols;
    const double dCellH = static_cast<double>(height() - s_nCellGap) / nRows;
    const QFontMetrics fm(fontSmall);
    for (int i = 0; i < nCount; ++i) {
        const ChartSeries& series = m_listSeries[i];
        const QRectF rectCell(s_nCellGap + dCellW * (i % nCols), s_nCellGap + dCellH * (i / nCols), dCellW - s_nCellGap,
                              dCellH - s_nCellGap);
        painter.setPen(s_colorLine);
        painter.setBrush(s_colorCell);
        painter.drawRoundedRect(rectCell, 4, 4);
        // 20261128 ZJH 标题：左边项名，右边 CPK（上色）
        const QRectF rectTitle(rectCell.left() + 6, rectCell.top() + 2, rectCell.width() - 12, fm.height() + 4);
        const QString strCpk =
            series.optCpk ? QStringLiteral("CPK %1").arg(*series.optCpk, 0, 'f', 2) : QStringLiteral("CPK —");
        const int nCpkWidth = fm.horizontalAdvance(strCpk);
        painter.setPen(cpkColor(series.optCpk));
        painter.drawText(rectTitle, Qt::AlignRight | Qt::AlignVCenter, strCpk);
        const QString strTitle = series.strUnit.isEmpty()
                                     ? series.strTitle
                                     : QStringLiteral("%1（%2）").arg(series.strTitle, series.strUnit);
        painter.setPen(s_colorTitle);
        painter.drawText(rectTitle.adjusted(0, 0, -nCpkWidth - 8, 0), Qt::AlignLeft | Qt::AlignVCenter,
                         fm.elidedText(strTitle, Qt::ElideRight, static_cast<int>(rectTitle.width()) - nCpkWidth - 8));
        // 20261128 ZJH 画图的那块：左边留出写刻度的地方
        const QRectF rectPlot(rectCell.left() + s_nAxisWidth, rectTitle.bottom() + 8,
                              rectCell.width() - s_nAxisWidth - 10, rectCell.bottom() - rectTitle.bottom() - 16);
        if (rectPlot.width() < 10 || rectPlot.height() < 10) {
            continue;
        }
        if (series.listValues.isEmpty()) {
            painter.setPen(s_colorMuted);
            painter.drawText(rectPlot, Qt::AlignCenter, QStringLiteral("还没有数据"));
            continue;
        }
        if (m_eKind == Kind::Line) {
            drawLine(painter, rectPlot, series);
        } else {
            drawBar(painter, rectPlot, series);
        }
    }
}

}  // namespace gw
