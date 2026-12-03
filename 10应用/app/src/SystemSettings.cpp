// 20261128 ZJH 系统设置小框的实现（见 SystemSettings.h）
#include "SystemSettings.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

#include "AppController.h"
#include "gw/core/Align.h"
#include "gw/core/PlcSettings.h"
#include "gw/core/Uvw.h"

namespace gw {

namespace {

// 20261128 ZJH 设名字和悬停说明（硬规则 12：每个控件有悬停说明；用例按名字找）
template <typename W>
W* named(W* pWidget, const QString& strName, const QString& strTip) {
    pWidget->setObjectName(strName);
    pWidget->setToolTip(strTip);
    return pWidget;
}

constexpr int s_nWantWidth = 820;           // 20261128 ZJH 小框想要多宽（主窗口够大时）
constexpr int s_nWantHeight = 680;          // 20261128 ZJH 小框想要多高
constexpr int s_nWindowMargin = 24;         // 20261128 ZJH 小框四边离主窗口边至少留这么多
constexpr int s_nSaveTableMaxHeight = 260;  // 20261128 ZJH 存图表最高这么多像素（拍照位多了在表里滚）
constexpr int s_nErrorShowMs = 6000;        // 20261128 ZJH 没改成的原因显示几毫秒
constexpr int s_nStatePollMs = 500;         // 20261128 ZJH 连接状态多久刷一次

constexpr int s_nStageTableMaxHeight = 200;  // 20261128 ZJH 平台类型表最高这么多像素（下面还要放选中那一行的参数）
constexpr int s_nCalibMinWidth = 960;        // 20261128 ZJH 标定页想要多宽（右边一栏定宽 420，再给图留地方）
constexpr int s_nCalibMinHeight = 760;       // 20261128 ZJH 标定页想要多高

// 20261128 ZJH 拍照位表的列
enum StageColumn { StColStation = 0, StColShot, StColUse, StColType, StColCount };
// 20261202 ZJH 工位对位表的列
enum AlignColumn { AlColStation = 0, AlColMode, AlColMethod, AlColTarget, AlColStage, AlColShots, AlColCount };

// 20261128 ZJH 用途（「一张图几件」）：显示的字、存进方案的值（和拍照位设置里的下拉一样）
const QList<std::pair<QString, QString>> s_listPieces{{QStringLiteral("单件检测"), QStringLiteral("single")},
                                                      {QStringLiteral("一图多件"), QStringLiteral("multi")},
                                                      {QStringLiteral("阵列拍角"), QStringLiteral("array")},
                                                      {QStringLiteral("对位抓点"), QStringLiteral("align")}};

// 20261128 ZJH 平台类型下拉的值：工位的对位（机构 + 平台合成一项）
const QString s_strTypeXyt = QStringLiteral("xyt");        // 20261128 ZJH 相机固定、XYθ 平台带产品动
const QString s_strTypeUvw = QStringLiteral("uvw");        // 20261128 ZJH 相机固定、UVW 平台带产品动
const QString s_strTypeMoving = QStringLiteral("moving");  // 20261128 ZJH 相机移动、产品不动
const QString s_strUvwCustom = QStringLiteral("custom");   // 20261128 ZJH UVW 三根轴不是两种常见排法（调机里逐根填的）
constexpr double s_dUvwDefaultRadius = 60;  // 20261128 ZJH 换排法时认不出现在的支点距离就用它（mm，和调机里的缺省一样）
constexpr double s_dUvwMatchTol = 1e-6;     // 20261128 ZJH 认排法时坐标、方向差多少以内算一样

// 20261128 ZJH 三根轴是不是 strLayout 这种排法；是的话 dRadiusOut 给支点离中心多远
bool matchUvwLayout(const QList<UvwAxis>& listAxes, const QString& strLayout, double& dRadiusOut) {
    // 20261128 ZJH 支点距离的候选：各轴支点 X、Y 的绝对值（预设里支点坐标只有 0 和 ±r）
    for (const UvwAxis& axis : listAxes) {
        for (const double dCandidate : {std::abs(axis.dX), std::abs(axis.dY)}) {
            // 20261128 ZJH 0 不是支点距离
            if (dCandidate <= 0) {
                continue;
            }
            const QList<UvwAxis> listPreset = uvw::preset(strLayout, dCandidate);  // 20261128 ZJH 按这个距离的预设
            bool bSame = listPreset.size() == listAxes.size();                     // 20261128 ZJH 三根轴都对得上
            for (int i = 0; bSame && i < listAxes.size(); ++i) {
                bSame = std::abs(listPreset[i].dX - listAxes[i].dX) < s_dUvwMatchTol &&
                        std::abs(listPreset[i].dY - listAxes[i].dY) < s_dUvwMatchTol &&
                        std::abs(listPreset[i].dDirDeg - listAxes[i].dDirDeg) < s_dUvwMatchTol;
            }
            // 20261128 ZJH 对上了
            if (bSame) {
                dRadiusOut = dCandidate;
                return true;  // 20261128 ZJH 是这种排法
            }
        }
    }
    return false;  // 20261128 ZJH 不是这种排法
}

// 20261128 ZJH 三根轴是哪种常见排法：xxy | xyy | custom（都不是）；pRadiusOut 不空时给支点距离（认不出给 0）
QString uvwLayoutOf(const QList<UvwAxis>& listAxes, double* pRadiusOut = nullptr) {
    double dRadius = 0;  // 20261128 ZJH 认出来的支点距离
    QString strLayout = s_strUvwCustom;
    // 20261128 ZJH 先看 XXY，再看 XYY
    if (matchUvwLayout(listAxes, QStringLiteral("xxy"), dRadius)) {
        strLayout = QStringLiteral("xxy");
    } else if (matchUvwLayout(listAxes, QStringLiteral("xyy"), dRadius)) {
        strLayout = QStringLiteral("xyy");
    }
    if (pRadiusOut) {
        *pRadiusOut = dRadius;
    }
    return strLayout;  // 20261128 ZJH 返回排法
}

// 20261128 ZJH 存图表的列
enum SaveColumn { ColStation = 0, ColShot, ColMode, ColEvery, ColNgAll, ColJpg, ColCount };

// 20261128 ZJH 存图方式：显示的字、存进方案的值（和拍照位设置里的下拉一样）
const QList<std::pair<QString, QString>> s_listSaveModes{{QStringLiteral("不存"), QStringLiteral("none")},
                                                         {QStringLiteral("全部"), QStringLiteral("all")},
                                                         {QStringLiteral("只存 OK"), QStringLiteral("ok")},
                                                         {QStringLiteral("只存 NG"), QStringLiteral("ng")},
                                                         {QStringLiteral("抽样"), QStringLiteral("sample")}};

// 20261128 ZJH 一页的内容放进能上下滚的一块：屏幕矮时在里面滚，小框不伸出主窗口
QScrollArea* scrollPage(QWidget* pContent, const QString& strName, QWidget* pParent) {
    auto* pScroll = new QScrollArea(pParent);
    pScroll->setObjectName(strName);
    pScroll->setWidgetResizable(true);  // 20261128 ZJH 内容跟着滚动区放宽，只在放不下时竖着滚
    pScroll->setFrameShape(QFrame::NoFrame);
    pScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);  // 20261128 ZJH 不横着滚（1024 宽也排得下）
    pScroll->setWidget(pContent);
    return pScroll;  // 20261128 ZJH 返回这一页
}

// 20261128 ZJH 表要重建：旧行里的控件 Qt 稍后才删（可能正是它发的信号走到这里，不能当场删），先把名字去掉，
// 免得按名字找控件时找到快要删掉的旧控件
void forgetCellWidgets(QTableWidget* pTable) {
    for (int nRow = 0; nRow < pTable->rowCount(); ++nRow) {
        for (int nCol = 0; nCol < pTable->columnCount(); ++nCol) {
            if (QWidget* pCell = pTable->cellWidget(nRow, nCol)) {
                pCell->setObjectName(QString());
            }
        }
    }
}

// 20261128 ZJH 一个小标题（粗一点）加一句说明
QLabel* sectionTitle(const QString& strText, const QString& strName, const QString& strTip, QWidget* pParent) {
    auto* pLabel = named(new QLabel(strText, pParent), strName, strTip);
    pLabel->setStyleSheet(QStringLiteral("font-weight: bold;"));
    return pLabel;  // 20261128 ZJH 返回标题
}

}  // namespace

