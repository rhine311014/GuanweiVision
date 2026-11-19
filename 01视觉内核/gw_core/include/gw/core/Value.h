// 20261119 ZJH Value：引脚上流动的值。不可变、复制廉价（大对象都经共享指针引用）
#pragma once

#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QMap>
#include <QString>
#include <memory>
#include <optional>
#include <variant>

#include "gw/core/Geometry.h"
#include "gw/core/GwCoreExport.h"
#include "gw/core/Image.h"
#include "gw/core/ValueType.h"

namespace gw {

class Value;
using ValueList = QList<Value>;            // 20261119 ZJH 列表载荷
using ValueRecord = QMap<QString, Value>;  // 20261119 ZJH 记录载荷：字段名有序

// 20261119 ZJH 引脚值。默认构造为空值（isNull），表示“没有值”（例如上游没执行）
class GW_CORE_EXPORT Value {
public:
    Value() = default;  // 20261119 ZJH 空值

    // 20261119 ZJH 按类型构造。Text / Enum / File 都存字符串，靠类型标签区分
    static Value number(double dValue);
    static Value boolean(bool bValue);
    static Value text(const QString& strValue);
    static Value enumeration(const QString& strOption);
    static Value file(const QString& strFileName);
    static Value list(ValueList listItems);
    static Value record(ValueRecord recFields);
    static Value image(const Image& img);       // 20261119 ZJH 只增加图像引用计数，不复制像素
    static Value region(const Region& region);  // 20261119 ZJH 游程列表隐式共享
    static Value pose(const Pose2D& pose);

    bool isNull() const { return std::holds_alternative<std::monostate>(m_payload); }  // 20261119 ZJH 是否空值
    // 20261119 ZJH 值类型；空值时返回 std::nullopt
    std::optional<ValueType> type() const;
    // 20261119 ZJH 是否是指定类型（空值对任何类型都返回 false）
    bool is(ValueType eType) const { return !isNull() && m_eType == eType; }

    // 20261119 ZJH 取值。类型不符时返回该类型的“零值”，调用方应先用 is() 判断
    double toNumber() const;
    bool toBool() const;
    QString toText() const;  // 20261119 ZJH Text / Enum / File 都可取
    const ValueList& toList() const;
    const ValueRecord& toRecord() const;
    Image toImage() const;    // 20261119 ZJH 返回共享同一缓冲区的副本；类型不符返回空图像
    Region toRegion() const;  // 20261119 ZJH 类型不符返回空区域
    Pose2D toPose() const;    // 20261119 ZJH 类型不符返回零位姿

    // 20261119 ZJH 普通 JSON：Number->数，Bool->布尔，Text/Enum/File->字符串，List->数组，Record->对象；空值->null
    // Region / Pose2D -> 各自的 JSON 对象；Image 只写尺寸和格式（像素不进 JSON）
    QJsonValue toJson() const;
    // 20261119 ZJH 按期望类型从普通 JSON 构造（流程文件里的常数就走这里）；JSON 形状与类型不符时返回空
    // List / Record 的元素按 JSON 形状推断类型（数->Number，字符串->Text，数组->List，对象->Record）
    static std::optional<Value> fromJson(ValueType eType, const QJsonValue& jsonValue);

    // 20261119 ZJH 带类型标签的 JSON，无损往返：{"type":"enum","value":"blobArea"}；空值为 {"type":"null"}
    QJsonObject toTypedJson() const;
    static std::optional<Value> fromTypedJson(const QJsonObject& jsonObj);

    bool operator==(const Value& other) const;  // 20261119 ZJH 类型和内容都相等；空值只等于空值
    bool operator!=(const Value& other) const { return !(*this == other); }

    // 20261119 ZJH 调试文本（日志、测试失败信息），例如 number(4)、enum("blobArea")
    QString toDebugString() const;

private:
    // 20261119 ZJH 载荷：monostate=空；double=Number；bool=Bool；QString=Text/Enum/File；
    // 列表和记录经 shared_ptr<const> 共享，Image / Region 自身就是共享的，Value 复制时都不复制内容
    using Payload = std::variant<std::monostate, double, bool, QString, std::shared_ptr<const ValueList>,
                                 std::shared_ptr<const ValueRecord>, Image, Region, Pose2D>;

    ValueType m_eType = ValueType::Number;  // 20261119 ZJH 类型标签；空值时无意义
    Payload m_payload;                      // 20261119 ZJH 载荷
};

}  // namespace gw
