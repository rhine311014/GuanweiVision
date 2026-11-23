// 20261119 ZJH PLC 寄存器对照表实现
#include "gw/core/PlcMap.h"

#include <climits>
#include <cmath>
#include <cstdlib>

namespace gw::plc {

// 20261123 ZJH 整数化
qint32 scaledValue(double dValue, int nDecimals) {
    // 20261123 ZJH 不是有限数：发 0（无效项本来就发 0）
    if (!std::isfinite(dValue)) {
        return 0;
    }
    const double dScaled = std::round(dValue * std::pow(10.0, nDecimals));  // 20261123 ZJH 乘倍率后四舍五入
    // 20261123 ZJH 超出 32 位：截到边上
    if (dScaled >= static_cast<double>(INT_MAX)) {
        return INT_MAX;
    }
    if (dScaled <= static_cast<double>(INT_MIN)) {
        return INT_MIN;
    }
    return static_cast<qint32>(dScaled);
}

// 20261119 ZJH 某工位的寄存器表
QList<RegisterRow> registerPlan(int nPlcBase, const QList<JudgedItem>& listItems, int nDecimals) {
    const QString strScale =
        QStringLiteral("×%1").arg(static_cast<qint64>(std::pow(10.0, nDecimals)));  // 20261123 ZJH 倍率文字
    const QString strPlc = QStringLiteral("PLC 写");
    const QString strVision = QStringLiteral("视觉写");
    QList<RegisterRow> listRows{
        {nPlcBase + s_nPlcTrigger, strPlc, QStringLiteral("PLC 触发")},
        {nPlcBase + s_nCommand, strPlc, QStringLiteral("指令码")},
        {nPlcBase + s_nParam1, strPlc, QStringLiteral("参数 1（拍照号 / 品种号，双字）")},
        {nPlcBase + s_nParam2, strPlc, QStringLiteral("参数 2（双字，本版本不用）")},
        {nPlcBase + s_nStatus, strVision, QStringLiteral("视觉状态（1 运行、2 停止、3 退出）")},
        {nPlcBase + s_nHeartbeat, strVision, QStringLiteral("心跳计数（每秒加 1）")},
        {nPlcBase + s_nVisionTrigger, strVision, QStringLiteral("视觉触发（写完数据后置 1）")},
        {nPlcBase + s_nEchoCommand, strVision, QStringLiteral("回显指令码")},
        {nPlcBase + s_nResultCode, strVision, QStringLiteral("结果码（1 OK、2 NG、0 没有判定、负数出错）")},
        {nPlcBase + s_nReplyData, strVision, QStringLiteral("回复数据（双字：检测回拍照号，查品种回品种号）")},
    };
    int nIndex = 0;  // 20261119 ZJH 第几个启用的项
    for (const JudgedItem& item : listItems) {
        if (!item.bOn) {
            continue;  // 20261119 ZJH 关掉的项不发
        }
        listRows.append({nPlcBase + s_nValues + 2 * nIndex++, strVision,
                         QStringLiteral("%1 %2（双字，低字在前）").arg(item.strLabel, strScale)});
    }
    // 20261119 ZJH 还没有判定项：只说明起始地址
    if (nIndex == 0) {
        listRows.append({nPlcBase + s_nValues, strVision, QStringLiteral("测量值（%1，双字）起始").arg(strScale)});
    }
    return listRows;
}

// 20261119 ZJH 基址重叠
bool basesOverlap(int nBaseA, int nBaseB) {
    return std::abs(nBaseA - nBaseB) < s_nWordsPerStation;
}

}  // namespace gw::plc
