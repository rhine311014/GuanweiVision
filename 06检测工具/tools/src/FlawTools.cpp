// 20261126 ZJH 边缘缺陷、划痕实现
#include "FlawTools.h"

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

constexpr double s_dDegToRad = std::numbers::pi / 180.0;  // 20261126 ZJH 度转弧度
constexpr int s_nMaxDrawn = 50;                           // 20261126 ZJH 图上最多画几条划痕

// 20261126 ZJH 方向单位向量（y 向下时逆时针为正）
QPointF dirOf(double dAngleDeg) {
    return {std::cos(dAngleDeg * s_dDegToRad), -std::sin(dAngleDeg * s_dDegToRad)};
}
// 20261126 ZJH 方向的法向（向右转 90°）
QPointF normalOf(double dAngleDeg) {
    return {std::sin(dAngleDeg * s_dDegToRad), std::cos(dAngleDeg * s_dDegToRad)};
}

// 20261126 ZJH 一个参数声明（数字）
// 参数: strKey - 键; strLabel - 名字; strTip - 悬停说明; strUnit - 单位; dDef / dMin / dMax - 缺省和范围;
//       bInteger - 整数; strShowWhen - 按条件显示（空 = 一直显示）; bAdvanced - 放更多参数里
ParamDecl numberDecl(const QString& strKey, const QString& strLabel, const QString& strTip, const QString& strUnit,
                     double dDef, double dMin, double dMax, bool bInteger = false, const QString& strShowWhen = {},
                     bool bAdvanced = false) {
    ParamDecl decl;
    decl.strKey = strKey;
    decl.strLabel = strLabel;
    decl.strTip = strTip;
    decl.strUnit = strUnit;
    decl.eKind = bInteger ? ParamKind::Integer : ParamKind::Number;
    decl.def = JsonNode::number(dDef);
    decl.dMin = dMin;
    decl.dMax = dMax;
    decl.strShowWhen = strShowWhen;
    decl.bAdvanced = bAdvanced;
    return decl;
}

// 20261126 ZJH 图上拖的几何参数（右栏不出格子）
ParamDecl geometryDecl(const QString& strKey, const QString& strLabel, const QString& strTip, double dDef) {
    ParamDecl decl = numberDecl(strKey, strLabel, strTip, QStringLiteral("px"), dDef, 0, 0);
    decl.eKind = ParamKind::Geometry;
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

// 20261126 ZJH 按取边规则在一把卡尺上挑一条合乎极性的边：最强、沿卡尺方向第一条、最后一条；没有返回 −1
int pickEdge(const CaliperScan& scan, const QString& strPolarity, const QString& strSelect) {
    int nBest = -1;
    for (int i = 0; i < scan.listEdges.size(); ++i) {
        if (!polarityAccepts(strPolarity, scan.listEdges[i].dAmp)) {
            continue;
        }
        if (strSelect == QStringLiteral("first")) {
            return i;
        }
        if (strSelect == QStringLiteral("last") || nBest < 0 ||
            std::abs(scan.listEdges[i].dAmp) > std::abs(scan.listEdges[nBest].dAmp)) {
            nBest = i;
        }
    }
    return nBest;
}

// 20261126 ZJH 一把卡尺取边的结果
struct Probe {
    QPointF ptAt;         // 20261126 ZJH 卡尺中心（没取到边时在这里画红十字）
    QPointF ptEdge;       // 20261126 ZJH 取到的边点
    bool bInside = true;  // 20261126 ZJH 卡尺在图里
    bool bFound = false;  // 20261126 ZJH 取到边了
    double dDev = 0;      // 20261126 ZJH 边点离拟合出的边多远（带正负）
};

// 20261126 ZJH 一个红十字（缺陷点）
Graphic flawMark(const QPointF& pt) {
    Graphic mark;
    mark.eKind = Graphic::Kind::Cross;
    mark.pt1 = pt;
    mark.dRadius = 4;
    mark.bOk = false;  // 20261126 ZJH 缺陷：工具跑成了也画红
    return mark;
}

}  // namespace

// ================================================================ 边缘缺陷

