// 20261126 ZJH 多边间距实现
#include "PitchTool.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "HalconGuard.h"
#include "HalconSupport.h"

namespace gw {

using namespace HalconCpp;

namespace {

constexpr double s_dDegToRad = std::numbers::pi / 180.0;  // 20261126 ZJH 度转弧度

// 20261126 ZJH 方向单位向量（y 向下时逆时针为正）
QPointF dirOf(double dAngleDeg) {
    return {std::cos(dAngleDeg * s_dDegToRad), -std::sin(dAngleDeg * s_dDegToRad)};
}
// 20261126 ZJH 方向的法向（向右转 90°）
QPointF normalOf(double dAngleDeg) {
    return {std::sin(dAngleDeg * s_dDegToRad), std::cos(dAngleDeg * s_dDegToRad)};
}

// 20261126 ZJH 一条（亮条或暗条）：两条边在 scan.listEdges 里的序号
struct Stripe {
    int nFirst = -1;   // 20261126 ZJH 沿卡尺方向先碰到的那条边
    int nSecond = -1;  // 20261126 ZJH 后碰到的那条边
};

// 20261126 ZJH 平均、最小、最大
struct Stats {
    double dAvg = 0;
    double dMin = 0;
    double dMax = 0;
};
Stats statsOf(const QList<double>& listValues) {
    Stats stats;
    if (listValues.isEmpty()) {
        return stats;
    }
    double dSum = 0;
    stats.dMin = stats.dMax = listValues.first();
    for (const double dValue : listValues) {
        dSum += dValue;
        stats.dMin = std::min(stats.dMin, dValue);
        stats.dMax = std::max(stats.dMax, dValue);
    }
    stats.dAvg = dSum / static_cast<double>(listValues.size());
    return stats;
}

}  // namespace

// 20261126 ZJH 参数声明
QList<ParamDecl> PitchTool::params() const {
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
         QStringLiteral("卡尺量的方向（图上的箭头）：要横穿那一排引脚、齿，和每一条大致垂直"),
         QStringLiteral("°"),
         ParamKind::Number,
         JsonNode::number(0),
         -180,
         180,
         {}},
        {QStringLiteral("halfLen"),
         QStringLiteral("半长"),
         QStringLiteral("卡尺沿量的方向的一半长度：要把整排都盖住，两头各多留一点"),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(180),
         3,
         10000,
         {}},
        {QStringLiteral("width"),
         QStringLiteral("宽度"),
         QStringLiteral("卡尺的横向宽度：在这么宽里取平均再找边，宽一点更稳，但不要超出每一条的长度"),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(20),
         1,
         2000,
         {}},
        {QStringLiteral("what"),
         QStringLiteral("找什么"),
         QStringLiteral("亮条：暗底上一条条亮的（先变亮再变暗算一条）；暗条：亮底上一条条暗的；"
                        "每条边：不配对，每条边都算，间距是相邻两条边的距离"),
         QString(),
         ParamKind::Choice,
         JsonNode::string(QStringLiteral("light")),
         0,
         0,
         {QStringLiteral("light"), QStringLiteral("dark"), QStringLiteral("edges")},
         {QStringLiteral("亮条"), QStringLiteral("暗条"), QStringLiteral("每条边")}},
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
         QStringLiteral("找边前的平滑程度；条很细、挨得很近时调小，不然相邻的边会糊在一起"),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(1.0),
         0.4,
         25,
         {}},
        {QStringLiteral("minWidth"),
         QStringLiteral("最窄"),
         QStringLiteral("比它窄的条不算（噪点、划痕）；0 = 不限。找每条边时不用"),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(0),
         0,
         10000,
         {},
         {},
         true,
         QStringLiteral("what=light|dark")},
        {QStringLiteral("maxWidth"),
         QStringLiteral("最宽"),
         QStringLiteral("比它宽的条不算（把两条之间的空当、整块底当成了一条）；0 = 不限。找每条边时不用"),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(0),
         0,
         10000,
         {},
         {},
         true,
         QStringLiteral("what=light|dark")},
    };
}

// 20261126 ZJH 输出项
QList<ItemDecl> PitchTool::items() const {
    return {{QStringLiteral("count"), QStringLiteral("个数"), QString()},
            {QStringLiteral("widthAvg"), QStringLiteral("平均宽度"), QStringLiteral("px")},
            {QStringLiteral("widthMin"), QStringLiteral("最小宽度"), QStringLiteral("px")},
            {QStringLiteral("widthMax"), QStringLiteral("最大宽度"), QStringLiteral("px")},
            {QStringLiteral("pitchAvg"), QStringLiteral("平均间距"), QStringLiteral("px")},
            {QStringLiteral("pitchMin"), QStringLiteral("最小间距"), QStringLiteral("px")},
            {QStringLiteral("pitchMax"), QStringLiteral("最大间距"), QStringLiteral("px")}};
}

