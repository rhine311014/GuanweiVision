// 20261126 ZJH 模板比对、字符核对实现
#include "CompareTools.h"

#include <QDataStream>
#include <QIODevice>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

#include "HalconGuard.h"
#include "HalconSupport.h"
#include "RegionSupport.h"

namespace gw {

using namespace HalconCpp;

namespace {

constexpr int s_nMaxDrawn = 20;                          // 20261126 ZJH 图上最多画几块缺陷的轮廓
constexpr quint32 s_nTemplateMagic = 0x31545747;         // 20261126 ZJH 模板文件开头的标记（“GWT1”）
constexpr int s_nMaxTemplateSide = 8192;                 // 20261126 ZJH 模板一边最多这么多像素（读文件时防乱数据）
const QString s_strTemplateExt = QStringLiteral("tpl");  // 20261126 ZJH 模板文件的扩展名

// 20261126 ZJH 一个数字参数
ParamDecl numberDecl(const QString& strKey, const QString& strLabel, const QString& strTip, const QString& strUnit,
                     double dDef, double dMin, double dMax, bool bInteger = false) {
    ParamDecl decl;
    decl.strKey = strKey;
    decl.strLabel = strLabel;
    decl.strTip = strTip;
    decl.strUnit = strUnit;
    decl.eKind = bInteger ? ParamKind::Integer : ParamKind::Number;
    decl.def = JsonNode::number(dDef);
    decl.dMin = dMin;
    decl.dMax = dMax;
    return decl;
}

// 20261126 ZJH 区域参数，形状只留矩形（要摆正裁出来和好件逐像素比，圆、圆环不好对）
QList<ParamDecl> rectRegionDecls(double dW, double dH) {
    QList<ParamDecl> listDecls = regionParamDecls(dW, dH, 80);
    for (ParamDecl& decl : listDecls) {
        if (decl.strKey == QStringLiteral("region")) {
            decl.listOptions = {QStringLiteral("rect")};
            decl.listOptionLabels = {QStringLiteral("矩形")};
            decl.strTip = QStringLiteral(
                "在图上看哪一块（只有矩形，上边外面的圆点能转方向）；里面不要比的地方（每件都不一样的日期、批号）"
                "到「掩模」页用画笔涂掉");
        }
    }
    return listDecls;
}

// 20261126 ZJH 摆正裁出来的一块：图、宽高、要比的范围（整块减掉掩模）
struct Patch {
    HImage hoImage;  // 20261126 ZJH 单通道 byte，nWidth × nHeight
    int nWidth = 0;
    int nHeight = 0;
    HRegion hoValid;      // 20261126 ZJH 要比的范围（这一块自己的坐标）
    PlacedRegion region;  // 20261126 ZJH 区域在原图上的位置（把结果画回原图用）

