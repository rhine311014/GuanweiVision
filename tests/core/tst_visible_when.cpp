// 20261119 ZJH visibleWhen 解析器测试（任务 2.4，第 2.1 版）：语法只支持 ==、!=、&&、|| 和括号；注册时校验
#include <QtTest>

#include "StubUnits.h"
#include "gw/core/VisibleWhen.h"

// 20261119 ZJH 解析辅助：失败让用例失败
static gw::VisibleWhen parseOk(const QString& strExpr) {
    gw::VisibleWhen expr;
    const gw::Status st = gw::VisibleWhen::parse(strExpr, expr);
    if (!st.isOk()) {
        qWarning("%s", qPrintable(st.toDebugString()));
    }
    return expr;
}

// 20261119 ZJH visibleWhen 测试类
class TstVisibleWhen : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261119 ZJH 求值：枚举、数字、布尔、与或、括号优先级
    void evaluate() {
        const gw::PinValues values{{"method", gw::Value::enumeration("blobArea")},
                                   {"threshold", gw::Value::number(128)},
                                   {"invert", gw::Value::boolean(false)},
                                   {"mode", gw::Value::text("fast mode")}};
        QVERIFY(parseOk("method == blobArea").evaluate(values));
        QVERIFY(!parseOk("method != blobArea").evaluate(values));
        QVERIFY(parseOk("threshold == 128 && invert == false").evaluate(values));
        QVERIFY(parseOk("mode == \"fast mode\"").evaluate(values));
        QVERIFY(parseOk("mode == 'fast mode'").evaluate(values));
        // 20261119 ZJH && 优先于 ||：a || (b && c)
        QVERIFY(parseOk("method == grayMean || threshold == 128 && invert == false").evaluate(values));
        QVERIFY(!parseOk("(method == grayMean || threshold == 128) && invert == true").evaluate(values));
        // 20261119 ZJH 引脚没有值：== 为假，!= 为真；空表达式总是显示
        QVERIFY(!parseOk("missing == 1").evaluate(values));
        QVERIFY(parseOk("missing != 1").evaluate(values));
        QVERIFY(parseOk("").evaluate(values));
        QCOMPARE(parseOk("a == 1 || (b != x && a == 2)").referencedPins(), QStringList({"a", "b"}));
    }

    // 20261119 ZJH 不支持的语法都报错，并给出位置
    void syntaxErrors_data() {
        QTest::addColumn<QString>("expr");
        QTest::addColumn<int>("position");
        QTest::newRow("greater") << "threshold > 5" << 10;
        QTest::newRow("not") << "!invert" << 0;
        QTest::newRow("no literal") << "method ==" << 9;
        QTest::newRow("unclosed paren") << "(a == 1" << 7;
        QTest::newRow("literal left") << "1 == a" << 0;
        QTest::newRow("trailing") << "a == 1 b" << 7;
        QTest::newRow("single amp") << "a == 1 & b == 2" << 7;
        QTest::newRow("unterminated") << "a == \"x" << 5;
    }
    void syntaxErrors() {
        QFETCH(QString, expr);
        QFETCH(int, position);
        gw::VisibleWhen parsed;
        const gw::Status st = gw::VisibleWhen::parse(expr, parsed);
        QCOMPARE(st.reasonKey(), QString("visibleWhen.syntax"));
        QCOMPARE(st.args().value("position").toInt(), position);
    }

    // 20261119 ZJH 注册时校验：语法错误或引用不存在的引脚都拒绝注册
    void registryValidates() {
        gw::UnitRegistry registry;
        gw::PinDesc pinMethod = stub::param("method", gw::ValueType::Enum, "blobArea", {"blobArea", "grayMean"});
        gw::PinDesc pinArea = stub::param("minArea", gw::ValueType::Number, 100);
        pinArea.visibleWhen = "method == blobArea";
        QVERIFY(
            registry
                .registerFactory(std::make_shared<stub::StubFactory>("ok", 1, QList<gw::PinDesc>{pinMethod, pinArea}))
                .isOk());
        pinArea.visibleWhen = "method > 1";
        QCOMPARE(
            registry
                .registerFactory(std::make_shared<stub::StubFactory>("bad1", 1, QList<gw::PinDesc>{pinMethod, pinArea}))
                .reasonKey(),
            QString("registry.badVisibleWhen"));
        pinArea.visibleWhen = "mthod == blobArea";
        const gw::Status st = registry.registerFactory(
            std::make_shared<stub::StubFactory>("bad2", 1, QList<gw::PinDesc>{pinMethod, pinArea}));
        QCOMPARE(st.reasonKey(), QString("registry.badVisibleWhen"));
        QVERIFY(st.args().value("message").toString().contains("mthod"));
        QVERIFY(!registry.contains("bad1") && !registry.contains("bad2"));
    }
};

QTEST_GUILESS_MAIN(TstVisibleWhen)
#include "tst_visible_when.moc"
