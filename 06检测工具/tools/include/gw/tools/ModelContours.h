// 20261120 ZJH 模板轮廓存取：轮廓匹配训练时把模板轮廓（训练图坐标的折线）存成模板文件 .tcf，
// 右栏模板特征图一直画它（不靠这次找没找到）。不依赖 HALCON，界面也能读
#pragma once

#include <QByteArray>
#include <QList>
#include <QPointF>

namespace gw {

// 20261120 ZJH 折线编码成字节（标记、条数，每条点数和单精度 (x, y)）
QByteArray encodePolylines(const QList<QList<QPointF>>& listLines);
// 20261120 ZJH 字节解回折线；坏了、没有返回空表
QList<QList<QPointF>> decodePolylines(const QByteArray& baData);

}  // namespace gw
