// 20261126 ZJH 对位模拟相机（docs/17 第 9 节）：没有真机台也能把对位标定、示教、对位整条路走通。
// 场景：相机固定不动；对位平台带着产品动，产品上有几个对位 Mark（L 形加一个小方块，分得出方向）。
// 平台在位姿 (X, Y, θ) 时，原点状态下的点 p 到了 R(方向 · θ)·(p − c) + c + (X, Y)，c 是旋转中心（和 AlignSim 一样）。
// 当前位姿是进程内共用的一个量：软件收到带轴位的 PLC 指令（对位标定、对位）时设进来，调机〔抓一帧〕时从 PLC 的
// 「当前轴位」「当前角度」读一次设进来；用例也可以直接设。真相机不看它。
//
// 坐标：机台 X 向右、Y 向上（mm）；图像列向右、行向下。相机可以相对机台转一个角度。
//   图上 (列, 行) 对着的机台位置 = 这台相机的视野中心 + 转(相机转角) · ((列 − 中心列) · 比例, −(行 − 中心行) · 比例)
#pragma once

#include <QList>
#include <QPointF>
#include <QString>

#include "gw/acq/SimCameras.h"

namespace gw {

// 20261126 ZJH 模拟场景
struct AlignSimSpec {
    int nWidth = 1000;         // 20261126 ZJH 图宽（像素）
    int nHeight = 800;         // 20261126 ZJH 图高
    double dMmPerPx = 0.01;    // 20261126 ZJH 每像素多少毫米（视野 10 × 8 mm）
    double dCameraRotDeg = 0;  // 20261126 ZJH 相机相对机台转了多少度（逆时针为正）
    // 20261126 ZJH 各台相机的视野中心（机台坐标）：方案里第 k 台对位模拟相机（按相机 id 从小到大）用第 k 个；不够的用最后一个
    QList<QPointF> listCameraCenters{QPointF(0.0, 30.0)};
    QPointF ptRotCenter{0.0, 0.0};  // 20261126 ZJH 轴位 X = 0、Y = 0 时旋转中心的机台位置
    int nThetaSign = 1;             // 20261126 ZJH 平台 θ 增大时是逆时针转（+1）还是顺时针转（−1）
    // 20261126 ZJH 产品上各个对位 Mark 在原点状态（位姿全 0、没有来料偏差）下的机台位置
    QList<QPointF> listMarks{QPointF(-2.5, 30.0), QPointF(2.5, 30.6)};
    double dMarkSize = 1.6;  // 20261126 ZJH Mark 的大小（mm：L 形的边长）
    // 20261126 ZJH 来料偏差：产品放到平台上时相对“对好的位置”偏了多少（绕各 Mark 的中心转 dOffsetDeg，再平移）
    double dOffsetX = 0;
    double dOffsetY = 0;
    double dOffsetDeg = 0;
    // 20261127 ZJH 第二种机构：相机装在 X、Y 轴上跟着走、产品放着不动（平台不带产品）。这时当前位姿的 X、Y 是相机的轴位：
    // 相机的视野中心 = listCameraCenters 里的位置 + (X, Y)，Mark 只受来料偏差影响，θ 不用
    bool bCameraMoves = false;
};

// 20261126 ZJH 合成图下拉里的预设名（来源写成 "synth:" + 它）
QString alignSimPresetName();

// 20261126 ZJH 平台当前位姿（mm、度；进程内共用，线程安全）
void setAlignSimPose(double dX, double dY, double dThetaDeg);
void alignSimPose(double& dX, double& dY, double& dThetaDeg);
// 20261126 ZJH 模拟场景（进程内共用一份，线程安全；用例改它来验来料偏差、θ 方向、几台相机）
AlignSimSpec alignSimSpec();
void setAlignSimSpec(const AlignSimSpec& spec);
// 20261126 ZJH 方案里有哪几台对位模拟相机（相机 id，开相机时登记）：第几台用第几个视野中心
int alignSimCameraIndex(int nCameraId);

// 20261126 ZJH 真值：第 nMark 个 Mark（从 0 起）现在的机台位置和朝向（度），平台在 (dX, dY, dThetaDeg)
QPointF alignSimMark(const AlignSimSpec& spec, int nMark, double dX, double dY, double dThetaDeg,
                     double* pAngleDeg = nullptr);
// 20261126 ZJH 真值：机台上的一点在第 nCameraIndex 台相机（从 0 起）的图里的位置（列, 行）
// 20261127 ZJH 相机移动的机构要给相机现在的轴位 ptCameraAxis（相机固定时不看它）
QPointF alignSimToPixel(const AlignSimSpec& spec, int nCameraIndex, const QPointF& ptMachine,
                        const QPointF& ptCameraAxis = {});
// 20261126 ZJH 画一帧：第 nCameraIndex 台相机，平台在 (dX, dY, dThetaDeg)；dExposure 曝光倍率（灰度乘它，截到 255）
Image renderAlignSim(const AlignSimSpec& spec, int nCameraIndex, double dX, double dY, double dThetaDeg,
                     double dExposure = 1.0);

// 20261126 ZJH 对位模拟相机
class AlignSimCamera : public SimCamera {
public:
    explicit AlignSimCamera(int nCameraId);
    ~AlignSimCamera() override;  // 20261126 ZJH 先停连续线程（同别的模拟相机），再注销

protected:
    bool onOpen(QString& strErr) override;
    bool produce(Image& imgOut, QString& strSourceName, QString& strErr) override;
};

}  // namespace gw
