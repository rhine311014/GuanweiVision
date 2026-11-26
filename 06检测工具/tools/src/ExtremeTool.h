// 20261127 ZJH 极值点（补工具第三批，docs/16）：一个斜框里并排排一排卡尺，都沿箭头方向量；每把卡尺取一条边，
// 再在这些边点里挑沿箭头最远（或最近）的那个。针尖、端子高度、焊点最高点、最长的一根引脚用它。
// 框可跟随定位（frame = "tool:<id>"）
#pragma once

#include "gw/core/Tool.h"

namespace gw {

// 20261127 ZJH 极值点
// 参数：frame、x、y、angle、halfLen、width（和找线一样的斜框：箭头是卡尺量的方向，width 是横着排卡尺的总宽）、
//       which（沿箭头最远的 / 最近的）、calipers、caliperWidth、polarity、threshold、sigma
// 输出：极值点 X / Y、高度（极值点沿箭头离框底边多远）；高低差（各把卡尺的边点里最远和最近差多少）、
//       取到边的卡尺数（缺省不判）
// 图上：极值点上一个十字、过极值点横着的一条线；每把卡尺取到的边点一个小十字
// 几何结果：点 = 极值点；线 = 过极值点、和箭头垂直的那条线（后面的几何运算、多点拟合能接着用）
class ExtremeTool : public ITool {
public:
    QString type() const override { return QStringLiteral("extreme"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    FrameKeys frameKeys() const override { return {QStringLiteral("x"), QStringLiteral("y"), QStringLiteral("angle")}; }
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
};

}  // namespace gw
