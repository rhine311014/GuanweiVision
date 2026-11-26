// 20261126 ZJH 变量计算实现
#include "CalcTool.h"

#include <algorithm>
#include <cmath>

namespace gw {

namespace {

// 20261126 ZJH 算式解析（递归下降）：式 = 项 { (+|−) 项 }；项 = 因子 { (*|/) 因子 }；
// 因子 = (+|−) 因子 | 数 | 变量 | 函数 ( 式 [, 式] ) | ( 式 )
class FormulaParser {
public:
    FormulaParser(const QString& strText, const double arrValues[4], const bool arrHas[4])
        : m_strText(strText), m_pValues(arrValues), m_pHas(arrHas) {}

    // 20261126 ZJH 整条算式；看不懂返回 false，strErr 说哪里
    bool parse(double& dOut, QString& strErr) {
        if (m_strText.trimmed().isEmpty()) {
            strErr = QStringLiteral("算式还没填");
            return false;
        }
        // 20261126 ZJH 评审改：太长的不算（界面、上位机接口、品种文件都能写进来；正常的算式几十个字）
        if (m_strText.size() > s_nMaxLength) {
            strErr = QStringLiteral("算式太长（%1 个字，最多 %2 个）").arg(m_strText.size()).arg(s_nMaxLength);
            return false;
        }
        if (!expr(dOut)) {
            strErr = m_strErr;
            return false;
        }
        skipSpaces();
        // 20261126 ZJH 后面还剩东西：多了个括号、漏了运算符
        if (m_nPos < m_strText.size()) {
            strErr = QStringLiteral("算式第 %1 个字“%2”这里看不懂（漏了运算符或多了括号）")
                         .arg(m_nPos + 1)
                         .arg(m_strText.at(m_nPos));
            return false;
        }
        // 20261126 ZJH 除以 0、负数开方算出来的不是数
        if (!std::isfinite(dOut)) {
            strErr = QStringLiteral("算式算出来不是一个数（除数是 0，或者给负数开方）");
            return false;
        }
        return true;
    }

private:
    void skipSpaces() {
        while (m_nPos < m_strText.size() && m_strText.at(m_nPos).isSpace()) {
            ++m_nPos;
        }
    }
    // 20261126 ZJH 下一个不是空白的字是不是 ch；是就吃掉
    bool eat(QChar ch) {
        skipSpaces();
        if (m_nPos < m_strText.size() && m_strText.at(m_nPos) == ch) {
            ++m_nPos;
            return true;
        }
        return false;
    }
    bool fail(const QString& strWhy) {
        // 20261126 ZJH 只留第一个原因（最里面那个最具体）
        if (m_strErr.isEmpty()) {
            m_strErr = strWhy;
        }
        return false;
    }
    bool expr(double& dOut) {
        if (!term(dOut)) {
            return false;
        }
        for (;;) {
            // 20261126 ZJH 减号认半角 - 和全角 −
            const bool bAdd = eat(QLatin1Char('+'));
            const bool bSub = !bAdd && (eat(QLatin1Char('-')) || eat(QChar(0x2212)));
            if (!bAdd && !bSub) {
                return true;
            }
            double dRight = 0;
            if (!term(dRight)) {
                return false;
            }
            dOut = bAdd ? dOut + dRight : dOut - dRight;
        }
    }
    bool term(double& dOut) {
        if (!factor(dOut)) {
            return false;
        }
        for (;;) {
            // 20261126 ZJH 乘号认 * 和 ×，除号认 / 和 ÷
            const bool bMul = eat(QLatin1Char('*')) || eat(QChar(0x00D7));
            const bool bDiv = !bMul && (eat(QLatin1Char('/')) || eat(QChar(0x00F7)));
            if (!bMul && !bDiv) {
                return true;
            }
            double dRight = 0;
            if (!factor(dRight)) {
                return false;
            }
            // 20261126 ZJH 评审改：除以 0 当场报（等到最后才查的话，外面套一个 min / max 就把无穷大盖住了）
            if (bDiv && std::abs(dRight) < 1e-300) {
                return fail(QStringLiteral("算式里除数是 0，算出来不是一个数"));
            }
            dOut = bMul ? dOut * dRight : dOut / dRight;
        }
    }
    bool factor(double& dOut) {
        // 20261126 ZJH 评审改：括号、正负号一层套一层时是递归，套太深会把栈用完（整个程序崩），到 s_nMaxDepth 层就报
        const DepthGuard guard(m_nDepth);
        if (m_nDepth > s_nMaxDepth) {
            return fail(QStringLiteral("算式的括号、正负号套得太深（最多 %1 层）").arg(s_nMaxDepth));
        }
        if (eat(QLatin1Char('+'))) {
            return factor(dOut);
        }
        if (eat(QLatin1Char('-')) || eat(QChar(0x2212))) {
            if (!factor(dOut)) {
                return false;
            }
            dOut = -dOut;
            return true;
        }
        skipSpaces();
        if (m_nPos >= m_strText.size()) {
            return fail(QStringLiteral("算式没写完（最后缺一个数或变量）"));
        }
        const QChar ch = m_strText.at(m_nPos);
        // 20261126 ZJH 括号
        if (ch == QLatin1Char('(')) {
            ++m_nPos;
            if (!expr(dOut)) {
                return false;
            }
            return eat(QLatin1Char(')')) ? true : fail(QStringLiteral("算式里少一个右括号"));
        }
        // 20261126 ZJH 数
        if (ch.isDigit() || ch == QLatin1Char('.')) {
            const qsizetype nFrom = m_nPos;
            while (m_nPos < m_strText.size() &&
                   (m_strText.at(m_nPos).isDigit() || m_strText.at(m_nPos) == QLatin1Char('.'))) {
                ++m_nPos;
            }
            bool bOk = false;
            dOut = m_strText.mid(nFrom, m_nPos - nFrom).toDouble(&bOk);
            return bOk ? true
                       : fail(QStringLiteral("算式里的“%1”不是一个数").arg(m_strText.mid(nFrom, m_nPos - nFrom)));
        }
        // 20261126 ZJH 名字：变量 A ~ D 或函数
        if (ch.isLetter()) {
            const qsizetype nFrom = m_nPos;
            while (m_nPos < m_strText.size() && m_strText.at(m_nPos).isLetter()) {
                ++m_nPos;
            }
            const QString strName = m_strText.mid(nFrom, m_nPos - nFrom).toLower();
            if (strName.size() == 1 && strName.at(0) >= QLatin1Char('a') && strName.at(0) <= QLatin1Char('d')) {
                const int nIndex = strName.at(0).unicode() - 'a';
                if (!m_pHas[nIndex]) {
                    return fail(QStringLiteral("算式里用了 %1，但「%1」还没选").arg(strName.toUpper()));
                }
                dOut = m_pValues[nIndex];
                return true;
            }
            const bool bTwo = strName == QStringLiteral("min") || strName == QStringLiteral("max");
            if (!bTwo && strName != QStringLiteral("abs") && strName != QStringLiteral("sqrt")) {
                return fail(QStringLiteral("算式里的“%1”不认识（能用的：A B C D、abs、sqrt、min、max）").arg(strName));
            }
            if (!eat(QLatin1Char('('))) {
                return fail(QStringLiteral("%1 后面要跟括号").arg(strName));
            }
            double dFirst = 0, dSecond = 0;
            if (!expr(dFirst)) {
                return false;
            }
            // 20261126 ZJH min、max 要两个数，中间逗号（半角、全角都认）
            if (bTwo) {
                if (!eat(QLatin1Char(',')) && !eat(QChar(0xFF0C))) {
                    return fail(QStringLiteral("%1 要两个数，中间用逗号隔开").arg(strName));
                }
                if (!expr(dSecond)) {
                    return false;
                }
            }
            if (!eat(QLatin1Char(')'))) {
                return fail(QStringLiteral("%1 的括号没关上").arg(strName));
            }
            // 20261126 ZJH 评审改：负数开方当场报
            if (strName == QStringLiteral("sqrt") && dFirst < 0) {
                return fail(QStringLiteral("算式里给负数开方，算出来不是一个数"));
            }
            dOut = strName == QStringLiteral("abs")    ? std::abs(dFirst)
                   : strName == QStringLiteral("sqrt") ? std::sqrt(dFirst)
                   : strName == QStringLiteral("min")  ? std::min(dFirst, dSecond)
                                                       : std::max(dFirst, dSecond);
            return true;
        }
        return fail(QStringLiteral("算式第 %1 个字“%2”看不懂").arg(m_nPos + 1).arg(ch));
    }

