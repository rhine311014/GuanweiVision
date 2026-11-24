// 20261124 ZJH 线扫拼图（docs/07 第 5 节）：相机按块出行，按顺序上下接成一趟；几趟按方向拼成一张大图（去掉重叠）。
// 只认单平面的图（8 位灰度、RGB8），块与块、趟与趟的宽（往右拼时的高）和格式要一样，不一样明确回失败。
#pragma once

#include <QList>
#include <QString>

#include "gw/core/Image.h"

namespace gw {

// 20261124 ZJH 若干块上下接成一张（宽、格式要一样）；失败返回空图并填原因
Image joinRows(const QList<Image>& listBlocks, QString& strErr);
// 20261124 ZJH 从一张图里取一段行 [nFrom, nFrom + nCount)
Image cropRows(const Image& img, int nFrom, int nCount);
// 20261124 ZJH 几趟拼成一张：bRight 往右接（后面每趟去掉左边 nOverlap 列），否则往下接（去掉上边 nOverlap 行）
Image stitchPasses(const QList<Image>& listPasses, bool bRight, int nOverlap, QString& strErr);

}  // namespace gw
