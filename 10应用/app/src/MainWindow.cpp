// 20261119 ZJH 主窗口实现（P0 空壳）
#include "MainWindow.h"

#include <QApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>
#include <QVBoxLayout>

namespace gw {

// 20261119 ZJH 构造：无边框，顶栏一行，下面是空白工作区
MainWindow::MainWindow(QWidget* pParent) : QWidget(pParent) {
    setWindowFlag(Qt::FramelessWindowHint);  // 20261119 ZJH 无系统标题栏（硬规则 1）
    setWindowTitle(QStringLiteral("观微"));  // 20261119 ZJH 任务栏上显示的名字
    setObjectName(QStringLiteral("mainWindow"));

    auto* pLayout = new QVBoxLayout(this);  // 20261119 ZJH 竖排：顶栏 + 工作区
    pLayout->setContentsMargins(0, 0, 0, 0);
    pLayout->setSpacing(0);

    auto* pTopBar = new QWidget(this);  // 20261119 ZJH 顶栏
    pTopBar->setObjectName(QStringLiteral("topBar"));
    auto* pTopLayout = new QHBoxLayout(pTopBar);
    pTopLayout->setContentsMargins(12, 4, 4, 4);

    auto* pName = new QLabel(QStringLiteral("观微"), pTopBar);  // 20261119 ZJH 软件名
    pName->setToolTip(QStringLiteral("观微机器视觉软件"));
    pTopLayout->addWidget(pName);
    pTopLayout->addStretch(1);  // 20261119 ZJH 把按钮推到右边

    auto* pMinimize = new QToolButton(pTopBar);  // 20261119 ZJH 最小化（无系统标题栏，软件内提供）
    pMinimize->setObjectName(QStringLiteral("btnMinimize"));
    pMinimize->setText(QStringLiteral("—"));
    pMinimize->setToolTip(QStringLiteral("最小化窗口"));
    connect(pMinimize, &QToolButton::clicked, this, &QWidget::showMinimized);  // 20261119 ZJH 点了就最小化
    pTopLayout->addWidget(pMinimize);

    auto* pExit = new QToolButton(pTopBar);  // 20261119 ZJH 退出
    pExit->setObjectName(QStringLiteral("btnExit"));
    pExit->setText(QStringLiteral("✕"));
    pExit->setToolTip(QStringLiteral("退出观微"));
    connect(pExit, &QToolButton::clicked, qApp, &QApplication::quit);  // 20261119 ZJH 退出事件循环
    pTopLayout->addWidget(pExit);

    pLayout->addWidget(pTopBar);
    auto* pWorkArea = new QWidget(this);  // 20261119 ZJH 工作区占位，P1-8 放调机 / 生产画面
    pWorkArea->setObjectName(QStringLiteral("workArea"));
    pLayout->addWidget(pWorkArea, 1);
}

}  // namespace gw
