// 20261119 ZJH 小框实现
#include "Dialogs.h"

#include <algorithm>
#include <climits>

#include <QUrl>

#include <QFileInfo>

#include <QCoreApplication>

#include <QTextBrowser>

#include <QDir>

#include "gw/tools/Builtin.h"

#include "gw/acq/HikCamera.h"

#include <QHeaderView>

#include <QTableWidget>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

#include "AppController.h"
#include "Brand.h"

namespace gw {

namespace {

// 20261119 ZJH 设名字和悬停说明
template <typename W>
W* named(W* pWidget, const QString& strName, const QString& strTip) {
    pWidget->setObjectName(strName);
    pWidget->setToolTip(strTip);
    return pWidget;
}

// 20261126 ZJH 新建方案小框一次最多建几个工位（和原来工位数的上限一样）
constexpr int s_nMaxNewStations = 16;
// 20261126 ZJH 工位表最高这么多像素（八九行），再多在表里滚，小框不再长高
constexpr int s_nRowsMaxHeight = 300;

}  // namespace

NewProjectDialog::NewProjectDialog(AppController& controller, QWidget* pParent) : QDialog(pParent), m_ctrl(controller) {
    setObjectName(QStringLiteral("newProjectDialog"));
    setWindowTitle(QStringLiteral("新建方案"));
    setModal(true);
    auto* pLayout = new QVBoxLayout(this);
    auto* pForm = new QFormLayout();
    m_pName = named(new QLineEdit(QStringLiteral("新方案"), this), QStringLiteral("dlgProjectName"),
                    QStringLiteral("方案名：一台机台一个方案"));
    m_pRecipe = named(new QLineEdit(QStringLiteral("品种1"), this), QStringLiteral("dlgRecipeName"),
                      QStringLiteral("第一个品种的名字"));
    m_pStations = named(new QSpinBox(this), QStringLiteral("dlgStations"),
                        QStringLiteral("工位数：每个工位一块 PLC 寄存器区；改了下面的工位表跟着加减行"));
    m_pStations->setRange(1, s_nMaxNewStations);
    m_pStations->setValue(1);
    // 20261126 ZJH 敲完（回车、点别处）才算数：不然把 3 改成 12 时先收到 1，后两行连同填好的名字被删掉（评审改）
    m_pStations->setKeyboardTracking(false);
    m_pCameras = named(new QSpinBox(this), QStringLiteral("dlgCameras"),
                       QStringLiteral("每个工位自己的相机数（工位表里选了和别的工位共用的不算）"));
    m_pCameras->setRange(1, 8);
    m_pCameras->setValue(1);
    pForm->addRow(QStringLiteral("方案名"), m_pName);
    pForm->addRow(QStringLiteral("品种名"), m_pRecipe);
    pForm->addRow(QStringLiteral("工位数"), m_pStations);
    pForm->addRow(QStringLiteral("每工位相机数"), m_pCameras);
    pLayout->addLayout(pForm);
    // 20261126 ZJH 工位表（原型新建方案小框里有）：每行一个工位，填名字、选相机是自己的还是和前面的工位共用
    auto* pTableHead = new QHBoxLayout();
    auto* pTableTitle = new QLabel(QStringLiteral("工位表"), this);
    pTableTitle->setToolTip(QStringLiteral("一行一个工位：名字、用哪台相机；行数就是上面的工位数"));
    pTableHead->addWidget(pTableTitle);
    pTableHead->addStretch(1);
    m_pAddRow = named(new QPushButton(QStringLiteral("＋ 加一行"), this), QStringLiteral("btnDlgAddStationRow"),
                      QStringLiteral("在最后加一个工位（最多 %1 个）").arg(s_nMaxNewStations));
    m_pAddRow->setAutoDefault(false);  // 20261126 ZJH 回车留给〔建好，开始调机〕
    connect(m_pAddRow, &QPushButton::clicked, this, [this] { m_pStations->setValue(m_pStations->value() + 1); });
    pTableHead->addWidget(m_pAddRow);
    pLayout->addLayout(pTableHead);
    // 20261126 ZJH 行放在滚动区里：行多了（最多 16 行）小框不一直长高，矮屏上〔建好，开始调机〕不会掉出屏幕（评审改）
    m_pRowsScroll = new QScrollArea(this);
    m_pRowsScroll->setObjectName(QStringLiteral("dlgStationScroll"));
    m_pRowsScroll->setFrameShape(QFrame::NoFrame);
    m_pRowsScroll->setWidgetResizable(true);
    m_pRowsScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_pRowsBox = new QWidget(m_pRowsScroll);
    m_pRowsBox->setObjectName(QStringLiteral("dlgStationRows"));
    m_pRowsLayout = new QVBoxLayout(m_pRowsBox);
    m_pRowsLayout->setContentsMargins(0, 0, 0, 0);
    m_pRowsScroll->setWidget(m_pRowsBox);
    pLayout->addWidget(m_pRowsScroll);
    // 20261126 ZJH 工位数改了：从最后加减行（中间某一行不要了用那一行的〔删〕）
    connect(m_pStations, &QSpinBox::valueChanged, this, [this](int nCount) {
        // 20261126 ZJH 少了：从最后删
        while (m_listRows.size() > nCount) {
            removeRow(static_cast<int>(m_listRows.size()) - 1);
        }
        // 20261126 ZJH 多了：接在最后，名字不和已有的重
        while (m_listRows.size() < nCount) {
            m_listRows.append({freeStationName(), 0, m_nNextRowKey++});
        }
        rebuildRows();
    });
    m_listRows.append({freeStationName(), 0, m_nNextRowKey++});
    auto* pNote = new QLabel(QStringLiteral("工位数、相机现场自己定；建好后还能加减。每个工位先带一个拍照位。"), this);
    pNote->setWordWrap(true);
    pNote->setToolTip(QStringLiteral("说明"));
    pLayout->addWidget(pNote);
    auto* pButtons = new QHBoxLayout();
    m_pCancel =
        named(new QPushButton(QStringLiteral("取消"), this), QStringLiteral("dlgCancel"), QStringLiteral("不建了"));
    m_pOk = named(new QPushButton(QStringLiteral("建好，开始调机"), this), QStringLiteral("btnCreateProject"),
                  QStringLiteral("按上面的设置建方案，直接进调机"));
    m_pOk->setDefault(true);
    pButtons->addStretch(1);
    pButtons->addWidget(m_pCancel);
    pButtons->addWidget(m_pOk);
    pLayout->addLayout(pButtons);
    rebuildRows();  // 20261126 ZJH 按钮都建好了再画工位表（重画时要把 Tab 顺序接到〔取消〕〔建好〕前面）
    connect(m_pCancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(m_pOk, &QPushButton::clicked, this, [this] {
        QList<NewStationSpec> listStations;
        // 20261126 ZJH 照工位表：名字、自己的相机数、和第几个工位共用
        for (int i = 0; i < m_listRows.size(); ++i) {
            const Row& row = m_listRows[i];
            // 20261126 ZJH 名字空着：说清是第几个工位（内核只会说“工位名不能为空”，行多了看不出是哪行；评审改）
            if (row.strName.trimmed().isEmpty()) {
                Q_EMIT m_ctrl.toast(QStringLiteral("第 %1 个工位的名字不能为空").arg(i + 1));
                if (auto* pName = m_pRowsBox->findChild<QLineEdit*>(QStringLiteral("dlgStationName_%1").arg(i + 1))) {
                    pName->setFocus();
                }
                return;
            }
            listStations.append({row.strName, m_pCameras->value(), row.nShareWith});
        }
        QString strErr;
        if (!m_ctrl.newProject(m_pName->text(), m_pRecipe->text(), listStations, strErr)) {
            Q_EMIT m_ctrl.toast(strErr);
            return;
        }
        accept();
    });
}

// 20261126 ZJH 回车：焦点在工位表的名字框里时跳到下一格；别的地方照旧（缺省按钮〔建好，开始调机〕）
void NewProjectDialog::keyPressEvent(QKeyEvent* pEvent) {
    const bool bEnter = pEvent->key() == Qt::Key_Return || pEvent->key() == Qt::Key_Enter;
    const QWidget* pFocus = focusWidget();  // 20261126 ZJH 现在焦点在谁身上
    if (bEnter && pFocus && pFocus->objectName().startsWith(QStringLiteral("dlgStationName_"))) {
        focusNextChild();
        pEvent->accept();
        return;
    }
    QDialog::keyPressEvent(pEvent);
}

// 20261126 ZJH 新一行的缺省名字：工位 N，N 从行数 + 1 起找一个没用过的
QString NewProjectDialog::freeStationName() const {
    for (int n = static_cast<int>(m_listRows.size()) + 1;; ++n) {
        const QString strName = QStringLiteral("工位%1").arg(n);
        bool bUsed = false;  // 20261126 ZJH 已有的行里有没有叫这个的
        for (const Row& row : m_listRows) {
            bUsed = bUsed || row.strName.trimmed() == strName;
        }
        // 20261126 ZJH 没人用：就它
        if (!bUsed) {
            return strName;
        }
    }
}

// 20261126 ZJH 删一行：共用它相机的行接着用它原来用的相机（它自己的就改回自己的，它和别人共用的就改成和那个工位共用），
// 指着它后面的行的序号往前挪一位
void NewProjectDialog::removeRow(int nIndex) {
    // 20261126 ZJH 至少留一个工位
    if (nIndex < 0 || nIndex >= m_listRows.size() || m_listRows.size() <= 1) {
        return;
    }
    // 20261126 ZJH 被删的行原来和谁共用（0 = 自己的相机）；它只能指前面的行，删掉它以后那个序号不变（评审改）
    const int nInherit = m_listRows[nIndex].nShareWith;
    m_listRows.removeAt(nIndex);
    for (Row& row : m_listRows) {
        // 20261126 ZJH nShareWith 从 1 起，被删的那一行是 nIndex + 1
        if (row.nShareWith == nIndex + 1) {
            row.nShareWith = nInherit;
        } else if (row.nShareWith > nIndex + 1) {
            --row.nShareWith;
        }
    }
}

// 20261126 ZJH 照 m_listRows 重画工位表（行不多，整表重建最省事）
void NewProjectDialog::rebuildRows() {
    // 20261126 ZJH 清掉旧的行
    while (QLayoutItem* pItem = m_pRowsLayout->takeAt(0)) {
        delete pItem->widget();
        delete pItem;
    }
    QWidget* pTabPrev = m_pAddRow;  // 20261126 ZJH Tab 顺序上的前一个控件
    for (int i = 0; i < m_listRows.size(); ++i) {
        const int nNo = i + 1;  // 20261126 ZJH 第几个工位（从 1 起）
        auto* pRow = new QWidget(m_pRowsBox);
        auto* pRowLayout = new QHBoxLayout(pRow);
        pRowLayout->setContentsMargins(0, 0, 0, 0);
        auto* pRowNo = new QLabel(QStringLiteral("工位 %1").arg(nNo), pRow);
        pRowNo->setToolTip(QStringLiteral("第 %1 个工位（PLC 寄存器区按这个顺序往后排）").arg(nNo));
        pRowLayout->addWidget(pRowNo);
        auto* pName = named(new QLineEdit(m_listRows[i].strName, pRow), QStringLiteral("dlgStationName_%1").arg(nNo),
                            QStringLiteral("第 %1 个工位的名字，现场怎么叫就怎么写").arg(nNo));
        // 20261126 ZJH 名字一改就记下；后面各行“和「…」共用”里的名字跟着换
        connect(pName, &QLineEdit::textChanged, this, [this, i](const QString& strText) {
            m_listRows[i].strName = strText;
            for (int k = i + 1; k < m_listRows.size(); ++k) {
                if (auto* pLater = m_pRowsBox->findChild<QComboBox*>(QStringLiteral("dlgStationCam_%1").arg(k + 1))) {
                    pLater->setItemText(i + 1, QStringLiteral("和「%1」共用").arg(strText.trimmed()));
                }
            }
        });
        pRowLayout->addWidget(pName, 1);
        auto* pCam = named(new QComboBox(pRow), QStringLiteral("dlgStationCam_%1").arg(nNo),
                           QStringLiteral("这个工位用哪台相机：自己的（台数看上面“每工位相机数”），"
                                          "或者和排在前面的一个工位共用（同一时刻只给一个工位取图）"));
        pCam->setSizeAdjustPolicy(QComboBox::AdjustToContents);  // 20261126 ZJH 字放得下，不截掉
        pCam->setMinimumWidth(150);                              // 20261126 ZJH 各行对齐，名字短也不缩得太窄
        pCam->addItem(QStringLiteral("自己的相机"), 0);          // 20261126 ZJH 0 = 不共用
        // 20261126 ZJH 只能和排在前面的工位共用
        for (int k = 0; k < i; ++k) {
            pCam->addItem(QStringLiteral("和「%1」共用").arg(m_listRows[k].strName.trimmed()), k + 1);
        }
        pCam->setCurrentIndex(m_listRows[i].nShareWith);  // 20261126 ZJH 第 0 项自己的，第 k 项和第 k 个工位共用
        connect(pCam, &QComboBox::currentIndexChanged, this,
                [this, i, pCam](int nItem) { m_listRows[i].nShareWith = pCam->itemData(nItem).toInt(); });
        pRowLayout->addWidget(pCam);
        auto* pDel = named(new QPushButton(QStringLiteral("删"), pRow), QStringLiteral("dlgStationDel_%1").arg(nNo),
                           QStringLiteral("不要这个工位（至少留一个）"));
        pDel->setAutoDefault(false);
        pDel->setEnabled(m_listRows.size() > 1);
        // 20261126 ZJH 删这一行：排到事件循环里做，这个按钮自己也在要重建的行里。
        // 按行的记号找行，不按行号：排着队的时候表重建过（连点两个〔删〕），行号已经不是原来那一行了（评审改）
        connect(
            pDel, &QPushButton::clicked, this,
            [this, nKey = m_listRows[i].nKey] {
                int nIndex = -1;  // 20261126 ZJH 这个记号现在在第几行；找不到说明已经删掉了
                for (int k = 0; k < m_listRows.size(); ++k) {
                    if (m_listRows[k].nKey == nKey) {
                        nIndex = k;
                    }
                }
                // 20261126 ZJH 已经删掉了：什么也不做
                if (nIndex < 0) {
                    return;
                }
                removeRow(nIndex);
                const QSignalBlocker blocker(m_pStations);  // 20261126 ZJH 行已经删了，别让工位数再从最后删一行
                m_pStations->setValue(static_cast<int>(m_listRows.size()));
                rebuildRows();
            },
            Qt::QueuedConnection);
        pRowLayout->addWidget(pDel);
        m_pRowsLayout->addWidget(pRow);
        // 20261126 ZJH 小框已经开着时新加的行要自己 show：布局是排到事件循环里才 show 它的，
        // 那之前它算“藏着”，下面按内容定滚动区高度会量到 0，整张表不见
        pRow->show();
        // 20261126 ZJH Tab 顺序：〔＋ 加一行〕→ 各行的名字、相机、〔删〕→〔取消〕〔建好〕（重建的控件缺省排在最后；评审改）
        QWidget::setTabOrder(pTabPrev, pName);
        QWidget::setTabOrder(pName, pCam);
        QWidget::setTabOrder(pCam, pDel);
        pTabPrev = pDel;
    }
    QWidget::setTabOrder(pTabPrev, m_pCancel);
    QWidget::setTabOrder(m_pCancel, m_pOk);
    m_pAddRow->setEnabled(m_listRows.size() < s_nMaxNewStations);
    // 20261126 ZJH 滚动区照内容定高，最多 s_nRowsMaxHeight；再多就滚
    m_pRowsLayout->activate();
    m_pRowsScroll->setFixedHeight(std::min(m_pRowsBox->sizeHint().height(), s_nRowsMaxHeight));
    adjustSize();  // 20261126 ZJH 行多了小框跟着长高（到滚动区的上限为止）
}

NewRecipeDialog::NewRecipeDialog(AppController& controller, QWidget* pParent) : QDialog(pParent), m_ctrl(controller) {
    setObjectName(QStringLiteral("newRecipeDialog"));
    setWindowTitle(QStringLiteral("新建品种"));
    setModal(true);
    auto* pLayout = new QVBoxLayout(this);
    auto* pForm = new QFormLayout();
    m_pName = named(new QLineEdit(QStringLiteral("新品种"), this), QStringLiteral("dlgNewRecipeName"),
                    QStringLiteral("品种名：一个尺寸一个品种"));
    m_pCopy = named(new QCheckBox(QStringLiteral("照抄当前品种，再改不一样的地方"), this),
                    QStringLiteral("dlgCopyRecipe"), QStringLiteral("照抄时参数都带过来，模板要在新品种上重新训练"));
    m_pCopy->setChecked(true);
    pForm->addRow(QStringLiteral("品种名"), m_pName);
    pForm->addRow(QString(), m_pCopy);
    pLayout->addLayout(pForm);
    // 20261126 ZJH 写出新品种会是几号（原型里有；PLC 工程师要照这个号写换品种），删掉的品种号不复用
    const Document* pDoc = m_ctrl.doc();  // 20261126 ZJH 当前方案；没有方案时这个小框开不出来，这里只是防一手
    auto* pNote = named(
        new QLabel(
            pDoc ? QStringLiteral("品种号 %1：PLC 发「换品种」带这个号就切到它。").arg(pDoc->project.nNextRecipeNo)
                 : QStringLiteral("PLC 发「换品种」带品种号就切到这个品种。"),
            this),
        QStringLiteral("dlgRecipeNoNote"), QStringLiteral("新品种的品种号；删掉的品种号不会再用"));
    pLayout->addWidget(pNote);
    auto* pButtons = new QHBoxLayout();
    auto* pCancel = named(new QPushButton(QStringLiteral("取消"), this), QStringLiteral("dlgRecipeCancel"),
                          QStringLiteral("不建了"));
    auto* pOk = named(new QPushButton(QStringLiteral("建好"), this), QStringLiteral("btnCreateRecipe"),
                      QStringLiteral("建这个品种并切过去"));
    pOk->setDefault(true);
    pButtons->addStretch(1);
    pButtons->addWidget(pCancel);
    pButtons->addWidget(pOk);
    pLayout->addLayout(pButtons);
    connect(pCancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(pOk, &QPushButton::clicked, this, [this] {
        QString strErr;
        if (!m_ctrl.newRecipe(m_pName->text(), m_pCopy->isChecked(), strErr)) {
            Q_EMIT m_ctrl.toast(strErr);
            return;
        }
        accept();
    });
}

// ================================================================ 加工位

AddStationDialog::AddStationDialog(AppController& controller, QWidget* pParent) : QDialog(pParent), m_ctrl(controller) {
    setObjectName(QStringLiteral("addStationDialog"));
    setWindowTitle(QStringLiteral("加工位"));
    setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);  // 20261119 ZJH 软件里不出系统标题栏
    auto* pLayout = new QVBoxLayout(this);
    pLayout->addWidget(new QLabel(QStringLiteral("加工位"), this));
    auto* pForm = new QFormLayout();
    const Document* pDoc = m_ctrl.doc();                                       // 20261119 ZJH 当前方案
    const qsizetype nStations = pDoc ? pDoc->project.listStations.size() : 0;  // 20261119 ZJH 现有几个工位
    auto* pName = named(new QLineEdit(QStringLiteral("工位%1").arg(nStations + 1), this),
                        QStringLiteral("dlgStationName"), QStringLiteral("工位的名字，现场怎么叫就怎么写"));
    pForm->addRow(QStringLiteral("工位名"), pName);
    auto* pCamera =
        named(new QComboBox(this), QStringLiteral("dlgStationCamera"),
              QStringLiteral("这个工位用哪台相机：新加一台，或者和别的工位共用一台（同一时刻只给一个工位取图）"));
    pCamera->addItem(QStringLiteral("新加一台相机"), 0);  // 20261119 ZJH 0 = 新加
    // 20261119 ZJH 方案里已有的相机
    for (const Camera& camera : pDoc ? pDoc->project.listCameras : QList<Camera>()) {
        pCamera->addItem(camera.strName, camera.nId);
    }
    pForm->addRow(QStringLiteral("相机"), pCamera);
    pLayout->addLayout(pForm);
    auto* pNote = new QLabel(QStringLiteral("每个工位占一块 PLC 寄存器区（100 个字），基址自动排在后面，可以在「PLC "
                                            "指令清单」里改。新工位先带一个拍照位。"),
                             this);
    pNote->setWordWrap(true);
    pNote->setToolTip(QStringLiteral("说明"));
    pLayout->addWidget(pNote);
    auto* pButtons = new QHBoxLayout();
    pButtons->addStretch(1);
    auto* pCancel = named(new QPushButton(QStringLiteral("取消"), this), QStringLiteral("dlgStationCancel"),
                          QStringLiteral("不加了"));
    connect(pCancel, &QPushButton::clicked, this, &QDialog::reject);
    pButtons->addWidget(pCancel);
    auto* pCreate = named(new QPushButton(QStringLiteral("加上"), this), QStringLiteral("btnCreateStation"),
                          QStringLiteral("加上这个工位（可撤销）"));
    pCreate->setDefault(true);
    connect(pCreate, &QPushButton::clicked, this, [this, pName, pCamera] {
        QString strErr;
        // 20261119 ZJH 加不上：说原因，框留着让人改
        if (!m_ctrl.addStation(pName->text(), pCamera->currentData().toInt(), strErr)) {
            Q_EMIT m_ctrl.toast(strErr);
            return;
        }
        accept();
    });
    pButtons->addWidget(pCreate);
    pLayout->addLayout(pButtons);
}

// ================================================================ 量已知尺寸算比例（docs/12 第 7 节）

KnownSizeDialog::KnownSizeDialog(AppController& controller, bool bCamera, QWidget* pParent)
    : QDialog(pParent), m_ctrl(controller) {
    setObjectName(QStringLiteral("knownSizeDialog"));
    setWindowTitle(QStringLiteral("量已知尺寸算"));
    setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);  // 20261126 ZJH 软件里不出系统标题栏
    auto* pLayout = new QVBoxLayout(this);
    auto* pTitle = new QLabel(
        bCamera ? QStringLiteral("量已知尺寸算这台相机的像素当量") : QStringLiteral("量已知尺寸算当前品种的标定"),
        this);
    pTitle->setToolTip(QStringLiteral("钉图上量一段已知真实尺寸的长度：真实尺寸 ÷ 量到的像素 = 每像素多少毫米"));
    pLayout->addWidget(pTitle);
    auto* pForm = new QFormLayout();
    auto* pSource = named(new QComboBox(this), QStringLiteral("dlgKnownTool"),
                          QStringLiteral("钉住的图上量这段已知尺寸的工具：卡尺（边对的宽度）、找圆（直径）、"
                                         "几何运算（距离）；先把工具调好、在钉图上量成"));
    const QList<AppController::KnownSizeSource> listSources = m_ctrl.knownSizeSources();
    for (const AppController::KnownSizeSource& source : listSources) {
        pSource->addItem(source.strLabel, source.nToolId);
    }
    pForm->addRow(QStringLiteral("量的工具"), pSource);
    auto* pMm = named(new QDoubleSpinBox(this), QStringLiteral("dlgKnownMm"),
                      QStringLiteral("这段的真实尺寸（毫米），用卡尺、量规量过的数"));
    pMm->setDecimals(4);
    pMm->setRange(0, 100000);
    pMm->setSuffix(QStringLiteral(" mm"));
    pForm->addRow(QStringLiteral("真实尺寸"), pMm);
    pLayout->addLayout(pForm);
    auto* pNote = new QLabel(
        listSources.isEmpty()
            ? QStringLiteral("钉住的图上还没有量到长度的工具：先加卡尺（边对）、找圆或几何运算（距离），在钉图上量成")
            : QStringLiteral("按像素是方的算：横向、纵向填一样的比例；横竖不一样的相机先按这个算，再分别改"),
        this);
    pNote->setObjectName(QStringLiteral("dlgKnownNote"));
    pNote->setWordWrap(true);
    pNote->setToolTip(QStringLiteral("横竖比例不一样的相机：先按这个算，再在比例格子里把横向、纵向分别改准"));
    pLayout->addWidget(pNote);
    auto* pButtons = new QHBoxLayout();
    pButtons->addStretch(1);
    auto* pCancel = named(new QPushButton(QStringLiteral("关掉"), this), QStringLiteral("dlgKnownCancel"),
                          QStringLiteral("不算了"));
    connect(pCancel, &QPushButton::clicked, this, &QDialog::reject);
    pButtons->addWidget(pCancel);
    auto* pApply = named(new QPushButton(QStringLiteral("算出来填上"), this), QStringLiteral("btnKnownSizeApply"),
                         QStringLiteral("真实尺寸 ÷ 量到的像素 = 每像素多少毫米，填进去（可撤销）"));
    pApply->setDefault(true);
    pApply->setEnabled(!listSources.isEmpty());
    connect(pApply, &QPushButton::clicked, this, [this, pSource, pMm, bCamera] {
        QString strErr;
        double dScale = 0;
        // 20261126 ZJH 算不出来：说原因，框留着让人改
        if (!m_ctrl.applyKnownSize(pSource->currentData().toInt(), pMm->value(), bCamera, strErr, &dScale)) {
            Q_EMIT m_ctrl.toast(strErr);
            return;
        }
        Q_EMIT m_ctrl.toast(QStringLiteral("填上了：每像素 %1 mm").arg(QString::number(dScale, 'f', 6)));
        accept();
    });
    pButtons->addWidget(pApply);
    pLayout->addLayout(pButtons);
}

// ================================================================ 权限（docs/08 第 3、4 节）

namespace {

// 20261124 ZJH 级别下拉
QComboBox* levelCombo(QWidget* pParent, const QString& strName) {
    auto* pCombo =
        named(new QComboBox(pParent), strName, QStringLiteral("操作员只能生产；工程师能调机；管理员还能管人和设置"));
    pCombo->addItem(userLevelText(UserLevel::Operator), static_cast<int>(UserLevel::Operator));
    pCombo->addItem(userLevelText(UserLevel::Engineer), static_cast<int>(UserLevel::Engineer));
    pCombo->addItem(userLevelText(UserLevel::Admin), static_cast<int>(UserLevel::Admin));
    return pCombo;
}

// 20261124 ZJH 口令输入框
QLineEdit* passwordEdit(QWidget* pParent, const QString& strName, const QString& strTip) {
    auto* pEdit = named(new QLineEdit(pParent), strName, strTip);
    pEdit->setEchoMode(QLineEdit::Password);
    return pEdit;
}

}  // namespace

AboutDialog::AboutDialog(AppController& controller, QWidget* pParent) : QDialog(pParent) {
    setObjectName(QStringLiteral("aboutDialog"));
    setWindowTitle(QStringLiteral("关于观微"));
    setModal(true);
    auto* pLayout = new QVBoxLayout(this);
    // 20261127 ZJH 最上面放图标
    auto* pLogo = named(new QLabel(this), QStringLiteral("aboutLogo"), QStringLiteral("观微"));
    pLogo->setPixmap(brandIcon().pixmap(QSize(64, 64), devicePixelRatioF()));
    pLayout->addWidget(pLogo, 0, Qt::AlignLeft);
    QString strMvsErr;  // 20261124 ZJH 海康运行库：只在用海康相机时需要
    const bool bMvs = hik::compiledIn() && hik::loadRuntime(strMvsErr);
    const QString strHalcon = controller.halconProblem().isEmpty()
                                  ? QStringLiteral("%1，能用").arg(halconRuntimeVersion())
                                  : QStringLiteral("用不了：%1").arg(controller.halconProblem());
    const QStringList listLines{
        QStringLiteral("观微 %1").arg(QStringLiteral(GW_VERSION_STRING)),
        QStringLiteral("数据根：%1").arg(QDir::toNativeSeparators(controller.dataRoot())),
        QStringLiteral("HALCON：%1").arg(strHalcon),
        bMvs ? QStringLiteral("海康相机运行库（MVS）：能用")
             : QStringLiteral("海康相机运行库（MVS）：用不了（只在用海康相机时需要）。%1")
                   .arg(hik::compiledIn() ? strMvsErr : QStringLiteral("本版本没带海康相机支持")),
        QStringLiteral("Qt %1").arg(QString::fromLatin1(qVersion())),
    };
    auto* pText = named(new QLabel(listLines.join(QLatin1Char('\n')), this), QStringLiteral("aboutText"),
                        QStringLiteral("版本和开机自检结果；现场报问题时把这几行发过来"));
    pText->setTextInteractionFlags(Qt::TextSelectableByMouse);
    pText->setWordWrap(true);
    pLayout->addWidget(pText);
    auto* pClose =
        named(new QPushButton(QStringLiteral("关掉"), this), QStringLiteral("aboutClose"), QStringLiteral("关掉"));
    connect(pClose, &QPushButton::clicked, this, &QDialog::accept);
    pLayout->addWidget(pClose, 0, Qt::AlignRight);
}

QString HelpDialog::cardsDir() {
    return QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("操作卡"));
}

