// 20261119 ZJH 主窗口实现
#include "MainWindow.h"

#include <QApplication>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>

#include "AppController.h"
#include "Brand.h"
#include "Dialogs.h"
#include "ProductionView.h"
#include "SetupView.h"
#include "SystemSettings.h"
#include "gw/core/Paths.h"

namespace gw {

namespace {

constexpr int s_nBusySteps = 9;          // 20261120 ZJH 进度条总共几步（轮廓匹配训练报 9 步）
constexpr int s_nWindowMinWidth = 800;   // 20261127 ZJH 窗口最窄（比哪块屏幕都小；只防被缩成一个点）
constexpr int s_nWindowMinHeight = 500;  // 20261127 ZJH 窗口最矮

template <typename W>
W* named(W* pWidget, const QString& strName, const QString& strTip) {
    pWidget->setObjectName(strName);
    pWidget->setToolTip(strTip);
    return pWidget;
}

}  // namespace

MainWindow::MainWindow(AppController& controller, QWidget* pParent) : QWidget(pParent), m_ctrl(controller) {
    setWindowFlag(Qt::FramelessWindowHint);  // 20261119 ZJH 无系统标题栏
    qApp->installEventFilter(this);          // 20261124 ZJH 看有没有人动（不动太久退回操作员）
    setWindowTitle(QStringLiteral("观微"));
    setObjectName(QStringLiteral("mainWindow"));
    auto* pLayout = new QVBoxLayout(this);
    pLayout->setContentsMargins(0, 0, 0, 0);
    pLayout->setSpacing(0);
    // 20261127 ZJH 窗口多大由屏幕定，不由里面的东西定：缺省是各页（连没显示的页）里最高、最宽的那个撑着窗口，
    // 撑过屏幕时全屏的窗口比屏幕大，顶栏整条被挤到屏幕外面（1920×1080 上四相机方案要 1132 高）。
    // 这里不让布局去撑窗口，只留一个很小的下限；各页自己在小屏幕上放不下的地方用滚动
    pLayout->setSizeConstraint(QLayout::SetNoConstraint);
    setMinimumSize(s_nWindowMinWidth, s_nWindowMinHeight);
    pLayout->addWidget(buildTopBar());
    m_pStack = new QStackedWidget(this);
    m_pStack->setObjectName(QStringLiteral("mainStack"));
    m_pWelcome = buildWelcome();
    m_pSetup = new SetupView(m_ctrl, m_pStack);
    // 20261128 ZJH PLC 指令清单里点〔连接设置…〕：开系统设置翻到通信
    connect(m_pSetup, &SetupView::systemSettingsRequested, this, &MainWindow::openSystemSettings);
    m_pProduction = new ProductionView(m_ctrl, m_pStack);
    m_pStack->addWidget(m_pWelcome);
    m_pStack->addWidget(m_pSetup);
    m_pStack->addWidget(m_pProduction);
    pLayout->addWidget(m_pStack, 1);
    // 20261119 ZJH 提示条：浮在底部，几秒后消失
    m_pToast = named(new QLabel(this), QStringLiteral("toast"), QStringLiteral("提示"));
    m_pToast->setAlignment(Qt::AlignCenter);
    m_pToast->hide();
    m_pToastTimer = new QTimer(this);
    m_pToastTimer->setSingleShot(true);
    connect(m_pToastTimer, &QTimer::timeout, m_pToast, &QLabel::hide);
    connect(&m_ctrl, &AppController::changed, this, &MainWindow::refresh);
    connect(&m_ctrl, &AppController::productionUpdated, m_pProduction, &ProductionView::refreshResults);
    connect(m_pProduction, &ProductionView::lineStateChanged, this, &MainWindow::updateLineBadge);
    connect(&m_ctrl, &AppController::toast, this, &MainWindow::showToast);
    // 20261120 ZJH 进度框：训练时浮在窗口正中，写着做到哪一步、进度条按步骤走、秒数一直在跳（用户要求：免得现场以为卡死）
    m_pBusyBox = new QFrame(this);
    m_pBusyBox->setObjectName(QStringLiteral("busyBox"));
    m_pBusyBox->setToolTip(QStringLiteral("正在算，算完自己消失；这期间点不了别的"));
    auto* pBusyLayout = new QVBoxLayout(m_pBusyBox);
    pBusyLayout->setContentsMargins(18, 14, 18, 14);
    m_pBusyText = named(new QLabel(m_pBusyBox), QStringLiteral("busyText"), QStringLiteral("现在做到哪一步"));
    m_pBusyBar = named(new QProgressBar(m_pBusyBox), QStringLiteral("busyBar"),
                       QStringLiteral("按步骤走的进度；有的步骤要好几秒，看右边的秒数在走就是没卡死"));
    m_pBusyBar->setRange(0, s_nBusySteps);
    m_pBusyBar->setTextVisible(false);
    m_pBusyElapsed = named(new QLabel(m_pBusyBox), QStringLiteral("busyElapsed"), QStringLiteral("这次已经算了多少秒"));
    auto* pBusyRow = new QHBoxLayout();
    pBusyRow->addWidget(m_pBusyBar, 1);
    pBusyRow->addWidget(m_pBusyElapsed);
    pBusyLayout->addWidget(m_pBusyText);
    pBusyLayout->addLayout(pBusyRow);
    m_pBusyBox->hide();
    m_pBusyTimer = new QTimer(this);
    m_pBusyTimer->setInterval(100);
    connect(m_pBusyTimer, &QTimer::timeout, this, [this] {
        m_pBusyElapsed->setText(QStringLiteral("已用 %1 秒")
                                    .arg((QDateTime::currentMSecsSinceEpoch() - m_nBusyStartMs) / 1000.0, 0, 'f', 1));
    });
    connect(&m_ctrl, &AppController::busyStarted, this, &MainWindow::showBusy);
    connect(&m_ctrl, &AppController::busyStage, this, &MainWindow::updateBusyStage);
    connect(&m_ctrl, &AppController::busyFinished, this, &MainWindow::hideBusy);
    // 20261119 ZJH 撤销、重做快捷键
    auto* pUndo = new QShortcut(QKeySequence::Undo, this);
    pUndo->setContext(Qt::ApplicationShortcut);  // 20261119 ZJH 焦点在小控件上也能撤销
    connect(pUndo, &QShortcut::activated, this, [this] { m_ctrl.undo(); });
    auto* pRedo = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Y")), this);
    pRedo->setContext(Qt::ApplicationShortcut);
    connect(pRedo, &QShortcut::activated, this, [this] { m_ctrl.redo(); });
    refresh();
}

// 20261124 ZJH 有人动鼠标键盘
bool MainWindow::eventFilter(QObject* pWatched, QEvent* pEvent) {
    if (pEvent->type() == QEvent::MouseButtonPress || pEvent->type() == QEvent::KeyPress) {
        m_ctrl.noteActivity();
    }
    return QWidget::eventFilter(pWatched, pEvent);
}

QWidget* MainWindow::buildTopBar() {
    auto* pBar = new QWidget(this);
    pBar->setObjectName(QStringLiteral("topBar"));
    auto* pLayout = new QHBoxLayout(pBar);
    pLayout->setContentsMargins(10, 4, 4, 4);
    // 20261128 ZJH 顶栏按钮之间留 4（原来缺省 6）：加了〔系统设置〕后 1024 宽也排得下一整条（没建管理员时最长）
    pLayout->setSpacing(4);
    // 20261124 ZJH 左上角的图标点开关于：版本、开机自检结果
    // 20261127 ZJH 左上角只留图标，不写字（用户 2026-11-27 定）；是哪个软件、什么版本在悬停说明里
    auto* pAppName = named(new QPushButton(pBar), QStringLiteral("appName"),
                           QStringLiteral("观微 %1：点开看版本和开机自检结果").arg(QStringLiteral(GW_VERSION_STRING)));
    pAppName->setFlat(true);
    // 20261127 ZJH 图标 24 像素（有这个尺寸的原图）；没有字了，读屏软件靠这个名字认它
    pAppName->setIcon(brandIcon());
    pAppName->setIconSize(QSize(24, 24));
    pAppName->setAccessibleName(QStringLiteral("观微"));
    connect(pAppName, &QPushButton::clicked, this, [this] {
        auto* pDlg = new AboutDialog(m_ctrl, this);
        pDlg->setAttribute(Qt::WA_DeleteOnClose);
        pDlg->open();
    });
    pLayout->addWidget(pAppName);
    // 20261125 ZJH 方案下拉：和品种下拉一样，选中就换，最后一项新建方案（开着方案时原来没有入口）
    m_pProjectCombo =
        named(new QComboBox(pBar), QStringLiteral("projectCombo"),
              QStringLiteral("当前方案（方案管机台：工位、相机、拍照位、PLC）；点开换到别的方案或新建方案（管理员）"));
    // 20261125 ZJH 不按最长一项撑宽（“＋ 新建方案…”会把顶栏撑过 1024），按约 5 个字符定宽；点开的列表自己放宽看全名
    m_pProjectCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_pProjectCombo->setMinimumContentsLength(5);
    connect(m_pProjectCombo, &QComboBox::activated, this, [this](int nIndex) {
        const QString strDir = m_pProjectCombo->itemData(nIndex).toString();
        if (strDir.isEmpty()) {
            // 20261125 ZJH “新建方案…”：生产中、级别不够先说清，不弹框
            if (m_ctrl.running()) {
                showToast(QStringLiteral("生产中，先停止再新建方案"));
            } else if (m_ctrl.level() < UserLevel::Admin) {
                showToast(QStringLiteral("新建方案要管理员登录"));
            } else {
                openNewProjectDialog();
            }
            refresh();
            return;
        }
        QString strErr;
        if (!m_ctrl.switchProject(strDir, strErr)) {
            showToast(strErr);
        }
        refresh();
    });
    pLayout->addWidget(m_pProjectCombo);
    m_pRecipeCombo =
        named(new QComboBox(pBar), QStringLiteral("recipeCombo"), QStringLiteral("当前品种；换型只换品种"));
    connect(m_pRecipeCombo, &QComboBox::activated, this, [this](int nIndex) {
        const int nNo = m_pRecipeCombo->itemData(nIndex).toInt();
        if (nNo == 0) {
            openNewRecipeDialog();  // 20261119 ZJH “新建品种…”
            refresh();
            return;
        }
        QString strErr;
        if (!m_ctrl.switchRecipe(nNo, strErr)) {
            showToast(strErr);
            refresh();
        }
    });
    pLayout->addWidget(m_pRecipeCombo);
    m_pBtnRun = named(new QPushButton(QStringLiteral("生产"), pBar), QStringLiteral("btnModeRun"),
                      QStringLiteral("切到生产画面（上位机接口这时能改参数，改了观微自动重新加载那个品种）"));
    m_pBtnSetup = named(new QPushButton(QStringLiteral("调机"), pBar), QStringLiteral("btnModeSetup"),
                        QStringLiteral("切到调机画面（生产中要先停止；调机时上位机接口不能改参数）"));
    m_pBtnRun->setCheckable(true);
    m_pBtnSetup->setCheckable(true);
    connect(m_pBtnRun, &QPushButton::clicked, this, [this] {
        QString strErr;
        m_ctrl.setMode(AppController::Mode::Production, strErr);
        refresh();
    });
    connect(m_pBtnSetup, &QPushButton::clicked, this, [this] {
        QString strErr;
        if (!m_ctrl.setMode(AppController::Mode::Setup, strErr)) {
            showToast(strErr);
        }
        refresh();
    });
    // 20261128 ZJH 生产、调机贴在一起成一组切换（中间不留缝，样式表把相邻的两个角取直）
    auto* pModeGroup = new QHBoxLayout();
    pModeGroup->setContentsMargins(0, 0, 0, 0);
    pModeGroup->setSpacing(0);
    pModeGroup->addWidget(m_pBtnRun);
    pModeGroup->addWidget(m_pBtnSetup);
    pLayout->addLayout(pModeGroup);
    // 20261128 ZJH 启动、停止挪到生产、调机旁边（用户 2026-11-28：运行和停止放在顶部显示，一眼找得到）
    m_pBtnStart =
        named(new QPushButton(QStringLiteral("启动"), pBar), QStringLiteral("btnStart"), QStringLiteral("开始生产"));
    m_pBtnStop =
        named(new QPushButton(QStringLiteral("停止"), pBar), QStringLiteral("btnStop"), QStringLiteral("停止生产"));
    connect(m_pBtnStart, &QPushButton::clicked, this, [this] {
        QString strErr;
        if (!m_ctrl.start(strErr)) {
            showToast(strErr);
        }
        refresh();
    });
    connect(m_pBtnStop, &QPushButton::clicked, this, [this] {
        m_ctrl.stop();
        refresh();
    });
    pLayout->addWidget(m_pBtnStart);
    pLayout->addWidget(m_pBtnStop);
    // 20261128 ZJH 生产画面右栏收起时，全线判定挪到这里显示（未启动 / 等件 / OK / NG / 停线）
    m_pLineBadge = named(new QLabel(pBar), QStringLiteral("lineBadge"),
                         QStringLiteral("全线判定（右栏收起时显示在这里）：OK / NG / 等件 / 未启动 / 停线"));
    m_pLineBadge->setAlignment(Qt::AlignCenter);
    m_pLineBadge->setVisible(false);
    pLayout->addWidget(m_pLineBadge);
    // 20261128 ZJH 去掉字前的箭头（各省 26 像素），给〔系统设置〕腾地方
    m_pBtnUndo =
        named(new QPushButton(QStringLiteral("撤销"), pBar), QStringLiteral("btnUndo"), QStringLiteral("撤销"));
    m_pBtnRedo =
        named(new QPushButton(QStringLiteral("重做"), pBar), QStringLiteral("btnRedo"), QStringLiteral("重做"));
    connect(m_pBtnUndo, &QPushButton::clicked, this, [this] { m_ctrl.undo(); });
    connect(m_pBtnRedo, &QPushButton::clicked, this, [this] { m_ctrl.redo(); });
    pLayout->addWidget(m_pBtnUndo);
    pLayout->addWidget(m_pBtnRedo);
    pLayout->addStretch(1);
    m_pBtnAlarm = named(new QPushButton(pBar), QStringLiteral("btnAlarm"), QStringLiteral("有未确认的报警，点它去看"));
    connect(m_pBtnAlarm, &QPushButton::clicked, this, [this] {
        QString strErr;
        m_ctrl.setMode(AppController::Mode::Production, strErr);
        refresh();
    });
    pLayout->addWidget(m_pBtnAlarm);
    // 20261124 ZJH 权限：现在是谁、登录、退出登录、用户管理、解锁方案、建管理员
    m_pUserLabel = named(new QLabel(pBar), QStringLiteral("userLabel"),
                         QStringLiteral("现在是谁在用：操作员只能生产，调机要工程师登录"));
    m_pBtnFirstAdmin = named(new QPushButton(QStringLiteral("建管理员"), pBar), QStringLiteral("btnFirstAdmin"),
                             QStringLiteral("还没建账号，谁都能改方案：先建一个管理员"));
    m_pBtnLogin = named(new QPushButton(QStringLiteral("登录"), pBar), QStringLiteral("btnLogin"),
                        QStringLiteral("工程师、管理员登录后能调机"));
    m_pBtnLogout = named(new QPushButton(QStringLiteral("退出登录"), pBar), QStringLiteral("btnLogout"),
                         QStringLiteral("退回操作员"));
    m_pBtnUsers = named(new QPushButton(QStringLiteral("用户"), pBar), QStringLiteral("btnUsers"),
                        QStringLiteral("加人、改口令、改级别、方案口令（管理员）"));
    m_pBtnUnlock = named(new QPushButton(QStringLiteral("解锁方案"), pBar), QStringLiteral("btnUnlock"),
                         QStringLiteral("方案锁了：改方案结构先输方案口令"));
    connect(m_pBtnFirstAdmin, &QPushButton::clicked, this, [this] {
        auto* pDlg = new FirstAdminDialog(m_ctrl, this);
        pDlg->setAttribute(Qt::WA_DeleteOnClose);
        connect(pDlg, &QDialog::finished, this, [this] { refresh(); });
        pDlg->open();
    });
    connect(m_pBtnLogin, &QPushButton::clicked, this, [this] {
        auto* pDlg = new LoginDialog(m_ctrl, this);
        pDlg->setAttribute(Qt::WA_DeleteOnClose);
        connect(pDlg, &QDialog::finished, this, [this] { refresh(); });
        pDlg->open();
    });
    connect(m_pBtnLogout, &QPushButton::clicked, this, [this] {
        m_ctrl.logout();
        refresh();
    });
    connect(m_pBtnUsers, &QPushButton::clicked, this, [this] {
        auto* pDlg = new UsersDialog(m_ctrl, this);
        pDlg->setAttribute(Qt::WA_DeleteOnClose);
        connect(pDlg, &QDialog::finished, this, [this] { refresh(); });
        pDlg->open();
    });
    connect(m_pBtnUnlock, &QPushButton::clicked, this, [this] {
        auto* pDlg = new UnlockDialog(m_ctrl, this);
        pDlg->setAttribute(Qt::WA_DeleteOnClose);
        connect(pDlg, &QDialog::finished, this, [this] { refresh(); });
        pDlg->open();
    });
    // 20261124 ZJH HALCON 用不了：顶上红字（硬规则 8：不假装能用）
    m_pHalconWarn = named(new QLabel(QStringLiteral("HALCON 用不了"), pBar), QStringLiteral("halconWarn"),
                          m_ctrl.halconProblem().isEmpty()
                              ? QStringLiteral("HALCON 能用")
                              : QStringLiteral("轮廓匹配、卡尺、找线、找圆不能用：%1").arg(m_ctrl.halconProblem()));
    // 20261128 ZJH 红底小标签的样子在 Theme.cpp（#halconWarn），这里不再写死颜色
    m_pHalconWarn->setVisible(!m_ctrl.halconProblem().isEmpty());
    pLayout->addWidget(m_pHalconWarn);
    // 20261128 ZJH 〔系统设置〕：存图和记录、每个拍照位存不存图、和 PLC 的通讯集中在一个小框里
    m_pBtnSettings =
        named(new QPushButton(QStringLiteral("系统设置"), pBar), QStringLiteral("btnSystemSettings"),
              QStringLiteral("存图目录、盘满删图、图和记录留几天、开机自动开始、每个拍照位存不存图，"
                             "PLC 的协议、IP、端口，各拍照位的平台类型（XYθ、UVW、相机随轴、机器人）；生产中只能看"));
    connect(m_pBtnSettings, &QPushButton::clicked, this,
            [this] { openSystemSettings(SystemSettingsDialog::PageStorage); });
    pLayout->addWidget(m_pBtnSettings);
    // 20261124 ZJH 〔帮助〕看操作卡
    auto* pHelp = named(new QPushButton(QStringLiteral("帮助"), pBar), QStringLiteral("btnHelp"),
                        QStringLiteral("看操作卡：单拍单件、一图多件、连拍，照着一步步点"));
    connect(pHelp, &QPushButton::clicked, this, [this] {
        auto* pDlg = new HelpDialog(m_ctrl, this);
        pDlg->setAttribute(Qt::WA_DeleteOnClose);
        pDlg->open();
    });
    pLayout->addWidget(pHelp);
    for (QWidget* pWidget : std::initializer_list<QWidget*>{m_pUserLabel, m_pBtnFirstAdmin, m_pBtnLogin, m_pBtnLogout,
                                                            m_pBtnUsers, m_pBtnUnlock}) {
        pLayout->addWidget(pWidget);
    }
    auto* pMin =
        named(new QPushButton(QStringLiteral("—"), pBar), QStringLiteral("btnMinimize"), QStringLiteral("最小化窗口"));
    connect(pMin, &QPushButton::clicked, this, &QWidget::showMinimized);
    auto* pExit = named(new QPushButton(QStringLiteral("退出"), pBar), QStringLiteral("btnExit"),
                        QStringLiteral("退出观微（生产中先停止）"));
    connect(pExit, &QPushButton::clicked, this, [this] {
        if (m_ctrl.running()) {
            showToast(QStringLiteral("生产中，先停止再退出"));
            return;
        }
        qApp->quit();
    });
    pLayout->addWidget(pMin);
    pLayout->addWidget(pExit);
    return pBar;
}

QWidget* MainWindow::buildWelcome() {
    auto* pPage = new QWidget(this);
    auto* pLayout = new QVBoxLayout(pPage);
    pLayout->addStretch(1);
    // 20261127 ZJH 欢迎页正中放品牌标记（原来只有一行字）
    auto* pLogo = named(new QLabel(pPage), QStringLiteral("welcomeLogo"),
                        QStringLiteral("观微 %1").arg(QStringLiteral(GW_VERSION_STRING)));
    pLogo->setPixmap(brandMarkPixmap(160, devicePixelRatioF()));
    pLogo->setAlignment(Qt::AlignCenter);
    pLayout->addWidget(pLogo);
    m_pWelcomeText = named(new QLabel(QStringLiteral("还没有方案"), pPage), QStringLiteral("welcomeText"),
                           QStringLiteral("先新建一个方案"));
    m_pWelcomeText->setAlignment(Qt::AlignCenter);
    pLayout->addWidget(m_pWelcomeText);
    // 20261125 ZJH 打不开的原因：红字，一直在（现场要看得到为什么没打开）
    m_pWelcomeError = named(new QLabel(pPage), QStringLiteral("welcomeError"),
                            QStringLiteral("方案为什么没打开；点下面的方案再试，或新建方案"));
    m_pWelcomeError->setAlignment(Qt::AlignCenter);
    m_pWelcomeError->setWordWrap(true);
    m_pWelcomeError->setStyleSheet(QStringLiteral("color: #ff5c5c; font-weight: bold;"));
    m_pWelcomeError->hide();
    pLayout->addWidget(m_pWelcomeError);
    // 20261125 ZJH projects 下已有的方案：一个方案一个按钮，点了打开（用户 2026-11-25 现场：拷进去的方案打不开）
    m_pWelcomeList = new QWidget(pPage);
    m_pWelcomeList->setObjectName(QStringLiteral("welcomeProjects"));
    auto* pListLayout = new QVBoxLayout(m_pWelcomeList);
    pListLayout->setContentsMargins(0, 0, 0, 0);
    auto* pListRow = new QHBoxLayout();
    pListRow->addStretch(1);
    pListRow->addWidget(m_pWelcomeList);
    pListRow->addStretch(1);
    pLayout->addLayout(pListRow);
    auto* pNew = named(new QPushButton(QStringLiteral("新建方案"), pPage), QStringLiteral("btnNewProject"),
                       QStringLiteral("新建一个方案：填方案名、工位数、相机数"));
    pNew->setMinimumHeight(48);
    connect(pNew, &QPushButton::clicked, this, &MainWindow::openNewProjectDialog);
    auto* pRow = new QHBoxLayout();
    pRow->addStretch(1);
    pRow->addWidget(pNew);
    pRow->addStretch(1);
    pLayout->addLayout(pRow);
    pLayout->addStretch(1);
    return pPage;
}

// 20261125 ZJH 欢迎页：重列方案、写原因
void MainWindow::refreshWelcome() {
    const QStringList listDirs = m_ctrl.projectDirs();
    m_pWelcomeText->setText(listDirs.isEmpty() ? QStringLiteral("还没有方案")
                                               : QStringLiteral("还没打开方案：点下面的方案打开，或新建方案"));
    m_pWelcomeText->setToolTip(listDirs.isEmpty() ? QStringLiteral("先新建一个方案")
                                                  : QStringLiteral("方案在 %1 下面，一个文件夹一个方案")
                                                        .arg(QDir::toNativeSeparators(m_ctrl.projectsRoot())));
    m_pWelcomeError->setText(m_strOpenError);
    m_pWelcomeError->setVisible(!m_strOpenError.isEmpty());
    // 20261125 ZJH 方案没变：按钮不重建
    if (listDirs == m_listWelcomeDirs) {
        return;
    }
    m_listWelcomeDirs = listDirs;
    for (QWidget* pOld : m_pWelcomeList->findChildren<QWidget*>(Qt::FindDirectChildrenOnly)) {
        delete pOld;
    }
    for (int i = 0; i < listDirs.size(); ++i) {
        const QString strDir = listDirs[i];
        auto* pOpen =
            named(new QPushButton(QStringLiteral("打开方案：%1").arg(QFileInfo(strDir).fileName()), m_pWelcomeList),
                  QStringLiteral("btnOpenProject_%1").arg(i + 1),
                  QStringLiteral("打开这个方案：%1").arg(QDir::toNativeSeparators(strDir)));
        pOpen->setMinimumHeight(48);
        pOpen->setMinimumWidth(320);
        connect(pOpen, &QPushButton::clicked, this, [this, strDir] {
            QString strErr;
            // 20261125 ZJH 打不开：停在欢迎页，原因写在页上
            if (!m_ctrl.openProject(strDir, strErr)) {
                setOpenError(QStringLiteral("方案 %1 打不开：%2").arg(QDir::toNativeSeparators(strDir), strErr));
                showToast(m_strOpenError);
                return;
            }
            setOpenError(QString());
        });
        m_pWelcomeList->layout()->addWidget(pOpen);
    }
}

void MainWindow::setOpenError(const QString& strErr) {
    m_strOpenError = strErr;
    refresh();
}

void MainWindow::openNewProjectDialog() {
    auto* pDialog = new NewProjectDialog(m_ctrl, this);
    pDialog->setAttribute(Qt::WA_DeleteOnClose);
    pDialog->open();
}

void MainWindow::openNewRecipeDialog() {
    auto* pDialog = new NewRecipeDialog(m_ctrl, this);
    pDialog->setAttribute(Qt::WA_DeleteOnClose);
    pDialog->open();
}

void MainWindow::openSystemSettings(int nPage) {
    // 20261128 ZJH 没方案：设置都是方案里的，没得改
    if (!m_ctrl.doc()) {
        showToast(QStringLiteral("先新建或打开一个方案，再改系统设置"));
        return;
    }
    // 20261128 ZJH 已经开着：翻页、提到前面（刚关上、还没删的不算开着）
    if (m_pSettingsDialog && m_pSettingsDialog->isVisible()) {
        m_pSettingsDialog->showPage(nPage);
        m_pSettingsDialog->raise();
        m_pSettingsDialog->activateWindow();
        return;
    }
    m_pSettingsDialog = new SystemSettingsDialog(m_ctrl, this);
    m_pSettingsDialog->setAttribute(Qt::WA_DeleteOnClose);  // 20261128 ZJH 关了就删，下次重新照方案建
    // 20261128 ZJH 标定页：借调机里那一页（同一个控件），关框时收回来（删框之前，不然跟着框一起删了）
    m_pSettingsDialog->setCalibPage(m_pSetup->lendCalibPage(), [this] { m_pSetup->refreshCalibPageNow(); });
    connect(m_pSettingsDialog, &QDialog::finished, this, [this] {
        m_pSetup->takeBackCalibPage();
        refresh();
    });
    m_pSettingsDialog->showPage(nPage);
    m_pSettingsDialog->open();  // 20261128 ZJH 不用 exec 阻塞（用例能按名字找到里面的控件）
}

// 20261120 ZJH 进度框摆到窗口正中
void MainWindow::layoutBusy() {
    const int nWidth = std::clamp(width() / 3, 320, 520);
    m_pBusyBox->resize(nWidth, m_pBusyBox->sizeHint().height());
    m_pBusyBox->move((width() - m_pBusyBox->width()) / 2, (height() - m_pBusyBox->height()) / 2);
}

void MainWindow::showBusy(const QString& strTitle) {
    m_strBusyTitle = strTitle;
    m_nBusyStartMs = QDateTime::currentMSecsSinceEpoch();
    m_pBusyText->setText(QStringLiteral("%1…").arg(strTitle));
    m_pBusyBar->setValue(0);
    m_pBusyElapsed->setText(QStringLiteral("已用 0.0 秒"));
    layoutBusy();
    m_pBusyBox->raise();
    m_pBusyBox->show();
    m_pBusyTimer->start();
}

void MainWindow::updateBusyStage(const QString& strStage) {
    m_pBusyText->setText(QStringLiteral("%1：%2…").arg(m_strBusyTitle, strStage));
    m_pBusyBar->setValue(std::min(m_pBusyBar->maximum(), m_pBusyBar->value() + 1));
}

void MainWindow::hideBusy() {
    m_pBusyTimer->stop();
    m_pBusyBox->hide();
}

void MainWindow::layoutToast() {
    // 20261120 ZJH 宽度按一行字算、最多到窗口宽的 70%；放不下就折行，高度跟着折出来的行数（训练提示常有好几句，
    // 单行显示时后半截出了窗口看不见）
    m_pToast->setWordWrap(false);
    const int nOneLine = m_pToast->sizeHint().width() + 40;
    const int nWidth = std::min(nOneLine, std::max(200, width() * 7 / 10));
    m_pToast->setWordWrap(true);
    m_pToast->resize(nWidth, m_pToast->heightForWidth(nWidth) + 12);
    m_pToast->move((width() - m_pToast->width()) / 2, height() - m_pToast->height() - 30);
}

// 20261127 ZJH 窗口大小变了：正显示着的提示条、进度框照新的大小重新摆（原来只在弹出来那一下摆，
// 窗口变小以后它们留在老位置，会伸到窗口外面）
void MainWindow::resizeEvent(QResizeEvent* pEvent) {
    QWidget::resizeEvent(pEvent);
    // 20261127 ZJH 没显示的不用管，下次弹出来时自己会摆
    if (m_pToast && m_pToast->isVisible()) {
        layoutToast();
    }
    if (m_pBusyBox && m_pBusyBox->isVisible()) {
        layoutBusy();
    }
}

void MainWindow::showToast(const QString& strText) {
    if (strText.isEmpty()) {
        return;
    }
    m_pToast->setText(strText);
    layoutToast();
    m_pToast->raise();
    m_pToast->show();
    // 20261122 ZJH 停留时间按字数算：每个字 0.12 秒（看得完），2.6~15 秒。原来一律 2.6 秒，训练提示一百多字，
    // 软件里实测还没读到一半就没了
    m_pToastTimer->start(std::clamp(static_cast<int>(strText.size()) * 120, 2600, 15000));
}

void MainWindow::refresh() {
    if (m_bRefreshing) {
        return;
    }
    m_bRefreshing = true;
    const bool bHas = m_ctrl.hasProject();
    // 20261125 ZJH 打开了方案：上次打不开的原因作废
    if (bHas) {
        m_strOpenError.clear();
    }
    {
        const QSignalBlocker blocker(m_pProjectCombo);
        m_pProjectCombo->clear();
        if (bHas) {
            // 20261125 ZJH 和欢迎页同一份方案目录（projectDirs），显示目录名；当前方案不在数据根下（开机从别处打开的）时也列上、排最前
            QStringList listDirs = m_ctrl.projectDirs();
            const QFileInfo infoCurrent(m_ctrl.currentProjectDir());
            const bool bCurrentListed =
                std::any_of(listDirs.cbegin(), listDirs.cend(),
                            [&infoCurrent](const QString& strDir) { return QFileInfo(strDir) == infoCurrent; });
            for (int i = bCurrentListed ? 0 : -1; i < listDirs.size(); ++i) {
                const QString strDir = i < 0 ? m_ctrl.currentProjectDir() : listDirs[i];
                m_pProjectCombo->addItem(i < 0 ? m_ctrl.doc()->project.strName : QFileInfo(strDir).fileName(), strDir);
                m_pProjectCombo->setItemData(m_pProjectCombo->count() - 1, QDir::toNativeSeparators(strDir),
                                             Qt::ToolTipRole);
                if (QFileInfo(strDir) == infoCurrent) {
                    m_pProjectCombo->setCurrentIndex(m_pProjectCombo->count() - 1);
                }
            }
            m_pProjectCombo->addItem(QStringLiteral("＋ 新建方案…"), QString());
            m_pProjectCombo->setItemData(m_pProjectCombo->count() - 1,
                                         QStringLiteral("新建一个方案：填方案名、工位数、相机数"), Qt::ToolTipRole);
        }
    }
    {
        const QSignalBlocker blocker(m_pRecipeCombo);
        m_pRecipeCombo->clear();
        if (bHas) {
            for (const Recipe& recipe : m_ctrl.doc()->mapRecipes) {
                m_pRecipeCombo->addItem(QStringLiteral("%1 · %2").arg(recipe.nNo).arg(recipe.strName), recipe.nNo);
            }
            m_pRecipeCombo->addItem(QStringLiteral("＋ 新建品种…"), 0);
            m_pRecipeCombo->setCurrentIndex(m_pRecipeCombo->findData(m_ctrl.currentRecipeNo()));
        }
    }
    const bool bRunning = m_ctrl.running();
    for (QWidget* pWidget : std::initializer_list<QWidget*>{m_pProjectCombo, m_pRecipeCombo, m_pBtnRun, m_pBtnSetup,
                                                            m_pBtnUndo, m_pBtnRedo, m_pBtnStart, m_pBtnStop}) {
        pWidget->setVisible(bHas);
    }
    m_pRecipeCombo->setEnabled(!bRunning);
    m_pBtnRun->setChecked(m_ctrl.mode() == AppController::Mode::Production);
    m_pBtnSetup->setChecked(m_ctrl.mode() == AppController::Mode::Setup);
    const Session& session = m_ctrl.session();
    m_pBtnUndo->setEnabled(session.canUndo() && !bRunning);
    m_pBtnRedo->setEnabled(session.canRedo() && !bRunning);
    m_pBtnUndo->setToolTip(session.canUndo() ? QStringLiteral("撤销：%1").arg(session.undoName())
                                             : QStringLiteral("没有可撤销的"));
    m_pBtnRedo->setToolTip(session.canRedo() ? QStringLiteral("重做：%1").arg(session.redoName())
                                             : QStringLiteral("没有可重做的"));
    const int nAlarms = m_ctrl.unackedAlarms();
    m_pBtnAlarm->setText(QStringLiteral("⚠ 报警 %1").arg(nAlarms));
    m_pBtnAlarm->setVisible(nAlarms > 0);
    m_pBtnStart->setVisible(bHas && !bRunning);
    m_pBtnSettings->setEnabled(bHas);  // 20261128 ZJH 没方案时没得设
    m_pBtnStop->setVisible(bHas && bRunning);
    // 20261124 ZJH 权限：顶栏写现在是谁；调机、撤销按级别
    const bool bPerm = m_ctrl.permissionsOn();
    const bool bLoggedIn = !m_ctrl.userName().isEmpty();
    const bool bEngineer = m_ctrl.level() >= UserLevel::Engineer;
    m_pUserLabel->setText(m_ctrl.userText());
    m_pUserLabel->setProperty("state", bPerm ? "" : "ng");
    // 20261128 ZJH 颜色按 state 取（Theme.cpp：没建管理员时是红底小标签）；属性变了要重新套一次样式
    m_pUserLabel->style()->unpolish(m_pUserLabel);
    m_pUserLabel->style()->polish(m_pUserLabel);
    m_pBtnFirstAdmin->setVisible(!bPerm);
    m_pBtnLogin->setVisible(bPerm && !bLoggedIn);
    m_pBtnLogout->setVisible(bPerm && bLoggedIn);
    m_pBtnUsers->setVisible(bPerm && m_ctrl.level() >= UserLevel::Admin);
    m_pBtnUnlock->setVisible(bHas && m_ctrl.projectLocked() && bEngineer && m_ctrl.level() < UserLevel::Admin &&
                             !m_ctrl.projectUnlocked());
    m_pBtnSetup->setEnabled(bEngineer);
    // 20261125 ZJH 换方案、新建方案：管理员、不在生产中
    const bool bAdmin = m_ctrl.level() >= UserLevel::Admin;
    m_pProjectCombo->setEnabled(!bRunning && bAdmin);
    m_pProjectCombo->setToolTip(bRunning  ? QStringLiteral("生产中不能换方案，先停止")
                                : !bAdmin ? QStringLiteral("换方案、新建方案要管理员登录（顶栏〔登录〕）")
                                          : QStringLiteral("当前方案；点开换到别的方案或新建方案"));
    m_pBtnSetup->setToolTip(bEngineer ? QStringLiteral("切到调机画面（生产中要先停止；调机时上位机接口不能改参数）")
                                      : QStringLiteral("调机要工程师登录（顶栏〔登录〕）"));
    m_pBtnUndo->setEnabled(m_pBtnUndo->isEnabled() && bEngineer);
    m_pBtnRedo->setEnabled(m_pBtnRedo->isEnabled() && bEngineer);
    // 20261119 ZJH 中间：没方案欢迎页；有方案按状态
    QWidget* pPage =
        !bHas ? m_pWelcome
              : (m_ctrl.mode() == AppController::Mode::Setup ? static_cast<QWidget*>(m_pSetup) : m_pProduction);
    m_pStack->setCurrentWidget(pPage);
    if (pPage == m_pWelcome) {
        refreshWelcome();  // 20261125 ZJH 没方案：重列 projects 下的方案
    } else if (pPage == m_pSetup) {
        m_pSetup->refresh();
    } else if (pPage == m_pProduction) {
        m_pProduction->refresh();
    }
    updateLineBadge();
    m_bRefreshing = false;
}

// 20261128 ZJH 生产画面右栏收起时，顶栏显示全线判定（颜色跟右栏的大字一样按 ok / ng / idle）
void MainWindow::updateLineBadge() {
    if (!m_pLineBadge || !m_pProduction || !m_pStack) {
        return;  // 20261128 ZJH 还在建窗口
    }
    const bool bShow = m_pStack->currentWidget() == m_pProduction && !m_pProduction->sideShown();
    m_pLineBadge->setVisible(bShow);
    // 20261128 ZJH 判定小标签占的是撤销、重做的位置：显示它时藏掉这两个（生产不改参数，撤销重做是调机用的），
    // 不然 1024 宽时顶栏要 1051 像素放不下（待确认 U7）
    const bool bHas = m_ctrl.hasProject();
    m_pBtnUndo->setVisible(bHas && !bShow);
    m_pBtnRedo->setVisible(bHas && !bShow);
    if (!bShow) {
        return;
    }
    m_pLineBadge->setText(m_pProduction->lineText());
    m_pLineBadge->setProperty("state", m_pProduction->lineState());
    m_pLineBadge->style()->unpolish(m_pLineBadge);
    m_pLineBadge->style()->polish(m_pLineBadge);
}

}  // namespace gw
