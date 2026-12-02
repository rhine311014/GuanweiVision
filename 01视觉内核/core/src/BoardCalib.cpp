// 20261126 ZJH 标定板手动标定的计算部分实现
#include "gw/core/BoardCalib.h"

#include <QHash>
#include <QQueue>
#include <algorithm>
#include <cmath>
#include <vector>

namespace gw::boardcalib {

namespace {

double norm(const QPointF& pt) {
    return std::hypot(pt.x(), pt.y());
}

double dot(const QPointF& ptA, const QPointF& ptB) {
    return ptA.x() * ptB.x() + ptA.y() * ptB.y();
}

constexpr double s_dMaxSkewDeg = 5.0;        // 20261126 ZJH 两个方向的夹角最多偏离 90° 多少
constexpr double s_dMaxAspectTilted = 0.03;  // 20261126 ZJH 板斜着时两个方向的比例最多差多少
constexpr double s_dMaxResCell = 0.25;       // 20261126 ZJH 一个点最多差多少格
constexpr double s_dMaxRmsCell = 0.10;       // 20261126 ZJH 整体 RMS 最多多少格
constexpr double s_dMinUsed = 0.70;          // 20261126 ZJH 找到的点至少这么大比例排进了格子

// 20261126 ZJH 格子坐标当哈希键
quint64 cellKey(int nCol, int nRow) {
    return (static_cast<quint64>(static_cast<quint32>(nCol)) << 32) | static_cast<quint32>(nRow);
}

// 20261126 ZJH 解 3 × 3 线性方程组（高斯消元，列主元）；奇异返回 false
bool solve3(double arrA[3][3], double arrB[3], double arrX[3]) {
    for (int nCol = 0; nCol < 3; ++nCol) {
        // 20261126 ZJH 这一列里绝对值最大的那一行换上来
        int nPivot = nCol;
        for (int nRow = nCol + 1; nRow < 3; ++nRow) {
            if (std::abs(arrA[nRow][nCol]) > std::abs(arrA[nPivot][nCol])) {
                nPivot = nRow;
            }
        }
        if (std::abs(arrA[nPivot][nCol]) < 1e-12) {
            return false;  // 20261126 ZJH 奇异（点共线）
        }
        if (nPivot != nCol) {
            std::swap(arrA[nPivot], arrA[nCol]);
            std::swap(arrB[nPivot], arrB[nCol]);
        }
        for (int nRow = nCol + 1; nRow < 3; ++nRow) {
            const double dFactor = arrA[nRow][nCol] / arrA[nCol][nCol];
            for (int k = nCol; k < 3; ++k) {
                arrA[nRow][k] -= dFactor * arrA[nCol][k];
            }
            arrB[nRow] -= dFactor * arrB[nCol];
        }
    }
    // 20261126 ZJH 回代
    for (int nRow = 2; nRow >= 0; --nRow) {
        double dSum = arrB[nRow];
        for (int k = nRow + 1; k < 3; ++k) {
            dSum -= arrA[nRow][k] * arrX[k];
        }
        arrX[nRow] = dSum / arrA[nRow][nRow];
    }
    return true;
}

}  // namespace

bool organizeGrid(const QList<QPointF>& listPx, QList<GridPoint>& listOut, QString& strErr) {
    listOut.clear();
    const int nCount = static_cast<int>(listPx.size());
    if (nCount < s_nMinPoints) {
        strErr = QStringLiteral("只找到 %1 个点，至少要 %2 个（3 列 3 行）").arg(nCount).arg(s_nMinPoints);
        return false;
    }
    if (nCount > s_nMaxPoints) {
        strErr = QStringLiteral("找到的点太多了（%1 个，最多 %2 个）：多半是把纹理、噪声也当成了点")
                     .arg(nCount)
                     .arg(s_nMaxPoints);
        return false;
    }
    // 20261126 ZJH 相邻两点大概隔多远：每个点到最近邻居的距离，取中位数（个别杂点不影响）
    std::vector<double> vecNear(static_cast<size_t>(nCount), 0.0);
    for (int i = 0; i < nCount; ++i) {
        double dBest = -1;
        for (int k = 0; k < nCount; ++k) {
            if (k == i) {
                continue;
            }
            const double dDist = norm(listPx[k] - listPx[i]);
            if (dBest < 0 || dDist < dBest) {
                dBest = dDist;
            }
        }
        vecNear[static_cast<size_t>(i)] = dBest;
    }
    std::vector<double> vecSorted = vecNear;
    std::nth_element(vecSorted.begin(), vecSorted.begin() + vecSorted.size() / 2, vecSorted.end());
    const double dStep = vecSorted[vecSorted.size() / 2];
    if (dStep < 2.0) {
        strErr = QStringLiteral("找到的点挤在一起（相邻两点不到 2 个像素），认不出格子");
        return false;
    }
    // 20261126 ZJH 离 ptFrom + ptOff 最近的点（不算 nSkip 自己）；离得比 dMax 远算没有
    const auto pointNear = [&](const QPointF& ptWhere, int nSkip, double dMax) {
        int nBest = -1;
        double dBest = dMax;
        for (int i = 0; i < nCount; ++i) {
            const double dDist = norm(listPx[i] - ptWhere);
            if (i != nSkip && dDist < dBest) {
                dBest = dDist;
                nBest = i;
            }
        }
        return nBest;
    };
    // 20261126 ZJH 起点：从最靠中间的点试起，要它左右、上下都有邻居（板里面的点才这样；起点旁边混进一个杂点也不会认错方向）。
    // 两个方向的间隔：一个是长度和“相邻两点的距离”差不多的最近邻居；另一个和它差不多垂直（夹角 60° ~ 120°）
    QPointF ptMean;
    for (const QPointF& pt : listPx) {
        ptMean += pt;
    }
    ptMean /= nCount;
    std::vector<int> vecOrder(static_cast<size_t>(nCount));
    for (int i = 0; i < nCount; ++i) {
        vecOrder[static_cast<size_t>(i)] = i;
    }
    std::sort(vecOrder.begin(), vecOrder.end(),
              [&](int a, int b) { return norm(listPx[a] - ptMean) < norm(listPx[b] - ptMean); });
    int nSeed = -1;
    QPointF ptU, ptV;
    const int nTry = std::min(nCount, 200);  // 20261126 ZJH 最靠中间的 200 个里总有一个板里面的点
    for (int t = 0; t < nTry && nSeed < 0; ++t) {
        const int nCand = vecOrder[static_cast<size_t>(t)];
        const QPointF ptHere = listPx[nCand];
        int nU = -1, nV = -1;
        for (int i = 0; i < nCount; ++i) {
            const double dLen = norm(listPx[i] - ptHere);
            if (i != nCand && dLen > 0.75 * dStep && dLen < 1.25 * dStep &&
                (nU < 0 || dLen < norm(listPx[nU] - ptHere))) {
                nU = i;
            }
        }
        if (nU < 0) {
            continue;
        }
        const QPointF ptTryU = listPx[nU] - ptHere;
        for (int i = 0; i < nCount; ++i) {
            const QPointF ptOff = listPx[i] - ptHere;
            const double dLen = norm(ptOff);
            // 20261126 ZJH 另一个方向的间隔可以和第一个不一样（像素不是正方的），但要和它差不多垂直
            if (i == nCand || dLen < 0.6 * dStep || dLen > 1.8 * dStep ||
                std::abs(dot(ptOff, ptTryU)) > 0.5 * dLen * norm(ptTryU)) {
                continue;
            }
            if (nV < 0 || dLen < norm(listPx[nV] - ptHere)) {
                nV = i;
            }
        }
        if (nV < 0) {
            continue;
        }
        const QPointF ptTryV = listPx[nV] - ptHere;
        // 20261126 ZJH 反方向上也要各有一个邻居
        if (pointNear(ptHere - ptTryU, nCand, 0.25 * dStep) < 0 ||
            pointNear(ptHere - ptTryV, nCand, 0.25 * dStep) < 0) {
            continue;
        }
        nSeed = nCand;
        ptU = ptTryU;
        ptV = ptTryV;
    }
    if (nSeed < 0) {
        strErr = QStringLiteral("找到的点排不成格子（没有哪个点上下左右都有相邻的点）");
        return false;
    }
    // 20261126 ZJH 列沿图像 X、行沿图像 Y：更横的那个当列方向，都朝正方向
    if (std::abs(ptU.x()) < std::abs(ptV.x())) {
        std::swap(ptU, ptV);
    }
    if (ptU.x() < 0) {
        ptU = -ptU;
    }
    if (ptV.y() < 0) {
        ptV = -ptV;
    }
    const double dTol = 0.3 * std::min(norm(ptU), norm(ptV));  // 20261126 ZJH 离预计位置这么近才算是那一格的点
    // 20261126 ZJH 一格一格往外找（广度优先）：每格的邻居按“这附近实际的间隔”预计位置（板歪一点、有透视也跟得上）
    QHash<quint64, int> hashCell;       // 20261126 ZJH 格子 -> 点的下标
    std::vector<char> vecUsed(nCount);  // 20261126 ZJH 这个点排进去了
    struct Cell {
        int nCol;
        int nRow;
    };
    QQueue<Cell> queue;
    hashCell.insert(cellKey(0, 0), nSeed);
    vecUsed[nSeed] = 1;
    queue.enqueue({0, 0});
    const auto pointAt = [&](int nCol, int nRow, QPointF& ptOut) {
        const auto it = hashCell.constFind(cellKey(nCol, nRow));
        if (it == hashCell.cend()) {
            return false;
        }
        ptOut = listPx[it.value()];
        return true;
    };
    while (!queue.isEmpty()) {
        const Cell cell = queue.dequeue();
        const QPointF ptHere = listPx[hashCell.value(cellKey(cell.nCol, cell.nRow))];
        // 20261126 ZJH 这附近的列间隔、行间隔：有排好的邻居就用实际的，没有用起点那里量的
        QPointF ptLocalU = ptU, ptLocalV = ptV, ptOther;
        if (pointAt(cell.nCol - 1, cell.nRow, ptOther)) {
            ptLocalU = ptHere - ptOther;
        } else if (pointAt(cell.nCol + 1, cell.nRow, ptOther)) {
            ptLocalU = ptOther - ptHere;
        }
        if (pointAt(cell.nCol, cell.nRow - 1, ptOther)) {
            ptLocalV = ptHere - ptOther;
        } else if (pointAt(cell.nCol, cell.nRow + 1, ptOther)) {
            ptLocalV = ptOther - ptHere;
        }
        const Cell arrNext[4] = {{cell.nCol + 1, cell.nRow},
                                 {cell.nCol - 1, cell.nRow},
                                 {cell.nCol, cell.nRow + 1},
                                 {cell.nCol, cell.nRow - 1}};
        for (const Cell& next : arrNext) {
            if (hashCell.contains(cellKey(next.nCol, next.nRow))) {
                continue;
            }
            const QPointF ptExpect = ptHere + ptLocalU * (next.nCol - cell.nCol) + ptLocalV * (next.nRow - cell.nRow);
            int nBest = -1;
            double dBest = dTol;
            for (int i = 0; i < nCount; ++i) {
                if (vecUsed[i]) {
                    continue;
                }
                const double dDist = norm(listPx[i] - ptExpect);
                if (dDist < dBest) {
                    dBest = dDist;
                    nBest = i;
                }
            }
            if (nBest >= 0) {
                hashCell.insert(cellKey(next.nCol, next.nRow), nBest);
                vecUsed[nBest] = 1;
                queue.enqueue(next);
            }
        }
    }
    // 20261126 ZJH 列号、行号挪成从 0 起
    int nMinCol = 0, nMaxCol = 0, nMinRow = 0, nMaxRow = 0;
    for (auto it = hashCell.cbegin(); it != hashCell.cend(); ++it) {
        const int nCol = static_cast<int>(static_cast<qint32>(it.key() >> 32));
        const int nRow = static_cast<int>(static_cast<qint32>(it.key() & 0xFFFFFFFFu));
        nMinCol = std::min(nMinCol, nCol);
        nMaxCol = std::max(nMaxCol, nCol);
        nMinRow = std::min(nMinRow, nRow);
        nMaxRow = std::max(nMaxRow, nRow);
        listOut.append({nCol, nRow, listPx[it.value()], 0.0});
    }
    for (GridPoint& point : listOut) {
        point.nCol -= nMinCol;
        point.nRow -= nMinRow;
    }
    std::sort(listOut.begin(), listOut.end(), [](const GridPoint& a, const GridPoint& b) {
        return a.nRow != b.nRow ? a.nRow < b.nRow : a.nCol < b.nCol;
    });
    if (listOut.size() < s_nMinPoints || nMaxCol - nMinCol < 2 || nMaxRow - nMinRow < 2) {
        strErr = QStringLiteral("排得进格子的点只有 %1 个（%2 列 %3 行），至少要 %4 个、3 列 3 行")
                     .arg(listOut.size())
                     .arg(nMaxCol - nMinCol + 1)
                     .arg(nMaxRow - nMinRow + 1)
                     .arg(s_nMinPoints);
        listOut.clear();
        return false;
    }
    return true;
}

namespace {

// 20261126 ZJH 拟合图像坐标 → 板上毫米的仿射（每个点的 ptMm 已经填好），算两个方向的像素当量、各点残差，并做核对。
// 参数: dCellMm - 板上相邻两点隔多少毫米（残差按它折成“差了多少格”来判离不离谱）;
//       bGridGuess - 板上坐标是照排出来的格子猜的（棋盘格、圆点板）：多查一条“板斜着时两个方向比例要一样”；
//                    板上坐标是标定板自己认出来的（HALCON 标定板，每个点是哪一个是确定的）不用查
bool fitMm(QList<GridPoint>& listPoints, double dCellMm, bool bGridGuess, BoardCalib& calibOut, QString& strErr) {
    const int nCount = static_cast<int>(listPoints.size());
    if (nCount < s_nMinPoints) {
        strErr = QStringLiteral("点太少（%1 个），至少要 %2 个").arg(nCount).arg(s_nMinPoints);
        return false;
    }
    // 20261126 ZJH 像素坐标先减掉平均值再拟合（数小一些，方程好解）
    QPointF ptMean;
    for (const GridPoint& point : listPoints) {
        ptMean += point.ptPx;
    }
    ptMean /= nCount;
    // 20261126 ZJH 最小二乘：板上毫米 = M · (像素 − 平均) + T，X、Y 两行各解一次（正规方程）
    double arrN[3][3] = {};
    double arrBx[3] = {};
    double arrBy[3] = {};
    for (const GridPoint& point : listPoints) {
        const double arrP[3] = {point.ptPx.x() - ptMean.x(), point.ptPx.y() - ptMean.y(), 1.0};
        for (int i = 0; i < 3; ++i) {
            for (int k = 0; k < 3; ++k) {
                arrN[i][k] += arrP[i] * arrP[k];
            }
            arrBx[i] += arrP[i] * point.ptMm.x();
            arrBy[i] += arrP[i] * point.ptMm.y();
        }
    }
    double arrNx[3][3], arrNy[3][3];
    for (int i = 0; i < 3; ++i) {
        for (int k = 0; k < 3; ++k) {
            arrNx[i][k] = arrN[i][k];
            arrNy[i][k] = arrN[i][k];
        }
    }
    double arrX[3] = {};
    double arrY[3] = {};
    if (!solve3(arrNx, arrBx, arrX) || !solve3(arrNy, arrBy, arrY)) {
        strErr = QStringLiteral("找到的点排成了一条线，算不出两个方向的比例");
        return false;
    }
    // 20261126 ZJH 图像 X 方向走一个像素，板上走了多少毫米 = 矩阵第一列的长度；Y 方向 = 第二列的长度
    const double dScaleX = std::hypot(arrX[0], arrY[0]);
    const double dScaleY = std::hypot(arrX[1], arrY[1]);
    if (dScaleX <= 0 || dScaleY <= 0) {
        strErr = QStringLiteral("算出来的比例不对（0）");
        return false;
    }
    // 20261126 ZJH 毫米差换回像素：乘矩阵的逆（两个方向比例不一样时也对）
    const double dDet = arrX[0] * arrY[1] - arrX[1] * arrY[0];
    if (std::abs(dDet) < 1e-18) {
        strErr = QStringLiteral("找到的点排成了一条线，算不出两个方向的比例");
        return false;
    }
    double dSumSq = 0;
    double dMax = 0;
    for (GridPoint& point : listPoints) {
        const double dPx = point.ptPx.x() - ptMean.x();
        const double dPy = point.ptPx.y() - ptMean.y();
        const double dErrX = arrX[0] * dPx + arrX[1] * dPy + arrX[2] - point.ptMm.x();
        const double dErrY = arrY[0] * dPx + arrY[1] * dPy + arrY[2] - point.ptMm.y();
        point.dResPx =
            std::hypot((arrY[1] * dErrX - arrX[1] * dErrY) / dDet, (arrX[0] * dErrY - arrY[0] * dErrX) / dDet);
        dSumSq += point.dResPx * point.dResPx;
        dMax = std::max(dMax, point.dResPx);
    }
    // 20261126 ZJH 核对一：图像 X、Y 两个方向在板上要互相垂直（板怎么转、像素方不方都该这样）。
    // 不垂直说明格子认错了（交错排的圆点板、把斜着的邻居当成了一行），或者板放得太斜
    const double dCos = (arrX[0] * arrX[1] + arrY[0] * arrY[1]) / (dScaleX * dScaleY);
    const double dAngleDeg = std::acos(std::clamp(dCos, -1.0, 1.0)) * 180.0 / 3.14159265358979323846;
    if (std::abs(dAngleDeg - 90.0) > s_dMaxSkewDeg) {
        strErr = bGridGuess ? QStringLiteral(
                                  "板上的点不是横平竖直排的（两个方向夹角 %1°，应该是 90°）："
                                  "只认行列垂直的标定板，交错排的圆点板不行；也可能是板放得太斜")
                                  .arg(dAngleDeg, 0, 'f', 1)
                            : QStringLiteral("标定板放得太斜（图像两个方向在板上的夹角 %1°，应该是 90°）：把板放平再标")
                                  .arg(dAngleDeg, 0, 'f', 1);
        return false;
    }
    // 20261126 ZJH 核对一（续）：交错排的板（下一行错开半格）其实也是一种“垂直”的格子——斜着 45° 看、两个方向间距不一样，
    // 上面那条拦不住，算出来的像素当量两个方向差一大截。真相机的像素基本是正方的，所以：板斜着（偏离横平竖直超过 5°）、
    // 两个方向的比例又差 3% 以上，就不认。像素不是正方的相机（线扫）要把板摆正再标（摆正了就没有这个歧义）。
    // 只有板上坐标是照格子猜的才有这个歧义
    if (bGridGuess) {
        double dTiltDeg =
            std::atan2(arrY[0], arrX[0]) * 180.0 / 3.14159265358979323846;  // 20261126 ZJH 板相对图像转了多少
        dTiltDeg = std::abs(std::remainder(dTiltDeg, 90.0));                // 20261126 ZJH 折到 0 ~ 45°
        const double dAspect = std::max(dScaleX, dScaleY) / std::min(dScaleX, dScaleY);
        if (dTiltDeg > s_dMaxSkewDeg && dAspect > 1.0 + s_dMaxAspectTilted) {
            strErr = QStringLiteral(
                         "板上的点不像是横平竖直排的（板斜着 %1°，两个方向的比例又差 %2%）："
                         "交错排的圆点板不行；板没放平、或者像素不是正方的相机（线扫），请把板放平、摆正再标")
                         .arg(dTiltDeg, 0, 'f', 1)
                         .arg((dAspect - 1.0) * 100.0, 0, 'f', 1);
            return false;
        }
    }
    // 20261126 ZJH 核对二：残差不能离谱。有一个点差到四分之一格、或者整体 RMS 到十分之一格，多半是排串了格（硬规则 8：不猜）。
    // 按格子大小算，不按固定像素数：镜头畸变大的相机残差本来就有好几个像素，那是真的，要让人看见但不拦
    const double dCellPx = dCellMm / ((dScaleX + dScaleY) / 2.0);  // 20261126 ZJH 相邻两点隔多少像素
    const double dRms = std::sqrt(dSumSq / nCount);
    if (dMax > s_dMaxResCell * dCellPx || dRms > s_dMaxRmsCell * dCellPx) {
        strErr = QStringLiteral(
                     "各点和板上的位置对不上（最大差 %1 像素、RMS %2 像素，相邻两点才隔 %3 像素）："
                     "板没拍清楚、放得太斜，或者图里有别的东西被当成了板上的点")
                     .arg(dMax, 0, 'f', 2)
                     .arg(dRms, 0, 'f', 2)
                     .arg(dCellPx, 0, 'f', 1);
        return false;
    }
    calibOut = BoardCalib{};
    calibOut.nPoints = nCount;
    calibOut.dMmPerPxX = dScaleX;
    calibOut.dMmPerPxY = dScaleY;
    calibOut.dRmsPx = dRms;
    calibOut.dMaxPx = dMax;
    return true;
}

}  // namespace

bool fitBoard(QList<GridPoint>& listPoints, double dPitchMm, const QString& strKind, const QString& strTime,
              BoardCalib& calibOut, QString& strErr) {
    if (!std::isfinite(dPitchMm) || dPitchMm <= 0) {
        strErr = QStringLiteral("标定板相邻两点隔多少毫米还没填（要大于 0）");
        return false;
    }
    // 20261126 ZJH 板上坐标照格子算：第几列、第几行 × 间距
    int nMaxCol = 0, nMaxRow = 0;
    for (GridPoint& point : listPoints) {
        point.ptMm = QPointF(point.nCol * dPitchMm, point.nRow * dPitchMm);
        nMaxCol = std::max(nMaxCol, point.nCol);
        nMaxRow = std::max(nMaxRow, point.nRow);
    }
    if (!fitMm(listPoints, dPitchMm, true, calibOut, strErr)) {
        return false;
    }
    calibOut.strKind = strKind;
    calibOut.dPitchMm = dPitchMm;
    calibOut.nCols = nMaxCol + 1;
    calibOut.nRows = nMaxRow + 1;
    calibOut.strTime = strTime;
    return true;
}

bool fitPlate(QList<GridPoint>& listPoints, const QString& strPlate, const QString& strTime, BoardCalib& calibOut,
              QString& strErr) {
    const int nCount = static_cast<int>(listPoints.size());
    if (nCount < s_nMinPoints) {
        strErr =
            QStringLiteral("标定板上只认出 %1 个点，至少要 %2 个：板没拍全、太糊、太暗，或者描述文件选的不是这块板")
                .arg(nCount)
                .arg(s_nMinPoints);
        return false;
    }
    // 20261126 ZJH 板上相邻两点隔多远：每个点到最近邻居的毫米距离，取中位数
    std::vector<double> vecNear;
    vecNear.reserve(static_cast<size_t>(nCount));
    for (int i = 0; i < nCount; ++i) {
        double dBest = -1;
        for (int k = 0; k < nCount; ++k) {
            const double dDist = norm(listPoints[k].ptMm - listPoints[i].ptMm);
            if (k != i && (dBest < 0 || dDist < dBest)) {
                dBest = dDist;
            }
        }
        vecNear.push_back(dBest);
    }
    std::nth_element(vecNear.begin(), vecNear.begin() + vecNear.size() / 2, vecNear.end());
    const double dCellMm = vecNear[vecNear.size() / 2];
    if (!(dCellMm > 0)) {
        strErr = QStringLiteral("标定板描述文件里的点位置不对（相邻两点的距离是 0）");
        return false;
    }
    if (!fitMm(listPoints, dCellMm, false, calibOut, strErr)) {
        return false;
    }
    calibOut.strKind = QStringLiteral("plate");
    calibOut.strPlate = strPlate;
    calibOut.dPitchMm = dCellMm;
    calibOut.strTime = strTime;
    return true;
}

bool solveBoard(const QList<QList<QPointF>>& listCandidates, double dPitchMm, const QString& strKind,
                const QString& strTime, BoardCalib& calibOut, QList<GridPoint>& listGridOut, QString& strErr) {
    bool bHave = false;  // 20261126 ZJH 有一组过了
    QString strBestErr;  // 20261126 ZJH 没过的里面，找到的点最多那一组的原因
    qsizetype nBestErrPoints = -1;
    for (const QList<QPointF>& listPx : listCandidates) {
        QList<GridPoint> listGrid;
        BoardCalib calib;
        QString strWhy;
        bool bOk =
            organizeGrid(listPx, listGrid, strWhy) && fitBoard(listGrid, dPitchMm, strKind, strTime, calib, strWhy);
        // 20261126 ZJH 核对三：找到的点大部分都排进了格子
        if (bOk && listGrid.size() < s_dMinUsed * listPx.size()) {
            strWhy = QStringLiteral(
                         "找到 %1 个点，只有 %2 个排得进格子：板上的点不是横平竖直排的（交错排的圆点板不行），"
                         "或者图里杂点太多")
                         .arg(listPx.size())
                         .arg(listGrid.size());
            bOk = false;
        }
        if (bOk) {
            // 20261126 ZJH 过了的里面取排进去点数最多的
            if (!bHave || calib.nPoints > calibOut.nPoints) {
                calibOut = calib;
                listGridOut = listGrid;
                bHave = true;
            }
        } else if (listPx.size() > nBestErrPoints) {
            nBestErrPoints = listPx.size();
            strBestErr = strWhy;
        }
    }
    if (!bHave) {
        strErr = strBestErr.isEmpty() ? QStringLiteral("图里没找到标定板的点") : strBestErr;
    }
    return bHave;
}

bool fitCameraMap(const QList<GridPoint>& listSelf, const QList<GridPoint>& listFrom, double dMaxResPx,
                  CameraMap& mapOut, QString& strErr) {
    // 20261202 ZJH 板上第几个点 → 来源相机图里的位置
    QHash<int, QPointF> mapFrom;
    for (const GridPoint& point : listFrom) {
        if (point.nIndex >= 0) {
            mapFrom.insert(point.nIndex, point.ptPx);
        }
    }
    QList<QPointF> listA;  // 20261202 ZJH 这台相机图里的点
    QList<QPointF> listB;  // 20261202 ZJH 同一个点在来源相机图里
    for (const GridPoint& point : listSelf) {
        const auto it = mapFrom.constFind(point.nIndex);
        if (point.nIndex >= 0 && it != mapFrom.cend()) {
            listA.append(point.ptPx);
            listB.append(it.value());
        }
    }
    const int nCount = static_cast<int>(listA.size());
    if (nCount < s_nMapMinPoints) {
        strErr = QStringLiteral(
                     "两台相机同时看得到的标定板上的点只有 %1 个，至少要 %2 个：把标定板摆到两台相机都看得到的地方"
                     "（各看到一部分也行，但要有重叠）")
                     .arg(nCount)
                     .arg(s_nMapMinPoints);
        return false;
    }
    // 20261202 ZJH 这台相机的像素先减掉平均值再拟合（数小一些，方程好解）
    QPointF ptMean;
    for (const QPointF& pt : std::as_const(listA)) {
        ptMean += pt;
    }
    ptMean /= nCount;
    // 20261202 ZJH 评审改：共同看到的点几乎排成一条线（两台相机的视野只重叠了窄窄一条）：垂直那个方向的系数是噪声定的，
    // 残差却很小——按点摊开的形状拦：短的那个方向的散布不到长方向的十分之一就不认
    double dSxx = 0, dSyy = 0, dSxy = 0;
    for (const QPointF& pt : std::as_const(listA)) {
        dSxx += (pt.x() - ptMean.x()) * (pt.x() - ptMean.x());
        dSyy += (pt.y() - ptMean.y()) * (pt.y() - ptMean.y());
        dSxy += (pt.x() - ptMean.x()) * (pt.y() - ptMean.y());
    }
    const double dHalfTrace = (dSxx + dSyy) / 2.0;
    const double dRoot = std::sqrt(std::max(0.0, (dSxx - dSyy) * (dSxx - dSyy) / 4.0 + dSxy * dSxy));
    const double dMajor = dHalfTrace + dRoot;  // 20261202 ZJH 长方向的散布（平方和）
    const double dMinor = dHalfTrace - dRoot;  // 20261202 ZJH 短方向的
    if (!(dMajor > 0) || dMinor < 0.01 * dMajor) {
        strErr = QStringLiteral(
            "两台相机共同看到的点几乎排成了一条线，算不出映射：把标定板挪一挪，让两台相机共同看到的那一块宽一些");
        return false;
    }
    // 20261202 ZJH 最小二乘：来源像素 = M · (像素 − 平均) + T，列、行各解一次（正规方程）
    double arrN[3][3] = {};
    double arrBx[3] = {};
    double arrBy[3] = {};
    for (int n = 0; n < nCount; ++n) {
        const double arrP[3] = {listA[n].x() - ptMean.x(), listA[n].y() - ptMean.y(), 1.0};
        for (int i = 0; i < 3; ++i) {
            for (int k = 0; k < 3; ++k) {
                arrN[i][k] += arrP[i] * arrP[k];
            }
            arrBx[i] += arrP[i] * listB[n].x();
            arrBy[i] += arrP[i] * listB[n].y();
        }
    }
    double arrNx[3][3], arrNy[3][3];
    for (int i = 0; i < 3; ++i) {
        for (int k = 0; k < 3; ++k) {
            arrNx[i][k] = arrN[i][k];
            arrNy[i][k] = arrN[i][k];
        }
    }
    double arrX[3] = {};
    double arrY[3] = {};
    if (!solve3(arrNx, arrBx, arrX) || !solve3(arrNy, arrBy, arrY) ||
        std::abs(arrX[0] * arrY[1] - arrX[1] * arrY[0]) < 1e-12) {
        strErr = QStringLiteral(
            "两台相机共同看到的点排成了一条线，算不出映射：让标定板多露出几行几列");  // 20261202 ZJH 上面拦过，保险
        return false;
    }
    CameraMap map = mapOut;  // 20261202 ZJH 调用的人填好的那几项留着
    map.dA = arrX[0];
    map.dB = arrX[1];
    map.dC = arrX[2] - arrX[0] * ptMean.x() - arrX[1] * ptMean.y();
    map.dD = arrY[0];
    map.dE = arrY[1];
    map.dF = arrY[2] - arrY[0] * ptMean.x() - arrY[1] * ptMean.y();
    double dSum2 = 0;  // 20261202 ZJH 残差平方和
    double dMax = 0;
    for (int n = 0; n < nCount; ++n) {
        const double dErrX = map.dA * listA[n].x() + map.dB * listA[n].y() + map.dC - listB[n].x();
        const double dErrY = map.dD * listA[n].x() + map.dE * listA[n].y() + map.dF - listB[n].y();
        const double dErr = std::hypot(dErrX, dErrY);
        dSum2 += dErr * dErr;
        dMax = std::max(dMax, dErr);
    }
    map.nPoints = nCount;
    map.dRmsPx = std::sqrt(dSum2 / nCount);
    map.dMaxPx = dMax;
    // 20261202 ZJH 残差超上限：点认错了（板放反了、有一台其实没看清）、镜头畸变大、板没放平——这份映射不能用
    if (!(map.dRmsPx <= dMaxResPx)) {
        strErr = QStringLiteral(
                     "映射的残差 RMS %1 像素，超过上限 %2 像素（最大的一个点差 %3 像素，用了 %4 个点）："
                     "检查两台相机是不是都对好焦、标定板放平没有")
                     .arg(map.dRmsPx, 0, 'f', 3)
                     .arg(dMaxResPx, 0, 'f', 3)
                     .arg(map.dMaxPx, 0, 'f', 3)
                     .arg(nCount);
        return false;
    }
    mapOut = map;
    return true;
}

}  // namespace gw::boardcalib
