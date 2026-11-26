// 20261126 ZJH 蓝膜模拟相机（docs/09 第 9 节）：没有真机台、真蓝膜也能把标定、拍角、取料整条路走通。
// 场景：机台上固定着一片规则阵列的晶粒（R 行 × C 列，可以歪、可以拉得不规则、可以缺颗）和一个标定 Mark；
// 相机装在移动头上跟着轴走，每帧画“当前轴位”下相机视野里的那一块。
// 当前轴位是进程内共用的一个量：软件收到带轴位的 PLC 指令（标定开始、走位完成、拍角）时设进来，
// 调机〔抓一帧〕时从 PLC 的「当前轴位」读一次设进来；用例也可以直接设。真相机不看它。
//
// 坐标：机台 X 向右、Y 向上（mm）；图像列向右、行向下。相机可以相对机台转一个角度（验标定的旋转）。
//   图上 (列, 行) 对着的机台位置 = 轴位 + 转(相机转角) · ((列 − 中心列) · 比例, −(行 − 中心行) · 比例)
#pragma once

#include <QList>
#include <QPointF>
#include <QString>

#include "gw/acq/SimCameras.h"

namespace gw {

// 20261126 ZJH 模拟场景
struct FilmSimSpec {
    int nWidth = 1000;         // 20261126 ZJH 图宽（像素）
    int nHeight = 800;         // 20261126 ZJH 图高
    double dMmPerPx = 0.01;    // 20261126 ZJH 每像素多少毫米（视野 10 × 8 mm）
    double dCameraRotDeg = 0;  // 20261126 ZJH 相机相对机台转了多少度（逆时针为正）
    int nRows = 10;            // 20261126 ZJH 阵列几行
    int nCols = 20;            // 20261126 ZJH 阵列几列
    double dPitchRow = 1.0;    // 20261126 ZJH 行距（mm）
    double dPitchCol = 1.2;    // 20261126 ZJH 列距（mm）
    double dDieW = 0.9;        // 20261126 ZJH 晶粒宽（沿列的方向，mm）
    double dDieH = 0.7;        // 20261126 ZJH 晶粒高（沿行的方向，mm）
    // 20261126 ZJH 第 1 行第 1 列那颗的机台位置（相机视野中心对着它时的轴位）。阵列的第 1 行第 1 列在左上、一行沿 X 排：
    // 列号往 +X 增，行号往 −Y 增（品种里要选“左上”“一行沿 X 排”）
    QPointF ptFirst{30.0, 40.0};
    double dTiltDeg = 0;  // 20261126 ZJH 整片歪了多少度（逆时针为正）
    // 20261126 ZJH 不规则（扩膜不均）：最后一行最后一列那颗沿对角线多拉开这么多毫米，中间的按行列位置的乘积渐变；
    // 三个角（1、2、3）不动，只有第 4 个角那边偏，验角 4 核对用
    double dIrregularMm = 0;
    QList<int> listMissing;      // 20261126 ZJH 缺的晶粒：(行 − 1) × 列数 + 列，从 1 起
    QPointF ptMark{10.0, 40.0};  // 20261126 ZJH 标定 Mark 的机台位置（固定在机台上）
    double dMarkSize = 2.0;      // 20261126 ZJH 标定 Mark 的大小（mm：圆环外径）
};

// 20261126 ZJH 合成图下拉里的预设名（来源写成 "synth:" + 它）
QString filmSimPresetName();

// 20261126 ZJH 当前轴位（mm；进程内共用，线程安全）
void setFilmSimAxis(double dX, double dY);
QPointF filmSimAxis();
// 20261126 ZJH 模拟场景（进程内共用一份，线程安全；用例改它来验歪斜、不规则、缺颗）
FilmSimSpec filmSimSpec();
void setFilmSimSpec(const FilmSimSpec& spec);

// 20261126 ZJH 真值：第 nRow 行第 nCol 列（都从 1 起）那颗中心的机台位置
QPointF filmSimDie(const FilmSimSpec& spec, int nRow, int nCol);
// 20261126 ZJH 真值：机台上的一点在图里的位置（列, 行），相机在 ptAxis
QPointF filmSimToPixel(const FilmSimSpec& spec, const QPointF& ptAxis, const QPointF& ptMachine);
// 20261126 ZJH 画一帧：相机在 ptAxis；dExposure 曝光倍率（灰度乘它，截到 255）
Image renderFilmSim(const FilmSimSpec& spec, const QPointF& ptAxis, double dExposure = 1.0);

// 20261126 ZJH 蓝膜模拟相机
class FilmSimCamera : public SimCamera {
public:
    explicit FilmSimCamera(int nCameraId) : SimCamera(nCameraId) {}
    ~FilmSimCamera() override { stop(); }  // 20261126 ZJH 先停连续线程（同别的模拟相机）

protected:
    bool onOpen(QString& strErr) override;
    bool produce(Image& imgOut, QString& strSourceName, QString& strErr) override;
};

}  // namespace gw
