// 20261119 ZJH 保序 JSON 实现：严格解析器 + 规范写法输出
#include "gw/core/OrderedJson.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <QStringList>
#include <charconv>
#include <cmath>

namespace gw {

namespace {

constexpr int s_nMaxDepth = 256;        // 20261119 ZJH 最大嵌套深度，防止恶意文件栈溢出
constexpr int s_nMaxInlineChars = 100;  // 20261119 ZJH 单行容器的最大长度（规范写法规则 4）

// ------------------------------------------------------------------ 解析器

// 20261119 ZJH 递归下降解析器，按字节扫描 UTF-8 文本
class Parser {
public:
    explicit Parser(const QByteArray& baText) : m_baText(baText) {}

    // 20261119 ZJH 解析整个文档：一个值，前后只允许空白
    bool parseDocument(JsonNode& nodeOut, JsonParseError& errOut) {
        skipWhitespace();
        // 20261119 ZJH 解析根值
        if (!parseValue(nodeOut, 0)) {
            fillError(errOut);
            return false;
        }
        skipWhitespace();
        // 20261119 ZJH 根值之后还有内容
        if (m_nPos < m_baText.size()) {
            m_strError = QStringLiteral("unexpected content after root value");
            fillError(errOut);
            return false;
        }
        return true;  // 20261119 ZJH 解析成功
    }

private:
    // 20261119 ZJH 计算错误位置的行列号
    void fillError(JsonParseError& errOut) const {
        errOut.strMessage = m_strError;
        errOut.nLine = 1;
        errOut.nColumn = 1;
        // 20261119 ZJH 从头数到出错位置
        for (qsizetype i = 0; i < m_nPos && i < m_baText.size(); ++i) {
            if (m_baText[i] == '\n') {
                ++errOut.nLine;      // 20261119 ZJH 换行：行号加一
                errOut.nColumn = 1;  // 20261119 ZJH 列号归一
            } else {
                ++errOut.nColumn;
            }
        }
    }

    // 20261119 ZJH 跳过空白（空格、制表、回车、换行）
    void skipWhitespace() {
        while (m_nPos < m_baText.size()) {
            const char ch = m_baText[m_nPos];
            if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n') {
                break;  // 20261119 ZJH 遇到非空白停止
            }
            ++m_nPos;
        }
    }

    // 20261119 ZJH 当前字符；越界返回 0
    char peek() const { return m_nPos < m_baText.size() ? m_baText[m_nPos] : '\0'; }

    // 20261119 ZJH 记录错误并返回 false，便于 return fail("...")
    bool fail(const QString& strMessage) {
        m_strError = strMessage;
        return false;
    }

    // 20261119 ZJH 解析任意值
    bool parseValue(JsonNode& nodeOut, int nDepth) {
        // 20261119 ZJH 嵌套过深
        if (nDepth > s_nMaxDepth) {
            return fail(QStringLiteral("nesting too deep"));
        }
        const char ch = peek();
        // 20261119 ZJH 按首字符分派
        switch (ch) {
            case '{':
                return parseObject(nodeOut, nDepth);
            case '[':
                return parseArray(nodeOut, nDepth);
            case '"': {
                QString strValue;
                if (!parseString(strValue)) {
                    return false;
                }
                nodeOut = JsonNode::string(strValue);
                return true;
            }
            case 't':
                return parseLiteral("true", JsonNode::boolean(true), nodeOut);
            case 'f':
                return parseLiteral("false", JsonNode::boolean(false), nodeOut);
            case 'n':
                return parseLiteral("null", JsonNode(), nodeOut);
            default:
                // 20261119 ZJH 负号或数字开头的是数
                if (ch == '-' || (ch >= '0' && ch <= '9')) {
                    return parseNumber(nodeOut);
                }
                return fail(m_nPos >= m_baText.size() ? QStringLiteral("unexpected end of input")
                                                      : QStringLiteral("unexpected character"));
        }
    }

    // 20261119 ZJH 字面量 true / false / null
    bool parseLiteral(const char* pszWord, const JsonNode& nodeValue, JsonNode& nodeOut) {
        const qsizetype nLen = qsizetype(qstrlen(pszWord));
        // 20261119 ZJH 逐字节比对
        if (m_baText.mid(m_nPos, nLen) != QByteArray(pszWord)) {
            return fail(QStringLiteral("invalid literal"));
        }
        m_nPos += nLen;
        nodeOut = nodeValue;
        return true;
    }

