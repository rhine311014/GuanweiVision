// 20261119 ZJH HALCON 工具用例（docs/04 P1）：每个工具 未训练 / 无图 / 框出图 / 找不到 / 正常；正常时与真值比对达到精度
// （位置 ≤ 0.1 px，直径和宽度 ≤ 0.1 px，角度 ≤ 0.05°，合成图无噪声）；轮廓匹配平移 ±50、转角 ±10° 的 100 张全找到、
// 别的品种全找不到、曝光 0.5 / 1.5 倍仍找到；跟随；卡尺候选边多于两条选最强一对；判定；发送；良品 200 全 OK、不良 200 全 NG
#include <HalconCpp.h>
#include <QElapsedTimer>
#include <QScopeGuard>
#include <QtTest>
#include <atomic>
#include <cmath>
#include <cstring>
#include <functional>
#include <random>
#include <thread>
#include <vector>

#include "../../06检测工具/tools/src/DistanceTool.h"
#include "../../06检测工具/tools/src/GrayRefine.h"
#include "../../06检测工具/tools/src/HalconSupport.h"
#include "../../06检测工具/tools/src/JudgeSendTools.h"
#include "../../06检测工具/tools/src/MeasureTools.h"
#include "../../06检测工具/tools/src/ShapeTool.h"
#include "../../06检测工具/tools/src/TimingPriority.h"
#include "gw/acq/ImageFile.h"
#include "gw/acq/Synth.h"
#include "gw/core/Executor.h"
#include "gw/core/FakePlc.h"
#include "gw/core/Follow.h"
#include "gw/core/ModelEdit.h"
#include "gw/core/PlcMap.h"
#include "gw/tools/Builtin.h"

using namespace gw;

namespace {

// 20261119 ZJH 一张合成图的帧
Frame frameOf(const SynthParams& params, SynthTruth* pTruth = nullptr) {
    Frame frame;
    frame.image = renderSynth(params, pTruth);
    frame.nCameraId = 1;
    return frame;
}

// 20261124 ZJH 一张图包成相机 1 的帧
Frame imageFrame(const Image& img) {
    Frame frame;
    frame.image = img;
    frame.nCameraId = 1;
    return frame;
}

// 20261119 ZJH 名义位置的 φ8 小件
SynthParams nominal(const QString& strPreset = QStringLiteral("φ8 小件")) {
    SynthParams params;
    params.part = *synthPreset(strPreset);
    return params;
}

// 20261119 ZJH 跑一个工具：给图、位姿、前面的工具结果
ToolResult runTool(ITool& tool, const ParamSet& params, const ShotImages& images, std::optional<Pose2D> pose = {},
                   const QList<ToolRun>& listEarlier = {}, Calib calib = {}, int nNgItems = 1) {
    const Deadline deadline(5000);
    // 20261125 ZJH nNgItems：拍照位设的“超限几项及以上判 NG”
    const ToolContext ctx{images, pose ? &*pose : nullptr, calib, 1, deadline, listEarlier, 100, 1, {}, nNgItems};
    return tool.run(ctx, params);
}

// 20261119 ZJH 按按钮
ToolResult act(ITool& tool, const QString& strKey, ParamSet& params, const ShotImages& images,
               std::optional<Pose2D> pose = {}, const QList<QList<ToolRun>>& listHistory = {},
               const QList<ToolRun>& listEarlier = {}, Calib calib = {}) {
    const Deadline deadline(5000);
    const ToolContext ctx{images, pose ? &*pose : nullptr, calib, 1, deadline, listEarlier, 100, 1};
    return tool.doAction(strKey, ctx, params, listHistory);
}

// 20261119 ZJH 在名义图上训练好的轮廓匹配参数（定位点 = 件中心）
ParamSet trainedShape(ShapeTool& shape, const QString& strPreset = QStringLiteral("φ8 小件")) {
    ParamSet params(JsonNode::object(), shape.params());
    const ShotImages images{frameOf(nominal(strPreset))};
    if (!act(shape, "fitbox", params, images).ok()) {
        qWarning() << "fitbox failed";
    }
    params.set("origin", JsonNode::object({{"x", JsonNode::number(450)}, {"y", JsonNode::number(290)}}));
    const ToolResult trained = act(shape, "train", params, images);
    if (!trained.ok()) {
        qWarning() << "train failed" << trained.strReason;
    }
    return params;
}

// 20261119 ZJH 角度差（度），归到 (−180, 180]
double angleDiff(double dA, double dB) {
    double d = std::fmod(dA - dB, 360.0);
    if (d > 180) {
        d -= 360;
    }
    if (d <= -180) {
        d += 360;
    }
    return d;
}

// 20261119 ZJH 取输出项
double item(const ToolResult& result, const QString& strKey) {
    for (const ItemValue& value : result.listItems) {
        if (value.strKey == strKey) {
            return value.dValue;
        }
    }
    return std::nan("");
}

// 20261120 ZJH 取一个输出项（看“缺省判不判”等）；没有返回空
const ItemValue* itemValueOf(const ToolResult& result, const char* pKey) {
    for (const ItemValue& value : result.listItems) {
        if (value.strKey == QLatin1String(pKey)) {
            return &value;
        }
    }
    return nullptr;
}

// 20261119 ZJH 画图用的一条亮带：中心、长、宽、角度（度，与位姿同一套：x 右、y 下时逆时针为正）、亮度
struct Bar {
    double dCx, dCy, dLen, dWid, dAngleDeg, dGray;
};

// 20261119 ZJH 在暗底上画几条亮带和亮点（4×4 超采样抗锯齿），返回一帧；dots 是 {x, y, 半径, 亮度}
Frame drawBars(const QList<Bar>& listBars, const QList<std::array<double, 4>>& listDots = {}, int nWidth = 900,
               int nHeight = 580) {
    constexpr int s_nSub = 4;  // 20261119 ZJH 每像素 4×4 个子采样点
    Frame frame;
    frame.nCameraId = 1;
    frame.image = Image::create(nWidth, nHeight, PixelFormat::Mono8, [&](int, uchar* p, qsizetype nStride) {
        for (int y = 0; y < nHeight; ++y) {
            for (int x = 0; x < nWidth; ++x) {
                double dSum = 0;
                for (int sy = 0; sy < s_nSub; ++sy) {
                    for (int sx = 0; sx < s_nSub; ++sx) {
                        const double dX = x - 0.5 + (sx + 0.5) / s_nSub;
                        const double dY = y - 0.5 + (sy + 0.5) / s_nSub;
                        double dV = 30;  // 20261119 ZJH 底色
                        for (const Bar& bar : listBars) {
                            const double dRad = bar.dAngleDeg * M_PI / 180.0;
                            // 20261119 ZJH 点换到亮带自己的坐标（poseToImage 的逆）
                            const double dDx = dX - bar.dCx, dDy = dY - bar.dCy;
                            const double dU = dDx * std::cos(dRad) - dDy * std::sin(dRad);
                            const double dW = dDx * std::sin(dRad) + dDy * std::cos(dRad);
                            if (std::abs(dU) <= bar.dLen / 2 && std::abs(dW) <= bar.dWid / 2) {
                                dV = bar.dGray;
                            }
                        }
                        for (const auto& dot : listDots) {
                            if (std::hypot(dX - dot[0], dY - dot[1]) <= dot[2]) {
                                dV = dot[3];
                            }
                        }
                        dSum += dV;
                    }
                }
                p[y * nStride + x] = static_cast<uchar>(std::lround(dSum / (s_nSub * s_nSub)));
            }
        }
    });
    return frame;
}

// 20261120 ZJH 给一帧加高斯噪声（固定种子，每次一样）
Frame withNoise(const Frame& frameIn, double dSigma, unsigned nSeed) {
    std::mt19937 rng(nSeed);
    std::normal_distribution<double> noise(0, dSigma);
    const Image& img = frameIn.image;
    Frame frame = frameIn;
    frame.image = Image::create(img.width(), img.height(), PixelFormat::Mono8, [&](int, uchar* p, qsizetype nStride) {
        for (int y = 0; y < img.height(); ++y) {
            const uchar* pRow = img.constScanLine(y);
            for (int x = 0; x < img.width(); ++x) {
                p[y * nStride + x] = static_cast<uchar>(std::clamp(std::lround(pRow[x] + noise(rng)), 0L, 255L));
            }
        }
    });
    return frame;
}

// 20261122 ZJH 在一块矩形里撒碎花纹：每 nStep 像素一个 nSize×nSize 的小块（亮度 nGray），只撒在暗底上
// （原来亮于 100 的地方不动）。直接改像素，比把几百个小块交给 drawBars 一个个判断快得多
Frame withSpeckles(const Frame& frameIn, int nX0, int nY0, int nX1, int nY1, int nStep, int nSize, int nGray) {
    const Image& img = frameIn.image;
    Frame frame = frameIn;
    frame.image = Image::create(img.width(), img.height(), PixelFormat::Mono8, [&](int, uchar* p, qsizetype nStride) {
        // 20261122 ZJH 先原样拷过来
        for (int y = 0; y < img.height(); ++y) {
            const uchar* pRow = img.constScanLine(y);
            for (int x = 0; x < img.width(); ++x) {
                p[y * nStride + x] = pRow[x];
            }
        }
        // 20261122 ZJH 再按格点撒小块
        for (int y = nY0; y + nSize <= nY1; y += nStep) {
            for (int x = nX0; x + nSize <= nX1; x += nStep) {
                for (int dy = 0; dy < nSize; ++dy) {
                    for (int dx = 0; dx < nSize; ++dx) {
                        uchar& v = p[(y + dy) * nStride + (x + dx)];
                        // 20261122 ZJH 只撒在暗底上
                        if (v < 100) {
                            v = static_cast<uchar>(nGray);
                        }
                    }
                }
            }
        }
    });
    return frame;
}

// 20261126 ZJH 一块能直接改像素的灰度图（找线干扰图用）：首地址、行跨度、宽、高
struct Canvas {
    uchar* p = nullptr;
    qsizetype nStride = 0;
    int nWidth = 0, nHeight = 0;
    // 20261126 ZJH 在图里才改；dV 夹到 0 ~ 255
    void set(int x, int y, double dV) const {
        if (x >= 0 && y >= 0 && x < nWidth && y < nHeight) {
            p[y * nStride + x] = static_cast<uchar>(std::clamp(std::lround(dV), 0L, 255L));
        }
    }
    double get(int x, int y) const { return x >= 0 && y >= 0 && x < nWidth && y < nHeight ? p[y * nStride + x] : 0; }
};

// 20261126 ZJH 把一帧拷出来再按像素改（加散斑、纹理、划痕、噪声）
Frame withPixels(const Frame& frameIn, const std::function<void(const Canvas&)>& fnEdit) {
    const Image& img = frameIn.image;
    Frame frame = frameIn;
    frame.image = Image::create(img.width(), img.height(), PixelFormat::Mono8, [&](int, uchar* p, qsizetype nStride) {
        for (int y = 0; y < img.height(); ++y) {
            std::memcpy(p + y * nStride, img.constScanLine(y), static_cast<size_t>(img.width()));
        }
        fnEdit(Canvas{p, nStride, img.width(), img.height()});
    });
    return frame;
}

// 20261126 ZJH 散斑：在一块矩形里随机撒 nCount 个 2 ~ 6 像素的小方块，每块比原来亮或暗 40 ~ 120 灰度（两边都撒）
void addSpeckles(const Canvas& canvas, std::mt19937& rng, const QRect& rect, int nCount) {
    std::uniform_int_distribution<int> distX(rect.left(), rect.right()), distY(rect.top(), rect.bottom());
    std::uniform_int_distribution<int> distSize(2, 6);
    std::uniform_real_distribution<double> distAmp(40, 120);
    std::bernoulli_distribution distBright(0.5);
    for (int n = 0; n < nCount; ++n) {
        const int nX0 = distX(rng), nY0 = distY(rng), nSize = distSize(rng);
        const double dDelta = distBright(rng) ? distAmp(rng) : -distAmp(rng);
        for (int y = nY0; y < nY0 + nSize; ++y) {
            for (int x = nX0; x < nX0 + nSize; ++x) {
                canvas.set(x, y, canvas.get(x, y) + dDelta);
            }
        }
    }
}

// 20261126 ZJH 磨砂纹理：矩形里加一层连成小团的随机起伏（白噪声做两遍 3×3 均值，再放大到标准差 dSigma）
void addTexture(const Canvas& canvas, std::mt19937& rng, const QRect& rect, double dSigma) {
    const int nW = rect.width(), nH = rect.height();
    std::vector<double> vecField(static_cast<size_t>(nW) * nH), vecBlur(vecField.size());
    std::normal_distribution<double> noise(0, 1);
    for (double& dV : vecField) {
        dV = noise(rng);
    }
    // 20261126 ZJH 两遍 3×3 均值（边上按能取到的算）
    for (int nPass = 0; nPass < 2; ++nPass) {
        for (int y = 0; y < nH; ++y) {
            for (int x = 0; x < nW; ++x) {
                double dSum = 0;
                int nCount = 0;
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (x + dx >= 0 && y + dy >= 0 && x + dx < nW && y + dy < nH) {
                            dSum += vecField[static_cast<size_t>(y + dy) * nW + x + dx];
                            ++nCount;
                        }
                    }
                }
                vecBlur[static_cast<size_t>(y) * nW + x] = dSum / nCount;
            }
        }
        vecField.swap(vecBlur);
    }
    // 20261126 ZJH 均值滤过以后幅度变小了：按实际标准差放大到 dSigma
    double dSumSq = 0;
    for (const double dV : vecField) {
        dSumSq += dV * dV;
    }
    const double dScale = dSigma / std::sqrt(dSumSq / vecField.size());
    for (int y = 0; y < nH; ++y) {
        for (int x = 0; x < nW; ++x) {
            canvas.set(
                rect.left() + x, rect.top() + y,
                canvas.get(rect.left() + x, rect.top() + y) + dScale * vecField[static_cast<size_t>(y) * nW + x]);
        }
    }
}

// 20261126 ZJH 划痕 / 反光带：从 pt1 到 pt2 画一条宽 dWidth、亮度 dGray 的线（边上半个像素渐变）
void addScratch(const Canvas& canvas, const QPointF& pt1, const QPointF& pt2, double dWidth, double dGray) {
    const double dPad = dWidth / 2 + 1;
    const QPointF ptAxis = pt2 - pt1;
    const double dLenSq = std::max(1e-9, QPointF::dotProduct(ptAxis, ptAxis));
    for (int y = static_cast<int>(std::floor(std::min(pt1.y(), pt2.y()) - dPad));
         y <= static_cast<int>(std::ceil(std::max(pt1.y(), pt2.y()) + dPad)); ++y) {
        for (int x = static_cast<int>(std::floor(std::min(pt1.x(), pt2.x()) - dPad));
             x <= static_cast<int>(std::ceil(std::max(pt1.x(), pt2.x()) + dPad)); ++x) {
            // 20261126 ZJH 像素中心到线段的距离
            const QPointF ptRel = QPointF(x, y) - pt1;
            const double dT = std::clamp(QPointF::dotProduct(ptRel, ptAxis) / dLenSq, 0.0, 1.0);
            const QPointF ptOff = ptRel - ptAxis * dT;
            const double dCover = std::clamp(dWidth / 2 + 0.5 - std::hypot(ptOff.x(), ptOff.y()), 0.0, 1.0);
            if (dCover > 0) {
                canvas.set(x, y, canvas.get(x, y) + (dGray - canvas.get(x, y)) * dCover);
            }
        }
    }
}

// 20261126 ZJH 矩形里加高斯噪声
void addNoise(const Canvas& canvas, std::mt19937& rng, const QRect& rect, double dSigma) {
    std::normal_distribution<double> noise(0, dSigma);
    for (int y = rect.top(); y <= rect.bottom(); ++y) {
        for (int x = rect.left(); x <= rect.right(); ++x) {
            canvas.set(x, y, canvas.get(x, y) + noise(rng));
        }
    }
}

// 20261130 ZJH 麻点底上的半圈圆弧件（照现场那张图做的）：整张图底色 110、加一层标准差 dTexture 的磨砂纹理；
// 圆心 (dCx, dCy)、半径 dRIn ~ dROut 的圆环只留下半圈（y 比圆心低 20 像素以下），里面亮度 150、只带一点噪声。
// 圆弧的边按到圆心的距离做 1 像素宽的过渡（亚像素位置是准的）
Frame texturedArc(double dCx, double dCy, double dRIn, double dROut, double dTexture, unsigned nSeed) {
    return withPixels(drawBars({}), [&](const Canvas& canvas) {
        std::mt19937 rng(nSeed);
        const QRect rectAll(0, 0, canvas.nWidth, canvas.nHeight);
        for (int y = 0; y < canvas.nHeight; ++y) {
            for (int x = 0; x < canvas.nWidth; ++x) {
                canvas.set(x, y, 110);
            }
        }
        addTexture(canvas, rng, rectAll, dTexture);
        std::normal_distribution<double> noise(0, 3);
        for (int y = 0; y < canvas.nHeight; ++y) {
            for (int x = 0; x < canvas.nWidth; ++x) {
                const double dR = std::hypot(x - dCx, y - dCy);
                // 20261130 ZJH 在圆环里占几成：内外边各 1 像素过渡，上半圈不要
                const double dAlpha = std::clamp(dR - dRIn + 0.5, 0.0, 1.0) * std::clamp(dROut - dR + 0.5, 0.0, 1.0) *
                                      std::clamp(y - (dCy + 20) + 0.5, 0.0, 1.0);
                if (dAlpha > 0) {
                    canvas.set(x, y, (1 - dAlpha) * canvas.get(x, y) + dAlpha * (150 + noise(rng)));
                }
            }
        }
    });
}

// 20261119 ZJH 训练参数：框（中心 + 宽高）、定位点 = 框中心、角度范围、最低分数
ParamSet boxParams(const ShapeTool& tool, double dX, double dY, double dW, double dH, double dAngleRange,
                   double dMinScore = 0.6) {
    return ParamSet(
        JsonNode::object({{"box", JsonNode::object({{"x", JsonNode::number(dX)},
                                                    {"y", JsonNode::number(dY)},
                                                    {"w", JsonNode::number(dW)},
                                                    {"h", JsonNode::number(dH)}})},
                          {"origin", JsonNode::object({{"x", JsonNode::number(dX)}, {"y", JsonNode::number(dY)}})},
                          {"angleRange", JsonNode::number(dAngleRange)},
                          {"minScore", JsonNode::number(dMinScore)}}),
        tool.params());
}

// 20261120 ZJH 读参数里的点 {x, y}
QPointF pointOfTest(const ParamSet& params, const char* pKey) {
    const JsonNode* pNode = params.value(QLatin1String(pKey));
    return pNode && pNode->find("x") ? QPointF(pNode->find("x")->toNumber(), pNode->find("y")->toNumber()) : QPointF();
}

// 20261120 ZJH 读参数里的训练框
struct RectParamTest {
    double dX = 0, dY = 0, dW = 0, dH = 0;
};
RectParamTest boxOfTest(const ParamSet& params) {
    const JsonNode* pNode = params.value("box");
    return {pNode->find("x")->toNumber(), pNode->find("y")->toNumber(), pNode->find("w")->toNumber(),
            pNode->find("h")->toNumber()};
}

// 20261119 ZJH 一串随机件（无噪声）
SynthSeries series(double dShift, double dAngle, const QString& strPreset = QStringLiteral("φ8 小件")) {
    SynthSeries s;
    s.part = *synthPreset(strPreset);
    s.dShiftX = dShift;
    s.dShiftY = dShift;
    s.dAngleRange = dAngle;
    s.nSeed = 7;
    return s;
}

}  // namespace