SystemSettingsDialog::SystemSettingsDialog(AppController& controller, QWidget* pParent)
    : QDialog(pParent), m_ctrl(controller) {
    setObjectName(QStringLiteral("systemSettingsDialog"));
    setWindowTitle(QStringLiteral("系统设置"));
    setModal(true);  // 20261128 ZJH 一层小框：开着时主窗口不能点（撤销、重做照样用快捷键）
    auto* pLayout = new QVBoxLayout(this);
    // 20261128 ZJH 为什么不能改：生产中、级别不够（能改时藏着）
    m_pLockNote = named(new QLabel(this), QStringLiteral("sysLockNote"), QStringLiteral("现在为什么改不了"));
    m_pLockNote->setWordWrap(true);
    m_pLockNote->setStyleSheet(QStringLiteral("color: #f0b040;"));
    pLayout->addWidget(m_pLockNote);
    m_pTabs = named(new QTabWidget(this), QStringLiteral("sysTabs"),
                    QStringLiteral("存图和记录：图存哪、留几天、每个拍照位存不存；通信：和 PLC 怎么连；"
                                   "平台类型：每个工位的对位方式（2V2 ~ 5V5）和平台（XYθ、UVW、相机随轴），"
                                   "每个拍照位的用途，一图多件接不接机器人；"
                                   "标定：九点、对位标定、手眼、标定板、镜头畸变"));
    m_pTabs->addTab(buildStoragePage(), QStringLiteral("存图和记录"));  // 20261128 ZJH 第 PageStorage 页
    m_pTabs->addTab(buildCommPage(), QStringLiteral("通信"));           // 20261128 ZJH 第 PageComm 页
    m_pTabs->addTab(buildStagePage(), QStringLiteral("平台类型"));      // 20261128 ZJH 第 PageStage 页
    pLayout->addWidget(m_pTabs, 1);
    // 20261128 ZJH 底下一行：没改成的原因、怎么撤销、〔关闭〕
    auto* pBottom = new QHBoxLayout();
    m_pError = named(new QLabel(this), QStringLiteral("sysError"), QStringLiteral("上一次没改成的原因"));
    m_pError->setWordWrap(true);
    m_pError->setStyleSheet(QStringLiteral("color: #ff5c5c;"));
    pBottom->addWidget(m_pError, 1);
    auto* pHint =
        named(new QLabel(QStringLiteral("改了就生效，Ctrl+Z 撤销"), this), QStringLiteral("sysHint"),
              QStringLiteral("这里改的都存进当前方案，改一项就生效、落盘；改错了按 Ctrl+Z 撤销、Ctrl+Y 重做"));
    pBottom->addWidget(pHint);
    auto* pClose = named(new QPushButton(QStringLiteral("关闭"), this), QStringLiteral("btnSysClose"),
                         QStringLiteral("关掉这个框（改过的已经生效，不用再点保存）"));
    connect(pClose, &QPushButton::clicked, this, &QDialog::accept);
    pBottom->addWidget(pClose);
    pLayout->addLayout(pBottom);
    // 20261128 ZJH 原因几秒后清掉
    m_pErrorTimer = new QTimer(this);
    m_pErrorTimer->setSingleShot(true);
    connect(m_pErrorTimer, &QTimer::timeout, m_pError, &QLabel::clear);
    // 20261128 ZJH 连接状态：后台在连，定时刷那一句
    m_pStateTimer = new QTimer(this);
    m_pStateTimer->setInterval(s_nStatePollMs);
    connect(m_pStateTimer, &QTimer::timeout, this, &SystemSettingsDialog::refreshPlcState);
    m_pStateTimer->start();
    // 20261128 ZJH 方案改了（这里改的、撤销重做、换方案、登录）：照方案刷新
    connect(&m_ctrl, &AppController::changed, this, &SystemSettingsDialog::refresh);
    // 20261128 ZJH 软件的一句提示（标定页、示教的结果）原来浮在主窗口底下，框开着时被挡住：框底下也写一份
    connect(&m_ctrl, &AppController::toast, this, &SystemSettingsDialog::showNote);
    // 20261128 ZJH 翻到标定页时框放大（标定要看图），翻回来缩回去
    connect(m_pTabs, &QTabWidget::currentChanged, this, [this] { fitToHost(); });
    refresh();
}

void SystemSettingsDialog::showPage(int nPage) {
    // 20261128 ZJH 页号越界不翻
    if (nPage >= 0 && nPage < m_pTabs->count()) {
        m_pTabs->setCurrentIndex(nPage);
    }
}

void SystemSettingsDialog::showEvent(QShowEvent* pEvent) {
    QDialog::showEvent(pEvent);
    fitToHost();  // 20261128 ZJH 按主窗口定大小、摆正中
}

void SystemSettingsDialog::fitToHost() {
    // 20261128 ZJH 标定页要看图：想要的大小大一些
    const bool bCalib = m_pCalibPage && m_pTabs->currentWidget() == m_pCalibPage;
    const int nWantW = bCalib ? s_nCalibMinWidth : s_nWantWidth;           // 20261128 ZJH 这一页想要多宽
    const int nWantH = bCalib ? s_nCalibMinHeight : s_nWantHeight;         // 20261128 ZJH 这一页想要多高
    QWidget* pHost = parentWidget() ? parentWidget()->window() : nullptr;  // 20261128 ZJH 主窗口
    // 20261128 ZJH 没有主窗口（单独开着）、还没显示：按想要的大小
    if (!pHost || !isVisible()) {
        resize(nWantW, nWantH);
        return;
    }
    const QRect rectHost = pHost->geometry();                                 // 20261128 ZJH 主窗口在屏幕上的位置和大小
    const int nMaxW = std::max(320, rectHost.width() - 2 * s_nWindowMargin);  // 20261128 ZJH 最宽
    const int nMaxH = std::max(320, rectHost.height() - 2 * s_nWindowMargin);  // 20261128 ZJH 最高
    // 20261128 ZJH 不比主窗口大（系统标题栏也算在里面：frameGeometry 比 geometry 多出的那一圈）
    const QSize sizeFrame = frameGeometry().size() - geometry().size();
    setMaximumSize(nMaxW - sizeFrame.width(), nMaxH - sizeFrame.height());
    resize(std::min(nWantW, maximumWidth()), std::min(nWantH, maximumHeight()));
    // 20261128 ZJH 摆在主窗口正中
    move(rectHost.center() - QPoint(frameGeometry().width() / 2, frameGeometry().height() / 2));
}

void SystemSettingsDialog::setCalibPage(QWidget* pPage, std::function<void()> fnRefresh) {
    // 20261128 ZJH 没借到（调机那一页正借给别处）：不加这一页
    if (!pPage) {
        return;
    }
    m_pCalibPage = pPage;
    m_fnRefreshCalib = std::move(fnRefresh);
    m_pTabs->addTab(pPage, QStringLiteral("标定"));  // 20261128 ZJH 第 PageCalib 页
    m_pTabs->setTabToolTip(PageCalib,
                           QStringLiteral("按相机标定：PLC 九点（标定 Mark 模板、对位标定的旋转中心、机器人手眼标定）、"
                                          "棋盘格 / 圆点 / HALCON 标定板（镜头畸变）；和调机里〔标定〕是同一页"));
    refresh();
}

// ================================================================ 存图和记录

QWidget* SystemSettingsDialog::buildStoragePage() {
    auto* pContent = new QWidget();
    auto* pLayout = new QVBoxLayout(pContent);
    // 20261128 ZJH ---- 整个方案：开机自动开始、存图目录、盘满删图、保留天数（管理员）
    m_pStorageBox = new QWidget(pContent);
    auto* pBox = new QVBoxLayout(m_pStorageBox);
    pBox->setContentsMargins(0, 0, 0, 0);
    m_pAutoStart = named(
        new QCheckBox(QStringLiteral("开机后自动开始生产（整个方案）"), m_pStorageBox), QStringLiteral("autoStart"),
        QStringLiteral("工控机断电重启后，软件打开这个方案就自己开始生产、等 PLC 的指令；"
                       "打开时有报警（文件坏了用了备份、相机开不了等）不自动开，等人看过再点〔开始〕"));
    connect(m_pAutoStart, &QCheckBox::toggled, this, [this](bool bOn) {
        // 20261128 ZJH 刷新时勾的不算
        if (m_bRefreshing) {
            return;
        }
        QString strErr;
        // 20261128 ZJH 没改成：说原因、勾改回去
        if (!m_ctrl.setAutoStart(bOn, strErr)) {
            showError(strErr);
            refreshStorage();
        }
    });
    pBox->addWidget(m_pAutoStart);
    pBox->addWidget(sectionTitle(QStringLiteral("存图和记录（整个方案）"), QStringLiteral("storageTitle"),
                                 QStringLiteral("图存哪、盘快满时怎么办、图和记录留几天；管理员才能改"),
                                 m_pStorageBox));
    auto* pForm = new QFormLayout();
    auto* pRootRow = new QHBoxLayout();
    m_pRoot = named(new QLineEdit(m_pStorageBox), QStringLiteral("storageRoot"),
                    QStringLiteral("图存在哪个目录下（下面按日期 / 工位 / 拍照位分）；空着就存在数据目录的 images 里"));
    auto* pPick = named(new QPushButton(QStringLiteral("选…"), m_pStorageBox), QStringLiteral("btnStorageRoot"),
                        QStringLiteral("选存图的目录"));
    pRootRow->addWidget(m_pRoot, 1);
    pRootRow->addWidget(pPick);
    pForm->addRow(QStringLiteral("存图目录"), pRootRow);
    m_pMinFree = named(new QSpinBox(m_pStorageBox), QStringLiteral("storageMinFree"),
                       QStringLiteral("存图的盘剩余低于这么多 GB 时，从最旧的日期删起（当天的不删），并报警"));
    m_pMinFree->setRange(0, 100000);
    m_pMinFree->setSuffix(QStringLiteral(" GB"));
    m_pKeepDays =
        named(new QSpinBox(m_pStorageBox), QStringLiteral("storageKeepDays"), QStringLiteral("图留几天，过了整天删掉"));
    m_pKeepDays->setRange(1, 3650);
    m_pKeepDays->setSuffix(QStringLiteral(" 天"));
    m_pRecordDays =
        named(new QSpinBox(m_pStorageBox), QStringLiteral("storageRecordDays"), QStringLiteral("记录库里的记录留几天"));
    m_pRecordDays->setRange(1, 3650);
    m_pRecordDays->setSuffix(QStringLiteral(" 天"));
    // 20261128 ZJH 一项一行：左边名字，右边数；名字也带悬停说明
    const QList<std::pair<QString, QSpinBox*>> listRows{{QStringLiteral("盘剩多少 GB 删旧图"), m_pMinFree},
                                                        {QStringLiteral("图留几天"), m_pKeepDays},
                                                        {QStringLiteral("记录留几天"), m_pRecordDays}};
    for (const auto& [strLabel, pSpin] : listRows) {
        pSpin->setKeyboardTracking(false);  // 20261128 ZJH 敲完（回车、点别处）才提交，不是每个键提交一次
        auto* pLabel = new QLabel(strLabel, m_pStorageBox);
        pLabel->setToolTip(pSpin->toolTip());
        pForm->addRow(pLabel, pSpin);
        connect(pSpin, &QSpinBox::valueChanged, this, &SystemSettingsDialog::applyStorage);
    }
    pBox->addLayout(pForm);
    connect(m_pRoot, &QLineEdit::editingFinished, this, &SystemSettingsDialog::applyStorage);
    connect(pPick, &QPushButton::clicked, this, [this] {
        // 20261128 ZJH 从现在存图的地方开始选
        const QString strPath =
            QFileDialog::getExistingDirectory(this, QStringLiteral("选存图的目录"), m_ctrl.imageRoot());
        // 20261128 ZJH 没选
        if (strPath.isEmpty()) {
            return;
        }
        m_pRoot->setText(QDir::fromNativeSeparators(strPath));
        applyStorage();
    });
    pLayout->addWidget(m_pStorageBox);
    // 20261128 ZJH ---- 每个拍照位存不存图（拍照位设置里也能改，同一份设置）
    pLayout->addWidget(
        sectionTitle(QStringLiteral("每个拍照位存不存图"), QStringLiteral("saveTableTitle"),
                     QStringLiteral("生产时各拍照位的原图存不存、存哪些；和调机里拍照位设置的「存图」是同一份，"
                                    "哪边改都一样"),
                     pContent));
    m_pSaveTable = named(new QTableWidget(0, ColCount, pContent), QStringLiteral("sysSaveTable"),
                         QStringLiteral("一个拍照位一行：存图方式、抽样时每几张存 1 张、抽样时 NG 另外全存、"
                                        "再存一张画了结果的 jpg"));
    m_pSaveTable->setHorizontalHeaderLabels({QStringLiteral("工位"), QStringLiteral("拍照位"), QStringLiteral("存图"),
                                             QStringLiteral("抽样"), QStringLiteral("NG 全存"),
                                             QStringLiteral("结果图 jpg")});
    m_pSaveTable->verticalHeader()->setVisible(false);
    m_pSaveTable->setEditTriggers(QAbstractItemView::NoEditTriggers);  // 20261128 ZJH 工位、拍照位两格只看
    m_pSaveTable->setSelectionMode(QAbstractItemView::NoSelection);
    m_pSaveTable->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_pSaveTable->horizontalHeader()->setSectionResizeMode(ColShot,
                                                           QHeaderView::Stretch);  // 20261128 ZJH 名字那列占剩下的
    m_pSaveTable->setMaximumHeight(s_nSaveTableMaxHeight);
    pLayout->addWidget(m_pSaveTable);
    pLayout->addStretch(1);
    return scrollPage(pContent, QStringLiteral("sysStorageScroll"), this);  // 20261128 ZJH 放进能滚的一块
}

