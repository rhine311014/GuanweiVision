// 20261126 ZJH 蓝膜（docs/09）：九点平移标定的换算和拟合、找角上那一颗、三点定阵列、取料顺序、一片的取料状态、
// 断电续取的落盘文件、整片结果文件。都是纯计算和文件读写，不依赖界面、相机、PLC（那些在 app 里接）。
//
// 坐标约定：
//   图像坐标 = （列, 行）像素；机台坐标 X 向右、Y 向上，单位 mm；轴位 = PLC 报的 X、Y 轴当前位置（mm）。
//   相机和吸嘴装在同一个移动头上跟着轴走（问题 A1）。九点标定得到「图像坐标 → 相对视野中心的机台 mm」；
//   图里一个点的吸嘴轴位 = 拍这张图时的轴位 + 相对视野中心的 mm − 吸嘴偏移，
//   吸嘴偏移 = 吸嘴中心相对相机视野中心的位置（mm，手填，问题 A2）。走到这个轴位，吸嘴正好在那个点上方。
#pragma once

#include <QDateTime>
#include <QList>
#include <QMap>
#include <QPointF>
#include <QString>
#include <utility>

#include "gw/core/Model.h"

namespace gw::bluefilm {

// 20261126 ZJH ================================================================ 标定换算

// 20261126 ZJH 图像坐标 → 相对视野中心的机台 mm（calib 要 isValid）
QPointF pixelToCamera(const CameraCalib& calib, const QPointF& ptPx);
// 20261126 ZJH 机台上的一段位移（mm）在图里是多少像素（只用线性部分的逆；calib 要 isValid）
QPointF mmToPixelDelta(const CameraCalib& calib, const QPointF& ptMm);
// 20261126 ZJH 图里一个点的吸嘴轴位：拍照时的轴位 + 相对视野中心 − 吸嘴偏移
QPointF pixelToNozzle(const Camera& camera, const QPointF& ptPx, const QPointF& ptAxis);
// 20261126 ZJH 标定的比例（mm / 像素，X、Y 两个方向各一个）：标定页显示、和像素当量比着看
std::pair<double, double> calibScale(const CameraCalib& calib);

// 20261126 ZJH 这台相机每像素多少毫米（X、Y）：做过九点标定用标定的比例，没做过用手填的像素当量（都没有为 0）。
// 判定换毫米、量已知尺寸都按它（docs/09 第 2 节：九点的结果盖过像素当量）
std::pair<double, double> cameraMmPerPx(const Camera& camera);
// 20261126 ZJH 一个拍照位的图按什么把像素换成毫米（X、Y 各一个）：只用一台相机、这台相机标定过（九点标定，
// 或者有像素当量——标定板标的、手填的）就按相机的；否则按品种里填的“标定（当前品种）”。
// 按相机分段的拍照位各段另有各段相机的（执行器里取），这里给的是没分到段的工具用的
std::pair<double, double> shotMmPerPx(const Project& project, const Recipe& recipe, const Shot& shot);

// 20261126 ZJH 九点走位的 9 个目标轴位：以标定开始时的轴位为中心的 3 × 3，蛇形走（相邻两点只动一个轴）
QList<QPointF> ninePointTargets(const QPointF& ptStart, double dStepMm);

// 20261126 ZJH 拿走完的点拟合「像素 → 机台」的仿射（最小二乘）。
// 参数: listPoints - 每点的实到轴位和 Mark 在图里的位置（至少 3 个不共线的点）; nImageWidth / nImageHeight - 图多大;
//       dMaxResPx - 残差上限（像素）; calibOut - 拟合结果（含每点残差、整体 RMS；时间由调用方填）
// 返回: 成功 true；点不够、共线（算不出）或有点的残差超上限时 false，strErr 说清第几点离群、残差多少。
//       残差超限时 calibOut 照样填好（标定页、日志要看每点残差），但不能拿去用
bool fitCalib(const QList<CalibPoint>& listPoints, int nImageWidth, int nImageHeight, double dMaxResPx,
              CameraCalib& calibOut, QString& strErr);

// 20261126 ZJH 一次九点标定的走位过程（docs/09 第 2 节）：标定开始记下起点和 9 个目标，每次走位完成核对到位、收一个点
struct CalibRun {
    bool bActive = false;          // 20261126 ZJH 标定中
    int nStationId = 0;            // 20261126 ZJH 哪个工位发起的
    int nShotNo = 0;               // 20261126 ZJH 标定用的拍照号（它的第一个定位工具找 Mark）
    int nCameraId = 0;             // 20261126 ZJH 标的是哪台相机
    QList<QPointF> listTargets;    // 20261126 ZJH 9 个目标轴位
    QList<CalibPoint> listPoints;  // 20261126 ZJH 已经收到的点
    int nImageWidth = 0;           // 20261126 ZJH Mark 那张图多大（各点要一样）
    int nImageHeight = 0;
    QDateTime dtStart;  // 20261126 ZJH 标定开始的时间（原始点文件名用）

