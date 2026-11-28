// 20261119 ZJH 结果结构（docs/01 第 7 节）：内部结果永远是“一串件”，单件时长度为 1
// 判定规则：拍照位里没有判定工具时结果为“—”，不算 OK 也不算 NG，生产不允许启动；
// 有判定工具时，任一启用的项超限或任一工具失败 → NG，原因取第一条。
#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <memory>
#include <optional>

#include "gw/core/Tool.h"

namespace gw {

// 20261119 ZJH 一件的状态
enum class PieceState { Empty = 0, Ok = 1, Ng = 2 };

// 20261119 ZJH 整拍的结论
enum class Verdict {
    None,  // 20261119 ZJH “—”：没有判定工具
    Ok,    // 20261119 ZJH 合格
    Ng,    // 20261119 ZJH 不合格，或者没能检（采集失败、超时）——失败不能报成成功
};

// 20261119 ZJH 一件的结果
struct PieceResult {
    int nIndex = 1;                      // 20261119 ZJH 第几件，从 1 起
    PieceState eState = PieceState::Ng;  // 20261119 ZJH 状态
    std::optional<Pose2D> pose;          // 20261119 ZJH 这一件的位姿（最后一个成功的定位工具给的）
    std::optional<Pose2D> poseMm;  // 20261124 ZJH 一图多件：位姿换成毫米（图像左上角为原点，角度仍是度）
    double dWidth = 0;  // 20261124 ZJH 一图多件：件多宽、多高（定位工具的训练框，像素；画 NG 框用）
    double dHeight = 0;
    QList<ToolRun> listTools;     // 20261119 ZJH 每个工具的结果（按执行顺序）
    QList<JudgedItem> listItems;  // 20261119 ZJH 判定工具给出的逐项判定
    QString strReason;            // 20261119 ZJH 不合格或出错的第一条原因
};

struct ShotResult;

// 20261124 ZJH 连拍一串里的一张（docs/07 第 3、4 节）
struct BurstFrame {
    int nNo = 0;    // 20261124 ZJH 张号，从 1 起
    int nCode = 0;  // 20261124 ZJH 这一张的汇总码：1 OK、2 NG、0 “—”、负数没检成（漏了 −3）
    QString strReason;                          // 20261124 ZJH 不合格、没检成的原因
    std::shared_ptr<const ShotResult> pResult;  // 20261124 ZJH 这一张的检测结果；漏了为空
};

// 20261119 ZJH 一拍的结果
struct ShotResult {
    int nStationId = 0;             // 20261119 ZJH 工位 id
    int nShotId = 0;                // 20261119 ZJH 拍照位 id
    int nShotNo = 0;                // 20261119 ZJH 拍照号
    int nRecipeNo = 0;              // 20261119 ZJH 品种号
    int nCavity = 0;                // 20261125 ZJH 腔体号（PLC 检测指令参数 2，docs/11 Q19）；0 = 没给
    QString strSerial;              // 20261125 ZJH 序列号（PLC 写在寄存器里的 ASCII）；空 = 没给
    quint64 nSeq = 0;               // 20261119 ZJH 本工位第几拍，从 1 连续
    QDateTime dtTime;               // 20261119 ZJH 开始时间
    QList<PieceResult> listPieces;  // 20261119 ZJH 一串件；单件时长度为 1
    bool bMulti = false;            // 20261124 ZJH 一图多件（件数 0 ~ 最多几件，按发送顺序）
    // 20261126 ZJH 阵列（拍角，docs/09 第 3 节）：定位工具在这张图里找到的所有晶粒（图像坐标，按分数从高到低）；
    // 哪一颗是角上那颗由拍角那一步按标定、角号去挑（bluefilm::pickCornerDie），这里不管
    bool bArray = false;
    QList<QPointF> listArrayDice;
    int nImageWidth = 0;  // 20261126 ZJH 阵列：这张图多大（挑角上那颗要看离视野边多远）
    int nImageHeight = 0;
    // 20261126 ZJH 对位（docs/17）：这一拍只为了取对位点算补偿，不判好坏——不进 OK / NG 统计、不写 OK / NG 字；
    // 对位点在第一件的各工具结果里，补偿怎么算在收到「对位」那一步做
    bool bAlign = false;
    // 20261128 ZJH 机器人取料（docs/20 第 3 节）：各件的 poseMm 是机器人的抓取位（X、Y、θ），不是图上的毫米
    bool bRobotGrip = false;
    // 20261125 ZJH 按相机分段（docs/11 Q23）：各工具的 nCameraId 记着用的哪台相机，画面、存图按相机分开画
    bool bSegments = false;
    // 20261124 ZJH 连拍：一串一个结果，listFrames 按张号排；listPieces 是最后收到的那一张的件（画面显示用）
    bool bBurst = false;
    QList<BurstFrame> listFrames;    // 20261124 ZJH 每一张（漏的也有一项）
    int nBurstCount = 0;             // 20261124 ZJH 这一串应收几张
    int nBurstReceived = 0;          // 20261124 ZJH 收到几张
    int nBurstExtra = 0;             // 20261124 ZJH 多了几张
    Verdict eVerdict = Verdict::Ng;  // 20261119 ZJH 结论
    bool bOk = false;                // 20261119 ZJH 是否合格（eVerdict == Ok）
    int nCode = 0;                   // 20261119 ZJH 汇总码（回 PLC 用，见 summaryCodeText）
    QString strReason;               // 20261119 ZJH 第一条原因（合格时为空）
    double dMsGrab = 0;              // 20261119 ZJH 取图耗时
    double dMsInspect = 0;           // 20261119 ZJH 检测耗时

