// 20261127 ZJH 窗口放得进屏幕：四台相机、八项测量的方案（现场那套的样子）在几种常见屏幕上，
// 生产、调机各页的窗口都不比屏幕大（以前被没显示的页撑到 1132 高，全屏时顶栏整条在屏幕外面），
// 有名字的控件都在窗口里面（放不下的要在能滚的一块里）；窄屏幕上工具库自己收成窄边。
// 设 GW_FIT_DATA=<数据根> 时再拿现场方案照样过一遍；设 GW_UI_SHOTS 时截图
#include <QtTest>

#include <QAbstractScrollArea>
#include <QDir>
#include <QDirIterator>
#include <QLayout>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QTabWidget>
#include <utility>

#include "AppController.h"
#include "MainWindow.h"
#include "Theme.h"
#include "ToolLibrary.h"
#include "gw/core/FakePlc.h"
#include "gw/core/ModelEdit.h"

using namespace gw;

namespace {

// 20261127 ZJH 一种屏幕：系统给软件的大小（物理分辨率除以缩放）
struct ScreenCase {
    const char* pName;  // 20261127 ZJH 是哪种屏幕
    QSize size;         // 20261127 ZJH 软件看到的大小
};

// 20261127 ZJH 要过的屏幕。最后一个是验收里写的最小窗口（docs/04：1024×700）
const ScreenCase s_arrScreens[] = {
    {"1920x1080 100%", QSize(1920, 1080)}, {"2560x1600 150%", QSize(1707, 1067)}, {"1920x1080 125%", QSize(1536, 864)},
    {"1366x768 100%", QSize(1366, 768)},   {"1920x1080 150%", QSize(1280, 720)},  {"1024x700", QSize(1024, 700)},
};

}  // namespace