    // 20261126 ZJH 开始：按起点和步长排 9 个目标
    void begin(int nStation, int nShot, int nCamera, const QPointF& ptStartAxis, double dStepMm);
    // 20261126 ZJH 下一个要走的点（从 0 起；9 = 都走完了）
    int nextIndex() const { return static_cast<int>(listPoints.size()); }
    bool finished() const { return bActive && listPoints.size() >= listTargets.size(); }
    // 20261126 ZJH 走位完成时核对：实到轴位离该走的目标多远（mm）
    double offTarget(const QPointF& ptAxis) const;
    // 20261126 ZJH 收一个点
    void addPoint(const QPointF& ptAxis, const QPointF& ptPx);
    void abort() { *this = CalibRun{}; }
};

// 20261126 ZJH 一次标定的原始点文件（CSV，UTF-8 带 BOM）：点号、目标、实到、图上位置、残差；末尾写结果和整体 RMS
QByteArray calibCsv(const CalibRun& run, const CameraCalib& calib, bool bOk, const QString& strWhy);

// 20261126 ZJH ================================================================ 阵列和角

// 20261126 ZJH 角 nCorner（1 ~ 4）朝阵列外的方向：机台 X、Y 各一个 ±1
// 角 1 = 第 1 行第 1 列；角 2 = 第 1 行第 C 列；角 3 = 第 R 行第 1 列；角 4 = 第 R 行第 C 列
QPointF cornerOutward(const ArrayRecipe& recipe, int nCorner);
// 20261126 ZJH 阵列里列号增大、行号增大各朝哪个方向（机台坐标的单位方向，标称、不带歪斜）
QPointF nominalColDir(const ArrayRecipe& recipe);
QPointF nominalRowDir(const ArrayRecipe& recipe);
// 20261126 ZJH 这一片要拍哪几个角（按该拍的顺序）：只有 1 行拍 1、2；只有 1 列拍 1、3；否则 1、2、3，开了核对再加 4
QList<int> cornersNeeded(const ArrayRecipe& recipe, const ArraySetting& setting);

// 20261126 ZJH 在角上那张图里找“角上那一颗”
enum class CornerStatus {
    Ok,        // 20261126 ZJH 找到了
    NoDie,     // 20261126 ZJH 图里一颗都没有
    NearEdge,  // 20261126 ZJH 角上那颗贴着视野边，看不出是不是真的角（硬规则 8，不猜）
    BadImage,  // 20261126 ZJH 图的大小和标定时不一样，换算不了
    TooMany,   // 20261126 ZJH 图里的晶粒到了“一张图最多找几颗”的上限，可能没找全，角上那颗不一定在里面（不猜）
};
struct CornerPick {
    CornerStatus eStatus = CornerStatus::NoDie;
    int nIndex = -1;   // 20261126 ZJH 选中的是 listPx 里第几个（从 0 起）；没选出来 −1
    QPointF ptPx;      // 20261126 ZJH 它在图里的位置
    QPointF ptNozzle;  // 20261126 ZJH 它的吸嘴轴位
    QString strWhy;    // 20261126 ZJH 没找到、贴边时一句中文原因
    // 20261126 ZJH 在这张图里量到的间距（mm）：角上那颗到它往阵列里面最近的一颗，x = 列距、y = 行距；
    // 图里没有那个方向的邻居为 0。三点定阵列时拿它数“两个角之间到底有几列几行”，查行列数填没填错
    QPointF ptLocalPitch;
};
// 20261126 ZJH 参数: listPx - 图里找到的所有晶粒（图像坐标）; nImageWidth / nImageHeight - 图多大;
//       camera - 这台相机（九点标定、吸嘴偏移）; recipe - 阵列尺寸和方向; nCorner - 这是角几; ptAxis - 拍照时的轴位
//       nMaxFind - 这张图最多找了几颗（拍照位设置里的上限）；找到的到了这个数就不认（0 = 不查）
// 做法：都换成机台坐标，取朝这个角方向最靠外的那颗；它朝外一个半间距的位置要还在图里——
// 朝外一个间距是“外面要是还有一颗，它的中心在哪”，再加半个间距是那一颗的外形（中心在图里、外形被图边切掉的晶粒
// 轮廓匹配找不到，不留这半颗的话会把里面一颗当成角）。不够就不认（硬规则 8，不猜）
CornerPick pickCornerDie(const QList<QPointF>& listPx, int nImageWidth, int nImageHeight, const Camera& camera,
                         const ArrayRecipe& recipe, int nCorner, const QPointF& ptAxis, int nMaxFind = 0);

// 20261126 ZJH 三点定出来的阵列（docs/09 第 4 节）
struct ArrayGrid {
    int nRows = 0;
    int nCols = 0;
    QPointF ptOrigin;  // 20261126 ZJH 第 1 行第 1 列的吸嘴轴位（角 1）
    QPointF vecCol;    // 20261126 ZJH 列号加 1 走多少（只有 1 列时为 0）
    QPointF vecRow;    // 20261126 ZJH 行号加 1 走多少（只有 1 行时为 0）

