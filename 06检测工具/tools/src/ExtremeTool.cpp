// 20261127 ZJH 极值点实现
#include "ExtremeTool.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

#include "HalconGuard.h"
#include "HalconSupport.h"

namespace gw {

using namespace HalconCpp;

namespace {

constexpr double s_dDegToRad = std::numbers::pi / 180.0;  // 20261127 ZJH 度转弧度
constexpr int s_nMaxMarks = 120;                          // 20261127 ZJH 卡尺不超过这么多把时，每个边点画一个小十字
constexpr double s_dPlateau = 0.5;                        // 20261127 ZJH 挨着的卡尺高度差在这以内算同一段平顶（像素）

// 20261127 ZJH 方向单位向量（y 向下时逆时针为正）
QPointF dirOf(double dAngleDeg) {
    return {std::cos(dAngleDeg * s_dDegToRad), -std::sin(dAngleDeg * s_dDegToRad)};
}
// 20261127 ZJH 方向的法向（向右转 90°）
QPointF normalOf(double dAngleDeg) {
    return {std::sin(dAngleDeg * s_dDegToRad), std::cos(dAngleDeg * s_dDegToRad)};
}

// 20261127 ZJH 一个数字参数声明
// 参数: strKey - 键; strLabel - 名字; strTip - 悬停说明; strUnit - 单位; dDef / dMin / dMax - 缺省和范围; bInteger - 整数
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

// 20261127 ZJH 图上拖的几何参数（右栏不出格子）
ParamDecl geometryDecl(const QString& strKey, const QString& strLabel, const QString& strTip, double dDef) {
    ParamDecl decl = numberDecl(strKey, strLabel, strTip, QStringLiteral("px"), dDef, 0, 0);
    decl.eKind = ParamKind::Geometry;
    return decl;
}

// 20261127 ZJH 一个选项参数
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

// 20261127 ZJH 一个十字
Graphic crossAt(const QPointF& pt, double dArm) {
    Graphic cross;
    cross.eKind = Graphic::Kind::Cross;
    cross.pt1 = pt;
    cross.dRadius = dArm;
    return cross;
}

}  // namespace

// 20261127 ZJH 参数声明
QList<ParamDecl> ExtremeTool::params() const {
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
        geometryDecl(QStringLiteral("x"), QStringLiteral("中心 X"), QStringLiteral("框的中心"), 450),
        geometryDecl(QStringLiteral("y"), QStringLiteral("中心 Y"), QStringLiteral("框的中心"), 290),
        numberDecl(QStringLiteral("angle"), QStringLiteral("角度"),
                   QStringLiteral("卡尺量的方向（图上的箭头）：从件里指向要找的那个尖。0° 朝右，90° 朝上"),
                   QStringLiteral("°"), 0, -180, 180),  // 20261127 ZJH 缺省 0°：和别的斜框一样（待确认 413）
        numberDecl(QStringLiteral("halfLen"), QStringLiteral("半长"),
                   QStringLiteral("每把卡尺沿箭头方向的一半长度：最高的和最低的尖都要落在框里，还要留点余量。"
                                  "尖伸出了框顶的那把卡尺一条边也取不到，会被当成空当跳过"),
                   QStringLiteral("px"), 60, 3, 5000),
        numberDecl(QStringLiteral("width"), QStringLiteral("宽度"),
                   QStringLiteral("横着排卡尺的总宽：要盖住所有要比的尖（一排引脚、一个焊点的整个顶）"),
                   QStringLiteral("px"), 200, 4, 20000),
        choiceDecl(QStringLiteral("which"), QStringLiteral("找哪个点"),
                   QStringLiteral("沿箭头最远的：每把卡尺取箭头方向上最后一条边，再挑走得最远的那个（最高点、针尖）；"
                                  "沿箭头最近的：每把取第一条边，再挑最近的那个（最矮的一根）。"
                                  "要找最矮的一根、要看齐不齐（高低差）时，框底边得压在这排尖上，别把根部（件的本体）"
                                  "框进去：不然尖和尖之间的空当里取到的是本体那条边，最近的就成了它"),
                   QStringLiteral("far"), {QStringLiteral("far"), QStringLiteral("near")},
                   {QStringLiteral("沿箭头最远的"), QStringLiteral("沿箭头最近的")}),
        numberDecl(QStringLiteral("calipers"), QStringLiteral("卡尺数"),
                   QStringLiteral("横着排几把卡尺：排得越密，越细的尖越不会从两把卡尺中间漏过去"), QString(), 40, 3,
                   1000, true),
        numberDecl(QStringLiteral("caliperWidth"), QStringLiteral("卡尺宽度"),
                   QStringLiteral("每把卡尺的横向宽度：比要找的尖窄，尖才不会被两边的背景抹平"), QStringLiteral("px"),
                   4, 1, 200),
        choiceDecl(QStringLiteral("polarity"), QStringLiteral("极性"),
                   QStringLiteral("沿箭头方向边是由暗变亮还是由亮变暗；都行 = 不管"), QStringLiteral("any"),
                   {QStringLiteral("light"), QStringLiteral("dark"), QStringLiteral("any")},
                   {QStringLiteral("由暗变亮"), QStringLiteral("由亮变暗"), QStringLiteral("都行")}),
        numberDecl(QStringLiteral("threshold"), QStringLiteral("边强度"), QStringLiteral("灰度变化小于它的不算边"),
                   QString(), 20, 1, 255),
        numberDecl(QStringLiteral("sigma"), QStringLiteral("平滑"), QStringLiteral("找边前的平滑程度"),
                   QStringLiteral("px"), 1.0, 0.4, 25),
    };
}

