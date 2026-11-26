// 20261126 ZJH 多点拟合（用户 2026-11-26 同意做的第二批补的工具）：拿前面几个工具量到的点拟合一条直线或一个圆
// （几把卡尺的边点拟合成一条边、几个孔心拟合成分布圆）。不依赖 HALCON：只用前面工具的几何结果（ToolResult::geo）
#pragma once

#include "gw/core/Tool.h"

namespace gw {

// 20261126 ZJH 多点拟合
// 参数：what（拟合直线 / 圆）、p1 ~ p6（ParamKind::ToolRef，选前面给得出点的工具；直线至少 2 个、圆至少 3 个）
// 输出：直线——角度、拟合残差、最大偏差、点数；圆——直径、圆心 X / Y、圆度、拟合残差、点数
// 图上：拟合出的线（圆）、用到的各个点；几何结果给线（圆、圆心）
class FitTool : public ITool {
public:
    QString type() const override { return QStringLiteral("fit"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
};

}  // namespace gw
