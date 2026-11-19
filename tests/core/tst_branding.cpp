// 20261119 ZJH 翻译表和品牌包测试（任务 1.6）：文字走翻译表；换品牌包后名称和主色改变
#include <QtTest>

#include "gw/core/Branding.h"

// 20261119 ZJH 加载翻译表 + 指定品牌包
static gw::Translator makeTranslator(const QString& strBrand, gw::BrandPack& packOut) {
    gw::Translator translator;
    const gw::Status stI18n = translator.loadFile(GW_TEST_DATA_DIR "/i18n/zh_CN.json");
    if (!stI18n.isOk()) {
        qWarning("%s", qPrintable(stI18n.toDebugString()));
    }
    const gw::Status stBrand = gw::BrandPack::load(QStringLiteral(GW_TEST_DATA_DIR "/brands/") + strBrand, packOut);
    if (!stBrand.isOk()) {
        qWarning("%s", qPrintable(stBrand.toDebugString()));
    }
    translator.applyBrand(packOut);
    return translator;
}

// 20261119 ZJH 翻译与品牌测试类
class TstBranding : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261119 ZJH 完成标准：换品牌包后名称和主色改变
    void switchBrandChangesNameAndColor() {
        gw::BrandPack packDefault, packOem;
        const gw::Translator trDefault = makeTranslator("default", packDefault);
        const gw::Translator trOem = makeTranslator("oem", packOem);
        QCOMPARE(trDefault.text("app.mainWindowTitle"), QString("观微 机器视觉软件"));
        QCOMPARE(trOem.text("app.mainWindowTitle"), QString("AcmeVision Inspector"));  // 20261119 ZJH 品牌专用文字覆盖
        QCOMPARE(packDefault.strPrimaryColor, QString("#2F80ED"));
        QCOMPARE(packOem.strPrimaryColor, QString("#E5533D"));
        QVERIFY(packOem.strLogoPath.endsWith("brands/oem/logo.png"));
    }

    // 20261119 ZJH 参数替换、Status 原因翻译、缺失键返回键名、缺失参数保留占位符
    void textArguments() {
        gw::BrandPack pack;
        const gw::Translator tr = makeTranslator("default", pack);
        QCOMPARE(tr.text("match.scoreLow", {{"score", 0.62}, {"min", 0.7}}), QString("分数 0.62 低于 0.7"));
        QCOMPARE(tr.text(gw::Status::notFound("match.scoreLow", {{"score", 0.5}, {"min", 0.7}})),
                 QString("分数 0.5 低于 0.7"));
        QCOMPARE(tr.text("no.such.key"), QString("no.such.key"));
        QCOMPARE(tr.text("match.scoreLow", {{"score", 1}}), QString("分数 1 低于 {min}"));
        QCOMPARE(tr.text(gw::Status::ok()), QString());
        QCOMPARE(tr.language(), QString("zh_CN"));
    }

    // 20261119 ZJH 损坏的品牌包被拒绝
    void badPackRejected() {
        gw::BrandPack pack;
        QCOMPARE(gw::BrandPack::load(GW_TEST_DATA_DIR "/brands/bad", pack).reasonKey(), QString("brand.badPack"));
        QCOMPARE(gw::BrandPack::load(GW_TEST_DATA_DIR "/brands/missing", pack).reasonKey(), QString("brand.badPack"));
        QVERIFY(pack.strName.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TstBranding)
#include "tst_branding.moc"
