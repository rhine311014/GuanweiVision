// 20261126 ZJH 清晰度、圆环展开（用户 2026-11-26 同意做的第二批补的工具）。
// 清晰度：一块区域里边缘有多“硬”，调焦时给一个读数，生产中能监控镜头跑焦。
// 圆环展开：把一圈（瓶盖、轴承上绕着印的字）展成一条直的图，排在它后面的工具都在展开后的图上做，
// 直到下一个图像源（和图像预处理一样靠 ToolResult::optImage 换图，见 Executor.h 的 imagesAfter）
#pragma once

#include "gw/core/Tool.h"

namespace gw {

// 20261126 ZJH 清晰度：区域（矩形可转、圆、圆环，带掩模，跟随定位）里边缘强度的均方根
// 参数：区域那一套、best（〔记下最清楚的〕记的，没记是 −1）
// 输出：清晰度（缺省不判）、相对清晰度（和记下的比，百分数；记过才有，缺省判）
class SharpnessTool : public ITool {
public:
    QString type() const override { return QStringLiteral("sharpness"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    FrameKeys frameKeys() const override;
    QList<ToolAction> actions() const override;
    ToolResult doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                        const QList<QList<ToolRun>>& listHistory) override;
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
};

// 20261126 ZJH 圆环展开：图上是一个圆环（和找圆一样拖，圆心跟随定位），沿圆周展成一张“周长 × 环宽”的图
// 参数：frame、cx、cy、rIn、rOut、start（从哪个角度开始）、span（展开多少度）、dir（顺时针 / 逆时针读）、
//       top（外圈在上 / 内圈在上）
// 输出：展开后的宽、高（缺省不判）；展开后的图给后面的工具
class UnwrapTool : public ITool {
public:
    QString type() const override { return QStringLiteral("unwrap"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    // 20261126 ZJH 评审改：「从哪开始」也跟着定位转，所以它是跟随的角度键——换跟随的定位时（重挂）要一起换算，
    // 不然圆心换了、起始角没换，展开图整体错开
    FrameKeys frameKeys() const override {
        return {QStringLiteral("cx"), QStringLiteral("cy"), QStringLiteral("start")};
    }
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
};

}  // namespace gw