    // 20261126 ZJH 这一块里的点（列、行）-> 原图上的点
    QPointF toImage(double dCol, double dRow) const {
        return region.toImage(QPointF(dCol - (nWidth - 1) / 2.0, dRow - (nHeight - 1) / 2.0));
    }
};

// 20261126 ZJH 按区域从这一件的图上摆正裁一块。失败时 failure 填好返回 false
bool cutPatch(const ToolContext& ctx, const ParamSet& params, Patch& patch, ToolResult& failure) {
    HImage hoImage;
    int nWidth = 0, nHeight = 0;
    // 20261126 ZJH 没图
    if (!firstImage(ctx, hoImage, nWidth, nHeight, failure)) {
        return false;
    }
    HRegion hoRegion;
    // 20261126 ZJH 区域不对（出图、全涂掉、参数错）
    if (!placeHalconRegion(ctx, params, nWidth, nHeight, patch.region, hoRegion, failure)) {
        return false;
    }
    // 20261126 ZJH 品种文件里写成了圆、圆环：明确说
    if (patch.region.eKind != RegionKind::Rect) {
        failure = ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("这个工具的区域只能是矩形"));
        return false;
    }
    patch.nWidth = static_cast<int>(std::lround(patch.region.dW));
    patch.nHeight = static_cast<int>(std::lround(patch.region.dH));
    if (patch.nWidth < 8 || patch.nHeight < 8 || patch.nWidth > s_nMaxTemplateSide ||
        patch.nHeight > s_nMaxTemplateSide) {
        failure = ToolResult::failure(tool_status::s_nCalcFailed,
                                      QStringLiteral("区域 %1 × %2 太小或太大（每边 8 ~ %3 像素）")
                                          .arg(patch.nWidth)
                                          .arg(patch.nHeight)
                                          .arg(s_nMaxTemplateSide));
        return false;
    }
    // 20261126 ZJH 刚体变换：区域中心 → 这一块的中心，区域的方向 → 水平（HALCON 的角度也是逆时针为正）
    HHomMat2D homToPatch;
    homToPatch.VectorAngleToRigid(patch.region.ptCenter.y(), patch.region.ptCenter.x(),
                                  patch.region.dAngleDeg * std::numbers::pi / 180.0, (patch.nHeight - 1) / 2.0,
                                  (patch.nWidth - 1) / 2.0, 0.0);
    // 20261126 ZJH 评审改：HALCON 变换图像时按“像素角点”的坐标算，实际做的是 平移(−0.5)·矩阵·平移(+0.5)，
    // 转 90°、180° 时裁出来的块会比掩模、画回原图的轮廓错开一个像素。这里先反着补上，像素中心才正好按矩阵走
    homToPatch = homToPatch.HomMat2dTranslateLocal(-0.5, -0.5).HomMat2dTranslate(0.5, 0.5);
    patch.hoImage = hoImage.AffineTransImageSize(homToPatch, "bilinear", patch.nWidth, patch.nHeight);
    // 20261126 ZJH 要比的范围：整块，减掉掩模（掩模点从原图换到这一块里；按顺序涂的并进来、擦的减出去）
    HRegion hoAll;
    hoAll.GenRectangle1(0.0, 0.0, patch.nHeight - 1.0, patch.nWidth - 1.0);
    HRegion hoMask;
    hoMask.GenEmptyRegion();
    for (const RegionMaskDot& dot : patch.region.listMask) {
        const QPointF ptLocal = patch.region.toLocal(dot.pt);
        HRegion hoDot;
        hoDot.GenCircle(ptLocal.y() + (patch.nHeight - 1) / 2.0, ptLocal.x() + (patch.nWidth - 1) / 2.0, dot.dR);
        hoMask = dot.bErase ? hoMask.Difference(hoDot) : hoMask.Union2(hoDot);
    }
    patch.hoValid = hoAll.Difference(hoMask);
    return true;
}

// 20261126 ZJH 区域像素数（空区域是 0）
double areaOf(const HRegion& hoRegion) {
    HTuple htRow, htCol;
    const HTuple htArea = hoRegion.AreaCenter(&htRow, &htCol);
    return htArea.Length() > 0 ? htArea[0].D() : 0.0;
}

// 20261126 ZJH 单通道 byte 图的像素首地址（一行紧挨一行）
const uchar* pixelsOf(const HImage& hoImage) {
    HString hsType;
    Hlong nW = 0, nH = 0;
    return static_cast<const uchar*>(hoImage.GetImagePointer1(&hsType, &nW, &nH));
}

// 20261126 ZJH 把这一块记成好件（写进模板文件）
void storeTemplate(const Patch& patch, ParamSet& params) {
    params.setModel(s_strTemplateExt, packTemplate(patch.nWidth, patch.nHeight, pixelsOf(patch.hoImage)));
}

// 20261126 ZJH 取记下的好件，尺寸要和现在的区域一样。失败时 failure 填好返回 false
// 参数: strLearn - 按钮的名字（提示里用）
bool loadTemplate(const ParamSet& params, const Patch& patch, const QString& strLearn, HImage& hoTemplate,
                  QByteArray& baPixels, ToolResult& failure) {
    const QByteArray baPacked = params.models().value(s_strTemplateExt);
    // 20261126 ZJH 还没记
    if (baPacked.isEmpty()) {
        failure = ToolResult::failure(
            tool_status::s_nNotTrained,
            QStringLiteral("还没记下好件：钉一张好件图、把区域拖到要比的地方，点〔%1〕").arg(strLearn));
        return false;
    }
    int nWidth = 0, nHeight = 0;
    if (!unpackTemplate(baPacked, nWidth, nHeight, baPixels)) {
        failure = ToolResult::failure(tool_status::s_nCalcFailed,
                                      QStringLiteral("记下的好件读不出来（文件坏了），重新点〔%1〕").arg(strLearn));
        return false;
    }
    // 20261126 ZJH 区域改过大小：好件那一块对不上了
    if (nWidth != patch.nWidth || nHeight != patch.nHeight) {
        failure = ToolResult::failure(tool_status::s_nCalcFailed,
                                      QStringLiteral("区域的大小改过了（现在 %1 × %2，记好件时 %3 × %4），重新点〔%5〕")
                                          .arg(patch.nWidth)
                                          .arg(patch.nHeight)
                                          .arg(nWidth)
                                          .arg(nHeight)
                                          .arg(strLearn));
        return false;
    }
    hoTemplate.GenImage1("byte", nWidth, nHeight, const_cast<char*>(baPixels.constData()));
    return true;
}

// 20261126 ZJH 〔记下好件〕两个工具共用：裁一块存起来，再照常跑一次
// 参数: dMinDeviation - 这一块要比的范围里灰度标准差至少这么大才让记（字符核对：一片平的没有字，记了相似度永远是 0）；
//       0 = 不查
template <typename Tool>
ToolResult learnGood(Tool& tool, const QString& strKey, const ToolContext& ctx, ParamSet& params,
                     double dMinDeviation) {
    // 20261126 ZJH 不认识的按钮
    if (strKey != QStringLiteral("learnGood")) {
        return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("没有“%1”这个按钮").arg(strKey));
    }
    return guardedHalcon([&]() -> ToolResult {
        Patch patch;
        ToolResult failure;
        if (!cutPatch(ctx, params, patch, failure)) {
            return failure;
        }
        // 20261126 ZJH 评审改：区域里一片平的（没有字）：不让记
        if (dMinDeviation > 0) {
            double dDeviation = 0;
            patch.hoImage.Intensity(patch.hoValid, &dDeviation);
            if (dDeviation < dMinDeviation) {
                return ToolResult::failure(
                    tool_status::s_nCalcFailed,
                    QStringLiteral("区域里没有字（差不多一片平的），没法当好件；把区域拖到印字上，掩模别把字都涂掉"));
            }
        }
        storeTemplate(patch, params);
        return tool.run(ctx, params);  // 20261126 ZJH 和自己比一次（没有缺陷、相似度 100）
    });
}

