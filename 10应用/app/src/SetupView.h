// 20261119 ZJH 调机画面（docs/03 第 1 节）
// ┌ 步骤条 ──────────────────────────── 这一帧：OK/NG ┐
// ├ 左：工位与拍照位、PLC 指令清单、上位机接口、工具列表、工具库 ├ 中：钉图条、图、读数条 ├ 右：选中工具的参数 ┤
// 控件都有 objectName（验收用例按名字找）和悬停说明（硬规则 12）
#pragma once

#include <QWidget>

class QLabel;
class QListWidget;
class QPushButton;
class QStackedWidget;
class QTreeWidget;
class QVBoxLayout;
class QGridLayout;
class QTableWidget;
class QScrollArea;

namespace gw {

class AppController;
class ImageCanvas;
class ProfileWidget;
struct EditShape;

class SetupView : public QWidget {
    Q_OBJECT

public:
    explicit SetupView(AppController& controller, QWidget* pParent = nullptr);

    void refresh();  // 20261119 ZJH 控制器 changed 时调

private:
    QWidget* buildStepBar();
    QWidget* buildLeft();
    QWidget* buildCenter();
    QWidget* buildRight();
    void refreshSteps();
    void refreshLeft();
    void refreshCenter();
    void refreshRight();
    void buildToolPanel();         // 20261119 ZJH 右栏：选中工具（换工具时重建）
    void buildShotPanel();         // 20261119 ZJH 右栏：拍照位设置
    void updateToolPanelValues();  // 20261119 ZJH 右栏：只刷新值和状态，不重建
    void onShapeDragged(const EditShape& shape);
    void showError(const QString& strErr);
    QWidget* buildPlcPage();
    QWidget* buildHostApiPage();

    AppController& m_ctrl;
    QWidget* m_pStepBar = nullptr;
    QList<QPushButton*> m_listStepButtons;
    QLabel* m_pStepHint = nullptr;
    QLabel* m_pFrameVerdict = nullptr;
    QTreeWidget* m_pShotTree = nullptr;
    QListWidget* m_pToolList = nullptr;
    QGridLayout* m_pLibraryGrid = nullptr;
    QStackedWidget* m_pCenterStack = nullptr;
    ImageCanvas* m_pCanvas = nullptr;
    QPushButton* m_pBtnGrab = nullptr;
    QPushButton* m_pBtnGrabBad = nullptr;
    QLabel* m_pReadout = nullptr;
    ProfileWidget* m_pProfile = nullptr;
    QWidget* m_pPlcPage = nullptr;
    QTableWidget* m_pPlcTable = nullptr;
    QWidget* m_pHostPage = nullptr;
    QScrollArea* m_pRightScroll = nullptr;
    QWidget* m_pRightContent = nullptr;
    QVBoxLayout* m_pRightLayout = nullptr;
    int m_nPanelToolId = -1;     // 20261119 ZJH 右栏现在建的是哪个工具（-1 未建；0 拍照位设置）
    int m_nPanelRecipe = -1;     // 20261119 ZJH 右栏建时的品种
    QString m_strDragKey;        // 20261119 ZJH 当前这次拖动的合并键
    int m_nDragSerial = 0;       // 20261119 ZJH 拖动序号（每次按下换一个合并键）
    bool m_bRefreshing = false;  // 20261119 ZJH 刷新中：控件改值不当成用户修改
};

}  // namespace gw
