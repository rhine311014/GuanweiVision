// 20261126 ZJH 找角点、找矩形实现
#include "FindTools.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

#include "HalconSupport.h"
#include "MeasureTools.h"

namespace gw {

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
// 20261126 ZJH 方向角（度，逆时针为正：图像 y 向下，取 −dy）
double angleOf(const QPointF& ptDir) {
    return std::atan2(-ptDir.y(), ptDir.x()) / s_dDegToRad;
}

// 20261126 ZJH 两条线段所在直线的交点；差不多平行（夹角小于约 0.006°）或线太短时返回 false
bool intersectLines(const QLineF& lineA, const QLineF& lineB, QPointF& ptOut) {
    const double dLenA = lineA.length(), dLenB = lineB.length();
    if (dLenA < 1e-9 || dLenB < 1e-9) {
        return false;
    }
    const QPointF ptDirA(lineA.dx() / dLenA, lineA.dy() / dLenA);  // 20261126 ZJH 第一条的方向
    const QPointF ptDirB(lineB.dx() / dLenB, lineB.dy() / dLenB);  // 20261126 ZJH 第二条的方向
    const double dCross = ptDirA.x() * ptDirB.y() - ptDirA.y() * ptDirB.x();
    if (std::abs(dCross) < 1e-4) {
        return false;
    }
    const QPointF ptD = lineB.p1() - lineA.p1();
    const double dT = (ptD.x() * ptDirB.y() - ptD.y() * ptDirB.x()) / dCross;
    ptOut = lineA.p1() + ptDirA * dT;
    return true;
}

// 20261126 ZJH 两个方向的夹角（度，0 ~ 180）；有一个是零向量返回 0
double angleBetween(const QPointF& ptA, const QPointF& ptB) {
    const double dLen = std::hypot(ptA.x(), ptA.y()) * std::hypot(ptB.x(), ptB.y());
    if (dLen < 1e-12) {
        return 0;
    }
    return std::acos(std::clamp(QPointF::dotProduct(ptA, ptB) / dLen, -1.0, 1.0)) / s_dDegToRad;
}

// 20261126 ZJH 一条边在哪找：卡尺排在哪（中心、沿线总长）、沿哪个方向量、量多远（图像坐标）
struct SideSpec {
    QPointF ptCenter;      // 20261126 ZJH 这一排卡尺的中心
    double dAngleDeg = 0;  // 20261126 ZJH 卡尺量的方向
    double dHalfLen = 0;   // 20261126 ZJH 每把卡尺沿量的方向的一半长度
    double dLength = 0;    // 20261126 ZJH 沿线方向排卡尺的总长
};

// 20261126 ZJH 用找线在一条边上找：把本工具的找边参数原样交给找线（一条线模式、图像坐标），只换摆放。
// 参数: ctx - 运行上下文; params - 本工具的参数（取卡尺数、极性、边强度……）; side - 这条边在哪找;
//       nMinPoints - 最少边点
// 返回: 找线的结果（几何结果里的线就是拟合出来的那一段）
ToolResult findSide(const ToolContext& ctx, const ParamSet& params, const SideSpec& side, int nMinPoints) {
    LineTool tool;
    const JsonNode stored = JsonNode::object({
        {QStringLiteral("measure"), JsonNode::string(QStringLiteral("line"))},
        {QStringLiteral("frame"), JsonNode::string(QStringLiteral("image"))},
        {QStringLiteral("x"), JsonNode::number(side.ptCenter.x())},
        {QStringLiteral("y"), JsonNode::number(side.ptCenter.y())},
        {QStringLiteral("angle"), JsonNode::number(side.dAngleDeg)},
        {QStringLiteral("halfLen"), JsonNode::number(side.dHalfLen)},
        {QStringLiteral("length"), JsonNode::number(side.dLength)},
        {QStringLiteral("calipers"), JsonNode::number(params.number(QStringLiteral("calipers"), 12))},
        {QStringLiteral("width"), JsonNode::number(params.number(QStringLiteral("caliperWidth"), 6))},
        {QStringLiteral("polarity"), JsonNode::string(params.text(QStringLiteral("polarity"), QStringLiteral("any")))},
        {QStringLiteral("threshold"), JsonNode::number(params.number(QStringLiteral("threshold"), 20))},
        {QStringLiteral("sigma"), JsonNode::number(params.number(QStringLiteral("sigma"), 1.0))},
        {QStringLiteral("edgeSelect"),
         JsonNode::string(params.text(QStringLiteral("edgeSelect"), QStringLiteral("strongest")))},
        {QStringLiteral("consensusTol"), JsonNode::number(params.number(QStringLiteral("consensusTol"), 3.5))},
        {QStringLiteral("fitMode"), JsonNode::string(params.text(QStringLiteral("fitMode"), QStringLiteral("tukey")))},
        {QStringLiteral("minPoints"), JsonNode::number(nMinPoints)},
    });
    return tool.run(ctx, ParamSet(stored, tool.params()));
}

// 20261126 ZJH 找线结果里的某一项；没有或没算出来返回 dFallback
double itemOf(const ToolResult& result, const QString& strKey, double dFallback = 0) {
    for (const ItemValue& item : result.listItems) {
        if (item.strKey == strKey && item.bValid) {
            return item.dValue;
        }
    }
    return dFallback;
}

// 20261126 ZJH 一条边没找到：说清是哪条边，状态码照找线的
ToolResult sideFailure(const QString& strWhich, const ToolResult& result) {
    return ToolResult::failure(result.nStatus, QStringLiteral("%1：%2").arg(strWhich, result.strReason));
}

// 20261126 ZJH 一段线（图上画）
Graphic segment(const QPointF& pt1, const QPointF& pt2) {
    Graphic line;
    line.eKind = Graphic::Kind::Line;
    line.pt1 = pt1;
    line.pt2 = pt2;
    return line;
}

// 20261126 ZJH 一个十字（图上画）
Graphic cross(const QPointF& pt, double dArm = 10) {
    Graphic mark;
    mark.eKind = Graphic::Kind::Cross;
    mark.pt1 = pt;
    mark.dRadius = dArm;
    return mark;
}

// 20261126 ZJH 框的参数（跟随、中心、角度、沿箭头的半长、另一边的全长）：找角点、找矩形共用
// 参数: dX / dY - 缺省中心; dHalfLen / dWidth - 缺省大小; strWhat - 悬停说明里怎么叫这个框
QList<ParamDecl> boxParams(double dX, double dY, double dHalfLen, double dWidth, const QString& strWhat) {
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
         QStringLiteral("%1的中心").arg(strWhat),
         QStringLiteral("px"),
         ParamKind::Geometry,
         JsonNode::number(dX),
         0,
         0,
         {}},
        {QStringLiteral("y"),
         QStringLiteral("中心 Y"),
         QStringLiteral("%1的中心").arg(strWhat),
         QStringLiteral("px"),
         ParamKind::Geometry,
         JsonNode::number(dY),
         0,
         0,
         {}},
        {QStringLiteral("angle"),
         QStringLiteral("角度"),
         QStringLiteral("%1的方向（图上的箭头；逆时针为正）。件是斜的就把框转到和边对齐").arg(strWhat),
         QStringLiteral("°"),
         ParamKind::Number,
         JsonNode::number(0),
         -180,
         180,
         {}},
        {QStringLiteral("halfLen"),
         QStringLiteral("半长"),
         QStringLiteral("%1沿箭头方向的一半长度（图上拖箭头那一头）").arg(strWhat),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(dHalfLen),
         5,
         10000,
         {}},
        {QStringLiteral("width"),
         QStringLiteral("宽度"),
         QStringLiteral("%1另一个方向的全长（图上拖侧边）").arg(strWhat),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(dWidth),
         10,
         20000,
         {}},
    };
}

