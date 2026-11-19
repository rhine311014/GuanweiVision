// 20261119 ZJH 卡尺、找圆、找线实现
#include "MeasureTools.h"

#include <cmath>
#include <numbers>

#include "HalconGuard.h"
#include "HalconSupport.h"

namespace gw {

using namespace HalconCpp;

namespace {

constexpr double s_dDegToRad = std::numbers::pi / 180.0;

// 20261119 ZJH 方向单位向量（y 向下时逆时针为正）
QPointF dirOf(double dAngleDeg) {
    return {std::cos(dAngleDeg * s_dDegToRad), -std::sin(dAngleDeg * s_dDegToRad)};
}
// 20261119 ZJH 方向的法向（向右转 90°）
QPointF normalOf(double dAngleDeg) {
    return {std::sin(dAngleDeg * s_dDegToRad), std::cos(dAngleDeg * s_dDegToRad)};
}

// 20261119 ZJH 最强的一条合乎极性的边；没有返回 −1
int strongestEdge(const CaliperScan& scan, const QString& strPolarity) {
    int nBest = -1;
    for (int i = 0; i < scan.listEdges.size(); ++i) {
        const double dAmp = scan.listEdges[i].dAmp;
        if (polarityAccepts(strPolarity, dAmp) &&
            (nBest < 0 || std::abs(dAmp) > std::abs(scan.listEdges[nBest].dAmp))) {
            nBest = i;
        }
    }
    return nBest;
}

// 20261119 ZJH 最强的边对：light = 亮带（先变亮再变暗），dark = 暗带，any 两种都行
// 打分 = 两条边里较弱那条的幅度 ÷ (1 + 宽度/100)：同样强时窄的优先（避免把整个工件当成一对边）
struct EdgePair {
    int nFirst = -1;
    int nSecond = -1;
    double dScore = -1;
};
EdgePair strongestPair(const CaliperScan& scan, const QString& strPolarity) {
    EdgePair best;
    for (int i = 0; i < scan.listEdges.size(); ++i) {
        for (int k = i + 1; k < scan.listEdges.size(); ++k) {
            const double dA = scan.listEdges[i].dAmp;
            const double dB = scan.listEdges[k].dAmp;
            // 20261119 ZJH 两条边方向必须相反
            if (dA * dB >= 0) {
                continue;
            }
            // 20261119 ZJH 亮带：先升后降；暗带：先降后升
            if ((strPolarity == QStringLiteral("light") && dA < 0) ||
                (strPolarity == QStringLiteral("dark") && dA > 0)) {
                continue;
            }
            const double dWidth = scan.listEdges[k].dPos - scan.listEdges[i].dPos;
            const double dScore = std::min(std::abs(dA), std::abs(dB)) / (1.0 + dWidth / 100.0);
            if (dScore > best.dScore) {
                best = {i, k, dScore};
            }
        }
    }
    return best;
}

// 20261119 ZJH 一条横穿卡尺的短线：标出采用的边
Graphic edgeMark(const EdgePoint& edge, double dAngleDeg, double dHalfWidth) {
    const QPointF ptN = normalOf(dAngleDeg);
    Graphic graphic;
    graphic.eKind = Graphic::Kind::Line;
    graphic.pt1 = QPointF(edge.dX, edge.dY) - ptN * (dHalfWidth + 4);
    graphic.pt2 = QPointF(edge.dX, edge.dY) + ptN * (dHalfWidth + 4);
    return graphic;
}

// 20261119 ZJH 极性选项（卡尺、找线：单边的方向；边对：亮带 / 暗带）
QStringList polarityOptions() {
    return {QStringLiteral("light"), QStringLiteral("dark"), QStringLiteral("any")};
}

}  // namespace

// ================================================================ 卡尺

// 20261119 ZJH 参数声明
QList<ParamDecl> CaliperTool::params() const {
    return {
        {QStringLiteral("frame"),
         QStringLiteral("跟随"),
         QStringLiteral("框跟着哪个定位工具走（自动定，不用改）"),
         QString(),
         ParamKind::Geometry,
         JsonNode::string(QStringLiteral("image")),
         0,
         0,
         {}},
        {QStringLiteral("x"),
         QStringLiteral("中心 X"),
         QStringLiteral("卡尺中心"),
         QStringLiteral("px"),
         ParamKind::Geometry,
         JsonNode::number(450),
         0,
         0,
         {}},
        {QStringLiteral("y"),
         QStringLiteral("中心 Y"),
         QStringLiteral("卡尺中心"),
         QStringLiteral("px"),
         ParamKind::Geometry,
         JsonNode::number(290),
         0,
         0,
         {}},
        {QStringLiteral("angle"),
         QStringLiteral("角度"),
         QStringLiteral("卡尺量的方向，箭头方向"),
         QStringLiteral("°"),
         ParamKind::Number,
         JsonNode::number(0),
         -180,
         180,
         {}},
        {QStringLiteral("halfLen"),
         QStringLiteral("半长"),
         QStringLiteral("卡尺沿量的方向的一半长度"),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(60),
         3,
         5000,
         {}},
        {QStringLiteral("width"),
         QStringLiteral("宽度"),
         QStringLiteral("卡尺横向宽度，越宽越抗噪"),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(10),
         1,
         2000,
         {}},
        {QStringLiteral("mode"),
         QStringLiteral("找什么"),
         QStringLiteral("边对：找一对边量宽度；单边：找一条边量位置"),
         QString(),
         ParamKind::Choice,
         JsonNode::string(QStringLiteral("pair")),
         0,
         0,
         {QStringLiteral("pair"), QStringLiteral("single")},
         {QStringLiteral("边对（量宽度）"), QStringLiteral("单边（量位置）")}},
        {QStringLiteral("polarity"),
         QStringLiteral("极性"),
         QStringLiteral("边对时是亮带还是暗带；单边时沿卡尺方向是由暗变亮还是由亮变暗；都行 = 不管"),
         QString(),
         ParamKind::Choice,
         JsonNode::string(QStringLiteral("light")),
         0,
         0,
         polarityOptions(),
         {QStringLiteral("亮（亮带 / 由暗变亮）"), QStringLiteral("暗（暗带 / 由亮变暗）"), QStringLiteral("都行")}},
        {QStringLiteral("threshold"),
         QStringLiteral("边强度"),
         QStringLiteral("灰度变化小于它的不算边"),
         QString(),
         ParamKind::Number,
         JsonNode::number(20),
         1,
         255,
         {}},
        {QStringLiteral("sigma"),
         QStringLiteral("平滑"),
         QStringLiteral("找边前的平滑程度，噪声大时加大"),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(1.0),
         0.4,
         25,
         {}},
    };
}

// 20261119 ZJH 输出项
QList<ItemDecl> CaliperTool::items() const {
    return {{QStringLiteral("width"), QStringLiteral("宽度"), QStringLiteral("px")},
            {QStringLiteral("position"), QStringLiteral("位置"), QStringLiteral("px")}};
}

// 20261119 ZJH 按钮
QList<ToolAction> CaliperTool::actions() const {
    return {{QStringLiteral("autopair"), QStringLiteral("自动找最强边对"),
             QStringLiteral("在钉住的图上沿卡尺方向扫一遍，把卡尺压到最强的一对边上（按极性找亮带或暗带）")}};
}

// 20261119 ZJH 运行
ToolResult CaliperTool::run(const ToolContext& ctx, const ParamSet& params) {
    return guardedHalcon([&]() -> ToolResult {
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult result;
        // 20261119 ZJH 没图
        if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
            return result;
        }
        const PlacedPoint pt =
            toImage(framePose(ctx, params), params.number("x"), params.number("y"), params.number("angle"));
        const double dHalfLen = params.number(QStringLiteral("halfLen"), 60);
        const double dHalfWidth = params.number(QStringLiteral("width"), 10) / 2.0;
        CaliperScan scan;
        // 20261119 ZJH 卡尺出图
        if (!scanCaliper(hoImage, nWidth, nHeight, pt.dX, pt.dY, pt.dAngleDeg, dHalfLen, dHalfWidth,
                         params.number(QStringLiteral("sigma"), 1.0), params.number(QStringLiteral("threshold"), 20),
                         scan)) {
            return ToolResult::failure(tool_status::s_nOutOfImage, QStringLiteral("卡尺跑到图外面了"));
        }
        result.listProfile = scan.listProfile;
        for (const EdgePoint& edge : scan.listEdges) {
            result.listEdgeCandidates.append(edge.dPos);
        }
        const QString strPolarity = params.text(QStringLiteral("polarity"), QStringLiteral("light"));
        // 20261119 ZJH 单边：最强的一条，量它离卡尺中心的位置
        if (params.text(QStringLiteral("mode")) == QStringLiteral("single")) {
            const int nEdge = strongestEdge(scan, strPolarity);
            if (nEdge < 0) {
                result.nStatus = tool_status::s_nNotFound;
                result.strReason = QStringLiteral("没找到边");
                return result;
            }
            const EdgePoint& edge = scan.listEdges[nEdge];
            result.listEdgeChosen.append(edge.dPos);
            result.listItems.append(
                {QStringLiteral("position"), edge.dPos - dHalfLen, true, QStringLiteral("位置"), QStringLiteral("px")});
            result.listGraphics.append(edgeMark(edge, pt.dAngleDeg, dHalfWidth));
            return result;
        }
        // 20261119 ZJH 边对：最强的一对，量宽度
        const EdgePair pair = strongestPair(scan, strPolarity);
        if (pair.nFirst < 0) {
            result.nStatus = tool_status::s_nNotFound;
            result.strReason = QStringLiteral("没找到边对");
            return result;
        }
        const EdgePoint& edgeA = scan.listEdges[pair.nFirst];
        const EdgePoint& edgeB = scan.listEdges[pair.nSecond];
        result.listEdgeChosen = {edgeA.dPos, edgeB.dPos};
        result.listItems.append(
            {QStringLiteral("width"), edgeB.dPos - edgeA.dPos, true, QStringLiteral("宽度"), QStringLiteral("px")});
        result.listItems.append({QStringLiteral("position"), (edgeA.dPos + edgeB.dPos) / 2.0 - dHalfLen, true,
                                 QStringLiteral("位置"), QStringLiteral("px")});
        result.listGraphics.append(edgeMark(edgeA, pt.dAngleDeg, dHalfWidth));
        result.listGraphics.append(edgeMark(edgeB, pt.dAngleDeg, dHalfWidth));
        return result;
    });
}

