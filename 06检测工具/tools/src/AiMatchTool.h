// 20261127 ZJH AI 匹配（docs/19，定位工具）：先让深度学习认出件大概在哪，再按轮廓在原地精定位。
// 粗定位用 HALCON 的 Deep Counting：框一个样件当模板，不用训练；它按深层特征找像模板的东西，背景杂、对比度低、
// 噪声重、整圈转、大小变都认。精定位就是轮廓匹配的整套找法（训练框、定位点、掩模、搜索范围、角度范围、缩放、
// 灰度精修……都一样），只是只在 AI 认出来的那几处小范围里找：位置、角度的精度和轮廓匹配一样，又不会认到别处去。
// 轮廓对不上（件变形、反光）时可以选退回 AI 的大概位置（画成要留意的颜色，「分数」这一项没有值，判定缺省判不过）。
// 参数、按钮、模板文件都在轮廓匹配的上面加：多出 AI 相似度门槛、精定位做不做、对不上时怎么办、设备；不支持多模板
#pragma once

#include <memory>

#include "ShapeTool.h"

namespace gw {

class AiMatchTool : public ShapeTool {
public:
    AiMatchTool();
    ~AiMatchTool() override;

    QString type() const override { return QStringLiteral("aimatch"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    QList<ToolAction> actions() const override;
    // 20261127 ZJH 训练：先按轮廓匹配训练，再把训练框里那一块存成 AI 的模板
    ToolResult train(const ToolContext& ctx, ParamSet& params) override;
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
    // 20261127 ZJH 预热：建 AI 模型、备好模板、按搜索范围那么大空跑一次
    bool warmUp(const ParamSet& params, QString& strErr) override;

    // 20261127 ZJH 实际用的设备（用例看）
    QString deviceText() const;
    // 20261127 ZJH 备过几次模板（用例查“没变就不重备”）
    int prepareCount() const;
    // 20261127 ZJH 上一次 AI 找的范围是训练框的多少倍大（耗时差不多和它成正比）
    double lastRatio() const;

private:
    struct Impl;  // 20261127 ZJH AI 模型（HALCON 句柄，不出本模块）
    std::unique_ptr<Impl> m_pImpl;
};

}  // namespace gw