// 20261126 ZJH 把现在这一块的整体亮度对到好件上（打光有点漂时不至于整块都算不一样）；太暗（平均不到 1）不动
HImage matchBrightness(const HImage& hoNow, const HImage& hoTemplate, const HRegion& hoValid) {
    double dDev = 0;
    const double dNow = hoNow.Intensity(hoValid, &dDev);
    const double dGood = hoTemplate.Intensity(hoValid, &dDev);
    return dNow < 1.0 ? hoNow : hoNow.ScaleImage(dGood / dNow, 0.0);
}

}  // namespace

QByteArray packTemplate(int nWidth, int nHeight, const uchar* pPixels) {
    QByteArray baRaw;
    QDataStream stream(&baRaw, QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream << s_nTemplateMagic << static_cast<qint32>(nWidth) << static_cast<qint32>(nHeight);
    baRaw.append(reinterpret_cast<const char*>(pPixels), static_cast<qsizetype>(nWidth) * nHeight);
    return qCompress(baRaw, 1);
}

bool unpackTemplate(const QByteArray& baPacked, int& nWidth, int& nHeight, QByteArray& baPixels) {
    const QByteArray baRaw = qUncompress(baPacked);
    constexpr qsizetype s_nHeader = 12;  // 20261126 ZJH 标记、宽、高各 4 字节
    if (baRaw.size() < s_nHeader) {
        return false;
    }
    QDataStream stream(baRaw);
    stream.setByteOrder(QDataStream::LittleEndian);
    quint32 nMagic = 0;
    qint32 nW = 0, nH = 0;
    stream >> nMagic >> nW >> nH;
    // 20261126 ZJH 标记不对、尺寸离谱、长度对不上：不是这种文件
    if (nMagic != s_nTemplateMagic || nW <= 0 || nH <= 0 || nW > s_nMaxTemplateSide || nH > s_nMaxTemplateSide ||
        baRaw.size() != s_nHeader + static_cast<qsizetype>(nW) * nH) {
        return false;
    }
    nWidth = nW;
    nHeight = nH;
    baPixels = baRaw.mid(s_nHeader);
    return true;
}

// ================================================================ 模板比对

// 20261126 ZJH 参数声明
QList<ParamDecl> CompareTool::params() const {
    QList<ParamDecl> listDecls = rectRegionDecls(200, 150);
    listDecls << numberDecl(
                     QStringLiteral("diff"), QStringLiteral("差多少算不一样"),
                     QStringLiteral("和好件同一个地方的灰度差超过它才算不一样；调小更灵敏，也更容易把正常的波动报出来"),
                     QString(), 30, 1, 255, true)
              << numberDecl(
                     QStringLiteral("shift"), QStringLiteral("允许错位"),
                     QStringLiteral("定位有一两个像素的误差时，边缘上会整条都“不一样”：允许错位这么多像素以内不算；"
                                    "0 = 一点都不让。调大了细小的缺陷会漏"),
                     QStringLiteral("px"), 1, 0, 5, true)
              << numberDecl(QStringLiteral("minArea"), QStringLiteral("最小缺陷面积"),
                            QStringLiteral("不一样的地方连成的块，比它小的不算（噪点）"), QStringLiteral("px"), 20, 1,
                            1000000, true);
    ParamDecl equalize;
    equalize.strKey = QStringLiteral("equalize");
    equalize.strLabel = QStringLiteral("亮度对齐");
    equalize.strTip = QStringLiteral(
        "比之前先把这一块的整体亮度调到和好件一样（打光有点漂时不至于整块都算不一样）；"
        "要查“整体变亮变暗”就去掉勾，或者另加一个浓淡检测");
    equalize.eKind = ParamKind::Bool;
    equalize.def = JsonNode::boolean(true);
    listDecls << equalize;
    return listDecls;
}

// 20261126 ZJH 输出项
QList<ItemDecl> CompareTool::items() const {
    return {{QStringLiteral("count"), QStringLiteral("缺陷个数"), QString()},
            {QStringLiteral("area"), QStringLiteral("缺陷总面积"), QStringLiteral("px2")},
            {QStringLiteral("maxArea"), QStringLiteral("最大缺陷面积"), QStringLiteral("px2")}};
}

// 20261126 ZJH 跟随：区域中心和方向
FrameKeys CompareTool::frameKeys() const {
    return regionFrameKeys();
}

// 20261126 ZJH 按钮
QList<ToolAction> CompareTool::actions() const {
    return {{QStringLiteral("learnGood"), QStringLiteral("记下好件"),
             QStringLiteral("把钉住的这张图上区域里的样子记进品种，之后每一件都和它比；钉一张好件图再按；可撤销。"
                            "改了区域的大小要重新记")}};
}

// 20261126 ZJH 记下好件
ToolResult CompareTool::doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                                 const QList<QList<ToolRun>>&) {
    return learnGood(*this, strKey, ctx, params, 0.0);  // 20261126 ZJH 模板比对：一片平的面也能当好件（查上面有没有脏）
}

