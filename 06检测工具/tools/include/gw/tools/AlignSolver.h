// 20261126 ZJH 对位（docs/17 第 2 节）要拟合的两步，用 HALCON 现成的算子：
//   标定：九点平移拿（像素，轴位）用 vector_to_hom_mat2d 拟合仿射，再拿四点旋转解旋转中心和 θ 的方向；
//   对位：对象点和目标点（示教的或者现拍的）都换成平台坐标，求刚体变换，变成给 PLC 的 ΔX、ΔY、Δθ。
// 接口不带 HALCON 类型，界面和用例直接调。没有 HALCON 的机器上都明确回失败。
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

// 20261202 ZJH 两组点之间的刚体变换（只有旋转和平移）：listFrom 的每个点转 dPhiDeg 度（逆时针为正）再平移 ptShift，
// 落到 listTo 对应的点上。两组点个数要一样、至少 2 个，坐标相对同一个原点。
// strMethod：lsq 最小二乘（HALCON vector_to_rigid，各点的差均摊）；
//            diag 对角线交点对中心（只有 4 个点：点 1、3 和点 2、4 各连一条对角线，两组的交点对齐，
//                 转角取两条对角线各自转了多少的平均——两组的大小不一样时中心照样对得正）
// 返回 false：点不够、挤在一处、4 个点没按绕一圈的顺序排（对角线不相交）、HALCON 用不了；strErr 说清
bool fitRigid(const QList<QPointF>& listFrom, const QList<QPointF>& listTo, const QString& strMethod, double& dPhiDeg,
              QPointF& ptShift, QString& strErr);

// 20261202 ZJH 算一次工位的对位要用到的东西
struct StationInput {
    StationAlign setting;             // 20261202 ZJH 对位方式、算法、目标从哪来、机构
    QList<Capture> listObject;        // 20261202 ZJH 抓对象的各拍照位拍到的（按拍照号排好）
    QList<Capture> listTarget;        // 20261202 ZJH 目标现拍时：抓目标的各拍照位拍到的（按拍照号排好）
    AlignRecipe recipe;               // 20261202 ZJH 示教的目标（目标示教时用）、偏置、最大补偿量、形状容差、到位容差
    QMap<int, AlignCalib> mapCalibs;  // 20261202 ZJH 相机固定：相机 id -> 对位标定（用到的每台都要有）
    QMap<int, CameraCalib> mapNine;   // 20261202 ZJH 相机移动：相机 id -> 九点标定
    // 20261202 ZJH 相机固定：相机 id -> 它的对位标定为什么用不了（相机映射过期、来源相机没标定之类；没有就说“还没做对位标定”）
    QMap<int, QString> mapCalibWhy;
};

// 20261202 ZJH 算一次工位的对位（docs/17 第 2 节）。
// 相机固定、平台带着产品动：各点按各自相机的对位标定换成平台坐标；对象点减掉拍它那一刻的轴位（旋转中心跟着轴位走，
//   抓对象的几个拍照位之间平台只平移过也照样算，转过不行）；目标点（示教的像素或者现拍的）减掉最后一次拍对象时的轴位。
//   对象点 → 目标点求刚体变换，返回的 dX / dY / dT 就是平台该走的补偿量。
// 相机移动、产品不动：各点 = 拍照时的轴位 + 相对视野中心的毫米（九点标定）；以示教时各点的中心为基准点，
//   示教的点 → 现在的点求刚体变换，返回的 dX / dY = 基准点挪了多少，dT = 产品转了多少度（X 轴转向 Y 轴为正）。
// 返回的 Solution：bOk 为 false 时 nCode 是该回给 PLC 的码（没标定、没示教、点数和对位方式对不上、示教对不上 −8；
//   设置不对 −2；算不出、补偿超限、形状对不上 −7），strWhy 一句中文原因
Solution solveStation(const StationInput& input);

}  // namespace gw::align
