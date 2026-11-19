// 20261119 ZJH Status 实现
#include "gw/core/Status.h"

#include <QStringList>
#include <utility>

namespace gw {

namespace {

// 20261119 ZJH 状态码与字符串对照表，顺序与枚举一致
struct CodeName {
    StatusCode eCode;     // 20261119 ZJH 枚举值
    const char* pszName;  // 20261119 ZJH 存档用字符串
};
constexpr CodeName s_arrCodeNames[] = {
    {StatusCode::Ok, "ok"},
    {StatusCode::NotFound, "notFound"},
    {StatusCode::OutOfTolerance, "outOfTolerance"},
    {StatusCode::Error, "error"},
    {StatusCode::InvalidInput, "invalidInput"},
};

}  // namespace

// 20261119 ZJH 枚举转字符串：查表
QString statusCodeToString(StatusCode eCode) {
    // 20261119 ZJH 遍历对照表找到对应名字
    for (const CodeName& item : s_arrCodeNames) {
        if (item.eCode == eCode) {
            return QString::fromLatin1(item.pszName);  // 20261119 ZJH 找到即返回
        }
    }
    return QStringLiteral("error");  // 20261119 ZJH 不会到这里，兜底按出错
}

// 20261119 ZJH 字符串转枚举：查表，未知字符串按出错处理（宁可报错不可当成功）
StatusCode statusCodeFromString(const QString& strCode) {
    // 20261119 ZJH 遍历对照表比较名字
    for (const CodeName& item : s_arrCodeNames) {
        if (strCode == QLatin1String(item.pszName)) {
            return item.eCode;  // 20261119 ZJH 命中
        }
    }
    return StatusCode::Error;  // 20261119 ZJH 未知值
}

// 20261119 ZJH 通用构造：参数按值传入后移动，避免多余复制
Status::Status(StatusCode eCode, QString strReasonKey, QVariantMap mapArgs)
    : m_eCode(eCode), m_strReasonKey(std::move(strReasonKey)), m_mapArgs(std::move(mapArgs)) {}

// 20261119 ZJH 以下四个便捷构造函数只是固定状态码
Status Status::notFound(const QString& strReasonKey, const QVariantMap& mapArgs) {
    return Status(StatusCode::NotFound, strReasonKey, mapArgs);
}
Status Status::outOfTolerance(const QString& strReasonKey, const QVariantMap& mapArgs) {
    return Status(StatusCode::OutOfTolerance, strReasonKey, mapArgs);
}
Status Status::error(const QString& strReasonKey, const QVariantMap& mapArgs) {
    return Status(StatusCode::Error, strReasonKey, mapArgs);
}
Status Status::invalidInput(const QString& strReasonKey, const QVariantMap& mapArgs) {
    return Status(StatusCode::InvalidInput, strReasonKey, mapArgs);
}

// 20261119 ZJH 复制一份并填上出错位置
Status Status::at(const QString& strUnitId, const QString& strPinKey) const {
    Status result = *this;           // 20261119 ZJH 复制，不改原对象
    result.m_strUnitId = strUnitId;  // 20261119 ZJH 出错单元
    result.m_strPinKey = strPinKey;  // 20261119 ZJH 出错引脚
    return result;                   // 20261119 ZJH 返回带位置的副本
}

// 20261119 ZJH 转 JSON：空字段不写，保持存档紧凑
QJsonObject Status::toJson() const {
    QJsonObject jsonObj;                                            // 20261119 ZJH 输出对象
    jsonObj[QStringLiteral("code")] = statusCodeToString(m_eCode);  // 20261119 ZJH 状态码必写
    // 20261119 ZJH 有原因才写原因
    if (!m_strReasonKey.isEmpty()) {
        jsonObj[QStringLiteral("reason")] = m_strReasonKey;
    }
    // 20261119 ZJH 有参数才写参数
    if (!m_mapArgs.isEmpty()) {
        jsonObj[QStringLiteral("args")] = QJsonObject::fromVariantMap(m_mapArgs);
    }
    // 20261119 ZJH 有位置才写位置
    if (!m_strUnitId.isEmpty()) {
        jsonObj[QStringLiteral("unit")] = m_strUnitId;
    }
    if (!m_strPinKey.isEmpty()) {
        jsonObj[QStringLiteral("pin")] = m_strPinKey;
    }
    return jsonObj;  // 20261119 ZJH 返回 JSON
}

// 20261119 ZJH 从 JSON 还原；缺 code 时按出错处理
Status Status::fromJson(const QJsonObject& jsonObj) {
    Status result;  // 20261119 ZJH 先默认构造再逐字段填
    result.m_eCode = jsonObj.contains(QStringLiteral("code"))
                         ? statusCodeFromString(jsonObj.value(QStringLiteral("code")).toString())
                         : StatusCode::Error;  // 20261119 ZJH 缺状态码不能当成功
    result.m_strReasonKey = jsonObj.value(QStringLiteral("reason")).toString();
    result.m_mapArgs = jsonObj.value(QStringLiteral("args")).toObject().toVariantMap();
    result.m_strUnitId = jsonObj.value(QStringLiteral("unit")).toString();
    result.m_strPinKey = jsonObj.value(QStringLiteral("pin")).toString();
    return result;  // 20261119 ZJH 返回还原结果
}

// 20261119 ZJH 单行调试文本
QString Status::toDebugString() const {
    QString strText = statusCodeToString(m_eCode);  // 20261119 ZJH 以状态码开头
    // 20261119 ZJH 附原因键
    if (!m_strReasonKey.isEmpty()) {
        strText += QLatin1Char(' ') + m_strReasonKey;
    }
    // 20261119 ZJH 附参数，形如 {score=0.62, min=0.7}
    if (!m_mapArgs.isEmpty()) {
        QStringList listParts;  // 20261119 ZJH 每个参数一段
        // 20261119 ZJH QVariantMap 按键名有序，输出稳定
        for (auto it = m_mapArgs.cbegin(); it != m_mapArgs.cend(); ++it) {
            listParts << it.key() + QLatin1Char('=') + it.value().toString();
        }
        strText += QStringLiteral(" {") + listParts.join(QStringLiteral(", ")) + QLatin1Char('}');
    }
    // 20261119 ZJH 附位置，形如 @u8.image
    if (!m_strUnitId.isEmpty()) {
        strText += QStringLiteral(" @") + m_strUnitId;
        if (!m_strPinKey.isEmpty()) {
            strText += QLatin1Char('.') + m_strPinKey;
        }
    }
    return strText;  // 20261119 ZJH 返回调试文本
}

// 20261119 ZJH 全字段比较
bool Status::operator==(const Status& other) const {
    return m_eCode == other.m_eCode && m_strReasonKey == other.m_strReasonKey && m_mapArgs == other.m_mapArgs &&
           m_strUnitId == other.m_strUnitId && m_strPinKey == other.m_strPinKey;
}

}  // namespace gw
