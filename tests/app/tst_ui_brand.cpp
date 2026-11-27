// 20261127 ZJH 品牌图标和启动画面：窗口图标各尺寸都有原图、程序画的标记和图稿是同一张；启动画面写版本号、
// 一步一步报进度、主窗口出来就淡出不拖时间；顶栏左上角的图标（只有图标、不写字）、欢迎页、关于框上有图标；
// guanwei.exe 带图标和版本信息
#include <QtTest>

#include <QAbstractButton>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QPointer>

#include "AppController.h"
#include "Brand.h"
#include "Dialogs.h"
#include "MainWindow.h"
#include "SplashScreen.h"
#include "Theme.h"

#ifdef Q_OS_WIN
#include <windows.h>
// 20261127 ZJH windows.h 之后再包含（工程里定了 WIN32_LEAN_AND_MEAN，这两个不会自己带进来）
#include <shellapi.h>
#include <winver.h>
#endif

using namespace gw;

class TstUiBrand : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_tmp;  // 20261127 ZJH 临时数据根

    // 20261127 ZJH 设了 GW_UI_SHOTS 时把图存下来看
    static void keep(const QImage& image, const QString& strName) {
        const QString strDir = qEnvironmentVariable("GW_UI_SHOTS");
        if (strDir.isEmpty()) {
            return;
        }
        QDir().mkpath(strDir);
        image.save(QStringLiteral("%1/brand_%2.png").arg(strDir, strName));
    }

    // 20261127 ZJH 把标记按某个进度画到一张透明底的图上
    static QImage markAt(double dProgress, int nSize = 256) {
        QImage image(nSize, nSize, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        paintBrandMark(painter, QRectF(0, 0, nSize, nSize), dProgress);
        return image;
    }

    // 20261127 ZJH 图上不透明的点有多少
    static int inkCount(const QImage& image) {
        int nCount = 0;
        for (int nY = 0; nY < image.height(); ++nY) {
            for (int nX = 0; nX < image.width(); ++nX) {
                nCount += qAlpha(image.pixel(nX, nY)) > 32 ? 1 : 0;
            }
        }
        return nCount;
    }

    // 20261127 ZJH 是不是标记中间那个绿（#40d68c 上下差一点都算）
    static bool isGreen(QRgb rgb) {
        return qAbs(qRed(rgb) - 0x40) < 24 && qAbs(qGreen(rgb) - 0xd6) < 24 && qAbs(qBlue(rgb) - 0x8c) < 24 &&
               qAlpha(rgb) > 230;
    }

private Q_SLOTS:
    void initTestCase() {
        QVERIFY(m_tmp.isValid());
        applyTheme(*qApp);
    }

    // 20261127 ZJH 窗口图标：applyTheme 之后应用就有图标；9 个尺寸都是原图（不是放大缩小出来的），中间是绿的、四角透明
    void iconHasEverySize() {
        QVERIFY(!QApplication::windowIcon().isNull());
        const QIcon icon = brandIcon();
        QVERIFY(!icon.isNull());
        const QList<QSize> listSizes = icon.availableSizes();
        QCOMPARE(brandIconSizes(), (QList<int>{16, 20, 24, 32, 40, 48, 64, 128, 256}));
        for (const int nSize : brandIconSizes()) {
            QVERIFY2(listSizes.contains(QSize(nSize, nSize)), qPrintable(QString::number(nSize)));
            const QImage image(QStringLiteral(":/brand/guanwei_%1.png").arg(nSize));
            QCOMPARE(image.size(), QSize(nSize, nSize));
            QVERIFY2(isGreen(image.pixel(nSize / 2, nSize / 2)), qPrintable(QString::number(nSize)));
            QCOMPARE(qAlpha(image.pixel(0, 0)), 0);
            QCOMPARE(qAlpha(image.pixel(nSize - 1, nSize - 1)), 0);
        }
    }

    // 20261127 ZJH 程序画的整个图标和图稿出的 256 PNG 是同一张图（防以后只改了一边）：
    // 逐点比，平均差很小，差得多的点（边缘抗锯齿之外的）几乎没有
    void paintedIconMatchesArt() {
        QImage imagePainted(256, 256, QImage::Format_ARGB32_Premultiplied);
        imagePainted.fill(Qt::transparent);
        {
            QPainter painter(&imagePainted);
            paintBrandIcon(painter, QRectF(0, 0, 256, 256));
        }
        keep(imagePainted, QStringLiteral("icon_painted"));
        const QImage imageArt =
            QImage(QStringLiteral(":/brand/guanwei_256.png")).convertToFormat(QImage::Format_ARGB32_Premultiplied);
        QCOMPARE(imageArt.size(), imagePainted.size());
        double dSum = 0;  // 20261127 ZJH 各通道差的总和
        int nFar = 0;     // 20261127 ZJH 差得多的点
        for (int nY = 0; nY < 256; ++nY) {
            for (int nX = 0; nX < 256; ++nX) {
                const QRgb a = imagePainted.pixel(nX, nY);
                const QRgb b = imageArt.pixel(nX, nY);
                const int nDiff = qMax(qMax(qAbs(qRed(a) - qRed(b)), qAbs(qGreen(a) - qGreen(b))),
                                       qMax(qAbs(qBlue(a) - qBlue(b)), qAbs(qAlpha(a) - qAlpha(b))));
                dSum += nDiff;
                nFar += nDiff > 64 ? 1 : 0;
            }
        }
        const double dMean = dSum / (256.0 * 256.0);
        qInfo().noquote()
            << QStringLiteral("程序画的和图稿：平均差 %1，差得多的点 %2 个").arg(dMean, 0, 'f', 2).arg(nFar);
        QVERIFY2(dMean < 3.0, qPrintable(QString::number(dMean)));
        QVERIFY2(nFar < 256 * 256 / 200, qPrintable(QString::number(nFar)));  // 20261127 ZJH 不到千分之五
    }

    // 20261127 ZJH 标记一笔一笔画出来：0 什么都没有；画到一半只有蓝的圈、中间还没亮；画完中间是绿的；越画越多不回头
    void markDrawsInOrder() {
        QCOMPARE(inkCount(markAt(0.0)), 0);
        const QImage imageHalf = markAt(0.5);
        QVERIFY(inkCount(imageHalf) > 0);
        QCOMPARE(qAlpha(imageHalf.pixel(128, 128)), 0);  // 20261127 ZJH 中间的像素还没亮
        const QImage imageDone = markAt(1.0);
        QVERIFY(isGreen(imageDone.pixel(128, 128)));
        QVERIFY(qAlpha(imageDone.pixel(128, 56)) > 230);   // 20261127 ZJH 圈的正上方有线
        QVERIFY(qAlpha(imageDone.pixel(190, 128)) > 230);  // 20261127 ZJH 横在
        QCOMPARE(qAlpha(imageDone.pixel(196, 100)), 0);    // 20261127 ZJH 右上的开口是空的
        int nLast = 0;
        for (const double dAt : {0.1, 0.3, 0.6, 0.7, 0.8}) {
            const int nInk = inkCount(markAt(dAt));
            QVERIFY2(nInk >= nLast, qPrintable(QString::number(dAt)));
            nLast = nInk;
        }
        // 20261127 ZJH 超出范围的按 0、1 算
        QCOMPARE(inkCount(markAt(-1.0)), 0);
        QCOMPARE(markAt(5.0), imageDone);
        // 20261127 ZJH 画成图：边长按屏幕缩放放大，高分屏上不糊
        const QPixmap pixmap = brandMarkPixmap(100, 1.5);
        QCOMPARE(pixmap.size(), QSize(150, 150));
        QCOMPARE(pixmap.devicePixelRatio(), 1.5);
    }

    // 20261127 ZJH 启动画面：写着版本号；没有标题栏、不抢焦点、鼠标键盘穿过去、不置顶
    void splashShowsVersion() {
        SplashScreen splash(QStringLiteral(GW_VERSION_STRING));
        QVERIFY2(splash.versionText().contains(QStringLiteral(GW_VERSION_STRING)), qPrintable(splash.versionText()));
        QVERIFY(splash.windowFlags().testFlag(Qt::FramelessWindowHint));
        QVERIFY(splash.windowFlags().testFlag(Qt::WindowTransparentForInput));
        QVERIFY(splash.windowFlags().testFlag(Qt::WindowDoesNotAcceptFocus));
        QVERIFY(!splash.windowFlags().testFlag(Qt::WindowStaysOnTopHint));
        QVERIFY(!splash.toolTip().isEmpty());
        QCOMPARE(splash.stage(), 0);
        QCOMPARE(splash.shownProgress(), 0.0);
        QCOMPARE(splash.markProgress(), 0.0);              // 20261127 ZJH 还没开始：图标没画
        splash.setAttribute(Qt::WA_DeleteOnClose, false);  // 20261127 ZJH 这一条里它在栈上，不能自己删
    }

    // 20261127 ZJH 界面线程还转的那一步：图标一笔一笔画出来，进度条往前蹭、蹭不过这一步；等得久了补一句
    void splashAnimatesWhileLoopRuns() {
        SplashScreen splash(QStringLiteral(GW_VERSION_STRING));
        splash.setAttribute(Qt::WA_DeleteOnClose, false);
        splash.show();
        splash.setStage(1, 4, QStringLiteral("正在检查 HALCON"), SplashScreen::StageMode::LoopRuns);
        QCOMPARE(splash.stage(), 1);
        QCOMPARE(splash.stageCount(), 4);
        QCOMPARE(splash.stageText(), QStringLiteral("正在检查 HALCON"));
        QVERIFY(splash.markProgress() < 1.0);  // 20261127 ZJH 刚开始画
        QTRY_VERIFY_WITH_TIMEOUT(splash.markProgress() >= 1.0, 3000);
        keep(splash.grab().toImage(), QStringLiteral("splash_stage1"));
        const double dAfterIntro = splash.shownProgress();
        QVERIFY2(dAfterIntro > 0.0 && dAfterIntro < 0.25, qPrintable(QString::number(dAfterIntro)));
        QTest::qWait(300);
        QVERIFY(splash.shownProgress() >= dAfterIntro);  // 20261127 ZJH 只增不减
        QVERIFY(splash.shownProgress() < 0.25);          // 20261127 ZJH 没干完不进下一步
        splash.setWaitNote(QStringLiteral("已等 5 秒，最多等 30 秒"));
        QCOMPARE(splash.waitNote(), QStringLiteral("已等 5 秒，最多等 30 秒"));
        keep(splash.grab().toImage(), QStringLiteral("splash_waiting"));
        // 20261127 ZJH 进下一步：补的那一句不带过去
        splash.setStage(2, 4, QStringLiteral("正在登记工具、读用户"));
        QVERIFY(splash.waitNote().isEmpty());
        QVERIFY(splash.shownProgress() >= 0.25);
    }

    // 20261127 ZJH 界面线程要被占住的那一步：进这一步时图标就是完整的、进度条到前面几步干完的地方；
    // 步号不对的、往回走的不理
    void splashBlockingStages() {
        SplashScreen splash(QStringLiteral(GW_VERSION_STRING));
        splash.setAttribute(Qt::WA_DeleteOnClose, false);
        splash.show();
        splash.setStage(3, 4, QStringLiteral("正在打开方案"));
        QCOMPARE(splash.markProgress(), 1.0);
        QCOMPARE(splash.shownProgress(), 0.5);
        // 20261127 ZJH 不转事件循环，画面上也已经是这一步了：图标在、进度条到一半
        const QImage image = splash.grab().toImage();
        keep(image, QStringLiteral("splash_stage3"));
        const double dScale = image.width() / 520.0;                                   // 20261127 ZJH 屏幕缩放
        QVERIFY(isGreen(image.pixel(qRound(260 * dScale), qRound(104 * dScale))));     // 20261127 ZJH 图标中间的像素
        const QRgb rgbDone = image.pixel(qRound(150 * dScale), qRound(280 * dScale));  // 20261127 ZJH 进度条左半
        const QRgb rgbTodo = image.pixel(qRound(400 * dScale), qRound(280 * dScale));  // 20261127 ZJH 进度条右半
        QVERIFY2(qBlue(rgbDone) > 180 && qBlue(rgbTodo) < 100,
                 qPrintable(QStringLiteral("%1 %2").arg(qBlue(rgbDone)).arg(qBlue(rgbTodo))));
        for (const auto& [nStep, nTotal] : {std::pair{0, 4}, std::pair{5, 4}, std::pair{2, 4}, std::pair{1, 0}}) {
            splash.setStage(nStep, nTotal, QStringLiteral("不该出现"));
            QCOMPARE(splash.stage(), 3);
            QCOMPARE(splash.stageText(), QStringLiteral("正在打开方案"));
        }
        splash.setStage(4, 4, QStringLiteral("正在准备界面"));
        QCOMPARE(splash.shownProgress(), 0.75);
    }

    // 20261127 ZJH 主窗口出来了：finish() 立刻返回（不拖开机时间），进度走满，淡完自己关掉、删掉；再调、再进步都不理
    void splashFinishDoesNotWait() {
        QPointer<SplashScreen> pSplash = new SplashScreen(QStringLiteral(GW_VERSION_STRING));
        pSplash->show();
        pSplash->setStage(4, 4, QStringLiteral("正在准备界面"));
        QElapsedTimer timer;
        timer.start();
        pSplash->finish();
        const qint64 nMs = timer.elapsed();
        QVERIFY2(nMs < 100, qPrintable(QString::number(nMs)));  // 20261127 ZJH 不等淡出
        QVERIFY(pSplash);
        QVERIFY(pSplash->isFinishing());
        QCOMPARE(pSplash->shownProgress(), 1.0);
        pSplash->finish();  // 20261127 ZJH 再调一次：不理
        pSplash->setStage(4, 4, QStringLiteral("不该出现"));
        QCOMPARE(pSplash->stageText(), QStringLiteral("正在准备界面"));
        QTRY_VERIFY_WITH_TIMEOUT(pSplash.isNull(), SplashScreen::fadeOutMs() + 3000);
    }

    // 20261127 ZJH 软件里看得到图标：顶栏左上角的图标（只有图标、不写字，24 像素）、欢迎页正中、关于框最上面
    void logoInTheWindow() {
        AppController ctrl(m_tmp.filePath(QStringLiteral("logo")));
        QString strErr;
        ctrl.openLastProject(strErr);  // 20261127 ZJH 没有方案：停在欢迎页
        MainWindow window(ctrl);
        window.resize(1440, 860);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto* pAppName = window.findChild<QAbstractButton*>(QStringLiteral("appName"));
        QVERIFY(pAppName);
        QVERIFY(!pAppName->icon().isNull());
        QVERIFY(pAppName->text().isEmpty());            // 20261127 ZJH 左上角只留图标，不写字
        QCOMPARE(pAppName->iconSize(), QSize(24, 24));  // 20261127 ZJH 图标 24 像素
        QVERIFY(!pAppName->toolTip().isEmpty());
        auto* pLogo = window.findChild<QLabel*>(QStringLiteral("welcomeLogo"));
        QVERIFY(pLogo && pLogo->isVisible());
        QVERIFY(!pLogo->pixmap().isNull());
        QVERIFY(!pLogo->toolTip().isEmpty());
        keep(window.grab().toImage(), QStringLiteral("welcome"));
        // 20261127 ZJH 顶栏加了图标，1024 宽下还是放得下
        auto* pTopBar = window.findChild<QWidget*>(QStringLiteral("topBar"));
        QVERIFY(pTopBar);
        QVERIFY2(pTopBar->sizeHint().width() <= 1024, qPrintable(QString::number(pTopBar->sizeHint().width())));
        AboutDialog about(ctrl, &window);
        auto* pAboutLogo = about.findChild<QLabel*>(QStringLiteral("aboutLogo"));
        QVERIFY(pAboutLogo && !pAboutLogo->pixmap().isNull());
    }

    // 20261127 ZJH guanwei.exe 自己带图标和版本信息（资源管理器、文件属性里看到的），版本和软件里写的是同一个
    void exeHasIconAndVersion() {
#ifdef Q_OS_WIN
        const QString strExe = QDir(QStringLiteral(GW_BIN_DIR)).filePath(QStringLiteral("guanwei.exe"));
        QVERIFY2(QFileInfo::exists(strExe), qPrintable(strExe));
        const std::wstring wstrExe = QDir::toNativeSeparators(strExe).toStdWString();
        QVERIFY(ExtractIconExW(wstrExe.c_str(), -1, nullptr, nullptr, 0) >= 1);  // 20261127 ZJH -1：只数有几个图标
        DWORD nIgnored = 0;
        const DWORD nSize = GetFileVersionInfoSizeW(wstrExe.c_str(), &nIgnored);
        QVERIFY(nSize > 0);
        QByteArray baInfo(static_cast<qsizetype>(nSize), '\0');
        QVERIFY(GetFileVersionInfoW(wstrExe.c_str(), 0, nSize, baInfo.data()));
        VS_FIXEDFILEINFO* pFixed = nullptr;
        UINT nFixedLen = 0;
        QVERIFY(VerQueryValueW(baInfo.data(), L"\\", reinterpret_cast<LPVOID*>(&pFixed), &nFixedLen));
        QVERIFY(pFixed && nFixedLen >= sizeof(VS_FIXEDFILEINFO));
        const QString strVersion = QStringLiteral("%1.%2.%3")
                                       .arg(HIWORD(pFixed->dwFileVersionMS))
                                       .arg(LOWORD(pFixed->dwFileVersionMS))
                                       .arg(HIWORD(pFixed->dwFileVersionLS));
        QCOMPARE(strVersion, QStringLiteral(GW_VERSION_STRING));
#else
        QSKIP("只在 Windows 上有 exe 资源");
#endif
    }
};

QTEST_MAIN(TstUiBrand)
#include "tst_ui_brand.moc"
