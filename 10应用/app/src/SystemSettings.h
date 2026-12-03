// 20261128 ZJH 系统设置（顶栏〔系统设置〕点开的一层小框）：整个方案的存图和记录、每个拍照位存不存图、和 PLC 的通讯、
// 各拍照位的用途和平台类型（XYθ、UVW、相机随轴、机器人取料）、按相机的标定（和调机〔标定〕是同一页）。
// 原来散在调机画面的拍照位设置和 PLC 指令清单里，集中到这里；改了就生效、进撤销（硬规则 2），没有“确定”“应用”
#pragma once

#include <QDialog>
#include <functional>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QSpinBox;
class QTabWidget;
class QTableWidget;
class QTimer;

namespace gw {

class AppController;

class SystemSettingsDialog : public QDialog {
    Q_OBJECT

public:
    // 20261128 ZJH 几页：存图和记录、通信、平台类型、标定（顺序就是页签的顺序）
    enum Page { PageStorage = 0, PageComm = 1, PageStage = 2, PageCalib = 3 };

    SystemSettingsDialog(AppController& controller, QWidget* pParent);

    void showPage(int nPage);  // 20261128 ZJH 翻到第几页（PLC 指令清单里点〔连接设置…〕翻到通信）
    // 20261128 ZJH 标定页：调机里〔标定〕那一页借过来放进第 PageCalib 页（同一个控件，关框时主窗口收回去）；
    // fnRefresh 照方案刷新那一页。pPage 空时不加这一页
    void setCalibPage(QWidget* pPage, std::function<void()> fnRefresh);

protected:
    // 20261128 ZJH 打开时按主窗口的大小定自己多大、摆在正中：1024 宽、矮屏幕上也不伸出窗口
    void showEvent(QShowEvent* pEvent) override;

private:
    // 20261128 ZJH 存图和记录：开机自动开始、存图目录、盘满删图、保留天数、每个拍照位存不存图
    QWidget* buildStoragePage();
    QWidget* buildCommPage();               // 20261128 ZJH 通信：协议、IP、端口、软元件、小数位、各项时间、连没连上
    void refresh();                         // 20261128 ZJH 方案、撤销、登录变了：照方案刷新各页的值
    void refreshStorage();                  // 20261128 ZJH 存图和记录那几项
    void refreshSaveTable();                // 20261128 ZJH 每个拍照位存不存图那张表（拍照位变了才重建）
    void refreshComm();                     // 20261128 ZJH 通信那几项
    void refreshPlcState();                 // 20261128 ZJH 连没连上那一句（定时刷：连接是后台在连）
    void applyStorage();                    // 20261128 ZJH 存图目录、盘满删图、保留天数改了：提交
    void applyShotSave(int nShotId);        // 20261128 ZJH 表里拍照位 nShotId 那一行改了：提交
    void applyPlc();                        // 20261128 ZJH 通信改了：提交
    void showError(const QString& strErr);  // 20261128 ZJH 框底下一句红字说原因（几秒后消失）
    void showNote(const QString& strText);  // 20261128 ZJH 框底下一句提示（软件的 toast；几秒后消失）
    void fitToHost();                       // 20261128 ZJH 按主窗口和当前页定大小、摆正中（标定页大一些）
    // 20261128 ZJH 平台类型。20261202 ZJH 对位按工位配（用户 2026-12-02 定）：上面一张表一个工位一行，选对位方式、算法、
    // 目标、平台类型；下面一张表一个拍照位一行，选用途（对位抓点的再选抓对象还是抓目标）；最下面填选中工位的 UVW 三根轴
    QWidget* buildStagePage();
    void refreshStageTable();       // 20261128 ZJH 两张表（工位、拍照位、用途变了才重建）
    void refreshStageDetail();      // 20261128 ZJH 表下面选中那个工位的平台参数
    void applyPieces(int nShotId);  // 20261128 ZJH 表里拍照位 nShotId 的用途改了：提交
    void applyStage(int nShotId);   // 20261128 ZJH 表里拍照位 nShotId 的细项（抓对象 / 目标、接不接机器人）改了：提交
    void applyStationAlign(
        int nStationId);    // 20261202 ZJH 表里工位 nStationId 的对位方式、算法、目标、平台类型改了：提交
    void applyUvwDetail();  // 20261128 ZJH 下面的三根轴、回什么改了：提交
    void applyUvwPreset();  // 20261128 ZJH 〔按排法填〕：按排法和支点距离填三根轴