// 20261126 ZJH 参数声明
QList<ParamDecl> EdgeFlawTool::params() const {
    const QString strLine = QStringLiteral("edge=line");
    QList<ParamDecl> listDecls{
        {QStringLiteral("frame"),
         QStringLiteral("跟随"),
         QStringLiteral("框跟着哪个定位工具走（自动定，不用改）"),
         QString(),
         ParamKind::Geometry,
         JsonNode::string(QStringLiteral("image")),
         0,
         0,
         {}},
        choiceDecl(QStringLiteral("edge"), QStringLiteral("查哪种边"),
                   QStringLiteral("直边：图上是一个斜框，框的长边顺着要查的那条边、箭头横穿它；"
                                  "整圆：图上是一个圆环，把圆的边夹在内外两圈之间"),
                   QStringLiteral("line"), {QStringLiteral("line"), QStringLiteral("circle")},
                   {QStringLiteral("直边"), QStringLiteral("整圆")}),
        geometryDecl(QStringLiteral("x"), QStringLiteral("中心 X"), QStringLiteral("框（圆环）的中心"), 450),
        geometryDecl(QStringLiteral("y"), QStringLiteral("中心 Y"), QStringLiteral("框（圆环）的中心"), 195),
        numberDecl(QStringLiteral("angle"), QStringLiteral("角度"),
                   QStringLiteral("卡尺量的方向（图上的箭头，和要查的边大致垂直）"), QStringLiteral("°"), 90, -180, 180,
                   false, strLine),
        numberDecl(QStringLiteral("halfLen"), QStringLiteral("半长"),
                   QStringLiteral("每把卡尺沿量的方向的一半长度：要盖得住最深的缺口、最高的毛刺"), QStringLiteral("px"),
                   30, 3, 5000, false, strLine),
        numberDecl(QStringLiteral("width"), QStringLiteral("沿边长度"), QStringLiteral("沿着边排卡尺的总长"),
                   QStringLiteral("px"), 240, 4, 20000, false, strLine),
        geometryDecl(QStringLiteral("rIn"), QStringLiteral("内半径"), QStringLiteral("圆环内半径，图上拖改"), 30),
        geometryDecl(QStringLiteral("rOut"), QStringLiteral("外半径"), QStringLiteral("圆环外半径，图上拖改"), 50),
        numberDecl(QStringLiteral("calipers"), QStringLiteral("卡尺数"),
                   QStringLiteral("沿边排几把卡尺：排得越密，越小的缺口、毛刺越查得出来"), QString(), 40, 6, 1000,
                   true),
        numberDecl(QStringLiteral("caliperWidth"), QStringLiteral("卡尺宽度"),
                   QStringLiteral("每把卡尺的横向宽度：窄一点小缺陷才不会被抹平"), QStringLiteral("px"), 4, 1, 200),
        choiceDecl(QStringLiteral("polarity"), QStringLiteral("极性"),
                   QStringLiteral("沿卡尺方向边是由暗变亮还是由亮变暗；都行 = 不管。整圆时卡尺从里往外量"),
                   QStringLiteral("any"), {QStringLiteral("light"), QStringLiteral("dark"), QStringLiteral("any")},
                   {QStringLiteral("由暗变亮"), QStringLiteral("由亮变暗"), QStringLiteral("都行")}),
        numberDecl(QStringLiteral("threshold"), QStringLiteral("边强度"), QStringLiteral("灰度变化小于它的不算边"),
                   QString(), 20, 1, 255),
        numberDecl(QStringLiteral("sigma"), QStringLiteral("平滑"), QStringLiteral("找边前的平滑程度"),
                   QStringLiteral("px"), 1.0, 0.4, 25),
        choiceDecl(QStringLiteral("edgeSelect"), QStringLiteral("取哪条边"),
                   QStringLiteral("每把卡尺上取最强的边、沿卡尺方向的第一条、最后一条"), QStringLiteral("strongest"),
                   {QStringLiteral("strongest"), QStringLiteral("first"), QStringLiteral("last")},
                   {QStringLiteral("最强"), QStringLiteral("第一条"), QStringLiteral("最后一条")}),
        numberDecl(QStringLiteral("tol"), QStringLiteral("偏多少算缺陷"),
                   QStringLiteral("边点离拟合出来的边超过这么远就算缺陷（毛刺、缺口、崩边）；没取到边的卡尺也算"),
                   QStringLiteral("px"), 2.0, 0.2, 500),
        numberDecl(QStringLiteral("minRun"), QStringLiteral("连着几把才算"),
                   QStringLiteral("连着这么多把卡尺都超了才算一处缺陷；填 2 可以不理单把卡尺的偶然跳动"), QString(), 1,
                   1, 100, true, QString(), true),
    };
    return listDecls;
}

