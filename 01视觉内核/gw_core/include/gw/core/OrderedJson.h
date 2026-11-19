// 20261119 ZJH 保序 JSON：解析时保留对象键的原始顺序和数字的原始写法，写出时按“规范写法”排版
// 用于方案 / 流程文件：读入再写出逐字节一致（任务 3.2）。QJsonObject 会按字母重排键，不能用于此处。
//
// 规范写法（写出规则，确定性的，只取决于内容）：
//   1. 缩进 2 个空格，文件末尾一个换行；键与值之间 ": "，同行元素之间 ", "
//   2. 空数组写 []，空对象写 {}
//   3. 含对象元素的数组总是多行（流程体里的单元一行一个）
//   4. 其余容器：若单行形式不超过 100 个字符（按 QString 长度）则写成单行，
//      单行对象写作 { "k": v, ... }，单行数组写作 [a, b]
//   5. 字符串原样输出 UTF-8（中文不转义），只转义 " \ 和控制字符
//   6. 数字：解析得到的保留原始写法；程序生成的整数写成整数，小数写最短的可往返形式
#pragma once

#include <QByteArray>
#include <QJsonValue>
#include <QString>
#include <utility>
#include <vector>

#include "gw/core/GwCoreExport.h"

namespace gw {

class JsonNode;
using JsonMember = std::pair<QString, JsonNode>;  // 20261119 ZJH 对象成员：键 + 值

// 20261119 ZJH 保序 JSON 节点（值语义）。子节点用 std::vector：标准保证允许元素类型在此处尚不完整
class GW_CORE_EXPORT JsonNode {
public:
    enum class Kind { Null, Bool, Number, String, Array, Object };

    JsonNode() = default;  // 20261119 ZJH null
    // 20261119 ZJH 便捷构造
    static JsonNode boolean(bool bValue);
    static JsonNode number(double dValue);                            // 20261119 ZJH 程序生成的数字，无原始写法
    static JsonNode numberRaw(double dValue, const QString& strRaw);  // 20261119 ZJH 解析得到的数字，保留原始写法
    static JsonNode string(const QString& strValue);
    static JsonNode array(std::vector<JsonNode> listItems = {});
    static JsonNode object(std::vector<JsonMember> listMembers = {});

    Kind kind() const { return m_eKind; }
    bool isNull() const { return m_eKind == Kind::Null; }
    bool isBool() const { return m_eKind == Kind::Bool; }
    bool isNumber() const { return m_eKind == Kind::Number; }
    bool isString() const { return m_eKind == Kind::String; }
    bool isArray() const { return m_eKind == Kind::Array; }
    bool isObject() const { return m_eKind == Kind::Object; }

    bool toBool() const { return m_bValue; }
    double toNumber() const { return m_dValue; }
    const QString& toString() const { return m_strValue; }       // 20261119 ZJH 字符串值
    const QString& rawNumber() const { return m_strRawNumber; }  // 20261119 ZJH 数字原始写法，程序生成的为空

    // 20261119 ZJH 数组
    const std::vector<JsonNode>& items() const { return m_listItems; }
    std::vector<JsonNode>& items() { return m_listItems; }
    // 20261119 ZJH 对象：成员按原始顺序
    const std::vector<JsonMember>& members() const { return m_listMembers; }
    std::vector<JsonMember>& members() { return m_listMembers; }
    // 20261119 ZJH 按键查成员；不存在返回 nullptr
    const JsonNode* find(const QString& strKey) const;
    // 20261119 ZJH 设置成员：已有则原位替换（保持顺序），没有则追加到末尾
    void set(const QString& strKey, const JsonNode& node);

    // 20261119 ZJH 与 Qt JSON 互转（对象键顺序在转为 QJsonObject 后丢失）
    QJsonValue toQJson() const;
    static JsonNode fromQJson(const QJsonValue& jsonValue);

    // 20261119 ZJH 语义相等：数字按数值比较，不看原始写法；对象按顺序比较成员
    bool operator==(const JsonNode& other) const;
    bool operator!=(const JsonNode& other) const { return !(*this == other); }

private:
    Kind m_eKind = Kind::Null;              // 20261119 ZJH 节点种类
    bool m_bValue = false;                  // 20261119 ZJH Bool 值
    double m_dValue = 0.0;                  // 20261119 ZJH Number 值
    QString m_strRawNumber;                 // 20261119 ZJH Number 原始写法
    QString m_strValue;                     // 20261119 ZJH String 值
    std::vector<JsonNode> m_listItems;      // 20261119 ZJH Array 元素
    std::vector<JsonMember> m_listMembers;  // 20261119 ZJH Object 成员
};

// 20261119 ZJH 解析错误位置
struct JsonParseError {
    QString strMessage;  // 20261119 ZJH 英文错误描述
    int nLine = 0;       // 20261119 ZJH 行号（从 1 开始）
    int nColumn = 0;     // 20261119 ZJH 列号（从 1 开始，按字节）
};

// 20261119 ZJH 解析 UTF-8 文本。严格 JSON：不允许注释、尾逗号、重复键
// 返回: 成功 true；失败 false 并填写 errOut
GW_CORE_EXPORT bool parseJson(const QByteArray& baText, JsonNode& nodeOut, JsonParseError& errOut);

// 20261119 ZJH 按规范写法输出 UTF-8 文本（末尾带换行）
GW_CORE_EXPORT QByteArray writeJson(const JsonNode& node);

}  // namespace gw
