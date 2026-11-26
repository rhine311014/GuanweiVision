// 20261126 ZJH 颜色工具实现
#include "ColorTool.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "HalconGuard.h"
#include "HalconSupport.h"
#include "RegionSupport.h"

namespace gw {

using namespace HalconCpp;

namespace {

constexpr int s_nMaxDrawn = 20;         // 20261126 ZJH 图上最多画几块的轮廓
constexpr double s_dGrayishSat = 30.0;  // 20261126 ZJH 记下的颜色饱和度低于它算灰白黑：没有色相，不比色相

// 20261126 ZJH 一个数字参数
// 参数: strKey - 键; strLabel - 名字; strTip - 悬停说明; strUnit - 单位; dDef / dMin / dMax - 缺省和范围
ParamDecl numberDecl(const QString& strKey, const QString& strLabel, const QString& strTip, const QString& strUnit,
                     double dDef, double dMin, double dMax) {
    ParamDecl decl;
    decl.strKey = strKey;
    decl.strLabel = strLabel;
    decl.strTip = strTip;
    decl.strUnit = strUnit;
    decl.eKind = ParamKind::Number;
    decl.def = JsonNode::number(dDef);
    decl.dMin = dMin;
    decl.dMax = dMax;
    return decl;
}

// 20261126 ZJH 彩色图（RGB 交错）转成 HALCON 三通道图；不是彩色图返回 false
bool toColorHImage(const Image& img, HImage& hoOut) {
    if (img.isNull() || img.format() != PixelFormat::Rgb8) {
        return false;
    }
    const int nWidth = img.width();
    const int nHeight = img.height();
    // 20261126 ZJH 每行后面可能有对齐用的填充字节：先拼成紧挨着的（宽 × 3 一行）再交给 HALCON
    std::vector<uchar> vecPacked(static_cast<size_t>(nWidth) * 3 * nHeight);
    for (int nRow = 0; nRow < nHeight; ++nRow) {
        std::memcpy(vecPacked.data() + static_cast<size_t>(nRow) * nWidth * 3, img.constScanLine(nRow),
                    static_cast<size_t>(nWidth) * 3);
    }
    hoOut.GenImageInterleaved(vecPacked.data(), "rgb", nWidth, nHeight, -1, "byte", nWidth, nHeight, 0, 0, -1, 0);
    return true;
}

// 20261126 ZJH 灰度在 [dLo, dHi] 里的区域；色相是一个圈，范围越过 0 / 255 时分成两段并起来
HRegion hueRange(const HImage& hoHue, double dLo, double dHi) {
    if (dHi - dLo >= 255) {
        return hoHue.Threshold(0.0, 255.0);  // 20261126 ZJH 容差大到整个圈
    }
    // 20261126 ZJH 评审改：色相一圈是 0 ~ 255（和调用方换算用的刻度一样），越界的那一头绕回去时按 255 绕、
    // 上下界都夹在 0 ~ 255 里（原来按 256 绕，范围刚好贴着 0 / 255 时下界比上界大，HALCON 报错）
    HRegion hoOut = hoHue.Threshold(std::max(0.0, dLo), std::min(255.0, dHi));
    if (dLo < 0) {
        hoOut = hoOut.Union2(hoHue.Threshold(std::clamp(dLo + 255, 0.0, 255.0), 255.0));
    }
    if (dHi > 255) {
        hoOut = hoOut.Union2(hoHue.Threshold(0.0, std::clamp(dHi - 255, 0.0, 255.0)));
    }
    return hoOut;
}

// 20261126 ZJH 区域像素数（空区域是 0）
double areaOf(const HRegion& hoRegion) {
    HTuple htRow, htCol;
    const HTuple htArea = hoRegion.AreaCenter(&htRow, &htCol);
    return htArea.Length() > 0 ? htArea[0].D() : 0.0;
}

}  // namespace

void rgbToHsv(double dR, double dG, double dB, double& dHueDeg, double& dSat, double& dVal) {
    const double dMax = std::max({dR, dG, dB});
    const double dMin = std::min({dR, dG, dB});
    const double dSpan = dMax - dMin;
    dVal = dMax;
    dSat = dMax > 0 ? dSpan / dMax * 255.0 : 0.0;
    // 20261126 ZJH 灰白黑没有色相，给 0
    if (dSpan < 1e-9) {
        dHueDeg = 0;
        return;
    }
    if (dMax == dR) {
        dHueDeg = 60.0 * (dG - dB) / dSpan;
    } else if (dMax == dG) {
        dHueDeg = 60.0 * (dB - dR) / dSpan + 120.0;
    } else {
        dHueDeg = 60.0 * (dR - dG) / dSpan + 240.0;
    }
    if (dHueDeg < 0) {
        dHueDeg += 360.0;
    }
}

// 20261126 ZJH 参数声明：区域、三个容差；记下的颜色（〔记下这个颜色〕写，界面不出格子）
QList<ParamDecl> ColorTool::params() const {
    QList<ParamDecl> listDecls = regionParamDecls();
    listDecls << numberDecl(
                     QStringLiteral("hTol"), QStringLiteral("色相差多少以内"),
                     QStringLiteral("和记下的颜色比，色相（红橙黄绿青蓝紫在色环上的位置）差这么多度以内算这个颜色；"
                                    "相近的颜色要分开（橙和黄）就调小。记下的是灰、白、黑时不比色相"),
                     QStringLiteral("°"), 15, 1, 180)
              << numberDecl(QStringLiteral("sTol"), QStringLiteral("鲜艳程度差多少以内"),
                            QStringLiteral("饱和度（0 灰 ~ 255 最鲜艳）差这么多以内算这个颜色；颜色深浅不匀就调大"),
                            QString(), 80, 0, 255)
              << numberDecl(
                     QStringLiteral("vTol"), QStringLiteral("亮度差多少以内"),
                     QStringLiteral("亮度（0 ~ 255）差这么多以内算这个颜色；打光不匀、有反光就调大，填 255 = 不管亮度"),
                     QString(), 100, 0, 255);
    // 20261126 ZJH 记下的颜色：R、G、B（没记时小于 0）
    for (const auto& [strKey, strLabel] : {std::pair{QStringLiteral("refR"), QStringLiteral("记下的颜色 R")},
                                           std::pair{QStringLiteral("refG"), QStringLiteral("记下的颜色 G")},
                                           std::pair{QStringLiteral("refB"), QStringLiteral("记下的颜色 B")}}) {
        ParamDecl decl =
            numberDecl(strKey, strLabel, QStringLiteral("〔记下这个颜色〕记的；没记是 −1"), QString(), -1, 0, 0);
        decl.eKind = ParamKind::Geometry;  // 20261126 ZJH 按钮写，右栏不出格子
        listDecls << decl;
    }
    return listDecls;
}

// 20261126 ZJH 输出项
QList<ItemDecl> ColorTool::items() const {
    return {{QStringLiteral("ratio"), QStringLiteral("颜色占比"), QStringLiteral("%")},
            {QStringLiteral("diff"), QStringLiteral("和记下的颜色差"), QString()},
            {QStringLiteral("area"), QStringLiteral("颜色面积"), QStringLiteral("px2")},
            {QStringLiteral("r"), QStringLiteral("平均 R"), QString()},
            {QStringLiteral("g"), QStringLiteral("平均 G"), QString()},
            {QStringLiteral("b"), QStringLiteral("平均 B"), QString()},
            {QStringLiteral("hue"), QStringLiteral("平均色相"), QStringLiteral("°")},
            {QStringLiteral("sat"), QStringLiteral("平均饱和度"), QString()},
            {QStringLiteral("val"), QStringLiteral("平均亮度"), QString()}};
}

// 20261126 ZJH 跟随：区域中心和方向
FrameKeys ColorTool::frameKeys() const {
    return regionFrameKeys();
}

// 20261126 ZJH 按钮
QList<ToolAction> ColorTool::actions() const {
    return {{QStringLiteral("learnColor"), QStringLiteral("记下这个颜色"),
             QStringLiteral("把钉住的这张图上区域里的平均颜色记进品种，之后出“颜色占比”和“和记下的颜色差”；"
                            "把区域拖到要认的那个颜色上、钉一张好件图再按；可撤销")}};
}

// 20261126 ZJH 记下这个颜色
ToolResult ColorTool::doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                               const QList<QList<ToolRun>>&) {
    // 20261126 ZJH 不认识的按钮
    if (strKey != QStringLiteral("learnColor")) {
        return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("没有“%1”这个按钮").arg(strKey));
    }
    // 20261126 ZJH 先在这张图上跑一次，跑成了才记
    const ToolResult measured = run(ctx, params);
    if (!measured.ok()) {
        return measured;
    }
    for (const ItemValue& item : measured.listItems) {
        if (item.strKey == QStringLiteral("r") || item.strKey == QStringLiteral("g") ||
            item.strKey == QStringLiteral("b")) {
            // 20261126 ZJH 键 r / g / b 对应 refR / refG / refB，留一位小数
            params.set(QStringLiteral("ref") + item.strKey.toUpper(),
                       JsonNode::number(std::round(item.dValue * 10) / 10));
        }
    }
    return run(ctx, params);  // 20261126 ZJH 按记下的再跑一次（颜色差是 0）
}