    AppController& m_ctrl;
    QTabWidget* m_pTabs = nullptr;          // 20261128 ZJH 页签
    QLabel* m_pLockNote = nullptr;          // 20261128 ZJH 现在为什么不能改（生产中、级别不够）；能改时藏着
    QLabel* m_pError = nullptr;             // 20261128 ZJH 上一次没改成的原因
    QTimer* m_pErrorTimer = nullptr;        // 20261128 ZJH 原因几秒后清掉
    QTimer* m_pStateTimer = nullptr;        // 20261128 ZJH 连接状态每 0.5 秒刷一次
    QWidget* m_pStorageBox = nullptr;       // 20261128 ZJH 整个方案的存图和记录那几项（管理员才能改）
    QCheckBox* m_pAutoStart = nullptr;      // 20261128 ZJH 开机后自动开始生产
    QLineEdit* m_pRoot = nullptr;           // 20261128 ZJH 存图目录
    QSpinBox* m_pMinFree = nullptr;         // 20261128 ZJH 盘剩多少 GB 删旧图
    QSpinBox* m_pKeepDays = nullptr;        // 20261128 ZJH 图留几天
    QSpinBox* m_pRecordDays = nullptr;      // 20261128 ZJH 记录留几天
    QTableWidget* m_pSaveTable = nullptr;   // 20261128 ZJH 每个拍照位存不存图
    QString m_strSaveSig;                   // 20261128 ZJH 存图表上次是照哪些拍照位建的（没变不重建，正在点的下拉不丢）
    QWidget* m_pCommBox = nullptr;          // 20261128 ZJH 通信那几项
    QComboBox* m_pPlcKind = nullptr;        // 20261128 ZJH 协议
    QLineEdit* m_pPlcHost = nullptr;        // 20261128 ZJH IP
    QSpinBox* m_pPlcPort = nullptr;         // 20261128 ZJH 端口
    QSpinBox* m_pPlcUnit = nullptr;         // 20261126 ZJH Modbus 站号（只有 Modbus TCP 时能填）
    QComboBox* m_pPlcDevice = nullptr;      // 20261128 ZJH 软元件
    QSpinBox* m_pPlcDecimals = nullptr;     // 20261128 ZJH 小数位
    QSpinBox* m_pPlcTimeout = nullptr;      // 20261128 ZJH 读写超时
    QSpinBox* m_pPlcPoll = nullptr;         // 20261128 ZJH 轮询间隔
    QSpinBox* m_pPlcAck = nullptr;          // 20261128 ZJH 等取走超时
    QLabel* m_pPlcState = nullptr;          // 20261128 ZJH 连没连上
    QTableWidget* m_pAlignTable = nullptr;  // 20261202 ZJH 每个工位的对位：对位方式、算法、目标、平台类型
    QTableWidget* m_pStageTable = nullptr;  // 20261128 ZJH 每个拍照位的用途
    QString m_strStageSig;                  // 20261128 ZJH 两张表上次是照哪些工位、拍照位建的
    int m_nStageShotId = 0;                 // 20261128 ZJH 拍照位表里选中的拍照位
    int m_nStageStationId = 0;              // 20261202 ZJH 选中的工位（下面的平台参数是它的）
    QWidget* m_pStageDetail = nullptr;      // 20261128 ZJH 选中那个工位的平台参数那一块
    QLabel* m_pStageDetailTitle = nullptr;  // 20261128 ZJH 那一块的标题（哪个工位）
    QLabel* m_pStageDetailNote = nullptr;   // 20261128 ZJH 这种平台还要做什么、在哪做
    QWidget* m_pUvwBox = nullptr;           // 20261128 ZJH UVW：排法、三根轴、回什么
    QComboBox* m_pUvwPreset = nullptr;      // 20261128 ZJH 排法预设 XXY / XYY
    QDoubleSpinBox* m_pUvwRadius = nullptr;    // 20261128 ZJH 排法预设用的支点离中心多远
    QDoubleSpinBox* m_arrUvwSpins[3][3] = {};  // 20261128 ZJH U、V、W 三根轴 × 支点 X、支点 Y、驱动方向
    QComboBox* m_pUvwReply = nullptr;          // 20261128 ZJH UVW 回什么
    QWidget* m_pCalibPage = nullptr;           // 20261128 ZJH 借来的标定页（调机〔标定〕那一页）
    std::function<void()> m_fnRefreshCalib;    // 20261128 ZJH 刷新标定页
    bool m_bRefreshing = false;                // 20261128 ZJH 刷新中：控件改值不当成人改的
};

}  // namespace gw
