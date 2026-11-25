// 20261126 ZJH 几何运算（docs/12 第 5 节）：拿前面工具给出的点、线、圆（ToolResult::geo）算点点距、点线距、
// 两线夹角、两线交点、两线距离、圆心距。不找边、不依赖 HALCON；有标定时距离、夹角按毫米算准（横竖比例不一样也对）
#pragma once

#include "gw/core/Tool.h"

namespace gw {

// 20261126 ZJH 几何运算工具
// 参数：op（算什么）；按 op 显示的“第一个 / 第二个”选工具（ParamKind::ToolRef，只列给得出所需几何的工具类型）
// 输出：按 op 不同——距离（px）、X / Y 方向距离（点到点）、夹角（0 ~ 90°）和带方向的角度、交点 X / Y
// 交点模式给出几何结果的点（几何运算可以接几何运算）
class GeometryTool : public ITool {
public:
    QString type() const override { return QStringLiteral("geometry"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
};

}  // namespace gw