    // 20261119 ZJH 生产记录的一行（docs/02 记录：时间、工位、拍照号、品种、结果、原因、各项数值、耗时）
    QJsonObject toRecordJson() const;
};

// 20261119 ZJH 汇总码（docs/00 结果码，回 PLC 用，P2 才真正发出）：
// 1 OK；2 NG；0 “—”（没有判定工具）；−2 参数错；−3 采集失败或超时；−4 检测超时；−6 定位失败；−7 计算失败；−8 未训练
namespace shot_code {
constexpr int s_nNone = 0;
constexpr int s_nOk = 1;
constexpr int s_nNg = 2;
constexpr int s_nBadParam = -2;
constexpr int s_nGrabFailed = -3;
constexpr int s_nTimeout = -4;
constexpr int s_nLocateFailed = -6;
constexpr int s_nCalcFailed = -7;
constexpr int s_nNotTrained = -8;
}  // namespace shot_code

// 20261124 ZJH 一串的汇总：漏张、多张 −3（原因取第一条）；否则有一张没检成取它的码，有一张 NG 回 2，
// 都 OK 回 1，都是“—”回 0。listPieces 取最后收到的那一张的件
void summarizeBurst(ShotResult& series);

// 20261126 ZJH 一拍里各工具读到的文字（读码、字符识别，docs/12 第 6 节）：按件、按工具顺序用“; ”连起来；
// 一图多件每件前面加件号“件2:”；连拍取最后一张；都没读到为空（记录库“码”列、CSV、记录 JSONL 用）
QString shotTextOf(const ShotResult& result);
// 20261126 ZJH 存图名要带的文字：只取勾了“内容写进存图名”的工具读到的，连法同 shotTextOf
QString shotFileTextOf(const ShotResult& result);

// 20261119 ZJH 工具状态码 -> 汇总码（bLocator：失败的是不是定位工具）
int summaryCodeOf(int nToolStatus, bool bLocator);
// 20261119 ZJH 结论的显示文字：OK / NG / —
QString verdictText(Verdict eVerdict);
// 20261123 ZJH 一拍要画的东西：各工具找到的图形（工具失败的标成不合格）+ 每件一个 OK / NG 字（生产画面、存图共用）
// 20261124 ZJH 一图多件：字前面加件号（“3 NG”），NG 的件按件大小画一个红框；空盘写“空盘”
// 20261125 ZJH nCameraId > 0（按相机分段）：只要这台相机那段的工具（相机号 0 的头尾工具照样要），OK / NG 字写在左上角
QList<Graphic> resultGraphics(const ShotResult& result, int nCameraId = 0);

}  // namespace gw
