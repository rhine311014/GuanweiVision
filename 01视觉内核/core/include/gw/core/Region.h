// 20261126 ZJH 检测区域（docs/12 第 2 节）：斑点、浓淡、读码共用。形状：矩形（可转）、圆、圆环；可带画笔掩模。
// 参数都放在工具参数最外层：frame（跟随）、region（形状）、x、y（中心）、angle（方向）、w、h（矩形宽高）、
// rIn、rOut（圆的半径用 rOut；圆环内外半径）、mask（掩模点）。中心和方向跟随定位（frameKeys = x、y、angle）；
// 掩模点存在区域自己的坐标里（u 沿区域方向、v 垂直），挪、转区域或者跟随定位时掩模跟着走，不用另外换算
#pragma once

#include <QList>
#include <QPointF>
#include <optional>

#include "gw/core/Tool.h"

namespace gw {

// 20261126 ZJH 区域形状
enum class RegionKind { Rect, Circle, Ring };

// 20261126 ZJH 掩模的一点：圆心（区域坐标或图像坐标，看用在哪）、半径、涂掉还是擦回
struct RegionMaskDot {
    QPointF pt;
    double dR = 0;
    bool bErase = false;

    bool operator==(const RegionMaskDot&) const = default;
};

// 20261126 ZJH 放到图上的区域（图像坐标）
struct PlacedRegion {
    RegionKind eKind = RegionKind::Rect;
    QPointF ptCenter;               // 20261126 ZJH 中心
    double dAngleDeg = 0;           // 20261126 ZJH 方向（逆时针为正）；圆、圆环只给掩模用
    double dW = 0, dH = 0;          // 20261126 ZJH 矩形宽（沿方向）、高（垂直方向）
    double dRIn = 0, dROut = 0;     // 20261126 ZJH 圆环内外半径；圆只用 dROut
    QList<RegionMaskDot> listMask;  // 20261126 ZJH 掩模（图像坐标，按顺序叠：涂掉的并进来、擦回的减出去）

    // 20261126 ZJH 区域坐标 (u, v) -> 图像坐标
    QPointF toImage(const QPointF& ptLocal) const;
    // 20261126 ZJH 图像坐标 -> 区域坐标
    QPointF toLocal(const QPointF& ptImage) const;
    // 20261126 ZJH 矩形四个角（左上、右上、右下、左下，按区域自己的方向）；圆、圆环给外接方框的四个角
    QList<QPointF> corners() const;
    // 20261126 ZJH 点在不在区域形状里（不看掩模）
    bool contains(const QPointF& ptImage) const;
};

// 20261126 ZJH 区域的参数声明（插在工具自己的参数前面）。dW、dH、dROut 是新加工具时的缺省大小
QList<ParamDecl> regionParamDecls(double dW = 200, double dH = 150, double dROut = 80);

// 20261126 ZJH 区域工具的框跟随键
inline FrameKeys regionFrameKeys() {
    return {QStringLiteral("x"), QStringLiteral("y"), QStringLiteral("angle")};
}

// 20261126 ZJH 按参数和这一件上跟随的位姿把区域放到图上
// 参数: params - 工具参数; pose - 跟随的定位位姿（不跟随传空）; regionOut - 放好的区域
// 返回: 参数不对（形状不认识、尺寸不大于 0、圆环内径不小于外径）时 false，strErr 一句中文
bool placeRegion(const ParamSet& params, const std::optional<Pose2D>& pose, PlacedRegion& regionOut, QString& strErr);

// 20261126 ZJH 掩模参数（数组 {u, v, r, e}）读成点（区域坐标）；不是数组时空
QList<RegionMaskDot> regionMaskOf(const ParamSet& params);
// 20261126 ZJH 掩模点（区域坐标）写成参数（数组 {u, v, r, e}，坐标留一位小数）
JsonNode regionMaskParam(const QList<RegionMaskDot>& listDots);

}  // namespace gw
