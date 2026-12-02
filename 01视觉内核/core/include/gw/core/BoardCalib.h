// 20261126 ZJH 标定板手动标定的计算部分（用户 2026-11-26 定：棋盘格、圆点；只出像素当量和每点残差，不做畸变校正）。
// 图里的点怎么找（棋盘格的角点、圆点的圆心）在 06检测工具/tools 的 BoardFinder 里（用 HALCON）；这里只管两件事：
//   1. 把一堆散点排成格子（第几列第几行）；
//   2. 按“相邻两点隔 dPitchMm 毫米”拟合图像坐标 → 板上毫米的仿射，算出 X、Y 两个方向每像素多少毫米和每点残差。
// 纯计算，只依赖 Qt Core。
#pragma once

#include <QList>
#include <QPointF>
#include <QString>

#include "gw/core/Model.h"

namespace gw::boardcalib {

// 20261126 ZJH 排进格子的一个点
struct GridPoint {
    int nCol = 0;       // 20261126 ZJH 第几列（从 0 起，沿图像 X 增大）
    int nRow = 0;       // 20261126 ZJH 第几行（从 0 起，沿图像 Y 增大）
    QPointF ptPx;       // 20261126 ZJH 图里的位置（像素）
    double dResPx = 0;  // 20261126 ZJH 拟合后这一点差多少（像素）；fitBoard 填
    QPointF
        ptMm;  // 20261126 ZJH 这个点在板上的位置（毫米）：棋盘格、圆点板由 fitBoard 照行列和间距填；HALCON 标定板由找点的填
    int nIndex = -1;  // 20261126 ZJH HALCON 标定板：这是板上第几个点（从 0 起，描述文件里的顺序）；别的板 −1
};

constexpr int s_nMinPoints = 9;     // 20261126 ZJH 至少要这么多点、3 列 3 行才标
constexpr int s_nMaxPoints = 5000;  // 20261126 ZJH 最多这么多点（排格子是平方量级的；比这还多多半是噪声）

// 20261126 ZJH 把散点排成格子：从最靠中间的点起，照相邻两点的间隔一格一格往外找。
// 混进来的杂点（排不进格子的）丢掉；排得进的不到 9 个、不够 3 列 3 行返回 false 并说原因
bool organizeGrid(const QList<QPointF>& listPx, QList<GridPoint>& listOut, QString& strErr);

// 20261126 ZJH 拟合：参数 listPoints - 排好的点（返回时每点的 dResPx 填好）; dPitchMm - 相邻两点隔多少毫米;
//       strKind - chess | dots（只记进结果）; strTime - 标定时间（ISO）
// 返回 false：点太少、间距不对、点共线；两个方向不垂直（交错排的板、排错了格子）；残差离谱（有点排串了格）
bool fitBoard(QList<GridPoint>& listPoints, double dPitchMm, const QString& strKind, const QString& strTime,
              BoardCalib& calibOut, QString& strErr);

// 20261126 ZJH HALCON 标定板（用户 2026-11-26：“按照 halcon 支持的去做”）：每个点在板上的毫米位置是标定板自己认出来的
// （listPoints 的 ptMm、nIndex 已填），不用排格子，直接拟合。板可以只拍到一部分、可以转任意角度。
// 参数: strPlate - 描述文件名（记进结果）。核对：两个方向垂直、残差不离谱；至少 9 个点
bool fitPlate(QList<GridPoint>& listPoints, const QString& strPlate, const QString& strTime, BoardCalib& calibOut,
              QString& strErr);

// 20261126 ZJH 一张图按几种找法找出来的几组点（棋盘格几档阈值、圆点两种极性）里，挑排进格子的点最多、各项核对都过的那一组，
// 算出像素当量。除了 fitBoard 里的核对，还要“这一组找到的点大部分都排进了格子”——只排进去一半多半是认错了格子
// （比如交错排的板只认了隔一行的点），那样的结果不能用。都不行返回 false，strErr 是最接近成功那一组的原因
bool solveBoard(const QList<QList<QPointF>>& listCandidates, double dPitchMm, const QString& strKind,
                const QString& strTime, BoardCalib& calibOut, QList<GridPoint>& listGridOut, QString& strErr);

// 20261202 ZJH 相机映射（docs/17 第 2.5 节）：两台相机各拍同一块 HALCON 标定板，按板上同一批点（nIndex 相同的）
// 拟合“这台相机的像素 → 来源相机的像素”的仿射（最小二乘；上下对拍的两台相机互为镜像，仿射里带着）。
// 参数: listSelf / listFrom - 两张图上认出来的点（ptPx、nIndex 要有）; dMaxResPx - 残差 RMS 上限（来源相机的像素）;
//       mapOut - 填 6 个系数、用了几个点、残差 RMS、最大的一个点差多少（来源相机号、图大小、时间、板由调用的人填）
// 返回 false：两张图上共同的点不到 s_nMapMinPoints 个、点排成一条线、残差超上限（strErr 说清）
constexpr int s_nMapMinPoints = 6;
bool fitCameraMap(const QList<GridPoint>& listSelf, const QList<GridPoint>& listFrom, double dMaxResPx,
                  CameraMap& mapOut, QString& strErr);

}  // namespace gw::boardcalib
