// 20261126 ZJH 清晰度、圆环展开实现
#include "ImageTools.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "HalconGuard.h"
#include "HalconSupport.h"
#include "RegionSupport.h"

namespace gw {

using namespace HalconCpp;

namespace {

constexpr double s_dDegToRad = std::numbers::pi / 180.0;  // 20261126 ZJH 度转弧度
constexpr int s_nMaxUnwrapWidth = 30000;                  // 20261126 ZJH 展开后的图最宽这么多像素

// 20261126 ZJH 图上拖的几何参数（右栏不出格子）
ParamDecl geometryDecl(const QString& strKey, const QString& strLabel, const QString& strTip, double dDef) {
    ParamDecl decl;
    decl.strKey = strKey;
    decl.strLabel = strLabel;
    decl.strTip = strTip;
    decl.strUnit = QStringLiteral("px");
    decl.eKind = ParamKind::Geometry;
    decl.def = JsonNode::number(dDef);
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

}  // namespace

// ================================================================ 清晰度

// 20261126 ZJH 参数声明：区域；记下的最清楚的读数（〔记下最清楚的〕写，界面不出格子）
QList<ParamDecl> SharpnessTool::params() const {
    QList<ParamDecl> listDecls = regionParamDecls();
    ParamDecl best = geometryDecl(QStringLiteral("best"), QStringLiteral("最清楚时的清晰度"),
                                  QStringLiteral("〔记下最清楚的〕记的；没记是 −1"), -1);
    best.strUnit.clear();
    listDecls << best;
    return listDecls;
}

// 20261126 ZJH 输出项
QList<ItemDecl> SharpnessTool::items() const {
    return {{QStringLiteral("percent"), QStringLiteral("相对清晰度"), QStringLiteral("%")},
            {QStringLiteral("score"), QStringLiteral("清晰度"), QString()}};
}

// 20261126 ZJH 跟随：区域中心和方向
FrameKeys SharpnessTool::frameKeys() const {
    return regionFrameKeys();
}

// 20261126 ZJH 按钮
QList<ToolAction> SharpnessTool::actions() const {
    return {{QStringLiteral("learnBest"), QStringLiteral("记下最清楚的"),
             QStringLiteral("把钉住的这张图上的清晰度记进品种当 100%，之后出“相对清晰度”；"
                            "把焦调到最清楚（开着〔实时〕看清晰度读数最大）、钉住再按；可撤销")}};
}

// 20261126 ZJH 记下最清楚的
ToolResult SharpnessTool::doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                                   const QList<QList<ToolRun>>&) {
    // 20261126 ZJH 不认识的按钮
    if (strKey != QStringLiteral("learnBest")) {
        return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("没有“%1”这个按钮").arg(strKey));
    }
    // 20261126 ZJH 先在这张图上跑一次，跑成了才记
    const ToolResult measured = run(ctx, params);
    if (!measured.ok()) {
        return measured;
    }
    double dScore = 0;
    for (const ItemValue& item : measured.listItems) {
        dScore = item.strKey == QStringLiteral("score") ? item.dValue : dScore;
    }
    // 20261126 ZJH 区域里一点边缘都没有（一片平的）：没法当基准
    if (dScore < 1e-6) {
        return ToolResult::failure(
            tool_status::s_nCalcFailed,
            QStringLiteral("区域里没有边缘（一片平的），清晰度是 0，没法当基准；把区域拖到有边、有字的地方"));
    }
    params.set(QStringLiteral("best"), JsonNode::number(std::round(dScore * 1000) / 1000));
    return run(ctx, params);  // 20261126 ZJH 按记下的再跑一次（相对清晰度 100%）
}

