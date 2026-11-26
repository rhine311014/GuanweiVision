// 20261126 ZJH 检测区域转 HALCON 区域实现
#include "RegionSupport.h"

#include <numbers>

#include "HalconSupport.h"

namespace gw {

using namespace HalconCpp;

// 20261126 ZJH 区域转 HALCON
bool regionToHalcon(const PlacedRegion& region, int nWidth, int nHeight, HRegion& hoOut, ToolResult& failure) {
    // 20261126 ZJH 形状的四个角（圆、圆环是外接方框）都要在图里：像素中心 0 ~ 宽−1，像素本身到 ±0.5
    for (const QPointF& pt : region.corners()) {
        if (pt.x() < -0.5 || pt.y() < -0.5 || pt.x() > nWidth - 0.5 || pt.y() > nHeight - 0.5) {
            failure = ToolResult::failure(tool_status::s_nOutOfImage,
                                          QStringLiteral("区域跑到图外面了，把区域挪回图里或者缩小一点"));
            return false;
        }
    }
    HRegion hoShape;
    // 20261126 ZJH 按形状生成：矩形（方向和区域一致，HALCON 的 phi 也是逆时针为正）、圆、圆环
    switch (region.eKind) {
        case RegionKind::Rect:
            hoShape.GenRectangle2(region.ptCenter.y(), region.ptCenter.x(), region.dAngleDeg * std::numbers::pi / 180.0,
                                  region.dW / 2, region.dH / 2);
            break;
        case RegionKind::Circle:
            hoShape.GenCircle(region.ptCenter.y(), region.ptCenter.x(), region.dROut);
            break;
        case RegionKind::Ring: {
            HRegion hoOuter, hoInner;
            hoOuter.GenCircle(region.ptCenter.y(), region.ptCenter.x(), region.dROut);
            // 20261126 ZJH 内半径 0 时没有内圆
            if (region.dRIn > 0) {
                hoInner.GenCircle(region.ptCenter.y(), region.ptCenter.x(), region.dRIn);
                hoShape = hoOuter.Difference(hoInner);
            } else {
                hoShape = hoOuter;
            }
            break;
        }
    }
    // 20261126 ZJH 掩模：按顺序涂的并进来、擦的减出去（和画布上画的一样），最后从形状里减掉
    if (!region.listMask.isEmpty()) {
        HRegion hoMask;
        hoMask.GenEmptyRegion();
        for (const RegionMaskDot& dot : region.listMask) {
            HRegion hoDot;
            hoDot.GenCircle(dot.pt.y(), dot.pt.x(), dot.dR);
            hoMask = dot.bErase ? hoMask.Difference(hoDot) : hoMask.Union2(hoDot);
        }
        hoShape = hoShape.Difference(hoMask);
    }
    // 20261126 ZJH 掩模把整个区域都涂掉了：没东西可看，明确报
    // 20261126 ZJH 用元组版：空区域时面积中心是空元组，标量版会出错
    HTuple htRow, htCol;
    const HTuple htArea = hoShape.AreaCenter(&htRow, &htCol);
    if (htArea.Length() == 0 || htArea[0].L() <= 0) {
        failure = ToolResult::failure(tool_status::s_nCalcFailed,
                                      QStringLiteral("区域全被掩模涂掉了，到「掩模」页擦回一些或者清空"));
        return false;
    }
    hoOut = hoShape;
    return true;  // 20261126 ZJH 区域好了
}

// 20261126 ZJH 放区域并转 HALCON
bool placeHalconRegion(const ToolContext& ctx, const ParamSet& params, int nWidth, int nHeight, PlacedRegion& regionOut,
                       HRegion& hoOut, ToolResult& failure) {
    QString strErr;
    // 20261126 ZJH 参数不对（形状不认识、尺寸不对）：说清哪一项
    if (!placeRegion(params, framePose(ctx, params), regionOut, strErr)) {
        failure = ToolResult::failure(tool_status::s_nCalcFailed, strErr);
        return false;
    }
    return regionToHalcon(regionOut, nWidth, nHeight, hoOut, failure);
}

}  // namespace gw
