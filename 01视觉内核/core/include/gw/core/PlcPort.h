// 20261123 ZJH 「发送结果」工具看到的 PLC（待确认 211）：工具在 gw_tools 里，不认识通讯模块，经这里问
// 缺省（没设 PLC）：进程内假 PLC，工具自己往它的表里写（P1 的做法）。
// 软件按方案的 plc 设置换成别的：连没连上、〔测试连通〕怎么测、结果是不是由握手写（接了 PLC 时调机重算不往 PLC 写）。
// 线程安全：检测线程、调机线程都会问。
#pragma once

#include <QString>
#include <functional>

namespace gw::plc_port {

// 20261123 ZJH 一个 PLC 的样子
struct Provider {
    std::function<bool()> fnOnline;               // 20261123 ZJH 现在连着没有
    std::function<bool(QString& strErr)> fnTest;  // 20261123 ZJH 〔测试连通〕：连得上返回 true，否则填原因
    bool bHandshakeWrites = false;                // 20261123 ZJH 结果由握手写回（工具不写）
    QString strName;                              // 20261123 ZJH 说明，例如“三菱 MC 3E 二进制 192.168.0.10:7110”
};

// 20261123 ZJH 换成某个 PLC；传空的 Provider（fnOnline 为空）回到缺省的进程内假 PLC
void setProvider(const Provider& provider);
bool online();               // 20261123 ZJH 连着没有
bool test(QString& strErr);  // 20261123 ZJH 测试连通
bool handshakeWrites();      // 20261123 ZJH 结果由握手写
QString name();              // 20261123 ZJH 说明

}  // namespace gw::plc_port