// 20261126 ZJH 运行
ToolResult SharpnessTool::run(const ToolContext& ctx, const ParamSet& params) {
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
        // 20261126 ZJH 清晰度 = 区域里边缘强度（3×3 的 Sobel）的均方根：焦越准边越硬、读数越大。
        // 均方根 = sqrt(平均² + 标准差²)，比单看平均更看重那几条最硬的边
        double dDev = 0;
        const double dMean = hoImage.SobelAmp("sum_abs", 3).Intensity(hoRegion, &dDev);
        const double dScore = std::sqrt(dMean * dMean + dDev * dDev);
        const double dBest = params.number(QStringLiteral("best"), -1);
        const bool bLearned = dBest > 0;
        // 20261126 ZJH 相对清晰度：记过最清楚的才有，缺省判（一般定个下限，比如 70）
        result.listItems.append({QStringLiteral("percent"), bLearned ? dScore / dBest * 100.0 : 0.0, bLearned,
                                 QStringLiteral("相对清晰度"), QStringLiteral("%"), bLearned});
        result.listItems.append({QStringLiteral("score"), dScore, true, QStringLiteral("清晰度"), QString(), false});
        // 20261126 ZJH 区域中心写读数
        Graphic text;
        text.eKind = Graphic::Kind::Text;
        text.pt1 = region.ptCenter;
        text.strText =
            bLearned ? QStringLiteral("清晰度 %1（%2%）").arg(dScore, 0, 'f', 1).arg(dScore / dBest * 100, 0, 'f', 0)
                     : QStringLiteral("清晰度 %1").arg(dScore, 0, 'f', 1);
        result.listGraphics.append(text);
        return result;  // 20261126 ZJH 成功
    });
}

// ================================================================ 圆环展开

// 20261126 ZJH 参数声明
QList<ParamDecl> UnwrapTool::params() const {
    ParamDecl frame = geometryDecl(QStringLiteral("frame"), QStringLiteral("跟随"),
                                   QStringLiteral("圆环跟着哪个定位工具走（自动定，不用改）"), 0);
    frame.strUnit.clear();
    frame.def = JsonNode::string(QStringLiteral("image"));
    ParamDecl start;
    start.strKey = QStringLiteral("start");
    start.strLabel = QStringLiteral("从哪开始");
    start.strTip = QStringLiteral(
        "展开后的图最左边对应圆环上的哪个角度：0° 朝右、90° 朝上、180° 朝左（逆时针为正）；"
        "跟随定位时跟着件一起转。把它定在字的开头前面，字才不会被从中间切开");
    start.strUnit = QStringLiteral("°");
    start.eKind = ParamKind::Number;
    start.def = JsonNode::number(180);
    start.dMin = -360;
    start.dMax = 360;
    ParamDecl span;
    span.strKey = QStringLiteral("span");
    span.strLabel = QStringLiteral("展开多少度");
    span.strTip = QStringLiteral("从开始的角度起展开多大一段；360 = 整圈");
    span.strUnit = QStringLiteral("°");
    span.eKind = ParamKind::Number;
    span.def = JsonNode::number(360);
    span.dMin = 5;
    span.dMax = 360;
    return {
        frame,
        geometryDecl(QStringLiteral("cx"), QStringLiteral("圆心 X"), QStringLiteral("圆环的圆心"), 450),
        geometryDecl(QStringLiteral("cy"), QStringLiteral("圆心 Y"), QStringLiteral("圆环的圆心"), 290),
        geometryDecl(QStringLiteral("rIn"), QStringLiteral("内半径"), QStringLiteral("圆环内半径，图上拖改"), 40),
        geometryDecl(QStringLiteral("rOut"), QStringLiteral("外半径"), QStringLiteral("圆环外半径，图上拖改"), 90),
        start,
        span,
        choiceDecl(QStringLiteral("dir"), QStringLiteral("往哪边读"),
                   QStringLiteral("展开后从左到右对应圆环上顺时针还是逆时针走：字头朝外、顺着读是顺时针（缺省）；"
                                  "字头朝里的选逆时针。选反了字是镜像的"),
                   QStringLiteral("cw"), {QStringLiteral("cw"), QStringLiteral("ccw")},
                   {QStringLiteral("顺时针"), QStringLiteral("逆时针")}),
        choiceDecl(QStringLiteral("top"), QStringLiteral("哪边在上"),
                   QStringLiteral("展开后的图上边是圆环的外圈还是内圈：字头朝外选外圈在上（缺省），字头朝里选内圈在上。"
                                  "选反了字是倒的"),
                   QStringLiteral("outer"), {QStringLiteral("outer"), QStringLiteral("inner")},
                   {QStringLiteral("外圈在上"), QStringLiteral("内圈在上")})};
}

