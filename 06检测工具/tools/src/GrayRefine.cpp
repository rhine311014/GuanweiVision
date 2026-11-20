// 20261119 ZJH 灰度精修实现（原理见头文件）
#include "GrayRefine.h"

#include <QDataStream>
#include <QIODevice>
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <numbers>
#include <thread>

namespace gw {

namespace {

constexpr quint32 s_nMagic = 0x32465247;  // 20261119 ZJH 模板文件开头 "GRF2"（第 2 版：多了整框网格）
constexpr int s_nMaxBoxSamples = 4000;    // 20261119 ZJH 整框网格最多取多少个点
constexpr double s_dDegToRad = std::numbers::pi / 180.0;

// 20261119 ZJH 一个像素的灰度（彩色按亮度），坐标夹在图里
double grayAt(const Image& img, int nX, int nY) {
    nX = std::clamp(nX, 0, img.width() - 1);
    nY = std::clamp(nY, 0, img.height() - 1);
    const uchar* pRow = img.constScanLine(nY);
    // 20261119 ZJH 彩色：常用亮度系数
    if (img.format() == PixelFormat::Rgb8) {
        return 0.299 * pRow[nX * 3] + 0.587 * pRow[nX * 3 + 1] + 0.114 * pRow[nX * 3 + 2];
    }
    return pRow[nX];
}

// 20261119 ZJH 一块平滑过的图：左上角 (nX0, nY0)、宽高，按行存
struct Patch {
    int nX0 = 0;
    int nY0 = 0;
    int nW = 0;
    int nH = 0;
    std::vector<float> vecData;

    float at(int nX, int nY) const { return vecData[static_cast<size_t>(nY) * nW + nX]; }

    // 20261119 ZJH 双三次（Keys，a = −0.5）取值和梯度；dX、dY 是图像坐标（像素中心为整数）。离边太近返回 false
    bool sample(double dX, double dY, double& dValue, double& dGx, double& dGy) const {
        const double dPx = dX - nX0;
        const double dPy = dY - nY0;
        const int nIx = static_cast<int>(std::floor(dPx));
        const int nIy = static_cast<int>(std::floor(dPy));
        // 20261119 ZJH 四乘四邻域都要在块里
        if (nIx < 1 || nIy < 1 || nIx + 2 >= nW || nIy + 2 >= nH) {
            return false;
        }
        std::array<double, 4> arrWx{}, arrDx{}, arrWy{}, arrDy{};  // 20261119 ZJH 横、纵权重和对 t 的导数
        weights(dPx - nIx, arrWx, arrDx);
        weights(dPy - nIy, arrWy, arrDy);
        dValue = 0;
        dGx = 0;
        dGy = 0;
        for (int j = 0; j < 4; ++j) {
            double dRow = 0;   // 20261119 ZJH 这一行按横权重加起来
            double dRowD = 0;  // 20261119 ZJH 这一行按横导数加起来
            const float* pRow = &vecData[static_cast<size_t>(nIy - 1 + j) * nW + (nIx - 1)];
            for (int i = 0; i < 4; ++i) {
                dRow += arrWx[i] * pRow[i];
                dRowD += arrDx[i] * pRow[i];
            }
            dValue += arrWy[j] * dRow;
            dGx += arrWy[j] * dRowD;
            dGy += arrDy[j] * dRow;
        }
        return true;
    }