// 20261119 ZJH 自动找最强边对
ToolResult CaliperTool::doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                                 const QList<QList<ToolRun>>&) {
    // 20261119 ZJH 不认识的按钮
    if (strKey != QStringLiteral("autopair")) {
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
        const std::optional<Pose2D> pose = framePose(ctx, params);
        const PlacedPoint pt = toImage(pose, params.number("x"), params.number("y"), params.number("angle"));
        const QPointF ptU = dirOf(pt.dAngleDeg);     // 20261119 ZJH 量的方向
        const QPointF ptV = normalOf(pt.dAngleDeg);  // 20261119 ZJH 扫的方向
        const QString strPolarity = params.text(QStringLiteral("polarity"), QStringLiteral("light"));
        const double dSigma = params.number(QStringLiteral("sigma"), 1.0);
        const double dThreshold = params.number(QStringLiteral("threshold"), 20);
        double dBestScore = -1;                            // 20261119 ZJH 最好的边对得分
        QPointF ptBestCenter;                              // 20261119 ZJH 最好的边对中点
        double dBestWidth = 0;                             // 20261119 ZJH 最好的边对宽度
        const double dSpan = std::hypot(nWidth, nHeight);  // 20261119 ZJH 扫描范围：整幅图
        // 20261119 ZJH 每隔 8 像素一条扫描线，横跨整幅图
        for (double dOffset = -dSpan; dOffset <= dSpan; dOffset += 8) {
            const QPointF ptBase = QPointF(pt.dX, pt.dY) + ptV * dOffset;
            // 20261119 ZJH 求这条线在图里的一段：t 的范围
            double dTMin = -1e9, dTMax = 1e9;
            const auto clip = [&](double dP, double dD, double dLo, double dHi) {
                if (std::abs(dD) < 1e-9) {
                    if (dP < dLo || dP > dHi) {
                        dTMin = 1, dTMax = 0;  // 20261119 ZJH 整条线在图外
                    }
                    return;
                }
                double dT1 = (dLo - dP) / dD, dT2 = (dHi - dP) / dD;
                if (dT1 > dT2) {
                    std::swap(dT1, dT2);
                }
                dTMin = std::max(dTMin, dT1);
                dTMax = std::min(dTMax, dT2);
            };
            const double dMargin = 4;  // 20261119 ZJH 离图边留几像素
            clip(ptBase.x(), ptU.x(), dMargin, nWidth - 1 - dMargin);
            clip(ptBase.y(), ptU.y(), dMargin, nHeight - 1 - dMargin);
            // 20261119 ZJH 太短不扫
            if (dTMax - dTMin < 40) {
                continue;
            }
            const QPointF ptMid = ptBase + ptU * ((dTMin + dTMax) / 2);
            CaliperScan scan;
            if (!scanCaliper(hoImage, nWidth, nHeight, ptMid.x(), ptMid.y(), pt.dAngleDeg, (dTMax - dTMin) / 2 - 2, 2,
                             dSigma, dThreshold, scan)) {
                continue;
            }
            const EdgePair pair = strongestPair(scan, strPolarity);
            // 20261119 ZJH 更好的边对；同分时取离原来卡尺近的
            if (pair.nFirst >= 0 && pair.dScore > dBestScore + 1e-6) {
                const EdgePoint& edgeA = scan.listEdges[pair.nFirst];
                const EdgePoint& edgeB = scan.listEdges[pair.nSecond];
                dBestScore = pair.dScore;
                ptBestCenter = QPointF((edgeA.dX + edgeB.dX) / 2, (edgeA.dY + edgeB.dY) / 2);
                dBestWidth = edgeB.dPos - edgeA.dPos;
            }
        }
        // 20261119 ZJH 整幅图都没有合乎极性的边对
        if (dBestScore < 0) {
            return ToolResult::failure(tool_status::s_nNotFound, QStringLiteral("图上没找到合乎极性的边对"));
        }
        const PlacedPoint ptLocal = fromImage(pose, ptBestCenter.x(), ptBestCenter.y(), pt.dAngleDeg);
        params.set(QStringLiteral("x"), JsonNode::number(ptLocal.dX));
        params.set(QStringLiteral("y"), JsonNode::number(ptLocal.dY));
        params.set(QStringLiteral("halfLen"),
                   JsonNode::number(std::ceil(dBestWidth / 2 + 15)));  // 20261119 ZJH 两边各留 15 像素
        params.set(QStringLiteral("mode"), JsonNode::string(QStringLiteral("pair")));
        return run(ctx, params);
    });
}