// 20261119 ZJH HALCON 工具测试类
class TstHalconTools : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void initTestCase() {
        if (!toolsHaveHalcon()) {
            QSKIP("本机没有 HALCON");
        }
    }

    // 20261119 ZJH 轮廓匹配：平移 ±50、转角 ±10° 的 100 张全找到，位姿误差在精度内
    void shapeFind100() {
        ShapeTool shape;
        const ParamSet params = trainedShape(shape);
        QVERIFY(params.boolean("trained"));
        QVERIFY(!params.models().value("shm").isEmpty());
        double dMaxPos = 0, dMaxAngle = 0;
        for (quint64 i = 1; i <= 100; ++i) {
            SynthTruth truth;
            // 20261119 ZJH 只变位置和转角，件的几何不变（良品的边宽、孔径随机偏差会让模板整体拟合偏 0.1 像素，那不是定位误差）
            SynthSeries s = series(50, 10);
            s.dGoodSpread = 0;
            const ShotImages images{frameOf(synthSeriesParams(s, i), &truth)};
            const ToolResult result = runTool(shape, params, images);
            QVERIFY2(result.ok(), qPrintable(QStringLiteral("第 %1 张：%2").arg(i).arg(result.strReason)));
            dMaxPos = std::max(dMaxPos, std::hypot(result.pose->dX - truth.dCenterX, result.pose->dY - truth.dCenterY));
            dMaxAngle = std::max(dMaxAngle, std::abs(angleDiff(result.pose->dAngleDeg, truth.dAngleDeg)));
        }
        qInfo() << "轮廓匹配最大误差：位置" << dMaxPos << "px，角度" << dMaxAngle << "°";
        QVERIFY2(dMaxPos <= 0.1, qPrintable(QString::number(dMaxPos)));
        QVERIFY2(dMaxAngle <= 0.05, qPrintable(QString::number(dMaxAngle)));
    }

    // 20261119 ZJH 灰度精修：训练时存灰度模板；关掉精修也能找到；灰度模板坏了照常用轮廓的结果；模板文件读写往返一致
    void shapeGrayRefine() {
        ShapeTool shape;
        ParamSet params = trainedShape(shape);
        QVERIFY(!params.models().value("grf").isEmpty());
        GrayTemplate tpl;
        QVERIFY(GrayTemplate::deserialize(params.models().value("grf"), tpl));
        QVERIFY(tpl.vecU.size() >= 20);
        QVERIFY(!tpl.vecBoxU.empty());
        // 20261119 ZJH 往返一致；截短、改坏开头都读不出来
        GrayTemplate tplBack;
        QVERIFY(GrayTemplate::deserialize(tpl.serialize(), tplBack));
        QCOMPARE(tplBack.vecU, tpl.vecU);
        QCOMPARE(tplBack.vecBoxT, tpl.vecBoxT);
        QVERIFY(!GrayTemplate::deserialize(tpl.serialize().left(40), tplBack));
        QByteArray baBad = tpl.serialize();
        baBad[0] = 'X';
        QVERIFY(!GrayTemplate::deserialize(baBad, tplBack));
        SynthSeries series10 = series(20, 5);
        series10.dGoodSpread = 0;
        SynthTruth truth;
        const ShotImages images{frameOf(synthSeriesParams(series10, 3), &truth)};
        const ToolResult refined = runTool(shape, params, images);
        QVERIFY2(refined.ok(), qPrintable(refined.strReason));
        QVERIFY(std::hypot(refined.pose->dX - truth.dCenterX, refined.pose->dY - truth.dCenterY) <= 0.05);
        // 20261119 ZJH 关掉精修：照样找到，精度仍在规格内
        ParamSet paramsOff = params;
        paramsOff.set("refine", JsonNode::boolean(false));
        const ToolResult raw = runTool(shape, paramsOff, images);
        QVERIFY(raw.ok());
        QVERIFY(std::hypot(raw.pose->dX - truth.dCenterX, raw.pose->dY - truth.dCenterY) <= 0.1);
        // 20261120 ZJH 灰度模板文件坏了：数据可能有错，明确报要重新训练（不悄悄跳过认错检查）
        ParamSet paramsBad = params;
        paramsBad.setModel("grf", QByteArray("garbage"));
        const ToolResult broken = runTool(shape, paramsBad, images);
        QCOMPARE(broken.nStatus, tool_status::s_nNotTrained);
        QVERIFY2(broken.strReason.contains(QStringLiteral("灰度模板文件坏了")), qPrintable(broken.strReason));
        // 20261120 ZJH 旧方案（没有灰度模板文件）：照常只按轮廓
        ParamSet paramsOld = params;
        paramsOld.setModel("grf", QByteArray());
        QVERIFY(runTool(shape, paramsOld, images).ok());
        // 20261119 ZJH 精修从差 3 像素的地方出发：判发散，不给错的结果
        const RefineResult refinedFar =
            refineGrayPose(images.first().image, tpl, Pose2D{raw.pose->dX + 3, raw.pose->dY, 0});
        QVERIFY(!refinedFar.bOk);
    }

    // 20261119 ZJH 细长标记旁边有一条长直边（现场 1mark 的情形）：轮廓分数几乎一样，按整框灰度认出真的那个
    void shapeThinMarkNearLongEdge() {
        // 20261119 ZJH 标记：短亮线 + 旁边一个淡淡的小点；干扰：一条很长的亮线
        const QList<Bar> listBars{{300, 200, 60, 6, 0, 220}, {450, 420, 700, 6, 0, 220}};
        const QList<std::array<double, 4>> listDots{{300, 212, 2.5, 60}};
        const Frame frameTrain = drawBars(listBars, listDots);
        ShapeTool shape;
        ParamSet params = boxParams(shape, 300, 204, 80, 30, 10, 0.5);
        const Deadline deadline(10000);
        const ToolContext ctx{{frameTrain}, nullptr, {}, 1, deadline, {}, 100, 1};
        const ToolResult trained = shape.doAction("train", ctx, params, {});
        QVERIFY2(trained.ok(), qPrintable(trained.strReason));
        // 20261119 ZJH 提醒有干扰。20261120 ZJH 自动调参时说的是自动定了灰度门槛（长线上的几段靠灰度才分得开）
        QVERIFY2(trained.strReason.contains(QStringLiteral("靠灰度才分得开")), qPrintable(trained.strReason));
        QVERIFY2(params.number("minCorrAuto") > 0.85, qPrintable(QString::number(params.number("minCorrAuto"))));
        // 20261119 ZJH 整体挪一下再找：要找到标记，不是长线上的某一段
        QList<Bar> listMoved = listBars;
        for (Bar& bar : listMoved) {
            bar.dCx += 7.3;
            bar.dCy += 4.6;
        }
        const ToolResult found = runTool(shape, params, {drawBars(listMoved, {{307.3, 216.6, 2.5, 60}})});
        QVERIFY2(found.ok(), qPrintable(found.strReason));
        QVERIFY2(std::hypot(found.pose->dX - 307.3, found.pose->dY - 208.6) <= 0.2,
                 qPrintable(QStringLiteral("(%1, %2)").arg(found.pose->dX).arg(found.pose->dY)));
    }

    // 20261120 ZJH 训练帮手：按参数在一张图上训练，失败时把原因打出来
    static ToolResult trainOn(ShapeTool& shape, ParamSet& params, const Frame& frame) {
        const Deadline deadline(20000);
        const ToolContext ctx{{frame}, nullptr, {}, 1, deadline, {}, 100, 1};
        return shape.doAction("train", ctx, params, {});
    }

    // 20261120 ZJH 画笔掩模：框里有块会变的东西，涂掉它再训练，那块变了照样高分找到；改掩模要重新训练
    void shapeMask() {
        // 20261120 ZJH 件：一条亮带；框里另有一个亮块（生产时会变）
        const Frame frameTrain = drawBars({{450, 290, 160, 24, 0, 220}, {450, 330, 30, 30, 0, 200}});
        // 20261120 ZJH 亮块没了、件挪了（画图是 4×4 超采样，边落在 1/4 像素上，挪的量取 1/4 的倍数）
        const Frame frameChanged = drawBars({{456.5, 293.75, 160, 24, 0, 220}});
        ShapeTool shape;
        ParamSet plain = boxParams(shape, 450, 305, 200, 80, 10, 0.5);
        plain.set("minCorr", JsonNode::number(0));
        QVERIFY(trainOn(shape, plain, frameTrain).ok());
        const ToolResult resultPlain = runTool(shape, plain, {frameChanged});
        ParamSet masked = boxParams(shape, 450, 305, 200, 80, 10, 0.5);
        masked.set("mask", JsonNode::array({JsonNode::object({{"x", JsonNode::number(450)},
                                                              {"y", JsonNode::number(330)},
                                                              {"r", JsonNode::number(28)},
                                                              {"e", JsonNode::boolean(false)}})}));
        ShapeTool shapeMasked;
        const ToolResult trained = trainOn(shapeMasked, masked, frameTrain);
        QVERIFY2(trained.ok(), qPrintable(trained.strReason));
        const ToolResult resultMasked = runTool(shapeMasked, masked, {frameChanged});
        QVERIFY2(resultMasked.ok(), qPrintable(resultMasked.strReason));
        QVERIFY2(std::hypot(resultMasked.pose->dX - 456.5, resultMasked.pose->dY - 308.75) < 0.05,
                 qPrintable(QStringLiteral("(%1, %2) %3°")
                                .arg(resultMasked.pose->dX)
                                .arg(resultMasked.pose->dY)
                                .arg(resultMasked.pose->dAngleDeg)));
        // 20261120 ZJH 涂掉会变的那块，分数比不涂高
        const double dPlain = resultPlain.ok() ? resultPlain.listItems.value(0).dValue : 0;
        QVERIFY2(resultMasked.listItems.value(0).dValue > dPlain + 0.05,
                 qPrintable(QStringLiteral("%1 vs %2").arg(resultMasked.listItems.value(0).dValue).arg(dPlain)));
        // 20261120 ZJH 擦回去一笔：掩模变了，要重新训练
        ParamSet changed = masked;
        changed.set("mask", JsonNode::array({JsonNode::object({{"x", JsonNode::number(450)},
                                                               {"y", JsonNode::number(330)},
                                                               {"r", JsonNode::number(28)},
                                                               {"e", JsonNode::boolean(false)}}),
                                             JsonNode::object({{"x", JsonNode::number(450)},
                                                               {"y", JsonNode::number(330)},
                                                               {"r", JsonNode::number(10)},
                                                               {"e", JsonNode::boolean(true)}})}));
        const ToolResult stale = runTool(shapeMasked, changed, {frameChanged});
        QCOMPARE(stale.nStatus, tool_status::s_nNotTrained);
        QVERIFY2(stale.strReason.contains(QStringLiteral("画笔掩模")), qPrintable(stale.strReason));
        // 20261120 ZJH 整个框都涂掉：训练明确报错
        ParamSet all = boxParams(shape, 450, 305, 200, 80, 10, 0.5);
        all.set("mask", JsonNode::array({JsonNode::object({{"x", JsonNode::number(450)},
                                                           {"y", JsonNode::number(305)},
                                                           {"r", JsonNode::number(300)},
                                                           {"e", JsonNode::boolean(false)}})}));
        const ToolResult allMasked = trainOn(shape, all, frameTrain);
        QVERIFY(!allMasked.ok());
        QVERIFY2(allMasked.strReason.contains(QStringLiteral("涂掉")), qPrintable(allMasked.strReason));
    }

    // 20261120 ZJH 训练指纹：改了训练用的参数要重新训练；改找的时候用的参数（最低分数、贪婪度、亚像素）不用
    void shapeTrainSignature() {
        ShapeTool shape;
        ParamSet params = trainedShape(shape);
        const ShotImages images{frameOf(nominal())};
        QVERIFY(runTool(shape, params, images).ok());
        for (const auto& [strKey, node, strLabel] :
             {std::tuple{"polarity", JsonNode::string("ignore_local_polarity"), QStringLiteral("黑白会反吗")},
              std::tuple{"angleRange", JsonNode::number(30), QStringLiteral("角度范围")},
              std::tuple{"numLevels", JsonNode::number(3), QStringLiteral("金字塔层数")},
              std::tuple{"method", JsonNode::string("ncc"), QStringLiteral("靠什么认")}}) {
            ParamSet changed = params;
            changed.set(QLatin1String(strKey), node);
            const ToolResult stale = runTool(shape, changed, images);
            QCOMPARE(stale.nStatus, tool_status::s_nNotTrained);
            QVERIFY2(stale.strReason.contains(strLabel), qPrintable(stale.strReason));
        }
        ParamSet runtime = params;
        runtime.set("minScore", JsonNode::number(0.7));
        runtime.set("greediness", JsonNode::number(0.9));
        runtime.set("subpixel", JsonNode::string("interpolation"));
        runtime.set("minContrast", JsonNode::number(8));
        QVERIFY(runTool(shape, runtime, images).ok());
    }

    // 20261120 ZJH 极性：件亮暗全反了，“和训练图一样”找不到，“允许整体反”找得到且位置准
    void shapePolarity() {
        const Frame frameTrain = drawBars({{450, 290, 160, 24, 0, 220}, {500, 290, 16, 16, 0, 60}});
        // 20261120 ZJH 亮底暗带（亮暗全反），挪一点
        const Frame frameInverted =
            drawBars({{450, 290, 900, 580, 0, 230}, {452.6, 291.3, 160, 24, 0, 40}, {502.6, 291.3, 16, 16, 0, 200}});
        ShapeTool shape;
        ParamSet same = boxParams(shape, 450, 290, 200, 60, 10, 0.6);
        QVERIFY(trainOn(shape, same, frameTrain).ok());
        QVERIFY(!runTool(shape, same, {frameInverted}).ok());
        ShapeTool shapeAny;
        ParamSet any = boxParams(shapeAny, 450, 290, 200, 60, 10, 0.6);
        any.set("polarity", JsonNode::string("ignore_global_polarity"));
        const ToolResult trained = trainOn(shapeAny, any, frameTrain);
        QVERIFY2(trained.ok(), qPrintable(trained.strReason));
        const ToolResult found = runTool(shapeAny, any, {frameInverted});
        QVERIFY2(found.ok(), qPrintable(found.strReason));
        QVERIFY(std::hypot(found.pose->dX - 452.6, found.pose->dY - 291.3) < 0.15);
    }

    // 20261120 ZJH 缩放：件长了 8%，同比缩放找到，定位点（放在带子一头）跟着缩放落在真的那一头
    void shapeScale() {
        // 20261120 ZJH 整件按同一个倍数缩放（带子和上面的暗块一起）
        const auto bar = [](double dLen) {
            const double dK = dLen / 160;
            return drawBars({{450, 290, dLen, 24 * dK, 0, 220}, {450 + dLen / 4, 290, 12 * dK, 12 * dK, 0, 60}});
        };
        ShapeTool shape;
        ParamSet params = boxParams(shape, 450, 290, 220, 60, 10, 0.6);
        params.set("origin", JsonNode::object({{"x", JsonNode::number(530)}, {"y", JsonNode::number(290)}}));
        params.set("scaleMode", JsonNode::string("iso"));
        const ToolResult trained = trainOn(shape, params, bar(160));
        QVERIFY2(trained.ok(), qPrintable(trained.strReason));
        const ToolResult found = runTool(shape, params, {bar(160 * 1.08)});
        QVERIFY2(found.ok(), qPrintable(found.strReason));
        // 20261120 ZJH 一头在 450 + 80×1.08
        QVERIFY2(std::abs(found.pose->dX - (450 + 80 * 1.08)) < 0.3, qPrintable(QString::number(found.pose->dX)));
        // 20261120 ZJH 灰度匹配不能缩放：训练时说清楚
        ShapeTool shapeNcc;
        ParamSet ncc = params;
        ncc.set("method", JsonNode::string("ncc"));
        const ToolResult refused = trainOn(shapeNcc, ncc, bar(160));
        QVERIFY(!refused.ok());
        QVERIFY2(refused.strReason.contains(QStringLiteral("不能缩放")), qPrintable(refused.strReason));
    }

    // 20261120 ZJH 灰度匹配：挪了、转了照样找到，精度在规格内；画的是找到的框；不支持“允许局部反”
    void shapeNccMethod() {
        const auto scene = [](double dDx, double dDy, double dAngle) {
            const double dRad = dAngle * M_PI / 180.0;
            // 20261120 ZJH 一条带子加一头的暗块，整体绕 (450, 290) 转再平移
            const double dBx = 450 + dDx, dBy = 290 + dDy;
            const double dKx = dBx + 50 * std::cos(dRad), dKy = dBy - 50 * std::sin(dRad);
            return drawBars({{dBx, dBy, 160, 24, dAngle, 220}, {dKx, dKy, 16, 16, dAngle, 60}});
        };
        ShapeTool shape;
        ParamSet params = boxParams(shape, 450, 290, 200, 60, 10, 0.6);
        params.set("method", JsonNode::string("ncc"));
        const ToolResult trained = trainOn(shape, params, scene(0, 0, 0));
        QVERIFY2(trained.ok(), qPrintable(trained.strReason));
        QVERIFY(params.models().value("shm").isEmpty());
        QVERIFY(!params.models().value("ncm").isEmpty());
        const ToolResult found = runTool(shape, params, {scene(6.3, -4.2, 3)});
        QVERIFY2(found.ok(), qPrintable(found.strReason));
        QVERIFY2(std::hypot(found.pose->dX - 456.3, found.pose->dY - 285.8) < 0.1,
                 qPrintable(QStringLiteral("(%1, %2)").arg(found.pose->dX).arg(found.pose->dY)));
        QVERIFY(std::abs(found.pose->dAngleDeg - 3) < 0.05);
        QVERIFY(found.listGraphics.size() >= 2);  // 20261120 ZJH 找到的框 + 定位点十字
        QCOMPARE(found.listGraphics.first().listPoints.size(), 5);
        ParamSet local = params;
        local.set("polarity", JsonNode::string("ignore_local_polarity"));
        const ToolResult refused = trainOn(shape, local, scene(0, 0, 0));
        QVERIFY(!refused.ok());
        QVERIFY2(refused.strReason.contains(QStringLiteral("局部会反")), qPrintable(refused.strReason));
    }

    // 20261120 ZJH 角度中心：件平常斜 45° 放，中心 0、范围 ±5 找不到；中心 45 找得到；手填层数、对比度也能训练
    void shapeAngleCenterAndManual() {
        const auto scene = [](double dAngle) {
            const double dRad = dAngle * M_PI / 180.0;
            return drawBars({{450, 290, 160, 24, dAngle, 220},
                             {450 + 50 * std::cos(dRad), 290 - 50 * std::sin(dRad), 16, 16, dAngle, 60}});
        };
        ShapeTool shape;
        ParamSet params = boxParams(shape, 450, 290, 200, 60, 5, 0.6);
        QVERIFY(trainOn(shape, params, scene(0)).ok());
        QVERIFY(!runTool(shape, params, {scene(45)}).ok());
        ShapeTool shape45;
        ParamSet tilted = boxParams(shape45, 450, 290, 200, 60, 5, 0.6);
        tilted.set("angleCenter", JsonNode::number(45));
        tilted.set("autoTune", JsonNode::boolean(false));  // 20261120 ZJH 手填层数、对比度要去掉自动调参
        tilted.set("numLevels", JsonNode::number(3));
        tilted.set("contrastHigh", JsonNode::number(40));
        tilted.set("contrastLow", JsonNode::number(20));
        const ToolResult trained = trainOn(shape45, tilted, scene(0));
        QVERIFY2(trained.ok(), qPrintable(trained.strReason));
        const ToolResult found = runTool(shape45, tilted, {scene(47)});
        QVERIFY2(found.ok(), qPrintable(found.strReason));
        QVERIFY2(std::abs(found.pose->dAngleDeg - 47) < 0.05, qPrintable(QString::number(found.pose->dAngleDeg)));
    }

    // 20261120 ZJH 形变匹配：件弯成浅 V（两半各斜 4°），允许形变时分数明显更高、位置仍在件上；
    // 改「允许形变」不用重新训练；灰度匹配设了形变明确报错
    void shapeDeformation() {
        // 20261120 ZJH 一条带子：两半以 (450, 290) 为折点各转 ±dBend 度，右半上带一个暗块
        const auto bar = [](double dBend) {
            const double dRad = dBend * M_PI / 180.0;
            const double dCx = 50 * std::cos(dRad), dCy = 50 * std::sin(dRad);
            return drawBars({{450 - dCx, 290 + dCy, 100, 20, dBend, 220},
                             {450 + dCx, 290 + dCy, 100, 20, -dBend, 220},
                             {450 + dCx, 290 + dCy, 14, 14, -dBend, 60}});
        };
        ShapeTool shape;
        ParamSet params = boxParams(shape, 450, 290, 240, 60, 10, 0.5);
        params.set("minCorr", JsonNode::number(0));  // 20261120 ZJH 弯了的件灰度本来就不太像，这里只比轮廓分数
        QVERIFY(trainOn(shape, params, bar(0)).ok());
        const Frame frameBent = bar(4);
        const ToolResult plain = runTool(shape, params, {frameBent});
        ParamSet deform = params;
        deform.set("deformPct", JsonNode::number(3.4));  // 20261120 ZJH 框长边 240 的 3.4% ≈ 8 像素
        const ToolResult bent = runTool(shape, deform, {frameBent});
        QVERIFY2(bent.ok(), qPrintable(bent.strReason));  // 20261120 ZJH 没要求重新训练
        const double dPlain = plain.ok() ? plain.listItems.value(0).dValue : 0;
        const double dBent = bent.listItems.value(0).dValue;
        qInfo() << "形变匹配分数：不允许" << dPlain << "允许 8 像素" << dBent;
        QVERIFY2(dBent > dPlain + 0.1, qPrintable(QStringLiteral("%1 vs %2").arg(dBent).arg(dPlain)));
        QVERIFY2(std::hypot(bent.pose->dX - 450, bent.pose->dY - 293.5) < 3,
                 qPrintable(QStringLiteral("(%1, %2)").arg(bent.pose->dX).arg(bent.pose->dY)));
        // 20261120 ZJH 形变把关（勾着自动调参）：形变放到 10%（24 像素）训练，训练图上找自己仍然不偏
        // （偏了软件训练时会自动降，降到多少记在 deformAutoPx）
        ShapeTool shapeBig;
        ParamSet big = boxParams(shapeBig, 450, 290, 240, 60, 10, 0.5);
        big.set("deformPct", JsonNode::number(10));
        const ToolResult bigTrained = trainOn(shapeBig, big, bar(0));
        QVERIFY2(bigTrained.ok(), qPrintable(bigTrained.strReason));
        const ToolResult bigSelf = runTool(shapeBig, big, {bar(0)});
        QVERIFY2(bigSelf.ok(), qPrintable(bigSelf.strReason));
        QVERIFY2(
            std::hypot(bigSelf.pose->dX - 450, bigSelf.pose->dY - 290) < 1.0 && std::abs(bigSelf.pose->dAngleDeg) < 0.2,
            qPrintable(QStringLiteral("(%1, %2) %3°")
                           .arg(bigSelf.pose->dX)
                           .arg(bigSelf.pose->dY)
                           .arg(bigSelf.pose->dAngleDeg)));
        QVERIFY(big.number("deformAutoPx", -2) >= -1 && big.number("deformAutoPx", -2) <= 24);
        // 20261120 ZJH 灰度匹配设了形变：明确报
        ShapeTool shapeNcc;
        ParamSet ncc = boxParams(shapeNcc, 450, 290, 240, 60, 10, 0.5);
        ncc.set("method", JsonNode::string("ncc"));
        QVERIFY(trainOn(shapeNcc, ncc, bar(0)).ok());
        ncc.set("deformPct", JsonNode::number(2));
        const ToolResult refused = runTool(shapeNcc, ncc, {bar(0)});
        QVERIFY(!refused.ok());
        QVERIFY2(refused.strReason.contains(QStringLiteral("不能形变")), qPrintable(refused.strReason));
    }

    // 20261120 ZJH 评审 1：训练后挪定位点（不用重训）：报的是新定位点，灰度相似度、精修不受影响
    void shapeOriginMovedAfterTraining() {
        const auto scene = [](double dDx, double dDy) {
            return drawBars({{450 + dDx, 290 + dDy, 160, 24, 0, 220}, {500 + dDx, 290 + dDy, 16, 16, 0, 60}});
        };
        ShapeTool shape;
        ParamSet params = boxParams(shape, 450, 290, 200, 60, 10, 0.6);
        QVERIFY(trainOn(shape, params, scene(0, 0)).ok());
        // 20261120 ZJH 定位点挪到带子右头外 10 像素
        params.set("origin", JsonNode::object({{"x", JsonNode::number(540)}, {"y", JsonNode::number(290)}}));
        const ToolResult found = runTool(shape, params, {scene(6.5, 3.75)});
        QVERIFY2(found.ok(), qPrintable(found.strReason));
        QVERIFY2(std::hypot(found.pose->dX - 546.5, found.pose->dY - 293.75) < 0.05,
                 qPrintable(QStringLiteral("(%1, %2)").arg(found.pose->dX).arg(found.pose->dY)));
    }

    // 20261120 ZJH 评审 2：图里两个一样的件，框住右边那个训练：参考点落在右边那个上，不落到分数高的左边那个
    void shapeTrainPicksBoxedPart() {
        // 20261120 ZJH 左边那个对比度更高（分数会更高），右边那个是框住的
        const Frame frame = drawBars({{250, 290, 160, 24, 0, 250},
                                      {300, 290, 16, 16, 0, 20},
                                      {650, 290, 160, 24, 0, 200},
                                      {700, 290, 16, 16, 0, 60}});
        ShapeTool shape;
        ParamSet params = boxParams(shape, 650, 290, 200, 60, 10, 0.5);
        params.set("minCorr", JsonNode::number(0));
        QVERIFY(trainOn(shape, params, frame).ok());
        QVERIFY2(std::abs(pointOfTest(params, "ref").x() - 650) < 5,
                 qPrintable(QString::number(pointOfTest(params, "ref").x())));
        // 20261120 ZJH 搜索范围限在右边：报的是右边那个的定位点（框中心）
        params.set("search", JsonNode::object({{"x", JsonNode::number(650)},
                                               {"y", JsonNode::number(290)},
                                               {"w", JsonNode::number(300)},
                                               {"h", JsonNode::number(200)}}));
        const ToolResult found = runTool(shape, params, {frame});
        QVERIFY2(found.ok(), qPrintable(found.strReason));
        QVERIFY(std::hypot(found.pose->dX - 650, found.pose->dY - 290) < 0.1);
    }

    // 20261122 ZJH 第二个轮廓匹配的搜索范围跟随第一个：件整体挪了，范围跟着挪，照样找到；不跟随（图像坐标）的同一个
    // 范围里件已经不在了，报没找到；跟随却拿不到定位位姿时明确报定位没找到，不当图像坐标乱找
    void shapeSearchFollowsLocator() {
        // 20261122 ZJH 左边一个 A（长带 + 小方块，第一个工具找它），右边一个 L 形的 B（第二个工具找它）
        const auto scene = [](double dDx, double dDy) {
            return drawBars({{300 + dDx, 290 + dDy, 160, 24, 0, 220},
                             {350 + dDx, 290 + dDy, 16, 16, 0, 60},
                             {600 + dDx, 290 + dDy, 100, 20, 0, 220},
                             {640 + dDx, 320 + dDy, 20, 60, 0, 220}});
        };
        ShapeTool locA;
        ParamSet paramsA = boxParams(locA, 300, 290, 200, 60, 10, 0.6);
        QVERIFY(trainOn(locA, paramsA, scene(0, 0)).ok());
        ShapeTool toolB;
        ParamSet paramsB = boxParams(toolB, 610, 305, 140, 100, 10, 0.6);
        paramsB.set("search", JsonNode::object({{"x", JsonNode::number(610)},
                                                {"y", JsonNode::number(305)},
                                                {"w", JsonNode::number(200)},
                                                {"h", JsonNode::number(160)}}));
        QVERIFY(trainOn(toolB, paramsB, scene(0, 0)).ok());
        const ToolResult poseAtTrain = runTool(locA, paramsA, {scene(0, 0)});
        QVERIFY(poseAtTrain.ok() && poseAtTrain.pose);
        // 20261122 ZJH 搜索范围换到 A 的坐标系（界面上重挂跟随时就是这么换的）
        ParamSet follow = paramsB;
        follow.set("frame", JsonNode::string("tool:5"));
        const PlacedPoint ptLocal = fromImage(poseAtTrain.pose, 610, 305, 0);
        follow.set("search", JsonNode::object({{"x", JsonNode::number(ptLocal.dX)},
                                               {"y", JsonNode::number(ptLocal.dY)},
                                               {"w", JsonNode::number(200)},
                                               {"h", JsonNode::number(160)},
                                               {"a", JsonNode::number(ptLocal.dAngleDeg)}}));
        // 20261122 ZJH 钉图上跟随和不跟随找到的是同一个
        const ToolResult same = runTool(toolB, follow, {scene(0, 0)}, poseAtTrain.pose);
        QVERIFY2(same.ok(), qPrintable(same.strReason));
        QVERIFY(std::hypot(same.pose->dX - 610, same.pose->dY - 305) < 0.1);
        // 20261122 ZJH 整体挪了 200、60（挪的量取 1/4 的倍数，见 shapeMask）
        const Frame frameMoved = scene(200, 60);
        const ToolResult poseMoved = runTool(locA, paramsA, {frameMoved});
        QVERIFY(poseMoved.ok() && poseMoved.pose);
        const ToolResult followed = runTool(toolB, follow, {frameMoved}, poseMoved.pose);
        QVERIFY2(followed.ok(), qPrintable(followed.strReason));
        QVERIFY2(std::hypot(followed.pose->dX - 810, followed.pose->dY - 365) < 0.1,
                 qPrintable(QStringLiteral("(%1, %2)").arg(followed.pose->dX).arg(followed.pose->dY)));
        // 20261122 ZJH 不跟随：范围还在原地，件不在里面了
        QCOMPARE(runTool(toolB, paramsB, {frameMoved}).nStatus, tool_status::s_nNotFound);
        // 20261122 ZJH 跟随但没给定位位姿（执行器本该先拦下）：报定位没找到
        const ToolResult noPose = runTool(toolB, follow, {frameMoved});
        QCOMPARE(noPose.nStatus, tool_status::s_nNoLocator);
        QVERIFY2(noPose.strReason.contains(QStringLiteral("没找到")), qPrintable(noPose.strReason));
        // 20261122 ZJH 全图找（宽高 0）不跟随：不要定位位姿，全图照找
        ParamSet whole = follow;
        whole.set("search", JsonNode::object({{"x", JsonNode::number(0)},
                                              {"y", JsonNode::number(0)},
                                              {"w", JsonNode::number(0)},
                                              {"h", JsonNode::number(0)}}));
        QVERIFY(runTool(toolB, whole, {frameMoved}).ok());
    }

    // 20261120 ZJH 噪声重（明暗差 16、噪声 σ5，像 crosses 那组）：训练时去噪、按干净轮廓建模；转 30° 的件找得到，
    // 位置差 1 像素以内（只靠轮廓、不精修）；训练提示里说了最低分数怎么调
    void shapeNoisyCleanContour() {
        const auto tShape = [](double dCx, double dCy, double dAngle) {
            // 20261120 ZJH T 字：横 90×22，竖 22×60 接在横的下面（不对称，没有头尾问题）
            const double dRad = dAngle * M_PI / 180.0;
            return QList<Bar>{{dCx, dCy, 90, 22, dAngle, 46},
                              {dCx + 41 * std::sin(dRad), dCy + 41 * std::cos(dRad), 22, 60, dAngle, 46}};
        };
        const Frame frameTrain = withNoise(drawBars(tShape(300, 250, 0)), 5, 1);
        ShapeTool shape;
        ParamSet params = boxParams(shape, 300, 270, 140, 140, 180, 0.3);
        params.set("origin", JsonNode::object({{"x", JsonNode::number(300)}, {"y", JsonNode::number(250)}}));
        QString strNote;
        const ToolResult trained = trainOn(shape, params, frameTrain);
        QVERIFY2(trained.ok(), qPrintable(trained.strReason));
        QVERIFY2(params.number("smoothTrained") > 0, "噪声重时要去噪");
        QVERIFY2(trained.strReason.contains(QStringLiteral("最低分数")), qPrintable(trained.strReason));
        const Frame frameRun = withNoise(drawBars(tShape(560, 330, 30)), 5, 2);
        const ToolResult found = runTool(shape, params, {frameRun});
        QVERIFY2(found.ok(), qPrintable(found.strReason));
        QVERIFY2(std::hypot(found.pose->dX - 560, found.pose->dY - 330) < 1.0,
                 qPrintable(QStringLiteral("(%1, %2)").arg(found.pose->dX).arg(found.pose->dY)));
        QVERIFY2(std::abs(std::remainder(found.pose->dAngleDeg - 30, 360.0)) < 1.0,
                 qPrintable(QString::number(found.pose->dAngleDeg)));
        // 20261120 ZJH 明暗差小的图先把明暗拉开再平滑（训练时定倍数，存 gainTrained）；这种图不建灰度模板
        QVERIFY2(params.number("gainTrained") > 1.0, qPrintable(QString::number(params.number("gainTrained"))));
        QVERIFY2(trained.strReason.contains(QStringLiteral("噪声重")), qPrintable(trained.strReason));
        // 20261120 ZJH 噪声重 + 大小会变：按件外形建的模板也能缩放（crosses 那组同一种十字从 0.85 倍到 1.72 倍都有）。
        // 大 1.3 倍的 T 字：开了同比缩放找得到、位置对；没开的那个模板报的不是它的位置
        const auto tScaled = [](double dCx, double dCy, double dK) {
            return QList<Bar>{{dCx, dCy, 90 * dK, 22 * dK, 0, 46}, {dCx, dCy + 41 * dK, 22 * dK, 60 * dK, 0, 46}};
        };
        ShapeTool shapeIso;
        ParamSet iso = boxParams(shapeIso, 300, 270, 140, 140, 15, 0.3);
        iso.set("origin", JsonNode::object({{"x", JsonNode::number(300)}, {"y", JsonNode::number(250)}}));
        iso.set("scaleMode", JsonNode::string("iso"));
        iso.set("scalePct", JsonNode::number(40));
        const ToolResult isoTrained = trainOn(shapeIso, iso, frameTrain);
        QVERIFY2(isoTrained.ok(), qPrintable(isoTrained.strReason));
        const Frame frameBig = withNoise(drawBars(tScaled(520, 300, 1.3)), 5, 3);
        const ToolResult big = runTool(shapeIso, iso, {frameBig});
        QVERIFY2(big.ok(), qPrintable(big.strReason));
        QVERIFY2(std::hypot(big.pose->dX - 520, big.pose->dY - 300) < 2.0,
                 qPrintable(QStringLiteral("(%1, %2)").arg(big.pose->dX).arg(big.pose->dY)));
        QVERIFY2(big.listItems.value(0).dValue > 0.8, qPrintable(QString::number(big.listItems.value(0).dValue)));
        // 20261120 ZJH 「大小会变吗」缺省“自动”：没设缩放，大 1.2 倍的 T 字按原大小找到后软件在原地量出大小，
        // 分数比选“不会”时高、位置对；选“不会”就照原大小报
        const Frame frameMid = withNoise(drawBars(tScaled(520, 300, 1.2)), 5, 4);
        const ToolResult autoScaled = runTool(shape, params, {frameMid});
        QVERIFY2(autoScaled.ok(), qPrintable(autoScaled.strReason));
        ShapeTool shapeRigid;
        ParamSet rigid = boxParams(shapeRigid, 300, 270, 140, 140, 180, 0.3);
        rigid.set("origin", JsonNode::object({{"x", JsonNode::number(300)}, {"y", JsonNode::number(250)}}));
        rigid.set("scaleMode", JsonNode::string("none"));
        QVERIFY(trainOn(shapeRigid, rigid, frameTrain).ok());
        const ToolResult rigidFound = runTool(shapeRigid, rigid, {frameMid});
        const double dRigidScore = rigidFound.ok() ? rigidFound.listItems.value(0).dValue : 0.0;
        qInfo() << "大 1.2 倍：自动量大小" << autoScaled.listItems.value(0).dValue << "不量" << dRigidScore;
        QVERIFY2(autoScaled.listItems.value(0).dValue > dRigidScore + 0.05,
                 qPrintable(QStringLiteral("%1 vs %2").arg(autoScaled.listItems.value(0).dValue).arg(dRigidScore)));
        QVERIFY2(std::hypot(autoScaled.pose->dX - 520, autoScaled.pose->dY - 300) < 2.0,
                 qPrintable(QStringLiteral("(%1, %2)").arg(autoScaled.pose->dX).arg(autoScaled.pose->dY)));
    }

    // 20261120 ZJH 自动调参（缺省勾上）：填了金字塔层数 1 也不用；去掉勾才用，训练时找一次慢就提醒改回自动
    void shapeAutoTune() {
        const Frame frame = drawBars({{450, 290, 160, 24, 0, 220}, {500, 290, 16, 16, 0, 40}}, {}, 2400, 1800);
        ShapeTool shape;
        ParamSet params = boxParams(shape, 450, 290, 200, 60, 180, 0.5);
        params.set("numLevels", JsonNode::number(1));
        // 20261120 ZJH 存下的模板有几层（读模板文件，不靠计时）
        const auto levelsOf = [](const ParamSet& paramsModel) {
            const QByteArray baModel = paramsModel.models().value(QStringLiteral("shm"));
            const HalconCpp::HSerializedItem hoItem(const_cast<char*>(baModel.constData()), baModel.size(), "true");
            HalconCpp::HShapeModel hoModel;
            hoModel.DeserializeShapeModel(hoItem);
            double dStart = 0, dExtent = 0, dStep = 0;
            HalconCpp::HTuple htScaleMin, htScaleMax, htScaleStep;
            HalconCpp::HString hsMetric;
            Hlong nMinContrast = 0;
            return hoModel
                .GetShapeModelParams(&dStart, &dExtent, &dStep, &htScaleMin, &htScaleMax, &htScaleStep, &hsMetric,
                                     &nMinContrast)
                .L();
        };
        QVERIFY(trainOn(shape, params, frame).ok());
        QVERIFY2(levelsOf(params) > 1, qPrintable(QString::number(levelsOf(params))));  // 20261120 ZJH 勾着：自动层数
        QVERIFY(runTool(shape, params, {frame}).ok());
        // 20261120 ZJH 自动调参是所有调参项都自动（用户 2026-11-20 定）：最低分数也归它管。勾着时填 0.95 不用
        // （训练时定的底是 0.5），少了那个小暗块、分数到不了 0.95 的件照样找到；去掉勾用填的，同一张图就找不到
        const Frame frameNoBlock = drawBars({{450, 290, 160, 24, 0, 220}}, {}, 2400, 1800);
        params.set("minScore", JsonNode::number(0.95));
        params.set("minCorr", JsonNode::number(0));
        QCOMPARE(params.number("minScoreBase"), 0.5);
        const ToolResult autoFound = runTool(shape, params, {frameNoBlock});
        QVERIFY2(autoFound.ok(), qPrintable(autoFound.strReason));
        QVERIFY2(autoFound.listItems.value(0).dValue < 0.95,
                 qPrintable(QString::number(autoFound.listItems.value(0).dValue)));
        params.set("autoTune", JsonNode::boolean(false));
        const ToolResult manual = trainOn(shape, params, frame);
        QVERIFY2(manual.ok(), qPrintable(manual.strReason));
        QCOMPARE(levelsOf(params), 1);  // 20261120 ZJH 去掉勾：用填的 1 层
        QCOMPARE(runTool(shape, params, {frameNoBlock}).nStatus, tool_status::s_nNotFound);
        params.set("minScore", JsonNode::number(0.5));
        QVERIFY(runTool(shape, params, {frame}).ok());
    }

    // 20261121 ZJH 细长的小标记在大图上：HALCON 自动定的层数很少（现场 72×20 的短横线只给 2 层，2000 万像素的图上
    // 找一次 2~3 秒），训练要从高往低把层数挑上去（用户 2026-11-21 定：每张图找一次不超过 100 ms）；
    // 挑完转了角度、挪了位置的件照样找得到、位置对
    // 20261121 ZJH 训练框小、拿原图的边建的模板，「大小会变吗」是缺省的“自动”：拍得远一些（件小了四分之一）照样找到，
    // 位置、角度对（软件里实测 8mm 三圆：6 张里 4 张远近不一样，原来报没找到，要手动选“同比”）
    void shapeAutoScaleSmallBox() {
        // 20261121 ZJH 件：一横一竖两条亮带拼成的 L（不对称，角度定得住），dScale 是大小
        const auto part = [](double dCx, double dCy, double dAngle, double dScale) {
            const double dRad = dAngle * M_PI / 180.0;
            const auto at = [&](double dU, double dV) {
                return QPointF(dCx + dScale * (dU * std::cos(dRad) + dV * std::sin(dRad)),
                               dCy + dScale * (-dU * std::sin(dRad) + dV * std::cos(dRad)));
            };
            const QPointF ptH = at(0, 20), ptV = at(-26, -4);
            return QList<Bar>{{ptH.x(), ptH.y(), 60 * dScale, 10 * dScale, dAngle, 210},
                              {ptV.x(), ptV.y(), 10 * dScale, 50 * dScale, dAngle, 210}};
        };
        ShapeTool shape;
        ParamSet params = boxParams(shape, 450, 290, 90, 80, 180, 0.5);
        const ToolResult trained = trainOn(shape, params, drawBars(part(450, 290, 0, 1.0)));
        QVERIFY2(trained.ok(), qPrintable(trained.strReason));
        QVERIFY2(params.boolean("scaleProbeFromImage", false), "应是拿原图的边建的模板");
        // 20261121 ZJH 原大小、转 40°：照常找到
        const ToolResult same = runTool(shape, params, {drawBars(part(600, 330, 40, 1.0))});
        QVERIFY2(same.ok(), qPrintable(same.strReason));
        QVERIFY2(std::hypot(same.pose->dX - 600, same.pose->dY - 330) < 0.5,
                 qPrintable(QStringLiteral("(%1, %2)").arg(same.pose->dX).arg(same.pose->dY)));
        // 20261121 ZJH 小了四分之一、转 -60°：带缩放整图再找一遍找到，位置、角度对
        const ToolResult smaller = runTool(shape, params, {drawBars(part(300, 250, -60, 0.75))});
        QVERIFY2(smaller.ok(), qPrintable(smaller.strReason));
        QVERIFY2(std::hypot(smaller.pose->dX - 300, smaller.pose->dY - 250) < 1.0,
                 qPrintable(QStringLiteral("(%1, %2)").arg(smaller.pose->dX).arg(smaller.pose->dY)));
        QVERIFY2(std::abs(std::remainder(smaller.pose->dAngleDeg + 60, 360.0)) < 1.0,
                 qPrintable(QStringLiteral("%1°").arg(smaller.pose->dAngleDeg)));
        // 20261121 ZJH 选“不会”：不建量大小用的模板
        params.set("scaleMode", JsonNode::string("none"));
        QVERIFY(trainOn(shape, params, drawBars(part(450, 290, 0, 1.0))).ok());
        QVERIFY(params.models().value("shz").isEmpty());
    }

    void shapeThinMarkLevels() {
        const auto scene = [](double dCx, double dCy, double dAngle) {
            return drawBars({{dCx, dCy, 60, 8, dAngle, 200}}, {}, 5400, 3600);
        };
        ShapeTool shape;
        ParamSet params = boxParams(shape, 2700, 1300, 76, 22, 150, 0.5);
        params.set("polarity", JsonNode::string("ignore_local_polarity"));
        const ToolResult trained = trainOn(shape, params, scene(2700, 1300, 0));
        QVERIFY2(trained.ok(), qPrintable(trained.strReason));
        // 20261121 ZJH 训练完在训练图上再找一次量用时（头一次要读模板、建缓存，不算）：不能超过 100 ms
        const Frame frameSelf = scene(2700, 1300, 0);
        QVERIFY(runTool(shape, params, {frameSelf}).ok());
        QElapsedTimer timerFind;
        timerFind.start();
        QVERIFY(runTool(shape, params, {frameSelf}).ok());
        QVERIFY2(timerFind.elapsed() <= 100, qPrintable(QStringLiteral("%1 ms").arg(timerFind.elapsed())));
        // 20261121 ZJH 局部会反：训练时定“灰度救回”的门槛（图里没有灰度也像它的东西时是 0.7）
        QCOMPARE(params.number("grayRescue", -1), 0.7);
        const ToolResult found = runTool(shape, params, {scene(3900, 2200, 40)});
        QVERIFY2(found.ok(), qPrintable(found.strReason));
        QVERIFY2(std::hypot(found.pose->dX - 3900, found.pose->dY - 2200) < 1.0,
                 qPrintable(QStringLiteral("(%1, %2)").arg(found.pose->dX).arg(found.pose->dY)));
    }

    // 20261120 ZJH 近似对称的件（长条靠一头的小缺口分头尾）：转 180° 轮廓分数差不多，要按框里的灰度认出头尾，
    // 角度报 180° 而不是 0°（用户的矩形测试图：标 180 度、260 度的两个原来头尾反了）
    void shapeNearSymmetricHead() {
        const auto part = [](double dCx, double dCy, double dAngle) {
            const double dRad = dAngle * M_PI / 180.0;
            // 20261120 ZJH 长条 200×40，离中心 70 的地方一个 16×16 的暗缺口
            return QList<Bar>{{dCx, dCy, 200, 40, dAngle, 200},
                              {dCx + 70 * std::cos(dRad), dCy - 70 * std::sin(dRad), 16, 16, dAngle, 40}};
        };
        ShapeTool shape;
        ParamSet params = boxParams(shape, 450, 290, 240, 80, 180, 0.5);
        const ToolResult trained = trainOn(shape, params, drawBars(part(450, 290, 0)));
        QVERIFY2(trained.ok(), qPrintable(trained.strReason));
        QCOMPARE(params.number("nearSymDeg"), 180.0);
        QVERIFY2(trained.strReason.contains(QStringLiteral("头尾按框里的灰度分")), qPrintable(trained.strReason));
        for (const double dAngle : {180.0, 0.0, 150.0, -30.0}) {
            const ToolResult found = runTool(shape, params, {drawBars(part(430, 300, dAngle))});
            QVERIFY2(found.ok(), qPrintable(found.strReason));
            QVERIFY2(std::abs(std::remainder(found.pose->dAngleDeg - dAngle, 360.0)) < 1.0,
                     qPrintable(QStringLiteral("应为 %1°，报 %2°").arg(dAngle).arg(found.pose->dAngleDeg)));
            QVERIFY2(std::hypot(found.pose->dX - 430, found.pose->dY - 300) < 0.5,
                     qPrintable(QStringLiteral("(%1, %2)").arg(found.pose->dX).arg(found.pose->dY)));
        }
    }

    // 20261120 ZJH 靠一小块东西定方向的件（圆环上一个小缺口）：带缺口的转到哪儿角度都要对；没有缺口的圆环转哪个角度
    // 都一样，方向定不下来，要报没找到，不能随便给个角度报 OK（用户 2026-11-20 定；圆形测试图里没有箭头的那个圆环）
    void shapeNoDirectionFeature() {
        const auto ring = [](double dCx, double dCy, double dAngle, bool bMark) {
            QList<std::array<double, 4>> listDots{{dCx, dCy, 80, 200}, {dCx, dCy, 60, 30}};
            if (bMark) {
                const double dRad = dAngle * M_PI / 180.0;
                listDots.append({dCx + 70 * std::cos(dRad), dCy - 70 * std::sin(dRad), 7, 30});
            }
            return listDots;
        };
        ShapeTool shape;
        ParamSet params = boxParams(shape, 300, 250, 200, 200, 180, 0.5);
        const ToolResult trained = trainOn(shape, params, drawBars({}, ring(300, 250, 0, true)));
        QVERIFY2(trained.ok(), qPrintable(trained.strReason));
        QVERIFY2(params.number("orientGap") > 0, qPrintable(trained.strReason));
        QVERIFY2(trained.strReason.contains(QStringLiteral("方向靠框里一小块东西定")), qPrintable(trained.strReason));
        // 20261120 ZJH 带缺口的：转 120°、-45° 都找到，角度对
        for (const double dAngle : {120.0, -45.0}) {
            const ToolResult found = runTool(shape, params, {drawBars({}, ring(520, 300, dAngle, true))});
            QVERIFY2(found.ok(), qPrintable(found.strReason));
            QVERIFY2(std::abs(std::remainder(found.pose->dAngleDeg - dAngle, 360.0)) < 2.0,
                     qPrintable(QStringLiteral("应为 %1°，报 %2°").arg(dAngle).arg(found.pose->dAngleDeg)));
        }
        // 20261120 ZJH 没有缺口的：报没找到，原因说方向定不下来
        const ToolResult plain = runTool(shape, params, {drawBars({}, ring(520, 300, 0, false))});
        QCOMPARE(plain.nStatus, tool_status::s_nNotFound);
        QVERIFY2(plain.strReason.contains(QStringLiteral("方向定不下来")), qPrintable(plain.strReason));
        // 20261120 ZJH 一张图里两个都有、找 2 个：只算带缺口的那一个（没缺口的即使分数排前面也不能挡住它）
        QList<std::array<double, 4>> listBoth = ring(250, 250, 60, true);
        listBoth.append(ring(600, 300, 0, false));
        params.set("count", JsonNode::number(2));
        const ToolResult both = runTool(shape, params, {drawBars({}, listBoth)});
        QVERIFY2(both.ok(), qPrintable(both.strReason));
        QVERIFY2(std::hypot(both.pose->dX - 250, both.pose->dY - 250) < 1.0,
                 qPrintable(QStringLiteral("(%1, %2)").arg(both.pose->dX).arg(both.pose->dY)));
        int nCount = -1;
        for (const ItemValue& item : both.listItems) {
            if (item.strKey == QStringLiteral("count")) {
                nCount = static_cast<int>(item.dValue);
            }
        }
        QCOMPARE(nCount, 1);
    }

    // 20261120 ZJH 找几个 > 1 时的门槛：图里三个空心方块、两个实心方块，训练空心的、找 5 个，只报 3 个
    // （实心的只有外轮廓对得上，分数明显低一截；用户的星形测试图：空心 5 个、实心 4 个）
    void shapeSeveralSkipsLookAlikes() {
        QList<Bar> listBars;
        for (const QPointF& pt : {QPointF(200, 150), QPointF(450, 150), QPointF(700, 150)}) {
            listBars << Bar{pt.x(), pt.y(), 70, 70, 0, 220} << Bar{pt.x(), pt.y(), 44, 44, 0, 30};  // 20261120 ZJH 空心
        }
        for (const QPointF& pt : {QPointF(300, 400), QPointF(600, 400)}) {
            listBars << Bar{pt.x(), pt.y(), 70, 70, 0, 220};  // 20261120 ZJH 实心
        }
        const Frame frame = drawBars(listBars);
        ShapeTool shape;
        ParamSet params = boxParams(shape, 200, 150, 100, 100, 10, 0.5);
        params.set("count", JsonNode::number(5));
        QVERIFY(trainOn(shape, params, frame).ok());
        QVERIFY2(params.number("minScoreAutoMulti") > 0.5,
                 qPrintable(QString::number(params.number("minScoreAutoMulti"))));
        const ToolResult found = runTool(shape, params, {frame});
        QVERIFY2(found.ok(), qPrintable(found.strReason));
        int nCount = -1;
        for (const ItemValue& item : found.listItems) {
            if (item.strKey == QStringLiteral("count")) {
                nCount = static_cast<int>(item.dValue);
            }
        }
        QCOMPARE(nCount, 3);
    }

    // 20261120 ZJH 找几个：图里三个一样的件（一个转了 30°），找几个 = 3 报 3 个、画 3 个十字；= 1 只报 1 个；
    // = 5 也只有 3 个（不凑数）
    void shapeFindSeveral() {
        const Frame frame = drawBars({{250, 200, 160, 24, 0, 220},
                                      {300, 200, 16, 16, 0, 40},
                                      {650, 220, 160, 24, 0, 220},
                                      {700, 220, 16, 16, 0, 40},
                                      {450, 450, 160, 24, 30, 220},
                                      {493.3, 425, 16, 16, 30, 40}});
        ShapeTool shape;
        ParamSet params = boxParams(shape, 250, 200, 200, 60, 180, 0.5);
        QVERIFY(trainOn(shape, params, frame).ok());
        const auto countOf = [](const ToolResult& result) {
            for (const ItemValue& item : result.listItems) {
                if (item.strKey == QStringLiteral("count")) {
                    return static_cast<int>(item.dValue);
                }
            }
            return -1;
        };
        const auto crossesOf = [](const ToolResult& result) {
            return static_cast<int>(std::count_if(result.listGraphics.begin(), result.listGraphics.end(),
                                                  [](const Graphic& g) { return g.eKind == Graphic::Kind::Cross; }));
        };
        ToolResult found = runTool(shape, params, {frame});
        QVERIFY2(found.ok(), qPrintable(found.strReason));
        QCOMPARE(countOf(found), 1);
        QCOMPARE(crossesOf(found), 1);
        params.set("count", JsonNode::number(3));
        found = runTool(shape, params, {frame});
        QVERIFY2(found.ok(), qPrintable(found.strReason));
        QCOMPARE(countOf(found), 3);
        QCOMPARE(crossesOf(found), 3);
        params.set("count", JsonNode::number(5));
        found = runTool(shape, params, {frame});
        QVERIFY2(found.ok(), qPrintable(found.strReason));
        QCOMPARE(countOf(found), 3);
    }

    // 20261124 ZJH 一图多件（docs/06）：在多件图里的一件上训练，另一张多件图上「找几个」= 最多几件 + 1，
    // 每一件都报出来（位姿对真值 0.3 px、0.1° 内，分数，大小 = 训练框，图形范围各自一段），8 件一次不超过 100 ms
    void shapeMultiPieces() {
        for (int nPieces : {6, 8}) {
            SynthSeries s = series(0, 10);
            s.nPieces = nPieces;
            const auto render = [&](quint64 nIndex, QList<SynthTruth>& listTruths) {
                const QList<SynthParams> listPieces = synthSeriesMulti(s, nIndex);
                Frame frame;
                frame.image = renderSynthMulti(listPieces.front(), listPieces, &listTruths);
                frame.nCameraId = 1;
                return frame;
            };
            QList<SynthTruth> listTrain;
            const Frame frameTrain = render(1, listTrain);
            ShapeTool shape;
            ParamSet params = boxParams(shape, listTrain[0].dCenterX, listTrain[0].dCenterY, 330, 220, 60, 0.5);
            QVERIFY(trainOn(shape, params, frameTrain).ok());
            QList<SynthTruth> listTruths;
            const Frame frame = render(5, listTruths);
            params.set("count", JsonNode::number(nPieces + 1));
            QElapsedTimer timer;
            timer.start();
            const ToolResult found = runTool(shape, params, {frame});
            const qint64 nMs = timer.elapsed();
            QVERIFY2(found.ok(), qPrintable(found.strReason));
            qInfo() << nPieces << "pieces found in" << nMs << "ms";
            QCOMPARE(found.listFound.size(), nPieces);
#ifdef NDEBUG
            const qint64 nLimitMs = 100;  // 20261124 ZJH 速度要求对发布版
#else
            const qint64 nLimitMs = 400;  // 20261124 ZJH Debug 没优化（实测 150 ms），只防慢得离谱
#endif
            QVERIFY2(nMs <= nLimitMs, qPrintable(QString::number(nMs)));
            for (const SynthTruth& truth : listTruths) {
                const auto it = std::find_if(found.listFound.begin(), found.listFound.end(), [&](const FoundPiece& f) {
                    return std::hypot(f.pose.dX - truth.dCenterX, f.pose.dY - truth.dCenterY) < 0.3;
                });
                QVERIFY2(it != found.listFound.end(),
                         qPrintable(QStringLiteral("没找到 (%1, %2)").arg(truth.dCenterX).arg(truth.dCenterY)));
                const double dAngle = truth.dAngleDeg - listTrain[0].dAngleDeg;  // 20261124 ZJH 相对训练那件转了多少
                QVERIFY2(std::abs(it->pose.dAngleDeg - dAngle) < 0.1,
                         qPrintable(QStringLiteral("%1 vs %2").arg(it->pose.dAngleDeg).arg(dAngle)));
                QVERIFY(it->dScore > 0.9);
                QCOMPARE(it->dWidth, 330.0);
                QVERIFY(it->nTo > it->nFrom && it->nTo <= found.listGraphics.size());
            }
            QCOMPARE(found.listFound.front().pose, *found.pose);  // 20261124 ZJH 头一个就是 pose
        }
    }

    // 20261123 ZJH 多模板（待确认 204）：一个工具两种样子各训练一个模板，按顺序试，哪个先过关用哪个，报模板号；
    // 都不是报没找到；换着改、加、删都在 params 里，删了重新编号；「模板几个」选回“一个”只用当前这个
    void shapeMultiModel() {
        // 20261123 ZJH 样子 A：长带 + 一个暗方块；样子 B：十字。同一个位置（定位点都放在 (300, 290)）
        const auto lookA = [](double dX, double dY) {
            return QList<Bar>{{dX, dY, 160, 24, 0, 220}, {dX + 50, dY, 16, 16, 0, 40}};
        };
        const auto lookB = [](double dX, double dY) {
            return QList<Bar>{{dX, dY, 120, 20, 0, 220}, {dX, dY, 20, 120, 0, 220}};
        };
        const Frame frameA = drawBars(lookA(300, 290));
        const Frame frameB = drawBars(lookB(300, 290));
        const Frame frameNone = drawBars({{600, 120, 40, 40, 0, 220}});
        const Deadline deadline(20000);
        const auto act = [&](ShapeTool& tool, const QString& strKey, ParamSet& params, const Frame& frame) {
            const ToolContext ctx{{frame}, nullptr, {}, 1, deadline, {}, 100, 1};
            return tool.doAction(strKey, ctx, params, {});
        };
        ShapeTool shape;
        ParamSet params = boxParams(shape, 300, 290, 200, 160, 10, 0.6);
        params.set("modelCount", JsonNode::string("multi"));
        QVERIFY(trainOn(shape, params, frameA).ok());
        const QByteArray baModel1 = params.models().value("shm");
        // 20261123 ZJH 加一个：换到模板 2，框照搬、没训练；没训练时多模板运行明确报是哪个没训练
        QVERIFY(act(shape, "modelAdd", params, frameB).ok());
        QCOMPARE(params.number("modelEdit"), 2.0);
        QVERIFY(!params.boolean("trained"));
        QCOMPARE(boxOfTest(params).dW, 200.0);
        QVERIFY(params.models().value("shm").isEmpty());
        QCOMPARE(params.models().value("m1shm"), baModel1);
        const ToolResult untrained = runTool(shape, params, {frameA});
        QCOMPARE(untrained.nStatus, tool_status::s_nNotTrained);
        QVERIFY2(untrained.strReason.contains(QStringLiteral("模板 2")), qPrintable(untrained.strReason));
        const ToolResult trainedB = trainOn(shape, params, frameB);
        QVERIFY2(trainedB.ok(), qPrintable(trainedB.strReason));
        // 20261123 ZJH 依次试：A 用模板 1、B 用模板 2，位置都对；都不是报没找到，说试了几个
        for (const auto& [frame, nModel] : {std::pair{frameA, 1}, std::pair{frameB, 2}}) {
            const ToolResult found = runTool(shape, params, {frame});
            QVERIFY2(found.ok(), qPrintable(found.strReason));
            QCOMPARE(item(found, "model"), static_cast<double>(nModel));
            QVERIFY(std::hypot(found.pose->dX - 300, found.pose->dY - 290) < 0.2);
        }
        const ToolResult none = runTool(shape, params, {frameNone});
        QCOMPARE(none.nStatus, tool_status::s_nNotFound);
        QVERIFY2(none.strReason.contains(QStringLiteral("2 个模板")), qPrintable(none.strReason));
        // 20261123 ZJH 选回“一个”：只用当前在改的模板 2，A 不再认
        params.set("modelCount", JsonNode::string("one"));
        QVERIFY(runTool(shape, params, {frameB}).ok());
        QCOMPARE(runTool(shape, params, {frameA}).nStatus, tool_status::s_nNotFound);
        params.set("modelCount", JsonNode::string("multi"));
        // 20261123 ZJH 换回模板 1：最外层换成模板 1 的，运行结果不变
        QVERIFY(act(shape, "modelPick1", params, frameA).ok());
        QCOMPARE(params.number("modelEdit"), 1.0);
        QCOMPARE(params.models().value("shm"), baModel1);
        QVERIFY(!params.models().value("m2shm").isEmpty());
        QCOMPARE(item(runTool(shape, params, {frameB}), "model"), 2.0);
        // 20261123 ZJH 换到不存在的模板、删到只剩一个以后再删：明确报
        QCOMPARE(act(shape, "modelPick3", params, frameA).nStatus, tool_status::s_nCalcFailed);
        // 20261123 ZJH 删掉模板 1：原来的模板 2 成了模板 1，只认 B
        QVERIFY(act(shape, "modelDel", params, frameA).ok());
        QCOMPARE(params.number("modelEdit"), 1.0);
        QVERIFY(params.models().value("m2shm").isEmpty());
        QVERIFY(!params.value("otherModels") || params.value("otherModels")->items().empty());
        const ToolResult afterDel = runTool(shape, params, {frameB});
        QVERIFY2(afterDel.ok(), qPrintable(afterDel.strReason));
        QCOMPARE(item(afterDel, "model"), 1.0);
        QCOMPARE(runTool(shape, params, {frameA}).nStatus, tool_status::s_nNotFound);
        QCOMPARE(act(shape, "modelDel", params, frameA).nStatus, tool_status::s_nCalcFailed);
        // 20261123 ZJH 最多 4 个
        for (int i = 0; i < 3; ++i) {
            QVERIFY(act(shape, "modelAdd", params, frameA).ok());
        }
        QCOMPARE(act(shape, "modelAdd", params, frameA).nStatus, tool_status::s_nCalcFailed);
        // 20261123 ZJH 评审 1：模板 2、3 没训练时训练模板 4，训练里找回自己只用模板 4（以前走多模板运行，被模板 2 没训练拦下）
        const ToolResult trained4 = trainOn(shape, params, frameA);
        QVERIFY2(trained4.ok(), qPrintable(trained4.strReason));
        // 20261123 ZJH 评审 2、4：多模板（两个以上）时位姿变了不换算后面的框；选“一个”时只看当前这个训练过没有
        QVERIFY(!shape.rebaseFollowersOnPoseChange(params.stored()));
        QVERIFY(shape.isTrained(params.stored()));
        QVERIFY(act(shape, "modelPick2", params, frameA).ok());
        params.set("modelCount", JsonNode::string("one"));
        QVERIFY(shape.rebaseFollowersOnPoseChange(params.stored()));
        QVERIFY(!shape.isTrained(params.stored()));
        params.set("modelCount", JsonNode::string("multi"));
        QVERIFY(shape.isTrained(params.stored()));
    }

    // 20261123 ZJH 多模板 + 找几个 > 1：每个模板都找，合起来按分数取，同一处只算一次；头一个的模板号
    void shapeMultiModelSeveral() {
        const QList<Bar> listA{{250, 200, 160, 24, 0, 220}, {300, 200, 16, 16, 0, 40}};
        const QList<Bar> listB{{650, 300, 120, 20, 0, 220}, {650, 300, 20, 120, 0, 220}};
        const Frame frameBoth = drawBars(listA + listB);
        const Deadline deadline(20000);
        const ToolContext ctx{{frameBoth}, nullptr, {}, 1, deadline, {}, 100, 1};
        ShapeTool shape;
        ParamSet params = boxParams(shape, 250, 200, 200, 60, 10, 0.6);
        params.set("modelCount", JsonNode::string("multi"));
        QVERIFY(trainOn(shape, params, frameBoth).ok());
        QVERIFY(shape.doAction("modelAdd", ctx, params, {}).ok());
        params.set("box", JsonNode::object({{"x", JsonNode::number(650)},
                                            {"y", JsonNode::number(300)},
                                            {"w", JsonNode::number(160)},
                                            {"h", JsonNode::number(160)}}));
        params.set("origin", JsonNode::object({{"x", JsonNode::number(650)}, {"y", JsonNode::number(300)}}));
        QVERIFY(trainOn(shape, params, frameBoth).ok());
        // 20261123 ZJH 找 1 个：模板 1 先过关
        ToolResult found = runTool(shape, params, {frameBoth});
        QVERIFY2(found.ok(), qPrintable(found.strReason));
        QCOMPARE(item(found, "model"), 1.0);
        QCOMPARE(item(found, "count"), 1.0);
        // 20261123 ZJH 找 3 个：两个模板各一个，合起来 2 个，两处都画了定位点十字
        params.set("count", JsonNode::number(3));
        found = runTool(shape, params, {frameBoth});
        QVERIFY2(found.ok(), qPrintable(found.strReason));
        QCOMPARE(item(found, "count"), 2.0);
        const qsizetype nCrosses = std::count_if(found.listGraphics.begin(), found.listGraphics.end(),
                                                 [](const Graphic& g) { return g.eKind == Graphic::Kind::Cross; });
        QCOMPARE(nCrosses, qsizetype(2));
    }

    // 20261120 ZJH 评审 3：对称的件、定位点在一头：角度规整后定位点跟着整个摆放绕对称中心转，落在对的地方
    void shapeSymmetricOriginOffCenter() {
        ShapeTool shape;
        ParamSet params = boxParams(shape, 450, 290, 160, 60, 180);
        params.set("origin", JsonNode::object({{"x", JsonNode::number(500)}, {"y", JsonNode::number(290)}}));
        QVERIFY(trainOn(shape, params, drawBars({{450, 290, 120, 24, 0, 220}})).ok());
        QCOMPARE(params.number("symDeg"), 180.0);
        for (const double dAngle : {170.0, -165.0, 12.0}) {
            const ToolResult found = runTool(shape, params, {drawBars({{450, 290, 120, 24, dAngle, 220}})});
            QVERIFY2(found.ok(), qPrintable(found.strReason));
            const double dNorm = dAngle - 180.0 * std::round(dAngle / 180.0);  // 20261120 ZJH 规整后的角度
            const double dRad = dNorm * M_PI / 180.0;
            // 20261120 ZJH 定位点 = 中心 + 规整后角度下的 (50, 0)（x 右 y 下、逆时针为正）
            const double dEx = 450 + 50 * std::cos(dRad), dEy = 290 - 50 * std::sin(dRad);
            QVERIFY2(std::hypot(found.pose->dX - dEx, found.pose->dY - dEy) < 0.2,
                     qPrintable(QStringLiteral("%1°：(%2, %3) 应为 (%4, %5)")
                                    .arg(dAngle)
                                    .arg(found.pose->dX)
                                    .arg(found.pose->dY)
                                    .arg(dEx)
                                    .arg(dEy)));
        }
    }

    // 20261120 ZJH 评审 4、5、7、8：挪框要重训；最低对比度清回 0 恢复训练时的；选项值不认识明确报；角度范围一整圈能训
    void shapeReviewEdges() {
        ShapeTool shape;
        ParamSet params = trainedShape(shape);
        const ShotImages images{frameOf(nominal())};
        // 20261120 ZJH 下面要试手填的最低对比度：去掉「自动调参」的勾再训练（勾着时填的值不用）
        params.set("autoTune", JsonNode::boolean(false));
        QVERIFY(act(shape, "train", params, images).ok());
        // 20261120 ZJH 挪训练框
        ParamSet moved = params;
        const RectParamTest box = boxOfTest(params);
        moved.set("box", JsonNode::object({{"x", JsonNode::number(box.dX + 5)},
                                           {"y", JsonNode::number(box.dY)},
                                           {"w", JsonNode::number(box.dW)},
                                           {"h", JsonNode::number(box.dH)}}));
        const ToolResult stale = runTool(shape, moved, images);
        QCOMPARE(stale.nStatus, tool_status::s_nNotTrained);
        QVERIFY2(stale.strReason.contains(QStringLiteral("训练框")), qPrintable(stale.strReason));
        // 20261120 ZJH 最低对比度填得离谱 → 找不到；清回 0 → 同一个工具对象照样找到（不留着离谱的值）
        ParamSet high = params;
        high.set("minContrast", JsonNode::number(250));
        QVERIFY(!runTool(shape, high, images).ok());
        QVERIFY(runTool(shape, params, images).ok());
        // 20261120 ZJH 选项值不认识
        ParamSet bad = params;
        bad.set("subpixel", JsonNode::string("ultra"));
        const ToolResult badRun = runTool(shape, bad, images);
        QVERIFY(!badRun.ok());
        QVERIFY2(badRun.strReason.contains(QStringLiteral("不认识")), qPrintable(badRun.strReason));
        ShapeTool shapeBad;
        ParamSet badTrain = trainedShape(shapeBad);
        badTrain.set("method", JsonNode::string("gray"));
        const ToolResult badTrained = act(shapeBad, "train", badTrain, images);
        QVERIFY(!badTrained.ok());
        QVERIFY2(badTrained.strReason.contains(QStringLiteral("靠什么认")), qPrintable(badTrained.strReason));
        // 20261120 ZJH 角度中心 180、范围 180：模板范围封顶一整圈，照样能训
        ShapeTool shapeFull;
        ParamSet full = boxParams(shapeFull, 450, 290, 200, 60, 180, 0.6);
        full.set("angleCenter", JsonNode::number(180));
        const ToolResult fullTrained =
            trainOn(shapeFull, full, drawBars({{450, 290, 160, 24, 0, 220}, {500, 290, 16, 16, 0, 60}}));
        QVERIFY2(fullTrained.ok(), qPrintable(fullTrained.strReason));
    }

    // 20261120 ZJH 会滑的轮廓（一段圆弧）训练时提醒；正常的件不提醒（纯直边训练本身就找不到，另有原因）
    void shapeSlideWarning() {
        const QString strSlide = QStringLiteral("圆弧或直边");
        // 20261120 ZJH 大圆（r=250）右下的一段弧：绕圆心转一点看起来一样
        ShapeTool shapeArc;
        ParamSet arc = boxParams(shapeArc, 627, 467, 160, 160, 10);
        const ToolResult arcTrained = trainOn(shapeArc, arc, drawBars({}, {{450, 290, 250, 200}}));
        QVERIFY2(arcTrained.ok() && arcTrained.strReason.contains(strSlide), qPrintable(arcTrained.strReason));
        // 20261120 ZJH 正常的件：不提醒
        ShapeTool shape;
        ParamSet params = trainedShape(shape);
        QVERIFY(!act(shape, "train", params, {frameOf(nominal())}).strReason.contains(strSlide));
    }

    // 20261122 ZJH 框里一段圆弧加满框细花纹（现场圆弧 1、test 角那种）：去碎边筛出的圆弧会滑，只好带着花纹建模，
    // 又慢又不稳，训练完要说出来，并说圆弧从框的哪几边出去了、往哪边扩
    void shapeSlideTextureHint() {
        // 20261122 ZJH 大圆（圆心 500,200、r=700）右下的一段弧，从框（850~1250 × 550~950）的上边（1106,550 附近）
        // 和左边（850,806 附近）出去；框里圆外的暗底上每 10 像素一个 4×4 的小亮块。再小、再密的话 canny 提出来
        // 连成一张网（3×3、间隔 7 时整框只有十几条边），太大的话每块的边够长、不算碎边
        ShapeTool shapeArc;
        ParamSet arc = boxParams(shapeArc, 1050, 750, 400, 400, 10);
        const ToolResult trained =
            trainOn(shapeArc, arc,
                    withSpeckles(drawBars({}, {{500, 200, 700, 200}}, 1400, 1000), 850, 550, 1250, 950, 10, 4, 120));
        QVERIFY2(trained.ok(), qPrintable(trained.strReason));
        QVERIFY2(trained.strReason.contains(QStringLiteral("靠框里的花纹定位")), qPrintable(trained.strReason));
        QVERIFY2(trained.strReason.contains(QStringLiteral("往上、往左")), qPrintable(trained.strReason));
    }

    // 20261122 ZJH 调机时改一下参数就重训，训练图和框都没变：对比度用上次 HALCON 算好的，不再重算（大框一次 3.6 秒），
    // 训出来的结果和第一次一样；框挪了要重新算
    void shapeRetrainReusesContrast() {
        // 20261122 ZJH 收训练日志：先记下原来的处理器，收完照样转给它
        static QStringList s_listLog;
        static QtMessageHandler s_pPrevHandler = nullptr;
        s_listLog.clear();
        s_pPrevHandler =
            qInstallMessageHandler([](QtMsgType type, const QMessageLogContext& ctx, const QString& strMsg) {
                s_listLog << strMsg;
                if (s_pPrevHandler) {
                    s_pPrevHandler(type, ctx, strMsg);
                }
            });
        // 20261122 ZJH 用例中途失败退出也要恢复原来的日志处理
        const auto restoreHandler = qScopeGuard([] { qInstallMessageHandler(s_pPrevHandler); });
        const QString strReused = QStringLiteral("对比度用上次训练算的");  // 20261122 ZJH 没重算时的日志
        const QString strAsked = QStringLiteral("对比度问 HALCON");        // 20261122 ZJH 重算时的日志
        // 20261122 ZJH 用别的用例里没有的图（缓存是整个进程共用的）：斜放的亮带加一个暗块
        const Frame frame = drawBars({{437, 301, 170, 22, 17, 210}, {470, 330, 26, 18, 0, 70}});
        ShapeTool shape;
        ParamSet params = boxParams(shape, 445, 305, 230, 130, 15);
        const ToolResult first = trainOn(shape, params, frame);
        QVERIFY2(first.ok(), qPrintable(first.strReason));
        QVERIFY(s_listLog.filter(strAsked).size() >= 1);
        QVERIFY(s_listLog.filter(strReused).isEmpty());
        const ToolResult firstRun = runTool(shape, params, {frame});
        // 20261122 ZJH 同图同框重训：不重算，结果一样
        s_listLog.clear();
        const ToolResult second = trainOn(shape, params, frame);
        QVERIFY2(second.ok(), qPrintable(second.strReason));
        QVERIFY(s_listLog.filter(strAsked).isEmpty());
        QVERIFY(s_listLog.filter(strReused).size() >= 1);
        const ToolResult secondRun = runTool(shape, params, {frame});
        QVERIFY(firstRun.ok() && secondRun.ok());
        QCOMPARE(secondRun.pose->dX, firstRun.pose->dX);
        QCOMPARE(secondRun.pose->dY, firstRun.pose->dY);
        QCOMPARE(secondRun.pose->dAngleDeg, firstRun.pose->dAngleDeg);
        // 20261122 ZJH 框挪了 6 像素：训练区域里的图不一样了，重新算
        s_listLog.clear();
        ParamSet moved = boxParams(shape, 451, 305, 230, 130, 15);
        QVERIFY(trainOn(shape, moved, frame).ok());
        QVERIFY(s_listLog.filter(strAsked).size() >= 1);
    }

    // 20261119 ZJH 现场抓错的情形：件转出了角度范围，范围里只剩一条长亮线（轮廓分数照样高）——
    // 灰度相似度低于下限要报没找到，不能报 OK；把最低灰度相似度设 0 就不查（照旧会认到长线上）
    void shapeRejectsLookAlike() {
        // 20261119 ZJH 标记：灰带（像现场圆环上的那条暗带）里一条短亮线；干扰：暗底上一条很长的亮线
        const auto mark = [](double dAngle) {
            return QList<Bar>{
                {300, 200, 110, 26, dAngle, 90}, {300, 200, 60, 6, dAngle, 220}, {450, 420, 700, 6, 0, 220}};
        };
        ShapeTool shape;
        ParamSet params = boxParams(shape, 300, 200, 90, 40, 10, 0.5);
        const Deadline deadline(10000);
        const ToolContext ctx{{drawBars(mark(0))}, nullptr, {}, 1, deadline, {}, 100, 1};
        QVERIFY(shape.doAction("train", ctx, params, {}).ok());
        // 20261119 ZJH 标记转了 90°（出了 ±10° 的范围），长亮线还在
        const Frame frameTurned = drawBars(mark(90));
        const ToolResult rejected = runTool(shape, params, {frameTurned});
        QCOMPARE(rejected.nStatus, tool_status::s_nNotFound);
        QVERIFY2(rejected.strReason.contains(QStringLiteral("灰度不像")), qPrintable(rejected.strReason));
        // 20261120 ZJH 不查灰度：去掉「自动调参」的勾（勾着时灰度门槛是训练时自动定的）、最低灰度相似度设 0，重新训练
        ParamSet paramsNoCheck = boxParams(shape, 300, 200, 90, 40, 10, 0.5);
        paramsNoCheck.set("autoTune", JsonNode::boolean(false));
        paramsNoCheck.set("minCorr", JsonNode::number(0));
        QVERIFY(shape.doAction("train", ctx, paramsNoCheck, {}).ok());
        const ToolResult lookAlike = runTool(shape, paramsNoCheck, {frameTurned});
        QVERIFY(lookAlike.ok());  // 20261119 ZJH 不查灰度：认到长线上（这就是要防的）
        QVERIFY(std::abs(lookAlike.pose->dY - 420) < 5);
        // 20261119 ZJH 真的那个：照常 OK
        const ToolResult good = runTool(shape, params, {ctx.images.first()});
        QVERIFY2(good.ok(), qPrintable(good.strReason));
        QVERIFY(std::hypot(good.pose->dX - 300, good.pose->dY - 200) < 0.1);
    }

    // 20261119 ZJH 转 180° 一样的标记（一条亮带）：角度范围 ±180 时输出角度规整到离 0 最近的周期，不在 ±180 之间乱跳
    void shapeSymmetricAngle() {
        ShapeTool shape;
        ParamSet params = boxParams(shape, 450, 290, 160, 60, 180);
        const Deadline deadline(10000);
        const ToolContext ctx{{drawBars({{450, 290, 120, 24, 0, 220}})}, nullptr, {}, 1, deadline, {}, 100, 1};
        QVERIFY(shape.doAction("train", ctx, params, {}).ok());
        QCOMPARE(params.number("symDeg"), 180.0);
        for (const double dAngle : {170.0, -165.0, 12.0}) {
            const ToolResult found = runTool(shape, params, {drawBars({{450, 290, 120, 24, dAngle, 220}})});
            QVERIFY2(found.ok(), qPrintable(found.strReason));
            const double dExpected = dAngle - 180.0 * std::round(dAngle / 180.0);  // 20261119 ZJH 规整后的角度
            QVERIFY2(std::abs(found.pose->dAngleDeg - dExpected) < 0.1,
                     qPrintable(QStringLiteral("%1 -> %2").arg(dAngle).arg(found.pose->dAngleDeg)));
        }
        // 20261119 ZJH 不对称的（一头多个亮点）：不规整
        ParamSet paramsT = boxParams(shape, 450, 290, 160, 60, 180);
        const ToolContext ctxT{
            {drawBars({{450, 290, 120, 24, 0, 220}}, {{500, 290, 18, 30}})}, nullptr, {}, 1, deadline, {}, 100, 1};
        QVERIFY(shape.doAction("train", ctxT, paramsT, {}).ok());
        QCOMPARE(paramsT.number("symDeg"), 0.0);
    }

    // 20261120 ZJH 对称的标记（横条）旁边有不对称的东西（表盘那一侧亮）：件整圈转时按框外一圈分头尾，角度给真的；
    // 角度范围小也测得出对称，头尾转出范围报没找到；运行时框外也分不出：报没找到；
    // 训练时框外就对称：照旧规整（见 shapeSymmetricAngle）
    void shapeSymmetricHead() {
        // 20261120 ZJH 横条在 (450, 290)，转 dAngle；亮的“表盘”在横条下方 80 像素（训练框外），跟着一起转
        const auto watch = [](double dAngle) {
            const double dRad = dAngle * M_PI / 180.0;
            return drawBars({{450 + 80 * std::sin(dRad), 290 + 80 * std::cos(dRad), 260, 60, dAngle, 140},
                             {450, 290, 120, 24, dAngle, 220}});
        };
        ShapeTool shape;
        ParamSet params = boxParams(shape, 450, 290, 160, 60, 180);
        params.set("origin", JsonNode::object({{"x", JsonNode::number(500)}, {"y", JsonNode::number(290)}}));
        const ToolResult trained = trainOn(shape, params, watch(0));
        QVERIFY2(trained.ok(), qPrintable(trained.strReason));
        QCOMPARE(params.number("symDeg"), 180.0);
        QVERIFY(!params.models().value("hdg").isEmpty());
        QVERIFY2(trained.strReason.contains(QStringLiteral("分头尾")), qPrintable(trained.strReason));
        for (const double dAngle : {170.0, -165.0, 12.0, 95.0, -100.0, 180.0}) {
            const ToolResult found = runTool(shape, params, {watch(dAngle)});
            QVERIFY2(found.ok(), qPrintable(QStringLiteral("%1°：%2").arg(dAngle).arg(found.strReason)));
            const double dDiff = std::remainder(found.pose->dAngleDeg - dAngle, 360.0);
            // 20261120 ZJH 定位点 = 中心 + 真实角度下的 (50, 0)
            const double dRad = dAngle * M_PI / 180.0;
            const double dEx = 450 + 50 * std::cos(dRad), dEy = 290 - 50 * std::sin(dRad);
            QVERIFY2(std::abs(dDiff) < 0.1 && std::hypot(found.pose->dX - dEx, found.pose->dY - dEy) < 0.2,
                     qPrintable(QStringLiteral("%1°：找到 %2° (%3, %4)，应为 (%5, %6)")
                                    .arg(dAngle)
                                    .arg(found.pose->dAngleDeg)
                                    .arg(found.pose->dX)
                                    .arg(found.pose->dY)
                                    .arg(dEx)
                                    .arg(dEy)));
            QVERIFY(found.pose->dAngleDeg >= -180.0 - 1e-6 && found.pose->dAngleDeg <= 180.0 + 1e-6);
        }
        // 20261120 ZJH 框没套正（框中心偏横条中心 9 像素、3 像素）：照样测得出对称、分得出头尾
        ShapeTool shapeOff;
        ParamSet off = boxParams(shapeOff, 459, 293, 160, 60, 180);
        QVERIFY(trainOn(shapeOff, off, watch(0)).ok());
        QCOMPARE(off.number("symDeg"), 180.0);
        const ToolResult offFound = runTool(shapeOff, off, {watch(170)});
        QVERIFY2(
            offFound.ok() && std::abs(offFound.pose->dAngleDeg - 170) < 0.1,
            qPrintable(
                QStringLiteral("%1 %2").arg(offFound.strReason).arg(offFound.pose ? offFound.pose->dAngleDeg : 0)));
        // 20261120 ZJH 角度范围只有 ±15°（缺省）：照样测得出对称；转 5° 的找到，转了 181° 的头尾在范围外，
        // 报没找到（以前横条按 1° 对上、报成功）
        ShapeTool shapeNarrow;
        ParamSet narrow = boxParams(shapeNarrow, 450, 290, 160, 60, 15);
        QVERIFY(trainOn(shapeNarrow, narrow, watch(0)).ok());
        QCOMPARE(narrow.number("symDeg"), 180.0);
        const ToolResult small = runTool(shapeNarrow, narrow, {watch(5)});
        QVERIFY2(small.ok() && std::abs(small.pose->dAngleDeg - 5) < 0.1, qPrintable(small.strReason));
        const ToolResult over = runTool(shapeNarrow, narrow, {watch(181)});
        QCOMPARE(over.nStatus, tool_status::s_nNotFound);
        QVERIFY2(over.strReason.contains(QStringLiteral("超出角度范围")), qPrintable(over.strReason));
        // 20261120 ZJH 框外的亮区去掉（框外也对称）：运行时分不出，报没找到
        const ToolResult bare = runTool(shape, params, {drawBars({{450, 290, 120, 24, 30, 220}})});
        QCOMPARE(bare.nStatus, tool_status::s_nNotFound);
        QVERIFY2(bare.strReason.contains(QStringLiteral("分不出头尾")), qPrintable(bare.strReason));
    }

    // 20261127 ZJH 测不测得出对称不该看金字塔用了几层。层数多的时候（手填的；或者训练时机器忙，量出来的“找一次要多久”
    // 虚高，提速那一步多挑了几层），转 180° 的那个候选在金字塔上层就被淘汰，以前测不出对称，也不报，
    // 后面头尾可能认反。同一个横条，层数从 4 到 8 都要测得出转半圈一个样
    void shapeSymmetricManyLevels() {
        // 20261127 ZJH 和 shapeSymmetricHead 同一张图：横条在 (450, 290)，下方框外有亮的“表盘”
        const Frame frameTrain = drawBars({{450, 370, 260, 60, 0, 140}, {450, 290, 120, 24, 0, 220}});
        for (const int nLevels : {4, 5, 6, 7, 8}) {
            ShapeTool shape;
            ParamSet params = boxParams(shape, 450, 290, 160, 60, 180);
            params.set("autoTune", JsonNode::boolean(false));  // 20261127 ZJH 手填层数要去掉自动调参
            params.set("numLevels", JsonNode::number(nLevels));
            const ToolResult trained = trainOn(shape, params, frameTrain);
            QVERIFY2(trained.ok(), qPrintable(QStringLiteral("%1 层：%2").arg(nLevels).arg(trained.strReason)));
            QVERIFY2(params.number("symDeg") == 180.0, qPrintable(QStringLiteral("%1 层：对称周期 %2，应为 180。%3")
                                                                      .arg(nLevels)
                                                                      .arg(params.number("symDeg"))
                                                                      .arg(trained.strReason)));
        }
    }

    // 20261127 ZJH 训练里自动挑层数、提速都按“找一次要多久”做决定，量的是墙上钟；运行时每次最多找多久也是照训练时
    // 量的用时定的。机器同时在忙别的时量出来虚高几十上百倍，同一张图训练出的层数就不一样（待确认 M9）。
    // 训练、运行期间都要把本进程优先级提到“高”（别的普通优先级的程序抢不到核），完了改回去——只提训练不提运行的话，
    // 训练量的是“没人抢”的用时，运行却被别的程序拖着，机器一忙就全超时
    void shapePriorityWhileTimed() {
        const Frame frameTrain = drawBars({{450, 370, 260, 60, 0, 140}, {450, 290, 120, 24, 0, 220}});
        ShapeTool shape;
        ParamSet params = boxParams(shape, 450, 290, 160, 60, 180);
        const bool bWasHigh = TimingPriority::active();  // 20261127 ZJH 跑用例的进程本来是不是就高（一般不是）
        const int nBefore = TimingPriority::uses();
        const ToolResult trained = trainOn(shape, params, frameTrain);
        QVERIFY2(trained.ok(), qPrintable(trained.strReason));
        const int nAfterTrain = TimingPriority::uses();
        QVERIFY(nAfterTrain > nBefore);                // 20261127 ZJH 训练提了（训练里自己试找时再进几次不管）
        QCOMPARE(TimingPriority::active(), bWasHigh);  // 20261127 ZJH 训练完改回原来的
        const ToolResult result = runTool(shape, params, {frameTrain});
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY(TimingPriority::uses() > nAfterTrain);  // 20261127 ZJH 运行也提
        QCOMPARE(TimingPriority::active(), bWasHigh);   // 20261127 ZJH 运行完改回原来的
    }

    // 20261119 ZJH 换成另一品种的图全部找不到；曝光 0.5、1.5 倍仍找到
    void shapeOtherProductAndExposure() {
        ShapeTool shape;
        const ParamSet params = trainedShape(shape);
        for (quint64 i = 1; i <= 20; ++i) {
            const ShotImages images{frameOf(synthSeriesParams(series(50, 10, "φ12 大件"), i))};
            const ToolResult result = runTool(shape, params, images);
            QCOMPARE(result.nStatus, tool_status::s_nNotFound);
        }
        for (double dExposure : {0.5, 1.5}) {
            SynthSeries s = series(30, 5);
            s.dExposure = dExposure;
            for (quint64 i = 1; i <= 10; ++i) {
                const ToolResult result = runTool(shape, params, {frameOf(synthSeriesParams(s, i))});
                QVERIFY2(result.ok(), qPrintable(QStringLiteral("曝光 %1：%2").arg(dExposure).arg(result.strReason)));
            }
        }
    }

    // 20261119 ZJH 轮廓匹配的失败路径：未训练、别的品种复制来的、无图、图尺寸不对、搜索范围出图
    // （搜索范围一部分出图时裁到图内照找；整个在图外才报 −105）
    void shapeFailures() {
        ShapeTool shape;
        const ShotImages images{frameOf(nominal())};
        ParamSet untrained(JsonNode::object(), shape.params());
        QCOMPARE(runTool(shape, untrained, images).nStatus, tool_status::s_nNotTrained);
        ParamSet params = trainedShape(shape);
        ParamSet copied = params;  // 20261119 ZJH 复制品种：模板还在，标为未训练
        copied.set("trained", JsonNode::boolean(false));
        const ToolResult resultCopied = runTool(shape, copied, images);
        QCOMPARE(resultCopied.nStatus, tool_status::s_nNotTrained);
        QVERIFY(resultCopied.strReason.contains(QStringLiteral("别的品种")));
        QCOMPARE(runTool(shape, params, {}).nStatus, tool_status::s_nNoImage);
        SynthParams small = nominal();
        small.nWidth = 800;
        QCOMPARE(runTool(shape, params, {frameOf(small)}).nStatus, tool_status::s_nBadImage);
        const auto searchAt = [&](double dX, double dW) {
            params.set("search", JsonNode::object({{"x", JsonNode::number(dX)},
                                                   {"y", JsonNode::number(290)},
                                                   {"w", JsonNode::number(dW)},
                                                   {"h", JsonNode::number(400)}}));
        };
        searchAt(880, 100);  // 20261119 ZJH 一部分出图、件不在里面：裁到图内照找，没找到
        QCOMPARE(runTool(shape, params, images).nStatus, tool_status::s_nNotFound);
        searchAt(700, 1000);  // 20261119 ZJH 一部分出图、件在里面：找得到
        QVERIFY(runTool(shape, params, images).ok());
        searchAt(1500, 100);  // 20261119 ZJH 整个在图外
        const ToolResult resultOut = runTool(shape, params, images);
        QCOMPARE(resultOut.nStatus, tool_status::s_nOutOfImage);
        QVERIFY(resultOut.strReason.contains(QStringLiteral("图外")));
    }

    // 20261119 ZJH 找圆跟随定位：直径、圆心误差在精度内；“套到孔上”能从粗位置套上
    void circleFollow() {
        ShapeTool shape;
        const ParamSet shapeParams = trainedShape(shape);
        CircleTool circle;
        ParamSet params(JsonNode::object({{"frame", JsonNode::string("tool:5")},
                                          {"cx", JsonNode::number(60)},
                                          {"cy", JsonNode::number(0)},
                                          {"rIn", JsonNode::number(30)},
                                          {"rOut", JsonNode::number(50)}}),
                        circle.params());
        double dMaxD = 0, dMaxC = 0;
        for (quint64 i = 1; i <= 30; ++i) {
            SynthSeries s = series(50, 10);
            s.dGoodSpread = 2;  // 20261119 ZJH 孔径变化大一点，看是不是真量出来的
            SynthTruth truth;
            const ShotImages images{frameOf(synthSeriesParams(s, i), &truth)};
            const ToolResult loc = runTool(shape, shapeParams, images);
            QVERIFY(loc.ok());
            const ToolResult result = runTool(circle, params, images, loc.pose);
            QVERIFY2(result.ok(), qPrintable(result.strReason));
            dMaxD = std::max(dMaxD, std::abs(item(result, "diameter") - truth.dHoleDiameter));
            dMaxC = std::max(
                dMaxC, std::hypot(item(result, "centerX") - truth.dHoleX, item(result, "centerY") - truth.dHoleY));
        }
        qInfo() << "找圆最大误差：直径" << dMaxD << "px，圆心" << dMaxC << "px";
        QVERIFY2(dMaxD <= 0.1, qPrintable(QString::number(dMaxD)));
        QVERIFY2(dMaxC <= 0.1, qPrintable(QString::number(dMaxC)));
        // 20261119 ZJH 套到孔上：从件中心出发
        ParamSet rough(JsonNode::object(), circle.params());
        const ShotImages images{frameOf(nominal())};
        const ToolResult snapped = act(circle, "snap", rough, images);
        QVERIFY2(snapped.ok(), qPrintable(snapped.strReason));
        QVERIFY(std::abs(item(snapped, "diameter") - 80) <= 0.1);
        // 20261119 ZJH 失败：无图、出图、找不到
        QCOMPARE(runTool(circle, params, {}).nStatus, tool_status::s_nNoImage);
        // 20261120 ZJH 圆环整个在图外：出图；一部分在图外：出图那几把跳过，剩下的不够才报没找到，并说有几把在图外
        ParamSet outside(JsonNode::object({{"cx", JsonNode::number(-500)}, {"cy", JsonNode::number(10)}}),
                         circle.params());
        QCOMPARE(runTool(circle, outside, images).nStatus, tool_status::s_nOutOfImage);
        ParamSet corner(JsonNode::object({{"cx", JsonNode::number(10)}, {"cy", JsonNode::number(10)}}),
                        circle.params());
        const ToolResult cornerRun = runTool(circle, corner, images);
        QCOMPARE(cornerRun.nStatus, tool_status::s_nNotFound);
        QVERIFY2(cornerRun.strReason.contains(QStringLiteral("图外")), qPrintable(cornerRun.strReason));
        ParamSet nothing(JsonNode::object({{"cx", JsonNode::number(100)}, {"cy", JsonNode::number(100)}}),
                         circle.params());
        QCOMPARE(runTool(circle, nothing, images).nStatus, tool_status::s_nNotFound);
    }

    // 20261119 ZJH 卡尺跟随定位量亮边宽度；单边位置；候选边多于两条时选最强一对；曲线数据
    void caliperFollow() {
        ShapeTool shape;
        const ParamSet shapeParams = trainedShape(shape);
        CaliperTool caliper;
        // 20261119 ZJH 亮边在件坐标 u = −150 ~ −124，取 v = −60 避开孔
        ParamSet params(JsonNode::object({{"frame", JsonNode::string("tool:5")},
                                          {"x", JsonNode::number(-137)},
                                          {"y", JsonNode::number(-60)},
                                          {"angle", JsonNode::number(0)},
                                          {"halfLen", JsonNode::number(30)}}),
                        caliper.params());
        double dMaxW = 0;
        for (quint64 i = 1; i <= 30; ++i) {
            SynthSeries s = series(50, 10);
            s.dGoodSpread = 2;
            SynthTruth truth;
            const ShotImages images{frameOf(synthSeriesParams(s, i), &truth)};
            const ToolResult loc = runTool(shape, shapeParams, images);
            const ToolResult result = runTool(caliper, params, images, loc.pose);
            QVERIFY2(result.ok(), qPrintable(result.strReason));
            dMaxW = std::max(dMaxW, std::abs(item(result, "width") - truth.dEdgeWidth));
            QCOMPARE(result.listEdgeChosen.size(), 2);
            QVERIFY(result.listProfile.size() >= 60);
        }
        qInfo() << "卡尺宽度最大误差" << dMaxW << "px";
        QVERIFY2(dMaxW <= 0.1, qPrintable(QString::number(dMaxW)));
        // 20261119 ZJH 单边：卡尺中心放在左边框上，位置应接近 0
        const ShotImages images{frameOf(nominal())};
        ParamSet single(JsonNode::object({{"x", JsonNode::number(300)},
                                          {"y", JsonNode::number(230)},
                                          {"mode", JsonNode::string("single")},
                                          {"halfLen", JsonNode::number(10)}}),
                        caliper.params());
        const ToolResult resultSingle = runTool(caliper, single, images);
        QVERIFY2(resultSingle.ok(), qPrintable(resultSingle.strReason));
        QVERIFY2(std::abs(item(resultSingle, "position")) <= 0.1,
                 qPrintable(QString::number(item(resultSingle, "position"))));
        // 20261119 ZJH 长卡尺横穿整件：三条边，选最强的一对（亮边），不选整件
        ParamSet longCal(
            JsonNode::object(
                {{"x", JsonNode::number(450)}, {"y", JsonNode::number(230)}, {"halfLen", JsonNode::number(200)}}),
            caliper.params());
        const ToolResult resultLong = runTool(caliper, longCal, images);
        QVERIFY(resultLong.listEdgeCandidates.size() >= 3);
        QVERIFY2(std::abs(item(resultLong, "width") - 26) <= 0.1,
                 qPrintable(QString::number(item(resultLong, "width"))));
        // 20261119 ZJH 自动找最强边对：从图中心出发压到亮边上
        ParamSet autoCal(JsonNode::object(), caliper.params());
        const ToolResult resultAuto = act(caliper, "autopair", autoCal, images);
        QVERIFY2(resultAuto.ok(), qPrintable(resultAuto.strReason));
        QVERIFY2(std::abs(item(resultAuto, "width") - 26) <= 0.1,
                 qPrintable(QString::number(item(resultAuto, "width"))));
        // 20261119 ZJH 失败：出图、找不到（背景上）
        ParamSet outside(JsonNode::object({{"x", JsonNode::number(5)}, {"y", JsonNode::number(5)}}), caliper.params());
        QCOMPARE(runTool(caliper, outside, images).nStatus, tool_status::s_nOutOfImage);
        ParamSet blank(JsonNode::object({{"x", JsonNode::number(100)}, {"y", JsonNode::number(60)}}), caliper.params());
        QCOMPARE(runTool(caliper, blank, images).nStatus, tool_status::s_nNotFound);
    }

    // 20261122 ZJH 测距：两把卡尺各量一条边，量沿第一把卡尺方向的那一段。亮带左边 x=300、右边 x=326，第二把卡尺
    // 往下错开 10 像素（直线距离 27.86，沿卡尺方向 26）；卡尺给出采用的边点和方向；标定横竖不一样时按毫米算准；
    // 没选卡尺、选的不在前面、卡尺没量到边都明确报
    void distanceAlongCaliper() {
        CaliperTool caliper;
        const ShotImages images{frameOf(nominal())};
        const auto make = [&](double dX, double dY, const char* pPolarity) {
            return ParamSet(JsonNode::object({{"x", JsonNode::number(dX)},
                                              {"y", JsonNode::number(dY)},
                                              {"halfLen", JsonNode::number(10)},
                                              {"mode", JsonNode::string("single")},
                                              {"polarity", JsonNode::string(pPolarity)}}),
                            caliper.params());
        };
        const ToolResult resultA = runTool(caliper, make(300, 230, "light"), images);
        const ToolResult resultB = runTool(caliper, make(326, 240, "dark"), images);
        QVERIFY2(resultA.ok() && resultB.ok(), qPrintable(resultA.strReason + resultB.strReason));
        // 20261122 ZJH 卡尺给出采用的边点（图上）和卡尺方向
        QVERIFY(resultA.measured && resultB.measured);
        QVERIFY2(std::abs(resultA.measured->dX - 300) <= 0.1 && std::abs(resultA.measured->dY - 230) <= 0.1,
                 qPrintable(QStringLiteral("(%1, %2)").arg(resultA.measured->dX).arg(resultA.measured->dY)));
        QCOMPARE(resultA.measured->dAngleDeg, 0.0);
        // 20261122 ZJH 边对：给两条边的中点
        ParamSet pairCal(
            JsonNode::object(
                {{"x", JsonNode::number(313)}, {"y", JsonNode::number(230)}, {"halfLen", JsonNode::number(30)}}),
            caliper.params());
        const ToolResult resultPair = runTool(caliper, pairCal, images);
        QVERIFY(resultPair.ok() && resultPair.measured);
        QVERIFY2(std::abs(resultPair.measured->dX - 313) <= 0.1, qPrintable(QString::number(resultPair.measured->dX)));
        const QList<ToolRun> listEarlier{{3, "caliper", "卡尺", resultA}, {4, "caliper", "卡尺2", resultB}};
        DistanceTool distance;
        ParamSet params(
            JsonNode::object({{"caliperA", JsonNode::string("tool:3")}, {"caliperB", JsonNode::string("tool:4")}}),
            distance.params());
        const ToolResult measured = runTool(distance, params, {}, {}, listEarlier);
        QVERIFY2(measured.ok(), qPrintable(measured.strReason));
        QVERIFY2(std::abs(item(measured, "distance") - 26) <= 0.1,
                 qPrintable(QString::number(item(measured, "distance"))));
        // 20261122 ZJH 图上缺省画“线段”：量的那一段（第一条线从 A 的边点画到投影处，长 26）
        QVERIFY(!measured.listGraphics.isEmpty());
        QCOMPARE(measured.listGraphics.first().eKind, Graphic::Kind::Line);
        QVERIFY(std::abs(QLineF(measured.listGraphics.first().pt1, measured.listGraphics.first().pt2).length() - 26) <=
                0.2);
        // 20261122 ZJH 标定横 0.02、竖 0.04 mm/px：沿横向量 26 px = 0.52 mm；判定按横竖平均（0.03）换算，换出来要正好 0.52
        const Calib calib{0.02, 0.04};
        const ToolResult measuredMm = runTool(distance, params, {}, {}, listEarlier, calib);
        QVERIFY(measuredMm.ok());
        ItemValue itemMm;
        for (const ItemValue& value : measuredMm.listItems) {
            if (value.strKey == QStringLiteral("distance")) {
                itemMm = value;
            }
        }
        QString strUnit;
        const double dMm = JudgeTool::convert(itemMm, calib, 1, 0, strUnit);
        QVERIFY2(std::abs(dMm - 0.52) <= 0.002, qPrintable(QString::number(dMm)));
        QCOMPARE(strUnit, QStringLiteral("mm"));
        // 20261122 ZJH 失败：没选、选的不在前面、卡尺没量到边
        ParamSet unset(JsonNode::object({{"caliperB", JsonNode::string("tool:4")}}), distance.params());
        const ToolResult resultUnset = runTool(distance, unset, {}, {}, listEarlier);
        QCOMPARE(resultUnset.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(resultUnset.strReason.contains(QStringLiteral("还没选")), qPrintable(resultUnset.strReason));
        ParamSet missing(
            JsonNode::object({{"caliperA", JsonNode::string("tool:3")}, {"caliperB", JsonNode::string("tool:9")}}),
            distance.params());
        const ToolResult resultMissing = runTool(distance, missing, {}, {}, listEarlier);
        QCOMPARE(resultMissing.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(resultMissing.strReason.contains(QStringLiteral("前面")), qPrintable(resultMissing.strReason));
        const QList<ToolRun> listFailed{
            {3, "caliper", "卡尺", resultA},
            {4, "caliper", "卡尺2", ToolResult::failure(tool_status::s_nNotFound, QStringLiteral("没找到边"))}};
        const ToolResult resultFailed = runTool(distance, params, {}, {}, listFailed);
        QCOMPARE(resultFailed.nStatus, tool_status::s_nNotFound);
        QVERIFY2(resultFailed.strReason.contains(QStringLiteral("卡尺2")), qPrintable(resultFailed.strReason));
    }

    // 20261122 ZJH 卡尺找到的边画成线段还是直线（用户 2026-11-22 要）：缺省线段，横跨卡尺宽度；选直线时沿边的方向
    // （和卡尺方向垂直）贯穿整张图；只改画法，量出来的数不变；不认识的值明确报
    void caliperEdgeAsLine() {
        CaliperTool caliper;
        const ShotImages images{frameOf(nominal())};
        ParamSet params(JsonNode::object({{"x", JsonNode::number(300)},
                                          {"y", JsonNode::number(230)},
                                          {"halfLen", JsonNode::number(10)},
                                          {"width", JsonNode::number(10)},
                                          {"mode", JsonNode::string("single")}}),
                        caliper.params());
        const ToolResult segment = runTool(caliper, params, images);
        QVERIFY2(segment.ok(), qPrintable(segment.strReason));
        QCOMPARE(segment.listGraphics.size(), 1);
        const Graphic& mark = segment.listGraphics.first();
        QVERIFY2(std::abs(QLineF(mark.pt1, mark.pt2).length() - 18) <= 0.01,  // 20261122 ZJH 宽 10 两边各多出 4
                 qPrintable(QString::number(QLineF(mark.pt1, mark.pt2).length())));
        params.set("edgeDisplay", JsonNode::string("line"));
        const ToolResult asLine = runTool(caliper, params, images);
        QVERIFY(asLine.ok());
        QCOMPARE(item(asLine, "position"), item(segment, "position"));
        const Graphic& line = asLine.listGraphics.first();
        // 20261122 ZJH 卡尺横着量，边是竖的：x 不变（≈300），从图顶画到图底
        QVERIFY2(std::abs(line.pt1.x() - 300) <= 0.1 && std::abs(line.pt2.x() - 300) <= 0.1,
                 qPrintable(QStringLiteral("%1 %2").arg(line.pt1.x()).arg(line.pt2.x())));
        QVERIFY2(std::min(line.pt1.y(), line.pt2.y()) <= 0.5 &&
                     std::max(line.pt1.y(), line.pt2.y()) >= images.first().image.height() - 1.5,
                 qPrintable(QStringLiteral("%1 %2").arg(line.pt1.y()).arg(line.pt2.y())));
        // 20261122 ZJH 边对：两条边都画成直线
        ParamSet pair(JsonNode::object({{"x", JsonNode::number(313)},
                                        {"y", JsonNode::number(230)},
                                        {"halfLen", JsonNode::number(30)},
                                        {"edgeDisplay", JsonNode::string("line")}}),
                      caliper.params());
        const ToolResult pairLine = runTool(caliper, pair, images);
        QVERIFY(pairLine.ok());
        QCOMPARE(pairLine.listGraphics.size(), 2);
        for (const Graphic& edge : pairLine.listGraphics) {
            QVERIFY(QLineF(edge.pt1, edge.pt2).length() >= images.first().image.height() - 2);
        }
        params.set("edgeDisplay", JsonNode::string("curve"));
        QCOMPARE(runTool(caliper, params, images).nStatus, tool_status::s_nCalcFailed);
    }

    // 20261122 ZJH 取点数（用户 2026-11-22 要：单个卡尺有找偏的风险，一个卡尺里取多个点）：卡尺宽度分成 N 段各取一个边点，
    // 稳健拟合成一条边，位置取这条边和卡尺中线的交点。边上贴一块更亮的东西（只落在 2 把小卡尺里）：
    // 那 2 个点被剔掉，位置仍在真边上；每个边点画一个小十字；边点数缺省不判；卡尺数 1 和原来一样
    void caliperMultiPoint() {
        CaliperTool caliper;
        // 20261122 ZJH 竖着的亮带 x 300 ~ 326；左边 y 318 ~ 342 贴一块更亮的方块（x 291 ~ 297，在卡尺 288 ~ 312 里），
        // 正好盖住 6 段里的最后 2 段（y 320 ~ 340），这 2 段取到的是亮块的边（x 291）
        const ShotImages images{drawBars({{313, 290, 26, 400, 0, 220}, {294, 330, 6, 24, 0, 255}})};
        const auto make = [&](int nCalipers) {
            return ParamSet(JsonNode::object({{"x", JsonNode::number(300)},
                                              {"y", JsonNode::number(310)},
                                              {"halfLen", JsonNode::number(12)},
                                              {"width", JsonNode::number(60)},
                                              {"mode", JsonNode::string("single")},
                                              {"pointCount", JsonNode::number(nCalipers)}}),
                            caliper.params());
        };
        const ToolResult multi = runTool(caliper, make(6), images);
        QVERIFY2(multi.ok(), qPrintable(multi.strReason));
        QVERIFY2(std::abs(item(multi, "position")) <= 0.15, qPrintable(QString::number(item(multi, "position"))));
        QCOMPARE(item(multi, "points"), 4.0);  // 20261122 ZJH 6 段都取到了点，偏到亮块上的 2 个自动剔掉，4 个参与计算
        QVERIFY(multi.measured && std::abs(multi.measured->dX - 300) <= 0.15);
        int nCrosses = 0;  // 20261122 ZJH 每个边点一个小十字
        for (const Graphic& graphic : multi.listGraphics) {
            nCrosses += graphic.eKind == Graphic::Kind::Cross ? 1 : 0;
        }
        QCOMPARE(nCrosses, 6);
        // 20261122 ZJH 自动剔掉的 2 个画红
        int nAutoRed = 0;
        for (const Graphic& graphic : multi.listGraphics) {
            nAutoRed += graphic.eKind == Graphic::Kind::Cross && !graphic.bOk ? 1 : 0;
        }
        QCOMPARE(nAutoRed, 2);
        // 20261122 ZJH 边点数是辅助项，缺省不判
        for (const ItemValue& value : multi.listItems) {
            if (value.strKey == QStringLiteral("points")) {
                QVERIFY(!value.bJudgeByDefault);
            }
        }
        // 20261122 ZJH 忽略点数 2（用户 2026-11-22 要：剔除离群点、右栏能设忽略几个）：自动剔完再忽略离拟合边最远的 2 个，
        // 不参与计算的都画成不合格的颜色（看得出哪些点没用）；偏到亮块上的 2 个一定在里面
        ParamSet ignore2 = make(6);
        ignore2.set("ignoreCount", JsonNode::number(2));
        const ToolResult ignored = runTool(caliper, ignore2, images);
        QVERIFY2(ignored.ok(), qPrintable(ignored.strReason));
        QVERIFY2(std::abs(item(ignored, "position")) <= 0.1, qPrintable(QString::number(item(ignored, "position"))));
        int nRed = 0;  // 20261122 ZJH 画成不合格色的点
        int nOff = 0;  // 20261122 ZJH 偏到亮块上的点
        for (const Graphic& graphic : ignored.listGraphics) {
            if (graphic.eKind != Graphic::Kind::Cross) {
                continue;
            }
            nRed += graphic.bOk ? 0 : 1;
            if (graphic.pt1.x() < 297) {
                ++nOff;
                QVERIFY2(!graphic.bOk, "偏到亮块上的点要被忽略");
            }
        }
        QCOMPARE(nRed, 4);  // 20261122 ZJH 自动剔 2 个 + 忽略 2 个
        QCOMPARE(nOff, 2);  // 20261122 ZJH 确实有 2 个点被亮块带偏
        // 20261122 ZJH 忽略得剩不到 2 个点（自动剔完剩 4 个，再忽略 5 个）：明确报
        ParamSet ignoreAll = make(6);
        ignoreAll.set("ignoreCount", JsonNode::number(5));
        const ToolResult resultIgnoreAll = runTool(caliper, ignoreAll, images);
        QCOMPARE(resultIgnoreAll.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(resultIgnoreAll.strReason.contains(QStringLiteral("忽略点数")), qPrintable(resultIgnoreAll.strReason));
        // 20261122 ZJH 取到的点太少（一半以下）：明确报没找到
        const ShotImages blank{drawBars({})};
        const ToolResult none = runTool(caliper, make(6), blank);
        QCOMPARE(none.nStatus, tool_status::s_nNotFound);
        // 20261122 ZJH 边对也能多把：两条边各拟合，宽度 26
        ParamSet pair = make(5);
        pair.set("mode", JsonNode::string("pair"));
        pair.set("x", JsonNode::number(313));
        pair.set("y", JsonNode::number(200));
        pair.set("halfLen", JsonNode::number(30));
        const ToolResult multiPair = runTool(caliper, pair, images);
        QVERIFY2(multiPair.ok(), qPrintable(multiPair.strReason));
        QVERIFY2(std::abs(item(multiPair, "width") - 26) <= 0.15,
                 qPrintable(QString::number(item(multiPair, "width"))));
        // 20261122 ZJH 宽度 10 取 20 个点：每段 0.5 像素，点散、拟合出的边是歪的（用户软件里看到斜线）——明确报，说怎么改
        ParamSet crowded = make(20);
        crowded.set("width", JsonNode::number(10));
        const ToolResult resultCrowded = runTool(caliper, crowded, images);
        QCOMPARE(resultCrowded.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(resultCrowded.strReason.contains(QStringLiteral("宽度")) &&
                     resultCrowded.strReason.contains(QStringLiteral("60")),
                 qPrintable(resultCrowded.strReason));
        // 20261122 ZJH 取点数 1：和原来一模一样（不出边点十字）
        const ToolResult single = runTool(caliper, make(1), images);
        QVERIFY(single.ok());
        QCOMPARE(single.listGraphics.size(), 1);
    }

    // 20261119 ZJH 卡尺极性：亮带左边由暗变亮（x=300）、右边由亮变暗（x=326）；选错极性的明确报没找到
    void caliperPolarity() {
        CaliperTool caliper;
        const ShotImages images{frameOf(nominal())};
        // 20261119 ZJH 造一把卡尺：中心、半长、单边还是边对、极性
        const auto make = [&](double dX, double dHalfLen, const char* pMode, const char* pPolarity) {
            return ParamSet(JsonNode::object({{"x", JsonNode::number(dX)},
                                              {"y", JsonNode::number(230)},
                                              {"halfLen", JsonNode::number(dHalfLen)},
                                              {"mode", JsonNode::string(pMode)},
                                              {"polarity", JsonNode::string(pPolarity)}}),
                            caliper.params());
        };
        // 20261119 ZJH 左边：由暗变亮
        ToolResult result = runTool(caliper, make(300, 10, "single", "light"), images);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY(std::abs(item(result, "position")) <= 0.1);
        result = runTool(caliper, make(300, 10, "single", "dark"), images);
        QCOMPARE(result.nStatus, tool_status::s_nNotFound);
        QVERIFY2(result.strReason.startsWith(QStringLiteral("没找到边：")) &&
                     result.strReason.contains(QStringLiteral("极性")),
                 qPrintable(result.strReason));
        QVERIFY(runTool(caliper, make(300, 10, "single", "any"), images).ok());
        // 20261119 ZJH 右边：由亮变暗
        result = runTool(caliper, make(326, 10, "single", "dark"), images);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY(std::abs(item(result, "position")) <= 0.1);
        result = runTool(caliper, make(326, 10, "single", "light"), images);
        QCOMPARE(result.nStatus, tool_status::s_nNotFound);
        QVERIFY(runTool(caliper, make(326, 10, "single", "any"), images).ok());
        // 20261119 ZJH 边对：亮带宽 26；找暗带找不到
        result = runTool(caliper, make(313, 30, "pair", "light"), images);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY2(std::abs(item(result, "width") - 26) <= 0.1, qPrintable(QString::number(item(result, "width"))));
        result = runTool(caliper, make(313, 30, "pair", "dark"), images);
        QCOMPARE(result.nStatus, tool_status::s_nNotFound);
        QVERIFY2(result.strReason.startsWith(QStringLiteral("没找到边对")), qPrintable(result.strReason));
        result = runTool(caliper, make(313, 30, "pair", "any"), images);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY(std::abs(item(result, "width") - 26) <= 0.1);
    }

    // 20261125 ZJH 找线两条边模式（docs/11 Q13 / Q16 / Q17）：底色（30）→ 灰带（45）→ 亮（210），灰带宽 10 像素；
    // 卡尺从外往里量：外边取从外往里第一条，内边从里往外第一条（或最强），出内边中点到外边线的垂直距离
    void lineGap() {
        LineTool line;
        // 20261125 ZJH 边强度是平滑后的灰度变化率：平滑 1 时 45 的台阶约 18，所以外边强度用 10
        const auto gapAt = [&](double dInnerThreshold, const char* pInnerSelect, double dOuterThreshold = 10) {
            return ParamSet(JsonNode::object({{"measure", JsonNode::string("gap")},
                                              {"x", JsonNode::number(305)},
                                              {"y", JsonNode::number(290)},
                                              {"angle", JsonNode::number(0)},
                                              {"halfLen", JsonNode::number(25)},
                                              {"length", JsonNode::number(160)},
                                              {"calipers", JsonNode::number(12)},
                                              {"polarity", JsonNode::string("light")},
                                              {"threshold", JsonNode::number(dOuterThreshold)},
                                              {"innerThreshold", JsonNode::number(dInnerThreshold)},
                                              {"innerSelect", JsonNode::string(pInnerSelect)},
                                              {"outerLevel", JsonNode::number(0)}}),  // 20261125 ZJH 外边按强度
                            line.params());
        };
        // 20261125 ZJH 灰带 x = 300~310，亮区从 310 起；正着、转 ±0.5° 都是 10
        for (const double dTilt : {0.0, 0.5, -0.5}) {
            const ShotImages images{drawBars({{600, 290, 600, 600, dTilt, 45}, {605, 290, 590, 600, dTilt, 210}})};
            const ToolResult result = runTool(line, gapAt(20, "first"), images);
            QVERIFY2(result.ok(), qPrintable(result.strReason));
            const double dGap = item(result, "gap");
            qInfo() << "两条边转" << dTilt << "°：距离" << dGap;
            QVERIFY2(std::abs(dGap - 10) <= 0.1, qPrintable(QStringLiteral("转 %1°：%2").arg(dTilt).arg(dGap)));
            QCOMPARE(result.listGraphics.size(), 2);  // 20261125 ZJH 两条线都画
            const ItemValue* pGap = itemValueOf(result, "gap");
            QVERIFY(pGap && pGap->bJudgeByDefault);  // 20261125 ZJH 距离缺省要判
            const ItemValue* pAngle = itemValueOf(result, "angle");
            QVERIFY(pAngle && !pAngle->bJudgeByDefault);
        }
        // 20261125 ZJH 外边强度太高（20）：外边 0→45 没量到，把内边当成了外边，报内边太少并提醒这种可能；20261125 ZJH 两条边模式边没取到回“计算失败”（−7，docs/11 Q21：测量失败不算不良件）
        ToolResult result = runTool(line, gapAt(20, "first", 20),
                                    {drawBars({{600, 290, 600, 600, 0, 45}, {605, 290, 590, 600, 0, 210}})});
        QCOMPARE(result.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(result.strReason.contains(QStringLiteral("把内边当成了外边")), qPrintable(result.strReason));
        // 20261125 ZJH 内边弱（45 → 60，只差 15，变化率约 6）：内边强度 20 量不到，明确说是内边；调到 4 就量得到
        const ShotImages weak{drawBars({{600, 290, 600, 600, 0, 45}, {605, 290, 590, 600, 0, 60}})};
        result = runTool(line, gapAt(20, "first"), weak);
        QCOMPARE(result.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(result.strReason.contains(QStringLiteral("内边取到的边太少")), qPrintable(result.strReason));
        result = runTool(line, gapAt(4, "first"), weak);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY2(std::abs(item(result, "gap") - 10) <= 0.15, qPrintable(QString::number(item(result, "gap"))));
        // 20261125 ZJH 亮区里有一道暗线（322~324 灰度 170）：从里往外第一条取到暗线回升处（约 14），最强取到真内边（10）
        const ShotImages darkLine{
            drawBars({{600, 290, 600, 600, 0, 45}, {605, 290, 590, 600, 0, 210}, {323, 290, 2, 600, 0, 170}})};
        result = runTool(line, gapAt(10, "first"), darkLine);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY2(item(result, "gap") > 12, qPrintable(QString::number(item(result, "gap"))));
        result = runTool(line, gapAt(10, "strongest"), darkLine);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY2(std::abs(item(result, "gap") - 10) <= 0.1, qPrintable(QString::number(item(result, "gap"))));
        // 20261125 ZJH 亮区里有纹理（330~334、350~354 两道暗纹）：外边往里下一条取到真内边（10），从里往外第一条取到纹理
        const ShotImages texture{drawBars({{600, 290, 600, 600, 0, 45},
                                           {605, 290, 590, 600, 0, 210},
                                           {332, 290, 4, 600, 0, 150},
                                           {327, 290, 4, 600, 0, 150}})};
        result = runTool(line, gapAt(10, "next"), texture);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY2(std::abs(item(result, "gap") - 10) <= 0.1, qPrintable(QString::number(item(result, "gap"))));
        result = runTool(line, gapAt(10, "first"), texture);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY2(item(result, "gap") > 15, qPrintable(QString::number(item(result, "gap"))));
        // 20261125 ZJH 外边是两级缓坡（底色 30 → 60 在 300、60 → 90 在 304）：下一条取到 304（距离 4）；
        // 内外边最少隔 5 像素就跳过它，取到真内边（310，距离 10）
        const ShotImages ramp{
            drawBars({{600, 290, 600, 600, 0, 60}, {602, 290, 596, 600, 0, 90}, {605, 290, 590, 600, 0, 210}})};
        result = runTool(line, gapAt(4, "next", 4), ramp);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY2(item(result, "gap") < 5, qPrintable(QString::number(item(result, "gap"))));
        ParamSet minGap = gapAt(4, "next", 4);
        minGap.set("minGap", JsonNode::number(5));
        result = runTool(line, minGap, ramp);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY2(std::abs(item(result, "gap") - 10) <= 0.15, qPrintable(QString::number(item(result, "gap"))));
        // 20261125 ZJH 亮到 50%：正好落在台阶正中（单层灰带，30 → 45 → 210，台阶中间灰度 127.5 只在 310 那一步上）
        ParamSet half = gapAt(10, "level");
        half.set("innerLevel", JsonNode::number(50));
        result = runTool(line, half, {drawBars({{600, 290, 600, 600, 0, 45}, {605, 290, 590, 600, 0, 210}})});
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        qInfo() << "亮到 50%：距离" << item(result, "gap");
        QVERIFY2(std::abs(item(result, "gap") - 10) <= 0.2, qPrintable(QString::number(item(result, "gap"))));
        // 20261125 ZJH 灰带分两层（300~305 灰度 60、305~310 灰度 120）：下一条停在两层之间（距离 5）；
        // 亮到几成（85%）取到灰带结束、亮区开始的地方
        const ShotImages twoLayer{
            drawBars({{600, 290, 600, 600, 0, 60}, {602.5, 290, 595, 600, 0, 120}, {605, 290, 590, 600, 0, 210}})};
        result = runTool(line, gapAt(10, "next"), twoLayer);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY2(std::abs(item(result, "gap") - 5) <= 0.3, qPrintable(QString::number(item(result, "gap"))));
        result = runTool(line, gapAt(10, "level"), twoLayer);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        qInfo() << "两层灰带，亮到 85%：距离" << item(result, "gap");
        // 20261125 ZJH 85% 落在 120 → 210 那一步的七成处，比台阶正中偏里约 0.6 像素（定义如此，每件都一样偏）
        QVERIFY2(std::abs(item(result, "gap") - 10.6) <= 0.15, qPrintable(QString::number(item(result, "gap"))));
        // 20261125 ZJH 外边是很弱的一步（底色 30 → 38，变化率约 3，不到外边强度 10）：按强度取会把内边那一步当外边，
        // 量出一个很小的距离（判定下限拦得住）；外边按亮度取（亮过 3%）落在 300，内边亮到 85% 落在 310 偏里一点
        const ShotImages weakOuter{drawBars({{600, 290, 600, 600, 0, 38}, {605, 290, 590, 600, 0, 210}})};
        result = runTool(line, gapAt(10, "level"), weakOuter);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY2(item(result, "gap") < 3, qPrintable(QString::number(item(result, "gap"))));
        ParamSet outerLevel = gapAt(10, "level");
        outerLevel.set("outerLevel", JsonNode::number(3));
        result = runTool(line, outerLevel, weakOuter);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        qInfo() << "外边按亮度：距离" << item(result, "gap");
        QVERIFY2(std::abs(item(result, "gap") - 10.3) <= 0.5, qPrintable(QString::number(item(result, "gap"))));
        // 20261125 ZJH 外边都没有（整片亮）：说是外边
        const ShotImages noOuter{drawBars({{600, 290, 1200, 600, 0, 210}})};
        result = runTool(line, gapAt(20, "first"), noOuter);
        QCOMPARE(result.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(result.strReason.contains(QStringLiteral("外边")), qPrintable(result.strReason));
        // 20261125 ZJH 一条线模式：两边距离这一项不判、无效
        ParamSet one = gapAt(20, "first");
        one.set("measure", JsonNode::string("line"));
        const ShotImages images{drawBars({{600, 290, 600, 600, 0, 45}, {605, 290, 590, 600, 0, 210}})};
        result = runTool(line, one, images);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        const ItemValue* pGap = itemValueOf(result, "gap");
        QVERIFY(pGap && !pGap->bValid && !pGap->bJudgeByDefault);
    }

    // 20261119 ZJH 找线：件的上边，角度与件转角一致、到定位点距离 = 半高
    void lineFollow() {
        ShapeTool shape;
        const ParamSet shapeParams = trainedShape(shape);
        LineTool line;
        ParamSet params(JsonNode::object({{"frame", JsonNode::string("tool:5")},
                                          {"x", JsonNode::number(-40)},
                                          {"y", JsonNode::number(-95)},
                                          {"angle", JsonNode::number(90)},
                                          {"length", JsonNode::number(160)}}),
                        line.params());
        double dMaxA = 0, dMaxD = 0;
        for (quint64 i = 1; i <= 30; ++i) {
            SynthTruth truth;
            const ShotImages images{frameOf(synthSeriesParams(series(50, 10), i), &truth)};
            const ToolResult loc = runTool(shape, shapeParams, images);
            const ToolResult result = runTool(line, params, images, loc.pose);
            QVERIFY2(result.ok(), qPrintable(result.strReason));
            dMaxA = std::max(dMaxA, std::abs(angleDiff(item(result, "angle"), truth.dAngleDeg)));
            dMaxD = std::max(dMaxD, std::abs(item(result, "distance") - 95));
        }
        qInfo() << "找线最大误差：角度" << dMaxA << "°，距离" << dMaxD << "px";
        QVERIFY2(dMaxA <= 0.05, qPrintable(QString::number(dMaxA)));
        QVERIFY2(dMaxD <= 0.1, qPrintable(QString::number(dMaxD)));
    }

    // 20261120 ZJH 卡尺取边规则、取对规则、边数（缺省不判）、没量到边的原因、平滑和选项值校验
    void caliperSelect() {
        CaliperTool caliper;
        const ShotImages images{frameOf(nominal())};
        // 20261120 ZJH 横穿整件的长卡尺：亮带左边 x=300、亮带右边 326、件右边
        const auto longCaliper = [&](const char* pMode) {
            return ParamSet(JsonNode::object({{"x", JsonNode::number(450)},
                                              {"y", JsonNode::number(230)},
                                              {"halfLen", JsonNode::number(200)},
                                              {"mode", JsonNode::string(pMode)}}),
                            caliper.params());
        };
        ParamSet single = longCaliper("single");
        single.set("polarity", JsonNode::string("any"));  // 20261120 ZJH 卡尺缺省只要由暗变亮的边
        single.set("edgeSelect", JsonNode::string("first"));
        ToolResult result = runTool(caliper, single, images);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        const double dFirst = item(result, "position");
        QVERIFY2(std::abs(dFirst + 150) <= 0.1, qPrintable(QString::number(dFirst)));  // 20261120 ZJH 第一条在 x=300
        QVERIFY(item(result, "edgeCount") >= 3);
        const ItemValue* pCount = itemValueOf(result, "edgeCount");
        QVERIFY(pCount && !pCount->bJudgeByDefault);
        single.set("edgeSelect", JsonNode::string("last"));
        result = runTool(caliper, single, images);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY2(item(result, "position") > 100, qPrintable(QString::number(item(result, "position"))));
        // 20261120 ZJH 取对：最靠前的一对是亮带（26），最宽的、最靠后的是整件
        ParamSet pair = longCaliper("pair");
        pair.set("pairSelect", JsonNode::string("first"));
        result = runTool(caliper, pair, images);
        QVERIFY2(result.ok() && std::abs(item(result, "width") - 26) <= 0.1, qPrintable(result.strReason));
        for (const char* pSelect : {"widest", "last"}) {
            pair.set("pairSelect", JsonNode::string(pSelect));
            result = runTool(caliper, pair, images);
            QVERIFY2(result.ok() && item(result, "width") > 200,
                     qPrintable(QStringLiteral("%1：%2").arg(pSelect).arg(item(result, "width"))));
        }
        // 20261120 ZJH 背景上：说灰度变化最大多少、比边强度小
        ParamSet blank(JsonNode::object({{"x", JsonNode::number(100)}, {"y", JsonNode::number(60)}}), caliper.params());
        result = runTool(caliper, blank, images);
        QCOMPARE(result.nStatus, tool_status::s_nNotFound);
        QVERIFY2(result.strReason.contains(QStringLiteral("灰度变化最大")), qPrintable(result.strReason));
        // 20261120 ZJH 平滑超过半长的一半；选项值不认识
        ParamSet sigma(JsonNode::object({{"x", JsonNode::number(300)},
                                         {"y", JsonNode::number(230)},
                                         {"halfLen", JsonNode::number(10)},
                                         {"sigma", JsonNode::number(6)}}),
                       caliper.params());
        result = runTool(caliper, sigma, images);
        QCOMPARE(result.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(result.strReason.contains(QStringLiteral("平滑")), qPrintable(result.strReason));
        single.set("edgeSelect", JsonNode::string("middle"));
        result = runTool(caliper, single, images);
        QCOMPARE(result.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(result.strReason.contains(QStringLiteral("不认识")), qPrintable(result.strReason));
    }

    // 20261128 ZJH 一张图只转一次（docs/11 第 12 节）：同一张图（同一块缓冲，拷出来的 Image 也算）转两回，拿到的是同一份
    // HALCON 图（像素地址一样，没再拷）；内容一样但不是同一块缓冲的图各转各的；原图放掉以后再来新图，拿到的都是新图的
    // 内容（缓冲是 make_shared 建的，缓存条目没清之前这个地址不会分给新图，所以这里测的是“放掉的不会被认成新的”）；
    // 记的张数有上限，超了照样对；几个线程同时转不出错
    void imageConvertedOnce() {
        // 20261128 ZJH HALCON 图第一个像素的地址和值
        const auto pixelOf = [](const HalconCpp::HImage& hoImage) {
            HalconCpp::HString hsType;
            Hlong nW = 0, nH = 0;
            const uchar* pData = static_cast<const uchar*>(hoImage.GetImagePointer1(&hsType, &nW, &nH));
            return std::pair<const uchar*, int>(pData, pData ? pData[0] : -1);
        };
        // 20261128 ZJH 一张 400 × 300、全是这个灰度的图
        const auto flat = [](int nGray) {
            return Image::create(400, 300, PixelFormat::Mono8, [nGray](int, uchar* p, qsizetype nStride) {
                std::memset(p, nGray, static_cast<size_t>(nStride) * 300);
            });
        };
        const Image imgA = flat(10);
        const Image imgCopy = imgA;      // 20261128 ZJH 共享同一块缓冲
        const Image imgTwin = flat(10);  // 20261128 ZJH 内容一样，另一块缓冲
        HalconCpp::HImage hoA1, hoA2, hoCopy, hoTwin;
        QVERIFY(toHImage(imgA, hoA1) && toHImage(imgA, hoA2) && toHImage(imgCopy, hoCopy) && toHImage(imgTwin, hoTwin));
        QCOMPARE(pixelOf(hoA1).second, 10);
        QCOMPARE(pixelOf(hoA1).first, pixelOf(hoA2).first);
        QCOMPARE(pixelOf(hoA1).first, pixelOf(hoCopy).first);
        QVERIFY(pixelOf(hoA1).first != pixelOf(hoTwin).first);
        QVERIFY(pixelOf(hoA1).first != imgA.constData());  // 20261128 ZJH 是 HALCON 自己的拷贝，不是指着原图
        // 20261128 ZJH 原图放掉、再来新图（一张张建、一张张放，分配器多半给回同一个地址）：每次都得是新图的内容
        for (int nGray = 20; nGray < 120; nGray += 5) {
            HalconCpp::HImage hoNew;
            {
                const Image imgNew = flat(nGray);
                QVERIFY(toHImage(imgNew, hoNew));
            }
            QCOMPARE(pixelOf(hoNew).second, nGray);
        }
        // 20261128 ZJH 同时活着 20 张（比记的张数多）：每张转出来都是自己的内容，最早那张再转也对
        QList<Image> listImages;
        for (int i = 0; i < 20; ++i) {
            listImages.append(flat(100 + i));
        }
        for (int nRound = 0; nRound < 2; ++nRound) {
            for (int i = 0; i < 20; ++i) {
                HalconCpp::HImage hoOne;
                QVERIFY(toHImage(listImages[i], hoOne));
                QCOMPARE(pixelOf(hoOne).second, 100 + i);
            }
        }
        // 20261128 ZJH 8 个线程同时转（一半转同一张、一半各转各的）：内容都对
        std::atomic<int> nWrong{0};
        std::vector<std::thread> vecThreads;
        for (int t = 0; t < 8; ++t) {
            vecThreads.emplace_back([&, t] {
                for (int k = 0; k < 200; ++k) {
                    const Image& img = t % 2 == 0 ? imgA : listImages[(t * 3 + k) % 20];
                    const int nWant = t % 2 == 0 ? 10 : 100 + (t * 3 + k) % 20;
                    HalconCpp::HImage hoOne;
                    if (!toHImage(img, hoOne) || pixelOf(hoOne).second != nWant) {
                        ++nWrong;
                    }
                }
            });
        }
        for (std::thread& thread : vecThreads) {
            thread.join();
        }
        QCOMPARE(nWrong.load(), 0);
        // 20261128 ZJH 空图照旧转不了
        HalconCpp::HImage hoNull;
        QVERIFY(!toHImage(Image(), hoNull));
    }

    // 20261127 ZJH 卡尺单边按“亮到几成”取边（用户 2026-11-27 定，docs/11 第 10 节）：沿箭头方向，灰度第一次到
    // “起点那头的暗处 + 几成 ×（终点那头的亮处 − 暗处）”的地方。两条边连成一个坡、中间没有平的一段时，按边强度只找得到
    // 一条边，按亮度 8% 和 85% 能取出坡脚和坡顶两处
    void caliperLevel() {
        CaliperTool caliper;
        // 20261127 ZJH 卡尺中心 (dX, 290)，沿 dAngle 方向量，半长 25、宽 20
        const auto levelAt = [&](double dPercent, const char* pPolarity = "light", double dAngle = 0, double dX = 305) {
            return ParamSet(JsonNode::object({{"x", JsonNode::number(dX)},
                                              {"y", JsonNode::number(290)},
                                              {"angle", JsonNode::number(dAngle)},
                                              {"halfLen", JsonNode::number(25)},
                                              {"width", JsonNode::number(20)},
                                              {"mode", JsonNode::string("single")},
                                              {"polarity", JsonNode::string(pPolarity)},
                                              {"edgeSelect", JsonNode::string("level")},
                                              {"edgeLevel", JsonNode::number(dPercent)}}),
                            caliper.params());
        };
        // 20261127 ZJH 一个台阶（底色 30 → 210，在 x = 310）：亮到 50% 落在台阶正中，位置 = 310 − 305 = 5
        const ShotImages step{drawBars({{605, 290, 590, 600, 0, 210}})};
        ToolResult result = runTool(caliper, levelAt(50), step);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        qInfo() << "台阶，亮到 50%：位置" << item(result, "position");
        QVERIFY2(std::abs(item(result, "position") - 5) <= 0.2, qPrintable(QString::number(item(result, "position"))));
        QVERIFY(result.measured && std::abs(result.measured->dX - 310) <= 0.2);
        QCOMPARE(result.listEdgeChosen.size(), 1);  // 20261127 ZJH 读数条上标出取的那一处
        // 20261127 ZJH 方案里只存了取法、没存几成：按缺省 50
        ParamSet noLevel(JsonNode::object({{"x", JsonNode::number(305)},
                                           {"y", JsonNode::number(290)},
                                           {"halfLen", JsonNode::number(25)},
                                           {"width", JsonNode::number(20)},
                                           {"mode", JsonNode::string("single")},
                                           {"edgeSelect", JsonNode::string("level")}}),
                         caliper.params());
        result = runTool(caliper, noLevel, step);
        QVERIFY2(result.ok() && std::abs(item(result, "position") - 5) <= 0.2, qPrintable(result.strReason));
        // 20261127 ZJH 箭头反过来（从亮往暗量）、极性由亮变暗：是“暗下去 50%”，还是台阶正中；极性选都行自己看两头哪头亮
        for (const char* pPolarity : {"dark", "any"}) {
            result = runTool(caliper, levelAt(50, pPolarity, 180), step);
            QVERIFY2(result.ok(), qPrintable(result.strReason));
            QVERIFY2(std::abs(item(result, "position") + 5) <= 0.2,
                     qPrintable(QStringLiteral("%1：%2").arg(pPolarity).arg(item(result, "position"))));
        }
        result = runTool(caliper, levelAt(50, "any"), step);
        QVERIFY2(result.ok() && std::abs(item(result, "position") - 5) <= 0.2, qPrintable(result.strReason));
        // 20261127 ZJH 评审发现：卡尺中心、半长带小数、卡尺斜着时（图上拖出来的、跟随定位的都是），灰度曲线上的位置换成
        // 图上的点要按 HALCON 曲线的排法算，不然偏 1 像素上下。台阶在 x = 310：亮到 50% 取到的点得落在这条线上，
        // 位置 = 沿箭头从卡尺中心到这条线的距离；正着、反着量时和按边强度取“最强”在同一处
        // （斜着量时台阶被卡尺宽度抹成一段匀坡，“最强”自己就不准，不拿它比）
        for (const double dAngle : {0.0, 30.0, -30.0, 180.0, 150.0}) {
            for (const auto& [dX, dY, dHalfLen] :
                 {std::tuple{305.4, 290.0, 25.3}, std::tuple{305.7, 290.2, 25.9}, std::tuple{305.0, 290.6, 25.5}}) {
                ParamSet byLevel = levelAt(50, "any", dAngle, dX);
                byLevel.set("y", JsonNode::number(dY));
                byLevel.set("halfLen", JsonNode::number(dHalfLen));
                const ToolResult level = runTool(caliper, byLevel, step);
                QVERIFY2(level.ok(), qPrintable(level.strReason));
                const double dTruth = (310 - dX) / std::cos(dAngle * M_PI / 180);  // 20261127 ZJH 沿箭头到台阶多远
                const QString strCase = QStringLiteral("角度 %1 中心 (%2, %3) 半长 %4：亮到 50% 在 %5，该是 %6")
                                            .arg(dAngle)
                                            .arg(dX)
                                            .arg(dY)
                                            .arg(dHalfLen)
                                            .arg(item(level, "position"))
                                            .arg(dTruth);
                QVERIFY2(std::abs(item(level, "position") - dTruth) <= 0.25, qPrintable(strCase));
                QVERIFY2(level.measured && std::abs(level.measured->dX - 310) <= 0.25, qPrintable(strCase));
                if (dAngle == 0.0 || dAngle == 180.0) {
                    ParamSet byEdge = byLevel;
                    byEdge.set("edgeSelect", JsonNode::string("strongest"));
                    const ToolResult edge = runTool(caliper, byEdge, step);
                    QVERIFY2(edge.ok(), qPrintable(edge.strReason));
                    QVERIFY2(std::abs(item(level, "position") - item(edge, "position")) <= 0.2,
                             qPrintable(strCase + QStringLiteral("，最强在 %1").arg(item(edge, "position"))));
                }
            }
        }
        // 20261127 ZJH 一个坡（x = 300 ~ 320，30 → 210，两头缓中间陡，像镜头糊掉的边，中间没有平的一段）：按边强度，
        // 从外往里第一条和从里往外第一条是同一条边（都在坡中间）；亮到 8% 在坡脚（约 303.4）、85% 在坡顶附近（约 315.1）
        QList<Bar> listRamp;
        for (int k = 0; k < 20; ++k) {
            const double dLeft = 300 + k;        // 20261127 ZJH 这一级从哪一列起（一直铺到右边）
            const double dT = (k + 0.5) / 20.0;  // 20261127 ZJH 这一列在坡上的位置（0~1）
            listRamp.append({(dLeft + 900) / 2, 290, 900 - dLeft, 600, 0, 30.0 + 180.0 * dT * dT * (3 - 2 * dT)});
        }
        const ShotImages ramp{drawBars(listRamp)};
        ParamSet first = levelAt(50);
        first.set("edgeSelect", JsonNode::string("first"));
        first.set("threshold", JsonNode::number(5));
        const ToolResult outerByEdge = runTool(caliper, first, ramp);
        ParamSet last = first;
        last.set("edgeSelect", JsonNode::string("last"));
        const ToolResult innerByEdge = runTool(caliper, last, ramp);
        QVERIFY2(outerByEdge.ok() && innerByEdge.ok(), qPrintable(outerByEdge.strReason + innerByEdge.strReason));
        QVERIFY2(std::abs(item(innerByEdge, "position") - item(outerByEdge, "position")) < 1,
                 qPrintable(QStringLiteral("按边强度：%1、%2")
                                .arg(item(outerByEdge, "position"))
                                .arg(item(innerByEdge, "position"))));
        const ToolResult foot = runTool(caliper, levelAt(8), ramp);
        const ToolResult top = runTool(caliper, levelAt(85), ramp);
        QVERIFY2(foot.ok() && top.ok(), qPrintable(foot.strReason + top.strReason));
        qInfo() << "一个坡：亮到 8% 在" << item(foot, "position") << "，85% 在" << item(top, "position");
        QVERIFY2(std::abs(item(foot, "position") - (303.4 - 305)) <= 0.4,
                 qPrintable(QString::number(item(foot, "position"))));
        QVERIFY2(std::abs(item(top, "position") - (315.1 - 305)) <= 0.4,
                 qPrintable(QString::number(item(top, "position"))));
        // 20261127 ZJH 取点数 12、宽 160、边斜 0.5°：每段各取一处再拟合，位置还在台阶正中，12 个点都用上
        ParamSet multi = levelAt(50);
        multi.set("width", JsonNode::number(160));
        multi.set("pointCount", JsonNode::number(12));
        result = runTool(caliper, multi, {drawBars({{605, 290, 590, 600, 0.5, 210}})});
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY2(std::abs(item(result, "position") - 5) <= 0.3, qPrintable(QString::number(item(result, "position"))));
        QCOMPARE(item(result, "points"), 12.0);
        // 20261127 ZJH 两头只差 10 个灰度（不到边强度 20）：没有像样的明暗变化，明确说，不硬取一处；取点数 12 一样
        const ShotImages faint{drawBars({{605, 290, 590, 600, 0, 40}})};
        result = runTool(caliper, levelAt(50), faint);
        QCOMPARE(result.nStatus, tool_status::s_nNotFound);
        QVERIFY2(result.strReason.contains(QStringLiteral("只差")), qPrintable(result.strReason));
        result = runTool(caliper, multi, faint);
        QCOMPARE(result.nStatus, tool_status::s_nNotFound);
        QVERIFY2(result.strReason.contains(QStringLiteral("只差")), qPrintable(result.strReason));
        // 20261127 ZJH 极性设反了（设的由暗变亮，实际沿箭头是由亮变暗）：说极性 / 箭头反了；取点数 12 一样
        result = runTool(caliper, levelAt(50, "light", 180), step);
        QCOMPARE(result.nStatus, tool_status::s_nNotFound);
        QVERIFY2(result.strReason.contains(QStringLiteral("反了")), qPrintable(result.strReason));
        ParamSet multiBack = multi;
        multiBack.set("angle", JsonNode::number(180));
        result = runTool(caliper, multiBack, step);
        QCOMPARE(result.nStatus, tool_status::s_nNotFound);
        QVERIFY2(result.strReason.contains(QStringLiteral("反了")), qPrintable(result.strReason));
        // 20261127 ZJH 评审发现：边太靠卡尺终点（卡尺中心 290，终点 315，边在 310，只伸进亮处 5 像素），“亮处”有一部分取在
        // 坡上、估低了，取到的位置会偏却照样报成功。现在明确报“太近”，而且不能说成极性反了；极性都行也一样。
        // 伸进去够长（中心 296，终点 321）就量得准
        for (const char* pPolarity : {"light", "any"}) {
            result = runTool(caliper, levelAt(50, pPolarity, 0, 290), step);
            QCOMPARE(result.nStatus, tool_status::s_nNotFound);
            QVERIFY2(
                result.strReason.contains(QStringLiteral("太近")) && !result.strReason.contains(QStringLiteral("反了")),
                qPrintable(result.strReason));
        }
        result = runTool(caliper, levelAt(50, "light", 0, 296), step);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY2(std::abs(item(result, "position") - (310 - 296)) <= 0.2,
                 qPrintable(QString::number(item(result, "position"))));
        // 20261127 ZJH 卡尺太短（半长 4，灰度曲线只有 9 个点）：分不出两头，明确说
        ParamSet tiny = levelAt(50, "light", 0, 310);
        tiny.set("halfLen", JsonNode::number(4));
        result = runTool(caliper, tiny, step);
        QCOMPARE(result.nStatus, tool_status::s_nNotFound);
        QVERIFY2(result.strReason.contains(QStringLiteral("太短")), qPrintable(result.strReason));
        // 20261127 ZJH 手改方案文件把几成填到 1 ~ 99 以外：明确说
        result = runTool(caliper, levelAt(150), step);
        QCOMPARE(result.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(result.strReason.contains(QStringLiteral("1 ~ 99")), qPrintable(result.strReason));
        // 20261127 ZJH 边对不受这种取法影响：亮带（x 300 ~ 326）的宽度，取边留着“亮到几成”和“最强”量出来一样
        const ShotImages band{drawBars({{313, 290, 26, 400, 0, 220}})};
        ParamSet pairLevel(JsonNode::object({{"x", JsonNode::number(313)},
                                             {"y", JsonNode::number(290)},
                                             {"halfLen", JsonNode::number(30)},
                                             {"mode", JsonNode::string("pair")},
                                             {"edgeSelect", JsonNode::string("level")}}),
                           caliper.params());
        ParamSet pairEdge = pairLevel;
        pairEdge.set("edgeSelect", JsonNode::string("strongest"));
        const ToolResult widthLevel = runTool(caliper, pairLevel, band);
        const ToolResult widthEdge = runTool(caliper, pairEdge, band);
        QVERIFY2(widthLevel.ok() && widthEdge.ok(), qPrintable(widthLevel.strReason + widthEdge.strReason));
        QCOMPARE(item(widthLevel, "width"), item(widthEdge, "width"));
        // 20261127 ZJH 「亮到几成」那一格只在取边选了它时才出来；原来三种取法照旧
        bool bDeclared = false;
        for (const ParamDecl& decl : caliper.params()) {
            if (decl.strKey == QStringLiteral("edgeLevel")) {
                bDeclared = true;
                QCOMPARE(decl.strShowWhen, QStringLiteral("edgeSelect=level"));
                QVERIFY(!decl.strTip.isEmpty());
            }
            if (decl.strKey == QStringLiteral("edgeSelect")) {
                QCOMPARE(decl.listOptions.size(), 4);
                QCOMPARE(decl.listOptionLabels.size(), 4);
            }
        }
        QVERIFY(bDeclared);
    }

    // 20261120 ZJH 找圆：两圈边时按取边规则和搜索方向取；只量一段弧；一部分出图照量；新输出缺省不判
    void circleOptions() {
        CircleTool circle;
        // 20261120 ZJH 同心：里面 r=40 灰度 100，外环到 r=80 灰度 200，底色 30
        const ShotImages images{drawBars({}, {{450, 290, 80, 200}, {450, 290, 40, 100}})};
        const auto diameterOf = [&](const char* pSelect, const char* pDir, const char* pPolarity = "any") {
            ParamSet params(JsonNode::object({{"cx", JsonNode::number(450)},
                                              {"cy", JsonNode::number(290)},
                                              {"rIn", JsonNode::number(20)},
                                              {"rOut", JsonNode::number(100)},
                                              {"edgeSelect", JsonNode::string(pSelect)},
                                              {"searchDir", JsonNode::string(pDir)},
                                              {"polarity", JsonNode::string(pPolarity)}}),
                            circle.params());
            const ToolResult result = runTool(circle, params, images);
            return result.ok() ? item(result, "diameter") : -1.0;
        };
        // 20261130 ZJH “最强”拿掉了（用户 2026-11-30 定）：选项里没有它；老方案里存着它的按“最成圆的”算，结果一模一样
        for (const ParamDecl& decl : circle.params()) {
            if (decl.strKey == QStringLiteral("edgeSelect")) {
                QVERIFY(!decl.listOptions.contains(QStringLiteral("strongest")));
                QCOMPARE(decl.listOptions.first(), QStringLiteral("consensus"));
            }
        }
        QCOMPARE(diameterOf("strongest", "out"), diameterOf("consensus", "out"));
        QVERIFY2(diameterOf("strongest", "out") > 0, "strongest");
        QVERIFY(std::abs(diameterOf("first", "out") - 80) <= 0.2);
        QVERIFY(std::abs(diameterOf("last", "out") - 160) <= 0.2);
        QVERIFY(std::abs(diameterOf("first", "in") - 160) <= 0.2);
        QVERIFY(std::abs(diameterOf("last", "in") - 80) <= 0.2);
        QVERIFY(std::abs(diameterOf("consensus", "out", "light") - 80) <= 0.2);  // 20261120 ZJH 由暗变亮的只有里圈
        // 20261120 ZJH 只在左半圈放卡尺；新输出项
        ParamSet arc(JsonNode::object({{"cx", JsonNode::number(450)},
                                       {"cy", JsonNode::number(290)},
                                       {"rIn", JsonNode::number(60)},
                                       {"rOut", JsonNode::number(100)},
                                       {"arcStart", JsonNode::number(90)},
                                       {"arcSpan", JsonNode::number(180)},
                                       {"calipers", JsonNode::number(12)}}),
                     circle.params());
        ToolResult result = runTool(circle, arc, images);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY(std::abs(item(result, "diameter") - 160) <= 0.2);
        QVERIFY(std::abs(item(result, "radius") - 80) <= 0.1);
        QCOMPARE(item(result, "points"), 12.0);
        QVERIFY(item(result, "rms") < 0.1);
        for (const char* pKey : {"radius", "rms", "points"}) {
            const ItemValue* pValue = itemValueOf(result, pKey);
            QVERIFY2(pValue && !pValue->bJudgeByDefault, pKey);
        }
        QVERIFY(itemValueOf(result, "diameter")->bJudgeByDefault);
        // 20261120 ZJH 圆靠在图左边：出图那几把跳过，照样量出来
        const ShotImages edgeImages{drawBars({}, {{60, 290, 80, 200}})};
        ParamSet edge(JsonNode::object({{"cx", JsonNode::number(60)},
                                        {"cy", JsonNode::number(290)},
                                        {"rIn", JsonNode::number(60)},
                                        {"rOut", JsonNode::number(100)}}),
                      circle.params());
        result = runTool(circle, edge, edgeImages);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY2(std::abs(item(result, "diameter") - 160) <= 0.3,
                 qPrintable(QString::number(item(result, "diameter"))));
        QVERIFY(item(result, "points") < 36);
        // 20261120 ZJH 剔除方式三种都能量；不认识的明确报
        for (const char* pFit : {"tukey", "huber", "none"}) {
            arc.set("fitMode", JsonNode::string(pFit));
            QVERIFY2(runTool(circle, arc, images).ok(), pFit);
        }
        arc.set("fitMode", JsonNode::string("ransac"));
        result = runTool(circle, arc, images);
        QVERIFY2(!result.ok() && result.strReason.contains(QStringLiteral("不认识")), qPrintable(result.strReason));
        // 20261120 ZJH 最少边点比卡尺数还多：没找到
        arc.set("fitMode", JsonNode::string("tukey"));
        arc.set("minPoints", JsonNode::number(13));
        result = runTool(circle, arc, images);
        QCOMPARE(result.nStatus, tool_status::s_nNotFound);
        QVERIFY2(result.strReason.contains(QStringLiteral("要 13 个")), qPrintable(result.strReason));
    }

    // 20261130 ZJH 找圆“最成圆的”（HALCON 二维测量模型）：干净图上和每把取最强一样准、采用的边点画出来；
    // 麻点底上的半圈圆弧，每把取最强定歪，最成圆的把落在麻点上的卡尺丢开；杂边密到分不出来时明确报，不给一个凑出来的圆
    void circleConsensus() {
        CircleTool circle;
        using More = QList<std::pair<QString, JsonNode>>;
        const auto paramsOf = [&](const char* pSelect, const More& listMore = {}) {
            More listAll{{"cx", JsonNode::number(450)},
                         {"cy", JsonNode::number(290)},
                         {"rIn", JsonNode::number(60)},
                         {"rOut", JsonNode::number(100)},
                         {"edgeSelect", JsonNode::string(pSelect)}};
            ParamSet params(JsonNode::object(), circle.params());
            listAll.append(listMore);
            for (const std::pair<QString, JsonNode>& entry : listAll) {
                params.set(entry.first, entry.second);
            }
            return params;
        };
        const auto crossesOf = [](const ToolResult& result) {
            return std::count_if(result.listGraphics.begin(), result.listGraphics.end(),
                                 [](const Graphic& graphic) { return graphic.eKind == Graphic::Kind::Cross; });
        };
        // 20261130 ZJH 干净的亮圆（半径 80）：和每把取最强一样准，36 把全对上
        const ShotImages clean{drawBars({}, {{450, 290, 80, 200}})};
        const ToolResult strongest = runTool(circle, paramsOf("strongest"), clean);
        ToolResult result = runTool(circle, paramsOf("consensus"), clean);
        QVERIFY2(strongest.ok() && result.ok(), qPrintable(strongest.strReason + result.strReason));
        QVERIFY2(std::abs(item(result, "diameter") - 160) <= 0.2,
                 qPrintable(QString::number(item(result, "diameter"))));
        QVERIFY(std::abs(item(result, "diameter") - item(strongest, "diameter")) <= 0.1);
        QVERIFY(std::abs(item(result, "centerX") - 450) <= 0.1 && std::abs(item(result, "centerY") - 290) <= 0.1);
        QCOMPARE(item(result, "points"), 36.0);
        QVERIFY(item(result, "rms") < 0.2);
        // 20261130 ZJH 图上：圆、圆心十字照旧排前两个，后面是每把卡尺取到的边点（小十字）；每把取最强也画
        QCOMPARE(result.listGraphics.first().eKind, Graphic::Kind::Circle);
        QCOMPARE(static_cast<double>(crossesOf(result)), item(result, "points") + 1);
        QCOMPARE(strongest.listGraphics.first().eKind, Graphic::Kind::Circle);
        QCOMPARE(static_cast<double>(crossesOf(strongest)), item(strongest, "points") + 1);
        // 20261130 ZJH 极性的意思和别的取法一样：亮圆从圆心往外是由亮变暗
        QVERIFY2(runTool(circle, paramsOf("consensus", {{"polarity", JsonNode::string("dark")}}), clean).ok(), "dark");
        result = runTool(circle, paramsOf("consensus", {{"polarity", JsonNode::string("light")}}), clean);
        QCOMPARE(result.nStatus, tool_status::s_nNotFound);
        // 20261130 ZJH 只量左半圈、圆靠在图边出图一部分：照样量
        result = runTool(circle,
                         paramsOf("consensus", {{"arcStart", JsonNode::number(90)},
                                                {"arcSpan", JsonNode::number(180)},
                                                {"calipers", JsonNode::number(12)}}),
                         clean);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY2(std::abs(item(result, "diameter") - 160) <= 0.3,
                 qPrintable(QString::number(item(result, "diameter"))));
        QVERIFY(item(result, "points") >= 10 && item(result, "points") <= 12);
        // 20261130 ZJH 左半圈：采用的边点都在圆心左边
        for (const Graphic& graphic : result.listGraphics) {
            if (graphic.eKind == Graphic::Kind::Cross && graphic.dRadius < 5) {
                QVERIFY2(graphic.pt1.x() < 451, qPrintable(QString::number(graphic.pt1.x())));
            }
        }
        const ShotImages edgeImages{drawBars({}, {{60, 290, 80, 200}})};
        result = runTool(circle, paramsOf("consensus", {{"cx", JsonNode::number(60)}}), edgeImages);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY2(std::abs(item(result, "diameter") - 160) <= 0.3,
                 qPrintable(QString::number(item(result, "diameter"))));
        QVERIFY(item(result, "points") < 36);
        // 20261130 ZJH 麻点底上的半圈圆弧：真圆心 (450, 150)、内边半径 300；圆环摆得偏一点（现场就是随手一拖）
        const ShotImages arc{texturedArc(450, 150, 300, 380, 40, 7)};
        const More listArc{{"cx", JsonNode::number(446)},
                           {"cy", JsonNode::number(158)},
                           {"rIn", JsonNode::number(250)},
                           {"rOut", JsonNode::number(340)}};
        const auto arcParams = [&](const char* pSelect, const More& listMore) {
            More listAll = listArc;
            listAll.append(listMore);
            return paramsOf(pSelect, listAll);
        };
        // 20261130 ZJH 缺省的窄卡尺每把取最强：只打出来对照（这种图上它本来就不行）
        const ToolResult narrow = runTool(circle, arcParams("strongest", {}), arc);
        qInfo().noquote() << QStringLiteral("麻点半圈圆弧，存着“最强”（按最成圆的算）：%1")
                                 .arg(narrow.ok() ? QStringLiteral("圆心 (%1, %2) 半径 %3 残差 %4")
                                                        .arg(item(narrow, "centerX"))
                                                        .arg(item(narrow, "centerY"))
                                                        .arg(item(narrow, "radius"))
                                                        .arg(item(narrow, "rms"))
                                                  : narrow.strReason);
        // 20261130 ZJH 老方案里存着“最强”的按“最成圆的”算，不再给一个歪的圆
        // （用户 2026-11-30 那份方案存的就是“最强”，残差 16.7 照样报找到，“抓错了”；后来定：把“最强”拿掉）
        QVERIFY2(narrow.ok(), qPrintable(narrow.strReason));
        QVERIFY2(std::abs(item(narrow, "centerX") - 450) <= 2.5 && std::abs(item(narrow, "centerY") - 150) <= 2.5 &&
                     std::abs(item(narrow, "radius") - 300) <= 2.5 && item(narrow, "rms") < 3.5,
                 qPrintable(QStringLiteral("%1, %2, %3")
                                .arg(item(narrow, "centerX"))
                                .arg(item(narrow, "centerY"))
                                .arg(item(narrow, "radius"))));
        // 20261130 ZJH 平滑设得很大（6）：找到以后往细里收，干净的圆上照样准，边点没少
        result = runTool(circle, paramsOf("consensus", {{"sigma", JsonNode::number(6)}}), clean);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY2(std::abs(item(result, "diameter") - 160) <= 0.3,
                 qPrintable(QString::number(item(result, "diameter"))));
        QCOMPARE(item(result, "points"), 36.0);
        // 20261130 ZJH 卡尺放宽、平滑调大、最成圆的：上半圈落在麻点上的卡尺不算，圆定在内边上
        const More listWide{
            {"width", JsonNode::number(30)}, {"sigma", JsonNode::number(3)}, {"minPoints", JsonNode::number(12)}};
        QElapsedTimer timer;
        timer.start();
        result = runTool(circle, arcParams("consensus", listWide), arc);
        const double dMs = timer.nsecsElapsed() / 1e6;
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        qInfo().noquote() << QStringLiteral("麻点半圈圆弧，最成圆的：圆心 (%1, %2) 半径 %3 残差 %4 边点 %5，%6 ms")
                                 .arg(item(result, "centerX"))
                                 .arg(item(result, "centerY"))
                                 .arg(item(result, "radius"))
                                 .arg(item(result, "rms"))
                                 .arg(item(result, "points"))
                                 .arg(dMs, 0, 'f', 2);
        QVERIFY2(std::abs(item(result, "centerX") - 450) <= 1.5 && std::abs(item(result, "centerY") - 150) <= 1.5,
                 qPrintable(QStringLiteral("%1, %2").arg(item(result, "centerX")).arg(item(result, "centerY"))));
        QVERIFY2(std::abs(item(result, "radius") - 300) <= 1.5, qPrintable(QString::number(item(result, "radius"))));
        QVERIFY(item(result, "points") >= 12 && item(result, "points") <= 20);
        // 20261130 ZJH 再跑一次结果一样（随机种子固定）
        const ToolResult again = runTool(circle, arcParams("consensus", listWide), arc);
        QCOMPARE(item(again, "radius"), item(result, "radius"));
        // 20261130 ZJH 「最少边点」要 30 把：半圈圆弧凑不够，明确报、并说怎么办
        result = runTool(circle,
                         arcParams("consensus", {{"width", JsonNode::number(30)},
                                                 {"sigma", JsonNode::number(3)},
                                                 {"minPoints", JsonNode::number(30)}}),
                         arc);
        QCOMPARE(result.nStatus, tool_status::s_nNotFound);
        QVERIFY2(result.strReason.contains(QStringLiteral("最少边点")) &&
                     result.strReason.contains(QStringLiteral("自动调")),
                 qPrintable(result.strReason));
        // 20261130 ZJH 缺省参数（窄卡尺、不平滑、取边缺省就是最成圆的）、圆环摆得又宽又偏：直接量时每把卡尺上全是麻点的边，
        // 改成先在整片圆环里粗找（平滑自动加倍）、收到边上再精量，照样找对（用户 2026-11-30：别家的不会找错）；不能卡住
        for (const auto& ring : {std::array<double, 4>{446, 158, 250, 340}, std::array<double, 4>{470, 200, 150, 345},
                                 std::array<double, 4>{425, 120, 220, 360}}) {
            ParamSet loose(JsonNode::object({{"cx", JsonNode::number(ring[0])},
                                             {"cy", JsonNode::number(ring[1])},
                                             {"rIn", JsonNode::number(ring[2])},
                                             {"rOut", JsonNode::number(ring[3])}}),
                           circle.params());
            QCOMPARE(loose.text("edgeSelect"), QStringLiteral("consensus"));
            timer.restart();
            result = runTool(circle, loose, arc);
            const double dLooseMs = timer.nsecsElapsed() / 1e6;
            QVERIFY2(result.ok(), qPrintable(result.strReason));
            qInfo().noquote() << QStringLiteral(
                                     "麻点半圈圆弧，缺省参数，圆环 (%1, %2) %3 ~ %4：圆心 (%5, %6) 半径 %7 残差 %8 "
                                     "边点 %9，%10 ms")
                                     .arg(ring[0])
                                     .arg(ring[1])
                                     .arg(ring[2])
                                     .arg(ring[3])
                                     .arg(item(result, "centerX"))
                                     .arg(item(result, "centerY"))
                                     .arg(item(result, "radius"))
                                     .arg(item(result, "rms"))
                                     .arg(item(result, "points"))
                                     .arg(dLooseMs, 0, 'f', 1);
            // 20261130 ZJH 圆只有半圈、36 把卡尺里落在圆弧上的只有十几把，圆心和半径沿上下方向互相牵着，放到 2.5 像素
            QVERIFY2(std::abs(item(result, "centerX") - 450) <= 2.5 && std::abs(item(result, "centerY") - 150) <= 2.5,
                     qPrintable(QStringLiteral("%1, %2").arg(item(result, "centerX")).arg(item(result, "centerY"))));
            QVERIFY2(std::abs(item(result, "radius") - 300) <= 2.5,
                     qPrintable(QString::number(item(result, "radius"))));
            QVERIFY2(dLooseMs < 2000, qPrintable(QString::number(dLooseMs)));
        }
        // 20261130 ZJH 纯麻点里什么圆都没有：明确报没找到，不拿凑出来的圆顶
        const ShotImages nothing{texturedArc(450, 150, 2000, 2001, 40, 7)};
        result = runTool(
            circle, paramsOf("consensus", {{"rIn", JsonNode::number(100)}, {"rOut", JsonNode::number(250)}}), nothing);
        QCOMPARE(result.nStatus, tool_status::s_nNotFound);
        // 20261130 ZJH 卡尺不到 5 把：三四个点怎么都成圆，明确报不行；5 把、最少边点设 3 时也要对上 5 把
        result = runTool(circle, paramsOf("consensus", {{"calipers", JsonNode::number(4)}}), clean);
        QVERIFY2(!result.ok() && result.strReason.contains(QStringLiteral("至少要 5 把")),
                 qPrintable(result.strReason));
        result = runTool(circle,
                         paramsOf("consensus", {{"calipers", JsonNode::number(5)}, {"minPoints", JsonNode::number(3)}}),
                         clean);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QCOMPARE(item(result, "points"), 5.0);
        // 20261130 ZJH 整圈、起始角不是 0、圆靠在图边：出图按测量矩形实际的位置判，照样量得出来
        result =
            runTool(circle, paramsOf("consensus", {{"cx", JsonNode::number(60)}, {"arcStart", JsonNode::number(7)}}),
                    edgeImages);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY2(std::abs(item(result, "diameter") - 160) <= 0.3,
                 qPrintable(QString::number(item(result, "diameter"))));
        // 20261130 ZJH 起始角跟着定位工具转：框在定位坐标系里设“右半圈”（起始角 −90、弧长 180），定位转了 90°，
        // 卡尺就该放在上半圈（逆时针转 90°）；两种取法都一样
        for (const char* pSelect : {"first", "consensus"}) {
            ParamSet follow = paramsOf(pSelect, {{"frame", JsonNode::string("tool:5")},
                                                 {"cx", JsonNode::number(0)},
                                                 {"cy", JsonNode::number(0)},
                                                 {"arcStart", JsonNode::number(-90)},
                                                 {"arcSpan", JsonNode::number(180)},
                                                 {"calipers", JsonNode::number(12)}});
            result = runTool(circle, follow, clean, Pose2D{450, 290, 90});
            QVERIFY2(result.ok(), pSelect);
            QVERIFY2(std::abs(item(result, "diameter") - 160) <= 0.3, pSelect);
            int nMarks = 0;
            for (const Graphic& graphic : result.listGraphics) {
                if (graphic.eKind == Graphic::Kind::Cross && graphic.dRadius < 5) {
                    ++nMarks;
                    QVERIFY2(graphic.pt1.y() < 291,
                             qPrintable(QStringLiteral("%1 %2").arg(pSelect).arg(graphic.pt1.y())));
                }
            }
            QVERIFY2(nMarks >= 10, pSelect);
        }
        // 20261130 ZJH 成圆容差不在范围里（方案文件被手改）：明确报
        result = runTool(circle, paramsOf("consensus", {{"consensusTol", JsonNode::number(0)}}), clean);
        QVERIFY2(!result.ok() && result.strReason.contains(QStringLiteral("成圆容差")), qPrintable(result.strReason));
    }

    // 20261130 ZJH 找圆〔自动调〕：圆环随手套在半圈圆弧上，点一下把圆环、起始角、弧长、极性、卡尺宽度、平滑都调好
    void circleAutoTune() {
        CircleTool circle;
        bool bDeclared = false;
        for (const ToolAction& action : circle.actions()) {
            bDeclared = bDeclared || action.strKey == QStringLiteral("auto");
        }
        QVERIFY(bDeclared);
        // 20261130 ZJH 真圆心 (450, 150)、内边半径 300、外边 380；几种随手摆的圆环（内边都夹在环里）
        const ShotImages arc{texturedArc(450, 150, 300, 380, 40, 7)};
        struct Ring {
            double dCx, dCy, dRIn, dROut;
        };
        for (const Ring& ring : {Ring{446, 158, 250, 340}, Ring{460, 190, 180, 330}, Ring{430, 130, 240, 345}}) {
            ParamSet params(JsonNode::object({{"cx", JsonNode::number(ring.dCx)},
                                              {"cy", JsonNode::number(ring.dCy)},
                                              {"rIn", JsonNode::number(ring.dRIn)},
                                              {"rOut", JsonNode::number(ring.dROut)}}),
                            circle.params());
            QElapsedTimer timer;
            timer.start();
            const ToolResult tuned = act(circle, "auto", params, arc);
            const double dMs = timer.nsecsElapsed() / 1e6;
            QVERIFY2(tuned.ok(), qPrintable(tuned.strReason));
            qInfo().noquote() << QStringLiteral(
                                     "自动调（圆环 %1, %2, %3 ~ %4）：圆心 (%5, %6) 半径 %7 残差 %8 边点 %9；")
                                     .arg(ring.dCx)
                                     .arg(ring.dCy)
                                     .arg(ring.dRIn)
                                     .arg(ring.dROut)
                                     .arg(item(tuned, "centerX"))
                                     .arg(item(tuned, "centerY"))
                                     .arg(item(tuned, "radius"))
                                     .arg(item(tuned, "rms"))
                                     .arg(item(tuned, "points"))
                              << QStringLiteral("起始角 %1 弧长 %2 极性 %3 卡尺宽 %4 平滑 %5，%6 ms")
                                     .arg(params.number("arcStart"))
                                     .arg(params.number("arcSpan"))
                                     .arg(params.text("polarity"))
                                     .arg(params.number("width"))
                                     .arg(params.number("sigma"))
                                     .arg(dMs, 0, 'f', 1);
            QVERIFY2(std::abs(item(tuned, "centerX") - 450) <= 1.0 && std::abs(item(tuned, "centerY") - 150) <= 1.0,
                     qPrintable(QStringLiteral("%1, %2").arg(item(tuned, "centerX")).arg(item(tuned, "centerY"))));
            QVERIFY2(std::abs(item(tuned, "radius") - 300) <= 1.0, qPrintable(QString::number(item(tuned, "radius"))));
            QVERIFY2(dMs < 3000, qPrintable(QString::number(dMs)));
            // 20261130 ZJH 圆环套到了圆弧的内边上、只在下半圈放卡尺、取最成圆的
            QVERIFY(std::abs(params.number("cx") - 450) <= 3 && std::abs(params.number("cy") - 150) <= 3);
            QVERIFY(params.number("rIn") < 300 && params.number("rOut") > 300);
            QVERIFY(params.number("rOut") - params.number("rIn") <= 60);
            QCOMPARE(params.text("edgeSelect"), QStringLiteral("consensus"));
            QCOMPARE(params.text("polarity"), QStringLiteral("light"));
            QVERIFY2(params.number("arcSpan") >= 120 && params.number("arcSpan") <= 185,
                     qPrintable(QString::number(params.number("arcSpan"))));
            QVERIFY2(params.number("arcStart") >= 175 && params.number("arcStart") <= 215,
                     qPrintable(QString::number(params.number("arcStart"))));
            // 20261130 ZJH 调好以后照常运行（不按按钮）也是这个结果，大半卡尺都对得上
            const ToolResult run = runTool(circle, params, arc);
            QVERIFY2(run.ok(), qPrintable(run.strReason));
            QCOMPARE(item(run, "radius"), item(tuned, "radius"));
            QVERIFY(item(run, "ratio") >= 0.7);
        }
        // 20261130 ZJH 整圆（干净图）：自动调以后还是整圈、量得准
        const ShotImages clean{drawBars({}, {{450, 290, 80, 200}})};
        ParamSet whole(JsonNode::object({{"cx", JsonNode::number(455)},
                                         {"cy", JsonNode::number(284)},
                                         {"rIn", JsonNode::number(40)},
                                         {"rOut", JsonNode::number(130)}}),
                       circle.params());
        const ToolResult tuned = act(circle, "auto", whole, clean);
        QVERIFY2(tuned.ok(), qPrintable(tuned.strReason));
        QVERIFY2(std::abs(item(tuned, "diameter") - 160) <= 0.3, qPrintable(QString::number(item(tuned, "diameter"))));
        QCOMPARE(whole.number("arcSpan"), 360.0);
        QCOMPARE(whole.text("polarity"), QStringLiteral("dark"));
        // 20261130 ZJH 圆环里什么都没有（纯麻点）：明确报没找到，参数一个不动
        const ShotImages nothing{texturedArc(450, 150, 2000, 2001, 40, 7)};
        ParamSet none(JsonNode::object({{"cx", JsonNode::number(450)},
                                        {"cy", JsonNode::number(290)},
                                        {"rIn", JsonNode::number(100)},
                                        {"rOut", JsonNode::number(250)}}),
                      circle.params());
        none.set("edgeSelect", JsonNode::string("first"));
        const ToolResult failed = act(circle, "auto", none, nothing);
        QCOMPARE(failed.nStatus, tool_status::s_nNotFound);
        QCOMPARE(none.number("rIn"), 100.0);
        QCOMPARE(none.text("edgeSelect"), QStringLiteral("first"));
        // 20261130 ZJH 圆环窄到一个平滑都试不了：说的是圆环太窄，不是没找到
        ParamSet thin(JsonNode::object({{"cx", JsonNode::number(450)},
                                        {"cy", JsonNode::number(290)},
                                        {"rIn", JsonNode::number(79)},
                                        {"rOut", JsonNode::number(82)}}),
                      circle.params());
        const ToolResult thinRun = act(circle, "auto", thin, clean);
        QVERIFY2(!thinRun.ok() && thinRun.strReason.contains(QStringLiteral("圆环太窄")),
                 qPrintable(thinRun.strReason));
        // 20261130 ZJH 跟随定位时自动调：写回的圆心、起始角是相对定位的（定位转了 30°，起始角比图上的小 30°），
        // 调好以后照常运行落在同一个圆上
        ParamSet follow(JsonNode::object({{"frame", JsonNode::string("tool:5")},
                                          {"cx", JsonNode::number(40)},
                                          {"cy", JsonNode::number(20)},
                                          {"rIn", JsonNode::number(250)},
                                          {"rOut", JsonNode::number(340)}}),
                        circle.params());
        const Pose2D pose{410, 140, 30};
        const ToolResult followed = act(circle, "auto", follow, arc, pose);
        QVERIFY2(followed.ok(), qPrintable(followed.strReason));
        QVERIFY2(std::abs(item(followed, "radius") - 300) <= 1.0,
                 qPrintable(QString::number(item(followed, "radius"))));
        QVERIFY2(follow.number("arcStart") >= 145 && follow.number("arcStart") <= 185,
                 qPrintable(QString::number(follow.number("arcStart"))));
        const ToolResult followedRun = runTool(circle, follow, arc, pose);
        QVERIFY2(followedRun.ok(), qPrintable(followedRun.strReason));
        QCOMPARE(item(followedRun, "radius"), item(followed, "radius"));
        // 20261130 ZJH 没图
        QCOMPARE(act(circle, "auto", none, {}).nStatus, tool_status::s_nNoImage);
    }

    // 20261130 ZJH 找圆在现场图上：环境变量 GW_CIRCLE_REAL_IMAGE 给一张图，GW_CIRCLE_REAL_RINGS 给几个随手摆的圆环
    // （“圆心x,圆心y,内半径,外半径”，分号隔开），GW_CIRCLE_REAL_TRUTH 给人工量的圆（“圆心x,圆心y,半径,允许差几像素”）。
    // 每个圆环：缺省参数每把取最强打出来对照，〔自动调〕后要落在人工量的圆上。客户的图不进仓库，没设就跳过。
    // GW_CIRCLE_REAL_DUMP=<目录> 时把每个圆环调之前、调之后的框和结果图形各写成一个文本文件
    // （tst_ui_setup 的 circleCaliperFan 设 GW_UI_SHOT_FAN 时照着画成截图）
    void circleRealImage() {
        const QString strImage = qEnvironmentVariable("GW_CIRCLE_REAL_IMAGE");
        if (strImage.isEmpty()) {
            QSKIP("GW_CIRCLE_REAL_IMAGE 没设，跳过找圆现场图验证");
        }
        const QStringList listRings =
            qEnvironmentVariable("GW_CIRCLE_REAL_RINGS").split(QLatin1Char(';'), Qt::SkipEmptyParts);
        // 20261130 ZJH 给了图没给圆环：什么都验不到，明确跳过（评审提：原来一圈不跑也算通过）
        if (listRings.isEmpty()) {
            QSKIP("GW_CIRCLE_REAL_RINGS 没设，跳过找圆现场图验证");
        }
        QString strErr;
        Frame frame;
        frame.nCameraId = 1;
        frame.image = readImageFile(strImage, strErr);
        QVERIFY2(strErr.isEmpty(), qPrintable(strErr));
        const ShotImages images{frame};
        const QStringList listTruth = qEnvironmentVariable("GW_CIRCLE_REAL_TRUTH").split(QLatin1Char(','));
        CircleTool circle;
        for (const QString& strRing : listRings) {
            const QStringList listRing = strRing.split(QLatin1Char(','));
            QCOMPARE(listRing.size(), 4);
            ParamSet params(JsonNode::object({{"cx", JsonNode::number(listRing[0].toDouble())},
                                              {"cy", JsonNode::number(listRing[1].toDouble())},
                                              {"rIn", JsonNode::number(listRing[2].toDouble())},
                                              {"rOut", JsonNode::number(listRing[3].toDouble())}}),
                            circle.params());
            const auto textOf = [](const ToolResult& result) {
                return result.ok() ? QStringLiteral("圆心 (%1, %2) 半径 %3 残差 %4 边点 %5")
                                         .arg(item(result, "centerX"), 0, 'f', 1)
                                         .arg(item(result, "centerY"), 0, 'f', 1)
                                         .arg(item(result, "radius"), 0, 'f', 1)
                                         .arg(item(result, "rms"), 0, 'f', 2)
                                         .arg(item(result, "points"))
                                   : result.strReason;
            };
            // 20261130 ZJH 把框和结果图形写成文本：一行框（圆心、内外半径、起始角、弧长、卡尺数、卡尺宽度），后面每行一个图形
            const auto dump = [&](const QString& strName, const ToolResult& result) {
                const QString strDir = qEnvironmentVariable("GW_CIRCLE_REAL_DUMP");
                if (strDir.isEmpty()) {
                    return;
                }
                QDir().mkpath(strDir);
                QFile file(QDir(strDir).filePath(strName));
                if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
                    return;
                }
                QTextStream out(&file);
                out << "ring " << params.number("cx") << ' ' << params.number("cy") << ' ' << params.number("rIn")
                    << ' ' << params.number("rOut") << ' ' << params.number("arcStart") << ' '
                    << params.number("arcSpan") << ' ' << params.number("calipers") << ' ' << params.number("width")
                    << '\n';
                for (const Graphic& graphic : result.listGraphics) {
                    out << (graphic.eKind == Graphic::Kind::Circle ? "circle " : "cross ") << graphic.pt1.x() << ' '
                        << graphic.pt1.y() << ' ' << graphic.dRadius << '\n';
                }
            };
            const int nRingNo = static_cast<int>(listRings.indexOf(strRing)) + 1;  // 20261130 ZJH 第几个圆环（从 1 起）
            ParamSet strongestParams = params;
            strongestParams.set("edgeSelect", JsonNode::string("strongest"));
            const ToolResult before = runTool(circle, strongestParams, images);
            dump(QStringLiteral("ring%1_before.txt").arg(nRingNo), before);
            qInfo().noquote() << QStringLiteral("圆环 %1，存着“最强”（按最成圆的算）：%2").arg(strRing, textOf(before));
            // 20261130 ZJH 缺省参数（取边缺省是最成圆的）、圆环就这么随手摆着直接跑：要落在人工量的圆上
            QList<double> listLooseMs;
            ToolResult loose;
            for (int i = 0; i < 10; ++i) {
                QElapsedTimer looseTimer;
                looseTimer.start();
                loose = runTool(circle, params, images);
                listLooseMs.append(looseTimer.nsecsElapsed() / 1e6);
            }
            std::sort(listLooseMs.begin(), listLooseMs.end());
            dump(QStringLiteral("ring%1_loose.txt").arg(nRingNo), loose);
            qInfo().noquote() << QStringLiteral("圆环 %1，缺省参数直接跑（%2 ms）：%3")
                                     .arg(strRing)
                                     .arg(listLooseMs[listLooseMs.size() / 2], 0, 'f', 1)
                                     .arg(textOf(loose));
            QVERIFY2(loose.ok(), qPrintable(loose.strReason));
            if (listTruth.size() == 4) {
                // 20261130 ZJH 随手摆的圆环、缺省 36 把卡尺只有十几把落在圆弧上，比调好以后松 3 个像素
                const double dTruthTol = listTruth[3].toDouble() + 3;
                QVERIFY2(std::abs(item(loose, "centerX") - listTruth[0].toDouble()) <= dTruthTol &&
                             std::abs(item(loose, "centerY") - listTruth[1].toDouble()) <= dTruthTol &&
                             std::abs(item(loose, "radius") - listTruth[2].toDouble()) <= dTruthTol,
                         qPrintable(textOf(loose)));
            }
            QElapsedTimer timer;
            timer.start();
            const ToolResult tuned = act(circle, "auto", params, images);
            const double dTuneMs = timer.nsecsElapsed() / 1e6;
            QList<double> listMs;
            for (int i = 0; i < 20 && tuned.ok(); ++i) {
                timer.restart();
                runTool(circle, params, images);
                listMs.append(timer.nsecsElapsed() / 1e6);
            }
            std::sort(listMs.begin(), listMs.end());
            qInfo().noquote() << QStringLiteral("圆环 %1，自动调（%2 ms）：%3")
                                     .arg(strRing)
                                     .arg(dTuneMs, 0, 'f', 0)
                                     .arg(textOf(tuned));
            qInfo().noquote() << QStringLiteral(
                                     "  调成：圆环 (%1, %2) %3 ~ %4，起始角 %5 弧长 %6，极性 %7，卡尺宽 %8，平滑 %9；"
                                     "照常运行一次 %10 ms")
                                     .arg(params.number("cx"), 0, 'f', 1)
                                     .arg(params.number("cy"), 0, 'f', 1)
                                     .arg(params.number("rIn"))
                                     .arg(params.number("rOut"))
                                     .arg(params.number("arcStart"))
                                     .arg(params.number("arcSpan"))
                                     .arg(params.text("polarity"))
                                     .arg(params.number("width"))
                                     .arg(params.number("sigma"))
                                     .arg(listMs.isEmpty() ? -1.0 : listMs[listMs.size() / 2], 0, 'f', 2);
            QVERIFY2(tuned.ok(), qPrintable(tuned.strReason));
            dump(QStringLiteral("ring%1_after.txt").arg(nRingNo), tuned);
            if (listTruth.size() == 4) {
                const double dTol = listTruth[3].toDouble();
                QVERIFY2(std::abs(item(tuned, "centerX") - listTruth[0].toDouble()) <= dTol &&
                             std::abs(item(tuned, "centerY") - listTruth[1].toDouble()) <= dTol &&
                             std::abs(item(tuned, "radius") - listTruth[2].toDouble()) <= dTol,
                         qPrintable(textOf(tuned)));
            }
        }
    }

    // 20261120 ZJH 找线：近竖直的线角度围着设的方向连续（不在 +90 / −90 之间跳）；出图的卡尺跳过；新输出缺省不判
    void lineOptions() {
        LineTool line;
        // 20261120 ZJH 大亮块的左边（x≈300），亮块转 ±0.5°；卡尺朝右量（角度 0），线方向 = −90°
        const auto lineAt = [&](double dY) {
            return ParamSet(JsonNode::object({{"x", JsonNode::number(300)},
                                              {"y", JsonNode::number(dY)},
                                              {"angle", JsonNode::number(0)},
                                              {"halfLen", JsonNode::number(20)},
                                              {"length", JsonNode::number(160)}}),
                            line.params());
        };
        for (const double dTilt : {0.5, -0.5}) {
            const ShotImages images{drawBars({{450, 290, 300, 600, dTilt, 200}})};
            const ToolResult result = runTool(line, lineAt(290), images);
            QVERIFY2(result.ok(), qPrintable(result.strReason));
            QVERIFY2(std::abs(item(result, "angle") - (-90 + dTilt)) <= 0.05,
                     qPrintable(QStringLiteral("转 %1°：角度 %2").arg(dTilt).arg(item(result, "angle"))));
            qInfo() << "找线转" << dTilt << "°：直线度" << item(result, "straightness") << "残差"
                    << item(result, "rms");
            QVERIFY(item(result, "straightness") < 0.3);
            QVERIFY(item(result, "rms") < 0.1);
            QVERIFY(std::abs(item(result, "length") - 140) <= 2);  // 20261120 ZJH 首尾两把卡尺之间
            QCOMPARE(item(result, "points"), 8.0);
            for (const char* pKey : {"straightness", "rms", "length", "points"}) {
                const ItemValue* pValue = itemValueOf(result, pKey);
                QVERIFY2(pValue && !pValue->bJudgeByDefault, pKey);
            }
        }
        const ShotImages images{drawBars({{450, 290, 300, 600, 0, 200}})};
        // 20261120 ZJH 上头两把卡尺出图：跳过，剩 6 个点照量
        ToolResult result = runTool(line, lineAt(40), images);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QCOMPARE(item(result, "points"), 6.0);
        // 20261120 ZJH 最少边点 7：不够，说有两把在图外
        ParamSet need = lineAt(40);
        need.set("minPoints", JsonNode::number(7));
        result = runTool(line, need, images);
        QCOMPARE(result.nStatus, tool_status::s_nNotFound);
        QVERIFY2(result.strReason.contains(QStringLiteral("2 把卡尺在图外")), qPrintable(result.strReason));
        // 20261120 ZJH 整个在图外
        QCOMPARE(runTool(line, lineAt(-500), images).nStatus, tool_status::s_nOutOfImage);
        // 20261120 ZJH 取第一条 / 最后一条：亮块左边 x=300，块里再放一条亮带（310~320）；第一条在 300，最后一条在 320
        const ShotImages twoEdges{drawBars({{450, 290, 300, 600, 0, 120}, {315, 290, 10, 600, 0, 250}})};
        for (const auto& [pSelect, dExpectX] : {std::pair{"first", 300.0}, std::pair{"last", 320.0}}) {
            ParamSet select = lineAt(290);
            select.set("halfLen", JsonNode::number(28));
            select.set("edgeSelect", JsonNode::string(pSelect));
            result = runTool(line, select, twoEdges);
            QVERIFY2(result.ok() && !result.listGraphics.isEmpty(), qPrintable(result.strReason));
            const double dX = result.listGraphics.last().pt1.x();  // 20261120 ZJH 拟合线的一头
            QVERIFY2(std::abs(dX - dExpectX) <= 0.2, qPrintable(QStringLiteral("%1：x = %2").arg(pSelect).arg(dX)));
        }
    }

    // 20261126 ZJH 找线“最成线的”（HALCON 二维测量模型，待确认 353 ~ 355）：亮块（灰度 120）左边 x≈300，卡尺朝右量，
    // 40 把卡尺里 26 把的正中间放一个更亮的圆点（255），圆点的边比要找的边强、位置七种错开——每把取最强再拟合会被带偏，
    // 最成线的要找回 x=300 那条。另查：只有圆点没有边时报没找到；极性和别的取法同一个意思；出图的卡尺跳过；
    // 同一张图两次结果一样；采用的边点画成十字、线排第一个；边点落在各把卡尺的中心线上（和别的取法同一批位置）；
    // 卡尺宽度 1、只有两把卡尺照样量；两种取法各跑 50 次的耗时打出来对照
    void lineConsensus() {
        LineTool line;
        const auto paramsOf = [&](const char* pSelect, double dY = 290, double dLength = 400, int nCalipers = 40) {
            return ParamSet(JsonNode::object({{"x", JsonNode::number(300)},
                                              {"y", JsonNode::number(dY)},
                                              {"angle", JsonNode::number(0)},
                                              {"halfLen", JsonNode::number(40)},
                                              {"length", JsonNode::number(dLength)},
                                              {"calipers", JsonNode::number(nCalipers)},
                                              {"edgeSelect", JsonNode::string(pSelect)}}),
                            line.params());
        };
        // 20261126 ZJH 卡尺中心 y = 95 + 10k；圆点半径 5，离 x=300 至少 10 像素
        const QList<double> listOffsets{-27, 19, -15, 31, -22, 24, -33};
        QList<std::array<double, 4>> listDots;
        for (int k = 0; k < 40; ++k) {
            if (k % 3 != 0) {
                listDots.append(std::array<double, 4>{300 + listOffsets[k % 7], 95.0 + 10.0 * k, 5.0, 255.0});
            }
        }
        // 20261126 ZJH 拟合线在 y = 290 处的 x
        const auto xAtMid = [](const Graphic& graphic) {
            const double dT = (290 - graphic.pt1.y()) / (graphic.pt2.y() - graphic.pt1.y());
            return graphic.pt1.x() + dT * (graphic.pt2.x() - graphic.pt1.x());
        };
        for (const double dTilt : {0.0, 0.5, -0.5}) {
            const ShotImages images{drawBars({{450, 290, 300, 600, dTilt, 120}}, listDots)};
            // 20261126 ZJH 每把取最强：只打出来对照，不判（它在这种图上本来就不行）
            const ToolResult strongest = runTool(line, paramsOf("strongest"), images);
            qInfo().noquote() << QStringLiteral("转 %1°，每把取最强：%2")
                                     .arg(dTilt)
                                     .arg(strongest.ok() ? QStringLiteral("x = %1，角度 %2，残差 %3")
                                                               .arg(xAtMid(strongest.listGraphics.first()))
                                                               .arg(item(strongest, "angle"))
                                                               .arg(item(strongest, "rms"))
                                                         : strongest.strReason);
            QElapsedTimer timer;
            timer.start();
            const ToolResult result = runTool(line, paramsOf("consensus"), images);
            const double dMs = timer.nsecsElapsed() / 1e6;
            QVERIFY2(result.ok(), qPrintable(result.strReason));
            QVERIFY(!result.listGraphics.isEmpty());
            QCOMPARE(result.listGraphics.first().eKind, Graphic::Kind::Line);
            const double dX = xAtMid(result.listGraphics.first());
            qInfo().noquote() << QStringLiteral("转 %1°，最成线的：x = %2，角度 %3，残差 %4，边点 %5，%6 ms")
                                     .arg(dTilt)
                                     .arg(dX)
                                     .arg(item(result, "angle"))
                                     .arg(item(result, "rms"))
                                     .arg(item(result, "points"))
                                     .arg(dMs, 0, 'f', 2);
            QVERIFY2(std::abs(dX - 300) <= 0.2, qPrintable(QString::number(dX)));
            QVERIFY2(std::abs(item(result, "angle") - (-90 + dTilt)) <= 0.05,
                     qPrintable(QString::number(item(result, "angle"))));
            QVERIFY2(item(result, "points") >= 36, qPrintable(QString::number(item(result, "points"))));
            QVERIFY2(item(result, "rms") < 0.3, qPrintable(QString::number(item(result, "rms"))));
            QCOMPARE(item(result, "ratio"), item(result, "points") / 40);
            // 20261126 ZJH 采用的边点画成十字，个数 = 边点数
            const qsizetype nCrosses =
                std::count_if(result.listGraphics.begin(), result.listGraphics.end(),
                              [](const Graphic& graphic) { return graphic.eKind == Graphic::Kind::Cross; });
            QCOMPARE(static_cast<double>(nCrosses), item(result, "points"));
            QCOMPARE(result.listGraphics.size(), nCrosses + 1);
            // 20261126 ZJH 再跑一次结果一样（随机种子固定）
            const ToolResult again = runTool(line, paramsOf("consensus"), images);
            QVERIFY2(again.ok(), qPrintable(again.strReason));
            QCOMPARE(item(again, "angle"), item(result, "angle"));
            QCOMPARE(xAtMid(again.listGraphics.first()), dX);
            // 20261126 ZJH 耗时对照（只打出来，不判）：同一张干扰图上两种取法各跑 50 次，取中位数
            if (dTilt == 0.0) {
                for (const char* pSelect : {"strongest", "consensus"}) {
                    const ParamSet timed = paramsOf(pSelect);
                    QList<double> listMs;
                    for (int i = 0; i < 50; ++i) {
                        timer.restart();
                        const ToolResult once = runTool(line, timed, images);
                        listMs.append(timer.nsecsElapsed() / 1e6);
                        QVERIFY2(once.ok(), qPrintable(once.strReason));
                    }
                    std::sort(listMs.begin(), listMs.end());
                    qInfo().noquote() << QStringLiteral("40 把卡尺跑 50 次，%1：中位 %2 ms，最快 %3 ms，最慢 %4 ms")
                                             .arg(QLatin1String(pSelect) == QLatin1String("consensus")
                                                      ? QStringLiteral("最成线的")
                                                      : QStringLiteral("每把取最强"))
                                             .arg((listMs[24] + listMs[25]) / 2, 0, 'f', 3)
                                             .arg(listMs.first(), 0, 'f', 3)
                                             .arg(listMs.last(), 0, 'f', 3);
                }
            }
        }
        // 20261126 ZJH 只有圆点、没有那条边：最多五六把对得上，报没找到，说清调什么
        ToolResult result = runTool(line, paramsOf("consensus"), {drawBars({}, listDots)});
        QCOMPARE(result.nStatus, tool_status::s_nNotFound);
        QVERIFY2(result.strReason.contains(QStringLiteral("对得上")) &&
                     result.strReason.contains(QStringLiteral("成线容差")),
                 qPrintable(result.strReason));
        // 20261126 ZJH 极性：朝右量、左暗右亮是由暗变亮；设成由亮变暗就找不到（测量模型的量向和卡尺方向一致）
        const ShotImages clean{drawBars({{450, 290, 300, 600, 0, 200}})};
        ParamSet polarity = paramsOf("consensus");
        polarity.set("polarity", JsonNode::string("light"));
        result = runTool(line, polarity, clean);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY2(std::abs(xAtMid(result.listGraphics.first()) - 300) <= 0.1,
                 qPrintable(QString::number(xAtMid(result.listGraphics.first()))));
        QCOMPARE(item(result, "points"), 40.0);
        // 20261126 ZJH 测量矩形和别的取法的卡尺是同一批位置：采用的边点落在各把卡尺的中心线上（y = 95 + 10k）
        QCOMPARE(result.listGraphics.size(), 41);
        for (int k = 0; k < 40; ++k) {
            QVERIFY2(std::abs(result.listGraphics[k + 1].pt1.y() - (95 + 10.0 * k)) <= 0.01,
                     qPrintable(QString::number(result.listGraphics[k + 1].pt1.y())));
        }
        polarity.set("polarity", JsonNode::string("dark"));
        result = runTool(line, polarity, clean);
        QCOMPARE(result.nStatus, tool_status::s_nNotFound);
        // 20261126 ZJH 一条合乎极性的边都没有时也是这句“没找到”（不是 HALCON 报错变成计算失败）
        QVERIFY2(result.strReason.contains(QStringLiteral("对得上")), qPrintable(result.strReason));
        // 20261126 ZJH 卡尺宽度 1（半宽 0.5，测量模型要求至少 1）照样量；只有两把卡尺也行
        ParamSet narrow = paramsOf("consensus");
        narrow.set("width", JsonNode::number(1));
        result = runTool(line, narrow, clean);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QCOMPARE(item(result, "points"), 40.0);
        result = runTool(line, paramsOf("consensus", 290, 400, 2), clean);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QCOMPARE(item(result, "points"), 2.0);
        // 20261126 ZJH 上头两把卡尺出图：跳过，剩 6 把照量；最少边点 7 不够，说有两把在图外；整个在图外
        result = runTool(line, paramsOf("consensus", 40, 160, 8), clean);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QCOMPARE(item(result, "points"), 6.0);
        // 20261126 ZJH 量的就是在图里的那 6 把：边点落在它们的中心线上（y = 10、30 … 110），线段和“最强”的一样长
        QCOMPARE(result.listGraphics.size(), 7);
        for (int k = 0; k < 6; ++k) {
            QVERIFY2(std::abs(result.listGraphics[k + 1].pt1.y() - (10 + 20.0 * k)) <= 0.01,
                     qPrintable(QString::number(result.listGraphics[k + 1].pt1.y())));
        }
        const ToolResult strongestOut = runTool(line, paramsOf("strongest", 40, 160, 8), clean);
        QVERIFY2(strongestOut.ok(), qPrintable(strongestOut.strReason));
        QVERIFY(std::abs(item(result, "length") - item(strongestOut, "length")) <= 0.01);
        ParamSet need = paramsOf("consensus", 40, 160, 8);
        need.set("minPoints", JsonNode::number(7));
        result = runTool(line, need, clean);
        QCOMPARE(result.nStatus, tool_status::s_nNotFound);
        QVERIFY2(result.strReason.contains(QStringLiteral("2 把卡尺在图外")), qPrintable(result.strReason));
        QCOMPARE(runTool(line, paramsOf("consensus", -500, 160, 8), clean).nStatus, tool_status::s_nOutOfImage);
        // 20261126 ZJH 两条边模式不受这个选项影响（照旧按自己的规则取边）
        ParamSet gapConsensus = paramsOf("consensus");
        gapConsensus.set("measure", JsonNode::string("gap"));
        ParamSet gapStrongest = paramsOf("strongest");
        gapStrongest.set("measure", JsonNode::string("gap"));
        QCOMPARE(runTool(line, gapConsensus, clean).nStatus, runTool(line, gapStrongest, clean).nStatus);
        // 20261126 ZJH 一把卡尺上有两条边都在成线容差以内（3 px 宽的亮线，极性都行）：一把只出一个边点，
        // 边点数不会比卡尺数多，各点还在各把卡尺的中心线上
        result = runTool(line, paramsOf("consensus"), {drawBars({{300, 290, 3, 600, 0, 200}})});
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QCOMPARE(item(result, "points"), 40.0);
        QCOMPARE(result.listGraphics.size(), 41);
        for (int k = 0; k < 40; ++k) {
            QVERIFY2(std::abs(result.listGraphics[k + 1].pt1.y() - (95 + 10.0 * k)) <= 0.01,
                     qPrintable(QString::number(result.listGraphics[k + 1].pt1.y())));
        }
        // 20261126 ZJH 卡尺互相叠着（线长 160 放 40 把，间距 4，卡尺宽 6）：测量矩形还是一把一个、位置不变
        result = runTool(line, paramsOf("consensus", 290, 160, 40), clean);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QCOMPARE(item(result, "points"), 40.0);
        QCOMPARE(result.listGraphics.size(), 41);
        for (int k = 0; k < 40; ++k) {
            QVERIFY2(std::abs(result.listGraphics[k + 1].pt1.y() - (212 + 4.0 * k)) <= 0.01,
                     qPrintable(QString::number(result.listGraphics[k + 1].pt1.y())));
        }
        // 20261126 ZJH 卡尺多、「最少边点」设得小：只有一小段边（12 px 高的亮块，100 把卡尺里 3 ~ 4 把量得到），
        // 最少边点 3。“最强”够数，“最成线的”也要够数、取到一样多的点（最低得分不能被悄悄抬到 5 把）
        const ShotImages shortEdge{drawBars({{450, 290, 300, 12, 0, 200}})};
        ToolResult arrShort[2];
        for (int nMode = 0; nMode < 2; ++nMode) {
            ParamSet few = paramsOf(nMode == 0 ? "strongest" : "consensus", 290, 400, 100);
            few.set("width", JsonNode::number(2));
            few.set("minPoints", JsonNode::number(3));
            arrShort[nMode] = runTool(line, few, shortEdge);
            QVERIFY2(arrShort[nMode].ok(), qPrintable(arrShort[nMode].strReason));
        }
        QVERIFY2(item(arrShort[0], "points") < 5, qPrintable(QString::number(item(arrShort[0], "points"))));
        QCOMPARE(item(arrShort[1], "points"), item(arrShort[0], "points"));
        // 20261126 ZJH 方案文件被手改成线长是负的：明确报，不能倒着量（极性会反）还报找到
        ParamSet negative = paramsOf("consensus", 290, -400);
        result = runTool(line, negative, clean);
        QCOMPARE(result.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(result.strReason.contains(QStringLiteral("线长")), qPrintable(result.strReason));
    }

    // 20261126 ZJH 找线“最强”和“最成线的”在干扰图上对照：亮块左边那条边（四种转角和亚像素位置），找线区域里加
    // 散斑、磨砂纹理、划痕、平行反光带，另有边只差 12 灰度的低对比图；每种 40 张（固定种子），极性“都行”和“由暗变亮”
    // 各跑一遍。拟合线和真值在线段两头的横向偏差、偏超过 1 px 的张数、耗时都打出来；“最成线的”按下面的界限判
    void lineConsensusNoisy() {
        LineTool line;
        // 20261126 ZJH 亮块的转角、横向挪多少（挪小数看亚像素）
        struct Base {
            double dTilt = 0, dOff = 0;
        };
        const QList<Base> listBases{{0, 0}, {0.5, 0.3}, {-0.5, -0.4}, {1.5, 0.5}};
        const QRect rectArea(230, 60, 140, 460);  // 20261126 ZJH 干扰加在这块里（卡尺中心 x=300、y=95~485，半长 40）
        // 20261126 ZJH 真值：亮块左边在第 dY 行的 x（亮块中心 (450+挪, 290)，半长 150，和 drawBars 同一套转角）
        const auto xTruth = [](const Base& base, double dY) {
            const double dRad = base.dTilt * M_PI / 180.0;
            return 450 + base.dOff + (-150 + (dY - 290) * std::sin(dRad)) / std::cos(dRad);
        };
        // 20261126 ZJH 划痕：nCount 条，中心在边两侧 45 px 以内，方向离边 ±25° 以内，长 40 ~ 160，宽 2
        const auto scratches = [](const Canvas& canvas, std::mt19937& rng, int nCount, double dGray) {
            std::uniform_real_distribution<double> distX(255, 345), distY(100, 480), distTilt(-25, 25),
                distLen(40, 160);
            for (int n = 0; n < nCount; ++n) {
                const double dX = distX(rng);
                const double dY = distY(rng);
                const double dRad = distTilt(rng) * M_PI / 180.0;
                const double dHalf = distLen(rng) / 2;
                const QPointF ptDir(std::sin(dRad), std::cos(dRad));
                addScratch(canvas, QPointF(dX, dY) - ptDir * dHalf, QPointF(dX, dY) + ptDir * dHalf, 2, dGray);
            }
        };
        // 20261126 ZJH 平行反光带：和边平行、离边 8 ~ 16 px（左右随机）、宽 4、长 180（找线区域的 45%）
        const auto band = [&](const Canvas& canvas, std::mt19937& rng, const Base& base, double dGray) {
            std::uniform_real_distribution<double> distGap(8, 16), distStart(95, 305);
            std::bernoulli_distribution distLeft(0.5);
            const double dGap = distLeft(rng) ? -distGap(rng) : distGap(rng);
            const double dY0 = distStart(rng);
            const double dY1 = dY0 + 180;
            addScratch(canvas, QPointF(xTruth(base, dY0) + dGap, dY0), QPointF(xTruth(base, dY1) + dGap, dY1), 4,
                       dGray);
        };
        // 20261126 ZJH 一种干扰：名字、亮块亮度（底色 30）、边强度、怎么加
        struct Scene {
            QString strName;
            double dBlockGray = 120;
            double dThreshold = 20;
            bool bScratches = false;  // 20261126 ZJH 有划痕（会有划痕贴着边斜穿过去，判得松一些）
            std::function<void(const Canvas&, std::mt19937&, const Base&)> fnDisturb;
        };
        const QList<Scene> listScenes{
            {QStringLiteral("只有噪声"), 120, 20, false,
             [&](const Canvas& canvas, std::mt19937& rng, const Base&) { addNoise(canvas, rng, rectArea, 3); }},
            {QStringLiteral("散斑 150 块"), 120, 20, false,
             [&](const Canvas& canvas, std::mt19937& rng, const Base&) {
                 addSpeckles(canvas, rng, rectArea, 150);
                 addNoise(canvas, rng, rectArea, 3);
             }},
            {QStringLiteral("散斑 600 块"), 120, 20, false,
             [&](const Canvas& canvas, std::mt19937& rng, const Base&) {
                 addSpeckles(canvas, rng, rectArea, 600);
                 addNoise(canvas, rng, rectArea, 3);
             }},
            {QStringLiteral("磨砂纹理"), 120, 20, false,
             [&](const Canvas& canvas, std::mt19937& rng, const Base&) {
                 addTexture(canvas, rng, rectArea, 30);
                 addNoise(canvas, rng, rectArea, 3);
             }},
            {QStringLiteral("划痕 12 条"), 120, 20, true,
             [&](const Canvas& canvas, std::mt19937& rng, const Base&) {
                 scratches(canvas, rng, 12, 220);
                 addNoise(canvas, rng, rectArea, 3);
             }},
            {QStringLiteral("平行反光带"), 120, 20, false,
             [&](const Canvas& canvas, std::mt19937& rng, const Base& base) {
                 band(canvas, rng, base, 220);
                 addNoise(canvas, rng, rectArea, 3);
             }},
            {QStringLiteral("散斑 600 块 + 划痕 12 条"), 120, 20, true,
             [&](const Canvas& canvas, std::mt19937& rng, const Base&) {
                 addSpeckles(canvas, rng, rectArea, 600);
                 scratches(canvas, rng, 12, 220);
                 addNoise(canvas, rng, rectArea, 3);
             }},
            {QStringLiteral("低对比（边差 12 灰度）"), 42, 5, false,
             [&](const Canvas& canvas, std::mt19937& rng, const Base&) { addNoise(canvas, rng, rectArea, 2); }},
            {QStringLiteral("低对比 + 划痕 12 条"), 42, 5, true,
             [&](const Canvas& canvas, std::mt19937& rng, const Base&) {
                 scratches(canvas, rng, 12, 80);
                 addNoise(canvas, rng, rectArea, 2);
             }},
        };
        const auto paramsOf = [&](const char* pSelect, const char* pPolarity, double dThreshold, int nCalipers = 40) {
            return ParamSet(JsonNode::object({{"x", JsonNode::number(300)},
                                              {"y", JsonNode::number(290)},
                                              {"angle", JsonNode::number(0)},
                                              {"halfLen", JsonNode::number(40)},
                                              {"length", JsonNode::number(400)},
                                              {"calipers", JsonNode::number(nCalipers)},
                                              {"threshold", JsonNode::number(dThreshold)},
                                              {"polarity", JsonNode::string(pPolarity)},
                                              {"edgeSelect", JsonNode::string(pSelect)}}),
                            line.params());
        };
        const auto median = [](QList<double> listValues) {
            if (listValues.isEmpty()) {
                return std::nan("");
            }
            std::sort(listValues.begin(), listValues.end());
            return listValues[listValues.size() / 2];
        };
        // 20261126 ZJH 一种取法在一种干扰上的统计
        struct Stat {
            int nRuns = 0, nFail = 0, nGross = 0;  // 20261126 ZJH 跑了几张、没找到几张、找到但偏超过 1 px 几张
            QList<double> listDev, listAngle, listMs;
            double dMaxPoints = 0;
        };
        // 20261126 ZJH 两种亮度的底图各画一遍（四种转角）
        QMap<double, QList<Frame>> mapBaseFrames;
        for (const double dGray : {120.0, 42.0}) {
            for (const Base& base : listBases) {
                mapBaseFrames[dGray].append(drawBars({{450 + base.dOff, 290, 300, 600, base.dTilt, dGray}}));
            }
        }
        const int nSeeds = std::max(10, qEnvironmentVariableIntValue("GW_LINE_NOISY_SEEDS"));
        QElapsedTimer timer;
        timer.start();
        ShotImages heavyImages;  // 20261126 ZJH 留一张重散斑图后面量卡尺数对耗时的影响
        for (int nScene = 0; nScene < listScenes.size(); ++nScene) {
            const Scene& scene = listScenes[nScene];
            // 20261126 ZJH 每种转角 10 张，种子固定（环境变量 GW_LINE_NOISY_SEEDS 可以加大张数，查问题时用；
            // 下面的界限只在 10 和 25 两种张数上核过，别的张数不保证过）
            QList<std::pair<Base, ShotImages>> listImages;
            for (int nBase = 0; nBase < listBases.size(); ++nBase) {
                for (int nSeed = 0; nSeed < nSeeds; ++nSeed) {
                    std::mt19937 rng(static_cast<unsigned>(100000 * nScene + 1000 * nBase + nSeed + 1));
                    listImages.append(
                        {listBases[nBase],
                         ShotImages{withPixels(mapBaseFrames[scene.dBlockGray][nBase], [&](const Canvas& canvas) {
                             scene.fnDisturb(canvas, rng, listBases[nBase]);
                         })}});
                }
            }
            if (nScene == 2) {
                heavyImages = listImages.first().second;
            }
            for (const char* pPolarity : {"any", "light"}) {
                Stat arrStats[2];
                const char* arrSelects[2] = {"strongest", "consensus"};
                for (int nMode = 0; nMode < 2; ++nMode) {
                    Stat& stat = arrStats[nMode];
                    const ParamSet params = paramsOf(arrSelects[nMode], pPolarity, scene.dThreshold);
                    runTool(line, params, listImages.first().second);  // 20261126 ZJH 先跑一次热身，不计时
                    for (const auto& [base, images] : listImages) {
                        timer.restart();
                        const ToolResult result = runTool(line, params, images);
                        stat.listMs.append(timer.nsecsElapsed() / 1e6);
                        ++stat.nRuns;
                        if (!result.ok()) {
                            ++stat.nFail;
                            continue;
                        }
                        QVERIFY(!result.listGraphics.isEmpty());
                        // 20261126 ZJH 拟合线在首尾两把卡尺那一行（y = 95、485）和真值差多少，取大的
                        const Graphic& graphic = result.listGraphics.first();
                        double dDev = 0;
                        for (const double dY : {95.0, 485.0}) {
                            const double dT = (dY - graphic.pt1.y()) / (graphic.pt2.y() - graphic.pt1.y());
                            const double dX = graphic.pt1.x() + dT * (graphic.pt2.x() - graphic.pt1.x());
                            dDev = std::max(dDev, std::abs(dX - xTruth(base, dY)));
                        }
                        stat.listDev.append(dDev);
                        stat.listAngle.append(std::abs(item(result, "angle") - (-90 + base.dTilt)));
                        stat.nGross += dDev > 1.0 ? 1 : 0;
                        stat.dMaxPoints = std::max(stat.dMaxPoints, item(result, "points"));
                    }
                    // 20261126 ZJH 边点数不比卡尺数多（一把只出一个点在 lineConsensus 里查）
                    QVERIFY2(stat.dMaxPoints <= 40, qPrintable(QString::number(stat.dMaxPoints)));
                    qInfo().noquote() << QStringLiteral(
                                             "%1｜极性%2｜%3：没找到 %4/%5，偏超 1 px %6 张，偏差中位 %7 最大 %8 px，"
                                             "角度差最大 %9°，耗时中位 %10 最慢 %11 ms")
                                             .arg(scene.strName,
                                                  QLatin1String(pPolarity) == QLatin1String("any")
                                                      ? QStringLiteral("都行")
                                                      : QStringLiteral("由暗变亮"),
                                                  nMode == 0 ? QStringLiteral("最强") : QStringLiteral("最成线的"))
                                             .arg(stat.nFail)
                                             .arg(stat.nRuns)
                                             .arg(stat.nGross)
                                             .arg(median(stat.listDev), 0, 'f', 3)
                                             .arg(stat.listDev.isEmpty()
                                                      ? std::nan("")
                                                      : *std::max_element(stat.listDev.begin(), stat.listDev.end()),
                                                  0, 'f', 3)
                                             .arg(stat.listAngle.isEmpty()
                                                      ? std::nan("")
                                                      : *std::max_element(stat.listAngle.begin(), stat.listAngle.end()),
                                                  0, 'f', 3)
                                             .arg(median(stat.listMs), 0, 'f', 3)
                                             .arg(*std::max_element(stat.listMs.begin(), stat.listMs.end()), 0, 'f', 3);
                }
                // 20261126 ZJH “最强”只打出来对照。“最成线的”要判：每张都找得到；没有划痕的干扰一张都不许偏超过 1 px；
                // 有划痕时会有划痕贴着边斜穿过去（成线容差以内分不出来），偏的不超过一成
                const Stat& consensus = arrStats[1];
                const QString strWhere = QStringLiteral("%1，极性 %2").arg(scene.strName, QLatin1String(pPolarity));
                QVERIFY2(consensus.nFail == 0, qPrintable(strWhere));
                QVERIFY2(consensus.nGross * 10 <= (scene.bScratches ? consensus.nRuns : 0), qPrintable(strWhere));
            }
        }
        // 20261126 ZJH 卡尺数对耗时的影响：重散斑图上两种取法各跑 30 次取中位（只打出来）
        for (const int nCalipers : {20, 40, 100, 200}) {
            QStringList listParts;
            for (const char* pSelect : {"strongest", "consensus"}) {
                const ParamSet params = paramsOf(pSelect, "any", 20, nCalipers);
                runTool(line, params, heavyImages);
                QList<double> listMs;
                for (int i = 0; i < 30; ++i) {
                    timer.restart();
                    runTool(line, params, heavyImages);
                    listMs.append(timer.nsecsElapsed() / 1e6);
                }
                listParts.append(QStringLiteral("%1 %2 ms").arg(QLatin1String(pSelect)).arg(median(listMs), 0, 'f', 3));
            }
            qInfo().noquote() << QStringLiteral("散斑 600 块，%1 把卡尺：%2").arg(nCalipers).arg(listParts.join("，"));
        }
    }

    // 20261120 ZJH 缺省不判的输出项：没设过不判、不算“还没定上下限”；打勾才判；按最近件定上下限时只填上下限不替人打勾
    void judgeDefaultOff() {
        JudgeTool judge;
        ToolRun circle{6, "circle", "找圆", {}};
        circle.result.listItems = {{"diameter", 80.0, true, "直径", "px"}, {"points", 36.0, true, "边点数", "", false}};
        ParamSet params(
            JsonNode::object(
                {{"limits", JsonNode::object({{"6.diameter", JsonNode::object({{"lo", JsonNode::number(79)},
                                                                               {"hi", JsonNode::number(81)}})}})}}),
            judge.params());
        ToolResult result = runTool(judge, params, {}, {}, {circle}, Calib{});
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        for (const JudgedItem& judged : result.listJudged) {
            if (judged.strKey == QStringLiteral("points")) {
                QVERIFY(!judged.bOn);
            }
        }
        // 20261120 ZJH 打勾、没定上下限：不过
        params.set("limits",
                   JsonNode::object(
                       {{"6.diameter", JsonNode::object({{"lo", JsonNode::number(79)}, {"hi", JsonNode::number(81)}})},
                        {"6.points", JsonNode::object({{"on", JsonNode::boolean(true)}})}}));
        result = runTool(judge, params, {}, {}, {circle}, Calib{});
        QCOMPARE(result.nStatus, tool_status::s_nJudgeNg);
        QVERIFY2(result.strReason.contains(QStringLiteral("还没定上下限")), qPrintable(result.strReason));
        // 20261120 ZJH 按最近件定：边点数有上下限、没打勾；直径打勾
        QList<QList<ToolRun>> listHistory;
        for (int i = 0; i < 20; ++i) {
            listHistory.append({circle});
        }
        ParamSet fresh(JsonNode::object(), judge.params());
        QVERIFY(act(judge, "autolimits", fresh, {}, {}, listHistory, listHistory.last()).ok());
        const JsonNode* pPoints = fresh.value("limits")->find("6.points");
        QVERIFY(pPoints && pPoints->find("lo") && pPoints->find("hi"));
        QVERIFY(pPoints->find("on") && !pPoints->find("on")->toBool());
        QVERIFY(fresh.value("limits")->find("6.diameter")->find("on")->toBool());
        QVERIFY(runTool(judge, fresh, {}, {}, {circle}, Calib{}).ok());
    }

    // 20261119 ZJH 判定：没定上下限不过；关掉的项不参与；下限大于上限不过；标定换毫米；补偿
    void judge() {
        JudgeTool judge;
        ToolRun circle{6, "circle", "找圆", {}};
        circle.result.listItems = {{"diameter", 80.0, true, "直径", "px"}, {"roundness", 0.02, true, "圆度", "px"}};
        const QList<ToolRun> listEarlier{circle};
        ParamSet params(JsonNode::object(), judge.params());
        ToolResult result = runTool(judge, params, {}, {}, listEarlier, Calib{0.05, 0.05});
        QCOMPARE(result.nStatus, tool_status::s_nJudgeNg);
        QCOMPARE(result.listJudged.size(), 2);
        QVERIFY(result.strReason.contains(QStringLiteral("还没定上下限")));
        QCOMPARE(result.listJudged[0].strUnit, QStringLiteral("mm"));
        QVERIFY(std::abs(result.listJudged[0].dValue - 4.0) < 1e-9);  // 20261119 ZJH 80 px × 0.05
        params.set("limits", JsonNode::object({{"6.diameter", JsonNode::object({{"on", JsonNode::boolean(true)},
                                                                                {"lo", JsonNode::number(3.92)},
                                                                                {"hi", JsonNode::number(4.08)}})},
                                               {"6.roundness", JsonNode::object({{"on", JsonNode::boolean(false)}})}}));
        result = runTool(judge, params, {}, {}, listEarlier, Calib{0.05, 0.05});
        QVERIFY2(result.ok(), qPrintable(result.strReason));  // 20261119 ZJH 圆度关掉了，不参与
        params.set("limits", JsonNode::object({{"6.diameter", JsonNode::object({{"lo", JsonNode::number(3.92)},
                                                                                {"hi", JsonNode::number(4.08)},
                                                                                {"k", JsonNode::number(1.05)}})},
                                               {"6.roundness", JsonNode::object({{"on", JsonNode::boolean(false)}})}}));
        result = runTool(judge, params, {}, {}, listEarlier, Calib{0.05, 0.05});
        QCOMPARE(result.nStatus, tool_status::s_nJudgeNg);  // 20261119 ZJH 4.0 × 1.05 = 4.2 超上限
        QVERIFY2(result.strReason.contains(QStringLiteral("大于上限")), qPrintable(result.strReason));
        params.set("limits",
                   JsonNode::object(
                       {{"6.diameter", JsonNode::object({{"lo", JsonNode::number(5)}, {"hi", JsonNode::number(4)}})},
                        {"6.roundness", JsonNode::object({{"on", JsonNode::boolean(false)}})}}));
        result = runTool(judge, params, {}, {}, listEarlier, Calib{0.05, 0.05});
        QVERIFY(result.strReason.contains(QStringLiteral("下限大于上限")));
        // 20261119 ZJH 没标定：显示像素
        result = runTool(judge, params, {}, {}, listEarlier, Calib{});
        QCOMPARE(result.listJudged[0].strUnit, QStringLiteral("px"));
    }

    // 20261125 ZJH 超限几项及以上判 NG（docs/11 Q20 / Q21）：只数超限的项；没到几项判定照样过，但超限的那一项照样标不过；
    // 到了判 NG，原因说超了几项；没定上下限、没算出来的不数、照旧不过
    void judgeNgItems() {
        JudgeTool judge;
        ToolRun gaps{6, "line", "找线", {}};
        gaps.result.listItems = {
            {"a", 10.0, true, "边1", "mm"}, {"b", 20.0, true, "边2", "mm"}, {"c", 30.0, true, "边3", "mm"}};
        const QList<ToolRun> listEarlier{gaps};
        auto limit = [](double dLo, double dHi) {
            return JsonNode::object({{"lo", JsonNode::number(dLo)}, {"hi", JsonNode::number(dHi)}});
        };
        // 20261125 ZJH 边1 超上限、边2 超下限、边3 合格：超 2 项
        ParamSet params(
            JsonNode::object(
                {{"limits", JsonNode::object({{"6.a", limit(0, 9)}, {"6.b", limit(21, 25)}, {"6.c", limit(29, 31)}})}}),
            judge.params());
        ToolResult result = runTool(judge, params, {}, {}, listEarlier, Calib{}, 1);
        QCOMPARE(result.nStatus, tool_status::s_nJudgeNg);
        result = runTool(judge, params, {}, {}, listEarlier, Calib{}, 2);
        QCOMPARE(result.nStatus, tool_status::s_nJudgeNg);
        QVERIFY2(result.strReason.contains(QStringLiteral("超限 2 项")), qPrintable(result.strReason));
        // 20261125 ZJH 设 3 项才判 NG：判定过，超限的两项照样标不过、原因照写
        result = runTool(judge, params, {}, {}, listEarlier, Calib{}, 3);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY(!result.listJudged[0].bPass && result.listJudged[0].strReason.contains(QStringLiteral("大于上限")));
        QVERIFY(!result.listJudged[1].bPass && result.listJudged[1].strReason.contains(QStringLiteral("小于下限")));
        QVERIFY(result.listJudged[2].bPass);
        // 20261125 ZJH 没定上下限：不管设几项都不过
        params.set("limits", JsonNode::object({{"6.a", limit(0, 9)}, {"6.b", limit(19, 25)}}));
        result = runTool(judge, params, {}, {}, listEarlier, Calib{}, 3);
        QCOMPARE(result.nStatus, tool_status::s_nJudgeNg);
        QVERIFY2(result.strReason.contains(QStringLiteral("还没定上下限")), qPrintable(result.strReason));
        // 20261125 ZJH 没算出来（找线失败）：不数进超限，照旧不过
        ToolRun failed = gaps;
        failed.result = ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("外边取到的边太少"));
        failed.result.listItems = {{"a", 0.0, false, "边1", "mm"}};
        params.set("limits", JsonNode::object({{"6.a", limit(0, 9)}}));
        result = runTool(judge, params, {}, {}, {failed}, Calib{}, 3);
        QCOMPARE(result.nStatus, tool_status::s_nJudgeNg);
        QVERIFY2(result.strReason.contains(QStringLiteral("没算出来")), qPrintable(result.strReason));
    }

    // 20261119 ZJH 按最近 20 件定：20 拍和 5 拍
    void judgeAutoLimits() {
        JudgeTool judge;
        QList<QList<ToolRun>> listHistory;
        for (int i = 0; i < 25; ++i) {
            ToolRun circle{6, "circle", "找圆", {}};
            circle.result.listItems = {{"diameter", 80.0 + (i % 5) * 0.02, true, "直径", "px"}};
            listHistory.append({circle});
        }
        ParamSet params(JsonNode::object(), judge.params());
        ToolResult result = act(judge, "autolimits", params, {}, {}, listHistory, listHistory.last());
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY(result.strReason.isEmpty());  // 20261119 ZJH 够 20 拍，没有提示
        const JsonNode* pLimit = params.value("limits")->find("6.diameter");
        QVERIFY(pLimit && pLimit->find("lo") && pLimit->find("hi"));
        // 20261119 ZJH 均值 80.04，3σ 很小，1% 大：上下限 ±0.8
        QVERIFY(std::abs(pLimit->find("hi")->toNumber() - 80.84) < 0.01);
        ParamSet params5(JsonNode::object(), judge.params());
        result = act(judge, "autolimits", params5, {}, {}, listHistory.mid(0, 5), listHistory.last());
        QVERIFY(result.ok());
        QVERIFY2(result.strReason.contains(QStringLiteral("只有 5 拍")), qPrintable(result.strReason));
        ParamSet params0(JsonNode::object(), judge.params());
        QVERIFY(!act(judge, "autolimits", params0, {}, {}, {}, {}).ok());
    }

    // 20261119 ZJH 发送结果：写假 PLC；测试连通；断开时失败
    void send() {
        FakePlc::instance().clear();
        SendTool tool;
        ToolRun judgeRun{8, "judge", "判定", {}};
        judgeRun.result.listJudged = {
            JudgedItem{6, "diameter", "找圆 · 直径", "mm", 4.012, true, true, 3.92, 4.08, true, {}}};
        ParamSet params(JsonNode::object(), tool.params());
        QVERIFY(runTool(tool, params, {}, {}, {judgeRun}).ok());
        QCOMPARE(FakePlc::instance().read(100 + plc::s_nEchoCommand),
                 plc::s_nCmdDetect);                                         // 20261119 ZJH 回显检测指令码
        QCOMPARE(FakePlc::instance().read(100 + plc::s_nResultCode), 1);     // 20261119 ZJH OK
        QCOMPARE(FakePlc::instance().read(100 + plc::s_nValues), 4012);      // 20261119 ZJH ×1000 低字
        QCOMPARE(FakePlc::instance().read(100 + plc::s_nValues + 1), 0);     // 20261119 ZJH 高字
        QCOMPARE(FakePlc::instance().read(100 + plc::s_nVisionTrigger), 1);  // 20261119 ZJH 最后置视觉触发
        QCOMPARE(plc::registerPlan(100, judgeRun.result.listJudged).size(),
                 12);  // 20261123 ZJH P2 加了参数 2、心跳计数、回复数据；20261125 ZJH 加了序列号
        QVERIFY(act(tool, "testplc", params, {}).ok());
        QVERIFY(params.boolean("tested"));
        FakePlc::instance().setOnlineForTest(false);
        QVERIFY(!act(tool, "testplc", params, {}).ok());
        QVERIFY(!params.boolean("tested"));
        QVERIFY(!runTool(tool, params, {}, {}, {judgeRun}).ok());
        FakePlc::instance().setOnlineForTest(true);
    }

    // 20261119 ZJH 整条拍照位经执行器：良品 200 全 OK，不良 200 全 NG（偏差为限宽的 3 倍以上）
private:
    // 20261124 ZJH 一图多件验收用的方案：轮廓匹配（在 frameTrain 上框 rcBox 训练）+ 卡尺量亮边 + 卡尺量孔 + 判定；
    // 件的几何按 dScale 放大（φ8 小件 × dScale），比例 0.05 mm/px；亮边宽 26·s px、孔径 80·s px
    struct MultiRig {
        std::optional<Document> doc;
        int nShot = 0;
    };
    static MultiRig multiRig(const Frame& frameTrain, const QPointF& ptCenter, double dScale, int nMaxCount) {
        MultiRig rig;
        ToolRegistry registry;
        QString strErr;
        rig.doc = createProject("多件验收线", "φ8 小件", {{"工位1", 1}}, strErr);
        rig.nShot = rig.doc->project.listStations[0].listShots[0].nId;
        Shot* pShot = findShot(rig.doc->project, rig.nShot);
        pShot->strPieces = QStringLiteral("multi");
        pShot->multi.nMaxCount = nMaxCount;
        const int nSource = pShot->listTools[0].nId;
        const int nShape = insertTool(*rig.doc, rig.nShot, nSource, "shape", "轮廓匹配", strErr);
        const int nEdge = insertTool(*rig.doc, rig.nShot, nShape, "caliper", "亮边", strErr);
        const int nHole = insertTool(*rig.doc, rig.nShot, nEdge, "caliper", "孔径", strErr);
        const int nJudge = insertTool(*rig.doc, rig.nShot, nHole, "judge", "判定", strErr);
        setRecipeCalib(*rig.doc, 1, 0.05, 0.05, strErr);
        ShapeTool shape;
        ParamSet shapeParams = boxParams(shape, ptCenter.x(), ptCenter.y(), 330 * dScale, 220 * dScale, 60, 0.5);
        const ToolResult trained = trainOn(shape, shapeParams, frameTrain);
        if (!trained.ok()) {
            qWarning() << "train failed" << trained.strReason;
        }
        setToolParams(*rig.doc, 1, nShape, shapeParams.stored(), strErr);
        setToolModel(*rig.doc, 1, nShape, "shm", shapeParams.models().value("shm"), strErr);
        const QString strFrame = QStringLiteral("tool:%1").arg(nShape);
        // 20261124 ZJH 亮边在件坐标 u = −150 ~ −124（× s），在 v = −60·s 横着量；孔心 (60, 0)·s，横着量孔径
        setToolParams(*rig.doc, 1, nEdge,
                      JsonNode::object({{"frame", JsonNode::string(strFrame)},
                                        {"x", JsonNode::number(-137 * dScale)},
                                        {"y", JsonNode::number(-60 * dScale)},
                                        {"halfLen", JsonNode::number(30 * dScale)}}),
                      strErr);
        setToolParams(*rig.doc, 1, nHole,
                      JsonNode::object({{"frame", JsonNode::string(strFrame)},
                                        {"x", JsonNode::number(60 * dScale)},
                                        {"y", JsonNode::number(0)},
                                        {"halfLen", JsonNode::number(55 * dScale)},
                                        {"polarity", JsonNode::string("dark")}}),
                      strErr);
        const auto on = [](double dLo, double dHi) {
            return JsonNode::object(
                {{"on", JsonNode::boolean(true)}, {"lo", JsonNode::number(dLo)}, {"hi", JsonNode::number(dHi)}});
        };
        const JsonNode off = JsonNode::object({{"on", JsonNode::boolean(false)}});
        // 20261124 ZJH 亮边 1.3·s mm ± 0.05、孔径 4·s mm ± 0.08；反面的件亮边、孔都换了边，卡尺量不到或量错 → NG
        setToolParams(
            *rig.doc, 1, nJudge,
            JsonNode::object({{"limits", JsonNode::object({
                                             {QStringLiteral("%1.width").arg(nEdge), on(1.25 * dScale, 1.35 * dScale)},
                                             {QStringLiteral("%1.position").arg(nEdge), off},
                                             {QStringLiteral("%1.width").arg(nHole), on(3.92 * dScale, 4.08 * dScale)},
                                             {QStringLiteral("%1.position").arg(nHole), off},
                                             {QStringLiteral("%1.score").arg(nShape), off},
                                         })}}),
            strErr);
        return rig;
    }

private Q_SLOTS:
    // 20261124 ZJH 一图多件验收 2（docs/06 第 13 节）：6、8、20 件合成图，真工具逐件跑——全 OK、某件不良、某件反面、
    // 空盘、少一件（应有件数），每件结论、件号顺序（先上一行从左到右）、毫米坐标都对
    void multiAcceptance() {
        ToolRegistry registry;
        QString strErr;
        QVERIFY(registerBuiltinTools(registry, strErr));
        for (int nPieces : {6, 8, 20}) {
            SynthSeries s = series(0, 0);
            s.nPieces = nPieces;
            s.dBadDelta = 6;  // 20261124 ZJH 孔半径或边宽偏 6 px = 0.3 mm
            // 20261124 ZJH 训练图：都不转，在第 1 件上训练
            QList<SynthTruth> listTrain;
            const QList<SynthParams> listTrainPieces = synthSeriesMulti(s, 1);
            const Frame frameTrain = imageFrame(renderSynthMulti(listTrainPieces.front(), listTrainPieces, &listTrain));
            MultiRig rig = multiRig(frameTrain, QPointF(listTrain[0].dCenterX, listTrain[0].dCenterY), 1.0, 20);
            ShotExecutor exec(registry);
            s.dAngleRange = 8;
            for (int nCase = 0; nCase < 4; ++nCase) {
                // 20261124 ZJH 0 全良品；1 第 3 件不良；2 第 2 件反面；3 空盘
                QList<SynthParams> listPieces = synthSeriesMulti(s, 10 + nCase, nCase == 1 ? 3 : 0);
                for (SynthParams& piece : listPieces) {
                    piece.bFlipped = false;
                }
                if (nCase == 2) {
                    listPieces[1].bFlipped = true;
                }
                const SynthParams base = listPieces.front();
                if (nCase == 3) {
                    listPieces.clear();
                }
                QList<SynthTruth> listTruths;
                const Frame frame = imageFrame(renderSynthMulti(base, listPieces, &listTruths));
                const ShotResult result = exec.run(*rig.doc, 1, rig.nShot, {frame}, Deadline(5000));
                const QString strWhat =
                    QStringLiteral("%1 件 第 %2 种：%3").arg(nPieces).arg(nCase).arg(result.strReason);
                if (nCase == 3) {
                    QCOMPARE(result.nCode, shot_code::s_nNg);
                    QVERIFY2(result.listPieces.isEmpty(), qPrintable(strWhat));
                    QCOMPARE(result.strReason, QStringLiteral("一件都没找到（空盘）"));
                    continue;
                }
                QVERIFY2(result.listPieces.size() == nPieces, qPrintable(strWhat));
                // 20261124 ZJH 合成图按格子摆：第 k 件（行优先）就是件号 k；位置、毫米坐标对
                for (int k = 0; k < nPieces; ++k) {
                    const PieceResult& piece = result.listPieces[k];
                    const SynthTruth& truth = listTruths[k];
                    QVERIFY2(std::hypot(piece.pose->dX - truth.dCenterX, piece.pose->dY - truth.dCenterY) < 0.5,
                             qPrintable(QStringLiteral("%1 件号 %2 对不上").arg(strWhat).arg(k + 1)));
                    QVERIFY(std::abs(piece.poseMm->dX - truth.dCenterX * 0.05) < 0.03);
                    const bool bShouldOk = !truth.bBad && !truth.bFlipped;
                    QVERIFY2((piece.eState == PieceState::Ok) == bShouldOk,
                             qPrintable(QStringLiteral("%1 件 %2：%3").arg(strWhat).arg(k + 1).arg(piece.strReason)));
                }
                QCOMPARE(result.bOk, nCase == 0);
                if (nCase == 1) {
                    QVERIFY2(result.strReason.startsWith(QStringLiteral("件 3：")), qPrintable(strWhat));
                }
                if (nCase == 2) {
                    QVERIFY2(result.strReason.startsWith(QStringLiteral("件 2：")), qPrintable(strWhat));
                }
            }
            // 20261124 ZJH 应有件数：少一件 NG，坐标照发
            findShot(rig.doc->project, rig.nShot)->multi.nExpectCount = nPieces;
            QList<SynthParams> listLess = synthSeriesMulti(s, 30);
            const SynthParams base = listLess.front();
            listLess.removeLast();
            const ShotResult less =
                exec.run(*rig.doc, 1, rig.nShot, {imageFrame(renderSynthMulti(base, listLess))}, Deadline(5000));
            QCOMPARE(less.nCode, shot_code::s_nNg);
            QCOMPARE(less.strReason, QStringLiteral("应有 %1 件，找到 %2 件").arg(nPieces).arg(nPieces - 1));
            QCOMPARE(less.listPieces.size(), nPieces - 1);
        }
    }

    // 20261124 ZJH 一图多件验收 5：4024×3036 的图上 8 件（件放大 2.5 倍），每件轮廓匹配 + 2 个卡尺 + 判定，
    // 一拍（预热后）不超过 500 ms，全 OK
    void multiSpeed() {
        ToolRegistry registry;
        QString strErr;
        QVERIFY(registerBuiltinTools(registry, strErr));
        const double dScale = 2.5;
        const SynthPart partBase = *synthPreset(QStringLiteral("φ8 小件"));
        SynthPart part{partBase.dWidth * dScale, partBase.dHeight * dScale, partBase.dEdgeWidth * dScale,
                       partBase.dHoleU * dScale, partBase.dHoleV * dScale,  partBase.dHoleR * dScale};
        // 20261124 ZJH 4 列 2 行，每格 1006 × 1518
        const auto render = [&](double dAngleStep, QList<SynthTruth>* pTruths) {
            QList<SynthParams> listPieces;
            for (int k = 0; k < 8; ++k) {
                SynthParams params;
                params.nWidth = 4024;
                params.nHeight = 3036;
                params.part = part;
                params.dCenterX = 1006 * (k % 4 + 0.5) + 15 * (k % 3 - 1) * (dAngleStep != 0);
                params.dCenterY = 1518 * (k / 4 + 0.5) + 20 * (k % 2) * (dAngleStep != 0);
                params.dAngleDeg = dAngleStep * (k % 5 - 2);
                params.nSeed = 9;
                listPieces.append(params);
            }
            return imageFrame(renderSynthMulti(listPieces.front(), listPieces, pTruths));
        };
        QList<SynthTruth> listTrain;
        const Frame frameTrain = render(0, &listTrain);
        MultiRig rig = multiRig(frameTrain, QPointF(listTrain[0].dCenterX, listTrain[0].dCenterY), dScale, 20);
        ShotExecutor exec(registry);
        const Frame frame = render(2.5, nullptr);
        ShotResult result = exec.run(*rig.doc, 1, rig.nShot, {frame}, Deadline(5000));  // 20261124 ZJH 预热
        QElapsedTimer timer;
        timer.start();
        result = exec.run(*rig.doc, 1, rig.nShot, {frame}, Deadline(5000));
        const qint64 nMs = timer.elapsed();
        qInfo() << "8 pieces 4024x3036:" << nMs << "ms, inspect" << result.dMsInspect;
        QVERIFY2(result.bOk, qPrintable(result.strReason));
        QCOMPARE(result.listPieces.size(), 8);
        QVERIFY2(nMs <= 500, qPrintable(QString::number(nMs)));
    }

    void goodAndBad200() {
        ToolRegistry registry;
        QString strErr;
        QVERIFY(registerBuiltinTools(registry, strErr));
        auto doc = createProject("验证线", "φ8 小件", {{"工位1", 1}}, strErr);
        const int nShot = doc->project.listStations[0].listShots[0].nId;
        const int nSource = doc->project.listStations[0].listShots[0].listTools[0].nId;
        const int nShape = insertTool(*doc, nShot, nSource, "shape", "轮廓匹配", strErr);
        const int nCircle = insertTool(*doc, nShot, nShape, "circle", "找圆", strErr);
        const int nCaliper = insertTool(*doc, nShot, nCircle, "caliper", "卡尺", strErr);
        const int nJudge = insertTool(*doc, nShot, nCaliper, "judge", "判定", strErr);
        insertTool(*doc, nShot, nJudge, "send", "发送结果", strErr);
        QVERIFY(setRecipeCalib(*doc, 1, 0.05, 0.05, strErr));
        // 20261119 ZJH 训练模板，写进品种
        ShapeTool shape;
        const ParamSet shapeParams = trainedShape(shape);
        QVERIFY(setToolParams(*doc, 1, nShape, shapeParams.stored(), strErr));
        QVERIFY(setToolModel(*doc, 1, nShape, "shm", shapeParams.models().value("shm"), strErr));
        const QString strFrame = QStringLiteral("tool:%1").arg(nShape);
        QVERIFY(setToolParams(*doc, 1, nCircle,
                              JsonNode::object({{"frame", JsonNode::string(strFrame)},
                                                {"cx", JsonNode::number(60)},
                                                {"cy", JsonNode::number(0)},
                                                {"rIn", JsonNode::number(30)},
                                                {"rOut", JsonNode::number(50)}}),
                              strErr));
        QVERIFY(setToolParams(*doc, 1, nCaliper,
                              JsonNode::object({{"frame", JsonNode::string(strFrame)},
                                                {"x", JsonNode::number(-137)},
                                                {"y", JsonNode::number(-60)},
                                                {"halfLen", JsonNode::number(30)}}),
                              strErr));
        // 20261119 ZJH 上下限照规格示例：直径 3.92~4.08、宽度 1.27~1.33（毫米）；圆心、圆度、位置关掉
        const auto on = [](double dLo, double dHi) {
            return JsonNode::object(
                {{"on", JsonNode::boolean(true)}, {"lo", JsonNode::number(dLo)}, {"hi", JsonNode::number(dHi)}});
        };
        const JsonNode off = JsonNode::object({{"on", JsonNode::boolean(false)}});
        QVERIFY(
            setToolParams(*doc, 1, nJudge,
                          JsonNode::object({{"limits", JsonNode::object({
                                                           {QStringLiteral("%1.diameter").arg(nCircle), on(3.92, 4.08)},
                                                           {QStringLiteral("%1.centerX").arg(nCircle), off},
                                                           {QStringLiteral("%1.centerY").arg(nCircle), off},
                                                           {QStringLiteral("%1.roundness").arg(nCircle), off},
                                                           {QStringLiteral("%1.width").arg(nCaliper), on(1.27, 1.33)},
                                                           {QStringLiteral("%1.position").arg(nCaliper), off},
                                                           {QStringLiteral("%1.score").arg(nShape), off},
                                                       })}}),
                          strErr));
        ShotExecutor exec(registry);
        SynthSeries s = series(50, 10);
        s.dBadDelta = 6;  // 20261119 ZJH 孔半径或边宽偏 6 px = 0.3 mm，远大于限宽（直径 ±0.08、宽度 ±0.03）
        for (quint64 i = 1; i <= 200; ++i) {
            const ShotResult good = exec.run(*doc, 1, nShot, {frameOf(synthSeriesParams(s, i, false))}, Deadline(5000));
            QVERIFY2(good.bOk, qPrintable(QStringLiteral("良品第 %1 张：%2").arg(i).arg(good.strReason)));
            const ShotResult bad =
                exec.run(*doc, 1, nShot, {frameOf(synthSeriesParams(s, 1000 + i, true))}, Deadline(5000));
            QVERIFY2(!bad.bOk && bad.nCode == shot_code::s_nNg,
                     qPrintable(QStringLiteral("不良第 %1 张：码 %2 %3").arg(i).arg(bad.nCode).arg(bad.strReason)));
        }
    }
};

QTEST_GUILESS_MAIN(TstHalconTools)
#include "tst_halcon_tools.moc"
