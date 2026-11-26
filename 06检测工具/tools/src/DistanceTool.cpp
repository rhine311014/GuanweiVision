// 20261122 ZJH 测距实现
#include "DistanceTool.h"

#include <cmath>
#include <numbers>

#include "gw/core/Executor.h"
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

}  // namespace

// 20261122 ZJH 参数声明
QList<ParamDecl> DistanceTool::params() const {
    return {caliperRef(QStringLiteral("caliperA"), QStringLiteral("第一把卡尺"),
                       QStringLiteral("从哪把卡尺量起；距离沿这把卡尺的方向量（列表里只有排在测距前面的卡尺）")),
            caliperRef(QStringLiteral("caliperB"), QStringLiteral("第二把卡尺"),
                       QStringLiteral("量到哪把卡尺；它量到的边投到第一把卡尺的方向上算距离"))};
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
        // 20261126 ZJH 评审改：它和测距中间隔着圆环展开：不是同一张图上的边点，不能放在一起量
        if (!sameImageSpace(*pRun, ctx.listEarlier)) {
            failure =
                ToolResult::failure(tool_status::s_nCalcFailed,
                                    QStringLiteral("「%1」和测距中间隔着圆环展开，不是同一张图上的位置，不能放在一起量")
                                        .arg(pRun->strName));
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
