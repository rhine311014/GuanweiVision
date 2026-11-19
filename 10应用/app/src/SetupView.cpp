// 20261119 ZJH 调机画面实现
#include "SetupView.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "AppController.h"
#include "ImageCanvas.h"
#include "gw/acq/Synth.h"
#include "gw/core/FakePlc.h"
#include "gw/core/Follow.h"

namespace gw {

namespace {

// 20261119 ZJH 步骤名 -> 控件名
const QList<std::pair<QString, QString>> s_listStepNames{
    {QStringLiteral("相机"), QStringLiteral("step_camera")},  {QStringLiteral("定位"), QStringLiteral("step_locate")},
    {QStringLiteral("测量"), QStringLiteral("step_measure")}, {QStringLiteral("判定"), QStringLiteral("step_judge")},
    {QStringLiteral("输出"), QStringLiteral("step_output")},  {QStringLiteral("运行"), QStringLiteral("step_run")},
};

// 20261119 ZJH 设名字和悬停说明
template <typename W>
W* named(W* pWidget, const QString& strName, const QString& strTip) {
    pWidget->setObjectName(strName);
    pWidget->setToolTip(strTip);
    return pWidget;
}

// 20261119 ZJH 一个数字写短
QString num(double dValue, int nDecimals = 3) {
    QString str = QString::number(dValue, 'f', nDecimals);
    while (str.contains(QLatin1Char('.')) && (str.endsWith(QLatin1Char('0')) || str.endsWith(QLatin1Char('.')))) {
        str.chop(1);
    }
    return str;
}

// 20261119 ZJH 读参数对象里的数
double numOf(const JsonNode* pObj, const char* pKey, double dFallback = 0) {
    const JsonNode* p = pObj && pObj->isObject() ? pObj->find(QLatin1String(pKey)) : nullptr;
    return p && p->isNumber() ? p->toNumber() : dFallback;
}

// 20261119 ZJH 清空布局里的控件
void clearLayout(QLayout* pLayout) {
    while (QLayoutItem* pItem = pLayout->takeAt(0)) {
        if (QWidget* pWidget = pItem->widget()) {
            // 20261119 ZJH 不能立即 delete（按钮可能正在发自己的 clicked）；先摘下来、去掉名字再延后删，
            // 否则新建的同名控件 findChild 会先找到这个旧的
            pWidget->hide();
            pWidget->setObjectName(QString());
            pWidget->setParent(nullptr);
            pWidget->deleteLater();
        }
        if (QLayout* pChild = pItem->layout()) {
            clearLayout(pChild);
        }
        delete pItem;
    }
}

}  // namespace

// ================================================================ 卡尺灰度曲线

// 20261119 ZJH 读数条里的投影灰度曲线：黄线是采用的边，灰虚线是其他候选边
class ProfileWidget : public QWidget {
public:
    explicit ProfileWidget(QWidget* pParent) : QWidget(pParent) {
        setObjectName(QStringLiteral("profile"));
        setToolTip(QStringLiteral("卡尺方向的投影灰度：黄线是采用的边，灰虚线是其他候选边"));
        setMinimumHeight(90);
    }
    void setData(const QList<double>& listProfile, const QList<double>& listCandidates,
                 const QList<double>& listChosen) {
        m_listProfile = listProfile;
        m_listCandidates = listCandidates;
        m_listChosen = listChosen;
        update();
    }
    const QList<double>& profile() const { return m_listProfile; }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.fillRect(rect(), QColor(20, 24, 30));
        if (m_listProfile.size() < 2) {
            return;
        }
        const double dW = width() - 8, dH = height() - 8;
        const auto xOf = [&](double dPos) { return 4 + dW * dPos / (m_listProfile.size() - 1); };
        QPolygonF poly;
        for (int i = 0; i < m_listProfile.size(); ++i) {
            poly << QPointF(xOf(i), 4 + dH * (1 - m_listProfile[i] / 255.0));
        }
        painter.setPen(QPen(QColor(141, 154, 173), 1.5));
        painter.drawPolyline(poly);
        painter.setPen(QPen(QColor(120, 120, 120), 1, Qt::DashLine));
        for (double dPos : m_listCandidates) {
            painter.drawLine(QPointF(xOf(dPos), 4), QPointF(xOf(dPos), 4 + dH));
        }
        painter.setPen(QPen(QColor(255, 214, 64), 2));
        for (double dPos : m_listChosen) {
            painter.drawLine(QPointF(xOf(dPos), 4), QPointF(xOf(dPos), 4 + dH));
        }
    }

private:
    QList<double> m_listProfile;
    QList<double> m_listCandidates;
    QList<double> m_listChosen;
};

// ================================================================ 构造

SetupView::SetupView(AppController& controller, QWidget* pParent) : QWidget(pParent), m_ctrl(controller) {
    setObjectName(QStringLiteral("setupView"));
    auto* pLayout = new QVBoxLayout(this);
    pLayout->setContentsMargins(0, 0, 0, 0);
    pLayout->setSpacing(0);
    pLayout->addWidget(buildStepBar());
    auto* pBody = new QHBoxLayout();
    pBody->setContentsMargins(0, 0, 0, 0);
    pBody->setSpacing(0);
    pBody->addWidget(buildLeft());
    pBody->addWidget(buildCenter(), 1);
    pBody->addWidget(buildRight());
    pLayout->addLayout(pBody, 1);
}

QWidget* SetupView::buildStepBar() {
    m_pStepBar = new QWidget(this);
    m_pStepBar->setObjectName(QStringLiteral("stepBar"));
    auto* pLayout = new QHBoxLayout(m_pStepBar);
    pLayout->setContentsMargins(8, 4, 8, 4);
    for (const auto& [strStep, strName] : s_listStepNames) {
        auto* pButton = named(new QPushButton(strStep, m_pStepBar), strName,
                              QStringLiteral("「%1」这一步：绿色做完，红色有问题；点它跳到对应的工具").arg(strStep));
        pButton->setFlat(true);
        connect(pButton, &QPushButton::clicked, this, [this, strStep = strStep] { m_ctrl.gotoStep(strStep); });
        pLayout->addWidget(pButton);
        m_listStepButtons << pButton;
        if (strStep != QStringLiteral("运行")) {
            pLayout->addWidget(new QLabel(QStringLiteral("›"), m_pStepBar));
        }
    }
    m_pStepHint = named(new QLabel(m_pStepBar), QStringLiteral("stepHint"), QStringLiteral("下一步该做什么"));
    pLayout->addWidget(m_pStepHint, 1);
    m_pFrameVerdict =
        named(new QLabel(m_pStepBar), QStringLiteral("frameVerdict"), QStringLiteral("钉住的这一帧的判定结果"));
    pLayout->addWidget(m_pFrameVerdict);
    return m_pStepBar;
}