    // 20261119 ZJH 数字：-?(0|[1-9]\d*)(\.\d+)?([eE][+-]?\d+)?，保留原始写法
    bool parseNumber(JsonNode& nodeOut) {
        const qsizetype nStart = m_nPos;  // 20261119 ZJH 原始写法起点
        // 20261119 ZJH 可选负号
        if (peek() == '-') {
            ++m_nPos;
        }
        // 20261119 ZJH 整数部分：单个 0 或非 0 开头的数字串
        if (peek() == '0') {
            ++m_nPos;
        } else if (peek() >= '1' && peek() <= '9') {
            while (peek() >= '0' && peek() <= '9') {
                ++m_nPos;
            }
        } else {
            return fail(QStringLiteral("invalid number"));
        }
        // 20261119 ZJH 可选小数部分，小数点后至少一位
        if (peek() == '.') {
            ++m_nPos;
            if (!(peek() >= '0' && peek() <= '9')) {
                return fail(QStringLiteral("invalid number: digit expected after '.'"));
            }
            while (peek() >= '0' && peek() <= '9') {
                ++m_nPos;
            }
        }
        // 20261119 ZJH 可选指数部分
        if (peek() == 'e' || peek() == 'E') {
            ++m_nPos;
            if (peek() == '+' || peek() == '-') {
                ++m_nPos;
            }
            if (!(peek() >= '0' && peek() <= '9')) {
                return fail(QStringLiteral("invalid number: digit expected in exponent"));
            }
            while (peek() >= '0' && peek() <= '9') {
                ++m_nPos;
            }
        }
        const QByteArray baRaw = m_baText.mid(nStart, m_nPos - nStart);  // 20261119 ZJH 原始写法
        bool bOk = false;
        const double dValue = baRaw.toDouble(&bOk);  // 20261119 ZJH C 区域设置解析，不受系统小数点影响
        // 20261119 ZJH 溢出等无法表示的数
        if (!bOk || !std::isfinite(dValue)) {
            return fail(QStringLiteral("number out of range"));
        }
        nodeOut = JsonNode::numberRaw(dValue, QString::fromLatin1(baRaw));
        return true;
    }

    // 20261119 ZJH 读 4 位十六进制
    bool readHex4(uint& nCode) {
        // 20261119 ZJH 剩余长度不足
        if (m_nPos + 4 > m_baText.size()) {
            return fail(QStringLiteral("truncated \\u escape"));
        }
        bool bOk = false;
        nCode = m_baText.mid(m_nPos, 4).toUInt(&bOk, 16);
        // 20261119 ZJH 不是合法十六进制
        if (!bOk) {
            return fail(QStringLiteral("invalid \\u escape"));
        }
        m_nPos += 4;
        return true;
    }

