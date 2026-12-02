// 20261126 ZJH 标定板上的点怎么找（标定页的手动标定用；用户 2026-11-26 定先做棋盘格、圆点）：
//   棋盘格 = 黑白格相接的角点（亚像素）；圆点 = 每个圆点的中心。
// 找到的是一堆散点，排成格子、算像素当量在 gw/core/BoardCalib 里。接口不带 HALCON 类型，界面直接调。
#pragma once

#include <QList>
#include <QPointF>
#include <QString>

#include <QStringList>

#include "gw/core/BoardCalib.h"
#include "gw/core/Image.h"

namespace gw {

// 20261126 ZJH 参数: image - 拍的标定板; strKind - chess 棋盘格 | dots 圆点;
//       listCandidatesOut - 按几种找法各找出来的一组点（图像坐标）：棋盘格是几档阈值、圆点是暗点 / 亮点两种极性。
//       哪一组对要排了格子才知道（见 gw/core/BoardCalib 的 solveBoard），所以都给出来
// 返回 false：没图、没装 HALCON、种类不认识、哪种找法都一个点没找到（strErr 说原因）
bool findBoardCandidates(const Image& image, const QString& strKind, QList<QList<QPointF>>& listCandidatesOut,
                         QString& strErr);

// 20261126 ZJH HALCON 标定板（用户 2026-11-26：“按照 halcon 支持的去做”）：HALCON 自己的标定板，板上有定位图案，
// 每个点是板上第几个、在板上什么位置都认得出来，板只拍到一部分、转任意角度也行。两种都支持：
//   六角排的圆点板（calplate_*.cpd，带 1 ~ 5 个定位图案）、带框的方阵圆点板（caltab_*.descr，角上有三角标记）。
// 描述文件用 HALCON 安装目录 calib/ 下的；自己做的板把描述文件放进那个目录就能选到。

// 20261126 ZJH HALCON 的 calib 目录下有哪些标定板描述文件（文件名，按名字排）；没装 HALCON、自检没过返回空
QStringList halconPlateFiles();

// 20261126 ZJH 在图里找这块标定板。参数: strPlateFile - 描述文件名（halconPlateFiles 里的一个）;
//       listOut - 认出来的每个点：图里的位置 ptPx、板上的位置 ptMm（毫米）、板上第几个 nIndex
// 返回 false：没图、没装 HALCON、描述文件不在、图里没找到这块板（strErr 说原因）
bool findHalconPlate(const Image& image, const QString& strPlateFile, QList<boardcalib::GridPoint>& listOut,
                     QString& strErr);

// 20261202 ZJH 相机映射（docs/17 第 2.5 节）：两台相机各拍同一块标定片，算“这台相机的像素 → 来源相机的像素”。
// 用户 2026-12-02：各种片都要支持。怎么认两张图上的同一个点，按片分三种：
//   六角圆点板（calplate_*.cpd）：板上的点有编号，正着、镜像着只有一种认得出——全自动，strRelation 不看；
//   方阵板（caltab_*.descr）：镜像着 HALCON 也认得出、点的编号对调，分不出正反——按 strRelation 是不是镜像
//     （leftright / updown 是，none / rot180 不是）挑映射里带不带镜像的那一种；
//   棋盘格、圆点片（chess / dots）：点长得都一样——要整块片都在两台相机的视野里（外圈离图边不到一格多就算没拍全，
//     不认）、两张图上排出来的列数行数一样，再按 strRelation 把行列对上（列沿图像 X、行沿图像 Y，
//     所以两台相机摆的方向除了 strRelation 说的那一下，相差要不到 45°）。
// 参数: imageSelf / imageFrom - 这台相机、来源相机拍的; strBoard - chess | dots | HALCON 描述文件名;
//       strRelation - none | leftright | updown | rot180（这台相机的图相对来源相机的图）; dMaxResPx - 残差 RMS 上限;
//       mapOut - 填系数、点数、残差、两张图的大小、片、靠没靠对应关系（来源相机号、时间由调用的人填）;
//       pSelfPoints / pFromPoints - 两个都不空时带回配上的各对点（两个表一一对应：第 i 个是片上的同一个点）；
//       第一对是来源相机图上最靠左上的那个，画给人核对
// 返回 false：没装 HALCON、哪张图上没找到片、片没拍全、行列对不上（片斜放）、共同的点太少、残差超限（strErr 说清是哪台）
bool solveCameraMap(const Image& imageSelf, const Image& imageFrom, const QString& strBoard, const QString& strRelation,
                    double dMaxResPx, CameraMap& mapOut, QList<QPointF>* pSelfPoints, QList<QPointF>* pFromPoints,
                    QString& strErr);

}  // namespace gw
