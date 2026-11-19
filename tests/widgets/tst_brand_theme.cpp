// 20261119 ZJH 品牌应用到界面的测试（任务 1.6）：换品牌包后应用名和调色板主色改变
#include <QtTest>

#include "gw/widgets/BrandTheme.h"

// 20261119 ZJH 界面品牌测试类
class TstBrandTheme : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void switchBrandChangesPalette() {
        auto* pApp = qobject_cast<QApplication*>(QCoreApplication::instance());
        QVERIFY(pApp);
        gw::BrandPack packDefault, packOem;
        QVERIFY(gw::BrandPack::load(GW_TEST_DATA_DIR "/brands/default", packDefault).isOk());
        QVERIFY(gw::BrandPack::load(GW_TEST_DATA_DIR "/brands/oem", packOem).isOk());
        gw::widgets::applyBrand(*pApp, packDefault);
        QCOMPARE(QApplication::applicationDisplayName(), QString("观微"));
        QCOMPARE(gw::widgets::primaryColor(*pApp), QColor("#2F80ED"));
        QCOMPARE(QApplication::palette().color(QPalette::Highlight), QColor("#2F80ED"));
        gw::widgets::applyBrand(*pApp, packOem);
        QCOMPARE(QApplication::applicationDisplayName(), QString("AcmeVision"));
        QCOMPARE(QApplication::palette().color(QPalette::Highlight), QColor("#E5533D"));
    }
};

QTEST_MAIN(TstBrandTheme)
#include "tst_brand_theme.moc"