    // 20261126 ZJH 第 nRow 行第 nCol 列（都从 1 起）的吸嘴轴位
    QPointF at(int nRow, int nCol) const {
        return ptOrigin + vecCol * static_cast<double>(nCol - 1) + vecRow * static_cast<double>(nRow - 1);
    }
    bool isValid() const { return nRows >= 1 && nCols >= 1; }
};
struct ArraySolve {
    bool bOk = false;
    ArrayGrid grid;
    QString strWhy;            // 20261126 ZJH 核对没过时说清哪一项
    double dPitchCol = 0;      // 20261126 ZJH 实际列距（mm）；只有 1 列为 0
    double dPitchRow = 0;      // 20261126 ZJH 实际行距
    double dAngleDeg = 90;     // 20261126 ZJH 行和列的夹角（度）；只有 1 行或 1 列时为 90
    double dCorner4Diff = -1;  // 20261126 ZJH 角 4 实测和推算差多少（mm）；没核对为 −1
};
// 20261126 ZJH 参数: mapCorners - 角号 -> 实测的吸嘴轴位（cornersNeeded 列的那几个都要有）;
//       mapLocalPitch - 角号 -> 那张图里量到的间距（CornerPick::ptLocalPitch；可以不给）
// 核对：两个角之间按图里量的间距数出来的列数、行数和品种里填的一样（两头量的间距差不到 2% 才数，扩膜很不均匀时不数）；
// 实际行距、列距在标称 ± 容差内；行列夹角 90° ± 2°；阵列朝向和品种里设的一致；开了核对时角 4 的差不超容差
ArraySolve solveArray(const ArrayRecipe& recipe, const ArraySetting& setting, const QMap<int, QPointF>& mapCorners,
                      const QMap<int, QPointF>& mapLocalPitch = {});
// 20261126 ZJH 角 4 核对容差（mm）：拍照位里填了用填的，没填（0）用行距、列距里小的那个的 1/4
double corner4Tolerance(const ArrayRecipe& recipe, const ArraySetting& setting);

// 20261126 ZJH 取料顺序（docs/09 第 5 节）：按行蛇形，起点角可选，先行后列或先列后行。返回（行, 列）都从 1 起
QList<std::pair<int, int>> pickOrder(int nRows, int nCols, int nStartCorner, bool bRowFirst);

// 20261126 ZJH ================================================================ 一片的取料状态

// 20261126 ZJH 每颗的取料状态：未取 → 已给出 → 已取 / 取失败；断电重开后最后给出没确认的那颗记“不确定”
enum class DieState { Pending = 0, Given = 1, Picked = 2, Failed = 3, Unsure = 4 };
QString dieStateText(DieState eState);  // 20261126 ZJH 未取 / 已给出 / 已取 / 取失败 / 不确定

struct Die {
    int nNo = 0;                          // 20261126 ZJH 晶粒号：按取料顺序从 1 起
    int nRow = 0;                         // 20261126 ZJH 阵列里第几行（从 1 起）
    int nCol = 0;                         // 20261126 ZJH 第几列
    QPointF ptAxis;                       // 20261126 ZJH 吸嘴轴位
    DieState eState = DieState::Pending;  // 20261126 ZJH 取料状态
    QDateTime dtTime;                     // 20261126 ZJH 给出 / 取到 / 取失败的时间
};

// 20261126 ZJH 取料指令的结果码（回 PLC）
namespace pick_code {
constexpr int s_nOk = 1;         // 20261126 ZJH 给出了一颗 / 记下了
constexpr int s_nDone = 3;       // 20261126 ZJH 取完了
constexpr int s_nBadParam = -2;  // 20261126 ZJH 晶粒号不是最近给出的那颗
constexpr int s_nNotReady = -8;  // 20261126 ZJH 阵列没定好（角没拍全、核对没过）
}  // namespace pick_code

// 20261126 ZJH 一片（一个阵列拍照位上正在取的那一片）
class Wafer {
public:
    // 20261126 ZJH 每种状态各几颗
    struct Counts {
        int nTotal = 0;
        int nPending = 0;
        int nGiven = 0;
        int nPicked = 0;
        int nFailed = 0;
        int nUnsure = 0;
    };