// 20261127 ZJH 输出项
QList<ItemDecl> ExtremeTool::items() const {
    return {{QStringLiteral("height"), QStringLiteral("高度"), QStringLiteral("px")},
            {QStringLiteral("x"), QStringLiteral("极值点 X"), QStringLiteral("px.x")},
            {QStringLiteral("y"), QStringLiteral("极值点 Y"), QStringLiteral("px.y")},
            {QStringLiteral("range"), QStringLiteral("高低差"), QStringLiteral("px")},
            {QStringLiteral("points"), QStringLiteral("取到边的卡尺数"), QString()}};
}

// 20261127 ZJH 运行
ToolResult ExtremeTool::run(const ToolContext& ctx, const ParamSet& params) {
    return guardedHalcon([&]() -> ToolResult {
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult result;
        // 20261127 ZJH 没图
        if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
            return result;
        }
        // 20261127 ZJH 框在这一件上的位置和方向（跟随定位时按定位结果换算）
        const PlacedPoint pt = toImage(framePose(ctx, params), params.number(QStringLiteral("x")),
                                       params.number(QStringLiteral("y")), params.number(QStringLiteral("angle")));
        const QPointF ptCenter(pt.dX, pt.dY);
        const double dHalfLen = params.number(QStringLiteral("halfLen"), 60);  // 20261127 ZJH 卡尺沿箭头的一半长度
        const double dAlong = params.number(QStringLiteral("width"), 200);     // 20261127 ZJH 横着排卡尺的总宽
        const double dSigma = params.number(QStringLiteral("sigma"), 1.0);
        const double dThreshold = params.number(QStringLiteral("threshold"), 20);
        // 20261127 ZJH 选项值不认识、平滑比卡尺半长的一半还大：明确说
        for (const QString& strBad : {badChoice(params, this->params()), badSigma(dSigma, dHalfLen)}) {
            if (!strBad.isEmpty()) {
                return ToolResult::failure(tool_status::s_nCalcFailed, strBad);
            }
        }
        const int nCalipers = std::max(3, static_cast<int>(params.number(QStringLiteral("calipers"), 40)));
        const double dHalfWidth = params.number(QStringLiteral("caliperWidth"), 4) / 2;
        const QString strPolarity = params.text(QStringLiteral("polarity"), QStringLiteral("any"));
        const bool bFar = params.text(QStringLiteral("which"), QStringLiteral("far")) == QStringLiteral("far");
        const QPointF ptDir = dirOf(pt.dAngleDeg);        // 20261127 ZJH 箭头方向
        const QPointF ptNormal = normalOf(pt.dAngleDeg);  // 20261127 ZJH 横着排卡尺的方向
        std::vector<EdgePoint> vecEdges;                  // 20261127 ZJH 每把取到边的卡尺留一个边点
        std::vector<int> vecCaliper;                      // 20261127 ZJH 和 vecEdges 一一对应：是第几把卡尺取到的
        vecEdges.reserve(static_cast<size_t>(nCalipers));
        vecCaliper.reserve(static_cast<size_t>(nCalipers));
        int nOutside = 0;  // 20261127 ZJH 出图的卡尺
        for (int k = 0; k < nCalipers; ++k) {
            // 20261127 ZJH 第 k 把卡尺的中心：沿横向等距排
            const QPointF ptAt = ptCenter + ptNormal * (-dAlong / 2 + dAlong * (k + 0.5) / nCalipers);
            CaliperScan scan;
            // 20261127 ZJH 这一把出图了：记下来，后面整个报出图（最远的那个点可能正好在图外，不能当没事）
            if (!scanCaliper(hoImage, nWidth, nHeight, ptAt.x(), ptAt.y(), pt.dAngleDeg, dHalfLen, dHalfWidth, dSigma,
                             dThreshold, scan)) {
                ++nOutside;
                continue;
            }
            // 20261127 ZJH 这一把上合乎极性的边里：找最远的取最后一条，找最近的取第一条（边按位置从小到大排好了）
            int nPick = -1;
            for (int i = 0; i < scan.listEdges.size(); ++i) {
                if (!polarityAccepts(strPolarity, scan.listEdges[i].dAmp)) {
                    continue;
                }
                nPick = i;
                if (!bFar) {
                    break;  // 20261127 ZJH 找最近的：第一条合乎极性的就是
                }
            }
            if (nPick >= 0) {
                vecEdges.push_back(scan.listEdges[nPick]);
                vecCaliper.push_back(k);
            }
        }
        // 20261127 ZJH 有卡尺出图：最远 / 最近的那个点可能就在图外，量出来的不可信，明确报
        if (nOutside > 0) {
            return ToolResult::failure(
                tool_status::s_nOutOfImage,
                nOutside == nCalipers
                    ? QStringLiteral("框跑到图外面了")
                    : QStringLiteral("框有一部分跑到图外面了（%1 把卡尺里 %2 把出了图）").arg(nCalipers).arg(nOutside));
        }
        // 20261127 ZJH 一把也没取到边
        if (vecEdges.empty()) {
            return ToolResult::failure(
                tool_status::s_nNotFound,
                QStringLiteral("%1 把卡尺一条边也没取到；把边强度调低，或者把框挪到要量的东西上、看看极性")
                    .arg(nCalipers));
        }
        // 20261127 ZJH 挑沿箭头最远（或最近）的那个边点；顺便记最远、最近差多少
        size_t nBest = 0;
        double dMin = vecEdges.front().dPos, dMax = vecEdges.front().dPos;
        for (size_t i = 1; i < vecEdges.size(); ++i) {
            dMin = std::min(dMin, vecEdges[i].dPos);
            dMax = std::max(dMax, vecEdges[i].dPos);
            if (bFar ? vecEdges[i].dPos > vecEdges[nBest].dPos : vecEdges[i].dPos < vecEdges[nBest].dPos) {
                nBest = i;
            }
        }
        const EdgePoint& best = vecEdges[nBest];
        // 20261127 ZJH 尖是平的（一根引脚的顶有好几把卡尺一样高）时，极值点取这一段平顶的正中间，不取碰巧高出
        // 一丝的那一把（那样位置会在平顶上左右乱跳）。平顶 = 和最远的那把挨着排、高度差不超过 s_dPlateau 的那几把
        size_t nLeft = nBest, nRight = nBest;
        while (nLeft > 0 && vecCaliper[nLeft - 1] == vecCaliper[nLeft] - 1 &&
               std::abs(vecEdges[nLeft - 1].dPos - best.dPos) <= s_dPlateau) {
            --nLeft;
        }
        while (nRight + 1 < vecEdges.size() && vecCaliper[nRight + 1] == vecCaliper[nRight] + 1 &&
               std::abs(vecEdges[nRight + 1].dPos - best.dPos) <= s_dPlateau) {
            ++nRight;
        }
        // 20261127 ZJH 平顶两头两个边点的正中间，再沿箭头挪到最远那把的高度上（高度按最远的那把算，不取平均）
        const QPointF ptMidTop =
            (QPointF(vecEdges[nLeft].dX, vecEdges[nLeft].dY) + QPointF(vecEdges[nRight].dX, vecEdges[nRight].dY)) / 2;
        const double dMidPos = (vecEdges[nLeft].dPos + vecEdges[nRight].dPos) / 2;
        const QPointF ptBest = ptMidTop + ptDir * (best.dPos - dMidPos);
        // 20261127 ZJH 高度：极值点沿箭头离框底边（箭头尾那一头）多远。框跟着定位走，所以它就是尖相对件的高度
        result.listItems = {
            {QStringLiteral("height"), best.dPos, true, QStringLiteral("高度"), QStringLiteral("px")},
            // 20261127 ZJH 以下缺省不判（判定表里打勾才判）。评审改：位置也不缺省判——几根一样高时极值点落在哪一根上
            // 是说不准的，缺省判了会无缘无故 NG；要卡针尖偏没偏再到判定表里打勾
            {QStringLiteral("x"), ptBest.x(), true, QStringLiteral("极值点 X"), QStringLiteral("px.x"), false},
            {QStringLiteral("y"), ptBest.y(), true, QStringLiteral("极值点 Y"), QStringLiteral("px.y"), false},
            {QStringLiteral("range"), dMax - dMin, true, QStringLiteral("高低差"), QStringLiteral("px"), false},
            {QStringLiteral("points"), static_cast<double>(vecEdges.size()), true, QStringLiteral("取到边的卡尺数"),
             QString(), false},
        };
        // 20261127 ZJH 过极值点、和箭头垂直的那条线（横贯整个框）：框底边沿箭头走 best.dPos 的地方
        const QPointF ptOnAxis = ptCenter + ptDir * (best.dPos - dHalfLen);
        Graphic line;
        line.eKind = Graphic::Kind::Line;
        line.pt1 = ptOnAxis - ptNormal * (dAlong / 2);
        line.pt2 = ptOnAxis + ptNormal * (dAlong / 2);
        result.listGraphics.append(line);
        // 20261127 ZJH 卡尺不太多时每个边点画一个小十字，看得出这一排的高低
        if (nCalipers <= s_nMaxMarks) {
            for (const EdgePoint& edge : vecEdges) {
                result.listGraphics.append(crossAt(QPointF(edge.dX, edge.dY), 2));
            }
        }
        result.listGraphics.append(crossAt(ptBest, 7));
        // 20261127 ZJH 几何结果：极值点；过它横着的那条线
        result.geo.optPoint = ptBest;
        result.geo.optLine = QLineF(line.pt1, line.pt2);
        return result;  // 20261127 ZJH 成功
    });
}

}  // namespace gw