// ================================================================ 找圆

// 20261119 ZJH 参数声明
QList<ParamDecl> CircleTool::params() const {
    return {
        {QStringLiteral("frame"),
         QStringLiteral("跟随"),
         QStringLiteral("框跟着哪个定位工具走（自动定，不用改）"),
         QString(),
         ParamKind::Geometry,
         JsonNode::string(QStringLiteral("image")),
         0,
         0,
         {}},
        {QStringLiteral("cx"),
         QStringLiteral("圆心 X"),
         QStringLiteral("圆环中心"),
         QStringLiteral("px"),
         ParamKind::Geometry,
         JsonNode::number(450),
         0,
         0,
         {}},
        {QStringLiteral("cy"),
         QStringLiteral("圆心 Y"),
         QStringLiteral("圆环中心"),
         QStringLiteral("px"),
         ParamKind::Geometry,
         JsonNode::number(290),
         0,
         0,
         {}},
        {QStringLiteral("rIn"),
         QStringLiteral("内半径"),
         QStringLiteral("圆环内圈，圆的边要落在内外圈之间"),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(30),
         1,
         5000,
         {}},
        {QStringLiteral("rOut"),
         QStringLiteral("外半径"),
         QStringLiteral("圆环外圈"),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(50),
         2,
         5000,
         {}},
        {QStringLiteral("polarity"),
         QStringLiteral("极性"),
         QStringLiteral("从圆心往外看边是由暗变亮（暗孔）还是由亮变暗（亮柱）；都行 = 不管"),
         QString(),
         ParamKind::Choice,
         JsonNode::string(QStringLiteral("any")),
         0,
         0,
         polarityOptions(),
         {QStringLiteral("由暗变亮（暗孔）"), QStringLiteral("由亮变暗（亮柱）"), QStringLiteral("都行")}},
        {QStringLiteral("calipers"),
         QStringLiteral("卡尺数"),
         QStringLiteral("一圈放几把卡尺"),
         QString(),
         ParamKind::Integer,
         JsonNode::number(36),
         3,
         360,
         {}},
        {QStringLiteral("width"),
         QStringLiteral("卡尺宽度"),
         QStringLiteral("每把卡尺的横向宽度；圆边是弯的，卡尺越宽量出的边越往里偏，小孔用窄卡尺"),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(2),
         1,
         200,
         {}},
        {QStringLiteral("threshold"),
         QStringLiteral("边强度"),
         QStringLiteral("灰度变化小于它的不算边"),
         QString(),
         ParamKind::Number,
         JsonNode::number(20),
         1,
         255,
         {}},
        {QStringLiteral("sigma"),
         QStringLiteral("平滑"),
         QStringLiteral("找边前的平滑程度"),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(1.0),
         0.4,
         25,
         {}},
    };
}

