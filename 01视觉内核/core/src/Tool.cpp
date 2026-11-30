// 20261119 ZJH 工具接口的公共实现
#include "gw/core/Tool.h"

namespace gw {

// 20261126 ZJH ItemRef 写成参数值
QString ItemRef::toParam() const {
    return isValid() ? QStringLiteral("item:%1.%2").arg(nToolId).arg(strKey) : QString();
}

// 20261126 ZJH 参数值读成 ItemRef；写法不对当没选
ItemRef ItemRef::fromParam(const QString& strParam) {
    static const QString s_strPrefix = QStringLiteral("item:");
    const qsizetype nDot = strParam.indexOf(QLatin1Char('.'));
    // 20261126 ZJH 要有前缀、有点、点前面是正整数、点后面有键
    if (!strParam.startsWith(s_strPrefix) || nDot <= s_strPrefix.size() || nDot + 1 >= strParam.size()) {
        return {};
    }
    bool bOk = false;
    const int nId = strParam.mid(s_strPrefix.size(), nDot - s_strPrefix.size()).toInt(&bOk);
    return bOk && nId > 0 ? ItemRef{nId, strParam.mid(nDot + 1)} : ItemRef{};
}

// 20261119 ZJH 状态码的中文含义
QString toolStatusText(int nStatus) {
    // 20261119 ZJH 逐个对应 docs/01 的状态码表
    switch (nStatus) {
        case tool_status::s_nOk:
            return QStringLiteral("成功");
        case tool_status::s_nNotTrained:
            return QStringLiteral("还没训练");
        case tool_status::s_nNoImage:
            return QStringLiteral("没有图");
        case tool_status::s_nBadImage:
            return QStringLiteral("图不对");
        case tool_status::s_nNoLocator:
            return QStringLiteral("定位没找到，框没法跟随");
        case tool_status::s_nOutOfImage:
            return QStringLiteral("框跑到图外面了");
        case tool_status::s_nNotFound:
            return QStringLiteral("没找到");
        case tool_status::s_nCalcFailed:
            return QStringLiteral("计算失败");
        case tool_status::s_nTimeout:
            return QStringLiteral("超时");
        case tool_status::s_nJudgeNg:
            return QStringLiteral("判定不合格");
        default:
            return QStringLiteral("未知状态 %1").arg(nStatus);  // 20261119 ZJH 不认识的码也要说出来
    }
}

// 20261119 ZJH 构造参数集
ParamSet::ParamSet(JsonNode stored, const QList<ParamDecl>& listDecls, QMap<QString, QByteArray> mapModels)
    : m_stored(stored.isObject() ? std::move(stored) : JsonNode::object()), m_mapModels(std::move(mapModels)) {
    // 20261119 ZJH 记下每个参数的缺省值
    for (const ParamDecl& decl : listDecls) {
        m_mapDefaults.insert(decl.strKey, decl.def);
        // 20261130 ZJH 不再提供的选项值：记下各自现在按哪个值算
        for (auto it = decl.mapRetired.cbegin(); it != decl.mapRetired.cend(); ++it) {
            m_mapRetired[decl.strKey].insert(it.key(), JsonNode::string(it.value()));
        }
    }
}

// 20261119 ZJH 取值：品种优先，缺省兜底
const JsonNode* ParamSet::value(const QString& strKey) const& {
    // 20261119 ZJH 品种里有
    if (const JsonNode* pNode = m_stored.find(strKey)) {
        // 20261130 ZJH 存的是不再提供的选项值：给现在按它算的那个值
        if (const auto itKey = m_mapRetired.constFind(strKey); itKey != m_mapRetired.cend() && pNode->isString()) {
            if (const auto itValue = itKey->constFind(pNode->toString()); itValue != itKey->cend()) {
                return &itValue.value();
            }
        }
        return pNode;
    }
    const auto it = m_mapDefaults.constFind(strKey);
    // 20261119 ZJH 声明里有缺省值
    if (it != m_mapDefaults.cend() && !it->isNull()) {
        return &it.value();
    }
    return nullptr;  // 20261119 ZJH 都没有
}

// 20261119 ZJH 数字
double ParamSet::number(const QString& strKey, double dFallback) const {
    const JsonNode* pNode = value(strKey);
    return pNode && pNode->isNumber() ? pNode->toNumber() : dFallback;
}

// 20261119 ZJH 开关
bool ParamSet::boolean(const QString& strKey, bool bFallback) const {
    const JsonNode* pNode = value(strKey);
    return pNode && pNode->isBool() ? pNode->toBool() : bFallback;
}

// 20261119 ZJH 文字
QString ParamSet::text(const QString& strKey, const QString& strFallback) const {
    const JsonNode* pNode = value(strKey);
    return pNode && pNode->isString() ? pNode->toString() : strFallback;
}

// 20261119 ZJH 写值
void ParamSet::set(const QString& strKey, const JsonNode& node) {
    m_stored.set(strKey, node);
}

// 20261119 ZJH 失败结果
ToolResult ToolResult::failure(int nStatus, const QString& strReason) {
    ToolResult result;
    result.nStatus = nStatus;
    result.strReason = strReason;
    return result;
}

// 20261119 ZJH 缺省训练：不需要训练的工具直接成功
ToolResult ITool::train(const ToolContext&, ParamSet&) {
    return ToolResult{};
}

// 20261123 ZJH 缺省：位姿变了就换算
bool ITool::rebaseFollowersOnPoseChange(const JsonNode&) const {
    return true;
}

// 20261123 ZJH 缺省：参数里 trained 为真
bool ITool::isTrained(const JsonNode& stored) const {
    const JsonNode* pTrained = stored.find(QStringLiteral("trained"));
    return pTrained && pTrained->isBool() && pTrained->toBool();
}

// 20261119 ZJH 缺省动作：不认识的按钮明确回失败
ToolResult ITool::doAction(const QString& strKey, const ToolContext&, ParamSet&, const QList<QList<ToolRun>>&) {
    return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("这个工具没有“%1”").arg(strKey));
}

}  // namespace gw
