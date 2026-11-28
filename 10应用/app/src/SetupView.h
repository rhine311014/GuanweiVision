// 20261119 ZJH 调机画面（docs/03 第 1 节）
// ┌ 步骤条 ──────────────────────────── 这一帧：OK/NG ┐
// ├ 左：工位与拍照位、PLC 指令清单、上位机接口、工具列表 ├ 工具库（按分类，一整栏）├ 中：钉图条、图、读数条 ├ 右：选中工具的参数 ┤
// 控件都有 objectName（验收用例按名字找）和悬停说明（硬规则 12）
#pragma once

#include <QHash>
#include <QPixmap>
#include <QWidget>
#include <functional>

#include "gw/core/Image.h"
#include "gw/core/Model.h"
#include "gw/core/Tool.h"

class QComboBox;
class QGridLayout;
class QHBoxLayout;
class QLabel;
class QListWidget;
class QPushButton;
class QStackedWidget;
class QTreeWidget;
class QVBoxLayout;
class QTableWidget;
class QScrollArea;

namespace gw {

class AppController;
class ImageCanvas;
class ProfileWidget;
class ToolLibrary;
struct EditShape;

class SetupView : public QWidget {
    Q_OBJECT

public:
    // 20261125 ZJH 结果区表格子里的控件得焦点时把表的当前行设成那一行（〔删这一行〕删对行，评审发现）
    bool eventFilter(QObject* pWatched, QEvent* pEvent) override;
    explicit SetupView(AppController& controller, QWidget* pParent = nullptr);

    void refresh();  // 20261119 ZJH 控制器 changed 时调

    // 20261119 ZJH 选本地图片 / 图片文件夹的小框：参数 bFolder - 选文件夹还是选一张图；strStartDir - 从哪个目录开始
    // 返回选中的路径，取消返回空。缺省弹系统的选择框；用例换成直接返回路径的函数
    using PathPicker = std::function<QString(bool bFolder, const QString& strStartDir)>;
    void setPathPicker(PathPicker fnPicker) { m_fnPickPath = std::move(fnPicker); }

protected:
    void resizeEvent(QResizeEvent* pEvent) override;  // 20261120 ZJH 右栏宽度跟着窗口宽度走

private:
    QWidget* buildStepBar();
    QWidget* buildLeft();
    QWidget* buildLibrary();  // 20261126 ZJH 工具库那一栏
    QWidget* buildCenter();
    QWidget* buildRight();
    void refreshSteps();
    void refreshLeft();
    void refreshCenter();
    void refreshRight();
    void buildToolPanel();                      // 20261119 ZJH 右栏：选中工具（换工具时重建）
    void buildShotPanel();                      // 20261119 ZJH 右栏：拍照位设置
    void relaxRightWidths();                    // 20261120 ZJH 右栏输入框不按最大值撑宽，整行放得进右栏
    void updateShotPanelValues();               // 20261119 ZJH 右栏拍照位设置：只刷新值，不重建
    QString shotPanelSignature();               // 20261119 ZJH 拍照位设置面板是照什么建的（拍照位、品种、方案里的相机）
    void refreshPlcPage();                      // 20261119 ZJH PLC 指令清单页：基址、寄存器表、拍照号表
    void refreshPlcRows();                      // 20261125 ZJH PLC 指令清单页的结果区逐行表（当前拍照位）
    void applyPlcRows();                        // 20261125 ZJH 结果区逐行表里改了一格：整张表提交
    void refreshPlcValues();                    // 20261123 ZJH PLC 指令清单页：寄存器表的实时值（定时刷）
    void refreshPlcConn();                      // 20261123 ZJH PLC 指令清单页：连接设置的值和状态
    void layoutPlcConn(int nCols);              // 20261128 ZJH 连接设置八项一排摆几个（宽 4、窄 2，待确认 F3）
    int plcConnWideWidth() const;               // 20261128 ZJH 连接设置一排 4 个最少要多宽
    void applyPlcConn();                        // 20261123 ZJH 连接设置改了：提交
    QWidget* buildPlcConn(QWidget* pParent);    // 20261123 ZJH 连接设置那一行
    QWidget* buildPlcManual(QWidget* pParent);  // 20261123 ZJH 手动发指令、寄存器读写
    void buildSavePanel();                      // 20261123 ZJH 拍照位设置里的存图、存储
    // 20261126 ZJH 蓝膜（实现在 SetupViewFilm.cpp）
    void buildArrayBox();         // 20261126 ZJH 拍照位设置里阵列（拍角）那一块
    void updateArrayBoxValues();  // 20261126 ZJH 只刷新值
    // 20261126 ZJH 对位（docs/17 第 5 节；实现在 SetupViewAlign.cpp）
    void buildAlignBox();                             // 20261126 ZJH 拍照位设置里对位那一块
    void updateAlignBoxValues();                      // 20261126 ZJH 只刷新值
    QWidget* buildAlignCalibBox(QWidget* pParent);    // 20261126 ZJH 标定页里对位标定那一块
    void refreshAlignCalibBox(const Camera& camera);  // 20261126 ZJH 只刷新值
    // 20261128 ZJH UVW 平台（docs/20 第 2 节）：对位那一块里的平台、三根轴、回什么
    void buildUvwRows(QWidget* pBox, QGridLayout* pLayout, int& nRow);
    void updateUvwRows(QWidget* pBox, const Shot& shot);
    // 20261128 ZJH 机器人取料（docs/20 第 3 节；实现在 SetupViewRobot.cpp）：一图多件那一块下面
    void buildRobotBox();
    void updateRobotBoxValues();
    // 20261128 ZJH 镜头畸变（docs/20 第 4 节；实现在 SetupViewCalib.cpp）：标定页标定板那一栏下面
    QWidget* buildLensBox(QWidget* pParent);
    void refreshLensBox(const Camera& camera, bool bPlate, bool bHasImage);
    // 20261126 ZJH 标定页（左栏〔标定〕进来，单独一页；实现在 SetupViewCalib.cpp）：按相机做 PLC 九点标定的 Mark 模板、
    // 吸嘴偏移、走位设置、九个点的残差；标定板（棋盘格、圆点）手动标定
    QWidget* buildCalibPage();
    void refreshCalibPage();       // 20261126 ZJH 只刷新值、图
    void updateCameraMmEnabled();  // 20261126 ZJH 图像源面板：做过九点标定的相机，像素当量那两格标灰
    void updateSavePanelValues();
    void applyCameraChoice(const QString& strData);  // 20261123 ZJH 图像源下拉里选了海康相机
    void applyTriggerChoice();                       // 20261123 ZJH 图像源里改了触发方式
    void updateToolPanelValues();                    // 20261119 ZJH 右栏：只刷新值和状态，不重建
    void onShapeDragged(const EditShape& shape);
    // 20261126 ZJH 画笔一行（涂掉、擦回、笔大小、清空）；strPaintTip 是〔涂掉〕的悬停说明
    QHBoxLayout* buildBrushRow(int nToolId, const QString& strPaintTip);
    void onRectDrawn(int nMode, const QRectF& rcImage);  // 20261120 ZJH 图上拖出了新框（训练区域、搜索区域）
    // 20261120 ZJH 模板特征图：训练图上训练区域那一块摆正、叠上模板轮廓，缩到给定大小以内；没有返回空
    QPixmap templateFeatureImage(const ToolEntry& tool, const ParamSet& params, int nMaxW, int nMaxH);
    void showError(const QString& strErr);
    void pickCameraSource(bool bFolder);  // 20261119 ZJH 图像源：选图片或文件夹，选好换来源并抓一帧
    QWidget* buildPlcPage();
    QWidget* buildHostApiPage();

