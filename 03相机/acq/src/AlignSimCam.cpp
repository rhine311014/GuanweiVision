// 20261126 ZJH 对位模拟相机实现
#include "gw/acq/AlignSimCam.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <numbers>
#include <set>

namespace gw {

namespace {

std::mutex s_mutexAlign;     // 20261126 ZJH 保护下面几项
double s_dPoseX = 0;         // 20261126 ZJH 平台当前轴位 X
double s_dPoseY = 0;         // 20261126 ZJH 平台当前轴位 Y
double s_dPoseT = 0;         // 20261126 ZJH 平台当前角度
AlignSimSpec s_spec;         // 20261126 ZJH 模拟场景
std::set<int> s_setCameras;  // 20261126 ZJH 开着的对位模拟相机（相机 id）

constexpr int s_nSub = 4;              // 20261126 ZJH 每个像素每边取几个采样点（边缘亚像素准确）
constexpr int s_nGrayBackground = 36;  // 20261126 ZJH 底色
constexpr int s_nGrayMark = 235;       // 20261126 ZJH Mark

// 20261126 ZJH 角度的余弦、正弦
struct Rot {
    double dCos = 1;
    double dSin = 0;
    explicit Rot(double dDeg)
        : dCos(std::cos(dDeg * std::numbers::pi / 180.0)), dSin(std::sin(dDeg * std::numbers::pi / 180.0)) {}
    QPointF apply(const QPointF& pt) const { return {dCos * pt.x() - dSin * pt.y(), dSin * pt.x() + dCos * pt.y()}; }
    QPointF inverse(const QPointF& pt) const { return {dCos * pt.x() + dSin * pt.y(), -dSin * pt.x() + dCos * pt.y()}; }
};

// 20261126 ZJH 第 nCameraIndex 台相机的视野中心（不够的用最后一个；一个都没有用原点）
QPointF cameraCenter(const AlignSimSpec& spec, int nCameraIndex) {
    if (spec.listCameraCenters.isEmpty()) {
        return {};
    }
    return spec.listCameraCenters[std::clamp<qsizetype>(nCameraIndex, 0, spec.listCameraCenters.size() - 1)];
}

// 20261126 ZJH 图上的一点对着的机台位置
QPointF pixelToMachine(const AlignSimSpec& spec, const Rot& rotCam, const QPointF& ptCenter, double dCol, double dRow) {
    const double dCx = (spec.nWidth - 1) / 2.0;
    const double dCy = (spec.nHeight - 1) / 2.0;
    return ptCenter + rotCam.apply(QPointF((dCol - dCx) * spec.dMmPerPx, -(dRow - dCy) * spec.dMmPerPx));
}

// 20261126 ZJH Mark 自己坐标系里的一点是不是 Mark 上的：L 形（左边一竖、下边一横）加右上角一个小方块，分得出方向、不对称
bool onMark(const QPointF& ptLocal, double dSize) {
    const double dHalf = dSize / 2.0;
    const double dBar = dSize * 0.22;  // 20261126 ZJH 笔画粗细
    const double dU = ptLocal.x();
    const double dV = ptLocal.y();
    if (std::abs(dU) > dHalf || std::abs(dV) > dHalf) {
        return false;
    }
    const bool bColumn = dU <= -dHalf + dBar;  // 20261126 ZJH 左边一竖
    const bool bRow = dV <= -dHalf + dBar;     // 20261126 ZJH 下边一横
    const bool bDot = dU >= dSize * 0.12 && dU <= dSize * 0.38 && dV >= dSize * 0.12 && dV <= dSize * 0.38;
    return bColumn || bRow || bDot;
}

}  // namespace

QString alignSimPresetName() {
    return QStringLiteral("对位 Mark（跟着 PLC 的当前轴位和角度出图）");
}

void setAlignSimPose(double dX, double dY, double dThetaDeg) {
    std::lock_guard<std::mutex> lock(s_mutexAlign);
    s_dPoseX = dX;
    s_dPoseY = dY;
    s_dPoseT = dThetaDeg;
}

void alignSimPose(double& dX, double& dY, double& dThetaDeg) {
    std::lock_guard<std::mutex> lock(s_mutexAlign);
    dX = s_dPoseX;
    dY = s_dPoseY;
    dThetaDeg = s_dPoseT;
}

AlignSimSpec alignSimSpec() {
    std::lock_guard<std::mutex> lock(s_mutexAlign);
    return s_spec;
}

void setAlignSimSpec(const AlignSimSpec& spec) {
    std::lock_guard<std::mutex> lock(s_mutexAlign);
    s_spec = spec;
}

int alignSimCameraIndex(int nCameraId) {
    std::lock_guard<std::mutex> lock(s_mutexAlign);
    // 20261126 ZJH 开着的对位模拟相机里按相机 id 排第几（没登记过的算第 0 台）
    const auto it = s_setCameras.find(nCameraId);
    return it == s_setCameras.end() ? 0 : static_cast<int>(std::distance(s_setCameras.begin(), it));
}

QPointF alignSimMark(const AlignSimSpec& spec, int nMark, double dX, double dY, double dThetaDeg, double* pAngleDeg) {
    if (nMark < 0 || nMark >= spec.listMarks.size()) {
        return {};
    }
    QPointF ptCentroid;  // 20261126 ZJH 各 Mark 的中心（来料偏差绕它转）
    for (const QPointF& ptMark : spec.listMarks) {
        ptCentroid += ptMark;
    }
    ptCentroid /= static_cast<double>(spec.listMarks.size());
    // 20261126 ZJH 先加来料偏差（产品相对平台的位置），再跟着平台走
    const QPointF ptOnStage = Rot(spec.dOffsetDeg).apply(spec.listMarks[nMark] - ptCentroid) + ptCentroid +
                              QPointF(spec.dOffsetX, spec.dOffsetY);
    // 20261127 ZJH 相机移动、产品不动：Mark 不跟着轴走，只有来料偏差
    if (spec.bCameraMoves) {
        if (pAngleDeg) {
            *pAngleDeg = spec.dOffsetDeg;
        }
        return ptOnStage;
    }
    const double dTurn = spec.nThetaSign * dThetaDeg;  // 20261126 ZJH 平台在机台坐标里转了多少度
    if (pAngleDeg) {
        *pAngleDeg = dTurn + spec.dOffsetDeg;
    }
    return Rot(dTurn).apply(ptOnStage - spec.ptRotCenter) + spec.ptRotCenter + QPointF(dX, dY);
}

QPointF alignSimToPixel(const AlignSimSpec& spec, int nCameraIndex, const QPointF& ptMachine,
                        const QPointF& ptCameraAxis) {
    // 20261126 ZJH 相机坐标系里的位置（mm）；20261127 ZJH 相机移动时视野中心跟着轴位走
    const QPointF ptCenter = cameraCenter(spec, nCameraIndex) + (spec.bCameraMoves ? ptCameraAxis : QPointF());
    const QPointF ptRel = Rot(spec.dCameraRotDeg).inverse(ptMachine - ptCenter);
    return {(spec.nWidth - 1) / 2.0 + ptRel.x() / spec.dMmPerPx, (spec.nHeight - 1) / 2.0 - ptRel.y() / spec.dMmPerPx};
}

Image renderAlignSim(const AlignSimSpec& spec, int nCameraIndex, double dX, double dY, double dThetaDeg,
                     double dExposure) {
    return Image::create(spec.nWidth, spec.nHeight, PixelFormat::Mono8, [&](int, uchar* pPixels, qsizetype nStride) {
        for (int nRow = 0; nRow < spec.nHeight; ++nRow) {
            std::fill(pPixels + nRow * nStride, pPixels + nRow * nStride + spec.nWidth,
                      static_cast<uchar>(s_nGrayBackground));
        }
        const Rot rotCam(spec.dCameraRotDeg);
        // 20261127 ZJH 相机移动的机构：视野中心跟着轴位走
        const QPointF ptCameraAxis = spec.bCameraMoves ? QPointF(dX, dY) : QPointF();
        const QPointF ptCenter = cameraCenter(spec, nCameraIndex) + ptCameraAxis;
        const double dRadiusPx =
            spec.dMarkSize * 0.75 / spec.dMmPerPx + 2.0;  // 20261126 ZJH Mark 的包围框（半对角线多留两像素）
        for (int nMark = 0; nMark < spec.listMarks.size(); ++nMark) {
            double dAngle = 0;  // 20261126 ZJH 这个 Mark 现在朝哪
            const QPointF ptMark = alignSimMark(spec, nMark, dX, dY, dThetaDeg, &dAngle);
            const Rot rotMark(dAngle);
            const QPointF ptPx = alignSimToPixel(spec, nCameraIndex, ptMark, ptCameraAxis);
            const int nCol0 = std::max(0, static_cast<int>(std::floor(ptPx.x() - dRadiusPx)));
            const int nCol1 = std::min(spec.nWidth - 1, static_cast<int>(std::ceil(ptPx.x() + dRadiusPx)));
            const int nRow0 = std::max(0, static_cast<int>(std::floor(ptPx.y() - dRadiusPx)));
            const int nRow1 = std::min(spec.nHeight - 1, static_cast<int>(std::ceil(ptPx.y() + dRadiusPx)));
            // 20261126 ZJH 包围框里逐像素超采样：落在 Mark 上的采样点占几成，灰度就在底色和 Mark 之间取几成
            for (int nRow = nRow0; nRow <= nRow1; ++nRow) {
                for (int nCol = nCol0; nCol <= nCol1; ++nCol) {
                    int nHit = 0;  // 20261126 ZJH 落在 Mark 上的采样点数
                    for (int i = 0; i < s_nSub; ++i) {
                        for (int k = 0; k < s_nSub; ++k) {
                            const QPointF ptMachine =
                                pixelToMachine(spec, rotCam, ptCenter, nCol - 0.5 + (k + 0.5) / s_nSub,
                                               nRow - 0.5 + (i + 0.5) / s_nSub);
                            nHit += onMark(rotMark.inverse(ptMachine - ptMark), spec.dMarkSize) ? 1 : 0;
                        }
                    }
                    if (nHit == 0) {
                        continue;
                    }
                    uchar& nPixel = pPixels[nRow * nStride + nCol];
                    const int nTotal = s_nSub * s_nSub;
                    nPixel = static_cast<uchar>(std::clamp(
                        std::lround((static_cast<double>(s_nGrayMark) * nHit + nPixel * (nTotal - nHit)) / nTotal), 0L,
                        255L));
                }
            }
        }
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

AlignSimCamera::AlignSimCamera(int nCameraId) : SimCamera(nCameraId) {
    std::lock_guard<std::mutex> lock(s_mutexAlign);
    s_setCameras.insert(nCameraId);  // 20261126 ZJH 登记：第几台用第几个视野中心
}

AlignSimCamera::~AlignSimCamera() {
    stop();  // 20261126 ZJH 先停连续线程
    std::lock_guard<std::mutex> lock(s_mutexAlign);
    s_setCameras.erase(cameraId());
}

bool AlignSimCamera::onOpen(QString&) {
    return true;  // 20261126 ZJH 合成的，总能打开
}

bool AlignSimCamera::produce(Image& imgOut, QString& strSourceName, QString&) {
    double dX = 0, dY = 0, dT = 0;
    alignSimPose(dX, dY, dT);
    imgOut = renderAlignSim(alignSimSpec(), alignSimCameraIndex(cameraId()), dX, dY, dT, brightnessFactor());
    strSourceName =
        QStringLiteral("对位模拟 位姿 (%1, %2, %3°)").arg(dX, 0, 'f', 3).arg(dY, 0, 'f', 3).arg(dT, 0, 'f', 3);
    return true;
}

}  // namespace gw
