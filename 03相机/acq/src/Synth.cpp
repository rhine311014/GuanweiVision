// 20261119 ZJH 合成图发生器实现
#include "gw/acq/Synth.h"

#include <QJsonValue>
#include <cmath>
#include <numbers>
#include <random>

namespace gw {

namespace {

constexpr int s_nSuper = 32;  // 20261119 ZJH 边缘像素每个方向的超采样数（32×32 个采样点；直边位置误差 ≤ 1/64 像素）

// 20261119 ZJH [0,1) 均匀分布：直接用 mt19937 的输出换算，不用标准库分布（各实现的分布算法不同，换编译器会变）
double uniform01(std::mt19937& gen) {
    return gen() / 4294967296.0;
}

// 20261119 ZJH 一个点的几何判定，在件坐标系里做
struct Scene {
    double dCx, dCy;                                  // 20261119 ZJH 件中心
    double dCos, dSin;                                // 20261119 ZJH 转角的余弦、正弦
    double dHalfW, dHalfH;                            // 20261119 ZJH 件半宽、半高
    double dEdgeU;                                    // 20261119 ZJH 亮边右边界的 u
    double dHoleU, dHoleV;                            // 20261119 ZJH 孔心
    double dHoleR;                                    // 20261119 ZJH 孔半径
    double dGrayBg, dGrayPart, dGrayEdge, dGrayHole;  // 20261119 ZJH 四种灰度

    // 20261119 ZJH 图像坐标 -> 件坐标（逆旋转）
    void toLocal(double dX, double dY, double& dU, double& dV) const {
        const double dDx = dX - dCx;
        const double dDy = dY - dCy;
        dU = dDx * dCos - dDy * dSin;
        dV = dDx * dSin + dDy * dCos;
    }

    // 20261119 ZJH 件坐标处的灰度
    double grayAt(double dU, double dV) const {
        // 20261119 ZJH 件外是背景
        if (std::abs(dU) > dHalfW || std::abs(dV) > dHalfH) {
            return dGrayBg;
        }
        // 20261119 ZJH 孔优先
        const double dDu = dU - dHoleU;
        const double dDv = dV - dHoleV;
        if (dDu * dDu + dDv * dDv <= dHoleR * dHoleR) {
            return dGrayHole;
        }
        // 20261119 ZJH 左侧亮边
        if (dU <= dEdgeU) {
            return dGrayEdge;
        }
        return dGrayPart;  // 20261119 ZJH 件本体
    }

