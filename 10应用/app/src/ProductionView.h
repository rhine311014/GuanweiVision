// 20261119 ZJH 生产画面（docs/03 第 1 节“生产”）
// 每个拍照位一块图（1 个占满，2–4 个两列，更多三列），标题有工位、拍照位名、相机、OK/NG 计数、本次结果；
// 右栏：全线判定大字（OK / NG / 等件 / 未启动）、检查项表（悬停看原因）、报警页签（带未确认数）。生产中不能改任何参数
// 20261123 ZJH P2：右栏顶上 PLC 状态；图块标题写相机掉没掉线；加「记录」页签（筛选、看一条、打开图、导出 CSV）
// 20261128 ZJH 用户 2026-11-28：底下的测量统计能收起、能切表格 / 折线图 / 柱状图；右栏能收起；图块按图的比例排，不留空列。
// 收没收起、看哪种图记在数据目录的 ui.json 里，下次打开照旧
// 20261128 ZJH 用户 2026-11-28：图块之间留缝、各有边框，顶上单独一条标题栏写工位拍照位；双击图块上面的标题栏弹那个工位拍照位的报警和记录
// 20261128 ZJH 用户 2026-11-28：一个工位的图要在一起，不要一字排开：每个工位一个框，顶上一条标题栏写工位名，右边写这个工位的
// 状态（未启动 / 等件 / OK / NG / 停线；右栏顶上的大字去掉）；测量和 CPK 照旧在最底下汇总成一张表（用户第二轮看过定的）。
// 右栏 PLC 状态那一行有〔隐藏〕，收起后右边把手写〔展开〕
#pragma once

#include <QMap>
#include <QPointer>
#include <QWidget>
#include <functional>

#include "gw/store/RecordDb.h"

class QDialog;
class QLabel;
class QGridLayout;
class QTableWidget;
class QListWidget;
class QTabWidget;
class QPushButton;
class QComboBox;
class QTimer;
class QResizeEvent;
class QStackedWidget;

class QLineEdit;
class QSpinBox;

namespace gw {

class AppController;
class ArrayTile;
class ImageCanvas;
class MeasureChart;

class ProductionView : public QWidget {
    Q_OBJECT

public:
    explicit ProductionView(AppController& controller, QWidget* pParent = nullptr);
    void refresh();         // 20261119 ZJH 方案、状态变了
    void refreshResults();  // 20261119 ZJH 来了新结果
    void refreshRecords();  // 20261123 ZJH 记录页签：按筛选重查
    void refreshOps();      // 20261124 ZJH 操作页签：最近 200 条谁做了什么
    void refreshStats();    // 20261125 ZJH 统计页签：各拍照位每项的均值、标准差、CPK（当前品种）
    // 20261128 ZJH 各工位框底下的测量值和 CPK 表：这个工位每项本件值、上下限、结论和最近 N 件的 CPK
    void refreshMeasure();
    // 20261123 ZJH 导出时选文件的小框（用例换成直接给路径）；不设用系统的保存框
    using SavePicker = std::function<QString(const QString& strSuggested)>;
    void setSavePicker(SavePicker fnPicker) { m_fnPickSave = std::move(fnPicker); }
    // 20261128 ZJH 全线判定（未启动 / 等件 / OK / NG / 停线）和它的颜色（ok / ng / idle）：右栏收起时顶栏照着显示
    QString lineText() const;
    QString lineState() const;
    bool sideShown() const;  // 20261128 ZJH 右栏现在展没展开（停线时一定展开）

Q_SIGNALS:
    void lineStateChanged();  // 20261128 ZJH 全线判定变了、右栏收起或展开了

protected:
    bool eventFilter(QObject* pWatched, QEvent* pEvent) override;
    void resizeEvent(QResizeEvent* pEvent) override;  // 20261128 ZJH 窗口变矮、变高时换窄屏 / 宽屏的统计收起状态

private:
    void rebuildTiles();
    void showRecordDetail(int nRow);  // 20261128 ZJH 记录页签：说明、打开图换成第 nRow 行那一条
    void packTiles();                 // 20261128 ZJH 图块按图的比例收在中间，不留空列
    void applyPanels();               // 20261128 ZJH 按记下的状态收起、展开统计和右栏，换图表
    // 20261128 ZJH 底下统计现在展没展开：窄屏（窗口不到 s_nNarrowHeight 高）和宽屏各记各的（用户 2026-11-28：窄屏缺省收起）
    bool measureShown() const { return m_bNarrow ? m_bMeasureShownNarrow : m_bMeasureShown; }
    void setMeasureShown(bool bShown);
    void loadUiState();  // 20261128 ZJH 读 ui.json
    void saveUiState();  // 20261128 ZJH 写 ui.json（人点了才写）
    // 20261128 ZJH 双击图块标题栏：弹一个小框看这个工位拍照位的报警和最近的记录（开着时每秒刷新，不挡生产）
    void showShotDetail(int nShotId);

