// 20261119 ZJH 基础值类型测试（任务 2.1）：Number、Bool、Text、Enum、File、List、Record 可构造、比较、转 JSON
#include <QtTest>

#include "gw/core/Value.h"

using gw::Value;
using gw::ValueType;

// 20261119 ZJH 值类型测试类
class TstValue : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261119 ZJH 空值：没有类型，只等于空值，JSON 为 null
    void nullValue() {
        const Value v;
        QVERIFY(v.isNull());
        QVERIFY(!v.type().has_value());
        QVERIFY(!v.is(ValueType::Number));
        QCOMPARE(v, Value());
        QVERIFY(v != Value::number(0));
        QVERIFY(v.toJson().isNull());
    }

    // 20261119 ZJH 每种基础类型：构造、取值、类型标签
    void constructAndRead() {
        QCOMPARE(Value::number(0.7).toNumber(), 0.7);
        QCOMPARE(Value::number(0.7).type(), ValueType::Number);
        QCOMPARE(Value::boolean(true).toBool(), true);
        QCOMPARE(Value::text("空穴").toText(), QString("空穴"));
        QCOMPARE(Value::enumeration("blobArea").type(), ValueType::Enum);
        QCOMPARE(Value::file("product.shm").type(), ValueType::File);
        const Value lst = Value::list({Value::number(1), Value::text("a")});
        QCOMPARE(lst.toList().size(), 2);
        const Value rec = Value::record({{"verdict", Value::enumeration("ok")}, {"index", Value::number(3)}});
        QCOMPARE(rec.toRecord().value("index").toNumber(), 3.0);
    }

    // 20261119 ZJH 类型不符时取值返回零值，不崩溃
    void wrongTypeReadsZero() {
        const Value v = Value::text("x");
        QCOMPARE(v.toNumber(), 0.0);
        QCOMPARE(v.toBool(), false);
        QVERIFY(v.toList().isEmpty());
        QVERIFY(v.toRecord().isEmpty());
        QVERIFY(Value::number(1).toText().isEmpty());
    }

    // 20261119 ZJH 比较：类型和内容都要相等；Text 与 Enum 字符串相同也不等；列表、记录按内容比较
    void compare() {
        QCOMPARE(Value::number(4), Value::number(4));
        QVERIFY(Value::number(4) != Value::number(5));
        QVERIFY(Value::text("a") != Value::enumeration("a"));
        QVERIFY(Value::file("a") != Value::text("a"));
        QCOMPARE(Value::list({Value::number(1)}), Value::list({Value::number(1)}));
        QVERIFY(Value::list({Value::number(1)}) != Value::list({Value::number(2)}));
        QCOMPARE(Value::record({{"a", Value::boolean(true)}}), Value::record({{"a", Value::boolean(true)}}));
        QVERIFY(Value::record({{"a", Value::boolean(true)}}) != Value::record({{"b", Value::boolean(true)}}));
    }

    // 20261119 ZJH 复制 Value 不复制列表内容（共享同一块）
    void copyShares() {
        const Value a = Value::list({Value::number(1), Value::number(2)});
        const Value b = a;  // NOLINT 故意复制
        QCOMPARE(&a.toList(), &b.toList());
    }

    // 20261119 ZJH 普通 JSON：按期望类型构造，形状不符返回空
    void plainJson() {
        QCOMPARE(Value::number(4).toJson(), QJsonValue(4));
        QCOMPARE(Value::fromJson(ValueType::Number, QJsonValue(0.7)), Value::number(0.7));
        QCOMPARE(Value::fromJson(ValueType::Enum, QJsonValue("leastSquares")), Value::enumeration("leastSquares"));
        QVERIFY(!Value::fromJson(ValueType::Number, QJsonValue("8")).has_value());
        QVERIFY(!Value::fromJson(ValueType::Bool, QJsonValue(1)).has_value());
        QVERIFY(!Value::fromJson(ValueType::Image, QJsonValue(1)).has_value());
        // 20261119 ZJH 数组按形状推断元素类型
        const auto optList = Value::fromJson(ValueType::List, QJsonArray{0.5, 0.9});
        QVERIFY(optList.has_value());
        QCOMPARE(*optList, Value::list({Value::number(0.5), Value::number(0.9)}));
        const Value rec = Value::record({{"a", Value::number(1)}, {"b", Value::text("x")}});
        QCOMPARE(Value::fromJson(ValueType::Record, rec.toJson()), rec);
    }

    // 20261119 ZJH 带类型标签的 JSON 对所有基础类型无损往返（含嵌套）
    void typedJsonRoundTrip() {
        const QList<Value> listCases = {
            Value(),
            Value::number(-1.25),
            Value::boolean(false),
            Value::text("拾取上料"),
            Value::enumeration("blobArea"),
            Value::file("product.shm"),
            Value::list({Value::enumeration("ok"), Value::file("a.shm"), Value()}),
            Value::record({{"verdict", Value::enumeration("ng")},
                           {"items", Value::list({Value::record({{"x", Value::number(1)}})})}}),
        };
        for (const Value& v : listCases) {
            const std::optional<Value> optBack = Value::fromTypedJson(v.toTypedJson());
            QVERIFY2(optBack.has_value(), qPrintable(v.toDebugString()));
            QCOMPARE(*optBack, v);
        }
        QVERIFY(!Value::fromTypedJson(QJsonObject{{"type", "nope"}}).has_value());
    }

    // 20261119 ZJH 类型名字符串互转
    void typeNames() {
        QCOMPARE(gw::valueTypeToString(ValueType::Pose2D), QString("pose2D"));
        QCOMPARE(gw::valueTypeFromString("pointCloud"), ValueType::PointCloud);
        QVERIFY(!gw::valueTypeFromString("Number").has_value());
    }
};

QTEST_GUILESS_MAIN(TstValue)
#include "tst_value.moc"