// 20261126 ZJH 运行
ToolResult ColorTool::run(const ToolContext& ctx, const ParamSet& params) {
    return guardedHalcon([&]() -> ToolResult {
        // 20261126 ZJH 没图
        if (ctx.images.isEmpty() || ctx.images.first().isNull()) {
            return ToolResult::failure(tool_status::s_nNoImage, QStringLiteral("没有图"));
        }
        const Image& img = ctx.images.first().image;
        HImage hoColor;
        // 20261126 ZJH 不是彩色图：这个工具没法量，说清怎么办
        if (!toColorHImage(img, hoColor)) {
            return ToolResult::failure(tool_status::s_nBadImage,
                                       QStringLiteral("这张图不是彩色的，量不了颜色：颜色工具要彩色相机的图；"
                                                      "前面有图像预处理的话（它出的是灰度图），把颜色工具挪到它前面"));
        }
        // 20261126 ZJH 选项值不认识
        if (const QString strBad = badChoice(params, this->params()); !strBad.isEmpty()) {
            return ToolResult::failure(tool_status::s_nCalcFailed, strBad);
        }
        ToolResult result;
        PlacedRegion region;
        HRegion hoRegion;
        // 20261126 ZJH 区域不对（出图、全涂掉、参数错）
        if (!placeHalconRegion(ctx, params, img.width(), img.height(), region, hoRegion, result)) {
            return result;
        }
        HImage hoGreen, hoBlue;
        const HImage hoRed = hoColor.Decompose3(&hoGreen, &hoBlue);
        double dDev = 0;
        const double dR = hoRed.Intensity(hoRegion, &dDev);    // 20261126 ZJH 区域里的平均 R
        const double dG = hoGreen.Intensity(hoRegion, &dDev);  // 20261126 ZJH 平均 G
        const double dB = hoBlue.Intensity(hoRegion, &dDev);   // 20261126 ZJH 平均 B
        double dHue = 0, dSat = 0, dVal = 0;
        rgbToHsv(dR, dG, dB, dHue, dSat, dVal);
        const double dRefR = params.number(QStringLiteral("refR"), -1);
        const double dRefG = params.number(QStringLiteral("refG"), -1);
        const double dRefB = params.number(QStringLiteral("refB"), -1);
        const bool bLearned = dRefR >= 0 && dRefG >= 0 && dRefB >= 0;  // 20261126 ZJH 记过颜色没有
        double dRatio = 0, dArea = 0, dDiff = 0;
        if (bLearned) {
            double dRefHue = 0, dRefSat = 0, dRefVal = 0;
            rgbToHsv(dRefR, dRefG, dRefB, dRefHue, dRefSat, dRefVal);
            // 20261126 ZJH 颜色差：平均颜色和记下的颜色在 R、G、B 三个数上的距离（0 = 一样，黑到白约 441）
            dDiff = std::sqrt((dR - dRefR) * (dR - dRefR) + (dG - dRefG) * (dG - dRefG) + (dB - dRefB) * (dB - dRefB));
            // 20261126 ZJH 逐像素认颜色：区域里转成色相、饱和度、亮度三张图（各 0 ~ 255，色相一圈是 0 ~ 255），
            // 三样都在容差以内的像素算这个颜色
            HImage hoSat, hoVal;
            const HImage hoHue = hoRed.ReduceDomain(hoRegion).TransFromRgb(
                hoGreen.ReduceDomain(hoRegion), hoBlue.ReduceDomain(hoRegion), &hoSat, &hoVal, "hsv");
            const double dSTol = params.number(QStringLiteral("sTol"), 80);
            const double dVTol = params.number(QStringLiteral("vTol"), 100);
            HRegion hoMatch =
                hoSat.Threshold(std::max(0.0, dRefSat - dSTol), std::min(255.0, dRefSat + dSTol))
                    .Intersection(hoVal.Threshold(std::max(0.0, dRefVal - dVTol), std::min(255.0, dRefVal + dVTol)));
            // 20261126 ZJH 记下的是灰白黑：色相没意义，不比
            if (dRefSat >= s_dGrayishSat) {
                const double dCenter = dRefHue / 360.0 * 255.0;  // 20261126 ZJH 色相换到 0 ~ 255
                const double dHalf =
                    params.number(QStringLiteral("hTol"), 15) / 360.0 * 255.0;  // 20261126 ZJH 容差同样换
                hoMatch = hoMatch.Intersection(hueRange(hoHue, dCenter - dHalf, dCenter + dHalf));
            }
            dArea = areaOf(hoMatch);
            const double dRegionArea = areaOf(hoRegion);
            dRatio = dRegionArea > 0 ? dArea / dRegionArea * 100.0 : 0.0;
            // 20261126 ZJH 图上：是这个颜色的那几块的轮廓（从大到小最多画 s_nMaxDrawn 块）
            if (dArea > 0) {
                const HRegion hoParts = hoMatch.Connection();
                const HTuple htAreas = [&] {
                    HTuple htR, htC;
                    return hoParts.AreaCenter(&htR, &htC);
                }();
                // 20261126 ZJH 按面积从大到小的序号
                std::vector<Hlong> vecOrder(static_cast<size_t>(htAreas.Length()));
                for (size_t i = 0; i < vecOrder.size(); ++i) {
                    vecOrder[i] = static_cast<Hlong>(i);
                }
                std::sort(vecOrder.begin(), vecOrder.end(),
                          [&](Hlong nA, Hlong nB) { return htAreas[nA].D() > htAreas[nB].D(); });
                for (size_t i = 0; i < vecOrder.size() && i < static_cast<size_t>(s_nMaxDrawn); ++i) {
                    const HXLDCont hoContour = hoParts.SelectObj(vecOrder[i] + 1).GenContourRegionXld("border");
                    HTuple htR, htC;
                    hoContour.GetContourXld(&htR, &htC);
                    Graphic outline;
                    outline.eKind = Graphic::Kind::Polyline;
                    for (Hlong k = 0; k < htR.Length(); ++k) {
                        outline.listPoints.append(QPointF(htC[k].D(), htR[k].D()));
                    }
                    if (!outline.listPoints.isEmpty()) {
                        outline.listPoints.append(outline.listPoints.first());  // 20261126 ZJH 首尾连上
                        result.listGraphics.append(outline);
                    }
                }
            }
        }
        // 20261126 ZJH 颜色占比、颜色差：记过颜色才有，缺省判；没记时列出来但没算出来、不判
        result.listItems.append(
            {QStringLiteral("ratio"), dRatio, bLearned, QStringLiteral("颜色占比"), QStringLiteral("%"), bLearned});
        result.listItems.append(
            {QStringLiteral("diff"), dDiff, bLearned, QStringLiteral("和记下的颜色差"), QString(), bLearned});
        result.listItems.append(
            {QStringLiteral("area"), dArea, bLearned, QStringLiteral("颜色面积"), QStringLiteral("px2"), false});
        // 20261126 ZJH 平均颜色：给人看的，缺省不判
        result.listItems.append({QStringLiteral("r"), dR, true, QStringLiteral("平均 R"), QString(), false});
        result.listItems.append({QStringLiteral("g"), dG, true, QStringLiteral("平均 G"), QString(), false});
        result.listItems.append({QStringLiteral("b"), dB, true, QStringLiteral("平均 B"), QString(), false});
        result.listItems.append(
            {QStringLiteral("hue"), dHue, true, QStringLiteral("平均色相"), QStringLiteral("°"), false});
        result.listItems.append({QStringLiteral("sat"), dSat, true, QStringLiteral("平均饱和度"), QString(), false});
        result.listItems.append({QStringLiteral("val"), dVal, true, QStringLiteral("平均亮度"), QString(), false});
        // 20261126 ZJH 区域中心写平均颜色；记过颜色的再写占比
        Graphic text;
        text.eKind = Graphic::Kind::Text;
        text.pt1 = region.ptCenter;
        text.strText = QStringLiteral("R %1 G %2 B %3").arg(dR, 0, 'f', 0).arg(dG, 0, 'f', 0).arg(dB, 0, 'f', 0);
        if (bLearned) {
            text.strText += QStringLiteral("　占 %1%").arg(dRatio, 0, 'f', 1);
        }
        result.listGraphics.append(text);
        return result;  // 20261126 ZJH 成功
    });
}

}  // namespace gw