    // 20261119 ZJH 字符串：处理转义，结果按 UTF-8 解码
    bool parseString(QString& strOut) {
        ++m_nPos;           // 20261119 ZJH 跳过开头引号
        QByteArray baUtf8;  // 20261119 ZJH 未转义部分直接按字节累积
        // 20261119 ZJH 逐字节扫描直到结束引号
        while (true) {
            // 20261119 ZJH 没有结束引号
            if (m_nPos >= m_baText.size()) {
                return fail(QStringLiteral("unterminated string"));
            }
            const char ch = m_baText[m_nPos++];
            // 20261119 ZJH 结束引号
            if (ch == '"') {
                break;
            }
            // 20261119 ZJH 未转义的控制字符不合法
            if (static_cast<unsigned char>(ch) < 0x20) {
                return fail(QStringLiteral("control character in string"));
            }
            // 20261119 ZJH 普通字节（含 UTF-8 多字节序列）
            if (ch != '\\') {
                baUtf8.append(ch);
                continue;
            }
            // 20261119 ZJH 转义序列
            const char chEsc = peek();
            ++m_nPos;
            switch (chEsc) {
                case '"':
                    baUtf8.append('"');
                    break;
                case '\\':
                    baUtf8.append('\\');
                    break;
                case '/':
                    baUtf8.append('/');
                    break;
                case 'b':
                    baUtf8.append('\b');
                    break;
                case 'f':
                    baUtf8.append('\f');
                    break;
                case 'n':
                    baUtf8.append('\n');
                    break;
                case 'r':
                    baUtf8.append('\r');
                    break;
                case 't':
                    baUtf8.append('\t');
                    break;
                case 'u': {
                    uint nCode = 0;
                    if (!readHex4(nCode)) {
                        return false;
                    }
                    // 20261119 ZJH 高代理：后面必须紧跟 \u 低代理
                    if (nCode >= 0xD800 && nCode <= 0xDBFF) {
                        if (peek() != '\\' || m_nPos + 1 >= m_baText.size() || m_baText[m_nPos + 1] != 'u') {
                            return fail(QStringLiteral("unpaired surrogate"));
                        }
                        m_nPos += 2;
                        uint nLow = 0;
                        if (!readHex4(nLow)) {
                            return false;
                        }
                        if (nLow < 0xDC00 || nLow > 0xDFFF) {
                            return fail(QStringLiteral("invalid low surrogate"));
                        }
                        nCode = 0x10000 + ((nCode - 0xD800) << 10) + (nLow - 0xDC00);  // 20261119 ZJH 合成码点
                    } else if (nCode >= 0xDC00 && nCode <= 0xDFFF) {
                        return fail(QStringLiteral("unpaired surrogate"));
                    }
                    const char32_t chCode = char32_t(nCode);
                    baUtf8.append(QString::fromUcs4(&chCode, 1).toUtf8());  // 20261119 ZJH 码点转 UTF-8
                    break;
                }
                default:
                    return fail(QStringLiteral("invalid escape"));
            }
        }
        strOut = QString::fromUtf8(baUtf8);  // 20261119 ZJH 整体按 UTF-8 解码
        return true;
    }

    // 20261119 ZJH 数组
    bool parseArray(JsonNode& nodeOut, int nDepth) {
        ++m_nPos;                        // 20261119 ZJH 跳过 [
        std::vector<JsonNode> vecItems;  // 20261119 ZJH 元素
        skipWhitespace();
        // 20261119 ZJH 空数组
        if (peek() == ']') {
            ++m_nPos;
            nodeOut = JsonNode::array();
            return true;
        }
        // 20261119 ZJH 逐个读元素，以逗号分隔
        while (true) {
            skipWhitespace();
            JsonNode nodeItem;
            if (!parseValue(nodeItem, nDepth + 1)) {
                return false;
            }
            vecItems.push_back(std::move(nodeItem));
            skipWhitespace();
            const char ch = peek();
            ++m_nPos;
            if (ch == ']') {
                break;  // 20261119 ZJH 数组结束
            }
            if (ch != ',') {
                --m_nPos;  // 20261119 ZJH 错误位置指向出错字符
                return fail(QStringLiteral("',' or ']' expected"));
            }
            skipWhitespace();
            // 20261119 ZJH 尾逗号不允许
            if (peek() == ']') {
                return fail(QStringLiteral("trailing comma"));
            }
        }
        nodeOut = JsonNode::array(std::move(vecItems));
        return true;
    }

    // 20261119 ZJH 对象：保留键顺序，重复键报错
    bool parseObject(JsonNode& nodeOut, int nDepth) {
        ++m_nPos;                            // 20261119 ZJH 跳过 {
        std::vector<JsonMember> vecMembers;  // 20261119 ZJH 成员，按出现顺序
        QSet<QString> setKeys;               // 20261119 ZJH 已出现的键，查重
        skipWhitespace();
        // 20261119 ZJH 空对象
        if (peek() == '}') {
            ++m_nPos;
            nodeOut = JsonNode::object();
            return true;
        }
        // 20261119 ZJH 逐个读成员
        while (true) {
            skipWhitespace();
            // 20261119 ZJH 键必须是字符串
            if (peek() != '"') {
                return fail(QStringLiteral("string key expected"));
            }
            const qsizetype nKeyPos = m_nPos;  // 20261119 ZJH 键位置，重复键时报这里
            QString strKey;
            if (!parseString(strKey)) {
                return false;
            }
            // 20261119 ZJH 重复键
            if (setKeys.contains(strKey)) {
                m_nPos = nKeyPos;
                return fail(QStringLiteral("duplicate key '%1'").arg(strKey));
            }
            setKeys.insert(strKey);
            skipWhitespace();
            // 20261119 ZJH 键后必须是冒号
            if (peek() != ':') {
                return fail(QStringLiteral("':' expected"));
            }
            ++m_nPos;
            skipWhitespace();
            JsonNode nodeValue;
            if (!parseValue(nodeValue, nDepth + 1)) {
                return false;
            }
            vecMembers.emplace_back(strKey, std::move(nodeValue));
            skipWhitespace();
            const char ch = peek();
            ++m_nPos;
            if (ch == '}') {
                break;  // 20261119 ZJH 对象结束
            }
            if (ch != ',') {
                --m_nPos;
                return fail(QStringLiteral("',' or '}' expected"));
            }
            skipWhitespace();
            // 20261119 ZJH 尾逗号不允许
            if (peek() == '}') {
                return fail(QStringLiteral("trailing comma"));
            }
        }
        nodeOut = JsonNode::object(std::move(vecMembers));
        return true;
    }

