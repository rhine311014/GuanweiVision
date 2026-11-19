// 20261119 ZJH visibleWhen 表达式实现：递归下降解析 + 语法树求值
#include "gw/core/VisibleWhen.h"

#include <optional>

#include "gw/core/UnitInterface.h"

namespace gw {

// 20261119 ZJH 语法树节点：比较叶子或与 / 或
struct VisibleWhen::Node {
    enum class Kind { Compare, And, Or };
    Kind eKind = Kind::Compare;  // 20261119 ZJH 节点种类
    // 20261119 ZJH Compare 用
    QString strPin;                   // 20261119 ZJH 引脚名
    bool bNotEqual = false;           // 20261119 ZJH true 表示 !=
    std::optional<double> optNumber;  // 20261119 ZJH 数字字面量
    std::optional<bool> optBool;      // 20261119 ZJH true / false 字面量
    QString strText;                  // 20261119 ZJH 文字字面量（数字、布尔字面量也保留原文，可与文字类引脚比较）
    // 20261119 ZJH And / Or 用
    std::shared_ptr<const Node> pLeft, pRight;
};

namespace {

using Node = VisibleWhen::Node;

// 20261119 ZJH 递归下降解析器
class Parser {
public:
    explicit Parser(const QString& strExpr) : m_strExpr(strExpr) {}

    // 20261119 ZJH 解析整串；成功返回根节点
    std::shared_ptr<const Node> parseAll(Status& stOut) {
        std::shared_ptr<const Node> pRoot = parseOr();
        skipSpaces();
        // 20261119 ZJH 解析成功但后面还有多余内容
        if (pRoot && m_nPos < m_strExpr.size()) {
            fail(QStringLiteral("unexpected text"));
            pRoot.reset();
        }
        stOut =
            pRoot ? Status::ok()
                  : Status::error(QStringLiteral("visibleWhen.syntax"), {{QStringLiteral("position"), int(m_nErrorPos)},
                                                                         {QStringLiteral("message"), m_strError},
                                                                         {QStringLiteral("expr"), m_strExpr}});
        return pRoot;
    }

private:
    void skipSpaces() {
        while (m_nPos < m_strExpr.size() && m_strExpr[m_nPos].isSpace()) {
            ++m_nPos;
        }
    }
    // 20261119 ZJH 当前位置是否是指定记号；是则吃掉
    bool accept(const QString& strToken) {
        skipSpaces();
        if (m_strExpr.mid(m_nPos, strToken.size()) == strToken) {
            m_nPos += strToken.size();
            return true;
        }
        return false;
    }
    // 20261119 ZJH 记录第一处错误（只记最早的）
    void fail(const QString& strMessage) {
        if (m_strError.isEmpty()) {
            m_strError = strMessage;
            m_nErrorPos = m_nPos;
        }
    }
    // 20261119 ZJH 标识符：字母、数字、下划线，不以数字开头
    QString readIdent() {
        skipSpaces();
        const qsizetype nStart = m_nPos;
        while (m_nPos < m_strExpr.size() && (m_strExpr[m_nPos].isLetterOrNumber() || m_strExpr[m_nPos] == u'_')) {
            ++m_nPos;
        }
        const QString strIdent = m_strExpr.mid(nStart, m_nPos - nStart);
        // 20261119 ZJH 不是合法标识符：退回起点，错误位置指向它
        if (strIdent.isEmpty() || strIdent[0].isDigit()) {
            m_nPos = nStart;
            return QString();
        }
        return strIdent;
    }

    // 20261119 ZJH expr := and ( "||" and )*
    std::shared_ptr<const Node> parseOr() {
        std::shared_ptr<const Node> pLeft = parseAnd();
        while (pLeft && accept(QStringLiteral("||"))) {
            std::shared_ptr<const Node> pRight = parseAnd();
            if (!pRight) {
                return nullptr;
            }
            auto pNode = std::make_shared<Node>();
            pNode->eKind = Node::Kind::Or;
            pNode->pLeft = pLeft;
            pNode->pRight = pRight;
            pLeft = pNode;
        }
        return pLeft;
    }

    // 20261119 ZJH and := primary ( "&&" primary )*
    std::shared_ptr<const Node> parseAnd() {
        std::shared_ptr<const Node> pLeft = parsePrimary();
        while (pLeft && accept(QStringLiteral("&&"))) {
            std::shared_ptr<const Node> pRight = parsePrimary();
            if (!pRight) {
                return nullptr;
            }
            auto pNode = std::make_shared<Node>();
            pNode->eKind = Node::Kind::And;
            pNode->pLeft = pLeft;
            pNode->pRight = pRight;
            pLeft = pNode;
        }
        return pLeft;
    }

    // 20261119 ZJH primary := "(" expr ")" | pin ("==" | "!=") literal
    std::shared_ptr<const Node> parsePrimary() {
        // 20261119 ZJH 括号
        if (accept(QStringLiteral("("))) {
            std::shared_ptr<const Node> pInner = parseOr();
            if (!pInner) {
                return nullptr;
            }
            if (!accept(QStringLiteral(")"))) {
                fail(QStringLiteral("')' expected"));
                return nullptr;
            }
            return pInner;
        }
        auto pNode = std::make_shared<Node>();  // 20261119 ZJH 比较节点
        pNode->strPin = readIdent();
        // 20261119 ZJH 左边必须是引脚名
        if (pNode->strPin.isEmpty()) {
            fail(QStringLiteral("pin name expected"));
            return nullptr;
        }
        // 20261119 ZJH 比较符
        if (accept(QStringLiteral("=="))) {
            pNode->bNotEqual = false;
        } else if (accept(QStringLiteral("!="))) {
            pNode->bNotEqual = true;
        } else {
            fail(QStringLiteral("'==' or '!=' expected"));
            return nullptr;
        }
        return parseLiteral(pNode) ? pNode : nullptr;
    }

