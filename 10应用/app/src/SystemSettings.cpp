// 20261128 ZJH 系统设置小框的实现（见 SystemSettings.h）
#include "SystemSettings.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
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

// 20261128 ZJH 平台类型表的列
enum StageColumn { StColStation = 0, StColShot, StColUse, StColType, StColLayout, StColCount };

// 20261128 ZJH 平台类型下拉的值：对位拍照位（机构 + 平台合成一项）
const QString s_strTypeXyt = QStringLiteral("xyt");        // 20261128 ZJH 相机固定、XYθ 平台带产品动
const QString s_strTypeUvw = QStringLiteral("uvw");        // 20261128 ZJH 相机固定、UVW 平台带产品动
const QString s_strTypeMoving = QStringLiteral("moving");  // 20261128 ZJH 相机随轴走、产品不动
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
                                   "平台类型：对位用 XYθ、UVW 还是相机随轴，一图多件接不接机器人"));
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
    QWidget* pHost = parentWidget() ? parentWidget()->window() : nullptr;  // 20261128 ZJH 主窗口
    // 20261128 ZJH 没有主窗口（单独开着）：按想要的大小
    if (!pHost) {
        resize(s_nWantWidth, s_nWantHeight);
        return;
    }
    const QRect rectHost = pHost->geometry();                                 // 20261128 ZJH 主窗口在屏幕上的位置和大小
    const int nMaxW = std::max(320, rectHost.width() - 2 * s_nWindowMargin);  // 20261128 ZJH 最宽
    const int nMaxH = std::max(320, rectHost.height() - 2 * s_nWindowMargin);  // 20261128 ZJH 最高
    // 20261128 ZJH 不比主窗口大（系统标题栏也算在里面：frameGeometry 比 geometry 多出的那一圈）
    const QSize sizeFrame = frameGeometry().size() - geometry().size();
    setMaximumSize(nMaxW - sizeFrame.width(), nMaxH - sizeFrame.height());
    resize(std::min(s_nWantWidth, maximumWidth()), std::min(s_nWantHeight, maximumHeight()));
    // 20261128 ZJH 摆在主窗口正中
    move(rectHost.center() - QPoint(frameGeometry().width() / 2, frameGeometry().height() / 2));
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
                       QStringLiteral("PLC 上给视觉开的端口（三菱一般在 GX Works 里设，基恩士上位链路缺省 8501）"));
    m_pPlcPort->setRange(0, 65535);
    m_pPlcDevice = named(new QComboBox(m_pCommBox), QStringLiteral("plcDevice"),
                         QStringLiteral("寄存器用哪种软元件（三菱 D、基恩士 DM 最常用）"));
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
        {QStringLiteral("协议"), m_pPlcKind},       {QStringLiteral("IP"), m_pPlcHost},
        {QStringLiteral("端口"), m_pPlcPort},       {QStringLiteral("软元件"), m_pPlcDevice},
        {QStringLiteral("小数位"), m_pPlcDecimals}, {QStringLiteral("读写超时"), m_pPlcTimeout},
        {QStringLiteral("轮询间隔"), m_pPlcPoll},   {QStringLiteral("等取走"), m_pPlcAck}};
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
    for (QSpinBox* pSpin : {m_pPlcPort, m_pPlcDecimals, m_pPlcTimeout, m_pPlcPoll, m_pPlcAck}) {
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
    settings.nDecimals = m_pPlcDecimals->value();
    settings.nTimeoutMs = m_pPlcTimeout->value();
    settings.nPollMs = m_pPlcPoll->value();
    settings.nAckTimeoutMs = m_pPlcAck->value();
    // 20261128 ZJH 换了协议：软元件用新协议的缺省；基恩士没填端口时用缺省 8501
    if (settings.strKind != strKindBefore) {
        settings.strDevice = plc_kind::devicesOf(settings.strKind).value(0);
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
    pLayout->addWidget(
        sectionTitle(QStringLiteral("每个拍照位的平台类型"), QStringLiteral("stageTitle"),
                     QStringLiteral("对位拍照位的平台是 XYθ、UVW 还是相机随轴走；一图多件拍照位接不接机器人。"
                                    "和调机里拍照位设置的同一项是一份，哪边改都一样"),
                     pContent));
    m_pStageTable = named(new QTableWidget(0, StColCount, pContent), QStringLiteral("sysStageTable"),
                          QStringLiteral("一个拍照位一行：用途、平台类型；UVW 平台再选三根轴的排法"));
    m_pStageTable->setHorizontalHeaderLabels({QStringLiteral("工位"), QStringLiteral("拍照位"), QStringLiteral("用途"),
                                              QStringLiteral("平台类型"), QStringLiteral("UVW 排法")});
    m_pStageTable->verticalHeader()->setVisible(false);
    m_pStageTable->setEditTriggers(QAbstractItemView::NoEditTriggers);  // 20261128 ZJH 文字格只看
    m_pStageTable->setSelectionMode(QAbstractItemView::NoSelection);
    m_pStageTable->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_pStageTable->horizontalHeader()->setSectionResizeMode(StColShot,
                                                            QHeaderView::Stretch);  // 20261128 ZJH 名字那列占剩下的
    m_pStageTable->setMaximumHeight(s_nSaveTableMaxHeight);
    pLayout->addWidget(m_pStageTable);
    // 20261128 ZJH 说清哪些拍照位才有这一项、细的参数在哪填
    auto* pNote = named(
        new QLabel(QStringLiteral("只有「一张图几件」是对位、一图多件的拍照位有平台类型，要改用途到调机里拍照位设置。"
                                  "UVW 三根轴的支点、方向、回什么，机器人取料的示教，也在拍照位设置里"),
                   pContent),
        QStringLiteral("stageNote"), QStringLiteral("平台类型这一页管到哪"));
    pNote->setWordWrap(true);
    pNote->setStyleSheet(QStringLiteral("color: #9aa3ad;"));
    pLayout->addWidget(pNote);
    pLayout->addStretch(1);
    return scrollPage(pContent, QStringLiteral("sysStageScroll"), this);  // 20261128 ZJH 放进能滚的一块
}

void SystemSettingsDialog::refreshStageTable() {
    const Document* pDoc = m_ctrl.doc();
    const QList<Station> listStations = pDoc ? pDoc->project.listStations : QList<Station>{};  // 20261128 ZJH 各工位
    QString strSig;  // 20261128 ZJH 这次照哪些拍照位建：工位名、拍照位 id、拍照号、名字、用途
    for (const Station& station : listStations) {
        for (const Shot& shot : station.listShots) {
            strSig += QStringLiteral("%1|%2|%3|%4|%5;")
                          .arg(station.strName)
                          .arg(shot.nId)
                          .arg(shot.nNo)
                          .arg(shot.strName, shot.strPieces);
        }
    }
    // 20261128 ZJH 拍照位、用途变了：重建各行（控件按拍照位 id 起名，用例能找）
    if (strSig != m_strStageSig) {
        m_strStageSig = strSig;
        m_pStageTable->setRowCount(0);
        int nRow = 0;  // 20261128 ZJH 下一行
        for (const Station& station : listStations) {
            for (const Shot& shot : station.listShots) {
                const bool bAlign = shot.strPieces == QStringLiteral("align");  // 20261128 ZJH 对位拍照位
                const bool bMulti = shot.strPieces == QStringLiteral("multi");  // 20261128 ZJH 一图多件拍照位
                const int nShotId = shot.nId;                                   // 20261128 ZJH 这一行是哪个拍照位
                m_pStageTable->insertRow(nRow);
                m_pStageTable->setItem(nRow, StColStation, new QTableWidgetItem(station.strName));
                auto* pShotItem = new QTableWidgetItem(QStringLiteral("%1 号 %2").arg(shot.nNo).arg(shot.strName));
                pShotItem->setToolTip(QStringLiteral("拍照号 %1（PLC 按它触发）").arg(shot.nNo));
                m_pStageTable->setItem(nRow, StColShot, pShotItem);
                const QString strUse = bAlign   ? QStringLiteral("对位")
                                       : bMulti ? QStringLiteral("一图多件")
                                                : QStringLiteral("检测");  // 20261128 ZJH 用途
                m_pStageTable->setItem(nRow, StColUse, new QTableWidgetItem(strUse));
                // 20261128 ZJH 没有平台的拍照位：写一横，悬停说为什么
                if (!bAlign && !bMulti) {
                    auto* pNone = new QTableWidgetItem(QStringLiteral("—"));
                    pNone->setToolTip(
                        QStringLiteral("这个拍照位只做检测，不带平台；要对位或接机器人，"
                                       "先到调机里把「一张图几件」改成对位或一图多件"));
                    m_pStageTable->setItem(nRow, StColType, pNone);
                    ++nRow;
                    continue;
                }
                const QString strTypeTip =
                    bAlign ? QStringLiteral(
                                 "%1 对位：XYθ 平台、UVW 平台（这两种相机固定、平台带产品动，回平台还要走多少）；"
                                 "相机随轴走（产品不动，回产品挪了多少）")
                                 .arg(shot.strName)
                           : QStringLiteral(
                                 "%1 一图多件：接不接机器人取料；接的话每件的坐标换成机器人的抓取位，"
                                 "相机固定或装在机器人手上")
                                 .arg(shot.strName);  // 20261128 ZJH 平台类型下拉的悬停说明
                auto* pType =
                    named(new QComboBox(m_pStageTable), QStringLiteral("sysStageType_%1").arg(nShotId), strTypeTip);
                // 20261128 ZJH 对位：三种机构合成一项；一图多件：机器人取料三种
                if (bAlign) {
                    pType->addItem(QStringLiteral("XYθ 平台"), s_strTypeXyt);
                    pType->addItem(QStringLiteral("UVW 平台"), s_strTypeUvw);
                    pType->addItem(QStringLiteral("相机随轴走"), s_strTypeMoving);
                } else {
                    pType->addItem(QStringLiteral("不接机器人"), QString());
                    pType->addItem(QStringLiteral("机器人：相机固定"), QStringLiteral("fixed"));
                    pType->addItem(QStringLiteral("机器人：相机在手上"), QStringLiteral("onRobot"));
                }
                m_pStageTable->setCellWidget(nRow, StColType, pType);
                connect(pType, &QComboBox::activated, this, [this, nShotId] { applyStage(nShotId); });
                // 20261128 ZJH UVW 排法：只有对位拍照位有（选了 UVW 平台才能点）
                if (bAlign) {
                    auto* pLayoutBox =
                        named(new QComboBox(m_pStageTable), QStringLiteral("sysUvwLayout_%1").arg(nShotId),
                              QStringLiteral("UVW 三根轴怎么排：XXY = 两根推 X、一根推 Y；XYY = 一根推 X、两根推 Y。"
                                             "换排法时支点离中心的距离照现在的，认不出来按 %1 mm；"
                                             "不是这两种（调机里逐根填的）显示“自定义”")
                                  .arg(s_dUvwDefaultRadius));
                    pLayoutBox->addItem(QStringLiteral("XXY"), QStringLiteral("xxy"));
                    pLayoutBox->addItem(QStringLiteral("XYY"), QStringLiteral("xyy"));
                    pLayoutBox->addItem(QStringLiteral("自定义"), s_strUvwCustom);
                    m_pStageTable->setCellWidget(nRow, StColLayout, pLayoutBox);
                    connect(pLayoutBox, &QComboBox::activated, this, [this, nShotId] { applyUvwLayout(nShotId); });
                }
                ++nRow;
            }
        }
    }
    // 20261128 ZJH 各行照方案填值
    const bool bWas = m_bRefreshing;
    m_bRefreshing = true;
    for (const Station& station : listStations) {
        for (const Shot& shot : station.listShots) {
            auto* pType = m_pStageTable->findChild<QComboBox*>(QStringLiteral("sysStageType_%1").arg(shot.nId));
            // 20261128 ZJH 没有平台的拍照位
            if (!pType) {
                continue;
            }
            // 20261128 ZJH 一图多件：机器人取料
            if (shot.strPieces != QStringLiteral("align")) {
                pType->setCurrentIndex(std::max(0, pType->findData(shot.multi.strRobot)));
                continue;
            }
            const AlignSetting& setting = shot.alignment;  // 20261128 ZJH 这个拍照位的对位设置
            const QString strType =
                setting.isMoving() ? s_strTypeMoving : (setting.isUvw() ? s_strTypeUvw : s_strTypeXyt);
            pType->setCurrentIndex(std::max(0, pType->findData(strType)));
            auto* pLayoutBox = m_pStageTable->findChild<QComboBox*>(QStringLiteral("sysUvwLayout_%1").arg(shot.nId));
            pLayoutBox->setCurrentIndex(std::max(0, pLayoutBox->findData(uvwLayoutOf(setting.listUvw))));
            pLayoutBox->setEnabled(setting.isUvw());  // 20261128 ZJH 不是 UVW 平台时排法没意义
        }
    }
    m_bRefreshing = bWas;
}

void SystemSettingsDialog::applyStage(int nShotId) {
    // 20261128 ZJH 刷新中改的值不算；没方案
    if (m_bRefreshing || !m_ctrl.doc()) {
        return;
    }
    const Shot* pShot = findShot(m_ctrl.doc()->project, nShotId);  // 20261128 ZJH 改的是哪个拍照位
    auto* pType = m_pStageTable->findChild<QComboBox*>(QStringLiteral("sysStageType_%1").arg(nShotId));
    // 20261128 ZJH 这一行没了（拍照位刚删）
    if (!pShot || !pType) {
        return;
    }
    const QString strType = pType->currentData().toString();  // 20261128 ZJH 选的平台类型
    QString strErr;
    bool bOk = true;  // 20261128 ZJH 改成了没有
    // 20261128 ZJH 一图多件：机器人取料
    if (pShot->strPieces != QStringLiteral("align")) {
        bOk = m_ctrl.setShotRobot(nShotId, strType, strErr);
    } else {
        AlignSetting setting = pShot->alignment;  // 20261128 ZJH 在现在的上面改（UVW 三根轴、回什么都留着）
        setting.strMount = strType == s_strTypeMoving ? QStringLiteral("moving") : QStringLiteral("fixed");
        // 20261128 ZJH 相机固定只拍一个位置；相机随轴走时拍几个位置照原来的
        if (!setting.isMoving()) {
            setting.nPositions = 1;
        }
        // 20261128 ZJH 平台种类只对相机固定有意义；相机随轴走时留着原来的，换回来还是它
        if (strType != s_strTypeMoving) {
            setting.strStage = strType;
        }
        // 20261128 ZJH 没变不提交
        if (!(setting == pShot->alignment)) {
            bOk = m_ctrl.setShotAlign(nShotId, setting, strErr);
        }
    }
    // 20261128 ZJH 没改成：说原因、整张表照方案改回去
    if (!bOk) {
        showError(strErr);
        refreshStageTable();
    }
}

void SystemSettingsDialog::applyUvwLayout(int nShotId) {
    // 20261128 ZJH 刷新中改的值不算；没方案
    if (m_bRefreshing || !m_ctrl.doc()) {
        return;
    }
    const Shot* pShot = findShot(m_ctrl.doc()->project, nShotId);  // 20261128 ZJH 改的是哪个拍照位
    auto* pLayoutBox = m_pStageTable->findChild<QComboBox*>(QStringLiteral("sysUvwLayout_%1").arg(nShotId));
    // 20261128 ZJH 这一行没了
    if (!pShot || !pLayoutBox) {
        return;
    }
    const QString strLayout = pLayoutBox->currentData().toString();  // 20261128 ZJH 选的排法
    // 20261128 ZJH “自定义”是认不出来时显示的，不是能选的排法：改回去、说清在哪填
    if (strLayout == s_strUvwCustom) {
        showError(QStringLiteral("%1：不是 XXY、XYY 的排法要到调机里拍照位设置逐根填三根轴").arg(pShot->strName));
        refreshStageTable();
        return;
    }
    // 20261128 ZJH 支点距离照现在的（现在是哪种常见排法就用它的距离），认不出来用缺省
    double dRadius = 0;  // 20261128 ZJH 从现有三根轴认出来的距离
    uvwLayoutOf(pShot->alignment.listUvw, &dRadius);
    AlignSetting setting = pShot->alignment;  // 20261128 ZJH 只换三根轴
    setting.listUvw = uvw::preset(strLayout, dRadius > 0 ? dRadius : s_dUvwDefaultRadius);
    // 20261128 ZJH 没变不提交
    if (setting == pShot->alignment) {
        return;
    }
    QString strErr;
    // 20261128 ZJH 没改成：说原因、改回去
    if (!m_ctrl.setShotAlign(nShotId, setting, strErr)) {
        showError(strErr);
        refreshStageTable();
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
    m_pStageTable->setEnabled(bCanEdit);
    m_pCommBox->setEnabled(bCanEdit);
    refreshStorage();
    refreshSaveTable();
    refreshComm();
    refreshStageTable();
    // 20261128 ZJH 真 PLC 才有 IP、端口、软元件；没设 PLC 时其余也不用填
    const PlcSettings settings = m_ctrl.plcSettings();
    for (QWidget* pWidget : std::initializer_list<QWidget*>{m_pPlcHost, m_pPlcPort, m_pPlcDevice}) {
        pWidget->setEnabled(settings.isNetwork());
    }
    for (QWidget* pWidget : std::initializer_list<QWidget*>{m_pPlcDecimals, m_pPlcTimeout, m_pPlcPoll, m_pPlcAck}) {
        pWidget->setEnabled(settings.isEnabled());
    }
}

void SystemSettingsDialog::showError(const QString& strErr) {
    m_pError->setText(strErr);
    m_pErrorTimer->start(s_nErrorShowMs);  // 20261128 ZJH 几秒后清掉
}

}  // namespace gw
