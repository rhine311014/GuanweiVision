// 20261119 ZJH 一层小框（硬规则 1：一个功能最多再弹一层）：新建方案、新建品种
// 不用 exec 阻塞，用 open + 信号，验收用例能按名字找到按钮点
#pragma once

#include <QDialog>

class QLineEdit;
class QSpinBox;
class QCheckBox;

namespace gw {

class AppController;

// 20261119 ZJH 新建方案：方案名、品种名、工位数、每工位相机数；确定后直接进调机
class NewProjectDialog : public QDialog {
    Q_OBJECT
public:
    NewProjectDialog(AppController& controller, QWidget* pParent);

private:
    AppController& m_ctrl;
    QLineEdit* m_pName = nullptr;
    QLineEdit* m_pRecipe = nullptr;
    QSpinBox* m_pStations = nullptr;
    QSpinBox* m_pCameras = nullptr;
};

// 20261119 ZJH 新建品种：名字、是否照抄当前品种
class NewRecipeDialog : public QDialog {
    Q_OBJECT
public:
    NewRecipeDialog(AppController& controller, QWidget* pParent);

private:
    AppController& m_ctrl;
    QLineEdit* m_pName = nullptr;
    QCheckBox* m_pCopy = nullptr;
};

// 20261119 ZJH 加工位：名字 + 用哪台相机（新加一台，或者和别的工位共用一台）
class AddStationDialog : public QDialog {
    Q_OBJECT

public:
    AddStationDialog(AppController& controller, QWidget* pParent);

private:
    AppController& m_ctrl;
};

}  // namespace gw
