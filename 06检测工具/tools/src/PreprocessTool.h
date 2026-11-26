// 20261126 ZJH 图像预处理（用户 2026-11-26 定的第一批补的工具）：反光、噪点、对比度低时先把图处理一下，
// 排在它后面的工具都用处理后的图，直到下一个图像源（执行器按 ToolResult::optImage 换图，见 Executor.h 的 imagesAfter）。
// 一个工具最多叠三步，按 1、2、3 的顺序做；整张图都处理；彩色图先转成灰度。
// 调机画面里选中它时图上显示处理后的效果
#pragma once

#include "gw/core/Tool.h"

namespace gw {

// 20261126 ZJH 图像预处理
// 参数：from（接着前面处理过的图 / 对拍到的原图处理）、step1 ~ step3（做什么）、size1 ~ 3（大小：滤波、形态学）、
//       level1 ~ 3（阈值：固定阈值二值化）、gain1 ~ 3（强度：锐化、调亮度）
// 输出：处理后平均灰度（缺省不判）；处理后的图给后面的工具
class PreprocessTool : public ITool {
public:
    QString type() const override { return QStringLiteral("preprocess"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
};

}  // namespace gw
