// 20261127 ZJH 找椭圆实现
#include "EllipseTool.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "HalconGuard.h"
#include "HalconSupport.h"

namespace gw {

using namespace HalconCpp;

namespace {

constexpr double s_dDegToRad = std::numbers::pi / 180.0;  // 20261127 ZJH 度转弧度
constexpr int s_nOutlinePoints = 72;                      // 20261127 ZJH 图上的椭圆用多少个点连成

// 20261127 ZJH 方向单位向量（y 向下时逆时针为正）
QPointF dirOf(double dAngleDeg) {
    return {std::cos(dAngleDeg * s_dDegToRad), -std::sin(dAngleDeg * s_dDegToRad)};
}

// 20261127 ZJH 一个数字参数声明
// 参数: strKey - 键; strLabel - 名字; strTip - 悬停说明; strUnit - 单位; dDef / dMin / dMax - 缺省和范围;
//       bInteger - 整数; bAdvanced - 放更多参数里
ParamDecl numberDecl(const QString& strKey, const QString& strLabel, const QString& strTip, const QString& strUnit,
                     double dDef, double dMin, double dMax, bool bInteger = false, bool bAdvanced = false) {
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
    return decl;
}

// 20261127 ZJH 图上拖的几何参数（右栏不出格子）
ParamDecl geometryDecl(const QString& strKey, const QString& strLabel, const QString& strTip, double dDef) {
    ParamDecl decl = numberDecl(strKey, strLabel, strTip, QStringLiteral("px"), dDef, 0, 0);
    decl.eKind = ParamKind::Geometry;
    return decl;
}

// 20261127 ZJH 一个选项参数
ParamDecl choiceDecl(const QString& strKey, const QString& strLabel, const QString& strTip, const QString& strDef,
                     const QStringList& listOptions, const QStringList& listLabels, bool bAdvanced = false) {
    ParamDecl decl;
    decl.strKey = strKey;
    decl.strLabel = strLabel;
    decl.strTip = strTip;
    decl.eKind = ParamKind::Choice;
    decl.def = JsonNode::string(strDef);
    decl.listOptions = listOptions;
    decl.listOptionLabels = listLabels;
    decl.bAdvanced = bAdvanced;
    return decl;
}

// 20261127 ZJH 按取边规则在一把卡尺上挑一条合乎极性的边：最强、从里往外第一条、最后一条；没有返回 −1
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

}  // namespace

// 20261127 ZJH 参数声明
QList<ParamDecl> EllipseTool::params() const {
    return {
        {QStringLiteral("frame"),
         QStringLiteral("跟随"),
         QStringLiteral("圆环跟着哪个定位工具走（自动定，不用改）"),
         QString(),
         ParamKind::Geometry,
         JsonNode::string(QStringLiteral("image")),
         0,
         0,
         {}},
        geometryDecl(QStringLiteral("cx"), QStringLiteral("中心 X"), QStringLiteral("圆环中心"), 450),
        geometryDecl(QStringLiteral("cy"), QStringLiteral("中心 Y"), QStringLiteral("圆环中心"), 290),
        numberDecl(QStringLiteral("rIn"), QStringLiteral("内半径"),
                   QStringLiteral("圆环内圈：要比椭圆最扁的地方（短半轴）小，椭圆的整条边才都落在内外圈之间"),
                   QStringLiteral("px"), 30, 1, 5000),
        numberDecl(QStringLiteral("rOut"), QStringLiteral("外半径"),
                   QStringLiteral("圆环外圈：要比椭圆最长的地方（长半轴）大"), QStringLiteral("px"), 90, 2, 5000),
        choiceDecl(QStringLiteral("polarity"), QStringLiteral("极性"),
                   QStringLiteral("从中心往外看边是由暗变亮（暗孔）还是由亮变暗（亮件）；都行 = 不管"),
                   QStringLiteral("any"), {QStringLiteral("light"), QStringLiteral("dark"), QStringLiteral("any")},
                   {QStringLiteral("由暗变亮（暗孔）"), QStringLiteral("由亮变暗（亮件）"), QStringLiteral("都行")}),
        choiceDecl(
            QStringLiteral("edgeSelect"), QStringLiteral("取哪条边"),
            QStringLiteral("每把卡尺上取最强的边、从里往外的第一条、最后一条（圆环里有两圈边时选第一条 / 最后一条）"),
            QStringLiteral("strongest"), {QStringLiteral("strongest"), QStringLiteral("first"), QStringLiteral("last")},
            {QStringLiteral("最强"), QStringLiteral("第一条"), QStringLiteral("最后一条")}),
        numberDecl(QStringLiteral("calipers"), QStringLiteral("卡尺数"),
                   QStringLiteral("一圈放几把卡尺：椭圆比圆多两个要定的数，卡尺要比找圆多放一些"), QString(), 48, 8,
                   720, true),
        numberDecl(QStringLiteral("width"), QStringLiteral("卡尺宽度"),
                   QStringLiteral("每把卡尺的横向宽度；边是弯的，卡尺越宽量出的边越往里偏"), QStringLiteral("px"), 3, 1,
                   200),
        numberDecl(QStringLiteral("threshold"), QStringLiteral("边强度"), QStringLiteral("灰度变化小于它的不算边"),
                   QString(), 20, 1, 255),
        numberDecl(QStringLiteral("sigma"), QStringLiteral("平滑"), QStringLiteral("找边前的平滑程度"),
                   QStringLiteral("px"), 1.0, 0.4, 25),
        choiceDecl(
            QStringLiteral("fitMode"), QStringLiteral("剔除离群点"),
            QStringLiteral("拟合时怎么对待离得远的边点（毛刺、脏点）：稳健 = 剔除；较稳健 = 压低权重；不剔除 = 全算"),
            QStringLiteral("tukey"), {QStringLiteral("tukey"), QStringLiteral("huber"), QStringLiteral("none")},
            {QStringLiteral("稳健"), QStringLiteral("较稳健"), QStringLiteral("不剔除")}, true),
        numberDecl(QStringLiteral("minPoints"), QStringLiteral("最少边点"),
                   QStringLiteral("取到的边点少于它就算没找到；0 = 自动（卡尺数的一半，至少 6）"), QString(), 0, 0, 720,
                   true, true),
    };
}

// 20261127 ZJH 输出项
QList<ItemDecl> EllipseTool::items() const {
    return {{QStringLiteral("major"), QStringLiteral("长轴"), QStringLiteral("px")},
            {QStringLiteral("minor"), QStringLiteral("短轴"), QStringLiteral("px")},
            {QStringLiteral("centerX"), QStringLiteral("中心 X"), QStringLiteral("px.x")},
            {QStringLiteral("centerY"), QStringLiteral("中心 Y"), QStringLiteral("px.y")},
            {QStringLiteral("angle"), QStringLiteral("角度"), QStringLiteral("°")},
            {QStringLiteral("ratio"), QStringLiteral("短轴比长轴"), QString()},
            {QStringLiteral("maxDev"), QStringLiteral("最大偏差"), QStringLiteral("px")},
            {QStringLiteral("rms"), QStringLiteral("拟合残差"), QStringLiteral("px")},
            {QStringLiteral("points"), QStringLiteral("边点数"), QString()}};
}

// 20261127 ZJH 运行
ToolResult EllipseTool::run(const ToolContext& ctx, const ParamSet& params) {
    return guardedHalcon([&]() -> ToolResult {
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult result;
        // 20261127 ZJH 没图
        if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
            return result;
        }
        // 20261127 ZJH 圆环中心在这一件上的位置（跟随定位时按定位结果换算）
        const PlacedPoint ptC = toImage(framePose(ctx, params), params.number("cx"), params.number("cy"));
        const QPointF ptRing(ptC.dX, ptC.dY);
        const double dRIn = params.number(QStringLiteral("rIn"), 30);
        const double dROut = params.number(QStringLiteral("rOut"), 90);
        // 20261127 ZJH 内外圈不对
        if (!(dROut > dRIn + 1)) {
            return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("外半径要比内半径大"));
        }
        const double dSigma = params.number(QStringLiteral("sigma"), 1.0);
        // 20261127 ZJH 选项值不认识：明确说
        if (const QString strBad = badChoice(params, this->params()); !strBad.isEmpty()) {
            return ToolResult::failure(tool_status::s_nCalcFailed, strBad);
        }
        // 20261127 ZJH 平滑比卡尺半长（圆环宽的一半）的一半还大，一条边都量不出来：用本工具的叫法说（评审改）
        if (dSigma > 0.5 * (dROut - dRIn) / 2) {
            return ToolResult::failure(
                tool_status::s_nCalcFailed,
                QStringLiteral("平滑 %1 太大，不能超过圆环宽度的一半（%2）的一半").arg(dSigma).arg((dROut - dRIn) / 2));
        }
        const int nCalipers = std::max(8, static_cast<int>(params.number(QStringLiteral("calipers"), 48)));
        const QString strPolarity = params.text(QStringLiteral("polarity"), QStringLiteral("any"));
        const QString strSelect = params.text(QStringLiteral("edgeSelect"), QStringLiteral("strongest"));
        HTuple htRows, htCols;  // 20261127 ZJH 取到的边点（按一圈的顺序）
        int nOutside = 0;       // 20261127 ZJH 出图的卡尺（跳过不量）
        // 20261127 ZJH 一圈卡尺，都从里往外量，卡尺中心在内外圈中间
        for (int i = 0; i < nCalipers; ++i) {
            const double dPhi = 360.0 * i / nCalipers;
            const QPointF ptCal = ptRing + dirOf(dPhi) * ((dRIn + dROut) / 2);
            CaliperScan scan;
            // 20261127 ZJH 这一把出图：跳过，接着量别的（和找圆一样，件稍偏时整个工具不至于失败）
            if (!scanCaliper(hoImage, nWidth, nHeight, ptCal.x(), ptCal.y(), dPhi, (dROut - dRIn) / 2,
                             params.number(QStringLiteral("width"), 3) / 2, dSigma,
                             params.number(QStringLiteral("threshold"), 20), scan)) {
                ++nOutside;
                continue;
            }
            const int nEdge = pickEdge(scan, strPolarity, strSelect);
            if (nEdge >= 0) {
                htRows.Append(scan.listEdges[nEdge].dY);
                htCols.Append(scan.listEdges[nEdge].dX);
            }
        }
        // 20261127 ZJH 整个圆环都在图外
        if (nOutside == nCalipers) {
            return ToolResult::failure(tool_status::s_nOutOfImage, QStringLiteral("圆环跑到图外面了"));
        }
        // 20261127 ZJH 点太少拟合不了（椭圆有 5 个要定的数，再少也得 6 个点）
        const int nMinPoints = static_cast<int>(params.number(QStringLiteral("minPoints")));
        const Hlong nNeed = nMinPoints > 0 ? std::max(6, nMinPoints) : std::max<Hlong>(6, nCalipers / 2);
        if (htRows.Length() < nNeed) {
            return ToolResult::failure(
                tool_status::s_nNotFound,
                QStringLiteral("取到的边太少（%1/%4，要 %2 个%3），不够拟合椭圆")
                    .arg(htRows.Length())
                    .arg(nNeed)
                    .arg(nOutside > 0 ? QStringLiteral("；%1 把卡尺在图外").arg(nOutside) : QString())
                    .arg(nCalipers));
        }
        HXLDCont hoContour;
        hoContour.GenContourPolygonXld(htRows, htCols);
        double dRow = 0, dCol = 0, dPhi = 0, dRa = 0, dRb = 0, dStart = 0, dEnd = 0;
        HString hsOrder;
        // 20261127 ZJH 几何拟合：稳健（Tukey，剔除离群点）/ 较稳健（Huber）/ 不剔除
        const QString strFit = params.text(QStringLiteral("fitMode"), QStringLiteral("tukey"));
        const char* pAlgo = strFit == QStringLiteral("huber")
                                ? "geohuber"
                                : (strFit == QStringLiteral("none") ? "geometric" : "geotukey");
        hoContour.FitEllipseContourXld(pAlgo, -1, 0, 0, 200, 3, 2, &dRow, &dCol, &dPhi, &dRa, &dRb, &dStart, &dEnd,
                                       &hsOrder);
        // 20261127 ZJH HALCON 没说哪个是长半轴：大的当长半轴，换了的话长轴方向转 90°
        if (dRb > dRa) {
            std::swap(dRa, dRb);
            dPhi += std::numbers::pi / 2;
        }
        const QPointF ptCenter(dCol, dRow);
        // 20261127 ZJH 拟合出来的不像话（取到了别的边，点凑不成一个椭圆）：中心跑出了圆环外圈，或者比外圈大出一倍
        // 20261127 ZJH 评审改：五个量有一个不是正常的数也算（NaN 和谁比都是假，不单独查会漏过去）
        const bool bFinite = std::isfinite(dRow) && std::isfinite(dCol) && std::isfinite(dPhi) && std::isfinite(dRa) &&
                             std::isfinite(dRb);
        if (!bFinite || !(dRb > 0.5) || dRa > 2 * dROut ||
            std::hypot(ptCenter.x() - ptRing.x(), ptCenter.y() - ptRing.y()) > dROut) {
            return ToolResult::failure(
                tool_status::s_nNotFound,
                QStringLiteral(
                    "取到的边点凑不成一个椭圆（多半取到了别的边）；看看「取哪条边」「极性」，或者把圆环收窄一点"));
        }
        // 20261127 ZJH 长轴方向的单位向量和它的法向（HALCON 的角度是弧度，逆时针为正，和这里的约定一样）
        const QPointF ptAxis(std::cos(dPhi), -std::sin(dPhi));
        const QPointF ptAcross(std::sin(dPhi), std::cos(dPhi));
        // 20261127 ZJH 每个边点离椭圆多远：到椭圆上最近的那一点的距离（评审改：原来是沿中心方向量的，椭圆越扁
        // 高估得越多）。最大偏差 = 最远的那个；拟合残差 = 均方根 = √(平均² + 标准差²)
        double dMinDist = 0, dMaxDev = 0, dAvgDist = 0, dSigmaDist = 0;
        hoContour.DistEllipseContourXld("geometric", -1, 0, dRow, dCol, dPhi, dRa, dRb, &dMinDist, &dMaxDev, &dAvgDist,
                                        &dSigmaDist);
        const double dRms = std::sqrt(dAvgDist * dAvgDist + dSigmaDist * dSigmaDist);
        // 20261127 ZJH 长轴方向，归到 (−90, 90]（remainder 给的是 [−90, 90]，把 −90 那一头挪到 90）
        double dAngle = std::remainder(dPhi / s_dDegToRad, 180.0);
        if (dAngle <= -90) {
            dAngle += 180;
        }
        result.listItems = {
            {QStringLiteral("major"), 2 * dRa, true, QStringLiteral("长轴"), QStringLiteral("px")},
            {QStringLiteral("minor"), 2 * dRb, true, QStringLiteral("短轴"), QStringLiteral("px")},
            {QStringLiteral("centerX"), dCol, true, QStringLiteral("中心 X"), QStringLiteral("px.x")},
            {QStringLiteral("centerY"), dRow, true, QStringLiteral("中心 Y"), QStringLiteral("px.y")},
            // 20261127 ZJH 以下缺省不判（判定表里打勾才判）。长短轴差不多时角度没有意义，所以角度也不缺省判
            {QStringLiteral("angle"), dAngle, true, QStringLiteral("角度"), QStringLiteral("°"), false},
            {QStringLiteral("ratio"), dRb / dRa, true, QStringLiteral("短轴比长轴"), QString(), false},
            {QStringLiteral("maxDev"), dMaxDev, true, QStringLiteral("最大偏差"), QStringLiteral("px"), false},
            {QStringLiteral("rms"), dRms, true, QStringLiteral("拟合残差"), QStringLiteral("px"), false},
            {QStringLiteral("points"), static_cast<double>(htRows.Length()), true, QStringLiteral("边点数"), QString(),
             false},
        };
        // 20261127 ZJH 图上：椭圆（一圈点连起来，首尾相接）、长轴、中心十字
        Graphic outline;
        outline.eKind = Graphic::Kind::Polyline;
        for (int i = 0; i <= s_nOutlinePoints; ++i) {
            const double dT = 2 * std::numbers::pi * i / s_nOutlinePoints;
            outline.listPoints.append(ptCenter + ptAxis * (dRa * std::cos(dT)) + ptAcross * (dRb * std::sin(dT)));
        }
        Graphic axis;
        axis.eKind = Graphic::Kind::Line;
        axis.pt1 = ptCenter - ptAxis * dRa;
        axis.pt2 = ptCenter + ptAxis * dRa;
        Graphic cross;
        cross.eKind = Graphic::Kind::Cross;
        cross.pt1 = ptCenter;
        cross.dRadius = 6;
        result.listGraphics = {outline, axis, cross};
        // 20261127 ZJH 几何结果：中心；长轴
        result.geo.optPoint = ptCenter;
        result.geo.optLine = QLineF(axis.pt1, axis.pt2);
        return result;  // 20261127 ZJH 成功
    });
}

}  // namespace gw