// 20261126 ZJH 运行
ToolResult CompareTool::run(const ToolContext& ctx, const ParamSet& params) {
    return guardedHalcon([&]() -> ToolResult {
        // 20261126 ZJH 选项值不认识
        if (const QString strBad = badChoice(params, this->params()); !strBad.isEmpty()) {
            return ToolResult::failure(tool_status::s_nCalcFailed, strBad);
        }
        Patch patch;
        ToolResult result;
        if (!cutPatch(ctx, params, patch, result)) {
            return result;
        }
        HImage hoTemplate;
        QByteArray baPixels;  // 20261126 ZJH 好件的像素（hoTemplate 建的时候拷走了，留着只为生命周期清楚）
        if (!loadTemplate(params, patch, QStringLiteral("记下好件"), hoTemplate, baPixels, result)) {
            return result;
        }
        const HImage hoNow = params.boolean(QStringLiteral("equalize"), true)
                                 ? matchBrightness(patch.hoImage, hoTemplate, patch.hoValid)
                                 : patch.hoImage;
        // 20261126 ZJH 允许错位 k 个像素：好件每个点取周围 (2k+1) 见方里最亮、最暗的当上下界，
        // 现在这一块比上界还亮、比下界还暗超过「差多少」的才算不一样
        const int nShift = std::clamp(static_cast<int>(params.number(QStringLiteral("shift"), 1)), 0, 5);
        const Hlong nMask = 2 * nShift + 1;
        const HImage hoUpper = nShift > 0 ? hoTemplate.GrayDilationRect(nMask, nMask) : hoTemplate;
        const HImage hoLower = nShift > 0 ? hoTemplate.GrayErosionRect(nMask, nMask) : hoTemplate;
        const double dDiff = std::max(1.0, params.number(QStringLiteral("diff"), 30));
        const HRegion hoBrighter =
            hoNow.SubImage(hoUpper, 1.0, 0.0).Threshold(dDiff, 255.0);                       // 20261126 ZJH 比好件亮的
        const HRegion hoDarker = hoLower.SubImage(hoNow, 1.0, 0.0).Threshold(dDiff, 255.0);  // 20261126 ZJH 比好件暗的
        const double dMinArea = std::max(1.0, params.number(QStringLiteral("minArea"), 20));
        const HRegion hoFlaws = hoBrighter.Union2(hoDarker)
                                    .Intersection(patch.hoValid)
                                    .Connection()
                                    .SelectShape("area", "and", dMinArea, 1e12);
        const Hlong nCount = hoFlaws.CountObj();
        HTuple htRows, htCols;
        const HTuple htAreas = nCount > 0 ? hoFlaws.AreaCenter(&htRows, &htCols) : HTuple();
        double dTotal = 0, dMax = 0;
        std::vector<Hlong> vecOrder;  // 20261126 ZJH 按面积从大到小的序号
        for (Hlong i = 0; i < htAreas.Length(); ++i) {
            dTotal += htAreas[i].D();
            dMax = std::max(dMax, htAreas[i].D());
            vecOrder.push_back(i);
        }
        std::sort(vecOrder.begin(), vecOrder.end(),
                  [&](Hlong nA, Hlong nB) { return htAreas[nA].D() > htAreas[nB].D(); });
        result.listItems.append(
            {QStringLiteral("count"), static_cast<double>(nCount), true, QStringLiteral("缺陷个数"), QString()});
        result.listItems.append(
            {QStringLiteral("area"), dTotal, true, QStringLiteral("缺陷总面积"), QStringLiteral("px2")});
        result.listItems.append(
            {QStringLiteral("maxArea"), dMax, true, QStringLiteral("最大缺陷面积"), QStringLiteral("px2"), false});
        // 20261126 ZJH 图上：每块缺陷的轮廓（从大到小最多画 s_nMaxDrawn 块），从这一块的坐标换回原图，画红
        for (size_t i = 0; i < vecOrder.size() && i < static_cast<size_t>(s_nMaxDrawn); ++i) {
            const HXLDCont hoContour = hoFlaws.SelectObj(vecOrder[i] + 1).GenContourRegionXld("border");
            HTuple htR, htC;
            hoContour.GetContourXld(&htR, &htC);
            Graphic outline;
            outline.eKind = Graphic::Kind::Polyline;
            outline.bOk = false;
            for (Hlong k = 0; k < htR.Length(); ++k) {
                outline.listPoints.append(patch.toImage(htC[k].D(), htR[k].D()));
            }
            if (!outline.listPoints.isEmpty()) {
                outline.listPoints.append(outline.listPoints.first());  // 20261126 ZJH 首尾连上
                result.listGraphics.append(outline);
            }
        }
        return result;  // 20261126 ZJH 成功（有没有缺陷由判定按个数、面积判）
    });
}