// 20261119 ZJH 输出项
QList<ItemDecl> CircleTool::items() const {
    return {{QStringLiteral("diameter"), QStringLiteral("直径"), QStringLiteral("px")},
            {QStringLiteral("centerX"), QStringLiteral("圆心 X"), QStringLiteral("px.x")},
            {QStringLiteral("centerY"), QStringLiteral("圆心 Y"), QStringLiteral("px.y")},
            {QStringLiteral("roundness"), QStringLiteral("圆度"), QStringLiteral("px")}};
}

// 20261119 ZJH 按钮
QList<ToolAction> CircleTool::actions() const {
    return {
        {QStringLiteral("snap"), QStringLiteral("套到孔上"), QStringLiteral("在圆环附近找最明显的圆，把圆环套上去")}};
}

// 20261119 ZJH 运行
ToolResult CircleTool::run(const ToolContext& ctx, const ParamSet& params) {
    return guardedHalcon([&]() -> ToolResult {
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult result;
        // 20261119 ZJH 没图
        if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
            return result;
        }
        const PlacedPoint ptC = toImage(framePose(ctx, params), params.number("cx"), params.number("cy"));
        const double dRIn = params.number(QStringLiteral("rIn"), 30);
        const double dROut = params.number(QStringLiteral("rOut"), 50);
        // 20261119 ZJH 内外圈不对
        if (!(dROut > dRIn + 1)) {
            return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("外半径要比内半径大"));
        }
        const int nCalipers = static_cast<int>(params.number(QStringLiteral("calipers"), 36));
        const QString strPolarity = params.text(QStringLiteral("polarity"), QStringLiteral("any"));
        HTuple htRows, htCols;  // 20261119 ZJH 边点
        // 20261119 ZJH 一圈卡尺，方向朝外
        for (int i = 0; i < nCalipers; ++i) {
            const double dPhi = 360.0 * i / nCalipers;
            const QPointF ptCal = QPointF(ptC.dX, ptC.dY) + dirOf(dPhi) * ((dRIn + dROut) / 2);
            CaliperScan scan;
            if (!scanCaliper(hoImage, nWidth, nHeight, ptCal.x(), ptCal.y(), dPhi, (dROut - dRIn) / 2,
                             params.number(QStringLiteral("width"), 2) / 2, params.number(QStringLiteral("sigma"), 1.0),
                             params.number(QStringLiteral("threshold"), 20), scan)) {
                return ToolResult::failure(tool_status::s_nOutOfImage, QStringLiteral("圆环跑到图外面了"));
            }
            const int nEdge = strongestEdge(scan, strPolarity);
            if (nEdge >= 0) {
                htRows.Append(scan.listEdges[nEdge].dY);
                htCols.Append(scan.listEdges[nEdge].dX);
            }
        }
        // 20261119 ZJH 点太少拟合不了
        if (htRows.Length() < std::max<Hlong>(3, nCalipers / 2)) {
            return ToolResult::failure(tool_status::s_nNotFound,
                                       QStringLiteral("只找到 %1 个边点，不够拟合圆").arg(htRows.Length()));
        }
        HXLDCont hoContour;
        hoContour.GenContourPolygonXld(htRows, htCols);
        double dRow = 0, dCol = 0, dRadius = 0, dStart = 0, dEnd = 0;
        HString hsOrder;
        // 20261119 ZJH 几何 Tukey 加权拟合，自动剔除离群点
        hoContour.FitCircleContourXld("geotukey", -1, 0, 0, 3, 2, &dRow, &dCol, &dRadius, &dStart, &dEnd, &hsOrder);
        double dMin = 1e18, dMax = -1e18;  // 20261119 ZJH 边点到圆心距离的最小、最大
        for (Hlong i = 0; i < htRows.Length(); ++i) {
            const double dDist = std::hypot(htRows[i].D() - dRow, htCols[i].D() - dCol);
            dMin = std::min(dMin, dDist);
            dMax = std::max(dMax, dDist);
        }
        result.listItems = {
            {QStringLiteral("diameter"), 2 * dRadius, true, QStringLiteral("直径"), QStringLiteral("px")},
            {QStringLiteral("centerX"), dCol, true, QStringLiteral("圆心 X"), QStringLiteral("px.x")},
            {QStringLiteral("centerY"), dRow, true, QStringLiteral("圆心 Y"), QStringLiteral("px.y")},
            {QStringLiteral("roundness"), dMax - dMin, true, QStringLiteral("圆度"), QStringLiteral("px")},
        };
        Graphic circle;
        circle.eKind = Graphic::Kind::Circle;
        circle.pt1 = QPointF(dCol, dRow);
        circle.dRadius = dRadius;
        Graphic cross;
        cross.eKind = Graphic::Kind::Cross;
        cross.pt1 = circle.pt1;
        cross.dRadius = 6;
        result.listGraphics = {circle, cross};
        return result;
    });
}