    // 20261119 ZJH Keys 三次卷积核：t ∈ [0, 1)，四个抽头 −1、0、1、2 的权重和对 t 的导数
    static void weights(double dT, std::array<double, 4>& arrW, std::array<double, 4>& arrD) {
        constexpr double s_dA = -0.5;
        const double arrDist[4] = {1 + dT, dT, 1 - dT, 2 - dT};  // 20261119 ZJH 到四个抽头的距离
        const double arrSign[4] = {1, 1, -1, -1};                // 20261119 ZJH 距离对 t 的导数
        for (int k = 0; k < 4; ++k) {
            const double d = arrDist[k];
            // 20261119 ZJH 近的两个和远的两个用不同的分段
            if (d <= 1) {
                arrW[k] = (s_dA + 2) * d * d * d - (s_dA + 3) * d * d + 1;
                arrD[k] = arrSign[k] * (3 * (s_dA + 2) * d * d - 2 * (s_dA + 3) * d);
            } else {
                arrW[k] = s_dA * d * d * d - 5 * s_dA * d * d + 8 * s_dA * d - 4 * s_dA;
                arrD[k] = arrSign[k] * (3 * s_dA * d * d - 10 * s_dA * d + 8 * s_dA);
            }
        }
    }
};

// 20261120 ZJH 把 [0, nCount) 分成几段多线程跑（大框的平滑一整块几百万像素，单线程要几百毫秒）
void parallelRows(int nCount, const std::function<void(int, int)>& fnRange) {
    const int nThreads = std::clamp(static_cast<int>(std::thread::hardware_concurrency()), 1, 16);
    // 20261120 ZJH 小块不值得开线程
    if (nThreads == 1 || nCount < 256) {
        fnRange(0, nCount);
        return;
    }
    std::vector<std::thread> vecThreads;
    const int nChunk = (nCount + nThreads - 1) / nThreads;
    for (int nBegin = 0; nBegin < nCount; nBegin += nChunk) {
        vecThreads.emplace_back(fnRange, nBegin, std::min(nCount, nBegin + nChunk));
    }
    for (std::thread& thread : vecThreads) {
        thread.join();
    }
}

// 20261119 ZJH 从图上取一块并做高斯平滑（可分离卷积，边界按最近像素延伸）
// 20261120 ZJH 提速：灰度图上离图边够远的像素直接按行指针读、浮点累加，按行分段多线程；边上和彩色图照旧逐点取
// （夹边、彩色转亮度），结果和以前一样（大框 800 万像素 300 ms → 几十 ms）
Patch smoothPatch(const Image& img, int nX0, int nY0, int nW, int nH, double dSigma) {
    Patch patch{nX0, nY0, nW, nH, std::vector<float>(static_cast<size_t>(nW) * nH)};
    const int nR = std::max(1, static_cast<int>(std::ceil(3 * dSigma)));  // 20261119 ZJH 核半径
    std::vector<float> vecK(2 * nR + 1);
    double dSum = 0;
    for (int k = -nR; k <= nR; ++k) {
        vecK[k + nR] = static_cast<float>(std::exp(-0.5 * k * k / (dSigma * dSigma)));
        dSum += vecK[k + nR];
    }
    for (float& f : vecK) {
        f = static_cast<float>(f / dSum);
    }
    const bool bMono = img.format() == PixelFormat::Mono8;
    // 20261119 ZJH 先横向：多取上下 nR 行，给纵向用
    const int nRows = nH + 2 * nR;
    std::vector<float> vecH(static_cast<size_t>(nRows) * nW);
    parallelRows(nRows, [&](int nBegin, int nEnd) {
        for (int r = nBegin; r < nEnd; ++r) {
            const int nY = nY0 - nR + r;
            float* pOut = vecH.data() + static_cast<size_t>(r) * nW;
            const bool bRowInside = nY >= 0 && nY < img.height();
            const uchar* pRow = bRowInside ? img.constScanLine(nY) : nullptr;
            for (int c = 0; c < nW; ++c) {
                const int nX = nX0 + c;
                float fAcc = 0;
                // 20261120 ZJH 灰度图、这一行和左右 nR 个像素都在图里：直接读
                if (bMono && bRowInside && nX - nR >= 0 && nX + nR < img.width()) {
                    const uchar* p = pRow + nX - nR;
                    for (int k = 0; k <= 2 * nR; ++k) {
                        fAcc += vecK[k] * p[k];
                    }
                } else {
                    for (int k = -nR; k <= nR; ++k) {
                        fAcc += vecK[k + nR] * static_cast<float>(grayAt(img, nX + k, nY));
                    }
                }
                pOut[c] = fAcc;
            }
        }
    });
    // 20261119 ZJH 再纵向
    parallelRows(nH, [&](int nBegin, int nEnd) {
        for (int r = nBegin; r < nEnd; ++r) {
            float* pOut = patch.vecData.data() + static_cast<size_t>(r) * nW;
            for (int c = 0; c < nW; ++c) {
                float fAcc = 0;
                for (int k = 0; k <= 2 * nR; ++k) {
                    fAcc += vecK[k] * vecH[static_cast<size_t>(r + k) * nW + c];
                }
                pOut[c] = fAcc;
            }
        }
    });
    return patch;
}

// 20261119 ZJH 解 5×5 对称线性方程组（列主元高斯消元）；奇异返回 false
bool solve5(std::array<std::array<double, 6>, 5> arrM, std::array<double, 5>& arrX) {
    for (int c = 0; c < 5; ++c) {
        int nPivot = c;
        for (int r = c + 1; r < 5; ++r) {
            if (std::abs(arrM[r][c]) > std::abs(arrM[nPivot][c])) {
                nPivot = r;
            }
        }
        // 20261119 ZJH 主元太小：方程退化（比如边全是一个方向）
        if (std::abs(arrM[nPivot][c]) < 1e-12) {
            return false;
        }
        std::swap(arrM[c], arrM[nPivot]);
        for (int r = c + 1; r < 5; ++r) {
            const double dF = arrM[r][c] / arrM[c][c];
            for (int k = c; k < 6; ++k) {
                arrM[r][k] -= dF * arrM[c][k];
            }
        }
    }
    for (int r = 4; r >= 0; --r) {
        double dAcc = arrM[r][5];
        for (int k = r + 1; k < 5; ++k) {
            dAcc -= arrM[r][k] * arrX[k];
        }
        arrX[r] = dAcc / arrM[r][r];
    }
    return true;
}

}  // namespace

// 20261119 ZJH 存成字节：标记、σ、边缘带点数、整框点数，再各三列浮点
QByteArray GrayTemplate::serialize() const {
    QByteArray ba;
    QDataStream out(&ba, QIODevice::WriteOnly);
    out.setByteOrder(QDataStream::LittleEndian);
    out.setFloatingPointPrecision(QDataStream::SinglePrecision);
    out << s_nMagic << static_cast<float>(dSigma) << static_cast<quint32>(vecU.size())
        << static_cast<quint32>(vecBoxU.size());
    for (size_t i = 0; i < vecU.size(); ++i) {
        out << vecU[i] << vecV[i] << vecT[i];
    }
    for (size_t i = 0; i < vecBoxU.size(); ++i) {
        out << vecBoxU[i] << vecBoxV[i] << vecBoxT[i];
    }
    return ba;
}

// 20261119 ZJH 从字节读回；标记不对、长度不够都算坏
bool GrayTemplate::deserialize(const QByteArray& ba, GrayTemplate& tplOut) {
    QDataStream in(ba);
    in.setByteOrder(QDataStream::LittleEndian);
    in.setFloatingPointPrecision(QDataStream::SinglePrecision);
    quint32 nMagic = 0, nCount = 0, nBox = 0;
    float fSigma = 0;
    in >> nMagic >> fSigma >> nCount >> nBox;
    // 20261119 ZJH 不是这一版的灰度模板，或点数和长度对不上（旧版要重新训练才有）
    if (in.status() != QDataStream::Ok || nMagic != s_nMagic || !(fSigma > 0) ||
        (static_cast<qint64>(nCount) + nBox) * 12 + 16 != ba.size()) {
        return false;
    }
    GrayTemplate tpl;
    tpl.dSigma = fSigma;
    tpl.vecU.resize(nCount);
    tpl.vecV.resize(nCount);
    tpl.vecT.resize(nCount);
    for (quint32 i = 0; i < nCount; ++i) {
        in >> tpl.vecU[i] >> tpl.vecV[i] >> tpl.vecT[i];
    }
    tpl.vecBoxU.resize(nBox);
    tpl.vecBoxV.resize(nBox);
    tpl.vecBoxT.resize(nBox);
    for (quint32 i = 0; i < nBox; ++i) {
        in >> tpl.vecBoxU[i] >> tpl.vecBoxV[i] >> tpl.vecBoxT[i];
    }
    if (in.status() != QDataStream::Ok) {
        return false;
    }
    tplOut = std::move(tpl);
    return true;
}

// 20261119 ZJH 建灰度模板：训练框里梯度够大的像素（边缘带）
bool buildGrayTemplate(const Image& img, double dBoxX, double dBoxY, double dBoxW, double dBoxH,
                       const QPointF& ptOrigin, double dSigma, int nMaxSamples, GrayTemplate& tplOut, QString& strErr,
                       const std::function<bool(int, int)>& fnMasked, const std::function<bool(int, int)>& fnEdgeKeep) {
    // 20261119 ZJH 框里像素中心的整数范围
    const int nXs = std::max(0, static_cast<int>(std::ceil(dBoxX - dBoxW / 2)));
    const int nXe = std::min(img.width() - 1, static_cast<int>(std::floor(dBoxX + dBoxW / 2)));
    const int nYs = std::max(0, static_cast<int>(std::ceil(dBoxY - dBoxH / 2)));
    const int nYe = std::min(img.height() - 1, static_cast<int>(std::floor(dBoxY + dBoxH / 2)));
    // 20261119 ZJH 框太小
    if (nXe - nXs < 4 || nYe - nYs < 4) {
        strErr = QStringLiteral("训练框太小，建不了灰度模板");
        return false;
    }
    // 20261119 ZJH 多取一圈算梯度
    const Patch patch = smoothPatch(img, nXs - 1, nYs - 1, nXe - nXs + 3, nYe - nYs + 3, dSigma);
    struct Cand {
        int nX, nY;
        double dMag;
    };
    std::vector<Cand> vecCand;  // 20261119 ZJH 框里每个像素和它的梯度大小
    vecCand.reserve(static_cast<size_t>(nXe - nXs + 1) * (nYe - nYs + 1));
    for (int y = nYs; y <= nYe; ++y) {
        for (int x = nXs; x <= nXe; ++x) {
            // 20261120 ZJH 画笔涂掉的地方不进模板
            if ((fnMasked && fnMasked(x, y)) || (fnEdgeKeep && !fnEdgeKeep(x, y))) {
                continue;
            }
            const int nPx = x - patch.nX0;
            const int nPy = y - patch.nY0;
            const double dGx = 0.5 * (patch.at(nPx + 1, nPy) - patch.at(nPx - 1, nPy));
            const double dGy = 0.5 * (patch.at(nPx, nPy + 1) - patch.at(nPx, nPy - 1));
            vecCand.push_back({x, y, std::hypot(dGx, dGy)});
        }
    }
    // 20261120 ZJH 整个框都被涂掉了
    if (vecCand.empty()) {
        strErr = QStringLiteral("训练框整个被掩模涂掉了");
        return false;
    }
    // 20261119 ZJH 门限 = 第 99 百分位梯度的 15%（边缘带，排除平坦处）
    std::vector<double> vecMag;
    vecMag.reserve(vecCand.size());
    for (const Cand& cand : vecCand) {
        vecMag.push_back(cand.dMag);
    }
    const size_t nP99 = std::min(vecMag.size() - 1, static_cast<size_t>(0.99 * vecMag.size()));
    std::nth_element(vecMag.begin(), vecMag.begin() + static_cast<std::ptrdiff_t>(nP99), vecMag.end());
    const double dP99 = vecMag[nP99];
    // 20261119 ZJH 框里几乎没有灰度变化
    if (dP99 < 2.0) {
        strErr = QStringLiteral("训练框里没有清楚的边，建不了灰度模板");
        return false;
    }
    const double dThr = 0.15 * dP99;
    std::vector<Cand> vecPicked;
    for (const Cand& cand : vecCand) {
        if (cand.dMag >= dThr) {
            vecPicked.push_back(cand);
        }
    }
    // 20261119 ZJH 点太少：精修不可靠
    if (vecPicked.size() < 20) {
        strErr = QStringLiteral("训练框里的边太少，建不了灰度模板");
        return false;
    }
    // 20261119 ZJH 太多就等间隔抽（保持空间上均匀）
    const size_t nStep = std::max<size_t>(1, (vecPicked.size() + nMaxSamples - 1) / std::max(1, nMaxSamples));
    GrayTemplate tpl;
    tpl.dSigma = dSigma;
    for (size_t i = 0; i < vecPicked.size(); i += nStep) {
        const Cand& cand = vecPicked[i];
        tpl.vecU.push_back(static_cast<float>(cand.nX - ptOrigin.x()));
        tpl.vecV.push_back(static_cast<float>(cand.nY - ptOrigin.y()));
        tpl.vecT.push_back(patch.at(cand.nX - patch.nX0, cand.nY - patch.nY0));
    }
    // 20261119 ZJH 整框网格：等间距取，点数不超过上限（原始灰度，候选认人用）
    const int nBoxPixels = (nXe - nXs + 1) * (nYe - nYs + 1);
    const int nGrid =
        std::max(1, static_cast<int>(std::ceil(std::sqrt(static_cast<double>(nBoxPixels) / s_nMaxBoxSamples))));
    for (int y = nYs; y <= nYe; y += nGrid) {
        for (int x = nXs; x <= nXe; x += nGrid) {
            // 20261120 ZJH 涂掉的地方不比
            if (fnMasked && fnMasked(x, y)) {
                continue;
            }
            tpl.vecBoxU.push_back(static_cast<float>(x - ptOrigin.x()));
            tpl.vecBoxV.push_back(static_cast<float>(y - ptOrigin.y()));
            tpl.vecBoxT.push_back(static_cast<float>(grayAt(img, x, y)));
        }
    }
    tplOut = std::move(tpl);
    return true;
}

// 20261120 ZJH 圆盘灰度模板
bool buildDiscTemplate(const Image& img, const QPointF& ptCenter, double dRadius, GrayTemplate& tplOut,
                       const std::function<bool(int, int)>& fnMasked) {
    if (img.isNull() || !(dRadius > 2)) {
        return false;
    }
    // 20261120 ZJH 网格步长：圆里的点数不超过上限
    const double dArea = std::numbers::pi * dRadius * dRadius;
    const int nGrid = std::max(1, static_cast<int>(std::ceil(std::sqrt(dArea / s_nMaxBoxSamples))));
    const int nXs = std::max(0, static_cast<int>(std::ceil(ptCenter.x() - dRadius)));
    const int nXe = std::min(img.width() - 1, static_cast<int>(std::floor(ptCenter.x() + dRadius)));
    const int nYs = std::max(0, static_cast<int>(std::ceil(ptCenter.y() - dRadius)));
    const int nYe = std::min(img.height() - 1, static_cast<int>(std::floor(ptCenter.y() + dRadius)));
    GrayTemplate tpl;
    double dMin = 255, dMax = 0;  // 20261120 ZJH 取到的灰度范围（一片平的分不出什么）
    for (int y = nYs; y <= nYe; y += nGrid) {
        for (int x = nXs; x <= nXe; x += nGrid) {
            // 20261120 ZJH 圆外、涂掉的不取
            if (std::hypot(x - ptCenter.x(), y - ptCenter.y()) > dRadius || (fnMasked && fnMasked(x, y))) {
                continue;
            }
            const double dGray = grayAt(img, x, y);
            dMin = std::min(dMin, dGray);
            dMax = std::max(dMax, dGray);
            tpl.vecBoxU.push_back(static_cast<float>(x - ptCenter.x()));
            tpl.vecBoxV.push_back(static_cast<float>(y - ptCenter.y()));
            tpl.vecBoxT.push_back(static_cast<float>(dGray));
        }
    }
    // 20261120 ZJH 点太少（大半在图外）或一片平
    if (tpl.vecBoxU.size() < 50 || dMax - dMin < 10) {
        return false;
    }
    tplOut = std::move(tpl);
    return true;
}

// 20261119 ZJH 整框灰度相关系数
double boxCorrelation(const Image& img, const GrayTemplate& tpl, const Pose2D& pose, double dScaleX, double dScaleY) {
    const size_t nN = tpl.vecBoxU.size();
    if (nN < 4 || img.isNull()) {
        return -1;
    }
    double dSi = 0, dSt = 0, dSii = 0, dStt = 0, dSit = 0;
    size_t nValid = 0;
    for (size_t i = 0; i < nN; ++i) {
        const QPointF pt = poseToImage(pose, QPointF(tpl.vecBoxU[i] * dScaleX, tpl.vecBoxV[i] * dScaleY));
        const int nX = static_cast<int>(std::floor(pt.x()));
        const int nY = static_cast<int>(std::floor(pt.y()));
        // 20261119 ZJH 双线性要四个邻点都在图里
        if (nX < 0 || nY < 0 || nX + 1 >= img.width() || nY + 1 >= img.height()) {
            continue;
        }
        const double dFx = pt.x() - nX;
        const double dFy = pt.y() - nY;
        const double dI = (1 - dFy) * ((1 - dFx) * grayAt(img, nX, nY) + dFx * grayAt(img, nX + 1, nY)) +
                          dFy * ((1 - dFx) * grayAt(img, nX, nY + 1) + dFx * grayAt(img, nX + 1, nY + 1));
        const double dT = tpl.vecBoxT[i];
        dSi += dI;
        dSt += dT;
        dSii += dI * dI;
        dStt += dT * dT;
        dSit += dI * dT;
        ++nValid;
    }
    // 20261119 ZJH 一大半在图外：不算
    if (nValid < nN / 2) {
        return -1;
    }
    const double dDen = std::sqrt(std::max(0.0, dSii - dSi * dSi / nValid) * std::max(0.0, dStt - dSt * dSt / nValid));
    return dDen > 0 ? (dSit - dSi * dSt / nValid) / dDen : 0;
}

// 20261119 ZJH 精修
RefineResult refineGrayPose(const Image& img, const GrayTemplate& tpl, const Pose2D& poseInit, double dMaxShiftPx,
                            double dMaxAngleDeg) {
    RefineResult result;
    result.pose = poseInit;
    const size_t nN = tpl.vecU.size();
    // 20261119 ZJH 没有模板
    if (nN < 20 || img.isNull()) {
        result.strWhy = QStringLiteral("没有灰度模板");
        return result;
    }
    // 20261119 ZJH 起点下各采样点的位置，定出要平滑的那一块（留出能挪的余量和插值邻域）
    double dMinX = 1e18, dMinY = 1e18, dMaxX = -1e18, dMaxY = -1e18;
    for (size_t i = 0; i < nN; ++i) {
        const QPointF pt = poseToImage(poseInit, QPointF(tpl.vecU[i], tpl.vecV[i]));
        dMinX = std::min(dMinX, pt.x());
        dMinY = std::min(dMinY, pt.y());
        dMaxX = std::max(dMaxX, pt.x());
        dMaxY = std::max(dMaxY, pt.y());
    }
    const double dMargin = dMaxShiftPx + 4;  // 20261119 ZJH 余量：能挪的距离 + 插值邻域
    const int nX0 = std::max(0, static_cast<int>(std::floor(dMinX - dMargin)));
    const int nY0 = std::max(0, static_cast<int>(std::floor(dMinY - dMargin)));
    const int nX1 = std::min(img.width() - 1, static_cast<int>(std::ceil(dMaxX + dMargin)));
    const int nY1 = std::min(img.height() - 1, static_cast<int>(std::ceil(dMaxY + dMargin)));
    // 20261119 ZJH 整个模板都在图外
    if (nX1 - nX0 < 8 || nY1 - nY0 < 8) {
        result.strWhy = QStringLiteral("模板跑到图外面了");
        return result;
    }
    const Patch patch = smoothPatch(img, nX0, nY0, nX1 - nX0 + 1, nY1 - nY0 + 1, tpl.dSigma);
    double dX = poseInit.dX, dY = poseInit.dY, dA = poseInit.dAngleDeg;  // 20261119 ZJH 位姿
    double dGain = 1, dOffset = 0;                                       // 20261119 ZJH 亮度增益、偏移
    // 20261119 ZJH 亮度初值：起点处图上灰度对模板灰度做线性回归
    {
        double dSi = 0, dSt = 0, dSii = 0, dSit = 0;
        int nValid = 0;
        for (size_t i = 0; i < nN; ++i) {
            const QPointF pt = poseToImage(poseInit, QPointF(tpl.vecU[i], tpl.vecV[i]));
            double dI = 0, dGx = 0, dGy = 0;
            if (!patch.sample(pt.x(), pt.y(), dI, dGx, dGy)) {
                continue;
            }
            dSi += dI;
            dSt += tpl.vecT[i];
            dSii += dI * dI;
            dSit += dI * tpl.vecT[i];
            ++nValid;
        }
        const double dVar = nValid > 0 ? dSii - dSi * dSi / nValid : 0;
        // 20261119 ZJH 模板灰度 ≈ a·图灰度 + b
        if (nValid > 0 && dVar > 1e-6) {
            dGain = (dSit - dSi * dSt / nValid) / dVar;
            dOffset = (dSt - dGain * dSi) / nValid;
        }
    }
    std::vector<double> vecRes(nN);  // 20261119 ZJH 每个点的残差（求稳健尺度用）
    std::vector<double> vecAbs;
    vecAbs.reserve(nN);
    bool bConverged = false;
    // 20261119 ZJH 高斯牛顿迭代
    for (int nIter = 0; nIter < 30; ++nIter) {
        result.nIterations = nIter + 1;
        const double dRad = dA * s_dDegToRad;
        const double dCos = std::cos(dRad);
        const double dSin = std::sin(dRad);
        // 20261119 ZJH 先算一遍残差，定稳健尺度
        struct Row {
            double dI, dGx, dGy, dDxDa, dDyDa;
            bool bValid;
        };
        std::vector<Row> vecRows(nN);
        vecAbs.clear();
        for (size_t i = 0; i < nN; ++i) {
            const double dU = tpl.vecU[i];
            const double dV = tpl.vecV[i];
            const double dPx = dX + dU * dCos + dV * dSin;  // 20261119 ZJH 与 poseToImage 同式
            const double dPy = dY - dU * dSin + dV * dCos;
            Row& row = vecRows[i];
            row.bValid = patch.sample(dPx, dPy, row.dI, row.dGx, row.dGy);
            if (!row.bValid) {
                continue;
            }
            row.dDxDa = (-dU * dSin + dV * dCos) * s_dDegToRad;  // 20261119 ZJH 点位置对角度（度）的导数
            row.dDyDa = (-dU * dCos - dV * dSin) * s_dDegToRad;
            vecRes[i] = dGain * row.dI + dOffset - tpl.vecT[i];
            vecAbs.push_back(std::abs(vecRes[i]));
        }
        // 20261119 ZJH 一大半点跑出图：不可信
        if (vecAbs.size() < nN * 7 / 10) {
            result.strWhy = QStringLiteral("模板一大半跑到图外面了");
            return result;
        }
        const size_t nMid = vecAbs.size() / 2;
        std::nth_element(vecAbs.begin(), vecAbs.begin() + static_cast<std::ptrdiff_t>(nMid), vecAbs.end());
        const double dScale = std::max(0.5, 1.4826 * vecAbs[nMid]);  // 20261119 ZJH 稳健尺度（中位数绝对残差）
        const double dHuber = 1.5 * dScale;                          // 20261119 ZJH Huber 拐点
        // 20261119 ZJH 正规方程 JᵀWJ·Δ = −JᵀW·r，未知量 X、Y、θ、a、b
        std::array<std::array<double, 6>, 5> arrM{};
        for (size_t i = 0; i < nN; ++i) {
            const Row& row = vecRows[i];
            if (!row.bValid) {
                continue;
            }
            const double dR = vecRes[i];
            const double dW = std::abs(dR) <= dHuber ? 1.0 : dHuber / std::abs(dR);  // 20261119 ZJH Huber 权重
            const double arrJ[5] = {dGain * row.dGx, dGain * row.dGy,
                                    dGain * (row.dGx * row.dDxDa + row.dGy * row.dDyDa), row.dI, 1.0};
            for (int r = 0; r < 5; ++r) {
                for (int c = r; c < 5; ++c) {
                    arrM[r][c] += dW * arrJ[r] * arrJ[c];
                }
                arrM[r][5] -= dW * arrJ[r] * dR;
            }
        }
        for (int r = 0; r < 5; ++r) {
            for (int c = 0; c < r; ++c) {
                arrM[r][c] = arrM[c][r];  // 20261119 ZJH 补下三角
            }
        }
        std::array<double, 5> arrDelta{};
        // 20261119 ZJH 方程退化
        if (!solve5(arrM, arrDelta)) {
            result.strWhy = QStringLiteral("方程退化");
            return result;
        }
        dX += arrDelta[0];
        dY += arrDelta[1];
        dA += arrDelta[2];
        dGain += arrDelta[3];
        dOffset += arrDelta[4];
        // 20261119 ZJH 发散判据：挪太远、转太多、增益离谱
        if (std::hypot(dX - poseInit.dX, dY - poseInit.dY) > dMaxShiftPx ||
            std::abs(dA - poseInit.dAngleDeg) > dMaxAngleDeg || dGain < 0.2 || dGain > 5) {
            result.strWhy = QStringLiteral("发散");
            return result;
        }
        // 20261119 ZJH 收敛
        if (std::abs(arrDelta[0]) < 1e-4 && std::abs(arrDelta[1]) < 1e-4 && std::abs(arrDelta[2]) < 1e-4) {
            bConverged = true;
            break;
        }
    }
    // 20261119 ZJH 迭代到头还在动：不用
    if (!bConverged) {
        result.strWhy = QStringLiteral("没收敛");
        return result;
    }
    // 20261119 ZJH 相关系数：模板灰度和最终位置上的图灰度
    {
        const Pose2D poseNow{dX, dY, dA};
        double dSi = 0, dSt = 0, dSii = 0, dStt = 0, dSit = 0;
        int nValid = 0;
        for (size_t i = 0; i < nN; ++i) {
            const QPointF pt = poseToImage(poseNow, QPointF(tpl.vecU[i], tpl.vecV[i]));
            double dI = 0, dGx = 0, dGy = 0;
            if (!patch.sample(pt.x(), pt.y(), dI, dGx, dGy)) {
                continue;
            }
            const double dT = tpl.vecT[i];
            dSi += dI;
            dSt += dT;
            dSii += dI * dI;
            dStt += dT * dT;
            dSit += dI * dT;
            ++nValid;
        }
        const double dDen =
            std::sqrt(std::max(0.0, dSii - dSi * dSi / nValid) * std::max(0.0, dStt - dSt * dSt / nValid));
        result.dCorr = dDen > 0 ? (dSit - dSi * dSt / nValid) / dDen : 0;
    }
    result.bOk = true;
    result.pose = Pose2D{dX, dY, dA};
    return result;
}

}  // namespace gw
