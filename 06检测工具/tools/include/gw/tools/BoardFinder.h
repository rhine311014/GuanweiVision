// 20261126 ZJH 标定板上的点怎么找（标定页的手动标定用；用户 2026-11-26 定先做棋盘格、圆点）：
//   棋盘格 = 黑白格相接的角点（亚像素）；圆点 = 每个圆点的中心。
// 找到的是一堆散点，排成格子、算像素当量在 gw/core/BoardCalib 里。接口不带 HALCON 类型，界面直接调。
#pragma once

#include <QList>
#include <QPointF>
#include <QString>

#include "gw/core/Image.h"

namespace gw {

// 20261126 ZJH 参数: image - 拍的标定板; strKind - chess 棋盘格 | dots 圆点;
//       listCandidatesOut - 按几种找法各找出来的一组点（图像坐标）：棋盘格是几档阈值、圆点是暗点 / 亮点两种极性。
//       哪一组对要排了格子才知道（见 gw/core/BoardCalib 的 solveBoard），所以都给出来
// 返回 false：没图、没装 HALCON、种类不认识、哪种找法都一个点没找到（strErr 说原因）
bool findBoardCandidates(const Image& image, const QString& strKind, QList<QList<QPointF>>& listCandidatesOut,
                         QString& strErr);

}  // namespace gw