    // 20261119 ZJH 像素中心离任何一条边界都超过 1 像素时，整格灰度相同，不必超采样
    bool nearBoundary(double dU, double dV) const {
        constexpr double s_dMargin = 1.0;                      // 20261119 ZJH 大于半对角线 0.707，留余量
        const bool bInV = std::abs(dV) <= dHalfH + s_dMargin;  // 20261119 ZJH 在件的竖直范围附近
        const bool bInU = std::abs(dU) <= dHalfW + s_dMargin;  // 20261119 ZJH 在件的水平范围附近
        // 20261119 ZJH 左右边、亮边分界
        if (bInV && (std::abs(std::abs(dU) - dHalfW) < s_dMargin || std::abs(dU - dEdgeU) < s_dMargin)) {
            return true;
        }
        // 20261119 ZJH 上下边
        if (bInU && std::abs(std::abs(dV) - dHalfH) < s_dMargin) {
            return true;
        }
        // 20261119 ZJH 孔边
        const double dDist = std::hypot(dU - dHoleU, dV - dHoleV);
        return std::abs(dDist - dHoleR) < s_dMargin;
    }
};

}  // namespace

// 20261119 ZJH 真值转 JSON
QJsonObject SynthTruth::toJson() const {
    return QJsonObject{{"centerX", dCenterX},     {"centerY", dCenterY}, {"angleDeg", dAngleDeg},
                       {"holeX", dHoleX},         {"holeY", dHoleY},     {"holeDiameter", dHoleDiameter},
                       {"edgeWidth", dEdgeWidth}, {"bad", bBad}};
}

// 20261119 ZJH JSON 转真值；缺字段返回空
std::optional<SynthTruth> SynthTruth::fromJson(const QJsonObject& obj) {
    // 20261119 ZJH 数字字段都必须有
    for (const char* pKey : {"centerX", "centerY", "angleDeg", "holeX", "holeY", "holeDiameter", "edgeWidth"}) {
        if (!obj.value(QLatin1String(pKey)).isDouble()) {
            return std::nullopt;
        }
    }
    SynthTruth truth;
    truth.dCenterX = obj.value("centerX").toDouble();
    truth.dCenterY = obj.value("centerY").toDouble();
    truth.dAngleDeg = obj.value("angleDeg").toDouble();
    truth.dHoleX = obj.value("holeX").toDouble();
    truth.dHoleY = obj.value("holeY").toDouble();
    truth.dHoleDiameter = obj.value("holeDiameter").toDouble();
    truth.dEdgeWidth = obj.value("edgeWidth").toDouble();
    truth.bBad = obj.value("bad").toBool();
    return truth;
}

// 20261119 ZJH 画一张图
Image renderSynth(const SynthParams& params, SynthTruth* pTruthOut) {
    const double dRad = params.dAngleDeg * std::numbers::pi / 180.0;  // 20261119 ZJH 角度转弧度
    Scene scene;
    scene.dCx = params.dCenterX;
    scene.dCy = params.dCenterY;
    scene.dCos = std::cos(dRad);
    scene.dSin = std::sin(dRad);
    scene.dHalfW = params.part.dWidth / 2.0;
    scene.dHalfH = params.part.dHeight / 2.0;
    scene.dEdgeU = -scene.dHalfW + params.part.dEdgeWidth + params.dEdgeWidthDelta;
    scene.dHoleU = params.part.dHoleU;
    scene.dHoleV = params.part.dHoleV;
    scene.dHoleR = std::max(0.0, params.part.dHoleR + params.dHoleRDelta);
    scene.dGrayBg = params.nGrayBackground;
    scene.dGrayPart = params.nGrayPart;
    scene.dGrayEdge = params.nGrayEdge;
    scene.dGrayHole = params.nGrayHole;

    std::mt19937 gen(params.nSeed);  // 20261119 ZJH 噪声发生器，按行列顺序取数，保证确定
    // 20261119 ZJH 逐像素填充
    const Image img =
        Image::create(params.nWidth, params.nHeight, PixelFormat::Mono8, [&](int, uchar* pPixels, qsizetype nStride) {
            for (int nRow = 0; nRow < params.nHeight; ++nRow) {
                uchar* pLine = pPixels + nRow * nStride;  // 20261119 ZJH 本行首地址
                for (int nCol = 0; nCol < params.nWidth; ++nCol) {
                    double dU = 0;
                    double dV = 0;
                    scene.toLocal(nCol, nRow, dU, dV);  // 20261119 ZJH 像素中心在件坐标系里的位置
                    double dGray = 0;                   // 20261119 ZJH 这个像素的平均灰度
                    // 20261119 ZJH 远离边界：直接取中心点灰度；靠近边界：超采样求覆盖比例
                    if (!scene.nearBoundary(dU, dV)) {
                        dGray = scene.grayAt(dU, dV);
                    } else {
                        double dSum = 0;
                        for (int i = 0; i < s_nSuper; ++i) {
                            const double dY = nRow - 0.5 + (i + 0.5) / s_nSuper;  // 20261119 ZJH 子采样点 y
                            for (int k = 0; k < s_nSuper; ++k) {
                                const double dX = nCol - 0.5 + (k + 0.5) / s_nSuper;  // 20261119 ZJH 子采样点 x
                                scene.toLocal(dX, dY, dU, dV);
                                dSum += scene.grayAt(dU, dV);
                            }
                        }
                        dGray = dSum / (s_nSuper * s_nSuper);
                    }
                    dGray *= params.dExposure;  // 20261119 ZJH 曝光只按倍率改亮度
                    // 20261119 ZJH 加噪声：Box-Muller，两个均匀数换一个正态数
                    if (params.dNoiseSigma > 0) {
                        const double dU1 = std::max(uniform01(gen), 1e-12);
                        const double dU2 = uniform01(gen);
                        dGray +=
                            params.dNoiseSigma * std::sqrt(-2.0 * std::log(dU1)) * std::cos(2 * std::numbers::pi * dU2);
                    }
                    pLine[nCol] =
                        static_cast<uchar>(std::clamp(std::lround(dGray), 0L, 255L));  // 20261119 ZJH 四舍五入并截断
                }
            }
        });
    // 20261119 ZJH 真值
    if (pTruthOut) {
        pTruthOut->dCenterX = params.dCenterX;
        pTruthOut->dCenterY = params.dCenterY;
        pTruthOut->dAngleDeg = params.dAngleDeg;
        pTruthOut->dHoleX = params.dCenterX + scene.dHoleU * scene.dCos + scene.dHoleV * scene.dSin;
        pTruthOut->dHoleY = params.dCenterY - scene.dHoleU * scene.dSin + scene.dHoleV * scene.dCos;
        pTruthOut->dHoleDiameter = 2.0 * scene.dHoleR;
        pTruthOut->dEdgeWidth = params.part.dEdgeWidth + params.dEdgeWidthDelta;
        pTruthOut->bBad = params.bBad;  // 20261119 ZJH 生成时的标记
    }
    return img;
}

// 20261119 ZJH 预设名
QStringList synthPresetNames() {
    return {QStringLiteral("φ8 小件"), QStringLiteral("φ12 大件")};
}

// 20261119 ZJH 预设几何（与原型的两个品种一致）
std::optional<SynthPart> synthPreset(const QString& strName) {
    // 20261119 ZJH φ8 小件：件 300×190，亮边 26，孔心 (60,0)，孔半径 40
    if (strName == QStringLiteral("φ8 小件")) {
        return SynthPart{300, 190, 26, 60, 0, 40};
    }
    // 20261119 ZJH φ12 大件：件 420×260，亮边 34，孔心 (95,20)，孔半径 60
    if (strName == QStringLiteral("φ12 大件")) {
        return SynthPart{420, 260, 34, 95, 20, 60};
    }
    return std::nullopt;  // 20261119 ZJH 不认识的预设
}

// 20261119 ZJH 第 nIndex 张的参数
SynthParams synthSeriesParams(const SynthSeries& series, quint64 nIndex, std::optional<bool> forceBad) {
    // 20261119 ZJH 每张图一个独立的发生器：由 (种子, 序号) 决定，跳着取第 n 张也一样
    std::seed_seq seq{series.nSeed, static_cast<quint32>(nIndex & 0xFFFFFFFFu), static_cast<quint32>(nIndex >> 32)};
    std::mt19937 gen(seq);
    const auto sym = [&](double dRange) { return (uniform01(gen) - 0.5) * 2.0 * dRange; };  // 20261119 ZJH ±范围

    SynthParams params;
    params.part = series.part;
    params.dCenterX += sym(series.dShiftX);
    params.dCenterY += sym(series.dShiftY);
    params.dAngleDeg = sym(series.dAngleRange);
    const double dBadRoll = uniform01(gen);    // 20261119 ZJH 决定是否不良
    const double dWhichRoll = uniform01(gen);  // 20261119 ZJH 不良时坏在孔还是边
    const double dSignRoll = uniform01(gen);   // 20261119 ZJH 不良时偏大还是偏小
    const bool bBad = forceBad.value_or(dBadRoll < series.dBadRatio);
    // 20261119 ZJH 不良：孔半径或边宽偏 ±dBadDelta；良品：两者都在 ±dGoodSpread 内随机
    if (bBad) {
        const double dDelta = dSignRoll < 0.5 ? -series.dBadDelta : series.dBadDelta;
        if (dWhichRoll < 0.5) {
            params.dHoleRDelta = dDelta;
        } else {
            params.dEdgeWidthDelta = dDelta;
        }
    } else {
        params.dHoleRDelta = sym(series.dGoodSpread);
        params.dEdgeWidthDelta = sym(series.dGoodSpread);
    }
    params.bBad = bBad;
    params.dNoiseSigma = series.dNoiseSigma;
    params.dExposure = series.dExposure;
    params.nSeed = series.nSeed * 1000003u + static_cast<quint32>(nIndex);  // 20261119 ZJH 每张图的噪声种子不同
    return params;
}

}  // namespace gw
