// 20261119 ZJH 几何：位姿、结果图形、坐标换算（docs/01 第 5、6 节）
// 坐标约定：像素中心为整数坐标；x 向右（列），y 向下（行）；角度单位度，屏幕上逆时针为正（与 HALCON 一致）
#pragma once

#include <QByteArray>
#include <QLineF>
#include <QList>
#include <QPointF>
#include <QString>
#include <optional>

namespace gw {

// 20261119 ZJH 二维位姿：定位点加角度
struct Pose2D {
    double dX = 0;         // 20261119 ZJH 定位点 x
    double dY = 0;         // 20261119 ZJH 定位点 y
    double dAngleDeg = 0;  // 20261119 ZJH 角度（度，逆时针为正）

    bool operator==(const Pose2D&) const = default;
};

// 20261119 ZJH 位姿 P 下的局部坐标 (u, v) 变回图像坐标：先转 P 的角度，再平移到 P 的定位点
QPointF poseToImage(const Pose2D& pose, const QPointF& ptLocal);
// 20261119 ZJH 图像坐标变成位姿 P 下的局部坐标（poseToImage 的逆）
QPointF imageToPose(const Pose2D& pose, const QPointF& ptImage);

// 20261122 ZJH 过 ptOn、方向 ptDir 的直线裁到图里（x 0 ~ 宽−1、y 0 ~ 高−1），两端写进 ptFrom / ptTo；
// 和图不相交、方向为零返回 false（卡尺找到的边画成贯穿整张图的直线用）
bool clipLineToImage(const QPointF& ptOn, const QPointF& ptDir, int nWidth, int nHeight, QPointF& ptFrom,
                     QPointF& ptTo);

// 20261126 ZJH 圆：圆心、半径（图像坐标）
struct GeoCircle {
    QPointF ptCenter;
    double dRadius = 0;

    bool operator==(const GeoCircle&) const = default;
};

// 20261126 ZJH 工具给几何运算用的几何结果（docs/12 第 5 节）：每个工具至多一个点、一条线、一个圆（图像坐标）。
// 不跟随、不判定，只给后面的几何运算取；工具失败时为空
struct ToolGeometry {
    std::optional<QPointF> optPoint;     // 20261126 ZJH 点：定位点、边点、线段中点、圆心、最大斑点中心、交点
    std::optional<QLineF> optLine;       // 20261126 ZJH 线：线上两点（量到的那一段），方向从 p1 到 p2
    std::optional<GeoCircle> optCircle;  // 20261126 ZJH 圆

    bool operator==(const ToolGeometry&) const = default;
};

// 20261119 ZJH 结果图形：运行结果只画找到的东西（硬规则 5）
struct Graphic {
    enum class Kind {
        Cross,     // 20261119 ZJH 十字：点（定位点、圆心）
        Line,      // 20261119 ZJH 线段：pt1 到 pt2
        Circle,    // 20261119 ZJH 圆：圆心 pt1、半径 dRadius
        Polyline,  // 20261119 ZJH 折线：listPoints（轮廓）
        Text,      // 20261119 ZJH 文字：在 pt1 写 strText
        // 20261129 ZJH 热力图（异常检测的异常图）：baHeat 是 nHeatW × nHeatH 个字节（行优先，0 = 不异常，128 = 正好到
        // 异常区域的分数，255 = 两倍及以上），listPoints 是它三个角在图像坐标里的位置：左上角、右上角、左下角
        // （按像素边算：左上角是热力图第一个像素的左上边，不是像素中心；坐标仍是像素中心为整数的图像坐标，
        // 所以盖满整张图的热力图左上角是 (−0.5, −0.5)）。界面按这三个点把它贴到图上，低的透明
        Heatmap,
    };
    Kind eKind = Kind::Cross;
    QPointF pt1;                // 20261119 ZJH 第一个点
    QPointF pt2;                // 20261119 ZJH 第二个点（线段）
    double dRadius = 0;         // 20261119 ZJH 圆半径；十字的臂长
    QList<QPointF> listPoints;  // 20261119 ZJH 折线点
    QString strText;            // 20261119 ZJH 文字
    bool bOk = true;            // 20261119 ZJH 这个东西判定是否合格（界面据此选色，颜色不写死在内核里）
    // 20261126 ZJH 合格但要人留意的（黄）：字符识别置信度低、蓝膜角上贴着视野边的那颗、标定板上差得多的点；不合格时照样画红
    bool bWarn = false;
    QByteArray baHeat;  // 20261129 ZJH 热力图的值（只有 Heatmap 用）
    int nHeatW = 0;     // 20261129 ZJH 热力图宽
    int nHeatH = 0;     // 20261129 ZJH 热力图高

    bool operator==(const Graphic&) const = default;
};

}  // namespace gw