    // 20261126 ZJH 开始新的一片（拍角 1 时）：清掉上一片的，记下片号、品种、阵列尺寸和取料设置
    void begin(const QString& strId, const QDateTime& dtStart, int nRecipeNo, const ArrayRecipe& recipe,
               const ArraySetting& setting);
    bool started() const { return !m_strId.isEmpty(); }  // 20261126 ZJH 有一片（拍过角 1）
    bool ready() const { return m_bReady; }              // 20261126 ZJH 阵列定好了，可以取
    void clear() { *this = Wafer{}; }
    // 20261126 ZJH 这一片是按哪一份标定、吸嘴偏移、阵列尺寸算的（waferStamp 的结果）；begin() 之后设，跟着落盘。
    // 再开始生产、软件重开时拿它和当前方案比：不一样说明这些中途改过，剩下的颗不能再按旧坐标给
    void setStamp(const QString& strStamp) { m_strStamp = strStamp; }
    const QString& stamp() const { return m_strStamp; }

    // 20261126 ZJH 记一个角的实测吸嘴轴位和那张图里量到的间距（重拍同一个角就盖掉）
    void setCorner(int nCorner, const QPointF& ptNozzle, const QPointF& ptLocalPitch = {}) {
        m_mapCorners.insert(nCorner, ptNozzle);
        m_mapLocalPitch.insert(nCorner, ptLocalPitch);
    }
    // 20261126 ZJH 该拍的角都拍了没有
    bool cornersComplete() const;
    // 20261126 ZJH 三点定阵列、核对、排取料顺序。核对没过 ready() 仍为 false，返回的 strWhy 说清哪一项
    ArraySolve finalize();

    // 20261126 ZJH 取下一颗：上一颗给出的就当取到了；返回 pick_code。给出时 dieOut 是这一颗、nRemainOut 是剩几颗（不含这颗）。
    // baJournalOut：这一步要追加进落盘文件的行（空 = 没有要记的）
    int next(const QDateTime& dtNow, Die& dieOut, int& nRemainOut, QByteArray& baJournalOut);
    // 20261126 ZJH 取失败：只认最近给出、还没确认的那一颗
    int fail(int nDieNo, const QDateTime& dtNow, QByteArray& baJournalOut);

    const QString& id() const { return m_strId; }
    const QDateTime& startTime() const { return m_dtStart; }
    int recipeNo() const { return m_nRecipeNo; }
    const ArrayRecipe& recipe() const { return m_recipe; }
    const ArraySetting& setting() const { return m_setting; }
    const QMap<int, QPointF>& corners() const { return m_mapCorners; }
    const ArraySolve& solve() const { return m_solve; }
    const QList<Die>& dice() const { return m_listDice; }
    int lastGiven() const { return m_nLastGiven; }
    Counts counts() const;
    // 20261126 ZJH 还有几颗没取完（未取 + 已给出没确认）；日志“剩几颗没取”用
    int remaining() const;