    const QByteArray& m_baText;  // 20261119 ZJH 输入文本
    qsizetype m_nPos = 0;        // 20261119 ZJH 当前字节位置
    QString m_strError;          // 20261119 ZJH 最近一次错误描述
};

// ------------------------------------------------------------------ 写出器

// 20261119 ZJH 字符串转义并加引号
QString quoteString(const QString& strValue) {
    QString strOut;  // 20261119 ZJH 输出
    strOut.reserve(strValue.size() + 2);
    strOut += QLatin1Char('"');
    // 20261119 ZJH 逐字符转义
    for (const QChar ch : strValue) {
        switch (ch.unicode()) {
            case '"':
                strOut += QStringLiteral("\\\"");
                break;
            case '\\':
                strOut += QStringLiteral("\\\\");
                break;
            case '\b':
                strOut += QStringLiteral("\\b");
                break;
            case '\f':
                strOut += QStringLiteral("\\f");
                break;
            case '\n':
                strOut += QStringLiteral("\\n");
                break;
            case '\r':
                strOut += QStringLiteral("\\r");
                break;
            case '\t':
                strOut += QStringLiteral("\\t");
                break;
            default:
                // 20261119 ZJH 其余控制字符写 \u00XX；非 ASCII（中文）原样输出
                if (ch.unicode() < 0x20) {
                    strOut += QStringLiteral("\\u%1").arg(int(ch.unicode()), 4, 16, QLatin1Char('0'));
                } else {
                    strOut += ch;
                }
        }
    }
    strOut += QLatin1Char('"');
    return strOut;
}

// 20261119 ZJH 数字文本：有原始写法用原始写法；否则整数写整数，小数写最短可往返形式
QString numberText(const JsonNode& node) {
    // 20261119 ZJH 解析得到的数字保留原样
    if (!node.rawNumber().isEmpty()) {
        return node.rawNumber();
    }
    const double dValue = node.toNumber();
    // 20261119 ZJH 非有限值 JSON 无法表示
    if (!std::isfinite(dValue)) {
        return QStringLiteral("null");
    }
    // 20261119 ZJH 精确整数（在 double 可精确表示的范围内）
    if (std::floor(dValue) == dValue && std::fabs(dValue) < 1e15) {
        return QString::number(qint64(dValue));
    }
    char szBuf[64] = {};                                                      // 20261119 ZJH to_chars 输出缓冲
    const auto result = std::to_chars(szBuf, szBuf + sizeof(szBuf), dValue);  // 20261119 ZJH 最短可往返
    return QString::fromLatin1(szBuf, int(result.ptr - szBuf));
}

// 20261119 ZJH 数组里是否含对象元素（规范写法规则 3）
bool hasObjectItem(const JsonNode& node) {
    for (const JsonNode& item : node.items()) {
        if (item.isObject()) {
            return true;
        }
    }
    return false;
}

// 20261119 ZJH 单行形式
QString inlineForm(const JsonNode& node) {
    // 20261119 ZJH 按种类输出
    switch (node.kind()) {
        case JsonNode::Kind::Null:
            return QStringLiteral("null");
        case JsonNode::Kind::Bool:
            return node.toBool() ? QStringLiteral("true") : QStringLiteral("false");
        case JsonNode::Kind::Number:
            return numberText(node);
        case JsonNode::Kind::String:
            return quoteString(node.toString());
        case JsonNode::Kind::Array: {
            // 20261119 ZJH [a, b]
            QStringList listParts;
            for (const JsonNode& item : node.items()) {
                listParts << inlineForm(item);
            }
            return QLatin1Char('[') + listParts.join(QStringLiteral(", ")) + QLatin1Char(']');
        }
        case JsonNode::Kind::Object: {
            // 20261119 ZJH 空对象 {}；否则 { "k": v, ... }
            if (node.members().empty()) {
                return QStringLiteral("{}");
            }
            QStringList listParts;
            for (const JsonMember& member : node.members()) {
                listParts << quoteString(member.first) + QStringLiteral(": ") + inlineForm(member.second);
            }
            return QStringLiteral("{ ") + listParts.join(QStringLiteral(", ")) + QStringLiteral(" }");
        }
    }
    return {};
}

// 20261119 ZJH 容器能否写成单行（规范写法规则 2~4）
bool canInline(const JsonNode& node) {
    // 20261119 ZJH 标量总是单行
    if (!node.isArray() && !node.isObject()) {
        return true;
    }
    // 20261119 ZJH 空容器单行
    if ((node.isArray() && node.items().empty()) || (node.isObject() && node.members().empty())) {
        return true;
    }
    // 20261119 ZJH 含对象元素的数组强制多行
    if (node.isArray() && hasObjectItem(node)) {
        return false;
    }
    // 20261119 ZJH 子容器都必须能单行
    if (node.isArray()) {
        for (const JsonNode& item : node.items()) {
            if (!canInline(item)) {
                return false;
            }
        }
    } else {
        for (const JsonMember& member : node.members()) {
            if (!canInline(member.second)) {
                return false;
            }
        }
    }
    return inlineForm(node).size() <= s_nMaxInlineChars;  // 20261119 ZJH 长度限制
}

// 20261119 ZJH 递归写出；nIndent 为当前行的缩进空格数
void writeNode(const JsonNode& node, int nIndent, QString& strOut) {
    // 20261119 ZJH 能单行的直接写单行
    if (canInline(node)) {
        strOut += inlineForm(node);
        return;
    }
    const QString strPad(nIndent + 2, QLatin1Char(' '));  // 20261119 ZJH 子元素缩进
    const QString strClose(nIndent, QLatin1Char(' '));    // 20261119 ZJH 收尾括号缩进
    // 20261119 ZJH 多行数组
    if (node.isArray()) {
        strOut += QStringLiteral("[\n");
        const size_t nCount = node.items().size();
        for (size_t i = 0; i < nCount; ++i) {
            strOut += strPad;
            writeNode(node.items()[i], nIndent + 2, strOut);
            strOut += (i + 1 < nCount) ? QStringLiteral(",\n") : QStringLiteral("\n");
        }
        strOut += strClose + QLatin1Char(']');
        return;
    }
    // 20261119 ZJH 多行对象
    strOut += QStringLiteral("{\n");
    const size_t nCount = node.members().size();
    for (size_t i = 0; i < nCount; ++i) {
        const JsonMember& member = node.members()[i];
        strOut += strPad + quoteString(member.first) + QStringLiteral(": ");
        writeNode(member.second, nIndent + 2, strOut);
        strOut += (i + 1 < nCount) ? QStringLiteral(",\n") : QStringLiteral("\n");
    }
    strOut += strClose + QLatin1Char('}');
}

}  // namespace