// 20261126 ZJH 找边的参数（和找线同名同义）：找角点、找矩形共用
// 参数: strPolarityTip - 极性的悬停说明（两个工具量的方向不一样）; strMinTip - 最少边点的悬停说明
QList<ParamDecl> edgeParams(const QString& strPolarityTip, const QString& strMinTip) {
    return {
        {QStringLiteral("calipers"),
         QStringLiteral("每条边卡尺数"),
         QStringLiteral("每条边上放几把卡尺"),
         QString(),
         ParamKind::Integer,
         JsonNode::number(12),
         3,
         200,
         {}},
        {QStringLiteral("caliperWidth"),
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
         strPolarityTip,
         QString(),
         ParamKind::Choice,
         JsonNode::string(QStringLiteral("any")),
         0,
         0,
         {QStringLiteral("light"), QStringLiteral("dark"), QStringLiteral("any")},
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
        {QStringLiteral("edgeSelect"),
         QStringLiteral("取哪条边"),
         QStringLiteral("每把卡尺上取最强的边、沿卡尺方向的第一条、最后一条；最成线的：每把卡尺的边全留下，"
                        "取对得上的卡尺最多的那条线（纹理、划痕、反光多时用它，卡尺数建议 20 把以上）"),
         QString(),
         ParamKind::Choice,
         JsonNode::string(QStringLiteral("strongest")),
         0,
         0,
         {QStringLiteral("strongest"), QStringLiteral("first"), QStringLiteral("last"), QStringLiteral("consensus")},
         {QStringLiteral("最强"), QStringLiteral("第一条"), QStringLiteral("最后一条"), QStringLiteral("最成线的")}},
        {QStringLiteral("consensusTol"),
         QStringLiteral("成线容差"),
         QStringLiteral("取“最成线的”时：边点离线这么远以内算对得上；边本身毛糙就调大"),
         QStringLiteral("px"),
         ParamKind::Number,
         JsonNode::number(3.5),
         0.5,
         50,
         {},
         {},
         false,
         QStringLiteral("edgeSelect=consensus")},
        {QStringLiteral("fitMode"),
         QStringLiteral("剔除离群点"),
         QStringLiteral("拟合时怎么对待离得远的边点（毛刺、缺口）：稳健 = 剔除；较稳健 = 压低权重；不剔除 = 全算"),
         QString(),
         ParamKind::Choice,
         JsonNode::string(QStringLiteral("tukey")),
         0,
         0,
         {QStringLiteral("tukey"), QStringLiteral("huber"), QStringLiteral("none")},
         {QStringLiteral("稳健"), QStringLiteral("较稳健"), QStringLiteral("不剔除")},
         true},
        {QStringLiteral("minPoints"),
         QStringLiteral("最少边点"),
         strMinTip,
         QString(),
         ParamKind::Integer,
         JsonNode::number(0),
         0,
         200,
         {},
         {},
         true},
    };
}

// 20261126 ZJH 有标定且横竖比例不一样时，把坐标按比例拉伸到“毫米 / 平均比例”的像素里：在这里面算的长度按平均比例
// 换回毫米正好是真的毫米数，夹角是真的夹角（和几何运算、测距同一个办法）。没标定或比例一样时原样返回
struct CalibStretch {
    double dSx = 1;  // 20261126 ZJH X 方向的拉伸
    double dSy = 1;  // 20261126 ZJH Y 方向的拉伸
    explicit CalibStretch(const Calib& calib) {
        if (calib.isValid() && calib.dMmPerPxX != calib.dMmPerPxY) {
            const double dAvg = (calib.dMmPerPxX + calib.dMmPerPxY) / 2.0;
            dSx = calib.dMmPerPxX / dAvg;
            dSy = calib.dMmPerPxY / dAvg;
        }
    }
    QPointF operator()(const QPointF& pt) const { return {pt.x() * dSx, pt.y() * dSy}; }
};

// 20261126 ZJH 把角度归到“名义角度 ± 90°”里（线没有正反，围着设的方向连续变化，不在 ±90° 边上来回跳）
double nearAngle(double dAngleDeg, double dNominalDeg) {
    while (dAngleDeg > dNominalDeg + 90) {
        dAngleDeg -= 180;
    }
    while (dAngleDeg <= dNominalDeg - 90) {
        dAngleDeg += 180;
    }
    return dAngleDeg;
}

}  // namespace

