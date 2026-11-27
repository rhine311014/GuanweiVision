// 20261127 ZJH AI 找线（docs/19）：深度学习的边缘模型认“哪里是边”，边点还是在原图上用卡尺取亚像素点，
// 只留 AI 认的边附近的，再稳健拟合直线。纹理、划痕、噪声重（卡尺上到处是边）或边很淡（卡尺取不到）时用它。
// 模型两种：HALCON 自带的通用边缘模型（pretrained_dl_edge_extractor.hdl，不用训练，框一下就能用）；
// 标注软件训练的模型包（语义分割，背景 + 边两类：只认标过的那条真边）。
// 框和找线一样（中心、角度、半长、线长），可跟随定位：参数 frame = "tool:<id>" 时框存在定位工具坐标系里
#pragma once

#include <memory>

#include "gw/core/Tool.h"

namespace gw {

// 20261127 ZJH AI 找线
// 参数：frame、x、y、angle、halfLen、length、model（自带 / 模型包）、device、aiSize（AI 看多细）、minConf（AI 置信度门槛）、
//       aiTol（离 AI 认的边多远以内算）、calipers、width、polarity、threshold、sigma、edgeSelect、fill（原图取不到边时）、
//       fitMode、minPoints
// 按钮：导入模型包、存图给标注（存摆正裁好的框图，和推理时喂给模型的是同一块）
// 输出：角度、到定位点的距离、直线度、拟合残差、长度、边点数、取到点的比例、AI 补的点数、AI 置信度；几何结果给拟合的线
class AiLineTool : public ITool {
public:
    AiLineTool();
    ~AiLineTool() override;
    QString type() const override { return QStringLiteral("ailine"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    FrameKeys frameKeys() const override { return {QStringLiteral("x"), QStringLiteral("y"), QStringLiteral("angle")}; }
    QList<ToolAction> actions() const override;
    ToolResult doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                        const QList<QList<ToolRun>>& listHistory) override;
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
    // 20261127 ZJH 预热：载模型、空跑一次（第一拍不因为载模型超时）
    bool warmUp(const ParamSet& params, QString& strErr) override;

    // 20261127 ZJH 实际用的设备（用例看）
    QString deviceText() const;
    // 20261127 ZJH 载入过几次模型（用例查“没变就不重载”）
    int loadCount() const;
    // 20261127 ZJH 上一次推理喂给模型的尺寸（用例查“AI 看多细”管不管用）
    int lastInputWidth() const;
    int lastInputHeight() const;

private:
    struct Impl;  // 20261127 ZJH 模型缓存（HALCON 句柄，不出本模块）
    std::unique_ptr<Impl> m_pImpl;
};

}  // namespace gw
