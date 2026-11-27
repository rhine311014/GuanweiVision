// 20261126 ZJH 几何运算实现
#include "GeometryTool.h"

#include <cmath>
#include <numbers>

#include "gw/core/Executor.h"
#include "gw/core/Follow.h"

namespace gw {

namespace {

constexpr double s_dRadToDeg = 180.0 / std::numbers::pi;  // 20261126 ZJH 弧度转度

// 20261126 ZJH 给得出点、线、圆的工具类型（下拉里只列这些）
// 20261126 ZJH 加找角点（角点、第一条边）、找矩形（中心、箭头右手边那条边）、多边间距（整排的中间点）
const QStringList s_listPointTypes{QStringLiteral("shape"), QStringLiteral("caliper"), QStringLiteral("line"),
                                   QStringLiteral("circle"), QStringLiteral("blob"), QStringLiteral("geometry"),
                                   QStringLiteral("corner"), QStringLiteral("rectangle"), QStringLiteral("pitch"),
                                   QStringLiteral("edgeflaw"), QStringLiteral("fit"),
                                   // 20261127 ZJH 第三批：极值点（那个尖）、找椭圆（中心）
                                   QStringLiteral("extreme"), QStringLiteral("ellipse"),
                                   // 20261127 ZJH AI 找线（线段中点）、AI 匹配（定位点）
                                   QStringLiteral("ailine"), QStringLiteral("aimatch")};
// 20261126 ZJH 加边缘缺陷（拟合出的直边）、多点拟合（拟合出的直线）；圆加边缘缺陷（拟合出的圆）、多点拟合（拟合出的圆）
// 20261126 ZJH 第三批：加几何运算自己（中线模式给线）
const QStringList s_listLineTypes{QStringLiteral("caliper"), QStringLiteral("line"), QStringLiteral("corner"),
                                  QStringLiteral("rectangle"), QStringLiteral("edgeflaw"), QStringLiteral("fit"),
                                  QStringLiteral("geometry"),
                                  // 20261127 ZJH 第三批：极值点（过那个尖、横着的线）、找椭圆（长轴）
                                  QStringLiteral("extreme"), QStringLiteral("ellipse"),
                                  // 20261127 ZJH AI 找线（拟合的线）
                                  QStringLiteral("ailine")};
// 20261126 ZJH 认识的算法（第三批加 foot 垂足、mid 中点、midline 中线）
const QStringList s_listOps{QStringLiteral("p2p"),       QStringLiteral("p2l"), QStringLiteral("angle"),
                            QStringLiteral("intersect"), QStringLiteral("l2l"), QStringLiteral("c2c"),
                            QStringLiteral("foot"),      QStringLiteral("mid"), QStringLiteral("midline")};
const QStringList s_listCircleTypes{QStringLiteral("circle"), QStringLiteral("edgeflaw"), QStringLiteral("fit")};

// 20261126 ZJH 选前面一个工具的参数声明
// 参数: strKey - 键; strLabel - 名字; strTip - 悬停说明; listTypes - 能选的工具类型; strShowWhen - 哪几种算法时显示
ParamDecl toolRef(const QString& strKey, const QString& strLabel, const QString& strTip, const QStringList& listTypes,
                  const QString& strShowWhen) {
    ParamDecl decl;
    decl.strKey = strKey;
    decl.strLabel = strLabel;
    decl.strTip = strTip;
    decl.eKind = ParamKind::ToolRef;
    decl.def = JsonNode::string(QString());  // 20261126 ZJH 缺省没选
    decl.listOptions = listTypes;
    decl.strShowWhen = strShowWhen;
    return decl;
}

// 20261126 ZJH 一条无限长直线：过 pt、方向单位向量 dir
struct GeoLine {
    QPointF pt;
    QPointF dir;
};

// 20261126 ZJH 线段变成直线；两点重合时返回 false
bool lineOf(const QLineF& line, GeoLine& out) {
    const double dLen = line.length();
    if (dLen < 1e-9) {
        return false;
    }
    out = {line.p1(), QPointF(line.dx() / dLen, line.dy() / dLen)};
    return true;
}

// 20261126 ZJH 点到直线的垂足
QPointF footOf(const QPointF& pt, const GeoLine& line) {
    return line.pt + line.dir * QPointF::dotProduct(pt - line.pt, line.dir);
}

// 20261126 ZJH 两条直线的交点；平行时返回 false
bool intersect(const GeoLine& lineA, const GeoLine& lineB, QPointF& ptOut) {
    const double dCross = lineA.dir.x() * lineB.dir.y() - lineA.dir.y() * lineB.dir.x();  // 20261126 ZJH 方向叉积
    // 20261126 ZJH 夹角小于约 0.006°：当平行
    if (std::abs(dCross) < 1e-4) {
        return false;
    }
    const QPointF ptD = lineB.pt - lineA.pt;
    const double dT = (ptD.x() * lineB.dir.y() - ptD.y() * lineB.dir.x()) / dCross;
    ptOut = lineA.pt + lineA.dir * dT;
    return true;
}

// 20261126 ZJH 方向角（度，逆时针为正：图像 y 向下，取 −dy）
double angleOf(const QPointF& ptDir) {
    return std::atan2(-ptDir.y(), ptDir.x()) * s_dRadToDeg;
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
Graphic cross(const QPointF& pt, double dArm = 8) {
    Graphic mark;
    mark.eKind = Graphic::Kind::Cross;
    mark.pt1 = pt;
    mark.dRadius = dArm;
    return mark;
}

}  // namespace

// 20261126 ZJH 参数声明
QList<ParamDecl> GeometryTool::params() const {
    ParamDecl op;
    op.strKey = QStringLiteral("op");
    op.strLabel = QStringLiteral("算什么");
    op.strTip = QStringLiteral(
        "点到点距离、点到线距离、两线夹角、两线交点、两线距离（第一条线的中点到第二条线）、"
        "圆心到圆心；点到线的垂足、两点的中点、两线的中线（两条线平行时是正中间那条，不平行时是夹角的平分线）——"
        "这三种算出来的点、线，后面的几何运算、测距能接着用。下面按算什么列出要选的工具");
    op.eKind = ParamKind::Choice;
    op.def = JsonNode::string(QStringLiteral("p2p"));
    op.listOptions = s_listOps;
    op.listOptionLabels = {QStringLiteral("点到点距离"),   QStringLiteral("点到线距离"), QStringLiteral("两线夹角"),
                           QStringLiteral("两线交点"),     QStringLiteral("两线距离"),   QStringLiteral("圆心到圆心"),
                           QStringLiteral("点到线的垂足"), QStringLiteral("两点的中点"), QStringLiteral("两线的中线")};
    const QString strPointTip = QStringLiteral(
        "选前面一个给得出点的工具：轮廓匹配（定位点）、卡尺（边点）、找线（线段中点）、找圆（圆心）、"
        "斑点（最大斑点中心）、几何运算（交点、垂足、中点、中线的中点）、找角点（角点）、找矩形（中心）、"
        "多边间距（整排的中间）、极值点（找到的那个尖）、找椭圆（中心）");
    const QString strLineTip = QStringLiteral(
        "选前面一个给得出线的工具：卡尺（过边点、沿边的线）、找线（拟合的线；两条边模式给内边）、"
        "找角点（第一条边）、找矩形（箭头右手边那条边）、几何运算（中线）、极值点（过那个尖、横着的线）、"
        "找椭圆（长轴）");
    const QString strCircleTip = QStringLiteral("选前面一个找圆");
    return {op,
            toolRef(QStringLiteral("pointA"), QStringLiteral("第一个点"), strPointTip, s_listPointTypes,
                    QStringLiteral("op=p2p|p2l|foot|mid")),
            toolRef(QStringLiteral("lineA"), QStringLiteral("第一条线"), strLineTip, s_listLineTypes,
                    QStringLiteral("op=angle|intersect|l2l|midline")),
            toolRef(QStringLiteral("circleA"), QStringLiteral("第一个圆"), strCircleTip, s_listCircleTypes,
                    QStringLiteral("op=c2c")),
            toolRef(QStringLiteral("pointB"), QStringLiteral("第二个点"), strPointTip, s_listPointTypes,
                    QStringLiteral("op=p2p|mid")),
            toolRef(QStringLiteral("lineB"), QStringLiteral("第二条线"), strLineTip, s_listLineTypes,
                    QStringLiteral("op=p2l|angle|intersect|l2l|foot|midline")),
            toolRef(QStringLiteral("circleB"), QStringLiteral("第二个圆"), strCircleTip, s_listCircleTypes,
                    QStringLiteral("op=c2c"))};
}

// 20261126 ZJH 输出项（各算法只出用得上的几项）
QList<ItemDecl> GeometryTool::items() const {
    return {{QStringLiteral("distance"), QStringLiteral("距离"), QStringLiteral("px")},
            {QStringLiteral("dx"), QStringLiteral("X 方向距离"), QStringLiteral("px.x")},
            {QStringLiteral("dy"), QStringLiteral("Y 方向距离"), QStringLiteral("px.y")},
            {QStringLiteral("angle"), QStringLiteral("夹角"), QStringLiteral("°")},
            {QStringLiteral("angleSigned"), QStringLiteral("带方向的角度"), QStringLiteral("°")},
            {QStringLiteral("x"), QStringLiteral("点 X"), QStringLiteral("px.x")},  // 20261126 ZJH 交点、垂足、中点
            {QStringLiteral("y"), QStringLiteral("点 Y"), QStringLiteral("px.y")},
            {QStringLiteral("lineAngle"), QStringLiteral("中线角度"), QStringLiteral("°")}};
}

// 20261126 ZJH 运行
ToolResult GeometryTool::run(const ToolContext& ctx, const ParamSet& params) {
    const QString strOp = params.text(QStringLiteral("op"), QStringLiteral("p2p"));
    // 20261126 ZJH 不认识的算法：明确说
    if (!s_listOps.contains(strOp)) {
        return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("「算什么」的值“%1”不认识").arg(strOp));
    }
    // 20261126 ZJH 有标定且横竖比例不一样：先把坐标按比例拉伸到“毫米 / 平均比例”的像素里再算，距离按平均比例
    // 换回毫米正好是真的毫米数，夹角是真的夹角（和测距工具同一个办法）
    double dSx = 1, dSy = 1;
    if (ctx.calib.isValid() && ctx.calib.dMmPerPxX != ctx.calib.dMmPerPxY) {
        const double dAvg = (ctx.calib.dMmPerPxX + ctx.calib.dMmPerPxY) / 2.0;
        dSx = ctx.calib.dMmPerPxX / dAvg;
        dSy = ctx.calib.dMmPerPxY / dAvg;
    }
    const auto scaled = [&](const QPointF& pt) { return QPointF(pt.x() * dSx, pt.y() * dSy); };
    // 20261126 ZJH 拉伸后的坐标换回图上的坐标（垂足、中线在拉伸后的坐标里算，画和输出用图上的坐标）
    const auto unscaled = [&](const QPointF& pt) { return QPointF(pt.x() / dSx, pt.y() / dSy); };
    ToolResult failure;
    // 20261126 ZJH 取选的工具在这一件上的几何结果；取不到时 failure 填好、返回 nullptr
    const auto geoOf = [&](const QString& strKey, const QString& strLabel, const QString& strWhat) -> const ToolRun* {
        const int nId = FrameRef::fromParam(params.text(strKey)).nLocatorId;  // 20261126 ZJH 选的工具 id
        // 20261126 ZJH 没选
        if (nId <= 0) {
            failure = ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("「%1」还没选").arg(strLabel));
            return nullptr;
        }
        const ToolRun* pRun = nullptr;
        for (const ToolRun& run : ctx.listEarlier) {
            pRun = run.nToolId == nId ? &run : pRun;
        }
        // 20261126 ZJH 不在前面（删了、挪到后面了）
        if (!pRun) {
            failure = ToolResult::failure(
                tool_status::s_nCalcFailed,
                QStringLiteral("「%1」选的工具不在几何运算前面（被删了或挪到了后面），重新选一个").arg(strLabel));
            return nullptr;
        }
        // 20261126 ZJH 它这一件上没找到
        if (!pRun->result.ok()) {
            failure = ToolResult::failure(tool_status::s_nNotFound,
                                          QStringLiteral("「%1」没找到，没法算").arg(pRun->strName));
            return nullptr;
        }
        // 20261126 ZJH 评审改：它和几何运算中间隔着圆环展开：不是同一张图上的东西，不能放在一起算
        if (!sameImageSpace(*pRun, ctx.listEarlier)) {
            failure = ToolResult::failure(
                tool_status::s_nCalcFailed,
                QStringLiteral("「%1」和几何运算中间隔着圆环展开，不是同一张图上的位置，不能放在一起算")
                    .arg(pRun->strName));
            return nullptr;
        }
        const ToolGeometry& geo = pRun->result.geo;
        const bool bHas = strWhat == QStringLiteral("点")   ? geo.optPoint.has_value()
                          : strWhat == QStringLiteral("线") ? geo.optLine.has_value()
                                                            : geo.optCircle.has_value();
        // 20261126 ZJH 给不出要的几何（类型不对、几何运算不是交点模式、斑点一个也没有）
        if (!bHas) {
            failure = ToolResult::failure(tool_status::s_nCalcFailed,
                                          QStringLiteral("「%1」这一件上给不出%2").arg(pRun->strName, strWhat));
            return nullptr;
        }
        return pRun;
    };
    ToolResult result;
    const auto addItem = [&](const char* pKey, double dValue, const QString& strLabel, const QString& strUnit,
                             bool bJudge) {
        result.listItems.append({QLatin1String(pKey), dValue, true, strLabel, strUnit, bJudge});
    };
    // 20261126 ZJH 点到点：距离、X / Y 方向距离（带正负：第二个减第一个）
    if (strOp == QStringLiteral("p2p")) {
        const ToolRun* pA = geoOf(QStringLiteral("pointA"), QStringLiteral("第一个点"), QStringLiteral("点"));
        const ToolRun* pB =
            pA ? geoOf(QStringLiteral("pointB"), QStringLiteral("第二个点"), QStringLiteral("点")) : nullptr;
        if (!pB) {
            return failure;
        }
        const QPointF ptA = *pA->result.geo.optPoint, ptB = *pB->result.geo.optPoint;
        const QPointF ptD = scaled(ptB) - scaled(ptA);
        addItem("distance", std::hypot(ptD.x(), ptD.y()), QStringLiteral("距离"), QStringLiteral("px"), true);
        addItem("dx", ptB.x() - ptA.x(), QStringLiteral("X 方向距离"), QStringLiteral("px.x"), false);
        addItem("dy", ptB.y() - ptA.y(), QStringLiteral("Y 方向距离"), QStringLiteral("px.y"), false);
        result.listGraphics = {segment(ptA, ptB), cross(ptA), cross(ptB)};
        return result;
    }
    // 20261126 ZJH 两点的中点：出中点 X / Y；几何结果是这个点（后面能接着用）
    if (strOp == QStringLiteral("mid")) {
        const ToolRun* pA = geoOf(QStringLiteral("pointA"), QStringLiteral("第一个点"), QStringLiteral("点"));
        const ToolRun* pB =
            pA ? geoOf(QStringLiteral("pointB"), QStringLiteral("第二个点"), QStringLiteral("点")) : nullptr;
        if (!pB) {
            return failure;
        }
        const QPointF ptA = *pA->result.geo.optPoint, ptB = *pB->result.geo.optPoint;
        const QPointF ptMid = (ptA + ptB) / 2;  // 20261126 ZJH 中点（拉伸是线性的，图上的中点就是真的中点）
        addItem("x", ptMid.x(), QStringLiteral("中点 X"), QStringLiteral("px.x"), true);
        addItem("y", ptMid.y(), QStringLiteral("中点 Y"), QStringLiteral("px.y"), true);
        result.geo.optPoint = ptMid;
        result.listGraphics = {segment(ptA, ptB), cross(ptMid)};
        return result;
    }
    // 20261126 ZJH 点到线的垂足：出垂足 X / Y；几何结果是垂足。有标定且横竖比例不一样时在拉伸后的坐标里求
    // （图上看着不垂直，毫米里才是垂直的），再换回图上的坐标
    if (strOp == QStringLiteral("foot")) {
        const ToolRun* pA = geoOf(QStringLiteral("pointA"), QStringLiteral("第一个点"), QStringLiteral("点"));
        const ToolRun* pB =
            pA ? geoOf(QStringLiteral("lineB"), QStringLiteral("第二条线"), QStringLiteral("线")) : nullptr;
        if (!pB) {
            return failure;
        }
        GeoLine lineScaled;
        const QLineF& lineFound = *pB->result.geo.optLine;
        if (!lineOf(QLineF(scaled(lineFound.p1()), scaled(lineFound.p2())), lineScaled)) {
            return ToolResult::failure(tool_status::s_nCalcFailed,
                                       QStringLiteral("「%1」给的线太短，定不出方向").arg(pB->strName));
        }
        const QPointF ptA = *pA->result.geo.optPoint;
        const QPointF ptFoot = unscaled(footOf(scaled(ptA), lineScaled));
        addItem("x", ptFoot.x(), QStringLiteral("垂足 X"), QStringLiteral("px.x"), true);
        addItem("y", ptFoot.y(), QStringLiteral("垂足 Y"), QStringLiteral("px.y"), true);
        result.geo.optPoint = ptFoot;
        result.listGraphics = {segment(ptA, ptFoot), cross(ptFoot), segment(lineFound.p1(), lineFound.p2())};
        return result;
    }
    // 20261126 ZJH 圆心到圆心
    if (strOp == QStringLiteral("c2c")) {
        const ToolRun* pA = geoOf(QStringLiteral("circleA"), QStringLiteral("第一个圆"), QStringLiteral("圆"));
        const ToolRun* pB =
            pA ? geoOf(QStringLiteral("circleB"), QStringLiteral("第二个圆"), QStringLiteral("圆")) : nullptr;
        if (!pB) {
            return failure;
        }
        const QPointF ptA = pA->result.geo.optCircle->ptCenter, ptB = pB->result.geo.optCircle->ptCenter;
        const QPointF ptD = scaled(ptB) - scaled(ptA);
        addItem("distance", std::hypot(ptD.x(), ptD.y()), QStringLiteral("距离"), QStringLiteral("px"), true);
        result.listGraphics = {segment(ptA, ptB), cross(ptA), cross(ptB)};
        return result;
    }
    // 20261126 ZJH 点到线：点到直线的垂直距离；画点到垂足那一段
    if (strOp == QStringLiteral("p2l")) {
        const ToolRun* pA = geoOf(QStringLiteral("pointA"), QStringLiteral("第一个点"), QStringLiteral("点"));
        const ToolRun* pB =
            pA ? geoOf(QStringLiteral("lineB"), QStringLiteral("第二条线"), QStringLiteral("线")) : nullptr;
        if (!pB) {
            return failure;
        }
        GeoLine lineB, lineScaled;
        const QLineF& lineFound = *pB->result.geo.optLine;
        if (!lineOf(lineFound, lineB) || !lineOf(QLineF(scaled(lineFound.p1()), scaled(lineFound.p2())), lineScaled)) {
            return ToolResult::failure(tool_status::s_nCalcFailed,
                                       QStringLiteral("「%1」给的线太短，定不出方向").arg(pB->strName));
        }
        const QPointF ptA = *pA->result.geo.optPoint;
        const QPointF ptFootScaled = footOf(scaled(ptA), lineScaled);
        addItem("distance", QLineF(scaled(ptA), ptFootScaled).length(), QStringLiteral("距离"), QStringLiteral("px"),
                true);
        const QPointF ptFoot = footOf(ptA, lineB);
        result.listGraphics = {segment(ptA, ptFoot), cross(ptA), segment(lineFound.p1(), lineFound.p2())};
        return result;
    }
    // 20261126 ZJH 下面三种都是两条线
    const ToolRun* pA = geoOf(QStringLiteral("lineA"), QStringLiteral("第一条线"), QStringLiteral("线"));
    const ToolRun* pB = pA ? geoOf(QStringLiteral("lineB"), QStringLiteral("第二条线"), QStringLiteral("线")) : nullptr;
    if (!pB) {
        return failure;
    }
    const QLineF& segA = *pA->result.geo.optLine;
    const QLineF& segB = *pB->result.geo.optLine;
    GeoLine lineA, lineB, lineAs, lineBs;  // 20261126 ZJH 图上的直线、按标定拉伸后的直线
    if (!lineOf(segA, lineA) || !lineOf(segB, lineB) || !lineOf(QLineF(scaled(segA.p1()), scaled(segA.p2())), lineAs) ||
        !lineOf(QLineF(scaled(segB.p1()), scaled(segB.p2())), lineBs)) {
        return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("选的线太短，定不出方向"));
    }
    // 20261126 ZJH 两线距离：第一条线（量到的那一段）的中点到第二条直线的垂直距离
    if (strOp == QStringLiteral("l2l")) {
        const QPointF ptMid = segA.center();
        const QPointF ptFootScaled = footOf(scaled(ptMid), lineBs);
        addItem("distance", QLineF(scaled(ptMid), ptFootScaled).length(), QStringLiteral("距离"), QStringLiteral("px"),
                true);
        result.listGraphics = {segment(segA.p1(), segA.p2()), segment(segB.p1(), segB.p2()),
                               segment(ptMid, footOf(ptMid, lineB)), cross(ptMid, 5)};
        return result;
    }
    // 20261126 ZJH 两线的中线：方向是两条线方向的平均（第二条反着就先翻过来）；两条线平行时过正中间，不平行时过交点
    // （就是夹角小的那个角的平分线）。出中线角度（(−90, 90]）、中线中点 X / Y；几何结果是这条线和它的中点
    if (strOp == QStringLiteral("midline")) {
        // 20261126 ZJH 第二条线的方向和第一条反着（差 95° 以上）：翻过来再平均，平分的就是夹角小的那个角。
        // 两条线差不多垂直（85° ~ 95°）时两个角一样大，按夹角大小翻的话每一件都可能翻得不一样（中线一会儿朝这边一会儿
        // 朝那边）；这一段不翻，平分两条线各自方向之间的那个角，件和件之间是稳的
        constexpr double dFlipBelow = -0.0872;  // 20261126 ZJH cos 95°
        const QPointF ptDirB = QPointF::dotProduct(lineAs.dir, lineBs.dir) < dFlipBelow ? -lineBs.dir : lineBs.dir;
        const QPointF ptSum = lineAs.dir + ptDirB;
        const double dSumLen = std::hypot(ptSum.x(), ptSum.y());  // 20261126 ZJH 翻过以后夹角 ≤ 95°，不会是 0
        GeoLine lineMid;
        lineMid.dir = ptSum / dSumLen;
        const QPointF ptMidA = scaled(segA.center()), ptMidB = scaled(segB.center());
        // 20261126 ZJH 中线过哪：不平行过交点；平行过第一条线中点和它在第二条线上垂足的正中间
        if (!intersect(lineAs, lineBs, lineMid.pt)) {
            lineMid.pt = (ptMidA + footOf(ptMidA, lineBs)) / 2;
        }
        // 20261126 ZJH 画哪一段：两条线量到的那两段中点的中间，投到中线上当这一段的中点；长度取两段的平均
        const QPointF ptCenter = footOf((ptMidA + ptMidB) / 2, lineMid);
        const double dHalf = (QLineF(scaled(segA.p1()), scaled(segA.p2())).length() +
                              QLineF(scaled(segB.p1()), scaled(segB.p2())).length()) /
                             4;
        const QPointF ptP1 = unscaled(ptCenter - lineMid.dir * dHalf), ptP2 = unscaled(ptCenter + lineMid.dir * dHalf);
        const QPointF ptMid = unscaled(ptCenter);
        double dAngle = angleOf(lineMid.dir);  // 20261126 ZJH 中线的角度，归到 (−90, 90]
        while (dAngle > 90) {
            dAngle -= 180;
        }
        while (dAngle <= -90) {
            dAngle += 180;
        }
        addItem("lineAngle", dAngle, QStringLiteral("中线角度"), QStringLiteral("°"), true);
        addItem("x", ptMid.x(), QStringLiteral("中线中点 X"), QStringLiteral("px.x"), false);
        addItem("y", ptMid.y(), QStringLiteral("中线中点 Y"), QStringLiteral("px.y"), false);
        result.geo.optLine = QLineF(ptP1, ptP2);
        result.geo.optPoint = ptMid;
        result.listGraphics = {segment(segA.p1(), segA.p2()), segment(segB.p1(), segB.p2()), segment(ptP1, ptP2),
                               cross(ptMid, 5)};
        return result;
    }
    // 20261126 ZJH 两线夹角：0 ~ 90°（不管线的方向）；带方向的角度：从第一条转到第二条，逆时针为正，归到 (−90, 90]
    double dSigned = angleOf(lineBs.dir) - angleOf(lineAs.dir);
    while (dSigned > 90) {
        dSigned -= 180;
    }
    while (dSigned <= -90) {
        dSigned += 180;
    }
    QPointF ptCross;
    const bool bCross = intersect(lineA, lineB, ptCross);  // 20261126 ZJH 交点（平行时没有）
    if (strOp == QStringLiteral("angle")) {
        addItem("angle", std::abs(dSigned), QStringLiteral("夹角"), QStringLiteral("°"), true);
        addItem("angleSigned", dSigned, QStringLiteral("带方向的角度"), QStringLiteral("°"), false);
        result.listGraphics = {segment(segA.p1(), segA.p2()), segment(segB.p1(), segB.p2())};
        // 20261126 ZJH 有交点：两条边从量到的那段延长到交点，看得出夹的是哪个角
        if (bCross) {
            result.listGraphics.append(segment(segA.center(), ptCross));
            result.listGraphics.append(segment(segB.center(), ptCross));
            result.listGraphics.append(cross(ptCross, 5));
        }
        return result;
    }
    // 20261126 ZJH 两线交点：平行时没有交点，明确报
    if (!bCross) {
        return ToolResult::failure(tool_status::s_nCalcFailed,
                                   QStringLiteral("「%1」和「%2」差不多平行，没有交点").arg(pA->strName, pB->strName));
    }
    addItem("x", ptCross.x(), QStringLiteral("交点 X"), QStringLiteral("px.x"), true);
    addItem("y", ptCross.y(), QStringLiteral("交点 Y"), QStringLiteral("px.y"), true);
    result.geo.optPoint = ptCross;  // 20261126 ZJH 几何结果：交点（后面的几何运算能接着用）
    result.listGraphics = {segment(segA.center(), ptCross), segment(segB.center(), ptCross), cross(ptCross)};
    return result;  // 20261126 ZJH 成功
}

}  // namespace gw