    AppController& m_ctrl;
    QWidget* m_pStepBar = nullptr;
    QList<QPushButton*> m_listStepButtons;
    QLabel* m_pStepHint = nullptr;
    QLabel* m_pFrameVerdict = nullptr;
    QLabel* m_pPinInfo = nullptr;   // 20261126 ZJH 钉图条左边：调机图（钉住），一图多件时写在第几件上调
    QLabel* m_pPinWhere = nullptr;  // 20261126 ZJH 钉图条右边：工位 › 拍照位 · 品种
    int m_nExposureDragSerial = 0;  // 20261126 ZJH 曝光拖动条第几次按住拖（每次按下加 1，撤销合并键用）
    QTreeWidget* m_pShotTree = nullptr;
    QListWidget* m_pToolList = nullptr;
    ToolLibrary* m_pLibrary = nullptr;  // 20261126 ZJH 工具库那一栏
    bool m_bNarrow = false;             // 20261127 ZJH 调机画面现在是不是窄到工具库要自己收起
    bool m_bLibraryAutoFolded = false;  // 20261127 ZJH 工具库现在收着是软件因为窄收的（变宽了要自己展开）
    QStackedWidget* m_pCenterStack = nullptr;
    ImageCanvas* m_pCanvas = nullptr;
    QPushButton* m_pBtnGrab = nullptr;
    QPushButton* m_pBtnGrabBad = nullptr;
    QComboBox* m_pBurstFrame = nullptr;  // 20261124 ZJH 连拍钉的是第几张
    QComboBox* m_pPinCorner = nullptr;   // 20261126 ZJH 阵列（拍角）：钉的这张图是角几
    QLabel* m_pReadout = nullptr;
    ProfileWidget* m_pProfile = nullptr;
    QWidget* m_pPlcPage = nullptr;
    QTableWidget* m_pPlcTable = nullptr;
    QWidget* m_pPlcRowsBox = nullptr;    // 20261125 ZJH 结果区逐行定那一块
    QTableWidget* m_pPlcRows = nullptr;  // 20261125 ZJH 结果区逐行表
    QString m_strPlcRowsSig;             // 20261125 ZJH 结果区表上次建控件时的签名：没变不重建（正在改的格子不丢焦点）
    QLabel* m_pPlcBadge = nullptr;       // 20261119 ZJH 连通测过没有
    QLabel* m_pPlcStationLabel = nullptr;      // 20261119 ZJH 寄存器表是哪个工位的
    QWidget* m_pPlcBases = nullptr;            // 20261119 ZJH 各工位基址那几行的容器
    QVBoxLayout* m_pPlcBasesLayout = nullptr;  // 20261119 ZJH 上面容器的布局
    QString m_strPlcBasesSig;                  // 20261119 ZJH 基址那几行是照哪些工位建的
    QLabel* m_pPlcOverlap = nullptr;           // 20261119 ZJH 寄存器区重叠的提醒
    QTableWidget* m_pPlcShots = nullptr;       // 20261119 ZJH 拍照号对照表
    QWidget* m_pPlcConn = nullptr;             // 20261123 ZJH 连接设置那一行（协议、IP、端口……）
    QLabel* m_pPlcState = nullptr;             // 20261123 ZJH 连接状态
    QLabel* m_pPlcManualResult = nullptr;      // 20261123 ZJH 手动发指令的结果
    QLabel* m_pPlcRwResult = nullptr;          // 20261123 ZJH 寄存器读写的结果
    QTimer* m_pPlcTimer = nullptr;             // 20261123 ZJH 寄存器表实时值每 200 ms 刷新
    QPushButton* m_pBtnLive = nullptr;         // 20261123 ZJH 〔实时〕