// 20261119 ZJH 套到孔上
ToolResult CircleTool::doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                                const QList<QList<ToolRun>>&) {
    // 20261119 ZJH 不认识的按钮
    if (strKey != QStringLiteral("snap")) {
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
        const std::optional<Pose2D> pose = framePose(ctx, params);
        const PlacedPoint ptC = toImage(pose, params.number("cx"), params.number("cy"));
        const double dWindow =
            std::max(100.0, 2 * params.number(QStringLiteral("rOut"), 50));  // 20261119 ZJH 在这么大的圆里找
        HRegion hoWindow;
        hoWindow.GenCircle(ptC.dY, ptC.dX, dWindow);
        const HImage hoReduced = hoImage.ReduceDomain(hoWindow);
        double dBestDist = 1e18;  // 20261119 ZJH 离原圆心最近的候选
        double dRow = 0, dCol = 0, dRadius = 0;
        // 20261119 ZJH 先找暗的圆（孔），再找亮的圆（柱）
        for (const char* pLightDark : {"dark", "light"}) {
            Hlong nUsed = 0;
            const HRegion hoParts = hoReduced.BinaryThreshold("max_separability", pLightDark, &nUsed).Connection();
            const HRegion hoRound =
                hoParts.SelectShape("circularity", "and", 0.75, 1.0).SelectShape("area", "and", 50, 1e9);
            for (Hlong i = 1; i <= hoRound.CountObj(); ++i) {
                double dR = 0, dC = 0, dRad = 0;
                hoRound.SelectObj(i).SmallestCircle(&dR, &dC, &dRad);
                const double dDist = std::hypot(dR - ptC.dY, dC - ptC.dX);
                if (dDist < dBestDist) {
                    dBestDist = dDist;
                    dRow = dR;
                    dCol = dC;
                    dRadius = dRad;
                }
            }
            // 20261119 ZJH 暗的找到了就不再找亮的
            if (dBestDist < 1e17) {
                break;
            }
        }
        // 20261119 ZJH 附近没有圆
        if (dBestDist > 1e17) {
            return ToolResult::failure(tool_status::s_nNotFound, QStringLiteral("圆环附近没找到明显的圆"));
        }
        const double dBand = std::max(6.0, 0.25 * dRadius);  // 20261119 ZJH 圆环宽度的一半
        const PlacedPoint ptLocal = fromImage(pose, dCol, dRow);
        params.set(QStringLiteral("cx"), JsonNode::number(ptLocal.dX));
        params.set(QStringLiteral("cy"), JsonNode::number(ptLocal.dY));
        params.set(QStringLiteral("rIn"), JsonNode::number(std::max(2.0, std::floor(dRadius - dBand))));
        params.set(QStringLiteral("rOut"), JsonNode::number(std::ceil(dRadius + dBand)));
        return run(ctx, params);
    });
}

