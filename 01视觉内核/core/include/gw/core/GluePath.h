// 20261126 ZJH 点胶检测的胶路（docs/12 第 8 节）：示教的一条折线加圆弧，存进品种，跟随定位走。
// 参数：x、y、angle 是胶路的锚点（跟随定位，frameKeys = x、y、angle）；path = [{u, v, a}]，点在锚点坐标里
// （u 沿锚点方向、v 垂直），a 为真的点是圆弧经过点：它和前后两个点三点定一段圆弧；closed 为真时首尾相连。
// 挪、转锚点或者跟随定位时整条胶路一起走（和区域的掩模一个办法）
#pragma once

#include <QList>
#include <QPointF>
#include <optional>

#include "gw/core/Tool.h"

namespace gw {

// 20261126 ZJH 胶路上的一个点
struct GlueNode {
    QPointF pt;         // 20261126 ZJH 坐标（锚点坐标或图像坐标，看用在哪）
    bool bArc = false;  // 20261126 ZJH 圆弧经过点（不能是首尾点；首尾点标了也当普通点）

    bool operator==(const GlueNode&) const = default;
};

// 20261126 ZJH 放到图上的胶路（图像坐标）
struct PlacedGluePath {
    QPointF ptAnchor;           // 20261126 ZJH 锚点
    double dAngleDeg = 0;       // 20261126 ZJH 锚点方向
    QList<GlueNode> listNodes;  // 20261126 ZJH 点（图像坐标）
    bool bClosed = false;       // 20261126 ZJH 首尾相连

    // 20261126 ZJH 锚点坐标 <-> 图像坐标
    QPointF toImage(const QPointF& ptLocal) const;
    QPointF toLocal(const QPointF& ptImage) const;
    // 20261126 ZJH 连成密的折线（圆弧按每段不超过 2 像素切开）；点不到 2 个时空
    QList<QPointF> dense() const;
};

// 20261126 ZJH 沿折线按弧长等间距取点：位置和切线方向（单位向量）
struct PathSample {
    QPointF pt;
    QPointF ptTangent;
    double dS = 0;  // 20261126 ZJH 离起点多远（沿路径）
};
// 20261126 ZJH 参数: listDense - 密折线; dSpacing - 间距（像素）; bClosed - 首尾相连（最后一段也取）
// 返回: 第一个在起点后半个间距处，之后每隔 dSpacing 一个（闭合时绕一圈均匀分布）
QList<PathSample> samplePath(const QList<QPointF>& listDense, double dSpacing, bool bClosed);

// 20261126 ZJH 胶路的参数声明（frame、x、y、angle、path 在图上画、不出格子；closed 右栏一个勾）
QList<ParamDecl> gluePathParamDecls();

// 20261126 ZJH 胶路的框跟随键
inline FrameKeys gluePathFrameKeys() {
    return {QStringLiteral("x"), QStringLiteral("y"), QStringLiteral("angle")};
}

// 20261126 ZJH 按参数、这一件上跟随的位姿把胶路放到图上；点不到 2 个时 false，strErr 说怎么办
bool placeGluePath(const ParamSet& params, const std::optional<Pose2D>& pose, PlacedGluePath& pathOut, QString& strErr);

// 20261126 ZJH 图上画好的一条胶路（图像坐标）存成参数：锚点放在点的中心、方向和跟随的位姿一致；
// 返回要写的参数（x、y、angle 在跟随坐标系里，path 在锚点坐标里）
QList<JsonMember> gluePathParams(const QList<GlueNode>& listImageNodes, const std::optional<Pose2D>& pose);

}  // namespace gw
