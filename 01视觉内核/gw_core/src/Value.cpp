// 20261119 ZJH Value 与 ValueType 实现
#include "gw/core/Value.h"

#include <QJsonArray>
#include <QStringList>

namespace gw {

namespace {

// 20261119 ZJH 类型与字符串对照表
struct TypeName {
    ValueType eType;      // 20261119 ZJH 枚举值
    const char* pszName;  // 20261119 ZJH 存档名
};
constexpr TypeName s_arrTypeNames[] = {
    {ValueType::Image, "image"},
    {ValueType::Region, "region"},
    {ValueType::Pose2D, "pose2D"},
    {ValueType::Number, "number"},
    {ValueType::Bool, "bool"},
    {ValueType::Text, "text"},
    {ValueType::Enum, "enum"},
    {ValueType::File, "file"},
    {ValueType::List, "list"},
    {ValueType::Record, "record"},
    {ValueType::PointCloud, "pointCloud"},
};

// 20261119 ZJH 空列表、空记录的共享实例，类型不符时返回它们的引用
const ValueList& emptyList() {
    static const ValueList s_listEmpty;  // 20261119 ZJH 进程内唯一
    return s_listEmpty;
}
const ValueRecord& emptyRecord() {
    static const ValueRecord s_recEmpty;  // 20261119 ZJH 进程内唯一
    return s_recEmpty;
}

// 20261119 ZJH 按 JSON 形状推断类型（List / Record 内部元素用）
std::optional<Value> inferFromJson(const QJsonValue& jsonValue) {
    // 20261119 ZJH 按 JSON 类型分派
    switch (jsonValue.type()) {
        case QJsonValue::Bool:
            return Value::boolean(jsonValue.toBool());
        case QJsonValue::Double:
            return Value::number(jsonValue.toDouble());
        case QJsonValue::String:
            return Value::text(jsonValue.toString());
        case QJsonValue::Array:
            return Value::fromJson(ValueType::List, jsonValue);
        case QJsonValue::Object:
            return Value::fromJson(ValueType::Record, jsonValue);
        case QJsonValue::Null:
            return Value();  // 20261119 ZJH null 元素保留为空值
        default:
            return std::nullopt;  // 20261119 ZJH Undefined 不接受
    }
}

}  // namespace

// ------------------------------------------------------------------ ValueType

// 20261119 ZJH 枚举转字符串
QString valueTypeToString(ValueType eType) {
    // 20261119 ZJH 查表
    for (const TypeName& item : s_arrTypeNames) {
        if (item.eType == eType) {
            return QString::fromLatin1(item.pszName);  // 20261119 ZJH 命中
        }
    }
    return {};  // 20261119 ZJH 不会到这里
}

// 20261119 ZJH 字符串转枚举
std::optional<ValueType> valueTypeFromString(const QString& strName) {
    // 20261119 ZJH 查表
    for (const TypeName& item : s_arrTypeNames) {
        if (strName == QLatin1String(item.pszName)) {
            return item.eType;  // 20261119 ZJH 命中
        }
    }
    return std::nullopt;  // 20261119 ZJH 未知名字
}

// ------------------------------------------------------------------ 构造

// 20261119 ZJH 以下工厂函数：设类型标签和载荷
Value Value::number(double dValue) {
    Value v;
    v.m_eType = ValueType::Number;
    v.m_payload = dValue;
    return v;
}
Value Value::boolean(bool bValue) {
    Value v;
    v.m_eType = ValueType::Bool;
    v.m_payload = bValue;
    return v;
}
Value Value::text(const QString& strValue) {
    Value v;
    v.m_eType = ValueType::Text;
    v.m_payload = strValue;
    return v;
}
Value Value::enumeration(const QString& strOption) {
    Value v;
    v.m_eType = ValueType::Enum;
    v.m_payload = strOption;
    return v;
}
Value Value::file(const QString& strFileName) {
    Value v;
    v.m_eType = ValueType::File;
    v.m_payload = strFileName;
    return v;
}
Value Value::list(ValueList listItems) {
    Value v;
    v.m_eType = ValueType::List;
    // 20261119 ZJH 移入共享不可变容器，之后复制 Value 只增加引用计数
    v.m_payload = std::make_shared<const ValueList>(std::move(listItems));
    return v;
}
Value Value::record(ValueRecord recFields) {
    Value v;
    v.m_eType = ValueType::Record;
    v.m_payload = std::make_shared<const ValueRecord>(std::move(recFields));
    return v;
}

// 20261119 ZJH 图像、区域、位姿
Value Value::image(const Image& img) {
    Value v;
    v.m_eType = ValueType::Image;
    v.m_payload = img;  // 20261119 ZJH Image 复制只增加缓冲区引用计数
    return v;
}
Value Value::region(const Region& region) {
    Value v;
    v.m_eType = ValueType::Region;
    v.m_payload = region;
    return v;
}
Value Value::pose(const Pose2D& pose) {
    Value v;
    v.m_eType = ValueType::Pose2D;
    v.m_payload = pose;
    return v;
}

// ------------------------------------------------------------------ 取值

// 20261119 ZJH 空值没有类型
std::optional<ValueType> Value::type() const {
    if (isNull()) {
        return std::nullopt;  // 20261119 ZJH 空值
    }
    return m_eType;  // 20261119 ZJH 类型标签
}

double Value::toNumber() const {
    const double* pValue = std::get_if<double>(&m_payload);  // 20261119 ZJH 类型不符时为空指针
    return pValue ? *pValue : 0.0;                           // 20261119 ZJH 不符返回 0
}

bool Value::toBool() const {
    const bool* pValue = std::get_if<bool>(&m_payload);
    return pValue ? *pValue : false;  // 20261119 ZJH 不符返回 false
}

QString Value::toText() const {
    const QString* pValue = std::get_if<QString>(&m_payload);
    return pValue ? *pValue : QString();  // 20261119 ZJH 不符返回空串
}

const ValueList& Value::toList() const {
    const auto* pList = std::get_if<std::shared_ptr<const ValueList>>(&m_payload);
    return pList ? **pList : emptyList();  // 20261119 ZJH 不符返回共享空列表
}

const ValueRecord& Value::toRecord() const {
    const auto* pRec = std::get_if<std::shared_ptr<const ValueRecord>>(&m_payload);
    return pRec ? **pRec : emptyRecord();  // 20261119 ZJH 不符返回共享空记录
}

Image Value::toImage() const {
    const Image* pImg = std::get_if<Image>(&m_payload);
    return pImg ? *pImg : Image();  // 20261119 ZJH 不符返回空图像
}

Region Value::toRegion() const {
    const Region* pRegion = std::get_if<Region>(&m_payload);
    return pRegion ? *pRegion : Region();  // 20261119 ZJH 不符返回空区域
}

Pose2D Value::toPose() const {
    const Pose2D* pPose = std::get_if<Pose2D>(&m_payload);
    return pPose ? *pPose : Pose2D();  // 20261119 ZJH 不符返回零位姿
}

// ------------------------------------------------------------------ JSON

// 20261119 ZJH 普通 JSON
QJsonValue Value::toJson() const {
    // 20261119 ZJH 空值写 null
    if (isNull()) {
        return QJsonValue(QJsonValue::Null);
    }
    // 20261119 ZJH 按类型输出
    switch (m_eType) {
        case ValueType::Number:
            return toNumber();
        case ValueType::Bool:
            return toBool();
        case ValueType::Text:
        case ValueType::Enum:
        case ValueType::File:
            return toText();
        case ValueType::List: {
            QJsonArray jsonArr;  // 20261119 ZJH 逐元素转换
            for (const Value& item : toList()) {
                jsonArr.append(item.toJson());
            }
            return jsonArr;
        }
        case ValueType::Record: {
            QJsonObject jsonObj;  // 20261119 ZJH 逐字段转换
            const ValueRecord& rec = toRecord();
            for (auto it = rec.cbegin(); it != rec.cend(); ++it) {
                jsonObj.insert(it.key(), it.value().toJson());
            }
            return jsonObj;
        }
        case ValueType::Region:
            return toRegion().toJson();
        case ValueType::Pose2D:
            return toPose().toJson();
        case ValueType::Image: {
            // 20261119 ZJH 图像只写摘要，像素按日期存文件，库里只存路径（由存储模块负责）
            const Image img = toImage();
            return QJsonObject{{QStringLiteral("width"), img.width()},
                               {QStringLiteral("height"), img.height()},
                               {QStringLiteral("format"), int(img.format())}};
        }
        default:
            return QJsonValue(QJsonValue::Null);  // 20261119 ZJH 点云阶段 4 再做
    }
}

// 20261119 ZJH 按期望类型从普通 JSON 构造
std::optional<Value> Value::fromJson(ValueType eType, const QJsonValue& jsonValue) {
    // 20261119 ZJH 按期望类型检查 JSON 形状
    switch (eType) {
        case ValueType::Number:
            // 20261119 ZJH 必须是数
            if (!jsonValue.isDouble()) {
                return std::nullopt;
            }
            return number(jsonValue.toDouble());
        case ValueType::Bool:
            if (!jsonValue.isBool()) {
                return std::nullopt;
            }
            return boolean(jsonValue.toBool());
        case ValueType::Text:
        case ValueType::Enum:
        case ValueType::File: {
            // 20261119 ZJH 三种字符串类型都要求 JSON 字符串
            if (!jsonValue.isString()) {
                return std::nullopt;
            }
            Value v = text(jsonValue.toString());  // 20261119 ZJH 先按文本构造
            v.m_eType = eType;                     // 20261119 ZJH 再改成期望的类型标签
            return v;
        }
        case ValueType::List: {
            // 20261119 ZJH 必须是数组，逐元素推断
            if (!jsonValue.isArray()) {
                return std::nullopt;
            }
            ValueList listItems;
            for (const QJsonValue& jsonItem : jsonValue.toArray()) {
                std::optional<Value> optItem = inferFromJson(jsonItem);
                if (!optItem) {
                    return std::nullopt;  // 20261119 ZJH 任一元素不合法则整体失败
                }
                listItems.append(*optItem);
            }
            return list(std::move(listItems));
        }
        case ValueType::Record: {
            // 20261119 ZJH 必须是对象，逐字段推断
            if (!jsonValue.isObject()) {
                return std::nullopt;
            }
            ValueRecord recFields;
            const QJsonObject jsonObj = jsonValue.toObject();
            for (auto it = jsonObj.constBegin(); it != jsonObj.constEnd(); ++it) {
                std::optional<Value> optField = inferFromJson(it.value());
                if (!optField) {
                    return std::nullopt;
                }
                recFields.insert(it.key(), *optField);
            }
            return record(std::move(recFields));
        }
        case ValueType::Region: {
            // 20261119 ZJH 区域：{"runs":[...]}
            std::optional<Region> optRegion = Region::fromJson(jsonValue.toObject());
            return optRegion ? std::optional<Value>(region(*optRegion)) : std::nullopt;
        }
        case ValueType::Pose2D: {
            // 20261119 ZJH 位姿：{"row":..,"col":..,"angleDeg":..}
            std::optional<Pose2D> optPose = Pose2D::fromJson(jsonValue.toObject());
            return optPose ? std::optional<Value>(pose(*optPose)) : std::nullopt;
        }
        default:
            return std::nullopt;  // 20261119 ZJH 图像、点云不能由 JSON 构造
    }
}

// 20261119 ZJH 带类型标签的 JSON
QJsonObject Value::toTypedJson() const {
    QJsonObject jsonObj;  // 20261119 ZJH 输出对象
    // 20261119 ZJH 空值单独标记
    if (isNull()) {
        jsonObj[QStringLiteral("type")] = QStringLiteral("null");
        return jsonObj;
    }
    jsonObj[QStringLiteral("type")] = valueTypeToString(m_eType);  // 20261119 ZJH 类型标签
    // 20261119 ZJH 列表和记录的元素也带类型标签，保证无损
    if (m_eType == ValueType::List) {
        QJsonArray jsonArr;
        for (const Value& item : toList()) {
            jsonArr.append(item.toTypedJson());
        }
        jsonObj[QStringLiteral("value")] = jsonArr;
    } else if (m_eType == ValueType::Record) {
        QJsonObject jsonFields;
        const ValueRecord& rec = toRecord();
        for (auto it = rec.cbegin(); it != rec.cend(); ++it) {
            jsonFields.insert(it.key(), it.value().toTypedJson());
        }
        jsonObj[QStringLiteral("value")] = jsonFields;
    } else {
        jsonObj[QStringLiteral("value")] = toJson();  // 20261119 ZJH 标量直接写普通 JSON
    }
    return jsonObj;
}

// 20261119 ZJH 从带类型标签的 JSON 还原
std::optional<Value> Value::fromTypedJson(const QJsonObject& jsonObj) {
    const QString strType = jsonObj.value(QStringLiteral("type")).toString();  // 20261119 ZJH 类型标签
    // 20261119 ZJH 空值
    if (strType == QLatin1String("null")) {
        return Value();
    }
    const std::optional<ValueType> optType = valueTypeFromString(strType);
    // 20261119 ZJH 未知类型
    if (!optType) {
        return std::nullopt;
    }
    const QJsonValue jsonPayload = jsonObj.value(QStringLiteral("value"));  // 20261119 ZJH 载荷
    // 20261119 ZJH 列表：元素逐个按带标签格式还原
    if (*optType == ValueType::List) {
        if (!jsonPayload.isArray()) {
            return std::nullopt;
        }
        ValueList listItems;
        for (const QJsonValue& jsonItem : jsonPayload.toArray()) {
            std::optional<Value> optItem = fromTypedJson(jsonItem.toObject());
            if (!optItem) {
                return std::nullopt;
            }
            listItems.append(*optItem);
        }
        return list(std::move(listItems));
    }
    // 20261119 ZJH 记录：字段逐个按带标签格式还原
    if (*optType == ValueType::Record) {
        if (!jsonPayload.isObject()) {
            return std::nullopt;
        }
        ValueRecord recFields;
        const QJsonObject jsonFields = jsonPayload.toObject();
        for (auto it = jsonFields.constBegin(); it != jsonFields.constEnd(); ++it) {
            std::optional<Value> optField = fromTypedJson(it.value().toObject());
            if (!optField) {
                return std::nullopt;
            }
            recFields.insert(it.key(), *optField);
        }
        return record(std::move(recFields));
    }
    return fromJson(*optType, jsonPayload);  // 20261119 ZJH 标量走普通 JSON 构造
}

// ------------------------------------------------------------------ 比较与调试

// 20261119 ZJH 深比较：类型标签和载荷都相等
bool Value::operator==(const Value& other) const {
    // 20261119 ZJH 空值只等于空值
    if (isNull() || other.isNull()) {
        return isNull() && other.isNull();
    }
    // 20261119 ZJH 类型不同不相等（Text 与 Enum 即使字符串相同也不等）
    if (m_eType != other.m_eType) {
        return false;
    }
    // 20261119 ZJH 列表和记录比较内容而不是指针
    if (m_eType == ValueType::List) {
        return toList() == other.toList();
    }
    if (m_eType == ValueType::Record) {
        return toRecord() == other.toRecord();
    }
    return m_payload == other.m_payload;  // 20261119 ZJH 标量直接比较载荷
}

// 20261119 ZJH 调试文本
QString Value::toDebugString() const {
    // 20261119 ZJH 空值
    if (isNull()) {
        return QStringLiteral("null");
    }
    const QString strType = valueTypeToString(m_eType);  // 20261119 ZJH 类型名做前缀
    // 20261119 ZJH 按类型拼内容
    switch (m_eType) {
        case ValueType::Number:
            return QStringLiteral("number(%1)").arg(toNumber());
        case ValueType::Bool:
            return toBool() ? QStringLiteral("bool(true)") : QStringLiteral("bool(false)");
        case ValueType::Text:
        case ValueType::Enum:
        case ValueType::File:
            return QStringLiteral("%1(\"%2\")").arg(strType, toText());
        case ValueType::List: {
            QStringList listParts;
            for (const Value& item : toList()) {
                listParts << item.toDebugString();
            }
            return QStringLiteral("list[%1]").arg(listParts.join(QStringLiteral(", ")));
        }
        case ValueType::Record: {
            QStringList listParts;
            const ValueRecord& rec = toRecord();
            for (auto it = rec.cbegin(); it != rec.cend(); ++it) {
                listParts << it.key() + QLatin1Char('=') + it.value().toDebugString();
            }
            return QStringLiteral("record{%1}").arg(listParts.join(QStringLiteral(", ")));
        }
        case ValueType::Image:
            return QStringLiteral("image(%1x%2)").arg(toImage().width()).arg(toImage().height());
        case ValueType::Pose2D:
            return QStringLiteral("pose2D(%1, %2, %3deg)")
                .arg(toPose().dRow)
                .arg(toPose().dCol)
                .arg(toPose().dAngleDeg);
        case ValueType::Region:
            return QStringLiteral("region(area=%1)").arg(toRegion().area());
        default:
            return strType;  // 20261119 ZJH 其余类型只写类型名
    }
}

}  // namespace gw
