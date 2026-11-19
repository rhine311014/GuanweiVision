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
constexpr int s_nStatus = 48;            // 20261119 ZJH 视觉状态（心跳）
constexpr int s_nVisionTrigger = 50;     // 20261119 ZJH 视觉触发
constexpr int s_nEchoCommand = 52;       // 20261119 ZJH 回显指令码
constexpr int s_nResultCode = 54;        // 20261119 ZJH 结果码
constexpr int s_nValues = 60;            // 20261119 ZJH 测量值起始（每项 ×1000，双字，低字在前）

// 20261119 ZJH 指令码
constexpr int s_nCmdReset = 1;         // 20261119 ZJH 复位
constexpr int s_nCmdSwitchRecipe = 5;  // 20261119 ZJH 换品种
constexpr int s_nCmdQueryRecipe = 6;   // 20261119 ZJH 查当前品种
constexpr int s_nCmdDetect = 10;       // 20261119 ZJH 检测

// 20261119 ZJH 一行寄存器说明
struct RegisterRow {
    int nAddress = 0;    // 20261119 ZJH 绝对地址
    QString strWho;      // 20261119 ZJH “PLC 写”或“视觉写”
    QString strMeaning;  // 20261119 ZJH 含义
};

// 20261119 ZJH 某工位的寄存器表；listItems 给出时，测量值按启用的判定项逐项列出
QList<RegisterRow> registerPlan(int nPlcBase, const QList<JudgedItem>& listItems = {});

// 20261119 ZJH 两个工位基址是否重叠
bool basesOverlap(int nBaseA, int nBaseB);

}  // namespace gw::plc
