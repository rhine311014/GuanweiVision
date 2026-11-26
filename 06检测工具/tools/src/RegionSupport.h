// 20261126 ZJH 检测区域转 HALCON 区域（docs/12 第 2 节）：斑点、浓淡、读码共用。只在 tools 内部用
#pragma once

#include <halconcpp/HalconCpp.h>

#include "gw/core/Region.h"

namespace gw {

// 20261126 ZJH 区域（图像坐标）转 HALCON 区域：形状减去掩模
// 参数: region - 放好的区域; nWidth、nHeight - 图的大小; hoOut - 结果; failure - 失败时的结果
// 注意: HALCON 生成区域时按系统参数 width、height 裁剪，建图时这两个参数跟着改；调用前要先把这张图转成 HImage
// 返回: 形状有一部分在图外报 −105（不悄悄切掉一块再算）；掩模把区域全涂掉报 −107；成功 true
bool regionToHalcon(const PlacedRegion& region, int nWidth, int nHeight, HalconCpp::HRegion& hoOut,
                    ToolResult& failure);

// 20261126 ZJH 工具 run 开头用：按参数、这一件上跟随的位姿放区域，再转 HALCON 区域
// 参数: ctx - 运行上下文（跟随的位姿）; params - 工具参数; nWidth、nHeight - 图的大小;
//       regionOut - 放到图上的区域（画图用）; hoOut - HALCON 区域; failure - 失败时的结果
// 返回: 参数不对报 −107（说清哪一项）；出图、全涂掉同 regionToHalcon
bool placeHalconRegion(const ToolContext& ctx, const ParamSet& params, int nWidth, int nHeight, PlacedRegion& regionOut,
                       HalconCpp::HRegion& hoOut, ToolResult& failure);

}  // namespace gw