    // 20261119 ZJH literal：数字、true/false、带引号文字、裸单词
    bool parseLiteral(const std::shared_ptr<Node>& pNode) {
        skipSpaces();
        // 20261119 ZJH 没有右边
        if (m_nPos >= m_strExpr.size()) {
            fail(QStringLiteral("literal expected"));
            return false;
        }
        const QChar chFirst = m_strExpr[m_nPos];
        // 20261119 ZJH 带引号的文字（单引号或双引号，不支持转义）
        if (chFirst == u'"' || chFirst == u'\'') {
            const qsizetype nEnd = m_strExpr.indexOf(chFirst, m_nPos + 1);
            if (nEnd < 0) {
                fail(QStringLiteral("unterminated string"));
                return false;
            }
            pNode->strText = m_strExpr.mid(m_nPos + 1, nEnd - m_nPos - 1);
            m_nPos = nEnd + 1;
            return true;
        }
        // 20261119 ZJH 数字：可带负号和小数点
        if (chFirst.isDigit() || chFirst == u'-') {
            const qsizetype nStart = m_nPos;
            ++m_nPos;
            while (m_nPos < m_strExpr.size() && (m_strExpr[m_nPos].isDigit() || m_strExpr[m_nPos] == u'.')) {
                ++m_nPos;
            }
            bool bOk = false;
            pNode->strText = m_strExpr.mid(nStart, m_nPos - nStart);
            const double dValue = pNode->strText.toDouble(&bOk);
            if (!bOk) {
                m_nPos = nStart;
                fail(QStringLiteral("invalid number"));
                return false;
            }
            pNode->optNumber = dValue;
            return true;
        }
        // 20261119 ZJH 裸单词：true / false 是布尔，其余按文字
        const QString strWord = readIdent();
        if (strWord.isEmpty()) {
            fail(QStringLiteral("literal expected"));
            return false;
        }
        pNode->strText = strWord;
        if (strWord == QLatin1String("true") || strWord == QLatin1String("false")) {
            pNode->optBool = strWord == QLatin1String("true");
        }
        return true;
    }

    const QString& m_strExpr;   // 20261119 ZJH 表达式原文
    qsizetype m_nPos = 0;       // 20261119 ZJH 当前位置
    QString m_strError;         // 20261119 ZJH 第一处错误
    qsizetype m_nErrorPos = 0;  // 20261119 ZJH 错误位置
};

// 20261119 ZJH 比较叶子求值
bool evaluateCompare(const Node& node, const PinValues& values) {
    const Value val = values.value(node.strPin);  // 20261119 ZJH 引脚当前值
    bool bEqual = false;                          // 20261119 ZJH 是否相等；没值或类型不配时为假
    if (val.is(ValueType::Number) && node.optNumber) {
        bEqual = val.toNumber() == *node.optNumber;
    } else if (val.is(ValueType::Bool) && node.optBool) {
        bEqual = val.toBool() == *node.optBool;
    } else if (val.is(ValueType::Text) || val.is(ValueType::Enum) || val.is(ValueType::File)) {
        bEqual = val.toText() == node.strText;
    }
    return node.bNotEqual ? !bEqual : bEqual;
}

// 20261119 ZJH 递归求值
bool evaluateNode(const Node& node, const PinValues& values) {
    switch (node.eKind) {
        case Node::Kind::Compare:
            return evaluateCompare(node, values);
        case Node::Kind::And:
            return evaluateNode(*node.pLeft, values) && evaluateNode(*node.pRight, values);
        case Node::Kind::Or:
            return evaluateNode(*node.pLeft, values) || evaluateNode(*node.pRight, values);
    }
    return true;
}

// 20261119 ZJH 收集引脚名
void collectPins(const Node& node, QStringList& listOut) {
    if (node.eKind == Node::Kind::Compare) {
        if (!listOut.contains(node.strPin)) {
            listOut << node.strPin;
        }
        return;
    }
    collectPins(*node.pLeft, listOut);
    collectPins(*node.pRight, listOut);
}

}  // namespace

Status VisibleWhen::parse(const QString& strExpr, VisibleWhen& out) {
    out = VisibleWhen();  // 20261119 ZJH 先清空
    // 20261119 ZJH 空表达式：总是显示
    if (strExpr.trimmed().isEmpty()) {
        return Status::ok();
    }
    Parser parser(strExpr);
    Status st;
    out.m_pRoot = parser.parseAll(st);
    return st;
}

bool VisibleWhen::evaluate(const PinValues& values) const {
    return !m_pRoot || evaluateNode(*m_pRoot, values);
}

QStringList VisibleWhen::referencedPins() const {
    QStringList listPins;
    if (m_pRoot) {
        collectPins(*m_pRoot, listPins);
    }
    return listPins;
}

}  // namespace gw
