// 20261123 ZJH PLC 连接设置的读写和校验
#include "gw/core/PlcSettings.h"

#include "gw/core/PlcMap.h"

#include <algorithm>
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

// 20261129 ZJH 点分十进制 IPv4
bool isIpv4Text(const QString& strHost) {
    const QStringList listParts = strHost.split(QLatin1Char('.'));
    if (listParts.size() != 4) {
        return false;
    }
    for (const QString& strPart : listParts) {
        // 20261129 ZJH 1 ~ 3 位 ASCII 数字，不补前导 0
        if (strPart.isEmpty() || strPart.size() > 3 || (strPart.size() > 1 && strPart[0] == QLatin1Char('0'))) {
            return false;
        }
        for (const QChar ch : strPart) {
            if (ch < QLatin1Char('0') || ch > QLatin1Char('9')) {
                return false;
            }
        }
        if (strPart.toInt() > 255) {
            return false;
        }
    }
    return true;
}

// 20261123 ZJH 走以太网的真 PLC
bool PlcSettings::isNetwork() const {
    return strKind == QStringLiteral("mc3e") || strKind == QStringLiteral("kvlink") ||
           strKind == QStringLiteral("mc3eascii") || strKind == QStringLiteral("modbus");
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
    if (strKind == QStringLiteral("mc3eascii")) {
        return QStringLiteral("三菱 MC 3E ASCII");
    }
    if (strKind == QStringLiteral("modbus")) {
        return QStringLiteral("Modbus TCP");
    }
    if (strKind == QStringLiteral("fake")) {
        return QStringLiteral("进程内假 PLC");
    }
    return QStringLiteral("没设 PLC");  // 20261123 ZJH none
}

namespace plc_cmd {

// 20261125 ZJH 认得的指令（顺序同 PLC 页的指令码表）
const QList<Info>& all() {
    static const QList<Info> s_listAll{
        {plc::s_nCmdDetect, QStringLiteral("detect"), QStringLiteral("检测")},
        // 20261127 ZJH 一起拍（docs/11 第 11 节）
        {plc::s_nCmdDetectGroup, QStringLiteral("detectGroup"), QStringLiteral("一起拍")},
        {plc::s_nCmdBurstStart, QStringLiteral("burstStart"), QStringLiteral("连拍开始")},
        {plc::s_nCmdBurstEnd, QStringLiteral("burstEnd"), QStringLiteral("连拍结束")},
        {plc::s_nCmdSwitchRecipe, QStringLiteral("switchRecipe"), QStringLiteral("换品种")},
        {plc::s_nCmdQueryRecipe, QStringLiteral("queryRecipe"), QStringLiteral("查当前品种")},
        {plc::s_nCmdReset, QStringLiteral("reset"), QStringLiteral("复位")},
        // 20261126 ZJH 蓝膜（docs/09 第 7.2 节）：现场改码那张表从 6 条变 11 条
        {plc::s_nCmdCalibStart, QStringLiteral("calibStart"), QStringLiteral("标定开始")},
        {plc::s_nCmdCalibStep, QStringLiteral("calibStep"), QStringLiteral("走位完成")},
        {plc::s_nCmdCorner, QStringLiteral("corner"), QStringLiteral("拍角")},
        {plc::s_nCmdPickNext, QStringLiteral("pickNext"), QStringLiteral("取下一颗")},
        {plc::s_nCmdPickFail, QStringLiteral("pickFail"), QStringLiteral("取失败")},
        // 20261126 ZJH 对位（docs/17 第 4.2 节）
        {plc::s_nCmdAlignCalibStart, QStringLiteral("alignCalibStart"), QStringLiteral("对位标定开始")},
        {plc::s_nCmdAlignCalibStep, QStringLiteral("alignCalibStep"), QStringLiteral("对位走位完成")},
        {plc::s_nCmdAlign, QStringLiteral("align"), QStringLiteral("对位")},
        // 20261202 ZJH 对位按工位算：一条指令把工位里抓点的拍照位全拍完
        {plc::s_nCmdAlignAll, QStringLiteral("alignAll"), QStringLiteral("对位（全拍）")},
    };
    return s_listAll;
}

// 20261125 ZJH 现场码
int siteCode(const PlcSettings& settings, int nInternal) {
    return settings.mapCommandCodes.value(nInternal, nInternal);
}

// 20261125 ZJH 现场码 -> 内部码
int internalCode(const PlcSettings& settings, int nSite) {
    for (const Info& info : all()) {
        if (siteCode(settings, info.nInternal) == nSite) {
            return info.nInternal;
        }
    }
    return 0;  // 20261125 ZJH 不认识
}

// 20261125 ZJH 检查一套指令码
bool checkCodes(const PlcSettings& settings, QString& strErr) {
    const QList<Info>& listAll = all();
    for (qsizetype i = 0; i < listAll.size(); ++i) {
        const int nCode = siteCode(settings, listAll[i].nInternal);
        // 20261125 ZJH 0、负数、超出一个字：PLC 清指令码就是 0，不能拿来当指令
        if (nCode < 1 || nCode > 32767) {
            strErr = QStringLiteral("「%1」的指令码 %2 不对：要在 1 ~ 32767 之间（0 不能用）")
                         .arg(listAll[i].strName)
                         .arg(nCode);
            return false;
        }
        for (qsizetype k = 0; k < i; ++k) {
            // 20261125 ZJH 重号：PLC 发这个码分不出是哪条
            if (siteCode(settings, listAll[k].nInternal) == nCode) {
                strErr = QStringLiteral("「%1」和「%2」的指令码都是 %3，不能重号")
                             .arg(listAll[k].strName, listAll[i].strName)
                             .arg(nCode);
                return false;
            }
        }
    }
    return true;
}

}  // namespace plc_cmd