class TstUiFit : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_tmp;  // 20261127 ZJH 数据根
    std::unique_ptr<AppController> m_pCtrl;
    std::unique_ptr<MainWindow> m_pWindow;
    int m_nShot = 0;  // 20261127 ZJH 四台相机的那个拍照位

    // 20261127 ZJH 设了 GW_UI_SHOTS 时截一张整窗口图
    void shot(const QString& strName) {
        const QString strDir = qEnvironmentVariable("GW_UI_SHOTS");
        if (strDir.isEmpty()) {
            return;
        }
        QDir().mkpath(strDir);
        m_pWindow->grab().save(QStringLiteral("%1/%2.png").arg(strDir, strName));
    }

    // 20261127 ZJH 窗口里哪些有名字的控件没露全：伸出了窗口，或者被上一级裁掉了一块。
    // 在能滚的一块里的不算（滚一下就看得到）；控件自己带的小零件（名字是 qt_ 开头、没名字的）不算
    static QStringList cutOff(QWidget* pWindow) {
        QStringList listCut;
        for (QWidget* pWidget : pWindow->findChildren<QWidget*>()) {
            if (pWidget->objectName().isEmpty() || pWidget->objectName().startsWith(QStringLiteral("qt_")) ||
                !pWidget->isVisible() || pWidget->size().isEmpty()) {
                continue;
            }
            QRect rectShown = pWidget->rect();  // 20261127 ZJH 一级一级往上裁，剩下露出来的部分（控件自己的坐标）
            bool bScrollable = false;           // 20261127 ZJH 上面有没有能滚的一块
            const QWidget* pAt = pWidget;
            while (pAt != pWindow && !bScrollable) {
                const QWidget* pUp = pAt->parentWidget();
                // 20261127 ZJH 上一级是滚动区的视口：能滚到，不算
                bScrollable = pUp->parentWidget() && qobject_cast<const QAbstractScrollArea*>(pUp->parentWidget()) &&
                              qobject_cast<const QAbstractScrollArea*>(pUp->parentWidget())->viewport() == pUp;
                rectShown &= QRect(pWidget->mapFrom(pUp, QPoint(0, 0)), pUp->size());
                pAt = pUp;
            }
            if (!bScrollable && rectShown != pWidget->rect()) {
                const QRect rectInWindow(pWidget->mapTo(pWindow, QPoint(0, 0)), pWidget->size());
                listCut << QStringLiteral("%1(%2,%3 %4x%5)")
                               .arg(pWidget->objectName())
                               .arg(rectInWindow.x())
                               .arg(rectInWindow.y())
                               .arg(rectInWindow.width())
                               .arg(rectInWindow.height());
            }
        }
        return listCut;
    }

    // 20261203 ZJH 横向滚动条关掉了的滚动区：里面的内容比看得到的那一块宽，或者滚动区自己伸到了窗口外面，
    // 右边那一截就永远看不到（上下能滚、左右滚不了）。cutOff 把“在能滚的一块里”的都放过了，这种情况它查不出来——
    // 标定页右栏在真软件里右边被切掉一截（用户 2026-12-03 拍屏联调时发现，待确认 W15）就是这么漏过去的
    static QStringList clippedSideways(QWidget* pWindow) {
        QStringList listCut;
        for (QScrollArea* pScroll : pWindow->findChildren<QScrollArea*>()) {
            if (!pScroll->isVisible() || !pScroll->widget() ||
                pScroll->horizontalScrollBarPolicy() != Qt::ScrollBarAlwaysOff) {
                continue;  // 20261203 ZJH 没显示的、能横向滚的不查
            }
            const int nContent = pScroll->widget()->width();     // 20261203 ZJH 里面的内容多宽
            const int nViewport = pScroll->viewport()->width();  // 20261203 ZJH 看得到的那一块多宽
            const int nRight = pScroll->mapTo(pWindow, QPoint(pScroll->width(), 0)).x();  // 20261203 ZJH 滚动区右边到哪
            if (nContent > nViewport || nRight > pWindow->width()) {
                const QString strName =
                    pScroll->objectName().isEmpty() ? pScroll->widget()->objectName() : pScroll->objectName();
                listCut << QStringLiteral("%1（内容宽 %2、看得到 %3、右边到 %4、窗口宽 %5）")
                               .arg(strName.isEmpty() ? QStringLiteral("没名字的滚动区") : strName)
                               .arg(nContent)
                               .arg(nViewport)
                               .arg(nRight)
                               .arg(pWindow->width());
            }
        }
        return listCut;
    }

    // 20261127 ZJH 现在这一页在这种屏幕上：窗口就是屏幕那么大，控件都露全
    void checkPage(const ScreenCase& screen, const QString& strPage) {
        QCoreApplication::processEvents();
        const QString strWhere = QStringLiteral("%1 %2").arg(QLatin1String(screen.pName), strPage);
        QVERIFY2(
            m_pWindow->size() == screen.size,
            qPrintable(
                QStringLiteral("%1：窗口成了 %2x%3").arg(strWhere).arg(m_pWindow->width()).arg(m_pWindow->height())));
        const QStringList listCut = cutOff(m_pWindow.get());
        QVERIFY2(listCut.isEmpty(), qPrintable(QStringLiteral("%1 没露全：%2").arg(strWhere, listCut.join(' '))));
        const QStringList listSide = clippedSideways(m_pWindow.get());
        QVERIFY2(listSide.isEmpty(),
                 qPrintable(QStringLiteral("%1 右边被切掉了：%2").arg(strWhere, listSide.join(' '))));
        shot(QStringLiteral("fit_%1x%2_%3").arg(screen.size.width()).arg(screen.size.height()).arg(strPage));
    }

    // 20261127 ZJH 一种屏幕上把生产、调机各页都过一遍
    void checkAllPages(const ScreenCase& screen) {
        m_pWindow->resize(screen.size);
        QString strErr;
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Production, strErr), qPrintable(strErr));
        checkPage(screen, QStringLiteral("生产"));
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Setup, strErr), qPrintable(strErr));
        const std::pair<AppController::View, QString> arrViews[] = {
            {AppController::View::Tool, QStringLiteral("工具")},
            {AppController::View::Shot, QStringLiteral("拍照位")},
            {AppController::View::PlcList, QStringLiteral("PLC")},
            {AppController::View::HostApi, QStringLiteral("上位机")},
            {AppController::View::Calib, QStringLiteral("标定")},
        };
        for (const auto& [eView, strName] : arrViews) {
            m_pCtrl->setView(eView);
            checkPage(screen, QStringLiteral("调机_%1").arg(strName));
            if (QTest::currentTestFailed()) {
                return;
            }
        }
        m_pCtrl->setView(AppController::View::Tool);
    }

    // 20261127 ZJH 把一个目录整个拷过去
    static bool copyDir(const QString& strFrom, const QString& strTo) {
        QDir().mkpath(strTo);
        QDirIterator it(strFrom, QDir::AllEntries | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            it.next();
            const QString strRel = QDir(strFrom).relativeFilePath(it.filePath());
            if (it.fileInfo().isDir()) {
                QDir().mkpath(strTo + QLatin1Char('/') + strRel);
            } else if (!QFile::copy(it.filePath(), strTo + QLatin1Char('/') + strRel)) {
                return false;
            }
        }
        return true;
    }