// 20261126 ZJH 输出项
QList<ItemDecl> EdgeFlawTool::items() const {
    return {{QStringLiteral("maxDev"), QStringLiteral("最大偏差"), QStringLiteral("px")},
            {QStringLiteral("count"), QStringLiteral("缺陷处数"), QString()},
            {QStringLiteral("maxLen"), QStringLiteral("最长一处"), QStringLiteral("px")},
            {QStringLiteral("totalLen"), QStringLiteral("缺陷总长"), QStringLiteral("px")},
            {QStringLiteral("missing"), QStringLiteral("没取到边的卡尺"), QString()}};
}

// 20261126 ZJH 运行
ToolResult EdgeFlawTool::run(const ToolContext& ctx, const ParamSet& params) {
    return guardedHalcon([&]() -> ToolResult {
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult result;
        // 20261126 ZJH 没图
        if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
            return result;
        }
        const bool bCircle = params.text(QStringLiteral("edge"), QStringLiteral("line")) == QStringLiteral("circle");
        const PlacedPoint pt = toImage(framePose(ctx, params), params.number(QStringLiteral("x")),
                                       params.number(QStringLiteral("y")), params.number(QStringLiteral("angle")));
        const QPointF ptCenter(pt.dX, pt.dY);
        const double dRIn = params.number(QStringLiteral("rIn"), 30);
        const double dROut = params.number(QStringLiteral("rOut"), 50);
        // 20261126 ZJH 整圆：内外圈不对
        if (bCircle && !(dROut > dRIn + 1)) {
            return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("外半径要比内半径大"));
        }
        // 20261126 ZJH 每把卡尺沿量的方向的一半长度：直边是「半长」，整圆是圆环宽的一半
        const double dHalfLen = bCircle ? (dROut - dRIn) / 2 : params.number(QStringLiteral("halfLen"), 30);
        const double dAlong = params.number(QStringLiteral("width"), 240);  // 20261126 ZJH 直边：沿边的总长
        const double dSigma = params.number(QStringLiteral("sigma"), 1.0);
        const double dThreshold = params.number(QStringLiteral("threshold"), 20);
        // 20261126 ZJH 选项值不认识：明确说；平滑太大用本工具的叫法说
        if (const QString strBad = badChoice(params, this->params()); !strBad.isEmpty()) {
            return ToolResult::failure(tool_status::s_nCalcFailed, strBad);
        }
        if (dSigma > 0.5 * dHalfLen) {
            return ToolResult::failure(tool_status::s_nCalcFailed,
                                       QStringLiteral("平滑 %1 太大，不能超过%2（%3）的一半")
                                           .arg(dSigma)
                                           .arg(bCircle ? QStringLiteral("圆环宽度的一半") : QStringLiteral("「半长」"))
                                           .arg(dHalfLen));
        }
        const int nCalipers = std::max(6, static_cast<int>(params.number(QStringLiteral("calipers"), 40)));
        const double dHalfWidth = params.number(QStringLiteral("caliperWidth"), 4) / 2;
        const QString strPolarity = params.text(QStringLiteral("polarity"), QStringLiteral("any"));
        const QString strSelect = params.text(QStringLiteral("edgeSelect"), QStringLiteral("strongest"));
        // 20261126 ZJH 逐把卡尺取边
        std::vector<Probe> vecProbes(static_cast<size_t>(nCalipers));
        HTuple htRows, htCols;  // 20261126 ZJH 取到的边点（按卡尺顺序）
        int nOutside = 0;       // 20261126 ZJH 出图的卡尺
        for (int k = 0; k < nCalipers; ++k) {
            Probe& probe = vecProbes[static_cast<size_t>(k)];
            double dAngle = pt.dAngleDeg;  // 20261126 ZJH 这一把量的方向
            if (bCircle) {
                // 20261126 ZJH 整圆：一圈均匀排，从里往外量，卡尺中心在内外圈中间
                dAngle = 360.0 * k / nCalipers;
                probe.ptAt = ptCenter + dirOf(dAngle) * ((dRIn + dROut) / 2);
            } else {
                // 20261126 ZJH 直边：沿边（量的方向的法向）等距排
                probe.ptAt = ptCenter + normalOf(pt.dAngleDeg) * (-dAlong / 2 + dAlong * (k + 0.5) / nCalipers);
            }
            CaliperScan scan;
            // 20261126 ZJH 这一把出图：跳过（不算缺陷）
            if (!scanCaliper(hoImage, nWidth, nHeight, probe.ptAt.x(), probe.ptAt.y(), dAngle, dHalfLen, dHalfWidth,
                             dSigma, dThreshold, scan)) {
                probe.bInside = false;
                ++nOutside;
                continue;
            }
            const int nEdge = pickEdge(scan, strPolarity, strSelect);
            if (nEdge >= 0) {
                probe.bFound = true;
                probe.ptEdge = QPointF(scan.listEdges[nEdge].dX, scan.listEdges[nEdge].dY);
                htRows.Append(probe.ptEdge.y());
                htCols.Append(probe.ptEdge.x());
            }
        }
        // 20261126 ZJH 整个都在图外
        if (nOutside == nCalipers) {
            return ToolResult::failure(tool_status::s_nOutOfImage, QStringLiteral("框跑到图外面了"));
        }
        // 20261126 ZJH 取到的边点不到在图里的卡尺的一半：边都没找着，拟合不出来（不是“有缺陷”，是没找到）
        const Hlong nNeed = std::max<Hlong>(bCircle ? 5 : 3, (nCalipers - nOutside) / 2);
        if (htRows.Length() < nNeed) {
            return ToolResult::failure(
                tool_status::s_nNotFound,
                QStringLiteral("取到的边太少（%1/%2，要 %3 个%4），定不出边在哪；把边强度调低，或者把框挪到边上")
                    .arg(htRows.Length())
                    .arg(nCalipers)
                    .arg(nNeed)
                    .arg(nOutside > 0 ? QStringLiteral("；%1 把卡尺在图外").arg(nOutside) : QString()));
        }
        HXLDCont hoContour;
        hoContour.GenContourPolygonXld(htRows, htCols);
        double dSpacing = 0;  // 20261126 ZJH 相邻两把卡尺沿边隔多远（算缺陷长度用）
        if (bCircle) {
            // 20261126 ZJH 稳健拟合圆（离群的边点不把圆带偏）
            double dRow = 0, dCol = 0, dRadius = 0, dStart = 0, dEnd = 0;
            HString hsOrder;
            hoContour.FitCircleContourXld("geotukey", -1, 0, 0, 3, 2, &dRow, &dCol, &dRadius, &dStart, &dEnd, &hsOrder);
            for (Probe& probe : vecProbes) {
                if (probe.bFound) {
                    probe.dDev = std::hypot(probe.ptEdge.x() - dCol, probe.ptEdge.y() - dRow) - dRadius;
                }
            }
            dSpacing = 2 * std::numbers::pi * dRadius / nCalipers;
            Graphic circle;
            circle.eKind = Graphic::Kind::Circle;
            circle.pt1 = QPointF(dCol, dRow);
            circle.dRadius = dRadius;
            result.listGraphics.append(circle);
            result.geo.optCircle = GeoCircle{circle.pt1, dRadius};
            result.geo.optPoint = circle.pt1;
        } else {
            // 20261126 ZJH 稳健拟合直线
            double dRb = 0, dCb = 0, dRe = 0, dCe = 0, dNr = 0, dNc = 0, dDist = 0;
            hoContour.FitLineContourXld("tukey", -1, 0, 5, 2, &dRb, &dCb, &dRe, &dCe, &dNr, &dNc, &dDist);
            for (Probe& probe : vecProbes) {
                if (probe.bFound) {
                    probe.dDev = dNr * probe.ptEdge.y() + dNc * probe.ptEdge.x() - dDist;
                }
            }
            dSpacing = dAlong / nCalipers;
            Graphic line;
            line.eKind = Graphic::Kind::Line;
            line.pt1 = QPointF(dCb, dRb);
            line.pt2 = QPointF(dCe, dRe);
            result.listGraphics.append(line);
            result.geo.optLine = QLineF(line.pt1, line.pt2);
            result.geo.optPoint = result.geo.optLine->center();
        }
        // 20261126 ZJH 逐把判：没取到边、偏得超过容差的算缺陷点；出图的不算，也不把两边的缺陷连成一处
        const double dTol = params.number(QStringLiteral("tol"), 2.0);
        const int nMinRun = std::max(1, static_cast<int>(params.number(QStringLiteral("minRun"), 1)));
        std::vector<bool> vecFlaw(static_cast<size_t>(nCalipers), false);
        double dMaxDev = 0;
        int nMissing = 0;
        for (size_t k = 0; k < vecProbes.size(); ++k) {
            const Probe& probe = vecProbes[k];
            if (!probe.bInside) {
                continue;
            }
            if (!probe.bFound) {
                ++nMissing;
                vecFlaw[k] = true;
                continue;
            }
            dMaxDev = std::max(dMaxDev, std::abs(probe.dDev));
            vecFlaw[k] = std::abs(probe.dDev) > dTol;
        }
        // 20261126 ZJH 连着的缺陷点算一处；整圆首尾相接（第一把和最后一把挨着）
        std::vector<int> vecRuns;  // 20261126 ZJH 每一处连着几把
        int nRun = 0;
        for (size_t k = 0; k < vecFlaw.size(); ++k) {
            // 20261126 ZJH 评审改：出图的卡尺不算缺陷，也不把它两边连着的缺陷断成两处
            if (!vecProbes[k].bInside) {
                continue;
            }
            if (vecFlaw[k]) {
                ++nRun;
            } else if (nRun > 0) {
                vecRuns.push_back(nRun);
                nRun = 0;
            }
        }
        if (nRun > 0) {
            // 20261126 ZJH 整圆：末尾这一串和开头那一串是同一处（全是缺陷点时就是一整圈，不重复加）
            if (bCircle && !vecRuns.empty() && vecFlaw.front() && nRun < nCalipers) {
                vecRuns.front() += nRun;
            } else {
                vecRuns.push_back(nRun);
            }
        }
        int nCount = 0, nLongest = 0, nTotal = 0;
        for (const int nOne : vecRuns) {
            if (nOne >= nMinRun) {
                ++nCount;
                nLongest = std::max(nLongest, nOne);
                nTotal += nOne;
            }
        }
        result.listItems.append(
            {QStringLiteral("maxDev"), dMaxDev, true, QStringLiteral("最大偏差"), QStringLiteral("px")});
        result.listItems.append(
            {QStringLiteral("count"), static_cast<double>(nCount), true, QStringLiteral("缺陷处数"), QString()});
        // 20261126 ZJH 长度按“连着几把 × 相邻两把的间隔”算；缺省不判
        result.listItems.append({QStringLiteral("maxLen"), nLongest * dSpacing, true, QStringLiteral("最长一处"),
                                 QStringLiteral("px"), false});
        result.listItems.append({QStringLiteral("totalLen"), nTotal * dSpacing, true, QStringLiteral("缺陷总长"),
                                 QStringLiteral("px"), false});
        result.listItems.append({QStringLiteral("missing"), static_cast<double>(nMissing), true,
                                 QStringLiteral("没取到边的卡尺"), QString(), false});
        // 20261126 ZJH 图上：缺陷点画红十字（超差的画在边点上，没取到边的画在卡尺中心）
        for (size_t k = 0; k < vecProbes.size(); ++k) {
            if (vecFlaw[k]) {
                result.listGraphics.append(flawMark(vecProbes[k].bFound ? vecProbes[k].ptEdge : vecProbes[k].ptAt));
            }
        }
        return result;  // 20261126 ZJH 成功（有没有缺陷由判定按最大偏差、处数判）
    });
}

