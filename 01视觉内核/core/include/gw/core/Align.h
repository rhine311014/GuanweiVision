// 20261126 ZJH 对位（docs/17）：给 PLC 出 ΔX、ΔY、Δθ。这里是不用 HALCON 的那一半——坐标换算、标定走位的过程、
// 从一拍的结果里取对位点、把刚体变换的结果变成补偿量（偏置、超限、形状、到位）、标定和对位的 CSV。
// 20261202 ZJH 对位按工位配（用户 2026-12-02 定）：工位里「对位抓点」的拍照位各抓几个点，合起来按工位的对位方式
// （2V2 ~ 5V5：几个对象点对几个目标点）算一次；目标示教一次或者每次现拍。
// 拟合（HALCON 的 vector_to_hom_mat2d、vector_to_rigid）在 gw/tools/AlignSolver 里。
//
// 机构（docs/17 第 1 节）：相机固定不动，产品跟着对位平台动；平台在位姿 (X, Y, θ) 时，原点状态下的点 p 到了
//   R(θ)·(p − c) + c + (X, Y)，c 是旋转中心——旋转中心跟着 X、Y 走。
// 平台坐标：方向 = 平台 X、Y 轴，原点 = 轴位 X = 0、Y = 0 时旋转中心所在的位置，单位 mm。
//   相机固定，所以图里一个像素对着的平台坐标不变（AlignCalib 的 6 个系数）；平台在 (X0, Y0) 时旋转中心就在平台坐标 (X0, Y0)。
// 角度：图里的角度照 Geometry.h（度，屏幕上逆时针为正）；平台坐标里的角度按数学上的逆时针为正；
//   平台 θ 增大对应平台坐标里转 nThetaSign · Δθ。
#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QMap>
#include <QPointF>
#include <QString>
#include <utility>

#include "gw/core/Model.h"
#include "gw/core/ShotResult.h"

namespace gw::align {

constexpr int s_nMaxPoints = 5;        // 20261126 ZJH 最多几个对位点（20261202 ZJH 5V5）
constexpr int s_nMinPoints = 2;        // 20261202 ZJH 最少几个（一个点定不出角度，用户定：不做 1V1）
constexpr int s_nTranslatePoints = 9;  // 20261126 ZJH 标定：九点平移
constexpr int s_nRotatePoints = 4;     // 20261126 ZJH 标定：四点旋转

// 20261126 ZJH ================================================================ 换算

// 20261126 ZJH 图像坐标 → 平台坐标 mm（calib 要 isValid）
QPointF pixelToStage(const AlignCalib& calib, const QPointF& ptPx);
// 20261126 ZJH 平台坐标 → 图像坐标（上面的逆）
QPointF stageToPixel(const AlignCalib& calib, const QPointF& ptMm);
// 20261126 ZJH 平台坐标里的一段位移在图里是多少像素（只用线性部分的逆）
QPointF stageToPixelDelta(const AlignCalib& calib, const QPointF& ptMm);
// 20261126 ZJH 图里的一个方向（度，屏幕上逆时针为正）在平台坐标里朝哪（度，数学上逆时针为正）
double pixelAngleToStage(const AlignCalib& calib, double dAngleDeg);
// 20261126 ZJH 标定的比例（mm / 像素，图像 X、Y 两个方向各一个）：标定页显示用
std::pair<double, double> calibScale(const AlignCalib& calib);
// 20261126 ZJH 角度折到 (−180, 180]
double wrapDeg(double dDeg);

// 20261202 ZJH ================================================================ 相机映射（docs/17 第 2.5 节）

// 20261202 ZJH 这台相机图里的一点在来源相机的图里是哪（map 要 isValid）
QPointF mapToSource(const CameraMap& map, const QPointF& ptPx);
// 20261202 ZJH 相机映射 + 来源相机的对位标定 = 这台相机能用的对位标定（像素 → 平台坐标，θ 方向同来源相机）。
// 返回 false：映射没做、来源相机没做对位标定、来源相机的图大小和做映射时不一样（strWhy 说清）
bool composeCalib(const CameraMap& map, const AlignCalib& calibFrom, AlignCalib& calibOut, QString& strWhy);
// 20261202 ZJH 这台相机对位时用哪份标定：自己做过对位标定用自己的；没做过、有映射的拿映射和来源相机的标定合成。
// 都没有返回 false，strWhy 说清差什么（“还没做对位标定”“映射的来源相机还没做对位标定”……）
bool effectiveCalib(const Project& project, int nCameraId, AlignCalib& calibOut, QString& strWhy);

// 20261126 ZJH ================================================================ 标定走位

// 20261126 ZJH 平台的一个位姿：轴位 X、Y（mm）和角度 θ（度）
struct StagePose {
    double dX = 0;
    double dY = 0;
    double dT = 0;
};

// 20261126 ZJH 标定要走的 13 个点（只填目标和 bRotate）：先九点平移（以起点为中心的 3 × 3，蛇形，θ 不动），
// 再四点旋转（回到起点的 X、Y，θ 走 −α、−α/2、+α/2、+α，一路往一个方向转，不带反向间隙）
QList<AlignCalibPoint> calibTargets(const StagePose& start, double dStepMm, double dRotDeg);

// 20261126 ZJH 一次对位标定的走位过程（docs/17 第 4.2 节）：标定开始记下起点和 13 个目标，每次走位完成核对到位、收一个点
struct CalibRun {
    bool bActive = false;                // 20261126 ZJH 标定中
    int nStationId = 0;                  // 20261126 ZJH 哪个工位发起的
    int nShotNo = 0;                     // 20261126 ZJH 用的拍照号
    int nCameraId = 0;                   // 20261126 ZJH 标的是哪台相机
    StagePose start;                     // 20261126 ZJH 起点（标定完成时回给 PLC，让它走回去）
    QList<AlignCalibPoint> listTargets;  // 20261126 ZJH 13 个目标
    QList<AlignCalibPoint> listPoints;   // 20261126 ZJH 已经收到的点
    int nImageWidth = 0;                 // 20261126 ZJH Mark 那张图多大（各点要一样）
    int nImageHeight = 0;
    QDateTime dtStart;  // 20261126 ZJH 标定开始的时间（原始点文件名用）

