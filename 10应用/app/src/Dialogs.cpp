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
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

#include "AppController.h"

namespace gw {

namespace {

// 20261119 ZJH 设名字和悬停说明
template <typename W>
W* named(W* pWidget, const QString& strName, const QString& strTip) {
    pWidget->setObjectName(strName);
    pWidget->setToolTip(strTip);
    return pWidget;
}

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
    m_pStations =
        named(new QSpinBox(this), QStringLiteral("dlgStations"), QStringLiteral("工位数：每个工位一块 PLC 寄存器区"));
    m_pStations->setRange(1, 16);
    m_pStations->setValue(1);
    m_pCameras = named(new QSpinBox(this), QStringLiteral("dlgCameras"), QStringLiteral("每个工位的相机数"));
    m_pCameras->setRange(1, 8);
    m_pCameras->setValue(1);
    pForm->addRow(QStringLiteral("方案名"), m_pName);
    pForm->addRow(QStringLiteral("品种名"), m_pRecipe);
    pForm->addRow(QStringLiteral("工位数"), m_pStations);
    pForm->addRow(QStringLiteral("每工位相机数"), m_pCameras);
    pLayout->addLayout(pForm);
    auto* pNote = new QLabel(QStringLiteral("工位数、相机现场自己定；建好后还能加减。每个工位先带一个拍照位。"), this);
    pNote->setWordWrap(true);
    pNote->setToolTip(QStringLiteral("说明"));
    pLayout->addWidget(pNote);
    auto* pButtons = new QHBoxLayout();
    auto* pCancel =
        named(new QPushButton(QStringLiteral("取消"), this), QStringLiteral("dlgCancel"), QStringLiteral("不建了"));
    auto* pOk = named(new QPushButton(QStringLiteral("建好，开始调机"), this), QStringLiteral("btnCreateProject"),
                      QStringLiteral("按上面的设置建方案，直接进调机"));
    pOk->setDefault(true);
    pButtons->addStretch(1);
    pButtons->addWidget(pCancel);
    pButtons->addWidget(pOk);
    pLayout->addLayout(pButtons);
    connect(pCancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(pOk, &QPushButton::clicked, this, [this] {
        QList<NewStationSpec> listStations;
        for (int i = 1; i <= m_pStations->value(); ++i) {
            listStations.append({QStringLiteral("工位%1").arg(i), m_pCameras->value()});
        }
        QString strErr;
        if (!m_ctrl.newProject(m_pName->text(), m_pRecipe->text(), listStations, strErr)) {
            Q_EMIT m_ctrl.toast(strErr);
            return;
        }
        accept();
    });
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
    auto* pNote = new QLabel(QStringLiteral("PLC 发「换品种」带品种号就切到这个品种。"), this);
    pNote->setToolTip(QStringLiteral("说明"));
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
