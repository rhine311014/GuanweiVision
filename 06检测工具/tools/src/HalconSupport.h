// 20261119 ZJH HALCON 工具共用：图像转换、沿卡尺量边、读写框参数（只在 tools 内部用，HALCON 类型不出本模块）
#pragma once

#include <halconcpp/HalconCpp.h>

#include <QList>
#include <optional>

#include "gw/core/Follow.h"
#include "gw/core/Tool.h"

namespace gw {

// 20261119 ZJH gw::Image -> HImage（拷贝像素；彩图转灰度）。空图或不支持的格式返回 false
// 20261128 ZJH 同一张图（同一块缓冲）最近转过就直接给那一份，不再拷（docs/11 第 12 节）。给出去的 HALCON 图
// 几个工具、几条线程共用，只能读：不要对它用 overpaint_region、set_grayval、paint_* 这类就地改像素的算子，
// 也不要往 GetImagePointer1 拿到的指针里写（要改先 CopyImage 出一份自己的）
bool toHImage(const Image& img, HalconCpp::HImage& hoOut);
// 20261120 ZJH HImage（单通道 byte）-> gw::Image（拷贝像素，Mono8）
Image fromHImage(const HalconCpp::HImage& hoImage);

// 20261119 ZJH 这一件上的第一张图，转好 HALCON 图；失败时 resultOut 是 −102 / −103
bool firstImage(const ToolContext& ctx, HalconCpp::HImage& hoOut, int& nWidth, int& nHeight, ToolResult& resultOut);

// 20261119 ZJH 一条边：沿卡尺从起点量的距离、图像坐标、幅度（正 = 沿卡尺方向由暗变亮）
struct EdgePoint {
    double dPos = 0;
    double dX = 0;
    double dY = 0;
    double dAmp = 0;
};

// 20261119 ZJH 一把卡尺的测量结果
struct CaliperScan {
    QList<double> listProfile;   // 20261119 ZJH 投影灰度曲线
    QList<EdgePoint> listEdges;  // 20261119 ZJH 全部超过边强度的边，按位置排序
};

// 20261119 ZJH 卡尺：中心、方向（度，逆时针为正）、半长、半宽；沿方向量边
// 返回: 成功 true；卡尺有一部分在图外返回 false（调用方报 −105）
bool scanCaliper(const HalconCpp::HImage& hoImage, int nWidth, int nHeight, double dCx, double dCy, double dAngleDeg,
                 double dHalfLen, double dHalfWidth, double dSigma, double dThreshold, CaliperScan& scanOut);

// 20261119 ZJH 边的极性过滤：any 都要；light 只要由暗变亮（沿卡尺方向）；dark 只要由亮变暗
bool polarityAccepts(const QString& strPolarity, double dAmp);

// 20261119 ZJH 框所在坐标系的位姿：参数 frame 是 tool:<id> 时用这一件上定位工具的位姿，否则图像坐标
std::optional<Pose2D> framePose(const ToolContext& ctx, const ParamSet& params);

// 20261119 ZJH 点是否在图里（留 nMargin 像素边）
bool insideImage(double dX, double dY, int nWidth, int nHeight, double dMargin = 0);

// 20261119 ZJH 拿 HALCON 剩余时间设成算子超时（毫秒，至少 1）
int remainingMs(const ToolContext& ctx);

// 20261120 ZJH 选项参数的值得是认得的；全认得返回空，否则返回一句原因（「标签」的值“x”不认识）
QString badChoice(const ParamSet& params, const QList<ParamDecl>& listDecls);

// 20261120 ZJH 平滑不能超过卡尺半长的一半（再大一条边都量不出来）；合格返回空，否则返回一句原因
QString badSigma(double dSigma, double dHalfLen);

}  // namespace gw
