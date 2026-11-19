// 20261119 ZJH 单元接口辅助类实现：PinValues、ExecContext
#include "gw/core/UnitInterface.h"

#include <QLoggingCategory>

// 20261119 ZJH 单元日志分类：单元经 ExecContext::log 写日志都进这里
Q_LOGGING_CATEGORY(lcUnit, "gw.unit")

namespace gw {

// 20261119 ZJH 初始化列表构造
PinValues::PinValues(std::initializer_list<std::pair<QString, Value>> listInit) {
    // 20261119 ZJH 逐项插入，重复键以后者为准
    for (const auto& pairItem : listInit) {
        m_mapValues.insert(pairItem.first, pairItem.second);
    }
}

// 20261119 ZJH 取数值：不是 Number 返回缺省值
double PinValues::number(const QString& strKey, double dDefault) const {
    const Value val = m_mapValues.value(strKey);
    return val.is(ValueType::Number) ? val.toNumber() : dDefault;
}

// 20261119 ZJH 取布尔：不是 Bool 返回缺省值
bool PinValues::boolean(const QString& strKey, bool bDefault) const {
    const Value val = m_mapValues.value(strKey);
    return val.is(ValueType::Bool) ? val.toBool() : bDefault;
}

// 20261119 ZJH 取字符串：Text / Enum / File 都可，其余返回缺省值
QString PinValues::text(const QString& strKey, const QString& strDefault) const {
    const Value val = m_mapValues.value(strKey);
    // 20261119 ZJH 三种字符串类型之一
    if (val.is(ValueType::Text) || val.is(ValueType::Enum) || val.is(ValueType::File)) {
        return val.toText();
    }
    return strDefault;
}

// 20261119 ZJH 引擎构造上下文
ExecContext::ExecContext(RunMode eMode, const std::atomic_bool* pCancel, QDeadlineTimer deadline, QString strUnitId,
                         int nLoopIndex, ProgressFn fnProgress)
    : m_eMode(eMode),
      m_fnProgress(std::move(fnProgress)),
      m_pCancel(pCancel),
      m_deadline(deadline),
      m_strUnitId(std::move(strUnitId)),
      m_nLoopIndex(nLoopIndex) {}

// 20261119 ZJH 上报进度：夹到 0~1 后转给引擎
void ExecContext::reportProgress(double dFraction, const QString& strMessage) const {
    // 20261119 ZJH 没有回调（例如单元测试里）就忽略
    if (!m_fnProgress) {
        return;
    }
    m_fnProgress(qBound(0.0, dFraction, 1.0), strMessage);
}

// 20261119 ZJH 单元日志：加上单元 id 和循环序号前缀，经统一日志处理器输出
void ExecContext::log(QtMsgType eType, const QString& strMessage) const {
    // 20261119 ZJH 前缀形如 "[u8#3] "（#3 为循环序号，不在循环里不写）
    QString strPrefix = QStringLiteral("[") + m_strUnitId;
    if (m_nLoopIndex >= 0) {
        strPrefix += QStringLiteral("#") + QString::number(m_nLoopIndex);
    }
    strPrefix += QStringLiteral("] ");
    const QString strLine = strPrefix + strMessage;  // 20261119 ZJH 完整正文
    // 20261119 ZJH 按级别分派到对应的 Qt 日志宏
    switch (eType) {
        case QtDebugMsg:
            qCDebug(lcUnit).noquote() << strLine;
            break;
        case QtInfoMsg:
            qCInfo(lcUnit).noquote() << strLine;
            break;
        case QtWarningMsg:
            qCWarning(lcUnit).noquote() << strLine;
            break;
        default:
            qCCritical(lcUnit).noquote() << strLine;  // 20261119 ZJH Critical / Fatal 都按严重错误记，不终止进程
            break;
    }
}

}  // namespace gw