// ================================================================ 找角点

// 20261126 ZJH 参数声明
QList<ParamDecl> CornerTool::params() const {
    // 20261126 ZJH 缺省框放在合成图小件的左上角（左边框 x = 300、上边框 y = 195）
    return boxParams(300, 195, 60, 120, QStringLiteral("找角的框")) +
           edgeParams(
               QStringLiteral("沿量的方向边是由暗变亮还是由亮变暗；都行 = 不管。第一条边沿箭头方向量，"
                              "第二条边沿箭头向右转 90° 的方向量"),
               QStringLiteral("一条边上找到的边点少于它就算没找到；0 = 自动（卡尺数的四分之一，至少 2：框的中心在角上，"
                              "每条边本来就只有一半左右的卡尺压得到）"));
}

// 20261126 ZJH 输出项
QList<ItemDecl> CornerTool::items() const {
    return {{QStringLiteral("x"), QStringLiteral("角点 X"), QStringLiteral("px.x")},
            {QStringLiteral("y"), QStringLiteral("角点 Y"), QStringLiteral("px.y")},
            {QStringLiteral("angle"), QStringLiteral("夹角"), QStringLiteral("°")},
            {QStringLiteral("angle1"), QStringLiteral("第一条边角度"), QStringLiteral("°")},
            {QStringLiteral("points"), QStringLiteral("边点数"), QString()}};
}

