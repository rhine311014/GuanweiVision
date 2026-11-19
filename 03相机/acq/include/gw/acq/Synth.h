// 20261119 ZJH 合成图发生器（docs/02“合成图发生器”）：没有现场图也能验收
// 画的东西和原型一样：深灰背景上一块中灰矩形件；件的左侧一条亮边；件上一个黑圆孔。
// 确定性：同样的参数和种子，输出逐字节相同。每张图同时给出真值（位姿、孔径、边宽），用例拿真值比对。
// 坐标约定与 HALCON 一致：像素中心是整数坐标，x 向右（列），y 向下（行），角度逆时针为正（度）。
// 边缘像素按覆盖面积取灰度（超采样），亚像素位置准确，精度验收（≤ 0.1 px）靠它。
#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <optional>

#include "gw/core/Image.h"

namespace gw {

// 20261119 ZJH 件的几何（件坐标系：原点在件中心，u 沿件长边向右，v 向下；单位像素）
struct SynthPart {
    double dWidth = 300;     // 20261119 ZJH 件宽
    double dHeight = 190;    // 20261119 ZJH 件高
    double dEdgeWidth = 26;  // 20261119 ZJH 左侧亮边宽
    double dHoleU = 60;      // 20261119 ZJH 孔心 u
    double dHoleV = 0;       // 20261119 ZJH 孔心 v
    double dHoleR = 40;      // 20261119 ZJH 孔半径
};

// 20261119 ZJH 一张合成图的全部参数
struct SynthParams {
    int nWidth = 900;            // 20261119 ZJH 图宽
    int nHeight = 580;           // 20261119 ZJH 图高
    SynthPart part;              // 20261119 ZJH 件的名义几何
    double dCenterX = 450;       // 20261119 ZJH 件中心在图里的 x
    double dCenterY = 290;       // 20261119 ZJH 件中心在图里的 y
    double dAngleDeg = 0;        // 20261119 ZJH 件的转角（度，逆时针为正）
    double dHoleRDelta = 0;      // 20261119 ZJH 这一件孔半径相对名义值的偏差
    double dEdgeWidthDelta = 0;  // 20261119 ZJH 这一件亮边宽相对名义值的偏差
    double dNoiseSigma = 0;      // 20261119 ZJH 高斯噪声标准差（灰度）
    quint32 nSeed = 1;           // 20261119 ZJH 噪声种子
    double dExposure = 1.0;      // 20261119 ZJH 曝光倍率：所有灰度乘它（截到 255）
    int nGrayBackground = 40;    // 20261119 ZJH 背景灰度
    int nGrayPart = 126;         // 20261119 ZJH 件灰度
    int nGrayEdge = 214;         // 20261119 ZJH 亮边灰度
    int nGrayHole = 18;          // 20261119 ZJH 孔灰度
    bool bBad = false;           // 20261119 ZJH 只是标记：这一件是按“不良件”生成的，原样写进真值
};

// 20261119 ZJH 真值
struct SynthTruth {
    double dCenterX = 0;       // 20261119 ZJH 件中心 x
    double dCenterY = 0;       // 20261119 ZJH 件中心 y
    double dAngleDeg = 0;      // 20261119 ZJH 件转角
    double dHoleX = 0;         // 20261119 ZJH 孔心在图里的 x
    double dHoleY = 0;         // 20261119 ZJH 孔心在图里的 y
    double dHoleDiameter = 0;  // 20261119 ZJH 孔径（像素）
    double dEdgeWidth = 0;     // 20261119 ZJH 亮边宽（像素）
    bool bBad = false;         // 20261119 ZJH 是否按“不良件”生成

    QJsonObject toJson() const;
    static std::optional<SynthTruth> fromJson(const QJsonObject& obj);
};

// 20261119 ZJH 画一张图；同时算出真值
Image renderSynth(const SynthParams& params, SynthTruth* pTruthOut = nullptr);

// 20261119 ZJH ------------------------------------------------ 预设与随机件
// 预设：名字 -> 件的名义几何。现有“φ8 小件”“φ12 大件”，与原型的两个品种对应
QStringList synthPresetNames();
std::optional<SynthPart> synthPreset(const QString& strName);

// 20261119 ZJH 一串随机件的设置
struct SynthSeries {
    SynthPart part;       // 20261119 ZJH 名义几何
    quint32 nSeed = 1;    // 20261119 ZJH 整串的种子：第 n 张的位姿、偏差都由 (种子, n) 决定
    double dShiftX = 25;  // 20261119 ZJH 平移范围 ±（像素）
    double dShiftY = 18;
    double dAngleRange = 4;    // 20261119 ZJH 转角范围 ±（度）
    double dGoodSpread = 0.3;  // 20261119 ZJH 良品的孔半径、边宽随机偏差范围 ±（像素）
    double dBadDelta = 6;      // 20261119 ZJH 不良件的偏差量（孔半径或边宽，随机正负）
    double dBadRatio = 0;      // 20261119 ZJH 不良比例 0~1
    double dNoiseSigma = 0;    // 20261119 ZJH 噪声
    double dExposure = 1.0;    // 20261119 ZJH 曝光倍率
};

// 20261119 ZJH 第 nIndex 张（从 1 起）的参数；forceBad 有值时强制良品 / 不良，否则按比例随机
SynthParams synthSeriesParams(const SynthSeries& series, quint64 nIndex, std::optional<bool> forceBad = std::nullopt);

}  // namespace gw
