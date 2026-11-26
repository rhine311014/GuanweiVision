// 20261126 ZJH 点胶检测（docs/12 第 8 节）：沿示教的胶路每隔一段放一把横着胶的卡尺，量胶的两条边：胶宽、偏位、断胶。
// 用 HALCON 卡尺（和卡尺、找线同一套），不用深度学习；胶路跟随定位
#pragma once

#include "gw/core/Tool.h"

namespace gw {

// 20261126 ZJH 点胶检测工具
class GlueTool : public ITool {
public:
    QString type() const override { return QStringLiteral("glue"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    FrameKeys frameKeys() const override;
    QList<ToolAction> actions() const override;
    ToolResult doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                        const QList<QList<ToolRun>>& listHistory) override;
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
};

}  // namespace gw