void SystemSettingsDialog::refreshStorage() {
    const Document* pDoc = m_ctrl.doc();
    // 20261128 ZJH 没方案：没得刷
    if (!pDoc) {
        return;
    }
    const bool bWas = m_bRefreshing;
    m_bRefreshing = true;
    m_pAutoStart->setChecked(pDoc->project.bAutoStart);
    // 20261128 ZJH 正在输入时不覆盖
    if (!m_pRoot->hasFocus()) {
        m_pRoot->setText(pDoc->project.storage.strImageRoot);
    }
    m_pRoot->setPlaceholderText(QDir::toNativeSeparators(m_ctrl.imageRoot()));  // 20261128 ZJH 空着时实际存在哪
    m_pMinFree->setValue(pDoc->project.storage.nMinFreeGb);
    m_pKeepDays->setValue(pDoc->project.storage.nKeepDays);
    m_pRecordDays->setValue(pDoc->project.storage.nRecordKeepDays);
    m_bRefreshing = bWas;
}

void SystemSettingsDialog::applyStorage() {
    // 20261128 ZJH 刷新中改的值不算；没方案
    if (m_bRefreshing || !m_ctrl.doc()) {
        return;
    }
    const StorageSetting setting{m_pRoot->text().trimmed(), m_pMinFree->value(), m_pKeepDays->value(),
                                 m_pRecordDays->value()};
    // 20261128 ZJH 没变：不进撤销
    if (setting == m_ctrl.doc()->project.storage) {
        return;
    }
    QString strErr;
    // 20261128 ZJH 没改成：说原因、改回去
    if (!m_ctrl.setStorage(setting, strErr)) {
        showError(strErr);
        refreshStorage();
    }
}

void SystemSettingsDialog::refreshSaveTable() {
    const Document* pDoc = m_ctrl.doc();
    QString strSig;  // 20261128 ZJH 这次照哪些拍照位建：工位名、拍照位 id、拍照号、名字
    if (pDoc) {
        for (const Station& station : pDoc->project.listStations) {
            for (const Shot& shot : station.listShots) {
                strSig +=
                    QStringLiteral("%1|%2|%3|%4;").arg(station.strName).arg(shot.nId).arg(shot.nNo).arg(shot.strName);
            }
        }
    }
    // 20261128 ZJH 拍照位变了：重建各行（控件按拍照位 id 起名，用例能找）
    if (strSig != m_strSaveSig) {
        m_strSaveSig = strSig;
        forgetCellWidgets(m_pSaveTable);
        m_pSaveTable->setRowCount(0);
        int nRow = 0;  // 20261128 ZJH 下一行
        for (const Station& station : pDoc ? pDoc->project.listStations : QList<Station>{}) {
            for (const Shot& shot : station.listShots) {
                const int nShotId = shot.nId;  // 20261128 ZJH 这一行是哪个拍照位
                m_pSaveTable->insertRow(nRow);
                m_pSaveTable->setItem(nRow, ColStation, new QTableWidgetItem(station.strName));
                auto* pShotItem = new QTableWidgetItem(QStringLiteral("%1 号 %2").arg(shot.nNo).arg(shot.strName));
                pShotItem->setToolTip(QStringLiteral("拍照号 %1（PLC 按它触发）").arg(shot.nNo));
                m_pSaveTable->setItem(nRow, ColShot, pShotItem);
                auto* pMode =
                    named(new QComboBox(m_pSaveTable), QStringLiteral("sysSaveMode_%1").arg(nShotId),
                          QStringLiteral("%1：不存 / 全部 / 只存 OK / 只存 NG / 抽样；存成无损 png").arg(shot.strName));
                for (const auto& [strText, strMode] : s_listSaveModes) {
                    pMode->addItem(strText, strMode);
                }
                auto* pEvery = named(new QSpinBox(m_pSaveTable), QStringLiteral("sysSaveEvery_%1").arg(nShotId),
                                     QStringLiteral("%1 抽样：每几张存 1 张").arg(shot.strName));
                pEvery->setRange(1, 100000);
                pEvery->setPrefix(QStringLiteral("每 "));
                pEvery->setSuffix(QStringLiteral(" 张"));
                pEvery->setKeyboardTracking(false);
                auto* pNgAll = named(new QCheckBox(m_pSaveTable), QStringLiteral("sysSaveNgAll_%1").arg(nShotId),
                                     QStringLiteral("%1 抽样时 NG 的另外全存").arg(shot.strName));
                auto* pJpg = named(new QCheckBox(m_pSaveTable), QStringLiteral("sysSaveJpg_%1").arg(nShotId),
                                   QStringLiteral("%1 存原图的同时，再存一张把找到的东西和 OK / NG 画在图上的 jpg；"
                                                  "原图照样存无损 png")
                                       .arg(shot.strName));
                m_pSaveTable->setCellWidget(nRow, ColMode, pMode);
                m_pSaveTable->setCellWidget(nRow, ColEvery, pEvery);
                m_pSaveTable->setCellWidget(nRow, ColNgAll, pNgAll);
                m_pSaveTable->setCellWidget(nRow, ColJpg, pJpg);
                // 20261128 ZJH 哪一格改了都把这一行整个提交
                connect(pMode, &QComboBox::activated, this, [this, nShotId] { applyShotSave(nShotId); });
                connect(pEvery, &QSpinBox::valueChanged, this, [this, nShotId] { applyShotSave(nShotId); });
                connect(pNgAll, &QCheckBox::toggled, this, [this, nShotId] { applyShotSave(nShotId); });
                connect(pJpg, &QCheckBox::toggled, this, [this, nShotId] { applyShotSave(nShotId); });
                ++nRow;
            }
        }
    }
    // 20261128 ZJH 各行照方案填值
    const bool bWas = m_bRefreshing;
    m_bRefreshing = true;
    for (const Station& station : pDoc ? pDoc->project.listStations : QList<Station>{}) {
        for (const Shot& shot : station.listShots) {
            auto* pMode = m_pSaveTable->findChild<QComboBox*>(QStringLiteral("sysSaveMode_%1").arg(shot.nId));
            auto* pEvery = m_pSaveTable->findChild<QSpinBox*>(QStringLiteral("sysSaveEvery_%1").arg(shot.nId));
            auto* pNgAll = m_pSaveTable->findChild<QCheckBox*>(QStringLiteral("sysSaveNgAll_%1").arg(shot.nId));
            auto* pJpg = m_pSaveTable->findChild<QCheckBox*>(QStringLiteral("sysSaveJpg_%1").arg(shot.nId));
            // 20261128 ZJH 这一行没建（不该出现）
            if (!pMode || !pEvery || !pNgAll || !pJpg) {
                continue;
            }
            const bool bSample = shot.save.strMode == QStringLiteral("sample");  // 20261128 ZJH 抽样才有那两格
            pMode->setCurrentIndex(std::max(0, pMode->findData(shot.save.strMode)));
            pEvery->setValue(shot.save.nEvery);
            pEvery->setEnabled(bSample);
            pNgAll->setChecked(shot.save.bNgAll);
            pNgAll->setEnabled(bSample);
            pJpg->setChecked(shot.save.bResultJpg);
            pJpg->setEnabled(shot.save.strMode != QStringLiteral("none"));  // 20261128 ZJH 不存图时没意义
        }
    }
    m_bRefreshing = bWas;
}

void SystemSettingsDialog::applyShotSave(int nShotId) {
    // 20261128 ZJH 刷新中改的值不算
    if (m_bRefreshing) {
        return;
    }
    auto* pMode = m_pSaveTable->findChild<QComboBox*>(QStringLiteral("sysSaveMode_%1").arg(nShotId));
    auto* pEvery = m_pSaveTable->findChild<QSpinBox*>(QStringLiteral("sysSaveEvery_%1").arg(nShotId));
    auto* pNgAll = m_pSaveTable->findChild<QCheckBox*>(QStringLiteral("sysSaveNgAll_%1").arg(nShotId));
    auto* pJpg = m_pSaveTable->findChild<QCheckBox*>(QStringLiteral("sysSaveJpg_%1").arg(nShotId));
    // 20261128 ZJH 这一行没了（拍照位刚删）
    if (!pMode || !pEvery || !pNgAll || !pJpg) {
        return;
    }
    QString strErr;
    // 20261128 ZJH 没改成：说原因、整张表照方案改回去
    if (!m_ctrl.setShotSave(nShotId,
                            {pMode->currentData().toString(), pEvery->value(), pNgAll->isChecked(), pJpg->isChecked()},
                            strErr)) {
        showError(strErr);
        refreshSaveTable();
    }
}

// ================================================================ 通信