// ================================================================ 划痕

// 20261126 ZJH 参数声明
QList<ParamDecl> ScratchTool::params() const {
    QList<ParamDecl> listDecls = regionParamDecls();
    listDecls << choiceDecl(QStringLiteral("what"), QStringLiteral("找什么"),
                            QStringLiteral("暗划痕：比周围暗的细线；亮划痕：比周围亮的细线"), QStringLiteral("dark"),
                            {QStringLiteral("dark"), QStringLiteral("light")},
                            {QStringLiteral("暗划痕"), QStringLiteral("亮划痕")})
              << numberDecl(QStringLiteral("lineWidth"), QStringLiteral("最宽"),
                            QStringLiteral("划痕最宽有多宽；比它宽很多的条（不是划痕）不找"), QStringLiteral("px"), 5,
                            1, 60)
              << numberDecl(QStringLiteral("contrast"), QStringLiteral("对比度"),
                            QStringLiteral("划痕和周围至少差多少灰度才算；浅的划痕要调低，纹理、噪点多要调高"),
                            QString(), 20, 1, 255)
              << numberDecl(QStringLiteral("minLen"), QStringLiteral("最短"),
                            QStringLiteral("比它短的不算（噪点、小脏点）"), QStringLiteral("px"), 20, 1, 100000);
    return listDecls;
}

