// 20261126 ZJH 颜色工具（用户 2026-11-26 定的第一批补的工具）：彩色相机的图上，量一块区域的平均颜色，
// 和〔记下这个颜色〕记的颜色比：颜色差多少、区域里有多少是这个颜色。线序、混料、有无、色标用它。
// 区域（矩形可转、圆、圆环，带掩模）和斑点、浓淡一样在图上拖、跟随定位。
// 别的工具都把彩色图按亮度当灰度图用；只有这个工具看颜色，所以它要的是相机拍到的彩色图
// （排在图像预处理后面时拿到的是灰度图，会明确报）
#pragma once

#include "gw/core/Tool.h"

namespace gw {

// 20261126 ZJH 颜色工具
// 参数：区域那一套（frame、region、x、y、angle、w、h、rIn、rOut、mask）、hTol / sTol / vTol（色相、鲜艳程度、亮度
//       各差多少以内算这个颜色）、refR / refG / refB（〔记下这个颜色〕记的，没记是 −1）
// 输出：颜色占比、颜色差（记过颜色才有）、颜色面积、平均 R / G / B、平均色相 / 饱和度 / 亮度
// 图上：是这个颜色的那几块的轮廓，区域中心写平均颜色和占比
class ColorTool : public ITool {
public:
    QString type() const override { return QStringLiteral("color"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    FrameKeys frameKeys() const override;
    QList<ToolAction> actions() const override;
    ToolResult doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                        const QList<QList<ToolRun>>& listHistory) override;
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
};

// 20261126 ZJH RGB（各 0 ~ 255）换成色相（度，0 ~ 360）、饱和度、亮度（各 0 ~ 255）；给用例直接测
void rgbToHsv(double dR, double dG, double dB, double& dHueDeg, double& dSat, double& dVal);

}  // namespace gw
