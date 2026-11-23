// 20261123 ZJH PLC 连接设置的读写和校验
#include "gw/core/PlcSettings.h"

#include <cmath>

namespace gw {

namespace {

// 20261123 ZJH 读一个整数字段：没有就保留缺省；有但不是整数或超范围就报错
bool readInt(const JsonNode& node, const QString& strKey, const QString& strLabel, int nMin, int nMax, int& nOut,
             QString& strErr) {
    const JsonNode* pNode = node.find(strKey);
    // 20261123 ZJH 没写：用缺省
    if (!pNode) {
        return true;
    }
    const double dValue = pNode->toNumber();  // 20261123 ZJH 文件里的数
    // 20261123 ZJH 不是整数或超范围
    if (!pNode->isNumber() || std::floor(dValue) != dValue || dValue < nMin || dValue > nMax) {
        strErr = QStringLiteral("PLC 设置的「%1」（%2）应为 %3~%4 的整数").arg(strLabel, strKey).arg(nMin).arg(nMax);
        return false;
    }
    nOut = static_cast<int>(dValue);  // 20261123 ZJH 写出
    return true;
}

// 20261123 ZJH 读一个文字字段：没有就保留缺省；有但不是文字就报错
bool readText(const JsonNode& node, const QString& strKey, const QString& strLabel, QString& strOut, QString& strErr) {
    const JsonNode* pNode = node.find(strKey);
    // 20261123 ZJH 没写：用缺省
    if (!pNode) {
        return true;
    }
    // 20261123 ZJH 类型不对
    if (!pNode->isString()) {
        strErr = QStringLiteral("PLC 设置的「%1」（%2）应为文字").arg(strLabel, strKey);
        return false;
    }
    strOut = pNode->toString().trimmed();  // 20261123 ZJH 去掉首尾空白
    return true;
}

}  // namespace

// 20261123 ZJH 走以太网的真 PLC
bool PlcSettings::isNetwork() const {
    return strKind == QStringLiteral("mc3e") || strKind == QStringLiteral("kvlink");
}

// 20261123 ZJH 协议名
QString PlcSettings::kindText() const {
    // 20261123 ZJH 按 kind 给现场叫法
    if (strKind == QStringLiteral("mc3e")) {
        return QStringLiteral("三菱 MC 3E 二进制");
    }
    if (strKind == QStringLiteral("kvlink")) {
        return QStringLiteral("基恩士上位链路");
    }
    if (strKind == QStringLiteral("fake")) {
        return QStringLiteral("进程内假 PLC");
    }
    return QStringLiteral("没设 PLC");  // 20261123 ZJH none
}

namespace plc_kind {

// 20261123 ZJH 认得的 kind
QStringList all() {
    return {QStringLiteral("none"), QStringLiteral("fake"), QStringLiteral("mc3e"), QStringLiteral("kvlink")};
}

// 20261123 ZJH 某协议认得的软元件（字软元件，按字读写）
QStringList devicesOf(const QString& strKind) {
    // 20261123 ZJH 三菱：D 数据寄存器、W 链接寄存器、R 文件寄存器、ZR 扩展文件寄存器
    if (strKind == QStringLiteral("mc3e")) {
        return {QStringLiteral("D"), QStringLiteral("W"), QStringLiteral("R"), QStringLiteral("ZR")};
    }
    // 20261123 ZJH 基恩士：DM 数据存储器、EM / FM 扩展数据存储器、ZF 文件寄存器、W 链接寄存器
    if (strKind == QStringLiteral("kvlink")) {
        return {QStringLiteral("DM"), QStringLiteral("EM"), QStringLiteral("FM"), QStringLiteral("ZF"),
                QStringLiteral("W")};
    }
    return {};  // 20261123 ZJH none、fake 没有软元件
}

}  // namespace plc_kind

// 20261123 ZJH 读 plc 对象
bool plcSettingsFromJson(const JsonNode& node, PlcSettings& settingsOut, QString& strErr) {
    // 20261123 ZJH 必须是对象
    if (!node.isObject()) {
        strErr = QStringLiteral("PLC 设置应为对象");
        return false;
    }
    PlcSettings settings;  // 20261123 ZJH 先读到这里，全部通过才交出
    // 20261123 ZJH 协议：没写当 none；写了必须认得
    if (!readText(node, QStringLiteral("kind"), QStringLiteral("协议"), settings.strKind, strErr)) {
        return false;
    }
    if (!plc_kind::all().contains(settings.strKind)) {
        strErr = QStringLiteral("PLC 设置的「协议」（kind）= %1 不认识（只认 %2）")
                     .arg(settings.strKind, plc_kind::all().join('/'));
        return false;
    }
    // 20261123 ZJH 地址、端口、各项时间、小数位
    const bool bOk =
        readText(node, QStringLiteral("host"), QStringLiteral("IP"), settings.strHost, strErr) &&
        readInt(node, QStringLiteral("port"), QStringLiteral("端口"), 0, 65535, settings.nPort, strErr) &&
        readInt(node, QStringLiteral("pollMs"), QStringLiteral("轮询间隔"), 1, 1000, settings.nPollMs, strErr) &&
        readInt(node, QStringLiteral("timeoutMs"), QStringLiteral("读写超时"), 50, 10000, settings.nTimeoutMs,
                strErr) &&
        readInt(node, QStringLiteral("decimals"), QStringLiteral("小数位"), 0, 6, settings.nDecimals, strErr) &&
        readText(node, QStringLiteral("device"), QStringLiteral("软元件"), settings.strDevice, strErr) &&
        readInt(node, QStringLiteral("ackTimeoutMs"), QStringLiteral("等 PLC 取走结果"), 100, 60000,
                settings.nAckTimeoutMs, strErr);
    // 20261123 ZJH 某项不对：原因已填
    if (!bOk) {
        return false;
    }
    const QStringList listDevices = plc_kind::devicesOf(settings.strKind);  // 20261123 ZJH 这个协议认得的软元件
    settings.strDevice = settings.strDevice.toUpper();                      // 20261123 ZJH 统一大写
    // 20261123 ZJH 没写软元件：用这个协议的缺省；写了必须认得
    if (settings.strDevice.isEmpty() && !listDevices.isEmpty()) {
        settings.strDevice = listDevices.front();
    } else if (!settings.strDevice.isEmpty() && !listDevices.isEmpty() && !listDevices.contains(settings.strDevice)) {
        strErr = QStringLiteral("PLC 设置的「软元件」（device）= %1 不认识（%2 只认 %3）")
                     .arg(settings.strDevice, settings.kindText(), listDevices.join('/'));
        return false;
    }
    settingsOut = settings;  // 20261123 ZJH 全部通过才交出
    return true;
}

// 20261123 ZJH 写 plc 对象
JsonNode plcSettingsToJson(const PlcSettings& settings) {
    JsonNode node = JsonNode::object({{QStringLiteral("kind"), JsonNode::string(settings.strKind)}});
    // 20261123 ZJH 真 PLC 才有地址、端口、软元件
    if (settings.isNetwork()) {
        node.set(QStringLiteral("host"), JsonNode::string(settings.strHost));
        node.set(QStringLiteral("port"), JsonNode::number(settings.nPort));
        node.set(QStringLiteral("device"), JsonNode::string(settings.strDevice));
    }
    // 20261123 ZJH 连了 PLC 才有各项时间和小数位
    if (settings.isEnabled()) {
        node.set(QStringLiteral("pollMs"), JsonNode::number(settings.nPollMs));
        node.set(QStringLiteral("timeoutMs"), JsonNode::number(settings.nTimeoutMs));
        node.set(QStringLiteral("decimals"), JsonNode::number(settings.nDecimals));
        node.set(QStringLiteral("ackTimeoutMs"), JsonNode::number(settings.nAckTimeoutMs));
    }
    return node;
}

}  // namespace gw
