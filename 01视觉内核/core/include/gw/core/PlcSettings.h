// 20261123 ZJH PLC 连接设置（docs/05 第 2 节）：project.json 的 plc 对象
// kind：none 没设 PLC；fake 进程内的假 PLC（用例、没接 PLC 时）；mc3e 三菱 MC 3E 帧二进制；kvlink 基恩士上位链路
// 20261126 ZJH 第二批（待确认 B1、B2）：mc3eascii 三菱 MC 3E 帧 ASCII；modbus Modbus TCP（保持寄存器，带站号）
// 读到不认识的 kind、超出范围的数一律拒绝并说清是哪一项（不认识的输入要明确回失败）
#pragma once

#include <QMap>
#include <QString>
#include <QStringList>

#include "gw/core/OrderedJson.h"

namespace gw {

struct PlcSettings {
    QString strKind = QStringLiteral("none");  // 20261123 ZJH none | fake | mc3e | kvlink | mc3eascii | modbus
    QString strHost;                           // 20261123 ZJH PLC 的 IP（走以太网的都要）
    int nPort = 0;                             // 20261123 ZJH PLC 的端口（走以太网的都要）
    int nPollMs = 10;                          // 20261123 ZJH 轮询间隔
    int nTimeoutMs = 500;                      // 20261123 ZJH 每次读写的超时
    int nDecimals = 3;                         // 20261123 ZJH 数值 ×10 的几次方
    QString strDevice;                         // 20261123 ZJH 软元件：三菱缺省 D，基恩士 DM，Modbus HR
    int nUnitId = 1;                           // 20261126 ZJH Modbus 站号，缺省 1（待确认 B3）
    int nAckTimeoutMs = 5000;                  // 20261123 ZJH 等 PLC 取走结果（清视觉触发）的超时
    // 20261125 ZJH 现场改过的指令码（docs/11 Q5c）：内部指令码（plc::s_nCmd*）-> 现场用的码；没改的不在里面
    QMap<int, int> mapCommandCodes;

    // 20261123 ZJH 是不是走以太网的真 PLC
    bool isNetwork() const;
    // 20261123 ZJH 连了 PLC（fake 也算）
    bool isEnabled() const { return strKind != QStringLiteral("none"); }
    // 20261123 ZJH 界面上的协议名，例如“三菱 MC 3E 二进制”
    QString kindText() const;

    bool operator==(const PlcSettings&) const = default;
};

// 20261125 ZJH 指令码（docs/11 Q5c）：内部码是程序里认的（plc::s_nCmd*），现场码是 PLC 实际发的，可改
namespace plc_cmd {
// 20261125 ZJH 一种指令：内部码、写进 project.json 的键、现场叫法
struct Info {
    int nInternal = 0;
    QString strKey;
    QString strName;
};
const QList<Info>& all();  // 20261125 ZJH 认得的指令，界面也按这个顺序
// 20261125 ZJH 某指令现场用的码（没改过就是内部码）
int siteCode(const PlcSettings& settings, int nInternal);
// 20261125 ZJH PLC 发来的码对应哪条指令；不认识回 0
int internalCode(const PlcSettings& settings, int nSite);
// 20261125 ZJH 检查一套指令码：1 ~ 32767、互不相同；不对时 strErr 说清是哪两条
bool checkCodes(const PlcSettings& settings, QString& strErr);
}  // namespace plc_cmd

namespace plc_kind {
// 20261123 ZJH 认得的 kind，界面下拉也按这个顺序
QStringList all();
// 20261123 ZJH 某协议认得的软元件；第一个是缺省
QStringList devicesOf(const QString& strKind);

// 20261129 ZJH 所有协议里能写的最大字地址：MC 3E 首地址 3 字节（16777215）。方案里的 PLC 基址不能超过它
constexpr int s_nMaxAddress = 0xFFFFFF;

// 20261129 ZJH 这个协议、软元件能读写的最大字地址（从 0 起）：mc3e 按首地址 3 字节；kvlink 按 KV-8000 的软元件范围
// （DM / EM 65534、FM 32767、ZF 524287、W 7FFF），老机型更小的由 PLC 回 E0；none、fake 按 s_nMaxAddress；
// 20261203 ZJH mc3eascii 首地址 6 个字符（D、R 十进制 999999，W、ZR 十六进制 FFFFFF）；modbus 地址 16 位（65535）
int maxAddress(const QString& strKind, const QString& strDevice);
}  // namespace plc_kind

// 20261129 ZJH 是不是点分十进制的 IPv4（四段 0 ~ 255，只用 ASCII 数字，不补前导 0——有的系统把 010 当八进制）
bool isIpv4Text(const QString& strHost);

// 20261123 ZJH 从 project.json 的 plc 对象读；缺的字段用缺省值，错的字段返回 false 并填中文原因（不改输出）
bool plcSettingsFromJson(const JsonNode& node, PlcSettings& settingsOut, QString& strErr);
// 20261123 ZJH 写成 plc 对象（只写这个 kind 用得到的字段）
JsonNode plcSettingsToJson(const PlcSettings& settings);

}  // namespace gw
