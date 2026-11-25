// 20261126 ZJH 区域检测工具实现：斑点、浓淡检测
#include "InspectTools.h"

#include <algorithm>
#include <cmath>

#include "HalconGuard.h"
#include "HalconSupport.h"
#include "RegionSupport.h"
#include "gw/core/Region.h"

namespace gw {

using namespace HalconCpp;

namespace {

constexpr int s_nMaxDrawn = 300;  // 20261126 ZJH 图上最多画几个斑点的轮廓（再多画不出来也看不清）

// 20261126 ZJH 一个数字参数
// 参数: strKey - 键; strLabel - 名字; strTip - 悬停说明; strUnit - 单位; dDef - 缺省; dMin、dMax - 范围;
//       bInteger - 整数; bAdvanced - 放「更多参数」; strShowWhen - 只在某参数是某值时显示
ParamDecl numberDecl(const QString& strKey, const QString& strLabel, const QString& strTip, const QString& strUnit,
                     double dDef, double dMin, double dMax, bool bInteger = false, bool bAdvanced = false,
                     const QString& strShowWhen = {}) {
    ParamDecl decl;
    decl.strKey = strKey;
    decl.strLabel = strLabel;
    decl.strTip = strTip;
    decl.strUnit = strUnit;
    decl.eKind = bInteger ? ParamKind::Integer : ParamKind::Number;
    decl.def = JsonNode::number(dDef);
    decl.dMin = dMin;
    decl.dMax = dMax;
    decl.bAdvanced = bAdvanced;
    decl.strShowWhen = strShowWhen;
    return decl;
}

// 20261126 ZJH 一个选项参数
ParamDecl choiceDecl(const QString& strKey, const QString& strLabel, const QString& strTip, const QString& strDef,
                     const QStringList& listOptions, const QStringList& listLabels) {
    ParamDecl decl;
    decl.strKey = strKey;
    decl.strLabel = strLabel;
    decl.strTip = strTip;
    decl.eKind = ParamKind::Choice;
    decl.def = JsonNode::string(strDef);
    decl.listOptions = listOptions;
    decl.listOptionLabels = listLabels;
    return decl;
}

// 20261126 ZJH 自动阈值：区域里按“两类分得最开”定一个灰度（HALCON max_separability）
// 参数: hoReduced - 只剩区域的图; bLight - 找亮的; nThresholdOut - 定出的灰度
// 返回: 分出来的区域（亮的：灰度 ≥ 阈值；暗的：≤ 阈值）
HRegion autoThreshold(const HImage& hoReduced, bool bLight, Hlong& nThresholdOut) {
    return hoReduced.BinaryThreshold("max_separability", bLight ? "light" : "dark", &nThresholdOut);
}

// 20261126 ZJH 区域里的灰度差（去掉最亮、最暗各 1% 的像素，免得几个噪点撑大）
double grayRange(const HImage& hoImage, const HRegion& hoRegion) {
    double dMin = 0, dMax = 0, dRange = 0;
    hoImage.MinMaxGray(hoRegion, 1.0, &dMin, &dMax, &dRange);
    return dRange;
}

}  // namespace

// ================================================================ 斑点

// 20261126 ZJH 参数声明：区域在前，然后怎么分、怎么筛
QList<ParamDecl> BlobTool::params() const {
    QList<ParamDecl> listDecls = regionParamDecls();
    listDecls << choiceDecl(QStringLiteral("polarity"), QStringLiteral("找亮的还是暗的"),
                            QStringLiteral("斑点比周围底色亮还是暗（缺料、黑点一般是暗的；反光、白点是亮的）"),
                            QStringLiteral("dark"), {QStringLiteral("dark"), QStringLiteral("light")},
                            {QStringLiteral("暗的"), QStringLiteral("亮的")})
              << choiceDecl(
                     QStringLiteral("method"), QStringLiteral("怎么分"),
                     QStringLiteral("自动：区域里自动定一个灰度把斑点和底色分开；固定灰度：灰度在下限 ~ 上限之间的"
                                    "算斑点；和周围比：比周围平均亮 / 暗够多的算斑点（打光不匀时用）"),
                     QStringLiteral("auto"), {QStringLiteral("auto"), QStringLiteral("fixed"), QStringLiteral("local")},
                     {QStringLiteral("自动"), QStringLiteral("固定灰度"), QStringLiteral("和周围比")})
              << numberDecl(QStringLiteral("grayLo"), QStringLiteral("灰度下限"),
                            QStringLiteral("灰度不低于它、不高于上限的像素算斑点"), QString(), 0, 0, 255, true, false,
                            QStringLiteral("method=fixed"))
              << numberDecl(QStringLiteral("grayHi"), QStringLiteral("灰度上限"),
                            QStringLiteral("灰度不低于下限、不高于它的像素算斑点"), QString(), 100, 0, 255, true, false,
                            QStringLiteral("method=fixed"))
              << numberDecl(QStringLiteral("localDiff"), QStringLiteral("比周围差多少"),
                            QStringLiteral("比周围平均灰度亮 / 暗这么多以上的像素算斑点"), QString(), 20, 1, 255, false,
                            false, QStringLiteral("method=local"))
              << numberDecl(QStringLiteral("localSize"), QStringLiteral("周围多大"),
                            QStringLiteral("“周围”取多大一圈（半径）；要比斑点大，比打光变化的范围小"),
                            QStringLiteral("px"), 15, 1, 500, true, false, QStringLiteral("method=local"))
              << numberDecl(QStringLiteral("autoContrast"), QStringLiteral("至少差多少才分"),
                            QStringLiteral("自动时用：区域里最亮和最暗差不到这么多，就当整片都是底色、没有斑点"
                                           "（不然干净的区域也会按噪声硬分出斑点来）"),
                            QString(), 20, 0, 255, false, true, QStringLiteral("method=auto"))
              << numberDecl(QStringLiteral("areaMin"), QStringLiteral("面积最小"), QStringLiteral("小于它的当噪点丢掉"),
                            QStringLiteral("px²"), 20, 0, 1e9)
              << numberDecl(QStringLiteral("areaMax"), QStringLiteral("面积最大"),
                            QStringLiteral("大于它的不算斑点；0 = 不限"), QStringLiteral("px²"), 0, 0, 1e9)
              << numberDecl(QStringLiteral("openRadius"), QStringLiteral("去毛刺"),
                            QStringLiteral("先用这么大的圆把斑点边上的细毛刺、细连线去掉（开运算）；0 = 不去"),
                            QStringLiteral("px"), 0, 0, 50, false, true)
              <<
        [] {
            ParamDecl decl;
            decl.strKey = QStringLiteral("fillHoles");
            decl.strLabel = QStringLiteral("补洞");
            decl.strTip = QStringLiteral("斑点中间的洞补上算进斑点面积");
            decl.eKind = ParamKind::Bool;
            decl.def = JsonNode::boolean(false);
            decl.bAdvanced = true;
            return decl;
        }()
              << numberDecl(QStringLiteral("widthMin"), QStringLiteral("宽最小"),
                            QStringLiteral("按宽筛：沿区域方向比它窄的不算；0 = 不筛"), QStringLiteral("px"), 0, 0, 1e6,
                            false, true)
              << numberDecl(QStringLiteral("widthMax"), QStringLiteral("宽最大"),
                            QStringLiteral("按宽筛：沿区域方向比它宽的不算；0 = 不筛"), QStringLiteral("px"), 0, 0, 1e6,
                            false, true)
              << numberDecl(QStringLiteral("heightMin"), QStringLiteral("高最小"),
                            QStringLiteral("按高筛：垂直区域方向比它矮的不算；0 = 不筛"), QStringLiteral("px"), 0, 0,
                            1e6, false, true)
              << numberDecl(QStringLiteral("heightMax"), QStringLiteral("高最大"),
                            QStringLiteral("按高筛：垂直区域方向比它高的不算；0 = 不筛"), QStringLiteral("px"), 0, 0,
                            1e6, false, true)
              << numberDecl(QStringLiteral("roundMin"), QStringLiteral("圆度最小"),
                            QStringLiteral("按圆度筛（1 = 正圆，越细长越小）：比它小的不算；0 = 不筛"), QString(), 0, 0,
                            1, false, true);
    return listDecls;
}

// 20261126 ZJH 输出项
QList<ItemDecl> BlobTool::items() const {
    return {{QStringLiteral("count"), QStringLiteral("斑点个数"), QString()},
            {QStringLiteral("maxArea"), QStringLiteral("最大斑点面积"), QStringLiteral("px2")},
            {QStringLiteral("totalArea"), QStringLiteral("总面积"), QStringLiteral("px2")},
            {QStringLiteral("maxWidth"), QStringLiteral("最大斑点宽"), QStringLiteral("px")},
            {QStringLiteral("maxHeight"), QStringLiteral("最大斑点高"), QStringLiteral("px")},
            {QStringLiteral("maxX"), QStringLiteral("最大斑点中心 X"), QStringLiteral("px.x")},
            {QStringLiteral("maxY"), QStringLiteral("最大斑点中心 Y"), QStringLiteral("px.y")},
            {QStringLiteral("maxRound"), QStringLiteral("最大斑点圆度"), QString()},
            {QStringLiteral("ratio"), QStringLiteral("斑点占比"), QStringLiteral("%")}};
}

// 20261126 ZJH 跟随：区域中心和方向
FrameKeys BlobTool::frameKeys() const {
    return regionFrameKeys();
}

// 20261126 ZJH 按钮
QList<ToolAction> BlobTool::actions() const {
    return {{QStringLiteral("fixGray"), QStringLiteral("按这张定灰度"),
             QStringLiteral("在钉住的图上按“自动”算出分斑点的灰度，填进固定灰度（找暗的：0 ~ 它；找亮的：它 ~ 255），"
                            "「怎么分」改成固定灰度；可撤销")}};
}

// 20261126 ZJH 按这张定灰度
ToolResult BlobTool::doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                              const QList<QList<ToolRun>>&) {
    // 20261126 ZJH 不认识的按钮
    if (strKey != QStringLiteral("fixGray")) {
        return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("没有“%1”这个按钮").arg(strKey));
    }
    return guardedHalcon([&]() -> ToolResult {
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult result;
        // 20261126 ZJH 没图
        if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
            return result;
        }
        PlacedRegion region;
        HRegion hoRegion;
        // 20261126 ZJH 区域不对（出图、全涂掉、参数错）
        if (!placeHalconRegion(ctx, params, nWidth, nHeight, region, hoRegion, result)) {
            return result;
        }
        const bool bLight = params.text(QStringLiteral("polarity"), QStringLiteral("dark")) == QStringLiteral("light");
        // 20261126 ZJH 和“自动”同一道：区域里差不多一样亮，定不出（评审改：原来在干净图上硬切一刀）
        const double dContrast = params.number(QStringLiteral("autoContrast"), 20);
        if (grayRange(hoImage, hoRegion) < dContrast) {
            return ToolResult::failure(
                tool_status::s_nCalcFailed,
                QStringLiteral("区域里最亮和最暗差不到 %1，定不出灰度：钉一张有斑点的图再按").arg(dContrast));
        }
        Hlong nThreshold = 0;
        autoThreshold(hoImage.ReduceDomain(hoRegion), bLight, nThreshold);
        params.set(QStringLiteral("method"), JsonNode::string(QStringLiteral("fixed")));
        params.set(QStringLiteral("grayLo"), JsonNode::number(bLight ? static_cast<double>(nThreshold) : 0.0));
        params.set(QStringLiteral("grayHi"), JsonNode::number(bLight ? 255.0 : static_cast<double>(nThreshold)));
        return run(ctx, params);  // 20261126 ZJH 按新灰度跑一次给人看
    });
}

