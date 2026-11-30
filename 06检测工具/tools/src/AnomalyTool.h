// 20261129 ZJH 异常检测（docs/21）：无监督缺陷检测。只拿好件的图在标注软件里训练（HALCON 的普通异常检测或全局上下文
// 异常检测），观微导入模型包推理：出异常分数、判不判异常、异常区域，图上画热力图和异常区域的轮廓。
// 判法照标注软件评估时的后处理（AnomalyPost.h），两边判的才对得上。
// 区域和深度学习工具一样（矩形、圆、圆环，带掩模，可跟随定位）：区域按方向摆正裁出来喂给模型，〔存图给标注〕存的就是这一块
#pragma once

#include <memory>
#include <vector>

#include "gw/core/Tool.h"

namespace gw {

// 20261129 ZJH 异常检测
// 参数：区域、设备、判异常的分数、异常区域的分数、区域往外长到的分数、每块面积下限、图上画、每拍存框图给标注、最多存几张、存图给标注的目录
// 按钮：导入模型包（只收异常检测的包）、存图给标注（存摆正裁好的区域图）
// 输出：是否异常（缺省判 0 ~ 0）、异常分数、异常区域面积、异常块数、最大一块面积
class AnomalyTool : public ITool {
public:
    AnomalyTool();
    ~AnomalyTool() override;
    QString type() const override { return QStringLiteral("anomaly"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    FrameKeys frameKeys() const override;
    QList<ToolAction> actions() const override;
    ToolResult doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                        const QList<QList<ToolRun>>& listHistory) override;
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
    // 20261129 ZJH 预热：读包、载模型、输入尺寸的空图空跑一次；没导入、包坏、设备不行都报失败
    bool warmUp(const ParamSet& params, QString& strErr) override;

    // 20261129 ZJH 实际用的设备（用例和状态栏看）
    QString deviceText() const;
    // 20261129 ZJH 载入过几次模型（用例查“没变就不重载”）
    int loadCount() const;
    // 20261129 ZJH 上一次推理（不含取图、后处理）用了多少毫秒（用例量耗时）
    double lastInferMs() const;
    // 20261129 ZJH 上一次运行模型吐的异常图（拼回后、没扣好件底图；行优先，nW × nH）：用例算好件底图用
    const std::vector<float>& lastAnomalyMap(int& nW, int& nH) const;

private:
    struct Impl;  // 20261129 ZJH 模型缓存（HALCON 句柄，不出本模块）、存图计数
    std::unique_ptr<Impl> m_pImpl;
};

}  // namespace gw
