// 20261119 ZJH 定位跟随实现
#include "gw/core/Follow.h"

namespace gw {

// 20261119 ZJH 坐标系写成参数
QString FrameRef::toParam() const {
    return nLocatorId > 0 ? QStringLiteral("tool:%1").arg(nLocatorId) : QStringLiteral("image");
}

// 20261119 ZJH 参数读成坐标系
FrameRef FrameRef::fromParam(const QString& strFrame) {
    static const QString s_strPrefix = QStringLiteral("tool:");
    // 20261119 ZJH 不是跟随写法：图像坐标
    if (!strFrame.startsWith(s_strPrefix)) {
        return {};
    }
    bool bOk = false;
    const int nId = strFrame.mid(s_strPrefix.size()).toInt(&bOk);
    return bOk && nId > 0 ? FrameRef{nId} : FrameRef{};
}

// 20261119 ZJH 应该跟随谁
FrameRef expectedFrame(const Shot& shot, int nToolId, const std::function<bool(const ToolEntry&)>& fnTrainedLocator) {
    FrameRef frame;  // 20261119 ZJH 缺省图像坐标
    // 20261119 ZJH 从头走到这个工具，记下最近一个已训练定位工具
    for (const ToolEntry& tool : shot.listTools) {
        if (tool.nId == nToolId) {
            return frame;
        }
        if (fnTrainedLocator(tool)) {
            frame.nLocatorId = tool.nId;
        }
    }
    return frame;  // 20261119 ZJH 工具不在这个拍照位：按图像坐标
}

// 20261119 ZJH 局部 -> 图像
PlacedPoint toImage(const std::optional<Pose2D>& pose, double dX, double dY, double dAngleDeg) {
    // 20261119 ZJH 图像坐标系：原样
    if (!pose) {
        return {dX, dY, dAngleDeg};
    }
    const QPointF pt = poseToImage(*pose, QPointF(dX, dY));
    return {pt.x(), pt.y(), dAngleDeg + pose->dAngleDeg};
}

// 20261119 ZJH 图像 -> 局部
PlacedPoint fromImage(const std::optional<Pose2D>& pose, double dX, double dY, double dAngleDeg) {
    // 20261119 ZJH 图像坐标系：原样
    if (!pose) {
        return {dX, dY, dAngleDeg};
    }
    const QPointF pt = imageToPose(*pose, QPointF(dX, dY));
    return {pt.x(), pt.y(), dAngleDeg - pose->dAngleDeg};
}

// 20261119 ZJH 换坐标系，图上位置不动
JsonNode rebaseGeometry(const JsonNode& params, const FrameKeys& keys, const std::optional<Pose2D>& poseFrom,
                        const std::optional<Pose2D>& poseTo, const FrameRef& frameTo) {
    JsonNode result = params.isObject() ? params : JsonNode::object();
    result.set(QStringLiteral("frame"), JsonNode::string(frameTo.toParam()));
    const JsonNode* pX = keys.isEmpty() ? nullptr : params.find(keys.strX);
    const JsonNode* pY = keys.isEmpty() ? nullptr : params.find(keys.strY);
    // 20261119 ZJH 没有框，或框还没摆过（参数里没有点）：只改 frame
    if (!pX || !pY || !pX->isNumber() || !pY->isNumber()) {
        return result;
    }
    const JsonNode* pAngle = keys.strAngle.isEmpty() ? nullptr : params.find(keys.strAngle);
    const double dAngle = pAngle && pAngle->isNumber() ? pAngle->toNumber() : 0.0;
    const PlacedPoint ptImage = toImage(poseFrom, pX->toNumber(), pY->toNumber(), dAngle);  // 20261119 ZJH 先到图像
    const PlacedPoint ptNew =
        fromImage(poseTo, ptImage.dX, ptImage.dY, ptImage.dAngleDeg);  // 20261119 ZJH 再到新坐标系
    result.set(keys.strX, JsonNode::number(ptNew.dX));
    result.set(keys.strY, JsonNode::number(ptNew.dY));
    // 20261119 ZJH 有角度才写角度
    if (!keys.strAngle.isEmpty()) {
        result.set(keys.strAngle, JsonNode::number(ptNew.dAngleDeg));
    }
    return result;
}

}  // namespace gw