// 20261126 ZJH 运行
ToolResult BlobTool::run(const ToolContext& ctx, const ParamSet& params) {
    return guardedHalcon([&]() -> ToolResult {
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult result;
        // 20261126 ZJH 没图
        if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
            return result;
        }
        // 20261126 ZJH 选项值不认识：明确说是哪一项
        if (const QString strBad = badChoice(params, this->params()); !strBad.isEmpty()) {
            return ToolResult::failure(tool_status::s_nCalcFailed, strBad);
        }
        PlacedRegion region;
        HRegion hoRegion;
        // 20261126 ZJH 区域不对（出图、全涂掉、参数错）
        if (!placeHalconRegion(ctx, params, nWidth, nHeight, region, hoRegion, result)) {
            return result;
        }
        const bool bLight = params.text(QStringLiteral("polarity")) == QStringLiteral("light");
        const QString strMethod = params.text(QStringLiteral("method"));
        const HImage hoReduced = hoImage.ReduceDomain(hoRegion);  // 20261126 ZJH 只看区域里
        HRegion hoFound;                                          // 20261126 ZJH 分出来的斑点像素（还没拆成一个个）
        // 20261126 ZJH 按怎么分取像素
        if (strMethod == QStringLiteral("fixed")) {
            const double dLo = params.number(QStringLiteral("grayLo"), 0);
            const double dHi = params.number(QStringLiteral("grayHi"), 100);
            // 20261126 ZJH 下限比上限大：一个像素都选不上，明确说
            if (dLo > dHi) {
                return ToolResult::failure(tool_status::s_nCalcFailed,
                                           QStringLiteral("灰度下限 %1 比上限 %2 还大").arg(dLo).arg(dHi));
            }
            hoFound = hoReduced.Threshold(dLo, dHi);
        } else if (strMethod == QStringLiteral("local")) {
            // 20261126 ZJH 周围平均：整张图上取均值（区域边上的像素也有完整的一圈周围）
            const Hlong nMask = 2 * static_cast<Hlong>(params.number(QStringLiteral("localSize"), 15)) + 1;
            const HImage hoMean = hoImage.MeanImage(nMask, nMask);
            hoFound = hoReduced.DynThreshold(hoMean, params.number(QStringLiteral("localDiff"), 20),
                                             bLight ? "light" : "dark");
        } else if (grayRange(hoImage, hoRegion) < params.number(QStringLiteral("autoContrast"), 20)) {
            hoFound.GenEmptyRegion();  // 20261126 ZJH 自动：区域里差不多一样亮，整片是底色
        } else {
            Hlong nThreshold = 0;
            hoFound = autoThreshold(hoReduced, bLight, nThreshold);
        }
        // 20261126 ZJH 整拍到点了
        if (ctx.deadline.expired()) {
            return ToolResult::failure(tool_status::s_nTimeout, QStringLiteral("整拍超时"));
        }
        // 20261126 ZJH 去毛刺、拆成一个个、补洞
        if (const double dOpen = params.number(QStringLiteral("openRadius"), 0); dOpen > 0) {
            hoFound = hoFound.OpeningCircle(dOpen);
        }
        HRegion hoBlobs = hoFound.Connection();
        // 20261126 ZJH 补洞后再和区域求交：补进来的区域外、掩模里的像素不算（评审改）
        if (params.boolean(QStringLiteral("fillHoles"))) {
            hoBlobs = hoBlobs.FillUp().Intersection(hoRegion);
        }
        // 20261126 ZJH 按面积筛（最大 0 = 不限）
        const double dAreaMax = params.number(QStringLiteral("areaMax"), 0);
        hoBlobs = hoBlobs.SelectShape("area", "and", std::max(0.0, params.number(QStringLiteral("areaMin"), 20)),
                                      dAreaMax > 0 ? dAreaMax : 1e12);
        // 20261126 ZJH 按圆度筛
        if (const double dRound = params.number(QStringLiteral("roundMin"), 0); dRound > 0) {
            hoBlobs = hoBlobs.SelectShape("circularity", "and", dRound, 1.0);
        }
        // 20261126 ZJH 每个斑点沿区域方向的宽、垂直方向的高（像素点投到区域两个方向上，最远减最近再加一个像素）
        const auto sizeOf = [&](const HRegion& hoOne, double& dW, double& dH) {
            // 20261126 ZJH 投影的最远、最近一定落在某一行游程的两头：只取游程端点（评审改：原来取全部像素，大斑点慢）
            HTuple htRuns, htBegin, htEnd;
            hoOne.GetRegionRuns(&htRuns, &htBegin, &htEnd);
            double dUMin = 1e18, dUMax = -1e18, dVMin = 1e18, dVMax = -1e18;
            for (Hlong i = 0; i < htRuns.Length(); ++i) {
                for (const double dCol : {htBegin[i].D(), htEnd[i].D()}) {
                    const QPointF ptLocal = region.toLocal(QPointF(dCol, htRuns[i].D()));
                    dUMin = std::min(dUMin, ptLocal.x());
                    dUMax = std::max(dUMax, ptLocal.x());
                    dVMin = std::min(dVMin, ptLocal.y());
                    dVMax = std::max(dVMax, ptLocal.y());
                }
            }
            const Hlong nRuns = htRuns.Length();
            dW = nRuns > 0 ? dUMax - dUMin + 1 : 0;
            dH = nRuns > 0 ? dVMax - dVMin + 1 : 0;
        };
        // 20261126 ZJH 按宽、高筛（0 = 不筛）
        const double dWMin = params.number(QStringLiteral("widthMin"), 0);
        const double dWMax = params.number(QStringLiteral("widthMax"), 0);
        const double dHMin = params.number(QStringLiteral("heightMin"), 0);
        const double dHMax = params.number(QStringLiteral("heightMax"), 0);
        const Hlong nBefore = hoBlobs.CountObj();
        QList<double> listW, listH;  // 20261126 ZJH 留下的每个斑点的宽、高
        if (nBefore > 0) {
            HTuple htKeep;  // 20261126 ZJH 留下的序号（从 1 起）
            for (Hlong i = 1; i <= nBefore; ++i) {
                // 20261126 ZJH 斑点多时这一圈也看截止时间
                if (ctx.deadline.expired()) {
                    return ToolResult::failure(tool_status::s_nTimeout, QStringLiteral("整拍超时（斑点太多）"));
                }
                double dW = 0, dH = 0;
                sizeOf(hoBlobs.SelectObj(i), dW, dH);
                if ((dWMin > 0 && dW < dWMin) || (dWMax > 0 && dW > dWMax) || (dHMin > 0 && dH < dHMin) ||
                    (dHMax > 0 && dH > dHMax)) {
                    continue;
                }
                htKeep.Append(i);
                listW.append(dW);
                listH.append(dH);
            }
            if (htKeep.Length() < nBefore) {
                if (htKeep.Length() > 0) {
                    hoBlobs = hoBlobs.SelectObj(htKeep);
                } else {
                    hoBlobs.GenEmptyObj();
                }
            }
        }
        const Hlong nCount = listW.size();  // 20261126 ZJH 留下的斑点个数
        HTuple htRows, htCols;
        const HTuple htAreas = nCount > 0 ? hoBlobs.AreaCenter(&htRows, &htCols) : HTuple();
        double dTotal = 0;  // 20261126 ZJH 总面积
        Hlong nBest = -1;   // 20261126 ZJH 最大斑点的序号（从 0 起）
        for (Hlong i = 0; i < nCount; ++i) {
            dTotal += htAreas[i].D();
            if (nBest < 0 || htAreas[i].D() > htAreas[nBest].D()) {
                nBest = i;
            }
        }
        HTuple htRowR, htColR;
        const double dRegionArea = hoRegion.AreaCenter(&htRowR, &htColR)[0].D();  // 20261126 ZJH 区域面积（减了掩模）
        result.listItems.append(
            {QStringLiteral("count"), static_cast<double>(nCount), true, QStringLiteral("斑点个数"), QString()});
        // 20261126 ZJH 最大斑点的几项：没有斑点时算不出（判定里启用了就判不合格，说“没算出来”）
        const bool bAny = nBest >= 0;
        const HTuple htRound = bAny ? hoBlobs.SelectObj(nBest + 1).Circularity() : HTuple();
        result.listItems.append({QStringLiteral("maxArea"), bAny ? htAreas[nBest].D() : 0.0, bAny,
                                 QStringLiteral("最大斑点面积"), QStringLiteral("px2")});
        result.listItems.append(
            {QStringLiteral("totalArea"), dTotal, true, QStringLiteral("总面积"), QStringLiteral("px2"), false});
        result.listItems.append({QStringLiteral("maxWidth"), bAny ? listW[nBest] : 0.0, bAny,
                                 QStringLiteral("最大斑点宽"), QStringLiteral("px"), false});
        result.listItems.append({QStringLiteral("maxHeight"), bAny ? listH[nBest] : 0.0, bAny,
                                 QStringLiteral("最大斑点高"), QStringLiteral("px"), false});
        result.listItems.append({QStringLiteral("maxX"), bAny ? htCols[nBest].D() : 0.0, bAny,
                                 QStringLiteral("最大斑点中心 X"), QStringLiteral("px.x"), false});
        result.listItems.append({QStringLiteral("maxY"), bAny ? htRows[nBest].D() : 0.0, bAny,
                                 QStringLiteral("最大斑点中心 Y"), QStringLiteral("px.y"), false});
        result.listItems.append({QStringLiteral("maxRound"), bAny ? htRound[0].D() : 0.0, bAny,
                                 QStringLiteral("最大斑点圆度"), QString(), false});
        result.listItems.append({QStringLiteral("ratio"), dRegionArea > 0 ? dTotal / dRegionArea * 100 : 0.0, true,
                                 QStringLiteral("斑点占比"), QStringLiteral("%"), false});
        // 20261126 ZJH 图上：每个斑点的轮廓（最多画 s_nMaxDrawn 个），最大斑点中心一个十字
        for (Hlong i = 0; i < std::min<Hlong>(nCount, s_nMaxDrawn); ++i) {
            const HXLDCont hoContour = hoBlobs.SelectObj(i + 1).GenContourRegionXld("border");
            HTuple htR, htC;
            hoContour.GetContourXld(&htR, &htC);
            Graphic outline;
            outline.eKind = Graphic::Kind::Polyline;
            for (Hlong k = 0; k < htR.Length(); ++k) {
                outline.listPoints.append(QPointF(htC[k].D(), htR[k].D()));
            }
            if (!outline.listPoints.isEmpty()) {
                outline.listPoints.append(outline.listPoints.first());  // 20261126 ZJH 首尾连上
            }
            result.listGraphics.append(outline);
        }
        if (bAny) {
            Graphic cross;
            cross.eKind = Graphic::Kind::Cross;
            cross.pt1 = QPointF(htCols[nBest].D(), htRows[nBest].D());
            cross.dRadius = 6;
            result.listGraphics.append(cross);
            result.geo.optPoint = cross.pt1;  // 20261126 ZJH 几何结果：最大斑点中心
        }
        return result;  // 20261126 ZJH 成功（没有斑点也算成功，个数 0）
    });
}