// 20261126 ZJH 运行：两条边各找一条线，求交点
ToolResult CornerTool::run(const ToolContext& ctx, const ParamSet& params) {
    // 20261126 ZJH 选项值不认识：明确说
    if (const QString strBad = badChoice(params, this->params()); !strBad.isEmpty()) {
        return ToolResult::failure(tool_status::s_nCalcFailed, strBad);
    }
    const PlacedPoint pt = toImage(framePose(ctx, params), params.number(QStringLiteral("x")),
                                   params.number(QStringLiteral("y")), params.number(QStringLiteral("angle")));
    const QPointF ptCenter(pt.dX, pt.dY);                                  // 20261126 ZJH 框的中心（角大致在这）
    const double dHalfLen = params.number(QStringLiteral("halfLen"), 60);  // 20261126 ZJH 沿箭头的半长
    const double dWidth = params.number(QStringLiteral("width"), 120);     // 20261126 ZJH 另一边的全长
    // 20261126 ZJH 评审改：平滑太大在这里用本工具的叫法报（交给找线报的话说的是“卡尺半长”，这个工具没有这一项）
    if (const double dSigma = params.number(QStringLiteral("sigma"), 1.0);
        dSigma > 0.5 * std::min(dHalfLen, dWidth / 2)) {
        return ToolResult::failure(tool_status::s_nCalcFailed,
                                   QStringLiteral("平滑 %1 太大，不能超过「半长」（%2）和「宽度」的一半（%3）的一半")
                                       .arg(dSigma)
                                       .arg(dHalfLen)
                                       .arg(dWidth / 2));
    }
    const int nCalipers = static_cast<int>(params.number(QStringLiteral("calipers"), 12));
    const int nMinSet = static_cast<int>(params.number(QStringLiteral("minPoints")));
    // 20261126 ZJH 框的中心在角上：每条边只有一半左右的卡尺压得到，自动时要四分之一就够
    const int nMinPoints = nMinSet > 0 ? std::max(2, nMinSet) : std::max(2, nCalipers / 4);
    // 20261126 ZJH 第一条边：沿箭头方向量，卡尺沿另一个方向排满框；第二条边：沿箭头向右转 90°（= 角度 − 90°）量
    const ToolResult resultA = findSide(ctx, params, {ptCenter, pt.dAngleDeg, dHalfLen, dWidth}, nMinPoints);
    if (!resultA.ok() || !resultA.geo.optLine) {
        return sideFailure(QStringLiteral("第一条边（沿箭头方向量的）"), resultA);
    }
    const ToolResult resultB =
        findSide(ctx, params, {ptCenter, pt.dAngleDeg - 90, dWidth / 2, 2 * dHalfLen}, nMinPoints);
    if (!resultB.ok() || !resultB.geo.optLine) {
        return sideFailure(QStringLiteral("第二条边（沿箭头右手方向量的）"), resultB);
    }
    const QLineF lineA = *resultA.geo.optLine, lineB = *resultB.geo.optLine;
    QPointF ptCorner;
    // 20261126 ZJH 两条边差不多平行：不是角
    if (!intersectLines(lineA, lineB, ptCorner)) {
        return ToolResult::failure(tool_status::s_nCalcFailed,
                                   QStringLiteral("找到的两条边差不多平行，没有交点；看看框是不是压在同一条边上了"));
    }
    // 20261126 ZJH 两条线交得太尖（不到 15°）：交点远在框外面，不是框里的角（框压在一段圆弧、一条边上时会这样），
    // 报没找到，不拿一个离谱的交点当角点
    constexpr double s_dMinCornerDeg = 15.0;  // 20261126 ZJH 两条边至少夹这么大的角才算角
    const double dBetween = angleBetween(lineA.p2() - lineA.p1(), lineB.p2() - lineB.p1());
    if (std::min(dBetween, 180 - dBetween) < s_dMinCornerDeg) {
        return ToolResult::failure(
            tool_status::s_nNotFound,
            QStringLiteral("找到的两条边只夹了 %1°，不像一个角；把框的中心拖到角上，两条边各占框的一半")
                .arg(std::min(dBetween, 180 - dBetween), 0, 'f', 1));
    }
    // 20261126 ZJH 夹角：从角点分别看向两条边上量到的那一段（中点）；有标定按真实比例算
    const CalibStretch stretch(ctx.calib);
    QPointF ptToA = stretch(lineA.center()) - stretch(ptCorner);
    QPointF ptToB = stretch(lineB.center()) - stretch(ptCorner);
    // 20261126 ZJH 量到的那一段正好以角点为中点（框很对称）：退回用线的方向
    if (std::hypot(ptToA.x(), ptToA.y()) < 1e-6) {
        ptToA = stretch(lineA.p2()) - stretch(lineA.p1());
    }
    if (std::hypot(ptToB.x(), ptToB.y()) < 1e-6) {
        ptToB = stretch(lineB.p2()) - stretch(lineB.p1());
    }
    ToolResult result;
    result.listItems.append(
        {QStringLiteral("x"), ptCorner.x(), true, QStringLiteral("角点 X"), QStringLiteral("px.x")});
    result.listItems.append(
        {QStringLiteral("y"), ptCorner.y(), true, QStringLiteral("角点 Y"), QStringLiteral("px.y")});
    result.listItems.append(
        {QStringLiteral("angle"), angleBetween(ptToA, ptToB), true, QStringLiteral("夹角"), QStringLiteral("°")});
    // 20261126 ZJH 第一条边的角度（找线给的，围着框的方向连续变化）、两条边里少的那个边点数：缺省不判
    result.listItems.append({QStringLiteral("angle1"), itemOf(resultA, QStringLiteral("angle")), true,
                             QStringLiteral("第一条边角度"), QStringLiteral("°"), false});
    result.listItems.append(
        {QStringLiteral("points"),
         std::min(itemOf(resultA, QStringLiteral("points")), itemOf(resultB, QStringLiteral("points"))), true,
         QStringLiteral("边点数"), QString(), false});
    // 20261126 ZJH 图上：两条边各从量到的那一段的远端画到角点，角点一个十字
    for (const QLineF& line : {lineA, lineB}) {
        const bool bFarIsP1 = QLineF(line.p1(), ptCorner).length() >= QLineF(line.p2(), ptCorner).length();
        result.listGraphics.append(segment(bFarIsP1 ? line.p1() : line.p2(), ptCorner));
    }
    result.listGraphics.append(cross(ptCorner));
    // 20261126 ZJH 几何结果：角点、第一条边（后面的几何运算能接着用）
    result.geo.optPoint = ptCorner;
    result.geo.optLine = lineA;
    return result;  // 20261126 ZJH 成功
}