QWidget* SystemSettingsDialog::buildCommPage() {
    auto* pContent = new QWidget();
    auto* pLayout = new QVBoxLayout(pContent);
    pLayout->addWidget(sectionTitle(QStringLiteral("PLC（整个方案）"), QStringLiteral("plcConnTitle"),
                                    QStringLiteral("视觉和 PLC 用什么协议、连哪个 IP 和端口；各工位的寄存器基址、"
                                                   "指令码在调机〔PLC 指令清单〕里"),
                                    pContent));
    m_pCommBox = new QWidget(pContent);
    auto* pGrid = new QGridLayout(m_pCommBox);
    pGrid->setContentsMargins(0, 0, 0, 0);
    m_pPlcKind =
        named(new QComboBox(m_pCommBox), QStringLiteral("plcKind"),
              QStringLiteral("和 PLC 用什么协议通讯；没有 PLC 时选“进程内假 PLC”，能在 PLC 指令清单页手动发指令自检"));
    for (const QString& strKind : plc_kind::all()) {
        PlcSettings settings;  // 20261128 ZJH 只为拿这个协议的中文名
        settings.strKind = strKind;
        m_pPlcKind->addItem(settings.kindText(), strKind);
    }
    m_pPlcHost =
        named(new QLineEdit(m_pCommBox), QStringLiteral("plcHost"), QStringLiteral("PLC 的 IP，例如 192.168.0.10"));
    m_pPlcHost->setPlaceholderText(QStringLiteral("192.168.0.10"));
    m_pPlcPort = named(new QSpinBox(m_pCommBox), QStringLiteral("plcPort"),
                       QStringLiteral("PLC 上给视觉开的端口（三菱一般在 GX Works 里设，基恩士上位链路缺省 8501，"
                                      "Modbus TCP 缺省 502）"));
    m_pPlcPort->setRange(0, 65535);
    m_pPlcDevice = named(new QComboBox(m_pCommBox), QStringLiteral("plcDevice"),
                         QStringLiteral("寄存器用哪种软元件（三菱 D、基恩士 DM 最常用）；Modbus 只有 HR 保持寄存器，"
                                        "地址从 0 起，PLC 手册写 40001 的就是 0"));
    // 20261126 ZJH Modbus 站号（待确认 B3）：别的协议不用，灰掉
    m_pPlcUnit = named(new QSpinBox(m_pCommBox), QStringLiteral("plcUnit"),
                       QStringLiteral("Modbus 站号（单元标识），一般是 1；经网关接串口 PLC 时填 PLC 的站号"
                                      "（这时别填 0：0 是广播，从站不回）。只有协议选 Modbus TCP 时能填"));
    m_pPlcUnit->setRange(0, 255);
    m_pPlcDecimals =
        named(new QSpinBox(m_pCommBox), QStringLiteral("plcDecimals"),
              QStringLiteral("数值发给 PLC 前乘 10 的几次方取整（3 就是 ×1000）；PLC 那边要按这个倍率除回去"));
    m_pPlcDecimals->setRange(0, 6);
    m_pPlcTimeout = named(new QSpinBox(m_pCommBox), QStringLiteral("plcTimeout"),
                          QStringLiteral("每次读写 PLC 最多等多久（毫秒），等不到就算断开、每秒重连"));
    m_pPlcTimeout->setRange(50, 10000);
    m_pPlcTimeout->setSuffix(QStringLiteral(" ms"));
    m_pPlcPoll = named(new QSpinBox(m_pCommBox), QStringLiteral("plcPoll"),
                       QStringLiteral("多久看一次 PLC 有没有发指令（毫秒）"));
    m_pPlcPoll->setRange(1, 1000);
    m_pPlcPoll->setSuffix(QStringLiteral(" ms"));
    m_pPlcAck = named(new QSpinBox(m_pCommBox), QStringLiteral("plcAck"),
                      QStringLiteral("结果写好后等 PLC 取走（清视觉触发）最多多久（毫秒），等不到报警"));
    m_pPlcAck->setRange(100, 60000);
    m_pPlcAck->setSuffix(QStringLiteral(" ms"));
    // 20261128 ZJH 一排两项：标签、控件、标签、控件（小框最窄 1024 宽的窗口里也放得下）
    const QList<std::pair<QString, QWidget*>> listCells{
        {QStringLiteral("协议"), m_pPlcKind},        {QStringLiteral("IP"), m_pPlcHost},
        {QStringLiteral("端口"), m_pPlcPort},        {QStringLiteral("软元件"), m_pPlcDevice},
        {QStringLiteral("站号"), m_pPlcUnit},        {QStringLiteral("小数位"), m_pPlcDecimals},
        {QStringLiteral("读写超时"), m_pPlcTimeout}, {QStringLiteral("轮询间隔"), m_pPlcPoll},
        {QStringLiteral("等取走"), m_pPlcAck}};
    for (int i = 0; i < listCells.size(); ++i) {
        auto* pLabel = new QLabel(listCells[i].first, m_pCommBox);
        pLabel->setToolTip(listCells[i].second->toolTip());  // 20261128 ZJH 标签也带说明
        pGrid->addWidget(pLabel, i / 2, (i % 2) * 2);
        pGrid->addWidget(listCells[i].second, i / 2, (i % 2) * 2 + 1);
    }
    pGrid->setColumnStretch(1, 1);  // 20261128 ZJH 控件那两列分剩下的宽
    pGrid->setColumnStretch(3, 1);
    pLayout->addWidget(m_pCommBox);
    connect(m_pPlcKind, &QComboBox::activated, this, &SystemSettingsDialog::applyPlc);
    connect(m_pPlcDevice, &QComboBox::activated, this, &SystemSettingsDialog::applyPlc);
    connect(m_pPlcHost, &QLineEdit::editingFinished, this, &SystemSettingsDialog::applyPlc);
    for (QSpinBox* pSpin : {m_pPlcPort, m_pPlcUnit, m_pPlcDecimals, m_pPlcTimeout, m_pPlcPoll, m_pPlcAck}) {
        pSpin->setKeyboardTracking(false);  // 20261128 ZJH 敲完才提交
        connect(pSpin, &QSpinBox::valueChanged, this, &SystemSettingsDialog::applyPlc);
    }
    m_pPlcState = named(new QLabel(pContent), QStringLiteral("sysPlcState"),
                        QStringLiteral("PLC 现在连没连上；断开时写着原因，每秒自己重连一次"));
    m_pPlcState->setWordWrap(true);
    pLayout->addWidget(m_pPlcState);
    // 20261128 ZJH 上位机接口不走网口：说一句，免得到处找 IP
    auto* pHostNote =
        named(new QLabel(QStringLiteral("上位机接口是装在同一台电脑上的动态库，不用设 IP 和端口。"), pContent),
              QStringLiteral("sysHostNote"), QStringLiteral("上位机接口库能做什么见调机〔上位机接口〕"));
    pHostNote->setWordWrap(true);
    pLayout->addWidget(pHostNote);
    pLayout->addStretch(1);
    return scrollPage(pContent, QStringLiteral("sysCommScroll"), this);  // 20261128 ZJH 放进能滚的一块
}

void SystemSettingsDialog::refreshComm() {
    const bool bWas = m_bRefreshing;
    m_bRefreshing = true;
    const PlcSettings settings = m_ctrl.plcSettings();  // 20261128 ZJH 方案里现在的
    m_pPlcKind->setCurrentIndex(std::max(0, m_pPlcKind->findData(settings.strKind)));
    // 20261128 ZJH 正在输入时不覆盖
    if (!m_pPlcHost->hasFocus() && m_pPlcHost->text() != settings.strHost) {
        m_pPlcHost->setText(settings.strHost);
    }
    const QStringList listDevices = plc_kind::devicesOf(settings.strKind);  // 20261128 ZJH 这个协议认的软元件
    // 20261128 ZJH 软元件列表跟着协议换
    if (m_pPlcDevice->count() != listDevices.size() ||
        (m_pPlcDevice->count() > 0 && m_pPlcDevice->itemData(0) != listDevices.value(0))) {
        m_pPlcDevice->clear();
        for (const QString& strDevice : listDevices) {
            m_pPlcDevice->addItem(strDevice, strDevice);
        }
    }
    m_pPlcDevice->setCurrentIndex(std::max(0, m_pPlcDevice->findData(settings.strDevice)));
    m_pPlcPort->setValue(settings.nPort);
    m_pPlcUnit->setValue(settings.nUnitId);
    m_pPlcDecimals->setValue(settings.nDecimals);
    m_pPlcTimeout->setValue(settings.nTimeoutMs);
    m_pPlcPoll->setValue(settings.nPollMs);
    m_pPlcAck->setValue(settings.nAckTimeoutMs);
    m_bRefreshing = bWas;
    refreshPlcState();
}

void SystemSettingsDialog::refreshPlcState() {
    const AppController::PlcState eState = m_ctrl.plcState();  // 20261128 ZJH 连上、断开、没设
    m_pPlcState->setText(m_ctrl.plcStatusText());
    // 20261128 ZJH 连上绿、断开红、没设灰（和 PLC 指令清单页一样）
    m_pPlcState->setStyleSheet(eState == AppController::PlcState::Connected
                                   ? QStringLiteral("color: #3ccf6e;")
                                   : (eState == AppController::PlcState::Disconnected
                                          ? QStringLiteral("color: #ff5c5c;")
                                          : QStringLiteral("color: #9aa3ad;")));
}

