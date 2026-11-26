// 20261126 ZJH 区域检测工具（docs/12 第 3、4 节）：斑点、浓淡检测。区域（矩形可转、圆、圆环，带掩模）和卡尺一样
// 在图上拖、跟随定位（frame = "tool:<id>"）
#pragma once

#include "gw/core/Tool.h"

namespace gw {

// 20261126 ZJH 斑点：区域里按灰度分出斑点，按面积等筛，出个数、面积、最大斑点的大小和位置
// 用途：缺料、异物、脏污、有无、孔数。找不到斑点不算失败（个数是 0，由判定判）
class BlobTool : public ITool {
public:
    QString type() const override { return QStringLiteral("blob"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    FrameKeys frameKeys() const override;
    QList<ToolAction> actions() const override;
    ToolResult doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                        const QList<QList<ToolRun>>& listHistory) override;
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
};

// 20261126 ZJH 浓淡检测：区域里的平均灰度、灰度差、亮 / 暗像素占比，和记下的好件比
// 用途：有无、正反、表面脏污的粗判、灯坏了
class ShadingTool : public ITool {
public:
    QString type() const override { return QStringLiteral("shading"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    FrameKeys frameKeys() const override;
    QList<ToolAction> actions() const override;
    ToolResult doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                        const QList<QList<ToolRun>>& listHistory) override;
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
};

}  // namespace gw