HelpDialog::HelpDialog(AppController& controller, QWidget* pParent) : QDialog(pParent) {
    setObjectName(QStringLiteral("helpDialog"));
    setWindowTitle(QStringLiteral("操作卡"));
    setModal(true);
    resize(1040, 760);
    auto* pLayout = new QVBoxLayout(this);
    auto* pTop = new QHBoxLayout();
    auto* pCards = named(new QComboBox(this), QStringLiteral("helpCards"), QStringLiteral("选一张操作卡"));
    pTop->addWidget(pCards, 1);
    auto* pClose =
        named(new QPushButton(QStringLiteral("关掉"), this), QStringLiteral("helpClose"), QStringLiteral("关掉"));
    pTop->addWidget(pClose);
    pLayout->addLayout(pTop);
    auto* pView = named(new QTextBrowser(this), QStringLiteral("helpView"),
                        QStringLiteral("照着卡一步步点；每步右边的图是点完该看到的样子"));
    pView->setOpenLinks(false);  // 20261124 ZJH 卡里的链接（别的卡）在下拉里换，不在这里跳
    pLayout->addWidget(pView, 1);
    connect(pClose, &QPushButton::clicked, this, &QDialog::accept);
    // 20261124 ZJH 卡：README 加 1-、2-、3- 开头的
    const QDir dirCards(cardsDir());
    QStringList listFiles = dirCards.entryList({QStringLiteral("*.md")}, QDir::Files, QDir::Name);
    listFiles.removeAll(QStringLiteral("README.md"));
    // 20261126 ZJH 卡号到了两位数（卡 10 蓝膜取料）：按文件名开头的卡号排，不然“10-”排到“2-”前面
    const auto cardNo = [](const QString& strFile) {
        bool bOk = false;                                                     // 20261126 ZJH 开头是不是数字
        const int nNo = strFile.section(QLatin1Char('-'), 0, 0).toInt(&bOk);  // 20261126 ZJH “-”前面那一段当卡号
        return bOk ? nNo : INT_MAX;                                           // 20261126 ZJH 不是数字开头的排在最后
    };
    // 20261126 ZJH 稳定排序：卡号一样的（不该有）保持按文件名排的先后
    std::stable_sort(listFiles.begin(), listFiles.end(),
                     [&](const QString& strA, const QString& strB) { return cardNo(strA) < cardNo(strB); });
    if (dirCards.exists(QStringLiteral("README.md"))) {
        listFiles.prepend(QStringLiteral("README.md"));
    }
    for (const QString& strFile : listFiles) {
        pCards->addItem(strFile == QStringLiteral("README.md") ? QStringLiteral("目录") : QFileInfo(strFile).baseName(),
                        dirCards.filePath(strFile));
    }
    // 20261124 ZJH 没有卡（没装、目录被删）：说清在哪找
    if (listFiles.isEmpty()) {
        pView->setPlainText(
            QStringLiteral("找不到操作卡：%1\n重装观微会带上。").arg(QDir::toNativeSeparators(cardsDir())));
        pCards->setEnabled(false);
        return;
    }
    const auto show = [pView, pCards](int nIndex) {
        // 20261124 ZJH Markdown 按文件显示，图按卡所在目录找
        pView->setSource(QUrl::fromLocalFile(pCards->itemData(nIndex).toString()), QTextDocument::MarkdownResource);
    };
    connect(pCards, &QComboBox::currentIndexChanged, this, show);
    show(0);
    Q_UNUSED(controller);
}