QWidget* SetupView::buildLeft() {
    auto* pPanel = new QWidget(this);
    pPanel->setObjectName(QStringLiteral("leftPanel"));
    pPanel->setFixedWidth(250);
    auto* pLayout = new QVBoxLayout(pPanel);
    pLayout->setContentsMargins(6, 6, 6, 6);
    pLayout->addWidget(new QLabel(QStringLiteral("工位与拍照位"), pPanel));
    m_pShotTree = named(new QTreeWidget(pPanel), QStringLiteral("shotTree"), QStringLiteral("点拍照位名字看它的设置"));
    m_pShotTree->setHeaderHidden(true);
    m_pShotTree->setMaximumHeight(130);
    connect(m_pShotTree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* pItem) {
        const int nShotId = pItem->data(0, Qt::UserRole).toInt();
        if (nShotId > 0 && !m_bRefreshing) {
            m_ctrl.selectShot(nShotId);
        }
    });
    pLayout->addWidget(m_pShotTree);
    auto* pPlc = named(new QPushButton(QStringLiteral("PLC 指令清单"), pPanel), QStringLiteral("btnPlcList"),
                       QStringLiteral("看寄存器对照表，测试 PLC 连通"));
    connect(pPlc, &QPushButton::clicked, this, [this] { m_ctrl.setView(AppController::View::PlcList); });
    pLayout->addWidget(pPlc);
    auto* pHost = named(new QPushButton(QStringLiteral("上位机接口"), pPanel), QStringLiteral("btnHostApi"),
                        QStringLiteral("上位机接口库能做什么（首版 P6 交付）"));
    connect(pHost, &QPushButton::clicked, this, [this] { m_ctrl.setView(AppController::View::HostApi); });
    pLayout->addWidget(pHost);
    pLayout->addWidget(new QLabel(QStringLiteral("工具列表"), pPanel));
    m_pToolList = named(new QListWidget(pPanel), QStringLiteral("toolList"),
                        QStringLiteral("按顺序执行的工具；点一行在右边调它"));
    connect(m_pToolList, &QListWidget::itemClicked, this, [this](QListWidgetItem* pItem) {
        if (!m_bRefreshing) {
            m_ctrl.selectTool(pItem->data(Qt::UserRole).toInt());
        }
    });
    pLayout->addWidget(m_pToolList, 1);
    pLayout->addWidget(new QLabel(QStringLiteral("工具库（点一下插到选中工具后面）"), pPanel));
    auto* pLibrary = new QWidget(pPanel);
    m_pLibraryGrid = new QGridLayout(pLibrary);
    m_pLibraryGrid->setContentsMargins(0, 0, 0, 0);
    int nIndex = 0;
    for (const ToolTypeInfo& info : m_ctrl.registry().all()) {
        if (!info.bInLibrary) {
            continue;
        }
        auto* pButton =
            named(new QPushButton(info.strName, pLibrary), QStringLiteral("lib_%1").arg(info.strType), info.strTip);
        pButton->setEnabled(info.bAvailable);  // 20261119 ZJH 本期没做的工具标灰不可点
        connect(pButton, &QPushButton::clicked, this, [this, strType = info.strType] {
            QString strErr;
            if (!m_ctrl.addTool(strType, strErr)) {
                showError(strErr);
            }
        });
        m_pLibraryGrid->addWidget(pButton, nIndex / 2, nIndex % 2);
        ++nIndex;
    }
    pLayout->addWidget(pLibrary);
    return pPanel;
}

QWidget* SetupView::buildCenter() {
    m_pCenterStack = new QStackedWidget(this);
    m_pCenterStack->setObjectName(QStringLiteral("centerStack"));
    // 20261119 ZJH 第 0 页：钉图条 + 图 + 读数条
    auto* pImagePage = new QWidget(m_pCenterStack);
    auto* pLayout = new QVBoxLayout(pImagePage);
    pLayout->setContentsMargins(4, 4, 4, 4);
    auto* pPinBar = new QHBoxLayout();
    pPinBar->addWidget(new QLabel(QStringLiteral("件号 1"), pImagePage));
    m_pBtnGrab = named(new QPushButton(QStringLiteral("抓一帧"), pImagePage), QStringLiteral("btnGrab"),
                       QStringLiteral("从相机取一张新图，钉住在它上面调"));
    connect(m_pBtnGrab, &QPushButton::clicked, this, [this] {
        QString strErr;
        if (!m_ctrl.grab(strErr)) {
            showError(strErr);
        }
    });
    m_pBtnGrabBad = named(new QPushButton(QStringLiteral("来一件不良"), pImagePage), QStringLiteral("btnGrabBad"),
                          QStringLiteral("模拟相机出一件不良件，看判定会不会报 NG"));
    connect(m_pBtnGrabBad, &QPushButton::clicked, this, [this] {
        QString strErr;
        if (!m_ctrl.grabBad(strErr)) {
            showError(strErr);
        }
    });
    pPinBar->addWidget(m_pBtnGrab);
    pPinBar->addWidget(m_pBtnGrabBad);
    pPinBar->addStretch(1);
    pLayout->addLayout(pPinBar);
    m_pCanvas = new ImageCanvas(pImagePage);
    m_pCanvas->setObjectName(QStringLiteral("canvas"));
    m_pCanvas->setPlaceholder(QStringLiteral("还没有图：选「图像源」点「抓一帧」"));
    connect(m_pCanvas, &ImageCanvas::shapeDragged, this, &SetupView::onShapeDragged);
    connect(m_pCanvas, &ImageCanvas::shapeDropped, this, [this] { ++m_nDragSerial; });
    pLayout->addWidget(m_pCanvas, 1);
    m_pReadout = named(new QLabel(pImagePage), QStringLiteral("readout"), QStringLiteral("当前工具的状态和数值"));
    m_pReadout->setWordWrap(true);
    pLayout->addWidget(m_pReadout);
    m_pProfile = new ProfileWidget(pImagePage);
    pLayout->addWidget(m_pProfile);
    m_pCenterStack->addWidget(pImagePage);
    m_pPlcPage = buildPlcPage();
    m_pCenterStack->addWidget(m_pPlcPage);
    m_pHostPage = buildHostApiPage();
    m_pCenterStack->addWidget(m_pHostPage);
    return m_pCenterStack;
}

