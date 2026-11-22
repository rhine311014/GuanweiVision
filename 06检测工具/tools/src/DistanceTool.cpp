// 20261122 ZJH 测距实现
#include "DistanceTool.h"

#include <cmath>
#include <numbers>

#include "gw/core/Follow.h"

namespace gw {

namespace {

constexpr double s_dDegToRad = std::numbers::pi / 180.0;  // 20261122 ZJH 度转弧度

// 20261122 ZJH 选卡尺的参数声明
// 参数: strKey - 存在品种里的键; strLabel - 界面名; strTip - 悬停说明
// 返回: 一个 ToolRef 参数，只能选卡尺
ParamDecl caliperRef(const QString& strKey, const QString& strLabel, const QString& strTip) {
    ParamDecl decl;
    decl.strKey = strKey;
    decl.strLabel = strLabel;
    decl.strTip = strTip;
    decl.eKind = ParamKind::ToolRef;
    decl.def = JsonNode::string(QString());          // 20261122 ZJH 缺省没选
    decl.listOptions = {QStringLiteral("caliper")};  // 20261122 ZJH 只能选卡尺
    return decl;
}

// 20261122 ZJH 一条过 ptA、方向 (dUx, dUy) 的直线裁到图里（0 ~ 宽−1、0 ~ 高−1）；和图不相交返回 false
bool clipToImage(const QPointF& ptA, double dUx, double dUy, int nWidth, int nHeight, QPointF& ptFrom, QPointF& ptTo) {
    double dTMin = -1e12, dTMax = 1e12;  // 20261122 ZJH 直线参数 t 的范围（点 = ptA + t·方向）
    // 20261122 ZJH 一个方向上的上下界：方向分量是 0 时点要在界内，否则收紧 t 的范围
    const auto bound = [&](double dP, double dU, double dLo, double dHi) {
        if (std::abs(dU) < 1e-12) {
            return dP >= dLo && dP <= dHi;
        }
        const double dT1 = (dLo - dP) / dU, dT2 = (dHi - dP) / dU;
        dTMin = std::max(dTMin, std::min(dT1, dT2));
        dTMax = std::min(dTMax, std::max(dT1, dT2));
        return true;
    };
    if (!bound(ptA.x(), dUx, 0, nWidth - 1.0) || !bound(ptA.y(), dUy, 0, nHeight - 1.0) || dTMin > dTMax) {
        return false;
    }
    ptFrom = ptA + QPointF(dUx, dUy) * dTMin;
    ptTo = ptA + QPointF(dUx, dUy) * dTMax;
    return true;
}

}  // namespace

// 20261122 ZJH 参数声明
QList<ParamDecl> DistanceTool::params() const {
    return {caliperRef(QStringLiteral("caliperA"), QStringLiteral("第一把卡尺"),
                       QStringLiteral("从哪把卡尺量起；距离沿这把卡尺的方向量（列表里只有排在测距前面的卡尺）")),
            caliperRef(QStringLiteral("caliperB"), QStringLiteral("第二把卡尺"),
                       QStringLiteral("量到哪把卡尺；它量到的边投到第一把卡尺的方向上算距离")),
            // 20261122 ZJH 用户 2026-11-22 要：能设图上显示直线还是线段（整图缩着看时十几像素的线段看不见）
            {QStringLiteral("display"),
             QStringLiteral("图上画成"),
             QStringLiteral("线段：只画量的那一段；直线：沿测量方向画一条贯穿整张图的直线，缩着看也看得见。"
                            "两种都在两个边点上画十字；只改画法，不改量出来的数"),
             QString(),
             ParamKind::Choice,
             JsonNode::string(QStringLiteral("segment")),
             0,
             0,
             {QStringLiteral("segment"), QStringLiteral("line")},
             {QStringLiteral("线段"), QStringLiteral("直线")}}};
}

// 20261122 ZJH 输出项
QList<ItemDecl> DistanceTool::items() const {
    return {{QStringLiteral("distance"), QStringLiteral("距离"), QStringLiteral("px")}};
}

// 20261122 ZJH 运行：两把卡尺量到的边点，量沿第一把卡尺方向的那一段
ToolResult DistanceTool::run(const ToolContext& ctx, const ParamSet& params) {
    // 20261122 ZJH 取一把卡尺量到的点；取不到时 failure 填失败结果、返回 false
    const auto pointOf = [&](const QString& strKey, const QString& strLabel, Pose2D& pose, ToolResult& failure) {
        const int nId = FrameRef::fromParam(params.text(strKey)).nLocatorId;  // 20261122 ZJH 选的工具 id（0 = 没选）
        // 20261122 ZJH 没选
        if (nId <= 0) {
            failure = ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("「%1」还没选").arg(strLabel));
            return false;
        }
        const ToolRun* pRun = nullptr;  // 20261122 ZJH 这一件上它的结果
        for (const ToolRun& run : ctx.listEarlier) {
            if (run.nToolId == nId) {
                pRun = &run;
            }
        }
        // 20261122 ZJH 不在测距前面（被删了，或者挪到了测距后面）
        if (!pRun) {
            failure = ToolResult::failure(
                tool_status::s_nCalcFailed,
                QStringLiteral("「%1」选的工具不在测距前面（被删了或挪到了后面），重新选一把").arg(strLabel));
            return false;
        }
        // 20261122 ZJH 卡尺这一件上没量到边
        if (!pRun->result.ok()) {
            failure = ToolResult::failure(tool_status::s_nNotFound,
                                          QStringLiteral("「%1」没量到边，没法测距").arg(pRun->strName));
            return false;
        }
        // 20261122 ZJH 选的不是量点的工具（旧方案里的、或者类型不对）
        if (!pRun->result.measured) {
            failure = ToolResult::failure(tool_status::s_nCalcFailed,
                                          QStringLiteral("「%1」不给边点，测距只能选卡尺").arg(pRun->strName));
            return false;
        }
        pose = *pRun->result.measured;
        return true;
    };
    const QString strDisplay = params.text(QStringLiteral("display"), QStringLiteral("segment"));  // 20261122 ZJH 画法
    // 20261122 ZJH 不认识的画法明确报（硬规则 8）
    if (strDisplay != QStringLiteral("segment") && strDisplay != QStringLiteral("line")) {
        return ToolResult::failure(tool_status::s_nCalcFailed,
                                   QStringLiteral("「图上画成」的值“%1”不认识，选线段或直线").arg(strDisplay));
    }
    Pose2D poseA, poseB;  // 20261122 ZJH 两把卡尺量到的点和方向
    ToolResult failure;
    if (!pointOf(QStringLiteral("caliperA"), QStringLiteral("第一把卡尺"), poseA, failure) ||
        !pointOf(QStringLiteral("caliperB"), QStringLiteral("第二把卡尺"), poseB, failure)) {
        return failure;
    }
    // 20261122 ZJH 第一把卡尺的方向（y 向下时逆时针为正，和卡尺一致）
    const double dUx = std::cos(poseA.dAngleDeg * s_dDegToRad);
    const double dUy = -std::sin(poseA.dAngleDeg * s_dDegToRad);
    const double dDx = poseB.dX - poseA.dX;         // 20261122 ZJH 两个边点横向差（像素）
    const double dDy = poseB.dY - poseA.dY;         // 20261122 ZJH 纵向差
    const double dAlongPx = dDx * dUx + dDy * dUy;  // 20261122 ZJH 沿方向的那一段（像素，带正负）
    double dValue = std::abs(dAlongPx);             // 20261122 ZJH 输出值（像素）
    // 20261122 ZJH 有标定、横竖比例不一样：先在毫米里投影，再折回“判定按横竖平均换算正好得到这个毫米数”的像素值
    // （判定把 px 长度乘横竖平均换毫米；斜着量时直接这样换会差）
    if (ctx.calib.isValid() && ctx.calib.dMmPerPxX != ctx.calib.dMmPerPxY) {
        const double dMx = dDx * ctx.calib.dMmPerPxX, dMy = dDy * ctx.calib.dMmPerPxY;  // 20261122 ZJH 差（毫米）
        const double dVx = dUx * ctx.calib.dMmPerPxX, dVy = dUy * ctx.calib.dMmPerPxY;  // 20261122 ZJH 方向（毫米）
        const double dLen = std::hypot(dVx, dVy);
        const double dAlongMm = dLen > 0 ? std::abs(dMx * dVx + dMy * dVy) / dLen : 0.0;
        dValue = dAlongMm / ((ctx.calib.dMmPerPxX + ctx.calib.dMmPerPxY) / 2.0);
    }
    ToolResult result;
    result.listItems.append({QStringLiteral("distance"), dValue, true, QStringLiteral("距离"), QStringLiteral("px")});
    // 20261122 ZJH 图上：从第一个边点沿方向画到第二个边点的投影处（量的就是这一段）
    Graphic line;
    line.eKind = Graphic::Kind::Line;
    line.pt1 = QPointF(poseA.dX, poseA.dY);
    line.pt2 = QPointF(poseA.dX + dUx * dAlongPx, poseA.dY + dUy * dAlongPx);
    const QPointF ptFoot = line.pt2;  // 20261122 ZJH 第二个边点在测量方向上的投影处
    // 20261122 ZJH 画成直线：沿测量方向延长到整张图的边上（没有图时照画线段）
    if (strDisplay == QStringLiteral("line") && !ctx.images.isEmpty() && !ctx.images.first().image.isNull()) {
        QPointF ptFrom, ptTo;
        if (clipToImage(line.pt1, dUx, dUy, ctx.images.first().image.width(), ctx.images.first().image.height(), ptFrom,
                        ptTo)) {
            line.pt1 = ptFrom;
            line.pt2 = ptTo;
        }
    }
    result.listGraphics.append(line);
    // 20261122 ZJH 第二个边点离这条线有偏移时，补一条线连过去，看得出投到了哪
    if (std::hypot(poseB.dX - ptFoot.x(), poseB.dY - ptFoot.y()) > 1.0) {
        Graphic link;
        link.eKind = Graphic::Kind::Line;
        link.pt1 = ptFoot;
        link.pt2 = QPointF(poseB.dX, poseB.dY);
        result.listGraphics.append(link);
    }
    // 20261122 ZJH 两个边点上各画一个十字（臂长 10 像素，画布上至少 4 个屏幕像素），量的是哪两处一眼看得出
    for (const Pose2D& pose : {poseA, poseB}) {
        Graphic cross;
        cross.eKind = Graphic::Kind::Cross;
        cross.pt1 = QPointF(pose.dX, pose.dY);
        cross.dRadius = 10;
        result.listGraphics.append(cross);
    }
    return result;  // 20261122 ZJH 成功
}

}  // namespace gw
