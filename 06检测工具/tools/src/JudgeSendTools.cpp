// 20261119 ZJH 判定、发送结果实现
#include "JudgeSendTools.h"

#include <cmath>

#include "gw/core/FakePlc.h"
#include "gw/core/PlcMap.h"
#include "gw/core/PlcPort.h"
#include "gw/core/ShotResult.h"

namespace gw {

namespace {

// 20261119 ZJH 一项的上下限设置
struct LimitSetting {
    bool bOn = true;              // 20261119 ZJH 启用
    std::optional<double> optLo;  // 20261119 ZJH 下限（没定为空）
    std::optional<double> optHi;  // 20261119 ZJH 上限
    double dK = 1;                // 20261119 ZJH 补偿系数
    double dB = 0;                // 20261119 ZJH 补偿偏移
};

// 20261119 ZJH 从 limits 里读一项
// 20261120 ZJH bDefaultOn：没设过“启用”时按这一项缺省判不判（ItemValue::bJudgeByDefault）
// 20261128 ZJH optDefLo / optDefHi：没定过上下限时用的缺省上下限（ItemValue::optDefaultLo / optDefaultHi）
LimitSetting limitOf(const JsonNode* pLimits, const QString& strKey, bool bDefaultOn = true,
                     std::optional<double> optDefLo = std::nullopt, std::optional<double> optDefHi = std::nullopt) {
    LimitSetting setting;
    setting.bOn = bDefaultOn;
    setting.optLo = optDefLo;  // 20261128 ZJH 先按缺省，下面有设过的就换成设的
    setting.optHi = optDefHi;
    const JsonNode* pItem = pLimits ? pLimits->find(strKey) : nullptr;
    // 20261119 ZJH 没设过：按缺省判不判、没有上下限
    if (!pItem || !pItem->isObject()) {
        return setting;
    }
    if (const JsonNode* p = pItem->find("on"); p && p->isBool()) {
        setting.bOn = p->toBool();
    }
    if (const JsonNode* p = pItem->find("lo"); p && p->isNumber()) {
        setting.optLo = p->toNumber();
    }
    if (const JsonNode* p = pItem->find("hi"); p && p->isNumber()) {
        setting.optHi = p->toNumber();
    }
    if (const JsonNode* p = pItem->find("k"); p && p->isNumber()) {
        setting.dK = p->toNumber();
    }
    if (const JsonNode* p = pItem->find("b"); p && p->isNumber()) {
        setting.dB = p->toNumber();
    }
    return setting;
}

// 20261119 ZJH 数字写短：最多 4 位小数，去掉末尾的 0
QString shortNumber(double dValue) {
    QString str = QString::number(dValue, 'f', 4);
    while (str.contains(QLatin1Char('.')) && (str.endsWith(QLatin1Char('0')) || str.endsWith(QLatin1Char('.')))) {
        str.chop(1);
    }
    return str;
}

// 20261119 ZJH 上下限按单位取整到合适的位数（毫米 4 位、像素 3 位）
double roundLimit(double dValue) {
    return std::round(dValue * 10000.0) / 10000.0;
}

}  // namespace

// ================================================================ 判定

// 20261119 ZJH 参数声明
QList<ParamDecl> JudgeTool::params() const {
    return {{QStringLiteral("limits"),
             QStringLiteral("上下限"),
             QStringLiteral("每一项：启用、下限、上限、补偿（乘系数加偏移）；点〔按最近 20 件定〕自动填"),
             QString(),
             ParamKind::Geometry,
             JsonNode::object(),
             0,
             0,
             {}}};
}

// 20261119 ZJH 按钮
QList<ToolAction> JudgeTool::actions() const {
    return {{QStringLiteral("autolimits"), QStringLiteral("按最近 20 件定"),
             QStringLiteral("用最近 20 拍的均值 ± max(3σ, 均值的 1%) 填上下限；不足 20 拍时用现有的")}};
}

// 20261119 ZJH 换算
double JudgeTool::convert(const ItemValue& item, const Calib& calib, double dK, double dB, QString& strUnitOut) {
    double dValue = item.dValue;
    strUnitOut = item.strUnit;
    // 20261119 ZJH 有标定：像素换毫米（长度用 X、Y 平均，坐标按各自方向）
    if (calib.isValid()) {
        if (item.strUnit == QStringLiteral("px")) {
            dValue *= (calib.dMmPerPxX + calib.dMmPerPxY) / 2.0;
            strUnitOut = QStringLiteral("mm");
        } else if (item.strUnit == QStringLiteral("px.x")) {
            dValue *= calib.dMmPerPxX;
            strUnitOut = QStringLiteral("mm");
        } else if (item.strUnit == QStringLiteral("px.y")) {
            dValue *= calib.dMmPerPxY;
            strUnitOut = QStringLiteral("mm");
        } else if (item.strUnit == QStringLiteral("px2")) {
            dValue *= calib.dMmPerPxX * calib.dMmPerPxY;  // 20261126 ZJH 面积按 X、Y 比例相乘
            strUnitOut = QStringLiteral("mm²");
        }
    } else if (item.strUnit == QStringLiteral("px2")) {
        strUnitOut = QStringLiteral("px²");  // 20261126 ZJH 没标定：面积显示平方像素
    } else if (item.strUnit.startsWith(QStringLiteral("px"))) {
        strUnitOut = QStringLiteral("px");  // 20261119 ZJH 没标定：显示像素并标明
    }
    return dValue * dK + dB;  // 20261119 ZJH 补偿
}

// 20261119 ZJH 运行：逐项判定
ToolResult JudgeTool::run(const ToolContext& ctx, const ParamSet& params) {
    ToolResult result;
    const JsonNode* pLimits = params.value(QStringLiteral("limits"));
    int nOver = 0;            // 20261125 ZJH 超上下限的项数（docs/11 Q20：到“超限几项”才判 NG）
    QString strFirstOver;     // 20261125 ZJH 第一条超限的原因
    bool bWrongSeen = false;  // 20261128 ZJH 已经有对 / 不对项不过了（原因已经用它）
    // 20261119 ZJH 它前面所有工具的全部输出项
    for (const ToolRun& run : ctx.listEarlier) {
        for (const ItemValue& item : run.result.listItems) {
            const QString strKey = QStringLiteral("%1.%2").arg(run.nToolId).arg(item.strKey);
            const LimitSetting setting =
                limitOf(pLimits, strKey, item.bJudgeByDefault, item.optDefaultLo, item.optDefaultHi);
            JudgedItem judged;
            judged.nToolId = run.nToolId;
            judged.strKey = item.strKey;
            judged.strLabel =
                QStringLiteral("%1 · %2").arg(run.strName, item.strLabel.isEmpty() ? item.strKey : item.strLabel);
            judged.dValue = convert(item, ctx.calib, setting.dK, setting.dB, judged.strUnit);
            judged.bValid = item.bValid && run.result.ok();
            judged.bOn = setting.bOn;
            judged.dLo = setting.optLo.value_or(0);
            judged.dHi = setting.optHi.value_or(0);
            judged.bHasLimits = setting.optLo.has_value() && setting.optHi.has_value();
            // 20261128 ZJH 判定里没设过上下限、用的是工具给的缺省
            const JsonNode* pSet = pLimits ? pLimits->find(strKey) : nullptr;
            judged.bDefaultLimits = item.optDefaultLo && item.optDefaultHi &&
                                    !(pSet && pSet->isObject() && (pSet->find("lo") || pSet->find("hi")));
            // 20261119 ZJH 逐项判：关掉的不参与；没算出来、没定上下限、上下限反了、超限都不过
            if (!setting.bOn) {
                judged.bPass = true;
            } else if (!judged.bValid) {
                judged.bPass = false;
                judged.strReason = QStringLiteral("%1 没算出来").arg(judged.strLabel);
            } else if (!setting.optLo || !setting.optHi) {
                judged.bPass = false;
                judged.strReason = QStringLiteral("%1 还没定上下限").arg(judged.strLabel);
            } else if (*setting.optLo > *setting.optHi) {
                judged.bPass = false;
                judged.strReason = QStringLiteral("%1 下限大于上限").arg(judged.strLabel);
            } else if (judged.dValue < *setting.optLo) {
                judged.bPass = false;
                judged.strReason = QStringLiteral("%1 %2 小于下限 %3")
                                       .arg(judged.strLabel, shortNumber(judged.dValue), shortNumber(*setting.optLo));
            } else if (judged.dValue > *setting.optHi) {
                judged.bPass = false;
                judged.strReason = QStringLiteral("%1 %2 大于上限 %3")
                                       .arg(judged.strLabel, shortNumber(judged.dValue), shortNumber(*setting.optHi));
            }
            // 20261125 ZJH 真超限（不是没算出来、没定上下限）。20261128 ZJH 用缺省上下限的对 / 不对项不过不算“超限”，
            // 下面直接判 NG（以前它没上下限时一定 NG；“超限几项”设成 2 以上时不能因为它只算 1 项就放过内容不对的件）
            const bool bOverLimit = !judged.bPass && judged.bValid && judged.bHasLimits && !judged.bDefaultLimits &&
                                    *setting.optLo <= *setting.optHi;
            // 20261128 ZJH 判不过时工具补的那句接在后面（例如读到的和应有的是什么）
            if (!judged.bPass && judged.bValid && judged.bHasLimits && !item.strNote.isEmpty()) {
                judged.strReason += QStringLiteral("：") + item.strNote;
            }
            if (bOverLimit) {
                ++nOver;
                strFirstOver = strFirstOver.isEmpty() ? judged.strReason : strFirstOver;
            }
            // 20261119 ZJH 第一条不过的项决定判定工具的原因；20261125 ZJH 超限的先数着，最后按“超限几项”定。
            // 20261128 ZJH 对 / 不对项（缺省上下限）不过是真不合格，原因优先用它，不被前面的“还没定上下限”盖住
            const bool bWrongContent = !judged.bPass && judged.bValid && judged.bDefaultLimits;
            if (!judged.bPass && !bOverLimit && (result.ok() || (bWrongContent && !bWrongSeen))) {
                result.nStatus = tool_status::s_nJudgeNg;
                result.strReason = judged.strReason;
            }
            bWrongSeen = bWrongSeen || bWrongContent;
            result.listJudged.append(judged);
        }
    }
    // 20261125 ZJH 超限到了几项：判 NG（设了 1 项以上时说清超了几项）。20261128 ZJH 别的项没定上下限、已经 NG 了
    // 也换成超限的原因：真不合格比“还没定上下限”要紧，不能被它盖住（用户字符识别内容不对，界面只报了定位分数没定上下限）；
    // 已经是内容不对的原因时不换
    const int nNgItems = std::max(1, ctx.nNgItems);
    if (nOver >= nNgItems && !bWrongSeen) {
        result.nStatus = tool_status::s_nJudgeNg;
        result.strReason =
            nNgItems > 1
                ? QStringLiteral("%1（超限 %2 项，设的是 %3 项及以上判 NG）").arg(strFirstOver).arg(nOver).arg(nNgItems)
                : strFirstOver;
    }
    return result;
}

// 20261119 ZJH 按最近 20 件定
ToolResult JudgeTool::doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                               const QList<QList<ToolRun>>& listHistory) {
    // 20261119 ZJH 不认识的按钮
    if (strKey != QStringLiteral("autolimits")) {
        return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("没有“%1”这个按钮").arg(strKey));
    }
    constexpr int s_nWanted = 20;  // 20261119 ZJH 要多少拍
    const QList<QList<ToolRun>> listUse = listHistory.mid(std::max<qsizetype>(0, listHistory.size() - s_nWanted));
    // 20261119 ZJH 一拍也没有
    if (listUse.isEmpty()) {
        return ToolResult::failure(tool_status::s_nNotFound, QStringLiteral("还没拍过，没法定上下限"));
    }
    JsonNode limits =
        params.value(QStringLiteral("limits")) ? *params.value(QStringLiteral("limits")) : JsonNode::object();
    if (!limits.isObject()) {
        limits = JsonNode::object();
    }
    QMap<QString, QList<double>> mapValues;  // 20261119 ZJH 每项的历史值（换算、补偿后）
    QMap<QString, bool> mapDefaultOn;        // 20261120 ZJH 每项缺省判不判
    QStringList listOrder;                   // 20261119 ZJH 项的顺序
    for (const QList<ToolRun>& listRuns : listUse) {
        for (const ToolRun& run : listRuns) {
            // 20261119 ZJH 只用判定工具前面的工具，且只用算出来的值
            if (!run.result.ok()) {
                continue;
            }
            for (const ItemValue& item : run.result.listItems) {
                // 20261128 ZJH 有缺省上下限的对 / 不对项不按最近几件定：近几件里有内容不对的，定出来就成了
                // 0 ~ 1，以后内容不对也判过（评审改）
                if (!item.bValid || (item.optDefaultLo && item.optDefaultHi)) {
                    continue;
                }
                const QString strItemKey = QStringLiteral("%1.%2").arg(run.nToolId).arg(item.strKey);
                const LimitSetting setting = limitOf(&limits, strItemKey);
                QString strUnit;
                if (!mapValues.contains(strItemKey)) {
                    listOrder << strItemKey;
                    mapDefaultOn.insert(strItemKey, item.bJudgeByDefault);
                }
                mapValues[strItemKey].append(convert(item, ctx.calib, setting.dK, setting.dB, strUnit));
            }
        }
    }
    // 20261119 ZJH 前面没有能判定的数
    if (mapValues.isEmpty()) {
        return ToolResult::failure(tool_status::s_nNotFound, QStringLiteral("前面的工具还没有算出来的数"));
    }
    // 20261119 ZJH 逐项算均值和标准差，填上下限
    for (const QString& strItemKey : listOrder) {
        const QList<double>& listV = mapValues[strItemKey];
        double dSum = 0;
        for (double d : listV) {
            dSum += d;
        }
        const double dMean = dSum / listV.size();
        double dVar = 0;
        for (double d : listV) {
            dVar += (d - dMean) * (d - dMean);
        }
        const double dSigma = listV.size() > 1 ? std::sqrt(dVar / (listV.size() - 1)) : 0.0;  // 20261119 ZJH 样本标准差
        const double dHalf = std::max(3 * dSigma, 0.01 * std::abs(dMean));
        JsonNode entry = limits.find(strItemKey) && limits.find(strItemKey)->isObject() ? *limits.find(strItemKey)
                                                                                        : JsonNode::object();
        // 20261120 ZJH 启用：用户设过就留着；没设过按这一项缺省判不判（缺省不判的项只填上下限，不替人打勾）
        if (!entry.find("on")) {
            entry.set(QStringLiteral("on"), JsonNode::boolean(mapDefaultOn.value(strItemKey, true)));
        }
        entry.set(QStringLiteral("lo"), JsonNode::number(roundLimit(dMean - dHalf)));
        entry.set(QStringLiteral("hi"), JsonNode::number(roundLimit(dMean + dHalf)));
        limits.set(strItemKey, entry);
    }
    params.set(QStringLiteral("limits"), limits);
    ToolResult result = run(ctx, params);
    // 20261119 ZJH 不足 20 拍：成功但提示用了几拍
    if (listUse.size() < s_nWanted && result.ok()) {
        result.strReason = QStringLiteral("只有 %1 拍，按这 %1 拍定的上下限").arg(listUse.size());
    }
    return result;
}

