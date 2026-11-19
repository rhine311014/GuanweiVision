// 20261119 ZJH 小框实现
#include "Dialogs.h"

#include <QCheckBox>
#include <QComboBox>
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

}  // namespace gw
