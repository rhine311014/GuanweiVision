// 20261119 ZJH Status：单元、引擎、插件统一使用的执行结果
// 状态码 + 原因的翻译键 + 原因参数；界面据此显示“分数 0.62 低于 0.70”这类文字，失败必须带原因
#pragma once

#include <QJsonObject>
#include <QString>
#include <QVariantMap>

#include "gw/core/GwCoreExport.h"

namespace gw {

// 20261119 ZJH 状态码；前四个来自单元接口规格，InvalidInput 由引擎在调用 execute 前报出（2026-11-19 用户确认新增）
enum class StatusCode {
    Ok,              // 20261119 ZJH 成功
    NotFound,        // 20261119 ZJH 未找到（例如匹配不到模板）
    OutOfTolerance,  // 20261119 ZJH 超差（找到了但不在公差内）
    Error,           // 20261119 ZJH 出错（算法异常、文件读不到等）
    InvalidInput     // 20261119 ZJH 输入无效（上游未执行、类型不符、必填为空），由引擎报出
};

// 20261119 ZJH 状态码与字符串互转，用于 JSON 存档和日志；未知字符串返回 Error
GW_CORE_EXPORT QString statusCodeToString(StatusCode eCode);
GW_CORE_EXPORT StatusCode statusCodeFromString(const QString& strCode);

// 20261119 ZJH 执行结果。值类型，可复制；默认构造即成功
class [[nodiscard]] GW_CORE_EXPORT Status {
public:
    Status() = default;  // 20261119 ZJH 默认成功，无原因

    // 20261119 ZJH 构造一个带原因的状态
    // 参数: eCode - 状态码; strReasonKey - 原因的翻译键，例如 "match.scoreLow"; mapArgs - 翻译文本里的命名参数
    Status(StatusCode eCode, QString strReasonKey, QVariantMap mapArgs = {});

    // 20261119 ZJH 便捷构造函数，按状态码命名
    static Status ok() { return Status(); }
    static Status notFound(const QString& strReasonKey, const QVariantMap& mapArgs = {});
    static Status outOfTolerance(const QString& strReasonKey, const QVariantMap& mapArgs = {});
    static Status error(const QString& strReasonKey, const QVariantMap& mapArgs = {});
    static Status invalidInput(const QString& strReasonKey, const QVariantMap& mapArgs = {});

    StatusCode code() const { return m_eCode; }                  // 20261119 ZJH 状态码
    bool isOk() const { return m_eCode == StatusCode::Ok; }      // 20261119 ZJH 是否成功
    const QString& reasonKey() const { return m_strReasonKey; }  // 20261119 ZJH 原因翻译键
    const QVariantMap& args() const { return m_mapArgs; }        // 20261119 ZJH 原因参数

    // 20261119 ZJH 出错位置：哪个单元、哪个引脚（引擎和校验器填写，单元自己不必填）
    const QString& unitId() const { return m_strUnitId; }
    const QString& pinKey() const { return m_strPinKey; }
    // 20261119 ZJH 附上出错位置，返回自身副本便于链式写法：return st.at("u3", "image");
    Status at(const QString& strUnitId, const QString& strPinKey = {}) const;

    // 20261119 ZJH 存档和结果缓存用的 JSON 形式；fromJson 对缺字段宽容，缺 code 视为 Error
    QJsonObject toJson() const;
    static Status fromJson(const QJsonObject& jsonObj);

    // 20261119 ZJH 日志和测试失败信息用的单行文本（不翻译），例如 "NotFound match.scoreLow {score=0.62} @u8.image"
    QString toDebugString() const;

    bool operator==(const Status& other) const;  // 20261119 ZJH 全字段相等

private:
    StatusCode m_eCode = StatusCode::Ok;  // 20261119 ZJH 状态码
    QString m_strReasonKey;               // 20261119 ZJH 原因翻译键，成功时为空
    QVariantMap m_mapArgs;                // 20261119 ZJH 原因参数，键名与翻译文本里的 {name} 对应
    QString m_strUnitId;                  // 20261119 ZJH 出错单元 id，可空
    QString m_strPinKey;                  // 20261119 ZJH 出错引脚名，可空
};

}  // namespace gw
