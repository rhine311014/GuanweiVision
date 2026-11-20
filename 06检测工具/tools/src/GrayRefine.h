// 20261119 ZJH 灰度精修（轮廓匹配的第二级）：在 HALCON 找到的位姿上，按模板边缘带的灰度做最小二乘，把位置和角度再细调
// 原理（借鉴 Quartz 形状匹配的思路，代码自写）：轮廓匹配只用边缘点拟合，细长的标记沿边方向几乎不受约束；
// 改用训练图边缘带上每个像素的灰度，未知量是 位置 X、Y、角度 θ、亮度增益 a、偏移 b，
// 残差 = a·I(位姿映射后的点) + b − 模板灰度，高斯牛顿迭代，Huber 权重压住脏点和划痕。
// 两边都先做同样的高斯平滑，用双三次插值取值和梯度。发散（挪得太远、增益离谱、点跑出图）就不用，保留原来的结果。
// 纯 C++，不依赖 HALCON
#pragma once

#include <QByteArray>
#include <QPointF>
#include <QString>
#include <functional>
#include <vector>

#include "gw/core/Geometry.h"
#include "gw/core/Image.h"

namespace gw {

// 20261119 ZJH 灰度模板：边缘带上的采样点（相对定位点、角度 0 时的局部坐标）和平滑后的灰度；
// 另存一份整个训练框的网格采样（原始灰度），候选认人用——细长的标记和别处的直边轮廓几乎一样，框里的其余内容才分得开
struct GrayTemplate {
    double dSigma = 1.0;         // 20261119 ZJH 平滑的高斯 σ（像素），运行时用同一个
    std::vector<float> vecU;     // 20261119 ZJH 边缘带采样点局部 x
    std::vector<float> vecV;     // 20261119 ZJH 边缘带采样点局部 y
    std::vector<float> vecT;     // 20261119 ZJH 边缘带采样点灰度（平滑后）
    std::vector<float> vecBoxU;  // 20261119 ZJH 整框网格采样点局部 x
    std::vector<float> vecBoxV;  // 20261119 ZJH 整框网格采样点局部 y
    std::vector<float> vecBoxT;  // 20261119 ZJH 整框网格采样点灰度（原始）

    bool isEmpty() const { return vecU.empty(); }
    QByteArray serialize() const;                                      // 20261119 ZJH 存成模板文件
    static bool deserialize(const QByteArray& ba, GrayTemplate& out);  // 20261119 ZJH 读模板文件；坏了返回 false
};

// 20261119 ZJH 从训练图建灰度模板
// 参数: img - 训练图（灰度或彩色，彩色按亮度）；dBoxX/Y/W/H - 训练框（中心 + 宽高，图像坐标）；
//       ptOrigin - 定位点（图像坐标）；dSigma - 平滑 σ；nMaxSamples - 最多取多少个点；
//       fnMasked - 像素 (x, y) 被画笔涂掉了返回 true（这些像素不进模板），空表示没有掩模；
//       fnEdgeKeep - 精修用的边缘带采样只取它返回 true 的像素（去碎边时只取主要边那条带），空表示不限；
//       整框网格（认人、灰度相似度用）不受它限制
// 返回: 成功 true；框里没有清楚的边返回 false 并填原因
bool buildGrayTemplate(const Image& img, double dBoxX, double dBoxY, double dBoxW, double dBoxH,
                       const QPointF& ptOrigin, double dSigma, int nMaxSamples, GrayTemplate& tplOut, QString& strErr,
                       const std::function<bool(int, int)>& fnMasked = {},
                       const std::function<bool(int, int)>& fnEdgeKeep = {});

// 20261120 ZJH 圆盘灰度模板（只填整框网格那三列）：以 ptCenter 为圆心、dRadius 为半径的圆里等间距取点，
// 局部坐标相对 ptCenter；图外和涂掉的像素不取。旋转对称的标记靠它（框外一圈）分头尾，用 boxCorrelation 比
// 返回: 取到的点够、灰度有变化返回 true
bool buildDiscTemplate(const Image& img, const QPointF& ptCenter, double dRadius, GrayTemplate& tplOut,
                       const std::function<bool(int, int)>& fnMasked = {});

// 20261119 ZJH 整框灰度相关系数：模板放在 pose 处，和图上灰度的相关系数（-1~1，双线性取值）；
// 一大半采样点在图外返回 −1。用来在几个分数相近的候选里认出真的那个
// dScaleX、dScaleY：找到的件相对模板的横、纵缩放（不缩放为 1）
double boxCorrelation(const Image& img, const GrayTemplate& tpl, const Pose2D& pose, double dScaleX = 1,
                      double dScaleY = 1);

// 20261119 ZJH 精修结果
struct RefineResult {
    bool bOk = false;     // 20261119 ZJH 收敛了、没发散
    Pose2D pose;          // 20261119 ZJH 精修后的定位点位姿
    double dCorr = 0;     // 20261119 ZJH 模板灰度和图上灰度的相关系数（-1~1）
    int nIterations = 0;  // 20261119 ZJH 迭代次数
    QString strWhy;       // 20261119 ZJH 没成功的原因（日志用）
};

// 20261119 ZJH 精修：从 poseInit（定位点位姿）出发细调位置和角度
// 参数: dMaxShiftPx - 允许离开起点的最大距离；dMaxAngleDeg - 允许转的最大角度
RefineResult refineGrayPose(const Image& img, const GrayTemplate& tpl, const Pose2D& poseInit, double dMaxShiftPx = 1.5,
                            double dMaxAngleDeg = 1.0);

}  // namespace gw