// ================================================================ 发送结果

// 20261119 ZJH 参数声明
QList<ParamDecl> SendTool::params() const {
    return {{QStringLiteral("tested"),
             QStringLiteral("已测连通"),
             QStringLiteral("点〔测试连通〕成功后自动置上"),
             QString(),
             ParamKind::Bool,
             JsonNode::boolean(false),
             0,
             0,
             {}}};
}

// 20261119 ZJH 按钮
QList<ToolAction> SendTool::actions() const {
    return {{QStringLiteral("testplc"), QStringLiteral("测试连通"),
             QStringLiteral("试着连一下方案里设的 PLC（没设 PLC 时是软件里的假 PLC）")}};
}

// 20261119 ZJH 运行：写假 PLC。先写数据，再写回显指令码和结果码，最后置视觉触发（docs/00 握手第 3 步）
// 20261123 ZJH 方案里设了 PLC 时结果由握手写回（受理了检测指令的那一拍），这里只看连没连上（待确认 211）
ToolResult SendTool::run(const ToolContext& ctx, const ParamSet&) {
    // 20261119 ZJH 连不上
    if (!plc_port::online()) {
        return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("PLC 没连上，结果没发出去"));
    }
    // 20261123 ZJH 由握手写：不在这里写
    if (plc_port::handshakeWrites()) {
        return ToolResult{};
    }
    FakePlc& plc = FakePlc::instance();
    int nCode = shot_code::s_nNone;  // 20261119 ZJH 没有判定：0（和整拍汇总码一致）
    QList<JudgedItem> listItems;     // 20261119 ZJH 判定项
    for (const ToolRun& run : ctx.listEarlier) {
        // 20261119 ZJH 前面最近的判定工具决定结果码
        if (run.strType == QStringLiteral("judge")) {
            nCode = run.result.ok() ? shot_code::s_nOk : shot_code::s_nNg;
            listItems = run.result.listJudged;
        }
    }
    const int nBase = ctx.nPlcBase;
    int nIndex = 0;
    for (const JudgedItem& item : listItems) {
        if (!item.bOn) {
            continue;
        }
        const qint32 nValue = item.bValid ? static_cast<qint32>(std::lround(item.dValue * 1000)) : 0;
        plc.write(nBase + plc::s_nValues + 2 * nIndex, nValue & 0xFFFF);              // 20261119 ZJH 低字
        plc.write(nBase + plc::s_nValues + 2 * nIndex + 1, (nValue >> 16) & 0xFFFF);  // 20261119 ZJH 高字
        ++nIndex;
    }
    plc.write(nBase + plc::s_nEchoCommand, plc::s_nCmdDetect);
    plc.write(nBase + plc::s_nResultCode, nCode);
    plc.write(nBase + plc::s_nVisionTrigger, 1);
    return ToolResult{};
}

// 20261119 ZJH 测试连通
ToolResult SendTool::doAction(const QString& strKey, const ToolContext&, ParamSet& params,
                              const QList<QList<ToolRun>>&) {
    // 20261119 ZJH 不认识的按钮
    if (strKey != QStringLiteral("testplc")) {
        return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("没有“%1”这个按钮").arg(strKey));
    }
    QString strWhy;  // 20261123 ZJH 连不上的原因
    // 20261119 ZJH 连不上
    if (!plc_port::test(strWhy)) {
        params.set(QStringLiteral("tested"), JsonNode::boolean(false));
        return ToolResult::failure(tool_status::s_nCalcFailed, strWhy);
    }
    params.set(QStringLiteral("tested"), JsonNode::boolean(true));
    return ToolResult{};
}

}  // namespace gw
