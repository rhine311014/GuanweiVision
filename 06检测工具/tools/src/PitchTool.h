// 20261126 ZJH 多边间距（用户 2026-11-26 定的第一批补的工具）：一把卡尺上把所有的亮条（或暗条、或每条边）都量出来，
// 出个数、宽度和间距的平均 / 最大 / 最小。连接器引脚、金手指、齿距这类一排重复的东西用它。
// 框可跟随定位；读数条照卡尺显示投影灰度曲线和采用的边
#pragma once

#include "gw/core/Tool.h"

namespace gw {

// 20261126 ZJH 多边间距
// 参数：frame、x、y、angle、halfLen、width、what（找亮条 / 暗条 / 每条边）、threshold、sigma、minWidth、maxWidth
// 输出：个数、平均 / 最小 / 最大宽度、平均 / 最小 / 最大间距（相邻两条中心到中心；找每条边时是相邻两条边的距离）
// 图上：采用的每条边一道短线，每一条的中心一个小十字
class PitchTool : public ITool {
public:
    QString type() const override { return QStringLiteral("pitch"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    FrameKeys frameKeys() const override { return {QStringLiteral("x"), QStringLiteral("y"), QStringLiteral("angle")}; }
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
};

}  // namespace gw
