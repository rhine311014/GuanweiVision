// 20261126 ZJH 蓝膜模拟相机实现
#include "gw/acq/FilmSim.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <numbers>

namespace gw {

namespace {

std::mutex s_mutexFilm;   // 20261126 ZJH 保护下面两项
QPointF s_ptAxis;         // 20261126 ZJH 当前轴位
bool s_bAxisSet = false;  // 20261126 ZJH 轴位设过没有（没设过时相机对着第 1 行第 1 列，调机能看到一个角）
FilmSimSpec s_spec;       // 20261126 ZJH 模拟场景

constexpr int s_nSub = 4;              // 20261126 ZJH 每个像素每边取几个采样点（边缘亚像素准确）
constexpr int s_nGrayBackground = 36;  // 20261126 ZJH 蓝膜底色
constexpr int s_nGrayDie = 150;        // 20261126 ZJH 晶粒
constexpr int s_nGrayPad = 225;        // 20261126 ZJH 晶粒上的焊盘（偏在一角，分得出方向）
constexpr int s_nGrayMark = 240;       // 20261126 ZJH 标定 Mark

// 20261126 ZJH 角度的余弦、正弦
struct Rot {
    double dCos = 1;
    double dSin = 0;
    explicit Rot(double dDeg)
        : dCos(std::cos(dDeg * std::numbers::pi / 180.0)), dSin(std::sin(dDeg * std::numbers::pi / 180.0)) {}
    QPointF apply(const QPointF& pt) const { return {dCos * pt.x() - dSin * pt.y(), dSin * pt.x() + dCos * pt.y()}; }
    QPointF inverse(const QPointF& pt) const { return {dCos * pt.x() + dSin * pt.y(), -dSin * pt.x() + dCos * pt.y()}; }
};

// 20261126 ZJH 图上的一点对着的机台位置
QPointF pixelToMachine(const FilmSimSpec& spec, const Rot& rotCam, const QPointF& ptAxis, double dCol, double dRow) {
    const double dCx = (spec.nWidth - 1) / 2.0;
    const double dCy = (spec.nHeight - 1) / 2.0;
    return ptAxis + rotCam.apply(QPointF((dCol - dCx) * spec.dMmPerPx, -(dRow - dCy) * spec.dMmPerPx));
}

// 20261126 ZJH 一块要画的东西：在图里的包围框里逐像素超采样，fnGray 给机台上一点的灰度（负数 = 这一点不是它的）
template <typename Fn>
void paintShape(const FilmSimSpec& spec, const Rot& rotCam, const QPointF& ptAxis, const QPointF& ptCenter,
                double dRadiusMm, uchar* pPixels, qsizetype nStride, Fn&& fnGray) {
    const QPointF ptPx = filmSimToPixel(spec, ptAxis, ptCenter);
    const double dRadiusPx = dRadiusMm / spec.dMmPerPx + 2.0;  // 20261126 ZJH 包围框（多留两像素）
    const int nCol0 = std::max(0, static_cast<int>(std::floor(ptPx.x() - dRadiusPx)));
    const int nCol1 = std::min(spec.nWidth - 1, static_cast<int>(std::ceil(ptPx.x() + dRadiusPx)));
    const int nRow0 = std::max(0, static_cast<int>(std::floor(ptPx.y() - dRadiusPx)));
    const int nRow1 = std::min(spec.nHeight - 1, static_cast<int>(std::ceil(ptPx.y() + dRadiusPx)));
    for (int nRow = nRow0; nRow <= nRow1; ++nRow) {
        for (int nCol = nCol0; nCol <= nCol1; ++nCol) {
            double dSum = 0;  // 20261126 ZJH 各采样点灰度之和
            int nHit = 0;     // 20261126 ZJH 落在这块东西上的采样点数
            for (int i = 0; i < s_nSub; ++i) {
                for (int k = 0; k < s_nSub; ++k) {
                    const double dSubCol = nCol - 0.5 + (k + 0.5) / s_nSub;
                    const double dSubRow = nRow - 0.5 + (i + 0.5) / s_nSub;
                    const double dGray = fnGray(pixelToMachine(spec, rotCam, ptAxis, dSubCol, dSubRow));
                    if (dGray >= 0) {
                        dSum += dGray;
                        ++nHit;
                    }
                }
            }
            if (nHit == 0) {
                continue;
            }
            // 20261126 ZJH 没落在它上面的采样点保持原来的灰度（底色或先画的东西）
            uchar& nPixel = pPixels[nRow * nStride + nCol];
            const double dOld = nPixel;
            const int nTotal = s_nSub * s_nSub;
            nPixel = static_cast<uchar>(std::clamp(std::lround((dSum + dOld * (nTotal - nHit)) / nTotal), 0L, 255L));
        }
    }
}

}  // namespace

QString filmSimPresetName() {
    return QStringLiteral("蓝膜阵列（10 行 20 列，跟着 PLC 的当前轴位出图）");
}

void setFilmSimAxis(double dX, double dY) {
    std::lock_guard<std::mutex> lock(s_mutexFilm);
    s_ptAxis = QPointF(dX, dY);
    s_bAxisSet = true;
}

QPointF filmSimAxis() {
    std::lock_guard<std::mutex> lock(s_mutexFilm);
    return s_bAxisSet ? s_ptAxis : s_spec.ptFirst;  // 20261126 ZJH 没设过：对着第 1 行第 1 列
}

FilmSimSpec filmSimSpec() {
    std::lock_guard<std::mutex> lock(s_mutexFilm);
    return s_spec;
}

void setFilmSimSpec(const FilmSimSpec& spec) {
    std::lock_guard<std::mutex> lock(s_mutexFilm);
    s_spec = spec;
}

QPointF filmSimDie(const FilmSimSpec& spec, int nRow, int nCol) {
    const Rot rotTilt(spec.dTiltDeg);
    const QPointF ptU = rotTilt.apply(QPointF(1, 0));   // 20261126 ZJH 列号增大的方向
    const QPointF ptV = rotTilt.apply(QPointF(0, -1));  // 20261126 ZJH 行号增大的方向
    QPointF pt = spec.ptFirst + ptU * ((nCol - 1) * spec.dPitchCol) + ptV * ((nRow - 1) * spec.dPitchRow);
    // 20261126 ZJH 不规则：按行列位置的乘积沿对角线拉开（三个角不动，第 4 个角最多）
    if (spec.dIrregularMm != 0 && spec.nRows > 1 && spec.nCols > 1) {
        const double dWeight =
            (static_cast<double>(nCol - 1) / (spec.nCols - 1)) * (static_cast<double>(nRow - 1) / (spec.nRows - 1));
        pt += (ptU + ptV) * (spec.dIrregularMm * dWeight / std::numbers::sqrt2);
    }
    return pt;
}

QPointF filmSimToPixel(const FilmSimSpec& spec, const QPointF& ptAxis, const QPointF& ptMachine) {
    const QPointF ptRel = Rot(spec.dCameraRotDeg).inverse(ptMachine - ptAxis);  // 20261126 ZJH 相机坐标系里的位置（mm）
    return {(spec.nWidth - 1) / 2.0 + ptRel.x() / spec.dMmPerPx, (spec.nHeight - 1) / 2.0 - ptRel.y() / spec.dMmPerPx};
}

Image renderFilmSim(const FilmSimSpec& spec, const QPointF& ptAxis, double dExposure) {
    return Image::create(spec.nWidth, spec.nHeight, PixelFormat::Mono8, [&](int, uchar* pPixels, qsizetype nStride) {
        for (int nRow = 0; nRow < spec.nHeight; ++nRow) {
            std::fill(pPixels + nRow * nStride, pPixels + nRow * nStride + spec.nWidth,
                      static_cast<uchar>(s_nGrayBackground));
        }
        const Rot rotCam(spec.dCameraRotDeg);
        const Rot rotTilt(spec.dTiltDeg);
        const QPointF ptU = rotTilt.apply(QPointF(1, 0));
        const QPointF ptV = rotTilt.apply(QPointF(0, -1));
        // 20261126 ZJH 视野能看到多远（对角线的一半再加一颗），出了这个范围的晶粒不画
        const double dViewMm = std::hypot(spec.nWidth, spec.nHeight) * spec.dMmPerPx / 2.0;
        const double dDieRadius = std::hypot(spec.dDieW, spec.dDieH) / 2.0;
        for (int nDieRow = 1; nDieRow <= spec.nRows; ++nDieRow) {
            for (int nDieCol = 1; nDieCol <= spec.nCols; ++nDieCol) {
                // 20261126 ZJH 缺颗
                if (spec.listMissing.contains((nDieRow - 1) * spec.nCols + nDieCol)) {
                    continue;
                }
                const QPointF ptCenter = filmSimDie(spec, nDieRow, nDieCol);
                const QPointF ptOff = ptCenter - ptAxis;
                if (std::hypot(ptOff.x(), ptOff.y()) > dViewMm + dDieRadius) {
                    continue;
                }
                paintShape(spec, rotCam, ptAxis, ptCenter, dDieRadius, pPixels, nStride, [&](const QPointF& pt) {
                    // 20261126 ZJH 晶粒自己的坐标：沿列方向 dU、沿行方向 dV
                    const QPointF ptLocal = pt - ptCenter;
                    const double dU = ptLocal.x() * ptU.x() + ptLocal.y() * ptU.y();
                    const double dV = ptLocal.x() * ptV.x() + ptLocal.y() * ptV.y();
                    if (std::abs(dU) > spec.dDieW / 2 || std::abs(dV) > spec.dDieH / 2) {
                        return -1.0;
                    }
                    // 20261126 ZJH 焊盘：偏在一角的小方块
                    const bool bPad = dU > spec.dDieW * 0.12 && dU < spec.dDieW * 0.36 && dV > -spec.dDieH * 0.34 &&
                                      dV < -spec.dDieH * 0.06;
                    return static_cast<double>(bPad ? s_nGrayPad : s_nGrayDie);
                });
            }
        }
        // 20261126 ZJH 标定 Mark：圆环加十字（固定在机台上）
        const double dOuter = spec.dMarkSize / 2.0;
        const double dInner = dOuter - spec.dMarkSize * 0.12;
        const double dArm = spec.dMarkSize * 0.06;
        paintShape(spec, rotCam, ptAxis, spec.ptMark, dOuter, pPixels, nStride, [&](const QPointF& pt) {
            const QPointF ptLocal = pt - spec.ptMark;
            const double dDist = std::hypot(ptLocal.x(), ptLocal.y());
            const bool bRing = dDist <= dOuter && dDist >= dInner;
            const bool bCross = dDist <= dInner && (std::abs(ptLocal.x()) <= dArm || std::abs(ptLocal.y()) <= dArm);
            return bRing || bCross ? static_cast<double>(s_nGrayMark) : -1.0;
        });
        // 20261126 ZJH 曝光倍率
        if (dExposure != 1.0) {
            for (int nRow = 0; nRow < spec.nHeight; ++nRow) {
                for (int nCol = 0; nCol < spec.nWidth; ++nCol) {
                    uchar& nPixel = pPixels[nRow * nStride + nCol];
                    nPixel = static_cast<uchar>(std::clamp(std::lround(nPixel * dExposure), 0L, 255L));
                }
            }
        }
    });
}

bool FilmSimCamera::onOpen(QString&) {
    return true;  // 20261126 ZJH 合成的，总能打开
}

bool FilmSimCamera::produce(Image& imgOut, QString& strSourceName, QString& strErr) {
    // 20261126 ZJH 要重出指定的一帧（调机时改了曝光自动再抓一帧）：蓝膜模拟的图只看现在的轴位，照常出一张就是
    // （轴没动就是同一张，轴动了就是新位置的图，和真相机重拍一张一样）；记号不是蓝膜模拟的就失败，不拿这张顶替
    if (const QString strReplay = replayRequest(); !strReplay.isEmpty() && strReplay != QStringLiteral("film")) {
        strErr = QStringLiteral("相机 %1 是蓝膜模拟相机，认不得要重出的那一帧（%2）").arg(cameraId()).arg(strReplay);
        return false;
    }
    noteReplay(QStringLiteral("film"));  // 20261126 ZJH 凭它能再出一张现在轴位的图
    const QPointF ptAxis = filmSimAxis();
    imgOut = renderFilmSim(filmSimSpec(), ptAxis, brightnessFactor());
    strSourceName = QStringLiteral("蓝膜模拟 轴位 (%1, %2)").arg(ptAxis.x(), 0, 'f', 3).arg(ptAxis.y(), 0, 'f', 3);
    return true;
}

}  // namespace gw