// ================================================================ 找矩形

// 20261126 ZJH 参数声明
QList<ParamDecl> RectangleTool::params() const {
    // 20261126 ZJH 缺省框套在合成图小件上（中心 (450, 290)，300 × 190）
    QList<ParamDecl> listDecls = boxParams(450, 290, 150, 190, QStringLiteral("找矩形的框"));
    listDecls.append({QStringLiteral("search"),
                      QStringLiteral("找多远"),
                      QStringLiteral("每条边在框边的里外各这么远的带子里找；件来料偏得多就调大，旁边有别的边就调小"),
                      QStringLiteral("px"),
                      ParamKind::Number,
                      JsonNode::number(40),
                      3,
                      5000,
                      {}});
    listDecls.append({QStringLiteral("cover"),
                      QStringLiteral("每条边用中间几成"),
                      QStringLiteral("卡尺只排在每条边中间的这么多成上，避开四个角（圆角、倒角大就调小）"),
                      QStringLiteral("%"),
                      ParamKind::Number,
                      JsonNode::number(70),
                      10,
                      100,
                      {}});
    return listDecls +
           edgeParams(QStringLiteral("每条边都从框外往框里量：由暗变亮 = 外面暗里面亮（暗底上的亮件）；"
                                     "由亮变暗 = 外面亮里面暗；都行 = 不管"),
                      QStringLiteral("一条边上找到的边点少于它就算没找到；0 = 自动（卡尺数的一半，至少 2）"));
}