    // 20261126 ZJH 落盘文件的头一行（阵列定好时写一次）：片号、时间、品种、阵列尺寸、取料设置、各角实测
    QByteArray journalHeader() const;
    // 20261126 ZJH 从落盘文件的内容恢复（软件重开）。最后给出没确认的那颗记“不确定”；最后一行没写完（写到一半断电）时，
    // 下一颗没取的也记不确定（那一行可能就是给出它）。listUnsureOut 是这次新记成不确定的晶粒号（没有为空）。
    // baRewriteOut：恢复后文件该是什么样（头一行、读得出的各行、新记的“不确定”行；残行不留），空 = 文件不用动。
    // 调用的人要把它整个原子重写回去——这样再重开一次还是不确定，残行也不会留在文件中间。
    // 内容不对（头一行坏了、中间有读不出的行、中间缺了行）返回 false 并说原因
    bool restore(const QByteArray& baJournal, QList<int>& listUnsureOut, QByteArray& baRewriteOut, QString& strErr);

    // 20261126 ZJH 整片结果文件（docs/09 第 8 节）：CSV，UTF-8 带 BOM
    QByteArray resultCsv() const;

private:
    QString m_strId;                     // 20261126 ZJH 片号；空 = 没有片
    QDateTime m_dtStart;                 // 20261126 ZJH 这一片开始（拍角 1）的时间
    int m_nRecipeNo = 0;                 // 20261126 ZJH 品种号
    ArrayRecipe m_recipe;                // 20261126 ZJH 阵列尺寸（开始这一片时的）
    ArraySetting m_setting;              // 20261126 ZJH 取料设置（开始这一片时的）
    QMap<int, QPointF> m_mapCorners;     // 20261126 ZJH 角号 -> 实测吸嘴轴位
    QMap<int, QPointF> m_mapLocalPitch;  // 20261126 ZJH 角号 -> 那张图里量到的间距（不落盘：重开后不再数行列）
    ArraySolve m_solve;                  // 20261126 ZJH 三点定阵列的结果
    bool m_bReady = false;               // 20261126 ZJH 阵列定好了
    QList<Die> m_listDice;               // 20261126 ZJH 每颗，按取料顺序（下标 = 晶粒号 − 1）
    int m_nCursor = 0;                   // 20261126 ZJH 下一颗从哪个下标找起
    int m_nLastGiven = 0;                // 20261126 ZJH 最近给出的晶粒号；0 = 还没给过
    int m_nPending = 0;                  // 20261126 ZJH 还没取的有几颗（取下一颗时回“剩几颗”，不用每次数一遍）
    QString m_strStamp;                  // 20261126 ZJH 按哪一份标定、吸嘴偏移、阵列尺寸算的
};

// 20261126 ZJH 一片的“指纹”：相机的九点标定（时间和六个系数）、吸嘴偏移、阵列尺寸和取料顺序，三段用 | 隔开。
// 片开始时记下，之后任何一段和当前方案不一样，这一片就不能再接着给坐标
QString waferStamp(const Camera& camera, const ArrayRecipe& recipe, const ArraySetting& setting);
// 20261126 ZJH 两个指纹哪几段不一样，写成一句给人看的话（“九点标定、吸嘴偏移”）；一样返回空
QString stampDiffText(const QString& strOld, const QString& strNew);

// 20261126 ZJH 片号没给时用“日期_时间”
QString waferIdFromTime(const QDateTime& dtNow);
// 20261126 ZJH 片号当文件名用：Windows 文件名不许的字符换成下划线，空的用时间
QString waferFileStem(const QString& strId, const QDateTime& dtNow);

// 20261126 ZJH 断电续取的落盘文件：定好阵列时整个重写（原子写），之后每次状态变化追加并刷到盘上
bool writeJournalHeader(const QString& strPath, const QByteArray& baHeader, QString& strErr);
bool appendJournal(const QString& strPath, const QByteArray& baLines, QString& strErr);

}  // namespace gw::bluefilm