// ================================================================ 字符核对

// 20261126 ZJH 参数声明
QList<ParamDecl> PrintCheckTool::params() const {
    QList<ParamDecl> listDecls = rectRegionDecls(220, 70);
    ParamDecl ink;
    ink.strKey = QStringLiteral("ink");
    ink.strLabel = QStringLiteral("字的颜色");
    ink.strTip = QStringLiteral("暗字：浅底上的深色字；亮字：深底上的浅色字（算墨量用）");
    ink.eKind = ParamKind::Choice;
    ink.def = JsonNode::string(QStringLiteral("dark"));
    ink.listOptions = {QStringLiteral("dark"), QStringLiteral("light")};
    ink.listOptionLabels = {QStringLiteral("暗字"), QStringLiteral("亮字")};
    listDecls << ink
              << numberDecl(QStringLiteral("shift"), QStringLiteral("偏位找多远"),
                            QStringLiteral("印字整体偏了的话，在上下左右这么多像素以内找最对得上的位置，"
                                           "相似度按对上以后算，偏了多少另出两项；0 = 不找（偏了相似度就低）"),
                            QStringLiteral("px"), 3, 0, 15, true);
    return listDecls;
}

// 20261126 ZJH 输出项
QList<ItemDecl> PrintCheckTool::items() const {
    return {{QStringLiteral("quality"), QStringLiteral("相似度"), QStringLiteral("%")},
            {QStringLiteral("ink"), QStringLiteral("墨量比"), QStringLiteral("%")},
            {QStringLiteral("shiftX"), QStringLiteral("偏位 X"), QStringLiteral("px")},
            {QStringLiteral("shiftY"), QStringLiteral("偏位 Y"), QStringLiteral("px")}};
}