// 20261126 ZJH 输出项
QList<ItemDecl> RectangleTool::items() const {
    return {{QStringLiteral("cx"), QStringLiteral("中心 X"), QStringLiteral("px.x")},
            {QStringLiteral("cy"), QStringLiteral("中心 Y"), QStringLiteral("px.y")},
            {QStringLiteral("angle"), QStringLiteral("角度"), QStringLiteral("°")},
            {QStringLiteral("width"), QStringLiteral("宽（沿箭头）"), QStringLiteral("px")},
            {QStringLiteral("height"), QStringLiteral("高"), QStringLiteral("px")},
            {QStringLiteral("squareness"), QStringLiteral("垂直度偏差"), QStringLiteral("°")},
            {QStringLiteral("points"), QStringLiteral("边点数"), QString()}};
}

// 20261126 ZJH 运行：四条边各找一条线，相邻两条求交得四个角
ToolResult RectangleTool::run(const ToolContext& ctx, const ParamSet& params) {
    // 20261126 ZJH 选项值不认识：明确说
    if (const QString strBad = badChoice(params, this->params()); !strBad.isEmpty()) {
        return ToolResult::failure(tool_status::s_nCalcFailed, strBad);
    }
    const PlacedPoint pt = toImage(framePose(ctx, params), params.number(QStringLiteral("x")),
                                   params.number(QStringLiteral("y")), params.number(QStringLiteral("angle")));
    const QPointF ptCenter(pt.dX, pt.dY);                                       // 20261126 ZJH 框的中心
    const QPointF ptU = dirOf(pt.dAngleDeg);                                    // 20261126 ZJH 箭头方向
    const QPointF ptN = normalOf(pt.dAngleDeg);                                 // 20261126 ZJH 箭头右手方向
    const double dHalfLen = params.number(QStringLiteral("halfLen"), 150);      // 20261126 ZJH 沿箭头的半长
    const double dHalfWidth = params.number(QStringLiteral("width"), 190) / 2;  // 20261126 ZJH 另一边的半长
    const double dSearch = params.number(QStringLiteral("search"), 40);         // 20261126 ZJH 框边里外各找多远
    const double dCover = std::clamp(params.number(QStringLiteral("cover"), 70), 10.0, 100.0) / 100.0;
    // 20261126 ZJH 评审改：平滑太大在这里用本工具的叫法报
    if (const double dSigma = params.number(QStringLiteral("sigma"), 1.0); dSigma > 0.5 * dSearch) {
        return ToolResult::failure(
            tool_status::s_nCalcFailed,
            QStringLiteral("平滑 %1 太大，不能超过「找多远」（%2）的一半").arg(dSigma).arg(dSearch));
    }
    const int nCalipers = static_cast<int>(params.number(QStringLiteral("calipers"), 12));
    const int nMinSet = static_cast<int>(params.number(QStringLiteral("minPoints")));
    const int nMinPoints = nMinSet > 0 ? std::max(2, nMinSet) : std::max(2, nCalipers / 2);
    // 20261126 ZJH 四条边，都从框外往框里量：箭头前头（量的方向 = 箭头反向）、箭头后头、右手边、左手边。
    // 右手方向 = 角度 − 90°，所以右手边从外往里是角度 + 90°，左手边是角度 − 90°
    const std::array<SideSpec, 4> arrSides{
        SideSpec{ptCenter + ptU * dHalfLen, pt.dAngleDeg + 180, dSearch, 2 * dHalfWidth * dCover},
        SideSpec{ptCenter - ptU * dHalfLen, pt.dAngleDeg, dSearch, 2 * dHalfWidth * dCover},
        SideSpec{ptCenter + ptN * dHalfWidth, pt.dAngleDeg + 90, dSearch, 2 * dHalfLen * dCover},
        SideSpec{ptCenter - ptN * dHalfWidth, pt.dAngleDeg - 90, dSearch, 2 * dHalfLen * dCover}};
    const std::array<QString, 4> arrNames{QStringLiteral("箭头前头那条边"), QStringLiteral("箭头后头那条边"),
                                          QStringLiteral("箭头右手边那条边"), QStringLiteral("箭头左手边那条边")};
    std::array<QLineF, 4> arrLines;  // 20261126 ZJH 四条边拟合出来的线
    double dPoints = 1e18;           // 20261126 ZJH 四条边里最少的边点数
    for (size_t i = 0; i < arrSides.size(); ++i) {
        const ToolResult resultSide = findSide(ctx, params, arrSides[i], nMinPoints);
        if (!resultSide.ok() || !resultSide.geo.optLine) {
            return sideFailure(arrNames[i], resultSide);
        }
        arrLines[i] = *resultSide.geo.optLine;
        dPoints = std::min(dPoints, itemOf(resultSide, QStringLiteral("points")));
    }
    // 20261126 ZJH 四个角：前头 ∩ 右手、右手 ∩ 后头、后头 ∩ 左手、左手 ∩ 前头（顺着绕一圈）
    const std::array<std::pair<int, int>, 4> arrPairs{{{0, 2}, {2, 1}, {1, 3}, {3, 0}}};
    std::array<QPointF, 4> arrCorners;
    for (size_t i = 0; i < arrPairs.size(); ++i) {
        if (!intersectLines(arrLines[arrPairs[i].first], arrLines[arrPairs[i].second], arrCorners[i])) {
            return ToolResult::failure(tool_status::s_nCalcFailed,
                                       QStringLiteral("%1和%2差不多平行，围不成矩形；看看框是不是套歪了")
                                           .arg(arrNames[arrPairs[i].first], arrNames[arrPairs[i].second]));
        }
    }
    // 20261126 ZJH 评审改：框小、「找多远」大时前后（或左右）两条带子叠在一起，会找到同一条边，四个角挤成一条线
    // 甚至前后颠倒，宽或高差不多是 0。这不是矩形：报没找到，不出一个“宽 0”的结果
    constexpr double s_dMinSidePx = 2.0;  // 20261126 ZJH 宽、高至少这么多像素才算矩形
    if (QPointF::dotProduct(arrCorners[0] - arrCorners[1], ptU) < s_dMinSidePx ||
        QPointF::dotProduct(arrCorners[3] - arrCorners[2], ptU) < s_dMinSidePx ||
        QPointF::dotProduct(arrCorners[0] - arrCorners[3], ptN) < s_dMinSidePx ||
        QPointF::dotProduct(arrCorners[1] - arrCorners[2], ptN) < s_dMinSidePx) {
        return ToolResult::failure(
            tool_status::s_nNotFound,
            QStringLiteral("对面的两条边找到了同一条边上（量出来的宽或高差不多是 0）；把「找多远」（现在 %1）调小到"
                           "比框的半长、半宽都小，或者把框套准一点")
                .arg(dSearch));
    }
    const QPointF ptFound = (arrCorners[0] + arrCorners[1] + arrCorners[2] + arrCorners[3]) / 4.0;
    // 20261126 ZJH 宽高、角度、垂直度在按标定拉伸后的坐标里算（横竖比例不一样时才不一样）
    const CalibStretch stretch(ctx.calib);
    std::array<QPointF, 4> arrS;
    for (size_t i = 0; i < arrCorners.size(); ++i) {
        arrS[i] = stretch(arrCorners[i]);
    }
    // 20261126 ZJH 沿箭头的两条边：角 1→0（右手边）、角 2→3（左手边）；另一个方向的两条边：角 3→0（前头）、角 2→1（后头）
    const QPointF ptAlongU = (arrS[0] - arrS[1]) + (arrS[3] - arrS[2]);
    const double dWidthFound = (QLineF(arrS[1], arrS[0]).length() + QLineF(arrS[2], arrS[3]).length()) / 2;
    const double dHeightFound = (QLineF(arrS[3], arrS[0]).length() + QLineF(arrS[2], arrS[1]).length()) / 2;
    double dSquare = 0;  // 20261126 ZJH 四个角里离 90° 最远的差多少
    for (size_t i = 0; i < arrS.size(); ++i) {
        const QPointF ptPrev = arrS[(i + 3) % 4] - arrS[i];
        const QPointF ptNext = arrS[(i + 1) % 4] - arrS[i];
        dSquare = std::max(dSquare, std::abs(90 - angleBetween(ptPrev, ptNext)));
    }
    ToolResult result;
    result.listItems.append(
        {QStringLiteral("cx"), ptFound.x(), true, QStringLiteral("中心 X"), QStringLiteral("px.x")});
    result.listItems.append(
        {QStringLiteral("cy"), ptFound.y(), true, QStringLiteral("中心 Y"), QStringLiteral("px.y")});
    result.listItems.append({QStringLiteral("angle"), nearAngle(angleOf(ptAlongU), pt.dAngleDeg), true,
                             QStringLiteral("角度"), QStringLiteral("°")});
    result.listItems.append(
        {QStringLiteral("width"), dWidthFound, true, QStringLiteral("宽（沿箭头）"), QStringLiteral("px")});
    result.listItems.append({QStringLiteral("height"), dHeightFound, true, QStringLiteral("高"), QStringLiteral("px")});
    // 20261126 ZJH 垂直度偏差、边点数：缺省不判
    result.listItems.append(
        {QStringLiteral("squareness"), dSquare, true, QStringLiteral("垂直度偏差"), QStringLiteral("°"), false});
    result.listItems.append({QStringLiteral("points"), dPoints, true, QStringLiteral("边点数"), QString(), false});
    // 20261126 ZJH 图上：四个角连成一圈，中心一个十字
    Graphic outline;
    outline.eKind = Graphic::Kind::Polyline;
    outline.listPoints = {arrCorners[0], arrCorners[1], arrCorners[2], arrCorners[3], arrCorners[0]};
    result.listGraphics = {outline, cross(ptFound)};
    // 20261126 ZJH 几何结果：中心、箭头右手边那条边（角 1 到角 0，方向沿箭头）
    result.geo.optPoint = ptFound;
    result.geo.optLine = QLineF(arrCorners[1], arrCorners[0]);
    return result;  // 20261126 ZJH 成功
}

}  // namespace gw
