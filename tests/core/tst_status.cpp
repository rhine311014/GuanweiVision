// 20261119 ZJH Status 单元测试（任务 1.5）：状态码、原因键、参数、位置、JSON 往返
#include <QtTest>

#include "gw/core/Status.h"

// 20261119 ZJH Status 测试类
class TstStatus : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261119 ZJH 默认构造即成功，无原因
    void defaultIsOk() {
        const gw::Status st;
        QVERIFY(st.isOk());
        QCOMPARE(st.code(), gw::StatusCode::Ok);
        QVERIFY(st.reasonKey().isEmpty());
    }

    // 20261119 ZJH 失败状态必须带原因键和参数，供界面拼出“分数 0.62 低于 0.70”
    void failureCarriesReason() {
        const gw::Status st =
            gw::Status::notFound("match.scoreLow", {{"score", 0.62}, {"min", 0.70}}).at("u8", "minScore");
        QVERIFY(!st.isOk());
        QCOMPARE(st.code(), gw::StatusCode::NotFound);
        QCOMPARE(st.reasonKey(), QString("match.scoreLow"));
        QCOMPARE(st.args().value("score").toDouble(), 0.62);
        QCOMPARE(st.unitId(), QString("u8"));
        QCOMPARE(st.pinKey(), QString("minScore"));
        QCOMPARE(st.toDebugString(), QString("notFound match.scoreLow {min=0.7, score=0.62} @u8.minScore"));
    }

    // 20261119 ZJH 五种状态码都能经 JSON 往返且相等
    void jsonRoundTrip_data() {
        QTest::addColumn<int>("code");
        QTest::newRow("ok") << int(gw::StatusCode::Ok);
        QTest::newRow("notFound") << int(gw::StatusCode::NotFound);
        QTest::newRow("outOfTolerance") << int(gw::StatusCode::OutOfTolerance);
        QTest::newRow("error") << int(gw::StatusCode::Error);
        QTest::newRow("invalidInput") << int(gw::StatusCode::InvalidInput);
    }
    void jsonRoundTrip() {
        QFETCH(int, code);
        const gw::Status st = gw::Status(gw::StatusCode(code), "k.reason", {{"a", 1}}).at("u1", "p");
        QCOMPARE(gw::Status::fromJson(st.toJson()), st);
    }

    // 20261119 ZJH 缺状态码或未知状态码的 JSON 不能被当成成功
    void malformedJsonIsError() {
        QCOMPARE(gw::Status::fromJson(QJsonObject()).code(), gw::StatusCode::Error);
        QJsonObject jsonObj{{"code", "whatever"}};
        QCOMPARE(gw::Status::fromJson(jsonObj).code(), gw::StatusCode::Error);
    }
};

QTEST_GUILESS_MAIN(TstStatus)
#include "tst_status.moc"