// 20261126 ZJH 运行
ToolResult PitchTool::run(const ToolContext& ctx, const ParamSet& params) {
    return guardedHalcon([&]() -> ToolResult {
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult result;
        // 20261126 ZJH 没图
        if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
            return result;
        }
        const PlacedPoint pt = toImage(framePose(ctx, params), params.number(QStringLiteral("x")),
                                       params.number(QStringLiteral("y")), params.number(QStringLiteral("angle")));
        const double dHalfLen = params.number(QStringLiteral("halfLen"), 180);
        const double dHalfWidth = params.number(QStringLiteral("width"), 20) / 2.0;
        const double dSigma = params.number(QStringLiteral("sigma"), 1.0);
        const double dThreshold = params.number(QStringLiteral("threshold"), 20);
        // 20261126 ZJH 选项值不认识、平滑比半长的一半还大：明确说
        for (const QString& strBad : {badChoice(params, this->params()), badSigma(dSigma, dHalfLen)}) {
            if (!strBad.isEmpty()) {
                return ToolResult::failure(tool_status::s_nCalcFailed, strBad);
            }
        }
        CaliperScan scan;
        // 20261126 ZJH 卡尺出图
        if (!scanCaliper(hoImage, nWidth, nHeight, pt.dX, pt.dY, pt.dAngleDeg, dHalfLen, dHalfWidth, dSigma, dThreshold,
                         scan)) {
            return ToolResult::failure(tool_status::s_nOutOfImage, QStringLiteral("卡尺跑到图外面了"));
        }
        result.listProfile = scan.listProfile;
        for (const EdgePoint& edge : scan.listEdges) {
            result.listEdgeCandidates.append(edge.dPos);
        }
        const QString strWhat = params.text(QStringLiteral("what"), QStringLiteral("light"));
        const bool bEdges = strWhat == QStringLiteral("edges");  // 20261126 ZJH 不配对，每条边都算
        // 20261126 ZJH 有标定且横竖比例不一样：沿卡尺方向的 1 像素按这个系数换成“平均比例”的像素，
        // 判定按平均比例换毫米时正好是真的毫米数（和测距同一个办法）
        double dAlong = 1;
        if (ctx.calib.isValid() && ctx.calib.dMmPerPxX != ctx.calib.dMmPerPxY) {
            const double dAvg = (ctx.calib.dMmPerPxX + ctx.calib.dMmPerPxY) / 2.0;
            const QPointF ptU = dirOf(pt.dAngleDeg);
            dAlong = std::hypot(ptU.x() * ctx.calib.dMmPerPxX / dAvg, ptU.y() * ctx.calib.dMmPerPxY / dAvg);
        }
        const QPointF ptN = normalOf(pt.dAngleDeg);  // 20261126 ZJH 横向（边的短线沿它画）
        // 20261126 ZJH 图上一条边的短线（和卡尺一样宽）
        const auto edgeMark = [&](const EdgePoint& edge) {
            Graphic line;
            line.eKind = Graphic::Kind::Line;
            line.pt1 = QPointF(edge.dX, edge.dY) - ptN * dHalfWidth;
            line.pt2 = QPointF(edge.dX, edge.dY) + ptN * dHalfWidth;
            return line;
        };
        // 20261126 ZJH 图上一个小十字
        const auto centerMark = [](const QPointF& ptAt) {
            Graphic mark;
            mark.eKind = Graphic::Kind::Cross;
            mark.pt1 = ptAt;
            mark.dRadius = 3;
            return mark;
        };
        // 20261126 ZJH 一项都没量到时各项照样列出来（没算出来），判定里看得到是哪一项
        const auto addItem = [&](const char* pKey, const QString& strLabel, double dValue, bool bValid,
                                 const QString& strUnit, bool bJudge) {
            result.listItems.append({QLatin1String(pKey), dValue, bValid, strLabel, strUnit, bJudge});
        };
        QList<double> listWidths;   // 20261126 ZJH 每一条的宽度
        QList<double> listCenters;  // 20261126 ZJH 每一条的中心（找每条边时是每条边）沿卡尺的位置
        if (bEdges) {
            // 20261126 ZJH 每条边：全算
            for (const EdgePoint& edge : scan.listEdges) {
                listCenters.append(edge.dPos);
                result.listEdgeChosen.append(edge.dPos);
                result.listGraphics.append(edgeMark(edge));
            }
        } else {
            // 20261126 ZJH 亮条：一条变亮的边（幅度为正）紧跟着一条变暗的边；暗条反过来。只配紧挨着的两条边：
            // 亮边后面连着两级台阶往下（亮带 → 件 → 孔）时，亮条到第一级为止，不把后面的也算进来
            const double dOpenSign = strWhat == QStringLiteral("dark") ? -1.0 : 1.0;
            const double dMinWidth = params.number(QStringLiteral("minWidth"), 0);
            const double dMaxWidth = params.number(QStringLiteral("maxWidth"), 0);
            QList<Stripe> listStripes;
            for (int i = 0; i + 1 < scan.listEdges.size(); ++i) {
                const EdgePoint& edgeA = scan.listEdges[i];
                const EdgePoint& edgeB = scan.listEdges[i + 1];
                // 20261126 ZJH 前一条要是开头的方向、后一条要是收尾的方向
                if (edgeA.dAmp * dOpenSign <= 0 || edgeB.dAmp * dOpenSign >= 0) {
                    continue;
                }
                const double dWidth = (edgeB.dPos - edgeA.dPos) * dAlong;
                // 20261126 ZJH 太窄、太宽的不算
                if ((dMinWidth > 0 && dWidth < dMinWidth) || (dMaxWidth > 0 && dWidth > dMaxWidth)) {
                    continue;
                }
                listStripes.append({i, i + 1});
            }
            for (const Stripe& stripe : listStripes) {
                const EdgePoint& edgeA = scan.listEdges[stripe.nFirst];
                const EdgePoint& edgeB = scan.listEdges[stripe.nSecond];
                listWidths.append((edgeB.dPos - edgeA.dPos) * dAlong);
                listCenters.append((edgeA.dPos + edgeB.dPos) / 2);
                result.listEdgeChosen.append(edgeA.dPos);
                result.listEdgeChosen.append(edgeB.dPos);
                result.listGraphics.append(edgeMark(edgeA));
                result.listGraphics.append(edgeMark(edgeB));
                result.listGraphics.append(centerMark(QPointF((edgeA.dX + edgeB.dX) / 2, (edgeA.dY + edgeB.dY) / 2)));
            }
        }
        // 20261126 ZJH 间距：相邻两个中心（两条边）的距离
        QList<double> listPitches;
        for (int i = 0; i + 1 < listCenters.size(); ++i) {
            listPitches.append((listCenters[i + 1] - listCenters[i]) * dAlong);
        }
        const Stats statsWidth = statsOf(listWidths);
        const Stats statsPitch = statsOf(listPitches);
        const bool bHasWidth = !listWidths.isEmpty();
        const bool bHasPitch = !listPitches.isEmpty();
        const QString strPx = QStringLiteral("px");
        addItem("count", QStringLiteral("个数"), static_cast<double>(listCenters.size()), true, QString(), true);
        // 20261126 ZJH 平均宽度、平均间距缺省判；最小、最大缺省不判（要卡单根时在判定里打勾）
        addItem("widthAvg", QStringLiteral("平均宽度"), statsWidth.dAvg, bHasWidth, strPx, !bEdges);
        addItem("widthMin", QStringLiteral("最小宽度"), statsWidth.dMin, bHasWidth, strPx, false);
        addItem("widthMax", QStringLiteral("最大宽度"), statsWidth.dMax, bHasWidth, strPx, false);
        addItem("pitchAvg", QStringLiteral("平均间距"), statsPitch.dAvg, bHasPitch, strPx, true);
        addItem("pitchMin", QStringLiteral("最小间距"), statsPitch.dMin, bHasPitch, strPx, false);
        addItem("pitchMax", QStringLiteral("最大间距"), statsPitch.dMax, bHasPitch, strPx, false);
        // 20261126 ZJH 一个也没有：没找到，说怎么办
        if (listCenters.isEmpty()) {
            result.nStatus = tool_status::s_nNotFound;
            result.strReason =
                scan.listEdges.isEmpty()
                    ? QStringLiteral("卡尺上一条够强的边都没有（边强度 %1）；把边强度调低，或者把卡尺挪到那一排上")
                          .arg(dThreshold, 0, 'f', 0)
                    : QStringLiteral("量到 %1 条边，但配不成%2；看看「找什么」选对没有，「最窄」「最宽」是不是卡得太死")
                          .arg(scan.listEdges.size())
                          .arg(strWhat == QStringLiteral("dark") ? QStringLiteral("暗条") : QStringLiteral("亮条"));
            result.listGraphics.clear();
            return result;
        }
        // 20261126 ZJH 几何结果：第一条到最后一条的中间那个点（给几何运算当点用）
        const double dMidPos = (listCenters.first() + listCenters.last()) / 2;
        const QPointF ptStart = QPointF(pt.dX, pt.dY) - dirOf(pt.dAngleDeg) * dHalfLen;  // 20261126 ZJH 卡尺起点
        result.geo.optPoint = ptStart + dirOf(pt.dAngleDeg) * dMidPos;
        return result;  // 20261126 ZJH 成功
    });
}

}  // namespace gw
