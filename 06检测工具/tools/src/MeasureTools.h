// 20261119 ZJH 测量类工具（docs/03 第 2 节）：卡尺、找圆、找线。三者都靠沿卡尺量边（HalconSupport::scanCaliper）
// 框都可跟随定位：参数 frame = "tool:<id>" 时，框的点、角度存在定位工具坐标系里
#pragma once

#include "gw/core/Tool.h"

namespace gw {

// 20261119 ZJH 卡尺：单边（量位置）或边对（量宽度）；读数条显示投影灰度曲线、采用的边和候选边
class CaliperTool : public ITool {
public:
    QString type() const override { return QStringLiteral("caliper"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    FrameKeys frameKeys() const override { return {QStringLiteral("x"), QStringLiteral("y"), QStringLiteral("angle")}; }
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
    QList<ToolAction> actions() const override;
    ToolResult doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                        const QList<QList<ToolRun>>& listHistory) override;
};

// 20261119 ZJH 找圆：圆环上一圈卡尺取边点，拟合圆并剔除离群点
class CircleTool : public ITool {
public:
    QString type() const override { return QStringLiteral("circle"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    // 20261130 ZJH 起始角也跟着定位工具转（评审提：件转了，只放在一段弧上的卡尺得跟着转，不然落到弧外面去；
    // 和圆环展开的「从哪开始」一个做法，待确认 Y5）
    FrameKeys frameKeys() const override {
        return {QStringLiteral("cx"), QStringLiteral("cy"), QStringLiteral("arcStart")};
    }
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
    QList<ToolAction> actions() const override;
    ToolResult doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                        const QList<QList<ToolRun>>& listHistory) override;

private:
    // 20261130 ZJH 〔自动调〕：在圆环里找最成圆的那圈边，把圆环、起始角、弧长、极性、卡尺宽度、平滑一起调好
    ToolResult autoTune(const ToolContext& ctx, ParamSet& params);
};

// 20261119 ZJH 找线：沿一个矩形排几把卡尺取边点，拟合直线；输出角度和到定位点的距离
class LineTool : public ITool {
public:
    QString type() const override { return QStringLiteral("line"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    FrameKeys frameKeys() const override { return {QStringLiteral("x"), QStringLiteral("y"), QStringLiteral("angle")}; }
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
};

}  // namespace gw
