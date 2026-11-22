// 20261122 ZJH 测距：选前面两把卡尺，量两条边之间沿第一把卡尺方向的距离（用户 2026-11-22 要：四把卡尺两两测距，
// 1–2、3–4 各加一个测距工具）。不依赖 HALCON：只用卡尺结果里的边点和方向（ToolResult::measured）
#pragma once

#include "gw/core/Tool.h"

namespace gw {

// 20261122 ZJH 测距工具
// 参数：caliperA、caliperB（ParamKind::ToolRef，存 "tool:<id>"）、display（图上画成：segment 线段 / line 直线）
// 输出：距离（px；有标定时判定换成毫米，横竖比例不一样也按毫米算准）
// 图上：沿第一把卡尺方向量的那一段（「图上画成」选直线时延长到整张图），两个边点上各一个十字
class DistanceTool : public ITool {
public:
    QString type() const override { return QStringLiteral("distance"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
};

}  // namespace gw
