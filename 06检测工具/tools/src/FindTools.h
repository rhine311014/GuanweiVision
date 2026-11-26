// 20261126 ZJH 找角点、找矩形（用户 2026-11-26 定的第一批补的工具）：都是在一个框里用找线找几条边，再求交点。
// 边怎么找（卡尺、极性、边强度、取哪条边、最成线的、剔除离群点）和找线是同一段代码，这里只管摆卡尺和算交点。
// 框可跟随定位：参数 frame = "tool:<id>" 时，框的中心、角度存在定位工具坐标系里
#pragma once

#include "gw/core/Tool.h"

namespace gw {

// 20261126 ZJH 找角点：框的中心放在角上；沿箭头方向量一条边、沿箭头向右转 90° 的方向量另一条边，出交点和夹角
// 参数：frame、x、y、angle、halfLen（沿箭头的半长）、width（另一边的全长）、calipers、caliperWidth、polarity、
//       threshold、sigma、edgeSelect、consensusTol、fitMode、minPoints
// 输出：角点 X / Y、夹角、第一条边角度、边点数；几何结果给角点和第一条边
class CornerTool : public ITool {
public:
    QString type() const override { return QStringLiteral("corner"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    FrameKeys frameKeys() const override { return {QStringLiteral("x"), QStringLiteral("y"), QStringLiteral("angle")}; }
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
};

// 20261126 ZJH 找矩形：框大致套在矩形的四条边上；每条边在框边里外各「找多远」的带子里从外往里量，
// 四条线两两求交得四个角，出中心、角度、宽、高
// 参数：frame、x、y、angle、halfLen（沿箭头的半长）、width（另一边的全长）、search（找多远）、cover（每条边中间
//       放卡尺的那一段占几成）、calipers、caliperWidth、polarity、threshold、sigma、edgeSelect、consensusTol、
//       fitMode、minPoints
// 输出：中心 X / Y、角度、宽（沿箭头）、高、垂直度偏差、边点数；几何结果给中心和箭头右手边那条边
class RectangleTool : public ITool {
public:
    QString type() const override { return QStringLiteral("rectangle"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    FrameKeys frameKeys() const override { return {QStringLiteral("x"), QStringLiteral("y"), QStringLiteral("angle")}; }
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
};

}  // namespace gw
