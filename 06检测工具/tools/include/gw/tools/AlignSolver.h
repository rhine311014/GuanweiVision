// 20261126 ZJH 对位（docs/17 第 2 节）要拟合的两步，用 HALCON 现成的算子：
//   标定：九点平移拿（像素，轴位）用 vector_to_hom_mat2d 拟合仿射，再拿四点旋转解旋转中心和 θ 的方向；
//   对位：各对位点和示教的目标都换成平台坐标，用 vector_to_rigid 求转角和平移，变成给 PLC 的 ΔX、ΔY、Δθ。
// 接口不带 HALCON 类型，界面和用例直接调。没有 HALCON 的机器上两个函数都明确回失败。
#pragma once

#include <QList>
#include <QMap>
#include <QPointF>
#include <QString>

#include "gw/core/Align.h"

namespace gw::align {

// 20261126 ZJH 拿走完的 13 个点拟合对位标定。
// 参数: listPoints - 每点实到的位姿、Mark 在图里的位置和角度、是不是旋转点（平移点至少 3 个不共线，旋转点至少 2 个）;
//       nImageWidth / nImageHeight - 图多大; dMaxResPx - 残差上限（像素，平移点、旋转点都按它）;
//       calibOut - 拟合结果（含每点残差、两段的 RMS；时间由调用方填）
// 返回: 成功 true。点不够、共线、平台没动、分不出 θ 往哪边转、有点的残差超上限时 false，strErr 说清第几点、差多少。
//       残差超限时 calibOut 照样填好（标定页、日志要看每点残差），但不能拿去用
// θ 往哪边转怎么定：看旋转时 Mark 自己的角度跟着往哪边变（圆形 Mark 看不出），再看弧往哪边弯（弧太短看不出）；
// 两样都看不出、或者两样说的相反，就不认（硬规则 8，不猜）
bool fitCalib(const QList<AlignCalibPoint>& listPoints, int nImageWidth, int nImageHeight, double dMaxResPx,
              AlignCalib& calibOut, QString& strErr);

// 20261126 ZJH 算一次对位。
// 参数: listPoints - 这一拍找到的各对位点; listTargets - 示教的目标（要和对位点对得上）;
//       mapCalibs - 相机 id -> 对位标定（用到的每台相机都要有）; recipe - 偏置、最大补偿量、形状容差、到位容差;
//       ptAxis - 拍这张图时的轴位 X、Y（旋转中心跟着它走）
// 返回的 Solution：bOk 为 true 时 dX / dY / dT 就是平台该走的补偿量；false 时 nCode 是该回给 PLC 的码
// （没标定、没示教、示教对不上 −8；算不出、补偿超限、形状对不上 −7），strWhy 一句中文原因
Solution solve(const QList<Point>& listPoints, const QList<AlignTarget>& listTargets,
               const QMap<int, AlignCalib>& mapCalibs, const AlignRecipe& recipe, const QPointF& ptAxis);

}  // namespace gw::align
