// 20261128 ZJH 生产画面底部的测量图表（用户 2026-11-28 要能看折线图、柱状图）
// 每个测量项一小格：折线图画最近 N 件的值怎么走，柱状图画最近 N 件的分布（直方图）；都画上下限，格子标题写 CPK。
// 只画，不能点；数据由生产画面每拍给一次（和测量表同一份统计）
#pragma once

#include <QList>
#include <QString>
#include <QWidget>
#include <optional>

namespace gw {

// 20261128 ZJH 一个测量项要画的东西
struct ChartSeries {
    QString strTitle;              // 20261128 ZJH 格子标题：拍照位、项名
    QString strUnit;               // 20261128 ZJH 单位
    QList<double> listValues;      // 20261128 ZJH 最近 N 件的值，旧的在前
    bool bLimits = false;          // 20261128 ZJH 定了上下限没有
    double dLo = 0;                // 20261128 ZJH 下限
    double dHi = 0;                // 20261128 ZJH 上限
    std::optional<double> optCpk;  // 20261128 ZJH CPK；件数不够为空
};

class MeasureChart : public QWidget {
    Q_OBJECT

public:
    enum class Kind { Line, Bar };  // 20261128 ZJH 折线图、柱状图（分布）

    explicit MeasureChart(QWidget* pParent = nullptr);
    void setKind(Kind eKind);
    Kind kind() const { return m_eKind; }
    void setSeries(const QList<ChartSeries>& listSeries);
    const QList<ChartSeries>& series() const { return m_listSeries; }

protected:
    void paintEvent(QPaintEvent* pEvent) override;

private:
    Kind m_eKind = Kind::Line;
    QList<ChartSeries> m_listSeries;
};

}  // namespace gw
