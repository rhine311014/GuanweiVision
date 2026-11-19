// 20261119 ZJH 主窗口（P0 空壳）：全屏、无系统标题栏，顶栏有软件名、最小化、退出（硬规则 1）
// P1-8 起在这里放生产 / 调机两个状态
#pragma once

#include <QWidget>

namespace gw {

class MainWindow : public QWidget {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* pParent = nullptr);
};

}  // namespace gw