    void begin(int nStation, int nShot, int nCamera, const StagePose& poseStart, double dStepMm, double dRotDeg);
    // 20261126 ZJH 下一个要走的点（从 0 起；等于目标数 = 都走完了）
    int nextIndex() const { return static_cast<int>(listPoints.size()); }
    bool finished() const { return bActive && listPoints.size() >= listTargets.size(); }
    // 20261126 ZJH 走位完成时核对：实到的位姿离该走的目标在不在容差内；不在时 strWhy 说清差多少
    bool inPosition(const StagePose& poseNow, double dTolMm, double dTolDeg, QString& strWhy) const;
    // 20261126 ZJH 收一个点：实到的位姿、Mark 在图里的位置和角度
    void addPoint(const StagePose& poseNow, const QPointF& ptPx, double dPxAngleDeg);
    void abort() { *this = CalibRun{}; }
};

// 20261126 ZJH 一次对位标定的原始点文件（CSV，UTF-8 带 BOM）：点号、平移 / 旋转、目标、实到、图上位置和角度、残差；
// 末尾写结果、两段的 RMS、换算系数和 θ 方向
QByteArray calibCsv(const CalibRun& run, const AlignCalib& calib, bool bOk, const QString& strWhy);

// 20261126 ZJH ================================================================ 对位点

// 20261126 ZJH 这个拍照位的对位点用哪几个工具（按点 1、点 2……的顺序）：拍照位里指定了就用指定的，
// 没指定 = 每个定位工具（轮廓匹配），按工具顺序。超过 s_nMaxPoints 的照样返回，调用的人去拦
QList<int> pointToolIds(const Shot& shot);

// 20261202 ZJH 对位方式的叫法：2 → “2V2”
QString modeName(int nPairs);
// 20261202 ZJH 工位里抓对位点的拍照位，按拍照号从小到大（分次拍就按这个顺序一个一个拍）
QList<const Shot*> alignShots(const Station& station);
// 20261202 ZJH 一个拍照位抓哪几个对位点
struct ShotPoints {
    int nShotId = 0;
    int nShotNo = 0;
    QString strName;
    QList<int> listToolIds;
    QList<int> listCameraIds;  // 20261202 ZJH 这个拍照位用的相机（空 = 不查示教的点是不是这些相机拍的）
};
// 20261202 ZJH 工位里抓对象的（bTarget = false）或者抓目标的（true）各拍照位和它们的对位点，按拍照号排
QList<ShotPoints> rolePoints(const Station& station, bool bTarget);
// 20261202 ZJH 上面各拍照位一共几个点
int pointCount(const QList<ShotPoints>& listShots);
// 20261202 ZJH 工位的对位设置对不对（界面改之前查）：对位方式 2 ~ 5；算法、目标、机构、平台只认已知取值；
// 对角线交点只有 4V4 能用；相机移动的机构目标只能示教；UVW 的三根轴要定得住平台
bool checkStation(const StationAlign& setting, QString& strErr);
// 20261202 ZJH 工位现在的拍照位凑不凑得成这个对位方式（开始生产前查，那时还没有图）：
// 抓对象的各拍照位一共正好 n 个点；目标现拍时抓目标的也正好 n 个；目标示教时不能有抓目标的拍照位。
// 凑不成时 strWhy 说清差在哪
bool checkStationShots(const Station& station, QString& strWhy);

// 20261126 ZJH 一个对位点在一拍里的样子
struct Point {
    int nShotId = 0;         // 20261202 ZJH 哪个拍照位抓的
    int nToolId = 0;         // 20261126 ZJH 哪个工具找的
    int nCameraId = 0;       // 20261126 ZJH 哪台相机的图
    QPointF ptPx;            // 20261126 ZJH 图里的位置（像素）
    double dAngleDeg = 0;    // 20261126 ZJH 图里的角度（度）
    bool bHasAngle = false;  // 20261126 ZJH 这个工具给不给角度（定位工具给；只给点的工具不给）
    QString strStamp;        // 20261127 ZJH 这个工具现在的指纹（toolStamp；空 = 没算，不查）
};

// 20261127 ZJH 一个工具的指纹：品种里它的训练框、定位点（没有这两项的工具取全部参数）和它的模板文件一起做的摘要。
// 示教时记在目标里；之后重新训练、挪了定位点，指纹就变，原来示教的目标不能再用（找到的点整体挪了，补偿会稳定地偏）
QString toolStamp(const Recipe& recipe, int nToolId);
// 20261127 ZJH 几个工具的指纹：工具 id -> 指纹
QMap<int, QString> toolStamps(const Recipe& recipe, const QList<int>& listToolIds);
// 20261127 ZJH 给一拍取到的各对位点填上指纹
void stampPoints(QList<Point>& listPoints, const QMap<int, QString>& mapStamps);

// 20261126 ZJH 从一拍的结果里取各对位点。
// 参数: shot - 拍照位; result - 这一拍的结果; nDefaultCameraId - 没按相机分段时这张图是哪台相机的
// 返回 false：没有对位点、超过 5 个、哪个工具没跑 / 失败 / 不给点；nCodeOut 是该回给 PLC 的码
// （没找到 −6、没训练 −8、超时 −4、别的 −7），strWhy 说清是哪个工具
bool pointsOf(const Shot& shot, const ShotResult& result, int nDefaultCameraId, QList<Point>& listOut, int& nCodeOut,
              QString& strWhy);
// 20261202 ZJH 一个拍照位拍到的：哪个拍照位、拍这张图时平台（相机移动的机构是相机）在哪、找到的各对位点
struct Capture {
    int nShotId = 0;
    StagePose pose;
    QList<Point> listPoints;
};

// 20261126 ZJH 示教：把这一拍的对位点记成目标。20261202 ZJH pPose 不空时带上拍这张图时的轴位（相机移动的机构必须有；
// 相机固定、对象点分几个拍照位抓时也要有）；bCameraMoves：工位的机构是相机移动
QList<AlignTarget> targetsOf(const QList<Point>& listPoints, const StagePose* pPose = nullptr,
                             bool bCameraMoves = false);
// 20261202 ZJH 把 listTargets 里这个拍照位原来的目标换成 listNew，别的拍照位的留着；
// 结果按 listShotOrder（各拍照位 id，按拍照号排好的）排，不在里面的拍照位的目标丢掉（拍照位删了、不再抓对象了）
QList<AlignTarget> replaceShotTargets(const QList<AlignTarget>& listTargets, const QList<AlignTarget>& listNew,
                                      int nShotId, const QList<int>& listShotOrder);
// 20261202 ZJH 示教的目标和现在抓对象的各拍照位、各自的对位点对不对得上（开始生产前查：那时还没有图）：
// 每个拍照位都示教过、点就是这几个工具、示教以后工具没动过（mapStamps：各工具现在的指纹，不给不查）。
// 对不上时 strWhy 说清是哪个拍照位
bool targetsMatchShots(const QList<AlignTarget>& listTargets, const QList<ShotPoints>& listShots, QString& strWhy,
                       const QMap<int, QString>& mapStamps = {});
// 20261126 ZJH 示教的目标和这一次拍到的对象点一个对一个对不对得上（拍照位、工具、相机、指纹）；对不上说清第几个点
bool targetsMatch(const QList<AlignTarget>& listTargets, const QList<Point>& listPoints, QString& strWhy);
// 20261127 ZJH 示教以后这个工具动没动过：两个指纹都有、又不一样才算动过
bool stampChanged(const QString& strTaught, const QString& strNow);

// 20261127 ZJH ================================================================ 相机移动、产品不动（docs/17 第 11 节）
// 相机装在 X、Y 轴上跟着走，产品放着不动。相机做的是蓝膜那套九点平移标定（CameraCalib：图像坐标 → 相对视野中心的机台 mm），
// 图里一点的机台坐标 = 拍这张图时的轴位 + 相对视野中心的毫米。PLC 带着相机走到产品的每个对位位置各拍一张
// （一个位置一个拍照位），拍全了算出产品相对示教时挪了多少、转了多少（ΔX、ΔY 是示教时各对位点的中心挪了多少，
// Δθ 是绕它转了多少，机台坐标里从 X 轴转向 Y 轴为正），PLC 把加工 / 贴装的位置照这个量跟过去。

// 20261127 ZJH 图里一点的机台坐标（calib 要 isValid）
QPointF pixelToMachine(const CameraCalib& calib, const QPointF& ptPx, const QPointF& ptAxis);
// 20261127 ZJH 图里的一个方向（度，屏幕上逆时针为正）在机台坐标里朝哪（度，X 轴转向 Y 轴为正）
double pixelAngleToMachine(const CameraCalib& calib, double dAngleDeg);

// 20261126 ZJH ================================================================ 补偿量

// 20261126 ZJH 一次对位算出来的东西
struct Solution {
    bool bOk = false;                      // 20261126 ZJH 算出来了、核对也过了（dX / dY / dT 能给 PLC）
    int nCode = shot_code::s_nCalcFailed;  // 20261126 ZJH 回给 PLC 的结果码：1 成功；没成时 −6 / −7 / −8
    QString strWhy;                        // 20261126 ZJH 没成时一句中文原因
    double dX = 0;                         // 20261126 ZJH 补偿量 ΔX（mm，已加偏置）
    double dY = 0;                         // 20261126 ZJH 补偿量 ΔY（mm）
    double dT = 0;                         // 20261126 ZJH 补偿量 Δθ（度）
    bool bInPosition = false;              // 20261126 ZJH 三项都在到位容差内（PLC 不用再动）
    double dMaxResidualMm = 0;             // 20261126 ZJH 对拢以后各点离目标最远多少（mm；只有一个点为 0）
    QList<QPointF> listObjectMm;           // 20261126 ZJH 各对位点的平台坐标（记录用）
    QList<QPointF> listTargetMm;           // 20261126 ZJH 各目标的平台坐标
};

// 20261126 ZJH 把刚体变换的结果变成给 PLC 的补偿量（docs/17 第 2 节第 4 ~ 6 步）。
// 参数: dPhiDeg - 平台坐标里要转多少度（数学上逆时针为正）; ptShift - 转完以后还要平移多少（mm）;
//       nThetaSign - 平台 θ 的方向; listP / listQ - 各对位点、各目标相对旋转中心的位置（算对拢以后的差用）;
//       recipe - 偏置、最大补偿量、形状容差、到位容差
// 做法：Δθ = 符号 · φ，ΔX / ΔY = 平移，各加偏置；补偿超限、形状对不上回失败（−7）并说清哪一项；再判到位
Solution finishSolution(double dPhiDeg, const QPointF& ptShift, int nThetaSign, const QList<QPointF>& listP,
                        const QList<QPointF>& listQ, const AlignRecipe& recipe);

// 20261126 ZJH 品种里的对位参数对不对（界面改之前查）：容差、最大补偿量、形状容差不能为负，偏置要是有限数
bool checkRecipe(const AlignRecipe& recipe, QString& strErr);

// 20261126 ZJH ================================================================ 记录

// 20261126 ZJH 对位记录文件（CSV，UTF-8 带 BOM，追加；docs/17 第 7 节）的表头（带 BOM）和一行
QByteArray recordCsvHeader();
QByteArray recordCsvLine(const QDateTime& dtTime, const QString& strSerial, int nRecipeNo, const Solution& solution,
                         const StagePose& poseNow);

}  // namespace gw::align