// ================================================================ 找线

// 20261119 ZJH 参数声明
QList<ParamDecl> LineTool::params() const {
    return {
        {QStringLiteral("frame"),
         QStringLiteral("跟随"),
         QStringLiteral("框跟着哪个定位工具走（自动定，不用改）"),
         QString(),
         ParamKind::Geometry,
         JsonNode::string(QStringLiteral("image")),
         0,
         0,
         {}},
        {QStringLiteral("x"),
         QStringLiteral("中心 X"),
         QStringLiteral("找线区域中心"),
         QStringLiteral("px"),
         ParamKind::Geometry,
         JsonNode::number(450),
         0,
         0,
         {}},
        {QStringLiteral("y"),
         QStringLiteral("中心 Y"),
         QStringLiteral("找线区域中心"),
         QStringLiteral("px"),
         ParamKind::Geometry,
         JsonNode::number(290),
         0,
         0,
         {}},
        {QStringLiteral("angle"),
         QStringLiteral("角度"),
         QStringLiteral("卡尺量的方向（与要找的线大致垂直）"),
         QStringLiteral("°"),
         ParamKind::Number,
         JsonNode::number(90),
         -180,
         180,
         {}},
        {QStringLiteral("halfLen"),
         QStringLiteral("半长"),
         QStringLiteral("每把卡尺沿量的方向的一半长度"),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(30),
         3,
         5000,
         {}},
        {QStringLiteral("length"),
         QStringLiteral("线长"),
         QStringLiteral("沿线方向排卡尺的总长"),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(160),
         4,
         10000,
         {}},
        {QStringLiteral("calipers"),
         QStringLiteral("卡尺数"),
         QStringLiteral("沿线放几把卡尺"),
         QString(),
         ParamKind::Integer,
         JsonNode::number(8),
         2,
         200,
         {}},
        {QStringLiteral("width"),
         QStringLiteral("卡尺宽度"),
         QStringLiteral("每把卡尺的横向宽度"),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(6),
         1,
         200,
         {}},
        {QStringLiteral("polarity"),
         QStringLiteral("极性"),
         QStringLiteral("沿卡尺方向边是由暗变亮还是由亮变暗；都行 = 不管"),
         QString(),
         ParamKind::Choice,
         JsonNode::string(QStringLiteral("any")),
         0,
         0,
         polarityOptions(),
         {QStringLiteral("由暗变亮"), QStringLiteral("由亮变暗"), QStringLiteral("都行")}},
        {QStringLiteral("threshold"),
         QStringLiteral("边强度"),
         QStringLiteral("灰度变化小于它的不算边"),
         QString(),
         ParamKind::Number,
         JsonNode::number(20),
         1,
         255,
         {}},
        {QStringLiteral("sigma"),
         QStringLiteral("平滑"),
         QStringLiteral("找边前的平滑程度"),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(1.0),
         0.4,
         25,
         {}},
    };
}

