// 20261119 ZJH 主窗口：全屏、无系统标题栏（硬规则 1）；一个窗口两个状态：生产、调机
// 顶栏常驻：软件名、方案下拉（换方案、新建方案）、品种下拉、〔生产｜调机〕、撤销、重做、报警、启动/停止、最小化、退出
#pragma once

#include <QPointer>
#include <QWidget>

class QLabel;
class QComboBox;
class QPushButton;
class QStackedWidget;
class QTimer;
class QProgressBar;

namespace gw {

class AppController;
class SetupView;
class ProductionView;
class SystemSettingsDialog;

class MainWindow : public QWidget {
    Q_OBJECT

public:
    explicit MainWindow(AppController& controller, QWidget* pParent = nullptr);

    void refresh();
    void showToast(const QString& strText);
    // 20261125 ZJH 方案打不开的原因：一直写在欢迎页上（开机打不开上次的方案时由 main 给），打开了方案就清掉
    void setOpenError(const QString& strErr);
    // 20261120 ZJH 耗时动作的进度框：开始、做到哪一步、结束
    void showBusy(const QString& strTitle);
    void updateBusyStage(const QString& strStage);
    void hideBusy();
    void layoutBusy();

protected:
    // 20261127 ZJH 窗口大小变了（换分辨率、换缩放、挪到另一块屏幕）：浮着的提示条、进度框跟着重新摆
    void resizeEvent(QResizeEvent* pEvent) override;

private:
    void layoutToast();  // 20261127 ZJH 提示条按现在的窗口大小定宽、折行，摆到底部正中
    QWidget* buildTopBar();
    QWidget* buildWelcome();
    void refreshWelcome();  // 20261125 ZJH 欢迎页：重列 projects 下的方案、写打不开的原因
    void openNewProjectDialog();
    void openNewRecipeDialog();
    // 20261128 ZJH 开系统设置小框翻到第 nPage 页（顶栏〔系统设置〕、PLC 指令清单〔连接设置…〕）；开着就翻页不另开
    void openSystemSettings(int nPage);
    void updateLineBadge();  // 20261128 ZJH 生产画面右栏收起时顶栏显示全线判定；别的时候藏掉
    // 20261124 ZJH 有人动鼠标键盘：告诉控制器（多久不动退回操作员按它算）
    bool eventFilter(QObject* pWatched, QEvent* pEvent) override;

    AppController& m_ctrl;
    QComboBox* m_pProjectCombo = nullptr;  // 20261125 ZJH 方案下拉：换方案、新建方案（管理员）
    QComboBox* m_pRecipeCombo = nullptr;
    QPushButton* m_pBtnRun = nullptr;
    QPushButton* m_pBtnSetup = nullptr;
    QPushButton* m_pBtnUndo = nullptr;
    QPushButton* m_pBtnRedo = nullptr;
    QPushButton* m_pBtnAlarm = nullptr;
    QPushButton* m_pBtnStart = nullptr;
    QPushButton* m_pBtnStop = nullptr;
    QLabel* m_pLineBadge = nullptr;  // 20261128 ZJH 右栏收起时顶栏的全线判定小标签
    // 20261124 ZJH 权限（docs/08 第 3、4 节）
    QLabel* m_pHalconWarn = nullptr;                   // 20261124 ZJH HALCON 用不了时的红字
    QLabel* m_pUserLabel = nullptr;                    // 20261124 ZJH 现在是谁
    QPushButton* m_pBtnLogin = nullptr;                // 20261124 ZJH 登录
    QPushButton* m_pBtnLogout = nullptr;               // 20261124 ZJH 退出登录
    QPushButton* m_pBtnUsers = nullptr;                // 20261124 ZJH 用户和方案口令（管理员）
    QPushButton* m_pBtnUnlock = nullptr;               // 20261124 ZJH 解锁方案
    QPushButton* m_pBtnFirstAdmin = nullptr;           // 20261124 ZJH 还没建管理员时：建管理员
    QPushButton* m_pBtnSettings = nullptr;             // 20261128 ZJH 〔系统设置〕：存图和记录、通信
    QPointer<SystemSettingsDialog> m_pSettingsDialog;  // 20261128 ZJH 开着的系统设置小框（关了自己变空）
    QStackedWidget* m_pStack = nullptr;
    QWidget* m_pWelcome = nullptr;
    QLabel* m_pWelcomeText = nullptr;   // 20261125 ZJH 欢迎页的说明（有没有方案可选）
    QLabel* m_pWelcomeError = nullptr;  // 20261125 ZJH 欢迎页上方案打不开的原因（红字）
    QWidget* m_pWelcomeList = nullptr;  // 20261125 ZJH 欢迎页上 projects 下的方案，一个方案一个按钮
    QString m_strOpenError;             // 20261125 ZJH 方案打不开的原因
    QStringList m_listWelcomeDirs;      // 20261125 ZJH 欢迎页上列着的方案目录（没变就不重建按钮）
    SetupView* m_pSetup = nullptr;
    ProductionView* m_pProduction = nullptr;
    QLabel* m_pToast = nullptr;
    QTimer* m_pToastTimer = nullptr;
    QWidget* m_pBusyBox = nullptr;       // 20261120 ZJH 进度框（浮在窗口正中）
    QLabel* m_pBusyText = nullptr;       // 20261120 ZJH 正在做什么
    QProgressBar* m_pBusyBar = nullptr;  // 20261120 ZJH 做到第几步
    QLabel* m_pBusyElapsed = nullptr;    // 20261120 ZJH 已用多少秒
    QTimer* m_pBusyTimer = nullptr;      // 20261120 ZJH 刷秒数
    QString m_strBusyTitle;              // 20261120 ZJH 动作名（正在训练）
    qint64 m_nBusyStartMs = 0;           // 20261120 ZJH 开始的时刻
    bool m_bRefreshing = false;
};

}  // namespace gw