private Q_SLOTS:
    // 20261127 ZJH 建现场那套的样子：一个拍照位四台相机，每台一段、每段两项测量，判定八项都设上下限；
    // 生产跑出一拍，生产画面下面那张八行的测量表才出来
    void initTestCase() {
        QVERIFY(m_tmp.isValid());
        applyTheme(*qApp);
        FakePlc::instance().clear();
        m_pCtrl = std::make_unique<AppController>(m_tmp.filePath("data"), nullptr, true);
        m_pWindow = std::make_unique<MainWindow>(*m_pCtrl);
        m_pWindow->resize(1920, 1080);
        m_pWindow->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_pWindow.get()));
        QString strErr;
        QVERIFY2(m_pCtrl->newProject("四相机", "品种1", {{"工位1", 4}}, strErr), qPrintable(strErr));
        m_nShot = m_pCtrl->currentShotId();
        QList<int> listCameras;  // 20261127 ZJH 四台相机
        for (const Camera& camera : m_pCtrl->doc()->project.listCameras) {
            listCameras << camera.nId;
        }
        QCOMPARE(listCameras.size(), 4);
        QVERIFY2(m_pCtrl->setShotCameras(listCameras, strErr), qPrintable(strErr));
        QList<int> listFakes;  // 20261127 ZJH 八项测量
        QVERIFY2(
            m_pCtrl->session().execute(
                "分四段",
                [&](Document& doc, QString& e) {
                    int nAfter = findShot(doc.project, m_nShot)->listTools[0].nId;  // 20261127 ZJH 接在谁后面
                    for (int nSeg = 0; nSeg < 4; ++nSeg) {
                        // 20261127 ZJH 第一段用拍照位自带的图像源，后面每段先加一个图像源
                        const int nSource = nSeg == 0 ? nAfter
                                                      : insertTool(doc, m_nShot, nAfter, "source",
                                                                   QStringLiteral("图像源%1").arg(nSeg + 1), e);
                        if (nSource <= 0 ||
                            !setToolParams(doc, 1, nSource,
                                           JsonNode::object({{"camera", JsonNode::number(listCameras[nSeg])}}), e)) {
                            return false;
                        }
                        nAfter = nSource;
                        for (const char* pSide : {"上边", "左边"}) {
                            nAfter =
                                insertTool(doc, m_nShot, nAfter, "fake",
                                           QStringLiteral("位置%1%2").arg(nSeg + 1).arg(QString::fromUtf8(pSide)), e);
                            if (nAfter <= 0 || !setToolParams(doc, 1, nAfter,
                                                              JsonNode::object({{"value", JsonNode::number(0.08)},
                                                                                {"unit", JsonNode::string("mm")}}),
                                                              e)) {
                                return false;
                            }
                            listFakes << nAfter;
                        }
                    }
                    return true;
                },
                strErr),
            qPrintable(strErr));
        QCOMPARE(listFakes.size(), 8);
        m_pCtrl->gotoStep(QStringLiteral("判定"));
        QCOMPARE(m_pCtrl->currentTool()->strType, QStringLiteral("judge"));
        std::vector<JsonMember> listLimits;  // 20261127 ZJH 八项的上下限
        for (const int nFake : std::as_const(listFakes)) {
            listLimits.push_back({QStringLiteral("%1.value").arg(nFake),
                                  JsonNode::object({{"lo", JsonNode::number(0.02)}, {"hi", JsonNode::number(0.16)}})});
        }
        QVERIFY2(m_pCtrl->setParam(m_pCtrl->currentToolId(), "limits", JsonNode::object(std::move(listLimits)), strErr),
                 qPrintable(strErr));
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Production, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        QTRY_VERIFY_WITH_TIMEOUT(m_pCtrl->lastOutput(m_nShot) != nullptr, 5000);
        m_pCtrl->stop();
        QCoreApplication::processEvents();
        auto* pMeasure = m_pWindow->findChild<QWidget*>(
            QStringLiteral("measureTable_%1").arg(m_pCtrl->doc()->project.listStations.first().nId));
        QVERIFY(pMeasure && pMeasure->isVisible());
        QVERIFY(m_pWindow->findChild<QWidget*>(QStringLiteral("tileCanvas_%1_4").arg(m_nShot)));
    }

    void screens_data() {
        QTest::addColumn<int>("nCase");
        for (int i = 0; i < int(std::size(s_arrScreens)); ++i) {
            QTest::newRow(s_arrScreens[i].pName) << i;
        }
    }

    // 20261127 ZJH 每种屏幕：生产、调机各页窗口都不比屏幕大，控件都露全
    void screens() {
        QFETCH(int, nCase);
        checkAllPages(s_arrScreens[nCase]);
    }

    // 20261127 ZJH 窗口不靠里面的东西撑大：系统能把它缩到验收里的最小窗口，全屏就是屏幕那么大
    void windowNotForcedBigger() {
        QVERIFY2(m_pWindow->minimumWidth() <= 1024 && m_pWindow->minimumHeight() <= 700,
                 qPrintable(QStringLiteral("%1x%2").arg(m_pWindow->minimumWidth()).arg(m_pWindow->minimumHeight())));
    }

    // 20261128 ZJH 生产画面在宽屏上收过右栏、按图的比例收过图块以后，变回 1024×700 再展开右栏：
    // 四台相机两列，每块图都不比最小宽度窄（电脑上跑过：两列只差 107 像素、一块被挤掉）；控件都露全
    void productionTilesAt1024() {
        QString strErr;
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Production, strErr), qPrintable(strErr));
        auto* pToggle = m_pWindow->findChild<QPushButton*>(QStringLiteral("btnSideToggle"));
        auto* pSide = m_pWindow->findChild<QWidget*>(QStringLiteral("prodSide"));
        QVERIFY(pToggle && pSide);
        m_pWindow->resize(1920, 1080);
        QCoreApplication::processEvents();
        if (pSide->isVisible()) {
            QTest::mouseClick(pToggle, Qt::LeftButton);
        }
        QVERIFY(!pSide->isVisible());
        QTest::qWait(50);  // 20261128 ZJH 让图块按图的比例收一轮
        m_pWindow->resize(1024, 700);
        QCoreApplication::processEvents();
        QTest::mouseClick(pToggle, Qt::LeftButton);
        QVERIFY(pSide->isVisible());
        QTest::qWait(50);
        const auto leftOf = [this](int nCam) {
            const QString strName = nCam == 1 ? QStringLiteral("tileCanvas_%1").arg(m_nShot)
                                              : QStringLiteral("tileCanvas_%1_%2").arg(m_nShot).arg(nCam);
            auto* pCanvas = m_pWindow->findChild<QWidget*>(strName);
            return pCanvas ? pCanvas->mapTo(m_pWindow.get(), QPoint(0, 0)).x() : -1;
        };
        for (const auto& [nLeft, nRight] : {std::pair{1, 2}, std::pair{3, 4}}) {
            QVERIFY(leftOf(nLeft) >= 0 && leftOf(nRight) >= 0);
            QVERIFY2(leftOf(nRight) - leftOf(nLeft) >= 160,
                     qPrintable(QStringLiteral("相机%1、相机%2 两块图起点只差 %3")
                                    .arg(nLeft)
                                    .arg(nRight)
                                    .arg(leftOf(nRight) - leftOf(nLeft))));
        }
        checkPage(s_arrScreens[std::size(s_arrScreens) - 1], QStringLiteral("生产_收过右栏"));
    }

    // 20261128 ZJH PLC 指令清单在验收里写的最小窗口（docs/04：1024×700）上不出横向滚动条（待确认 F3）；
    // 不过时把这一页里最少要 300 宽以上的东西列出来，看是谁撑的
    void plcPageNoHScrollAt1024() {
        QString strErr;
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Setup, strErr), qPrintable(strErr));
        m_pCtrl->setView(AppController::View::PlcList);
        auto* pScroll = m_pWindow->findChild<QAbstractScrollArea*>(QStringLiteral("plcScroll"));
        QVERIFY(pScroll);
        m_pWindow->resize(1024, 700);
        QCoreApplication::processEvents();
        QStringList listWide;  // 20261128 ZJH 最少要 300 宽以上的
        for (QWidget* pWidget : pScroll->viewport()->findChildren<QWidget*>()) {
            if (pWidget->isVisible() && pWidget->minimumSizeHint().width() > 300) {
                listWide << QStringLiteral("%1[%2]=%3")
                                .arg(pWidget->objectName(), QString::fromLatin1(pWidget->metaObject()->className()))
                                .arg(pWidget->minimumSizeHint().width());
            }
        }
        // 20261128 ZJH 再列这一页每一行（布局里的每一项）最少要多宽；一行里是几个控件并排时列出各自多宽
        QWidget* pPage = qobject_cast<QScrollArea*>(pScroll)->widget();
        for (int i = 0; pPage && i < pPage->layout()->count(); ++i) {
            QLayoutItem* pItem = pPage->layout()->itemAt(i);
            QStringList listParts;
            if (QLayout* pRow = pItem->layout()) {
                for (int k = 0; k < pRow->count(); ++k) {
                    QWidget* pCell = pRow->itemAt(k)->widget();
                    listParts << QStringLiteral("%1=%2")
                                     .arg(pCell ? (pCell->objectName().isEmpty()
                                                       ? QString::fromLatin1(pCell->metaObject()->className())
                                                       : pCell->objectName())
                                                : QStringLiteral("·"))
                                     .arg(pRow->itemAt(k)->minimumSize().width());
                }
            }
            listWide << QStringLiteral(" | 行%1 %2 %3")
                            .arg(i)
                            .arg(pItem->minimumSize().width())
                            .arg(pItem->widget() ? pItem->widget()->objectName() : listParts.join(','));
        }
        QVERIFY2(pScroll->horizontalScrollBar()->maximum() == 0,
                 qPrintable(QStringLiteral("视口 %1 宽，要横着滚 %2：%3")
                                .arg(pScroll->viewport()->width())
                                .arg(pScroll->horizontalScrollBar()->maximum())
                                .arg(listWide.join(' '))));
        shot(QStringLiteral("fit_plc_1024x700"));
        m_pWindow->resize(1440, 860);
        m_pCtrl->setView(AppController::View::Tool);
    }

    // 20261127 ZJH PLC 指令清单：矮屏幕上往下滚着看，最下面的手动发指令滚得到；高屏幕上不出滚动条
    void plcPageScrolls() {
        QString strErr;
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Setup, strErr), qPrintable(strErr));
        m_pCtrl->setView(AppController::View::PlcList);
        auto* pScroll = m_pWindow->findChild<QAbstractScrollArea*>(QStringLiteral("plcScroll"));
        QVERIFY(pScroll);
        m_pWindow->resize(1280, 720);
        QCoreApplication::processEvents();
        QVERIFY(pScroll->verticalScrollBar()->maximum() > 0);
        // 20261127 ZJH 1280 宽（1920×1080 开 150% 缩放）工具库还展开着
        QVERIFY(!m_pWindow->findChild<ToolLibrary*>(QStringLiteral("toolLibrary"))->folded());
        auto* pNote = m_pWindow->findChild<QWidget*>(QStringLiteral("plcNote"));
        QVERIFY(pNote && pNote->isVisible());
        pScroll->verticalScrollBar()->setValue(pScroll->verticalScrollBar()->maximum());
        QCoreApplication::processEvents();
        // 20261127 ZJH 滚到底：最后那句说明上下都在滚动区里（左右不看：用例机上的字体宽，这个宽度下可能要横着滚）
        const QRect rectNote(pNote->mapTo(pScroll->viewport(), QPoint(0, 0)), pNote->size());
        QVERIFY2(rectNote.top() >= 0 && rectNote.bottom() < pScroll->viewport()->height(),
                 qPrintable(QStringLiteral("%1,%2 / %3")
                                .arg(rectNote.top())
                                .arg(rectNote.bottom())
                                .arg(pScroll->viewport()->height())));
        shot(QStringLiteral("fit_plc_bottom_1280x720"));
        m_pWindow->resize(1920, 1200);
        QCoreApplication::processEvents();
        QCOMPARE(pScroll->verticalScrollBar()->maximum(), 0);
        QCOMPARE(pScroll->horizontalScrollBar()->maximum(), 0);  // 20261127 ZJH 够宽时也不横着滚
        m_pCtrl->setView(AppController::View::Tool);
    }

    // 20261127 ZJH 窄屏幕上工具库自己收成窄边，变宽了自己展开；窄的时候人点开就由着人；人收的变宽了不动
    void libraryFoldsWhenNarrow() {
        QString strErr;
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Setup, strErr), qPrintable(strErr));
        auto* pLibrary = m_pWindow->findChild<ToolLibrary*>(QStringLiteral("toolLibrary"));
        auto* pFold = m_pWindow->findChild<QPushButton*>(QStringLiteral("libFold"));
        QVERIFY(pLibrary && pFold);
        m_pWindow->resize(1440, 860);
        QCoreApplication::processEvents();
        QVERIFY(!pLibrary->folded());
        m_pWindow->resize(1024, 700);
        QCoreApplication::processEvents();
        QVERIFY(pLibrary->folded());
        // 20261127 ZJH 窄的时候人点开：开着，再变窄一点也不抢着收
        QTest::mouseClick(pFold, Qt::LeftButton);
        QVERIFY(!pLibrary->folded());
        m_pWindow->resize(1000, 700);
        QCoreApplication::processEvents();
        QVERIFY(!pLibrary->folded());
        m_pWindow->resize(1440, 860);
        QCoreApplication::processEvents();
        QVERIFY(!pLibrary->folded());
        // 20261127 ZJH 软件收的，变宽了软件展开
        m_pWindow->resize(1024, 700);
        QCoreApplication::processEvents();
        QVERIFY(pLibrary->folded());
        m_pWindow->resize(1440, 860);
        QCoreApplication::processEvents();
        QVERIFY(!pLibrary->folded());
        // 20261127 ZJH 人在宽屏幕上收的：变窄、再变宽都还收着
        QTest::mouseClick(pFold, Qt::LeftButton);
        QVERIFY(pLibrary->folded());
        m_pWindow->resize(1024, 700);
        QCoreApplication::processEvents();
        m_pWindow->resize(1440, 860);
        QCoreApplication::processEvents();
        QVERIFY(pLibrary->folded());
        QTest::mouseClick(pFold, Qt::LeftButton);
        QVERIFY(!pLibrary->folded());
    }

    // 20261128 ZJH 系统设置小框：几种屏幕（含 1024 宽、1080 高）上整个框在主窗口里面，里面有名字的控件都露全
    // （放不下的在能滚的一块里），每一页都不横着滚
    void settingsDialogFits() {
        const QSize arrSizes[] = {QSize(1024, 1080), QSize(1024, 700), QSize(1280, 720), QSize(1920, 1080)};
        for (const QSize& size : arrSizes) {
            m_pWindow->resize(size);
            QCoreApplication::processEvents();
            QTest::mouseClick(m_pWindow->findChild<QAbstractButton*>(QStringLiteral("btnSystemSettings")),
                              Qt::LeftButton);
            QWidget* pDlg = nullptr;  // 20261128 ZJH 开出来的系统设置
            QTRY_VERIFY_WITH_TIMEOUT(
                (pDlg = m_pWindow->findChild<QWidget*>(QStringLiteral("systemSettingsDialog"))) && pDlg->isVisible(),
                3000);
            const QString strWhere = QStringLiteral("%1x%2").arg(size.width()).arg(size.height());
            auto* pTabs = pDlg->findChild<QTabWidget*>(QStringLiteral("sysTabs"));
            QVERIFY(pTabs);
            QCOMPARE(pTabs->count(), 4);  // 20261128 ZJH 存图和记录、通信、平台类型、标定
            for (int nPage = 0; nPage < pTabs->count(); ++nPage) {
                pTabs->setCurrentIndex(nPage);
                QCoreApplication::processEvents();
                // 20261128 ZJH 整个框（连系统标题栏）在主窗口里面
                QVERIFY2(m_pWindow->geometry().contains(pDlg->frameGeometry()),
                         qPrintable(QStringLiteral("%1 第 %2 页：框 %3,%4 %5x%6 伸出了窗口")
                                        .arg(strWhere)
                                        .arg(nPage)
                                        .arg(pDlg->frameGeometry().x())
                                        .arg(pDlg->frameGeometry().y())
                                        .arg(pDlg->frameGeometry().width())
                                        .arg(pDlg->frameGeometry().height())));
                const QStringList listCut = cutOff(pDlg);
                QVERIFY2(listCut.isEmpty(),
                         qPrintable(
                             QStringLiteral("%1 第 %2 页没露全：%3").arg(strWhere).arg(nPage).arg(listCut.join(' '))));
                // 20261128 ZJH 这一页不横着滚（标定页是借的调机那一页，自己带滚动区，不看）
                if (auto* pScroll = qobject_cast<QAbstractScrollArea*>(pTabs->currentWidget())) {
                    QCOMPARE(pScroll->horizontalScrollBar()->maximum(), 0);
                }
                const QString strDir = qEnvironmentVariable("GW_UI_SHOTS");
                if (!strDir.isEmpty()) {
                    QDir().mkpath(strDir);
                    pDlg->grab().save(QStringLiteral("%1/settings_%2_%3.png").arg(strDir, strWhere).arg(nPage));
                }
            }
            QTest::mouseClick(pDlg->findChild<QAbstractButton*>(QStringLiteral("btnSysClose")), Qt::LeftButton);
            QTRY_VERIFY_WITH_TIMEOUT(!m_pWindow->findChild<QWidget*>(QStringLiteral("systemSettingsDialog")), 3000);
        }
        m_pWindow->resize(1440, 860);
    }

    // 20261127 ZJH 现场方案：设 GW_FIT_DATA=<数据根>（里面有 projects、app-state.json）时拷一份打开，各种屏幕照样过一遍
    void realProject() {
        const QString strData = qEnvironmentVariable("GW_FIT_DATA");
        if (strData.isEmpty()) {
            QSKIP("没设 GW_FIT_DATA");
        }
        const QString strRoot = m_tmp.filePath("real");
        QVERIFY(copyDir(strData + QStringLiteral("/projects"), strRoot + QStringLiteral("/projects")));
        QVERIFY(QFile::copy(strData + QStringLiteral("/app-state.json"), strRoot + QStringLiteral("/app-state.json")));
        m_pWindow.reset();
        m_pCtrl = std::make_unique<AppController>(strRoot);
        QString strErr;
        QVERIFY2(m_pCtrl->openLastProject(strErr), qPrintable(strErr));
        m_pWindow = std::make_unique<MainWindow>(*m_pCtrl);
        m_pWindow->resize(1920, 1080);
        m_pWindow->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_pWindow.get()));
        // 20261127 ZJH 跑出一拍让测量表出来；现场方案的相机这台机器上不一定取得到图，取不到就照没结果的样子过
        if (m_pCtrl->setMode(AppController::Mode::Production, strErr) && m_pCtrl->start(strErr)) {
            QTest::qWait(3000);
            m_pCtrl->stop();
        }
        for (const ScreenCase& screen : s_arrScreens) {
            checkAllPages(screen);
            if (QTest::currentTestFailed()) {
                return;
            }
        }
    }
};

QTEST_MAIN(TstUiFit)
#include "tst_ui_fit.moc"