void SystemSettingsDialog::applyPlc() {
    // 20261128 ZJH 刷新中改的值不算
    if (m_bRefreshing) {
        return;
    }
    PlcSettings settings = m_ctrl.plcSettings();  // 20261128 ZJH 在现在的上面改（指令码等别的项不动）
    const QString strKindBefore = settings.strKind;
    settings.strKind = m_pPlcKind->currentData().toString();
    settings.strHost = m_pPlcHost->text().trimmed();
    settings.nPort = m_pPlcPort->value();
    settings.strDevice = m_pPlcDevice->currentData().toString();
    // 20261126 ZJH 站号只有 Modbus 用；别的协议保持缺省，免得文件里没有、内存里有
    settings.nUnitId = settings.strKind == QStringLiteral("modbus") ? m_pPlcUnit->value() : PlcSettings{}.nUnitId;
    settings.nDecimals = m_pPlcDecimals->value();
    settings.nTimeoutMs = m_pPlcTimeout->value();
    settings.nPollMs = m_pPlcPoll->value();
    settings.nAckTimeoutMs = m_pPlcAck->value();
    // 20261128 ZJH 换了协议：软元件用新协议的缺省；基恩士没填端口时用缺省 8501
    if (settings.strKind != strKindBefore) {
        settings.strDevice = plc_kind::devicesOf(settings.strKind).value(0);
        // 20261203 ZJH 端口还是上一种协议的缺省值（没人改过）时当成没填：基恩士自动填的 8501 换成 Modbus 不该留着（评审改）
        const auto defaultPort = [](const QString& strKind) {
            return strKind == QStringLiteral("kvlink") ? 8501 : (strKind == QStringLiteral("modbus") ? 502 : 0);
        };
        if (settings.nPort != 0 && settings.nPort == defaultPort(strKindBefore)) {
            settings.nPort = 0;
        }
        // 20261126 ZJH Modbus TCP 标准端口 502
        if (settings.strKind == QStringLiteral("modbus") && settings.nPort == 0) {
            settings.nPort = 502;
        }
        if (settings.strKind == QStringLiteral("kvlink") && settings.nPort == 0) {
            settings.nPort = 8501;
        }
    }
    // 20261128 ZJH 没变：不进撤销
    if (settings == m_ctrl.plcSettings()) {
        return;
    }
    QString strErr;
    // 20261128 ZJH 没改成：说原因，控件改回
    if (!m_ctrl.setPlcSettings(settings, strErr)) {
        showError(strErr);
        refreshComm();
    }
}

// ================================================================ 平台类型

QWidget* SystemSettingsDialog::buildStagePage() {
    auto* pContent = new QWidget();
    auto* pLayout = new QVBoxLayout(pContent);
    // 20261202 ZJH ---- 每个工位的对位（用户 2026-12-02 定：对位按工位配，和拍照位没关系）
    pLayout->addWidget(sectionTitle(
        QStringLiteral("每个工位的对位"), QStringLiteral("alignStationTitle"),
        QStringLiteral("对位是按工位配的：对位方式（几个对象点对几个目标点）、算法、目标示教还是现拍、"
                       "平台是 XYθ、UVW 还是相机移动。工位里用途是“对位抓点”的拍照位各抓几个点，合起来算一次"),
        pContent));
    m_pAlignTable =
        named(new QTableWidget(0, AlColCount, pContent), QStringLiteral("sysAlignTable"),
              QStringLiteral("一个工位一行；工位里有“对位抓点”的拍照位才能选。点一行，下面填这个工位平台的参数"));
    m_pAlignTable->setHorizontalHeaderLabels({QStringLiteral("工位"), QStringLiteral("对位方式"),
                                              QStringLiteral("算法"), QStringLiteral("目标"),
                                              QStringLiteral("平台类型"), QStringLiteral("抓点的拍照位")});
    m_pAlignTable->verticalHeader()->setVisible(false);
    m_pAlignTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_pAlignTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_pAlignTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_pAlignTable->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_pAlignTable->horizontalHeader()->setSectionResizeMode(AlColShots, QHeaderView::Stretch);
    m_pAlignTable->setMaximumHeight(s_nStageTableMaxHeight);
    // 20261202 ZJH 点了哪一行：下面换成那个工位的参数
    connect(m_pAlignTable, &QTableWidget::currentCellChanged, this, [this](int nRow) {
        const QTableWidgetItem* pItem = m_pAlignTable->item(nRow, AlColStation);
        if (m_bRefreshing || !pItem) {
            return;
        }
        m_nStageStationId = pItem->data(Qt::UserRole).toInt();
        refreshStageDetail();
    });
    pLayout->addWidget(m_pAlignTable);
    // 20261128 ZJH ---- 每个拍照位的用途
    pLayout->addWidget(sectionTitle(
        QStringLiteral("每个拍照位的用途"), QStringLiteral("stageTitle"),
        QStringLiteral("用途：单件检测、一图多件、阵列拍角、对位抓点（只抓对位点，怎么对位看上面工位那一行）；"
                       "细项：对位抓点的抓对象还是抓目标，一图多件接不接机器人。"
                       "和调机里拍照位设置的同一项是一份"),
        pContent));
    m_pStageTable = named(new QTableWidget(0, StColCount, pContent), QStringLiteral("sysStageTable"),
                          QStringLiteral("一个拍照位一行：用途、细项"));
    m_pStageTable->setHorizontalHeaderLabels(
        {QStringLiteral("工位"), QStringLiteral("拍照位"), QStringLiteral("用途"), QStringLiteral("细项")});
    m_pStageTable->verticalHeader()->setVisible(false);
    m_pStageTable->setEditTriggers(QAbstractItemView::NoEditTriggers);  // 20261128 ZJH 文字格只看
    m_pStageTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_pStageTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_pStageTable->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_pStageTable->horizontalHeader()->setSectionResizeMode(StColShot,
                                                            QHeaderView::Stretch);  // 20261128 ZJH 名字那列占剩下的
    m_pStageTable->setMaximumHeight(s_nStageTableMaxHeight);
    // 20261128 ZJH 点了哪一行：下面换成那个拍照位所在工位的参数
    connect(m_pStageTable, &QTableWidget::currentCellChanged, this, [this](int nRow) {
        const QTableWidgetItem* pItem = m_pStageTable->item(nRow, StColShot);
        // 20261128 ZJH 刷新时重建表引起的、点到空处：不管
        if (m_bRefreshing || !pItem) {
            return;
        }
        m_nStageShotId = pItem->data(Qt::UserRole).toInt();
        const Station* pStation = m_ctrl.doc() ? findStationOfShot(m_ctrl.doc()->project, m_nStageShotId) : nullptr;
        m_nStageStationId = pStation ? pStation->nId : m_nStageStationId;
        refreshStageDetail();
    });
    pLayout->addWidget(m_pStageTable);
    // 20261128 ZJH ---- 选中那一行的平台参数
    m_pStageDetail = new QWidget(pContent);
    auto* pDetail = new QVBoxLayout(m_pStageDetail);
    pDetail->setContentsMargins(0, 0, 0, 0);
    m_pStageDetailTitle = named(new QLabel(m_pStageDetail), QStringLiteral("sysStageDetailTitle"),
                                QStringLiteral("下面这些是表里选中那个工位的平台参数"));
    m_pStageDetailTitle->setStyleSheet(QStringLiteral("font-weight: bold;"));
    pDetail->addWidget(m_pStageDetailTitle);
    // 20261128 ZJH UVW：排法预设、三根轴、回什么（和调机里拍照位设置那几项一样）
    m_pUvwBox = new QWidget(m_pStageDetail);
    auto* pUvw = new QGridLayout(m_pUvwBox);
    pUvw->setContentsMargins(0, 0, 0, 0);
    int nRow = 0;  // 20261128 ZJH 下一行放在第几行
    m_pUvwPreset = named(new QComboBox(m_pUvwBox), QStringLiteral("sysUvwPreset"),
                         QStringLiteral("常见的两种排法：XXY = 两根轴推 X（支点在左上、左下）、一根推 Y（支点在右边）；"
                                        "XYY = 一根推 X（支点在下边）、两根推 Y（支点在左上、右上）。"
                                        "选好、填支点离中心多远，点〔按排法填〕；不是这两种就直接改下面三行"));
    m_pUvwPreset->addItem(QStringLiteral("排法 XXY"), QStringLiteral("xxy"));
    m_pUvwPreset->addItem(QStringLiteral("排法 XYY"), QStringLiteral("xyy"));
    m_pUvwRadius = named(new QDoubleSpinBox(m_pUvwBox), QStringLiteral("sysUvwRadius"),
                         QStringLiteral("排法预设用：三根轴的支点离旋转中心（平台零位时的中心）多远，看平台说明书"));
    m_pUvwRadius->setDecimals(3);
    m_pUvwRadius->setRange(1, 2000);
    m_pUvwRadius->setPrefix(QStringLiteral("支点离中心 "));
    m_pUvwRadius->setSuffix(QStringLiteral(" mm"));
    m_pUvwRadius->setValue(s_dUvwDefaultRadius);
    auto* pFill = named(new QPushButton(QStringLiteral("按排法填"), m_pUvwBox), QStringLiteral("btnSysUvwPreset"),
                        QStringLiteral("按左边选的排法和支点距离把下面三根轴填好（可撤销）"));
    connect(pFill, &QPushButton::clicked, this, &SystemSettingsDialog::applyUvwPreset);
    pUvw->addWidget(m_pUvwPreset, nRow, 0);
    pUvw->addWidget(m_pUvwRadius, nRow, 1);
    pUvw->addWidget(pFill, nRow++, 2);
    pUvw->addWidget(
        named(new QLabel(QStringLiteral("三根轴（支点 X、Y，驱动方向）"), m_pUvwBox), QStringLiteral("sysUvwAxesLabel"),
              QStringLiteral("U、V、W 三根轴在平台上的位置和方向：支点是平台零位时的平台坐标（原点是旋转中心，mm），"
                             "方向 X 轴 = 0°、Y 轴 = 90°；排法定不住平台（比如三根都推同一个方向）改不进去")),
        nRow++, 0, 1, 3);
    // 20261128 ZJH 三根轴各一行：支点 X、支点 Y、驱动方向
    for (int i = 0; i < uvw::s_nAxes; ++i) {
        const QChar chAxis = QLatin1Char("UVW"[i]);  // 20261128 ZJH 这根轴叫什么
        const QString strTip = QStringLiteral(
                                   "%1 轴：支点在哪（平台坐标，零位时，原点是旋转中心，mm），"
                                   "往哪个方向推（度，X 轴 = 0°、Y 轴 = 90°）")
                                   .arg(chAxis);
        const QList<std::pair<QString, QString>> listParts{{QStringLiteral("X"), QStringLiteral("%1 X ").arg(chAxis)},
                                                           {QStringLiteral("Y"), QStringLiteral("Y ")},
                                                           {QStringLiteral("Dir"), QStringLiteral("方向 ")}};
        for (int k = 0; k < listParts.size(); ++k) {
            auto* pSpin = named(new QDoubleSpinBox(m_pUvwBox),
                                QStringLiteral("sysUvw%1%2").arg(i).arg(listParts[k].first), strTip);
            pSpin->setDecimals(4);
            pSpin->setRange(k == 2 ? -360 : -5000, k == 2 ? 360 : 5000);  // 20261128 ZJH 方向 ±360°，支点 ±5000 mm
            pSpin->setPrefix(listParts[k].second);
            pSpin->setSuffix(k == 2 ? QStringLiteral(" °") : QString());
            pSpin->setKeyboardTracking(false);  // 20261128 ZJH 敲完才提交
            connect(pSpin, &QDoubleSpinBox::valueChanged, this, &SystemSettingsDialog::applyUvwDetail);
            m_arrUvwSpins[i][k] = pSpin;
            pUvw->addWidget(pSpin, nRow, k);
        }
        ++nRow;
    }
    m_pUvwReply = named(new QComboBox(m_pUvwBox), QStringLiteral("sysUvwReply"),
                        QStringLiteral("「对位」回给 PLC 的三根轴的量：还要走多少（每根轴的增量，PLC 相对走）"
                                       "或者走到哪（每根轴的目标值，PLC 绝对走）"));
    m_pUvwReply->addItem(QStringLiteral("回：三根轴还要走多少"), QStringLiteral("delta"));
    m_pUvwReply->addItem(QStringLiteral("回：三根轴走到哪"), QStringLiteral("target"));
    connect(m_pUvwReply, &QComboBox::activated, this, &SystemSettingsDialog::applyUvwDetail);
    pUvw->addWidget(m_pUvwReply, nRow++, 0, 1, 3);
    pDetail->addWidget(m_pUvwBox);
    // 20261128 ZJH 这种平台还要做什么、在哪做
    m_pStageDetailNote = named(new QLabel(m_pStageDetail), QStringLiteral("sysStageDetailNote"),
                               QStringLiteral("选中的这种平台还要做什么、在哪做"));
    m_pStageDetailNote->setWordWrap(true);
    m_pStageDetailNote->setStyleSheet(QStringLiteral("color: #9aa3ad;"));
    pDetail->addWidget(m_pStageDetailNote);
    pLayout->addWidget(m_pStageDetail);
    pLayout->addStretch(1);
    return scrollPage(pContent, QStringLiteral("sysStageScroll"), this);  // 20261128 ZJH 放进能滚的一块
}

