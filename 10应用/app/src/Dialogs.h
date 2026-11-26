// 20261119 ZJH 一层小框（硬规则 1：一个功能最多再弹一层）：新建方案、新建品种
// 不用 exec 阻塞，用 open + 信号，验收用例能按名字找到按钮点
#pragma once

#include <QDialog>

class QLineEdit;
class QSpinBox;
class QCheckBox;
class QPushButton;
class QScrollArea;
class QVBoxLayout;

namespace gw {

class AppController;

// 20261119 ZJH 新建方案：方案名、品种名、工位数、每工位相机数；确定后直接进调机
class NewProjectDialog : public QDialog {
    Q_OBJECT
public:
    NewProjectDialog(AppController& controller, QWidget* pParent);

protected:
    // 20261126 ZJH 在工位表的名字框里按回车：跳到下一格，不当成点了〔建好，开始调机〕（名字一个个填下去时不会填到一半就建了）
    void keyPressEvent(QKeyEvent* pEvent) override;

private:
    // 20261126 ZJH 工位表的一行（原型里有工位表：每行工位名、用哪台相机，能加行删行）
    struct Row {
        QString strName;     // 20261126 ZJH 工位名
        int nShareWith = 0;  // 20261126 ZJH 和第几个工位共用相机（从 1 起，只能是前面的）；0 = 自己的相机
        int nKey = 0;        // 20261126 ZJH 这一行的记号（小框里唯一，行号变了它不变；排队的〔删〕靠它找行）
    };
    QString freeStationName() const;  // 20261126 ZJH 新一行的缺省名字（工位 N，不和已有的重）
    void removeRow(int nIndex);       // 20261126 ZJH 删第 nIndex 行（从 0 起），共用关系跟着改
    void rebuildRows();               // 20261126 ZJH 照 m_listRows 重画工位表

    AppController& m_ctrl;
    QLineEdit* m_pName = nullptr;
    QLineEdit* m_pRecipe = nullptr;
    QSpinBox* m_pStations = nullptr;
    QSpinBox* m_pCameras = nullptr;
    QPushButton* m_pAddRow = nullptr;      // 20261126 ZJH 〔＋ 加一行〕
    QPushButton* m_pCancel = nullptr;      // 20261126 ZJH 〔取消〕
    QPushButton* m_pOk = nullptr;          // 20261126 ZJH 〔建好，开始调机〕
    QScrollArea* m_pRowsScroll = nullptr;  // 20261126 ZJH 工位表的滚动区（行多了在里面滚）
    QWidget* m_pRowsBox = nullptr;         // 20261126 ZJH 放各行的容器
    QVBoxLayout* m_pRowsLayout = nullptr;  // 20261126 ZJH 各行的布局
    QList<Row> m_listRows;                 // 20261126 ZJH 工位表的内容（行数 = 工位数）
    int m_nNextRowKey = 1;                 // 20261126 ZJH 下一行的记号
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

// 20261124 ZJH 关于：版本、数据根、HALCON 和海康相机运行库自检结果（docs/08 第 2 节）
class AboutDialog : public QDialog {
    Q_OBJECT
public:
    AboutDialog(AppController& controller, QWidget* pParent);
};

// 20261124 ZJH 帮助：看操作卡（docs/08 第 6 节）。卡在程序目录的“操作卡”里（安装包带，编译时从 docs/操作卡 拷）
class HelpDialog : public QDialog {
    Q_OBJECT
public:
    HelpDialog(AppController& controller, QWidget* pParent);
    static QString cardsDir();  // 20261124 ZJH 操作卡目录：<程序目录>/操作卡
};

// 20261124 ZJH 登录：选用户、输口令（docs/08 第 3 节）
class LoginDialog : public QDialog {
    Q_OBJECT
public:
    LoginDialog(AppController& controller, QWidget* pParent);
};

// 20261124 ZJH 第一次用：建第一个管理员（自己设口令，没有缺省口令）
class FirstAdminDialog : public QDialog {
    Q_OBJECT
public:
    FirstAdminDialog(AppController& controller, QWidget* pParent);
};

// 20261124 ZJH 用户管理（管理员）：加人、改口令、改级别、删人；多久不动退回操作员；方案口令锁
class UsersDialog : public QDialog {
    Q_OBJECT
public:
    UsersDialog(AppController& controller, QWidget* pParent);

private:
    void reload();  // 20261124 ZJH 重列用户
    AppController& m_ctrl;
};

// 20261124 ZJH 解锁方案：输方案口令（本次登录内有效）
class UnlockDialog : public QDialog {
    Q_OBJECT
public:
    UnlockDialog(AppController& controller, QWidget* pParent);
};

// 20261119 ZJH 加工位：名字 + 用哪台相机（新加一台，或者和别的工位共用一台）
class AddStationDialog : public QDialog {
    Q_OBJECT

public:
    AddStationDialog(AppController& controller, QWidget* pParent);

private:
    AppController& m_ctrl;
};

// 20261126 ZJH 量已知尺寸算比例（docs/12 第 7 节）：选钉图上量长度的工具、填真实尺寸，算出每像素多少毫米填进
// 品种的标定（bCamera = false）或图像源相机的像素当量（bCamera = true）；能撤销
class KnownSizeDialog : public QDialog {
    Q_OBJECT
public:
    KnownSizeDialog(AppController& controller, bool bCamera, QWidget* pParent);

private:
    AppController& m_ctrl;
};

}  // namespace gw
