// 20261129 ZJH 把结果图形里的热力图（异常检测的异常图，Graphic::Kind::Heatmap）贴到图上：调机、生产画面和存的结果图共用，
// 两边画出来一样。低于异常区域分数一半的地方透明，越高越红
#pragma once

#include <QImage>
#include <QPainter>
#include <QTransform>

#include "gw/core/Geometry.h"

namespace gw {

// 20261129 ZJH 热力图转成带透明的彩色小图（nHeatW × nHeatH）；不是热力图、数据不对时返回空图
QImage heatmapImage(const Graphic& graphic);

// 20261129 ZJH 画一张热力图
// 参数: painter - 画笔; graphic - 热力图; imageToTarget - 图像坐标（像素左上边为 0）到画的地方的变换：
//       存结果图时是单位变换，画布上是缩放加平移
void paintHeatmap(QPainter& painter, const Graphic& graphic, const QTransform& imageToTarget);

}  // namespace gw
