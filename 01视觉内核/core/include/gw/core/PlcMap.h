// 20261119 ZJH PLC 寄存器对照表（照原型的“PLC 指令清单”；真协议 P2 再定）
// 每个工位占 100 个字，偏移相对工位基址。PLC 写：+0 触发、+2 指令码、+4 参数 1；视觉写：+48 状态、+50 视觉触发、+52 回显指令码、+54 结果码、+60 起测量值
#pragma once

#include <QList>
#include <QString>
#include <functional>
#include <optional>

#include "gw/core/Model.h"
#include "gw/core/ShotResult.h"
#include "gw/core/Tool.h"

namespace gw::plc {

constexpr int s_nWordsPerStation = 100;  // 20261119 ZJH 每个工位占的字数（基址相差不足它就算重叠）
constexpr int s_nPlcTrigger = 0;         // 20261119 ZJH PLC 触发
constexpr int s_nCommand = 2;            // 20261119 ZJH 指令码
constexpr int s_nParam1 = 4;             // 20261119 ZJH 参数 1（拍照号 / 品种号）
constexpr int s_nParam2 = 6;             // 20261123 ZJH 参数 2（32 位）：连拍开始是张数；20261125 ZJH 检测是腔体号
constexpr int s_nSerial = 8;             // 20261125 ZJH 序列号（docs/11 Q19）：ASCII，每字两个字符、低字节在前
constexpr int s_nSerialWords = 10;       // 20261125 ZJH 序列号占几个字（20 个字符）
constexpr int s_nPlcAreaWords = 18;      // 20261123 ZJH PLC 写区 +0 ~ +17（含序列号），轮询时一次读完
constexpr int s_nStatus = 48;            // 20261119 ZJH 视觉状态（心跳）：1 运行、2 停止、3 退出
constexpr int s_nHeartbeat = 49;         // 20261123 ZJH 心跳计数：每秒加 1，到 32767 回 0
constexpr int s_nVisionTrigger = 50;     // 20261119 ZJH 视觉触发
constexpr int s_nEchoCommand = 52;       // 20261119 ZJH 回显指令码
constexpr int s_nResultCode = 54;        // 20261119 ZJH 结果码
constexpr int s_nReplyData = 56;         // 20261123 ZJH 回复数据 1（32 位）：查当前品种回品种号，检测回拍照号
constexpr int s_nValues = 60;            // 20261119 ZJH 测量值起始（每项 ×10ⁿ，双字，低字在前）
constexpr int s_nMaxValues = 20;         // 20261123 ZJH 最多发几项（+60 ~ +99）
// 20261126 ZJH 蓝膜（docs/09 第 7.1 节）
constexpr int s_nAxis = 18;      // 20261126 ZJH 当前轴位 X（双字 ×10ⁿ）、+2 是 Y；缺省 +18、+20，工位用到才有这一项
constexpr int s_nAxisWords = 4;  // 20261126 ZJH 当前轴位占 4 个字
// 20261126 ZJH 阵列拍照位的回复数据最多占 4 个双字（取下一颗：晶粒号、X、Y、剩几颗），缺省 +56 ~ +63
constexpr int s_nArrayReplyDwords = 4;
// 20261126 ZJH 对位（docs/17 第 4.1 节）
constexpr int s_nAxisTheta = 22;      // 20261126 ZJH 当前角度 θ（双字 ×10ⁿ，度）；缺省 +22，工位有对位拍照位才有这一项
constexpr int s_nAxisThetaWords = 2;  // 20261126 ZJH 当前角度占 2 个字
// 20261126 ZJH 对位拍照位的回复数据同样最多占 4 个双字（对位：ΔX、ΔY、Δθ、到位；请走到：X、Y、θ）
constexpr int s_nAlignReplyDwords = 4;

// 20261124 ZJH 一图多件结果区（docs/06 第 7 节），偏移相对多件结果区基址：
// +0 件数、+1 备用；第 k 件从 +2 + 8(k−1) 起：状态（1 OK、2 NG）、备用、X、Y（毫米 ×10ⁿ 双字）、角度（度 ×10ⁿ 双字）
constexpr int s_nMultiDefaultOffset = 100;  // 20261124 ZJH 没设基址时放在工位基址 + 100
constexpr int s_nMultiCount = 0;            // 20261124 ZJH 件数
constexpr int s_nMultiPieces = 2;           // 20261124 ZJH 第 1 件起始
constexpr int s_nWordsPerPiece = 8;         // 20261124 ZJH 每件几个字
constexpr int s_nPieceState = 0;            // 20261124 ZJH 件内偏移：状态
constexpr int s_nPieceX = 2;                // 20261124 ZJH 件内偏移：X
constexpr int s_nPieceY = 4;                // 20261124 ZJH 件内偏移：Y
constexpr int s_nPieceAngle = 6;            // 20261124 ZJH 件内偏移：角度

// 20261123 ZJH 视觉状态
constexpr int s_nStateRunning = 1;  // 20261123 ZJH 运行（生产中）
constexpr int s_nStateStopped = 2;  // 20261123 ZJH 停止（调机、停线）
constexpr int s_nStateExit = 3;     // 20261123 ZJH 退出（软件关了）

// 20261119 ZJH 指令码
constexpr int s_nCmdReset = 1;         // 20261119 ZJH 复位
constexpr int s_nCmdSwitchRecipe = 5;  // 20261119 ZJH 换品种
constexpr int s_nCmdQueryRecipe = 6;   // 20261119 ZJH 查当前品种
constexpr int s_nCmdDetect = 10;       // 20261119 ZJH 检测
constexpr int s_nCmdBurstStart = 11;   // 20261124 ZJH 连拍开始（参数 1 拍照号，参数 2 张数，0 = 用方案里的）
constexpr int s_nCmdBurstEnd = 12;     // 20261124 ZJH 连拍结束（参数 1 拍照号）
// 20261127 ZJH 一起拍（docs/11 第 11 节，用户 2026-11-27 定）：参数 1 按位选拍照号（第 1 位 = 拍照号 1，第 2 位 = 拍照号 2 ……
// 最多 16 个），选中的拍照位一起取图、同时算，结果合起来回一次；参数 2 腔体号。回复数据回选的那几位
constexpr int s_nCmdDetectGroup = 13;
constexpr int s_nGroupMaxShots = 16;  // 20261127 ZJH 一起拍按位选，最多到拍照号 16
// 20261126 ZJH 蓝膜（docs/09 第 7.2 节）
constexpr int s_nCmdCalibStart = 20;  // 20261126 ZJH 标定开始（参数 1 拍照号；当前轴位写在轴位区）
constexpr int s_nCmdCalibStep = 21;   // 20261126 ZJH 走位完成（参数 1 拍照号）
constexpr int s_nCmdCorner = 22;      // 20261126 ZJH 拍角（参数 1 拍照号，参数 2 角号 1 ~ 4）
constexpr int s_nCmdPickNext = 30;    // 20261126 ZJH 取下一颗（参数 1 拍照号）
constexpr int s_nCmdPickFail = 31;    // 20261126 ZJH 取失败（参数 1 拍照号，参数 2 晶粒号）
// 20261126 ZJH 对位（docs/17 第 4.2 节）
constexpr int s_nCmdAlignCalibStart = 40;  // 20261126 ZJH 对位标定开始（参数 1 拍照号，参数 2 第几台相机）
constexpr int s_nCmdAlignCalibStep = 41;   // 20261126 ZJH 对位走位完成（参数 1 拍照号）
// 20261126 ZJH 对位（参数 1 拍照号）：回 ΔX、ΔY、Δθ、到位。20261202 ZJH 对位按工位算：只拍这一个抓点的拍照位，
// 工位里抓点的拍照位按拍照号从小到大一个一个发，没拍全回 102，拍全了才算
constexpr int s_nCmdAlign = 42;
// 20261202 ZJH 对位（全拍）：这个工位抓点的拍照位按拍照号依次拍完再算，一条指令回 ΔX、ΔY、Δθ、到位（参数不看）
constexpr int s_nCmdAlignAll = 43;

// 20261126 ZJH 蓝膜加的两个结果码（docs/09 第 7.3 节；其余同 shot_code）
constexpr int s_nResultDone = 3;       // 20261126 ZJH 取完了（不是失败）
constexpr int s_nResultMoveTo = 101;   // 20261126 ZJH 请走到（标定中，回复区是下一个点）
constexpr int s_nResultNotInPos = -5;  // 20261126 ZJH 走位没到位（标定中止）
// 20261127 ZJH 对位（相机移动的机构，docs/17 第 11 节）：这个位置记下了，接着拍下一个位置（不是失败）
constexpr int s_nResultNextPos = 102;

// 20261123 ZJH 数值按 10 的 n 次方整数化（四舍五入，超出 32 位的截到边上）
qint32 scaledValue(double dValue, int nDecimals);
// 20261123 ZJH 32 位拆成两个字，低字在前
inline quint16 lowWord(qint32 nValue) {
    return static_cast<quint16>(static_cast<quint32>(nValue) & 0xFFFF);
}
inline quint16 highWord(qint32 nValue) {
    return static_cast<quint16>(static_cast<quint32>(nValue) >> 16);
}
// 20261123 ZJH 两个字（低字在前）拼回 32 位
inline qint32 joinWords(quint16 nLow, quint16 nHigh) {
    return static_cast<qint32>(static_cast<quint32>(nLow) | (static_cast<quint32>(nHigh) << 16));
}

// 20261125 ZJH 寄存器里的 ASCII 串（序列号）：从 nFrom 起 nCount 个字，每字低字节在前；到 0 字节为止，
// 去掉首尾空格；不是可打印 ASCII 的字节换成 '?'（不认识的字照样记下来，看得出 PLC 发错了）
QString decodeAsciiWords(const QList<quint16>& listWords, int nFrom, int nCount);
// 20261125 ZJH 反过来：串写成 nCount 个字（不足补 0，超长截掉）；用例和假 PLC 用
QList<quint16> encodeAsciiWords(const QString& strText, int nCount);

// 20261125 ZJH 握手区的一项（docs/11 Q5b）：键（写进 project.json）、现场叫法、偏移、占几个字、是不是 PLC 写的
struct HandshakeField {
    QString strKey;
    QString strName;
    int nOffset = 0;
    int nWords = 1;
    bool bPlcWrites = false;
};
// 20261125 ZJH 一套握手区的各项（顺序同寄存器表）
QList<HandshakeField> handshakeFields(const PlcHandshake& hs);
// 20261125 ZJH 按键改一项的偏移；键不认识回 false
bool setHandshakeOffset(PlcHandshake& hs, const QString& strKey, int nOffset);
// 20261125 ZJH 检查一套握手区：偏移 0 ~ 9999、序列号 1 ~ 32 个字、各项不重叠、PLC 写的几项在 64 个字以内（轮询一次读完）
bool checkHandshake(const PlcHandshake& hs, QString& strErr);
// 20261126 ZJH 有阵列拍照位的工位再查两样（docs/09 第 7.1 节）：当前轴位要设了地址；回复数据的 4 个双字不能压到别的
// 握手项上（压到测量值区允许：检测和取下一颗不会同时回）
bool checkArrayHandshake(const PlcHandshake& hs, QString& strErr);
// 20261126 ZJH 给工位配上当前轴位的缺省地址（+18，被别的项占了就往后找第一个放得下、PLC 写区仍在 64 个字内的位置）；
// 已经设过、或者找不到位置返回 false
bool placeAxisDefault(PlcHandshake& hs);
// 20261126 ZJH 有对位拍照位的工位再查三样（docs/17 第 4.1 节）：当前轴位、当前角度都要设了地址；
// 回复数据的 4 个双字不能压到别的握手项上（压到测量值区允许：检测和对位不会同时回）
bool checkAlignHandshake(const PlcHandshake& hs, QString& strErr);
// 20261126 ZJH 给工位配上当前角度的缺省地址（+22，放不下就往后找）；已经设过、或者找不到位置返回 false
bool placeAxisThetaDefault(PlcHandshake& hs);
// 20261126 ZJH 是不是对位的三条指令（回复总是写满 4 个双字）
bool isAlignCommand(int nCode);
// 20261127 ZJH 一起拍的参数 1（按位选拍照号）-> 拍照号，从小到大。0、负数、超出第 16 位的返回空（不认识的输入要回失败）
QList<int> groupShotNos(int nMask);
// 20261127 ZJH 一起拍合起来回一次的结果码：有取图失败（−3）、检测超时（−4）的先回它（视觉会停线）；
// 别的没检成的（负数）回按拍照号排最前的那个；否则有 NG 回 2；
// 否则有“—”（没有判定工具）回 0；都 OK 回 1。一个都没有回 −2
int mergedGroupCode(const QList<int>& listCodes);
// 20261126 ZJH 轴位、坐标按 10 的 n 次方还原成毫米
double unscaledValue(qint32 nValue, int nDecimals);
// 20261125 ZJH PLC 写的那几项从哪起、共几个字（轮询一次读这么多）
std::pair<int, int> plcReadSpan(const PlcHandshake& hs);
// 20261125 ZJH 工位寄存器区占多少字（至少 s_nWordsPerStation，握手区挪远了就更大）
int stationAreaWords(const PlcHandshake& hs);
// 20261125 ZJH 工位寄存器区占多少字：再算上各拍照位逐行定的行
int stationAreaWords(const Station& station);
// 20261125 ZJH 双字按字序拆、拼（bHighFirst：高字在前）
QList<quint16> splitDword(qint32 nValue, bool bHighFirst);
qint32 joinDword(quint16 nFirst, quint16 nSecond, bool bHighFirst);

// 20261119 ZJH 一行寄存器说明
struct RegisterRow {
    int nAddress = 0;    // 20261119 ZJH 绝对地址
    QString strWho;      // 20261119 ZJH “PLC 写”或“视觉写”
    QString strMeaning;  // 20261119 ZJH 含义
    QString strField;    // 20261125 ZJH 握手区的键（地址能改的那几行）；测量值、CPK 那几行为空
};

// 20261119 ZJH 某工位的寄存器表；listItems 给出时，测量值按启用的判定项逐项列出
// 20261123 ZJH nDecimals：数值 ×10 的几次方（说明里写成 ×1000 等）
// 20261125 ZJH ------------------------------------------------ 结果区逐行定（docs/11 Q5a）
// 20261125 ZJH 回显和结果码一次连写三个字（结果码 = 回显 + 2、中间那格不是别的握手项）：中间那格会被写成 0
bool echoWrittenWithResult(const PlcHandshake& hs);
// 20261125 ZJH 一行占几个字（单字 1，双字、浮点 2）
int rowWords(const PlcValueRow& row);
// 20261125 ZJH 一行的写法说明，例如“双字 ×1000 有符号 低字在前”
QString rowFormatText(const PlcValueRow& row, int nDefaultDecimals, bool bStationHighFirst);
// 20261125 ZJH 一行的基本检查（类型、小数位、偏移、数据项写法）；不对时 strErr 说清
bool checkRow(const PlcValueRow& row, QString& strErr);
// 20261125 ZJH 一张结果区表的冲突：每行一句（空 = 没冲突）；行和行重叠、行压到握手区（逐行定时“测量值起始”那一项不算）
QStringList rowConflicts(const QList<PlcValueRow>& listRows, const PlcHandshake& hs);
// 20261125 ZJH 按启用的判定项生成缺省的逐行表（和自动排的一样：测量值起始起每项双字，开了 CPK 再接 CPK 和已就绪）
QList<PlcValueRow> defaultRows(const QList<JudgedItem>& listItems, const PlcHandshake& hs, bool bCpk);
// 20261125 ZJH 把逐行表打包成要写的块（偏移、字）：挨着的行并成一块；fnValue 给每行的值，空 = 没有（写 0）
// cpkReady、cavity 不乘倍率（写进去就是 1 / 0、腔体号）
// 20261126 ZJH fnText 给码内容行（code:）的文字；没给或空串写 0
QList<std::pair<int, QList<quint16>>> packRows(const QList<PlcValueRow>& listRows, int nDefaultDecimals,
                                               bool bStationHighFirst,
                                               const std::function<std::optional<double>(const QString&)>& fnValue,
                                               const std::function<QString(const QString&)>& fnText = {});

// 20261125 ZJH bCpk：拍照位开了“CPK 发给 PLC”，测量值后面接每项的 CPK（定了上下限的项）和一格“CPK 已就绪”
// 20261125 ZJH hs：这个工位的握手区布局（缺省是原来的那套）
// 20261125 ZJH pRows：拍照位勾了结果区逐行定，测量值那几行按它列
QList<RegisterRow> registerPlan(int nPlcBase, const QList<JudgedItem>& listItems = {}, int nDecimals = 3,
                                bool bCpk = false, const PlcHandshake& hs = {},
                                const QList<PlcValueRow>* pRows = nullptr);
// 20261125 ZJH 发给 PLC 的 CPK 有哪几项：启用、定了上下限的判定项（顺序同判定）
QList<JudgedItem> cpkItemsOf(const QList<JudgedItem>& listItems);

// 20261119 ZJH 两个工位基址是否重叠
bool basesOverlap(int nBaseA, int nBaseB);

// 20261124 ZJH 工位的多件结果区基址（没设时工位基址 + 100）
int multiAreaBase(const Station& station);
// 20261124 ZJH 工位的多件结果区字数：工位里多件拍照位最大的「最多几件」、连拍拍照位最大的张数，× 8 + 2；
// 都没有为 0（连拍的逐张结果也写在这块区，docs/07 第 3 节）
int multiAreaWords(const Station& station);
// 20261124 ZJH 连拍一张写进逐张结果区的 8 个字：码（有符号：1 OK、2 NG、0 “—”、负数没检成）、备用、
// 这一张第一件的前三个启用判定项（×10ⁿ 双字；没有的写 0）
// 20261125 ZJH bHighFirst：双字高字在前
QList<quint16> packBurstFrame(const BurstFrame& frame, int nDecimals, bool bHighFirst = false);
// 20261124 ZJH 整串写进逐张结果区：+0 张数（应收的），第 k 张从 +2 + 8(k−1) 起；没有结果时全 0
QList<quint16> packBurstArea(const ShotResult* pSeries, int nWords, int nDecimals, bool bHighFirst = false);
// 20261124 ZJH 多件结果区要写的字（nWords 个，不足的写 0）：结果码不是负数时写件数和每件的状态、毫米坐标、角度；
// 负数（没检成）或没有结果时全 0
QList<quint16> packMultiArea(const ShotResult* pResult, int nWords, int nDecimals, bool bHighFirst = false);
// 20261124 ZJH 工位多件结果区的寄存器说明（件数、第 1 件的四项、第 k 件怎么算、最后一件）；没有多件结果区为空
QList<RegisterRow> multiRegisterRows(const Station& station, int nDecimals = 3);
// 20261124 ZJH 所有工位的寄存器区、多件结果区有没有重叠；重叠时 strErr 说清哪两块
bool checkPlcAreas(const Project& project, QString& strErr);

}  // namespace gw::plc