void SystemSettingsDialog::refreshStageTable() {
    const Document* pDoc = m_ctrl.doc();
    const QList<Station> listStations = pDoc ? pDoc->project.listStations : QList<Station>{};  // 20261128 ZJH 各工位
    QString strSig;  // 20261128 ZJH 这次照哪些工位、拍照位建：工位 id、名字、拍照位 id、拍照号、名字、用途
    for (const Station& station : listStations) {
        strSig += QStringLiteral("[%1|%2]").arg(station.nId).arg(station.strName);
        for (const Shot& shot : station.listShots) {
            strSig += QStringLiteral("%1|%2|%3|%4;").arg(shot.nId).arg(shot.nNo).arg(shot.strName, shot.strPieces);
        }
    }
    const bool bWas = m_bRefreshing;
    m_bRefreshing = true;
    // 20261128 ZJH 工位、拍照位、用途变了：重建各行（控件按 id 起名，用例能找；细项的选项跟着用途变）
    if (strSig != m_strStageSig) {
        m_strStageSig = strSig;
        forgetCellWidgets(m_pAlignTable);
        m_pAlignTable->setRowCount(0);
        forgetCellWidgets(m_pStageTable);
        m_pStageTable->setRowCount(0);
        int nRow = 0;       // 20261128 ZJH 拍照位表的下一行
        int nAlignRow = 0;  // 20261202 ZJH 工位表的下一行
        for (const Station& station : listStations) {
            // ---- 工位的对位
            const int nStationId = station.nId;
            m_pAlignTable->insertRow(nAlignRow);
            auto* pStationItem = new QTableWidgetItem(station.strName);
            pStationItem->setData(Qt::UserRole, nStationId);  // 20261202 ZJH 点这一行时认工位
            m_pAlignTable->setItem(nAlignRow, AlColStation, pStationItem);
            m_pAlignTable->setItem(nAlignRow, AlColShots, new QTableWidgetItem());
            auto* pMode = named(
                new QComboBox(m_pAlignTable), QStringLiteral("sysAlignMode_%1").arg(nStationId),
                QStringLiteral("%1 的对位方式：几个对象点对几个目标点（2V2 ~ 5V5）；点数 = 工位里抓对象的各拍照位的"
                               "对位点加起来。工位里要先有用途是“对位抓点”的拍照位")
                    .arg(station.strName));
            for (int nPairs = align::s_nMinPoints; nPairs <= align::s_nMaxPoints; ++nPairs) {
                pMode->addItem(align::modeName(nPairs), nPairs);
            }
            auto* pMethod =
                named(new QComboBox(m_pAlignTable), QStringLiteral("sysAlignMethod_%1").arg(nStationId),
                      QStringLiteral("%1 的对位算法：最小二乘 = 各点的差均摊；对角线交点 = 只有 4V4 能用，"
                                     "点 1、3 和点 2、4 两条对角线的交点对齐，来料大一圈小一圈中心照样对得正")
                          .arg(station.strName));
            pMethod->addItem(QStringLiteral("最小二乘"), QStringLiteral("lsq"));
            pMethod->addItem(QStringLiteral("对角线交点（4V4）"), QStringLiteral("diag"));
            auto* pTarget =
                named(new QComboBox(m_pAlignTable), QStringLiteral("sysAlignTarget_%1").arg(nStationId),
                      QStringLiteral("%1 的目标点从哪来：示教 = 对好的产品拍一次记在品种里；现拍 = 每次都拍目标"
                                     "（工位里要有设成“抓目标”的拍照位）")
                          .arg(station.strName));
            pTarget->addItem(QStringLiteral("示教"), QStringLiteral("teach"));
            pTarget->addItem(QStringLiteral("现拍"), QStringLiteral("live"));
            auto* pStage =
                named(new QComboBox(m_pAlignTable), QStringLiteral("sysAlignStage_%1").arg(nStationId),
                      QStringLiteral("%1 的平台：XYθ 平台、UVW 平台（这两种相机固定、平台带产品动，回平台还要走多少）；"
                                     "相机移动（产品不动，一个位置一个拍照位，回产品挪了多少）")
                          .arg(station.strName));
            pStage->addItem(QStringLiteral("XYθ 平台"), s_strTypeXyt);
            pStage->addItem(QStringLiteral("UVW 平台"), s_strTypeUvw);
            pStage->addItem(QStringLiteral("相机移动"), s_strTypeMoving);
            m_pAlignTable->setCellWidget(nAlignRow, AlColMode, pMode);
            m_pAlignTable->setCellWidget(nAlignRow, AlColMethod, pMethod);
            m_pAlignTable->setCellWidget(nAlignRow, AlColTarget, pTarget);
            m_pAlignTable->setCellWidget(nAlignRow, AlColStage, pStage);
            for (QComboBox* pCombo : {pMode, pMethod, pTarget, pStage}) {
                connect(pCombo, &QComboBox::activated, this, [this, nStationId] { applyStationAlign(nStationId); });
            }
            ++nAlignRow;
            // ---- 工位里的各拍照位
            for (const Shot& shot : station.listShots) {
                const int nShotId = shot.nId;  // 20261128 ZJH 这一行是哪个拍照位
                m_pStageTable->insertRow(nRow);
                m_pStageTable->setItem(nRow, StColStation, new QTableWidgetItem(station.strName));
                auto* pShotItem = new QTableWidgetItem(QStringLiteral("%1 号 %2").arg(shot.nNo).arg(shot.strName));
                pShotItem->setToolTip(QStringLiteral("拍照号 %1（PLC 按它触发）").arg(shot.nNo));
                pShotItem->setData(Qt::UserRole, nShotId);  // 20261128 ZJH 点这一行时认拍照位
                m_pStageTable->setItem(nRow, StColShot, pShotItem);
                // 20261128 ZJH 用途
                auto* pPieces =
                    named(new QComboBox(m_pStageTable), QStringLiteral("sysPieces_%1").arg(nShotId),
                          QStringLiteral("%1 的用途：单件检测、一图多件、阵列拍角、对位抓点；改了这个拍照位的"
                                         "工具和结果怎么回跟着变（和调机里「一张图几件」是一项）")
                              .arg(shot.strName));
                for (const auto& [strText, strKind] : s_listPieces) {
                    pPieces->addItem(strText, strKind);
                }
                m_pStageTable->setCellWidget(nRow, StColUse, pPieces);
                connect(pPieces, &QComboBox::activated, this, [this, nShotId] { applyPieces(nShotId); });
                // 20261128 ZJH 细项：对位抓点的抓对象还是抓目标、一图多件三种机器人取料，别的没有
                const bool bAlign = shot.strPieces == QStringLiteral("align");  // 20261128 ZJH 对位抓点的拍照位
                const bool bMulti = shot.strPieces == QStringLiteral("multi");  // 20261128 ZJH 一图多件拍照位
                auto* pType =
                    named(new QComboBox(m_pStageTable), QStringLiteral("sysStageType_%1").arg(nShotId),
                          bAlign ? QStringLiteral("%1 抓的是哪一边的点：对象 = 要挪去对的那一件；目标 = 要对到的那一件"
                                                  "（工位的目标选“现拍”时才用得上）")
                                       .arg(shot.strName)
                          : bMulti ? QStringLiteral("%1 一图多件：接不接机器人取料；接的话每件的坐标换成机器人"
                                                    "的抓取位，相机固定或装在机器人手上")
                                         .arg(shot.strName)
                                   : QStringLiteral("%1 这种用途没有细项；要对位把用途改成对位抓点，要接机器人改成"
                                                    "一图多件")
                                         .arg(shot.strName));
                if (bAlign) {
                    pType->addItem(QStringLiteral("抓对象的点"), QStringLiteral("object"));
                    pType->addItem(QStringLiteral("抓目标的点"), QStringLiteral("target"));
                } else if (bMulti) {
                    pType->addItem(QStringLiteral("不接机器人"), QString());
                    pType->addItem(QStringLiteral("机器人：相机固定"), QStringLiteral("fixed"));
                    pType->addItem(QStringLiteral("机器人：相机在手上"), QStringLiteral("onRobot"));
                } else {
                    pType->addItem(QStringLiteral("—"), QString());
                    pType->setEnabled(false);  // 20261128 ZJH 只有这一项，没得选
                }
                m_pStageTable->setCellWidget(nRow, StColType, pType);
                connect(pType, &QComboBox::activated, this, [this, nShotId] { applyStage(nShotId); });
                ++nRow;
            }
        }
    }
    // 20261202 ZJH 工位表各行照方案填值：没有抓点拍照位的工位不能选（灰着），最后一格说它的对象点、目标点
    int nFirstAlignStation = 0;  // 20261202 ZJH 第一个有对位的工位
    bool bStationFound = false;  // 20261202 ZJH 选中的工位还在
    for (int nRow = 0; nRow < m_pAlignTable->rowCount(); ++nRow) {
        const int nStationId = m_pAlignTable->item(nRow, AlColStation)->data(Qt::UserRole).toInt();
        const Station* pStation = pDoc ? findStation(pDoc->project, nStationId) : nullptr;
        if (!pStation) {
            continue;
        }
        bStationFound = bStationFound || nStationId == m_nStageStationId;
        const bool bHas = hasAlignShot(*pStation);
        if (bHas && nFirstAlignStation == 0) {
            nFirstAlignStation = nStationId;
        }
        const StationAlign& setting = pStation->align;
        const QString strType = setting.isMoving() ? s_strTypeMoving : (setting.isUvw() ? s_strTypeUvw : s_strTypeXyt);
        const QList<std::pair<int, QVariant>> listValues{{AlColMode, setting.nPairs},
                                                         {AlColMethod, setting.strMethod},
                                                         {AlColTarget, setting.strTarget},
                                                         {AlColStage, strType}};
        for (const auto& [nCol, value] : listValues) {
            auto* pCombo = qobject_cast<QComboBox*>(m_pAlignTable->cellWidget(nRow, nCol));
            pCombo->setCurrentIndex(std::max(0, pCombo->findData(value)));
            pCombo->setEnabled(bHas);
        }
        QString strShots;  // 20261202 ZJH 抓点的拍照位：对象几个点、目标几个点
        if (!bHas) {
            strShots = QStringLiteral("不对位（下面把拍照位的用途改成“对位抓点”才对位）");
        } else {
            const auto roleText = [](const QList<align::ShotPoints>& listShots) {
                QStringList listText;
                for (const align::ShotPoints& shot : listShots) {
                    listText << QStringLiteral("%1 号 %2（%3 点）")
                                    .arg(shot.nShotNo)
                                    .arg(shot.strName)
                                    .arg(shot.listToolIds.size());
                }
                return listText.join(QStringLiteral("、"));
            };
            const QList<align::ShotPoints> listObject = align::rolePoints(*pStation, false);
            const QList<align::ShotPoints> listTarget = align::rolePoints(*pStation, true);
            strShots = QStringLiteral("对象：%1；目标：%2")
                           .arg(listObject.isEmpty() ? QStringLiteral("还没有") : roleText(listObject),
                                !setting.isLive()      ? QStringLiteral("示教")
                                : listTarget.isEmpty() ? QStringLiteral("还没有抓目标的拍照位")
                                                       : roleText(listTarget));
            QString strWhy;
            if (!align::checkStationShots(*pStation, strWhy)) {
                strShots += QStringLiteral("（%1）").arg(strWhy);
            }
        }
        m_pAlignTable->item(nRow, AlColShots)->setText(strShots);
        m_pAlignTable->item(nRow, AlColShots)->setToolTip(strShots);
    }
    // 20261128 ZJH 拍照位表各行照方案填值
    for (int nRow = 0; nRow < m_pStageTable->rowCount(); ++nRow) {
        const int nShotId = m_pStageTable->item(nRow, StColShot)->data(Qt::UserRole).toInt();
        const Shot* pShot = pDoc ? findShot(pDoc->project, nShotId) : nullptr;
        // 20261128 ZJH 拍照位没了（不该出现：签名变了就重建）
        if (!pShot) {
            continue;
        }
        auto* pPieces = qobject_cast<QComboBox*>(m_pStageTable->cellWidget(nRow, StColUse));
        auto* pType = qobject_cast<QComboBox*>(m_pStageTable->cellWidget(nRow, StColType));
        pPieces->setCurrentIndex(std::max(0, pPieces->findData(pShot->strPieces)));
        if (pShot->strPieces == QStringLiteral("align")) {
            pType->setCurrentIndex(std::max(0, pType->findData(pShot->alignment.strRole)));  // 20261202 ZJH 抓哪一边
        } else if (pShot->strPieces == QStringLiteral("multi")) {
            pType->setCurrentIndex(std::max(0, pType->findData(pShot->multi.strRobot)));  // 20261128 ZJH 机器人取料
        }
        if (nShotId == m_nStageShotId) {
            m_pStageTable->setCurrentCell(nRow, StColShot);
        }
    }
    // 20261202 ZJH 选中的工位：没选过、选的没了——第一个有对位的，没有就第一个工位
    if (!bStationFound) {
        m_nStageStationId =
            nFirstAlignStation != 0 ? nFirstAlignStation : (listStations.isEmpty() ? 0 : listStations.first().nId);
    }
    for (int nRow = 0; nRow < m_pAlignTable->rowCount(); ++nRow) {
        if (m_pAlignTable->item(nRow, AlColStation)->data(Qt::UserRole).toInt() == m_nStageStationId) {
            m_pAlignTable->setCurrentCell(nRow, AlColStation);
        }
    }
    m_bRefreshing = bWas;
    refreshStageDetail();
}