// 20261126 ZJH 跟随：区域中心和方向
FrameKeys PrintCheckTool::frameKeys() const {
    return regionFrameKeys();
}

// 20261126 ZJH 按钮
QList<ToolAction> PrintCheckTool::actions() const {
    return {{QStringLiteral("learnGood"), QStringLiteral("记下好件"),
             QStringLiteral("把钉住的这张图上区域里的印字记进品种，之后每一件都和它比；区域刚好框住印字、"
                            "钉一张印得好的图再按；可撤销。改了区域的大小要重新记")}};
}

// 20261126 ZJH 记下好件
ToolResult PrintCheckTool::doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                                    const QList<QList<ToolRun>>&) {
    return learnGood(*this, strKey, ctx, params, 3.0);  // 20261126 ZJH 字符核对：得有字
}

// 20261126 ZJH 运行
ToolResult PrintCheckTool::run(const ToolContext& ctx, const ParamSet& params) {
    return guardedHalcon([&]() -> ToolResult {
        // 20261126 ZJH 选项值不认识
        if (const QString strBad = badChoice(params, this->params()); !strBad.isEmpty()) {
            return ToolResult::failure(tool_status::s_nCalcFailed, strBad);
        }
        Patch patch;
        ToolResult result;
        if (!cutPatch(ctx, params, patch, result)) {
            return result;
        }
        HImage hoTemplate;
        QByteArray baGood;  // 20261126 ZJH 好件的像素
        if (!loadTemplate(params, patch, QStringLiteral("记下好件"), hoTemplate, baGood, result)) {
            return result;
        }
        const int nW = patch.nWidth, nH = patch.nHeight;
        const int nShift = std::clamp(static_cast<int>(params.number(QStringLiteral("shift"), 3)), 0, 15);
        // 20261126 ZJH 四周各留出「偏位找多远」那么宽不比（挪了以后才都在这一块里）；区域太小就没得比了
        if (nW < 2 * nShift + 8 || nH < 2 * nShift + 8) {
            return ToolResult::failure(
                tool_status::s_nCalcFailed,
                QStringLiteral("区域 %1 × %2 太小：每边至少要有「偏位找多远」（%3）的两倍再加 8 个像素")
                    .arg(nW)
                    .arg(nH)
                    .arg(nShift));
        }
        // 20261126 ZJH 要比的范围画成一张 0 / 255 的图，逐像素查
        const HImage hoValidImage = patch.hoValid.RegionToBin(255, 0, nW, nH);
        const uchar* pValid = pixelsOf(hoValidImage);
        const uchar* pNow = pixelsOf(patch.hoImage);
        const uchar* pGood = reinterpret_cast<const uchar*>(baGood.constData());
        // 20261126 ZJH 在 ±「偏位找多远」里逐个位置算归一化相关（不受整体亮度、对比度影响）：
        // 现在这一块往 (dx, dy) 挪了以后和好件最像的那个位置就是印字偏的量
        // 20261126 ZJH 评审改：区域很大、偏位又找得远时要算几亿次（好几秒）：明确报，不拖到整拍超时
        constexpr double s_dMaxWork = 2e8;  // 20261126 ZJH 像素数 × 要试的位置数的上限
        if (static_cast<double>(nW) * nH * (2 * nShift + 1) * (2 * nShift + 1) > s_dMaxWork) {
            return ToolResult::failure(
                tool_status::s_nCalcFailed,
                QStringLiteral("区域 %1 × %2 配上「偏位找多远」%3 太费时间；把区域收到刚好框住印字，或者把偏位调小")
                    .arg(nW)
                    .arg(nH)
                    .arg(nShift));
        }
        double dBest = -2;
        bool bAnyPixel = false;  // 20261126 ZJH 有没有可比的像素
        int nBestX = 0, nBestY = 0;
        for (int nDy = -nShift; nDy <= nShift; ++nDy) {
            // 20261126 ZJH 整拍到点了：不再往下找
            if (ctx.deadline.expired()) {
                return ToolResult::failure(tool_status::s_nTimeout, QStringLiteral("整拍超时"));
            }
            for (int nDx = -nShift; nDx <= nShift; ++nDx) {
                // 20261126 ZJH 评审改：每个位置都看一眼截止时间
                if (ctx.deadline.expired()) {
                    return ToolResult::failure(tool_status::s_nTimeout, QStringLiteral("整拍超时"));
                }
                double dN = 0, dSumG = 0, dSumC = 0, dSumGG = 0, dSumCC = 0, dSumGC = 0;
                for (int nY = nShift; nY < nH - nShift; ++nY) {
                    const uchar* pRowGood = pGood + static_cast<size_t>(nY) * nW;
                    const uchar* pRowValid = pValid + static_cast<size_t>(nY) * nW;
                    const uchar* pRowNow = pNow + static_cast<size_t>(nY + nDy) * nW;
                    for (int nX = nShift; nX < nW - nShift; ++nX) {
                        // 20261126 ZJH 掩模涂掉的不比
                        if (!pRowValid[nX]) {
                            continue;
                        }
                        const double dG = pRowGood[nX];
                        const double dC = pRowNow[nX + nDx];
                        dN += 1;
                        dSumG += dG;
                        dSumC += dC;
                        dSumGG += dG * dG;
                        dSumCC += dC * dC;
                        dSumGC += dG * dC;
                    }
                }
                // 20261126 ZJH 没有可比的像素、哪一边是一片平的（没有字）：相关算不出来，当 0
                bAnyPixel = bAnyPixel || dN > 0;
                const double dVarG = dN > 0 ? dSumGG - dSumG * dSumG / dN : 0;
                const double dVarC = dN > 0 ? dSumCC - dSumC * dSumC / dN : 0;
                const double dScore =
                    dVarG > 1e-6 && dVarC > 1e-6 ? (dSumGC - dSumG * dSumC / dN) / std::sqrt(dVarG * dVarC) : 0.0;
                // 20261126 ZJH 一样像时取偏得少的（不偏优先）
                const bool bCloser = std::abs(nDx) + std::abs(nDy) < std::abs(nBestX) + std::abs(nBestY);
                if (dScore > dBest + 1e-9 || (std::abs(dScore - dBest) <= 1e-9 && bCloser)) {
                    dBest = dScore;
                    nBestX = nDx;
                    nBestY = nDy;
                }
            }
        }
        // 20261126 ZJH 评审改：一个可比的像素都没有（掩模把中间全涂掉了）：没法比，不报一个 0 分冒充结果
        if (!bAnyPixel) {
            return ToolResult::failure(tool_status::s_nCalcFailed,
                                       QStringLiteral("区域里要比的地方全被掩模涂掉了，到「掩模」页擦回一些"));
        }
        const double dQuality = std::clamp(dBest, 0.0, 1.0) * 100.0;
        // 20261126 ZJH 墨量比：好件上自动分出字（亮暗分得最开的阈值），现在这一块对齐亮度后用同一个阈值分，
        // 字的像素数之比。缺笔、印淡了小于 100，糊了、多墨大于 100
        const bool bDarkInk = params.text(QStringLiteral("ink"), QStringLiteral("dark")) == QStringLiteral("dark");
        Hlong nUsed = 0;
        const double dInkGood = areaOf(hoTemplate.ReduceDomain(patch.hoValid)
                                           .BinaryThreshold("max_separability", bDarkInk ? "dark" : "light", &nUsed));
        const HImage hoNow = matchBrightness(patch.hoImage, hoTemplate, patch.hoValid).ReduceDomain(patch.hoValid);
        const double dInkNow =
            // 20261126 ZJH 和上面自动阈值分的边界一致：暗字是不高于阈值的、亮字是高于阈值的
            // （评审怀疑差一个灰度级，用例核过：这样和自己比墨量正好 100，挪一级就不是了）
            areaOf(bDarkInk ? hoNow.Threshold(0.0, static_cast<double>(nUsed))
                            : hoNow.Threshold(std::min(255.0, static_cast<double>(nUsed) + 1), 255.0));
        const bool bHasInk = dInkGood > 0;
        result.listItems.append(
            {QStringLiteral("quality"), dQuality, true, QStringLiteral("相似度"), QStringLiteral("%")});
        result.listItems.append({QStringLiteral("ink"), bHasInk ? dInkNow / dInkGood * 100.0 : 0.0, bHasInk,
                                 QStringLiteral("墨量比"), QStringLiteral("%"), bHasInk});
        // 20261126 ZJH 偏位（区域自己的方向上，像素）：缺省不判
        result.listItems.append({QStringLiteral("shiftX"), static_cast<double>(nBestX), true, QStringLiteral("偏位 X"),
                                 QStringLiteral("px"), false});
        result.listItems.append({QStringLiteral("shiftY"), static_cast<double>(nBestY), true, QStringLiteral("偏位 Y"),
                                 QStringLiteral("px"), false});
        // 20261126 ZJH 区域中心写相似度
        Graphic text;
        text.eKind = Graphic::Kind::Text;
        text.pt1 = patch.region.ptCenter;
        text.strText = QStringLiteral("相似 %1%").arg(dQuality, 0, 'f', 1);
        result.listGraphics.append(text);
        return result;  // 20261126 ZJH 成功
    });
}

}  // namespace gw
