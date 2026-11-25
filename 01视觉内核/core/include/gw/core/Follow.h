// 20261119 ZJH 定位跟随（docs/01 第 6 节，硬规则 4）
// 跟随某定位工具的框，存成“这个定位工具坐标系”里的局部坐标，参数 frame = "tool:<定位工具id>"；
// 不跟随的存图像坐标，frame = "image"。运行时用这一件上找到的位姿把局部坐标变回图像坐标。
// 每个工具跟随的是排在它前面最近的、已训练的定位工具；不提供改跟随对象的选项。
// 定位工具被删、被挪、重新训练导致坐标系变了：按当前钉住的图把依赖它的框换算一次，图上位置不动。
#pragma once

#include <QMap>
#include <QRectF>
#include <QString>
#include <functional>
#include <optional>

#include "gw/core/Model.h"
#include "gw/core/Tool.h"

namespace gw {

// 20261119 ZJH 框所在坐标系：nLocatorId = 0 表示图像坐标
struct FrameRef {
    int nLocatorId = 0;
    bool operator==(const FrameRef&) const = default;
    QString toParam() const;                             // 20261119 ZJH "image" 或 "tool:<id>"
    static FrameRef fromParam(const QString& strFrame);  // 20261119 ZJH 不认识的写法当图像坐标
};

// 20261119 ZJH 某工具应该跟随谁：排在它前面最近的、bTrainedLocator 判为真的工具；没有则图像坐标
// fnTrainedLocator：给工具条目，回答它是不是已训练的定位工具
// 20261125 ZJH fnCameraOf（可不给）：图像源指定的相机；按相机分段（docs/11 Q23）时只跟本段的定位，进新的一段从图像坐标重来
FrameRef expectedFrame(const Shot& shot, int nToolId, const std::function<bool(const ToolEntry&)>& fnTrainedLocator,
                       const std::function<int(const ToolEntry&)>& fnCameraOf = {});

// 20261119 ZJH 把一个工具的几何参数从一个坐标系换到另一个，保持图上位置不动
// poseFrom / poseTo：两个坐标系在钉住的图上的位姿（图像坐标系传空）
// 返回换算后的参数（frame 也改好）；工具没有框（keys 为空）时只改 frame
JsonNode rebaseGeometry(const JsonNode& params, const FrameKeys& keys, const std::optional<Pose2D>& poseFrom,
                        const std::optional<Pose2D>& poseTo, const FrameRef& frameTo);

// 20261119 ZJH 局部（frame 坐标系）几何 -> 图像几何：点和角度
struct PlacedPoint {
    double dX = 0;
    double dY = 0;
    double dAngleDeg = 0;
};
PlacedPoint toImage(const std::optional<Pose2D>& pose, double dX, double dY, double dAngleDeg = 0);
PlacedPoint fromImage(const std::optional<Pose2D>& pose, double dX, double dY, double dAngleDeg = 0);

// 20261122 ZJH 工具的框摆好了没有：keys 在最外层时要有 x、y；在子对象里时子对象要在、x、y 是数、宽高都大于 0
bool hasPlacedFrameBox(const JsonNode& params, const FrameKeys& keys);

// 20261122 ZJH 局部坐标里的矩形（中心 dX、dY，宽 dW、高 dH，转 dAngleDeg 度）放到图上后的外接正框。
// 轮廓匹配的搜索范围跟随定位后可能是斜的，按外接框找：只会比画的大，不会切掉件
QRectF followedRect(const std::optional<Pose2D>& pose, double dX, double dY, double dW, double dH, double dAngleDeg);

}  // namespace gw