void SystemSettingsDialog::refreshStageDetail() {
    const Document* pDoc = m_ctrl.doc();
    const Station* pStation = pDoc && m_nStageStationId > 0 ? findStation(pDoc->project, m_nStageStationId) : nullptr;
    const Shot* pShot = pDoc && m_nStageShotId > 0 ? findShot(pDoc->project, m_nStageShotId) : nullptr;
    // 20261128 ZJH 没选中工位：下面那一块整个藏起来
    m_pStageDetail->setVisible(pStation != nullptr);
    if (!pStation) {
        return;
    }
    const bool bWas = m_bRefreshing;
    m_bRefreshing = true;
    const bool bAlign = hasAlignShot(*pStation);        // 20261202 ZJH 这个工位对位
    const StationAlign& setting = pStation->align;      // 20261202 ZJH 工位的对位设置
    const bool bUvw = bAlign && setting.isUvw();        // 20261128 ZJH UVW 平台
    const bool bMoving = bAlign && setting.isMoving();  // 20261128 ZJH 相机移动
    m_pStageDetailTitle->setText(QStringLiteral("%1 的平台参数").arg(pStation->strName));
    m_pUvwBox->setVisible(bUvw);
    // 20261128 ZJH UVW：三根轴、回什么；排法下拉认得出就跟着现在的排法和支点距离
    if (bUvw) {
        for (int i = 0; i < uvw::s_nAxes && i < setting.listUvw.size(); ++i) {
            m_arrUvwSpins[i][0]->setValue(setting.listUvw[i].dX);
            m_arrUvwSpins[i][1]->setValue(setting.listUvw[i].dY);
            m_arrUvwSpins[i][2]->setValue(setting.listUvw[i].dDirDeg);
        }
        m_pUvwReply->setCurrentIndex(std::max(0, m_pUvwReply->findData(setting.strUvwReply)));
        double dRadius = 0;  // 20261128 ZJH 认出来的支点距离
        const QString strLayout = uvwLayoutOf(setting.listUvw, &dRadius);
        // 20261128 ZJH 认出来了：排法、距离照现在的（不是两种常见排法时不动，留着人上次选的）
        if (strLayout != s_strUvwCustom) {
            m_pUvwPreset->setCurrentIndex(std::max(0, m_pUvwPreset->findData(strLayout)));
            m_pUvwRadius->setValue(dRadius);
        }
    }
    // 20261128 ZJH 这种平台还要做什么、在哪做
    QString strNote;
    if (bUvw) {
        strNote = QStringLiteral(
            "UVW 平台：PLC 在当前轴位、当前角度那三格写现在的 U、V、W，视觉换成平台位置算补偿，再换回三根轴的量"
            "回给 PLC。还要在「标定」页给抓点的相机做对位标定（旋转中心）");
    } else if (bMoving) {
        strNote = QStringLiteral(
            "相机移动：相机装在 X、Y 轴上，产品不动，一个位置一个拍照位；回产品相对示教时挪了多少、转了多少。"
            "还要在「标定」页给这台相机做九点标定");
    } else if (bAlign) {
        strNote = QStringLiteral(
            "XYθ 平台：PLC 写、收 X、Y、θ，平台本身不用再设。"
            "还要在「标定」页给抓点的相机做对位标定（旋转中心）");
    } else {
        strNote = QStringLiteral("这个工位不对位；要对位，在上面表里把它的拍照位用途改成“对位抓点”");
    }
    // 20261128 ZJH 选中的拍照位接了机器人：也说一句
    if (pShot && pShot->strPieces == QStringLiteral("multi") && pShot->multi.isRobot()) {
        strNote += pShot->multi.robotOnHand()
                       ? QStringLiteral(
                             "\n%1：机器人取料、相机在机器人手上，要在「标定」页给这台相机做手眼标定；"
                             "抓取位要对着图示教，在调机里这个拍照位的设置里")
                             .arg(pShot->strName)
                       : QStringLiteral(
                             "\n%1：机器人取料、相机固定，要在「标定」页给这台相机做九点标定；"
                             "抓取位要对着图示教，在调机里这个拍照位的设置里")
                             .arg(pShot->strName);
    }
    m_pStageDetailNote->setText(strNote);
    m_bRefreshing = bWas;
}

void SystemSettingsDialog::applyPieces(int nShotId) {
    // 20261128 ZJH 刷新中改的值不算
    if (m_bRefreshing) {
        return;
    }
    auto* pPieces = m_pStageTable->findChild<QComboBox*>(QStringLiteral("sysPieces_%1").arg(nShotId));
    const Shot* pShot = m_ctrl.doc() ? findShot(m_ctrl.doc()->project, nShotId) : nullptr;
    const Station* pStation = pShot ? findStationOfShot(m_ctrl.doc()->project, nShotId) : nullptr;
    // 20261128 ZJH 这一行没了（拍照位刚删）
    if (!pPieces || !pShot || !pStation) {
        return;
    }
    m_nStageShotId = nShotId;  // 20261128 ZJH 改了哪一行就选中哪一行，下面跟着换成它的工位
    m_nStageStationId = pStation->nId;
    const QString strKind = pPieces->currentData().toString();  // 20261128 ZJH 选的用途
    // 20261128 ZJH 没变：只换选中
    if (strKind == pShot->strPieces) {
        refreshStageTable();
        return;
    }
    QString strErr;
    // 20261128 ZJH 没改成：说原因、整张表照方案改回去
    if (!m_ctrl.setShotPieces(nShotId, strKind, strErr)) {
        showError(strErr);
        refreshStageTable();
    }
}

