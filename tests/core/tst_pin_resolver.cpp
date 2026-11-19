// 20261119 ZJH 引脚取值和配方覆盖测试（任务 3.3）
// 完成标准：const、link、file 三种取值正确；配方值覆盖默认值
#include <QtTest>

#include "FlowTestUtil.h"
#include "StubUnits.h"
#include "gw/core/PinResolver.h"

// 20261119 ZJH 引脚取值测试类
class TstPinResolver : public QObject {
    Q_OBJECT

    gw::UnitRegistry m_registry;  // 20261119 ZJH 内置 + 桩类型

    // 20261119 ZJH 取某类型的引脚描述
    QList<gw::PinDesc> pinsOf(const QString& strType) const { return m_registry.factory(strType)->pins({}); }

private Q_SLOTS:
    void initTestCase() { stub::registerAll(m_registry); }

    // 20261119 ZJH 三种取值方式
    void constLinkFile() {
        const gw::AppDoc doc = flowtest::makeDoc(R"([
            {"id":"u8","type":"shapeMatch","ver":1,"pins":{
                "image":{"link":["u1","image"]},
                "model":{"file":"product.shm"},
                "minScore":{"const":0.75},
                "subPixel":{"const":"interpolation"}}}])");
        const gw::UnitNode& unit = doc.vecFlows[0].vecBody[0];
        const gw::Image img = gw::Image::create(4, 4, gw::PixelFormat::Mono8, {});
        // 20261119 ZJH 模拟引擎结果缓存：只有 u1.image
        const gw::LinkLookup fnLookup = [&](const QString& strUnit, const QString& strOut) -> std::optional<gw::Value> {
            if (strUnit == "u1" && strOut == "image") {
                return gw::Value::image(img);
            }
            return std::nullopt;
        };
        gw::ResolvedPins resolved;
        const gw::Status st =
            gw::resolvePins(unit, pinsOf("shapeMatch"), nullptr, nullptr, "C:/proj/flows", fnLookup, resolved);
        QVERIFY2(st.isOk(), qPrintable(st.toDebugString()));
        // 20261119 ZJH link：拿到同一张图（不复制）
        QVERIFY(resolved.values.value("image").toImage().sharesBufferWith(img));
        // 20261119 ZJH const：按引脚类型换算
        QCOMPARE(resolved.values.number("minScore"), 0.75);
        QCOMPARE(resolved.values.value("subPixel"), gw::Value::enumeration("interpolation"));
        // 20261119 ZJH file：值里是文件名，资源里是相对流程目录的绝对路径
        QCOMPARE(resolved.values.value("model"), gw::Value::file("product.shm"));
        QCOMPARE(resolved.files.filePath("model"), QString("C:/proj/flows/product.shm"));
        // 20261119 ZJH 没写的参数取缺省值；没写的可选输入留空
        QCOMPARE(resolved.values.number("greediness"), 0.9);
        QVERIFY(!resolved.values.contains("roi"));
        QVERIFY(!resolved.values.contains("found"));  // 20261119 ZJH 输出引脚不取值
    }

    // 20261119 ZJH 配方覆盖：只有标了 recipe 的引脚才被覆盖；file 引脚可换成另一个文件
    void recipeOverrides() {
        const gw::AppDoc doc = flowtest::makeDoc(R"([
            {"id":"u8","type":"shapeMatch","ver":1,"pins":{
                "image":{"link":["u1","image"]},
                "model":{"file":"product.shm","recipe":true},
                "minScore":{"const":0.7,"recipe":true},
                "greediness":{"const":0.8}}}])");
        gw::Recipe recipe;
        recipe.nId = 3;
        recipe.setOverride("u8", "minScore", gw::JsonNode::number(0.85));
        recipe.setOverride("u8", "greediness", gw::JsonNode::number(0.5));  // 20261119 ZJH 没标 recipe，不生效
        recipe.setOverride("u8", "model",
                           gw::JsonNode::object({{"file", gw::JsonNode::string("productB.shm")},
                                                 {"sha256", gw::JsonNode::string(QString(64, QLatin1Char('b')))}}));
        gw::ResolvedPins resolved;
        QVERIFY(
            gw::resolvePins(doc.vecFlows[0].vecBody[0], pinsOf("shapeMatch"), &recipe, nullptr, "D:/f", {}, resolved)
                .isOk());
        QCOMPARE(resolved.values.number("minScore"), 0.85);
        QCOMPARE(resolved.values.number("greediness"), 0.8);
        QCOMPARE(resolved.files.filePath("model"), QString("D:/f/productB.shm"));
        // 20261119 ZJH 没有配方时用文件里的默认值
        QVERIFY(
            gw::resolvePins(doc.vecFlows[0].vecBody[0], pinsOf("shapeMatch"), nullptr, nullptr, "D:/f", {}, resolved)
                .isOk());
        QCOMPARE(resolved.values.number("minScore"), 0.7);
        QVERIFY(!resolved.values.contains("image"));  // 20261119 ZJH 无查询回调：上游视为未执行
    }

    // 20261119 ZJH 换算失败：类型不符、枚举不在选项、Input 写常数、配方覆盖值类型不符，都指明单元和引脚
    void invalidInputs_data() {
        QTest::addColumn<QByteArray>("pins");
        QTest::addColumn<QString>("reason");
        QTest::addColumn<QString>("pin");
        QTest::newRow("number as string")
            << QByteArray(R"({"minScore":{"const":"0.7"}})") << "pin.badConst" << "minScore";
        QTest::newRow("enum not in options") << QByteArray(R"({"subPixel":{"const":"best"}})") << "pin.badConst"
                                             << "subPixel";
        QTest::newRow("input as const") << QByteArray(R"({"image":{"const":1}})") << "pin.inputMustLink" << "image";
    }
    void invalidInputs() {
        QFETCH(QByteArray, pins);
        QFETCH(QString, reason);
        QFETCH(QString, pin);
        const gw::AppDoc doc = flowtest::makeDoc(R"([{"id":"u8","type":"shapeMatch","ver":1,"pins":)" + pins + "}]");
        gw::ResolvedPins resolved;
        const gw::Status st =
            gw::resolvePins(doc.vecFlows[0].vecBody[0], pinsOf("shapeMatch"), nullptr, nullptr, ".", {}, resolved);
        QCOMPARE(st.code(), gw::StatusCode::InvalidInput);
        QCOMPARE(st.reasonKey(), reason);
        QCOMPARE(st.unitId(), QString("u8"));
        QCOMPARE(st.pinKey(), pin);
    }

    // 20261119 ZJH 配方 JSON 往返；键格式不对时报错
    void recipeJson() {
        gw::Recipe recipe;
        recipe.nId = 7;
        recipe.strName = "B 型";
        recipe.strPartNo = "P-007";
        recipe.bVerified = true;
        recipe.setOverride("u4", "minArea", gw::JsonNode::number(3500));
        gw::Recipe recipeBack;
        QVERIFY(gw::Recipe::fromJson(recipe.toJson(), recipeBack).isOk());
        QCOMPARE(recipeBack.nId, 7);
        QCOMPARE(recipeBack.strName, QString("B 型"));
        QVERIFY(recipeBack.bVerified);
        QCOMPARE(recipeBack.overrideFor("u4", "minArea")->toNumber(), 3500.0);
        gw::JsonNode nodeBad = recipe.toJson();
        nodeBad.set("overrides", gw::JsonNode::object({{"noDot", gw::JsonNode::number(1)}}));
        QCOMPARE(gw::Recipe::fromJson(nodeBad, recipeBack).reasonKey(), QString("recipe.badStructure"));
    }
};

QTEST_GUILESS_MAIN(TstPinResolver)
#include "tst_pin_resolver.moc"
