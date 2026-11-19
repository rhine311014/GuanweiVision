// 20261119 ZJH 单元版本升级测试（任务 3.5）：旧版本的引脚经 migrate 转成新版本
#include <QtTest>

#include "FlowTestUtil.h"
#include "StubUnits.h"
#include "gw/core/FlowMigration.h"

// 20261119 ZJH 升级测试类
class TstFlowMigration : public QObject {
    Q_OBJECT

    gw::UnitRegistry m_registry;  // 20261119 ZJH 含一个版本 2 的 blob 类型

private Q_SLOTS:
    void initTestCase() {
        // 20261119 ZJH blob 版本 2：版本 1 的 thr 改名为 threshold，并新增 minArea（默认 100）
        auto fnMigrate = [](int nFrom, const QJsonObject& jsonPins) {
            QJsonObject jsonNew = jsonPins;
            if (nFrom < 2) {
                if (jsonNew.contains("thr")) {
                    jsonNew.insert("threshold", jsonNew.take("thr"));
                }
                jsonNew.insert("minArea", QJsonObject{{"const", 100}});
            }
            return jsonNew;
        };
        (void)m_registry.registerFactory(
            std::make_shared<stub::StubFactory>("blob", 2,
                                                QList<gw::PinDesc>{stub::param("mode", gw::ValueType::Text),
                                                                   stub::param("threshold", gw::ValueType::Number),
                                                                   stub::param("minArea", gw::ValueType::Number)},
                                                fnMigrate));
    }

    // 20261119 ZJH 完成标准：旧版本引脚转成新版本；原有引脚保持位置和原始写法，新引脚追加
    void migratesOldVersion() {
        gw::AppDoc doc = flowtest::makeDoc(R"([
            {"id":"u3","type":"loop","ver":1,"pins":{"items":{"link":["u0","x"]}},"body":[
                {"id":"u1","type":"blob","ver":1,"pins":{"thr":{"const":128},"mode":{"const":"dark"}}}]},
            {"id":"u2","type":"blob","ver":2,"pins":{"threshold":{"const":1.50}}}])");
        QStringList listMigrated;
        const gw::Status st = gw::migrateAppDoc(doc, m_registry, &listMigrated);
        QVERIFY2(st.isOk(), qPrintable(st.toDebugString()));
        QCOMPARE(listMigrated, QStringList({"u1"}));  // 20261119 ZJH 子块里的也升级；已是当前版本的不动
        const gw::UnitNode* pUnit = gw::findUnit(doc.vecFlows[0].vecBody, "u1");
        QCOMPARE(pUnit->nVer, 2);
        QStringList listKeys;
        for (const gw::PinEntry& entry : pUnit->vecPins) {
            listKeys << entry.strKey;
        }
        QCOMPARE(listKeys, QStringList({"mode", "minArea", "threshold"}));
        QCOMPARE(pUnit->pin("threshold")->nodeConst.toNumber(), 128.0);
        QCOMPARE(pUnit->pin("minArea")->nodeConst.toNumber(), 100.0);
        // 20261119 ZJH 未升级的单元保留数字原始写法
        QCOMPARE(gw::findUnit(doc.vecFlows[0].vecBody, "u2")->pin("threshold")->nodeConst.rawNumber(), QString("1.50"));
    }

    // 20261119 ZJH 文件版本比软件新：拒绝，指明单元
    void rejectsNewerVersion() {
        gw::AppDoc doc = flowtest::makeDoc(R"([{"id":"u9","type":"blob","ver":3}])");
        const gw::Status st = gw::migrateAppDoc(doc, m_registry);
        QCOMPARE(st.reasonKey(), QString("unit.versionTooNew"));
        QCOMPARE(st.unitId(), QString("u9"));
    }

    // 20261119 ZJH 未注册的类型跳过（由校验器报告）
    void skipsUnknownTypes() {
        gw::AppDoc doc = flowtest::makeDoc(R"([{"id":"u1","type":"mystery","ver":5}])");
        QVERIFY(gw::migrateAppDoc(doc, m_registry).isOk());
        QCOMPARE(doc.vecFlows[0].vecBody[0].nVer, 5);
    }
};

QTEST_GUILESS_MAIN(TstFlowMigration)
#include "tst_flow_migration.moc"