QWidget* SetupView::buildPlcPage() {
    auto* pPage = new QWidget(this);
    auto* pLayout = new QVBoxLayout(pPage);
    pLayout->addWidget(new QLabel(QStringLiteral("PLC 指令清单（本版本接进程内的假 PLC，真协议是 P2）"), pPage));
    m_pPlcTable = named(new QTableWidget(0, 3, pPage), QStringLiteral("plcTable"),
                        QStringLiteral("寄存器对照表：地址、含义、当前值"));
    m_pPlcTable->setHorizontalHeaderLabels({QStringLiteral("地址"), QStringLiteral("含义"), QStringLiteral("当前值")});
    m_pPlcTable->horizontalHeader()->setStretchLastSection(true);
    m_pPlcTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    pLayout->addWidget(m_pPlcTable, 1);
    auto* pTest = named(new QPushButton(QStringLiteral("测试连通"), pPage), QStringLiteral("btnPlcTest"),
                        QStringLiteral("试着连一下 PLC（本版本是假 PLC）"));
    connect(pTest, &QPushButton::clicked, this, [this] {
        const Shot* pShot = m_ctrl.currentShot();
        for (const ToolEntry& tool : pShot ? pShot->listTools : QList<ToolEntry>()) {
            if (tool.strType == QStringLiteral("send")) {
                QString strErr;
                if (!m_ctrl.runAction(tool.nId, QStringLiteral("testplc"), strErr)) {
                    showError(strErr);
                } else {
                    Q_EMIT m_ctrl.toast(QStringLiteral("PLC 连通（本版本是进程内的假 PLC）"));
                }
                return;
            }
        }
        showError(QStringLiteral("这个拍照位还没有「发送结果」"));
    });
    pLayout->addWidget(pTest);
    return pPage;
}

QWidget* SetupView::buildHostApiPage() {
    auto* pPage = new QWidget(this);
    auto* pLayout = new QVBoxLayout(pPage);
    auto* pText =
        named(new QLabel(pPage), QStringLiteral("hostApiText"), QStringLiteral("上位机接口库的动作（P6 交付）"));
    pText->setWordWrap(true);
    pText->setText(QStringLiteral(
        "上位机接口：动态库，纯 C 接口，附 C# 封装和示例（首版 P6 交付）。\n\n"
        "能做的事：创建和销毁；打开方案、换品种、列工位和拍照位；启动、停止、触发某个拍照位；"
        "取结果和每件的检查项；取图（原图、带结果图形的显示图）；读写参数；取整片晶粒表。\n\n"
        "约定：图像一律拷贝给上位机；结果由上位机来取，不用回调；参数值用字符串；结果队列定长，满了丢最旧。"
        "接口库和图形界面是两个独立实例，不能同时用同一台相机。"));
    pLayout->addWidget(pText);
    pLayout->addStretch(1);
    return pPage;
}

QWidget* SetupView::buildRight() {
    m_pRightScroll = new QScrollArea(this);
    m_pRightScroll->setObjectName(QStringLiteral("rightPanel"));
    m_pRightScroll->setFixedWidth(310);
    m_pRightScroll->setWidgetResizable(true);
    m_pRightScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);  // 20261119 ZJH 不出横向滚动，长文字折行
    m_pRightContent = new QWidget(m_pRightScroll);
    m_pRightLayout = new QVBoxLayout(m_pRightContent);
    m_pRightLayout->setContentsMargins(8, 8, 8, 8);
    m_pRightScroll->setWidget(m_pRightContent);
    return m_pRightScroll;
}

// ================================================================ 刷新

void SetupView::refresh() {
    m_bRefreshing = true;
    refreshSteps();
    refreshLeft();
    refreshCenter();
    refreshRight();
    m_bRefreshing = false;
}

void SetupView::showError(const QString& strErr) {
    Q_EMIT m_ctrl.toast(strErr);
}

void SetupView::refreshSteps() {
    const QList<AppController::Step> listSteps = m_ctrl.steps();
    QString strHint;  // 20261119 ZJH 第一个没做完的步骤的提示
    for (int i = 0; i < m_listStepButtons.size() && i < listSteps.size(); ++i) {
        const AppController::Step& step = listSteps[i];
        QPushButton* pButton = m_listStepButtons[i];
        pButton->setProperty("state", step.bDone ? "done" : (step.bBad ? "bad" : "todo"));
        pButton->setText(step.bDone ? QStringLiteral("✓ %1").arg(step.strName) : step.strName);
        pButton->style()->unpolish(pButton);
        pButton->style()->polish(pButton);
        if (strHint.isEmpty() && !step.bDone && !step.strHint.isEmpty()) {
            strHint = QStringLiteral("%1：%2").arg(step.strName, step.strHint);
        }
    }
    m_pStepHint->setText(strHint);
    const ShotResult* pResult = m_ctrl.result();
    m_pFrameVerdict->setText(
        QStringLiteral("这一帧：%1")
            .arg(pResult && m_ctrl.pinned() ? verdictText(pResult->eVerdict) : QStringLiteral("—")));
}

void SetupView::refreshLeft() {
    // 20261119 ZJH 工位与拍照位
    m_pShotTree->clear();
    if (const Document* pDoc = m_ctrl.doc()) {
        for (const Station& station : pDoc->project.listStations) {
            auto* pStation = new QTreeWidgetItem(
                m_pShotTree, {QStringLiteral("%1（基址 %2）").arg(station.strName).arg(station.nPlcBase)});
            pStation->setData(0, Qt::UserRole, 0);
            for (const Shot& shot : station.listShots) {
                auto* pShot =
                    new QTreeWidgetItem(pStation, {QStringLiteral("%1（拍照号 %2）").arg(shot.strName).arg(shot.nNo)});
                pShot->setData(0, Qt::UserRole, shot.nId);
                if (shot.nId == m_ctrl.currentShotId()) {
                    m_pShotTree->setCurrentItem(pShot);
                }
            }
        }
        m_pShotTree->expandAll();
    }
    // 20261119 ZJH 工具列表：序号、名字、状态
    m_pToolList->clear();
    const Shot* pShot = m_ctrl.currentShot();
    int nIndex = 0;
    for (const ToolEntry& tool : pShot ? pShot->listTools : QList<ToolEntry>()) {
        ++nIndex;
        QString strStatus;
        QColor color(200, 210, 220);
        if (const ToolRun* pRun = m_ctrl.toolRun(tool.nId)) {
            if (!pRun->result.ok()) {
                strStatus =
                    pRun->result.strReason.isEmpty() ? toolStatusText(pRun->result.nStatus) : pRun->result.strReason;
                color = QColor(255, 92, 92);
            } else if (!pRun->result.listItems.isEmpty()) {
                const ItemValue& item = pRun->result.listItems.first();
                strStatus = QStringLiteral("%1 %2").arg(item.strLabel, num(item.dValue));
            } else {
                strStatus = QStringLiteral("OK");
            }
        }
        auto* pItem =
            new QListWidgetItem(QStringLiteral("%1  %2  %3").arg(nIndex).arg(tool.strName, strStatus), m_pToolList);
        pItem->setData(Qt::UserRole, tool.nId);
        pItem->setForeground(color);
        pItem->setToolTip(strStatus);
        if (tool.nId == m_ctrl.currentToolId()) {
            m_pToolList->setCurrentItem(pItem);
        }
    }
}