// ================================================================ 浓淡检测

// 20261126 ZJH 参数声明：区域、亮暗门槛；记下的好件（〔记下好件〕写，界面不出格子）
QList<ParamDecl> ShadingTool::params() const {
    QList<ParamDecl> listDecls = regionParamDecls();
    listDecls << numberDecl(QStringLiteral("brightLevel"), QStringLiteral("亮像素算多亮"),
                            QStringLiteral("灰度不低于它的像素算亮像素（亮像素占比用）"), QString(), 128, 0, 255, true)
              << numberDecl(QStringLiteral("darkLevel"), QStringLiteral("暗像素算多暗"),
                            QStringLiteral("灰度不高于它的像素算暗像素（暗像素占比用）"), QString(), 64, 0, 255, true);
    // 20261126 ZJH 记下的好件：平均灰度、标准差（没记时小于 0）
    for (const auto& [strKey, strLabel] : {std::pair{QStringLiteral("goodMean"), QStringLiteral("好件平均灰度")},
                                           std::pair{QStringLiteral("goodStd"), QStringLiteral("好件灰度标准差")}}) {
        ParamDecl decl =
            numberDecl(strKey, strLabel, QStringLiteral("〔记下好件〕记的；没记是 −1"), QString(), -1, 0, 0);
        decl.eKind = ParamKind::Geometry;  // 20261126 ZJH 按钮写，右栏不出格子
        listDecls << decl;
    }
    return listDecls;
}

