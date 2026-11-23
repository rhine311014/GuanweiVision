// 20261123 ZJH 「发送结果」工具看到的 PLC 实现
#include "gw/core/PlcPort.h"

#include <mutex>

#include "gw/core/FakePlc.h"

namespace gw::plc_port {

namespace {

std::mutex s_mutex;   // 20261123 ZJH 保护下面这份
Provider s_provider;  // 20261123 ZJH 当前的；fnOnline 为空表示缺省

// 20261123 ZJH 取一份当前的（锁里复制，锁外调用，免得回调里再来设）
Provider current() {
    std::lock_guard<std::mutex> lock(s_mutex);
    return s_provider;
}

}  // namespace

void setProvider(const Provider& provider) {
    std::lock_guard<std::mutex> lock(s_mutex);
    s_provider = provider;
}

bool online() {
    const Provider provider = current();
    // 20261123 ZJH 缺省：进程内假 PLC
    return provider.fnOnline ? provider.fnOnline() : FakePlc::instance().isOnline();
}

bool test(QString& strErr) {
    const Provider provider = current();
    // 20261123 ZJH 换过：按它的测法
    if (provider.fnOnline && provider.fnTest) {
        return provider.fnTest(strErr);
    }
    // 20261123 ZJH 缺省：假 PLC 在线就算通
    if (!FakePlc::instance().isOnline()) {
        strErr = QStringLiteral("PLC 连不上");
        return false;
    }
    return true;
}

bool handshakeWrites() {
    return current().bHandshakeWrites;
}

QString name() {
    const Provider provider = current();
    return provider.fnOnline ? provider.strName : QStringLiteral("进程内假 PLC");
}

}  // namespace gw::plc_port