// 20261119 ZJH 当前工具的框：参数 -> 图像坐标
static EditShape shapeOfTool(AppController& ctrl, const ToolEntry& tool) {
    EditShape shape;
    ParamSet params = ctrl.paramsOf(tool);
    const FrameRef frame = FrameRef::fromParam(params.text(QStringLiteral("frame")));
    std::optional<Pose2D> pose;
    if (frame.nLocatorId) {
        const ToolRun* pLoc = ctrl.toolRun(frame.nLocatorId);
        if (!pLoc || !pLoc->result.ok() || !pLoc->result.pose) {
            return shape;  // 20261119 ZJH 定位没找到：框没法放，不画
        }
        pose = pLoc->result.pose;
    }
    if (tool.strType == QStringLiteral("shape")) {
        const JsonNode* pBox = params.value(QStringLiteral("box"));
        shape.eKind = EditShape::Kind::Rect;
        shape.ptCenter = QPointF(numOf(pBox, "x"), numOf(pBox, "y"));
        shape.dW = numOf(pBox, "w");
        shape.dH = numOf(pBox, "h");
        const JsonNode* pOrigin = params.value(QStringLiteral("origin"));
        shape.optOrigin = pOrigin ? QPointF(numOf(pOrigin, "x"), numOf(pOrigin, "y")) : shape.ptCenter;
    } else if (tool.strType == QStringLiteral("caliper") || tool.strType == QStringLiteral("line")) {
        const PlacedPoint pt = toImage(pose, params.number("x"), params.number("y"), params.number("angle"));
        shape.eKind = EditShape::Kind::RotRect;
        shape.ptCenter = QPointF(pt.dX, pt.dY);
        shape.dAngleDeg = pt.dAngleDeg;
        shape.dHalfLen = params.number("halfLen", 30);
        shape.dHalfWidth =
            tool.strType == QStringLiteral("line") ? params.number("length", 160) / 2 : params.number("width", 10) / 2;
    } else if (tool.strType == QStringLiteral("circle")) {
        const PlacedPoint pt = toImage(pose, params.number("cx"), params.number("cy"));
        shape.eKind = EditShape::Kind::Annulus;
        shape.ptCenter = QPointF(pt.dX, pt.dY);
        shape.dRIn = params.number("rIn", 30);
        shape.dROut = params.number("rOut", 50);
    }
    return shape;
}

void SetupView::refreshCenter() {
    const AppController::View eView = m_ctrl.view();
    m_pCenterStack->setCurrentIndex(
        eView == AppController::View::PlcList ? 1 : (eView == AppController::View::HostApi ? 2 : 0));
    const ShotImages* pImages = m_ctrl.pinned();
    m_pCanvas->setImage(pImages && !pImages->isEmpty() ? pImages->first().image : Image());
    // 20261119 ZJH 结果图形：每个工具找到的东西，按该工具成败上色
    QList<Graphic> listGraphics;
    if (const ShotResult* pResult = m_ctrl.result(); pResult && !pResult->listPieces.isEmpty() && pImages) {
        for (const ToolRun& run : pResult->listPieces[0].listTools) {
            for (Graphic graphic : run.result.listGraphics) {
                graphic.bOk = run.result.ok();
                listGraphics << graphic;
            }
        }
    }
    m_pCanvas->setGraphics(listGraphics);
    const ToolEntry* pTool = m_ctrl.currentTool();
    m_pCanvas->setEditShape(pTool && pImages && eView == AppController::View::Tool ? shapeOfTool(m_ctrl, *pTool)
                                                                                   : EditShape{});
    m_pBtnGrabBad->setVisible(m_ctrl.canGrabBad());
    // 20261119 ZJH 读数条
    QString strReadout;
    QList<double> listProfile, listCand, listChosen;
    if (pTool) {
        if (const ToolRun* pRun = m_ctrl.toolRun(pTool->nId)) {
            strReadout = QStringLiteral("%1：%2").arg(
                pTool->strName, pRun->result.ok() ? QStringLiteral("OK") : pRun->result.strReason);
            for (const ItemValue& item : pRun->result.listItems) {
                strReadout +=
                    QStringLiteral("　%1 %2").arg(item.strLabel, item.bValid ? num(item.dValue) : QStringLiteral("—"));
            }
            strReadout += QStringLiteral("　（%1 ms）").arg(num(pRun->result.dMs, 0));
            listProfile = pRun->result.listProfile;
            listCand = pRun->result.listEdgeCandidates;
            listChosen = pRun->result.listEdgeChosen;
        }
    }
    m_pReadout->setText(strReadout);
    m_pProfile->setData(listProfile, listCand, listChosen);
    m_pProfile->setVisible(!listProfile.isEmpty());
    // 20261119 ZJH PLC 页：寄存器对照表
    if (eView == AppController::View::PlcList) {
        const QMap<int, qint32> mapRegs = FakePlc::instance().snapshot();
        const Station* pStation = m_ctrl.currentStation();
        const int nBase = pStation ? pStation->nPlcBase : 0;
        QList<std::pair<int, QString>> listRows{{nBase, QStringLiteral("拍照号")},
                                                {nBase + 1, QStringLiteral("结果码（1 OK、2 NG、0 没有判定）")}};
        int nItem = 0;
        if (const Shot* pShot = m_ctrl.currentShot()) {
            for (const ToolEntry& tool : pShot->listTools) {
                if (tool.strType == QStringLiteral("judge")) {
                    if (const ToolRun* pRun = m_ctrl.toolRun(tool.nId)) {
                        for (const JudgedItem& item : pRun->result.listJudged) {
                            listRows.append({nBase + 2 + nItem++, QStringLiteral("%1 ×1000").arg(item.strLabel)});
                        }
                    }
                }
            }
        }
        m_pPlcTable->setRowCount(listRows.size());
        for (int i = 0; i < listRows.size(); ++i) {
            m_pPlcTable->setItem(i, 0, new QTableWidgetItem(QString::number(listRows[i].first)));
            m_pPlcTable->setItem(i, 1, new QTableWidgetItem(listRows[i].second));
            m_pPlcTable->setItem(i, 2, new QTableWidgetItem(QString::number(mapRegs.value(listRows[i].first))));
        }
    }
}

