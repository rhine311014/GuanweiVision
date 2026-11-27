// 20261119 ZJH 观微主程序入口：装日志和崩溃记录，打开上次的方案，全屏显示
#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QPointer>
#include <QSettings>
#include <QThread>
#include <QTimer>

#include "AppController.h"
#include "MainWindow.h"
#include "SplashScreen.h"
#include "Theme.h"
#include "gw/core/CrashHandler.h"
#include "gw/core/Log.h"
#include "gw/core/Paths.h"
#include "gw/tools/Builtin.h"

namespace {

// 20261127 ZJH 开软件分几步（启动画面上一步一步走）：查 HALCON、登记工具读用户、打开方案、准备界面
constexpr int s_nBootStages = 4;

// 20261127 ZJH 开机查 HALCON 放到另一条线程去等，界面线程接着转：启动画面照常动；许可查不到要等到时限（缺省 30 秒）时，
// 画面上写着已经等了多久、最多等多久。查的活没多没少，结果 HALCON 那边只查一次、自己记着，后面再问就是现成的
// 参数: splash - 启动画面（等得久时往上补一句）
void probeHalconKeepingUiAlive(gw::SplashScreen& splash) {
    // 20261127 ZJH 本版本没带 HALCON：没什么可等的
    if (!gw::toolsHaveHalcon()) {
        return;
    }
    QEventLoop loop;  // 20261127 ZJH 等的时候界面线程转这个
    QThread* pThread = QThread::create([] {
        // 20261127 ZJH 异常不能从线程里穿出去（会直接结束进程）：接住；没查成的话，后面界面线程再问时照原样查、照原样报
        try {
            QString strIgnored;
            gw::halconRuntimeOk(strIgnored);
        } catch (...) {
            qCWarning(lcCore) << "开机查 HALCON 的线程里出了异常，回头在界面线程上再查";
        }
    });
    QObject::connect(pThread, &QThread::finished, &loop, &QEventLoop::quit);
    QElapsedTimer timerWaited;  // 20261127 ZJH 已经等了多久
    timerWaited.start();
    QTimer timerNote;  // 20261127 ZJH 等过 3 秒开始写“已等几秒”（许可在的话一两秒就回，不用写）
    timerNote.setInterval(500);
    QObject::connect(&timerNote, &QTimer::timeout, &splash, [&splash, &timerWaited] {
        const qint64 nSeconds = timerWaited.elapsed() / 1000;
        if (nSeconds >= 3) {
            splash.setWaitNote(QStringLiteral("已等 %1 秒，最多等 %2 秒")
                                   .arg(nSeconds)
                                   .arg((gw::halconProbeTimeoutMs() + 999) / 1000));
        }
    });
    timerNote.start();
    pThread->start();
    // 20261127 ZJH 这时候控制器、主窗口都还没建，事件循环里只有启动画面；鼠标键盘的事件先不处理
    loop.exec(QEventLoop::ExcludeUserInputEvents);
    pThread->wait();  // 20261127 ZJH 线程已经干完（上面等的就是它），这里只是收掉
    delete pThread;
    splash.setWaitNote(QString());
}

// 20261119 ZJH 开软件、跑事件循环；返回时窗口、控制器、应用对象都已经收掉
// 参数: --data <目录> 指定数据根（缺省程序目录）
// 返回: 事件循环退出码
int runApp(int argc, char* argv[]) {
    QApplication app(argc, argv);  // 20261119 ZJH Widgets 应用对象，必须先于任何窗口创建
    QApplication::setApplicationName(QStringLiteral("Guanwei"));

    QCommandLineParser parser;  // 20261119 ZJH 解析 --data
    const QCommandLineOption optData(QStringLiteral("data"), QStringLiteral("数据根目录"), QStringLiteral("目录"));
    parser.addOption(optData);
    // 20261124 ZJH 崩了自己重开时带上，开起来说一声
    const QCommandLineOption optAfterCrash(QStringLiteral("after-crash"), QStringLiteral("上次崩了，自动重开的"));
    parser.addOption(optAfterCrash);
    parser.process(app);
    const QString strDataRoot = parser.isSet(optData) ? parser.value(optData) : gw::defaultDataRoot();

    gw::LogConfig cfgLog;  // 20261119 ZJH 日志写到 <数据根>/logs
    cfgLog.strDir = gw::logsDir(strDataRoot);
    cfgLog.strFilePrefix = QStringLiteral("guanwei");
    cfgLog.bConsole = false;
    cfgLog.eMinLevel = QtInfoMsg;
    gw::installLogHandler(cfgLog);
    gw::installCrashHandler(gw::logsDir(strDataRoot));
    qCInfo(lcCore).noquote() << "观微" << GW_VERSION_STRING << "启动，数据根" << QDir::toNativeSeparators(strDataRoot)
                             << (parser.isSet(optAfterCrash) ? "（上次崩了，自动重开）" : "");
    // 20261124 ZJH 崩了自己重开：安装包里勾的（写在注册表，缺省开）；开了不到 1 分钟就崩的不重开（docs/08 问题 9）
    const QSettings settingsInstall(QStringLiteral("HKEY_LOCAL_MACHINE\\SOFTWARE\\Guanwei"), QSettings::NativeFormat);
    if (settingsInstall.value(QStringLiteral("RestartOnCrash"), 1).toInt() != 0) {
        QStringList listRestartArgs{QStringLiteral("--after-crash")};
        if (parser.isSet(optData)) {
            listRestartArgs << QStringLiteral("--data") << strDataRoot;
        }
        gw::setRestartOnCrash(listRestartArgs, 60);
    }

    gw::applyTheme(app);
    // 20261127 ZJH 启动画面：先出来，下面几步干到哪写到哪。它自己不加等待（用时记在日志里），主窗口一出来就淡出
    QElapsedTimer timerBoot;  // 20261127 ZJH 每一步用了多久
    timerBoot.start();
    const QPointer<gw::SplashScreen> pSplash = new gw::SplashScreen(QStringLiteral(GW_VERSION_STRING));
    pSplash->show();
    pSplash->setStage(1, s_nBootStages, QStringLiteral("正在检查 HALCON"), gw::SplashScreen::StageMode::LoopRuns);
    // 20261127 ZJH 让卡片先画出来（没带 HALCON 的版本下面不转事件循环）；这时候别的东西都还没建，转一下没有副作用
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    const qint64 nMsSplash = timerBoot.restart();
    probeHalconKeepingUiAlive(*pSplash);
    const qint64 nMsHalcon = timerBoot.restart();
    pSplash->setStage(2, s_nBootStages, QStringLiteral("正在登记工具、读用户"));
    gw::AppController controller(strDataRoot);
    // 20261126 ZJH 老版本的数据在 %ProgramData%/Guanwei：第一次开机复制到软件目录（老的不删，只搬一次）
    QStringList listCopied, listAdoptWarnings;
    controller.adoptOldData(gw::legacyDataRoot(), listCopied, listAdoptWarnings);
    const qint64 nMsTools = timerBoot.restart();
    pSplash->setStage(3, s_nBootStages, QStringLiteral("正在打开方案"));
    QString strErr;
    controller.openLastProject(strErr);  // 20261119 ZJH 打不开就停在欢迎页（列出 projects 下的方案、写原因）
    const qint64 nMsProject = timerBoot.restart();
    pSplash->setStage(4, s_nBootStages, QStringLiteral("正在准备界面"));
    gw::MainWindow mainWindow(controller);
    // 20261126 ZJH 复制过来了：说一声（没复制成的 adoptOldData 自己报警）
    if (!listCopied.isEmpty()) {
        mainWindow.showToast(
            QStringLiteral("老数据已复制到软件目录：%1（原来的还在 %2）")
                .arg(listCopied.join(QStringLiteral("、")), QDir::toNativeSeparators(gw::legacyDataRoot())));
    }
    if (!strErr.isEmpty()) {
        mainWindow.setOpenError(strErr);  // 20261125 ZJH 原因一直写在欢迎页上（提示条几秒就没了）
        mainWindow.showToast(strErr);
    }
    // 20261124 ZJH 崩了重开的：报警，开机自动开始生产就不开
    if (parser.isSet(optAfterCrash)) {
        controller.noteRestartedAfterCrash(gw::logsDir(strDataRoot));
    }
    mainWindow.showFullScreen();  // 20261119 ZJH 打开即全屏（硬规则 1）
    pSplash->finish();            // 20261127 ZJH 主窗口出来了：启动画面盖在上面淡出（不等它，主窗口已经能用）
    qCInfo(lcCore).noquote()
        << QStringLiteral("开机用时：启动画面 %1 毫秒、查 HALCON %2、登记工具读用户 %3、打开方案 %4、准备界面 %5")
               .arg(nMsSplash)
               .arg(nMsHalcon)
               .arg(nMsTools)
               .arg(nMsProject)
               .arg(timerBoot.elapsed());
    // 20261124 ZJH 方案里勾了开机自动开始生产：窗口出来后开始（打开时有报警就不开，报警说清）
    QTimer::singleShot(0, &controller, [&controller] { controller.autoStartAfterLaunch(); });
    const int nRet = app.exec();
    delete pSplash.data();  // 20261127 ZJH 一般早就淡完自己删了；刚开就退的话还在，这里收掉
    qCInfo(lcCore) << "观微退出，退出码" << nRet;
    return nRet;
}

}  // namespace

// 20261119 ZJH 程序入口
// 返回: 事件循环退出码
int main(int argc, char* argv[]) {
    const int nRet = runApp(argc, argv);  // 20261127 ZJH 窗口、控制器在这里面收掉（该存的都存了）
    // 20261127 ZJH 开机查 HALCON 时到时没回话（待确认 260 ②）：那条线程还卡在 HALCON 里，正常收尾可能被它卡住、
    // 进程退不掉，这时直接结束进程；自检正常时这一句什么也不做
    gw::hardExitIfHalconProbeStuck(nRet);
    return nRet;  // 20261127 ZJH 照常退出
}