// 20261126 ZJH 输出项
QList<ItemDecl> UnwrapTool::items() const {
    return {{QStringLiteral("width"), QStringLiteral("展开后宽"), QString()},
            {QStringLiteral("height"), QStringLiteral("展开后高"), QString()}};
}

// 20261126 ZJH 运行：把圆环展成一张直的图交出去
ToolResult UnwrapTool::run(const ToolContext& ctx, const ParamSet& params) {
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
        // 20261126 ZJH 圆心跟随定位；开始的角度跟着件一起转
        const PlacedPoint pt =
            toImage(framePose(ctx, params), params.number(QStringLiteral("cx")), params.number(QStringLiteral("cy")),
                    params.number(QStringLiteral("start"), 180));
        const double dRIn = params.number(QStringLiteral("rIn"), 40);
        const double dROut = params.number(QStringLiteral("rOut"), 90);
        // 20261126 ZJH 内外圈不对
        if (!(dRIn >= 0) || !(dROut > dRIn + 2)) {
            return ToolResult::failure(tool_status::s_nCalcFailed,
                                       QStringLiteral("外半径要比内半径大（至少大 2 个像素）"));
        }
        // 20261126 ZJH 圆环有一部分在图外：不拿图外的黑边凑（展开后会多出一截黑的）
        if (pt.dX - dROut < -0.5 || pt.dY - dROut < -0.5 || pt.dX + dROut > nWidth - 0.5 ||
            pt.dY + dROut > nHeight - 0.5) {
            return ToolResult::failure(tool_status::s_nOutOfImage,
                                       QStringLiteral("圆环跑到图外面了，把圆环挪回图里或者缩小一点"));
        }
        const double dSpan = std::clamp(params.number(QStringLiteral("span"), 360), 5.0, 360.0) * s_dDegToRad;
        // 20261126 ZJH 展开后的宽 = 圆环中间那一圈的弧长（字的大小和原图差不多），高 = 环宽
        const int nOutWidth = static_cast<int>(std::lround(dSpan * (dRIn + dROut) / 2));
        const int nOutHeight = static_cast<int>(std::lround(dROut - dRIn));
        if (nOutWidth < 8 || nOutWidth > s_nMaxUnwrapWidth) {
            return ToolResult::failure(
                tool_status::s_nCalcFailed,
                QStringLiteral("展开后的图宽 %1 像素，太小或太大（8 ~ %2）；调圆环的半径或「展开多少度」")
                    .arg(nOutWidth)
                    .arg(s_nMaxUnwrapWidth));
        }
        const bool bClockwise = params.text(QStringLiteral("dir"), QStringLiteral("cw")) == QStringLiteral("cw");
        const bool bOuterTop = params.text(QStringLiteral("top"), QStringLiteral("outer")) == QStringLiteral("outer");
        // 20261126 ZJH HALCON 的角度逆时针为正：顺时针读就是角度往小了走
        const double dStart = pt.dAngleDeg * s_dDegToRad;
        const double dEnd = bClockwise ? dStart - dSpan : dStart + dSpan;
        const HImage hoOut = hoImage.PolarTransImageExt(pt.dY, pt.dX, dStart, dEnd, bOuterTop ? dROut : dRIn,
                                                        bOuterTop ? dRIn : dROut, nOutWidth, nOutHeight, "bilinear");
        // 20261126 ZJH 展开后的宽高：给人看的，不带单位（不是件上的尺寸），缺省不判
        result.listItems.append({QStringLiteral("width"), static_cast<double>(nOutWidth), true,
                                 QStringLiteral("展开后宽"), QString(), false});
        result.listItems.append({QStringLiteral("height"), static_cast<double>(nOutHeight), true,
                                 QStringLiteral("展开后高"), QString(), false});
        result.optImage = fromHImage(hoOut);  // 20261126 ZJH 后面的工具用这张
        return result;                        // 20261126 ZJH 成功
    });
}

}  // namespace gw