void SetupView::refreshRight() {
    const int nRecipe = m_ctrl.currentRecipeNo();
    if (m_ctrl.view() == AppController::View::Shot) {
        if (m_nPanelToolId != 0 || m_nPanelRecipe != nRecipe) {
            buildShotPanel();
        }
        return;
    }
    const ToolEntry* pTool = m_ctrl.currentTool();
    const int nToolId = pTool ? pTool->nId : -2;
    if (nToolId != m_nPanelToolId || nRecipe != m_nPanelRecipe) {
        buildToolPanel();
    } else {
        updateToolPanelValues();
    }
}

// ================================================================ 右栏

void SetupView::buildShotPanel() {
    clearLayout(m_pRightLayout);
    m_nPanelToolId = 0;
    m_nPanelRecipe = m_ctrl.currentRecipeNo();
    const Shot* pShot = m_ctrl.currentShot();
    if (!pShot) {
        return;
    }
    m_pRightLayout->addWidget(new QLabel(QStringLiteral("拍照位设置"), m_pRightContent));
    auto* pName = named(new QLineEdit(pShot->strName, m_pRightContent), QStringLiteral("shotName"),
                        QStringLiteral("拍照位的名字"));
    connect(pName, &QLineEdit::editingFinished, this, [this, pName] {
        QString strErr;
        if (pName->text() != m_ctrl.currentShot()->strName && !m_ctrl.renameShot(pName->text(), strErr)) {
            showError(strErr);
        }
    });
    m_pRightLayout->addWidget(pName);
    auto* pNo = named(new QSpinBox(m_pRightContent), QStringLiteral("shotNo"),
                      QStringLiteral("PLC 用拍照号触发这个拍照位；工位内唯一，从 1 起"));
    pNo->setRange(1, 999);
    pNo->setValue(pShot->nNo);
    pNo->setPrefix(QStringLiteral("拍照号 "));
    connect(pNo, &QSpinBox::editingFinished, this, [this, pNo] {
        QString strErr;
        if (pNo->value() != m_ctrl.currentShot()->nNo && !m_ctrl.setShotNo(pNo->value(), strErr)) {
            showError(strErr);
        }
    });
    m_pRightLayout->addWidget(pNo);
    auto* pAcquire = named(new QComboBox(m_pRightContent), QStringLiteral("shotAcquire"),
                           QStringLiteral("① 图怎么来：本版本只有单拍；连拍、线扫后面的版本做"));
    pAcquire->addItems(
        {QStringLiteral("单拍"), QStringLiteral("连拍（本版本不支持）"), QStringLiteral("线扫（本版本不支持）")});
    pAcquire->setEnabled(false);
    m_pRightLayout->addWidget(pAcquire);
    auto* pPieces = named(new QLabel(QStringLiteral("② 一张图几件：单件（料盘、散布后面的版本做）"), m_pRightContent),
                          QStringLiteral("shotPieces"), QStringLiteral("一张图里有几件"));
    m_pRightLayout->addWidget(pPieces);
    auto* pTools =
        named(new QLabel(QStringLiteral("③ 每件怎么检：左边的工具列表，共 %1 个工具").arg(pShot->listTools.size()),
                         m_pRightContent),
              QStringLiteral("shotTools"), QStringLiteral("每件按工具列表顺序检"));
    pTools->setWordWrap(true);
    m_pRightLayout->addWidget(pTools);
    m_pRightLayout->addStretch(1);
}

