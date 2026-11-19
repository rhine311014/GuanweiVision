// 20261119 ZJH 注册表与插件装载测试（任务 2.5 / 2.6）
#include <QtTest>
#include <algorithm>

#include "gw/core/Log.h"
#include "gw/core/UnitRegistry.h"

// 20261119 ZJH 直接执行一个单元（引擎在任务包 4 才做，这里手动走 create/prepare/execute/release）
static gw::Status runUnit(const gw::UnitRegistry& registry, const QString& strType, const gw::PinValues& in,
                          gw::PinValues& out, gw::Graphics& gfx, gw::ExecContext& ctx) {
    std::unique_ptr<gw::IUnit> pUnit = registry.factory(strType)->create();
    gw::Status st = pUnit->prepare(in, gw::Resources());
    // 20261119 ZJH prepare 成功才执行
    if (st.isOk()) {
        st = pUnit->execute(in, out, gfx, ctx);
    }
    pUnit->release();  // 20261119 ZJH 无论成败都释放
    return st;
}

// 20261119 ZJH 注册表测试类
class TstRegistry : public QObject {
    Q_OBJECT

    gw::UnitRegistry m_registry;                // 20261119 ZJH 装好测试插件的注册表，各用例共用
    QList<gw::PluginLoadReport> m_listReports;  // 20261119 ZJH 装载报告
    QStringList m_listLogs;                     // 20261119 ZJH 装载期间收到的日志

private Q_SLOTS:
    // 20261119 ZJH 装载一次测试插件目录，同时收集日志
    void initTestCase() {
        gw::LogConfig cfg;
        cfg.bConsole = false;
        gw::installLogHandler(cfg);
        const int nSink = gw::addLogSink([this](const gw::LogRecord& r) { m_listLogs << r.strMessage; });
        m_listReports = m_registry.loadPlugins(QStringLiteral(GW_PLUGIN_TEST_DIR));
        gw::removeLogSink(nSink);
        gw::uninstallLogHandler();
    }

    // 20261119 ZJH 完成标准：插件目录下的单元自动出现在注册表
    void pluginUnitsAppear() {
        QVERIFY(m_registry.contains("testAdd"));
        QVERIFY(m_registry.contains("testDelay"));
        QVERIFY(m_registry.contains("testFail"));
        QVERIFY(m_registry.sourceOf("testAdd").contains("gw_test_units"));
        QCOMPARE(m_registry.factory("testDelay")->info().threading, gw::ThreadModel::PerThreadInstance);
    }

    // 20261119 ZJH 完成标准：接口版本不符的被拒绝并记日志
    void badVersionRejectedAndLogged() {
        const auto it = std::find_if(m_listReports.cbegin(), m_listReports.cend(), [](const gw::PluginLoadReport& r) {
            return r.strFile.contains("gw_bad_version_units");
        });
        QVERIFY(it != m_listReports.cend());
        QVERIFY(!it->bLoaded);
        QVERIFY2(it->strReason.contains("mismatch"), qPrintable(it->strReason));
        const bool bLogged = std::any_of(m_listLogs.cbegin(), m_listLogs.cend(), [](const QString& s) {
            return s.contains("plugin rejected") && s.contains("gw_bad_version_units");
        });
        QVERIFY(bLogged);
    }

    // 20261119 ZJH 元数据检查的各种情况（不依赖插件文件）
    void metaDataCheck() {
        QString strReason;
        const QJsonObject jsonGood{{"IID", GW_UNIT_PLUGIN_IID}, {"MetaData", QJsonObject{{"gwInterface", "2.1"}}}};
        QVERIFY(gw::UnitRegistry::checkPluginMetaData(jsonGood, strReason));
        const QJsonObject jsonOldVer{{"IID", GW_UNIT_PLUGIN_IID}, {"MetaData", QJsonObject{{"gwInterface", "2"}}}};
        QVERIFY(!gw::UnitRegistry::checkPluginMetaData(jsonOldVer, strReason));
        const QJsonObject jsonNoVer{{"IID", GW_UNIT_PLUGIN_IID}, {"MetaData", QJsonObject{}}};
        QVERIFY(!gw::UnitRegistry::checkPluginMetaData(jsonNoVer, strReason));
        QVERIFY(strReason.contains("missing"));
        const QJsonObject jsonOtherIid{{"IID", "org.other.Plugin"}, {"MetaData", QJsonObject{{"gwInterface", 2}}}};
        QVERIFY(!gw::UnitRegistry::checkPluginMetaData(jsonOtherIid, strReason));
    }

    // 20261119 ZJH 重复类型被拒，先注册者保留
    void duplicateTypeRejected() {
        const gw::Status st = m_registry.registerFactory(m_registry.factory("testAdd"), "again");
        QCOMPARE(st.code(), gw::StatusCode::Error);
        QCOMPARE(st.reasonKey(), QString("registry.duplicateType"));
        QVERIFY(m_registry.sourceOf("testAdd").contains("gw_test_units"));
        QVERIFY(!m_registry.registerFactory(nullptr).isOk());
    }

    // 20261119 ZJH 2.6 完成标准：三个假单元能执行
    void fakeUnitsExecute() {
        gw::PinValues out;
        gw::Graphics gfx;
        gw::ExecContext ctx;
        // 20261119 ZJH 加法
        QVERIFY(
            runUnit(m_registry, "testAdd", {{"a", gw::Value::number(2)}, {"b", gw::Value::number(3.5)}}, out, gfx, ctx)
                .isOk());
        QCOMPARE(out.number("sum"), 5.5);
        QCOMPARE(gfx.items().size(), 1);
        // 20261119 ZJH 延时
        out = gw::PinValues();
        QElapsedTimer timer;
        timer.start();
        QVERIFY(runUnit(m_registry, "testDelay", {{"ms", gw::Value::number(20)}}, out, gfx, ctx).isOk());
        QVERIFY(timer.elapsed() >= 15);
        QCOMPARE(out.boolean("done"), true);
        // 20261119 ZJH 必失败：带原因
        const gw::Status st = runUnit(m_registry, "testFail", {}, out, gfx, ctx);
        QCOMPARE(st.code(), gw::StatusCode::Error);
        QCOMPARE(st.reasonKey(), QString("test.alwaysFails"));
    }

    // 20261119 ZJH 延时单元响应取消标志
    void delayHonoursCancel() {
        std::atomic_bool bCancel{true};  // 20261119 ZJH 一开始就要求取消
        gw::ExecContext ctx(gw::RunMode::DryRun, &bCancel, QDeadlineTimer(QDeadlineTimer::Forever), "u1", -1);
        gw::PinValues out;
        gw::Graphics gfx;
        const gw::Status st = runUnit(m_registry, "testDelay", {{"ms", gw::Value::number(5000)}}, out, gfx, ctx);
        QCOMPARE(st.reasonKey(), QString("test.delayInterrupted"));
    }

    // 20261119 ZJH 缺省 command 实现：不支持
    void defaultCommandUnsupported() {
        std::unique_ptr<gw::IUnit> pUnit = m_registry.factory("testAdd")->create();
        gw::PinValues result;
        gw::ExecContext ctx;
        const gw::Status st = pUnit->command("teachModel", {}, result, ctx);
        QCOMPARE(st.reasonKey(), QString("unit.commandUnsupported"));
    }
};

QTEST_GUILESS_MAIN(TstRegistry)
#include "tst_registry.moc"