    // 20261128 ZJH PLC 指令清单窄的时候连接设置换成一排两个（待确认 F3）
    QList<std::pair<QLabel*, QWidget*>> m_listPlcConnCells;  // 20261128 ZJH 连接设置的八项：标签和控件
    int m_nPlcConnCols = 4;                                  // 20261128 ZJH 连接设置现在一排摆几个
    QScrollArea* m_pPlcScroll = nullptr;                     // 20261128 ZJH PLC 指令清单整页外面那层滚动区
    QWidget* m_pHostPage = nullptr;
    QWidget* m_pCalibPage = nullptr;        // 20261126 ZJH 标定页（中间那一叠里的第 4 页）
    ImageCanvas* m_pCalibCanvas = nullptr;  // 20261126 ZJH 标定页上的图
    QScrollArea* m_pRightScroll = nullptr;
    QWidget* m_pRightContent = nullptr;
    PathPicker m_fnPickPath;  // 20261119 ZJH 选路径的小框（见 setPathPicker）
    // 20261124 ZJH PLC 指令码表的一行
    struct PlcCommandRow {
        QString strName;    // 20261124 ZJH 指令
        int nCode = 0;      // 20261124 ZJH 指令码
        QString strParam1;  // 20261124 ZJH 参数 1
        QString strParam2;  // 20261124 ZJH 参数 2
    };
    static const QList<PlcCommandRow>& plcCommandRows();
    QByteArray plcExportCsv();  // 20261124 ZJH 导出给 PLC 工程师的寄存器表
    QVBoxLayout* m_pRightLayout = nullptr;
    int m_nPanelToolId = -1;            // 20261119 ZJH 右栏现在建的是哪个工具（-1 未建；0 拍照位设置）
    int m_nPanelRecipe = -1;            // 20261119 ZJH 右栏建时的品种
    QString m_strShotPanelSig;          // 20261119 ZJH 拍照位设置面板建时的签名
    QString m_strDragKey;               // 20261119 ZJH 当前这次拖动的合并键
    int m_nDragSerial = 0;              // 20261119 ZJH 拖动序号（每次按下换一个合并键）
    bool m_bRefreshing = false;         // 20261119 ZJH 刷新中：控件改值不当成用户修改
    QByteArray m_baTrainImageKey;       // 20261120 ZJH 解过的训练图是哪份字节（缓存键）
    Image m_imgTrainCached;             // 20261120 ZJH 解过的训练图
    QHash<QString, int> m_mapTabIndex;  // 20261120 ZJH 右栏每类工具上次停在哪一页（换工具、重建时恢复）
    int m_nBrushMode = 0;               // 20261120 ZJH 画笔：0 不画、1 涂掉、2 擦回
    double m_dBrushRadius = 15;         // 20261120 ZJH 笔的半径（图像像素）
};

}  // namespace gw