void SetupView::buildToolPanel() {
    clearLayout(m_pRightLayout);
    m_nPanelRecipe = m_ctrl.currentRecipeNo();
    const ToolEntry* pTool = m_ctrl.currentTool();
    m_nPanelToolId = pTool ? pTool->nId : -2;
    if (!pTool) {
        auto* pHint = named(new QLabel(QStringLiteral("在左边工具列表点一个工具，或从工具库加一个"), m_pRightContent),
                            QStringLiteral("rightHint"), QStringLiteral("右栏显示选中工具的参数"));
        pHint->setWordWrap(true);
        m_pRightLayout->addWidget(pHint);
        m_pRightLayout->addStretch(1);
        return;
    }
    const int nToolId = pTool->nId;
    ITool* pImpl = m_ctrl.toolImpl(*pTool);
    // 20261119 ZJH 标题：名字 + 上移、下移、删除
    auto* pHeader = new QHBoxLayout();
    auto* pName = named(new QLineEdit(pTool->strName, m_pRightContent), QStringLiteral("toolName"),
                        QStringLiteral("工具的名字，可以改"));
    connect(pName, &QLineEdit::editingFinished, this, [this, pName] {
        QString strErr;
        if (m_ctrl.currentTool() && pName->text() != m_ctrl.currentTool()->strName &&
            !m_ctrl.renameTool(pName->text(), strErr)) {
            showError(strErr);
        }
    });
    pHeader->addWidget(pName, 1);
    for (const auto& [strText, strObj, strTip, nDelta] :
         {std::tuple{QStringLiteral("↑"), QStringLiteral("btnUp"), QStringLiteral("上移"), -1},
          std::tuple{QStringLiteral("↓"), QStringLiteral("btnDown"), QStringLiteral("下移"), 1}}) {
        auto* pButton = named(new QPushButton(strText, m_pRightContent), strObj, strTip);
        connect(pButton, &QPushButton::clicked, this, [this, nDelta = nDelta] {
            QString strErr;
            if (!m_ctrl.moveTool(nDelta, strErr)) {
                showError(strErr);
            }
        });
        pHeader->addWidget(pButton);
    }
    auto* pDelete = named(new QPushButton(QStringLiteral("删除"), m_pRightContent), QStringLiteral("btnDelete"),
                          QStringLiteral("删掉这个工具（可撤销）"));
    connect(pDelete, &QPushButton::clicked, this, [this] {
        QString strErr;
        if (!m_ctrl.removeTool(strErr)) {
            showError(strErr);
        }
    });
    pHeader->addWidget(pDelete);
    m_pRightLayout->addLayout(pHeader);
    auto* pStatus =
        named(new QLabel(m_pRightContent), QStringLiteral("toolStatus"), QStringLiteral("这个工具在钉图上的结果"));
    pStatus->setWordWrap(true);
    m_pRightLayout->addWidget(pStatus);
    auto* pFollow = named(new QLabel(m_pRightContent), QStringLiteral("followLabel"),
                          QStringLiteral("框跟着哪个定位工具走（自动定）"));
    m_pRightLayout->addWidget(pFollow);
    if (!pImpl) {
        m_pRightLayout->addStretch(1);
        updateToolPanelValues();
        return;
    }
    // 20261119 ZJH 图像源：模拟相机的来源（合成图预设）
    if (pTool->strType == QStringLiteral("source") && m_ctrl.currentShot() &&
        !m_ctrl.currentShot()->acquire.listCameraIds.isEmpty()) {
        const int nCameraId = m_ctrl.currentShot()->acquire.listCameraIds.first();
        auto* pSource = named(new QComboBox(m_pRightContent), QStringLiteral("cameraSource"),
                              QStringLiteral("模拟相机出什么图（真相机 P2 接）"));
        for (const QString& strPreset : synthPresetNames()) {
            pSource->addItem(QStringLiteral("合成图：%1").arg(strPreset), QStringLiteral("synth:%1").arg(strPreset));
        }
        connect(pSource, &QComboBox::activated, this, [this, pSource, nCameraId](int nIndex) {
            QString strErr;
            if (!m_ctrl.setCameraSource(nCameraId, pSource->itemData(nIndex).toString(), strErr)) {
                showError(strErr);
            }
        });
        m_pRightLayout->addWidget(pSource);
    }
    // 20261119 ZJH 自动生成的参数控件（图上的框靠拖，不生成）
    for (const ParamDecl& decl : pImpl->params()) {
        if (decl.eKind == ParamKind::Geometry || decl.strKey == QStringLiteral("trained") ||
            decl.strKey == QStringLiteral("tested")) {
            continue;
        }
        const QString strObj = QStringLiteral("param_%1").arg(decl.strKey);
        auto* pRow = new QHBoxLayout();
        auto* pLabel = new QLabel(
            decl.strLabel + (decl.strUnit.isEmpty() ? QString() : QStringLiteral("（%1）").arg(decl.strUnit)),
            m_pRightContent);
        pLabel->setToolTip(decl.strTip);
        pRow->addWidget(pLabel);
        const QString strKey = decl.strKey;
        if (decl.eKind == ParamKind::Number || decl.eKind == ParamKind::Integer) {
            auto* pSpin = named(new QDoubleSpinBox(m_pRightContent), strObj, decl.strTip);
            pSpin->setDecimals(decl.eKind == ParamKind::Integer ? 0 : 3);
            pSpin->setRange(decl.dMax > decl.dMin ? decl.dMin : -1e9, decl.dMax > decl.dMin ? decl.dMax : 1e9);
            pSpin->setKeyboardTracking(false);
            connect(pSpin, &QDoubleSpinBox::valueChanged, this, [this, nToolId, strKey](double dValue) {
                if (m_bRefreshing) {
                    return;
                }
                QString strErr;
                if (!m_ctrl.setParam(nToolId, strKey, JsonNode::number(dValue), strErr)) {
                    showError(strErr);
                }
            });
            pRow->addWidget(pSpin);
        } else if (decl.eKind == ParamKind::Bool) {
            auto* pCheck = named(new QCheckBox(m_pRightContent), strObj, decl.strTip);
            connect(pCheck, &QCheckBox::toggled, this, [this, nToolId, strKey](bool bOn) {
                if (m_bRefreshing) {
                    return;
                }
                QString strErr;
                if (!m_ctrl.setParam(nToolId, strKey, JsonNode::boolean(bOn), strErr)) {
                    showError(strErr);
                }
            });
            pRow->addWidget(pCheck);
        } else if (decl.eKind == ParamKind::Choice) {
            auto* pCombo = named(new QComboBox(m_pRightContent), strObj, decl.strTip);
            pCombo->addItems(decl.listOptions);
            connect(pCombo, &QComboBox::textActivated, this, [this, nToolId, strKey](const QString& strValue) {
                QString strErr;
                if (!m_ctrl.setParam(nToolId, strKey, JsonNode::string(strValue), strErr)) {
                    showError(strErr);
                }
            });
            pRow->addWidget(pCombo);
        } else {
            auto* pEdit = named(new QLineEdit(m_pRightContent), strObj, decl.strTip);
            connect(pEdit, &QLineEdit::editingFinished, this, [this, nToolId, strKey, pEdit] {
                QString strErr;
                if (!m_ctrl.setParam(nToolId, strKey, JsonNode::string(pEdit->text()), strErr)) {
                    showError(strErr);
                }
            });
            pRow->addWidget(pEdit);
        }
        m_pRightLayout->addLayout(pRow);
    }
    // 20261119 ZJH 工具上的按钮
    for (const ToolAction& action : pImpl->actions()) {
        auto* pButton = named(new QPushButton(action.strLabel, m_pRightContent),
                              QStringLiteral("act_%1").arg(action.strKey), action.strTip);
        connect(pButton, &QPushButton::clicked, this, [this, nToolId, strKey = action.strKey] {
            QString strErr, strNote;
            if (!m_ctrl.runAction(nToolId, strKey, strErr, &strNote)) {
                showError(strErr);
            } else if (!strNote.isEmpty()) {
                Q_EMIT m_ctrl.toast(strNote);
            }
        });
        m_pRightLayout->addWidget(pButton);
    }
    // 20261119 ZJH 模板匹配：模板缩略图
    if (pTool->strType == QStringLiteral("shape")) {
        auto* pThumb = named(new QLabel(m_pRightContent), QStringLiteral("modelThumb"),
                             QStringLiteral("训练用的模板（训练后显示）"));
        pThumb->setFixedHeight(120);
        pThumb->setAlignment(Qt::AlignCenter);
        m_pRightLayout->addWidget(pThumb);
    }
    // 20261119 ZJH 判定：逐项表格，可改启用、上下限
    if (pTool->strType == QStringLiteral("judge")) {
        auto* pTable = named(new QTableWidget(0, 5, m_pRightContent), QStringLiteral("judgeTable"),
                             QStringLiteral("每一项：启用、当前值、下限、上限；改了就生效"));
        pTable->setHorizontalHeaderLabels({QStringLiteral("项"), QStringLiteral("值"), QStringLiteral("下限"),
                                           QStringLiteral("上限"), QStringLiteral("启用")});
        pTable->horizontalHeader()->setStretchLastSection(true);
        pTable->setMinimumHeight(180);
        connect(pTable, &QTableWidget::cellChanged, this, [this, pTable, nToolId](int nRow, int nCol) {
            if (m_bRefreshing || nCol < 2) {
                return;
            }
            const QString strKey = pTable->item(nRow, 0)->data(Qt::UserRole).toString();
            JsonNode limits = m_ctrl.paramsOf(*m_ctrl.currentTool()).value(QStringLiteral("limits"))
                                  ? *m_ctrl.paramsOf(*m_ctrl.currentTool()).value(QStringLiteral("limits"))
                                  : JsonNode::object();
            JsonNode entry =
                limits.find(strKey) && limits.find(strKey)->isObject() ? *limits.find(strKey) : JsonNode::object();
            if (nCol == 4) {
                entry.set(QStringLiteral("on"), JsonNode::boolean(pTable->item(nRow, 4)->checkState() == Qt::Checked));
            } else {
                bool bOk = false;
                const double dValue = pTable->item(nRow, nCol)->text().toDouble(&bOk);
                if (!bOk) {
                    showError(QStringLiteral("上下限要填数字"));
                    return;
                }
                entry.set(nCol == 2 ? QStringLiteral("lo") : QStringLiteral("hi"), JsonNode::number(dValue));
            }
            limits.set(strKey, entry);
            QString strErr;
            if (!m_ctrl.setParam(nToolId, QStringLiteral("limits"), limits, strErr)) {
                showError(strErr);
            }
        });
        m_pRightLayout->addWidget(pTable);
        auto* pWarn = named(new QLabel(m_pRightContent), QStringLiteral("judgeWarn"), QStringLiteral("上下限的提醒"));
        pWarn->setWordWrap(true);
        m_pRightLayout->addWidget(pWarn);
    }
    // 20261119 ZJH 发送结果：会写哪些寄存器
    if (pTool->strType == QStringLiteral("send")) {
        auto* pRegs = named(new QLabel(m_pRightContent), QStringLiteral("sendRegs"),
                            QStringLiteral("这个工具会写哪些 PLC 寄存器"));
        pRegs->setWordWrap(true);
        m_pRightLayout->addWidget(pRegs);
    }
    m_pRightLayout->addStretch(1);
    updateToolPanelValues();
}

