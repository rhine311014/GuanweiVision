// 20261126 ZJH 调机画面的工具库（按分类的一整栏）：每个进工具库的工具都在自己那一类里、带图标和悬停说明；
// 读码、字符识别都露出来；点一下加到拍照位；鼠标停上去栏底说它是干什么的；分类能收起、整栏能收成窄边；
// 设了 GW_UI_SHOTS 时截调机画面
#include <QtTest>

#include <QAbstractButton>
#include <QDir>
#include <QLabel>
#include <QPushButton>

#include "AppController.h"
#include "MainWindow.h"
#include "Theme.h"
#include "ToolLibrary.h"
#include "gw/core/FakePlc.h"
#include "gw/tools/Builtin.h"

using namespace gw;

class TstUiToolbox : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_tmp;  // 20261126 ZJH 数据根
    std::unique_ptr<AppController> m_pCtrl;
    std::unique_ptr<MainWindow> m_pWindow;

    // 20261126 ZJH 找控件
    template <typename W = QWidget>
    W* find(const QString& strName) {
        return m_pWindow->findChild<W*>(strName);
    }

    // 20261126 ZJH 点一个按钮
    void click(const QString& strName) {
        QAbstractButton* pButton = find<QAbstractButton>(strName);
        QVERIFY2(pButton, qPrintable(QStringLiteral("找不到按钮 %1").arg(strName)));
        QVERIFY2(pButton->isVisible() && pButton->isEnabled(), qPrintable(strName));
        QTest::mouseClick(pButton, Qt::LeftButton);
        QCoreApplication::processEvents();
    }

    // 20261126 ZJH 设了 GW_UI_SHOTS 时截一张整窗口图
    void shot(const QString& strName) {
        const QString strDir = qEnvironmentVariable("GW_UI_SHOTS");
        if (strDir.isEmpty()) {
            return;
        }
        QDir().mkpath(strDir);
        m_pWindow->grab().save(QStringLiteral("%1/%2.png").arg(strDir, strName));
    }