// ------------------------------------------------------------------ JsonNode

// 20261119 ZJH 以下工厂函数：设种类和值
JsonNode JsonNode::boolean(bool bValue) {
    JsonNode node;
    node.m_eKind = Kind::Bool;
    node.m_bValue = bValue;
    return node;
}
JsonNode JsonNode::number(double dValue) {
    JsonNode node;
    node.m_eKind = Kind::Number;
    node.m_dValue = dValue;
    return node;
}
JsonNode JsonNode::numberRaw(double dValue, const QString& strRaw) {
    JsonNode node = number(dValue);
    node.m_strRawNumber = strRaw;  // 20261119 ZJH 记下原始写法，写出时原样输出
    return node;
}
JsonNode JsonNode::string(const QString& strValue) {
    JsonNode node;
    node.m_eKind = Kind::String;
    node.m_strValue = strValue;
    return node;
}
JsonNode JsonNode::array(std::vector<JsonNode> listItems) {
    JsonNode node;
    node.m_eKind = Kind::Array;
    node.m_listItems = std::move(listItems);
    return node;
}
JsonNode JsonNode::object(std::vector<JsonMember> listMembers) {
    JsonNode node;
    node.m_eKind = Kind::Object;
    node.m_listMembers = std::move(listMembers);
    return node;
}