void SetupView::updateToolPanelValues() {
    const ToolEntry* pTool = m_ctrl.currentTool();
    if (!pTool) {
        return;
    }
    ITool* pImpl = m_ctrl.toolImpl(*pTool);
    const ParamSet params = m_ctrl.paramsOf(*pTool);
    const bool bWas = m_bRefreshing;
    m_bRefreshing = true;
    // 20261119 ZJH 状态
    if (auto* pStatus = m_pRightContent->findChild<QLabel*>(QStringLiteral("toolStatus"))) {
        const ToolRun* pRun = m_ctrl.toolRun(pTool->nId);
        pStatus->setText(!pRun ? QString()
                               : (pRun->result.ok() ? QStringLiteral("状态：OK")
                                                    : QStringLiteral("状态：%1").arg(pRun->result.strReason)));
    }
    if (auto* pFollow = m_pRightContent->findChild<QLabel*>(QStringLiteral("followLabel"))) {
        const FrameRef frame = FrameRef::fromParam(params.text(QStringLiteral("frame")));
        const ToolEntry* pLoc =
            frame.nLocatorId && m_ctrl.doc() ? findTool(m_ctrl.doc()->project, frame.nLocatorId) : nullptr;
        pFollow->setText(pLoc ? QStringLiteral("跟随：%1").arg(pLoc->strName) : QString());
        pFollow->setVisible(pLoc != nullptr);
    }
    if (auto* pSource = m_pRightContent->findChild<QComboBox*>(QStringLiteral("cameraSource"))) {
        const Shot* pShot = m_ctrl.currentShot();
        for (const Camera& camera : m_ctrl.doc()->project.listCameras) {
            if (pShot && !pShot->acquire.listCameraIds.isEmpty() &&
                camera.nId == pShot->acquire.listCameraIds.first()) {
                const int nIndex = pSource->findData(camera.strSource);
                if (nIndex >= 0) {
                    pSource->setCurrentIndex(nIndex);
                }
            }
        }
    }
    // 20261119 ZJH 参数值
    if (pImpl) {
        for (const ParamDecl& decl : pImpl->params()) {
            QWidget* pWidget = m_pRightContent->findChild<QWidget*>(QStringLiteral("param_%1").arg(decl.strKey));
            if (!pWidget) {
                continue;
            }
            if (auto* pSpin = qobject_cast<QDoubleSpinBox*>(pWidget)) {
                pSpin->setValue(params.number(decl.strKey));
            } else if (auto* pCheck = qobject_cast<QCheckBox*>(pWidget)) {
                pCheck->setChecked(params.boolean(decl.strKey));
            } else if (auto* pCombo = qobject_cast<QComboBox*>(pWidget)) {
                pCombo->setCurrentText(params.text(decl.strKey));
            } else if (auto* pEdit = qobject_cast<QLineEdit*>(pWidget)) {
                pEdit->setText(params.text(decl.strKey));
            }
        }
    }
    // 20261119 ZJH 模板缩略图：训练过时截钉图上的训练框
    if (auto* pThumb = m_pRightContent->findChild<QLabel*>(QStringLiteral("modelThumb"))) {
        const ShotImages* pImages = m_ctrl.pinned();
        const JsonNode* pBox = params.value(QStringLiteral("box"));
        if (params.boolean(QStringLiteral("trained")) && pImages && !pImages->isEmpty() &&
            pImages->first().image.format() == PixelFormat::Mono8) {
            const Image& img = pImages->first().image;
            const QImage qimg(img.constData(), img.width(), img.height(), static_cast<int>(img.stride()),
                              QImage::Format_Grayscale8);
            const QRect rc(int(numOf(pBox, "x") - numOf(pBox, "w") / 2), int(numOf(pBox, "y") - numOf(pBox, "h") / 2),
                           int(numOf(pBox, "w")), int(numOf(pBox, "h")));
            pThumb->setPixmap(
                QPixmap::fromImage(qimg.copy(rc.intersected(qimg.rect()))).scaled(280, 115, Qt::KeepAspectRatio));
        } else {
            pThumb->setText(params.boolean(QStringLiteral("trained")) ? QStringLiteral("已训练")
                                                                      : QStringLiteral("还没训练"));
        }
    }
    // 20261119 ZJH 判定表格
    if (auto* pTable = m_pRightContent->findChild<QTableWidget*>(QStringLiteral("judgeTable"))) {
        const ToolRun* pRun = m_ctrl.toolRun(pTool->nId);
        const QList<JudgedItem> listItems = pRun ? pRun->result.listJudged : QList<JudgedItem>();
        const JsonNode* pLimits = params.value(QStringLiteral("limits"));
        pTable->setRowCount(listItems.size());
        QStringList listWarn;
        for (int i = 0; i < listItems.size(); ++i) {
            const JudgedItem& item = listItems[i];
            const QString strKey = QStringLiteral("%1.%2").arg(item.nToolId).arg(item.strKey);
            const JsonNode* pEntry = pLimits ? pLimits->find(strKey) : nullptr;
            const bool bHasLo = pEntry && pEntry->find("lo"), bHasHi = pEntry && pEntry->find("hi");
            auto* pName = new QTableWidgetItem(item.strLabel);
            pName->setData(Qt::UserRole, strKey);
            pName->setFlags(pName->flags() & ~Qt::ItemIsEditable);
            pName->setToolTip(item.strReason);
            pName->setForeground(item.bPass ? QColor(64, 214, 140) : QColor(255, 92, 92));
            pTable->setItem(i, 0, pName);
            auto* pValue = new QTableWidgetItem(
                item.bValid ? QStringLiteral("%1 %2").arg(num(item.dValue, 4), item.strUnit) : QStringLiteral("—"));
            pValue->setFlags(pValue->flags() & ~Qt::ItemIsEditable);
            pTable->setItem(i, 1, pValue);
            pTable->setItem(i, 2, new QTableWidgetItem(bHasLo ? num(item.dLo, 4) : QString()));
            pTable->setItem(i, 3, new QTableWidgetItem(bHasHi ? num(item.dHi, 4) : QString()));
            auto* pOn = new QTableWidgetItem();
            pOn->setCheckState(item.bOn ? Qt::Checked : Qt::Unchecked);
            pTable->setItem(i, 4, pOn);
            // 20261119 ZJH 上下限相等、下限大于上限：当场提示
            if (bHasLo && bHasHi && item.dLo > item.dHi) {
                listWarn << QStringLiteral("%1：下限大于上限").arg(item.strLabel);
            } else if (bHasLo && bHasHi && item.dLo == item.dHi) {
                listWarn << QStringLiteral("%1：上下限相等，只有正好等于才算过").arg(item.strLabel);
            }
        }
        if (auto* pWarn = m_pRightContent->findChild<QLabel*>(QStringLiteral("judgeWarn"))) {
            pWarn->setText(listWarn.join(QLatin1Char('\n')));
        }
    }
    // 20261119 ZJH 发送结果的寄存器
    if (auto* pRegs = m_pRightContent->findChild<QLabel*>(QStringLiteral("sendRegs"))) {
        const Station* pStation = m_ctrl.currentStation();
        const int nBase = pStation ? pStation->nPlcBase : 0;
        QStringList listLines{QStringLiteral("会写这些寄存器："), QStringLiteral("D%1 拍照号").arg(nBase),
                              QStringLiteral("D%1 结果码（1 OK、2 NG、0 没有判定）").arg(nBase + 1)};
        int nItem = 0;
        for (const ToolEntry& tool : m_ctrl.currentShot()->listTools) {
            if (tool.strType == QStringLiteral("judge")) {
                if (const ToolRun* pRun = m_ctrl.toolRun(tool.nId)) {
                    for (const JudgedItem& item : pRun->result.listJudged) {
                        listLines << QStringLiteral("D%1 %2 ×1000").arg(nBase + 2 + nItem++).arg(item.strLabel);
                    }
                }
            }
        }
        listLines << (params.boolean(QStringLiteral("tested")) ? QStringLiteral("已测过连通")
                                                               : QStringLiteral("还没测连通"));
        pRegs->setText(listLines.join(QLatin1Char('\n')));
    }
    m_bRefreshing = bWas;
}

