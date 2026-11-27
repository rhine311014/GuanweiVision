// 20261119 ZJH 轮廓匹配实现
// 第二轮优化（借鉴 Quartz 形状匹配的思路，代码自写）：
// ① 训练后看顶层点数和在训练图上找一次的耗时，太慢就多建一层金字塔、试着抬高最低对比度，复核同一处找回、分数不掉才采用
// ② 灰度精修（GrayRefine）：在 HALCON 的结果上按边缘带灰度细调位置和角度，发散就保留 HALCON 的结果
// ③ 分数相近的几个候选按整个训练框的灰度相关系数再比一次（细长标记和别处的直边轮廓几乎一样，框里其余内容才分得开）
// ④ 训练时测旋转对称（工字、短横这类转 180° 一样的标记），输出角度规整到同一个周期
// ⑦（20261120）对称的标记按框外一圈的灰度分头尾：表盘上的横条、工字随表整圈转，只看框里角度会差 180°
// ⑤ 训练时测图里最像它的干扰物分数，最低分数不比它高时提醒；搜索范围出图时裁到图内，完全不相交才报错
// ⑥ 找到后整框灰度和训练图不像（低于最低灰度相似度）报没找到，防止认到形状相近的别处还报 OK
// 第三轮（20261120，补齐参数）：画笔掩模、匹配方式（形状 / 灰度）、极性、缩放、层数、对比度、贪婪度、亚像素、角度中心；
// 训练用到的参数记成“训练指纹”，改了就明确报“要重新训练”，不拿过期的模板接着找
// 形变匹配（20261120）：找的时候允许轮廓局部弯 N 像素（HALCON 亚像素参数里的 max_deformation），不用重新训练
#include "ShapeTool.h"

#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QSet>
#include <cmath>
#include <deque>
#include <functional>
#include <mutex>
#include <numbers>

#include "GrayRefine.h"
#include "HalconGuard.h"
#include "HalconSupport.h"
#include "TimingPriority.h"
#include "gw/core/Log.h"

namespace gw {

using namespace HalconCpp;

namespace {

const QString s_strShapeExt = QStringLiteral("shm");  // 20261119 ZJH 形状模板文件扩展名
const QString s_strNccExt = QStringLiteral("ncm");    // 20261120 ZJH 灰度（NCC）模板文件扩展名
const QString s_strGrayExt = QStringLiteral("grf");   // 20261119 ZJH 灰度精修模板文件扩展名
// 20261120 ZJH 对称标记分头尾用的框外一圈灰度（圆盘网格）
const QString s_strHeadExt = QStringLiteral("hdg");
// 20261120 ZJH 自动优化挑出的快模板（形状），先用它找；缩小找的粗模板也存在这里（缩小倍数记在参数 fastZoom）
const QString s_strFastExt = QStringLiteral("shf");
// 20261120 ZJH 自动量大小用的带缩放模板（按件外形建的，0.5~2 倍），训练时顺带建好存成另一个文件
const QString s_strScaleExt = QStringLiteral("shz");
constexpr double s_dProbeScaleMin = 0.5, s_dProbeScaleMax = 2.0;
constexpr double s_dProbeImageScaleMin = 0.65;  // 20261121 ZJH 拿原图的边建的小框模板量大小：0.65 ~ 1.54 倍
constexpr double s_dProbeFindScore = 0.35;      // 20261121 ZJH 能量大小时交给 HALCON 的最低分数
constexpr double s_dProbeAcceptScore = 0.7;     // 20261121 ZJH 按原大小没过门槛的件，量完大小至少要到这个分数
// 20261120 ZJH 模板轮廓（训练图坐标的折线），右栏模板特征图用
const QString s_strContourExt = QStringLiteral("tcf");
const QString s_strShape = QStringLiteral("shape");  // 20261120 ZJH 匹配方式：形状
const QString s_strNcc = QStringLiteral("ncc");      // 20261120 ZJH 匹配方式：灰度
constexpr double s_dDegToRad = std::numbers::pi / 180.0;
constexpr double s_dSlowFindMs = 120;  // 20261119 ZJH 训练图上找一次超过这个毫秒数就试着提速
// 20261121 ZJH 训练图上找一次超过这个毫秒数，就从最多的层数往下挑（用户 2026-11-21 定：每张图找一次不超过 100 ms，
// 模板自己找一次要留出收尾、画图的余量）
// 20261121 ZJH 40 → 20：门槛卡在 40 时，训练图上找一次正好四十来毫秒的工具（表圈双刻线手画框、角度 ±150°：43 ms）
// 这次训练量出 43 走挑层数（6 层、每张 27 ms），下次量出 39 不挑（4 层，原模板 75 ms，没找到的那两张快模板、
// 原模板各找一遍 103 ms）。用时总会抖，门槛放在哪儿都有工具卡在上面；放在 20，卡在上面的两种走法都远不到上限
constexpr double s_dFastFindMs = 20;
// 20261121 ZJH 拿原图的边建的模板：训练框面积不超过这么多（像素²）才建量大小用的带缩放模板（约 245×245）
constexpr double s_dProbeMaxArea = 60000;
// 20261122 ZJH 训练框里的图缩小一半后估的噪声 ÷ 原尺寸估的噪声，不到这么多才算随机噪声（十字 0.69），
// 到了算纹理（网纹 1.08~1.66、字符 2.11），不按噪声平滑
constexpr double s_dNoiseScaleRatio = 0.9;
constexpr double s_dProbeFullMs = 200;  // 20261121 ZJH 按原大小没找到时，带缩放整图再找一遍最多给多少毫秒
constexpr double s_dRunLimitMs = 100;
constexpr double s_dFullPassMinMs =
    200;  // 20261121 ZJH 一次找最多花的时间（训练时找一次的 3 倍）至少这么多毫秒      // 20261121 ZJH 每张图找一次的上限（用户 2026-11-21 定），训练完超了要提示
constexpr int s_nMaxTopPoints = 2000;      // 20261119 ZJH 顶层模板点数超过这个、层数又少时多建几层
constexpr double s_dGraySigma = 1.0;       // 20261119 ZJH 灰度精修的平滑 σ
constexpr int s_nMaxGraySamples = 12000;   // 20261119 ZJH 灰度模板最多取多少个点
constexpr double s_dAutoMargin = 0.1;      // 20261120 ZJH 自动门槛比训练图里像它的东西高多少
constexpr double s_dMinDrawLength = 20;    // 20261120 ZJH 结果图上只画长度不少于这么多像素的轮廓
constexpr double s_dShapeEdgeSigma = 3.0;  // 20261120 ZJH 碎边多时提件外形边用的 canny σ：网纹、噪点抹平，件边留下
constexpr double s_dTieScore = 0.1;        // 20261119 ZJH 分数离最好的不到这么多的候选要再比一次
constexpr double s_dRecheckHalfDeg = 10;   // 20261123 ZJH 分数偏低少两层再找时，只在候选角度两边各这么多度以内找
constexpr double s_dHeadTrainGap = 0.3;  // 20261120 ZJH 训练图上框外一圈转一个周期后，相关系数至少掉这么多才拿来分头尾
constexpr double s_dHeadRunGap = 0.15;   // 20261120 ZJH 运行时最像的头尾比第二像的至少高这么多，否则报分不出
constexpr int s_nTrainShowMs = 10000;    // 20261120 ZJH 训练完在训练图上找一次给多少毫秒
constexpr double s_dTuneSkipMs = 40;     // 20261120 ZJH 训练图上整图找一次不到这么多毫秒就不用优化
// 20261121 ZJH 快模板至少要快到原来的这么多倍才采用。原来是 0.7（快三成）：1mark 精简过点的快模板每张 35~49 ms、
// 原模板 74~100 ms，可训练图上量出来有时只快两成多，这次选上、下次选不上，每张用时在 60 和 110 ms 之间跳。
// 快模板对不对由验证样本把关，快多少只要不是测量误差就行
constexpr double s_dTuneGain = 0.85;
constexpr qint64 s_nTuneBudgetMs = 5000;   // 20261120 ZJH 自动优化最多花多久（毫秒）；20261121 ZJH 20 秒改 5 秒
constexpr double s_dZoomMinSide = 600;     // 20261120 ZJH 训练框长边到这么多像素才试“缩小找”
constexpr double s_dZoomTargetSide = 300;  // 20261120 ZJH 缩小找时缩到长边约这么多像素
constexpr double s_dSymScoreRatio = 0.96;  // 20261120 ZJH 转过一个周期后分数不低于自己的这么多才算对称
// 20261127 ZJH 测对称时金字塔顶层至少要有这么多个模板点：横条 120 × 24 的模板，顶层 36 个点（4 层）、18 个点（5 层）
// 测得出转半圈一个样，9 个点（6 层）就测不出了；取 30 留一点余量
constexpr Hlong s_nSymTopPoints = 30;
constexpr double s_dHeadMinRadius = 40;  // 20261120 ZJH 框外一圈的半径（取框的长边）至少这么大

// 20261120 ZJH 训练用到的参数：改了任何一个，模板就过期，要重新训练（键、界面名）
const QList<std::pair<QString, QString>>& trainKeys() {
    static const QList<std::pair<QString, QString>> s_listKeys{
        {QStringLiteral("box"), QStringLiteral("训练框")},  // 20261120 ZJH 框挪了，模板（和掩模）就和框对不上了
        {QStringLiteral("method"), QStringLiteral("靠什么认")},
        {QStringLiteral("polarity"), QStringLiteral("黑白会反吗")},
        {QStringLiteral("scaleMode"), QStringLiteral("大小会变吗（缩放）")},
        {QStringLiteral("edgeFilter"), QStringLiteral("碎边")},
        {QStringLiteral("modelFrom"), QStringLiteral("模板取自")},
        {QStringLiteral("denoise"), QStringLiteral("去噪")},
        {QStringLiteral("autoTune"), QStringLiteral("自动调参")},
        {QStringLiteral("scalePct"), QStringLiteral("缩放范围")},
        {QStringLiteral("scaleRowPct"), QStringLiteral("纵向缩放范围")},
        {QStringLiteral("scaleColPct"), QStringLiteral("横向缩放范围")},
        {QStringLiteral("numLevels"), QStringLiteral("金字塔层数")},
        {QStringLiteral("contrastHigh"), QStringLiteral("对比度")},
        {QStringLiteral("contrastLow"), QStringLiteral("对比度下限")},
        {QStringLiteral("angleRange"), QStringLiteral("角度范围")},
        {QStringLiteral("angleCenter"), QStringLiteral("角度中心")},
        {QStringLiteral("mask"), QStringLiteral("画笔掩模")},
    };
    return s_listKeys;
}

// 20261119 ZJH 读矩形参数 {x, y, w, h}（中心 + 宽高，图像坐标）
struct RectParam {
    double dX = 0, dY = 0, dW = 0, dH = 0;
    double dAngleDeg = 0;  // 20261120 ZJH 训练区域可以转（逆时针为正）；搜索范围不转

    // 20261120 ZJH 方向上的单位向量（y 向下时逆时针为正）和它的法向
    QPointF dirU() const { return {std::cos(dAngleDeg * s_dDegToRad), -std::sin(dAngleDeg * s_dDegToRad)}; }
    QPointF dirV() const { return {std::sin(dAngleDeg * s_dDegToRad), std::cos(dAngleDeg * s_dDegToRad)}; }
    // 20261120 ZJH 四个角（左上、右上、右下、左下，按框自己的方向）
    QList<QPointF> corners() const {
        const QPointF ptC(dX, dY), ptU = dirU() * (dW / 2), ptV = dirV() * (dH / 2);
        return {ptC - ptU - ptV, ptC + ptU - ptV, ptC + ptU + ptV, ptC - ptU + ptV};
    }
    // 20261120 ZJH 点在不在框里
    bool contains(double dPx, double dPy) const {
        const QPointF ptRel(dPx - dX, dPy - dY);
        return std::abs(QPointF::dotProduct(ptRel, dirU())) <= dW / 2 &&
               std::abs(QPointF::dotProduct(ptRel, dirV())) <= dH / 2;
    }
    // 20261120 ZJH 外接正矩形（中心 + 宽高）
    RectParam bounds() const {
        double dL = 1e18, dT = 1e18, dR = -1e18, dB = -1e18;
        for (const QPointF& pt : corners()) {
            dL = std::min(dL, pt.x());
            dT = std::min(dT, pt.y());
            dR = std::max(dR, pt.x());
            dB = std::max(dB, pt.y());
        }
        return {(dL + dR) / 2, (dT + dB) / 2, dR - dL, dB - dT, 0};
    }
};
RectParam rectOf(const ParamSet& params, const QString& strKey) {
    RectParam rect;
    const JsonNode* pNode = params.value(strKey);
    // 20261119 ZJH 缺字段按 0
    if (pNode && pNode->isObject()) {
        const auto num = [&](const char* pKey) {
            const JsonNode* p = pNode->find(QLatin1String(pKey));
            return p && p->isNumber() ? p->toNumber() : 0.0;
        };
        rect = {num("x"), num("y"), num("w"), num("h"), num("a")};
    }
    return rect;
}
JsonNode rectNode(const RectParam& rect) {
    return JsonNode::object({{"x", JsonNode::number(rect.dX)},
                             {"y", JsonNode::number(rect.dY)},
                             {"w", JsonNode::number(rect.dW)},
                             {"h", JsonNode::number(rect.dH)}});
}

// 20261119 ZJH 读点参数 {x, y}
QPointF pointOf(const ParamSet& params, const QString& strKey, const QPointF& ptFallback) {
    const JsonNode* pNode = params.value(strKey);
    // 20261119 ZJH 没有或不完整：用后备值
    if (!pNode || !pNode->isObject() || !pNode->find("x") || !pNode->find("y")) {
        return ptFallback;
    }
    return {pNode->find("x")->toNumber(), pNode->find("y")->toNumber()};
}
JsonNode pointNode(const QPointF& pt) {
    return JsonNode::object({{"x", JsonNode::number(pt.x())}, {"y", JsonNode::number(pt.y())}});
}

// 20261120 ZJH 画笔的一笔：圆心、半径（训练图的图像坐标），涂掉还是擦回
struct MaskStroke {
    double dX = 0, dY = 0, dR = 0;
    bool bErase = false;
};

// 20261120 ZJH 读掩模：[{x, y, r, e}]，按顺序一笔笔叠（e 为真是擦回）
QList<MaskStroke> maskOf(const ParamSet& params) {
    QList<MaskStroke> listStrokes;
    const JsonNode* pMask = params.value(QStringLiteral("mask"));
    if (!pMask || !pMask->isArray()) {
        return listStrokes;
    }
    for (const JsonNode& item : pMask->items()) {
        const JsonNode* pX = item.find("x");
        const JsonNode* pY = item.find("y");
        const JsonNode* pR = item.find("r");
        // 20261120 ZJH 缺字段的笔不认
        if (!pX || !pY || !pR || !(pR->toNumber() > 0)) {
            continue;
        }
        const JsonNode* pE = item.find("e");
        listStrokes.append({pX->toNumber(), pY->toNumber(), pR->toNumber(), pE && pE->toBool()});
    }
    return listStrokes;
}

// 20261120 ZJH 掩模的 HALCON 区域：涂的并进来、擦的减出去
HRegion maskRegion(const QList<MaskStroke>& listStrokes) {
    HRegion hoMask;
    hoMask.GenEmptyRegion();
    for (const MaskStroke& stroke : listStrokes) {
        HRegion hoCircle;
        hoCircle.GenCircle(stroke.dY, stroke.dX, stroke.dR);
        hoMask = stroke.bErase ? hoMask.Difference(hoCircle) : hoMask.Union2(hoCircle);
    }
    return hoMask;
}

// 20261120 ZJH 掩模的像素表（训练框范围内），灰度模板用：(x, y) 被涂掉返回 true
std::function<bool(int, int)> maskTester(const QList<MaskStroke>& listStrokes, const RectParam& box) {
    if (listStrokes.isEmpty()) {
        return {};
    }
    const int nX0 = static_cast<int>(std::floor(box.dX - box.dW / 2)) - 1;
    const int nY0 = static_cast<int>(std::floor(box.dY - box.dH / 2)) - 1;
    const int nW = static_cast<int>(std::ceil(box.dW)) + 3;
    const int nH = static_cast<int>(std::ceil(box.dH)) + 3;
    auto pBits = std::make_shared<std::vector<uchar>>(static_cast<size_t>(nW) * nH, 0);
    // 20261120 ZJH 按顺序一笔笔填（像素中心落在圆里就算）
    for (const MaskStroke& stroke : listStrokes) {
        const int nYs = std::max(nY0, static_cast<int>(std::ceil(stroke.dY - stroke.dR)));
        const int nYe = std::min(nY0 + nH - 1, static_cast<int>(std::floor(stroke.dY + stroke.dR)));
        for (int y = nYs; y <= nYe; ++y) {
            const double dHalf = std::sqrt(std::max(0.0, stroke.dR * stroke.dR - (y - stroke.dY) * (y - stroke.dY)));
            const int nXs = std::max(nX0, static_cast<int>(std::ceil(stroke.dX - dHalf)));
            const int nXe = std::min(nX0 + nW - 1, static_cast<int>(std::floor(stroke.dX + dHalf)));
            for (int x = nXs; x <= nXe; ++x) {
                (*pBits)[static_cast<size_t>(y - nY0) * nW + (x - nX0)] = stroke.bErase ? 0 : 1;
            }
        }
    }
    return [pBits, nX0, nY0, nW, nH](int x, int y) {
        if (x < nX0 || y < nY0 || x >= nX0 + nW || y >= nY0 + nH) {
            return false;
        }
        return (*pBits)[static_cast<size_t>(y - nY0) * nW + (x - nX0)] != 0;
    };
}

// 20261120 ZJH 判断像素在不在一块区域里（按区域的行程码填一张位图，查得快）
std::function<bool(int, int)> regionTester(const HRegion& hoRegion) {
    HTuple htRow, htBegin, htEnd;
    hoRegion.GetRegionRuns(&htRow, &htBegin, &htEnd);
    if (htRow.Length() == 0) {
        return [](int, int) { return false; };
    }
    Hlong nRow1 = 0, nCol1 = 0, nRow2 = 0, nCol2 = 0;
    hoRegion.SmallestRectangle1(&nRow1, &nCol1, &nRow2, &nCol2);
    const int nX0 = static_cast<int>(nCol1), nY0 = static_cast<int>(nRow1);
    const int nW = static_cast<int>(nCol2 - nCol1 + 1), nH = static_cast<int>(nRow2 - nRow1 + 1);
    auto pBits = std::make_shared<std::vector<uchar>>(static_cast<size_t>(nW) * nH, 0);
    for (Hlong i = 0; i < htRow.Length(); ++i) {
        const int nY = static_cast<int>(htRow[i].L()) - nY0;
        for (Hlong x = htBegin[i].L(); x <= htEnd[i].L(); ++x) {
            (*pBits)[static_cast<size_t>(nY) * nW + static_cast<size_t>(x - nX0)] = 1;
        }
    }
    return [pBits, nX0, nY0, nW, nH](int x, int y) {
        if (x < nX0 || y < nY0 || x >= nX0 + nW || y >= nY0 + nH) {
            return false;
        }
        return (*pBits)[static_cast<size_t>(y - nY0) * nW + (x - nX0)] != 0;
    };
}

// 20261120 ZJH 建模参数（从参数里读）
struct ModelSettings {
    QString strMethod = s_strShape;                      // 20261120 ZJH 形状 / 灰度
    QString strMetric = QStringLiteral("use_polarity");  // 20261120 ZJH 极性
    QString strScale = QStringLiteral("none");           // 20261120 ZJH 不缩放 / 同比 / 横纵分别
    // 20261120 ZJH 「大小会变吗」选的是“自动”：模板照不缩放的建、找；按件外形建的模板另有一个带缩放的，
    // 找到的件不够像时拿它在原地量大小（strScale 这时是 none）
    bool bAutoScale = false;
    double dScaleMin = 1, dScaleMax = 1;                        // 20261120 ZJH 同比缩放范围
    double dRowMin = 1, dRowMax = 1, dColMin = 1, dColMax = 1;  // 20261120 ZJH 横纵分别缩放范围
    int nLevels = 0;                                            // 20261120 ZJH 金字塔层数，0 = 自动
    int nContrastHigh = 0, nContrastLow = 0;                    // 20261120 ZJH 对比度，0 = 自动
    int nMinContrast = 0;                                       // 20261120 ZJH 最低对比度，0 = 自动
    double dAngleStart = 0, dAngleExtent = 0;                   // 20261120 ZJH 生产时找的角度窗口（弧度）
    double dModelStart = 0, dModelExtent = 0;  // 20261120 ZJH 模板建的角度范围：窗口再加上训练图本身的 0°
    // 20261120 ZJH 模板点精简：none = 全留（最准）；auto = HALCON 按模板大小精简（大框快得多）；自动优化时才换
    QString strOptimization = QStringLiteral("none");
    // 20261120 ZJH 碎边：none 不去；auto 碎边多才去；on 去掉（提亚像素边、筛掉短的弱的，再用轮廓建模）
    QString strEdgeFilter = QStringLiteral("none");
    // 20261120 ZJH 模板取自：auto = 噪声重时按件的外形，别的拿原图的边；image = 总是原图的边；outline = 总是件的外形
    QString strModelFrom = QStringLiteral("auto");
    double dSmooth = 0;  // 20261120 ZJH 去噪：建模、找之前先做的高斯平滑（σ，像素），0 = 不平滑
    // 20261120 ZJH 去噪时平滑之前先把明暗拉开多少倍（以整图平均灰度为中心），1 = 不拉。明暗差只有十几个灰度级的图，
    // 平滑后边的梯度只剩一两个灰度级每像素，和取整误差一个量级，拉开了边才立得住
    double dGain = 1;
};
// 20261120 ZJH 缩放范围（±%）：品种里存了 ±% 就用它；旧方案只存了最小、最大倍数时按偏得多的那头折成 ±%；都没有用 10
double scalePctOf(const ParamSet& params, const QString& strPctKey, const QString& strOldMin,
                  const QString& strOldMax) {
    const JsonNode& stored = params.stored();
    if (const JsonNode* pPct = stored.find(strPctKey); pPct && pPct->isNumber()) {
        return pPct->toNumber();
    }
    const JsonNode* pMin = stored.find(strOldMin);
    const JsonNode* pMax = stored.find(strOldMax);
    if ((pMin && pMin->isNumber()) || (pMax && pMax->isNumber())) {
        const double dLow = pMin && pMin->isNumber() ? 1 - pMin->toNumber() : 0;
        const double dHigh = pMax && pMax->isNumber() ? pMax->toNumber() - 1 : 0;
        return 100 * std::max(dLow, dHigh);
    }
    return params.number(strPctKey, 10);
}

// 20261120 ZJH 允许形变（训练框长边的 %）折成像素：至少 1、最多 32（HALCON 的上限）；
// 旧方案存的是像素（maxDeformation），没填 % 时照用
int deformPixels(const ParamSet& params) {
    const JsonNode& stored = params.stored();
    const JsonNode* pPct = stored.find(QStringLiteral("deformPct"));
    if (!(pPct && pPct->isNumber())) {
        const JsonNode* pOld = stored.find(QStringLiteral("maxDeformation"));
        return pOld && pOld->isNumber() ? std::clamp(static_cast<int>(std::lround(pOld->toNumber())), 0, 32) : 0;
    }
    if (pPct->toNumber() <= 0) {
        return 0;
    }
    const JsonNode* pBox = params.value(QStringLiteral("box"));
    const JsonNode* pW = pBox ? pBox->find(QStringLiteral("w")) : nullptr;
    const JsonNode* pH = pBox ? pBox->find(QStringLiteral("h")) : nullptr;
    const double dLong =
        std::max(pW && pW->isNumber() ? pW->toNumber() : 0.0, pH && pH->isNumber() ? pH->toNumber() : 0.0);
    return std::clamp(static_cast<int>(std::lround(pPct->toNumber() / 100.0 * dLong)), 1, 32);
}

// 20261120 ZJH 自动调参（缺省勾上）：勾着时去噪、碎边、金字塔层数、对比度、最低对比度、贪婪度一律按自动 / 缺省，
// 填的值不用（用户 2026-11-20 定：默认自动，去掉勾才手动调；12mm 平面屏那组层数手填成 1，整拍超时）
// 20261120 ZJH 用户又定：自动调参是所有调参项都自动——最低分数、灰度精修、亚像素也归它管。只有“件会怎么样”
// 这类软件从一张训练图上看不出来的（靠什么认、大小会不会变、会不会变形、黑白会不会反、找几个、角度范围）留给人填
const QSet<QString>& tunedKeys() {
    static const QSet<QString> s_setKeys{
        QStringLiteral("denoise"),      QStringLiteral("edgeFilter"),  QStringLiteral("numLevels"),
        QStringLiteral("contrastHigh"), QStringLiteral("contrastLow"), QStringLiteral("minContrast"),
        QStringLiteral("greediness"),   QStringLiteral("minCorr"),     QStringLiteral("minScore"),
        QStringLiteral("refine"),       QStringLiteral("subpixel"),    QStringLiteral("modelFrom")};
    return s_setKeys;
}

bool autoTuneOn(const ParamSet& params) {
    return params.boolean(QStringLiteral("autoTune"), true);
}

// 20261120 ZJH 读一个调参项：自动调参时给自动值，否则给填的值
QString tunedText(const ParamSet& params, const QString& strKey, const QString& strAuto) {
    return autoTuneOn(params) ? strAuto : params.text(strKey, strAuto);
}

double tunedNumber(const ParamSet& params, const QString& strKey, double dAuto) {
    return autoTuneOn(params) ? dAuto : params.number(strKey, dAuto);
}

// 20261120 ZJH 自动调参时的最低分数（没有像它的东西要拦时的底）：普通模板 0.5（交给 HALCON 的本来就不超过 0.5）；
// 噪声重、按件的外形建的模板，没拉伸明暗的 0.4（分数本来就低）；拉伸了的也用 0.5（crosses 那组拉 4 倍后：
// 真十字最低 0.57——那还是比训练的大了六成、又没开缩放的；假的最高 0.45）
// 20261121 ZJH 自动调参时的贪婪度：0.5。试过换成 0.9（HALCON 自己的缺省值，快三四成）：全部现场图组跑下来
// 工mark 5/5 → 3/5、打光 3 三圆 5/5 → 4/5、12mm 字条 8/9 → 6/9，不换
constexpr double s_dAutoGreediness = 0.5;
constexpr double s_dAutoMinScore = 0.5;
constexpr double s_dAutoMinScoreClean = 0.4;

// 20261120 ZJH 最低分数：自动调参时用训练时定的底（minScoreBase）；没勾、或者是以前训练的（没存这个底）用填的
double minScoreOf(const ParamSet& params) {
    if (autoTuneOn(params)) {
        if (const JsonNode* pBase = params.stored().find(QStringLiteral("minScoreBase")); pBase && pBase->isNumber()) {
            return pBase->toNumber();
        }
    }
    return params.number(QStringLiteral("minScore"), 0.6);
}

// 20261120 ZJH 灰度精修：自动调参时总是做（做不了的情况运行时自己会跳过）；没勾看填的
bool refineOn(const ParamSet& params) {
    return autoTuneOn(params) || params.boolean(QStringLiteral("refine"), true);
}

// 20261120 ZJH 亚像素：自动调参时用最细的一档
QString subPixelOf(const ParamSet& params) {
    return tunedText(params, QStringLiteral("subpixel"), QStringLiteral("least_squares_very_high"));
}

// 20261120 ZJH 运行时允许形变多少像素：自动调参时不超过训练时定的上限（deformAutoPx；−1 或没存 = 没降过）
int deformPixelsRun(const ParamSet& params) {
    const int nPx = deformPixels(params);
    const double dCap = params.number(QStringLiteral("deformAutoPx"), -1);
    return autoTuneOn(params) && dCap >= 0 ? std::min(nPx, static_cast<int>(dCap)) : nPx;
}

// 20261120 ZJH 去噪的平滑力度：自动 = 训练时按噪声定下的（smoothTrained）；轻、中、重是固定值；不去 = 0
double smoothOf(const ParamSet& params) {
    const QString strMode = tunedText(params, QStringLiteral("denoise"), QStringLiteral("auto"));
    if (strMode == QStringLiteral("light")) {
        return 1.5;
    }
    if (strMode == QStringLiteral("medium")) {
        return 2.5;
    }
    if (strMode == QStringLiteral("strong")) {
        return 4.0;
    }
    return strMode == QStringLiteral("auto") ? params.number(QStringLiteral("smoothTrained"), 0) : 0.0;
}

constexpr double s_dMinScale = 0.4;  // 20261120 ZJH 缩放最小到多少倍

ModelSettings settingsOf(const ParamSet& params) {
    ModelSettings s;
    s.strMethod = params.text(QStringLiteral("method"), s_strShape);
    s.strMetric = params.text(QStringLiteral("polarity"), QStringLiteral("use_polarity"));
    const QString strScaleMode = params.text(QStringLiteral("scaleMode"), QStringLiteral("auto"));
    s.bAutoScale = strScaleMode == QStringLiteral("auto");
    s.strScale = s.bAutoScale ? QStringLiteral("none") : strScaleMode;
    // 20261120 ZJH 缩放填的是 ±%（以前是最小、最大两个倍数，一排六格太麻烦）
    const double dIso =
        scalePctOf(params, QStringLiteral("scalePct"), QStringLiteral("scaleMin"), QStringLiteral("scaleMax")) / 100.0;
    const double dRow = scalePctOf(params, QStringLiteral("scaleRowPct"), QStringLiteral("scaleRowMin"),
                                   QStringLiteral("scaleRowMax")) /
                        100.0;
    const double dCol = scalePctOf(params, QStringLiteral("scaleColPct"), QStringLiteral("scaleColMin"),
                                   QStringLiteral("scaleColMax")) /
                        100.0;
    // 20261120 ZJH 范围能填到 ±80%（crosses 那组同一种十字从 0.85 倍到 1.72 倍都有）；往小里最多缩到 0.4 倍，
    // 再小模板只剩几个点，满图都是它
    s.dScaleMin = std::max(s_dMinScale, 1 - dIso);
    s.dScaleMax = 1 + dIso;
    s.dRowMin = std::max(s_dMinScale, 1 - dRow);
    s.dRowMax = 1 + dRow;
    s.dColMin = std::max(s_dMinScale, 1 - dCol);
    s.dColMax = 1 + dCol;
    s.nLevels = static_cast<int>(tunedNumber(params, QStringLiteral("numLevels"), 0));
    s.nContrastHigh = static_cast<int>(tunedNumber(params, QStringLiteral("contrastHigh"), 0));
    s.nContrastLow = static_cast<int>(tunedNumber(params, QStringLiteral("contrastLow"), 0));
    s.nMinContrast = static_cast<int>(tunedNumber(params, QStringLiteral("minContrast"), 0));
    s.strEdgeFilter = tunedText(params, QStringLiteral("edgeFilter"), QStringLiteral("auto"));
    s.strModelFrom = tunedText(params, QStringLiteral("modelFrom"), QStringLiteral("auto"));
    s.dSmooth = smoothOf(params);
    // 20261120 ZJH 拉伸倍数只在去噪“自动”时用（训练时按明暗差定的 gainTrained）
    s.dGain =
        s.dSmooth > 0 && tunedText(params, QStringLiteral("denoise"), QStringLiteral("auto")) == QStringLiteral("auto")
            ? std::max(1.0, params.number(QStringLiteral("gainTrained"), 1))
            : 1.0;
    const double dRange = params.number(QStringLiteral("angleRange"), 15) * s_dDegToRad;
    const double dCenter = params.number(QStringLiteral("angleCenter")) * s_dDegToRad;
    s.dAngleStart = dCenter - dRange;
    s.dAngleExtent = 2 * dRange;
    // 20261120 ZJH 角度中心不是 0 时，训练图（0°）不在窗口里：模板要连 0° 附近一起建，训练时才找得回自己
    const double dLow = std::min(s.dAngleStart, -1.0 * s_dDegToRad);
    const double dHigh = std::max(s.dAngleStart + s.dAngleExtent, 1.0 * s_dDegToRad);
    s.dModelStart = dLow;
    s.dModelExtent = std::min(dHigh - dLow, 2 * std::numbers::pi);  // 20261120 ZJH 最多一整圈
    return s;
}

// 20261120 ZJH 去噪：先把明暗拉开（以整图平均灰度为中心乘 dGain，亮度整体飘了不受影响），再高斯平滑。
// 训练、运行都走这一个函数，前后一致
HImage denoised(const HImage& hoImage, const ModelSettings& s) {
    HImage hoWork = hoImage;
    if (s.dGain > 1.0) {
        double dDeviation = 0;
        const double dMean = hoImage.GetDomain().Intensity(hoImage, &dDeviation);
        hoWork = hoImage.ScaleImage(s.dGain, 128.0 - s.dGain * dMean);
    }
    return hoWork.SmoothImage("gauss", s.dSmooth);
}

// 20261120 ZJH 查找参数
struct FindSettings {
    double dAngleStart = 0, dAngleExtent = 0;  // 20261120 ZJH 角度窗口（弧度）
    double dMinScore = 0.5;
    Hlong nMatches = 1;
    double dOverlap = 0.5;
    QString strSubPixel = QStringLiteral("least_squares_very_high");
    double dGreediness = 0.9;
    int nMaxDeformation = 0;  // 20261120 ZJH 允许轮廓局部形变多少像素，0 = 不允许（只有形状模板有）
    // 20261120 ZJH 让 HALCON 找“全部”再自己取前 nMatches 个（训练时实测过找全部不慢才开，见 ShapeMatcher::find）；
    // dAllBudgetMs 是找全部最多给多少毫秒，超了自动退回只要 nMatches 个
    bool bAll = false;
    double dAllBudgetMs = 0;
    Hlong nFallback = 0;   // 20261121 ZJH 找全部超了预算退回有限个时，交给 HALCON 的个数上限（0 = 就用 nMatches）
    Hlong nLevelsUse = 0;  // 20261121 ZJH 这次找用几层金字塔（0 = 模板建了几层就用几层；只有形状模板认）
};

// 20261120 ZJH 一个匹配：参考点（行、列）、角度（弧度）、纵横缩放、分数
struct Match {
    double dRow = 0, dCol = 0, dAngle = 0, dScaleR = 1, dScaleC = 1, dScore = 0;
};

// 20261120 ZJH 把参数写成 HALCON 认的 HTuple：0 写 "auto"
HTuple autoOr(int nValue) {
    return nValue > 0 ? HTuple(static_cast<Hlong>(nValue)) : HTuple("auto");
}

}  // namespace

// 20261120 ZJH 轮廓会不会“滑”：每个轮廓点只能顶住沿法向的移动。把 x 平移、y 平移、转角三种动法对法向位移的
// 贡献攒成 3×3 矩阵，最小特征值就是“最容易滑的动法”有多稳。圆弧绕圆心转、直边顺着边挪，这个值接近 0。
// dWeakRatio：最弱 / 最强（0~1）；dOriginShare：沿最弱动法动时，定位点挪的量和轮廓点平均挪的量之比
// （定位点就在转动中心上时，比如整圆的圆心，角度滑了位置也不受影响，这个比接近 0）
struct SlideCheck {
    double dWeakRatio = 1;
    double dOriginShare = 0;
    // 20261120 ZJH 最弱的动法是不是“顺着一个方向平移”（直边、长条）：是的话给出方向（模板坐标，单位向量）
    // 和轮廓在这个方向上的半长；圆弧那种绕远处圆心转的不算
    bool bTranslation = false;
    QPointF ptDir;
    double dHalfLength = 0;
    // 20261120 ZJH 最弱的动法上实际有多少轮廓点在顶着（各点法向位移平方的和，单位约等于“顶得正的轮廓像素数”）
    double dWeakPoints = 0;
    double dAllPoints = 0;  // 20261120 ZJH 轮廓点总数
};

SlideCheck slideCheck(const HXLDCont& hoContours, const QPointF& ptOriginRel) {
    QList<QPointF> listPts, listNormals;  // 20261120 ZJH 轮廓点（模板坐标 x 列、y 行）和单位法向
    for (Hlong i = 1; i <= hoContours.CountObj(); ++i) {
        HTuple htRows, htCols;
        hoContours.SelectObj(i).GetContourXld(&htRows, &htCols);
        const Hlong nCount = htRows.Length();
        for (Hlong k = 1; k + 1 < nCount; ++k) {
            // 20261120 ZJH 前后两点定切向，转 90° 得法向
            const double dTx = htCols[k + 1].D() - htCols[k - 1].D();
            const double dTy = htRows[k + 1].D() - htRows[k - 1].D();
            const double dLen = std::hypot(dTx, dTy);
            if (dLen < 1e-9) {
                continue;
            }
            listPts.append(QPointF(htCols[k].D(), htRows[k].D()));
            listNormals.append(QPointF(-dTy / dLen, dTx / dLen));
        }
    }
    SlideCheck check;
    if (listPts.size() < 10) {
        return check;
    }
    // 20261120 ZJH 绕轮廓重心转；转角乘上平均半径 L，三个量都是像素，能比
    QPointF ptC;
    for (const QPointF& pt : listPts) {
        ptC += pt;
    }
    ptC /= listPts.size();
    double dL2 = 0;
    for (const QPointF& pt : listPts) {
        dL2 += QPointF::dotProduct(pt - ptC, pt - ptC);
    }
    const double dL = std::sqrt(dL2 / listPts.size());
    if (dL < 1e-6) {
        return check;
    }
    // 20261120 ZJH 转 θ 时点 p 挪 θ·(−py, px)；法向分量 = θ·(−py·nx + px·ny)
    double arrM[3][3] = {};
    for (int i = 0; i < listPts.size(); ++i) {
        const QPointF ptRel = listPts[i] - ptC;
        const double arrJ[3] = {listNormals[i].x(), listNormals[i].y(),
                                (-ptRel.y() * listNormals[i].x() + ptRel.x() * listNormals[i].y()) / dL};
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) {
                arrM[r][c] += arrJ[r] * arrJ[c];
            }
        }
    }
    // 20261120 ZJH 3×3 对称矩阵求特征值、特征向量（Jacobi 旋转，几十次就收敛）
    double arrV[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (int nSweep = 0; nSweep < 50; ++nSweep) {
        const double dOff = std::abs(arrM[0][1]) + std::abs(arrM[0][2]) + std::abs(arrM[1][2]);
        if (dOff < 1e-12 * (std::abs(arrM[0][0]) + std::abs(arrM[1][1]) + std::abs(arrM[2][2]))) {
            break;
        }
        for (int p = 0; p < 2; ++p) {
            for (int q = p + 1; q < 3; ++q) {
                if (std::abs(arrM[p][q]) < 1e-300) {
                    continue;
                }
                const double dTheta = 0.5 * std::atan2(2 * arrM[p][q], arrM[q][q] - arrM[p][p]);
                const double dCs = std::cos(dTheta), dSn = std::sin(dTheta);
                for (int k = 0; k < 3; ++k) {  // 20261120 ZJH 列变换
                    const double dKp = arrM[k][p], dKq = arrM[k][q];
                    arrM[k][p] = dCs * dKp - dSn * dKq;
                    arrM[k][q] = dSn * dKp + dCs * dKq;
                }
                for (int k = 0; k < 3; ++k) {  // 20261120 ZJH 行变换
                    const double dPk = arrM[p][k], dQk = arrM[q][k];
                    arrM[p][k] = dCs * dPk - dSn * dQk;
                    arrM[q][k] = dSn * dPk + dCs * dQk;
                }
                for (int k = 0; k < 3; ++k) {  // 20261120 ZJH 特征向量跟着转
                    const double dKp = arrV[k][p], dKq = arrV[k][q];
                    arrV[k][p] = dCs * dKp - dSn * dKq;
                    arrV[k][q] = dSn * dKp + dCs * dKq;
                }
            }
        }
    }
    int nMin = 0, nMax = 0;  // 20261120 ZJH 最小、最大特征值的下标
    for (int k = 1; k < 3; ++k) {
        nMin = arrM[k][k] < arrM[nMin][nMin] ? k : nMin;
        nMax = arrM[k][k] > arrM[nMax][nMax] ? k : nMax;
    }
    check.dWeakRatio = arrM[nMax][nMax] > 0 ? std::max(0.0, arrM[nMin][nMin]) / arrM[nMax][nMax] : 1;
    check.dWeakPoints = std::max(0.0, arrM[nMin][nMin]);
    check.dAllPoints = static_cast<double>(listPts.size());
    // 20261120 ZJH 沿最弱动法：平移 (a, b)、转 θ = g / L
    const double dA = arrV[0][nMin], dB = arrV[1][nMin], dTheta = arrV[2][nMin] / dL;
    const QPointF ptO = ptOriginRel - ptC;
    const double dOriginMove = std::hypot(dA - dTheta * ptO.y(), dB + dTheta * ptO.x());
    double dSum = 0;  // 20261120 ZJH 轮廓点挪的量的平方和
    for (const QPointF& pt : listPts) {
        const QPointF ptRel = pt - ptC;
        dSum += std::pow(dA - dTheta * ptRel.y(), 2) + std::pow(dB + dTheta * ptRel.x(), 2);
    }
    const double dPointMove = std::sqrt(dSum / listPts.size());
    check.dOriginShare = dPointMove > 1e-12 ? dOriginMove / dPointMove : 0;
    // 20261120 ZJH 特征向量是 (a, b, g) 空间里的单位向量：平移分量占九成以上就算平移
    if (const double dShift = std::hypot(dA, dB); dShift >= 0.9) {
        check.bTranslation = true;
        check.ptDir = QPointF(dA / dShift, dB / dShift);
        double dMin = 1e18, dMax = -1e18;  // 20261120 ZJH 轮廓点在这个方向上的投影范围
        for (const QPointF& pt : listPts) {
            const double dProj = QPointF::dotProduct(pt, check.ptDir);
            dMin = std::min(dMin, dProj);
            dMax = std::max(dMax, dProj);
        }
        check.dHalfLength = (dMax - dMin) / 2;
    }
    return check;
}

// 20261120 ZJH 最弱动法的刚度不到最强的这么多就提醒“会滑”（现场图：13 号黑框圆角掩掉网纹后 0.013、会滑；
// 1mark 0.04、工mark / Tmark 0.1~0.17、不掩网纹的圆角 0.15~0.35 都不滑；纯圆弧 0.002）
constexpr double s_dSlideRatio = 0.02;
// 20261120 ZJH 去碎边（自动）后会不会滑：留下的边最弱 / 最强到了 s_dFilterSlideRatio，或者最弱的动法上顶着的轮廓点
// 不少于 s_dFilterSlidePoints，才去；两条都不够就不去（这时框里的花纹才是定位置的东西）。
// 只看比值分不开：13 号图圆角小框（只有一段圆弧）比值 0.027~0.034，去了顺着圆弧滑开十几到几十像素；用户的整只件
// 大框（两条长直边加圆角）比值也是 0.033，去了却准（0.065 px），不去的话模板带着全部网纹有 56 MB、训练 46 秒、
// 找一次 3 秒。看顶着的点数就分得开：小框 170~205 个，两个大框 467~543、604~699 个
constexpr double s_dFilterSlideRatio = 0.035;
constexpr double s_dFilterSlidePoints = 300;
// 20261120 ZJH 框里提出的边到了这么多条，照原图建模就用不了了，上面两条都不够也去：用户的整只件大框在 13 号 67 张图上
// 提出 10~19 万条边，照原图建的模板 56 MB、建一次 8 秒、训练 55 秒、运行整拍超时；同一个框有的图留下的边顶着的点
// 只有 159 个（留 3 条）、有的 467 个（留 7 条），只看点数时好时坏。圆角小框（1200×1200）提出 1.2~4.5 万条，
// 照原图建模训练 6~12 秒、找一次 20~100 ms，还用得起，仍按上面两条判
constexpr Hlong s_nFilterTooManyEdges = 60000;
// 20261121 ZJH 反过来，碎边太稀也不靠它：在软件里手画框实测 24 号图的圆角（1743×1680 的框里只有一段圆弧，白底上
// 424 条碎边、每百万像素 145 条）：照原图建的模板，局部会反时在自己的训练图上落到差 84 像素、转 12° 的地方
// （0.62 分），不会反时 102 张只找到 7 张（白底上的碎边每张图都不一样）。靠花纹定得住的 13 号图圆角框每百万像素
// 8000~31000 条、test 那组 15000 条。夹在中间取 1000
constexpr double s_dFilterAnchorPerMp = 1000;

// 20261120 ZJH 去掉碎边后的轮廓（做法二）：训练区域里提亚像素边（canny），把断开的接起来，
// 筛掉短的（短于训练区域短边的 5%，至少 15 像素：网纹、字符、反光碎边）和弱的（平均响应不到主要边的 25%），
// 剩下的稍平滑。bOnlyIfTextured（“自动”档）：碎边不多（提出的边不到 300 条，或够长的边占总长一半以上）就不去，
// 返回空——干净的小标记去了反而丢边（现场 1mark 去了以后五张错四张）。剩下太少也返回空（调用方退回原图建模）
// 20261122 ZJH pSliding：自动时因为“留下的边会滑”没去，把留下的主要边交给调用方（训练完据此提示往哪边扩框）
HXLDCont filteredEdges(const HImage& hoTrain, bool bOnlyIfTextured, HXLDCont* pSliding = nullptr) {
    Hlong nRow1 = 0, nCol1 = 0, nRow2 = 0, nCol2 = 0;
    hoTrain.GetDomain().SmallestRectangle1(&nRow1, &nCol1, &nRow2, &nCol2);
    const double dMinLen = std::max(15.0, 0.05 * std::min(nRow2 - nRow1 + 1, nCol2 - nCol1 + 1));
    const HXLDCont hoRaw = hoTrain.EdgesSubPix("canny", 1.0, 10, 20);
    const Hlong nRaw = hoRaw.CountObj();
    if (nRaw == 0) {
        return {};
    }
    // 20261120 ZJH 先扔掉很短的碎边（短于最短要求的三分之一），再把断开的边接起来、按长度筛：拼接的耗时大约随边数平方涨，
    // 满框网纹 10 万条边直接拼要四分钟；逐条取属性、拼接也一样，都放到筛完以后
    HXLDCont hoLong = hoRaw.SelectContoursXld("contour_length", dMinLen / 3, 1e12, -0.5, 0.5)
                          .UnionAdjacentContoursXld(3, 1, "attr_keep")
                          .SelectContoursXld("contour_length", dMinLen, 1e12, -0.5, 0.5);
    Hlong nLong = hoLong.CountObj();
    double dRawLen = 0, dLongLen = 0;  // 20261120 ZJH 全部边、够长的边的总长
    const HTuple htRawLen = hoRaw.LengthXld();
    for (Hlong i = 0; i < htRawLen.Length(); ++i) {
        dRawLen += htRawLen[i].D();
    }
    HTuple htLongLen = nLong > 0 ? hoLong.LengthXld() : HTuple();
    for (Hlong i = 0; i < htLongLen.Length(); ++i) {
        dLongLen += htLongLen[i].D();
    }
    const bool bTextured = nRaw >= 300 && dLongLen < 0.5 * dRawLen;  // 20261120 ZJH 碎边多
    qCInfo(lcCore) << "轮廓匹配去碎边：提出" << nRaw << "条边，够长的" << nLong << "条（最短" << dMinLen
                   << "像素），占总长" << (dRawLen > 0 ? dLongLen / dRawLen : 0) << (bTextured ? "，碎边多" : "");
    if ((bOnlyIfTextured && !bTextured) || nLong == 0) {
        return {};
    }
    // 20261120 ZJH 碎边多：细尺度上“够长的边”多半是网纹一格格连成的横线（周期的、只管一个方向，13 号图上
    // 换个件分数掉到 0.73、位置偏几十像素），不能拿来当主要边；改在粗尺度上提边，网纹抹平，只剩件的外形边
    if (bTextured) {
        const HXLDCont hoShape = hoTrain.EdgesSubPix("canny", s_dShapeEdgeSigma, 10, 20)
                                     .SelectContoursXld("contour_length", dMinLen / 3, 1e12, -0.5, 0.5)
                                     .UnionAdjacentContoursXld(3, 1, "attr_keep")
                                     .SelectContoursXld("contour_length", dMinLen, 1e12, -0.5, 0.5);
        const Hlong nShape = hoShape.CountObj();
        qCInfo(lcCore) << "轮廓匹配去碎边：粗尺度（σ" << s_dShapeEdgeSigma << "）够长的边" << nShape << "条";
        // 20261120 ZJH 粗尺度上一条够长的都没有：框里没有件边，只有花纹，去不了
        if (nShape == 0) {
            return {};
        }
        hoLong = hoShape;
        nLong = nShape;
        htLongLen = hoLong.LengthXld();
        dLongLen = 0;
        for (Hlong i = 0; i < htLongLen.Length(); ++i) {
            dLongLen += htLongLen[i].D();
        }
    }
    // 20261120 ZJH 够长的边的平均响应；主要边的响应 = 按长度加权的 75% 分位
    std::vector<double> vecResp(static_cast<size_t>(nLong));
    std::vector<std::pair<double, double>> vecSorted;  // 20261120 ZJH (平均响应, 长度)
    for (Hlong i = 0; i < nLong; ++i) {
        const HTuple htResp = hoLong.SelectObj(i + 1).GetContourAttribXld("response");
        double dSum = 0;
        for (Hlong k = 0; k < htResp.Length(); ++k) {
            dSum += htResp[k].D();
        }
        vecResp[static_cast<size_t>(i)] = htResp.Length() > 0 ? dSum / htResp.Length() : 0;
        vecSorted.push_back({vecResp[static_cast<size_t>(i)], htLongLen[i].D()});
    }
    std::sort(vecSorted.begin(), vecSorted.end());
    double dAcc = 0, dMain = vecSorted.back().first;
    for (const auto& [dResp, dLen] : vecSorted) {
        dAcc += dLen;
        if (dAcc >= 0.75 * dLongLen) {
            dMain = dResp;
            break;
        }
    }
    // 20261120 ZJH 留哪些：响应不低于主要边的四分之一。粗尺度上够长的边还是多得不像话（总长超过训练区域外接框周长
    // 的 8 倍）时，说明花纹本身就是一排排长线（屏的像素行），它们占了总长的绝大部分，“主要边”成了花纹自己——
    // 这时改成只留响应到最强那条一半的（圆弧 1 那张：941 条里花纹线响应 31~39，件的边 152）
    double dMinResp = 0.25 * dMain;
    if (dLongLen > 8.0 * 2 * ((nRow2 - nRow1 + 1) + (nCol2 - nCol1 + 1))) {
        dMinResp = 0.5 * vecSorted.back().first;
        qCInfo(lcCore) << "轮廓匹配去碎边：粗尺度上长边仍然很多（总长" << dLongLen << "），只留响应到" << dMinResp
                       << "的";
    }
    HTuple htKeep;        // 20261120 ZJH 留下的边的序号（从 1 起）
    double dKeptLen = 0;  // 20261120 ZJH 留下的边总长
    for (Hlong i = 0; i < nLong; ++i) {
        if (vecResp[static_cast<size_t>(i)] >= dMinResp) {
            htKeep.Append(HTuple(i + 1));
            dKeptLen += htLongLen[i].D();
        }
    }
    qCInfo(lcCore) << "轮廓匹配去碎边：留" << htKeep.Length() << "条，总长" << dKeptLen;
    // 20261120 ZJH 留下的太少（总长不到 40 像素）：不靠它建模
    if (dKeptLen < 40) {
        return {};
    }
    const HXLDCont hoKept = hoLong.SelectObj(htKeep).SmoothContoursXld(5);
    // 20261120 ZJH 自动时，留下的边自己定不住位置（只剩一段圆弧、一条直边，顺着滑）又没掩模，就不去：这时框里
    // 的花纹才是定位置的东西（13 号图圆角框：去了以后顺着圆弧滑开几十像素，不去 5 张全对）。掩了模说明人不想靠
    // 花纹（掩掉网纹的那组不去时滑开 15 像素，去了 0.04 像素），照样去
    if (bOnlyIfTextured) {
        const SlideCheck slideKept = slideCheck(hoKept, QPointF());
        const double dWeak = slideKept.dWeakRatio;
        const HRegion hoDomain = hoTrain.GetDomain();
        const bool bMasked = hoDomain.Area().D() < 0.97 * hoDomain.ShapeTrans("convex").Area().D();
        qCInfo(lcCore) << "轮廓匹配去碎边：留下的边最弱 / 最强" << dWeak << "，最弱方向上顶着的点"
                       << slideKept.dWeakPoints << "/" << slideKept.dAllPoints << (bMasked ? "，掩了模" : "");
        if (dWeak < s_dFilterSlideRatio && slideKept.dWeakPoints < s_dFilterSlidePoints && !bMasked) {
            // 20261121 ZJH 花纹得够密才定得住位置：每百万像素不到 s_dFilterAnchorPerMp 条碎边的（白底上零星的噪点、
            // 划痕），照原图建模也定不住，还换一张图就对不上——还是去，滑的事由训练完的提示说
            const double dBoxMp = static_cast<double>(nRow2 - nRow1 + 1) * static_cast<double>(nCol2 - nCol1 + 1) / 1e6;
            const double dPerMp = dBoxMp > 0 ? nRaw / dBoxMp : 0;
            if (nRaw < s_nFilterTooManyEdges && dPerMp >= s_dFilterAnchorPerMp) {
                qCInfo(lcCore) << "轮廓匹配去碎边：留下的边会滑，不去";
                // 20261122 ZJH 留下的主要边交出去
                if (pSliding) {
                    *pSliding = hoKept;
                }
                return {};
            }
            qCInfo(lcCore) << "轮廓匹配去碎边：留下的边可能会滑，但框里的边有" << nRaw << "条（每百万像素" << dPerMp
                           << "条），照原图建模" << (nRaw >= s_nFilterTooManyEdges ? "用不了" : "也定不住")
                           << "，还是去";
        }
    }
    return hoKept;
}

// 20261120 ZJH 噪声重时的“干净轮廓”：框里的边被噪声淹了（crosses：噪声约 5、明暗差约 16），直接拿图建模，模板几千个点
// 几乎全是噪声，换张图就找不回来。改成先强平滑、框里按 Otsu 分亮暗两类，贴着框边少的那类是件（背景大片贴着框边），
// 填洞、开运算去掉残留噪点，取边界平滑成轮廓，再去掉沿框边走的段（那是框的形状、掩模挖的洞，不是件的边）。
// 高噪声图按物体外形建模是 MVTec 的常用做法。分不出件、剩下的轮廓太短返回空（照常拿图建模）
// 20261120 ZJH bNoisy = false（图不噪、人指定按外形建模）：件那一类的各块都留（不到最大那块 2% 的不要）、
// 里面的洞也算轮廓（圆环、带孔的件），平滑轻一些
HXLDCont cleanContours(const HImage& hoTrain, bool bNoisy = true) {
    const HRegion hoBox = hoTrain.GetDomain();
    const HImage hoSmooth = hoTrain.GaussFilter(9).ReduceDomain(hoBox);  // 20261120 ZJH 9×9 高斯，噪声再压一档
    Hlong nThreshold = 0;
    const HRegion hoLight = hoSmooth.BinaryThreshold("max_separability", "light", &nThreshold);
    const HRegion hoDark = hoBox.Difference(hoLight);
    const HRegion hoBorder = hoBox.Boundary("inner");
    const double dBorderLen = std::max(1.0, static_cast<double>(hoBorder.Area().L()));
    HRegion hoObject;       // 20261120 ZJH 选出的件
    HRegion hoObjectClass;  // 20261120 ZJH 件所在的那一类（整类）
    double dBestTouch = 2;  // 20261120 ZJH 贴框边的比例（越小越像件）
    for (const HRegion& hoClass : {hoLight, hoDark}) {
        const HRegion hoParts = hoClass.Connection();
        // 20261120 ZJH 这一类空的：跳过
        if (hoParts.CountObj() == 0) {
            continue;
        }
        const HRegion hoMain = hoParts.SelectShapeStd("max_area", 70);  // 20261120 ZJH 每类只看最大的一块
        const double dTouch = static_cast<double>(hoMain.Intersection(hoBorder).Area().L()) / dBorderLen;
        if (dTouch < dBestTouch) {
            dBestTouch = dTouch;
            hoObject = hoMain;
            hoObjectClass = hoClass;
        }
    }
    // 20261120 ZJH 两类都空（框里一片平）
    if (dBestTouch > 1.5) {
        return {};
    }
    if (bNoisy) {
        hoObject = hoObject.FillUp().OpeningCircle(2.5);
    } else {
        const double dMainArea = static_cast<double>(hoObject.Area().L());
        hoObject = hoObjectClass.OpeningCircle(1.5)
                       .Connection()
                       .SelectShape("area", "and", std::max(16.0, 0.02 * dMainArea), 1e12)
                       .Union1();
    }
    // 20261120 ZJH 开运算后几乎不剩：分出来的是噪点
    if (hoObject.Area().L() < 16) {
        return {};
    }
    const HXLDCont hoSmoothLines =
        hoObject.GenContourRegionXld(bNoisy ? "border" : "border_holes").SmoothContoursXld(bNoisy ? 9 : 5);
    const HXLDCont hoClipped = hoBox.ErosionCircle(2.5)
                                   .IntersectionRegionContourXld(hoSmoothLines, "lines")
                                   .SelectContoursXld("contour_length", 5, 1e9, -0.5, 0.5);
    double dLen = 0;  // 20261120 ZJH 留下的总长
    if (hoClipped.CountObj() > 0) {
        const HTuple htLen = hoClipped.LengthXld();
        for (Hlong i = 0; i < htLen.Length(); ++i) {
            dLen += htLen[i].D();
        }
    }
    qCInfo(lcCore) << "轮廓匹配干净轮廓：阈值" << nThreshold << "，件贴框边" << dBestTouch << "，轮廓"
                   << hoClipped.CountObj() << "条、总长" << dLen;
    // 20261120 ZJH 太短（不到 40 像素）不靠它建模
    return dLen >= 40 ? hoClipped : HXLDCont();
}

// 20261120 ZJH 轮廓画成线状区域（各条按折线画，不闭合）。gen_region_contour_xld 会把开口的轮廓首尾连上，
// 窄带里就多出穿过网纹的直线弦
HRegion polylineRegion(const HXLDCont& hoLines) {
    HRegion hoAll;
    hoAll.GenEmptyRegion();
    for (Hlong i = 1; i <= hoLines.CountObj(); ++i) {
        HTuple htRows, htCols;
        hoLines.SelectObj(i).GetContourXld(&htRows, &htCols);
        HRegion hoLine;
        hoLine.GenRegionPolygon(htRows, htCols);
        hoAll = hoAll.ConcatObj(hoLine);
    }
    return hoAll.Union1();
}

// 20261120 ZJH 一次训练里“去碎边”筛出的主要边存一份：训练要用同一块训练区域建好几个模板（多一层、少一层、整圈的、
// 精简点的…），每建一个都重新提一遍边的话，大框有花纹时一遍就要一两秒
struct EdgeCache {
    bool bDone = false;
    QString strFilter;  // 20261120 ZJH 是按哪种「碎边」设置算的
    HXLDCont hoEdges;
    // 20261122 ZJH 对比度自动时 HALCON 在训练区域里反复试阈值，圆弧 1 那种 1300×1300 的框一次 3.6 秒，
    // 建模本身只要 0.4 秒；同一次训练里同一块区域算出来的值都一样，只算一次
    QString strContrastKey;  // 20261122 ZJH 算的是哪块区域、哪种黑白关系，空表示还没算
    HTuple htContrast;       // 20261122 ZJH [低, 高, 最短边长]
    HXLDCont hoSliding;      // 20261122 ZJH 自动去碎边因为“留下的边会滑”没去时留下的主要边（训练完提示往哪边扩框）
};

// 20261122 ZJH 对比度跨训练记住：调机时改一下参数就重训，训练图和框都没变，HALCON 定的对比度也不会变，
// 大框一次 3.6 秒不必再算。按“建模用的那块图（像素 + 区域形状）+ 角度范围 + 黑白关系”的摘要记，
// 图、框、掩模、预处理任一样变了摘要就不同，照常重算
namespace {
constexpr int s_nContrastMemoMax = 32;  // 20261122 ZJH 最多记几块（每块只有摘要和三个数）
struct ContrastMemo {
    QByteArray baKey;  // 20261122 ZJH 摘要
    HTuple htValue;    // 20261122 ZJH [低, 高, 最短边长]
};
std::mutex s_mtxContrastMemo;                // 20261122 ZJH 训练在后台线程跑，几个工具同时训练时护住下面的表
std::deque<ContrastMemo> s_deqContrastMemo;  // 20261122 ZJH 最近算过的，新的在后面

// 20261122 ZJH 建模那块图的摘要；图的像素类型不认识、取不了像素时返回空（不记）
QByteArray contrastKeyOf(const HImage& hoInput, const ModelSettings& s) try {
    QCryptographicHash hash(QCryptographicHash::Sha1);
    // 20261122 ZJH 区域形状：逐行的起止列
    HTuple htRow, htBegin, htEnd;
    hoInput.GetDomain().GetRegionRuns(&htRow, &htBegin, &htEnd);
    // 20261122 ZJH 逐段把行号、起止列写进摘要
    for (Hlong i = 0; i < htRow.Length(); ++i) {
        const Hlong arrRun[3] = {htRow[i].L(), htBegin[i].L(), htEnd[i].L()};
        hash.addData(QByteArrayView(reinterpret_cast<const char*>(arrRun), sizeof(arrRun)));
    }
    // 20261122 ZJH 像素：只取区域外接框里的（各通道）
    const HImage hoCrop = hoInput.CropDomain();
    const Hlong nChannels = hoCrop.CountChannels();
    // 20261122 ZJH 逐通道写像素
    for (Hlong c = 1; c <= nChannels; ++c) {
        HString hsType;
        Hlong nWidth = 0, nHeight = 0;
        const void* pData = hoCrop.AccessChannel(c).GetImagePointer1(&hsType, &nWidth, &nHeight);
        const std::string strType = hsType.Text();
        int nBytes = 0;  // 20261122 ZJH 每像素几个字节
        if (strType == "byte") {
            nBytes = 1;
        } else if (strType == "uint2" || strType == "int2") {
            nBytes = 2;
        } else if (strType == "real" || strType == "int4") {
            nBytes = 4;
        } else {
            return {};  // 20261122 ZJH 别的类型：不记，照常每次算
        }
        hash.addData(QByteArrayView(static_cast<const char*>(pData), nWidth * nHeight * nBytes));
    }
    // 20261122 ZJH 问 HALCON 时用到的其他参数
    hash.addData(QStringLiteral("%1|%2|%3")
                     .arg(s.strMetric)
                     .arg(s.dModelStart, 0, 'g', 17)
                     .arg(s.dModelExtent, 0, 'g', 17)
                     .toUtf8());
    return hash.result();
} catch (const HException&) {
    return {};  // 20261122 ZJH 取不了：不记
}
}  // namespace

// 20261120 ZJH 模板：形状（不缩放 / 同比 / 横纵分别）或灰度（NCC），对外一个样子
class ShapeMatcher {
public:
    QString strMethod = s_strShape;             // 20261120 ZJH 形状 / 灰度
    QString strScale = QStringLiteral("none");  // 20261120 ZJH 形状模板的缩放方式
    ModelSettings settings;                     // 20261120 ZJH 建模时的参数（查找的缩放范围要用）
    // 20261120 ZJH 形状模板；20261121 ZJH 改成共享：只差找的时候用几层的几个 ShapeMatcher 共用一个建好的模板（见 withLevels）
    std::shared_ptr<HShapeModel> pShape;
    // 20261121 ZJH 找的时候用模板的前几层（0 = 建了几层用几层）。HALCON 找的时候可以只用前几层，效果和少建几层的模板一样，
    // 训练里试层数就不用每试一种重建一次（圆弧框建一个模板 2~4 秒，挑层数、减层复核、自动优化重建好几次，训练 20~27 秒）
    Hlong nLevelsUse = 0;
    std::unique_ptr<HNCCModel> pNcc;  // 20261120 ZJH 灰度模板
    bool bFromEdges = false;          // 20261120 ZJH 这次是用去碎边后的轮廓（或干净轮廓）建的
    bool bClean = false;              // 20261120 ZJH 这次是用噪声重时的干净轮廓建的
    bool bOutline = false;            // 20261120 ZJH 这次是按件的外形（生成的轮廓）建的，不管噪不噪
    HRegion hoBand;                   // 20261120 ZJH 去碎边时主要边的窄带（灰度模板也只取这里）

    // 20261120 ZJH 结果图上画的轮廓：模板第 1 层的轮廓里只留够长的（框里有网纹时碎边几十万条，全画要 400 ms、
    // 界面也卡）；第一次用时筛一次留着
    const HXLDCont& displayContours() const {
        if (!m_bDisplayReady) {
            const HXLDCont hoAll = pShape->GetShapeModelContours(1);
            m_hoDisplay = hoAll.SelectContoursXld("contour_length", s_dMinDrawLength, 1e9, -0.5, 0.5);
            // 20261120 ZJH 一条都不够长（很小的标记）：全画
            if (m_hoDisplay.CountObj() == 0) {
                m_hoDisplay = hoAll;
            }
            m_bDisplayReady = true;
        }
        return m_hoDisplay;
    }

    // 20261120 ZJH 建模；nLevels 0 = 自动。失败抛 HException
    // 20261120 ZJH pEdgeCache：同一块训练区域反复建模时传同一个，主要边只提一次
    void create(const HImage& hoTrain, const ModelSettings& s, int nLevels, EdgeCache* pEdgeCache = nullptr) {
        settings = s;
        strMethod = s.strMethod;
        strScale = s.strScale;
        if (strMethod == s_strNcc) {
            pNcc = std::make_unique<HNCCModel>();
            pNcc->CreateNccModel(hoTrain, autoOr(nLevels), s.dModelStart, s.dModelExtent, HTuple("auto"),
                                 HString(s.strMetric.toStdString().c_str()));
            return;
        }
        HTuple htContrast("auto");  // 20261120 ZJH 对比度：0 自动；只填高的就一个值；高低都填是 [低, 高]
        if (s.nContrastHigh > 0) {
            htContrast = s.nContrastLow > 0
                             ? HTuple(static_cast<Hlong>(s.nContrastLow)).Append(static_cast<Hlong>(s.nContrastHigh))
                             : HTuple(static_cast<Hlong>(s.nContrastHigh));
        }
        const HString hsMetric(s.strMetric.toStdString().c_str());
        // 20261122 ZJH 对比度自动时先问 HALCON 它会定成多少（和建模时自己定的完全一样：圆弧 1 训练框
        // 低 79、高 140、最短 6，给定这三个值建出的模板同样 2 层、43877 个轮廓点），记进本次训练的缓存，
        // 后面重建（试层数、自动优化）直接给定。strArea：建模用的是哪块区域（窄带 / 整个训练区域）
        const auto contrastFor = [&](const HImage& hoInput, const QString& strArea) -> HTuple {
            // 20261122 ZJH 用户自己填了对比度，或者没有缓存（运行时、单独建的模板）：照原样
            if (s.nContrastHigh > 0 || !pEdgeCache) {
                return htContrast;
            }
            const QString strKey = strArea + QLatin1Char('|') + s.strMetric;
            // 20261122 ZJH 这块区域算过了
            if (pEdgeCache->strContrastKey == strKey) {
                return pEdgeCache->htContrast;
            }
            // 20261122 ZJH 以前的训练算过同一块图（重训、改了别的参数再训）：直接用
            const QByteArray baMemoKey = contrastKeyOf(hoInput, s);
            if (!baMemoKey.isEmpty()) {
                const std::lock_guard<std::mutex> lock(s_mtxContrastMemo);
                // 20261122 ZJH 从新往旧找
                for (auto it = s_deqContrastMemo.rbegin(); it != s_deqContrastMemo.rend(); ++it) {
                    if (it->baKey == baMemoKey) {
                        qCInfo(lcCore) << "轮廓匹配训练：对比度用上次训练算的" << it->htValue.ToString().Text();
                        pEdgeCache->strContrastKey = strKey;
                        pEdgeCache->htContrast = it->htValue;
                        return pEdgeCache->htContrast;
                    }
                }
            }
            QElapsedTimer timerAsk;  // 20261122 ZJH 问一次多久（日志里看）
            timerAsk.start();
            HTuple htName, htValue;
            try {
                HalconCpp::DetermineShapeModelParams(hoInput, "auto", s.dModelStart, s.dModelExtent, 0.9, 1.1, "auto",
                                                     hsMetric, "auto", "auto", "all", &htName, &htValue);
            } catch (const HException&) {
                return htContrast;  // 20261122 ZJH 问不出来：建模时让 HALCON 自己定
            }
            Hlong nLow = -1, nHigh = -1, nSize = -1;  // 20261122 ZJH -1 = 没给
            // 20261122 ZJH 按名字取三个值
            for (Hlong i = 0; i < htName.Length() && i < htValue.Length(); ++i) {
                const std::string strName = htName[i].S().Text();
                if (strName == "contrast_low") {
                    nLow = htValue[i].L();
                } else if (strName == "contrast_high") {
                    nHigh = htValue[i].L();
                } else if (strName == "min_size") {
                    nSize = htValue[i].L();
                }
            }
            // 20261122 ZJH 缺哪个就不缓存，照旧自动
            if (nLow < 0 || nHigh < 0 || nSize < 0) {
                return htContrast;
            }
            pEdgeCache->strContrastKey = strKey;
            pEdgeCache->htContrast = HTuple(nLow).Append(nHigh).Append(nSize);
            qCInfo(lcCore) << "轮廓匹配训练：对比度问 HALCON" << pEdgeCache->htContrast.ToString().Text()
                           << timerAsk.elapsed() << "ms";
            // 20261122 ZJH 记下来给以后的训练用；满了丢最旧的
            if (!baMemoKey.isEmpty()) {
                const std::lock_guard<std::mutex> lock(s_mtxContrastMemo);
                s_deqContrastMemo.push_back({baMemoKey, pEdgeCache->htContrast});
                // 20261122 ZJH 超过上限
                if (s_deqContrastMemo.size() > static_cast<size_t>(s_nContrastMemoMax)) {
                    s_deqContrastMemo.pop_front();
                }
            }
            return pEdgeCache->htContrast;
        };
        pShape = std::make_shared<HShapeModel>();
        // 20261120 ZJH 按件的外形建模（噪声重、去噪平滑了时自动这样做；也可以指定总是这样），不缩放、同比缩放、
        // 横竖各自缩放都一样
        if (s.strModelFrom == QStringLiteral("outline") ||
            (s.strModelFrom == QStringLiteral("auto") && s.dSmooth > 0)) {
            if (createFromCleanContours(hoTrain, s, nLevels)) {
                return;
            }
            pShape = std::make_shared<HShapeModel>();
        }
        if (strScale == QStringLiteral("iso")) {
            pShape->CreateScaledShapeModel(hoTrain, autoOr(nLevels), s.dModelStart, s.dModelExtent, HTuple("auto"),
                                           s.dScaleMin, s.dScaleMax, HTuple("auto"),
                                           HTuple(s.strOptimization.toStdString().c_str()), hsMetric,
                                           contrastFor(hoTrain, QStringLiteral("full")), autoOr(s.nMinContrast));
        } else if (strScale == QStringLiteral("aniso")) {
            pShape->CreateAnisoShapeModel(hoTrain, autoOr(nLevels), s.dModelStart, s.dModelExtent, HTuple("auto"),
                                          s.dRowMin, s.dRowMax, HTuple("auto"), s.dColMin, s.dColMax, HTuple("auto"),
                                          HTuple(s.strOptimization.toStdString().c_str()), hsMetric,
                                          contrastFor(hoTrain, QStringLiteral("full")), autoOr(s.nMinContrast));
        } else {
            // 20261120 ZJH 去碎边（只做不缩放的）：筛出的主要边各向外扩 2.5 像素做成窄带，只在窄带里用原图建模——
            // 网纹、字符碎边不在带里进不了模板，亮暗关系原图自带。不用 XLD 建模：XLD 模板要补设极性
            // （set_shape_model_metric），大框（几万个轮廓点、整圈角度）补一次要四分钟
            HXLDCont hoEdges;
            if (s.strEdgeFilter != QStringLiteral("none")) {
                if (pEdgeCache && pEdgeCache->bDone && pEdgeCache->strFilter == s.strEdgeFilter) {
                    hoEdges = pEdgeCache->hoEdges;
                } else {
                    hoEdges = filteredEdges(hoTrain, s.strEdgeFilter == QStringLiteral("auto"),
                                            pEdgeCache ? &pEdgeCache->hoSliding : nullptr);
                    if (pEdgeCache) {
                        pEdgeCache->bDone = true;
                        pEdgeCache->strFilter = s.strEdgeFilter;
                        pEdgeCache->hoEdges = hoEdges;
                    }
                }
            }
            if (hoEdges.IsInitialized() && hoEdges.CountObj() > 0) {
                hoBand = polylineRegion(hoEdges).DilationCircle(2.5).Intersection(hoTrain.GetDomain());
                const HImage hoBandImage = hoTrain.ReduceDomain(hoBand);  // 20261122 ZJH 只留窄带的训练图
                pShape->CreateShapeModel(hoBandImage, autoOr(nLevels), s.dModelStart, s.dModelExtent, HTuple("auto"),
                                         HTuple(s.strOptimization.toStdString().c_str()), hsMetric,
                                         contrastFor(hoBandImage, QStringLiteral("band:") + s.strEdgeFilter),
                                         autoOr(s.nMinContrast));
                bFromEdges = true;
                return;
            }
            bFromEdges = false;
            pShape->CreateShapeModel(hoTrain, autoOr(nLevels), s.dModelStart, s.dModelExtent, HTuple("auto"),
                                     HTuple(s.strOptimization.toStdString().c_str()), hsMetric,
                                     contrastFor(hoTrain, QStringLiteral("full")), autoOr(s.nMinContrast));
        }
    }

    // 20261120 ZJH 噪声重时按件的外形建模（XLD）：轮廓来自 cleanContours，极性（亮暗哪边）按训练图补上；
    // 噪声门限：没拉伸时 2（平滑后边的梯度只剩几个灰度级，门限高了找的时候边全被当成噪声），拉伸了跟着倍数走
    // （crosses 那组拉 4 倍：门限 3 时真十字 0.90 以上但满图候选、带缩放找一次 2 秒；4 时 0.81 以上、1 秒；
    // 5 时掉到 0.66）。
    // 返回: 建成了没有（分不出件、训练图上量不了极性返回 false，调用方照常拿图建模）
    bool createFromCleanContours(const HImage& hoTrain, const ModelSettings& s, int nLevels) {
        const bool bNoisy = s.dSmooth > 0;  // 20261120 ZJH 图噪声重（平滑过）
        const HXLDCont hoClean = cleanContours(hoTrain, bNoisy);
        if (!hoClean.IsInitialized() || hoClean.CountObj() == 0) {
            return false;
        }
        double dRowC = 0, dColC = 0;  // 20261120 ZJH 训练区域重心：轮廓先挪到它附近再建模
        hoTrain.GetDomain().AreaCenter(&dRowC, &dColC);
        HHomMat2D hoToModel;
        hoToModel = hoToModel.HomMat2dTranslate(-dRowC, -dColC);
        const HXLDCont hoModelCont = hoClean.AffineTransContourXld(hoToModel);
        const bool bLocal = s.strMetric == QStringLiteral("ignore_local_polarity");
        Hlong nMinContrast =
            s.nMinContrast > 0 ? s.nMinContrast : std::max<Hlong>(2, static_cast<Hlong>(std::lround(s.dGain)));
        // 20261120 ZJH 图不噪时噪声门限让 HALCON 按训练区域估（用轮廓建模没有图，它自己估不了）
        if (!bNoisy && s.nMinContrast <= 0) {
            nMinContrast = 5;
            try {
                HTuple htName, htValue;
                HalconCpp::DetermineShapeModelParams(hoTrain, "auto", 0.0, 6.28, 0.9, 1.1, "auto", "use_polarity",
                                                     "auto", "auto", "min_contrast", &htName, &htValue);
                if (htValue.Length() > 0) {
                    nMinContrast = std::max<Hlong>(2, htValue[0].L());
                }
            } catch (const HException&) {
                // 20261120 ZJH 估不了就用 5
            }
        }
        const HTuple htOptimization(s.strOptimization.toStdString().c_str());
        const bool bIso = strScale == QStringLiteral("iso"), bAniso = strScale == QStringLiteral("aniso");
        if (bIso) {
            pShape->CreateScaledShapeModelXld(hoModelCont, autoOr(nLevels), s.dModelStart, s.dModelExtent,
                                              HTuple("auto"), s.dScaleMin, s.dScaleMax, HTuple("auto"), htOptimization,
                                              "ignore_local_polarity", nMinContrast);
        } else if (bAniso) {
            pShape->CreateAnisoShapeModelXld(hoModelCont, autoOr(nLevels), s.dModelStart, s.dModelExtent,
                                             HTuple("auto"), s.dRowMin, s.dRowMax, HTuple("auto"), s.dColMin, s.dColMax,
                                             HTuple("auto"), htOptimization, "ignore_local_polarity", nMinContrast);
        } else {
            pShape->CreateShapeModelXld(hoModelCont, autoOr(nLevels), s.dModelStart, s.dModelExtent, HTuple("auto"),
                                        htOptimization, "ignore_local_polarity", nMinContrast);
        }
        // 20261120 ZJH 极性从训练图上量。HALCON 用轮廓建模时原点取轮廓自己的中心，不是给的坐标原点，所以先按
        // “不管极性”在训练区域里找到模板实际摆在哪（缩放的只在 1 倍附近找），再按这个位姿量；找不到就不用干净轮廓
        if (!bLocal) {
            HTuple htRow, htCol, htAngle, htScore, htScaleR(1.0), htScaleC(1.0);
            const HTuple htSub("least_squares");
            if (bIso) {
                pShape->FindScaledShapeModel(hoTrain, -0.05, 0.1, std::max(s.dScaleMin, 0.97),
                                             std::min(s.dScaleMax, 1.03), HTuple(0.2), 1, 0.5, htSub, HTuple(0), 0.5,
                                             &htRow, &htCol, &htAngle, &htScaleR, &htScore);
                htScaleC = htScaleR;
            } else if (bAniso) {
                pShape->FindAnisoShapeModel(hoTrain, -0.05, 0.1, std::max(s.dRowMin, 0.97), std::min(s.dRowMax, 1.03),
                                            std::max(s.dColMin, 0.97), std::min(s.dColMax, 1.03), HTuple(0.2), 1, 0.5,
                                            htSub, HTuple(0), 0.5, &htRow, &htCol, &htAngle, &htScaleR, &htScaleC,
                                            &htScore);
            } else {
                pShape->FindShapeModel(hoTrain, -0.05, 0.1, 0.2, 1, 0.5, "least_squares", 0, 0.5, &htRow, &htCol,
                                       &htAngle, &htScore);
            }
            if (htScore.Length() == 0) {
                qCInfo(lcCore) << "轮廓匹配干净轮廓：训练图上量不了极性，不用";
                return false;
            }
            HHomMat2D hoToImage;
            hoToImage = hoToImage.HomMat2dScale(htScaleR.D(), htScaleC.D(), 0.0, 0.0)
                            .HomMat2dRotate(htAngle.D(), 0, 0)
                            .HomMat2dTranslate(htRow.D(), htCol.D());
            pShape->SetShapeModelMetric(hoTrain.FullDomain(), hoToImage, s.strMetric.toStdString().c_str());
        }
        hoBand = polylineRegion(hoClean).DilationCircle(2.5).Intersection(hoTrain.GetDomain());
        bFromEdges = true;
        bClean = bNoisy;  // 20261120 ZJH bClean 说的是“噪声重、按外形建的”（灰度靠不住、分数门槛另算）
        bOutline = true;
        return true;
    }

    // 20261120 ZJH 找；没找到返回空表。
    // 交给 HALCON 的个数有讲究：个数给小了，HALCON 在金字塔上层按粗分数提前淘汰候选——图里有十几个长得像的东西时，
    // 真的那个（最终分数 1.00）在上层排不进前几名，被扔掉，返回的全是像它的（表圈双刻线那组：给 64 个以内 177 张
    // 只对 150 张，给 0 即“全部”对 172 张，耗时一样 15 ms）。但也不能一律给 0：很短的横线模板、黑白局部会反时，
    // 2000 万像素的图里候选成千上万，找全部一次十几秒（用户方案里 1mark 那个工具训练直接超时）。
    // 所以：f.bAll（训练时在训练图上实测过“找全部”不慢才置上）时先找全部，给 f.dAllBudgetMs 毫秒，超了退回只要
    // f.nMatches 个；没置就只要 f.nMatches 个（和以前一样）
    QList<Match> find(const HImage& hoImage, const FindSettings& f) const {
        QList<Match> listMatches;
        m_bLastAll = false;
        QElapsedTimer timerAll;  // 20261121 ZJH 找全部花了多久（退回有限个时只给剩下的时间）
        timerAll.start();
        if (f.bAll) {
            const Hlong nBudget = static_cast<Hlong>(std::max(1.0, f.dAllBudgetMs));
            applyTimeout(m_nTimeoutMs > 0 ? std::min(m_nTimeoutMs, nBudget) : nBudget);
            try {
                listMatches = findRaw(hoImage, f, 0);
                m_bLastAll = true;
                applyTimeout(m_nTimeoutMs);
            } catch (const HException& ex) {
                applyTimeout(m_nTimeoutMs);
                // 20261120 ZJH 只有超时才退回；别的错照常抛
                if (ex.ErrorCode() != H_ERR_TIMEOUT) {
                    throw;
                }
            }
        }
        if (!m_bLastAll) {
            // 20261121 ZJH 调用方设了时限：找全部超时退回有限个时只给剩下的（原来又给一整份，圆弧框设 237 ms 实际找了 650 ms）；
            // 剩下的不到 1 毫秒也给 1 毫秒，让 HALCON 按超时报出来。找完把时限改回去
            const bool bShorten = f.bAll && m_nTimeoutMs > 0;
            if (bShorten) {
                applyTimeout(std::max<Hlong>(1, m_nTimeoutMs - static_cast<Hlong>(timerAll.elapsed())));
            }
            try {
                // 20261121 ZJH 退回有限个时交给 HALCON 的个数不超过 f.nFallback（非 0 时）：为灰度救回多留的候选只在
                // “找全部”时不花钱，交给 HALCON 32 个比 8 个慢得多
                listMatches = findRaw(hoImage, f, f.nFallback > 0 ? std::min(f.nFallback, f.nMatches) : f.nMatches);
            } catch (const HException&) {
                if (bShorten) {
                    applyTimeout(m_nTimeoutMs);
                }
                throw;
            }
            if (bShorten) {
                applyTimeout(m_nTimeoutMs);
            }
        }
        // 20261120 ZJH 按分数从高到低，只留前 f.nMatches 个（0 = 全留）
        std::stable_sort(listMatches.begin(), listMatches.end(),
                         [](const Match& a, const Match& b) { return a.dScore > b.dScore; });
        if (f.nMatches > 0 && listMatches.size() > f.nMatches) {
            listMatches.resize(f.nMatches);
        }
        return listMatches;
    }
    // 20261120 ZJH 上一次 find 是不是按“找全部”找完的（没超预算）
    bool lastWasAll() const { return m_bLastAll; }

    // 20261120 ZJH 调一次 HALCON：nHalconMatches 是交给它的个数（0 = 全部）
    QList<Match> findRaw(const HImage& hoImage, const FindSettings& f, Hlong nHalconMatches) const {
        QList<Match> listMatches;
        HTuple htRow, htCol, htAngle, htScore, htScaleR, htScaleC;
        // 20261120 ZJH 亚像素档；允许形变时后面跟一项 'max_deformation N'
        HTuple hsSub(f.strSubPixel.toStdString().c_str());
        if (f.nMaxDeformation > 0) {
            hsSub.Append(HTuple(QStringLiteral("max_deformation %1").arg(f.nMaxDeformation).toStdString().c_str()));
        }
        // 20261121 ZJH 这次找用几层：调用方指定的优先，否则用这个模板定下的
        const Hlong nUse = f.nLevelsUse > 0 ? f.nLevelsUse : nLevelsUse;
        if (pNcc) {
            // 20261120 ZJH 灰度模板的亚像素只有开 / 关
            pNcc->FindNccModel(hoImage, f.dAngleStart, f.dAngleExtent, f.dMinScore, nHalconMatches, f.dOverlap,
                               HString(f.strSubPixel == QStringLiteral("none") ? "false" : "true"), Hlong(0), &htRow,
                               &htCol, &htAngle, &htScore);
        } else if (strScale == QStringLiteral("iso")) {
            pShape->FindScaledShapeModel(hoImage, f.dAngleStart, f.dAngleExtent, settings.dScaleMin, settings.dScaleMax,
                                         HTuple(f.dMinScore), nHalconMatches, f.dOverlap, hsSub, HTuple(nUse),
                                         f.dGreediness, &htRow, &htCol, &htAngle, &htScaleR, &htScore);
            htScaleC = htScaleR;
        } else if (strScale == QStringLiteral("aniso")) {
            pShape->FindAnisoShapeModel(hoImage, f.dAngleStart, f.dAngleExtent, settings.dRowMin, settings.dRowMax,
                                        settings.dColMin, settings.dColMax, HTuple(f.dMinScore), nHalconMatches,
                                        f.dOverlap, hsSub, HTuple(nUse), f.dGreediness, &htRow, &htCol, &htAngle,
                                        &htScaleR, &htScaleC, &htScore);
        } else {
            pShape->FindShapeModel(hoImage, f.dAngleStart, f.dAngleExtent, HTuple(f.dMinScore), nHalconMatches,
                                   f.dOverlap, hsSub, HTuple(nUse), f.dGreediness, &htRow, &htCol, &htAngle, &htScore);
        }
        for (Hlong i = 0; i < htScore.Length(); ++i) {
            Match m;
            m.dRow = htRow[i].D();
            m.dCol = htCol[i].D();
            m.dAngle = htAngle[i].D();
            m.dScore = htScore[i].D();
            m.dScaleR = htScaleR.Length() > i ? htScaleR[i].D() : 1.0;
            m.dScaleC = htScaleC.Length() > i ? htScaleC[i].D() : 1.0;
            listMatches.append(m);
        }
        return listMatches;
    }

    // 20261120 ZJH 金字塔层数（找的时候用几层，见 nLevelsUse）；pMinContrast 非空时顺带给出最低对比度（只有形状模板有）
    Hlong levels(Hlong* pMinContrast = nullptr) const {
        const Hlong nBuilt = builtLevels(pMinContrast);
        return nLevelsUse > 0 ? std::min(nLevelsUse, nBuilt) : nBuilt;
    }
    // 20261121 ZJH 模板实际建了几层
    Hlong builtLevels(Hlong* pMinContrast = nullptr) const {
        if (pNcc) {
            double dStart = 0, dExtent = 0, dStep = 0;
            HString hsMetric;
            return pNcc->GetNccModelParams(&dStart, &dExtent, &dStep, &hsMetric);
        }
        double dStart = 0, dExtent = 0, dStep = 0;
        HTuple htScaleMin, htScaleMax, htScaleStep;
        HString hsMetric;
        Hlong nMinContrast = 0;
        const HTuple htLevels = pShape->GetShapeModelParams(&dStart, &dExtent, &dStep, &htScaleMin, &htScaleMax,
                                                            &htScaleStep, &hsMetric, &nMinContrast);
        if (pMinContrast) {
            *pMinContrast = nMinContrast;
        }
        return htLevels.L();
    }

    // 20261120 ZJH 顶层轮廓点数（只有形状模板有；灰度模板返回 0）
    Hlong topLevelPoints(Hlong nLevels) const {
        if (!pShape) {
            return 0;
        }
        const HXLDCont hoTop = pShape->GetShapeModelContours(nLevels);
        Hlong nPoints = 0;
        for (Hlong i = 1; i <= hoTop.CountObj(); ++i) {
            HTuple htRows, htCols;
            hoTop.SelectObj(i).GetContourXld(&htRows, &htCols);
            nPoints += htRows.Length();
        }
        return nPoints;
    }

    // 20261120 ZJH 超时（毫秒；−1 不限）
    void setTimeout(Hlong nMs) const {
        m_nTimeoutMs = nMs;  // 20261120 ZJH 记下来：find 里“找全部”临时改短后要改回它
        applyTimeout(nMs);
    }
    // 20261120 ZJH 把超时设到模板上；nMs <= 0 表示不限
    void applyTimeout(Hlong nMs) const {
        const HTuple htValue = nMs > 0 ? HTuple(nMs) : HTuple("false");
        if (pNcc) {
            pNcc->SetNccModelParam(HTuple("timeout"), htValue);
        } else {
            pShape->SetShapeModelParam(HTuple("timeout"), htValue);
        }
    }
    // 20261120 ZJH 最低对比度（只有形状模板有）
    void setMinContrast(Hlong nValue) const {
        if (pShape) {
            pShape->SetShapeModelParam("min_contrast", nValue);
        }
    }

    QString ext() const { return pNcc ? s_strNccExt : s_strShapeExt; }  // 20261120 ZJH 模板文件扩展名

    // 20261121 ZJH 同一个建好的形状模板，找的时候只用前 nLevels 层（不重建，共用模板；超时、最低对比度这些模板上的
    // 设置也是共用的，各自找之前照常设）。nLevels 比建了的多时按建了的
    std::unique_ptr<ShapeMatcher> withLevels(Hlong nLevels) const {
        auto pCopy = std::make_unique<ShapeMatcher>();
        pCopy->strMethod = strMethod;
        pCopy->strScale = strScale;
        pCopy->settings = settings;
        pCopy->pShape = pShape;
        pCopy->bFromEdges = bFromEdges;
        pCopy->bClean = bClean;
        pCopy->bOutline = bOutline;
        pCopy->hoBand = hoBand;
        pCopy->nLevelsUse = std::min(nLevels, builtLevels());
        return pCopy;
    }

    // 20261120 ZJH 存成字节
    QByteArray serialize() const {
        Hlong nSize = 0;
        const HSerializedItem hoItem = pNcc ? pNcc->SerializeNccModel() : pShape->SerializeShapeModel();
        const void* pData = hoItem.GetSerializedItemPtr(&nSize);
        return QByteArray(static_cast<const char*>(pData), static_cast<qsizetype>(nSize));
    }

    // 20261120 ZJH 从字节读回（拷贝一份给 HALCON）
    void deserialize(const QString& strKind, const QByteArray& baModel, const ModelSettings& s) {
        settings = s;
        strMethod = strKind;
        strScale = s.strScale;
        const HSerializedItem hoItem(const_cast<char*>(baModel.constData()), baModel.size(), "true");
        if (strKind == s_strNcc) {
            pNcc = std::make_unique<HNCCModel>();
            pNcc->DeserializeNccModel(hoItem);
        } else {
            pShape = std::make_shared<HShapeModel>();
            pShape->DeserializeShapeModel(hoItem);
        }
    }

private:
    mutable HXLDCont m_hoDisplay;          // 20261120 ZJH 筛过的画图轮廓
    mutable bool m_bDisplayReady = false;  // 20261120 ZJH 筛过了没有
    mutable Hlong m_nTimeoutMs = 0;        // 20261120 ZJH 调用方设的超时（0 = 没设）
    mutable bool m_bLastAll = false;       // 20261120 ZJH 上一次 find 是不是按“找全部”找完的
};

namespace {

// 20261119 ZJH 修正 HALCON 的半像素转心偏差：找到的参考点相当于绕偏了 (0.5, 0.5) 像素的点变换
// （图像变换按像素角点、亚像素坐标按像素中心，两套约定差半像素），偏差 = −(A − I)·(0.5, 0.5)，A 是转角加缩放，
// 补回这一项（见待确认 23）
QPointF correctedRef(const Match& m) {
    const double dCosA = std::cos(m.dAngle);
    const double dSinA = std::sin(m.dAngle);
    const double dU = 0.5 * m.dScaleC;  // 20261120 ZJH 缩放后的半像素（x 向）
    const double dV = 0.5 * m.dScaleR;  // 20261120 ZJH 缩放后的半像素（y 向）
    return {m.dCol + (dU * dCosA + dV * dSinA - 0.5), m.dRow + (-dU * dSinA + dV * dCosA - 0.5)};
}

// 20261120 ZJH 局部点（相对参考点、训练时的方向）按找到的缩放、角度变到图上
QPointF mapLocal(const QPointF& ptRef, double dAngleRad, double dScaleC, double dScaleR, const QPointF& ptLocal) {
    return poseToImage(Pose2D{ptRef.x(), ptRef.y(), dAngleRad / s_dDegToRad},
                       QPointF(ptLocal.x() * dScaleC, ptLocal.y() * dScaleR));
}

// 20261119 ZJH 训练图上找一次的结果
struct TrialFind {
    bool bFound = false;
    Match match;
    double dMs = 0;
};
// 20261120 ZJH 参数 ptPrefer：训练框中心（列、行）。图里有几个一样的件时，取离框最近的那个，不取分数最高的——
// 不然参考点会落到别的件上，以后每次都偏一个件距还报 OK；离框中心超过 dMaxDist 的不算
TrialFind trialFind(const ShapeMatcher& matcher, const HImage& hoImage, const ModelSettings& s, const QPointF& ptPrefer,
                    double dMaxDist) {
    TrialFind trial;
    QElapsedTimer timer;
    timer.start();
    FindSettings f;
    f.dAngleStart = s.dModelStart;  // 20261120 ZJH 训练图上找自己：用模板的整个角度范围（含 0°）
    f.dAngleExtent = s.dModelExtent;
    f.nMatches = 4;
    // 20261120 ZJH 噪声重、按件的外形建的模板：理想轮廓对带噪的图，自己找自己也只有 0.4~0.8 分
    if (matcher.bClean) {
        f.dMinScore = 0.3;
    }
    // 20261120 ZJH 取离框最近的那个（离框中心超过 dMaxDist 的不算）
    const auto pickNearest = [&](const QList<Match>& listMatches) {
        double dBest = dMaxDist;  // 20261120 ZJH 目前最近的距离
        for (const Match& m : listMatches) {
            const double dDist = std::hypot(m.dCol - ptPrefer.x(), m.dRow - ptPrefer.y());
            if (dDist <= dBest) {
                dBest = dDist;
                trial.bFound = true;
                trial.match = m;
            }
        }
    };
    pickNearest(matcher.find(hoImage, f));
    trial.dMs = timer.nsecsElapsed() / 1e6;  // 20261124 ZJH 用时只算这一次（训练按它判断找一次有多慢）
    // 20261124 ZJH 一图多件时训练图上一样的件有七八个、分数都是 1.0，HALCON 给的 4 个里可能没有训练框里那件
    // （4024×3036 上 8 件实测训练报“找不回自己”）：这时再要 100 个。不一上来就要 100 个——分数低的候选里离框更近的会
    // 抢掉真的那个（8mm 三圆软件里的框 180 那组实测 6/6 掉到 2/6）
    if (!trial.bFound) {
        f.nMatches = 100;
        pickNearest(matcher.find(hoImage, f));
    }
    return trial;
}

// 20261120 ZJH 方向核对：在一个件的原地（参考点周围 dHalf 以内）让模板把各个角度都试一遍，
// dSame = 这个角度附近（差 10° 以内）的最高分，dOther = 转开 10° 以上的最高分（没有返回 −1）。
// 靠一小块东西定方向的件（圆环上的箭头）：有那块东西时 dSame 比 dOther 高出一截，没有时两者一样
struct TurnScores {
    double dSame = -1;
    double dOther = -1;
};

// 20261121 ZJH 试过先把件周围裁一小块再找（省掉整图建金字塔的十来毫秒）：裁块上 HALCON 搜得更全，工mark 转 180° 的
// 那个摆法也被找出来（0.99 对 0.99），训练时就记成“方向靠一小块东西定”，运行时 5 张拒掉 2 张——撤了，照旧在整图上
// 划一小块搜
TurnScores turnScores(const ShapeMatcher& matcher, const HImage& hoImage, const ModelSettings& s, double dRow,
                      double dCol, double dAngle, double dMinScore, double dHalf) {
    HRegion hoNear;
    hoNear.GenRectangle1(dRow - dHalf, dCol - dHalf, dRow + dHalf, dCol + dHalf);
    // 20261120 ZJH 整个角度范围一次找完再按角度分。试过把角度范围切成几段分别找：HALCON 只在金字塔顶层卡角度范围，
    // 层数多时原来那个角度的件在“避开它的那一段”里照样被找回来，分不出来
    FindSettings f;
    f.dAngleStart = s.dModelStart;
    f.dAngleExtent = s.dModelExtent;
    // 20261121 ZJH 交给 HALCON 的最低分数不超过 0.5，找完再按 dMinScore 筛（给高了上层就把别的角度淘汰掉，
    // 同一个件训练时回得来、运行时回不来，方向核对就乱报）
    f.dMinScore = std::min(0.5, dMinScore);
    f.nMatches = 64;
    f.dOverlap = 1.0;  // 20261120 ZJH 同一处不同角度的都要
    f.strSubPixel = QStringLiteral("none");
    TurnScores scores;
    for (const Match& m : matcher.find(hoImage.ReduceDomain(hoNear.Intersection(hoImage.GetDomain())), f)) {
        if (m.dScore < dMinScore) {
            continue;
        }
        const double dDeg = std::abs(std::remainder((m.dAngle - dAngle) / s_dDegToRad, 360.0));
        double& dSlot = dDeg <= 10 ? scores.dSame : scores.dOther;
        dSlot = std::max(dSlot, m.dScore);
    }
    return scores;
}

// 20261119 ZJH 错位副本复核：把训练图挪半个顶层格子（2^(层数-1)/2 像素）再找，还能在挪过去的地方找到才算稳。
// 层数多了顶层格子粗，原图上找得回、挪一点就丢的模板，在生产图上会时找时丢
bool survivesMisaligned(const ShapeMatcher& matcher, const HImage& hoImage, const ModelSettings& s, Hlong nLevels,
                        const TrialFind& ref) {
    const double dShift = std::ldexp(1.0, static_cast<int>(nLevels) - 1) / 2;  // 20261119 ZJH 半个顶层格子
    HHomMat2D hoHom;
    hoHom = hoHom.HomMat2dTranslate(dShift, dShift);
    const HImage hoShifted = hoImage.AffineTransImage(hoHom, "bilinear", "false");
    const TrialFind moved =
        trialFind(matcher, hoShifted, s, QPointF(ref.match.dCol + dShift, ref.match.dRow + dShift), 4.0);
    return moved.bFound &&
           std::hypot(moved.match.dRow - ref.match.dRow - dShift, moved.match.dCol - ref.match.dCol - dShift) <= 1.0 &&
           moved.match.dScore >= 0.85 * ref.match.dScore;
}

// 20261120 ZJH 自动优化的验证样本：训练框周围裁一块，绕框中心转到生产角度范围里的几个角度、再挪一点；
// 记下参考点应该落在哪、角度应该是多少
struct TuneSample {
    HImage hoImage;
    QPointF ptExpect;   // 20261120 ZJH 参考点应在的位置（样本图坐标，列、行）
    double dAngle = 0;  // 20261120 ZJH 应找到的角度（弧度）
};

QList<TuneSample> tuneSamples(const HImage& hoImage, double dBoxX, double dBoxY, double dBoxW, double dBoxH,
                              const ModelSettings& s, const QPointF& ptRef) {
    Hlong nWidth = 0, nHeight = 0;
    hoImage.GetImageSize(&nWidth, &nHeight);
    const double dHalf = 0.75 * std::hypot(dBoxW, dBoxH) + 16;  // 20261120 ZJH 裁块半边长：转多少度框都在里面
    const double dTop = std::max(0.0, dBoxY - dHalf), dLeft = std::max(0.0, dBoxX - dHalf);
    const double dBottom = std::min(nHeight - 1.0, dBoxY + dHalf), dRight = std::min(nWidth - 1.0, dBoxX + dHalf);
    const HImage hoCrop = hoImage.CropRectangle1(dTop, dLeft, dBottom, dRight);
    const double dCenter = s.dAngleStart + s.dAngleExtent / 2;  // 20261120 ZJH 角度范围中心（弧度）
    const double dHalfRange = s.dAngleExtent / 2;
    QList<TuneSample> listSamples;
    // 20261120 ZJH 角度取范围里的几处（不取正好 0，正好 0 训练图上已经试过了）；挪的量带小数，避开整像素
    for (const double dFrac : {0.37, -0.81, 0.93}) {
        const double dAngle = dCenter + dFrac * dHalfRange;
        HHomMat2D hoHom;
        hoHom = hoHom.HomMat2dRotate(dAngle, dBoxY - dTop, dBoxX - dLeft).HomMat2dTranslate(1.7, -2.3);
        TuneSample sample;
        sample.hoImage = hoCrop.AffineTransImage(hoHom, "constant", "false");
        double dRow = 0, dCol = 0;
        hoHom.AffineTransPixel(ptRef.y() - dTop, ptRef.x() - dLeft, &dRow, &dCol);
        sample.ptExpect = QPointF(dCol, dRow);
        sample.dAngle = dAngle;
        listSamples.append(sample);
    }
    return listSamples;
}

// 20261120 ZJH 缩小找的参数：缩小倍数、粗模板参考点换回原图后离原模板参考点差多少（模板坐标、角度 0 时；
// 两个模板各取各自训练区域的重心，缩小取整会差几个像素，训练时量出来）
struct CoarseInfo {
    double dZoom = 1;
    QPointF ptOffset;
};

// 20261120 ZJH 粗模板的结果换回原图（修正过的参考点，和 correctedRef 同一套）：先在缩小图上修正 HALCON 参考点
// 随角度变的半像素（放大后是好几个像素），再按像素中心 (x + 0.5)·倍数 − 0.5 放大，最后按找到的角度把参考点偏差
// 转过去补上
QPointF coarseToFull(const Match& c, const CoarseInfo& info) {
    const QPointF ptSmall = correctedRef(c);
    const double dCos = std::cos(c.dAngle), dSin = std::sin(c.dAngle);
    return {(ptSmall.x() + 0.5) * info.dZoom - 0.5 + info.ptOffset.x() * dCos + info.ptOffset.y() * dSin,
            (ptSmall.y() + 0.5) * info.dZoom - 0.5 - info.ptOffset.x() * dSin + info.ptOffset.y() * dCos};
}

// 20261120 ZJH correctedRef 的反过来：修正过的参考点换回 HALCON 原样报的（不缩放）
QPointF uncorrectedRef(const QPointF& ptCorrected, double dAngle) {
    const double dCos = std::cos(dAngle), dSin = std::sin(dAngle);
    return {ptCorrected.x() - (0.5 * dCos + 0.5 * dSin - 0.5), ptCorrected.y() - (-0.5 * dSin + 0.5 * dCos - 0.5)};
}

// 20261120 ZJH 缩小找：图缩小用粗模板找出大概位置和角度，换回原图坐标（当成原模板的结果），细的位置交给后面的
// 灰度精修。纹理在缩小时被抹平，大框又快又不被纹理带偏。不在原图上再跑一遍 HALCON：大模板在原图上哪怕只搜一小块，
// 建金字塔、算梯度也要 80 多毫秒（实测），灰度精修只要几毫秒
QList<Match> findCoarse(const ShapeMatcher& coarse, const CoarseInfo& info, const HImage& hoImage,
                        const FindSettings& f) {
    const HImage hoSmall = hoImage.ZoomImageFactor(1.0 / info.dZoom, 1.0 / info.dZoom, "constant");
    FindSettings fc = f;
    fc.strSubPixel = QStringLiteral("least_squares");
    fc.nMaxDeformation = 0;
    QList<Match> listFull;
    for (Match m : coarse.find(hoSmall, fc)) {
        // 20261120 ZJH 换成和原模板一样的“HALCON 原样报的”参考点，后面认人、精修照常用 correctedRef
        const QPointF ptFull = uncorrectedRef(coarseToFull(m, info), m.dAngle);
        m.dCol = ptFull.x();
        m.dRow = ptFull.y();
        listFull.append(m);
    }
    return listFull;
}

// 20261120 ZJH 一种找法：原模板、快模板直接找，或缩小找
using MatchFinder = std::function<QList<Match>(const HImage&, const FindSettings&)>;

// 20261120 ZJH 模板在验证样本上都找对没有：位置差 dPosTol 像素内（缩小找的还没精修，放到缩小倍数）、
// 角度差 0.5° 内（对称的件按周期算）、
// 分数不低于训练图上的 80%
// 返回: 都找对返回空；哪个没找对返回原因（日志用）
QString failedSample(const MatchFinder& finder, const QList<TuneSample>& listSamples, const FindSettings& f,
                     double dBaseScore, double dPeriodDeg, double dPosTol) {
    for (const TuneSample& sample : listSamples) {
        FindSettings fs = f;
        fs.nMatches = 4;
        const QList<Match> listFound = finder(sample.hoImage, fs);
        bool bHit = false;
        QString strNearest = QStringLiteral("没找到");  // 20261120 ZJH 最近的那个差多少（日志用）
        double dNearest = 1e18;
        for (const Match& m : listFound) {
            double dDiff = std::abs(std::remainder((m.dAngle - sample.dAngle) / s_dDegToRad, 360.0));
            if (dPeriodDeg > 0) {
                dDiff = std::abs(std::remainder(dDiff, dPeriodDeg));
            }
            const double dDist = std::hypot(m.dCol - sample.ptExpect.x(), m.dRow - sample.ptExpect.y());
            if (dDist <= dPosTol && dDiff <= 0.5 && m.dScore >= 0.8 * dBaseScore) {
                bHit = true;
                break;
            }
            if (dDist < dNearest) {
                dNearest = dDist;
                strNearest = QStringLiteral("最近的差 %1 像素、%2°，分数 %3")
                                 .arg(dDist, 0, 'f', 2)
                                 .arg(dDiff, 0, 'f', 2)
                                 .arg(m.dScore, 0, 'f', 2);
            }
        }
        if (!bHit) {
            return QStringLiteral("转 %1° 的样本没找对（%2）")
                .arg(sample.dAngle / s_dDegToRad, 0, 'f', 1)
                .arg(strNearest);
        }
    }
    return {};
}

// 20261119 ZJH 角度规整到对称周期里离角度中心最近的那个（周期 0 表示不对称）
double normalizeSymmetric(double dAngleDeg, double dPeriodDeg, double dCenterDeg) {
    if (dPeriodDeg <= 0) {
        return dAngleDeg;
    }
    return dAngleDeg - dPeriodDeg * std::round((dAngleDeg - dCenterDeg) / dPeriodDeg);
}

// 20261120 ZJH 训练指纹：训练用到的参数当时的值
// 20261123 ZJH 多模板（待确认 204）：最外层放正在改的那个模板（modelEdit 号）自己的东西，别的模板的放在 otherModels
// （[{slot: 号, params: {…}}]），模板文件前面加 m<号>（扩展名只能是字母数字，m2shm）
constexpr int s_nMaxModels = 4;                                  // 20261123 ZJH 一个工具最多几个模板
const QString s_strOtherModels = QStringLiteral("otherModels");  // 20261123 ZJH 不在改的那几个模板
const QString s_strModelEdit = QStringLiteral("modelEdit");      // 20261123 ZJH 最外层是第几个模板（从 1 起）

// 20261123 ZJH 是不是每个模板各有一份的键：训练框、定位点、掩模、训练过没有，加上训练写的（没声明的）那些；
// 声明了的设置（搜索范围、角度范围、黑白会反吗…）大家共用
bool isModelOwnKey(const QString& strKey, const QSet<QString>& setDeclared) {
    if (strKey == s_strOtherModels || strKey == s_strModelEdit) {
        return false;
    }
    static const QSet<QString> s_setOwn{QStringLiteral("box"), QStringLiteral("origin"), QStringLiteral("mask"),
                                        QStringLiteral("trained")};
    return s_setOwn.contains(strKey) || !setDeclared.contains(strKey);
}

// 20261123 ZJH 模板文件键带的是第几个模板的前缀 m<号>；不带返回 0
int modelFileSlot(const QString& strExt) {
    if (strExt.size() > 2 && strExt[0] == QLatin1Char('m') && strExt[1] >= QLatin1Char('1') &&
        strExt[1] <= QLatin1Char('9') && strExt[2].isLetter()) {
        return strExt[1].digitValue();
    }
    return 0;
}

// 20261123 ZJH 第几个模板的模板文件键
QString slotFileKey(int nSlot, const QString& strExt) {
    return QStringLiteral("m%1%2").arg(nSlot).arg(strExt);
}

// 20261123 ZJH otherModels 里的一项是第几个模板
int slotOfEntry(const JsonNode& entry) {
    const JsonNode* pSlot = entry.find(QStringLiteral("slot"));
    return pSlot && pSlot->isNumber() ? static_cast<int>(pSlot->toNumber()) : 0;
}

// 20261123 ZJH 不在改的那几个模板
std::vector<JsonNode> otherModelsOf(const ParamSet& params) {
    const JsonNode* pOthers = params.value(s_strOtherModels);
    return pOthers && pOthers->isArray() ? pOthers->items() : std::vector<JsonNode>{};
}

// 20261123 ZJH 最外层是第几个模板
int editSlotOf(const ParamSet& params) {
    return std::max(1, static_cast<int>(params.number(s_strModelEdit, 1)));
}

// 20261123 ZJH 一共几个模板
int modelTotalOf(const ParamSet& params) {
    return 1 + static_cast<int>(otherModelsOf(params).size());
}

// 20261123 ZJH 参数对象里挑出各模板自己的键（bOwn 为真）或共用的键（为假）
JsonNode pickMembers(const JsonNode& stored, const QSet<QString>& setDeclared, bool bOwn) {
    std::vector<JsonMember> listMembers;
    for (const JsonMember& member : stored.members()) {
        if (isModelOwnKey(member.first, setDeclared) == bOwn) {
            listMembers.push_back(member);
        }
    }
    return JsonNode::object(std::move(listMembers));
}

// 20261123 ZJH 声明了的参数键
QSet<QString> declaredKeys(const QList<ParamDecl>& listDecls) {
    QSet<QString> setKeys;
    for (const ParamDecl& decl : listDecls) {
        setKeys.insert(decl.strKey);
    }
    return setKeys;
}

// 20261123 ZJH 第 nSlot 个模板（不在改的）单独找时用的参数：共用的设置 + 它自己的键 + 去掉前缀的模板文件
ParamSet slotParamSet(const ParamSet& params, int nSlot, const QList<ParamDecl>& listDecls,
                      const QSet<QString>& setDeclared) {
    JsonNode stored = pickMembers(params.stored(), setDeclared, false);
    for (const JsonNode& entry : otherModelsOf(params)) {
        const JsonNode* pOwn = entry.find(QStringLiteral("params"));
        if (slotOfEntry(entry) == nSlot && pOwn && pOwn->isObject()) {
            for (const JsonMember& member : pOwn->members()) {
                stored.set(member.first, member.second);
            }
        }
    }
    QMap<QString, QByteArray> mapModels;
    for (auto it = params.models().cbegin(); it != params.models().cend(); ++it) {
        if (modelFileSlot(it.key()) == nSlot && !it.value().isEmpty()) {
            mapModels.insert(it.key().mid(2), it.value());
        }
    }
    return ParamSet(stored, listDecls, mapModels);
}

// 20261123 ZJH 结果里某一项的值；没有返回 dFallback
double itemValueOf(const ToolResult& result, const QString& strKey, double dFallback) {
    for (const ItemValue& item : result.listItems) {
        if (item.strKey == strKey && item.bValid) {
            return item.dValue;
        }
    }
    return dFallback;
}

JsonNode trainSignature(const ParamSet& params) {
    std::vector<JsonMember> listMembers;
    for (const auto& [strKey, strLabel] : trainKeys()) {
        const JsonNode* pValue = params.value(strKey);
        listMembers.push_back({strKey, pValue ? *pValue : JsonNode()});
    }
    return JsonNode::object(std::move(listMembers));
}

}  // namespace

ShapeTool::ShapeTool() = default;
ShapeTool::~ShapeTool() = default;

// 20261119 ZJH 参数声明
QList<ParamDecl> ShapeTool::params() const {
    // 20261120 ZJH 一般参数
    QList<ParamDecl> listDecls{
        {QStringLiteral("box"),
         QStringLiteral("训练框"),
         QStringLiteral("框住要学的工件；点〔框住整件〕可自动套上"),
         QStringLiteral("px"),
         ParamKind::Geometry,
         rectNode({450, 290, 320, 220}),
         0,
         0,
         {}},
        {QStringLiteral("origin"),
         QStringLiteral("定位点"),
         QStringLiteral("找到件时报的就是这个点，后面的工具以它为原点跟着工件走；图上可以直接拖，改了不用重新训练"),
         QStringLiteral("px"),
         ParamKind::Geometry,
         JsonNode(),
         0,
         0,
         {}},
        {QStringLiteral("frame"),
         QStringLiteral("跟随"),
         QStringLiteral("搜索范围跟着哪个定位工具走（自动定，不用改）"),
         QString(),
         ParamKind::Geometry,
         JsonNode::string(QStringLiteral("image")),
         0,
         0,
         {}},
        {QStringLiteral("search"),
         QStringLiteral("搜索范围"),
         QStringLiteral("只在这个范围里找工件；宽为 0 表示全图。前面有定位工具时跟着它找到的位置走"),
         QStringLiteral("px"),
         ParamKind::Geometry,
         rectNode({0, 0, 0, 0}),
         0,
         0,
         {}},
        {QStringLiteral("mask"),
         QStringLiteral("画笔掩模"),
         QStringLiteral("训练时不要学的地方（网纹、字、划痕）：用画笔在图上涂掉；改了要重新训练"),
         QString(),
         ParamKind::Geometry,
         JsonNode::array(),
         0,
         0,
         {}},
        {QStringLiteral("method"),
         QStringLiteral("靠什么认"),
         QStringLiteral("轮廓：按边找，不怕亮度变化、部分遮挡、背景杂，能缩放，九成现场用它；"
                        "明暗图案：按整块灰度找，适合边不清楚、离焦、噪声重、有花纹的件，不能缩放；"
                        "花纹特征点：后面的版本做；改了要重新训练"),
         QString(),
         ParamKind::Choice,
         JsonNode::string(s_strShape),
         0,
         0,
         {s_strShape, s_strNcc, QStringLiteral("descriptor")},
         {QStringLiteral("轮廓"), QStringLiteral("明暗图案"), QStringLiteral("花纹特征点")},
         false,
         QString(),
         {QStringLiteral("descriptor")}},
        // 20261120 ZJH 缩放和形变分开列（用户 2026-11-20 定：大小变了和轮廓局部弯了不是一回事，不能挤在一个选项里）：
        // 缩放 = 整个件按比例变大变小，在这里选、下面一行填范围；形变 = 轮廓局部弯一点，在再下面的「允许形变」填
        {QStringLiteral("scaleMode"),
         QStringLiteral("大小会变吗（缩放）"),
         QStringLiteral(
             "自动（缺省）：先按训练时的大小找，找到的件不够像时软件在原地试着放大缩小（0.5~2 倍），量出它的大小，"
             "轮廓照量出来的画——只对按件外形建的模板有用（图噪声重时、或「模板取自」选了件的外形），别的等于“不会”；"
             "大小差得太多、按原大小根本找不到的，要选同比缩放。"
             "不会：件只平移、旋转；同比缩放：整个件一起变大变小（工作距离会变、相近尺寸共用），"
             "下面「缩放范围」填能变多少；横竖各自缩放：横竖各缩各的；会被斜着拍：后面的版本做。"
             "只有靠轮廓认才能缩放，缩放时不做灰度精修。轮廓局部弯一点不算缩放，用下面的「允许形变」；改了要重新训练"),
         QString(),
         ParamKind::Choice,
         JsonNode::string(QStringLiteral("auto")),
         0,
         0,
         {QStringLiteral("auto"), QStringLiteral("none"), QStringLiteral("iso"), QStringLiteral("aniso"),
          QStringLiteral("perspective")},
         {QStringLiteral("自动"), QStringLiteral("不会"), QStringLiteral("同比缩放"), QStringLiteral("横竖各自缩放"),
          QStringLiteral("会被斜着拍")},
         false,
         QString(),
         {QStringLiteral("perspective")}},
        // 20261120 ZJH 缩放范围一直列着（没选同比缩放时标灰），免得找不到在哪填
        {QStringLiteral("scalePct"),
         QStringLiteral("缩放范围"),
         QStringLiteral("同比缩放时件能大小变多少（正负都算，10 = 0.9~1.1 倍；往小里最多算到 0.4 倍）；"
                        "范围越大找得越慢；改了要重新训练"),
         QStringLiteral("±%"),
         ParamKind::Number,
         JsonNode::number(10),
         1,
         80,
         {},
         {},
         false,
         QStringLiteral("scaleMode=auto|none|iso|perspective"),
         {},
         QStringLiteral("scaleMode=iso")},
        {QStringLiteral("scaleRowPct"),
         QStringLiteral("纵向缩放范围"),
         QStringLiteral("横竖比例各自变时纵向能变多少（正负都算）；改了要重新训练"),
         QStringLiteral("±%"),
         ParamKind::Number,
         JsonNode::number(10),
         1,
         80,
         {},
         {},
         false,
         QStringLiteral("scaleMode=aniso")},
        {QStringLiteral("scaleColPct"),
         QStringLiteral("横向缩放范围"),
         QStringLiteral("横竖比例各自变时横向能变多少（正负都算）；改了要重新训练"),
         QStringLiteral("±%"),
         ParamKind::Number,
         JsonNode::number(10),
         1,
         80,
         {},
         {},
         false,
         QStringLiteral("scaleMode=aniso")},
        {QStringLiteral("deformPct"),
         QStringLiteral("允许形变"),
         QStringLiteral("件的轮廓会局部弯一点（软的件、印刷变形、压痕）时用：按训练框长边的百分之几算"
                        "（框 200 像素、2% 约 4 像素，最多 32 像素）；0 = 不允许；只有靠轮廓认能用；不用重新训练"
                        "（勾着「自动调参」时改大了最好再训练一次，让软件重新试）。"
                        "整个件变大变小不算形变，用上面的「大小会变吗（缩放）」。放得越大越容易定不准、越慢："
                        "勾着「自动调参」时软件训练时会试，定不准或太慢就自动降（训练完的提示里会说降到了多少）"),
         QStringLiteral("%"),
         ParamKind::Number,
         JsonNode::number(0),
         0,
         10,
         {}},
        {QStringLiteral("polarity"),
         QStringLiteral("黑白会反吗"),
         QStringLiteral("不会：亮暗关系和训练图一样；整体会反：整个件亮暗都反了也认；局部会反：有的段亮暗反了也认"
                        "（底色不均时；明暗图案不支持）；改了要重新训练"),
         QString(),
         ParamKind::Choice,
         JsonNode::string(QStringLiteral("use_polarity")),
         0,
         0,
         {QStringLiteral("use_polarity"), QStringLiteral("ignore_global_polarity"),
          QStringLiteral("ignore_local_polarity")},
         {QStringLiteral("不会"), QStringLiteral("整体会反"), QStringLiteral("局部会反")}},
        {QStringLiteral("modelCount"),
         QStringLiteral("模板几个"),
         QStringLiteral(
             "一个：缺省；多个依次试：来料有几种样子（正反面、两种批次）时，每种样子各训练一个模板（最多 4 个），"
             "运行时按模板 1、2…的顺序试，哪个先找到用哪个，输出「模板号」。每个模板各有训练框、定位点、掩模，"
             "定位点要放在件上同一个地方（比如孔中心），后面跟着它的工具才对得上；"
             "选回“一个”时只用当前显示的这个模板，别的留着"),
         QString(),
         ParamKind::Choice,
         JsonNode::string(QStringLiteral("one")),
         0,
         0,
         {QStringLiteral("one"), QStringLiteral("multi")},
         {QStringLiteral("一个"), QStringLiteral("多个依次试")}},
        {QStringLiteral("count"),
         QStringLiteral("找几个"),
         QStringLiteral("图里有几个一样的件要都找出来就填几：按分数从高到低最多报这么多个，都画出来，"
                        "“找到几个”可以拿去判定；后面的工具跟分数最高的那个"),
         QString(),
         ParamKind::Integer,
         JsonNode::number(1),
         1,
         100,
         {}},
        {QStringLiteral("angleRange"),
         QStringLiteral("角度范围"),
         QStringLiteral("工件可能转动的最大角度（正负都算）；件在图里会转一大圈的要设 180，"
                        "不然真的那个转出范围找不到，可能认到形状相近的别处；改了要重新训练"),
         QStringLiteral("°"),
         ParamKind::Number,
         JsonNode::number(15),
         0,
         180,
         {}},
        {QStringLiteral("autoTune"),
         QStringLiteral("自动调参"),
         QStringLiteral("勾着（缺省）：怎么找的参数全由软件按训练图自己定——下面的最低分数、最低灰度相似度、灰度精修，"
                        "和「更多参数」里的去噪、碎边、金字塔层数、对比度、最低对比度、贪婪度、亚像素，这些都标灰、"
                        "名字后面写着“自动”；允许形变放得太大定不准时也会自动降。去掉勾才能一项项手动调。"
                        "件本身会怎么样（靠什么认、大小会不会变、会不会变形、黑白会不会反、找几个、角度范围）"
                        "软件从一张训练图上看不出来，要人填。改了要重新训练"),
         QString(),
         ParamKind::Bool,
         JsonNode::boolean(true),
         0,
         0,
         {}},
        {QStringLiteral("minScore"),
         QStringLiteral("最低分数"),
         QStringLiteral("匹配分数低于这个值就算没找到；0.5~0.8 之间常用。勾着「自动调参」时由软件定，这里填的不用："
                        "平常 0.5，图噪声重时 0.4，训练图里有像它的东西就抬到比它高（训练完的提示里会说定成了多少）"),
         QString(),
         ParamKind::Number,
         JsonNode::number(0.6),
         0.1,
         1.0,
         {}},
        {QStringLiteral("minCorr"),
         QStringLiteral("最低灰度相似度"),
         QStringLiteral("轮廓找到后再看框里的灰度像不像训练图（1 = 一模一样）；低于它算没找到，"
                        "防止认到形状相近的别处（比如短亮线认到圆环亮边上）；0 表示不查；极性设了允许局部反时不查。"
                        "勾着「自动调参」时由软件在训练时定（看训练图里有没有靠灰度才分得开的东西），这里填的不用"),
         QString(),
         ParamKind::Number,
         JsonNode::number(0.8),
         0,
         1.0,
         {}},
        {QStringLiteral("refine"),
         QStringLiteral("灰度精修"),
         QStringLiteral("在找到的位置上再按灰度细调位置和角度，亚像素精度更高；设了缩放、极性允许反时不做；"
                        "图很糊、很脏时可以关掉试试。勾着「自动调参」时总是做（做不了的情况软件自己跳过）"),
         QString(),
         ParamKind::Bool,
         JsonNode::boolean(true),
         0,
         0,
         {}},
        {QStringLiteral("trained"),
         QStringLiteral("已训练"),
         QStringLiteral("训练后自动置上；换了训练框、定位点或品种后要重新训练"),
         QString(),
         ParamKind::Bool,
         JsonNode::boolean(false),
         0,
         0,
         {}},
    };
    // 20261120 ZJH 更多参数：缺省自动，一般不用动（除了角度中心，勾着「自动调参」时全标灰）
    const auto more = [](ParamDecl decl) {
        decl.bAdvanced = true;
        return decl;
    };
    listDecls
        << more({QStringLiteral("angleCenter"),
                 QStringLiteral("角度中心"),
                 QStringLiteral("角度范围以它为中心（工件平常就是斜着放的时候填这个角度）；改了要重新训练"),
                 QStringLiteral("°"),
                 ParamKind::Number,
                 JsonNode::number(0),
                 -180,
                 180,
                 {}})
        << more({QStringLiteral("denoise"),
                 QStringLiteral("去噪"),
                 QStringLiteral("图很糊、噪声很重（边比噪声强不了多少）时先平滑再找：自动 = 训练时估一下框里的噪声，"
                                "噪声相对明暗差大才平滑；轻、中、重是固定的平滑力度；不去 = 原图。"
                                "平滑后建模、找、精修都在平滑后的图上做；改了要重新训练"),
                 QString(),
                 ParamKind::Choice,
                 JsonNode::string(QStringLiteral("auto")),
                 0,
                 0,
                 {QStringLiteral("auto"), QStringLiteral("none"), QStringLiteral("light"), QStringLiteral("medium"),
                  QStringLiteral("strong")},
                 {QStringLiteral("自动"), QStringLiteral("不去"), QStringLiteral("轻"), QStringLiteral("中"),
                  QStringLiteral("重")}})
        << more({QStringLiteral("edgeFilter"),
                 QStringLiteral("碎边"),
                 QStringLiteral(
                     "框里网纹、字符、反光这类细碎的边怎么办：自动 = 训练时看碎边多（满框网纹）才去掉，"
                     "干净的标记照原图建模；去掉 = 总是提亚像素边、筛掉短的弱的，只拿主要的边建模；"
                     "不去 = 照原图建模。去掉后分数更稳、找得更快；只对形状匹配、不缩放时有用；改了要重新训练"),
                 QString(),
                 ParamKind::Choice,
                 JsonNode::string(QStringLiteral("auto")),
                 0,
                 0,
                 {QStringLiteral("auto"), QStringLiteral("on"), QStringLiteral("none")},
                 {QStringLiteral("自动"), QStringLiteral("去掉"), QStringLiteral("不去")}})
        << more({QStringLiteral("modelFrom"),
                 QStringLiteral("模板取自"),
                 QStringLiteral("自动：图噪声重时按件的外形，别的拿原图的边；原图的边：框里提出来的边直接进模板；"
                                "件的外形：先在框里把件和背景分开，生成一条干净的外形轮廓再建模"
                                "（件和背景是一亮一暗两块时好用，件里面有层次、靠花纹认的不行）；改了要重新训练"),
                 QString(),
                 ParamKind::Choice,
                 JsonNode::string(QStringLiteral("auto")),
                 0,
                 0,
                 {QStringLiteral("auto"), QStringLiteral("image"), QStringLiteral("outline")},
                 {QStringLiteral("自动"), QStringLiteral("原图的边"), QStringLiteral("件的外形")}})
        << more({QStringLiteral("numLevels"),
                 QStringLiteral("金字塔层数"),
                 QStringLiteral("0 = 自动（软件按速度、稳不稳自己挑）；层数多找得快，太多了小件会丢；改了要重新训练"),
                 QString(),
                 ParamKind::Integer,
                 JsonNode::number(0),
                 0,
                 10,
                 {}})
        << more({QStringLiteral("contrastHigh"),
                 QStringLiteral("对比度"),
                 QStringLiteral("灰度差大于它的边才进模板；0 = 自动；改了要重新训练"),
                 QString(),
                 ParamKind::Integer,
                 JsonNode::number(0),
                 0,
                 255,
                 {}})
        << more({QStringLiteral("contrastLow"),
                 QStringLiteral("对比度下限"),
                 QStringLiteral(
                     "和对比度一起用：连着强边、灰度差在两者之间的边也进模板；0 = 和对比度一样；改了要重新训练"),
                 QString(),
                 ParamKind::Integer,
                 JsonNode::number(0),
                 0,
                 255,
                 {}})
        << more({QStringLiteral("minContrast"),
                 QStringLiteral("最低对比度"),
                 QStringLiteral("找的时候灰度差小于它的当噪声；0 = 自动；图暗、对比度低时调小，噪声大时调大"),
                 QString(),
                 ParamKind::Integer,
                 JsonNode::number(0),
                 0,
                 255,
                 {}})
        << more({QStringLiteral("greediness"),
                 QStringLiteral("贪婪度"),
                 QStringLiteral("越大找得越快，但遮挡、变形多时可能漏找；0.5 稳，0.9 快"),
                 QString(),
                 ParamKind::Number,
                 JsonNode::number(0.5),
                 0,
                 1.0,
                 {}})
        << more(
               {QStringLiteral("subpixel"),
                QStringLiteral("亚像素"),
                QStringLiteral("轮廓找到后位置先算到多细：整像素最快；插值快；拟合三档一档比一档细、慢一点"
                               "（开着灰度精修时后面还会再细调，几档之间精度差得很少）；灰度匹配只有整像素 / 插值两种"),
                QString(),
                ParamKind::Choice,
                JsonNode::string(QStringLiteral("least_squares_very_high")),
                0,
                0,
                {QStringLiteral("none"), QStringLiteral("interpolation"), QStringLiteral("least_squares"),
                 QStringLiteral("least_squares_high"), QStringLiteral("least_squares_very_high")},
                {QStringLiteral("整像素（最快）"), QStringLiteral("插值（快）"), QStringLiteral("拟合"),
                 QStringLiteral("拟合·细"), QStringLiteral("拟合·最细")}});
    // 20261120 ZJH 调参项：勾着「自动调参」时标灰
    for (ParamDecl& decl : listDecls) {
        if (tunedKeys().contains(decl.strKey)) {
            decl.strEnableWhen = QStringLiteral("autoTune=false");
        }
    }
    return listDecls;
}

// 20261119 ZJH 输出项
QList<ItemDecl> ShapeTool::items() const {
    // 20261120 ZJH 灰度相似度是缺省不判的辅助项（判定表里打勾才判），已有方案的判定不受影响
    return {{QStringLiteral("score"), QStringLiteral("分数"), QString()},
            {QStringLiteral("corr"), QStringLiteral("灰度相似度"), QString()},
            {QStringLiteral("count"), QStringLiteral("找到几个"), QString()},
            {QStringLiteral("model"), QStringLiteral("模板号"), QString()}};
}

// 20261119 ZJH 按钮
QList<ToolAction> ShapeTool::actions() const {
    return {{QStringLiteral("fitbox"), QStringLiteral("框住整件"),
             QStringLiteral("把训练框自动套到钉住的图里最大的工件上")},
            {QStringLiteral("train"), QStringLiteral("训练"), QStringLiteral("用钉住的图学模板")},
            // 20261123 ZJH 多模板（界面上画在「模板」那一行，不当普通按钮）
            {QStringLiteral("modelAdd"), QStringLiteral("加一个模板"),
             QStringLiteral("再加一个模板（最多 4 个）：训练框、定位点照搬当前这个，钉住另一种样子的图挪好框再训练")},
            {QStringLiteral("modelDel"), QStringLiteral("删掉这个模板"),
             QStringLiteral("删掉当前显示的这个模板，后面的往前挪一个号")},
            {QStringLiteral("modelPick1"), QStringLiteral("换到模板 1"), QString()},
            {QStringLiteral("modelPick2"), QStringLiteral("换到模板 2"), QString()},
            {QStringLiteral("modelPick3"), QStringLiteral("换到模板 3"), QString()},
            {QStringLiteral("modelPick4"), QStringLiteral("换到模板 4"), QString()}};
}

// 20261123 ZJH 训练过没有：多模板时有一个模板训练过就算
bool ShapeTool::isTrained(const JsonNode& stored) const {
    if (ITool::isTrained(stored)) {
        return true;
    }
    // 20261123 ZJH 「模板几个」选的是“一个”：只用当前这个，别的模板训练过也不算
    const JsonNode* pCount = stored.find(QStringLiteral("modelCount"));
    if (!pCount || !pCount->isString() || pCount->toString() != QStringLiteral("multi")) {
        return false;
    }
    const JsonNode* pOthers = stored.find(s_strOtherModels);
    if (!pOthers || !pOthers->isArray()) {
        return false;
    }
    return std::any_of(pOthers->items().begin(), pOthers->items().end(), [](const JsonNode& entry) {
        const JsonNode* pOwn = entry.find(QStringLiteral("params"));
        const JsonNode* pTrained = pOwn ? pOwn->find(QStringLiteral("trained")) : nullptr;
        return pTrained && pTrained->isBool() && pTrained->toBool();
    });
}

// 20261123 ZJH 多模板（选了多个依次试、两个以上）时位姿变了不换算后面的框：它们是几个模板共用的
bool ShapeTool::rebaseFollowersOnPoseChange(const JsonNode& stored) const {
    const JsonNode* pCount = stored.find(QStringLiteral("modelCount"));
    const JsonNode* pOthers = stored.find(s_strOtherModels);
    const bool bMulti = pCount && pCount->isString() && pCount->toString() == QStringLiteral("multi") && pOthers &&
                        pOthers->isArray() && !pOthers->items().empty();
    return !bMulti;
}

// 20261123 ZJH 多模板的加一个、换到第几个、删掉这个
ToolResult ShapeTool::modelAction(const QString& strKey, ParamSet& params) const {
    const QList<ParamDecl> listDecls = this->params();
    const QSet<QString> setDeclared = declaredKeys(listDecls);
    const int nEdit = editSlotOf(params);     // 20261123 ZJH 最外层现在是第几个
    const int nTotal = modelTotalOf(params);  // 20261123 ZJH 一共几个
    std::vector<JsonNode> listOthers = otherModelsOf(params);
    QMap<QString, QByteArray> mapModels = params.models();
    // 20261123 ZJH 把最外层这个模板收起来，记成第 nAs 个：自己的键进 otherModels，模板文件加前缀（原名置空 = 删掉）
    const auto stash = [&](int nAs) {
        listOthers.push_back(
            JsonNode::object({{QStringLiteral("slot"), JsonNode::number(nAs)},
                              {QStringLiteral("params"), pickMembers(params.stored(), setDeclared, true)}}));
        const QStringList listKeys = mapModels.keys();
        for (const QString& strExt : listKeys) {
            if (modelFileSlot(strExt) == 0) {
                if (!mapModels.value(strExt).isEmpty()) {
                    mapModels.insert(slotFileKey(nAs, strExt), mapModels.value(strExt));
                }
                mapModels.insert(strExt, QByteArray());
            }
        }
    };
    // 20261123 ZJH 把第 nSlot 个放到最外层：共用的设置 + 它自己的键，模板文件去掉前缀
    const auto load = [&](int nSlot) {
        JsonNode stored = pickMembers(params.stored(), setDeclared, false);
        for (auto it = listOthers.begin(); it != listOthers.end(); ++it) {
            if (slotOfEntry(*it) == nSlot) {
                if (const JsonNode* pOwn = it->find(QStringLiteral("params")); pOwn && pOwn->isObject()) {
                    for (const JsonMember& member : pOwn->members()) {
                        stored.set(member.first, member.second);
                    }
                }
                listOthers.erase(it);
                break;
            }
        }
        const QStringList listKeys = mapModels.keys();
        for (const QString& strExt : listKeys) {
            if (modelFileSlot(strExt) == nSlot) {
                if (!mapModels.value(strExt).isEmpty()) {
                    mapModels.insert(strExt.mid(2), mapModels.value(strExt));
                }
                mapModels.insert(strExt, QByteArray());
            }
        }
        stored.set(s_strModelEdit, JsonNode::number(nSlot));
        return stored;
    };
    // 20261123 ZJH 写回：otherModels 按号排好
    const auto finishWith = [&](JsonNode stored) {
        std::sort(listOthers.begin(), listOthers.end(),
                  [](const JsonNode& a, const JsonNode& b) { return slotOfEntry(a) < slotOfEntry(b); });
        stored.set(s_strOtherModels, JsonNode::array(listOthers));
        params = ParamSet(stored, listDecls, mapModels);
        return ToolResult{};
    };
    // 20261123 ZJH 加一个：训练框、定位点照搬当前这个，没训练
    if (strKey == QStringLiteral("modelAdd")) {
        if (nTotal >= s_nMaxModels) {
            return ToolResult::failure(tool_status::s_nCalcFailed,
                                       QStringLiteral("最多 %1 个模板，已经有 %1 个了").arg(s_nMaxModels));
        }
        JsonNode stored = pickMembers(params.stored(), setDeclared, false);
        for (const QString& strCopy : {QStringLiteral("box"), QStringLiteral("origin")}) {
            if (const JsonNode* pValue = params.stored().find(strCopy)) {
                stored.set(strCopy, *pValue);
            }
        }
        stored.set(QStringLiteral("trained"), JsonNode::boolean(false));
        stored.set(s_strModelEdit, JsonNode::number(nTotal + 1));
        stash(nEdit);
        return finishWith(stored);
    }
    // 20261123 ZJH 换到第几个
    if (strKey.startsWith(QStringLiteral("modelPick"))) {
        bool bNumber = false;
        const int nPick = strKey.mid(9).toInt(&bNumber);
        if (!bNumber || nPick < 1 || nPick > nTotal) {
            return ToolResult::failure(tool_status::s_nCalcFailed,
                                       QStringLiteral("没有模板 %1（一共 %2 个）").arg(strKey.mid(9)).arg(nTotal));
        }
        if (nPick == nEdit) {
            return ToolResult{};  // 20261123 ZJH 就是现在这个：不动
        }
        stash(nEdit);
        return finishWith(load(nPick));
    }
    // 20261123 ZJH 删掉现在这个：它的模板文件清掉，号比它大的往前挪一个，再把挪到这个号的（或最后一个）放到最外层
    if (strKey == QStringLiteral("modelDel")) {
        if (nTotal <= 1) {
            return ToolResult::failure(tool_status::s_nCalcFailed,
                                       QStringLiteral("只有一个模板，不能删；不要多模板就把「模板几个」选回“一个”"));
        }
        const QStringList listTop = mapModels.keys();
        for (const QString& strExt : listTop) {
            if (modelFileSlot(strExt) == 0) {
                mapModels.insert(strExt, QByteArray());
            }
        }
        for (JsonNode& entry : listOthers) {
            if (const int nSlot = slotOfEntry(entry); nSlot > nEdit) {
                entry.set(QStringLiteral("slot"), JsonNode::number(nSlot - 1));
            }
        }
        // 20261123 ZJH 从小号往大号挪：挪进去的那个号刚空出来
        for (int nSlot = nEdit + 1; nSlot <= nTotal; ++nSlot) {
            const QStringList listKeys = mapModels.keys();
            for (const QString& strExt : listKeys) {
                if (modelFileSlot(strExt) != nSlot) {
                    continue;
                }
                const QByteArray baData = mapModels.value(strExt);
                mapModels.insert(strExt, QByteArray());
                if (!baData.isEmpty()) {
                    mapModels.insert(slotFileKey(nSlot - 1, strExt.mid(2)), baData);
                }
            }
        }
        return finishWith(load(std::min(nEdit, nTotal - 1)));
    }
    return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("没有“%1”这个按钮").arg(strKey));
}

// 20261120 ZJH 取缓存的模板（种类、字节都一样就不重读）
ShapeMatcher* ShapeTool::matcher(const ParamSet& params) {
    const QString strKind = params.text(QStringLiteral("modelKind"), s_strShape);
    const QByteArray baModel = params.models().value(strKind == s_strNcc ? s_strNccExt : s_strShapeExt);
    if (baModel.isEmpty()) {
        return nullptr;
    }
    if (m_pMatcher && strKind == m_strKindCached &&
        (baModel.constData() == m_baCached.constData() || baModel == m_baCached)) {
        m_pMatcher->settings =
            settingsOf(params);  // 20261120 ZJH 查找用的缩放范围跟着参数（训练指纹管着不让它和模板对不上）
        m_pMatcher->nLevelsUse = static_cast<Hlong>(params.number(QStringLiteral("levelsUse"), 0));
        return m_pMatcher.get();
    }
    auto pMatcher = std::make_unique<ShapeMatcher>();
    pMatcher->deserialize(strKind, baModel, settingsOf(params));
    // 20261121 ZJH 训练时挑定的层数（模板可能多建了几层，找的时候只用前这么多层；旧模板没有，用建了的）
    pMatcher->nLevelsUse = static_cast<Hlong>(params.number(QStringLiteral("levelsUse"), 0));
    m_pMatcher = std::move(pMatcher);
    m_baCached = baModel;
    m_strKindCached = strKind;
    return m_pMatcher.get();
}

// 20261120 ZJH 取缓存的快模板（自动优化挑的）；没有、不是形状模板或坏了返回空（就只用原模板）
ShapeMatcher* ShapeTool::fastMatcher(const ParamSet& params) {
    const QByteArray baFast = params.models().value(s_strFastExt);
    if (baFast.isEmpty() || params.text(QStringLiteral("modelKind"), s_strShape) != s_strShape) {
        return nullptr;
    }
    if (m_pFastMatcher && (baFast.constData() == m_baFastCached.constData() || baFast == m_baFastCached)) {
        m_pFastMatcher->settings = settingsOf(params);
        m_pFastMatcher->nLevelsUse = static_cast<Hlong>(params.number(QStringLiteral("fastLevelsUse"), 0));
        return m_pFastMatcher.get();
    }
    auto pFast = std::make_unique<ShapeMatcher>();
    try {
        pFast->deserialize(s_strShape, baFast, settingsOf(params));
        pFast->nLevelsUse = static_cast<Hlong>(params.number(QStringLiteral("fastLevelsUse"), 0));
    } catch (const HException&) {
        qCWarning(lcCore) << "轮廓匹配：快模板文件坏了，只用原模板找";
        return nullptr;
    }
    m_pFastMatcher = std::move(pFast);
    m_baFastCached = baFast;
    return m_pFastMatcher.get();
}

// 20261121 ZJH 拿原图的边建的小框模板按原大小没找够时，带缩放整图再找一遍的找法（训练时实测和运行时同一种）。
// 交给 HALCON 的最低分数 0.7、贪婪度 0.9：这一遍是补救，要的本来就是 0.7 分以上的；用 0.5 / 0.5 时这一遍
// 要 60~170 ms（8mm 三圆 4 张），0.7 / 0.9 是 21~50 ms，找到的一样
FindSettings scaledPassSettings(const ModelSettings& s, Hlong nMatches) {
    FindSettings fs;
    fs.dAngleStart = s.dAngleStart;
    fs.dAngleExtent = s.dAngleExtent;
    fs.dMinScore = 0.7;
    fs.nMatches = nMatches;
    fs.strSubPixel = QStringLiteral("least_squares");
    fs.dGreediness = 0.9;
    return fs;
}

// 20261121 ZJH 这个工具这一次找超了自己的时限（见 run 里 nToolBudgetMs）时报的原因。按“没找到”报（−106）：时限内没找到件，
// 和整拍截止的“超时”不是一回事；生产时多半是图里没有这个件
QString budgetReason(qint64 nUsedMs, qint64 nBudgetMs) {
    return QStringLiteral(
               "没找到工件：找了 %1 ms 还没找完（这个工具每次最多找 %2 ms，是训练时找一次的 3 倍），"
               "多半是图里没有这个件；件在图里却总这样，就画搜索区域、把角度范围改小，或者重新训练")
        .arg(nUsedMs)
        .arg(nBudgetMs);
}

// 20261120 ZJH 量大小用的带缩放模板的设置：照现在的设置，缩放方式换成同比、范围 0.5~2 倍
// 20261121 ZJH bFromImage：拿原图的边建的小框模板（整图带缩放找一遍用），范围收到 s_dProbeImageScaleMin ~ 它的倒数——
// 0.5~2 倍时 8mm 三圆训练图上这一遍要 62 ms，加上原大小那一遍超过上限
ModelSettings probeSettings(ModelSettings s, bool bFromImage = false) {
    s.strScale = QStringLiteral("iso");
    s.dScaleMin = bFromImage ? s_dProbeImageScaleMin : s_dProbeScaleMin;
    s.dScaleMax = bFromImage ? 1.0 / s_dProbeImageScaleMin : s_dProbeScaleMax;
    s.strModelFrom = bFromImage ? QStringLiteral("image") : QStringLiteral("outline");
    return s;
}

// 20261120 ZJH 取缓存的量大小模板（「大小会变吗」是自动、训练时建了才有）；没有或坏了返回空
ShapeMatcher* ShapeTool::scaleMatcher(const ParamSet& params) {
    const QByteArray baScale = params.models().value(s_strScaleExt);
    const ModelSettings settings = settingsOf(params);
    if (baScale.isEmpty() || !settings.bAutoScale ||
        params.text(QStringLiteral("modelKind"), s_strShape) != s_strShape) {
        return nullptr;
    }
    if (m_pScaleMatcher && (baScale.constData() == m_baScaleCached.constData() || baScale == m_baScaleCached)) {
        m_pScaleMatcher->settings =
            probeSettings(settings, params.boolean(QStringLiteral("scaleProbeFromImage"), false));
        return m_pScaleMatcher.get();
    }
    auto pScale = std::make_unique<ShapeMatcher>();
    try {
        pScale->deserialize(s_strShape, baScale,
                            probeSettings(settings, params.boolean(QStringLiteral("scaleProbeFromImage"), false)));
    } catch (const HException&) {
        qCWarning(lcCore) << "轮廓匹配：量大小用的模板文件坏了，不量大小";
        return nullptr;
    }
    m_pScaleMatcher = std::move(pScale);
    m_baScaleCached = baScale;
    return m_pScaleMatcher.get();
}

// 20261119 ZJH 取缓存的灰度模板；没有或坏了返回空
const GrayTemplate* ShapeTool::grayTemplate(const QByteArray& baGray) {
    if (baGray.isEmpty()) {
        return nullptr;
    }
    // 20261119 ZJH 同一份字节：直接用缓存
    if (m_pGray && (baGray.constData() == m_baGrayCached.constData() || baGray == m_baGrayCached)) {
        return m_pGray.get();
    }
    auto pGray = std::make_unique<GrayTemplate>();
    // 20261119 ZJH 坏了：不精修（照常用轮廓匹配的结果），日志里记一笔
    if (!GrayTemplate::deserialize(baGray, *pGray)) {
        qCWarning(lcCore) << "轮廓匹配：灰度模板文件坏了，这次不精修";
        return nullptr;
    }
    m_pGray = std::move(pGray);
    m_baGrayCached = baGray;
    return m_pGray.get();
}

// 20261119 ZJH 动作
ToolResult ShapeTool::doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                               const QList<QList<ToolRun>>&) {
    // 20261119 ZJH 训练
    if (strKey == QStringLiteral("train")) {
        return train(ctx, params);
    }
    // 20261123 ZJH 多模板的加、换、删
    if (strKey.startsWith(QStringLiteral("model"))) {
        return modelAction(strKey, params);
    }
    // 20261119 ZJH 不认识的按钮
    if (strKey != QStringLiteral("fitbox")) {
        return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("没有“%1”这个按钮").arg(strKey));
    }
    return guardedHalcon([&]() -> ToolResult {
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult result;
        // 20261119 ZJH 没图
        if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
            return result;
        }
        Hlong nUsed = 0;
        // 20261119 ZJH 自动阈值分出亮的前景，取最大的一块
        const HRegion hoRegion =
            hoImage.BinaryThreshold("max_separability", "light", &nUsed).Connection().SelectShapeStd("max_area", 70);
        // 20261119 ZJH 一块也没有
        if (hoRegion.CountObj() < 1 || hoRegion.Area().D() < 100) {
            return ToolResult::failure(tool_status::s_nNotFound, QStringLiteral("图里没找到明显的工件"));
        }
        Hlong nR1 = 0, nC1 = 0, nR2 = 0, nC2 = 0;
        hoRegion.SmallestRectangle1(&nR1, &nC1, &nR2, &nC2);
        const double dMargin = 6;  // 20261119 ZJH 框外留一点边，轮廓不贴边
        const RectParam rect{(nC1 + nC2) / 2.0, (nR1 + nR2) / 2.0, (nC2 - nC1) + 1 + 2 * dMargin,
                             (nR2 - nR1) + 1 + 2 * dMargin};
        params.set(QStringLiteral("box"), rectNode(rect));
        params.set(QStringLiteral("origin"), pointNode(QPointF(rect.dX, rect.dY)));  // 20261119 ZJH 定位点放框中心
        params.set(QStringLiteral("trained"), JsonNode::boolean(false));             // 20261119 ZJH 框变了要重新训练
        return ToolResult{};
    });
}

// 20261119 ZJH 训练
ToolResult ShapeTool::train(const ToolContext& ctx, ParamSet& params) {
    return guardedHalcon([&]() -> ToolResult {
        // 20261127 ZJH 训练里挑层数、提速都按“找一次要多久”（墙上钟）做决定。机器同时在忙别的时 HALCON 并行找一次会慢
        // 几十上百倍，同一张图训练出的层数就不一样（待确认 M9）：训练这几秒把本进程优先级提到“高”，出去自动改回
        const TimingPriority timingPriority;
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult result;
        // 20261119 ZJH 没图
        if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
            return result;
        }
        const RectParam box = rectOf(params, QStringLiteral("box"));
        // 20261119 ZJH 训练框太小或出图
        const QList<QPointF> listCorners = box.corners();  // 20261120 ZJH 训练区域四个角（可以转）
        if (box.dW < 8 || box.dH < 8 ||
            !std::all_of(
                listCorners.begin(), listCorners.end(),
                [&](const QPointF& pt) { return insideImage(pt.x(), pt.y(), nWidth, nHeight); })) {
            return ToolResult::failure(tool_status::s_nOutOfImage, QStringLiteral("训练框太小或跑到图外面了"));
        }
        // 20261120 ZJH ⑦ 选项值不认识：明确报
        if (const QString strBad = badChoice(params, this->params()); !strBad.isEmpty()) {
            return ToolResult::failure(tool_status::s_nCalcFailed, strBad);
        }
        // 20261120 ZJH 去噪（自动）：估框里的噪声（immerkaer）和明暗差（平滑后框里灰度 95% 与 5% 分位之差），
        // 噪声至少 3 个灰度级、又超过明暗差的 8% 才平滑，σ = 噪声的一半（夹在 1.5~4）。crosses 那组图噪声约 5、
        // 明暗差约 40：不平滑时模板全是噪声边，找不回别的十字
        if (tunedText(params, QStringLiteral("denoise"), QStringLiteral("auto")) == QStringLiteral("auto")) {
            const RectParam boxAll = box.bounds();
            HRegion hoNoiseRect;
            hoNoiseRect.GenRectangle1(boxAll.dY - boxAll.dH / 2, boxAll.dX - boxAll.dW / 2, boxAll.dY + boxAll.dH / 2,
                                      boxAll.dX + boxAll.dW / 2);
            const HImage hoBoxImage = hoImage.ReduceDomain(hoNoiseRect);
            double dNoise = 0;  // 20261120 ZJH 噪声（灰度级）
            try {
                dNoise = hoBoxImage.EstimateNoise("immerkaer", 20.0);
            } catch (const HException&) {
                dNoise = 0;  // 20261120 ZJH 框太小估不了：当没噪声
            }
            // 20261120 ZJH 明暗差：平滑后框里灰度的 5% 与 95% 分位之差
            const HImage hoBoxSmooth = hoBoxImage.SmoothImage("gauss", 2.0);
            HTuple htMin, htMax, htRange;
            hoNoiseRect.MinMaxGray(hoBoxSmooth, 5, &htMin, &htMax, &htRange);
            const double dContrast = htRange.D();
            // 20261122 ZJH 噪声还是纹理：框里的图缩小一半再估一次。随机噪声缩小时相邻像素平均掉，估出来的
            // 小一截（十字那组 4.9 → 3.4，比值 0.69）；网纹、字符这些纹理周期比两个像素大，缩小后反而更“碎”
            // （圆弧 1 训练框 1.55、框扩到两边直边上 1.66，圆弧 2 1.49，用户大框 1.08，12mm 字条 2.11）。
            // 比值不到 s_dNoiseScaleRatio 才算噪声。以前只看大小：圆弧 1 的框扩到两边直边上，网纹估成“噪声 12、
            // 明暗差 137”，按噪声平滑、按外形建模，每张整图平滑，找一次 125 ms
            double dNoiseRatio = 0;  // 20261122 ZJH 缩小一半后的噪声 ÷ 原尺寸的噪声
            if (dNoise >= 3 && dNoise > 0.08 * dContrast) {
                try {
                    const HImage hoHalf = hoBoxImage.CropDomain().ZoomImageFactor(0.5, 0.5, "constant");
                    dNoiseRatio = hoHalf.EstimateNoise("immerkaer", 20.0) / dNoise;
                } catch (const HException&) {
                    dNoiseRatio = 0;  // 20261122 ZJH 框太小缩不了、估不了：照原来按噪声算
                }
            }
            const bool bDenoise = dNoise >= 3 && dNoise > 0.08 * dContrast && dNoiseRatio < s_dNoiseScaleRatio;
            // 20261120 ZJH 明暗差不到 60 个灰度级的拉到 60 左右（最多 6 倍）；拉开后噪声也跟着大，平滑相应加重。
            // crosses 那组（噪声 5、明暗差 15）：不拉时十字的分数 0.45~0.9、五个里常只认出一两个；拉 4 倍、
            // σ 3.9 后五个都在 0.84 以上，别的东西不到 0.5
            const double dGain = bDenoise && dContrast > 0 ? std::clamp(60.0 / dContrast, 1.0, 6.0) : 1.0;
            const double dSigma = bDenoise ? std::clamp(0.5 * dNoise * std::max(1.0, 0.4 * dGain), 1.5, 4.0) : 0.0;
            params.set(QStringLiteral("smoothTrained"), JsonNode::number(dSigma));
            params.set(QStringLiteral("gainTrained"), JsonNode::number(dGain));
            qCInfo(lcCore) << "轮廓匹配去噪：噪声" << dNoise << "明暗差" << dContrast << "缩小一半后的比值"
                           << dNoiseRatio << "拉伸" << dGain << "倍，平滑" << dSigma;
        }
        const ModelSettings settings = settingsOf(params);
        // 20261120 ZJH 平滑：建模、试找、灰度模板都用平滑后的图（运行时同样平滑，前后一致）
        const Image imgWork =
            settings.dSmooth > 0 ? fromHImage(hoImage = denoised(hoImage, settings)) : ctx.images.first().image;
        const QPointF ptBoxCenter(box.dX, box.dY);          // 20261120 ZJH 训练图上找自己时以它为准
        const double dNear = std::max(box.dW, box.dH) / 2;  // 20261120 ZJH 离框中心多远以内算“自己”
        constexpr Hlong s_nTrainFindMs = 10000;             // 20261120 ZJH 训练里每次试找最多等多久
        // 20261120 ZJH 灰度匹配不能缩放、不能“局部反”
        if (settings.strMethod == s_strNcc && settings.strScale != QStringLiteral("none")) {
            return ToolResult::failure(
                tool_status::s_nCalcFailed,
                QStringLiteral("明暗图案不能缩放：「大小会变吗（缩放）」改成「不会」，或者「靠什么认」改成「轮廓」"));
        }
        if (settings.strMethod == s_strNcc && settings.strMetric == QStringLiteral("ignore_local_polarity")) {
            return ToolResult::failure(
                tool_status::s_nCalcFailed,
                QStringLiteral("明暗图案不支持「局部会反」：「黑白会反吗」改成另外两种，或者「靠什么认」改成「轮廓」"));
        }
        // 20261120 ZJH 缩放范围反了
        if ((settings.strScale == QStringLiteral("iso") && settings.dScaleMin > settings.dScaleMax) ||
            (settings.strScale == QStringLiteral("aniso") &&
             (settings.dRowMin > settings.dRowMax || settings.dColMin > settings.dColMax))) {
            return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("最小缩放比最大缩放还大"));
        }
        const QPointF ptOrigin = pointOf(params, QStringLiteral("origin"), QPointF(box.dX, box.dY));
        // 20261120 ZJH 训练区域 = 训练框 − 画笔涂掉的
        HRegion hoBox;
        if (box.dAngleDeg == 0) {
            hoBox.GenRectangle1(box.dY - box.dH / 2, box.dX - box.dW / 2, box.dY + box.dH / 2, box.dX + box.dW / 2);
        } else {
            hoBox.GenRectangle2(box.dY, box.dX, box.dAngleDeg * s_dDegToRad, box.dW / 2, box.dH / 2);
        }
        const QList<MaskStroke> listStrokes = maskOf(params);
        const RectParam boxBounds = box.bounds();  // 20261120 ZJH 训练区域的外接正矩形（掩模位图、灰度模板按它取）
        HRegion hoDomain = hoBox;
        if (!listStrokes.isEmpty()) {
            hoDomain = hoBox.Difference(maskRegion(listStrokes));
            // 20261120 ZJH 涂得只剩一点点
            if (hoDomain.Area().L() < 20) {
                return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("训练框几乎全被掩模涂掉了"));
            }
        }
        const HImage hoTrain = hoImage.ReduceDomain(hoDomain);
        const bool bAutoLevels = settings.strMethod == s_strShape && settings.nLevels == 0;  // 20261120 ZJH 层数自动挑
        QElapsedTimer timerBudget;  // 20261119 ZJH 训练里额外提速步骤的总时限
        // 20261120 ZJH 训练各步用时进日志（训练慢的时候看卡在哪一步）
        QElapsedTimer timerStage;
        timerStage.start();
        // strNext：接下来做哪一步（给界面的进度框），空表示不报
        const auto stage = [&](const char* pName, const QString& strNext = {}) {
            qCInfo(lcCore) << "轮廓匹配训练用时：" << pName << timerStage.restart() << "ms";
            if (ctx.fnProgress && !strNext.isEmpty()) {
                ctx.fnProgress(strNext);
            }
        };
        if (ctx.fnProgress) {
            ctx.fnProgress(QStringLiteral("建模板"));
        }
        timerBudget.start();
        auto pMatcher = std::make_unique<ShapeMatcher>();
        EdgeCache edgeCache;  // 20261120 ZJH 这次训练里主要边只提一次
        pMatcher->create(hoTrain, settings, settings.nLevels, &edgeCache);
        const qint64 nFirstCreateMs = timerStage.elapsed();  // 20261121 ZJH 建一个模板要多久（大框带花纹的两三秒）
        // 20261120 ZJH 自动调参时的最低分数的底（运行时 minScoreOf 读它）
        params.set(QStringLiteral("minScoreBase"),
                   JsonNode::number(pMatcher->bClean && settings.dGain <= 1 ? s_dAutoMinScoreClean : s_dAutoMinScore));
        stage("建第一个模板", QStringLiteral("在训练图上找回自己"));
        pMatcher->setTimeout(s_nTrainFindMs);  // 20261120 ZJH ⑥ 训练里的每次找都有时限
        // 20261119 ZJH 不用 SetShapeModelOrigin：实测转角时它的偏移和真实转心差约半像素（误差随角度变大）。
        // 改为保留 HALCON 的参考点（训练区域重心），记下它，运行时自己把定位点换算过去
        Hlong nLevels = pMatcher->levels();
        // 20261121 ZJH 多建层的模板整个训练只建一次（自动层数 + 6、最多 10 层，HALCON 建不了那么多会自己减），
        // 顶层点太多时试 6/5/4 层、从高往低挑层数、多建一层、自动优化里多几层的候选都从它取（找的时候只用前几层）。
        // 圆弧框建一个模板 4 秒，原来这几步各建一次
        std::unique_ptr<ShapeMatcher> pTallCache;
        bool bTallTried = false;
        // 20261121 ZJH 带缩放的模板不这样做：限层数找和少建层的模板结果不完全一样（丝印圆孔同比缩放那组 5 张位置差 2~6 像素），
        // 照原来每种层数重建
        const bool bLevelReuse = settings.strScale == QStringLiteral("none");
        // 20261121 ZJH 某个层数的模板：能复用就拿 base 只用前 nWant 层，不能就照原来重建（抬过最低对比度的带上）
        const auto levelVariant = [&](const ShapeMatcher& base, Hlong nWant, Hlong nContrast) {
            if (bLevelReuse && base.pShape) {
                return base.withLevels(nWant);
            }
            auto pNew = std::make_unique<ShapeMatcher>();
            pNew->create(hoTrain, settings, static_cast<int>(nWant), &edgeCache);
            if (nContrast > 0 && pNew->pShape) {
                pNew->setMinContrast(nContrast);
            }
            return pNew;
        };
        const Hlong nTallWant = std::min<Hlong>(nLevels + 6, 10);
        const auto tallModel = [&]() -> ShapeMatcher* {
            if (!bTallTried) {
                bTallTried = true;
                try {
                    pTallCache = std::make_unique<ShapeMatcher>();
                    pTallCache->create(hoTrain, settings, static_cast<int>(nTallWant), &edgeCache);
                } catch (const HException& ex) {
                    qCInfo(lcCore) << "轮廓匹配：建" << nTallWant << "层的模板不行，HALCON 错误码" << ex.ErrorCode();
                    pTallCache.reset();
                }
            }
            return pTallCache.get();
        };
        TrialFind trial;  // 20261119 ZJH 训练图上找一次的结果（位置、分数、耗时）
        // 20261119 ZJH ① 层数少、顶层点又多：自动选的层数在边很密的大图上会让角度搜索慢到几十秒（实测 9 秒一次），
        // 依次试 6、5、4 层，哪个先在训练图上把自己找回来、错位副本上也找得到就用哪个；都不行退回自动的
        if (bAutoLevels && nLevels < 4 && pMatcher->topLevelPoints(nLevels) > s_nMaxTopPoints) {
            // 20261121 ZJH 6、5、4 层都拿多建层的模板试（找的时候只用前几层，见 ShapeMatcher::withLevels）
            const ShapeMatcher* pTall = bLevelReuse ? tallModel() : pMatcher.get();
            for (const int nTry : {6, 5, 4}) {
                if (!pTall || (bLevelReuse && pTall->builtLevels() < nTry)) {
                    continue;
                }
                std::unique_ptr<ShapeMatcher> pDeeper;
                try {
                    pDeeper = levelVariant(*pTall, nTry, 0);
                    pDeeper->setTimeout(3000);  // 20261119 ZJH 试找最多等 3 秒
                    const TrialFind trialDeeper = trialFind(*pDeeper, hoImage, settings, ptBoxCenter, dNear);
                    const bool bStable =
                        trialDeeper.bFound && survivesMisaligned(*pDeeper, hoImage, settings, nTry, trialDeeper);
                    qCInfo(lcCore) << "轮廓匹配：顶层点太多，试" << nTry << "层："
                                   << (trialDeeper.bFound ? "找回" : "找不回") << "，分数" << trialDeeper.match.dScore
                                   << "，" << trialDeeper.dMs << "ms，错位副本" << (bStable ? "稳" : "不稳");
                    if (bStable) {
                        pDeeper->setTimeout(
                            s_nTrainFindMs);  // 20261120 ZJH 后面训练里的找也有时限；运行时按整拍截止时间重设
                        pMatcher = std::move(pDeeper);
                        nLevels = nTry;
                        trial = trialDeeper;
                        break;
                    }
                } catch (const HException& ex) {
                    // 20261119 ZJH 模板太小建不了这么多层、或试找超时：试下一个
                    qCInfo(lcCore) << "轮廓匹配：试" << nTry << "层不行，HALCON 错误码" << ex.ErrorCode();
                }
            }
        }
        // 20261121 ZJH 训练图上整图找一次（出错的原因说清楚）
        const auto fullTrial = [&](ToolResult& resultFail) {
            try {
                trial = trialFind(*pMatcher, hoImage, settings, ptBoxCenter, dNear);
            } catch (const HException& ex) {
                // 20261120 ZJH 训练图上找一次都超时：说清楚怎么改
                if (ex.ErrorCode() == H_ERR_TIMEOUT) {
                    resultFail =
                        ToolResult::failure(tool_status::s_nTimeout,
                                            QStringLiteral("训练图上找一次超过 10 秒：训练框小一点、涂掉框里的纹理，"
                                                           "或者把角度范围改小"));
                    return false;
                }
                throw;
            }
            return true;
        };
        // 20261121 ZJH 头一次整图试找只等 1 秒（层数自动、模板建得快的小框）：HALCON 自动定的层数对小标记很保守，
        // 局部会反、角度整圈时 2000 万像素的图上这一次就要好几秒（在软件里实测 8mm 三圆 ±180°：6.1 秒，后面从高往低
        // 挑到 7 层只要 20 ms；用户的小 mark 2.7 秒）——这一次只是为了拿到“自己在哪、几分”和“有多慢”。超了 1 秒就不等了：
        // 只在训练框附近找一次拿位置和分数，用时记成 1 秒（“至少这么慢”），直接去挑层数；挑不出来再照原样整图找
        constexpr Hlong s_nFirstTrialMs = 1000;
        bool bTrialCapped = false;  // 20261121 ZJH 头一次整图试找超了 1 秒、没等完
        // 20261121 ZJH 大框也这样：在软件里训练圆弧 4（1300×1300、整圈角度、局部会反）按自动层数整图找一次超过 10 秒，
        // 训练直接报“训练图上找一次超过 10 秒”失败，从高往低挑层数根本轮不到
        if (!trial.bFound) {
            if (bAutoLevels) {
                pMatcher->setTimeout(s_nFirstTrialMs);
                QElapsedTimer timerFirst;  // 20261121 ZJH 头一次试找各段用时（HALCON 的超时不是准点停的）
                timerFirst.start();
                try {
                    trial = trialFind(*pMatcher, hoImage, settings, ptBoxCenter, dNear);
                } catch (const HException& ex) {
                    if (ex.ErrorCode() != H_ERR_TIMEOUT) {
                        throw;
                    }
                    bTrialCapped = true;
                }
                pMatcher->setTimeout(s_nTrainFindMs);
                if (bTrialCapped) {
                    HRegion hoAround;  // 20261121 ZJH 训练框外接矩形再往外一个 dNear：参考点落在这里面才算自己
                    hoAround.GenRectangle1(ptBoxCenter.y() - 2 * dNear, ptBoxCenter.x() - 2 * dNear,
                                           ptBoxCenter.y() + 2 * dNear, ptBoxCenter.x() + 2 * dNear);
                    // 20261121 ZJH 训练图上的件就是 0°：只找 0° 附近（±2°，和模板的角度范围取交）。整圈角度在框周围找要
                    // 5 秒（圆弧 4 训练里这一步）
                    ModelSettings settingsNear = settings;
                    const double dNearLo = std::max(settings.dModelStart, -2.0 * s_dDegToRad);
                    const double dNearHi = std::min(settings.dModelStart + settings.dModelExtent, 2.0 * s_dDegToRad);
                    if (dNearHi > dNearLo) {
                        settingsNear.dModelStart = dNearLo;
                        settingsNear.dModelExtent = dNearHi - dNearLo;
                    }
                    try {
                        trial = trialFind(*pMatcher, hoImage.ReduceDomain(hoAround.Intersection(hoImage.GetDomain())),
                                          settingsNear, ptBoxCenter, dNear);
                    } catch (const HException& ex) {
                        if (ex.ErrorCode() != H_ERR_TIMEOUT) {
                            throw;
                        }
                    }
                    trial.dMs = static_cast<double>(s_nFirstTrialMs);
                    qCInfo(lcCore) << "轮廓匹配：训练图上整图找一次超过" << s_nFirstTrialMs << "ms，不等了；训练框附近"
                                   << (trial.bFound ? "找回了" : "没找回") << "自己，分数" << trial.match.dScore
                                   << "（两段共" << timerFirst.elapsed() << "ms）";
                    if (!trial.bFound) {
                        bTrialCapped = false;  // 20261121 ZJH 附近都找不回：照原样整图找（下面）
                    }
                }
            }
            if (!trial.bFound) {
                ToolResult resultFail;
                if (!fullTrial(resultFail)) {
                    return resultFail;
                }
            }
        }
        // 20261119 ZJH 自动选的模板在训练图上找不回自己（纹理多、对比度低时会这样）：再试 4、3 层
        for (const int nTry : {4, 3}) {
            if (trial.bFound || !bAutoLevels) {
                break;
            }
            auto pOther = std::make_unique<ShapeMatcher>();
            try {
                pOther->create(hoTrain, settings, nTry, &edgeCache);
                pOther->setTimeout(s_nTrainFindMs);
                const TrialFind trialOther = trialFind(*pOther, hoImage, settings, ptBoxCenter, dNear);
                qCInfo(lcCore) << "轮廓匹配：自动模板找不回自己，试" << nTry << "层："
                               << (trialOther.bFound ? "找回" : "找不回");
                if (trialOther.bFound) {
                    pMatcher = std::move(pOther);
                    nLevels = nTry;
                    trial = trialOther;
                }
            } catch (const HException& ex) {
                qCInfo(lcCore) << "轮廓匹配：试" << nTry << "层不行，HALCON 错误码" << ex.ErrorCode();
            }
        }
        // 20261119 ZJH 模板在训练图上都找不到
        if (!trial.bFound) {
            return ToolResult::failure(tool_status::s_nCalcFailed,
                                       QStringLiteral("模板在训练图上都找不到，换个训练框或者把对比度调低试试"));
        }
        // 20261121 ZJH 用时再量一次取快的（头一次找要建缓存、起线程，冷的进程里慢一倍）：后面好几处拿这个用时做决定
        // （要不要挑层数、找全部的预算），不然同一个框在软件里（热的）和基准里（冷的）走的路不一样、结果不一样
        if (trial.dMs <= 500) {
            try {
                const TrialFind trialAgain = trialFind(*pMatcher, hoImage, settings, ptBoxCenter, dNear);
                if (trialAgain.bFound) {
                    trial.dMs = std::min(trial.dMs, trialAgain.dMs);
                }
            } catch (const HException&) {
                // 20261121 ZJH 再量一次出错不影响训练
            }
        }
        stage("建模、找回自己", QStringLiteral("调层数、对比度"));
        // 20261119 ZJH ① 训练图上找一次太慢：多建一层（最多两次）、再试着抬高最低对比度；
        // 复核：还是同一处（0.5 像素内）、分数不低于原来的 85%、确实快了 30% 以上才采用
        const auto sameSpot = [&](const TrialFind& other) {
            return other.bFound &&
                   std::hypot(other.match.dRow - trial.match.dRow, other.match.dCol - trial.match.dCol) <= 0.5 &&
                   other.match.dScore >= 0.85 * trial.match.dScore && other.dMs < 0.7 * trial.dMs;
        };
        // 20261121 ZJH 层数从高往低挑：HALCON 自动定的层数对细长的小标记很保守（用户的短横线 72×20、局部会反：
        // 自动只给 2 层，2000 万像素的图上找一次 2~3 秒；5 层 14~45 ms，五张图分数都在 0.98 以上）。以前是从自动的
        // 层数往上一层一层加、最多加两层，每试一层都要先慢慢找一次，时限用完也到不了 5 层。改成先建能建的最多层
        // （多了 HALCON 自己会减），从上往下试：还在同一处、分数不掉、确实快了、错位副本上也找得到，头一个过关的就用它
        // ——层数多的找得快，试一次只要几十毫秒
        QElapsedTimer timerSpeed;            // 20261121 ZJH 提速这几步自己的时限（前面那次慢的不算在里面）
        const Hlong nLevelsFirst = nLevels;  // 20261121 ZJH 挑层数之前的层数（看后面挑没挑出来）
        // 20261121 ZJH 抬高后的最低对比度（0 = 没抬）。后面层数复核要另建少一层、少两层的模板，新建的模板最低对比度
        // 又回到 HALCON 自动定的值：以前没把抬高的值带过去，层数一减，抬的就白抬了（12mm 字条抬到 10、减一层后存下来
        // 的是 9；用户方案的 1mark 抬到 15、减一层后也丢了），拿来当参照的少两层模板还按低的对比度找，多找出来的碎边
        // 又被算成“漏了”，层数白减
        Hlong nRaisedContrast = 0;
        timerSpeed.start();
        // 建一个模板就要几百毫秒以上的（大框）：找一次超过 100 ms 才试——13 号图圆角框找一次 93 ms，试了 9~6 层全找不回，
        // 白花 9 秒
        if (bAutoLevels && trial.dMs > (nFirstCreateMs <= 300 ? s_dFastFindMs : 100.0)) {
            // 20261121 ZJH 各层数都拿多建层的模板试（找的时候只用前几层）：原来每试一种重建一次，圆弧框建一个 4 秒，这一步 12 秒
            const ShapeMatcher* pTall = bLevelReuse ? tallModel() : pMatcher.get();
            // 20261121 ZJH 实际建成几层（不复用时照原来从“自动 + 6、最多 10”往下一种种建）
            const Hlong nTallGot = !pTall ? 0 : bLevelReuse ? pTall->builtLevels() : nTallWant;
            QSet<Hlong> setTried{nLevels};
            for (Hlong nTry = nTallGot; nTry > nLevels && timerSpeed.elapsed() < 8000; --nTry) {
                std::unique_ptr<ShapeMatcher> pDeeper;
                try {
                    pDeeper = levelVariant(*pTall, nTry, 0);
                    const Hlong nGot = pDeeper->levels();  // 20261121 ZJH 实际用几层（重建时 HALCON 可能减）
                    if (nGot <= nLevels || setTried.contains(nGot)) {
                        continue;
                    }
                    setTried.insert(nGot);
                    pDeeper->setTimeout(std::max<Hlong>(200, static_cast<Hlong>(trial.dMs)));
                    const TrialFind trialDeeper = trialFind(*pDeeper, hoImage, settings, ptBoxCenter, dNear);
                    const bool bStable =
                        sameSpot(trialDeeper) && survivesMisaligned(*pDeeper, hoImage, settings, nGot, trialDeeper);
                    qCInfo(lcCore) << "轮廓匹配：从高往低挑层数，试" << nGot << "层："
                                   << (trialDeeper.bFound ? "找回" : "找不回") << "，分数" << trialDeeper.match.dScore
                                   << "，" << trialDeeper.dMs << "ms（原来" << trial.dMs << "ms），"
                                   << (bStable ? "采用" : "不行");
                    if (bStable) {
                        pDeeper->setTimeout(s_nTrainFindMs);
                        pMatcher = std::move(pDeeper);
                        nLevels = nGot;
                        trial = trialDeeper;
                        break;
                    }
                } catch (const HException& ex) {
                    qCInfo(lcCore) << "轮廓匹配：从高往低挑层数，试" << nTry << "层不行，HALCON 错误码"
                                   << ex.ErrorCode();
                }
            }
        }
        // 20261121 ZJH 头一次没等完、层数又没挑出来：照原样整图找一次，拿到真的用时（找不回、超时照原来的报）
        if (bTrialCapped && pMatcher->levels() == nLevelsFirst) {
            ToolResult resultFail;
            if (!fullTrial(resultFail)) {
                return resultFail;
            }
            if (!trial.bFound) {
                return ToolResult::failure(tool_status::s_nCalcFailed,
                                           QStringLiteral("模板在训练图上都找不到，换个训练框或者把对比度调低试试"));
            }
            timerSpeed.restart();
        }
        for (int nMore = 1; bAutoLevels && nMore <= 2 && trial.dMs > s_dSlowFindMs && timerSpeed.elapsed() < 6000;
             ++nMore) {
            auto pDeeper = std::make_unique<ShapeMatcher>();
            TrialFind trialDeeper;  // 20261120 ZJH 多一层的模板在训练图上找一次
            bool bStable = false;   // 20261120 ZJH 错位副本上也找得到
            try {
                // 20261121 ZJH 现在的模板（或多建层的那个）已经建了更多层：直接多用一层，不重建
                if (bLevelReuse && pMatcher->pShape && pMatcher->builtLevels() > nLevels) {
                    pDeeper = pMatcher->withLevels(nLevels + 1);
                } else if (const ShapeMatcher* pTallMore = bLevelReuse ? tallModel() : nullptr;
                           pTallMore && pTallMore->builtLevels() > nLevels) {
                    pDeeper = pTallMore->withLevels(nLevels + 1);
                } else {
                    pDeeper->create(hoTrain, settings, static_cast<int>(nLevels) + 1, &edgeCache);
                }
                pDeeper->setTimeout(s_nTrainFindMs);
                trialDeeper = trialFind(*pDeeper, hoImage, settings, ptBoxCenter, dNear);
                bStable =
                    sameSpot(trialDeeper) && survivesMisaligned(*pDeeper, hoImage, settings, nLevels + 1, trialDeeper);
            } catch (const HException&) {
                break;  // 20261119 ZJH 模板太小建不了更多层、或试找超时：保留现在的
            }
            // 20261119 ZJH 没变好，或者错位副本上就丢：不加这一层
            if (!bStable) {
                break;
            }
            qCInfo(lcCore) << "轮廓匹配：多建一层" << nLevels + 1 << "，训练图上找一次" << trial.dMs << "->"
                           << trialDeeper.dMs << "ms";
            pMatcher = std::move(pDeeper);
            ++nLevels;
            trial = trialDeeper;
        }
        // 20261120 ZJH 最低对比度自动、又嫌慢：试着抬高（只有形状模板有）
        // 20261121 ZJH 试过把门槛从 120 ms 降到 25 ms（多几个工具能抬）：丝印圆孔那组训练图明暗差 181、抬到 10，
        // 别的图暗得多，35 张只找到 24 张——抬最低对比度只在训练图上验证过，换了打光就可能丢，只在慢得不行时才用
        if (settings.strMethod == s_strShape && settings.nMinContrast == 0 && trial.dMs > s_dSlowFindMs &&
            timerSpeed.elapsed() < 6000) {
            Hlong nAutoContrast = 0;  // 20261119 ZJH 自动定的最低对比度
            pMatcher->levels(&nAutoContrast);
            const double dMinContrast = static_cast<double>(nAutoContrast);
            // 20261121 ZJH 头一档要确实快了三成才抬（sameSpot）；头一档见效了，说明图里碎纹理多、拖慢的就是它，后面两档
            // 只要还在同一处、分数没掉（不低于抬之前的 97%：模板自己的边都比这个对比度强）就接着抬，不再看每一档快了多少：
            // 这时训练图上找一次只有十几毫秒，再量“快没快”量到的是抖动——试过“又快一成半才接着抬”，同一个框连训两次
            // 一次停在 15、一次停在 10，结果各不一样。在软件里实测 12mm 字条（手画框 17×88、局部会反）：训练图上抬到 10 就从 233 ms 降到 18 ms，
            // 15 不再快三成就停在 10；可别的几张图背景亮、划痕多，对比度 10 以上的碎边成千上万（“找全部”一张 3683 个
            // 候选），找一次 400 多毫秒，层数多的快模板还被碎边带偏 12 像素。抬到 20：位置都对、每张 30~90 ms；代价是暗一些的
            // 图上件自己的弱边也被丢掉、分数低一点（第 5 张 0.86 → 0.80，卡在自动门槛上报没找到）
            const double dScoreBeforeRaise = trial.match.dScore;  // 20261121 ZJH 抬之前训练图上自己的分数
            bool bRaisedOnce = false;                             // 20261121 ZJH 头一档已经见效
            for (const double dTry : {10.0, 15.0, 20.0}) {
                if (dTry <= dMinContrast || timerSpeed.elapsed() >= 6000) {
                    continue;
                }
                pMatcher->setMinContrast(static_cast<Hlong>(dTry));
                TrialFind trialContrast;  // 20261120 ZJH 抬了对比度后在训练图上找一次（超时就当没变好）
                try {
                    trialContrast = trialFind(*pMatcher, hoImage, settings, ptBoxCenter, dNear);
                } catch (const HException&) {
                }
                const bool bStillFine = bRaisedOnce && trialContrast.bFound &&
                                        std::hypot(trialContrast.match.dRow - trial.match.dRow,
                                                   trialContrast.match.dCol - trial.match.dCol) <= 0.5 &&
                                        trialContrast.match.dScore >= 0.97 * dScoreBeforeRaise;
                // 20261119 ZJH 没变好：退回上一个值，不再往上抬
                if (!sameSpot(trialContrast) && !bStillFine) {
                    pMatcher->setMinContrast(static_cast<Hlong>(dTry == 10.0 ? dMinContrast : dTry - 5.0));
                    break;
                }
                qCInfo(lcCore) << "轮廓匹配：最低对比度抬到" << dTry << "，训练图上找一次" << trial.dMs << "->"
                               << trialContrast.dMs << "ms";
                trial = trialContrast;
                bRaisedOnce = true;
                nRaisedContrast = static_cast<Hlong>(dTry);
            }
        }
        stage("提速（层数、对比度）", QStringLiteral("核对层数"));
        // 20261120 ZJH 层数复核（层数自动时）：HALCON 自动定的层数偏多，顶层太粗，图里别的件会整个漏掉（用户的矩形测试图：
        // 自动 6 层，标“180度”的那个找不到，4 层就有 0.89 分）。拿少两层的模板在训练图上找一遍当参照，参照里够像的
        // （分数到自己的 70%）现在的模板都得找得到（半个训练框以内），漏了就减一层再来，最多减两层；
        // 参照找一次超过 1.5 秒就不复核了（大图小模板、少两层太慢）
        // 训练区域很大（超过 600×600）的不复核：少两层的大模板建一次、找一次就要好几秒，漏件也主要出在小模板上
        // 训练图上找一次已经超过 150 ms 的也不复核（少两层只会慢得多）
        const bool bLevelCheck = bAutoLevels && boxBounds.dW * boxBounds.dH <= 600.0 * 600.0 && trial.dMs <= 150;
        for (int nDrop = 0; bLevelCheck && nDrop < 2 && nLevels >= 3; ++nDrop) {
            QList<Match> listRef, listNow;
            bool bNowAll = false;  // 20261121 ZJH 现在的模板“找全部”在时限内找完了
            try {
                // 20261121 ZJH 参照就是现在的模板少用两层（共用模板，最低对比度自然一样）
                const std::unique_ptr<ShapeMatcher> pRef = levelVariant(*pMatcher, nLevels - 2, nRaisedContrast);
                ShapeMatcher& ref = *pRef;
                ref.setTimeout(500);
                FindSettings f;
                f.dAngleStart = settings.dModelStart;
                f.dAngleExtent = settings.dModelExtent;
                f.dMinScore = 0.5;
                f.nMatches = 32;
                f.strSubPixel = QStringLiteral("none");
                listRef = ref.find(hoImage, f);
                // 20261121 ZJH 现在的模板先按“找全部”找（给 300 ms），超时才按有限个找。只要有限个时 HALCON 在上层按粗分数
                // 淘汰候选，“漏了”的常常是被淘汰的、不是层数太多看不见——在软件里实测表圈双刻线（手画的框）：有限个时
                // 4 层“漏了 6 处”减到 3 层，3 层找全部又太慢只好只要有限个，31 张里 3 张真的双刻线被挤掉报没找到；
                // 基准进程是冷的、头一次找慢，走了另一条路（6 层、找全部），同样的框就全对
                pMatcher->applyTimeout(300);
                try {
                    listNow = pMatcher->findRaw(hoImage, f, 0);
                    bNowAll = true;
                } catch (const HException& ex) {
                    if (ex.ErrorCode() != H_ERR_TIMEOUT) {
                        throw;
                    }
                    pMatcher->setTimeout(500);
                    listNow = pMatcher->find(hoImage, f);
                }
                pMatcher->setTimeout(s_nTrainFindMs);
            } catch (const HException&) {
                pMatcher->setTimeout(s_nTrainFindMs);
                break;  // 20261120 ZJH 超时、建不了：不复核
            }
            const double dReach = std::min(box.dW, box.dH) / 2;  // 20261120 ZJH 多近算同一个
            int nLost = 0;                                       // 20261120 ZJH 参照里有、现在的模板漏掉的
            for (const Match& mRef : listRef) {
                if (mRef.dScore < 0.7 * trial.match.dScore) {
                    continue;
                }
                const bool bKept = std::any_of(listNow.begin(), listNow.end(), [&](const Match& mNow) {
                    return std::hypot(mNow.dRow - mRef.dRow, mNow.dCol - mRef.dCol) <= dReach;
                });
                nLost += bKept ? 0 : 1;
            }
            if (nLost == 0) {
                break;
            }
            // 20261120 ZJH 减一层：减完在训练图上还得找得回自己
            // 20261121 ZJH 减一层就是现在的模板少用一层（共用模板，抬高的最低对比度自然带着）
            std::unique_ptr<ShapeMatcher> pFewer;
            TrialFind trialFewer;
            try {
                pFewer = levelVariant(*pMatcher, nLevels - 1, nRaisedContrast);
                pFewer->setTimeout(s_nTrainFindMs);
                trialFewer = trialFind(*pFewer, hoImage, settings, ptBoxCenter, dNear);
            } catch (const HException&) {
                break;
            }
            if (!trialFewer.bFound) {
                break;
            }
            // 20261121 ZJH 现在的层数“找全部”找得动、减一层就找不动了：不减。找全部是有现场图依据的（表圈那组 177 张：
            // 只要有限个时 20 多张真的双刻线被像它的单刻线挤掉），漏掉的那处多半只是个像它的东西（分数到自己的七成就算）
            if (bNowAll) {
                FindSettings fAll;
                fAll.dAngleStart = settings.dModelStart;
                fAll.dAngleExtent = settings.dModelExtent;
                fAll.dMinScore = 0.5;
                fAll.nMatches = 8;
                fAll.strSubPixel = QStringLiteral("least_squares");
                fAll.dGreediness = tunedNumber(params, QStringLiteral("greediness"), s_dAutoGreediness);
                bool bFewerAll = true;
                pFewer->applyTimeout(static_cast<Hlong>(std::clamp(2.0 * trialFewer.dMs, 150.0, 600.0)));
                try {
                    pFewer->findRaw(hoImage, fAll, 0);
                } catch (const HException& ex) {
                    if (ex.ErrorCode() != H_ERR_TIMEOUT) {
                        throw;
                    }
                    bFewerAll = false;
                }
                if (!bFewerAll) {
                    qCInfo(lcCore) << "轮廓匹配：" << nLevels << "层时图里有" << nLost
                                   << "处少两层找得到的漏了，但减一层“找全部”就找不动了，不减";
                    break;
                }
                pFewer->setTimeout(s_nTrainFindMs);
            }
            qCInfo(lcCore) << "轮廓匹配：" << nLevels << "层时图里有" << nLost << "处少两层找得到的漏了，减到"
                           << nLevels - 1 << "层";
            pMatcher = std::move(pFewer);
            --nLevels;
            trial = trialFewer;
        }
        // 20261120 ZJH 允许形变把关：形变放得大，件在训练图上自己都定不准——每个轮廓点都能挪 N 像素，整个模板转一点、
        // 挪一点分数几乎不掉（用户的整只件大框 2120×2690、填 5% = 32 像素：训练图上找自己偏了 14 像素、转了 1.1°，
        // 分数还有 0.98；填 0 就分毫不差），大模板上还慢（纹理模板找一次十秒）。带着形变在训练图上找一次，
        // 要在时限内找回自己、训练框的角偏不到 1 像素；不行就减半再试，直到行或者减到 0。
        // 自动调参时照降下来的用（存 deformAutoPx），没勾只提醒
        int nDeformTrain = deformPixels(params);  // 20261120 ZJH 训练里后面各步用的形变像素
        QString strDeformNote;                    // 20261120 ZJH 降了 / 该降时给人看的话
        params.set(QStringLiteral("deformAutoPx"), JsonNode::number(-1));
        if (nDeformTrain > 0 && pMatcher->pShape) {
            const double dLever = 0.5 * std::hypot(box.dW, box.dH);  // 20261120 ZJH 转角折成框角挪多少像素
            // 20261121 ZJH 试过把时限压到 100 ms 以内：用户大框 32 像素超时、降到 16 像素，运行时反而从 80 ms 变成
            // 215 ms（HALCON 带形变的用时不随像素数单调），改回来；超过 100 ms 由训练完的提示说
            const double dBudgetMs = std::max(500.0, 4.0 * trial.dMs);
            FindSettings f;
            f.dAngleStart = settings.dModelStart;
            f.dAngleExtent = settings.dModelExtent;
            f.nMatches = 4;
            f.dMinScore = pMatcher->bClean ? 0.3 : 0.5;
            const int nAsked = nDeformTrain;
            double dWorstOff = 0;  // 20261120 ZJH 填的形变下偏了多少（−1 = 超时没找完）
            int nOk = nAsked;      // 20261120 ZJH 行的形变像素
            for (; nOk > 0; nOk /= 2) {
                f.nMaxDeformation = nOk;
                double dOff = -1;
                pMatcher->applyTimeout(static_cast<Hlong>(dBudgetMs));
                try {
                    const QList<Match> listDeformed = pMatcher->findRaw(hoImage, f, f.nMatches);
                    dOff = 1e9;
                    for (const Match& m : listDeformed) {
                        dOff = std::min(dOff, std::hypot(m.dRow - trial.match.dRow, m.dCol - trial.match.dCol) +
                                                  std::abs(m.dAngle - trial.match.dAngle) * dLever);
                    }
                } catch (const HException& ex) {
                    if (ex.ErrorCode() != H_ERR_TIMEOUT) {
                        pMatcher->setTimeout(s_nTrainFindMs);
                        throw;
                    }
                }
                qCInfo(lcCore) << "轮廓匹配：允许形变" << nOk << "像素，训练图上找自己偏" << dOff
                               << "像素（−1 = 超时）";
                if (nOk == nAsked) {
                    dWorstOff = dOff;
                }
                // 20261120 ZJH 没勾自动调参：只量填的这一档
                if ((dOff >= 0 && dOff <= 1.0) || !autoTuneOn(params)) {
                    break;
                }
            }
            pMatcher->setTimeout(s_nTrainFindMs);
            const QString strWhy = dWorstOff < 0     ? QStringLiteral("找一次超过 %1 毫秒").arg(dBudgetMs, 0, 'f', 0)
                                   : dWorstOff > 1e8 ? QStringLiteral("找不回自己")
                                                     : QStringLiteral("自己都偏了 %1 像素").arg(dWorstOff, 0, 'f', 1);
            if (autoTuneOn(params) && nOk < nAsked) {
                nDeformTrain = nOk;
                params.set(QStringLiteral("deformAutoPx"), JsonNode::number(nOk));
                strDeformNote =
                    QStringLiteral("允许形变填的折合 %1 像素，训练图上%2，自动降到%3")
                        .arg(nAsked)
                        .arg(strWhy, nOk > 0 ? QStringLiteral(" %1 像素").arg(nOk) : QStringLiteral("不允许形变"));
            } else if (!autoTuneOn(params) && (dWorstOff < 0 || dWorstOff > 1.0)) {
                strDeformNote =
                    QStringLiteral("允许形变折合 %1 像素，训练图上%2：把「允许形变」调小，或者勾上「自动调参」")
                        .arg(nAsked)
                        .arg(strWhy);
            }
        }
        // 20261120 ZJH 找全部还是只要有限个：在训练图上按“找全部”实测一次，给的时间是有限个那种找法的两倍
        // （至少 150 ms、最多 600 ms），没超就以后都找全部（存 findAll、findAllMs），超了就照旧只要有限个
        bool bFindAll = false;
        double dFindAllMs = 0;
        {
            FindSettings f;
            f.dAngleStart = settings.dModelStart;
            f.dAngleExtent = settings.dModelExtent;
            f.dMinScore = std::min(minScoreOf(params), 0.5);
            f.nMatches = 8;
            f.strSubPixel = QStringLiteral("least_squares");
            f.dGreediness = tunedNumber(params, QStringLiteral("greediness"), s_dAutoGreediness);
            f.nMaxDeformation = nDeformTrain;
            f.bAll = true;
            f.dAllBudgetMs = std::clamp(2.0 * trial.dMs, 150.0, 600.0);
            QElapsedTimer timerAll;
            timerAll.start();
            // 20261120 ZJH 只试“找全部”这一种，超了就算了，不退回去再找一遍有限个的（大框、允许形变时那一遍要十秒）
            try {
                pMatcher->applyTimeout(static_cast<Hlong>(f.dAllBudgetMs));
                pMatcher->findRaw(hoImage, f, 0);
                bFindAll = true;
            } catch (const HException&) {
                bFindAll = false;
            }
            pMatcher->setTimeout(s_nTrainFindMs);
            dFindAllMs = timerAll.nsecsElapsed() / 1e6;
            qCInfo(lcCore) << "轮廓匹配：训练图上找全部" << (bFindAll ? "用了" : "超过了") << dFindAllMs << "ms（预算"
                           << f.dAllBudgetMs << "），以后" << (bFindAll ? "找全部" : "只要有限个");
        }
        params.set(QStringLiteral("findAll"), JsonNode::boolean(bFindAll));
        params.set(QStringLiteral("findAllMs"), JsonNode::number(bFindAll ? dFindAllMs : 0.0));
        stage("实测找全部");
        // 20261120 ZJH 训练图上自己的分数（运行时拿它衡量“找到的件够不够像”）
        params.set(QStringLiteral("trainScore"), JsonNode::number(trial.match.dScore));
        // 20261120 ZJH 「大小会变吗」是自动、模板又是按件外形建的：顺带建一个带缩放的（0.5~2 倍），运行时量大小用。
        // 20261121 ZJH 拿原图的边建的模板：训练框小（不超过 s_dProbeMaxArea）的也建——在软件里实测 8mm 三圆（94×244 的框、
        // 缺省的“自动”）：6 张里 4 张拍得远近不一样，按原大小只有 0.57~0.67 分，报没找到；选“同比”才 6/6。带缩放的模板
        // 和原模板用同一块区域建（去碎边时是那条窄带），参考点才一样。大框不建：带缩放的大模板建一次几十秒、几百兆
        params.setModel(s_strScaleExt, QByteArray());
        const bool bProbeFromImage = !pMatcher->bOutline;  // 20261121 ZJH 量大小用的模板是不是拿原图的边建的
        params.set(QStringLiteral("scaleProbeFromImage"), JsonNode::boolean(bProbeFromImage));
        if (settings.bAutoScale && pMatcher->pShape &&
            (pMatcher->bOutline || boxBounds.dW * boxBounds.dH <= s_dProbeMaxArea)) {
            try {
                ShapeMatcher probe;
                bool bProbeOk = false;
                if (pMatcher->bOutline) {
                    probe.create(hoTrain, probeSettings(settings), 0);
                    bProbeOk = probe.bOutline;
                } else {
                    const ModelSettings settingsProbe = probeSettings(settings, true);
                    // 20261121 ZJH 层数照原模板的给（HALCON 自动定的层数对小标记太少，整图找不动；多了它自己会减）
                    probe.create(pMatcher->bFromEdges ? hoTrain.ReduceDomain(pMatcher->hoBand) : hoTrain, settingsProbe,
                                 static_cast<int>(nLevels));
                    Hlong nMainContrast = 0;  // 20261121 ZJH 原模板现在的最低对比度（训练里可能抬过）
                    pMatcher->levels(&nMainContrast);
                    if (nMainContrast > 0) {
                        probe.setMinContrast(nMainContrast);
                    }
                    // 20261121 ZJH 训练图上按运行时那一遍的找法实测一次：① 和原大小那一遍加起来超过上限的九成就不用（没找到的
                    // 图每张都要多花这么多，12mm 字条手画框这一遍 80~120 ms）；② 除了自己以外最像的那个分数 + 0.05 当这一遍的门槛——
                    // 缩到 0.5 倍时像它的东西多得多，按原大小定的门槛拦不住（表圈手画框：0.55 倍、0.88 分的一处单刻线被当成
                    // 转到 18° 的双刻线报找到）
                    FindSettings fs = scaledPassSettings(settings, 8);
                    probe.applyTimeout(static_cast<Hlong>(s_dRunLimitMs));
                    // 用时量两次取快的（头一次要建缓存，冷热不同，见训练里“找回自己”那一步）
                    QList<Match> listProbe;
                    bool bProbeFast = true;
                    double dProbeMs = 1e9;
                    for (int nTimes = 0; nTimes < 2 && bProbeFast; ++nTimes) {
                        QElapsedTimer timerProbe;
                        timerProbe.start();
                        try {
                            listProbe = probe.findRaw(hoImage, fs, 0);
                        } catch (const HException& ex) {
                            if (ex.ErrorCode() != H_ERR_TIMEOUT) {
                                throw;
                            }
                            bProbeFast = false;
                        }
                        dProbeMs = std::min(dProbeMs, timerProbe.nsecsElapsed() / 1e6);
                    }
                    // 20261121 ZJH 没找到的图上两遍都要找：原大小那一遍（训练图上找一次的用时）加这一遍不超过上限的九成才用
                    bProbeFast = bProbeFast && trial.dMs + dProbeMs <= 0.9 * s_dRunLimitMs;
                    double dProbeFake = 0;  // 20261121 ZJH 训练图里除了自己以外，带缩放找出来最像的那个分数
                    // 20261121 ZJH 带缩放的模板自己的参考点和原模板的不一定是同一个点（模板区域不完全一样，参考点是区域的重心）：
                    // 训练图上它找到的自己（角度 0、1 倍）和原模板找到的位置差多少，记下来，运行时按找到的角度、大小换算回去。
                    // 合成用例里不换算差 8 像素（L 形件小了四分之一时）
                    bool bSelfSeen = false;
                    for (const Match& m : listProbe) {
                        if (std::hypot(m.dRow - trial.match.dRow, m.dCol - trial.match.dCol) > dNear) {
                            dProbeFake = std::max(dProbeFake, m.dScore);
                        } else if (!bSelfSeen && std::abs(m.dAngle) < 1.0 * s_dDegToRad &&
                                   std::abs(m.dScaleR - 1.0) < 0.02) {
                            bSelfSeen = true;
                            params.set(QStringLiteral("scaleProbeOffset"),
                                       pointNode((correctedRef(trial.match) - correctedRef(m)) / m.dScaleR));
                        }
                    }
                    bProbeFast = bProbeFast && bSelfSeen;  // 20261121 ZJH 训练图上找不回自己的不用
                    const double dProbeGate = dProbeFake > 0 ? std::min(0.98, dProbeFake + 0.05) : 0.0;
                    params.set(QStringLiteral("scaleProbeGate"), JsonNode::number(dProbeGate));
                    qCInfo(lcCore) << "轮廓匹配：带缩放整图找一遍（量大小用）在训练图上" << dProbeMs
                                   << "ms，像它的东西最高" << dProbeFake << "，门槛" << dProbeGate
                                   << (bProbeFast ? "，用" : "，太慢不用");
                    bProbeOk = bProbeFast;
                }
                if (bProbeOk) {
                    params.setModel(s_strScaleExt, probe.serialize());
                }
            } catch (const HException& ex) {
                qCInfo(lcCore) << "轮廓匹配：量大小用的模板没建成，HALCON 错误码" << ex.ErrorCode();
            }
            stage("量大小用的模板");
        }
        // 20261120 ZJH 存模板：只留这一种，另一种清掉（换了匹配方式时旧的不能留着误用）
        params.setModel(s_strShapeExt, settings.strMethod == s_strShape ? pMatcher->serialize() : QByteArray());
        // 20261121 ZJH 模板可能多建了几层（挑层数时建的），找的时候只用前这么多层
        params.set(QStringLiteral("levelsUse"), JsonNode::number(static_cast<double>(pMatcher->nLevelsUse)));
        params.setModel(s_strNccExt, settings.strMethod == s_strNcc ? pMatcher->serialize() : QByteArray());
        params.set(QStringLiteral("modelKind"), JsonNode::string(settings.strMethod));
        params.set(QStringLiteral("origin"), pointNode(ptOrigin));
        // 20261119 ZJH 模板参考点：不信“训练区域重心”这个说法（实测和 HALCON 报告的位置差零点几像素），
        // 直接在训练图上找一次，以 HALCON 报告的位置为准
        params.set(QStringLiteral("ref"), pointNode(QPointF(trial.match.dCol, trial.match.dRow)));
        params.set(QStringLiteral("trained"), JsonNode::boolean(true));
        params.set(QStringLiteral("imgW"), JsonNode::number(nWidth));  // 20261119 ZJH 记下训练图尺寸，运行时核对
        params.set(QStringLiteral("imgH"), JsonNode::number(nHeight));
        params.set(QStringLiteral("trainSig"), trainSignature(params));  // 20261120 ZJH 训练指纹
        params.set(QStringLiteral("grayOrigin"),
                   pointNode(ptOrigin));  // 20261120 ZJH 灰度模板是绕这个点建的（定位点以后挪了也照样对）
        // 20261120 ZJH ⑤ 训练时定下的最低对比度：用户填过又清回 0 时恢复成它（缓存的模板上改过的值不能一直留着）
        Hlong nTrainedMinContrast = 0;  // 20261120 ZJH 训练定下的最低对比度（自动优化的候选也用它）
        if (pMatcher->pShape) {
            pMatcher->levels(&nTrainedMinContrast);
            params.set(QStringLiteral("minContrastTrained"),
                       JsonNode::number(static_cast<double>(nTrainedMinContrast)));
        }
        QStringList listNotes;  // 20261119 ZJH 训练成功时给人看的提醒
        if (!strDeformNote.isEmpty()) {
            listNotes << strDeformNote;
        }
        stage("层数复核", QStringLiteral("建灰度模板"));
        // 20261119 ZJH ② 灰度模板：定位点、角度 0 时的局部坐标；涂掉的像素不进
        GrayTemplate tpl;
        QString strGrayErr;
        // 20261120 ZJH 去碎边建的模板：精修用的边缘带采样只取主要边那条带（再宽 2 像素）上的像素。网纹是周期花纹，
        // 留在精修里会把位置拉到差一个花纹周期的地方、灰度相似度照样很高（13 号图实测偏 1~3 像素）；
        // 整框网格（认人、灰度相似度）照旧取整框：只取窄带的话件与件之间边的细节差别占比大，相似度掉到 0.7 多
        const std::function<bool(int, int)> fnEdgeKeep =
            pMatcher->bFromEdges ? regionTester(pMatcher->hoBand.DilationCircle(2.0)) : std::function<bool(int, int)>();
        // 20261120 ZJH 涂掉的、转出训练区域的像素都不要
        std::function<bool(int, int)> fnMasked = maskTester(listStrokes, boxBounds);
        if (box.dAngleDeg != 0) {
            fnMasked = [fnBrush = fnMasked, box](int x, int y) {
                return (fnBrush && fnBrush(x, y)) || !box.contains(x, y);
            };
        }
        // 20261120 ZJH 噪声重、按件的外形建的模板不建灰度模板：这种图上同样的件互相的灰度相似度也只有 0.45~0.75
        // （crosses 那组），拿它当门槛会把真的件拒掉（五个十字只剩一两个），拿它精修也修不准
        if (pMatcher->bClean) {
            strGrayErr = QStringLiteral("图的噪声重，灰度靠不住");
        }
        if (!pMatcher->bClean &&
            buildGrayTemplate(imgWork, boxBounds.dX, boxBounds.dY, boxBounds.dW, boxBounds.dH, ptOrigin, s_dGraySigma,
                              s_nMaxGraySamples, tpl, strGrayErr, fnMasked, fnEdgeKeep)) {
            params.setModel(s_strGrayExt, tpl.serialize());
        } else {
            params.setModel(s_strGrayExt, QByteArray());
            listNotes << QStringLiteral("灰度精修和灰度相似度检查用不了（%1），只按轮廓定位，认错地方也查不出来")
                             .arg(strGrayErr);
        }
        stage("灰度模板", QStringLiteral("测是不是旋转对称"));
        // 20261119 ZJH ④ 旋转对称（不缩放时才测）：只在参考点附近找一圈，同一处、转过一个角度还能高分找到的，就是对称
        double dPeriodDeg = 0;
        // 20261120 ZJH 近似对称：转一个周期轮廓分数只掉一点（不到 20%，又没到“一模一样”），头尾靠框里一小块东西分
        // （用户的矩形测试图：圆角矩形靠一头的箭头分头尾，颠倒的两种摆法轮廓分数 0.82 对 0.81）。记下周期和中心，
        // 运行时按整框灰度挑头尾
        double dNearDeg = 0;
        QPointF ptNearCenter;
        bool bAnyAngle = false;  // 20261120 ZJH 转到不是周期的角度也差不多（圆、圆环）：不算近似对称
        QPointF ptSymCenter(trial.match.dCol, trial.match.dRow);  // 20261120 ZJH 对称中心（训练图坐标）
        // 20261120 ZJH 明暗图案、训练区域大（超过 300×300）、角度范围又不是整圈时不测：要另建一个整圈的灰度模板，
        // 1300×1300 的框建一次 44 秒（圆弧那几张实测）
        // 轮廓的大框（超过 600×600）同理：整圈的轮廓模板建一次、找一次要三四秒
        const double dBoxArea = boxBounds.dW * boxBounds.dH;  // 20261120 ZJH 训练区域外接框的面积
        const bool bSkipSymmetry = settings.dModelExtent < 2 * std::numbers::pi - 1e-6 &&
                                   dBoxArea > (settings.strMethod == s_strNcc ? 300.0 * 300.0 : 600.0 * 600.0);
        if (bSkipSymmetry) {
            listNotes << QStringLiteral(
                "没测是不是旋转对称（训练区域大，测一次要很久）；件转半圈一个样、又可能整圈转的话，"
                "把角度范围设成 180 再训练");
        }
        if (settings.strScale == QStringLiteral("none") && !bSkipSymmetry) {
            // 20261119 ZJH 参考点附近：至少一个顶层格子那么大（太小的话金字塔上层没有可搜的位置，一个也找不到）；
            // 20261120 ZJH 框没套正在标记上时，转过去的参考点落在 2c − r，离自己最远差一个框，范围放到框那么大
            HRegion hoNear;
            const double dHalf = std::max(std::ldexp(1.0, static_cast<int>(nLevels)) + 2,
                                          std::max(box.dW, box.dH));  // 20261119 ZJH 半边长
            hoNear.GenRectangle1(trial.match.dRow - dHalf, trial.match.dCol - dHalf, trial.match.dRow + dHalf,
                                 trial.match.dCol + dHalf);
            FindSettings f;
            f.dAngleStart = -std::numbers::pi;
            f.dAngleExtent = 2 * std::numbers::pi;
            // 20261121 ZJH 交给 HALCON 的最低分数不超过 0.5，找完再按“到自己的八成”筛：最低分数给高了 HALCON 在金字塔
            // 上层就把候选淘汰掉（和运行时同一个道理）——工mark 在 4 层的模板上，转 180° 的那个最终有 0.988 分，
            // 最低分数给 0.8 时却不回来，没测出对称，后面的方向核对把它当成“方向靠一小块东西定”，5 张拒掉 1 张
            // （5 层的模板上回得来，所以时好时坏）。个数也从 8 个放到 64 个
            const double dTurnedMin = 0.8 * trial.match.dScore;
            f.dMinScore = std::min(0.5, dTurnedMin);
            f.nMatches = 64;
            f.dOverlap = 1.0;
            f.strSubPixel = QStringLiteral("least_squares");
            QList<Match> listTurned;  // 20261120 ZJH 转一圈找到的
            try {
                // 20261127 ZJH 测对称用几层金字塔（0 = 模板现在用几层就几层）。层数多时模板在顶层只剩几个点，转过去的
                // 那个候选在顶层和别的分不出来、被淘汰，测不出对称，也没有任何报错，后面头尾可能认反（横条的模板 6 层起
                // 就这样，见 tst_halcon_tools::shapeSymmetricManyLevels）。对称是模板本身的性质，不该看为了找得快多用了几层：
                // 自动层数、提速那一步又加过层的——机器忙时量出来的“找一次要多久”虚高，会多加好几层——用加层之前的层数；
                // 手填层数的，往下减到顶层有 s_nSymTopPoints 个点为止。只有形状模板认“这次用几层”，灰度模板照原样
                Hlong nSymLevels = 0;
                if (pMatcher->pShape && bAutoLevels && nLevels > nLevelsFirst) {
                    nSymLevels = nLevelsFirst;
                } else if (pMatcher->pShape && !bAutoLevels) {
                    Hlong nEnough = nLevels;  // 20261127 ZJH 顶层点数够的最高那一层
                    while (nEnough > 1 && pMatcher->topLevelPoints(nEnough) < s_nSymTopPoints) {
                        --nEnough;
                    }
                    nSymLevels = nEnough < nLevels ? nEnough : 0;
                }
                f.nLevelsUse = nSymLevels;
                if (nSymLevels > 0) {
                    qCInfo(lcCore) << "轮廓匹配：测对称用" << nSymLevels << "层（模板现在用" << nLevels << "层）";
                }
                // 20261120 ZJH 角度范围不到一整圈时模板转不出另一个周期：另建一个整圈的临时模板只用来测对称
                // （范围小也会头尾认反：手表横条实际转了 181°，±15° 里照样按 0.9° 对上）
                std::unique_ptr<ShapeMatcher> pTurnAll;
                ShapeMatcher* pTurner = pMatcher.get();
                if (settings.dModelExtent < 2 * std::numbers::pi - 1e-6) {
                    ModelSettings settingsAll = settings;
                    settingsAll.dModelStart = -std::numbers::pi;
                    settingsAll.dModelExtent = 2 * std::numbers::pi;
                    pTurnAll = std::make_unique<ShapeMatcher>();
                    pTurnAll->create(hoTrain, settingsAll, static_cast<int>(nLevels), &edgeCache);
                    pTurner = pTurnAll.get();
                }
                pTurner->setTimeout(3000);  // 20261120 ZJH 只是测对称，不值得等太久
                listTurned = pTurner->find(hoImage.ReduceDomain(hoNear), f);
            } catch (const HException& ex) {
                // 20261127 ZJH 超时才是“找得太慢”；别的错把错误号写出来，不混成一句
                listNotes << (ex.ErrorCode() == H_ERR_TIMEOUT
                                  ? QStringLiteral("没测出是不是旋转对称（找得太慢）")
                                  : QStringLiteral("没测出是不是旋转对称（HALCON 错误 %1）").arg(ex.ErrorCode()));
            }
            const QPointF ptSelf = correctedRef(trial.match);  // 20261120 ZJH 自己的参考点（已修正）
            listTurned.removeIf([&](const Match& m) { return m.dScore < dTurnedMin; });
            for (const Match& m : listTurned) {
                const double dDeg =
                    std::abs(m.dAngle - trial.match.dAngle) / s_dDegToRad;  // 20261119 ZJH 和自己差的角度
                const double dWrapped = std::min(dDeg, 360.0 - dDeg);
                // 20261119 ZJH 转了一个明显的角度还找得到：按 360/n 取最近的周期
                if (dWrapped <= 10) {
                    continue;
                }
                // 20261120 ZJH 对称中心 c：转 φ 后参考点到了 r'，r' = c + M(φ)(r − c) ⇒ c = (I − M)⁻¹(r' − M r)
                const double dPhi = m.dAngle - trial.match.dAngle;
                const double dC = std::cos(dPhi), dS = std::sin(dPhi);
                const QPointF ptTurned = correctedRef(m);
                // 20261120 ZJH M(φ) = [[c, s], [−s, c]]（与 poseToImage 同式）
                const double dBx = ptTurned.x() - (dC * ptSelf.x() + dS * ptSelf.y());
                const double dBy = ptTurned.y() - (-dS * ptSelf.x() + dC * ptSelf.y());
                // 20261120 ZJH I − M = [[1 − c, −s], [s, 1 − c]]，行列式 (1 − c)² + s²
                const double dDet = (1 - dC) * (1 - dC) + dS * dS;
                if (dDet <= 1e-9) {
                    continue;
                }
                const QPointF ptCenter(((1 - dC) * dBx + dS * dBy) / dDet, (-dS * dBx + (1 - dC) * dBy) / dDet);
                // 20261120 ZJH 对称中心要在训练框里（转过去对上的是框里这个标记自己），分数也几乎不掉
                // （一头多个点的横条翻过来再顺着条挪一截也有 0.94，真对称的现场 mark 在 0.99 以上）。
                // 以前要求转过去的参考点离自己 2 像素内，框没套正时参考点不在对称中心，测不出对称
                if (!box.contains(ptCenter.x(), ptCenter.y())) {
                    continue;
                }
                if (m.dScore < s_dSymScoreRatio * trial.match.dScore) {
                    bool bOnPeriod = false;  // 20261120 ZJH 这个角度是不是某个周期
                    for (const int n : {2, 3, 4, 6, 8}) {
                        bOnPeriod = bOnPeriod || std::abs(dWrapped - 360.0 / n) < 3;
                    }
                    bAnyAngle = bAnyAngle || !bOnPeriod;
                    for (const int n : {2, 3, 4, 6, 8}) {
                        if (std::abs(dWrapped - 360.0 / n) < 3 && (dNearDeg == 0 || 360.0 / n < dNearDeg)) {
                            dNearDeg = 360.0 / n;
                            ptNearCenter = ptCenter;
                        }
                    }
                    continue;
                }
                for (const int n : {2, 3, 4, 6, 8}) {
                    if (std::abs(dWrapped - 360.0 / n) < 3 && (dPeriodDeg == 0 || 360.0 / n < dPeriodDeg)) {
                        dPeriodDeg = 360.0 / n;
                        ptSymCenter = ptCenter;
                    }
                }
            }
        }
        params.set(QStringLiteral("symDeg"), JsonNode::number(dPeriodDeg));
        params.set(QStringLiteral("symCenter"), pointNode(ptSymCenter));
        // 20261120 ZJH 近似对称只在不是“一模一样”的对称、又有整框灰度模板时用
        const bool bNearSym = dPeriodDeg == 0 && dNearDeg > 0 && !bAnyAngle && !tpl.vecBoxU.empty();
        params.set(QStringLiteral("nearSymDeg"), JsonNode::number(bNearSym ? dNearDeg : 0.0));
        params.set(QStringLiteral("nearSymCenter"), pointNode(bNearSym ? ptNearCenter : QPointF()));
        if (bNearSym) {
            listNotes << QStringLiteral("框里的件转 %1° 轮廓差不多，头尾按框里的灰度分").arg(dNearDeg);
        }
        // 20261120 ZJH 靠一小块东西定方向的件（圆环上的箭头）：原地转别的角度轮廓分数只低一点（到了自己的 90%），
        // 这“一点”就是定方向那块东西的分量。记下来，运行时每个件原地核对：差得不到训练时的四成，说明这个件上没有
        // 那块东西，方向定不下来，报没找到（用户 2026-11-20 定：圆形测试图里没有箭头的圆环不能算找到）。
        // 一模一样的对称、近似对称（头尾按灰度分）的不用这个；差不到 0.01 的是本来就没方向的件（圆孔），也不查
        double dOrientGap = 0;
        if (pMatcher->pShape && settings.strScale == QStringLiteral("none") && dPeriodDeg == 0 && !bNearSym) {
            try {
                pMatcher->setTimeout(1500);
                const double dHalfTurn =
                    std::max(std::ldexp(1.0, static_cast<int>(nLevels)) + 2, 0.25 * std::max(box.dW, box.dH));
                const TurnScores turn = turnScores(*pMatcher, hoImage, settings, trial.match.dRow, trial.match.dCol,
                                                   trial.match.dAngle, 0.7 * trial.match.dScore, dHalfTurn);
                if (turn.dSame > 0 && turn.dOther >= 0.9 * turn.dSame && turn.dSame - turn.dOther >= 0.01) {
                    dOrientGap = turn.dSame - turn.dOther;
                    listNotes << QStringLiteral(
                                     "这个件转别的角度轮廓分数只低 %1，方向靠框里一小块东西定；"
                                     "找的时候没有这块东西的件算没找到")
                                     .arg(dOrientGap, 0, 'f', 2);
                }
            } catch (const HException&) {
                // 20261120 ZJH 超时就不查方向
            }
            pMatcher->setTimeout(s_nTrainFindMs);
        }
        params.set(QStringLiteral("orientGap"), JsonNode::number(dOrientGap));
        // 20261120 ZJH ⑦ 对称的标记分头尾：框里转一个周期一模一样，件又可能整圈转（表盘上的横条）时，角度只能靠框外分。
        // 以对称中心为圆心、框的长边为半径取一圈灰度；训练图上转一个周期后明显不像了才存，运行时按它挑头尾
        params.setModel(s_strHeadExt, QByteArray());
        // 20261120 ZJH 噪声重、按件的外形建的模板不靠框外一圈的灰度分头尾：这种图上灰度靠不住（同上面不建灰度模板），
        // 分错了件就被扔掉（crosses 那组大一点的框：五个十字只报出三四个）
        if (dPeriodDeg > 0 && pMatcher->bClean) {
            listNotes << QStringLiteral("框里的标记转 %1° 一样，图的噪声重、分不出头尾，角度只给到离 %2° 最近的那个")
                             .arg(dPeriodDeg)
                             .arg(params.number(QStringLiteral("angleCenter")));
        }
        if (dPeriodDeg > 0 && !pMatcher->bClean && settings.strMetric != QStringLiteral("ignore_local_polarity")) {
            GrayTemplate tplHead;
            const double dRadius = std::max({box.dW, box.dH, s_dHeadMinRadius});
            if (buildDiscTemplate(imgWork, ptSymCenter, dRadius, tplHead, maskTester(listStrokes, boxBounds))) {
                const int nTurns = static_cast<int>(std::lround(360.0 / dPeriodDeg));
                // 20261120 ZJH 圆盘是按训练图原样（角度 0）取的；训练图上找自己时 HALCON 可能给的是转过一个周期的角度，不能拿它当基准
                double dMostAlike = -1;  // 20261120 ZJH 转过一个、几个周期后和自己最像的相关系数
                for (int k = 1; k < nTurns; ++k) {
                    const double dValue =
                        boxCorrelation(imgWork, tplHead, Pose2D{ptSymCenter.x(), ptSymCenter.y(), k * dPeriodDeg});
                    dMostAlike = std::max(dMostAlike, settings.strMetric == QStringLiteral("ignore_global_polarity")
                                                          ? std::abs(dValue)
                                                          : dValue);
                }
                if (dMostAlike <= 1 - s_dHeadTrainGap) {
                    params.setModel(s_strHeadExt, tplHead.serialize());
                    listNotes << QStringLiteral("框里的标记转 %1° 一样，按框外一圈的灰度分头尾").arg(dPeriodDeg);
                } else {
                    listNotes << QStringLiteral(
                                     "框里的标记转 %1° 一样，框外一圈也分不出头尾，角度只给到离 %2° 最近的那个；"
                                     "件会转过半个周期的话，把框扩到带方向的东西上")
                                     .arg(dPeriodDeg)
                                     .arg(params.number(QStringLiteral("angleCenter")));
                }
            }
        }
        stage("对称、头尾", QStringLiteral("找图里像它的东西"));
        // 20261119 ZJH ⑤ 干扰物：训练图里除自己以外像它的东西。20261120 ZJH 不只提醒：勾着「自动调参」时按它们自动定门槛
        // （现场图依据：表圈双刻线那组，单刻线分数 0.77~0.82、灰度相似度却有 0.95，只有分数分得开；1mark 旁边那个分数
        // 0.98、灰度相似度 0.49，只有灰度分得开；一个全局门槛顾不了）。每个像它的东西：
        //   分数不到自己的 85% → 靠分数拦：分数门槛比它高 0.1（不超过它和自己的中点）；
        //   否则灰度相似度不到 0.85 → 靠灰度拦：灰度门槛比它高 0.1（不超过它和 1 的中点）；
        //   （高 0.1 的依据：表圈训练图上单刻线 0.79，别的图上最高 0.82，真的最低 0.92；丝印圆孔训练图上 0.42，
        //   真的最低 0.57——取中点 0.68 会把真的拒掉）
        //   分数到了自己的 90%、灰度相似度也到 0.95 → 算“图里还有一样的件”（要都找出来用「找几个」）；
        //   其余（分数高、灰度相似度在 0.85~0.95）→ 分不开，提醒换训练区域。
        // 没有要靠灰度拦的：灰度门槛放到 0.5（现场图：对的件被打光、没对准拉到 0.64，认错的 0.49）
        params.set(QStringLiteral("minScoreAuto"), JsonNode::number(0));
        params.set(QStringLiteral("minScoreAutoMulti"), JsonNode::number(0));
        params.set(QStringLiteral("minCorrAuto"), JsonNode::number(0));
        {
            pMatcher->setTimeout(2000);  // 20261119 ZJH 只是提醒，不值得等太久
            QList<Match> listOthers;
            try {
                FindSettings f;
                f.dAngleStart = settings.dModelStart;
                f.dAngleExtent = settings.dModelExtent;
                f.dMinScore = 0.3;
                f.nMatches = 16;
                f.strSubPixel = QStringLiteral("least_squares");
                f.bAll = bFindAll;  // 20261120 ZJH 和运行时同一种找法
                f.dAllBudgetMs = std::max(300.0, 4 * dFindAllMs);
                listOthers = pMatcher->find(hoImage, f);
            } catch (const HException&) {
                // 20261119 ZJH 超时就不测了
            }
            const double dSelf = trial.match.dScore;  // 20261120 ZJH 自己的分数
            const bool bLocal = settings.strMetric == QStringLiteral("ignore_local_polarity");
            const bool bGlobal = settings.strMetric == QStringLiteral("ignore_global_polarity");
            const bool bGray = !tpl.vecBoxU.empty() && !bLocal;  // 20261120 ZJH 灰度相似度能不能算
            const QPointF ptRefSelf = correctedRef(trial.match);
            double dDistractor = 0;                  // 20261119 ZJH 最像的干扰物分数
            double dScoreAuto = 0, dCorrAuto = 0;    // 20261120 ZJH 自动定的分数门槛、灰度门槛（0 = 不用抬）
            int nSame = 0, nMixed = 0;               // 20261120 ZJH 一样的件有几个、分不开的有几个
            QList<double> listOtherScores;           // 20261120 ZJH 自己以外各处的分数（「找几个」> 1 时定门槛用）
            double dMixedScore = 0, dMixedGray = 0;  // 20261120 ZJH 分不开的里面最像的那个
            // 20261121 ZJH 局部会反时的“灰度救回”：选了局部会反，轮廓分数不管黑白，像它的东西分数高（23 号图的长槽：
            // 沿屏边的平行线 0.85 分），门槛只能抬到 0.91；换了打光通道的真槽只有 0.56~0.9 分，99 张里 55 张过不了。
            // 可真槽的整框灰度和训练图很像（最低 0.76），像它的东西最高 0.55——件其实没有反。所以：分数过不了门槛、
            // 整框灰度却到了这个门槛的也算找到。门槛 = 0.7 和“像它的东西里灰度最高的 + 0.15”里大的那个，
            // 像它的东西灰度到了 0.75 就不救（灰度也分不开）；件真的局部反了的时候灰度到不了，照旧只看分数
            const bool bRescueGray = bLocal && !tpl.vecBoxU.empty() && settings.strScale == QStringLiteral("none");
            double dRescueFake = 0;  // 20261121 ZJH 像它的东西（分数不到自己九成的）里整框灰度最高的
            for (const Match& m : listOthers) {
                // 20261120 ZJH 自己（同一处，含对称转过去的）不算
                if (std::hypot(m.dRow - trial.match.dRow, m.dCol - trial.match.dCol) <= std::min(box.dW, box.dH) / 2) {
                    continue;
                }
                dDistractor = std::max(dDistractor, m.dScore);
                listOtherScores.append(m.dScore);
                // 20261120 ZJH 这个东西上的灰度相似度：和运行时一样，先精修（能精修的话）再比
                double dGray = qQNaN();
                if (bGray) {
                    const QPointF ptG = mapLocal(correctedRef(m), m.dAngle, m.dScaleC, m.dScaleR, ptOrigin - ptRefSelf);
                    Pose2D poseG{ptG.x(), ptG.y(), m.dAngle / s_dDegToRad};
                    if (settings.strScale == QStringLiteral("none") && !bGlobal && refineOn(params)) {
                        const RefineResult refined = refineGrayPose(imgWork, tpl, poseG);
                        if (refined.bOk) {
                            poseG = refined.pose;
                        }
                    }
                    dGray = boxCorrelation(imgWork, tpl, poseG, m.dScaleC, m.dScaleR);
                    dGray = bGlobal ? std::abs(dGray) : dGray;
                }
                if (bRescueGray) {
                    const QPointF ptG = mapLocal(correctedRef(m), m.dAngle, m.dScaleC, m.dScaleR, ptOrigin - ptRefSelf);
                    const double dGrayLocal =
                        boxCorrelation(imgWork, tpl, Pose2D{ptG.x(), ptG.y(), m.dAngle / s_dDegToRad});
                    // 20261121 ZJH 分数到了自己九成的当成一样的件，不算
                    if (m.dScore < 0.9 * dSelf) {
                        dRescueFake = std::max(dRescueFake, dGrayLocal);
                    }
                    qCInfo(lcCore) << "轮廓匹配：训练图里像它的东西，分数" << m.dScore
                                   << "整框灰度（局部会反时只用来救回）" << dGrayLocal;
                }
                qCInfo(lcCore) << "轮廓匹配：训练图里像它的东西，分数" << m.dScore << "灰度相似度" << dGray;
                // 20261120 ZJH 灰度差得远（灰度门槛定下来不超过 0.6，对的件再怎么受打光影响也过得了）就靠灰度拦，
                // 不去抬分数门槛（圆弧 4 那组：像它的东西分数 0.82、灰度相似度只有 0.25）
                if (!std::isnan(dGray) && dGray + s_dAutoMargin <= 0.6) {
                    dCorrAuto = std::max(dCorrAuto, dGray + s_dAutoMargin);
                } else if (m.dScore <= 0.85 * dSelf) {
                    dScoreAuto = std::max(dScoreAuto, m.dScore + std::min(s_dAutoMargin, (dSelf - m.dScore) / 2));
                } else if (!std::isnan(dGray) && dGray <= 0.85) {
                    dCorrAuto = std::max(dCorrAuto, dGray + std::min(s_dAutoMargin, (1 - dGray) / 2));
                } else if (m.dScore >= 0.9 * dSelf && (std::isnan(dGray) || dGray >= 0.95)) {
                    ++nSame;
                } else {
                    ++nMixed;
                    if (m.dScore > dMixedScore) {
                        dMixedScore = m.dScore;
                        dMixedGray = dGray;
                    }
                }
            }
            // 20261121 ZJH 像它的东西灰度也像（到了 0.75）：灰度分不开，不救——表圈那组单刻线的整框灰度有 0.83~0.93，
            // 头一版没管，第 12 张（双刻线转出了角度范围）把一处单刻线救成了“找到”
            const double dGrayRescue = bRescueGray && dRescueFake < 0.75 ? std::max(0.7, dRescueFake + 0.15) : 0.0;
            qCInfo(lcCore) << "轮廓匹配：局部会反，像它的东西整框灰度最高" << dRescueFake << "，灰度救回门槛"
                           << dGrayRescue << "（0 = 不救）";
            params.set(QStringLiteral("grayRescue"), JsonNode::number(dGrayRescue));
            const double dMinScore = minScoreOf(params);
            // 20261120 ZJH 噪声重、按件外形建的模板分数本来就低（自己 0.65、别的件 0.35~0.8），不按分数自动定
            const bool bAuto = autoTuneOn(params) && !pMatcher->bClean;
            // 20261120 ZJH 「找几个」> 1 时的分数门槛：图里别的相似的东西多半就是要找的件（用户的矩形测试图：7 个圆角矩形
            // 里面的字不一样、转了角度，互相只有 0.81~0.93 分），不能拿它们抬门槛。按分数排下来找最大的断层：断层上面
            // 的算件、下面的算像它的东西，门槛取断层中间（星形测试图：空心的 0.97、实心的 0.55）；断层不到 0.15、
            // 或者下面没有东西（都是件）就不设
            double dScoreAutoMulti = 0;
            {
                std::sort(listOtherScores.begin(), listOtherScores.end(), std::greater<double>());
                double dGapBest = 0.15;
                for (qsizetype i = 0; i + 1 < listOtherScores.size(); ++i) {
                    const double dGap = listOtherScores[i] - listOtherScores[i + 1];
                    if (dGap > dGapBest) {
                        dGapBest = dGap;
                        dScoreAutoMulti = (listOtherScores[i] + listOtherScores[i + 1]) / 2;
                    }
                }
            }
            if (bAuto) {
                params.set(QStringLiteral("minScoreAutoMulti"), JsonNode::number(dScoreAutoMulti));
                params.set(QStringLiteral("minScoreAuto"), JsonNode::number(dScoreAuto));
                // 20261120 ZJH 灰度门槛：有要靠灰度拦的取算出来的，没有取 0.5；算不了灰度相似度时留 0
                params.set(QStringLiteral("minCorrAuto"), JsonNode::number(bGray ? std::max(0.5, dCorrAuto) : 0.0));
                if (dScoreAuto > dMinScore) {
                    listNotes << QStringLiteral("图里有像它的东西（分数最高 %1），最低分数自动定为 %2")
                                     .arg(dDistractor, 0, 'f', 2)
                                     .arg(dScoreAuto, 0, 'f', 2);
                }
                if (dCorrAuto > 0) {
                    listNotes << QStringLiteral("图里有个东西轮廓和它很像、靠灰度才分得开，灰度相似度门槛自动定为 %1")
                                     .arg(dCorrAuto, 0, 'f', 2);
                }
            } else if (pMatcher->bClean) {
                // 20261120 ZJH 噪声重的图：同样的件分数也有高有低，不拿单个的分数提醒“像它的东西”；「找几个」> 1 时的门槛
                // 照样按分数的断层定（带缩放找时，缩到最小的假十字 0.5~0.68 分，真的 0.81 以上）
                if (autoTuneOn(params)) {
                    params.set(QStringLiteral("minScoreAutoMulti"), JsonNode::number(dScoreAutoMulti));
                }
            } else if (dDistractor > 0 && dMinScore <= dDistractor + 0.05) {
                listNotes << QStringLiteral("图里有个像它的东西，分数 %1；最低分数（现在 %2）要比它高，不然可能认错")
                                 .arg(dDistractor, 0, 'f', 2)
                                 .arg(dMinScore, 0, 'f', 2);
            }
            if (nSame > 0) {
                listNotes << QStringLiteral(
                                 "图里还有 %1 个和它一样的；要都找出来把「找几个」调大，只要这一个就画搜索区域")
                                 .arg(nSame);
            }
            if (nMixed > 0) {
                listNotes << QStringLiteral(
                                 "图里有个东西和它分不开（分数 %1%2）：把训练区域扩到它没有的特征上，"
                                 "或者用搜索区域把它挡在外面")
                                 .arg(dMixedScore, 0, 'f', 2)
                                 .arg(std::isnan(dMixedGray)
                                          ? QString()
                                          : QStringLiteral("、灰度相似度 %1").arg(dMixedGray, 0, 'f', 2));
            }
        }
        stage("找像它的东西", QStringLiteral("自动优化（挑更快的找法）"));
        // 20261120 ZJH ⑧ 自动优化（形状模板）：生产时整图找一次慢，就在“精简模板点 × 多建 0~2 层”里挑：
        // 训练图上整图找回自己、转几个角度的验证样本上也全找对、最快且至少快 30% 的那个存成快模板；
        // 运行时先用它找，没找到再用原模板找，原来找得到的不会因为它找不到
        params.setModel(s_strFastExt, QByteArray());
        params.set(QStringLiteral("fastLevelsUse"), JsonNode::number(0.0));
        if (pMatcher->pShape && settings.strMethod == s_strShape) {
            QElapsedTimer timerTune;  // 20261120 ZJH 自动优化花了多久
            timerTune.start();
            // 20261120 ZJH 自动优化最多花多久：跟训练前面花的时间差不多（至少 3 秒、最多 20 秒），大框训练不至于翻倍
            // 20261121 ZJH 改成前面花的一半、1.5~5 秒：在软件里训练圆弧 1（1300×1300 带网纹、整圈角度）前面花了 17 秒，
            // 自动优化又花 21 秒（每试一个候选要建 4 秒模板），训练一共 38 秒
            const qint64 nTuneBudgetMs = std::clamp<qint64>(timerBudget.elapsed() / 2, 1500, s_nTuneBudgetMs);
            FindSettings fRun;  // 20261120 ZJH 和生产时一样的找法
            fRun.dAngleStart = settings.dAngleStart;
            fRun.dAngleExtent = settings.dAngleExtent;
            fRun.dMinScore = minScoreOf(params);
            fRun.nMatches = 8;
            fRun.strSubPixel = subPixelOf(params);
            fRun.dGreediness = tunedNumber(params, QStringLiteral("greediness"), s_dAutoGreediness);
            // 20261120 ZJH 整图找一次：要找回训练框里的自己，返回耗时（毫秒），找不回返回负数
            const auto timeWhole = [&](const MatchFinder& finder, double dPosTol) {
                QElapsedTimer t;
                t.start();
                const QList<Match> listFound = finder(hoImage, fRun);
                const double dMs = t.nsecsElapsed() / 1e6;
                for (const Match& found : listFound) {
                    if (std::hypot(found.dCol - trial.match.dCol, found.dRow - trial.match.dRow) <= dPosTol) {
                        return dMs;
                    }
                }
                return -1.0;
            };
            double dBaseMs = -1;  // 20261120 ZJH 原模板整图找一次的耗时
            try {
                pMatcher->setTimeout(s_nTrainFindMs);
                // 20261121 ZJH 量两次取快的：头一次要建缓存，比后面的慢一倍，拿它当基准时和原模板一模一样的候选
                // 也“快了三成”被选成快模板，下次训练又不选，同一个工具每张 60 ms 和 110 ms 来回跳
                const auto baseFinder = [&](const HImage& ho, const FindSettings& f) { return pMatcher->find(ho, f); };
                dBaseMs = timeWhole(baseFinder, 1.5);
                if (const double dAgain = timeWhole(baseFinder, 1.5); dAgain > 0) {
                    dBaseMs = std::min(dBaseMs, dAgain);
                }
            } catch (const HException&) {
                dBaseMs = s_nTrainFindMs;  // 20261120 ZJH 原模板都超时：更该优化
            }
            // 20261120 ZJH 找不回自己（角度范围不含训练图的 0°）就没法比，不优化
            if (dBaseMs >= s_dTuneSkipMs) {
                const QPointF ptRef(trial.match.dCol, trial.match.dRow);
                // 20261120 ZJH 验证样本只留原模板自己找得对的（转过的裁块四周补黑，可能凑出假的边角，原模板都找错的
                // 样本拿来卡候选不公平）
                QList<TuneSample> listSamples;
                const MatchFinder baseFinder = [&](const HImage& ho, const FindSettings& f) {
                    return pMatcher->find(ho, f);
                };
                for (const TuneSample& sample : tuneSamples(hoImage, box.dX, box.dY, box.dW, box.dH, settings, ptRef)) {
                    try {
                        if (failedSample(baseFinder, {sample}, fRun, trial.match.dScore, dPeriodDeg, 1.5).isEmpty()) {
                            listSamples.append(sample);
                        }
                    } catch (const HException&) {
                        // 20261120 ZJH 原模板在这个样本上都超时：不用它
                    }
                }
                std::unique_ptr<ShapeMatcher> pBest;  // 20261120 ZJH 目前最快的候选
                double dBestZoom = 1;                 // 20261120 ZJH 它是不是缩小找（缩小倍数，1 = 不缩小）
                QPointF ptFastOffset;                 // 20261120 ZJH 选中的缩小找的参考点偏差
                QPointF ptBestOffset;                 // 20261120 ZJH 当前这个候选的参考点偏差
                double dBestMs = dBaseMs > 0 ? s_dTuneGain * dBaseMs : 1e18;
                QString strBest;  // 20261120 ZJH 选中的是哪种（日志用）
                // 20261120 ZJH 候选：缩小倍数（大框才试，放最前面）、模板点精简方式、多建几层
                struct TuneCandidate {
                    double dZoom;
                    QString strOpt;
                    int nExtra;
                };
                QList<TuneCandidate> listCandidates;
                const double dLongSide = std::max(box.dW, box.dH);
                // 20261120 ZJH 会滑的模板（一段圆弧、一条直边）不试缩小找：缩小找只给个大概位置，细的位置靠灰度精修，
                // 而顺着滑的方向精修定不住（test 那组的槽：快模板和原模板差出几十像素）
                bool bSlides = false;
                if (pMatcher->pShape) {
                    const SlideCheck slideTune = slideCheck(pMatcher->pShape->GetShapeModelContours(1),
                                                            ptOrigin - QPointF(trial.match.dCol, trial.match.dRow));
                    bSlides = slideTune.dWeakRatio < s_dSlideRatio;
                }
                // 20261120 ZJH 灰度精修做不了的（黑白会反、关了精修、没有灰度模板）也不试：缩小找出来的粗位置没人收尾，
                // 运行时每次都白找一遍再退回原模板（用户的大框选了「局部会反」）
                const bool bRefinable =
                    !tpl.isEmpty() && settings.strMetric == QStringLiteral("use_polarity") && refineOn(params);
                if (dLongSide >= s_dZoomMinSide && !bSlides && bRefinable) {
                    const double dZoom = std::floor(dLongSide / s_dZoomTargetSide);
                    listCandidates << TuneCandidate{dZoom, QStringLiteral("auto"), 0};
                    // 20261120 ZJH 再试缩得少一半的（粗模板细一点，更稳）；和上面一样就不重复试
                    if (const double dHalf = std::floor(dZoom / 2); dHalf >= 2 && dHalf < dZoom) {
                        listCandidates << TuneCandidate{dHalf, QStringLiteral("auto"), 0};
                    }
                }
                listCandidates << TuneCandidate{1, QStringLiteral("auto"), 2}
                               << TuneCandidate{1, QStringLiteral("auto"), 1}
                               << TuneCandidate{1, QStringLiteral("none"), 2}
                               << TuneCandidate{1, QStringLiteral("none"), 1}
                               << TuneCandidate{1, QStringLiteral("auto"), 0};
                std::map<QString, std::unique_ptr<ShapeMatcher>> mapTallOpt;  // 20261121 ZJH 各精简方式的多层模板
                std::set<std::pair<QString, Hlong>> setTriedTune;             // 20261121 ZJH 试过的（精简方式, 层数）
                // 20261121 ZJH 候选里最多多建几层：别的精简方式的多层模板就建这么多（按“自动层数 + 6”建，HALCON 有时
                // 反而建得比要的少，圆弧 1 那样候选全被跳过）
                int nMaxExtra = 0;
                for (const TuneCandidate& candMax : listCandidates) {
                    nMaxExtra = std::max(nMaxExtra, candMax.nExtra);
                }
                for (const TuneCandidate& cand : listCandidates) {
                    if (timerTune.elapsed() > nTuneBudgetMs) {
                        break;
                    }
                    ModelSettings sTry = settings;
                    sTry.strOptimization = cand.strOpt;
                    auto pTry = std::make_unique<ShapeMatcher>();
                    const QString strName =
                        cand.dZoom > 1 ? QStringLiteral("缩小 %1 倍").arg(cand.dZoom)
                                       : QStringLiteral("点 %1 层 %2").arg(cand.strOpt).arg(nLevels + cand.nExtra);
                    double dCandBase = trial.match.dScore;  // 20261120 ZJH 验证样本上分数的基准：原模板训练图上的分数
                    try {
                        MatchFinder finder;
                        if (cand.dZoom > 1) {
                            // 20261120 ZJH 缩小找：训练图、训练区域一起缩小，粗模板层数自动
                            const HImage hoSmall =
                                hoImage.ZoomImageFactor(1.0 / cand.dZoom, 1.0 / cand.dZoom, "constant");
                            const HRegion hoSmallDomain = hoDomain.ZoomRegion(1.0 / cand.dZoom, 1.0 / cand.dZoom);
                            pTry->create(hoSmall.ReduceDomain(hoSmallDomain), sTry, 0);
                            const ShapeMatcher* pCoarse = pTry.get();
                            // 20261120 ZJH 粗模板在缩小的训练图上找自己，和原模板的参考点比，量出偏差
                            FindSettings fSelf;
                            fSelf.dAngleStart = sTry.dModelStart;
                            fSelf.dAngleExtent = sTry.dModelExtent;
                            fSelf.nMatches = 4;
                            CoarseInfo info{cand.dZoom, QPointF()};
                            bool bSelf = false;  // 20261120 ZJH 粗模板找回了自己
                            for (const Match& self : pCoarse->find(hoSmall, fSelf)) {
                                const QPointF ptMapped = coarseToFull(self, info);
                                const QPointF ptSelfFull =
                                    correctedRef(trial.match);  // 20261120 ZJH 原模板的（修正过）
                                if (std::hypot(ptMapped.x() - ptSelfFull.x(), ptMapped.y() - ptSelfFull.y()) <=
                                    2 * cand.dZoom + 4) {
                                    // 20261120 ZJH 差值（图上）按找到的角度转回模板坐标
                                    const double dDx = ptSelfFull.x() - ptMapped.x();
                                    const double dDy = ptSelfFull.y() - ptMapped.y();
                                    const double dCos = std::cos(self.dAngle), dSin = std::sin(self.dAngle);
                                    info.ptOffset = QPointF(dDx * dCos - dDy * dSin, dDx * dSin + dDy * dCos);
                                    dCandBase = self.dScore;  // 20261120 ZJH 粗模板按它自己在缩小图上的分数比
                                    bSelf = true;
                                    break;
                                }
                            }
                            if (!bSelf) {
                                qCInfo(lcCore) << "轮廓匹配自动优化：" << strName << "粗模板在训练图上找不回自己";
                                continue;
                            }
                            finder = [pCoarse, info](const HImage& ho, const FindSettings& f) {
                                return findCoarse(*pCoarse, info, ho, f);
                            };
                            ptBestOffset = info.ptOffset;
                        } else {
                            // 20261121 ZJH 和原模板同一种精简、原模板又已经建了这么多层：原模板多用几层，不重建；
                            // 别的精简方式也只建一次多层的（mapTallOpt），各层数从它取
                            const ShapeMatcher* pTallTune = nullptr;
                            if (!bLevelReuse) {
                                // 20261121 ZJH 带缩放的模板：照原来每个候选重建（见 bLevelReuse）
                            } else if (cand.strOpt == settings.strOptimization) {
                                pTallTune = tallModel();
                            } else {
                                auto itTall = mapTallOpt.find(cand.strOpt);
                                if (itTall == mapTallOpt.end()) {
                                    std::unique_ptr<ShapeMatcher> pNew;
                                    try {
                                        pNew = std::make_unique<ShapeMatcher>();
                                        pNew->create(hoTrain, sTry, static_cast<int>(nLevels) + nMaxExtra, &edgeCache);
                                        if (nTrainedMinContrast > 0) {
                                            pNew->setMinContrast(nTrainedMinContrast);
                                        }
                                    } catch (const HException& ex) {
                                        qCInfo(lcCore) << "轮廓匹配自动优化：点" << cand.strOpt
                                                       << "建不了，HALCON 错误码" << ex.ErrorCode();
                                        pNew.reset();
                                    }
                                    itTall = mapTallOpt.emplace(cand.strOpt, std::move(pNew)).first;
                                }
                                pTallTune = itTall->second.get();
                                if (!pTallTune) {
                                    continue;
                                }
                            }
                            if (bLevelReuse && cand.strOpt == settings.strOptimization && pMatcher->pShape &&
                                pMatcher->builtLevels() >= nLevels + cand.nExtra) {
                                pTry = pMatcher->withLevels(nLevels + cand.nExtra);
                            } else if (pTallTune) {
                                // 20261121 ZJH 多建层的模板建不了这么多层（HALCON 自己减了）：就用它建成的层数（原来再建一次也是
                                // 这么多层，圆弧 4 白建 11 层、10 层两个，各两三秒）；同一种精简、同样层数试过的不再试
                                const Hlong nUse = std::min<Hlong>(nLevels + cand.nExtra, pTallTune->builtLevels());
                                if (!setTriedTune.insert({cand.strOpt, nUse}).second) {
                                    continue;
                                }
                                pTry = pTallTune->withLevels(nUse);
                            } else {
                                pTry->create(hoTrain, sTry, static_cast<int>(nLevels) + cand.nExtra, &edgeCache);
                            }
                            // 20261121 ZJH 层数加不上去（HALCON 自己减了）、点也没精简：和原模板一模一样，不用试
                            if (pTry->levels() == nLevels && cand.strOpt == settings.strOptimization) {
                                continue;
                            }
                            if (nTrainedMinContrast > 0) {
                                pTry->setMinContrast(nTrainedMinContrast);
                            }
                            const ShapeMatcher* pFast = pTry.get();
                            finder = [pFast](const HImage& ho, const FindSettings& f) { return pFast->find(ho, f); };
                        }
                        pTry->setTimeout(static_cast<Hlong>(std::min(dBestMs, 10000.0)) + 1);
                        const double dPosTol =
                            std::max(1.5, cand.dZoom);  // 20261120 ZJH 位置容差：缩小找的粗位置交给精修（能挪倍数 + 1）
                        const double dMs = timeWhole(finder, dPosTol);
                        QString strWhy;  // 20261120 ZJH 不采用的原因（日志用）
                        if (dMs < 0) {
                            strWhy = QStringLiteral("整图找不回自己");
                        } else if (dMs >= dBestMs) {
                            strWhy = QStringLiteral("不够快");
                        } else {
                            strWhy = failedSample(finder, listSamples, fRun, dCandBase, dPeriodDeg, dPosTol);
                        }
                        const bool bOk = strWhy.isEmpty();
                        qCInfo(lcCore).noquote()
                            << "轮廓匹配自动优化：" << strName << "整图找" << dMs << "ms"
                            << (bOk ? QStringLiteral("采用") : QStringLiteral("不采用：") + strWhy);
                        if (bOk) {
                            dBestMs = dMs;
                            dBestZoom = cand.dZoom;
                            ptFastOffset = ptBestOffset;
                            pBest = std::move(pTry);
                            strBest = strName;
                        }
                    } catch (const HException& ex) {
                        // 20261120 ZJH 建不了这么多层、或者比现在最快的还慢（超时）：试下一个
                        qCInfo(lcCore) << "轮廓匹配自动优化：" << strName << "不行，HALCON 错误码" << ex.ErrorCode();
                    }
                    pMatcher->setTimeout(s_nTrainFindMs);
                    // 20261120 ZJH 已经快到原来的五分之一以内：够了，不再花训练时间试别的
                    if (pBest && dBestMs < 0.2 * dBaseMs) {
                        break;
                    }
                }
                params.set(QStringLiteral("fastZoom"), JsonNode::number(dBestZoom));
                params.set(QStringLiteral("fastOffset"), pointNode(ptFastOffset));
                params.set(QStringLiteral("fastLevelsUse"), JsonNode::number(0.0));
                if (pBest) {
                    pBest->setTimeout(s_nTrainFindMs);
                    params.setModel(s_strFastExt, pBest->serialize());
                    // 20261121 ZJH 快模板可能是原模板多用几层（共用一个多建了层的模板），记下用几层
                    params.set(QStringLiteral("fastLevelsUse"),
                               JsonNode::number(static_cast<double>(pBest->nLevelsUse)));
                    listNotes << QStringLiteral("自动优化：整图找一次 %1 ms → %2 ms")
                                     .arg(dBaseMs, 0, 'f', 0)
                                     .arg(dBestMs, 0, 'f', 0);
                    qCInfo(lcCore) << "轮廓匹配自动优化选了" << strBest << "，用时" << timerTune.elapsed() << "ms";
                }
            }
            pMatcher->setTimeout(s_nTrainFindMs);
        }
        // 20261120 ZJH 轮廓模板在训练图上找自己都只有低分：框里的边被噪声淹了、边很软，换个件多半找不回来
        // （crosses 那组图只有 0.61，干净的标记在 0.99 左右）；明暗图案在这种图上找得到
        // 20261120 ZJH 手填了金字塔层数、训练图上整图找一次就超过 0.5 秒：多半是层数填少了（12mm 平面屏那组填 1，
        // 2000 万像素整圈找一次几秒），提醒改回自动
        if (settings.nLevels > 0 && trial.dMs > 500) {
            listNotes << QStringLiteral(
                             "「金字塔层数」填的是 %1，训练图上整图找一次要 %2 ms，生产时会超时；改回 0（自动）快得多")
                             .arg(settings.nLevels)
                             .arg(trial.dMs, 0, 'f', 0);
        }
        // 20261120 ZJH 噪声重、按件的外形（干净轮廓）建的：别的件分数多在 0.4~0.8（crosses 实测中位数 0.65、低的 0.35），
        // 缺省 0.6 会漏
        if (pMatcher->bClean) {
            listNotes << QStringLiteral(
                "图的噪声重，按件的外形建的模板；别的件分数多在 0.4~0.8，"
                "找不全就把「最低分数」调到 0.35 左右");
        } else if (settings.strMethod == s_strShape && trial.bFound && trial.match.dScore < 0.85) {
            listNotes << QStringLiteral(
                             "模板在训练图上找自己只有 %1 分：框里的边不清楚（噪声重、边软），换个件多半找不回来；"
                             "「靠什么认」改成「明暗图案」更稳")
                             .arg(trial.match.dScore, 0, 'f', 2);
        }
        stage("自动优化", QStringLiteral("在训练图上试找一次"));
        // 20261120 ZJH ⑥ 会不会滑：圆弧、直边一类的轮廓，顺着某个方向挪一点、转一点看起来差不多，位置会跟着滑
        if (pMatcher->pShape) {
            const SlideCheck slide = slideCheck(pMatcher->pShape->GetShapeModelContours(1),
                                                ptOrigin - QPointF(trial.match.dCol, trial.match.dRow));
            if (slide.dWeakRatio < s_dSlideRatio && slide.dOriginShare > 0.3) {
                listNotes << QStringLiteral(
                    "框里的轮廓像一段圆弧或直边，顺着它挪一点、转一点看起来差不多，位置可能跟着滑开；"
                    "把训练框扩到拐角、端点或别的特征上");
            }
            // 20261120 ZJH 顺着直边滑的：记下方向和半长，运行时顺着这个方向按整框灰度把位置找回来
            // （test 那组的槽：轮廓分数 1.000 的位置滑开 65 像素，灰度相似度 0.84；对的位置 0.998）
            const bool bSlideFix = slide.dWeakRatio < s_dSlideRatio && slide.bTranslation && !tpl.vecBoxU.empty();
            params.set(QStringLiteral("slideDir"), pointNode(bSlideFix ? slide.ptDir : QPointF()));
            params.set(QStringLiteral("slideLen"), JsonNode::number(bSlideFix ? slide.dHalfLength : 0.0));
            // 20261122 ZJH 去碎边筛出的主要轮廓会滑、只好带着花纹建模（现场圆弧 1、test 角：训练十几秒、找一次 80 ms 上下、
            // 换个打光就漏）：说出来，并按主要轮廓从框的哪几边出去，说往哪边扩。软件里圆弧 1 的框扩到两边直边上后
            // 训练 1.9 秒、找一次 17 ms；test 角扩到底边的槽上后 31 张的槽都落在同一处
            if (!pMatcher->bFromEdges && edgeCache.hoSliding.IsInitialized() && edgeCache.hoSliding.CountObj() > 0) {
                const double dLeft = boxBounds.dX - boxBounds.dW / 2, dRight = boxBounds.dX + boxBounds.dW / 2;
                const double dTop = boxBounds.dY - boxBounds.dH / 2, dBottom = boxBounds.dY + boxBounds.dH / 2;
                // 20261122 ZJH 轮廓端点离框边这么近就算“从这边出去了”（粗尺度提的边在框边上会缩进几个像素）
                const double dTol = std::max(10.0, 0.03 * std::min(boxBounds.dW, boxBounds.dH));
                bool arrOut[4] = {false, false, false, false};  // 20261122 ZJH 上、下、左、右
                for (Hlong i = 1; i <= edgeCache.hoSliding.CountObj(); ++i) {
                    HTuple htRows, htCols;
                    edgeCache.hoSliding.SelectObj(i).GetContourXld(&htRows, &htCols);
                    // 20261122 ZJH 空轮廓跳过
                    if (htRows.Length() == 0) {
                        continue;
                    }
                    // 20261122 ZJH 只看两个端点
                    for (const Hlong k : {Hlong(0), htRows.Length() - 1}) {
                        const double dRow = htRows[k].D(), dCol = htCols[k].D();
                        arrOut[0] = arrOut[0] || dRow - dTop <= dTol;
                        arrOut[1] = arrOut[1] || dBottom - dRow <= dTol;
                        arrOut[2] = arrOut[2] || dCol - dLeft <= dTol;
                        arrOut[3] = arrOut[3] || dRight - dCol <= dTol;
                    }
                }
                QStringList listSides;  // 20261122 ZJH 往哪几边扩
                const QString arrNames[4] = {QStringLiteral("往上"), QStringLiteral("往下"), QStringLiteral("往左"),
                                             QStringLiteral("往右")};
                for (int k = 0; k < 4; ++k) {
                    if (arrOut[k]) {
                        listSides << arrNames[k];
                    }
                }
                // 20261122 ZJH 三边以上都出去了（13 角：四边都有）说了等于没说，不说方向
                if (listSides.size() > 2) {
                    listSides.clear();
                }
                // 20261122 ZJH 放最前面：提示一长，排在后面的现场看不到
                listNotes.prepend(
                    QStringLiteral(
                        "框里的主要轮廓只有一段圆弧或直边，自己定不住位置，现在靠框里的花纹定位，"
                        "训练和找都慢、换个打光也容易漏；把训练框%1扩到孔、槽、拐角、端点这些挪一点就对不上的地方，"
                        "会又快又准")
                        .arg(listSides.isEmpty() ? QString() : listSides.join(QStringLiteral("、"))));
            }
        } else {
            params.set(QStringLiteral("slideLen"), JsonNode::number(0));
        }
        // 20261119 ZJH 训练完在同一张图上找一次，画出轮廓和定位点。20261120 ZJH 这次找另给一份时限：大框训练本身就要
        // 十几二十秒，用训练剩下的时间找会报“找模板超时”（用户截图里训练完弹的那条提示）
        const Deadline deadlineShow(s_nTrainShowMs);
        const ToolContext ctxShow{ctx.images,   ctx.pPose,       ctx.calib,    ctx.nPieceIndex,
                                  deadlineShow, ctx.listEarlier, ctx.nPlcBase, ctx.nShotNo};
        // 20261120 ZJH 模板轮廓存一份（训练图坐标），右栏模板特征图画它；灰度模板没有轮廓
        {
            QList<QList<QPointF>> listLines;
            if (pMatcher->pShape) {
                const QPointF ptRefTrain = correctedRef(trial.match);
                HHomMat2D hoHom;
                hoHom =
                    hoHom.HomMat2dRotate(trial.match.dAngle, 0, 0).HomMat2dTranslate(ptRefTrain.y(), ptRefTrain.x());
                const HXLDCont hoLines = pMatcher->displayContours().AffineTransContourXld(hoHom);
                for (Hlong i = 1; i <= hoLines.CountObj(); ++i) {
                    HTuple htRows, htCols;
                    hoLines.SelectObj(i).GetContourXld(&htRows, &htCols);
                    QList<QPointF> poly;
                    for (Hlong k = 0; k < htRows.Length(); ++k) {
                        poly << QPointF(htCols[k].D(), htRows[k].D());
                    }
                    listLines.append(poly);
                }
            }
            params.setModel(s_strContourExt, encodePolylines(listLines));
        }
        // 20261123 ZJH 训练里找回自己、量用时都只用正在训练的这个模板（多模板时 run 会把别的模板也试一遍）
        ToolResult resultRun = runSingle(ctxShow, params);
        // 20261120 ZJH 角度窗口不含 0°（设了角度中心）：训练图上的件本来就不在窗口里，找不到是正常的，训练算成功
        const bool bZeroOutside =
            settings.dAngleStart > 0 || settings.dAngleStart + settings.dAngleExtent < 0;  // 20261120 ZJH 窗口不含 0°
        if (resultRun.nStatus == tool_status::s_nNotFound && bZeroOutside) {  // 20261120 ZJH 只有“没找到”算正常
            ToolResult trainedOnly;
            listNotes.prepend(
                QStringLiteral("训练好了；训练图上的件是 0°，不在角度窗口（%1° ± %2°）里，这张图上找不到是正常的")
                    .arg(params.number(QStringLiteral("angleCenter")))
                    .arg(params.number(QStringLiteral("angleRange"), 15)));
            trainedOnly.strReason = listNotes.join(QStringLiteral("；"));
            return trainedOnly;
        }
        // 20261120 ZJH 自己核对一遍：训练图上找到的就该是训练的那个位置。落在训练框附近却差了 2 像素以上，
        // 说明模板在这张图上自己都定不准，要说出来，不能当没事
        // （现场图上见过：允许形变放到 32 像素，自己偏 14 像素、转 1.1°，分数还有 0.98）。
        // 落到框外很远的是图里另一个一样的件，不算
        if (resultRun.ok() && resultRun.pose && !bZeroOutside) {
            const double dShift = std::hypot(resultRun.pose->dX - ptOrigin.x(), resultRun.pose->dY - ptOrigin.y());
            const double dTurnDeg = std::abs(resultRun.pose->dAngleDeg);
            // 20261120 ZJH 只看位置：圆的件角度本来就随便给（丝印圆孔那组训练图上报 28°，位置差 0.4 像素，没毛病）
            if (dShift <= dNear && dShift > 2.0) {
                qCInfo(lcCore) << "轮廓匹配：训练图上再找一次，和训练的位置差" << dShift << "像素、" << dTurnDeg << "°";
                listNotes.prepend(
                    QStringLiteral("注意：训练图上再找一次，落点和训练的位置差了 %1 像素、转了 %2°，"
                                   "这个模板自己都定不准。把训练框框到拐角、端点这些挪一点就对不上的地方，"
                                   "「允许形变」填小一点，再训练")
                        .arg(dShift, 0, 'f', 1)
                        .arg(dTurnDeg, 0, 'f', 2));
            }
        }
        // 20261121 ZJH 用时也核对：训练图上按运行时的找法找一次超过 100 ms（用户定的上限）要说出来，并说最费时间的是哪几项。
        // 第一次用模板要读模板文件、建缓存，不准，再找一次量
        if (resultRun.ok() && !bZeroOutside) {
            const Deadline deadlineTime(s_nTrainShowMs);
            const ToolContext ctxTime{ctx.images,   ctx.pPose,       ctx.calib,    ctx.nPieceIndex,
                                      deadlineTime, ctx.listEarlier, ctx.nPlcBase, ctx.nShotNo};
            QElapsedTimer timerRun;
            timerRun.start();
            // 20261121 ZJH 先按完整找法量（不走快速第一遍），够慢（超过上限的一半）再开着快速第一遍量一次：
            // 快了四成以上才开（quickPass）。快速一遍不够像时是白花的（十字找 8 个那组开着反而 247 → 439 ms），
            // 只给“一眼就很像、完整找法又慢”的工具开（圆弧框 1300×1300 带网纹、整圈角度：240 → 80 ms）
            params.set(QStringLiteral("quickPass"), JsonNode::boolean(false));
            params.set(QStringLiteral("runMs"), JsonNode::number(0.0));
            ToolResult resultAgain = runSingle(ctxTime, params);
            double dRunMs = timerRun.nsecsElapsed() / 1e6;
            if (resultAgain.ok() && dRunMs > 0.5 * s_dRunLimitMs) {
                params.set(QStringLiteral("quickPass"), JsonNode::boolean(true));
                QElapsedTimer timerQuick;
                timerQuick.start();
                const ToolResult resultQuick = runSingle(ctxTime, params);
                const double dQuickMs = timerQuick.nsecsElapsed() / 1e6;
                const bool bUseQuick = resultQuick.ok() && dQuickMs < 0.6 * dRunMs;
                qCInfo(lcCore) << "轮廓匹配：训练图上完整找法" << dRunMs << "ms，先走快速一遍" << dQuickMs << "ms，"
                               << (bUseQuick ? "开快速一遍" : "不开");
                params.set(QStringLiteral("quickPass"), JsonNode::boolean(bUseQuick));
                if (bUseQuick) {
                    resultAgain = resultQuick;
                    dRunMs = dQuickMs;
                }
            }
            qCInfo(lcCore) << "轮廓匹配：训练图上按运行时的找法找一次" << dRunMs << "ms";
            // 20261121 ZJH 记下来：运行时一次找最多花它的 3 倍（见 run 里 nToolBudgetMs）
            params.set(QStringLiteral("runMs"), JsonNode::number(resultAgain.ok() ? dRunMs : 0.0));
            if (resultAgain.ok() && dRunMs > s_dRunLimitMs) {
                QStringList listCostly;  // 20261121 ZJH 现在设着的、费时间的项
                if (settings.strScale != QStringLiteral("none")) {
                    listCostly << QStringLiteral("「大小会变吗」设了缩放（范围越大越慢，能用“自动”就用“自动”）");
                }
                if (settings.strMetric == QStringLiteral("ignore_local_polarity")) {
                    listCostly << QStringLiteral("「黑白会反吗」选了局部会反");
                }
                if (deformPixelsRun(params) > 0) {
                    listCostly << QStringLiteral("设了「允许形变」");
                }
                if (!autoTuneOn(params)) {
                    listCostly << QStringLiteral("没勾「自动调参」");
                }
                if (rectOf(params, QStringLiteral("search")).dW <= 0) {
                    listCostly << QStringLiteral("全图找（画个搜索区域会快很多）");
                }
                listNotes.prepend(QStringLiteral("注意：这样设在训练图上找一次要 %1 ms，超过 %2 ms。费时间的是：%3")
                                      .arg(dRunMs, 0, 'f', 0)
                                      .arg(s_dRunLimitMs, 0, 'f', 0)
                                      .arg(listCostly.join(QStringLiteral("；"))));
            }
        }
        // 20261119 ZJH 成功时提醒放在原因里，界面当一句提示显示
        if (resultRun.ok() && !listNotes.isEmpty()) {
            resultRun.strReason = listNotes.join(QStringLiteral("；"));
        }
        return resultRun;
    });
}

// 20261119 ZJH 运行
// 20261123 ZJH 运行：一个模板照原来找；多模板（选了多个依次试、真有两个以上）依次试，报用的是第几个模板
ToolResult ShapeTool::run(const ToolContext& ctx, const ParamSet& params) {
    // 20261127 ZJH 运行时每次最多找多久是照训练时量的用时定的，训练量的是“别的程序抢不到核”时的用时（见 train 开头），
    // 运行也要一样：不然机器一忙，找一次被别的程序拖过时限，全报“还没找完”（实测占满 16 核时 5 张全超时；待确认 M9 ②）
    const TimingPriority timingPriority;
    if (params.text(QStringLiteral("modelCount"), QStringLiteral("one")) == QStringLiteral("multi") &&
        modelTotalOf(params) > 1) {
        return runMulti(ctx, params);
    }
    QList<Instance> listInstances;  // 20261124 ZJH 最后一遍画上的各件
    ToolResult result = runSingle(ctx, params, &listInstances);
    // 20261124 ZJH 报每一件（一图多件逐件跑用）：大小取训练框
    const RectParam box = rectOf(params, QStringLiteral("box"));
    for (const Instance& inst : listInstances) {
        result.listFound.append({inst.pose, inst.dScore, box.dW, box.dH, inst.nFrom, inst.nTo});
    }
    // 20261123 ZJH 选了多个依次试（只有一个模板，或刚加还没训练完）才报模板号；一个模板的工具结果里不多这一项
    if (result.ok() && params.text(QStringLiteral("modelCount"), QStringLiteral("one")) == QStringLiteral("multi")) {
        result.listItems.append({QStringLiteral("model"), static_cast<double>(editSlotOf(params)), true,
                                 QStringLiteral("模板号"), QString(), false});
    }
    return result;
}

// 20261123 ZJH 多模板：「找几个」为 1 时按号依次试，过了各模板训练时自己定的门槛（分数、灰度、头尾）又够像的就用它，
// 过了门槛但不够像的和后面的比分数；
// 大于 1 时每个模板都找，合起来：头一个是各模板头一件里分数最高的，其余按分数往下取，同一处（隔不到半个训练框）只算一次
ToolResult ShapeTool::runMulti(const ToolContext& ctx, const ParamSet& params) {
    const QList<ParamDecl> listDecls = this->params();
    const QSet<QString> setDeclared = declaredKeys(listDecls);
    const int nTotal = modelTotalOf(params);
    const int nEdit = editSlotOf(params);
    // 20261123 ZJH 各模板的参数；有没训练的明确报，不跳过（跳过了那种样子的件就一直报没找到，查不出为什么）
    QList<ParamSet> listParams;
    for (int nSlot = 1; nSlot <= nTotal; ++nSlot) {
        listParams.append(nSlot == nEdit ? params : slotParamSet(params, nSlot, listDecls, setDeclared));
        if (!listParams.back().boolean(QStringLiteral("trained"))) {
            // 20261123 ZJH 有模板文件却标着没训练：是从别的品种复制来的
            const bool bCopied = !listParams.back().models().value(s_strShapeExt).isEmpty() ||
                                 !listParams.back().models().value(s_strNccExt).isEmpty();
            return ToolResult::failure(
                tool_status::s_nNotTrained,
                bCopied ? QStringLiteral("模板 %1 是别的品种训的：换到模板 %1，在这个品种上重新训练").arg(nSlot)
                        : QStringLiteral("模板 %1 还没训练：换到模板 %1，钉住它那种样子的图再点〔训练〕").arg(nSlot));
        }
    }
    // 20261123 ZJH 最外层的用自己（缓存在本对象里），别的各用一个
    if (m_vecSlots.size() < static_cast<size_t>(nTotal)) {
        m_vecSlots.resize(nTotal);
    }
    const auto toolOf = [&](int nSlot) -> ShapeTool& {
        if (nSlot == nEdit) {
            return *this;
        }
        if (!m_vecSlots[nSlot - 1]) {
            m_vecSlots[nSlot - 1] = std::make_unique<ShapeTool>();
        }
        return *m_vecSlots[nSlot - 1];
    };
    const auto withModel = [](ToolResult result, int nSlot) {
        result.listItems.append(
            {QStringLiteral("model"), static_cast<double>(nSlot), true, QStringLiteral("模板号"), QString(), false});
        return result;
    };
    // 20261123 ZJH 没找到以外的失败（超时、图不对、搜索范围在图外…）照报，前面写上是哪个模板
    const auto prefixed = [](ToolResult result, int nSlot) {
        result.strReason = QStringLiteral("模板 %1：%2").arg(nSlot).arg(result.strReason);
        return result;
    };
    QStringList listWhy;  // 20261123 ZJH 各模板没找到的原因
    const auto notFound = [&] {
        return ToolResult::failure(
            tool_status::s_nNotFound,
            QStringLiteral("%1 个模板都没找到（%2）").arg(nTotal).arg(listWhy.join(QStringLiteral("；"))));
    };
    const int nCount = std::max(1, static_cast<int>(params.number(QStringLiteral("count"), 1)));
    if (nCount <= 1) {
        // 20261123 ZJH 找得很像（分数到这个模板训练图上自己分数的九成）就用它、不再试后面的；只是过了门槛的先记着，
        // 后面的都试完取分数最高的。丝印圆孔：带竖条那面训练的模板 1 对另一面也能 0.6 分过关（位置对、样子不像），
        // 先过关就用的话模板 2 永远轮不到，连在它自己的训练图上也是模板 1 的 0.6 分
        std::optional<std::pair<ToolResult, int>> optBest;  // 20261123 ZJH 过了门槛、还不够像的里分数最高的
        for (int nSlot = 1; nSlot <= nTotal; ++nSlot) {
            // 20261123 ZJH 前面已经有模板在某处过了门槛：后面的只在那附近（各自训练框长边以内）找，不再整图找。
            // 丝印圆孔另一面：模板 1 整图 43 ms 过门槛不够像，模板 2 再整图找一遍一共 126 ms
            ParamSet paramsTry = listParams[nSlot - 1];
            // 20261123 ZJH 画了搜索范围的不改（只在附近找会越出人画的范围）；全图找的才换成附近
            const RectParam searchUser = rectOf(paramsTry, QStringLiteral("search"));
            const bool bNear = optBest && optBest->first.pose && !(searchUser.dW > 0 && searchUser.dH > 0);
            if (bNear) {
                const RectParam boxTry = rectOf(paramsTry, QStringLiteral("box"));
                const double dSide = 2 * std::max(boxTry.dW, boxTry.dH);
                paramsTry.set(QStringLiteral("search"),
                              JsonNode::object({{QStringLiteral("x"), JsonNode::number(optBest->first.pose->dX)},
                                                {QStringLiteral("y"), JsonNode::number(optBest->first.pose->dY)},
                                                {QStringLiteral("w"), JsonNode::number(dSide)},
                                                {QStringLiteral("h"), JsonNode::number(dSide)}}));
                paramsTry.set(QStringLiteral("frame"), JsonNode::string(QStringLiteral("image")));
            }
            ToolResult result = toolOf(nSlot).runSingle(ctx, paramsTry);
            // 20261123 ZJH 附近没找到（或附近的范围出了图）：再整图找一遍。前面那个可能是认错的别处（分数刚过门槛），
            // 真的件在别处；只在附近找就会把认错的报成找到
            if (bNear && !result.ok() &&
                (result.nStatus == tool_status::s_nNotFound || result.nStatus == tool_status::s_nOutOfImage)) {
                result = toolOf(nSlot).runSingle(ctx, listParams[nSlot - 1]);
            }
            if (result.ok()) {
                const double dScore = itemValueOf(result, QStringLiteral("score"), 0);
                if (dScore >= 0.9 * listParams[nSlot - 1].number(QStringLiteral("trainScore"), 1.0)) {
                    return withModel(result, nSlot);
                }
                if (!optBest || dScore > itemValueOf(optBest->first, QStringLiteral("score"), 0)) {
                    optBest.emplace(std::move(result), nSlot);
                }
                continue;
            }
            if (result.nStatus != tool_status::s_nNotFound) {
                return prefixed(result, nSlot);
            }
            listWhy.append(QStringLiteral("模板 %1：%2").arg(nSlot).arg(result.strReason));
        }
        if (optBest) {
            return withModel(optBest->first, optBest->second);
        }
        return notFound();
    }
    // 20261123 ZJH 找几个 > 1：每个模板都找
    struct Got {
        int nSlot = 0;
        ToolResult result;
        QList<Instance> listInstances;
        double dApart = 0;  // 20261123 ZJH 隔多远算另一件：半个训练框（短边）
    };
    QList<Got> listGot;
    for (int nSlot = 1; nSlot <= nTotal; ++nSlot) {
        Got got;
        got.nSlot = nSlot;
        got.result = toolOf(nSlot).runSingle(ctx, listParams[nSlot - 1], &got.listInstances);
        if (!got.result.ok()) {
            if (got.result.nStatus != tool_status::s_nNotFound) {
                return prefixed(got.result, nSlot);
            }
            listWhy.append(QStringLiteral("模板 %1：%2").arg(nSlot).arg(got.result.strReason));
            continue;
        }
        if (got.listInstances.isEmpty()) {
            continue;  // 20261123 ZJH 报了找到却没画（不该有）：不拿它合并
        }
        const RectParam box = rectOf(listParams[nSlot - 1], QStringLiteral("box"));
        got.dApart = 0.5 * std::max(4.0, std::min(box.dW, box.dH));
        listGot.append(got);
    }
    if (listGot.isEmpty()) {
        return notFound();
    }
    // 20261123 ZJH 头一个：各模板头一件里分数最高的（位姿、分数、灰度相似度都用它那个模板的）
    qsizetype nWin = 0;
    for (qsizetype i = 1; i < listGot.size(); ++i) {
        if (itemValueOf(listGot[i].result, QStringLiteral("score"), 0) >
            itemValueOf(listGot[nWin].result, QStringLiteral("score"), 0)) {
            nWin = i;
        }
    }
    struct Pick {
        qsizetype nGot = 0;
        qsizetype nInstance = 0;
    };
    QList<Pick> listTaken{{nWin, 0}};
    QList<Pick> listRest;  // 20261123 ZJH 其余各件，按分数从高到低
    for (qsizetype i = 0; i < listGot.size(); ++i) {
        for (qsizetype j = 0; j < listGot[i].listInstances.size(); ++j) {
            if (i != nWin || j != 0) {
                listRest.append({i, j});
            }
        }
    }
    const auto instanceOf = [&](const Pick& pick) -> const Instance& {
        return listGot[pick.nGot].listInstances[pick.nInstance];
    };
    std::stable_sort(listRest.begin(), listRest.end(),
                     [&](const Pick& a, const Pick& b) { return instanceOf(a).dScore > instanceOf(b).dScore; });
    for (const Pick& pick : listRest) {
        if (listTaken.size() >= nCount) {
            break;
        }
        const Instance& inst = instanceOf(pick);
        const bool bSame = std::any_of(listTaken.begin(), listTaken.end(), [&](const Pick& taken) {
            const Instance& other = instanceOf(taken);
            const double dApart = std::max(listGot[pick.nGot].dApart, listGot[taken.nGot].dApart);
            return std::hypot(inst.pose.dX - other.pose.dX, inst.pose.dY - other.pose.dY) < dApart;
        });
        if (!bSame) {
            listTaken.append(pick);
        }
    }
    // 20261123 ZJH 拼结果：头一个模板的结果，图形换成收下的各件，找到几个换成合起来的
    ToolResult merged = listGot[nWin].result;
    merged.listGraphics.clear();
    merged.listFound.clear();
    for (const Pick& pick : listTaken) {
        const Instance& inst = instanceOf(pick);
        const qsizetype nFrom = merged.listGraphics.size();  // 20261124 ZJH 这一件的图形从这里起
        merged.listGraphics.append(listGot[pick.nGot].result.listGraphics.mid(inst.nFrom, inst.nTo - inst.nFrom));
        // 20261124 ZJH 报每一件：大小取它那个模板的训练框
        const RectParam box = rectOf(listParams[listGot[pick.nGot].nSlot - 1], QStringLiteral("box"));
        merged.listFound.append({inst.pose, inst.dScore, box.dW, box.dH, nFrom, merged.listGraphics.size()});
    }
    for (ItemValue& item : merged.listItems) {
        if (item.strKey == QStringLiteral("count")) {
            item.dValue = static_cast<double>(listTaken.size());
        }
    }
    return withModel(merged, listGot[nWin].nSlot);
}

ToolResult ShapeTool::runSingle(const ToolContext& ctx, const ParamSet& params, QList<Instance>* pInstances) {
    // 20261123 ZJH 最后一遍画上的每一件：位姿、分数、图形在结果里的范围（多模板「找几个」大于 1 时合并用）
    QList<Instance> listInstances;
    ToolResult resultSingle = guardedHalcon([&]() -> ToolResult {
        const QString strKind = params.text(QStringLiteral("modelKind"), s_strShape);
        const QByteArray baModel = params.models().value(strKind == s_strNcc ? s_strNccExt : s_strShapeExt);
        // 20261119 ZJH 没训练：模板是从别的品种复制来的要说清楚
        if (!params.boolean(QStringLiteral("trained"))) {
            return ToolResult::failure(tool_status::s_nNotTrained,
                                       baModel.isEmpty()
                                           ? QStringLiteral("还没训练")
                                           : QStringLiteral("模板是别的品种训的，要在这个品种上重新训练"));
        }
        // 20261119 ZJH 标着训练过但模板文件没了
        if (baModel.isEmpty()) {
            return ToolResult::failure(tool_status::s_nNotTrained, QStringLiteral("模板文件丢了，要重新训练"));
        }
        // 20261120 ZJH 训练用到的参数改过了：模板过期，明确要求重新训练（旧方案没有训练指纹，不查）
        if (const JsonNode* pSig = params.value(QStringLiteral("trainSig")); pSig && pSig->isObject()) {
            for (const auto& [strKey, strLabel] : trainKeys()) {
                const JsonNode* pOld = pSig->find(strKey);
                // 20261120 ZJH 旧指纹里没有的键（后来才加进训练参数的）不比，不让旧方案平白要求重新训练
                if (!pOld) {
                    continue;
                }
                const JsonNode* pNow = params.value(strKey);
                const JsonNode nodeOld = pOld ? *pOld : JsonNode();
                const JsonNode nodeNow = pNow ? *pNow : JsonNode();
                // 20261120 ZJH 「大小会变吗」以前缺省是“不会”，现在缺省是“自动”：没动过这一项的旧工具（品种里没存它），
                // 旧模板记的是“不会”、现在读出来是缺省的“自动”——旧模板没有量大小用的那个模板，“自动”对它就等于“不会”，
                // 不算改过。人自己选成“自动”的（品种里存了）照常要求重新训练，训练了才有量大小用的模板
                if (strKey == QStringLiteral("scaleMode") && !params.stored().find(QStringLiteral("scaleMode")) &&
                    nodeOld == JsonNode::string(QStringLiteral("none"))) {
                    continue;
                }
                if (!(nodeOld == nodeNow)) {
                    return ToolResult::failure(tool_status::s_nNotTrained,
                                               QStringLiteral("改了「%1」，要重新训练").arg(strLabel));
                }
            }
        }
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult resultImage;
        // 20261119 ZJH 没图
        if (!firstImage(ctx, hoImage, nWidth, nHeight, resultImage)) {
            return resultImage;
        }
        // 20261119 ZJH 图尺寸和训练时不一样
        const int nTrainW = static_cast<int>(params.number(QStringLiteral("imgW")));
        const int nTrainH = static_cast<int>(params.number(QStringLiteral("imgH")));
        if (nTrainW > 0 && (nTrainW != nWidth || nTrainH != nHeight)) {
            return ToolResult::failure(
                tool_status::s_nBadImage,
                QStringLiteral("图是 %1×%2，训练时是 %3×%4").arg(nWidth).arg(nHeight).arg(nTrainW).arg(nTrainH));
        }
        HImage hoSearch = hoImage;
        const RectParam search = rectOf(params, QStringLiteral("search"));
        // 20261119 ZJH ⑤ 设了搜索范围：裁到图内再找；和图完全不相交才报 −105
        if (search.dW > 0 && search.dH > 0) {
            // 20261122 ZJH 跟随前面的定位工具：搜索范围存的是它坐标系里的局部坐标，按这一件上找到的位姿放回图上
            // （斜了就取外接正框）。拿不到位姿（执行器本该先拦下）时明确报，不把局部坐标当图像坐标乱找
            const FrameRef frame = FrameRef::fromParam(params.text(QStringLiteral("frame")));
            if (frame.nLocatorId > 0 && !ctx.pPose) {
                return ToolResult::failure(tool_status::s_nNoLocator,
                                           QStringLiteral("前面的定位工具没找到，搜索范围没法跟随"));
            }
            const QRectF rcPlaced =
                followedRect(framePose(ctx, params), search.dX, search.dY, search.dW, search.dH, search.dAngleDeg);
            const double dL = std::max(0.0, rcPlaced.left());
            const double dT = std::max(0.0, rcPlaced.top());
            const double dR = std::min(nWidth - 1.0, rcPlaced.right());
            const double dB = std::min(nHeight - 1.0, rcPlaced.bottom());
            if (dR <= dL || dB <= dT) {
                return ToolResult::failure(tool_status::s_nOutOfImage, QStringLiteral("搜索范围整个在图外面"));
            }
            HRegion hoRect;
            hoRect.GenRectangle1(dT, dL, dB, dR);
            hoSearch = hoImage.ReduceDomain(hoRect);
        }
        // 20261120 ZJH ⑦ 选项值不认识：明确报
        if (const QString strBad = badChoice(params, this->params()); !strBad.isEmpty()) {
            return ToolResult::failure(tool_status::s_nCalcFailed, strBad);
        }
        // 20261120 ZJH 灰度模板没有形变：设了就明确报，不悄悄忽略
        const int nDeformPx = deformPixelsRun(params);  // 20261120 ZJH 允许形变折成像素（自动调参时训练可能降过）
        if (params.text(QStringLiteral("modelKind"), s_strShape) == s_strNcc && nDeformPx > 0) {
            return ToolResult::failure(tool_status::s_nCalcFailed,
                                       QStringLiteral("明暗图案不能形变，「允许形变」改成 0"));
        }
        const ModelSettings settings = settingsOf(params);
        // 20261120 ZJH 去噪：训练时平滑过，找、精修、相似度都在同样平滑后的图上做
        Image imgSmoothed;
        if (settings.dSmooth > 0) {
            hoImage = denoised(hoImage, settings);
            hoSearch = hoImage.ReduceDomain(hoSearch.GetDomain());  // 20261120 ZJH 整图平滑后再划搜索范围
            imgSmoothed = fromHImage(hoImage);
        }
        // 20261120 ZJH 用一个模板找一遍、认人、精修、查灰度、分头尾，出结果
        // 20261120 ZJH 缩小找的参数（训练时自动优化定的）
        const CoarseInfo coarseInfo{params.number(QStringLiteral("fastZoom"), 1),
                                    pointOf(params, QStringLiteral("fastOffset"), QPointF())};
        // 20261120 ZJH pCoarse 非空：缩小找（粗模板 + 原模板局部精找）
        // 20261120 ZJH bFast：用的是自动优化的快模板（精修必须收敛，不然交给原模板）
        bool bScaledTried = false;  // 20261121 ZJH 这一拍已经拿带缩放的模板整图找过一遍了（见 attempt 里）
        // 20261121 ZJH 这个工具这一次找最多花多久（完整找法用）：训练图上按运行时的找法找一次的 3 倍、至少 s_dFullPassMinMs。
        // 快速一遍不够像时走完整找法（多要候选、找全部，快模板没找到再原模板），图里根本没有这个件时会一直找下去：
        // 圆弧框（1300×1300 带网纹、整圈角度、局部会反）没有这个件的图上快模板、原模板各找一遍要 0.8~1.5 秒。
        // 旧模板没量过（runMs 是 0）的不限
        QElapsedTimer timerTool;
        timerTool.start();
        const double dTrainRunMs = params.number(QStringLiteral("runMs"), 0);
        const qint64 nToolBudgetMs =
            dTrainRunMs > 0 ? static_cast<qint64>(std::max(s_dFullPassMinMs, 3 * dTrainRunMs)) : 0;
        // 20261121 ZJH 这一遍可以先走快速第一遍（见 attempt 里）：训练时实测过省时间的工具才开（quickPass）
        bool bQuickAllowed = params.boolean(QStringLiteral("quickPass"), false);
        bool bQuickUsed = false;  // 20261121 ZJH 这一遍用的是快速第一遍的结果
        const auto attempt = [&](ShapeMatcher* pMatcher, ShapeMatcher* pCoarse, bool bFast) -> ToolResult {
            ToolResult result;
            listInstances.clear();                   // 20261123 ZJH 每一遍重新记（返回的是最后一遍的结果）
            pMatcher->setTimeout(remainingMs(ctx));  // 20261119 ZJH 到整拍截止时间 HALCON 自己停
            if (pCoarse) {
                pCoarse->setTimeout(remainingMs(ctx));
            }
            // 20261120 ZJH 填了最低对比度就用填的（找的时候能改，不用重训）；清回 0 就恢复训练时定下的
            // （缓存的模板上改过的值会一直留着，不能只在填了时才设）
            if (pMatcher->pShape) {
                const int nTrained = static_cast<int>(params.number(QStringLiteral("minContrastTrained")));
                if (settings.nMinContrast > 0) {
                    pMatcher->setMinContrast(settings.nMinContrast);
                } else if (nTrained > 0) {
                    pMatcher->setMinContrast(nTrained);
                }
            }
            // 20261120 ZJH 分数门槛：填的「最低分数」；勾着「自动调参」时不低于训练时按像它的东西自动定的。
            // 「找几个」大于 1 时用另一个（按训练图里分数的断层定的）：图里别的相似的东西多半就是要找的件
            const int nCount = std::clamp(static_cast<int>(params.number(QStringLiteral("count"), 1)), 1, 100);
            const bool bAutoGates = autoTuneOn(params) && nCount == 1;  // 20261120 ZJH 用不用训练时自动定的门槛
            const double dUserScore = minScoreOf(params);
            const double dAutoScore =
                !autoTuneOn(params)
                    ? 0.0
                    : params.number(nCount == 1 ? QStringLiteral("minScoreAuto") : QStringLiteral("minScoreAutoMulti"),
                                    0);
            const double dMinScore = std::max(dUserScore, dAutoScore);
            FindSettings f;
            f.dAngleStart = settings.dAngleStart;
            f.dAngleExtent = settings.dAngleExtent;
            // 20261120 ZJH 交给 HALCON 的最低分数用填的那个，自动抬高的门槛等找完了再按最终分数筛：HALCON 在金字塔
            // 上层就按最低分数淘汰候选，门槛给到 0.9 时最终 0.99 分的件也会在上层被扔掉（表圈那组 170 张掉到 104 张）。
            // 填的最低分数高于 0.5 时同理：交给 HALCON 的不超过 0.5
            f.dMinScore = std::min(dUserScore, 0.5);
            // 20261121 ZJH 能自动量大小的（按件外形建的模板、「大小会变吗」是自动）：交给 HALCON 的最低分数再放低到 0.35，
            // 把“按原大小找分数不够”的也要回来，下面逐个量大小，量完够像才留。软件里实测（训练框是手画的）：
            // 第 8 张左上那个比训练的大六成多的十字，按原大小只有 0.4 几分，没过 0.5 的门槛，连量的机会都没有，5 个只报 4 个
            ShapeMatcher* pProbe = pCoarse ? nullptr : scaleMatcher(params);
            // 20261121 ZJH 量大小用的模板是拿原图的边建的（训练框小的普通模板）：不在候选原地量，按原大小一个都没找到时
            // 拿它整图再找一遍（见下面）
            const bool bProbeFromImage = params.boolean(QStringLiteral("scaleProbeFromImage"), false);
            if (pProbe && !bProbeFromImage) {
                f.dMinScore = std::min(f.dMinScore, s_dProbeFindScore);
            }
            // 20261120 ZJH 训练时实测过找全部不慢的才找全部；预算给训练时的 4 倍（至少 150 ms），超了自动退回有限个
            f.bAll = params.boolean(QStringLiteral("findAll"), false);
            f.dAllBudgetMs = std::max(150.0, 4 * params.number(QStringLiteral("findAllMs"), 0));
            // 20261119 ZJH ③ 多要几个候选，分数相近的再按灰度比；20261120 ZJH 要找几个时再多要些（有的会被查掉）
            f.nMatches = std::max(8, 2 * nCount);
            f.nFallback = f.nMatches;  // 20261121 ZJH 找全部超预算退回有限个时就要这么多（下面为灰度救回多留的不算）
            // 20261121 ZJH 能按灰度救回的（局部会反）：多要些候选，真的那个分数可能排在十几名（23 号图长槽 99 张里
            // 34 张真槽排不进前 5）。只在“找全部”时多要（那时个数不交给 HALCON，只是找完多留几个）；交给 HALCON 的个数多了它会慢
            // （用户的大框带形变：8 个 80 ms、32 个 125 ms）
            if (f.bAll && params.number(QStringLiteral("grayRescue"), 0) > 0 && autoTuneOn(params)) {
                f.nMatches = std::max<Hlong>(f.nMatches, 32);
            }
            f.strSubPixel = subPixelOf(params);
            f.dGreediness = tunedNumber(params, QStringLiteral("greediness"), s_dAutoGreediness);
            f.nMaxDeformation = nDeformPx;
            QList<Match> listMatches;
            bool bQuickTaken = false;  // 20261121 ZJH 这一遍用的是快速第一遍的结果（见下面）
            QElapsedTimer timerFind;   // 20261121 ZJH 这一次找（只算 HALCON 那一步）用了多久，超了上限记进日志
            timerFind.start();
            const auto logSlowFind = [&](bool bTimedOut) {
                const double dFindMs = timerFind.nsecsElapsed() / 1e6;
                // 20261121 ZJH 超了上限、超时、找全部超预算退回过，都记一行（现场嫌慢时看日志就知道慢在哪）
                if (dFindMs > s_dRunLimitMs || bTimedOut ||
                    (f.bAll && !bQuickTaken && !pCoarse && !pMatcher->lastWasAll())) {
                    qCInfo(lcCore) << "轮廓匹配：这一次找用了" << dFindMs << "ms（"
                                   << (bFast ? (pCoarse ? "缩小找" : "快模板") : "原模板")
                                   << (bQuickTaken ? "，快速一遍"
                                       : f.bAll ? (pMatcher->lastWasAll() ? "，找全部" : "，找全部超了预算退回有限个")
                                                : "，只要有限个")
                                   << (bTimedOut ? "，超时" : "") << "），候选" << listMatches.size() << "个";
                }
            };
            // 20261121 ZJH 快速第一遍：只要「找几个」那么多个、不找全部，前「找几个」个都到训练图上自己分数的九成（且过门槛）
            // 就直接用，不够才走下面多要候选、找全部的完整找法。多要候选、找全部是给“像它的东西”和挤掉真件的情况准备的
            // （表圈双刻线、23 号槽），每多要一个 HALCON 都要追到最底层：圆弧框（1300×1300 带网纹、整圈角度）要 1 个 46 ms、
            // 要 8 个 113 ms、找全部 734 ms。用了快速一遍、后面收尾又没过关的，整个这一遍按完整找法重来（见下面 run）
            if (bQuickAllowed && !pCoarse && (f.bAll || f.nMatches > nCount)) {
                FindSettings fq = f;
                fq.bAll = false;
                // 20261121 ZJH 能按灰度在分数相近的候选里挑的（不是局部会反、有灰度模板）多要一个，看第一名领先多少；
                // 局部会反时完整找法也是直接取最高分，不用多要（大模板多追一个候选要多花三四十毫秒）
                const bool bGrayTie = settings.strMetric != QStringLiteral("ignore_local_polarity") &&
                                      !params.models().value(s_strGrayExt).isEmpty();
                fq.nMatches = nCount + (bGrayTie ? 1 : 0);
                fq.nFallback = 0;
                QList<Match> listQuick;
                try {
                    listQuick = pMatcher->find(hoSearch, fq);
                } catch (const HException& ex) {
                    if (ex.ErrorCode() != H_ERR_TIMEOUT) {
                        throw;
                    }
                }
                const double dGoodQuick = std::max(dMinScore, 0.9 * params.number(QStringLiteral("trainScore"), 1.0));
                // 20261121 ZJH 前「找几个」个都够像，还得比下一个领先 s_dTieScore：分数相近的要按灰度挑（会滑的模板，
                // 只要 1 个时 HALCON 给的是顺着圆弧滑开的另一个，test 角一张挪了 250 像素）
                const bool bClearLead = !bGrayTie || listQuick.size() <= nCount ||
                                        listQuick[nCount].dScore < listQuick[nCount - 1].dScore - s_dTieScore;
                if (bClearLead && std::count_if(listQuick.begin(), listQuick.end(),
                                                [&](const Match& m) { return m.dScore >= dGoodQuick; }) >= nCount) {
                    listQuick.resize(std::min<qsizetype>(listQuick.size(), nCount));
                    listMatches = listQuick;
                    bQuickTaken = true;
                    bQuickUsed = true;
                }
            }
            // 20261121 ZJH 完整找法受这个工具的时限管（见 nToolBudgetMs）
            const qint64 nBudgetLeft = nToolBudgetMs > 0 ? nToolBudgetMs - timerTool.elapsed() : 0;
            const bool bBudgetBinds = nToolBudgetMs > 0 && nBudgetLeft < remainingMs(ctx);
            if (!bQuickTaken && bBudgetBinds) {
                if (nBudgetLeft <= 0) {
                    return ToolResult::failure(tool_status::s_nNotFound,
                                               budgetReason(timerTool.elapsed(), nToolBudgetMs));
                }
                pMatcher->setTimeout(nBudgetLeft);
                if (pCoarse) {
                    pCoarse->setTimeout(nBudgetLeft);
                }
            }
            try {
                if (!bQuickTaken) {
                    listMatches = pCoarse ? findCoarse(*pCoarse, coarseInfo, hoSearch, f) : pMatcher->find(hoSearch, f);
                }
                logSlowFind(false);
            } catch (const HException& ex) {
                logSlowFind(ex.ErrorCode() == H_ERR_TIMEOUT);
                // 20261121 ZJH 是这个工具的时限到了（不是整拍截止）：说清楚
                if (ex.ErrorCode() == H_ERR_TIMEOUT && bBudgetBinds) {
                    return ToolResult::failure(tool_status::s_nNotFound,
                                               budgetReason(timerTool.elapsed(), nToolBudgetMs));
                }
                // 20261119 ZJH HALCON 超时（9400）按 −4 报，说清楚怎么改；其余照常交给守卫转 −107
                if (ex.ErrorCode() == H_ERR_TIMEOUT) {
                    // 20261120 ZJH 金字塔层数手填得少（大图上只建 1、2 层）是最常见的原因，先说它
                    const int nLevelsSet = static_cast<int>(tunedNumber(params, QStringLiteral("numLevels"), 0));
                    return ToolResult::failure(
                        tool_status::s_nTimeout,
                        nLevelsSet > 0 ? QStringLiteral("找模板超时：「金字塔层数」填的是 %1，层数少在大图上找得很慢，"
                                                        "改回 0（自动）再训练；或者把搜索范围缩小、角度范围改小")
                                             .arg(nLevelsSet)
                        // 20261120 ZJH 允许形变也是常见原因：形变越大找得越慢（大框上折合几十像素时一次十几秒）
                        : nDeformPx > 0
                            ? QStringLiteral(
                                  "找模板超时：「允许形变」现在折合 %1 像素，形变越大找得越慢，改成 0 或更小的值；"
                                  "或者把搜索范围缩小、角度范围改小")
                                  .arg(nDeformPx)
                            : QStringLiteral("找模板超时：把搜索范围缩小、角度范围改小，或者把最低分数调高"));
                }
                throw;
            }
            // 20261120 ZJH 自动量大小：过了分数门槛、却不够像（不到训练图上自己分数的九成）的件，多半是大小变了
            // （crosses 那组：比训练的大三成到七成的十字，按原大小找只有 0.57~0.81 分，轮廓套不住）。在它周围裁一小块，
            // 拿带缩放的模板只在原地（参考点挪不出训练框长边的 30%）找一次：分数高出 0.02、大小又确实变了（差 3% 以上）
            // 才采用。角度不限在原来那个附近：大十字按原大小找时常卡在一条臂上，角度、位置都偏（第 8 张左边那个，
            // 限 ±10°、15% 时量不出来，轮廓还是小的）。只在原地找，一个件几毫秒；没过门槛的不量，假的不会被“量”成真的
            if (pProbe && !bProbeFromImage) {
                const RectParam boxProbe = rectOf(params, QStringLiteral("box"));
                const double dHalfCrop = 0.5 * std::hypot(boxProbe.dW, boxProbe.dH) * s_dProbeScaleMax + 8;
                const double dRadius = std::max(4.0, 0.3 * std::max(boxProbe.dW, boxProbe.dH));
                const double dGoodScore = 0.9 * params.number(QStringLiteral("trainScore"), 1.0);
                bool bChanged = false;
                // 20261121 ZJH 没过门槛的不能个个都量（量一个要一二十毫秒，图里的件比「找几个」少时剩下的全是假的，
                // 白量八九个就是一两百毫秒）：过了门槛的不够「找几个」那么多时才量，缺几个量几个，最多 3 个
                // （listMatches 是按分数从高到低排的，先量的是最像的）
                const qsizetype nAbove = std::count_if(listMatches.begin(), listMatches.end(),
                                                       [&](const Match& m) { return m.dScore >= dMinScore; });
                qsizetype nBelowLeft = std::clamp<qsizetype>(nCount - nAbove, 0, 3);
                for (Match& m : listMatches) {
                    if (m.dScore >= dGoodScore) {
                        continue;
                    }
                    const bool bBelow = m.dScore < dMinScore;  // 20261121 ZJH 按原大小找的分数还没过门槛
                    if (bBelow && nBelowLeft-- <= 0) {
                        continue;
                    }
                    const double dTop = std::max(0.0, std::floor(m.dRow - dHalfCrop));
                    const double dLeft = std::max(0.0, std::floor(m.dCol - dHalfCrop));
                    const double dBottom = std::min(nHeight - 1.0, std::ceil(m.dRow + dHalfCrop));
                    const double dRight = std::min(nWidth - 1.0, std::ceil(m.dCol + dHalfCrop));
                    HRegion hoSpot;
                    hoSpot.GenCircle(m.dRow - dTop, m.dCol - dLeft, dRadius);
                    FindSettings fp;
                    fp.dAngleStart = settings.dAngleStart;
                    fp.dAngleExtent = settings.dAngleExtent;
                    fp.dMinScore = std::min(0.9, m.dScore);
                    fp.nMatches = 1;
                    // 20261121 ZJH 只在一小块里找一个：贪婪度用 0.9、亚像素用普通拟合，量一个从二十来毫秒降到几毫秒
                    fp.strSubPixel = QStringLiteral("least_squares");
                    fp.dGreediness = 0.9;
                    QList<Match> listScaled;
                    try {
                        pProbe->setTimeout(remainingMs(ctx));
                        listScaled = pProbe->findRaw(
                            hoImage.CropRectangle1(dTop, dLeft, dBottom, dRight).ReduceDomain(hoSpot), fp, 1);
                    } catch (const HException& ex) {
                        // 20261120 ZJH 超时：这个件就按原大小报；别的错照常抛
                        if (ex.ErrorCode() != H_ERR_TIMEOUT) {
                            throw;
                        }
                    }
                    // 20261121 ZJH 没过门槛的：量完要到 0.7（且不低于门槛）才算数——比训练的大六七成的十字按原大小找只有
                    // 0.45~0.57 分，量完 0.85 以上；假的缩到最小也才 0.5~0.68
                    const bool bAdopt = !listScaled.isEmpty() && std::abs(listScaled.first().dScaleR - 1.0) > 0.03 &&
                                        (bBelow ? listScaled.first().dScore >= std::max(dMinScore, s_dProbeAcceptScore)
                                                : listScaled.first().dScore >= m.dScore + 0.02);
                    if (bAdopt) {
                        m = listScaled.first();
                        m.dRow += dTop;
                        m.dCol += dLeft;
                        bChanged = true;
                    }
                }
                if (bChanged) {
                    std::stable_sort(listMatches.begin(), listMatches.end(),
                                     [](const Match& a, const Match& b) { return a.dScore > b.dScore; });
                }
            }
            // 20261121 ZJH 层数多的模板分数明显偏低（不到训练图上自己分数的九成）：在最像的几个周围（训练框长边以内）少两层
            // 再找一次，分数高出 0.05 就换。层数是训练时在训练图上挑的，挑高了顶层格子太粗，几个挨着的小东西糊成一团，
            // 往下追的时候卡在错开一截的地方：打光 3 三圆（90×220 的框）挑到 7 层，后 3 张全落到偏一个圆的位置、0.63 分
            // 报成找到；3~6 层都是 1.00 分、位置对。训练图上把图转、挪、缩、模糊、减对比、抹掉框外都分不出 7 层有毛病，
            // 只能在运行时发现分数不对再补救。只看前「找几个」个（最多 3 个），每个在一小块里找，几毫秒
            if (pMatcher->pShape && !pCoarse && !listMatches.isEmpty()) {
                const double dGoodSelf = 0.9 * params.number(QStringLiteral("trainScore"), 1.0);
                const Hlong nLevelsNow = pMatcher->levels();
                const RectParam boxLocal = rectOf(params, QStringLiteral("box"));
                const double dReach = std::max(boxLocal.dW, boxLocal.dH);  // 20261121 ZJH 在候选周围多远以内再找
                QList<Match> listBetter;
                int nChecked = 0;
                for (const Match& m : listMatches) {
                    if (nChecked >= std::min(nCount, 3) || nLevelsNow < 5 || m.dScore >= dGoodSelf) {
                        break;
                    }
                    ++nChecked;
                    HRegion hoAround;
                    hoAround.GenCircle(m.dRow, m.dCol, dReach);
                    FindSettings fl = f;
                    fl.bAll = false;
                    fl.nMatches = 1;
                    fl.nLevelsUse = nLevelsNow - 2;
                    // 20261123 ZJH 只在这个候选的角度两边各 s_dRecheckHalfDeg 度以内找（不超出工具的角度范围）：要补救的是
                    // 位置卡在错开一截的地方，角度差不了多少。整个角度范围再找时丝印圆孔两个模板各补一次、每次约 25 ms，
                    // 最慢一张 103 ms；只找两边 10° 每次 3~8 ms，最慢 61 ms
                    const double dHalf = s_dRecheckHalfDeg * s_dDegToRad;
                    const double dFrom = f.dAngleExtent >= 2 * std::numbers::pi
                                             ? m.dAngle - dHalf
                                             : std::max(f.dAngleStart, m.dAngle - dHalf);
                    const double dTo = f.dAngleExtent >= 2 * std::numbers::pi
                                           ? m.dAngle + dHalf
                                           : std::min(f.dAngleStart + f.dAngleExtent, m.dAngle + dHalf);
                    if (dTo > dFrom && dTo - dFrom < f.dAngleExtent) {
                        fl.dAngleStart = dFrom;
                        fl.dAngleExtent = dTo - dFrom;
                    }
                    QList<Match> listLocal;
                    try {
                        listLocal = pMatcher->findRaw(
                            hoSearch.ReduceDomain(hoAround.Intersection(hoSearch.GetDomain())), fl, 1);
                    } catch (const HException& ex) {
                        if (ex.ErrorCode() != H_ERR_TIMEOUT) {
                            throw;
                        }
                    }
                    if (!listLocal.isEmpty() && listLocal.first().dScore >= m.dScore + 0.05) {
                        qCInfo(lcCore) << "轮廓匹配：" << nLevelsNow << "层找到的分数偏低（" << m.dScore
                                       << "），周围少两层再找到" << listLocal.first().dScore << "，挪了"
                                       << std::hypot(listLocal.first().dRow - m.dRow, listLocal.first().dCol - m.dCol)
                                       << "像素";
                        listBetter.append(listLocal.first());
                    }
                }
                if (!listBetter.isEmpty()) {
                    listMatches.append(listBetter);
                    std::stable_sort(listMatches.begin(), listMatches.end(),
                                     [](const Match& a, const Match& b) { return a.dScore > b.dScore; });
                }
            }
            // 20261121 ZJH 自动量大小的第二种做法（拿原图的边建的小框模板）：按原大小过了分数门槛的不够「找几个」那么多，
            // 就拿带缩放的模板（0.5~2 倍）整图再找一遍，大小确实变了（差 3% 以上）、分数到 0.7（且不低于门槛）的才要。
            // 不在候选原地量：大小差得多的件按原大小连候选都不是（8mm 三圆那组：拍得远近不一样的 4 张，按原大小最像的
            // 几处全是背景上的划痕，在它们原地量 3 个白花 200 ms）。一拍只做一次（快模板那一遍做过，原模板那一遍就不做了）；
            // 最多给 s_dProbeFullMs 毫秒，超了就照没找到报。找法见 scaledPassSettings，门槛和用不用训练时在训练图上实测定。
            // 过了门槛、却不到训练图上自己分数九成的也算“没找够”：件小了四分之一时按原大小常常也有 0.6 几分、过了门槛，
            // 报出来的位置却偏好几像素（合成用例 L 形件偏 8 像素）。这种时候带缩放的要比它高出 0.05、大小差 5% 以上才换
            // 20261122 ZJH 快模板那一遍不做：快模板只验证过“按原大小找得回训练的那一个”，它没找够不说明件的大小变了，
            // 可能只是它（层数多、点精简过）在这张图上漏了。原来在快模板那一遍就带缩放整图找，工mark 那组一张图上
            // 快模板按原大小最像的才 0.76，带缩放找到别处一个 1.31 倍的东西 0.915 分报成找到，原模板按原大小找的是 0.988
            // 分、位置对。现在快模板没找够就报没找到，交给原模板那一遍，原模板也没找够才带缩放找
            const double dGoodScore = 0.9 * params.number(QStringLiteral("trainScore"), 1.0);
            const double dBestPlain = listMatches.isEmpty() ? 0.0 : listMatches.first().dScore;
            if (pProbe && bProbeFromImage && !bScaledTried && !bFast &&
                std::count_if(listMatches.begin(), listMatches.end(),
                              [&](const Match& m) { return m.dScore >= std::max(dMinScore, dGoodScore); }) < nCount) {
                bScaledTried = true;
                FindSettings fs = scaledPassSettings(settings, f.nFallback);
                fs.strSubPixel = f.strSubPixel;
                QElapsedTimer timerScaled;
                timerScaled.start();
                QList<Match> listScaled;
                try {
                    pProbe->setTimeout(std::min<Hlong>(remainingMs(ctx), static_cast<Hlong>(s_dProbeFullMs)));
                    listScaled = pProbe->findRaw(hoSearch, fs, fs.nMatches);
                } catch (const HException& ex) {
                    if (ex.ErrorCode() != H_ERR_TIMEOUT) {
                        throw;
                    }
                }
                // 20261121 ZJH 门槛：不低于 0.7、不低于按原大小的门槛、不低于训练时带缩放找出来的像它的东西 + 0.05
                const double dNeed =
                    std::max({dMinScore, s_dProbeAcceptScore, params.number(QStringLiteral("scaleProbeGate"), 0)});
                const bool bPlainPassed = dBestPlain >= dMinScore;  // 20261121 ZJH 按原大小的已经过了门槛
                listScaled.removeIf([&](const Match& m) {
                    return m.dScore < dNeed || std::abs(m.dScaleR - 1.0) <= (bPlainPassed ? 0.05 : 0.03) ||
                           (bPlainPassed && m.dScore < dBestPlain + 0.05);
                });
                // 20261121 ZJH 参考点换成原模板的（训练时量的差，按找到的角度、大小转过去）
                const QPointF ptProbeOffset = pointOf(params, QStringLiteral("scaleProbeOffset"), QPointF());
                for (Match& m : listScaled) {
                    const QPointF ptRef = correctedRef(m);
                    const QPointF ptDelta = mapLocal(ptRef, m.dAngle, m.dScaleC, m.dScaleR, ptProbeOffset) - ptRef;
                    m.dCol += ptDelta.x();
                    m.dRow += ptDelta.y();
                }
                qCInfo(lcCore) << "轮廓匹配：按原大小没找够（最像的" << dBestPlain << "），带缩放整图再找一遍用了"
                               << timerScaled.nsecsElapsed() / 1e6 << "ms，找到" << listScaled.size() << "个"
                               << (listScaled.isEmpty() ? 0.0 : listScaled.first().dScaleR) << "倍";
                if (!listScaled.isEmpty()) {
                    listMatches.append(listScaled);
                    std::stable_sort(listMatches.begin(), listMatches.end(),
                                     [](const Match& a, const Match& b) { return a.dScore > b.dScore; });
                }
            }
            const QPointF ptRefTrain = pointOf(params, QStringLiteral("ref"), QPointF());
            const QPointF ptOriginTrain = pointOf(params, QStringLiteral("origin"), ptRefTrain);
            // 20261120 ZJH ① 灰度模板是绕训练时的定位点建的；定位点以后挪了，灰度那几步仍按那个点算
            const QPointF ptGrayTrain = pointOf(params, QStringLiteral("grayOrigin"), ptOriginTrain);
            // 20261119 ZJH 灰度模板：候选认人、精修、相似度都要（关了精修也用它认人）
            const QByteArray baGray = params.models().value(s_strGrayExt);
            const GrayTemplate* pGray = grayTemplate(baGray);
            // 20261120 ZJH ⑩ 灰度模板文件在、却坏了：数据可能有错，明确报，不悄悄跳过认错检查
            if (!baGray.isEmpty() && !pGray) {
                return ToolResult::failure(tool_status::s_nNotTrained, QStringLiteral("灰度模板文件坏了，要重新训练"));
            }
            const Image& img = settings.dSmooth > 0 ? imgSmoothed : ctx.images.first().image;
            // 20261121 ZJH 局部会反时的灰度救回（门槛训练时定的，见训练里 grayRescue 的说明）：每个候选量一下整框灰度，
            // 到了门槛的按灰度从高到低排在最前面，不受分数门槛管
            QList<Match> listRescued;
            if (const double dGrayRescue = params.number(QStringLiteral("grayRescue"), 0);
                dGrayRescue > 0 && autoTuneOn(params) && pGray && !pGray->vecBoxU.empty() && !pCoarse &&
                // 20261121 ZJH 过了分数门槛的已经够「找几个」那么多就不用救（每个候选量一次整框灰度，大框上一次一毫秒）
                std::count_if(listMatches.begin(), listMatches.end(),
                              [&](const Match& m) { return m.dScore >= dMinScore; }) < nCount &&
                settings.strMetric == QStringLiteral("ignore_local_polarity") &&
                settings.strScale == QStringLiteral("none")) {
                QList<std::pair<double, Match>> listByGray;
                for (const Match& m : listMatches) {
                    if (m.dScore >= dMinScore || std::abs(m.dScaleC - 1.0) > 1e-3) {
                        continue;  // 20261121 ZJH 过了分数门槛的用不着救；量过大小的不比灰度
                    }
                    const QPointF ptG = mapLocal(correctedRef(m), m.dAngle, 1.0, 1.0, ptGrayTrain - ptRefTrain);
                    const double dGray = boxCorrelation(img, *pGray, Pose2D{ptG.x(), ptG.y(), m.dAngle / s_dDegToRad});
                    if (dGray >= dGrayRescue) {
                        listByGray.append({dGray, m});
                    }
                }
                std::stable_sort(listByGray.begin(), listByGray.end(),
                                 [](const auto& a, const auto& b) { return a.first > b.first; });
                // 20261121 ZJH 救回的件轮廓本来就对得差（分数低），位置常常偏十几像素（23 号图长槽两张偏了 15 像素：
                // 贴到了旁边一条平行的边上；灰度已经 0.9 以上的也有偏 8 像素的）。灰度既然像，就按整框灰度在周围挪着找
                // 最像的位置（先粗：±18 像素每 6 像素一格，原位置已经 0.9 以上的 ±12 像素；再细：±4 像素每 2 像素一格），最后灰度精修。只做前「找几个」个
                int nPolished = 0;
                for (const auto& [dGrayHere, mIn] : listByGray) {
                    Match m = mIn;
                    if (nPolished++ < nCount) {
                        const QPointF ptG0 = mapLocal(correctedRef(m), m.dAngle, 1.0, 1.0, ptGrayTrain - ptRefTrain);
                        QPointF ptBest = ptG0;
                        double dBest = dGrayHere;
                        for (const auto& [dReach, dStep] :
                             {dGrayHere < 0.9 ? std::pair{18.0, 6.0} : std::pair{12.0, 6.0}, std::pair{4.0, 2.0}}) {
                            const QPointF ptCenter = ptBest;
                            for (double dy = -dReach; dy <= dReach + 1e-9; dy += dStep) {
                                for (double dx = -dReach; dx <= dReach + 1e-9; dx += dStep) {
                                    const QPointF pt = ptCenter + QPointF(dx, dy);
                                    const double dGray =
                                        boxCorrelation(img, *pGray, Pose2D{pt.x(), pt.y(), m.dAngle / s_dDegToRad});
                                    if (dGray > dBest) {
                                        dBest = dGray;
                                        ptBest = pt;
                                    }
                                }
                            }
                        }
                        Pose2D poseG{ptBest.x(), ptBest.y(), m.dAngle / s_dDegToRad};
                        if (const RefineResult refined = refineGrayPose(img, *pGray, poseG, 3.0, 1.0); refined.bOk) {
                            poseG = refined.pose;
                        }
                        // 20261121 ZJH 灰度模板原点的位姿换回 HALCON 原样报的参考点
                        const QPointF ptRefNew = poseToImage(poseG, ptRefTrain - ptGrayTrain);
                        m.dAngle = poseG.dAngleDeg * s_dDegToRad;
                        const QPointF ptRaw = uncorrectedRef(ptRefNew, m.dAngle);
                        m.dCol = ptRaw.x();
                        m.dRow = ptRaw.y();
                    }
                    listRescued.append(m);
                }
            }
            // 20261120 ZJH 自动抬高的分数门槛：最终分数不够的不要；记下最高的那个分数，报错时说清楚
            const double dBestSeen = listMatches.isEmpty() ? 0.0 : listMatches.first().dScore;
            listMatches.removeIf([&](const Match& m) { return m.dScore < dMinScore; });
            // 20261121 ZJH 过了分数门槛的在前（按分数），救回的跟在后面（按灰度）：有过关的就用过关的
            listMatches.append(listRescued);
            // 20261119 ZJH 没找到
            if (listMatches.isEmpty()) {
                QString strWhy = dAutoScore > dUserScore
                                     ? QStringLiteral(
                                           "没找到工件（最像的一处分数 %2，低于 %1；训练图里有像它的东西，"
                                           "分数门槛自动抬到了这么高）")
                                           .arg(dMinScore, 0, 'f', 2)
                                           .arg(dBestSeen, 0, 'f', 2)
                                     : QStringLiteral("没找到工件（分数都低于 %1）").arg(dMinScore, 0, 'f', 2);
                // 20261121 ZJH 角度范围不是整圈：件转出范围也是这个结果，提一句（表圈那组角度范围设 150，
                // 转到 169°、−178° 的两张报的是“最像的一处 0.80”，看不出是角度的事）
                if (settings.dAngleExtent < 2 * std::numbers::pi - 1e-6) {
                    strWhy += QStringLiteral("；件也可能转出了「角度范围」（现在 ±%1°）")
                                  .arg(params.number(QStringLiteral("angleRange"), 15));
                }
                return ToolResult::failure(tool_status::s_nNotFound, strWhy);
            }
            // 20261120 ZJH 每个候选：参考点（图上，已修正）、角度（弧度）、缩放、分数；定位点、灰度位姿都从参考点推
            struct Candidate {
                QPointF ptRef;
                double dAngle = 0, dScaleC = 1, dScaleR = 1, dScore = 0;
            };
            // 20261120 ZJH 训练图上某点（训练坐标）在这个候选上落到图上哪里
            const auto placeAt = [&](const Candidate& cand, const QPointF& ptTrain) {
                return mapLocal(cand.ptRef, cand.dAngle, cand.dScaleC, cand.dScaleR, ptTrain - ptRefTrain);
            };
            // 20261120 ZJH 灰度模板原点在这个候选上的位姿
            const auto grayPose = [&](const Candidate& cand) {
                const QPointF pt = placeAt(cand, ptGrayTrain);
                return Pose2D{pt.x(), pt.y(), cand.dAngle / s_dDegToRad};
            };
            QList<Candidate> listCands;
            for (const Match& m : listMatches) {
                // 20261119 ZJH 只比分数和最好的差不多的
                if (m.dScore < listMatches.first().dScore - s_dTieScore) {
                    continue;
                }
                listCands.append({correctedRef(m), m.dAngle, m.dScaleC, m.dScaleR, m.dScore});
            }
            // 20261119 ZJH ④ 对称的标记：角度规整到离角度中心最近的那一个周期；整个摆放绕对称中心转回去，
            // 定位点跟着走（只改角度不动位置的话，定位点不在对称中心时会偏）
            const double dPeriodDeg = params.number(QStringLiteral("symDeg"));
            const double dCenterDeg = params.number(QStringLiteral("angleCenter"));
            const QPointF ptSymTrain = pointOf(params, QStringLiteral("symCenter"), ptRefTrain);
            const auto normalizeCand = [&](Candidate& cand) {
                const double dTurn =
                    cand.dAngle / s_dDegToRad - normalizeSymmetric(cand.dAngle / s_dDegToRad, dPeriodDeg, dCenterDeg);
                if (std::abs(dTurn) > 1e-9) {
                    const QPointF ptSym = placeAt(cand, ptSymTrain);  // 20261120 ZJH 对称中心在图上
                    cand.ptRef = poseToImage(Pose2D{ptSym.x(), ptSym.y(), -dTurn}, cand.ptRef - ptSym);
                    cand.dAngle -= dTurn * s_dDegToRad;
                }
            };
            for (Candidate& cand : listCands) {
                normalizeCand(cand);
            }
            // 20261120 ZJH 极性允许整体反：亮暗全反的件相关系数是负的，按绝对值比；允许局部反：相关系数说明不了什么，不查
            const bool bLocalPolarity = settings.strMetric == QStringLiteral("ignore_local_polarity");
            const bool bGlobalPolarity = settings.strMetric == QStringLiteral("ignore_global_polarity");
            const auto similarity = [&](const Candidate& cand) {
                const double dValue = boxCorrelation(img, *pGray, grayPose(cand), cand.dScaleC, cand.dScaleR);
                return bGlobalPolarity ? std::abs(dValue) : dValue;
            };
            // 20261119 ZJH ③ 只有一个就是它；几个分数相近的：挑整框灰度最像的
            int nBest = 0;
            if (listCands.size() > 1 && pGray && !pGray->vecBoxU.empty() && !bLocalPolarity) {
                double dBestCorr = -2;
                for (int i = 0; i < listCands.size(); ++i) {
                    const double dCorr = similarity(listCands[i]);
                    if (dCorr > dBestCorr) {
                        dBestCorr = dCorr;
                        nBest = i;
                    }
                }
            }
            // 20261120 ZJH 一个候选收尾：灰度精修、灰度相似度、分头尾，改的是 best 本身；过关返回成功，不过关返回原因
            const auto finish = [&](Candidate& best, double& dCorrOut) -> ToolResult {
                // 20261120 ZJH 缩放了（设了缩放，或者自动量出来这个件大小变了）：不精修、不做方向核对
                const bool bScaled = settings.strScale != QStringLiteral("none") ||
                                     std::abs(best.dScaleC - 1.0) > 1e-3 || std::abs(best.dScaleR - 1.0) > 1e-3;
                // 20261120 ZJH 会顺着直边滑的模板：轮廓定不住这个方向，顺着它来回挪（先粗后细），取整框灰度最像的位置；
                // 比原位置好出 0.02 才挪。挪完照常精修
                const double dSlideLen = params.number(QStringLiteral("slideLen"));
                if (dSlideLen > 0 && pGray && !pGray->vecBoxU.empty() && !bLocalPolarity && !bScaled) {
                    const QPointF ptDirTrain = pointOf(params, QStringLiteral("slideDir"), QPointF());
                    const QPointF ptDir = placeAt(best, ptRefTrain + ptDirTrain) - placeAt(best, ptRefTrain);
                    const double dGrayHere = similarity(best);  // 20261120 ZJH 原位置的灰度相似度
                    double dBestGray = dGrayHere, dBestShift = 0;
                    const QList<QPointF> listBoxCorners = rectOf(params, QStringLiteral("box")).corners();
                    const auto tryShift = [&](double dShift) {
                        Candidate moved = best;
                        moved.ptRef = best.ptRef + ptDir * dShift;
                        // 20261120 ZJH 挪完训练框要还整个在图里：件有一半出了画面时，剩下那半的灰度照样能很像，
                        // 不能把它挪到图边上报成找到（test 那组 2222.bmp）
                        for (const QPointF& ptCorner : listBoxCorners) {
                            const QPointF pt = placeAt(moved, ptCorner);
                            if (pt.x() < 0 || pt.y() < 0 || pt.x() > nWidth - 1 || pt.y() > nHeight - 1) {
                                return;
                            }
                        }
                        const double dGray = similarity(moved);
                        if (dGray > dBestGray) {
                            dBestGray = dGray;
                            dBestShift = dShift;
                        }
                    };
                    // 20261120 ZJH 原位置已经很像（0.97 以上）就不挪了，省时间（来回试一遍要二三十毫秒）
                    if (dGrayHere < 0.97) {
                        const double dCoarse = std::max(2.0, dSlideLen / 16);  // 20261120 ZJH 粗步长
                        for (double dShift = -dSlideLen; dShift <= dSlideLen + 1e-9; dShift += dCoarse) {
                            tryShift(dShift);
                        }
                        const double dCenter =
                            dBestShift;  // 20261120 ZJH 粗挑出来的位置，周围 2 像素一步再挑（细的交给精修）
                        for (double dShift = dCenter - dCoarse; dShift <= dCenter + dCoarse + 1e-9; dShift += 2.0) {
                            tryShift(dShift);
                        }
                    }
                    if (dBestGray > dGrayHere + 0.02) {
                        best.ptRef += ptDir * dBestShift;
                    }
                }
                // 20261121 ZJH 轮廓贴到了旁边的边上：整框灰度不太像（不到 0.9）时，在周围挪着找灰度最像的位置（±12 像素
                // 每 6 像素一格，再 ±4 像素每 2 像素一格，一共 50 个位置），好出 0.01 就挪（顺着长边挪灰度变得少，门槛高了拉不回来），挪完照常精修。23 号图的长槽换了打光通道：
                // 轮廓分数 0.5~0.9 的那些落点比灰度对得上的位置偏了 6~9 像素（贴到了平行的另一条边上），精修只管
                // 1.5 像素拉不回来；拿明暗图案的结果对，挪完的差 1~3 像素
                if (pGray && !pGray->vecBoxU.empty() && !bLocalPolarity && !bScaled && !pCoarse && refineOn(params)) {
                    const double dGrayHere = similarity(best);
                    if (dGrayHere < 0.9) {
                        QPointF ptShift;
                        double dBestGray = dGrayHere;
                        for (const auto& [dReach, dStep] : {std::pair{12.0, 6.0}, std::pair{4.0, 2.0}}) {
                            const QPointF ptCenter = ptShift;
                            for (double dy = -dReach; dy <= dReach + 1e-9; dy += dStep) {
                                for (double dx = -dReach; dx <= dReach + 1e-9; dx += dStep) {
                                    Candidate moved = best;
                                    moved.ptRef = best.ptRef + ptCenter + QPointF(dx, dy);
                                    const double dGray = similarity(moved);
                                    if (dGray > dBestGray) {
                                        dBestGray = dGray;
                                        ptShift = ptCenter + QPointF(dx, dy);
                                    }
                                }
                            }
                        }
                        if (dBestGray > dGrayHere + 0.01) {
                            qCInfo(lcCore) << "轮廓匹配：整框灰度" << dGrayHere << "，挪" << ptShift.x() << ptShift.y()
                                           << "像素后" << dBestGray << "（轮廓分数" << best.dScore << "）";
                            best.ptRef += ptShift;
                        }
                    }
                }
                // 20261119 ZJH ② 灰度精修：没收敛、发散就保留匹配的结果（极性允许反时亮暗可能和模板相反，不做）
                const bool bCanRefine = pGray && !bScaled && !bLocalPolarity && !bGlobalPolarity && refineOn(params);
                // 20261120 ZJH ⑧ 快模板（缩小找的只是粗位置）必须靠灰度精修收尾（缩小找允许挪到缩小倍数 + 1 像素）；
                // 精修不了、没收敛就报没找到，交给原模板再找一遍
                // 20261121 ZJH 只有缩小找的要这样；原图上的快模板（精简过点、多建了层）给的就是亚像素位置，精修不了也算数
                // （以前一律不算：选了局部会反的工具，快模板每次白找一遍再退回原模板，用户的小 mark 找一次 3.3 秒）
                if (pCoarse && !bCanRefine) {
                    return ToolResult::failure(tool_status::s_nNotFound, QStringLiteral("缩小找要灰度精修收尾"));
                }
                if (bCanRefine) {
                    const RefineResult refined =
                        pCoarse ? refineGrayPose(img, *pGray, grayPose(best), coarseInfo.dZoom + 1, 1.0)
                                : refineGrayPose(img, *pGray, grayPose(best));
                    if (refined.bOk) {
                        // 20261120 ZJH 精修的是灰度模板原点的位姿：参考点按刚体关系换回来
                        best.ptRef = poseToImage(refined.pose, ptRefTrain - ptGrayTrain);
                        best.dAngle = refined.pose.dAngleDeg * s_dDegToRad;
                    } else if (bFast) {
                        // 20261120 ZJH 快模板起步离得远（精修拉不回来）、整框相似度却可能照样过关（网纹），不能报出去
                        return ToolResult::failure(tool_status::s_nNotFound, QStringLiteral("快模板的精修没收敛"));
                    }
                }
                // 20261120 ZJH 近似对称的件：转 1、2…个周期各比一次整框灰度，最像的那个才是头尾对的；换了头尾就再精修一次
                // 20261121 ZJH 选了「局部会反」也比：原来整个跳过，矩形测试图 6 个里 2 个头尾反了（框里标的字各不一样，
                // 倒过来时字的轮廓反而对得更好，箭头只占轮廓一小部分）。局部会反时灰度可能真的反了，所以要求转过去的那个
                // 灰度明显更像（高出 0.05、且到 0.5）才换；真的局部反了的件两边都不像，照 HALCON 的
                const double dNearSymDeg = params.number(QStringLiteral("nearSymDeg"));
                if (dNearSymDeg > 0 && pGray && !pGray->vecBoxU.empty() && !bScaled) {
                    const QPointF ptNearTrain = pointOf(params, QStringLiteral("nearSymCenter"), ptRefTrain);
                    const QPointF ptNear = placeAt(best, ptNearTrain);  // 20261120 ZJH 对称中心在图上
                    const int nTurns = static_cast<int>(std::lround(360.0 / dNearSymDeg));
                    Candidate bestTurned = best;
                    double dBestGray = similarity(best);
                    for (int k = 1; k < nTurns; ++k) {
                        const double dTurn = k * dNearSymDeg;  // 20261120 ZJH 再转多少度
                        Candidate turned = best;
                        turned.ptRef = poseToImage(Pose2D{ptNear.x(), ptNear.y(), dTurn}, best.ptRef - ptNear);
                        turned.dAngle = best.dAngle + dTurn * s_dDegToRad;
                        // 20261120 ZJH 转出角度范围的摆法不算
                        const double dOffset =
                            std::fmod(std::fmod(turned.dAngle - settings.dAngleStart, 2 * std::numbers::pi) +
                                          2 * std::numbers::pi,
                                      2 * std::numbers::pi);
                        if (dOffset > settings.dAngleExtent + 1e-6) {
                            continue;
                        }
                        turned.dAngle = settings.dAngleStart + dOffset;
                        const double dGray = similarity(turned);
                        if (bLocalPolarity ? dGray > dBestGray + 0.05 && dGray >= 0.5 : dGray > dBestGray + 0.02) {
                            dBestGray = dGray;
                            bestTurned = turned;
                        }
                    }
                    if (bestTurned.dAngle != best.dAngle) {
                        best = bestTurned;
                        if (bCanRefine) {
                            const RefineResult refined = refineGrayPose(img, *pGray, grayPose(best));
                            if (refined.bOk) {
                                best.ptRef = poseToImage(refined.pose, ptRefTrain - ptGrayTrain);
                                best.dAngle = refined.pose.dAngleDeg * s_dDegToRad;
                            }
                        }
                    }
                }
                // 20261120 ZJH 方向核对：靠一小块东西定方向的件，原地转别的角度分数差不到训练时的四成，就是没有那块东西
                const double dOrientGap = params.number(QStringLiteral("orientGap"));
                if (dOrientGap > 0 && !bScaled) {
                    ShapeMatcher* pPlain =
                        matcher(params);  // 20261120 ZJH 用原模板核对（快模板、粗模板的分数不是一回事）
                    if (pPlain && pPlain->pShape) {
                        const double dHalfTurn = std::max(std::ldexp(1.0, static_cast<int>(pPlain->levels())) + 2,
                                                          0.25 * std::max(rectOf(params, QStringLiteral("box")).dW,
                                                                          rectOf(params, QStringLiteral("box")).dH));
                        TurnScores turn;
                        try {
                            turn = turnScores(*pPlain, hoSearch, settings, best.ptRef.y(), best.ptRef.x(), best.dAngle,
                                              0.7 * best.dScore, dHalfTurn);
                        } catch (const HException& ex) {
                            if (ex.ErrorCode() != H_ERR_TIMEOUT) {
                                throw;
                            }
                        }
                        if (turn.dSame > 0 && turn.dOther >= 0 && turn.dSame - turn.dOther < 0.4 * dOrientGap) {
                            return ToolResult::failure(
                                tool_status::s_nNotFound,
                                QStringLiteral("方向定不下来：这一处转别的角度轮廓分数几乎一样（%1 对 %2），"
                                               "训练时用来定方向的那块东西这里没有")
                                    .arg(turn.dSame, 0, 'f', 2)
                                    .arg(turn.dOther, 0, 'f', 2));
                        }
                    }
                }
                // 20261119 ZJH ⑥ 灰度相似度：整个训练框的灰度和训练图的相关系数。轮廓像、灰度不像的多半认错了地方，
                // 报没找到（失败不能报成成功）；旧方案没有灰度模板时不查
                const double dCorr = pGray && !pGray->vecBoxU.empty() && !bLocalPolarity ? similarity(best) : qQNaN();
                dCorrOut = dCorr;
                // 20261120 ZJH 灰度门槛：勾着「自动调参」、训练时定过（新训练的模板才有）就用自动的，否则用填的
                // 「找几个」大于 1 时不用按像它的东西抬高的值，取 0.5
                const double dCorrTrained = params.number(QStringLiteral("minCorrAuto"), 0);
                const bool bCorrAuto = autoTuneOn(params) && dCorrTrained > 0;
                const double dMinCorr =
                    bCorrAuto ? (bAutoGates ? dCorrTrained : 0.5) : params.number(QStringLiteral("minCorr"), 0.8);
                if (!std::isnan(dCorr) && dMinCorr > 0 && dCorr < dMinCorr) {
                    return ToolResult::failure(
                        tool_status::s_nNotFound,
                        QStringLiteral(
                            "找到的那处轮廓像（分数 %4）、框里灰度不像（灰度相似度 %2，低于 %3）：要么认错了地方，"
                            "要么这张的打光、曝光和训练图差得多——看图确认是对的，就把「最低灰度相似度」调低（比如 "
                            "0.6）；"
                            "件转得比角度范围 ±%1° 多的话把角度范围设大（整圈转的设 180），改了要重新训练")
                            .arg(params.number(QStringLiteral("angleRange"), 15))
                            .arg(dCorr, 0, 'f', 2)
                            .arg(dMinCorr, 0, 'f', 2)
                            .arg(best.dScore, 0, 'f', 2));
                }
                // 20261120 ZJH ⑦ 对称的标记分头尾：绕对称中心转 0、1、…个周期，挑框外一圈最像的；分不出、或分出来的头尾
                // 转出了角度范围，都报没找到（角度错了后面跟着它的工具全错，不能报成功）
                const QByteArray baHead = params.models().value(s_strHeadExt);
                if (dPeriodDeg > 0 && !baHead.isEmpty() && !bLocalPolarity) {
                    GrayTemplate tplHead;
                    if (!GrayTemplate::deserialize(baHead, tplHead)) {
                        return ToolResult::failure(tool_status::s_nNotTrained,
                                                   QStringLiteral("分头尾的灰度模板文件坏了，要重新训练"));
                    }
                    const int nTurns = static_cast<int>(std::lround(360.0 / dPeriodDeg));
                    const QPointF ptSym = placeAt(best, ptSymTrain);  // 20261120 ZJH 对称中心在图上（转几个周期都不动）
                    int nBestTurn = 0;                                // 20261120 ZJH 最像的转几个周期
                    double dFirst = -2, dSecond = -2;                 // 20261120 ZJH 最像、第二像的相关系数
                    for (int k = 0; k < nTurns; ++k) {
                        double dValue = boxCorrelation(
                            img, tplHead, Pose2D{ptSym.x(), ptSym.y(), best.dAngle / s_dDegToRad + k * dPeriodDeg});
                        dValue = bGlobalPolarity ? std::abs(dValue) : dValue;
                        if (dValue > dFirst) {
                            dSecond = dFirst;
                            dFirst = dValue;
                            nBestTurn = k;
                        } else if (dValue > dSecond) {
                            dSecond = dValue;
                        }
                    }
                    if (dFirst - dSecond < s_dHeadRunGap) {
                        return ToolResult::failure(
                            tool_status::s_nNotFound,
                            QStringLiteral("标记转 %1° 一样，框外一圈也分不出头尾（相关系数 %2、%3），角度定不下来")
                                .arg(dPeriodDeg)
                                .arg(dFirst, 0, 'f', 2)
                                .arg(dSecond, 0, 'f', 2));
                    }
                    if (nBestTurn != 0) {
                        const double dTurn = nBestTurn * dPeriodDeg;  // 20261120 ZJH 要再转的角度（度）
                        best.ptRef = poseToImage(Pose2D{ptSym.x(), ptSym.y(), dTurn}, best.ptRef - ptSym);
                        best.dAngle += dTurn * s_dDegToRad;
                    }
                    // 20261120 ZJH 角度归到角度范围里；归不进去就是件转过了头
                    const double dStart = settings.dAngleStart;
                    const double dOffset =
                        std::fmod(std::fmod(best.dAngle - dStart, 2 * std::numbers::pi) + 2 * std::numbers::pi,
                                  2 * std::numbers::pi);
                    if (dOffset > settings.dAngleExtent + 1e-6) {
                        return ToolResult::failure(
                            tool_status::s_nNotFound,
                            QStringLiteral("标记转 %1° 一样，按框外一圈分头尾，件转到了 %2°，超出角度范围 ±%3°；"
                                           "件转得多的话把角度范围设大（整圈转的设 180），改了要重新训练")
                                .arg(dPeriodDeg)
                                .arg(std::remainder(best.dAngle / s_dDegToRad, 360.0), 0, 'f', 1)
                                .arg(params.number(QStringLiteral("angleRange"), 15)));
                    }
                    best.dAngle = dStart + dOffset;
                }
                return ToolResult();
            };
            // 20261120 ZJH 找到的一个件画上：轮廓（灰度模板画框）和定位点十字
            const auto draw = [&](const Candidate& best, ToolResult& result) {
                const qsizetype nGraphicFrom = result.listGraphics.size();  // 20261123 ZJH 这一件的图形从这里起
                const QPointF ptOriginNow = placeAt(best, ptOriginTrain);
                // 20261119 ZJH 图形画在最终位姿上
                const double dAngleRad = best.dAngle;
                const QPointF ptRefNow = best.ptRef;
                if (pMatcher->pShape) {
                    // 20261119 ZJH 形状模板：轮廓（模板坐标以参考点为原点）按缩放、转角、平移变到图上
                    HHomMat2D hoHom;
                    hoHom = hoHom.HomMat2dScale(best.dScaleR, best.dScaleC, 0, 0)
                                .HomMat2dRotate(dAngleRad, 0, 0)
                                .HomMat2dTranslate(ptRefNow.y(), ptRefNow.x());
                    const HXLDCont hoContours = pMatcher->displayContours().AffineTransContourXld(hoHom);
                    for (Hlong i = 1; i <= hoContours.CountObj(); ++i) {
                        HTuple htRows, htCols;
                        hoContours.SelectObj(i).GetContourXld(&htRows, &htCols);
                        Graphic graphic;
                        graphic.eKind = Graphic::Kind::Polyline;
                        for (Hlong k = 0; k < htRows.Length(); ++k) {
                            graphic.listPoints.append(QPointF(htCols[k].D(), htRows[k].D()));
                        }
                        result.listGraphics.append(graphic);
                    }
                } else {
                    // 20261120 ZJH 灰度模板没有轮廓：画找到的训练框（四个角跟着位姿转）
                    const RectParam box = rectOf(params, QStringLiteral("box"));
                    Graphic graphic;
                    graphic.eKind = Graphic::Kind::Polyline;
                    QList<QPointF> listBoxCorners = box.corners();
                    listBoxCorners.append(listBoxCorners.first());  // 20261120 ZJH 首尾相接
                    for (const QPointF& ptCorner : listBoxCorners) {
                        graphic.listPoints.append(placeAt(best, ptCorner));
                    }
                    result.listGraphics.append(graphic);
                }
                Graphic cross;  // 20261119 ZJH 定位点十字
                cross.eKind = Graphic::Kind::Cross;
                cross.pt1 = ptOriginNow;
                cross.dRadius = 12;
                result.listGraphics.append(cross);
                listInstances.append({Pose2D{ptOriginNow.x(), ptOriginNow.y(), best.dAngle / s_dDegToRad}, best.dScore,
                                      nGraphicFrom, result.listGraphics.size()});
            };
            Candidate best = listCands[nBest];
            double dCorr = qQNaN();
            if (ToolResult resultBad = finish(best, dCorr); !resultBad.ok()) {
                // 20261120 ZJH 「找几个」大于 1 时，分数最高的那个不过关（没有方向特征、灰度不像…）不能挡住后面的：
                // 按分数往下找第一个过关的当头一个；一个都不过关才报最高那个的原因
                bool bRescued = false;
                for (qsizetype i = 0; nCount > 1 && !bRescued && i < listMatches.size(); ++i) {
                    Candidate cand{correctedRef(listMatches[i]), listMatches[i].dAngle, listMatches[i].dScaleC,
                                   listMatches[i].dScaleR, listMatches[i].dScore};
                    normalizeCand(cand);
                    double dCorrCand = qQNaN();
                    if (finish(cand, dCorrCand).ok()) {
                        best = cand;
                        dCorr = dCorrCand;
                        bRescued = true;
                    }
                }
                if (!bRescued) {
                    return resultBad;
                }
            }
            // 20261120 ZJH 定位点：训练时的定位点按最终的参考点、角度、缩放放到图上（后面的工具跟分数最高的这个）
            const QPointF ptOriginNow = placeAt(best, ptOriginTrain);
            result.pose = Pose2D{ptOriginNow.x(), ptOriginNow.y(), best.dAngle / s_dDegToRad};
            result.geo.optPoint = ptOriginNow;  // 20261126 ZJH 几何结果：定位点
            result.listItems.append({QStringLiteral("score"), best.dScore, true, QStringLiteral("分数"), QString()});
            // 20261120 ZJH 灰度相似度（缺省不判）；没有灰度模板、极性允许局部反时算不出
            result.listItems.append({QStringLiteral("corr"), std::isnan(dCorr) ? 0.0 : dCorr, !std::isnan(dCorr),
                                     QStringLiteral("灰度相似度"), QString(), false});
            draw(best, result);
            // 20261120 ZJH 找几个 > 1：其余 HALCON 找到的（和已收下的隔开半个训练框以上）各自精修、查灰度、分头尾，
            // 过关的收下、画上；不过关的跳过，不影响分数最高的那个
            QList<QPointF> listTaken{best.ptRef};
            const RectParam boxTrain = rectOf(params, QStringLiteral("box"));
            const double dApart = 0.5 * std::max(4.0, std::min(boxTrain.dW, boxTrain.dH));
            const auto taken = [&](const QPointF& pt) {
                return std::any_of(listTaken.begin(), listTaken.end(), [&](const QPointF& ptTaken) {
                    return std::hypot(pt.x() - ptTaken.x(), pt.y() - ptTaken.y()) < dApart;
                });
            };
            for (const Match& m : listMatches) {
                if (listTaken.size() >= nCount) {
                    break;
                }
                Candidate cand{correctedRef(m), m.dAngle, m.dScaleC, m.dScaleR, m.dScore};
                normalizeCand(cand);
                if (taken(cand.ptRef)) {
                    continue;
                }
                double dCorrCand = qQNaN();
                if (!finish(cand, dCorrCand).ok() || taken(cand.ptRef)) {
                    continue;
                }
                listTaken.append(cand.ptRef);
                draw(cand, result);
            }
            // 20261120 ZJH 找到几个（缺省不判，判定表里打勾、设下限就能要求“必须找全”）
            result.listItems.append({QStringLiteral("count"), static_cast<double>(listTaken.size()), true,
                                     QStringLiteral("找到几个"), QString(), false});
            return result;
        };
        // 20261121 ZJH 用了快速第一遍、收尾却没过关（报没找到）的，关掉快速第一遍按完整找法再来一遍
        const auto run = [&](ShapeMatcher* pMatcher, ShapeMatcher* pCoarse, bool bFast) {
            bQuickUsed = false;
            ToolResult result = attempt(pMatcher, pCoarse, bFast);
            if (!result.ok() && result.nStatus == tool_status::s_nNotFound && bQuickUsed) {
                bQuickAllowed = false;
                result = attempt(pMatcher, pCoarse, bFast);
                bQuickAllowed = params.boolean(QStringLiteral("quickPass"), false);
            }
            return result;
        };
        // 20261120 ZJH ⑧ 有自动优化的快模板：先用它找；没找到再用原模板找一遍（超时、参数错这些两个模板一样，不再找）
        // 20261120 ZJH 「找几个」大于 1 时不用快模板：它只验证过找得回训练的那一个，别的件可能漏
        const bool bSeveral = params.number(QStringLiteral("count"), 1) > 1;
        if (ShapeMatcher* pFast = bSeveral ? nullptr : fastMatcher(params)) {
            ToolResult resultFast =
                coarseInfo.dZoom > 1 ? run(matcher(params), pFast, true) : run(pFast, nullptr, true);
            if (!resultFast.ok() && resultFast.nStatus != tool_status::s_nNotFound) {
                return resultFast;
            }
            // 20261121 ZJH 快模板找到了、分数却不到训练图上自己分数的九成：原模板在它报的位置周围（训练框长边以内）再找一遍，
            // 分数高出 0.05 就用原模板的。快模板只在训练图上验证过“找得回自己、快”，层数常常比原模板多：打光 3 的快模板
            // 7 层，后两张落到偏一个圆（74 像素）的地方 0.63 分报成找到，原模板（5 层）找到的是 0.997 分、位置对。
            // 只在周围找：整图再找一遍时 23 号槽（分数普遍偏低）最慢一张 120 → 210 ms
            if (resultFast.ok()) {
                const auto scoreOf = [](const ToolResult& result) {
                    for (const ItemValue& item : result.listItems) {
                        if (item.strKey == QStringLiteral("score") && item.bValid) {
                            return item.dValue;
                        }
                    }
                    return 0.0;
                };
                const double dFastScore = scoreOf(resultFast);
                if (dFastScore >= 0.9 * params.number(QStringLiteral("trainScore"), 1.0)) {
                    return resultFast;
                }
                ToolResult resultPlain;
                if (resultFast.pose) {
                    const RectParam boxNear = rectOf(params, QStringLiteral("box"));
                    HRegion hoNear;  // 20261121 ZJH 快模板报的定位点周围
                    hoNear.GenCircle(resultFast.pose->dY, resultFast.pose->dX, std::max(boxNear.dW, boxNear.dH));
                    const HImage hoSearchAll = hoSearch;  // 20261121 ZJH attempt 按引用用 hoSearch，找完改回来
                    hoSearch = hoSearchAll.ReduceDomain(hoNear.Intersection(hoSearchAll.GetDomain()));
                    resultPlain = run(matcher(params), nullptr, false);
                    hoSearch = hoSearchAll;
                }
                if (resultPlain.ok() && scoreOf(resultPlain) >= dFastScore + 0.05) {
                    qCInfo(lcCore) << "轮廓匹配：快模板分数偏低（" << dFastScore << "），用原模板的（"
                                   << scoreOf(resultPlain) << "）";
                    return resultPlain;
                }
                return resultFast;
            }
        }
        // 20261121 ZJH 快模板（开着快速一遍时）已经快速找过一遍没找着：原模板不再走快速一遍，直接完整找法，和快模板共用时限
        if (bSeveral || !fastMatcher(params)) {
            return run(matcher(params), nullptr, false);
        }
        bQuickAllowed = false;
        if (nToolBudgetMs > 0 && timerTool.elapsed() >= nToolBudgetMs) {
            return ToolResult::failure(tool_status::s_nNotFound, budgetReason(timerTool.elapsed(), nToolBudgetMs));
        }
        return run(matcher(params), nullptr, false);
    });
    if (pInstances) {
        *pInstances = resultSingle.ok() ? listInstances : QList<Instance>{};
    }
    return resultSingle;
}

}  // namespace gw
