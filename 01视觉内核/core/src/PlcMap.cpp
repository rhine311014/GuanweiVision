// 20261119 ZJH PLC 寄存器对照表实现
#include "gw/core/PlcMap.h"

#include <cstdlib>

namespace gw::plc {

// 20261119 ZJH 某工位的寄存器表
QList<RegisterRow> registerPlan(int nPlcBase, const QList<JudgedItem>& listItems) {
    const QString strPlc = QStringLiteral("PLC 写");
    const QString strVision = QStringLiteral("视觉写");
    QList<RegisterRow> listRows{
        {nPlcBase + s_nPlcTrigger, strPlc, QStringLiteral("PLC 触发")},
        {nPlcBase + s_nCommand, strPlc, QStringLiteral("指令码")},
        {nPlcBase + s_nParam1, strPlc, QStringLiteral("参数 1（拍照号 / 品种号）")},
        {nPlcBase + s_nStatus, strVision, QStringLiteral("视觉状态（心跳）")},
        {nPlcBase + s_nVisionTrigger, strVision, QStringLiteral("视觉触发（写完数据后置 1）")},
        {nPlcBase + s_nEchoCommand, strVision, QStringLiteral("回显指令码")},
        {nPlcBase + s_nResultCode, strVision, QStringLiteral("结果码（1 OK、2 NG、0 没有判定、负数出错）")},
    };
    int nIndex = 0;  // 20261119 ZJH 第几个启用的项
    for (const JudgedItem& item : listItems) {
        if (!item.bOn) {
            continue;  // 20261119 ZJH 关掉的项不发
        }
        listRows.append({nPlcBase + s_nValues + 2 * nIndex++, strVision,
                         QStringLiteral("%1 ×1000（双字，低字在前）").arg(item.strLabel)});
    }
    // 20261119 ZJH 还没有判定项：只说明起始地址
    if (nIndex == 0) {
        listRows.append({nPlcBase + s_nValues, strVision, QStringLiteral("测量值（×1000，双字）起始")});
    }
    return listRows;
}

// 20261119 ZJH 基址重叠
bool basesOverlap(int nBaseA, int nBaseB) {
    return std::abs(nBaseA - nBaseB) < s_nWordsPerStation;
}

}  // namespace gw::plc