// 20261119 ZJH 图上拖框：图像坐标 -> 参数（跟随定位的换到定位工具坐标系）
void SetupView::onShapeDragged(const EditShape& shape) {
    const ToolEntry* pTool = m_ctrl.currentTool();
    if (!pTool) {
        return;
    }
    const ParamSet params = m_ctrl.paramsOf(*pTool);
    const FrameRef frame = FrameRef::fromParam(params.text(QStringLiteral("frame")));
    std::optional<Pose2D> pose;
    if (frame.nLocatorId) {
        if (const ToolRun* pLoc = m_ctrl.toolRun(frame.nLocatorId); pLoc && pLoc->result.pose) {
            pose = pLoc->result.pose;
        }
    }
    QList<JsonMember> listValues;
    if (shape.eKind == EditShape::Kind::Rect) {
        listValues.append({QStringLiteral("box"), JsonNode::object({{"x", JsonNode::number(shape.ptCenter.x())},
                                                                    {"y", JsonNode::number(shape.ptCenter.y())},
                                                                    {"w", JsonNode::number(shape.dW)},
                                                                    {"h", JsonNode::number(shape.dH)}})});
        if (shape.optOrigin) {
            listValues.append(
                {QStringLiteral("origin"), JsonNode::object({{"x", JsonNode::number(shape.optOrigin->x())},
                                                             {"y", JsonNode::number(shape.optOrigin->y())}})});
        }
    } else if (shape.eKind == EditShape::Kind::RotRect) {
        const PlacedPoint pt = fromImage(pose, shape.ptCenter.x(), shape.ptCenter.y(), shape.dAngleDeg);
        listValues = {{QStringLiteral("x"), JsonNode::number(pt.dX)},
                      {QStringLiteral("y"), JsonNode::number(pt.dY)},
                      {QStringLiteral("angle"), JsonNode::number(pt.dAngleDeg)},
                      {QStringLiteral("halfLen"), JsonNode::number(shape.dHalfLen)}};
        listValues.append(
            {pTool->strType == QStringLiteral("line") ? QStringLiteral("length") : QStringLiteral("width"),
             JsonNode::number(2 * shape.dHalfWidth)});
    } else if (shape.eKind == EditShape::Kind::Annulus) {
        const PlacedPoint pt = fromImage(pose, shape.ptCenter.x(), shape.ptCenter.y());
        listValues = {{QStringLiteral("cx"), JsonNode::number(pt.dX)},
                      {QStringLiteral("cy"), JsonNode::number(pt.dY)},
                      {QStringLiteral("rIn"), JsonNode::number(shape.dRIn)},
                      {QStringLiteral("rOut"), JsonNode::number(shape.dROut)}};
    } else {
        return;
    }
    QString strErr;
    if (!m_ctrl.setParams(pTool->nId, listValues, QStringLiteral("移动「%1」").arg(pTool->strName), strErr,
                          QStringLiteral("drag:%1:%2").arg(pTool->nId).arg(m_nDragSerial))) {
        showError(strErr);
    }
}

}  // namespace gw
