// 20261119 ZJH 判定、发送结果（docs/03 第 2 节；不依赖 HALCON）
#pragma once

#include "gw/core/Tool.h"

namespace gw {

// 20261119 ZJH 判定：列出它前面所有工具的全部输出项，逐项启用开关、上下限、补偿（乘系数加偏移）；有标定时换成毫米
// 参数 limits = {"<工具id>.<项>": {"on": bool, "lo": x, "hi": y, "k": 系数, "b": 偏移}}
// 按钮：按最近 20 件定（均值 ± max(3σ, 均值的 1%)；不足 20 拍时用现有的并提示数量）
class JudgeTool : public ITool {
public:
    QString type() const override { return QStringLiteral("judge"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override { return {}; }
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
    QList<ToolAction> actions() const override;
    ToolResult doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                        const QList<QList<ToolRun>>& listHistory) override;

    // 20261119 ZJH 一项的换算：像素 -> 毫米（有标定时）、再乘系数加偏移。返回换算后的值和单位
    static double convert(const ItemValue& item, const Calib& calib, double dK, double dB, QString& strUnitOut);
};

// 20261119 ZJH 发送结果：本期写进程内假 PLC（真协议 P2）。寄存器照原型的 PLC 指令清单（视觉写的那一半）
// 按钮：测试连通（通了才算“输出”这一步做完）
class SendTool : public ITool {
public:
    QString type() const override { return QStringLiteral("send"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override { return {}; }
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
    QList<ToolAction> actions() const override;
    ToolResult doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                        const QList<QList<ToolRun>>& listHistory) override;
};

}  // namespace gw