    const QString m_strText;                        // 20261126 ZJH 算式原文
    const double* m_pValues;                        // 20261126 ZJH A ~ D 的值
    const bool* m_pHas;                             // 20261126 ZJH A ~ D 有没有
    static constexpr int s_nMaxDepth = 64;          // 20261126 ZJH 括号、正负号最多套几层
    static constexpr qsizetype s_nMaxLength = 500;  // 20261126 ZJH 算式最多几个字
    // 20261126 ZJH 进一层加一、出来减一
    struct DepthGuard {
        explicit DepthGuard(int& nDepth) : m_nRef(nDepth) { ++m_nRef; }
        ~DepthGuard() { --m_nRef; }
        int& m_nRef;
    };
    int m_nDepth = 0;      // 20261126 ZJH 现在套到第几层
    qsizetype m_nPos = 0;  // 20261126 ZJH 读到第几个字
    QString m_strErr;      // 20261126 ZJH 第一个看不懂的原因
};

// 20261126 ZJH 选前面某个工具的某一项的参数声明
// 参数: strKey - 键; strLabel - 名字; strTip - 悬停说明; strShowWhen - 哪几种算法时显示（空 = 一直显示）
ParamDecl itemRef(const QString& strKey, const QString& strLabel, const QString& strTip, const QString& strShowWhen) {
    ParamDecl decl;
    decl.strKey = strKey;
    decl.strLabel = strLabel;
    decl.strTip = strTip;
    decl.eKind = ParamKind::ItemRef;
    decl.def = JsonNode::string(QString());  // 20261126 ZJH 缺省没选
    decl.strShowWhen = strShowWhen;
    return decl;
}

const QStringList s_listOps{QStringLiteral("sub"), QStringLiteral("add"), QStringLiteral("absdiff"),
                            QStringLiteral("mul"), QStringLiteral("div"), QStringLiteral("avg"),
                            QStringLiteral("max"), QStringLiteral("min"), QStringLiteral("formula")};

}  // namespace

bool evalFormula(const QString& strFormula, const double arrValues[4], const bool arrHas[4], double& dOut,
                 QString& strErr) {
    return FormulaParser(strFormula, arrValues, arrHas).parse(dOut, strErr);
}

// 20261126 ZJH 参数声明
QList<ParamDecl> CalcTool::params() const {
    ParamDecl op;
    op.strKey = QStringLiteral("op");
    op.strLabel = QStringLiteral("算什么");
    op.strTip = QStringLiteral(
        "A − B、A + B、A 和 B 差多少（不分正负）、A × B、A ÷ B；平均、最大、最小在选了的几个数里算；"
        "自己写算式：用 A B C D 写一条式子");
    op.eKind = ParamKind::Choice;
    op.def = JsonNode::string(QStringLiteral("sub"));
    op.listOptions = s_listOps;
    op.listOptionLabels = {QStringLiteral("A − B"), QStringLiteral("A + B"), QStringLiteral("A 和 B 差多少"),
                           QStringLiteral("A × B"), QStringLiteral("A ÷ B"), QStringLiteral("平均"),
                           QStringLiteral("最大"),  QStringLiteral("最小"),  QStringLiteral("自己写算式")};
    const QString strPick = QStringLiteral(
        "选前面一个工具量到的一个数（列表里是排在变量计算前面的工具的输出项）；有标定时拿换成毫米后的数算");
    const QString strMore = QStringLiteral("op=avg|max|min|formula");  // 20261126 ZJH C、D 只在这几种算法时用得上
    ParamDecl formula;
    formula.strKey = QStringLiteral("formula");
    formula.strLabel = QStringLiteral("算式");
    formula.strTip = QStringLiteral(
        "用 A B C D 代表上面选的数，能用 + − * / 和括号，还有 abs( ) 取绝对值、sqrt( ) 开方、"
        "min( , ) 取小的、max( , ) 取大的。例：(A + B) / 2 − C");
    formula.eKind = ParamKind::Text;
    formula.def = JsonNode::string(QString());
    formula.strShowWhen = QStringLiteral("op=formula");
    return {op,
            itemRef(QStringLiteral("a"), QStringLiteral("A"), strPick, QString()),
            itemRef(QStringLiteral("b"), QStringLiteral("B"), strPick, QString()),
            itemRef(QStringLiteral("c"), QStringLiteral("C"), strPick + QStringLiteral("；用不上就不选"), strMore),
            itemRef(QStringLiteral("d"), QStringLiteral("D"), strPick + QStringLiteral("；用不上就不选"), strMore),
            formula};
}

// 20261126 ZJH 输出项
QList<ItemDecl> CalcTool::items() const {
    return {{QStringLiteral("value"), QStringLiteral("结果"), QString()}};
}

// 20261126 ZJH 运行
ToolResult CalcTool::run(const ToolContext& ctx, const ParamSet& params) {
    const QString strOp = params.text(QStringLiteral("op"), QStringLiteral("sub"));
    // 20261126 ZJH 不认识的算法：明确说
    if (!s_listOps.contains(strOp)) {
        return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("「算什么」的值“%1”不认识").arg(strOp));
    }
    const QStringList listKeys{QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c"), QStringLiteral("d")};
    const QStringList listNames{QStringLiteral("A"), QStringLiteral("B"), QStringLiteral("C"), QStringLiteral("D")};
    double arrValues[4] = {0, 0, 0, 0};             // 20261126 ZJH A ~ D 的值（换成毫米后的）
    bool arrHas[4] = {false, false, false, false};  // 20261126 ZJH 选了没有
    QString arrUnits[4];                            // 20261126 ZJH 各自的单位
    // 20261126 ZJH 两个数的算法只看 A、B；平均、最大、最小、算式看全部四个
    const bool bMany = strOp == QStringLiteral("avg") || strOp == QStringLiteral("max") ||
                       strOp == QStringLiteral("min") || strOp == QStringLiteral("formula");
    for (int i = 0; i < (bMany ? 4 : 2); ++i) {
        const ItemRef ref = ItemRef::fromParam(params.text(listKeys[i]));
        // 20261126 ZJH 没选：后面按算法看缺不缺
        if (!ref.isValid()) {
            continue;
        }
        const ToolRun* pRun = nullptr;
        for (const ToolRun& run : ctx.listEarlier) {
            pRun = run.nToolId == ref.nToolId ? &run : pRun;
        }
        // 20261126 ZJH 不在前面（删了、挪到后面了）
        if (!pRun) {
            return ToolResult::failure(
                tool_status::s_nCalcFailed,
                QStringLiteral("「%1」选的工具不在变量计算前面（被删了或挪到了后面），重新选一个").arg(listNames[i]));
        }
        // 20261126 ZJH 它这一件上没量到
        if (!pRun->result.ok()) {
            return ToolResult::failure(tool_status::s_nNotFound,
                                       QStringLiteral("「%1」没量到，没法算").arg(pRun->strName));
        }
        // 20261126 ZJH 换成毫米（有标定时）：和判定、界面上看到的数是同一个
        QList<ItemValue> listItems = pRun->result.listItems;
        itemsToMm(listItems, ctx.calib);
        const ItemValue* pItem = nullptr;
        for (const ItemValue& item : listItems) {
            pItem = item.strKey == ref.strKey ? &item : pItem;
        }
        // 20261126 ZJH 这一项没有，或这一件上没算出来（比如找线不在两条边模式时的“两边距离”）
        if (!pItem || !pItem->bValid) {
            return ToolResult::failure(
                tool_status::s_nCalcFailed,
                QStringLiteral("「%1」这一件上没给出「%2」选的那一项").arg(pRun->strName, listNames[i]));
        }
        arrValues[i] = pItem->dValue;
        arrHas[i] = true;
        arrUnits[i] = pItem->strUnit;
    }
    // 20261126 ZJH 几个数单位都一样就沿用，不一样（毫米和度混着算）就不带单位
    const auto commonUnit = [&]() {
        QString strUnit;
        bool bFirst = true;
        for (int i = 0; i < 4; ++i) {
            if (!arrHas[i]) {
                continue;
            }
            if (bFirst) {
                strUnit = arrUnits[i];
                bFirst = false;
            } else if (strUnit != arrUnits[i]) {
                return QString();
            }
        }
        return strUnit;
    };
    double dValue = 0;
    QString strUnit;
    if (strOp == QStringLiteral("formula")) {
        QString strErr;
        if (!evalFormula(params.text(QStringLiteral("formula")), arrValues, arrHas, dValue, strErr)) {
            return ToolResult::failure(tool_status::s_nCalcFailed, strErr);
        }
    } else if (bMany) {
        // 20261126 ZJH 平均、最大、最小：选了几个算几个，至少一个
        QList<double> listPicked;
        for (int i = 0; i < 4; ++i) {
            if (arrHas[i]) {
                listPicked.append(arrValues[i]);
            }
        }
        if (listPicked.isEmpty()) {
            return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("A ~ D 一个都还没选"));
        }
        if (strOp == QStringLiteral("avg")) {
            for (const double dOne : listPicked) {
                dValue += dOne;
            }
            dValue /= static_cast<double>(listPicked.size());
        } else {
            dValue = strOp == QStringLiteral("max") ? *std::max_element(listPicked.cbegin(), listPicked.cend())
                                                    : *std::min_element(listPicked.cbegin(), listPicked.cend());
        }
        strUnit = commonUnit();
    } else {
        // 20261126 ZJH 两个数的算法：A、B 都要选
        for (int i = 0; i < 2; ++i) {
            if (!arrHas[i]) {
                return ToolResult::failure(tool_status::s_nCalcFailed,
                                           QStringLiteral("「%1」还没选").arg(listNames[i]));
            }
        }
        const double dA = arrValues[0], dB = arrValues[1];
        if (strOp == QStringLiteral("div")) {
            // 20261126 ZJH 除数是 0：明确报，不出无穷大
            if (std::abs(dB) < 1e-12) {
                return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("B 是 0，没法除"));
            }
            dValue = dA / dB;  // 20261126 ZJH 比值没有单位
        } else if (strOp == QStringLiteral("mul")) {
            dValue = dA * dB;
            // 20261126 ZJH 两个长度相乘是面积；别的组合不带单位
            if (arrUnits[0] == arrUnits[1] && arrUnits[0] == QStringLiteral("mm")) {
                strUnit = QStringLiteral("mm²");
            } else if (arrUnits[0] == arrUnits[1] && arrUnits[0] == QStringLiteral("px")) {
                strUnit = QStringLiteral("px2");
            }
        } else {
            dValue = strOp == QStringLiteral("add") ? dA + dB : dA - dB;
            if (strOp == QStringLiteral("absdiff")) {
                dValue = std::abs(dValue);
            }
            strUnit = commonUnit();
        }
    }
    // 20261126 ZJH 没标定时坐标的单位是 px.x / px.y（有标定的上面已经换成毫米了）；算过以后就是普通的像素数，写成 px
    if (strUnit == QStringLiteral("px.x") || strUnit == QStringLiteral("px.y")) {
        strUnit = QStringLiteral("px");
    }
    ToolResult result;
    result.listItems.append({QStringLiteral("value"), dValue, true, QStringLiteral("结果"), strUnit});
    return result;  // 20261126 ZJH 成功
}

}  // namespace gw