// 20261126 ZJH 输出项
QList<ItemDecl> ShadingTool::items() const {
    return {{QStringLiteral("mean"), QStringLiteral("平均灰度"), QString()},
            {QStringLiteral("diffGood"), QStringLiteral("和好件的平均灰度差"), QString()},
            {QStringLiteral("std"), QStringLiteral("灰度标准差"), QString()},
            {QStringLiteral("min"), QStringLiteral("最低灰度"), QString()},
            {QStringLiteral("max"), QStringLiteral("最高灰度"), QString()},
            {QStringLiteral("brightRatio"), QStringLiteral("亮像素占比"), QStringLiteral("%")},
            {QStringLiteral("darkRatio"), QStringLiteral("暗像素占比"), QStringLiteral("%")}};
}

// 20261126 ZJH 跟随：区域中心和方向
FrameKeys ShadingTool::frameKeys() const {
    return regionFrameKeys();
}

// 20261126 ZJH 按钮
QList<ToolAction> ShadingTool::actions() const {
    return {{QStringLiteral("learnGood"), QStringLiteral("记下好件"),
             QStringLiteral("把钉住的这张图上区域里的平均灰度、标准差记进品种，之后出“和好件的平均灰度差”；"
                            "钉一张好件图再按；可撤销")}};
}