    AppController& m_ctrl;
    QGridLayout* m_pTileGrid = nullptr;
    QMap<int, ImageCanvas*> m_mapCanvas;  // 20261119 ZJH 拍照位 -> 图块
    // 20261125 ZJH 按相机分段的拍照位：拍照位 id -> 每段（相机 id、它那块图）；第一块同时在 m_mapCanvas 里
    QMap<int, QList<std::pair<int, ImageCanvas*>>> m_mapSegmentCanvas;
    // 20261125 ZJH 按相机分段的拍照位：每块图上方的标题（相机名、这个位置这一拍 OK / NG），顺序同 m_mapSegmentCanvas
    QMap<int, QList<QLabel*>> m_mapSegmentTitle;
    QMap<int, QLabel*> m_mapTitle;  // 20261119 ZJH 拍照位 -> 标题
    // 20261126 ZJH 阵列（拍角）拍照位：图块换成阵列图（docs/09 第 6 节）；这些拍照位不在 m_mapCanvas 里
    QMap<int, ArrayTile*> m_mapArrayTile;
    QString m_strTileSignature;  // 20261119 ZJH 图块对应的拍照位列表（变了才重建）
    QLabel* m_pVerdict = nullptr;
    QTableWidget* m_pItems = nullptr;
    QTabWidget* m_pTabs = nullptr;
    QListWidget* m_pAlarms = nullptr;
    QLabel* m_pStopLabel = nullptr;
    QPushButton* m_pReset = nullptr;
    QLabel* m_pPlcLabel = nullptr;           // 20261123 ZJH PLC 状态
    QLabel* m_pRunNote = nullptr;            // 20261126 ZJH 右栏底下的说明：谁来触发、改参数去调机
    QWidget* m_pRecordPage = nullptr;        // 20261123 ZJH 记录页签
    QComboBox* m_pRecResult = nullptr;       // 20261123 ZJH 筛选：结果
    QComboBox* m_pRecRange = nullptr;        // 20261123 ZJH 筛选：时间段
    QComboBox* m_pRecRecipe = nullptr;       // 20261123 ZJH 筛选：品种
    QComboBox* m_pRecShot = nullptr;         // 20261123 ZJH 筛选：工位、拍照位
    QLineEdit* m_pRecSerial = nullptr;       // 20261125 ZJH 筛选：序列号里含这段
    QSpinBox* m_pRecCavity = nullptr;        // 20261125 ZJH 筛选：腔体号（0 = 全部）
    QTableWidget* m_pRecTable = nullptr;     // 20261123 ZJH 记录表
    QLabel* m_pRecDetail = nullptr;          // 20261123 ZJH 选中一条的各项数值、图
    QLabel* m_pRecCount = nullptr;           // 20261123 ZJH 一共几条
    QPushButton* m_pRecOpen = nullptr;       // 20261123 ZJH 打开图
    QTimer* m_pRecTimer = nullptr;           // 20261123 ZJH 生产中每秒重查一次
    QString m_strRecipeSig;                  // 20261123 ZJH 品种下拉是照哪些品种建的
    SavePicker m_fnPickSave;                 // 20261123 ZJH 导出选文件
    RecordFilter m_filterRec;                // 20261123 ZJH 记录页签现在的筛选（导出用同一个）
    QList<RecordRow> m_listRecRows;          // 20261128 ZJH 记录表里现在列的各条（顺序同表的行）
    qint64 m_nRecPickedId = 0;               // 20261128 ZJH 人点的那一条的记录号；0 = 没点（选中跟着最新的）
    QString m_strRecFilterSig;               // 20261128 ZJH 上次刷新的筛选（换了就不再跟人点的那一条）
    QWidget* m_pOpsPage = nullptr;           // 20261124 ZJH 操作页签（docs/08 第 5 节）
    QTableWidget* m_pOpsTable = nullptr;     // 20261124 ZJH 操作记录表
    QWidget* m_pStatsPage = nullptr;         // 20261125 ZJH 统计页签（docs/11 Q18）
    QTableWidget* m_pStatsTable = nullptr;   // 20261125 ZJH 每项一行
    QComboBox* m_pStatsCavity = nullptr;     // 20261125 ZJH 看全部腔体还是某个腔体
    QMap<int, QLabel*> m_mapStationVerdict;  // 20261128 ZJH 工位 id -> 工位标题栏右边的状态
    QWidget* m_pTiles = nullptr;             // 20261128 ZJH 放图块的那块
    // 20261128 ZJH 图块排在这一块里，它居中放在 m_pTiles 里；按图的比例收窄时只限它最宽多少（不撑大最小宽度）
    QWidget* m_pTileInner = nullptr;
    // 20261128 ZJH 一个工位的测量与 CPK（用户 2026-11-28：按工位统计，放在这个工位框里的底下）
    struct StationMeasure {
        QStackedWidget* pStack = nullptr;  // 20261128 ZJH 表格、图表两页
        QTableWidget* pTable = nullptr;    // 20261125 ZJH 测量值和 CPK 表（用户要生产画面上一眼看到）
        MeasureChart* pChart = nullptr;    // 20261128 ZJH 折线图、柱状图
        bool bHasItems = false;            // 20261128 ZJH 这个工位有没有尺寸测量项（没有就不显示）
    };
    QMap<int, StationMeasure> m_mapStationMeasure;  // 20261128 ZJH 工位 id -> 它框里的测量与 CPK
    QWidget* m_pMeasurePanel = nullptr;             // 20261128 ZJH 最底下一条：测量与 CPK 的切换、收起（各工位共用）
    QPushButton* m_pSideHide = nullptr;             // 20261128 ZJH 右栏里明显的〔隐藏〕（用户找不到细把手）
    QPushButton* m_pViewButtons[3] = {};            // 20261128 ZJH 表格、折线图、柱状图三个切换
    QPushButton* m_pMeasureFold = nullptr;          // 20261128 ZJH 收起、展开统计
    QWidget* m_pRight = nullptr;                    // 20261128 ZJH 右栏
    QPushButton* m_pSideToggle = nullptr;           // 20261128 ZJH 右栏的把手
    bool m_bMeasureShown = true;                    // 20261128 ZJH 宽屏时统计展开（缺省展开）
    bool m_bMeasureShownNarrow = false;             // 20261128 ZJH 窄屏时统计展开（缺省收起，用户 2026-11-28 定）
    bool m_bNarrow = false;                         // 20261128 ZJH 现在算不算窄屏
    int m_nMeasureView = 0;                         // 20261128 ZJH 0 表格、1 折线图、2 柱状图（缺省表格）
    bool m_bSideShown = true;                       // 20261128 ZJH 右栏展开（缺省展开）
    QString m_strLineText;                          // 20261128 ZJH 上次的全线判定（变了才发信号）
    bool m_bPackPending = false;                    // 20261128 ZJH 已经约了下一轮排图块
    QPointer<QDialog> m_pDetail;                    // 20261128 ZJH 开着的工位拍照位详细小框（只开一个）
};

}  // namespace gw
