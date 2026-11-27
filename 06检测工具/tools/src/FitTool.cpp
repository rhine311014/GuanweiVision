// 20261126 ZJH 多点拟合实现
#include "FitTool.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "gw/core/Executor.h"
#include "gw/core/Follow.h"

namespace gw {

namespace {

constexpr double s_dRadToDeg = 180.0 / std::numbers::pi;  // 20261126 ZJH 弧度转度
constexpr int s_nMaxPoints = 6;                           // 20261126 ZJH 最多选几个点

// 20261126 ZJH 给得出点的工具类型（下拉里只列这些；和几何运算的一样，加上多点拟合自己）
const QStringList s_listPointTypes{QStringLiteral("shape"), QStringLiteral("caliper"), QStringLiteral("line"),
                                   QStringLiteral("circle"), QStringLiteral("blob"), QStringLiteral("geometry"),
                                   QStringLiteral("corner"), QStringLiteral("rectangle"), QStringLiteral("pitch"),
                                   QStringLiteral("edgeflaw"), QStringLiteral("fit"),
                                   // 20261127 ZJH 第三批：极值点（那个尖）、找椭圆（中心）
                                   QStringLiteral("extreme"), QStringLiteral("ellipse"),
                                   // 20261127 ZJH AI 找线（线段中点）、AI 匹配（定位点）
                                   QStringLiteral("ailine"), QStringLiteral("aimatch")};

}  // namespace

// 20261126 ZJH 参数声明
QList<ParamDecl> FitTool::params() const {
    ParamDecl what;
    what.strKey = QStringLiteral("what");
    what.strLabel = QStringLiteral("拟合什么");
    what.strTip = QStringLiteral("直线：至少选 2 个点；圆：至少选 3 个点。下面选了几个就用几个");
    what.eKind = ParamKind::Choice;
    what.def = JsonNode::string(QStringLiteral("line"));
    what.listOptions = {QStringLiteral("line"), QStringLiteral("circle")};
    what.listOptionLabels = {QStringLiteral("直线"), QStringLiteral("圆")};
    QList<ParamDecl> listDecls{what};
    for (int n = 1; n <= s_nMaxPoints; ++n) {
        ParamDecl point;
        point.strKey = QStringLiteral("p%1").arg(n);
        point.strLabel = QStringLiteral("第 %1 个点").arg(n);
        point.strTip = QStringLiteral(
            "选前面一个给得出点的工具：轮廓匹配（定位点）、卡尺（边点）、找线（线段中点）、找圆（圆心）、"
            "斑点（最大斑点中心）、几何运算（交点）、找角点（角点）、找矩形（中心）……；用不上就不选");
        point.eKind = ParamKind::ToolRef;
        point.def = JsonNode::string(QString());  // 20261126 ZJH 缺省没选
        point.listOptions = s_listPointTypes;
        listDecls.append(point);
    }
    return listDecls;
}

// 20261126 ZJH 输出项（直线、圆各出用得上的几项）
QList<ItemDecl> FitTool::items() const {
    return {{QStringLiteral("angle"), QStringLiteral("角度"), QStringLiteral("°")},
            {QStringLiteral("diameter"), QStringLiteral("直径"), QStringLiteral("px")},
            {QStringLiteral("centerX"), QStringLiteral("圆心 X"), QStringLiteral("px.x")},
            {QStringLiteral("centerY"), QStringLiteral("圆心 Y"), QStringLiteral("px.y")},
            {QStringLiteral("roundness"), QStringLiteral("圆度"), QStringLiteral("px")},
            {QStringLiteral("maxDev"), QStringLiteral("最大偏差"), QStringLiteral("px")},
            {QStringLiteral("rms"), QStringLiteral("拟合残差"), QStringLiteral("px")},
            {QStringLiteral("points"), QStringLiteral("点数"), QString()}};
}

// 20261126 ZJH 运行
ToolResult FitTool::run(const ToolContext& ctx, const ParamSet& params) {
    const QString strWhat = params.text(QStringLiteral("what"), QStringLiteral("line"));
    // 20261126 ZJH 不认识的选项：明确说
    if (strWhat != QStringLiteral("line") && strWhat != QStringLiteral("circle")) {
        return ToolResult::failure(tool_status::s_nCalcFailed,
                                   QStringLiteral("「拟合什么」的值“%1”不认识").arg(strWhat));
    }
    const bool bCircle = strWhat == QStringLiteral("circle");
    // 20261126 ZJH 取选了的各个点（图像坐标）
    QList<QPointF> listPoints;
    for (int n = 1; n <= s_nMaxPoints; ++n) {
        const int nId = FrameRef::fromParam(params.text(QStringLiteral("p%1").arg(n))).nLocatorId;
        // 20261126 ZJH 这一个没选
        if (nId <= 0) {
            continue;
        }
        const ToolRun* pRun = nullptr;
        for (const ToolRun& run : ctx.listEarlier) {
            pRun = run.nToolId == nId ? &run : pRun;
        }
        // 20261126 ZJH 不在前面（删了、挪到后面了）
        if (!pRun) {
            return ToolResult::failure(
                tool_status::s_nCalcFailed,
                QStringLiteral("「第 %1 个点」选的工具不在多点拟合前面（被删了或挪到了后面），重新选一个").arg(n));
        }
        // 20261126 ZJH 它这一件上没找到
        if (!pRun->result.ok()) {
            return ToolResult::failure(tool_status::s_nNotFound,
                                       QStringLiteral("「%1」没找到，没法拟合").arg(pRun->strName));
        }
        if (!pRun->result.geo.optPoint) {
            return ToolResult::failure(tool_status::s_nCalcFailed,
                                       QStringLiteral("「%1」这一件上给不出点").arg(pRun->strName));
        }
        // 20261126 ZJH 评审改：它和多点拟合中间隔着圆环展开：不是同一张图上的点，不能放在一起拟合
        if (!sameImageSpace(*pRun, ctx.listEarlier)) {
            return ToolResult::failure(
                tool_status::s_nCalcFailed,
                QStringLiteral("「%1」和多点拟合中间隔着圆环展开，不是同一张图上的点，不能放在一起拟合")
                    .arg(pRun->strName));
        }
        listPoints.append(*pRun->result.geo.optPoint);
    }
    const int nNeed = bCircle ? 3 : 2;
    if (listPoints.size() < nNeed) {
        return ToolResult::failure(tool_status::s_nCalcFailed,
                                   QStringLiteral("拟合%1至少要选 %2 个点，现在选了 %3 个")
                                       .arg(bCircle ? QStringLiteral("圆") : QStringLiteral("直线"))
                                       .arg(nNeed)
                                       .arg(listPoints.size()));
    }
    // 20261126 ZJH 有标定且横竖比例不一样：先把坐标按比例拉伸到“毫米 / 平均比例”的像素里再拟合，长度按平均比例
    // 换回毫米正好是真的毫米数，角度是真的角度（和几何运算同一个办法）；画图、给后面用的几何再换回图像坐标
    double dSx = 1, dSy = 1;
    if (ctx.calib.isValid() && ctx.calib.dMmPerPxX != ctx.calib.dMmPerPxY) {
        const double dAvg = (ctx.calib.dMmPerPxX + ctx.calib.dMmPerPxY) / 2.0;
        dSx = ctx.calib.dMmPerPxX / dAvg;
        dSy = ctx.calib.dMmPerPxY / dAvg;
    }
    const auto unscaled = [&](const QPointF& pt) { return QPointF(pt.x() / dSx, pt.y() / dSy); };
    QList<QPointF> listScaled;
    QPointF ptMean;  // 20261126 ZJH 各点的平均（拉伸后的坐标）
    for (const QPointF& pt : listPoints) {
        listScaled.append(QPointF(pt.x() * dSx, pt.y() * dSy));
        ptMean += listScaled.last();
    }
    const double dN = static_cast<double>(listScaled.size());
    ptMean /= dN;
    ToolResult result;
    const auto addItem = [&](const char* pKey, double dValue, const QString& strLabel, const QString& strUnit,
                             bool bJudge) {
        result.listItems.append({QLatin1String(pKey), dValue, true, strLabel, strUnit, bJudge});
    };
    // 20261126 ZJH 用到的各个点画小十字
    const auto markPoints = [&] {
        for (const QPointF& pt : listPoints) {
            Graphic mark;
            mark.eKind = Graphic::Kind::Cross;
            mark.pt1 = pt;
            mark.dRadius = 4;
            result.listGraphics.append(mark);
        }
    };
    double dSxx = 0, dSyy = 0, dSxy = 0;  // 20261126 ZJH 各点相对平均的二阶矩
    for (const QPointF& pt : listScaled) {
        const QPointF ptD = pt - ptMean;
        dSxx += ptD.x() * ptD.x();
        dSyy += ptD.y() * ptD.y();
        dSxy += ptD.x() * ptD.y();
    }
    if (!bCircle) {
        // 20261126 ZJH 直线：过平均点、沿各点散得最开的方向（总体最小二乘，线怎么斜都一样准）
        if (dSxx + dSyy < 1e-9) {
            return ToolResult::failure(tool_status::s_nCalcFailed,
                                       QStringLiteral("选的几个点都在同一个地方，定不出直线"));
        }
        const double dTheta = 0.5 * std::atan2(2 * dSxy, dSxx - dSyy);  // 20261126 ZJH 主方向（图像坐标，y 向下）
        const QPointF ptDir(std::cos(dTheta), std::sin(dTheta));
        const QPointF ptNormal(-ptDir.y(), ptDir.x());
        double dMaxDev = 0, dSumSq = 0, dLo = 1e18, dHi = -1e18;
        for (const QPointF& pt : listScaled) {
            const double dDev = QPointF::dotProduct(pt - ptMean, ptNormal);  // 20261126 ZJH 点到线的有向距离
            const double dAlong = QPointF::dotProduct(pt - ptMean, ptDir);   // 20261126 ZJH 沿线的位置
            dMaxDev = std::max(dMaxDev, std::abs(dDev));
            dSumSq += dDev * dDev;
            dLo = std::min(dLo, dAlong);
            dHi = std::max(dHi, dAlong);
        }
        // 20261126 ZJH 角度：逆时针为正（图像 y 向下，取 −dy），归到 (−90, 90]
        double dAngle = std::atan2(-ptDir.y(), ptDir.x()) * s_dRadToDeg;
        if (dAngle > 90) {
            dAngle -= 180;
        } else if (dAngle <= -90) {
            dAngle += 180;
        }
        addItem("angle", dAngle, QStringLiteral("角度"), QStringLiteral("°"), true);
        addItem("maxDev", dMaxDev, QStringLiteral("最大偏差"), QStringLiteral("px"), true);
        addItem("rms", std::sqrt(dSumSq / dN), QStringLiteral("拟合残差"), QStringLiteral("px"), false);
        addItem("points", dN, QStringLiteral("点数"), QString(), false);
        // 20261126 ZJH 图上、几何结果：线上最靠两头的两个点之间那一段（换回图像坐标）
        const QLineF lineFound(unscaled(ptMean + ptDir * dLo), unscaled(ptMean + ptDir * dHi));
        Graphic line;
        line.eKind = Graphic::Kind::Line;
        line.pt1 = lineFound.p1();
        line.pt2 = lineFound.p2();
        result.listGraphics.append(line);
        markPoints();
        result.geo.optLine = lineFound;
        result.geo.optPoint = lineFound.center();
        return result;  // 20261126 ZJH 成功
    }
    // 20261126 ZJH 圆：代数最小二乘（解 3 元一次方程组）。以平均点为原点，圆心 (a, b) 满足
    // Sxx·a + Sxy·b = Σx(x²+y²)/2，Sxy·a + Syy·b = Σy(x²+y²)/2，半径² = a² + b² + (Sxx + Syy) / n
    double dSxz = 0, dSyz = 0;
    for (const QPointF& pt : listScaled) {
        const QPointF ptD = pt - ptMean;
        const double dZ = ptD.x() * ptD.x() + ptD.y() * ptD.y();
        dSxz += ptD.x() * dZ;
        dSyz += ptD.y() * dZ;
    }
    const double dDet = dSxx * dSyy - dSxy * dSxy;
    // 20261126 ZJH 几个点差不多在一条直线上（或挤在一起）：定不出圆。按“散开的程度”相对判，和点离得远近无关
    if (dDet < 1e-6 * (dSxx + dSyy) * (dSxx + dSyy) || dSxx + dSyy < 1e-9) {
        return ToolResult::failure(tool_status::s_nCalcFailed,
                                   QStringLiteral("选的几个点差不多在一条直线上（或挤在一起），拟合不出圆"));
    }
    const double dA = (dSxz * dSyy - dSyz * dSxy) / (2 * dDet);
    const double dB = (dSyz * dSxx - dSxz * dSxy) / (2 * dDet);
    const double dRadius = std::sqrt(dA * dA + dB * dB + (dSxx + dSyy) / dN);
    const QPointF ptCenterScaled = ptMean + QPointF(dA, dB);
    double dMin = 1e18, dMax = -1e18, dSumSq = 0;
    for (const QPointF& pt : listScaled) {
        const double dDist = std::hypot(pt.x() - ptCenterScaled.x(), pt.y() - ptCenterScaled.y());
        dMin = std::min(dMin, dDist);
        dMax = std::max(dMax, dDist);
        dSumSq += (dDist - dRadius) * (dDist - dRadius);
    }
    const QPointF ptCenter = unscaled(ptCenterScaled);  // 20261126 ZJH 圆心（图像坐标）
    addItem("diameter", 2 * dRadius, QStringLiteral("直径"), QStringLiteral("px"), true);
    addItem("centerX", ptCenter.x(), QStringLiteral("圆心 X"), QStringLiteral("px.x"), true);
    addItem("centerY", ptCenter.y(), QStringLiteral("圆心 Y"), QStringLiteral("px.y"), true);
    addItem("roundness", dMax - dMin, QStringLiteral("圆度"), QStringLiteral("px"), false);
    addItem("rms", std::sqrt(dSumSq / dN), QStringLiteral("拟合残差"), QStringLiteral("px"), false);
    addItem("points", dN, QStringLiteral("点数"), QString(), false);
    Graphic circle;
    circle.eKind = Graphic::Kind::Circle;
    circle.pt1 = ptCenter;
    circle.dRadius = dRadius;
    Graphic cross;
    cross.eKind = Graphic::Kind::Cross;
    cross.pt1 = ptCenter;
    cross.dRadius = 6;
    result.listGraphics = {circle, cross};
    markPoints();
    result.geo.optCircle = GeoCircle{ptCenter, dRadius};
    result.geo.optPoint = ptCenter;
    return result;  // 20261126 ZJH 成功
}

}  // namespace gw
