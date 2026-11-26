// 20261126 ZJH 检测区域实现
#include "gw/core/Region.h"

#include <cmath>
#include <numbers>

#include "gw/core/Follow.h"

namespace gw {

namespace {

constexpr double s_dDegToRad = std::numbers::pi / 180.0;  // 20261126 ZJH 度转弧度

// 20261126 ZJH 区域方向的单位向量（y 向下时逆时针为正，和卡尺、训练框一致）
QPointF dirOf(double dAngleDeg) {
    return {std::cos(dAngleDeg * s_dDegToRad), -std::sin(dAngleDeg * s_dDegToRad)};
}
// 20261126 ZJH 垂直方向的单位向量
QPointF normalOf(double dAngleDeg) {
    return {std::sin(dAngleDeg * s_dDegToRad), std::cos(dAngleDeg * s_dDegToRad)};
}

// 20261126 ZJH 一个图上拖的几何参数（右栏不出格子）
// 参数: strKey - 键; strLabel - 名字; strTip - 悬停说明; dDef - 缺省值
// 返回: Geometry 类参数声明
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

}  // namespace

// 20261126 ZJH 区域坐标 -> 图像坐标
QPointF PlacedRegion::toImage(const QPointF& ptLocal) const {
    return ptCenter + dirOf(dAngleDeg) * ptLocal.x() + normalOf(dAngleDeg) * ptLocal.y();
}

// 20261126 ZJH 图像坐标 -> 区域坐标（两个方向互相垂直，点积就是坐标）
QPointF PlacedRegion::toLocal(const QPointF& ptImage) const {
    const QPointF ptRel = ptImage - ptCenter;
    return {QPointF::dotProduct(ptRel, dirOf(dAngleDeg)), QPointF::dotProduct(ptRel, normalOf(dAngleDeg))};
}

// 20261126 ZJH 四个角
QList<QPointF> PlacedRegion::corners() const {
    // 20261126 ZJH 矩形用宽高；圆、圆环用外接方框（正的，不跟方向）
    const bool bRect = eKind == RegionKind::Rect;
    const double dHalfW = bRect ? dW / 2 : dROut;
    const double dHalfH = bRect ? dH / 2 : dROut;
    const double dAngle = bRect ? dAngleDeg : 0.0;
    const QPointF ptU = dirOf(dAngle) * dHalfW;
    const QPointF ptV = normalOf(dAngle) * dHalfH;
    return QList<QPointF>{ptCenter - ptU - ptV, ptCenter + ptU - ptV, ptCenter + ptU + ptV, ptCenter - ptU + ptV};
}

// 20261126 ZJH 点在形状里
bool PlacedRegion::contains(const QPointF& ptImage) const {
    // 20261126 ZJH 矩形：换到区域坐标看两个方向
    if (eKind == RegionKind::Rect) {
        const QPointF ptLocal = toLocal(ptImage);
        return std::abs(ptLocal.x()) <= dW / 2 && std::abs(ptLocal.y()) <= dH / 2;
    }
    const double dDist = std::hypot(ptImage.x() - ptCenter.x(), ptImage.y() - ptCenter.y());
    // 20261126 ZJH 圆环：内外半径之间；圆：外半径以内
    return dDist <= dROut && (eKind == RegionKind::Circle || dDist >= dRIn);
}

// 20261126 ZJH 区域参数声明
QList<ParamDecl> regionParamDecls(double dW, double dH, double dROut) {
    ParamDecl frame = geometryDecl(QStringLiteral("frame"), QStringLiteral("跟随"),
                                   QStringLiteral("区域跟着哪个定位工具走（自动定，不用改）"), 0);
    frame.strUnit.clear();
    frame.def = JsonNode::string(QStringLiteral("image"));
    ParamDecl kind;
    kind.strKey = QStringLiteral("region");
    kind.strLabel = QStringLiteral("区域形状");
    kind.strTip = QStringLiteral(
        "在图上看哪一块：矩形（上边外面的圆点能转方向）、圆、圆环；"
        "形状里不要看的地方到「掩模」页用画笔涂掉");
    kind.eKind = ParamKind::Choice;
    kind.def = JsonNode::string(QStringLiteral("rect"));
    kind.listOptions = {QStringLiteral("rect"), QStringLiteral("circle"), QStringLiteral("ring")};
    kind.listOptionLabels = {QStringLiteral("矩形"), QStringLiteral("圆"), QStringLiteral("圆环")};
    ParamDecl mask;
    mask.strKey = QStringLiteral("mask");
    mask.strLabel = QStringLiteral("掩模");
    mask.strTip = QStringLiteral("画笔涂掉的地方不看（跟着区域走）");
    mask.eKind = ParamKind::Geometry;
    mask.def = JsonNode::array();
    return {frame,
            kind,
            geometryDecl(QStringLiteral("x"), QStringLiteral("中心 X"), QStringLiteral("区域中心"), 450),
            geometryDecl(QStringLiteral("y"), QStringLiteral("中心 Y"), QStringLiteral("区域中心"), 290),
            [] {
                ParamDecl angle = geometryDecl(QStringLiteral("angle"), QStringLiteral("方向"),
                                               QStringLiteral("矩形转了多少度（逆时针为正）"), 0);
                angle.strUnit = QStringLiteral("°");
                return angle;
            }(),
            geometryDecl(QStringLiteral("w"), QStringLiteral("宽"), QStringLiteral("矩形宽，图上拖角改"), dW),
            geometryDecl(QStringLiteral("h"), QStringLiteral("高"), QStringLiteral("矩形高，图上拖角改"), dH),
            geometryDecl(QStringLiteral("rIn"), QStringLiteral("内半径"), QStringLiteral("圆环内半径，图上拖改"),
                         dROut / 2),
            geometryDecl(QStringLiteral("rOut"), QStringLiteral("半径"),
                         QStringLiteral("圆的半径、圆环外半径，图上拖改"), dROut),
            mask};
}

// 20261126 ZJH 放到图上
bool placeRegion(const ParamSet& params, const std::optional<Pose2D>& pose, PlacedRegion& regionOut, QString& strErr) {
    const QString strKind = params.text(QStringLiteral("region"), QStringLiteral("rect"));
    PlacedRegion region;
    // 20261126 ZJH 形状：不认识的明确报（硬规则 8）
    if (strKind == QStringLiteral("rect")) {
        region.eKind = RegionKind::Rect;
    } else if (strKind == QStringLiteral("circle")) {
        region.eKind = RegionKind::Circle;
    } else if (strKind == QStringLiteral("ring")) {
        region.eKind = RegionKind::Ring;
    } else {
        strErr = QStringLiteral("「区域形状」的值“%1”不认识").arg(strKind);
        return false;
    }
    // 20261126 ZJH 中心、方向按跟随的位姿放到图上
    const PlacedPoint pt = gw::toImage(pose, params.number(QStringLiteral("x")), params.number(QStringLiteral("y")),
                                       params.number(QStringLiteral("angle")));
    region.ptCenter = QPointF(pt.dX, pt.dY);
    region.dAngleDeg = pt.dAngleDeg;
    region.dW = params.number(QStringLiteral("w"));
    region.dH = params.number(QStringLiteral("h"));
    region.dRIn = params.number(QStringLiteral("rIn"));
    region.dROut = params.number(QStringLiteral("rOut"));
    // 20261126 ZJH 尺寸不对：说清哪一项
    if (region.eKind == RegionKind::Rect && (region.dW < 1 || region.dH < 1)) {
        strErr = QStringLiteral("区域的宽、高要至少 1 像素（现在 %1 × %2）").arg(region.dW).arg(region.dH);
        return false;
    }
    if (region.eKind != RegionKind::Rect && region.dROut < 1) {
        strErr = QStringLiteral("区域的半径要至少 1 像素（现在 %1）").arg(region.dROut);
        return false;
    }
    if (region.eKind == RegionKind::Ring && (region.dRIn < 0 || region.dRIn >= region.dROut)) {
        strErr = QStringLiteral("圆环的内半径要比外半径小（现在内 %1、外 %2）").arg(region.dRIn).arg(region.dROut);
        return false;
    }
    // 20261126 ZJH 掩模点从区域坐标放到图上
    for (const RegionMaskDot& dot : regionMaskOf(params)) {
        region.listMask.append({region.toImage(dot.pt), dot.dR, dot.bErase});
    }
    regionOut = region;
    return true;  // 20261126 ZJH 放好了
}

// 20261126 ZJH 掩模参数读成点
QList<RegionMaskDot> regionMaskOf(const ParamSet& params) {
    QList<RegionMaskDot> listDots;
    const JsonNode* pMask = params.value(QStringLiteral("mask"));
    // 20261126 ZJH 没有掩模或不是数组：没有点
    if (!pMask || !pMask->isArray()) {
        return listDots;
    }
    for (const JsonNode& dot : pMask->items()) {
        const JsonNode* pU = dot.find(QStringLiteral("u"));
        const JsonNode* pV = dot.find(QStringLiteral("v"));
        const JsonNode* pR = dot.find(QStringLiteral("r"));
        const JsonNode* pE = dot.find(QStringLiteral("e"));
        // 20261126 ZJH 缺坐标、半径的点不要（手改坏的文件）
        if (!pU || !pV || !pR || pR->toNumber() <= 0) {
            continue;
        }
        listDots.append({QPointF(pU->toNumber(), pV->toNumber()), pR->toNumber(), pE && pE->toBool()});
    }
    return listDots;
}

// 20261126 ZJH 掩模点写成参数
JsonNode regionMaskParam(const QList<RegionMaskDot>& listDots) {
    std::vector<JsonNode> listItems;
    for (const RegionMaskDot& dot : listDots) {
        listItems.push_back(JsonNode::object({{"u", JsonNode::number(std::round(dot.pt.x() * 10) / 10)},
                                              {"v", JsonNode::number(std::round(dot.pt.y() * 10) / 10)},
                                              {"r", JsonNode::number(dot.dR)},
                                              {"e", JsonNode::boolean(dot.bErase)}}));
    }
    return JsonNode::array(std::move(listItems));
}

}  // namespace gw