namespace plc_kind {

// 20261123 ZJH 认得的 kind
QStringList all() {
    // 20261126 ZJH 第二批协议排在后面，原来的下拉顺序不变
    return {QStringLiteral("none"),   QStringLiteral("fake"),      QStringLiteral("mc3e"),
            QStringLiteral("kvlink"), QStringLiteral("mc3eascii"), QStringLiteral("modbus")};
}

// 20261123 ZJH 某协议认得的软元件（字软元件，按字读写）
QStringList devicesOf(const QString& strKind) {
    // 20261123 ZJH 三菱：D 数据寄存器、W 链接寄存器、R 文件寄存器、ZR 扩展文件寄存器
    if (strKind == QStringLiteral("mc3e") || strKind == QStringLiteral("mc3eascii")) {
        return {QStringLiteral("D"), QStringLiteral("W"), QStringLiteral("R"), QStringLiteral("ZR")};
    }
    // 20261126 ZJH Modbus：只读写保持寄存器（4x）
    if (strKind == QStringLiteral("modbus")) {
        return {QStringLiteral("HR")};
    }
    // 20261123 ZJH 基恩士：DM 数据存储器、EM / FM 扩展数据存储器、ZF 文件寄存器、W 链接寄存器
    if (strKind == QStringLiteral("kvlink")) {
        return {QStringLiteral("DM"), QStringLiteral("EM"), QStringLiteral("FM"), QStringLiteral("ZF"),
                QStringLiteral("W")};
    }
    return {};  // 20261123 ZJH none、fake 没有软元件
}

// 20261129 ZJH 能读写的最大字地址
int maxAddress(const QString& strKind, const QString& strDevice) {
    if (strKind == QStringLiteral("kvlink")) {
        const QString strUpper = strDevice.toUpper();
        if (strUpper == QStringLiteral("DM") || strUpper == QStringLiteral("EM")) {
            return 65534;
        }
        if (strUpper == QStringLiteral("FM")) {
            return 32767;
        }
        if (strUpper == QStringLiteral("ZF")) {
            return 524287;
        }
        if (strUpper == QStringLiteral("W")) {
            return 0x7FFF;
        }
        return -1;  // 20261129 ZJH 不认识的软元件：一个都不能读写
    }
    // 20261203 ZJH 三菱 MC 3E ASCII：首地址 6 个字符，D、R 写十进制（最大 999999），W、ZR 写十六进制（最大 FFFFFF）
    if (strKind == QStringLiteral("mc3eascii")) {
        const QString strUpper = strDevice.toUpper();
        return strUpper == QStringLiteral("W") || strUpper == QStringLiteral("ZR") ? 0xFFFFFF : 999999;
    }
    // 20261203 ZJH Modbus TCP：地址 16 位
    if (strKind == QStringLiteral("modbus")) {
        return 65535;
    }
    return s_nMaxAddress;  // 20261129 ZJH mc3e（首地址 3 字节）、none、fake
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
                settings.nAckTimeoutMs, strErr) &&
        readInt(node, QStringLiteral("unitId"), QStringLiteral("站号"), 0, 255, settings.nUnitId, strErr);
    // 20261123 ZJH 某项不对：原因已填
    if (!bOk) {
        return false;
    }
    // 20261203 ZJH 站号只有 Modbus 用、也只在 Modbus 时写出：别的协议的文件里带着 unitId 时不留在内存里
    // （不然读进来和写出去的不一样，界面上什么都没改也会多出一步“改 PLC 设置”）
    if (settings.strKind != QStringLiteral("modbus")) {
        settings.nUnitId = PlcSettings{}.nUnitId;
    }
    // 20261129 ZJH 真 PLC 的 IP 要是数字地址（连的时候不查域名：查域名是同步的，没有超时）；没填允许（连的时候报）
    if (settings.isNetwork() && !settings.strHost.isEmpty() && !isIpv4Text(settings.strHost)) {
        strErr = QStringLiteral("PLC 设置的「IP」（host）= %1 不对：要写成 192.168.0.10 这样的四段数字（不补 0）")
                     .arg(settings.strHost);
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
    // 20261125 ZJH 改过的指令码：键要认得，码 1 ~ 32767、不重号
    if (const JsonNode* pCodes = node.find(QStringLiteral("commands"))) {
        if (!pCodes->isObject()) {
            strErr = QStringLiteral("PLC 设置的「指令码」（commands）应为对象");
            return false;
        }
        for (const plc_cmd::Info& info : plc_cmd::all()) {
            int nCode = info.nInternal;  // 20261125 ZJH 没写这条：用内部码
            if (!readInt(*pCodes, info.strKey, info.strName, 1, 32767, nCode, strErr)) {
                return false;
            }
            if (nCode != info.nInternal) {
                settings.mapCommandCodes.insert(info.nInternal, nCode);
            }
        }
        for (const JsonMember& member : pCodes->members()) {
            const QString& strKey = member.first;  // 20261125 ZJH 文件里写的键
            const bool bKnown = std::any_of(plc_cmd::all().cbegin(), plc_cmd::all().cend(),
                                            [&](const plc_cmd::Info& info) { return info.strKey == strKey; });
            if (!bKnown) {
                strErr = QStringLiteral("PLC 设置的「指令码」里 %1 不认识").arg(strKey);
                return false;
            }
        }
        // 20261127 ZJH 评审改：老方案的文件里没有「一起拍」这一条，而它的缺省码（13）现场已经改给了别的指令：
        // 给它让一个没人用的码（不然这份 PLC 设置会因为重号读不进来），界面上照样能再改
        // 20261202 ZJH 「对位（全拍）」43 同理
        for (const auto& [strKey, nInternal] :
             {std::pair<QString, int>{QStringLiteral("detectGroup"), plc::s_nCmdDetectGroup},
              std::pair<QString, int>{QStringLiteral("alignAll"), plc::s_nCmdAlignAll}}) {
            if (pCodes->find(strKey)) {
                continue;
            }
            QList<int> listUsed;  // 20261127 ZJH 别的指令现在用的码
            for (const plc_cmd::Info& info : plc_cmd::all()) {
                if (info.nInternal != nInternal) {
                    listUsed.append(settings.mapCommandCodes.value(info.nInternal, info.nInternal));
                }
            }
            int nFree = nInternal;
            while (listUsed.contains(nFree)) {
                ++nFree;
            }
            if (nFree != nInternal) {
                settings.mapCommandCodes.insert(nInternal, nFree);
            }
        }
        if (!plc_cmd::checkCodes(settings, strErr)) {
            return false;
        }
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
    // 20261126 ZJH Modbus 才有站号
    if (settings.strKind == QStringLiteral("modbus")) {
        node.set(QStringLiteral("unitId"), JsonNode::number(settings.nUnitId));
    }
    // 20261123 ZJH 连了 PLC 才有各项时间和小数位
    if (settings.isEnabled()) {
        node.set(QStringLiteral("pollMs"), JsonNode::number(settings.nPollMs));
        node.set(QStringLiteral("timeoutMs"), JsonNode::number(settings.nTimeoutMs));
        node.set(QStringLiteral("decimals"), JsonNode::number(settings.nDecimals));
        node.set(QStringLiteral("ackTimeoutMs"), JsonNode::number(settings.nAckTimeoutMs));
    }
    // 20261125 ZJH 改过的指令码才写
    if (!settings.mapCommandCodes.isEmpty()) {
        JsonNode nodeCodes = JsonNode::object();
        for (const plc_cmd::Info& info : plc_cmd::all()) {
            if (settings.mapCommandCodes.contains(info.nInternal)) {
                nodeCodes.set(info.strKey, JsonNode::number(settings.mapCommandCodes.value(info.nInternal)));
            }
        }
        node.set(QStringLiteral("commands"), nodeCodes);
    }
    return node;
}

}  // namespace gw
