// 20261119 ZJH 不依赖 HALCON 的两个工具：图像源、假工具（P0）
#pragma once

#include "gw/core/Tool.h"

namespace gw {

// 20261119 ZJH 图像源：选相机、曝光、增益。取图由运行器按这些参数做；run 只检查图有没有到
class SourceTool : public ITool {
public:
    QString type() const override { return QStringLiteral("source"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override { return {}; }
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
};

// 20261119 ZJH 假工具：按参数返回指定状态、耗时、输出值，或抛异常。测超时和失败路径用，不进工具库
class FakeTool : public ITool {
public:
    QString type() const override { return QStringLiteral("fake"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
};

}  // namespace gw
