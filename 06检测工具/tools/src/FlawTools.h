// 20261126 ZJH 边缘缺陷、划痕（用户 2026-11-26 同意做的第二批补的工具）。
// 边缘缺陷：沿一条直边或一个整圆密密地排卡尺取边点，拟合出边，看哪些边点离拟合出的边太远（毛刺、缺口、崩边）。
// 划痕：一块区域里找细长的亮线 / 暗线。
// 框、区域都可跟随定位（frame = "tool:<id>"）
#pragma once

#include "gw/core/Tool.h"

namespace gw {

// 20261126 ZJH 边缘缺陷
// 参数：frame、edge（直边 / 整圆）、x、y、angle、halfLen、width（直边：和找线一样的斜框，width 是沿边的长度）、
//       rIn、rOut（整圆：圆环）、calipers、caliperWidth、polarity、threshold、sigma、edgeSelect、
//       tol（边点离拟合出的边多远算缺陷）、minRun（连着几把卡尺都超才算一处）
// 输出：最大偏差、缺陷处数；最长一处的长度、缺陷总长、没取到边的卡尺数（缺省不判）
// 图上：拟合出的边；超差的边点、没取到边的卡尺位置画红十字
class EdgeFlawTool : public ITool {
public:
    QString type() const override { return QStringLiteral("edgeflaw"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    FrameKeys frameKeys() const override { return {QStringLiteral("x"), QStringLiteral("y"), QStringLiteral("angle")}; }
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
};

// 20261126 ZJH 划痕：区域（矩形可转、圆、圆环，带掩模）里找细长的线
// 参数：区域那一套、what（暗划痕 / 亮划痕）、lineWidth（最宽多宽）、contrast（和周围差多少灰度）、minLen（最短多长）
// 输出：条数、最长一条的长度；总长度（缺省不判）
// 图上：每条划痕的走向
class ScratchTool : public ITool {
public:
    QString type() const override { return QStringLiteral("scratch"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    FrameKeys frameKeys() const override;
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
};

}  // namespace gw
