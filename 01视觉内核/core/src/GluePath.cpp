// 20261126 ZJH 点胶胶路实现
#include "gw/core/GluePath.h"

#include <QLineF>
#include <cmath>
#include <numbers>

#include "gw/core/Follow.h"

namespace gw {

namespace {

constexpr double s_dDegToRad = std::numbers::pi / 180.0;  // 20261126 ZJH 度转弧度

// 20261126 ZJH 锚点方向的单位向量（y 向下时逆时针为正）
QPointF dirOf(double dAngleDeg) {
    return {std::cos(dAngleDeg * s_dDegToRad), -std::sin(dAngleDeg * s_dDegToRad)};
}
// 20261126 ZJH 垂直方向的单位向量
QPointF normalOf(double dAngleDeg) {
    return {std::sin(dAngleDeg * s_dDegToRad), std::cos(dAngleDeg * s_dDegToRad)};
}

// 20261126 ZJH 三点定的圆弧切成小段追加到 listOut（不含起点）；三点差不多共线时按两段直线
void appendArc(const QPointF& ptA, const QPointF& ptM, const QPointF& ptB, QList<QPointF>& listOut) {
    // 20261126 ZJH 外接圆圆心：两条中垂线的交点
    const double dAx = ptA.x(), dAy = ptA.y(), dBx = ptM.x(), dBy = ptM.y(), dCx = ptB.x(), dCy = ptB.y();
    const double dD = 2 * (dAx * (dBy - dCy) + dBx * (dCy - dAy) + dCx * (dAy - dBy));
    if (std::abs(dD) < 1e-6) {
        listOut << ptM << ptB;  // 20261126 ZJH 共线：两段直线
        return;
    }
    const double dA2 = dAx * dAx + dAy * dAy, dB2 = dBx * dBx + dBy * dBy, dC2 = dCx * dCx + dCy * dCy;
    const QPointF ptO((dA2 * (dBy - dCy) + dB2 * (dCy - dAy) + dC2 * (dAy - dBy)) / dD,
                      (dA2 * (dCx - dBx) + dB2 * (dAx - dCx) + dC2 * (dBx - dAx)) / dD);
    const double dR = QLineF(ptO, ptA).length();
    const double dTa = std::atan2(dAy - ptO.y(), dAx - ptO.x());
    double dTm = std::atan2(dBy - ptO.y(), dBx - ptO.x());
    double dTb = std::atan2(dCy - ptO.y(), dCx - ptO.x());
    // 20261126 ZJH 从 A 转到 B，要经过 M：先按正方向量，M 不在路上就换反方向
    const auto wrap = [](double dT) {
        while (dT < 0) {
            dT += 2 * std::numbers::pi;
        }
        while (dT >= 2 * std::numbers::pi) {
            dT -= 2 * std::numbers::pi;
        }
        return dT;
    };
    const double dSpanM = wrap(dTm - dTa);
    double dSpan = wrap(dTb - dTa);
    if (dSpanM > dSpan) {
        dSpan -= 2 * std::numbers::pi;  // 20261126 ZJH 反方向转
    }
    const int nSteps =
        std::max(2, static_cast<int>(std::ceil(std::abs(dSpan) * dR / 2.0)));  // 20261126 ZJH 每段 ≤ 2 px
    for (int k = 1; k <= nSteps; ++k) {
        const double dT = dTa + dSpan * k / nSteps;
        listOut << QPointF(ptO.x() + dR * std::cos(dT), ptO.y() + dR * std::sin(dT));
    }
}

}  // namespace

// 20261126 ZJH 锚点坐标 -> 图像坐标
QPointF PlacedGluePath::toImage(const QPointF& ptLocal) const {
    return ptAnchor + dirOf(dAngleDeg) * ptLocal.x() + normalOf(dAngleDeg) * ptLocal.y();
}

// 20261126 ZJH 图像坐标 -> 锚点坐标
QPointF PlacedGluePath::toLocal(const QPointF& ptImage) const {
    const QPointF ptRel = ptImage - ptAnchor;
    return {QPointF::dotProduct(ptRel, dirOf(dAngleDeg)), QPointF::dotProduct(ptRel, normalOf(dAngleDeg))};
}

// 20261126 ZJH 连成密折线
QList<QPointF> PlacedGluePath::dense() const {
    QList<QPointF> listOut;
    if (listNodes.size() < 2) {
        return listOut;
    }
    QList<GlueNode> listSeq = listNodes;
    listSeq.first().bArc = false;  // 20261126 ZJH 起点不能是圆弧经过点
    // 20261126 ZJH 闭合：末尾再接回起点；不闭合时终点不能是圆弧经过点
    if (bClosed) {
        listSeq.append({listNodes.first().pt, false});
    } else {
        listSeq.last().bArc = false;
    }
    listOut << listSeq.first().pt;
    for (int i = 0; i + 1 < listSeq.size();) {
        // 20261126 ZJH 下一个点是圆弧经过点、再下一个点在：三点一段圆弧
        if (listSeq[i + 1].bArc && i + 2 < listSeq.size()) {
            appendArc(listSeq[i].pt, listSeq[i + 1].pt, listSeq[i + 2].pt, listOut);
            i += 2;
        } else {
            listOut << listSeq[i + 1].pt;
            i += 1;
        }
    }
    return listOut;  // 20261126 ZJH 从起点起
}

// 20261126 ZJH 沿折线等间距取点
QList<PathSample> samplePath(const QList<QPointF>& listDense, double dSpacing, bool bClosed) {
    QList<PathSample> listSamples;
    if (listDense.size() < 2 || dSpacing <= 0) {
        return listSamples;
    }
    QList<double> listCum{0};  // 20261126 ZJH 每个点离起点的路程
    for (int i = 1; i < listDense.size(); ++i) {
        listCum << listCum.last() + QLineF(listDense[i - 1], listDense[i]).length();
    }
    const double dTotal = listCum.last();
    if (dTotal <= 0) {
        return listSamples;
    }
    // 20261126 ZJH 闭合：按整圈均分，间距最接近 dSpacing；不闭合：从半个间距起每隔 dSpacing 一个
    const int nCount = bClosed ? std::max(1, static_cast<int>(std::lround(dTotal / dSpacing)))
                               : static_cast<int>(std::floor(dTotal / dSpacing + 0.5));
    const double dStep = bClosed ? dTotal / nCount : dSpacing;
    int nSeg = 1;  // 20261126 ZJH 当前在哪一段（listDense[nSeg-1] → listDense[nSeg]）
    for (int k = 0; k < std::max(nCount, 1); ++k) {
        const double dS = dStep * (k + 0.5);
        if (dS > dTotal) {
            break;
        }
        while (nSeg < listDense.size() - 1 && listCum[nSeg] < dS) {
            ++nSeg;
        }
        const QPointF ptA = listDense[nSeg - 1], ptB = listDense[nSeg];
        const double dLen = listCum[nSeg] - listCum[nSeg - 1];
        const double dT = dLen > 0 ? (dS - listCum[nSeg - 1]) / dLen : 0;
        const QPointF ptDir = dLen > 0 ? (ptB - ptA) / dLen : QPointF(1, 0);
        listSamples.append({ptA + (ptB - ptA) * dT, ptDir, dS});
    }
    return listSamples;  // 20261126 ZJH 从起点往后
}

// 20261126 ZJH 胶路参数声明
QList<ParamDecl> gluePathParamDecls() {
    const auto geometry = [](const QString& strKey, const QString& strLabel, const QString& strTip, JsonNode def) {
        ParamDecl decl;
        decl.strKey = strKey;
        decl.strLabel = strLabel;
        decl.strTip = strTip;
        decl.eKind = ParamKind::Geometry;
        decl.def = std::move(def);
        return decl;
    };
    return {
        geometry(QStringLiteral("frame"), QStringLiteral("跟随"),
                 QStringLiteral("胶路跟着哪个定位工具走（自动定，不用改）"), JsonNode::string(QStringLiteral("image"))),
        geometry(QStringLiteral("x"), QStringLiteral("锚点 X"), QStringLiteral("胶路的锚点"), JsonNode::number(450)),
        geometry(QStringLiteral("y"), QStringLiteral("锚点 Y"), QStringLiteral("胶路的锚点"), JsonNode::number(290)),
        geometry(QStringLiteral("angle"), QStringLiteral("锚点方向"), QStringLiteral("胶路转了多少度"),
                 JsonNode::number(0)),
        geometry(QStringLiteral("path"), QStringLiteral("胶路"),
                 QStringLiteral("示教的胶路：〔画胶路〕在图上点出来，或者〔沿胶自动描〕"), JsonNode::array()),
        [] {
            ParamDecl decl;  // 20261126 ZJH 首尾相连：右栏一个勾（自动描会按描到的定）
            decl.strKey = QStringLiteral("closed");
            decl.strLabel = QStringLiteral("首尾相连");
            decl.strTip = QStringLiteral("胶路是一圈：最后一个点连回第一个点，那一段也放卡尺");
            decl.eKind = ParamKind::Bool;
            decl.def = JsonNode::boolean(false);
            return decl;
        }()};
}

// 20261126 ZJH 放到图上
bool placeGluePath(const ParamSet& params, const std::optional<Pose2D>& pose, PlacedGluePath& pathOut,
                   QString& strErr) {
    PlacedGluePath path;
    const PlacedPoint pt = gw::toImage(pose, params.number(QStringLiteral("x")), params.number(QStringLiteral("y")),
                                       params.number(QStringLiteral("angle")));
    path.ptAnchor = QPointF(pt.dX, pt.dY);
    path.dAngleDeg = pt.dAngleDeg;
    path.bClosed = params.boolean(QStringLiteral("closed"));
    if (const JsonNode* pPath = params.value(QStringLiteral("path")); pPath && pPath->isArray()) {
        for (const JsonNode& node : pPath->items()) {
            const JsonNode* pU = node.find(QStringLiteral("u"));
            const JsonNode* pV = node.find(QStringLiteral("v"));
            // 20261126 ZJH 缺坐标的点不要（手改坏的文件）
            if (!pU || !pV) {
                continue;
            }
            const JsonNode* pA = node.find(QStringLiteral("a"));
            path.listNodes.append({path.toImage(QPointF(pU->toNumber(), pV->toNumber())), pA && pA->toBool()});
        }
    }
    // 20261126 ZJH 胶路还没示教
    if (path.listNodes.size() < 2) {
        strErr = QStringLiteral("还没示教胶路：按〔画胶路〕在好件图上沿胶点出来，或者〔沿胶自动描〕");
        return false;
    }
    pathOut = path;
    return true;  // 20261126 ZJH 放好了
}

// 20261126 ZJH 图上画的胶路存成参数
QList<JsonMember> gluePathParams(const QList<GlueNode>& listImageNodes, const std::optional<Pose2D>& pose) {
    PlacedGluePath path;
    // 20261126 ZJH 锚点放在点的中心，方向和跟随的位姿一致（局部方向 0）
    QPointF ptSum;
    for (const GlueNode& node : listImageNodes) {
        ptSum += node.pt;
    }
    path.ptAnchor = listImageNodes.isEmpty() ? QPointF() : ptSum / listImageNodes.size();
    path.dAngleDeg = pose ? pose->dAngleDeg : 0.0;
    const PlacedPoint ptLocal = fromImage(pose, path.ptAnchor.x(), path.ptAnchor.y(), path.dAngleDeg);
    std::vector<JsonNode> listItems;
    for (const GlueNode& node : listImageNodes) {
        const QPointF ptUv = path.toLocal(node.pt);
        listItems.push_back(JsonNode::object({{"u", JsonNode::number(std::round(ptUv.x() * 100) / 100)},
                                              {"v", JsonNode::number(std::round(ptUv.y() * 100) / 100)},
                                              {"a", JsonNode::boolean(node.bArc)}}));
    }
    return {{QStringLiteral("x"), JsonNode::number(ptLocal.dX)},
            {QStringLiteral("y"), JsonNode::number(ptLocal.dY)},
            {QStringLiteral("angle"), JsonNode::number(ptLocal.dAngleDeg)},
            {QStringLiteral("path"), JsonNode::array(std::move(listItems))}};
}

}  // namespace gw