private Q_SLOTS:
    void initTestCase() {
        QVERIFY(m_tmp.isValid());
        applyTheme(*qApp);
        FakePlc::instance().clear();
        m_pCtrl = std::make_unique<AppController>(m_tmp.filePath("data"));
        m_pWindow = std::make_unique<MainWindow>(*m_pCtrl);
        m_pWindow->resize(1920, 1040);
        m_pWindow->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_pWindow.get()));
        QString strErr;
        QVERIFY2(m_pCtrl->newProject("工具库", "φ8 小件", {{"工位1", 1}}, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
    }

    // 20261126 ZJH 分类和内容：进工具库的工具一个不少，各在自己那一类里；标题上写着个数；图标、悬停说明都有；
    // 可用的能点、不可用的标灰
    void categories() {
        auto* pLibrary = find<ToolLibrary>("toolLibrary");
        QVERIFY(pLibrary);
        QVERIFY(pLibrary->isVisible());
        QCOMPARE(pLibrary->categories(),
                 (QStringList{"采集", "定位", "测量", "检测", "识别", "深度学习", "判定与输出"}));
        QHash<QString, int> mapCount;  // 20261126 ZJH 每一类该有几个
        for (const ToolTypeInfo& info : m_pCtrl->registry().all()) {
            if (!info.bInLibrary) {
                continue;
            }
            QVERIFY2(!info.strCategory.isEmpty(), qPrintable(info.strType + QStringLiteral(" 没标分类")));
            ++mapCount[info.strCategory];
            auto* pButton = find<QPushButton>(QStringLiteral("lib_%1").arg(info.strType));
            QVERIFY2(pButton, qPrintable(info.strType));
            QVERIFY2(pButton->isVisible(), qPrintable(info.strType));
            QCOMPARE(pButton->text(), info.strName);
            QCOMPARE(pButton->toolTip(), info.strTip);
            QVERIFY2(!pButton->icon().isNull(), qPrintable(info.strType));
            QCOMPARE(pButton->isEnabled(), info.bAvailable);
            // 20261126 ZJH 按钮在自己那一类的标题下面、下一类的标题上面
            auto* pHeader = find<QPushButton>(QStringLiteral("libcat_%1").arg(info.strCategory));
            QVERIFY2(pHeader, qPrintable(info.strCategory));
            QVERIFY(pButton->mapTo(pLibrary, QPoint(0, 0)).y() > pHeader->mapTo(pLibrary, QPoint(0, 0)).y());
        }
        QCOMPARE(mapCount.size(), pLibrary->categories().size());
        for (const QString& strCategory : pLibrary->categories()) {
            auto* pHeader = find<QPushButton>(QStringLiteral("libcat_%1").arg(strCategory));
            QVERIFY2(pHeader->text().contains(QStringLiteral("%1（%2）").arg(strCategory).arg(mapCount[strCategory])),
                     qPrintable(pHeader->text()));
            QVERIFY(!pHeader->toolTip().isEmpty());
        }
        QVERIFY(!find<QPushButton>("libFold")->toolTip().isEmpty());
        // 20261126 ZJH 测试用的假工具不在工具库里
        QVERIFY(!find<QPushButton>("lib_fake"));
    }

    // 20261126 ZJH 读码、字符识别都在「识别」里露出来；带 HALCON 且本机能用时可点
    void codeAndOcrShown() {
        for (const char* pType : {"code", "ocr"}) {
            const ToolTypeInfo* pInfo = m_pCtrl->registry().find(QLatin1String(pType));
            QVERIFY2(pInfo, pType);
            QCOMPARE(pInfo->strCategory, QStringLiteral("识别"));
            auto* pButton = find<QPushButton>(QStringLiteral("lib_%1").arg(QLatin1String(pType)));
            QVERIFY2(pButton && pButton->isVisible(), pType);
            QString strWhy;
            if (toolsHaveHalcon() && halconRuntimeOk(strWhy)) {
                QVERIFY2(pButton->isEnabled(), pType);
            }
        }
    }

    // 20261126 ZJH 点一下：插到选中工具后面并选中它（和以前一样一次点击）
    void clickAdds() {
        m_pCtrl->selectTool(m_pCtrl->currentShot()->listTools[0].nId);
        const qsizetype nBefore = m_pCtrl->currentShot()->listTools.size();
        click("lib_distance");
        QCOMPARE(m_pCtrl->currentShot()->listTools.size(), nBefore + 1);
        QCOMPARE(m_pCtrl->currentTool()->strType, QStringLiteral("distance"));
        QCOMPARE(m_pCtrl->currentShot()->listTools[1].strType, QStringLiteral("distance"));
        QVERIFY(m_pCtrl->undo());
        QCOMPARE(m_pCtrl->currentShot()->listTools.size(), nBefore);
        QCoreApplication::processEvents();
    }

    // 20261126 ZJH 鼠标停在工具上：栏底说明换成它的名字和说明；移开换回提示
    void hoverDescription() {
        auto* pDesc = find<QLabel>("libDesc");
        QVERIFY(pDesc);
        const QString strIdle = pDesc->text();
        auto* pButton = find<QPushButton>("lib_judge");
        QEvent eventEnter(QEvent::Enter);
        QCoreApplication::sendEvent(pButton, &eventEnter);
        QVERIFY2(pDesc->text().contains(QStringLiteral("判定")), qPrintable(pDesc->text()));
        QVERIFY2(pDesc->text().contains(QStringLiteral("定上下限")), qPrintable(pDesc->text()));
        shot(QStringLiteral("toolbox_hover"));
        QEvent eventLeave(QEvent::Leave);
        QCoreApplication::sendEvent(pButton, &eventLeave);
        QCOMPARE(pDesc->text(), strIdle);
    }

    // 20261126 ZJH 分类点标题收起：这一类的工具看不见，别的类不动；再点展开
    void foldCategory() {
        auto* pLibrary = find<ToolLibrary>("toolLibrary");
        click(QStringLiteral("libcat_测量"));
        QVERIFY(pLibrary->categoryFolded(QStringLiteral("测量")));
        QVERIFY(!find<QPushButton>("lib_caliper")->isVisible());
        QVERIFY(find<QPushButton>("lib_blob")->isVisible());
        QVERIFY(find<QPushButton>(QStringLiteral("libcat_测量"))->text().startsWith(QStringLiteral("▸")));
        click(QStringLiteral("libcat_测量"));
        QVERIFY(!pLibrary->categoryFolded(QStringLiteral("测量")));
        QVERIFY(find<QPushButton>("lib_caliper")->isVisible());
    }

    // 20261126 ZJH 整栏收成窄边：工具看不见、栏变窄、图变宽；再点展开回原样
    void foldPanel() {
        auto* pLibrary = find<ToolLibrary>("toolLibrary");
        QWidget* pCanvas = find("canvas");
        shot(QStringLiteral("toolbox_open"));
        const int nWidth = pLibrary->width();
        const int nCanvasWidth = pCanvas->width();
        click("libFold");
        QVERIFY(pLibrary->folded());
        QVERIFY(pLibrary->width() < 40);
        QVERIFY(!find<QPushButton>("lib_shape")->isVisible());
        QVERIFY(pCanvas->width() > nCanvasWidth);
        shot(QStringLiteral("toolbox_folded"));
        click("libFold");
        QVERIFY(!pLibrary->folded());
        QCOMPARE(pLibrary->width(), nWidth);
        QVERIFY(find<QPushButton>("lib_shape")->isVisible());
    }
};

QTEST_MAIN(TstUiToolbox)
#include "tst_ui_toolbox.moc"
