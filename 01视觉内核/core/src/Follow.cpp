// 20261119 ZJH 定位跟随实现
#include "gw/core/Follow.h"
#include "gw/core/Executor.h"

#include <cmath>
#include <numbers>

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
FrameRef expectedFrame(const Shot& shot, int nToolId, const std::function<bool(const ToolEntry&)>& fnTrainedLocator,
                       const std::function<int(const ToolEntry&)>& fnCameraOf) {
    FrameRef frame;  // 20261119 ZJH 缺省图像坐标
    // 20261125 ZJH 按相机分段：各段图像源的下标
    QList<int> listSegmentStarts;
    if (fnCameraOf) {
        for (const CameraSegment& segment : cameraSegments(shot, fnCameraOf)) {
            listSegmentStarts.append(segment.nSourceIndex);
        }
    }
    // 20261119 ZJH 从头走到这个工具，记下最近一个已训练定位工具
    for (int i = 0; i < shot.listTools.size(); ++i) {
        const ToolEntry& tool = shot.listTools[i];
        // 20261125 ZJH 进了新的一段：前一段的定位不跟
        if (listSegmentStarts.contains(i)) {
            frame = FrameRef{};
        }
        if (tool.nId == nToolId) {
            return frame;
        }
        // 20261126 ZJH 圆环展开之后是另一张图的坐标：它前面的定位不能再跟（它自己还跟前面的定位，所以放在上面那句后面）
        if (toolReshapesImage(tool.strType)) {
            frame = FrameRef{};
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
    // 20261122 ZJH 点和角度所在的那一层：最外层，或子对象（如搜索范围 search）
    const JsonNode* pHost = keys.isEmpty() ? nullptr : (keys.strGroup.isEmpty() ? &params : params.find(keys.strGroup));
    const JsonNode* pX = pHost && pHost->isObject() ? pHost->find(keys.strX) : nullptr;
    const JsonNode* pY = pHost && pHost->isObject() ? pHost->find(keys.strY) : nullptr;
    // 20261119 ZJH 没有框，或框还没摆过（参数里没有点）：只改 frame
    if (!pX || !pY || !pX->isNumber() || !pY->isNumber()) {
        return result;
    }
    const JsonNode* pAngle = keys.strAngle.isEmpty() ? nullptr : pHost->find(keys.strAngle);
    const double dAngle = pAngle && pAngle->isNumber() ? pAngle->toNumber() : 0.0;
    const PlacedPoint ptImage = toImage(poseFrom, pX->toNumber(), pY->toNumber(), dAngle);  // 20261119 ZJH 先到图像
    const PlacedPoint ptNew =
        fromImage(poseTo, ptImage.dX, ptImage.dY, ptImage.dAngleDeg);  // 20261119 ZJH 再到新坐标系
    JsonNode host = *pHost;  // 20261122 ZJH 改的是这一层的副本，子对象里别的键（宽高）原样带着
    host.set(keys.strX, JsonNode::number(ptNew.dX));
    host.set(keys.strY, JsonNode::number(ptNew.dY));
    // 20261119 ZJH 有角度才写角度
    if (!keys.strAngle.isEmpty()) {
        host.set(keys.strAngle, JsonNode::number(ptNew.dAngleDeg));
    }
    // 20261122 ZJH 写回：最外层就是 result 本身（保留刚改的 frame），子对象整个换掉
    if (keys.strGroup.isEmpty()) {
        host.set(QStringLiteral("frame"), JsonNode::string(frameTo.toParam()));
        return host;
    }
    result.set(keys.strGroup, host);
    return result;
}

// 20261122 ZJH 框摆好了没有
bool hasPlacedFrameBox(const JsonNode& params, const FrameKeys& keys) {
    // 20261122 ZJH 工具没有框
    if (keys.isEmpty() || !params.isObject()) {
        return false;
    }
    const JsonNode* pHost = keys.strGroup.isEmpty() ? &params : params.find(keys.strGroup);
    if (!pHost || !pHost->isObject()) {
        return false;  // 20261122 ZJH 子对象都没有（全图找）
    }
    const JsonNode* pX = pHost->find(keys.strX);
    const JsonNode* pY = pHost->find(keys.strY);
    if (!pX || !pY || !pX->isNumber() || !pY->isNumber()) {
        return false;  // 20261122 ZJH 还没摆过
    }
    // 20261122 ZJH 最外层的点不看宽高；子对象里的要宽高都大于 0（宽高 0 是“全图找”）
    if (keys.strGroup.isEmpty()) {
        return true;
    }
    const JsonNode* pW = pHost->find(QStringLiteral("w"));
    const JsonNode* pH = pHost->find(QStringLiteral("h"));
    return pW && pH && pW->isNumber() && pH->isNumber() && pW->toNumber() > 0 && pH->toNumber() > 0;
}

// 20261122 ZJH 局部矩形放到图上的外接正框
QRectF followedRect(const std::optional<Pose2D>& pose, double dX, double dY, double dW, double dH, double dAngleDeg) {
    const PlacedPoint ptC = toImage(pose, dX, dY, dAngleDeg);  // 20261122 ZJH 中心和图上的角度
    const double dRad = ptC.dAngleDeg * std::numbers::pi / 180.0;
    const double dCos = std::abs(std::cos(dRad));
    const double dSin = std::abs(std::sin(dRad));
    // 20261122 ZJH 转过的矩形四个角在横、竖方向上撑开的宽高
    const double dBoundW = dW * dCos + dH * dSin;
    const double dBoundH = dW * dSin + dH * dCos;
    return QRectF(ptC.dX - dBoundW / 2, ptC.dY - dBoundH / 2, dBoundW, dBoundH);  // 20261122 ZJH 中心不变的外接框
}

}  // namespace gw
