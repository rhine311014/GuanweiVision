// 20261119 ZJH PLC 寄存器对照表（照原型的“PLC 指令清单”；真协议 P2 再定）
// 每个工位占 100 个字，偏移相对工位基址。PLC 写：+0 触发、+2 指令码、+4 参数 1；视觉写：+48 状态、+50 视觉触发、+52 回显指令码、+54 结果码、+60 起测量值
#pragma once

#include <QList>
#include <QString>

#include "gw/core/Tool.h"

namespace gw::plc {

constexpr int s_nWordsPerStation = 100;  // 20261119 ZJH 每个工位占的字数（基址相差不足它就算重叠）
constexpr int s_nPlcTrigger = 0;         // 20261119 ZJH PLC 触发
constexpr int s_nCommand = 2;            // 20261119 ZJH 指令码
constexpr int s_nParam1 = 4;             // 20261119 ZJH 参数 1（拍照号 / 品种号）
constexpr int s_nParam2 = 6;             // 20261123 ZJH 参数 2（32 位，本期不用，留给 P4/P5）
constexpr int s_nPlcAreaWords = 8;       // 20261123 ZJH PLC 写区 +0 ~ +7，轮询时一次读完
constexpr int s_nStatus = 48;            // 20261119 ZJH 视觉状态（心跳）：1 运行、2 停止、3 退出
constexpr int s_nHeartbeat = 49;         // 20261123 ZJH 心跳计数：每秒加 1，到 32767 回 0
constexpr int s_nVisionTrigger = 50;     // 20261119 ZJH 视觉触发
constexpr int s_nEchoCommand = 52;       // 20261119 ZJH 回显指令码
constexpr int s_nResultCode = 54;        // 20261119 ZJH 结果码
constexpr int s_nReplyData = 56;         // 20261123 ZJH 回复数据 1（32 位）：查当前品种回品种号，检测回拍照号
constexpr int s_nValues = 60;            // 20261119 ZJH 测量值起始（每项 ×10ⁿ，双字，低字在前）
constexpr int s_nMaxValues = 20;         // 20261123 ZJH 最多发几项（+60 ~ +99）

// 20261123 ZJH 视觉状态
constexpr int s_nStateRunning = 1;  // 20261123 ZJH 运行（生产中）
constexpr int s_nStateStopped = 2;  // 20261123 ZJH 停止（调机、停线）
constexpr int s_nStateExit = 3;     // 20261123 ZJH 退出（软件关了）

// 20261119 ZJH 指令码
constexpr int s_nCmdReset = 1;         // 20261119 ZJH 复位
constexpr int s_nCmdSwitchRecipe = 5;  // 20261119 ZJH 换品种
constexpr int s_nCmdQueryRecipe = 6;   // 20261119 ZJH 查当前品种
constexpr int s_nCmdDetect = 10;       // 20261119 ZJH 检测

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

// 20261119 ZJH 一行寄存器说明
struct RegisterRow {
    int nAddress = 0;    // 20261119 ZJH 绝对地址
    QString strWho;      // 20261119 ZJH “PLC 写”或“视觉写”
    QString strMeaning;  // 20261119 ZJH 含义
};

// 20261119 ZJH 某工位的寄存器表；listItems 给出时，测量值按启用的判定项逐项列出
// 20261123 ZJH nDecimals：数值 ×10 的几次方（说明里写成 ×1000 等）
QList<RegisterRow> registerPlan(int nPlcBase, const QList<JudgedItem>& listItems = {}, int nDecimals = 3);

// 20261119 ZJH 两个工位基址是否重叠
bool basesOverlap(int nBaseA, int nBaseB);

}  // namespace gw::plc