// 20261119 ZJH 按键线性查找（对象成员通常很少）
const JsonNode* JsonNode::find(const QString& strKey) const {
    for (const JsonMember& member : m_listMembers) {
        if (member.first == strKey) {
            return &member.second;
        }
    }
    return nullptr;
}

// 20261119 ZJH 设置成员，保持已有键的位置
void JsonNode::set(const QString& strKey, const JsonNode& node) {
    m_eKind = Kind::Object;  // 20261119 ZJH 对非对象调用时转成对象
    for (JsonMember& member : m_listMembers) {
        if (member.first == strKey) {
            member.second = node;  // 20261119 ZJH 原位替换
            return;
        }
    }
    m_listMembers.emplace_back(strKey, node);  // 20261119 ZJH 新键追加
}

// 20261119 ZJH 转 Qt JSON
QJsonValue JsonNode::toQJson() const {
    switch (m_eKind) {
        case Kind::Null:
            return QJsonValue(QJsonValue::Null);
        case Kind::Bool:
            return m_bValue;
        case Kind::Number:
            return m_dValue;
        case Kind::String:
            return m_strValue;
        case Kind::Array: {
            QJsonArray jsonArr;
            for (const JsonNode& item : m_listItems) {
                jsonArr.append(item.toQJson());
            }
            return jsonArr;
        }
        case Kind::Object: {
            QJsonObject jsonObj;
            for (const JsonMember& member : m_listMembers) {
                jsonObj.insert(member.first, member.second.toQJson());
            }
            return jsonObj;
        }
    }
    return {};
}

// 20261119 ZJH 从 Qt JSON 构造（对象成员按 QJsonObject 的字母序）
JsonNode JsonNode::fromQJson(const QJsonValue& jsonValue) {
    switch (jsonValue.type()) {
        case QJsonValue::Bool:
            return boolean(jsonValue.toBool());
        case QJsonValue::Double:
            return number(jsonValue.toDouble());
        case QJsonValue::String:
            return string(jsonValue.toString());
        case QJsonValue::Array: {
            std::vector<JsonNode> vecItems;
            for (const QJsonValue& jsonItem : jsonValue.toArray()) {
                vecItems.push_back(fromQJson(jsonItem));
            }
            return array(std::move(vecItems));
        }
        case QJsonValue::Object: {
            std::vector<JsonMember> vecMembers;
            const QJsonObject jsonObj = jsonValue.toObject();
            for (auto it = jsonObj.constBegin(); it != jsonObj.constEnd(); ++it) {
                vecMembers.emplace_back(it.key(), fromQJson(it.value()));
            }
            return object(std::move(vecMembers));
        }
        default:
            return JsonNode();  // 20261119 ZJH Null / Undefined
    }
}

// 20261119 ZJH 语义相等
bool JsonNode::operator==(const JsonNode& other) const {
    if (m_eKind != other.m_eKind) {
        return false;
    }
    switch (m_eKind) {
        case Kind::Null:
            return true;
        case Kind::Bool:
            return m_bValue == other.m_bValue;
        case Kind::Number:
            return m_dValue == other.m_dValue;  // 20261119 ZJH 不比较原始写法
        case Kind::String:
            return m_strValue == other.m_strValue;
        case Kind::Array:
            return m_listItems == other.m_listItems;
        case Kind::Object:
            return m_listMembers == other.m_listMembers;
    }
    return false;
}

// ------------------------------------------------------------------ 入口

bool parseJson(const QByteArray& baText, JsonNode& nodeOut, JsonParseError& errOut) {
    Parser parser(baText);
    return parser.parseDocument(nodeOut, errOut);
}

QByteArray writeJson(const JsonNode& node) {
    QString strOut;               // 20261119 ZJH 输出文本
    writeNode(node, 0, strOut);   // 20261119 ZJH 根节点从 0 缩进开始
    strOut += QLatin1Char('\n');  // 20261119 ZJH 文件末尾换行
    return strOut.toUtf8();
}

}  // namespace gw
