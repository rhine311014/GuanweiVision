// 20261127 ZJH 找椭圆（补工具第三批，docs/16）：和找圆一样在图上摆一个圆环，一圈卡尺从里往外取边点，拟合椭圆。
// 斜着看的圆孔、椭圆形的件、压扁了的圈用它。圆环可跟随定位（frame = "tool:<id>"）
#pragma once

#include "gw/core/Tool.h"

namespace gw {

// 20261127 ZJH 找椭圆
// 参数：frame、cx、cy、rIn、rOut（圆环：椭圆的整条边要落在内外圈之间，所以内圈比短半轴小、外圈比长半轴大）、
//       polarity、edgeSelect、calipers、width（卡尺宽度）、threshold、sigma、fitMode、minPoints
// 输出：长轴、短轴、中心 X / Y、角度（长轴方向，−90° ~ 90°）；短轴比长轴、最大偏差、拟合残差、边点数（缺省不判）
// 图上：拟合出的椭圆、长轴、中心十字
// 几何结果：点 = 中心；线 = 长轴（后面的几何运算、多点拟合能接着用）
class EllipseTool : public ITool {
public:
    QString type() const override { return QStringLiteral("ellipse"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    FrameKeys frameKeys() const override { return {QStringLiteral("cx"), QStringLiteral("cy"), QString()}; }
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
};

}  // namespace gw