// 20261126 ZJH 输出项
QList<ItemDecl> ScratchTool::items() const {
    return {{QStringLiteral("count"), QStringLiteral("条数"), QString()},
            {QStringLiteral("maxLen"), QStringLiteral("最长一条"), QStringLiteral("px")},
            {QStringLiteral("totalLen"), QStringLiteral("总长度"), QStringLiteral("px")}};
}

// 20261126 ZJH 跟随：区域中心和方向
FrameKeys ScratchTool::frameKeys() const {
    return regionFrameKeys();
}

// 20261126 ZJH 运行
ToolResult ScratchTool::run(const ToolContext& ctx, const ParamSet& params) {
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
        // 20261126 ZJH 按“最宽多宽、差多少灰度”算线检测的平滑和高低门槛（HALCON 例程里的算法：
        // 线宽决定平滑，门槛是这种宽度、这种对比度的线在二阶导数上的响应；低门槛取高门槛的三分之一）
        const double dHalf = std::max(0.5, params.number(QStringLiteral("lineWidth"), 5) / 2);
        const double dContrast = params.number(QStringLiteral("contrast"), 20);
        // 20261126 ZJH 评审改：「最宽」填得很小时平滑不到 0.4，线检测会出错：最小按 0.4 算
        const double dSigma = std::max(0.4, dHalf / std::sqrt(3.0));
        const double dResponse = std::abs(-2 * dHalf / (std::sqrt(2 * std::numbers::pi) * dSigma * dSigma * dSigma) *
                                          std::exp(-0.5 * (dHalf / dSigma) * (dHalf / dSigma)));
        const double dHigh = dContrast * dResponse;
        const double dLow = dHigh / 3;
        const bool bLight = params.text(QStringLiteral("what"), QStringLiteral("dark")) == QStringLiteral("light");
        const HXLDCont hoLines = hoImage.ReduceDomain(hoRegion).LinesGauss(
            dSigma, dLow, dHigh, bLight ? "light" : "dark", "false", "bar-shaped", "true");
        const double dMinLen = params.number(QStringLiteral("minLen"), 20);
        const Hlong nFound = hoLines.CountObj();
        int nCount = 0;
        double dMaxLen = 0, dTotal = 0;
        for (Hlong i = 1; i <= nFound; ++i) {
            // 20261126 ZJH 整拍到点了：不再往下数
            if (ctx.deadline.expired()) {
                return ToolResult::failure(tool_status::s_nTimeout, QStringLiteral("整拍超时"));
            }
            const HXLDCont hoOne = hoLines.SelectObj(i);
            const double dLen = hoOne.LengthXld()[0].D();
            // 20261126 ZJH 太短的不算
            if (dLen < dMinLen) {
                continue;
            }
            ++nCount;
            dMaxLen = std::max(dMaxLen, dLen);
            dTotal += dLen;
            // 20261126 ZJH 图上画这条划痕的走向（最多画 s_nMaxDrawn 条）
            if (nCount <= s_nMaxDrawn) {
                HTuple htR, htC;
                hoOne.GetContourXld(&htR, &htC);
                Graphic line;
                line.eKind = Graphic::Kind::Polyline;
                for (Hlong k = 0; k < htR.Length(); ++k) {
                    line.listPoints.append(QPointF(htC[k].D(), htR[k].D()));
                }
                result.listGraphics.append(line);
            }
        }
        result.listItems.append(
            {QStringLiteral("count"), static_cast<double>(nCount), true, QStringLiteral("条数"), QString()});
        result.listItems.append(
            {QStringLiteral("maxLen"), dMaxLen, true, QStringLiteral("最长一条"), QStringLiteral("px")});
        result.listItems.append(
            {QStringLiteral("totalLen"), dTotal, true, QStringLiteral("总长度"), QStringLiteral("px"), false});
        return result;  // 20261126 ZJH 成功（没有划痕也算成功，条数 0）
    });
}

}  // namespace gw