// 20261126 ZJH 记下好件
ToolResult ShadingTool::doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                                 const QList<QList<ToolRun>>&) {
    // 20261126 ZJH 不认识的按钮
    if (strKey != QStringLiteral("learnGood")) {
        return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("没有“%1”这个按钮").arg(strKey));
    }
    // 20261126 ZJH 先在这张图上跑一次，跑成了才记
    const ToolResult measured = run(ctx, params);
    if (!measured.ok()) {
        return measured;
    }
    double dMean = 0, dStd = 0;
    for (const ItemValue& item : measured.listItems) {
        dMean = item.strKey == QStringLiteral("mean") ? item.dValue : dMean;
        dStd = item.strKey == QStringLiteral("std") ? item.dValue : dStd;
    }
    params.set(QStringLiteral("goodMean"), JsonNode::number(std::round(dMean * 1000) / 1000));
    params.set(QStringLiteral("goodStd"), JsonNode::number(std::round(dStd * 1000) / 1000));
    return run(ctx, params);  // 20261126 ZJH 按记下的再跑一次（差是 0）
}

// 20261126 ZJH 运行
ToolResult ShadingTool::run(const ToolContext& ctx, const ParamSet& params) {
    return guardedHalcon([&]() -> ToolResult {
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult result;
        // 20261126 ZJH 没图
        if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
            return result;
        }
        // 20261126 ZJH 选项值不认识
        if (const QString strBad = badChoice(params, this->params()); !strBad.isEmpty()) {
            return ToolResult::failure(tool_status::s_nCalcFailed, strBad);
        }
        PlacedRegion region;
        HRegion hoRegion;
        // 20261126 ZJH 区域不对（出图、全涂掉、参数错）
        if (!placeHalconRegion(ctx, params, nWidth, nHeight, region, hoRegion, result)) {
            return result;
        }
        double dDev = 0;
        const double dMean = hoImage.Intensity(hoRegion, &dDev);  // 20261126 ZJH 平均灰度、标准差
        double dMin = 0, dMax = 0, dRange = 0;
        hoImage.MinMaxGray(hoRegion, 0.0, &dMin, &dMax, &dRange);  // 20261126 ZJH 最低、最高灰度（不去掉一头）
        HTuple htRow, htCol;
        const double dArea = hoRegion.AreaCenter(&htRow, &htCol)[0].D();  // 20261126 ZJH 区域像素数（减了掩模）
        const HImage hoReduced = hoImage.ReduceDomain(hoRegion);
        // 20261126 ZJH 灰度在 dLo ~ dHi 之间的像素有多少
        const auto countIn = [&](double dLo, double dHi) {
            HTuple htR, htC;
            const HTuple htArea = hoReduced.Threshold(dLo, dHi).AreaCenter(&htR, &htC);
            return htArea.Length() > 0 ? htArea[0].D() : 0.0;
        };
        const double dBright = countIn(params.number(QStringLiteral("brightLevel"), 128), 255);
        const double dDark = countIn(0, params.number(QStringLiteral("darkLevel"), 64));
        result.listItems.append({QStringLiteral("mean"), dMean, true, QStringLiteral("平均灰度"), QString()});
        // 20261126 ZJH 记过好件才出“和好件差”（带正负：比好件亮是正）
        const double dGood = params.number(QStringLiteral("goodMean"), -1);
        if (dGood >= 0) {
            result.listItems.append(
                {QStringLiteral("diffGood"), dMean - dGood, true, QStringLiteral("和好件的平均灰度差"), QString()});
        }
        result.listItems.append({QStringLiteral("std"), dDev, true, QStringLiteral("灰度标准差"), QString(), false});
        result.listItems.append({QStringLiteral("min"), dMin, true, QStringLiteral("最低灰度"), QString(), false});
        result.listItems.append({QStringLiteral("max"), dMax, true, QStringLiteral("最高灰度"), QString(), false});
        result.listItems.append({QStringLiteral("brightRatio"), dArea > 0 ? dBright / dArea * 100 : 0.0, true,
                                 QStringLiteral("亮像素占比"), QStringLiteral("%"), false});
        result.listItems.append({QStringLiteral("darkRatio"), dArea > 0 ? dDark / dArea * 100 : 0.0, true,
                                 QStringLiteral("暗像素占比"), QStringLiteral("%"), false});
        // 20261126 ZJH 图上不画区域框，只在区域中心写量出来的平均灰度
        Graphic text;
        text.eKind = Graphic::Kind::Text;
        text.pt1 = region.ptCenter;
        text.strText = dGood >= 0 ? QStringLiteral("灰度 %1（好件 %2）").arg(dMean, 0, 'f', 1).arg(dGood, 0, 'f', 1)
                                  : QStringLiteral("灰度 %1").arg(dMean, 0, 'f', 1);
        result.listGraphics.append(text);
        return result;  // 20261126 ZJH 成功
    });
}

}  // namespace gw