LoginDialog::LoginDialog(AppController& controller, QWidget* pParent) : QDialog(pParent) {
    setObjectName(QStringLiteral("loginDialog"));
    setWindowTitle(QStringLiteral("登录"));
    setModal(true);
    auto* pLayout = new QVBoxLayout(this);
    auto* pForm = new QFormLayout();
    auto* pUser = named(new QComboBox(this), QStringLiteral("dlgLoginUser"), QStringLiteral("选是谁"));
    for (const UserStore::User& user : controller.users()) {
        pUser->addItem(QStringLiteral("%1（%2）").arg(user.strName, userLevelText(user.eLevel)), user.strName);
    }
    auto* pPassword =
        passwordEdit(this, QStringLiteral("dlgLoginPassword"), QStringLiteral("口令；连错 5 次锁 5 分钟"));
    pForm->addRow(QStringLiteral("用户"), pUser);
    pForm->addRow(QStringLiteral("口令"), pPassword);
    pLayout->addLayout(pForm);
    auto* pButtons = new QHBoxLayout();
    auto* pCancel = named(new QPushButton(QStringLiteral("取消"), this), QStringLiteral("dlgLoginCancel"),
                          QStringLiteral("不登录了"));
    auto* pOk =
        named(new QPushButton(QStringLiteral("登录"), this), QStringLiteral("btnDoLogin"), QStringLiteral("登录"));
    pOk->setDefault(true);
    pButtons->addStretch(1);
    pButtons->addWidget(pCancel);
    pButtons->addWidget(pOk);
    pLayout->addLayout(pButtons);
    connect(pCancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(pOk, &QPushButton::clicked, this, [this, &controller, pUser, pPassword] {
        QString strErr;
        if (!controller.login(pUser->currentData().toString(), pPassword->text(), strErr)) {
            Q_EMIT controller.toast(strErr);
            pPassword->clear();
            return;
        }
        accept();
    });
}

FirstAdminDialog::FirstAdminDialog(AppController& controller, QWidget* pParent) : QDialog(pParent) {
    setObjectName(QStringLiteral("firstAdminDialog"));
    setWindowTitle(QStringLiteral("建第一个管理员"));
    setModal(true);
    auto* pLayout = new QVBoxLayout(this);
    auto* pNote = new QLabel(QStringLiteral("建了以后权限才生效：操作员只能生产，调机要工程师登录。\n"
                                            "口令自己设、没有缺省口令；忘了只能重装时清掉用户。"),
                             this);
    pNote->setToolTip(QStringLiteral("说明"));
    pLayout->addWidget(pNote);
    auto* pForm = new QFormLayout();
    auto* pName = named(new QLineEdit(this), QStringLiteral("dlgAdminName"), QStringLiteral("管理员的用户名"));
    auto* pPassword = passwordEdit(this, QStringLiteral("dlgAdminPassword"), QStringLiteral("口令，至少 4 位"));
    auto* pAgain = passwordEdit(this, QStringLiteral("dlgAdminPassword2"), QStringLiteral("再输一遍口令"));
    pForm->addRow(QStringLiteral("用户名"), pName);
    pForm->addRow(QStringLiteral("口令"), pPassword);
    pForm->addRow(QStringLiteral("再输一遍"), pAgain);
    pLayout->addLayout(pForm);
    auto* pButtons = new QHBoxLayout();
    auto* pCancel = named(new QPushButton(QStringLiteral("以后再说"), this), QStringLiteral("dlgAdminCancel"),
                          QStringLiteral("先不建（谁都能改方案）"));
    auto* pOk = named(new QPushButton(QStringLiteral("建好"), this), QStringLiteral("btnCreateAdmin"),
                      QStringLiteral("建这个管理员并登录"));
    pOk->setDefault(true);
    pButtons->addStretch(1);
    pButtons->addWidget(pCancel);
    pButtons->addWidget(pOk);
    pLayout->addLayout(pButtons);
    connect(pCancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(pOk, &QPushButton::clicked, this, [this, &controller, pName, pPassword, pAgain] {
        QString strErr;
        if (pPassword->text() != pAgain->text()) {
            Q_EMIT controller.toast(QStringLiteral("两遍口令不一样"));
            return;
        }
        if (!controller.createFirstAdmin(pName->text(), pPassword->text(), strErr)) {
            Q_EMIT controller.toast(strErr);
            return;
        }
        accept();
    });
}

UsersDialog::UsersDialog(AppController& controller, QWidget* pParent) : QDialog(pParent), m_ctrl(controller) {
    setObjectName(QStringLiteral("usersDialog"));
    setWindowTitle(QStringLiteral("用户和方案口令"));
    setModal(true);
    auto* pLayout = new QVBoxLayout(this);
    auto* pTable = named(new QTableWidget(0, 2, this), QStringLiteral("dlgUsersTable"), QStringLiteral("现有的用户"));
    pTable->setHorizontalHeaderLabels({QStringLiteral("用户"), QStringLiteral("级别")});
    pTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    pTable->setSelectionMode(QAbstractItemView::SingleSelection);
    pTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    pLayout->addWidget(pTable);
    // 20261124 ZJH 选中的那个：改口令、改级别、删掉
    auto* pRowSel = new QHBoxLayout();
    auto* pNewPw = passwordEdit(this, QStringLiteral("dlgUserNewPassword"), QStringLiteral("选中的用户的新口令"));
    auto* pBtnPw = named(new QPushButton(QStringLiteral("改口令"), this), QStringLiteral("btnUserSetPassword"),
                         QStringLiteral("把选中的用户的口令改成左边填的"));
    auto* pLevel = levelCombo(this, QStringLiteral("dlgUserLevel"));
    auto* pBtnLevel = named(new QPushButton(QStringLiteral("改级别"), this), QStringLiteral("btnUserSetLevel"),
                            QStringLiteral("把选中的用户改成左边选的级别（至少留一个管理员）"));
    auto* pBtnRemove = named(new QPushButton(QStringLiteral("删掉"), this), QStringLiteral("btnUserRemove"),
                             QStringLiteral("删掉选中的用户（至少留一个管理员）"));
    for (QWidget* pWidget : std::initializer_list<QWidget*>{pNewPw, pBtnPw, pLevel, pBtnLevel, pBtnRemove}) {
        pRowSel->addWidget(pWidget);
    }
    pLayout->addLayout(pRowSel);
    // 20261124 ZJH 加人
    auto* pRowAdd = new QHBoxLayout();
    auto* pAddName = named(new QLineEdit(this), QStringLiteral("dlgAddUserName"), QStringLiteral("新用户的名字"));
    auto* pAddLevel = levelCombo(this, QStringLiteral("dlgAddUserLevel"));
    pAddLevel->setCurrentIndex(1);
    auto* pAddPw = passwordEdit(this, QStringLiteral("dlgAddUserPassword"), QStringLiteral("新用户的口令，至少 4 位"));
    auto* pBtnAdd = named(new QPushButton(QStringLiteral("加上"), this), QStringLiteral("btnAddUser"),
                          QStringLiteral("加这个用户"));
    // 20261124 ZJH 框里写上填什么
    pNewPw->setPlaceholderText(QStringLiteral("选中的人的新口令"));
    pAddName->setPlaceholderText(QStringLiteral("名字"));
    pAddPw->setPlaceholderText(QStringLiteral("口令（至少 4 位）"));
    pRowAdd->addWidget(new QLabel(QStringLiteral("加人"), this));
    for (QWidget* pWidget : std::initializer_list<QWidget*>{pAddName, pAddLevel, pAddPw, pBtnAdd}) {
        pRowAdd->addWidget(pWidget);
    }
    pLayout->addLayout(pRowAdd);
    // 20261124 ZJH 多久不动退回操作员
    auto* pRowIdle = new QHBoxLayout();
    auto* pIdle = named(new QSpinBox(this), QStringLiteral("dlgIdleMinutes"),
                        QStringLiteral("登录后多久没人动就退回操作员（生产中不退）"));
    pIdle->setRange(1, 240);
    pIdle->setSuffix(QStringLiteral(" 分钟"));
    pIdle->setValue(controller.idleMinutes());
    pRowIdle->addWidget(new QLabel(QStringLiteral("不动多久退回操作员"), this));
    pRowIdle->addWidget(pIdle);
    pRowIdle->addStretch(1);
    pLayout->addLayout(pRowIdle);
    // 20261124 ZJH 方案口令锁
    auto* pRowLock = new QHBoxLayout();
    auto* pLockPw = passwordEdit(this, QStringLiteral("dlgLockPassword"),
                                 QStringLiteral("方案口令：锁了以后工程师改方案结构要先输它，改品种参数不用"));
    auto* pBtnLock = named(new QPushButton(QStringLiteral("锁方案"), this), QStringLiteral("btnLockProject"),
                           QStringLiteral("用左边的口令锁这个方案（可撤销）"));
    auto* pBtnUnlockAll = named(new QPushButton(QStringLiteral("解除方案口令"), this), QStringLiteral("btnClearLock"),
                                QStringLiteral("不再锁这个方案（可撤销）"));
    pLockPw->setPlaceholderText(QStringLiteral("至少 4 位"));
    pRowLock->addWidget(new QLabel(QStringLiteral("方案口令"), this));
    pRowLock->addWidget(pLockPw);
    pRowLock->addWidget(pBtnLock);
    pRowLock->addWidget(pBtnUnlockAll);
    pLayout->addLayout(pRowLock);
    auto* pClose = named(new QPushButton(QStringLiteral("关掉"), this), QStringLiteral("dlgUsersClose"),
                         QStringLiteral("关掉（改的都已经生效）"));
    pLayout->addWidget(pClose, 0, Qt::AlignRight);
    connect(pClose, &QPushButton::clicked, this, &QDialog::accept);
    const auto selected = [pTable]() -> QString {
        const int nRow = pTable->currentRow();
        return nRow >= 0 && pTable->item(nRow, 0) ? pTable->item(nRow, 0)->text() : QString();
    };
    const auto report = [this](bool bOk, const QString& strErr, const QString& strDone) {
        Q_EMIT m_ctrl.toast(bOk ? strDone : strErr);
        reload();
    };
    connect(pBtnPw, &QPushButton::clicked, this, [this, selected, pNewPw, report] {
        QString strErr;
        report(m_ctrl.setUserPassword(selected(), pNewPw->text(), strErr), strErr, QStringLiteral("口令改好了"));
        pNewPw->clear();
    });
    connect(pBtnLevel, &QPushButton::clicked, this, [this, selected, pLevel, report] {
        QString strErr;
        report(m_ctrl.setUserLevel(selected(), static_cast<UserLevel>(pLevel->currentData().toInt()), strErr), strErr,
               QStringLiteral("级别改好了"));
    });
    connect(pBtnRemove, &QPushButton::clicked, this, [this, selected, report] {
        QString strErr;
        report(m_ctrl.removeUser(selected(), strErr), strErr, QStringLiteral("删掉了"));
    });
    connect(pBtnAdd, &QPushButton::clicked, this, [this, pAddName, pAddLevel, pAddPw, report] {
        QString strErr;
        const bool bOk = m_ctrl.addUser(pAddName->text(), static_cast<UserLevel>(pAddLevel->currentData().toInt()),
                                        pAddPw->text(), strErr);
        report(bOk, strErr, QStringLiteral("加上了"));
        if (bOk) {
            pAddName->clear();
            pAddPw->clear();
        }
    });
    connect(pIdle, &QSpinBox::editingFinished, this, [this, pIdle] {
        QString strErr;
        if (!m_ctrl.setIdleMinutes(pIdle->value(), strErr)) {
            Q_EMIT m_ctrl.toast(strErr);
        }
    });
    connect(pBtnLock, &QPushButton::clicked, this, [this, pLockPw, report] {
        QString strErr;
        if (pLockPw->text().isEmpty()) {
            Q_EMIT m_ctrl.toast(QStringLiteral("先填方案口令"));
            return;
        }
        report(m_ctrl.setProjectLock(pLockPw->text(), strErr), strErr, QStringLiteral("方案锁好了"));
        pLockPw->clear();
    });
    connect(pBtnUnlockAll, &QPushButton::clicked, this, [this, report] {
        QString strErr;
        report(m_ctrl.setProjectLock(QString(), strErr), strErr, QStringLiteral("方案口令解除了"));
    });
    reload();
}

void UsersDialog::reload() {
    auto* pTable = findChild<QTableWidget*>(QStringLiteral("dlgUsersTable"));
    const QList<UserStore::User> listUsers = m_ctrl.users();
    pTable->setRowCount(static_cast<int>(listUsers.size()));
    for (int i = 0; i < listUsers.size(); ++i) {
        pTable->setItem(i, 0, new QTableWidgetItem(listUsers[i].strName));
        pTable->setItem(i, 1, new QTableWidgetItem(userLevelText(listUsers[i].eLevel)));
    }
}

UnlockDialog::UnlockDialog(AppController& controller, QWidget* pParent) : QDialog(pParent) {
    setObjectName(QStringLiteral("unlockDialog"));
    setWindowTitle(QStringLiteral("解锁方案"));
    setModal(true);
    auto* pLayout = new QVBoxLayout(this);
    auto* pPassword = passwordEdit(this, QStringLiteral("dlgUnlockPassword"),
                                   QStringLiteral("方案口令（管理员设的）；输对一次，这次登录内改方案结构都不用再输"));
    pLayout->addWidget(
        new QLabel(QStringLiteral("这个方案锁了：改工位、拍照位、工具、相机、PLC 要先输方案口令"), this));
    pLayout->addWidget(pPassword);
    auto* pButtons = new QHBoxLayout();
    auto* pCancel = named(new QPushButton(QStringLiteral("取消"), this), QStringLiteral("dlgUnlockCancel"),
                          QStringLiteral("不解锁"));
    auto* pOk = named(new QPushButton(QStringLiteral("解锁"), this), QStringLiteral("btnDoUnlock"),
                      QStringLiteral("输对了就能改方案结构"));
    pOk->setDefault(true);
    pButtons->addStretch(1);
    pButtons->addWidget(pCancel);
    pButtons->addWidget(pOk);
    pLayout->addLayout(pButtons);
    connect(pCancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(pOk, &QPushButton::clicked, this, [this, &controller, pPassword] {
        QString strErr;
        if (!controller.unlockProject(pPassword->text(), strErr)) {
            Q_EMIT controller.toast(strErr);
            pPassword->clear();
            return;
        }
        accept();
    });
}

}  // namespace gw
