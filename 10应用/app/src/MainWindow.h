// 20261119 ZJH 主窗口：全屏、无系统标题栏（硬规则 1）；一个窗口两个状态：生产、调机
// 顶栏常驻：软件名、方案名、品种下拉、〔生产｜调机〕、撤销、重做、报警、启动/停止、最小化、退出
#pragma once

#include <QWidget>

class QLabel;
class QComboBox;
class QPushButton;
class QStackedWidget;
class QTimer;

namespace gw {

class AppController;
class SetupView;
class ProductionView;

class MainWindow : public QWidget {
    Q_OBJECT

public:
    explicit MainWindow(AppController& controller, QWidget* pParent = nullptr);

    void refresh();
    void showToast(const QString& strText);

private:
    QWidget* buildTopBar();
    QWidget* buildWelcome();
    void openNewProjectDialog();
    void openNewRecipeDialog();

    AppController& m_ctrl;
    QLabel* m_pProjectName = nullptr;
    QComboBox* m_pRecipeCombo = nullptr;
    QPushButton* m_pBtnRun = nullptr;
    QPushButton* m_pBtnSetup = nullptr;
    QPushButton* m_pBtnUndo = nullptr;
    QPushButton* m_pBtnRedo = nullptr;
    QPushButton* m_pBtnAlarm = nullptr;
    QPushButton* m_pBtnStart = nullptr;
    QPushButton* m_pBtnStop = nullptr;
    QStackedWidget* m_pStack = nullptr;
    QWidget* m_pWelcome = nullptr;
    SetupView* m_pSetup = nullptr;
    ProductionView* m_pProduction = nullptr;
    QLabel* m_pToast = nullptr;
    QTimer* m_pToastTimer = nullptr;
    bool m_bRefreshing = false;
};

}  // namespace gw