// 20261119 ZJH 输出项
QList<ItemDecl> LineTool::items() const {
    return {{QStringLiteral("angle"), QStringLiteral("角度"), QStringLiteral("°")},
            {QStringLiteral("distance"), QStringLiteral("到定位点的距离"), QStringLiteral("px")}};
}

// 20261119 ZJH 运行
ToolResult LineTool::run(const ToolContext& ctx, const ParamSet& params) {
    return guardedHalcon([&]() -> ToolResult {
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult result;
        // 20261119 ZJH 没图
        if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
            return result;
        }
        const std::optional<Pose2D> pose = framePose(ctx, params);
        const PlacedPoint pt = toImage(pose, params.number("x"), params.number("y"), params.number("angle"));
        const QPointF ptV = normalOf(pt.dAngleDeg);  // 20261119 ZJH 沿线方向
        const int nCalipers = static_cast<int>(params.number(QStringLiteral("calipers"), 8));
        const double dLength = params.number(QStringLiteral("length"), 160);
        const QString strPolarity = params.text(QStringLiteral("polarity"), QStringLiteral("any"));
        HTuple htRows, htCols;
        // 20261119 ZJH 沿线等距放卡尺
        for (int k = 0; k < nCalipers; ++k) {
            const double dS = -dLength / 2 + dLength * (k + 0.5) / nCalipers;
            const QPointF ptCal = QPointF(pt.dX, pt.dY) + ptV * dS;
            CaliperScan scan;
            if (!scanCaliper(hoImage, nWidth, nHeight, ptCal.x(), ptCal.y(), pt.dAngleDeg,
                             params.number(QStringLiteral("halfLen"), 30),
                             params.number(QStringLiteral("width"), 6) / 2, params.number(QStringLiteral("sigma"), 1.0),
                             params.number(QStringLiteral("threshold"), 20), scan)) {
                return ToolResult::failure(tool_status::s_nOutOfImage, QStringLiteral("找线区域跑到图外面了"));
            }
            const int nEdge = strongestEdge(scan, strPolarity);
            if (nEdge >= 0) {
                htRows.Append(scan.listEdges[nEdge].dY);
                htCols.Append(scan.listEdges[nEdge].dX);
            }
        }
        // 20261119 ZJH 点太少
        if (htRows.Length() < std::max<Hlong>(2, nCalipers / 2)) {
            return ToolResult::failure(tool_status::s_nNotFound,
                                       QStringLiteral("只找到 %1 个边点，不够拟合直线").arg(htRows.Length()));
        }
        HXLDCont hoContour;
        hoContour.GenContourPolygonXld(htRows, htCols);
        double dRb = 0, dCb = 0, dRe = 0, dCe = 0, dNr = 0, dNc = 0, dDist = 0;
        // 20261119 ZJH Tukey 加权拟合直线
        hoContour.FitLineContourXld("tukey", -1, 0, 5, 2, &dRb, &dCb, &dRe, &dCe, &dNr, &dNc, &dDist);
        double dAngle = std::atan2(-(dRe - dRb), dCe - dCb) / s_dDegToRad;  // 20261119 ZJH 线方向角（逆时针为正）
        // 20261119 ZJH 归到 (−90, 90]
        while (dAngle > 90) {
            dAngle -= 180;
        }
        while (dAngle <= -90) {
            dAngle += 180;
        }
        result.listItems.append({QStringLiteral("angle"), dAngle, true, QStringLiteral("角度"), QStringLiteral("°")});
        // 20261119 ZJH 到定位点的距离：跟随定位时才有
        if (pose) {
            const double dD = std::abs(dNr * pose->dY + dNc * pose->dX - dDist);
            result.listItems.append(
                {QStringLiteral("distance"), dD, true, QStringLiteral("到定位点的距离"), QStringLiteral("px")});
        } else {
            result.listItems.append(
                {QStringLiteral("distance"), 0, false, QStringLiteral("到定位点的距离"), QStringLiteral("px")});
        }
        Graphic line;
        line.eKind = Graphic::Kind::Line;
        line.pt1 = QPointF(dCb, dRb);
        line.pt2 = QPointF(dCe, dRe);
        result.listGraphics.append(line);
        return result;
    });
}

}  // namespace gw