void SystemSettingsDialog::applyStage(int nShotId) {
    // 20261128 ZJH 刷新中改的值不算；没方案
    if (m_bRefreshing || !m_ctrl.doc()) {
        return;
    }
    const Shot* pShot = findShot(m_ctrl.doc()->project, nShotId);  // 20261128 ZJH 改的是哪个拍照位
    const Station* pStation = findStationOfShot(m_ctrl.doc()->project, nShotId);
    auto* pType = m_pStageTable->findChild<QComboBox*>(QStringLiteral("sysStageType_%1").arg(nShotId));
    // 20261128 ZJH 这一行没了（拍照位刚删）
    if (!pShot || !pStation || !pType) {
        return;
    }
    m_nStageShotId = nShotId;  // 20261128 ZJH 改了哪一行就选中哪一行
    m_nStageStationId = pStation->nId;
    const QString strType = pType->currentData().toString();  // 20261128 ZJH 选的细项
    QString strErr;
    bool bOk = true;  // 20261128 ZJH 改成了没有
    // 20261128 ZJH 一图多件：机器人取料；20261202 ZJH 对位抓点：抓对象还是抓目标
    if (pShot->strPieces == QStringLiteral("multi")) {
        bOk = m_ctrl.setShotRobot(nShotId, strType, strErr);
    } else if (pShot->strPieces == QStringLiteral("align") && strType != pShot->alignment.strRole) {
        bOk = m_ctrl.setShotAlignRole(nShotId, strType, strErr);
    }
    // 20261128 ZJH 没改成：说原因、整张表照方案改回去；改成了也刷一遍
    if (!bOk) {
        showError(strErr);
    }
    refreshStageTable();
}

void SystemSettingsDialog::applyStationAlign(int nStationId) {
    // 20261202 ZJH 刷新中改的值不算；没方案
    if (m_bRefreshing || !m_ctrl.doc()) {
        return;
    }
    const Station* pStation = findStation(m_ctrl.doc()->project, nStationId);
    const auto combo = [this, nStationId](const char* pszWhat) {
        return m_pAlignTable->findChild<QComboBox*>(
            QStringLiteral("sysAlign%1_%2").arg(QLatin1String(pszWhat)).arg(nStationId));
    };
    QComboBox* pMode = combo("Mode");
    QComboBox* pMethod = combo("Method");
    QComboBox* pTarget = combo("Target");
    QComboBox* pStage = combo("Stage");
    if (!pStation || !pMode || !pMethod || !pTarget || !pStage) {
        return;
    }
    m_nStageStationId = nStationId;          // 20261202 ZJH 改了哪一行就选中哪一行
    StationAlign setting = pStation->align;  // 20261202 ZJH 在现在的上面改（UVW 三根轴、回什么都留着）
    setting.nPairs = pMode->currentData().toInt();
    setting.strMethod = pMethod->currentData().toString();
    setting.strTarget = pTarget->currentData().toString();
    const QString strType = pStage->currentData().toString();
    setting.strMount = strType == s_strTypeMoving ? QStringLiteral("moving") : QStringLiteral("fixed");
    // 20261128 ZJH 平台种类只对相机固定有意义；相机移动时留着原来的，换回来还是它
    if (strType != s_strTypeMoving) {
        setting.strStage = strType;
    }
    // 20261202 ZJH 对位方式改成不是 4V4：对角线交点用不了，算法跟着退回最小二乘
    if (setting.nPairs != pStation->align.nPairs && setting.nPairs != 4) {
        setting.strMethod = QStringLiteral("lsq");
    }
    QString strErr;
    // 20261128 ZJH 没变不提交；没改成：说原因、整张表照方案改回去
    if (!(setting == pStation->align) && !m_ctrl.setStationAlign(nStationId, setting, strErr)) {
        showError(strErr);
    }
    refreshStageTable();
}

void SystemSettingsDialog::applyUvwDetail() {
    // 20261128 ZJH 刷新中改的值不算；没方案
    if (m_bRefreshing || !m_ctrl.doc()) {
        return;
    }
    const Station* pStation = findStation(m_ctrl.doc()->project, m_nStageStationId);  // 20261202 ZJH 选中的工位
    // 20261128 ZJH 不是 UVW 平台的工位（不该出现：那时这些控件藏着）
    if (!pStation || !pStation->align.isUvw()) {
        return;
    }
    StationAlign setting = pStation->align;  // 20261128 ZJH 在现在的上面改
    QList<UvwAxis> listAxes;
    for (int i = 0; i < uvw::s_nAxes; ++i) {
        listAxes.append(
            UvwAxis{m_arrUvwSpins[i][0]->value(), m_arrUvwSpins[i][1]->value(), m_arrUvwSpins[i][2]->value()});
    }
    setting.listUvw = listAxes;
    setting.strUvwReply = m_pUvwReply->currentData().toString();
    // 20261128 ZJH 没变不提交
    if (setting == pStation->align) {
        return;
    }
    QString strErr;
    // 20261128 ZJH 没改成（排法定不住平台等）：说原因、改回去
    if (!m_ctrl.setStationAlign(m_nStageStationId, setting, strErr)) {
        showError(strErr);
        refreshStageDetail();
    }
}

void SystemSettingsDialog::applyUvwPreset() {
    // 20261128 ZJH 没方案
    if (!m_ctrl.doc()) {
        return;
    }
    const Station* pStation = findStation(m_ctrl.doc()->project, m_nStageStationId);  // 20261202 ZJH 选中的工位
    if (!pStation) {
        return;
    }
    StationAlign setting = pStation->align;  // 20261128 ZJH 只换三根轴
    setting.listUvw = uvw::preset(m_pUvwPreset->currentData().toString(), m_pUvwRadius->value());
    // 20261128 ZJH 没变不提交
    if (setting == pStation->align) {
        return;
    }
    QString strErr;
    // 20261128 ZJH 没改成：说原因
    if (!m_ctrl.setStationAlign(m_nStageStationId, setting, strErr)) {
        showError(strErr);
        refreshStageDetail();
    }
}

// ================================================================ 公共

void SystemSettingsDialog::refresh() {
    const bool bDoc = m_ctrl.doc() != nullptr;                     // 20261128 ZJH 开着方案
    const bool bRunning = m_ctrl.running();                        // 20261128 ZJH 生产中
    const bool bEngineer = m_ctrl.level() >= UserLevel::Engineer;  // 20261128 ZJH 能调机
    const bool bAdmin = m_ctrl.level() >= UserLevel::Admin;        // 20261128 ZJH 能改整个方案的存储
    const bool bCanEdit = bDoc && !bRunning && bEngineer;          // 20261128 ZJH 这里的东西能不能改
    // 20261128 ZJH 为什么改不了：说清，不是灰着让人猜
    QString strLock;
    if (!bDoc) {
        strLock = QStringLiteral("还没有方案：先新建或打开一个方案");
    } else if (bRunning) {
        strLock = QStringLiteral("生产中只能看，要改先点顶栏〔停止〕");
    } else if (!bEngineer) {
        strLock = QStringLiteral("现在是%1，只能看；改要工程师登录（存图目录、留几天要管理员）")
                      .arg(userLevelText(m_ctrl.level()));
    } else if (!bAdmin) {
        strLock = QStringLiteral("开机自动开始、存图目录、留几天要管理员登录才能改；别的工程师就能改");
    }
    m_pLockNote->setText(strLock);
    m_pLockNote->setVisible(!strLock.isEmpty());
    m_pStorageBox->setEnabled(bCanEdit && bAdmin);
    m_pSaveTable->setEnabled(bCanEdit);
    m_pAlignTable->setEnabled(bCanEdit);  // 20261202 ZJH 评审改：按工位的那张表生产中、级别不够时也只能看
    m_pStageTable->setEnabled(bCanEdit);
    m_pStageDetail->setEnabled(bCanEdit);
    // 20261128 ZJH 标定页：生产中、级别不够时只能看（抓图、训练、标定都要停着、工程师）
    if (m_pCalibPage) {
        m_pCalibPage->setEnabled(bCanEdit);
    }
    m_pCommBox->setEnabled(bCanEdit);
    refreshStorage();
    refreshSaveTable();
    refreshComm();
    refreshStageTable();
    // 20261128 ZJH 标定页的值由调机那边的代码刷（同一页）
    if (m_fnRefreshCalib) {
        m_fnRefreshCalib();
    }
    // 20261128 ZJH 真 PLC 才有 IP、端口、软元件；没设 PLC 时其余也不用填
    const PlcSettings settings = m_ctrl.plcSettings();
    for (QWidget* pWidget : std::initializer_list<QWidget*>{m_pPlcHost, m_pPlcPort, m_pPlcDevice}) {
        pWidget->setEnabled(settings.isNetwork());
    }
    m_pPlcUnit->setEnabled(settings.strKind == QStringLiteral("modbus"));  // 20261126 ZJH 只有 Modbus 有站号
    for (QWidget* pWidget : std::initializer_list<QWidget*>{m_pPlcDecimals, m_pPlcTimeout, m_pPlcPoll, m_pPlcAck}) {
        pWidget->setEnabled(settings.isEnabled());
    }
}

void SystemSettingsDialog::showError(const QString& strErr) {
    m_pError->setStyleSheet(QStringLiteral("color: #ff5c5c;"));  // 20261128 ZJH 没改成：红字
    m_pError->setText(strErr);
    m_pErrorTimer->start(s_nErrorShowMs);  // 20261128 ZJH 几秒后清掉
}

void SystemSettingsDialog::showNote(const QString& strText) {
    m_pError->setStyleSheet(QString());  // 20261128 ZJH 一般的提示：照常的颜色（没改成的原因也走 toast 时一样显示）
    m_pError->setText(strText);
    m_pErrorTimer->start(s_nErrorShowMs);  // 20261128 ZJH 几秒后清掉
}

}  // namespace gw
