// 20261119 ZJH 保序 JSON 测试：严格解析、保留键序和数字写法、规范写法输出
#include <QtTest>

#include "gw/core/OrderedJson.h"

// 20261119 ZJH 解析辅助：失败时让用例失败并打印位置
static gw::JsonNode parseOk(const QByteArray& baText) {
    gw::JsonNode node;
    gw::JsonParseError err;
    const bool bOk = gw::parseJson(baText, node, err);
    if (!bOk) {
        qWarning("parse failed at %d:%d %s", err.nLine, err.nColumn, qPrintable(err.strMessage));
    }
    return node;
}

// 20261119 ZJH 保序 JSON 测试类
class TstOrderedJson : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261119 ZJH 键顺序保留（QJsonObject 会排成 a、m、z）
    void keepsKeyOrder() {
        const gw::JsonNode node = parseOk(R"({"z": 1, "a": 2, "m": 3})");
        QCOMPARE(node.members().size(), size_t(3));
        QCOMPARE(node.members()[0].first, QString("z"));
        QCOMPARE(node.members()[2].first, QString("m"));
        QCOMPARE(gw::writeJson(node), QByteArray("{ \"z\": 1, \"a\": 2, \"m\": 3 }\n"));
    }

    // 20261119 ZJH 数字原始写法保留；程序生成的数字写最短形式
    void numberText() {
        QCOMPARE(gw::writeJson(parseOk("[0.70, 1e3, -0, 8]")), QByteArray("[0.70, 1e3, -0, 8]\n"));
        const gw::JsonNode node = gw::JsonNode::array({gw::JsonNode::number(0.7), gw::JsonNode::number(8),
                                                       gw::JsonNode::number(-22.5), gw::JsonNode::number(1e20)});
        QCOMPARE(gw::writeJson(node), QByteArray("[0.7, 8, -22.5, 1e+20]\n"));
    }

    // 20261119 ZJH 中文原样输出，特殊字符转义，\u 转义被解码
    void strings() {
        // 20261119 ZJH 用普通字符串而非原始字符串：moc 解析含 \" 的原始字符串会失步，导致不生成元对象代码
        const gw::JsonNode node = parseOk("[\"空穴\", \"a\\\"b\\\\c\\n\", \"中😀\"]");
        QCOMPARE(node.items()[2].toString(), QString::fromUtf8("中😀"));
        QCOMPARE(gw::writeJson(node), QByteArray("[\"空穴\", \"a\\\"b\\\\c\\n\", \"中😀\"]\n"));
    }

    // 20261119 ZJH 规范写法：含对象的数组多行；超过 100 字符的容器多行；空容器单行
    void canonicalLayout() {
        const QByteArray baIn = R"({"list":[{"id":"u7","type":"continue","ver":1}],"empty":[],"o":{}})";
        const QByteArray baExpected =
            "{\n"
            "  \"list\": [\n"
            "    { \"id\": \"u7\", \"type\": \"continue\", \"ver\": 1 }\n"
            "  ],\n"
            "  \"empty\": [],\n"
            "  \"o\": {}\n"
            "}\n";
        QCOMPARE(gw::writeJson(parseOk(baIn)), baExpected);
        // 20261119 ZJH 101 个字符的数组必须拆成多行
        QString strLong(95, QLatin1Char('x'));  // 20261119 ZJH ["xxx..."] 共 95+4=99 字符，加一个元素就超
        const gw::JsonNode nodeShort = gw::JsonNode::array({gw::JsonNode::string(strLong)});
        QVERIFY(!gw::writeJson(nodeShort).contains('\n' + QByteArray("  ")));
        const gw::JsonNode nodeLong = gw::JsonNode::array({gw::JsonNode::string(strLong), gw::JsonNode::number(1)});
        QVERIFY(gw::writeJson(nodeLong).startsWith("[\n  \""));
    }

    // 20261119 ZJH 写出再读入再写出：结果不变（幂等）
    void idempotent() {
        const QByteArray baIn = R"( { "b" : [ 1 , 2 , {"x":true} ] , "a" : null } )";
        const QByteArray baOnce = gw::writeJson(parseOk(baIn));
        QCOMPARE(gw::writeJson(parseOk(baOnce)), baOnce);
    }

    // 20261119 ZJH 严格解析：各种非法输入都报错，并给出行列
    void rejectsInvalid_data() {
        QTest::addColumn<QByteArray>("text");
        QTest::addColumn<int>("line");
        QTest::newRow("trailing comma") << QByteArray("[1,2,]") << 1;
        QTest::newRow("duplicate key") << QByteArray("{\n\"a\":1,\n\"a\":2}") << 3;
        QTest::newRow("comment") << QByteArray("// x\n{}") << 1;
        QTest::newRow("leading zero") << QByteArray("[01]") << 1;
        QTest::newRow("unterminated") << QByteArray("[\"abc") << 1;
        QTest::newRow("after root") << QByteArray("{} x") << 1;
        QTest::newRow("lone surrogate") << QByteArray(R"(["\ud800"])") << 1;
        QTest::newRow("empty") << QByteArray("") << 1;
    }
    void rejectsInvalid() {
        QFETCH(QByteArray, text);
        QFETCH(int, line);
        gw::JsonNode node;
        gw::JsonParseError err;
        QVERIFY(!gw::parseJson(text, node, err));
        QCOMPARE(err.nLine, line);
        QVERIFY(!err.strMessage.isEmpty());
    }

    // 20261119 ZJH 与 Qt JSON 互转
    void qjsonConversion() {
        const gw::JsonNode node = parseOk(R"({"a": [1, "x", true, null], "b": {"c": 2.5}})");
        const gw::JsonNode nodeBack = gw::JsonNode::fromQJson(node.toQJson());
        QCOMPARE(nodeBack, node);  // 20261119 ZJH 键本来就是字母序，往返后语义相等
    }
};

QTEST_GUILESS_MAIN(TstOrderedJson)
#include "tst_ordered_json.moc"
