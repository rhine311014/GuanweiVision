// 20261119 ZJH 调机画面实现
#include "SetupView.h"

#include "gw/core/AtomicFile.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QStyle>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <cmath>
#include <functional>

#include "AppController.h"
#include "Dialogs.h"
#include "ImageCanvas.h"
#include "ToolLibrary.h"
#include "gw/acq/ImageFile.h"
#include "gw/acq/Synth.h"
#include "gw/core/BlueFilm.h"
#include "gw/core/FakePlc.h"
#include "gw/core/Follow.h"
#include "gw/core/GluePath.h"
#include "gw/core/ImageOrient.h"
#include "gw/core/PlcMap.h"
#include "gw/core/PlcPort.h"
#include "gw/core/PlcSettings.h"
#include "gw/core/Region.h"
#include "gw/tools/ModelContours.h"

namespace gw {

namespace {

// 20261120 ZJH 一行放不下就截短（末尾“…”）的标签：不管字多长都不撑宽所在的那一行。步骤条上的提示会带工具报的长原因，
// 普通 QLabel 会把整个窗口撑得比屏幕还宽，右栏被挤到屏幕外（用户截图：跑着跑着右栏没了）。text() 仍是整句
class ElidedLabel : public QLabel {
public:
    using QLabel::QLabel;
    QSize minimumSizeHint() const override { return {0, QLabel::minimumSizeHint().height()}; }
    QSize sizeHint() const override { return {0, QLabel::sizeHint().height()}; }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        const QRect rect = contentsRect();
        const QString strShown = fontMetrics().elidedText(text(), Qt::ElideRight, rect.width());
        style()->drawItemText(&painter, rect, static_cast<int>(alignment()), palette(), isEnabled(), strShown,
                              foregroundRole());
    }
};

constexpr int s_nExposureStepsPerDecade = 100;  // 20261126 ZJH 曝光拖动条每 10 倍分多少格
constexpr int s_nExposureApplyMs = 120;         // 20261126 ZJH 曝光拖动条拖动时隔多久下发一次（毫秒）
constexpr int s_nRightMinWidth = 340;           // 20261120 ZJH 右栏最窄
constexpr int s_nRightMaxWidth = 460;           // 20261120 ZJH 右栏最宽（再宽就挤图了）
constexpr int s_nRightInputMinWidth = 64;       // 20261120 ZJH 右栏数字框、文字框最窄
// 20261127 ZJH 调机画面窄过这个数，工具库自己收成窄边给图让地方。1270：1920×1080 开 150% 缩放（1280 宽）还展开着，
// 再窄中间那一块就不到 490 宽，PLC 指令清单页要出横向滚动条了
constexpr int s_nLibraryAutoFoldWidth = 1270;
constexpr int s_nPlcTableMinHeight = 180;  // 20261127 ZJH PLC 指令清单里寄存器表最矮
constexpr int s_nPlcInputMinWidth = 64;    // 20261128 ZJH PLC 指令清单里下拉框、文字框最窄
constexpr int s_nPlcConnColsWide = 4;      // 20261128 ZJH 连接设置宽的时候一排几个
constexpr int s_nPlcConnColsNarrow = 2;    // 20261128 ZJH 连接设置窄的时候一排几个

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

// 20261119 ZJH 中心 + 宽高的矩形参数
JsonNode rectParam(double dX, double dY, double dW, double dH) {
    return JsonNode::object({{QStringLiteral("x"), JsonNode::number(dX)},
                             {QStringLiteral("y"), JsonNode::number(dY)},
                             {QStringLiteral("w"), JsonNode::number(dW)},
                             {QStringLiteral("h"), JsonNode::number(dH)}});
}

// 20261119 ZJH 「发送结果」会发哪些项：它前面最后一个判定在钉图上的结果（nSendToolId 为 0 时看整个拍照位）
QList<JudgedItem> judgedForSend(AppController& ctrl, const Shot& shot, int nSendToolId) {
    QList<JudgedItem> listItems;  // 20261119 ZJH 还没跑过判定时为空
    for (const ToolEntry& tool : shot.listTools) {
        // 20261119 ZJH 到「发送结果」为止（和发送时取数的范围一致）
        if (nSendToolId > 0 && tool.nId == nSendToolId) {
            break;
        }
        if (tool.strType == QStringLiteral("judge")) {
            if (const ToolRun* pRun = ctrl.toolRun(tool.nId)) {
                listItems = pRun->result.listJudged;
            }
        }
    }
    return listItems;
}

// 20261119 ZJH 拍照位里的「发送结果」，没有返回 nullptr
const ToolEntry* sendToolOf(const Shot* pShot) {
    for (const ToolEntry& tool : pShot ? pShot->listTools : QList<ToolEntry>()) {
        if (tool.strType == QStringLiteral("send")) {
            return &tool;
        }
    }
    return nullptr;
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

// 20261126 ZJH 区域类工具（斑点、浓淡……）：参数里有「区域形状」（docs/12 第 2 节）
static bool isRegionTool(const ITool* pImpl) {
    if (!pImpl) {
        return false;
    }
    for (const ParamDecl& decl : pImpl->params()) {
        if (decl.strKey == QStringLiteral("region")) {
            return true;
        }
    }
    return false;  // 20261126 ZJH 没有区域参数
}

// 20261126 ZJH 区域、胶路跟随的定位工具在钉图上的位姿（不跟随时空）；跟随的定位这张图上没找到返回 false 并说清
// （评审改：原来没找到也当不跟随，把局部坐标当图像坐标存下错的掩模、胶路）
static bool regionPoseOf(AppController& ctrl, const ParamSet& params, std::optional<Pose2D>& poseOut, QString& strErr) {
    poseOut.reset();
    const FrameRef frame = FrameRef::fromParam(params.text(QStringLiteral("frame")));
    if (!frame.nLocatorId) {
        return true;  // 20261126 ZJH 不跟随：图像坐标
    }
    if (const ToolRun* pLoc = ctrl.toolRun(frame.nLocatorId); pLoc && pLoc->result.ok() && pLoc->result.pose) {
        poseOut = pLoc->result.pose;
        return true;
    }
    const ToolEntry* pLocator = ctrl.doc() ? findTool(ctrl.doc()->project, frame.nLocatorId) : nullptr;
    strErr = QStringLiteral("跟随的「%1」在钉住的图上没找到，先让它找到再画")
                 .arg(pLocator ? pLocator->strName : QStringLiteral("定位工具"));
    return false;
}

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
    pBody->addWidget(buildLibrary());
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
    m_pStepHint = named(new ElidedLabel(m_pStepBar), QStringLiteral("stepHint"), QStringLiteral("下一步该做什么"));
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
    auto* pAddRow = new QHBoxLayout();
    auto* pAddStation = named(new QPushButton(QStringLiteral("＋工位"), pPanel), QStringLiteral("btnAddStation"),
                              QStringLiteral("加一个工位：每个工位一块 PLC 寄存器区，先带一个拍照位"));
    connect(pAddStation, &QPushButton::clicked, this, [this] {
        // 20261119 ZJH 小框问名字和相机；只这一层
        auto* pDialog = new AddStationDialog(m_ctrl, window());
        pDialog->setAttribute(Qt::WA_DeleteOnClose);
        pDialog->open();
    });
    pAddRow->addWidget(pAddStation);
    auto* pAddShot =
        named(new QPushButton(QStringLiteral("＋拍照位"), pPanel), QStringLiteral("btnAddShot"),
              QStringLiteral("给选中拍照位所在的工位加一个拍照位，照抄这个工位最后一个拍照位的工具和参数"));
    connect(pAddShot, &QPushButton::clicked, this, [this] {
        QString strErr;
        if (!m_ctrl.addShot(strErr)) {
            showError(strErr);
        }
    });
    pAddRow->addWidget(pAddShot);
    pLayout->addLayout(pAddRow);
    m_pShotTree = named(new QTreeWidget(pPanel), QStringLiteral("shotTree"),
                        QStringLiteral("点拍照位名字看它的设置；点工位名字选中它的第一个拍照位（右边能删这个工位）"));
    m_pShotTree->setHeaderHidden(true);
    m_pShotTree->setMaximumHeight(130);
    connect(m_pShotTree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* pItem) {
        int nShotId = pItem->data(0, Qt::UserRole).toInt();
        // 20261122 ZJH 点的是工位那一行：选中它的第一个拍照位（右边拍照位设置里能删这个工位）
        if (nShotId <= 0 && pItem->childCount() > 0) {
            nShotId = pItem->child(0)->data(0, Qt::UserRole).toInt();
        }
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
    // 20261126 ZJH 标定单独一页（用户定：不放在拍照位的工具列表里）
    auto* pCalib = named(new QPushButton(QStringLiteral("标定"), pPanel), QStringLiteral("btnCalib"),
                         QStringLiteral("相机标定：PLC 九点标定（做标定 Mark 的模板、吸嘴偏移）、"
                                        "标定板（棋盘格、圆点）标定像素当量"));
    connect(pCalib, &QPushButton::clicked, this, [this] { m_ctrl.setView(AppController::View::Calib); });
    pLayout->addWidget(pCalib);
    pLayout->addWidget(new QLabel(QStringLiteral("工具列表"), pPanel));
    m_pToolList = named(new QListWidget(pPanel), QStringLiteral("toolList"),
                        QStringLiteral("按顺序执行的工具；点一行在右边调它"));
    connect(m_pToolList, &QListWidget::itemClicked, this, [this](QListWidgetItem* pItem) {
        if (!m_bRefreshing) {
            m_ctrl.selectTool(pItem->data(Qt::UserRole).toInt());
        }
    });
    // 20261120 ZJH 不出横向滚动：放不下的状态截掉、末尾打省略号，整句在悬停说明里
    m_pToolList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_pToolList->setTextElideMode(Qt::ElideRight);
    pLayout->addWidget(m_pToolList, 1);
    return pPanel;
}

// 20261126 ZJH 工具库单独一栏（左栏和图之间）：按分类分块，一个工具一行；以前是左栏底下两列挤在一起的按钮
QWidget* SetupView::buildLibrary() {
    m_pLibrary = new ToolLibrary(m_ctrl.registry(), this);
    connect(m_pLibrary, &ToolLibrary::toolClicked, this, [this](const QString& strType) {
        QString strErr;
        // 20261126 ZJH 加不了（没选拍照位、工具不可用……）：说原因
        if (!m_ctrl.addTool(strType, strErr)) {
            showError(strErr);
        }
    });
    return m_pLibrary;
}

QWidget* SetupView::buildCenter() {
    m_pCenterStack = new QStackedWidget(this);
    m_pCenterStack->setObjectName(QStringLiteral("centerStack"));
    // 20261119 ZJH 第 0 页：钉图条 + 图 + 读数条
    auto* pImagePage = new QWidget(m_pCenterStack);
    auto* pLayout = new QVBoxLayout(pImagePage);
    pLayout->setContentsMargins(4, 4, 4, 4);
    auto* pPinBar = new QHBoxLayout();
    // 20261126 ZJH 钉着什么（原型的“调机图（钉住）”和件的编号）：一图多件时写在第几件上调，内容在 refreshCenter 里填
    m_pPinInfo = named(new QLabel(QStringLiteral("调机图"), pImagePage), QStringLiteral("pinInfo"),
                       QStringLiteral("下面这张图是钉住的调机图，所有工具都在它上面调；一图多件时写现在在第几件上调"
                                      "（点图上的件换一件）"));
    pPinBar->addWidget(m_pPinInfo);
    // 20261124 ZJH 连拍：钉的是这一串的第几张（docs/07 第 6 节）；不是连拍时藏起来
    m_pBurstFrame =
        named(new QComboBox(pImagePage), QStringLiteral("burstFrame"),
              QStringLiteral("连拍抓了一串：选在第几张上调，看那一张的结果；工具每张都一样，调一张别的张照做"));
    connect(m_pBurstFrame, &QComboBox::activated, this, [this](int nIndex) { m_ctrl.selectBurstFrame(nIndex); });
    pPinBar->addWidget(m_pBurstFrame);
    // 20261126 ZJH 阵列（拍角）：钉的这张图是角几，图上标出挑中的角上那颗（docs/09 第 6 节）；不是阵列拍照位时藏起来
    m_pPinCorner = named(new QComboBox(pImagePage), QStringLiteral("pinCorner"),
                         QStringLiteral("钉的这张图是阵列的角几：软件按这个角的方向挑最靠外的那颗，图上画圈；"
                                        "贴着视野边的标黄并写原因。只用来看挑得对不对，不存进方案"));
    for (int nCorner = 1; nCorner <= 4; ++nCorner) {
        m_pPinCorner->addItem(QStringLiteral("这是角 %1").arg(nCorner), nCorner);
    }
    connect(m_pPinCorner, &QComboBox::activated, this,
            [this](int nIndex) { m_ctrl.setPinCorner(m_pPinCorner->itemData(nIndex).toInt()); });
    pPinBar->addWidget(m_pPinCorner);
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
    m_pBtnLive = named(new QPushButton(QStringLiteral("实时"), pImagePage), QStringLiteral("btnLive"),
                       QStringLiteral("相机连续采集，画面跟着动（调焦、调曝光用）；再点一下停，钉住最后一帧；"
                                      "切走拍照位、开始生产时自动停"));
    m_pBtnLive->setCheckable(true);
    connect(m_pBtnLive, &QPushButton::clicked, this, [this](bool bOn) {
        QString strErr;
        // 20261123 ZJH 开不了：说原因，按钮弹回
        if (!m_ctrl.setLive(bOn, strErr)) {
            showError(strErr);
        }
        const QSignalBlocker blocker(m_pBtnLive);
        m_pBtnLive->setChecked(m_ctrl.live());
    });
    pPinBar->addWidget(m_pBtnGrab);
    pPinBar->addWidget(m_pBtnLive);
    pPinBar->addWidget(m_pBtnGrabBad);
    // 20261126 ZJH 现在调的是哪里（原型钉图条右边的“工位 › 拍照位 · 品种”）：占掉剩下的宽度靠右写，放不下时截短
    m_pPinWhere = named(new ElidedLabel(pImagePage), QStringLiteral("pinWhere"),
                        QStringLiteral("现在调的是哪个工位的哪个拍照位、哪个品种"));
    m_pPinWhere->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_pPinWhere->setTextFormat(Qt::PlainText);  // 20261126 ZJH 里面有人起的名字，带 <b> 这类字时照原样写（评审改）
    pPinBar->addWidget(m_pPinWhere, 1);
    pLayout->addLayout(pPinBar);
    m_pCanvas = new ImageCanvas(pImagePage);
    m_pCanvas->setObjectName(QStringLiteral("canvas"));
    m_pCanvas->setPlaceholder(QStringLiteral("还没有图：选「图像源」点「抓一帧」"));
    connect(m_pCanvas, &ImageCanvas::shapeDragged, this, &SetupView::onShapeDragged);
    connect(m_pCanvas, &ImageCanvas::shapeDropped, this, [this] { ++m_nDragSerial; });
    connect(m_pCanvas, &ImageCanvas::rectDrawn, this, &SetupView::onRectDrawn);
    // 20261126 ZJH 画完一条胶路：存成点胶的胶路（锚点跟随定位）
    connect(m_pCanvas, &ImageCanvas::pathDrawn, this, [this](const QList<GlueNode>& listNodes) {
        const ToolEntry* pTool = m_ctrl.currentTool();
        if (!pTool || pTool->strType != QStringLiteral("glue") || m_ctrl.view() != AppController::View::Tool) {
            return;
        }
        const ParamSet paramsNow = m_ctrl.paramsOf(*pTool);
        QString strErr;
        std::optional<Pose2D> pose;
        if (!regionPoseOf(m_ctrl, paramsNow, pose, strErr)) {
            showError(strErr);
            return;
        }
        if (!m_ctrl.setParams(pTool->nId, gluePathParams(listNodes, pose),
                              QStringLiteral("画「%1」的胶路").arg(pTool->strName), strErr, QString())) {
            showError(strErr);
        }
        updateToolPanelValues();
    });
    // 20261124 ZJH 一图多件：点哪一件就在哪一件上调
    connect(m_pCanvas, &ImageCanvas::clicked, this, [this](const QPointF& ptImage) { m_ctrl.selectPieceAt(ptImage); });
    connect(m_pCanvas, &ImageCanvas::brushPainted, this, [this](const QList<MaskDot>& listDots) {
        const ToolEntry* pTool = m_ctrl.currentTool();
        // 20261126 ZJH 区域类工具：画的点从图上换到区域坐标（掩模跟着区域走），接在已有的后面
        if (pTool && !listDots.isEmpty() && m_ctrl.view() == AppController::View::Tool &&
            isRegionTool(m_ctrl.toolImpl(*pTool))) {
            const ParamSet paramsNow = m_ctrl.paramsOf(*pTool);
            PlacedRegion region;
            QString strErr;
            // 20261126 ZJH 区域参数坏了：区域画不出来，画笔不收
            std::optional<Pose2D> pose;
            if (!regionPoseOf(m_ctrl, paramsNow, pose, strErr) || !placeRegion(paramsNow, pose, region, strErr)) {
                showError(strErr);
                return;
            }
            QList<RegionMaskDot> listMask = regionMaskOf(paramsNow);
            for (const MaskDot& dot : listDots) {
                listMask.append({region.toLocal(dot.pt), dot.dR, dot.bErase});
            }
            if (!m_ctrl.setParam(pTool->nId, QStringLiteral("mask"), regionMaskParam(listMask), strErr)) {
                showError(strErr);
            }
            return;
        }
        // 20261120 ZJH 只往轮廓匹配上写，别的视图、别的工具不收
        if (!pTool || listDots.isEmpty() || !isMatchToolType(pTool->strType) ||
            m_ctrl.view() != AppController::View::Tool) {
            return;
        }
        const ParamSet paramsNow = m_ctrl.paramsOf(*pTool);  // 20261120 ZJH 留一份，下面的指针才不悬空
        const JsonNode* pOld = paramsNow.value(QStringLiteral("mask"));
        std::vector<JsonNode> listItems = pOld && pOld->isArray() ? pOld->items() : std::vector<JsonNode>();
        for (const MaskDot& dot : listDots) {
            listItems.push_back(JsonNode::object({{"x", JsonNode::number(std::round(dot.pt.x() * 10) / 10)},
                                                  {"y", JsonNode::number(std::round(dot.pt.y() * 10) / 10)},
                                                  {"r", JsonNode::number(dot.dR)},
                                                  {"e", JsonNode::boolean(dot.bErase)}}));
        }
        QString strErr;
        if (!m_ctrl.setParam(pTool->nId, QStringLiteral("mask"), JsonNode::array(std::move(listItems)), strErr)) {
            showError(strErr);
        }
    });
    pLayout->addWidget(m_pCanvas, 1);
    m_pReadout = named(new QLabel(pImagePage), QStringLiteral("readout"), QStringLiteral("当前工具的状态和数值"));
    m_pReadout->setWordWrap(true);
    pLayout->addWidget(m_pReadout);
    m_pProfile = new ProfileWidget(pImagePage);
    pLayout->addWidget(m_pProfile);
    m_pCenterStack->addWidget(pImagePage);
    m_pPlcPage = buildPlcPage();
    // 20261127 ZJH PLC 指令清单一页东西多（连接、三张表、手动发指令，最少要九百来高）：放进能滚的一块里，
    // 屏幕矮了往下滚着看，不再把整个窗口撑得比屏幕高
    m_pPlcScroll = new QScrollArea(m_pCenterStack);
    m_pPlcScroll->setObjectName(QStringLiteral("plcScroll"));
    m_pPlcScroll->setFrameShape(QFrame::NoFrame);
    m_pPlcScroll->setWidgetResizable(true);  // 20261127 ZJH 屏幕够高时这一页照旧铺满，不出滚动条
    m_pPlcScroll->setWidget(m_pPlcPage);
    // 20261128 ZJH 看这一页能给多宽：窄了把连接设置换成一排两个（eventFilter）
    m_pPlcScroll->viewport()->installEventFilter(this);
    m_pCenterStack->addWidget(m_pPlcScroll);
    m_pHostPage = buildHostApiPage();
    m_pCenterStack->addWidget(m_pHostPage);
    m_pCalibPage = buildCalibPage();
    m_pCenterStack->addWidget(m_pCalibPage);
    return m_pCenterStack;
}

// 20261124 ZJH PLC 能发的指令（页面上的表、导出共用；docs/03、docs/07 第 4 节）
const QList<SetupView::PlcCommandRow>& SetupView::plcCommandRows() {
    static const QList<PlcCommandRow> s_listRows{
        {QStringLiteral("检测"), plc::s_nCmdDetect, QStringLiteral("拍照号"),
         QStringLiteral("腔体号（1 ~ 999，0 = 没有）")},
        // 20261127 ZJH 一起拍（docs/11 第 11 节）
        {QStringLiteral("一起拍"), plc::s_nCmdDetectGroup,
         QStringLiteral("选哪几个拍照位（按位：第 1 位 = 拍照号 1，拍 1、2、3、4 号填 15）"),
         QStringLiteral("腔体号（1 ~ 999，0 = 没有）")},
        {QStringLiteral("连拍开始"), plc::s_nCmdBurstStart, QStringLiteral("拍照号"),
         QStringLiteral("这一串几张（0 = 用方案里的张数）")},
        {QStringLiteral("连拍结束"), plc::s_nCmdBurstEnd, QStringLiteral("拍照号"), QStringLiteral("—")},
        {QStringLiteral("换品种"), plc::s_nCmdSwitchRecipe, QStringLiteral("品种号"), QStringLiteral("—")},
        {QStringLiteral("查当前品种"), plc::s_nCmdQueryRecipe, QStringLiteral("—"), QStringLiteral("—")},
        {QStringLiteral("复位"), plc::s_nCmdReset, QStringLiteral("—"), QStringLiteral("—")},
        // 20261126 ZJH 蓝膜（docs/09 第 7.2 节）
        {QStringLiteral("标定开始"), plc::s_nCmdCalibStart, QStringLiteral("拍照号（阵列拍照位；当前轴位先写好）"),
         QStringLiteral("—")},
        {QStringLiteral("走位完成"), plc::s_nCmdCalibStep, QStringLiteral("拍照号"), QStringLiteral("—")},
        {QStringLiteral("拍角"), plc::s_nCmdCorner, QStringLiteral("拍照号（当前轴位先写好）"),
         QStringLiteral("角号 1 ~ 4")},
        // 20261128 ZJH 机器人取料的拍照位也用这两个码（docs/20 第 3.3 节：回件号、X、Y、θ）
        {QStringLiteral("取下一颗"), plc::s_nCmdPickNext, QStringLiteral("拍照号（阵列或机器人取料拍照位）"),
         QStringLiteral("—")},
        {QStringLiteral("取失败"), plc::s_nCmdPickFail, QStringLiteral("拍照号"),
         QStringLiteral("晶粒号（机器人取料：件号）")},
        // 20261126 ZJH 对位（docs/17 第 4.2 节）
        {QStringLiteral("对位标定开始"), plc::s_nCmdAlignCalibStart,
         QStringLiteral("拍照号（对位或机器人取料拍照位；当前轴位、当前角度先写好）"),
         QStringLiteral("第几台相机（0 或 1 = 第一台）")},
        {QStringLiteral("对位走位完成"), plc::s_nCmdAlignCalibStep, QStringLiteral("拍照号"), QStringLiteral("—")},
        {QStringLiteral("对位"), plc::s_nCmdAlign, QStringLiteral("拍照号（当前轴位先写好；UVW 平台写 U、V、W）"),
         QStringLiteral("相机移动的机构：第几个位置（1 起；没拍全回 102）")},
    };
    return s_listRows;
}

QWidget* SetupView::buildPlcPage() {
    auto* pPage = new QWidget(this);
    auto* pLayout = new QVBoxLayout(pPage);
    // 20261119 ZJH 标题行：标题、连通状态、测试连通
    auto* pTitle = new QHBoxLayout();
    pTitle->addWidget(new QLabel(QStringLiteral("PLC 指令清单"), pPage), 1);
    m_pPlcBadge = named(new QLabel(pPage), QStringLiteral("plcBadge"),
                        QStringLiteral("PLC 连通测过没有；测通了「输出」这一步才算做完"));
    pTitle->addWidget(m_pPlcBadge);
    auto* pTest = named(new QPushButton(QStringLiteral("测试连通"), pPage), QStringLiteral("btnPlcTest"),
                        QStringLiteral("连一下上面设的 PLC，并把每个工位的 PLC 写区（+0 ~ +7）读一遍；"
                                       "测通了记在「发送结果」上，「输出」这一步才算做完"));
    connect(pTest, &QPushButton::clicked, this, [this] {
        // 20261119 ZJH 有「发送结果」：按它的〔测试连通〕做，测通了记在它上面
        if (const ToolEntry* pSend = sendToolOf(m_ctrl.currentShot())) {
            QString strErr;
            if (!m_ctrl.runAction(pSend->nId, QStringLiteral("testplc"), strErr)) {
                showError(strErr);
            } else {
                Q_EMIT m_ctrl.toast(QStringLiteral("PLC 连通：%1").arg(plc_port::name()));
            }
            return;
        }
        // 20261119 ZJH 还没有「发送结果」：只看连不连得上，结果没处记
        QString strErr;
        if (!plc_port::test(strErr)) {
            showError(strErr);
            return;
        }
        Q_EMIT m_ctrl.toast(QStringLiteral("PLC 连通：%1。这个拍照位还没有「发送结果」，"
                                           "加上以后再测一次，「输出」这一步才算做完")
                                .arg(plc_port::name()));
    });
    pTitle->addWidget(pTest);
    // 20261124 ZJH 导出给 PLC 工程师：连接设置、指令码、拍照号、各工位各拍照位的寄存器表（docs/08 第 7 节）
    auto* pExport = named(new QPushButton(QStringLiteral("导出"), pPage), QStringLiteral("btnPlcExport"),
                          QStringLiteral("把连接设置、指令码、拍照号和每个工位、每个拍照位的寄存器表导出成 CSV，"
                                         "发给 PLC 工程师照着写（Excel 能直接打开）"));
    connect(pExport, &QPushButton::clicked, this, [this] {
        const QString strSuggested =
            QDir(m_ctrl.dataRoot())
                .filePath(
                    QStringLiteral("PLC寄存器表_%1.csv").arg(m_ctrl.doc() ? m_ctrl.doc()->project.strName : QString()));
        const QString strPath = m_fnPickPath
                                    ? m_fnPickPath(false, strSuggested)
                                    : QFileDialog::getSaveFileName(this, QStringLiteral("导出 PLC 寄存器表"),
                                                                   strSuggested, QStringLiteral("CSV (*.csv)"));
        // 20261124 ZJH 没选
        if (strPath.isEmpty()) {
            return;
        }
        QString strErr;
        if (!writeFileAtomic(strPath, plcExportCsv(), strErr)) {
            showError(QStringLiteral("导出失败：%1").arg(strErr));
            return;
        }
        Q_EMIT m_ctrl.toast(QStringLiteral("导出到 %1").arg(QDir::toNativeSeparators(strPath)));
    });
    pTitle->addWidget(pExport);
    pLayout->addLayout(pTitle);
    // 20261123 ZJH 连接设置、状态
    m_pPlcConn = buildPlcConn(pPage);
    pLayout->addWidget(m_pPlcConn);
    m_pPlcState = named(new QLabel(pPage), QStringLiteral("plcState"),
                        QStringLiteral("PLC 现在连没连上；断开时写着原因，每秒自己重连一次"));
    m_pPlcState->setWordWrap(true);
    pLayout->addWidget(m_pPlcState);
    // 20261119 ZJH 各工位的基址（工位变了才重建，见 refreshPlcPage）
    m_pPlcBases = new QWidget(pPage);
    m_pPlcBasesLayout = new QVBoxLayout(m_pPlcBases);
    m_pPlcBasesLayout->setContentsMargins(0, 0, 0, 0);
    pLayout->addWidget(m_pPlcBases);
    m_pPlcOverlap = named(
        new QLabel(QStringLiteral("有两个工位的寄存器区重叠了（每个工位占 %1 个字）。").arg(plc::s_nWordsPerStation),
                   pPage),
        QStringLiteral("plcOverlap"), QStringLiteral("两个工位的基址至少要差开一个工位占的字数"));
    m_pPlcOverlap->setStyleSheet(QStringLiteral("color: #ff5c5c;"));
    pLayout->addWidget(m_pPlcOverlap);
    m_pPlcStationLabel =
        named(new QLabel(pPage), QStringLiteral("plcStationLabel"), QStringLiteral("下面这张寄存器表是哪个工位的"));
    pLayout->addWidget(m_pPlcStationLabel);
    // 20261119 ZJH 寄存器表
    m_pPlcTable =
        named(new QTableWidget(0, 4, pPage), QStringLiteral("plcTable"),
              QStringLiteral("寄存器对照表：谁写、地址、含义、当前值（每 0.2 秒从 PLC 读一次）；随拍照位自动更新"));
    m_pPlcTable->setHorizontalHeaderLabels(
        {QStringLiteral("谁写"), QStringLiteral("地址"), QStringLiteral("含义"), QStringLiteral("当前值")});
    m_pPlcTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    // 20261125 ZJH 握手区那几行的地址能改（docs/11 Q5b），别的格只看
    m_pPlcTable->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    connect(m_pPlcTable, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* pItem) {
        const QString strField = pItem->data(Qt::UserRole + 1).toString();  // 20261125 ZJH 握手区的键
        // 20261125 ZJH 刷新时填的、不是地址列、不能改的行：不管
        if (m_bRefreshing || pItem->column() != 1 || strField.isEmpty() || !m_ctrl.currentStation()) {
            return;
        }
        const Station& station = *m_ctrl.currentStation();
        // 20261125 ZJH 去掉软元件字母只留数
        QString strDigits;
        for (const QChar ch : pItem->text()) {
            if (ch.isDigit()) {
                strDigits += ch;
            }
        }
        bool bOk = false;
        const int nAddress = strDigits.toInt(&bOk);
        PlcHandshake hs = station.plcHandshake;
        QString strErr;
        if (!bOk || nAddress < station.nPlcBase) {
            showError(QStringLiteral("地址要填工位基址 %1 以后的数").arg(station.nPlcBase));
        } else if (!plc::setHandshakeOffset(hs, strField, nAddress - station.nPlcBase) ||
                   !m_ctrl.setStationHandshake(station.nId, hs, strErr)) {
            showError(strErr);
        }
        refreshPlcPage();  // 20261125 ZJH 没改成：改回原来的地址
    });
    // 20261127 ZJH 这一页进了滚动区：寄存器表给个最矮的高度，屏幕矮时它不至于被别的表挤没了
    m_pPlcTable->setMinimumHeight(s_nPlcTableMinHeight);
    pLayout->addWidget(m_pPlcTable, 3);
    // 20261125 ZJH 字序（docs/11 Q5d）、序列号几个字、地址恢复默认：都是当前工位的
    auto* pMapRow = new QHBoxLayout();
    auto* pOrder =
        named(new QComboBox(pPage), QStringLiteral("plcWordOrder"),
              QStringLiteral("双字（参数、回复数据、测量值、CPK、多件坐标）两个字谁在前：三菱、基恩士一般低字在前"));
    pOrder->addItem(QStringLiteral("双字低字在前"), false);
    pOrder->addItem(QStringLiteral("双字高字在前"), true);
    connect(pOrder, &QComboBox::activated, this, [this, pOrder] {
        const Station* pStation = m_ctrl.currentStation();
        if (m_bRefreshing || !pStation || pStation->plcHandshake.bHighWordFirst == pOrder->currentData().toBool()) {
            return;
        }
        PlcHandshake hs = pStation->plcHandshake;
        hs.bHighWordFirst = pOrder->currentData().toBool();
        QString strErr;
        if (!m_ctrl.setStationHandshake(pStation->nId, hs, strErr)) {
            showError(strErr);
        }
    });
    auto* pSerial = named(new QSpinBox(pPage), QStringLiteral("plcSerialWords"),
                          QStringLiteral("序列号占几个字（每字两个字符，1 ~ 32，缺省 10 = 20 个字符）"));
    pSerial->setRange(1, 32);
    pSerial->setPrefix(QStringLiteral("序列号 "));
    pSerial->setSuffix(QStringLiteral(" 个字"));
    pSerial->setKeyboardTracking(false);
    connect(pSerial, &QSpinBox::valueChanged, this, [this](int nWords) {
        const Station* pStation = m_ctrl.currentStation();
        if (m_bRefreshing || !pStation || pStation->plcHandshake.nSerialWords == nWords) {
            return;
        }
        PlcHandshake hs = pStation->plcHandshake;
        hs.nSerialWords = nWords;
        QString strErr;
        if (!m_ctrl.setStationHandshake(pStation->nId, hs, strErr)) {
            showError(strErr);
            refreshPlcPage();
        }
    });
    auto* pMapDefault =
        named(new QPushButton(QStringLiteral("地址恢复默认"), pPage), QStringLiteral("btnPlcMapDefault"),
              QStringLiteral("当前工位的寄存器地址、字序、序列号字数全部改回观微的默认；能撤销"));
    connect(pMapDefault, &QPushButton::clicked, this, [this] {
        const Station* pStation = m_ctrl.currentStation();
        QString strErr;
        if (pStation && !(pStation->plcHandshake == PlcHandshake{}) &&
            !m_ctrl.setStationHandshake(pStation->nId, PlcHandshake{}, strErr)) {
            showError(strErr);
        }
    });
    pMapRow->addWidget(pOrder);
    pMapRow->addWidget(pSerial);
    pMapRow->addWidget(pMapDefault);
    pMapRow->addStretch(1);
    pLayout->addLayout(pMapRow);
    // 20261125 ZJH 结果区逐行定（docs/11 Q5a）：当前拍照位的测量值、CPK、已就绪、腔体号各写在哪、怎么写
    auto* pCustom =
        named(new QCheckBox(QStringLiteral("结果区逐行自己定（当前拍照位）"), pPage), QStringLiteral("plcRowsCustom"),
              QStringLiteral("不勾：测量值按判定里启用的项从“测量值起始”起每项一个双字自动排；"
                             "勾了：每一行自己选写什么、写在哪、单字 / 双字 / 浮点、倍率、有无符号、字序"));
    connect(pCustom, &QCheckBox::toggled, this, [this](bool bOn) {
        const Shot* pShot = m_ctrl.currentShot();
        if (m_bRefreshing || !pShot || pShot->bPlcRowsCustom == bOn) {
            return;
        }
        // 20261125 ZJH 第一次勾、表是空的：照现在自动排的生成一张，再在上面改
        QList<PlcValueRow> listRows = pShot->listPlcRows;
        if (bOn && listRows.isEmpty() && m_ctrl.currentStation()) {
            const ToolEntry* pSend = sendToolOf(pShot);
            listRows = plc::defaultRows(judgedForSend(m_ctrl, *pShot, pSend ? pSend->nId : 0),
                                        m_ctrl.currentStation()->plcHandshake, pShot->bCpkToPlc);
        }
        QString strErr;
        if (!m_ctrl.setShotPlcRows(bOn, listRows, strErr)) {
            showError(strErr);
            refreshPlcPage();
        }
    });
    pLayout->addWidget(pCustom);
    m_pPlcRowsBox = new QWidget(pPage);
    auto* pRowsLayout = new QVBoxLayout(m_pPlcRowsBox);
    pRowsLayout->setContentsMargins(0, 0, 0, 0);
    m_pPlcRows = named(new QTableWidget(0, 6, m_pPlcRowsBox), QStringLiteral("plcRows"),
                       QStringLiteral("结果区每一行：写什么、地址、类型、倍率（码内容是字数）、有无符号、字序；"
                                      "和别的行或握手区重叠的标红"));
    m_pPlcRows->setHorizontalHeaderLabels({QStringLiteral("数据项"), QStringLiteral("地址"), QStringLiteral("类型"),
                                           QStringLiteral("倍率"), QStringLiteral("有符号"), QStringLiteral("字序")});
    m_pPlcRows->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_pPlcRows->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_pPlcRows->verticalHeader()->setVisible(true);
    m_pPlcRows->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_pPlcRows->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_pPlcRows->setMinimumHeight(160);
    pRowsLayout->addWidget(m_pPlcRows);
    auto* pRowButtons = new QHBoxLayout();
    auto* pAdd = named(new QPushButton(QStringLiteral("加一行"), m_pPlcRowsBox), QStringLiteral("btnPlcRowAdd"),
                       QStringLiteral("在最后加一行（地址接在最后一行后面），再改写什么、写在哪"));
    connect(pAdd, &QPushButton::clicked, this, [this] {
        const Shot* pShot = m_ctrl.currentShot();
        if (!pShot) {
            return;
        }
        QList<PlcValueRow> listRows = pShot->listPlcRows;
        int nAt =
            m_ctrl.currentStation() ? m_ctrl.currentStation()->plcHandshake.nValues : 60;  // 20261125 ZJH 接在最后
        for (const PlcValueRow& row : listRows) {
            nAt = std::max(nAt, row.nOffset + plc::rowWords(row));
        }
        listRows.append({QStringLiteral("cavity"), nAt, QStringLiteral("word")});
        QString strErr;
        if (!m_ctrl.setShotPlcRows(true, listRows, strErr)) {
            showError(strErr);
        }
    });
    auto* pDel = named(new QPushButton(QStringLiteral("删这一行"), m_pPlcRowsBox), QStringLiteral("btnPlcRowDel"),
                       QStringLiteral("删掉表里选中的那一行"));
    connect(pDel, &QPushButton::clicked, this, [this] {
        const Shot* pShot = m_ctrl.currentShot();
        const int nRow = m_pPlcRows->currentRow();
        if (!pShot || nRow < 0 || nRow >= pShot->listPlcRows.size()) {
            showError(QStringLiteral("先在表里点一行"));
            return;
        }
        QList<PlcValueRow> listRows = pShot->listPlcRows;
        listRows.removeAt(nRow);
        QString strErr;
        if (!m_ctrl.setShotPlcRows(true, listRows, strErr)) {
            showError(strErr);
        }
    });
    auto* pDefault = named(
        new QPushButton(QStringLiteral("结果区恢复默认"), m_pPlcRowsBox), QStringLiteral("btnPlcRowsDefault"),
        QStringLiteral("照判定里现在启用的项重新生成（从测量值起始起每项双字，开了 CPK 发 PLC 再接 CPK 和已就绪）"));
    connect(pDefault, &QPushButton::clicked, this, [this] {
        const Shot* pShot = m_ctrl.currentShot();
        if (!pShot || !m_ctrl.currentStation()) {
            return;
        }
        const ToolEntry* pSend = sendToolOf(pShot);
        QString strErr;
        if (!m_ctrl.setShotPlcRows(true,
                                   plc::defaultRows(judgedForSend(m_ctrl, *pShot, pSend ? pSend->nId : 0),
                                                    m_ctrl.currentStation()->plcHandshake, pShot->bCpkToPlc),
                                   strErr)) {
            showError(strErr);
        }
    });
    pRowButtons->addWidget(pAdd);
    pRowButtons->addWidget(pDel);
    pRowButtons->addWidget(pDefault);
    pRowButtons->addStretch(1);
    pRowsLayout->addLayout(pRowButtons);
    pLayout->addWidget(m_pPlcRowsBox, 2);
    // 20261119 ZJH 指令码表（固定）
    const QList<PlcCommandRow>& listCommands = plcCommandRows();
    auto* pCommands =
        named(new QTableWidget(static_cast<int>(listCommands.size()), 4, pPage), QStringLiteral("plcCommands"),
              QStringLiteral("PLC 能发的指令：指令码写进「指令码」，参数写进「参数 1」「参数 2」，再置触发"));
    pCommands->setHorizontalHeaderLabels(
        {QStringLiteral("指令"), QStringLiteral("指令码"), QStringLiteral("参数 1"), QStringLiteral("参数 2")});
    pCommands->horizontalHeader()->setStretchLastSection(true);
    // 20261125 ZJH 指令码那一列能改（docs/11 Q5c：双击改，不能重号、不能为 0），别的列只看
    pCommands->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    for (int i = 0; i < listCommands.size(); ++i) {
        for (const auto& [nCol, strText] :
             {std::pair{0, listCommands[i].strName}, std::pair{2, listCommands[i].strParam1},
              std::pair{3, listCommands[i].strParam2}}) {
            auto* pItem = new QTableWidgetItem(strText);
            pItem->setFlags(pItem->flags() & ~Qt::ItemIsEditable);
            pCommands->setItem(i, nCol, pItem);
        }
        auto* pCode = new QTableWidgetItem(QString::number(listCommands[i].nCode));
        pCode->setData(Qt::UserRole, listCommands[i].nCode);  // 20261125 ZJH 内部码
        pCode->setToolTip(QStringLiteral("双击改成现场 PLC 用的码（1 ~ 32767，不能重号）"));
        pCommands->setItem(i, 1, pCode);
    }
    connect(pCommands, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* pItem) {
        // 20261125 ZJH 只管指令码那一列；刷新时填的值不算
        if (m_bRefreshing || pItem->column() != 1) {
            return;
        }
        bool bOk = false;
        const int nSite = pItem->text().trimmed().toInt(&bOk);
        QString strErr;
        if (!bOk) {
            showError(QStringLiteral("指令码要填整数"));
        } else if (!m_ctrl.setPlcCommandCode(pItem->data(Qt::UserRole).toInt(), nSite, strErr)) {
            showError(strErr);
        }
        refreshPlcPage();  // 20261125 ZJH 没改成：改回原来的码
    });
    auto* pCodeDefault =
        named(new QPushButton(QStringLiteral("指令码恢复默认"), pPage), QStringLiteral("btnPlcCmdDefault"),
              QStringLiteral("指令码全部改回观微的默认（检测 10、连拍开始 11……）；能撤销"));
    connect(pCodeDefault, &QPushButton::clicked, this, [this] {
        QString strErr;
        if (!m_ctrl.resetPlcCommandCodes(strErr)) {
            showError(strErr);
        }
    });
    pLayout->addWidget(pCodeDefault, 0, Qt::AlignLeft);
    pCommands->setFixedHeight(200);
    // 20261123 ZJH 指令码表、拍照号表并排放一行，把高度让给寄存器表（实时值）
    auto* pTablesRow = new QHBoxLayout();
    pTablesRow->addWidget(pCommands, 1);
    pLayout->addLayout(pTablesRow);
    // 20261119 ZJH 拍照号对照表
    m_pPlcShots = named(new QTableWidget(0, 3, pPage), QStringLiteral("plcShots"),
                        QStringLiteral("拍照号对照表：PLC 发哪个拍照号，触发的是哪个工位的哪个拍照位"));
    m_pPlcShots->setHorizontalHeaderLabels(
        {QStringLiteral("拍照号"), QStringLiteral("工位"), QStringLiteral("拍照位")});
    m_pPlcShots->horizontalHeader()->setStretchLastSection(true);
    m_pPlcShots->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_pPlcShots->setFixedHeight(200);
    pTablesRow->addWidget(m_pPlcShots, 1);
    // 20261123 ZJH 手动发指令、寄存器读写
    pLayout->addWidget(buildPlcManual(pPage));
    // 20261123 ZJH 实时值：这一页看得见时每 200 ms 读一次
    m_pPlcTimer = new QTimer(this);
    m_pPlcTimer->setInterval(200);
    connect(m_pPlcTimer, &QTimer::timeout, this, [this] {
        if (m_pPlcPage->isVisible()) {
            refreshPlcValues();
        }
    });
    m_pPlcTimer->start();
    auto* pNote =
        named(new QLabel(QStringLiteral("握手：PLC 置触发 → 视觉清触发表示受理 → 视觉写完数据和结果码后置视觉触发 → "
                                        "PLC 读完清视觉触发。这张表随拍照位自动更新，PLC 工程师照着写。"),
                         pPage),
              QStringLiteral("plcNote"), QStringLiteral("一次检测的握手顺序"));
    pNote->setWordWrap(true);
    pLayout->addWidget(pNote);
    // 20261128 ZJH 下拉框、文字框缺省按最长的选项定最少多宽（协议下拉一百五十多），连接设置一排四个加起来，
    // 1024 宽的窗口里这一页要横着滚（待确认 F3）。这两种最少宽度压到 64，宽的时候照旧按内容排开。
    // 数字框不压：压窄了数字的后几位被截掉（5000 看着像 500），宁可按它能填的最大值留宽
    for (QWidget* pWidget : pPage->findChildren<QWidget*>()) {
        // 20261128 ZJH 数字框、下拉框里自带的文字框跟着它们走，不单独设
        const bool bInput =
            qobject_cast<QComboBox*>(pWidget) ||
            (qobject_cast<QLineEdit*>(pWidget) && !qobject_cast<QAbstractSpinBox*>(pWidget->parentWidget()) &&
             !qobject_cast<QComboBox*>(pWidget->parentWidget()));
        if (bInput) {
            pWidget->setMinimumWidth(std::min(pWidget->minimumSizeHint().width(), s_nPlcInputMinWidth));
        }
    }
    return pPage;
}

// 20261124 ZJH 导出的 PLC 寄存器表（UTF-8 带 BOM 的 CSV）：连接设置、指令码、拍照号、每个工位每个拍照位的寄存器
QByteArray SetupView::plcExportCsv() {
    const auto cell = [](QString strCell) {
        // 20261124 ZJH 有逗号、引号、换行的格子加引号
        if (strCell.contains(QLatin1Char(',')) || strCell.contains(QLatin1Char('"')) ||
            strCell.contains(QLatin1Char('\n'))) {
            strCell = QStringLiteral("\"%1\"").arg(strCell.replace(QStringLiteral("\""), QStringLiteral("\"\"")));
        }
        return strCell;
    };
    QStringList listLines;
    const auto line = [&](const QStringList& listCells) {
        QStringList listOut;
        for (const QString& strCell : listCells) {
            listOut << cell(strCell);
        }
        listLines << listOut.join(QLatin1Char(','));
    };
    const Document* pDoc = m_ctrl.doc();
    const PlcSettings settings = m_ctrl.plcSettings();
    const QString strDevice = settings.strDevice.isEmpty() ? QStringLiteral("D") : settings.strDevice;
    line({QStringLiteral("观微 PLC 寄存器表"), pDoc ? pDoc->project.strName : QString(),
          QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm"))});
    line({QStringLiteral("协议"), settings.kindText(), QStringLiteral("IP"), settings.strHost, QStringLiteral("端口"),
          QString::number(settings.nPort), QStringLiteral("软元件"), strDevice, QStringLiteral("数值"),
          QStringLiteral("×%1").arg(static_cast<qint64>(std::pow(10, settings.nDecimals)))});
    listLines << QString();
    line({QStringLiteral("指令"), QStringLiteral("指令码"), QStringLiteral("参数 1"), QStringLiteral("参数 2")});
    for (const PlcCommandRow& row : plcCommandRows()) {
        line({row.strName, QString::number(plc_cmd::siteCode(settings, row.nCode)), row.strParam1, row.strParam2});
    }
    listLines << QString();
    line({QStringLiteral("拍照号"), QStringLiteral("工位"), QStringLiteral("拍照位")});
    for (const Station& station : pDoc ? pDoc->project.listStations : QList<Station>()) {
        for (const Shot& shot : station.listShots) {
            line({QString::number(shot.nNo), station.strName, shot.strName});
        }
    }
    // 20261124 ZJH 每个工位、每个拍照位一张（测量值那几行按各拍照位「发送结果」里启用的判定项列）
    for (const Station& station : pDoc ? pDoc->project.listStations : QList<Station>()) {
        for (const Shot& shot : station.listShots) {
            listLines << QString();
            line({QStringLiteral("%1 / %2（拍照号 %3，基址 %4%5）")
                      .arg(station.strName, shot.strName)
                      .arg(shot.nNo)
                      .arg(strDevice)
                      .arg(station.nPlcBase)});
            line({QStringLiteral("谁写"), QStringLiteral("地址"), QStringLiteral("含义")});
            const ToolEntry* pSend = sendToolOf(&shot);
            QList<plc::RegisterRow> listRows = plc::registerPlan(
                station.nPlcBase, judgedForSend(m_ctrl, shot, pSend ? pSend->nId : 0), settings.nDecimals,
                shot.bCpkToPlc && shot.strPieces != QStringLiteral("multi"), station.plcHandshake,
                shot.bPlcRowsCustom ? &shot.listPlcRows : nullptr);  // 20261125 ZJH 逐行定
            listRows.append(plc::multiRegisterRows(station, settings.nDecimals));
            for (const plc::RegisterRow& row : listRows) {
                line({row.strWho, QStringLiteral("%1%2").arg(strDevice).arg(row.nAddress), row.strMeaning});
            }
        }
    }
    return QByteArray("\xEF\xBB\xBF") + listLines.join(QStringLiteral("\r\n")).toUtf8() + "\r\n";
}

// 20261119 ZJH PLC 指令清单页：照当前方案刷新
void SetupView::refreshPlcPage() {
    const bool bWas = m_bRefreshing;  // 20261119 ZJH 下面改控件的值不算用户改的
    m_bRefreshing = true;
    // 20261125 ZJH 指令码：按现场改过的显示，改过的标黄
    if (auto* pCommands = findChild<QTableWidget*>(QStringLiteral("plcCommands"))) {
        const PlcSettings settingsNow = m_ctrl.plcSettings();
        for (int i = 0; i < pCommands->rowCount(); ++i) {
            if (QTableWidgetItem* pCode = pCommands->item(i, 1)) {
                const int nInternal = pCode->data(Qt::UserRole).toInt();  // 20261125 ZJH 内部码
                const int nSite = plc_cmd::siteCode(settingsNow, nInternal);
                pCode->setText(QString::number(nSite));
                pCode->setForeground(nSite == nInternal ? QColor(200, 210, 220) : QColor(255, 200, 80));
            }
        }
    }
    const Document* pDoc = m_ctrl.doc();
    const QList<Station> listStations = pDoc ? pDoc->project.listStations : QList<Station>();
    // 20261119 ZJH 各工位基址那几行：工位增减、改名才重建，免得正在改的输入框被换掉
    QString strSig;
    for (const Station& station : listStations) {
        // 20261124 ZJH 有没有多件结果区也算（决定那一行有没有多件结果区基址）
        strSig +=
            QStringLiteral("%1=%2:%3;").arg(station.nId).arg(station.strName).arg(plc::multiAreaWords(station) > 0);
    }
    if (strSig != m_strPlcBasesSig) {
        m_strPlcBasesSig = strSig;
        clearLayout(m_pPlcBasesLayout);
        for (const Station& station : listStations) {
            const int nStationId = station.nId;
            auto* pRow = new QHBoxLayout();
            pRow->addWidget(new QLabel(QStringLiteral("%1 基址 D").arg(station.strName), m_pPlcBases));
            auto* pSpin = named(new QSpinBox(m_pPlcBases), QStringLiteral("plcBase_%1").arg(nStationId),
                                QStringLiteral("这个工位的寄存器区从哪个地址起，每个工位占 %1 个字；改了就生效，可撤销")
                                    .arg(plc::s_nWordsPerStation));
            pSpin->setRange(0, 65000);
            pSpin->setSingleStep(plc::s_nWordsPerStation);
            pSpin->setKeyboardTracking(false);
            connect(pSpin, &QSpinBox::valueChanged, this, [this, pSpin, nStationId](int nValue) {
                if (m_bRefreshing) {
                    return;
                }
                QString strErr;
                // 20261119 ZJH 改不了：说原因，输入框改回原来的数
                if (!m_ctrl.setStationPlcBase(nStationId, nValue, strErr)) {
                    showError(strErr);
                    const Station* pNow = m_ctrl.doc() ? findStation(m_ctrl.doc()->project, nStationId) : nullptr;
                    const QSignalBlocker blocker(pSpin);
                    pSpin->setValue(pNow ? pNow->nPlcBase : 0);
                }
            });
            pRow->addWidget(pSpin);
            // 20261124 ZJH 工位里有一图多件的拍照位：多件结果区基址
            if (plc::multiAreaWords(station) > 0) {
                pRow->addWidget(new QLabel(QStringLiteral("多件结果区 D"), m_pPlcBases));
                auto* pMulti = named(new QSpinBox(m_pPlcBases), QStringLiteral("plcMultiBase_%1").arg(nStationId),
                                     QStringLiteral("一图多件的件数和每件的坐标写在这块区，缺省在工位基址 + 100；"
                                                    "大小 = 2 + 8 × 最多几件，不能和别的区重叠；改了就生效，可撤销"));
                pMulti->setRange(0, 65000);
                pMulti->setKeyboardTracking(false);
                connect(pMulti, &QSpinBox::valueChanged, this, [this, pMulti, nStationId](int nValue) {
                    if (m_bRefreshing) {
                        return;
                    }
                    QString strErr;
                    if (!m_ctrl.setStationMultiBase(nStationId, nValue, strErr)) {
                        showError(strErr);
                        const Station* pNow = m_ctrl.doc() ? findStation(m_ctrl.doc()->project, nStationId) : nullptr;
                        const QSignalBlocker blocker(pMulti);
                        pMulti->setValue(pNow ? plc::multiAreaBase(*pNow) : 0);
                    }
                });
                pRow->addWidget(pMulti);
            }
            pRow->addStretch(1);
            m_pPlcBasesLayout->addLayout(pRow);
        }
    }
    for (int i = 0; i < listStations.size(); ++i) {
        if (auto* pSpin = m_pPlcBases->findChild<QSpinBox*>(QStringLiteral("plcBase_%1").arg(listStations[i].nId))) {
            pSpin->setValue(listStations[i].nPlcBase);
        }
        if (auto* pMulti =
                m_pPlcBases->findChild<QSpinBox*>(QStringLiteral("plcMultiBase_%1").arg(listStations[i].nId))) {
            pMulti->setValue(plc::multiAreaBase(listStations[i]));
        }
    }
    // 20261124 ZJH 寄存器区重叠：工位区之间、多件结果区和别的区之间都查，说清是哪两块
    QString strOverlap;
    const bool bOverlap = pDoc && !plc::checkPlcAreas(pDoc->project, strOverlap);
    m_pPlcOverlap->setText(strOverlap + QStringLiteral("：把基址差开"));
    m_pPlcOverlap->setVisible(bOverlap);
    // 20261119 ZJH 连通状态：记在当前拍照位的「发送结果」上
    const Shot* pShot = m_ctrl.currentShot();
    const ToolEntry* pSend = sendToolOf(pShot);
    m_pPlcBadge->setText(pSend && m_ctrl.paramsOf(*pSend).boolean(QStringLiteral("tested")) ? QStringLiteral("已测通")
                                                                                            : QStringLiteral("未测试"));
    refreshPlcConn();
    // 20261119 ZJH 当前工位的寄存器表
    const Station* pStation = m_ctrl.currentStation();
    const int nBase = pStation ? pStation->nPlcBase : 0;
    m_pPlcStationLabel->setText(pStation ? QStringLiteral("当前工位：%1（基址 D%2）").arg(pStation->strName).arg(nBase)
                                         : QStringLiteral("还没有工位"));
    const PlcSettings settings = m_ctrl.plcSettings();
    QList<plc::RegisterRow> listRows =
        pStation ? plc::registerPlan(
                       nBase, pShot ? judgedForSend(m_ctrl, *pShot, pSend ? pSend->nId : 0) : QList<JudgedItem>(),
                       settings.nDecimals,
                       pShot && pShot->bCpkToPlc && pShot->strPieces != QStringLiteral("multi"),  // 20261125 ZJH CPK
                       pStation->plcHandshake,
                       pShot && pShot->bPlcRowsCustom ? &pShot->listPlcRows : nullptr)  // 20261125 ZJH 逐行定
                 : QList<plc::RegisterRow>();
    // 20261124 ZJH 工位里有一图多件：接着列多件结果区
    if (pStation) {
        listRows.append(plc::multiRegisterRows(*pStation, settings.nDecimals));
    }
    const QString strDevice =
        settings.strDevice.isEmpty() ? QStringLiteral("D") : settings.strDevice;  // 20261123 ZJH 地址前缀
    m_pPlcTable->setRowCount(static_cast<int>(listRows.size()));
    for (int i = 0; i < listRows.size(); ++i) {
        const plc::RegisterRow& row = listRows[i];
        for (const auto& [nCol, strText] : {std::pair{0, row.strWho}, std::pair{2, row.strMeaning}}) {
            auto* pItem = new QTableWidgetItem(strText);
            pItem->setFlags(pItem->flags() & ~Qt::ItemIsEditable);  // 20261125 ZJH 只有地址那一列能改
            m_pPlcTable->setItem(i, nCol, pItem);
        }
        auto* pAddr = new QTableWidgetItem(QStringLiteral("%1%2").arg(strDevice).arg(row.nAddress));
        pAddr->setData(Qt::UserRole, row.nAddress);      // 20261123 ZJH 实时值按它读
        pAddr->setData(Qt::UserRole + 1, row.strField);  // 20261125 ZJH 握手区的键：有的才能改地址
        if (row.strField.isEmpty()) {
            pAddr->setFlags(pAddr->flags() & ~Qt::ItemIsEditable);
        } else {
            pAddr->setFlags(pAddr->flags() | Qt::ItemIsEditable);
            pAddr->setToolTip(QStringLiteral("双击改地址（写 D 后面的数）；不能和别的项重叠"));
        }
        m_pPlcTable->setItem(i, 1, pAddr);
        if (!m_pPlcTable->item(i, 3)) {
            m_pPlcTable->setItem(i, 3, new QTableWidgetItem());
            m_pPlcTable->item(i, 3)->setFlags(m_pPlcTable->item(i, 3)->flags() & ~Qt::ItemIsEditable);
        }
    }
    // 20261125 ZJH 字序、序列号字数按这个工位的
    if (pStation) {
        if (auto* pOrder = findChild<QComboBox*>(QStringLiteral("plcWordOrder"))) {
            pOrder->setCurrentIndex(pStation->plcHandshake.bHighWordFirst ? 1 : 0);
        }
        if (auto* pSerial = findChild<QSpinBox*>(QStringLiteral("plcSerialWords"))) {
            pSerial->setValue(pStation->plcHandshake.nSerialWords);
        }
    }
    refreshPlcValues();
    // 20261119 ZJH 拍照号对照表：所有工位的所有拍照位
    int nShotRows = 0;
    for (const Station& station : listStations) {
        nShotRows += static_cast<int>(station.listShots.size());
    }
    m_pPlcShots->setRowCount(nShotRows);
    int nRow = 0;
    for (const Station& station : listStations) {
        for (const Shot& shot : station.listShots) {
            m_pPlcShots->setItem(nRow, 0, new QTableWidgetItem(QString::number(shot.nNo)));
            m_pPlcShots->setItem(nRow, 1, new QTableWidgetItem(station.strName));
            m_pPlcShots->setItem(nRow, 2, new QTableWidgetItem(shot.strName));
            ++nRow;
        }
    }
    refreshPlcRows();  // 20261125 ZJH 结果区逐行表
    m_bRefreshing = bWas;
}

// 20261125 ZJH 结果区逐行表：每行的数据项、地址、类型、倍率、有符号、字序做成小控件；冲突的行标红
void SetupView::refreshPlcRows() {
    const bool bWas = m_bRefreshing;
    m_bRefreshing = true;
    const Shot* pShot = m_ctrl.currentShot();
    const Station* pStation = m_ctrl.currentStation();
    const bool bCustom = pShot && pShot->bPlcRowsCustom;
    if (auto* pCustom = findChild<QCheckBox*>(QStringLiteral("plcRowsCustom"))) {
        pCustom->setChecked(bCustom);
        pCustom->setEnabled(pShot && pShot->strPieces != QStringLiteral("multi"));  // 20261125 ZJH 一图多件不发判定项
    }
    m_pPlcRowsBox->setVisible(bCustom);
    const QList<PlcValueRow> listRows = bCustom ? pShot->listPlcRows : QList<PlcValueRow>();
    const int nBase = pStation ? pStation->nPlcBase : 0;
    // 20261125 ZJH 数据项下拉的选项：启用的判定项、它们的 CPK、已就绪、腔体号
    QList<std::pair<QString, QString>> listChoices;
    if (pShot) {
        const ToolEntry* pSend = sendToolOf(pShot);
        for (const JudgedItem& item : judgedForSend(m_ctrl, *pShot, pSend ? pSend->nId : 0)) {
            if (item.bOn) {
                listChoices.append({QStringLiteral("item:%1.%2").arg(item.nToolId).arg(item.strKey), item.strLabel});
            }
            // 20261125 ZJH CPK 只给定了上下限的项（没定的算不出 CPK，评审发现）
            if (item.bOn && item.bHasLimits) {
                listChoices.append({QStringLiteral("cpk:%1.%2").arg(item.nToolId).arg(item.strKey),
                                    QStringLiteral("CPK：%1").arg(item.strLabel)});
            }
        }
    }
    // 20261126 ZJH 码内容：拍照位里每个读码、字符识别工具读到的文字（docs/12 问题 4、第 9 节）
    for (const ToolEntry& tool : pShot ? pShot->listTools : QList<ToolEntry>()) {
        if (tool.strType == QStringLiteral("code") || tool.strType == QStringLiteral("ocr")) {
            listChoices.append(
                {QStringLiteral("code:%1").arg(tool.nId), QStringLiteral("码内容：%1").arg(tool.strName)});
        }
    }
    listChoices.append({QStringLiteral("cpkReady"), QStringLiteral("CPK 已就绪（1 / 0）")});
    listChoices.append({QStringLiteral("cavity"), QStringLiteral("腔体号")});
    const QStringList listWhy = pStation ? plc::rowConflicts(listRows, pStation->plcHandshake) : QStringList();
    // 20261125 ZJH 签名：拍照位、行、下拉选项、冲突、基址都没变就不重建控件（评审发现：原来每次刷新都整张重建，正在改的格子丢焦点）
    QString strSig = QStringLiteral("%1|%2|%3|").arg(pShot ? pShot->nId : 0).arg(bCustom).arg(nBase);
    for (const PlcValueRow& row : listRows) {
        strSig += QStringLiteral("%1,%2,%3,%4,%5,%6,%7;")
                      .arg(row.strSource)
                      .arg(row.nOffset)
                      .arg(row.strType)
                      .arg(row.nDecimals)
                      .arg(row.bSigned)
                      .arg(row.strOrder)
                      .arg(row.nWords);
    }
    for (const auto& [strSource, strLabel] : listChoices) {
        strSig += strSource + QLatin1Char('=') + strLabel + QLatin1Char(';');
    }
    strSig += listWhy.join(QLatin1Char('|'));
    if (strSig == m_strPlcRowsSig) {
        m_bRefreshing = bWas;
        return;
    }
    m_strPlcRowsSig = strSig;
    m_pPlcRows->setRowCount(static_cast<int>(listRows.size()));
    for (int i = 0; i < listRows.size(); ++i) {
        const PlcValueRow& row = listRows[i];
        auto* pSource = new QComboBox(m_pPlcRows);
        pSource->setObjectName(QStringLiteral("plcRowSource_%1").arg(i));
        pSource->setToolTip(QStringLiteral("这一行写什么"));
        for (const auto& [strSource, strLabel] : listChoices) {
            pSource->addItem(strLabel, strSource);
        }
        // 20261125 ZJH 表里的项现在找不到（判定没跑过、工具删了）：照样列出来
        if (pSource->findData(row.strSource) < 0) {
            pSource->addItem(QStringLiteral("（找不到）%1").arg(row.strSource), row.strSource);
        }
        pSource->setCurrentIndex(pSource->findData(row.strSource));
        auto* pAddr = new QSpinBox(m_pPlcRows);
        pAddr->setObjectName(QStringLiteral("plcRowAddr_%1").arg(i));
        pAddr->setToolTip(QStringLiteral("写在哪个地址（D 后面的数）"));
        pAddr->setRange(nBase, nBase + 9999);
        pAddr->setValue(nBase + row.nOffset);
        pAddr->setKeyboardTracking(false);
        auto* pType = new QComboBox(m_pPlcRows);
        pType->setObjectName(QStringLiteral("plcRowType_%1").arg(i));
        pType->setToolTip(QStringLiteral(
            "单字：16 位整数；双字：32 位整数，占两个字；浮点：32 位浮点，占两个字；ASCII：码内容专用，一字两个字符"));
        pType->addItem(QStringLiteral("单字"), QStringLiteral("word"));
        pType->addItem(QStringLiteral("双字"), QStringLiteral("dword"));
        pType->addItem(QStringLiteral("浮点"), QStringLiteral("float"));
        pType->addItem(QStringLiteral("ASCII"), QStringLiteral("ascii"));
        pType->setCurrentIndex(pType->findData(row.strType));
        // 20261126 ZJH 第 4 格：数值行是倍率；码内容（ASCII）行是占几个字
        QWidget* pScaleCell = nullptr;
        if (row.strType == QStringLiteral("ascii")) {
            auto* pWords = new QSpinBox(m_pPlcRows);
            pWords->setObjectName(QStringLiteral("plcRowWords_%1").arg(i));
            pWords->setToolTip(
                QStringLiteral("码内容占几个字（1 ~ 32）：一字两个字符、低字节在前，不足补 0，超长截掉"));
            pWords->setRange(1, 32);
            pWords->setSuffix(QStringLiteral(" 个字"));
            pWords->setValue(row.nWords);
            pWords->setKeyboardTracking(false);
            connect(pWords, &QSpinBox::valueChanged, this, [this] { applyPlcRows(); });
            pScaleCell = pWords;
        } else {
            auto* pScale = new QComboBox(m_pPlcRows);
            pScale->setObjectName(QStringLiteral("plcRowScale_%1").arg(i));
            pScale->setToolTip(QStringLiteral("值乘多少再写（PLC 那边按这个除回去）；CPK 已就绪、腔体号不乘"));
            pScale->addItem(QStringLiteral("按 PLC 设置"), -1);
            for (int nDec = 0; nDec <= 6; ++nDec) {
                pScale->addItem(QStringLiteral("×%1").arg(static_cast<qint64>(std::pow(10, nDec))), nDec);
            }
            pScale->setCurrentIndex(pScale->findData(row.nDecimals));
            connect(pScale, &QComboBox::activated, this, [this] { applyPlcRows(); });
            pScaleCell = pScale;
        }
        auto* pSigned = new QCheckBox(m_pPlcRows);
        pSigned->setObjectName(QStringLiteral("plcRowSigned_%1").arg(i));
        pSigned->setToolTip(QStringLiteral("整数有没有符号（负数要勾）；浮点不看"));
        pSigned->setChecked(row.bSigned);
        auto* pOrder = new QComboBox(m_pPlcRows);
        pOrder->setObjectName(QStringLiteral("plcRowOrder_%1").arg(i));
        pOrder->setToolTip(QStringLiteral("双字、浮点两个字谁在前；“按工位”跟上面工位的字序走"));
        pOrder->addItem(QStringLiteral("按工位"), QString());
        pOrder->addItem(QStringLiteral("低字在前"), QStringLiteral("low"));
        pOrder->addItem(QStringLiteral("高字在前"), QStringLiteral("high"));
        pOrder->setCurrentIndex(std::max(0, pOrder->findData(row.strOrder)));
        m_pPlcRows->setCellWidget(i, 0, pSource);
        m_pPlcRows->setCellWidget(i, 1, pAddr);
        m_pPlcRows->setCellWidget(i, 2, pType);
        m_pPlcRows->setCellWidget(i, 3, pScaleCell);
        m_pPlcRows->setCellWidget(i, 4, pSigned);
        m_pPlcRows->setCellWidget(i, 5, pOrder);
        // 20261125 ZJH 冲突：这一行标红，悬停说和谁重叠
        const QString strWhy = listWhy.value(i);
        for (QWidget* pCell : {static_cast<QWidget*>(pSource), static_cast<QWidget*>(pAddr)}) {
            pCell->setStyleSheet(strWhy.isEmpty() ? QString() : QStringLiteral("background: #5a1e1e; color: #ff8080;"));
            if (!strWhy.isEmpty()) {
                pCell->setToolTip(strWhy);
            }
        }
        pAddr->setProperty("conflict", strWhy);
        // 20261125 ZJH 点格子里的控件：表的当前行跟着变
        for (QWidget* pCell :
             {static_cast<QWidget*>(pSource), static_cast<QWidget*>(pAddr), static_cast<QWidget*>(pType), pScaleCell,
              static_cast<QWidget*>(pSigned), static_cast<QWidget*>(pOrder)}) {
            pCell->setProperty("plcRow", i);
            pCell->installEventFilter(this);
        }
        connect(pSource, &QComboBox::activated, this, [this] { applyPlcRows(); });
        connect(pAddr, &QSpinBox::valueChanged, this, [this] { applyPlcRows(); });
        connect(pType, &QComboBox::activated, this, [this] { applyPlcRows(); });
        connect(pSigned, &QCheckBox::toggled, this, [this] { applyPlcRows(); });
        connect(pOrder, &QComboBox::activated, this, [this] { applyPlcRows(); });
    }
    m_bRefreshing = bWas;
}

// 20261125 ZJH 结果区逐行表改了一格：按表里所有控件重新拼一张表提交（能撤销）
void SetupView::applyPlcRows() {
    if (m_bRefreshing || !m_ctrl.currentShot() || !m_ctrl.currentStation()) {
        return;
    }
    const int nBase = m_ctrl.currentStation()->nPlcBase;  // 20261125 ZJH 表里显示的是绝对地址，存的是相对基址的偏移
    QList<PlcValueRow> listRows;                          // 20261125 ZJH 按表里的控件拼出来的整张表
    // 20261125 ZJH 每一行：6 个格子的控件依次是数据项、地址、类型、倍率、有符号、字序
    for (int i = 0; i < m_pPlcRows->rowCount(); ++i) {
        PlcValueRow row;
        row.strSource =
            qobject_cast<QComboBox*>(m_pPlcRows->cellWidget(i, 0))->currentData().toString();  // 20261125 ZJH 写什么
        row.nOffset =
            qobject_cast<QSpinBox*>(m_pPlcRows->cellWidget(i, 1))->value() - nBase;  // 20261125 ZJH 地址换成偏移
        row.strType =
            qobject_cast<QComboBox*>(m_pPlcRows->cellWidget(i, 2))->currentData().toString();  // 20261125 ZJH 类型
        // 20261126 ZJH 第 4 格：码内容行是字数框，别的是倍率下拉
        if (auto* pWords = qobject_cast<QSpinBox*>(m_pPlcRows->cellWidget(i, 3))) {
            row.nWords = pWords->value();
        } else {
            row.nDecimals =
                qobject_cast<QComboBox*>(m_pPlcRows->cellWidget(i, 3))->currentData().toInt();  // 20261125 ZJH 倍率
        }
        row.bSigned = qobject_cast<QCheckBox*>(m_pPlcRows->cellWidget(i, 4))->isChecked();  // 20261125 ZJH 有无符号
        row.strOrder =
            qobject_cast<QComboBox*>(m_pPlcRows->cellWidget(i, 5))->currentData().toString();  // 20261125 ZJH 字序
        // 20261126 ZJH 数据项换成码内容：类型跟着变 ASCII；换成数值项而类型还是 ASCII：改回双字
        const bool bCode = row.strSource.startsWith(QStringLiteral("code:"));
        if (bCode && row.strType != QStringLiteral("ascii")) {
            row.strType = QStringLiteral("ascii");
        } else if (!bCode && row.strType == QStringLiteral("ascii")) {
            row.strType = QStringLiteral("dword");
        }
        listRows.append(row);
    }
    QString strErr;
    // 20261125 ZJH 连着改合成一步撤销
    if (!m_ctrl.setShotPlcRows(true, listRows, strErr, QStringLiteral("plcRows:%1").arg(m_ctrl.currentShot()->nId))) {
        showError(strErr);
        m_strPlcRowsSig.clear();  // 20261125 ZJH 没改成：强制重建，格子改回原来的值
        refreshPlcPage();
    }
}

// 20261125 ZJH 结果区表格子里的控件得焦点：设当前行
bool SetupView::eventFilter(QObject* pWatched, QEvent* pEvent) {
    // 20261128 ZJH PLC 指令清单那一页能给的宽度变了：一排 4 个放得下就摆 4 个，放不下摆 2 个（待确认 F3）
    if (pEvent->type() == QEvent::Resize && m_pPlcScroll && pWatched == m_pPlcScroll->viewport() && m_pPlcPage) {
        const QMargins margins = m_pPlcPage->layout()->contentsMargins();  // 20261128 ZJH 这一页四周留的白
        const int nAvail = m_pPlcScroll->viewport()->width() - margins.left() - margins.right();
        layoutPlcConn(nAvail >= plcConnWideWidth() ? s_nPlcConnColsWide : s_nPlcConnColsNarrow);
    }
    // 20261126 ZJH 曝光拖动条没有焦点时不吃滚轮：让它往上传给右栏的滚动区
    if (pEvent->type() == QEvent::Wheel && pWatched->objectName() == QStringLiteral("exposureSlider")) {
        auto* pSlider = qobject_cast<QWidget*>(pWatched);
        if (pSlider && !pSlider->hasFocus()) {
            pEvent->ignore();
            return true;
        }
    }
    if ((pEvent->type() == QEvent::FocusIn || pEvent->type() == QEvent::MouseButtonPress) &&
        pWatched->property("plcRow").isValid() && m_pPlcRows) {
        m_pPlcRows->setCurrentCell(pWatched->property("plcRow").toInt(), 0);
    }
    return QWidget::eventFilter(pWatched, pEvent);  // 20261125 ZJH 事件照常往下走
}

// 20261123 ZJH PLC 指令清单页：连接设置那一行（协议、IP、端口、软元件、小数位、各项时间）；改了立即生效、可撤销
// 20261128 ZJH 连接设置的八项按一排 nCols 个重新摆：每项上面一行标签、下面一行控件；和现在一样就不动
void SetupView::layoutPlcConn(int nCols) {
    if (!m_pPlcConn || nCols == m_nPlcConnCols) {
        return;
    }
    m_nPlcConnCols = nCols;
    auto* pGrid = static_cast<QGridLayout*>(m_pPlcConn->layout());
    // 20261128 ZJH 先都摘下来（控件不删，还是这个框的），再按新的列数放回去
    for (const auto& [pLabel, pWidget] : std::as_const(m_listPlcConnCells)) {
        pGrid->removeWidget(pLabel);
        pGrid->removeWidget(pWidget);
    }
    for (int i = 0; i < m_listPlcConnCells.size(); ++i) {
        pGrid->addWidget(m_listPlcConnCells[i].first, (i / nCols) * 2, i % nCols);
        pGrid->addWidget(m_listPlcConnCells[i].second, (i / nCols) * 2 + 1, i % nCols);
    }
    // 20261128 ZJH 一排 2 个时第 3、4 列空着，不能还占着宽度
    for (int nCol = 0; nCol < s_nPlcConnColsWide; ++nCol) {
        pGrid->setColumnStretch(nCol, nCol < nCols ? 1 : 0);
    }
}

int SetupView::plcConnWideWidth() const {
    if (!m_pPlcConn) {
        return 0;  // 20261128 ZJH 还没建
    }
    const auto* pGrid = static_cast<const QGridLayout*>(m_pPlcConn->layout());
    // 20261128 ZJH 一个控件最少占多宽：设了最小宽度按它，没设按它自己要的
    const auto needOf = [](const QWidget* pWidget) {
        return pWidget->minimumWidth() > 0 ? pWidget->minimumWidth() : pWidget->minimumSizeHint().width();
    };
    int nWidth = pGrid->horizontalSpacing() * (s_nPlcConnColsWide - 1);  // 20261128 ZJH 列之间的空
    for (int nCol = 0; nCol < s_nPlcConnColsWide; ++nCol) {
        int nColWidth = 0;  // 20261128 ZJH 这一列最宽的那项
        for (int i = nCol; i < m_listPlcConnCells.size(); i += s_nPlcConnColsWide) {
            nColWidth =
                std::max({nColWidth, needOf(m_listPlcConnCells[i].first), needOf(m_listPlcConnCells[i].second)});
        }
        nWidth += nColWidth;
    }
    return nWidth;  // 20261128 ZJH 一排 4 个最少要这么宽
}

QWidget* SetupView::buildPlcConn(QWidget* pParent) {
    auto* pBox = new QWidget(pParent);
    auto* pGrid = new QGridLayout(pBox);
    pGrid->setContentsMargins(0, 0, 0, 0);
    auto* pKind = named(new QComboBox(pBox), QStringLiteral("plcKind"),
                        QStringLiteral("和 PLC 用什么协议通讯；没有 PLC 时选“进程内假 PLC”，能在本页手动发指令自检"));
    for (const QString& strKind : plc_kind::all()) {
        PlcSettings settings;
        settings.strKind = strKind;
        pKind->addItem(settings.kindText(), strKind);
    }
    auto* pHost = named(new QLineEdit(pBox), QStringLiteral("plcHost"), QStringLiteral("PLC 的 IP，例如 192.168.0.10"));
    auto* pPort = named(new QSpinBox(pBox), QStringLiteral("plcPort"),
                        QStringLiteral("PLC 上给视觉开的端口（三菱一般在 GX Works 里设，基恩士上位链路缺省 8501）"));
    pPort->setRange(0, 65535);
    auto* pDevice = named(new QComboBox(pBox), QStringLiteral("plcDevice"),
                          QStringLiteral("寄存器用哪种软元件（三菱 D、基恩士 DM 最常用）"));
    auto* pDecimals =
        named(new QSpinBox(pBox), QStringLiteral("plcDecimals"),
              QStringLiteral("数值发给 PLC 前乘 10 的几次方取整（3 就是 ×1000）；PLC 那边要按这个倍率除回去"));
    pDecimals->setRange(0, 6);
    auto* pTimeout = named(new QSpinBox(pBox), QStringLiteral("plcTimeout"),
                           QStringLiteral("每次读写 PLC 最多等多久（毫秒），等不到就算断开、每秒重连"));
    pTimeout->setRange(50, 10000);
    auto* pPoll =
        named(new QSpinBox(pBox), QStringLiteral("plcPoll"), QStringLiteral("多久看一次 PLC 有没有发指令（毫秒）"));
    pPoll->setRange(1, 1000);
    auto* pAck = named(new QSpinBox(pBox), QStringLiteral("plcAck"),
                       QStringLiteral("结果写好后等 PLC 取走（清视觉触发）最多多久（毫秒），等不到报警"));
    pAck->setRange(100, 60000);
    // 20261123 ZJH 一行标签一行控件
    const QList<std::pair<QString, QWidget*>> listCells{
        {QStringLiteral("协议"), pKind},       {QStringLiteral("IP"), pHost},
        {QStringLiteral("端口"), pPort},       {QStringLiteral("软元件"), pDevice},
        {QStringLiteral("小数位"), pDecimals}, {QStringLiteral("读写超时 ms"), pTimeout},
        {QStringLiteral("轮询 ms"), pPoll},    {QStringLiteral("等取走 ms"), pAck}};
    m_listPlcConnCells.clear();
    for (const auto& [strLabel, pWidget] : listCells) {
        auto* pLabel = new QLabel(strLabel, pBox);
        pLabel->setToolTip(pWidget->toolTip());
        m_listPlcConnCells.append({pLabel, pWidget});
    }
    m_nPlcConnCols = 0;  // 20261128 ZJH 还没摆过：下面这一句一定摆
    layoutPlcConn(s_nPlcConnColsWide);
    connect(pKind, &QComboBox::activated, this, [this] { applyPlcConn(); });
    connect(pDevice, &QComboBox::activated, this, [this] { applyPlcConn(); });
    connect(pHost, &QLineEdit::editingFinished, this, [this] { applyPlcConn(); });
    for (QSpinBox* pSpin : {pPort, pDecimals, pTimeout, pPoll, pAck}) {
        pSpin->setKeyboardTracking(false);
        connect(pSpin, &QSpinBox::valueChanged, this, [this] { applyPlcConn(); });
    }
    return pBox;
}

// 20261123 ZJH 连接设置：照方案刷新值，按协议显示该有的项；状态一句话
void SetupView::refreshPlcConn() {
    const bool bWas = m_bRefreshing;
    m_bRefreshing = true;
    const PlcSettings settings = m_ctrl.plcSettings();
    auto* pKind = m_pPlcConn->findChild<QComboBox*>(QStringLiteral("plcKind"));
    pKind->setCurrentIndex(std::max(0, pKind->findData(settings.strKind)));
    auto* pHost = m_pPlcConn->findChild<QLineEdit*>(QStringLiteral("plcHost"));
    // 20261123 ZJH 正在输入时不覆盖
    if (!pHost->hasFocus() && pHost->text() != settings.strHost) {
        pHost->setText(settings.strHost);
    }
    auto* pDevice = m_pPlcConn->findChild<QComboBox*>(QStringLiteral("plcDevice"));
    const QStringList listDevices = plc_kind::devicesOf(settings.strKind);
    // 20261123 ZJH 软元件列表跟着协议换
    if (pDevice->count() != listDevices.size() ||
        (pDevice->count() > 0 && pDevice->itemData(0) != listDevices.value(0))) {
        pDevice->clear();
        for (const QString& strDevice : listDevices) {
            pDevice->addItem(strDevice, strDevice);
        }
    }
    pDevice->setCurrentIndex(std::max(0, pDevice->findData(settings.strDevice)));
    m_pPlcConn->findChild<QSpinBox*>(QStringLiteral("plcPort"))->setValue(settings.nPort);
    m_pPlcConn->findChild<QSpinBox*>(QStringLiteral("plcDecimals"))->setValue(settings.nDecimals);
    m_pPlcConn->findChild<QSpinBox*>(QStringLiteral("plcTimeout"))->setValue(settings.nTimeoutMs);
    m_pPlcConn->findChild<QSpinBox*>(QStringLiteral("plcPoll"))->setValue(settings.nPollMs);
    m_pPlcConn->findChild<QSpinBox*>(QStringLiteral("plcAck"))->setValue(settings.nAckTimeoutMs);
    // 20261123 ZJH 真 PLC 才有 IP、端口、软元件；没设 PLC 时其余也不用填
    for (const QString& strObj : {QStringLiteral("plcHost"), QStringLiteral("plcPort"), QStringLiteral("plcDevice")}) {
        m_pPlcConn->findChild<QWidget*>(strObj)->setEnabled(settings.isNetwork());
    }
    for (const QString& strObj : {QStringLiteral("plcDecimals"), QStringLiteral("plcTimeout"),
                                  QStringLiteral("plcPoll"), QStringLiteral("plcAck")}) {
        m_pPlcConn->findChild<QWidget*>(strObj)->setEnabled(settings.isEnabled());
    }
    // 20261123 ZJH 状态：连上绿、断开红、没设灰
    const AppController::PlcState eState = m_ctrl.plcState();
    m_pPlcState->setText(m_ctrl.plcStatusText());
    m_pPlcState->setStyleSheet(eState == AppController::PlcState::Connected
                                   ? QStringLiteral("color: #3ccf6e;")
                                   : (eState == AppController::PlcState::Disconnected
                                          ? QStringLiteral("color: #ff5c5c;")
                                          : QStringLiteral("color: #9aa3ad;")));
    // 20261123 ZJH 生产中不能手动发指令、写寄存器
    for (const QString& strObj : {QStringLiteral("btnPlcSend"), QStringLiteral("btnPlcWrite")}) {
        if (auto* pButton = m_pPlcPage->findChild<QPushButton*>(strObj)) {
            pButton->setEnabled(!m_ctrl.running());
        }
    }
    m_bRefreshing = bWas;
}

// 20261123 ZJH 连接设置改了：读控件，提交（进撤销）
void SetupView::applyPlcConn() {
    // 20261123 ZJH 刷新中改的值不算
    if (m_bRefreshing) {
        return;
    }
    PlcSettings settings = m_ctrl.plcSettings();
    const QString strKindBefore = settings.strKind;
    settings.strKind = m_pPlcConn->findChild<QComboBox*>(QStringLiteral("plcKind"))->currentData().toString();
    settings.strHost = m_pPlcConn->findChild<QLineEdit*>(QStringLiteral("plcHost"))->text().trimmed();
    settings.nPort = m_pPlcConn->findChild<QSpinBox*>(QStringLiteral("plcPort"))->value();
    settings.strDevice = m_pPlcConn->findChild<QComboBox*>(QStringLiteral("plcDevice"))->currentData().toString();
    settings.nDecimals = m_pPlcConn->findChild<QSpinBox*>(QStringLiteral("plcDecimals"))->value();
    settings.nTimeoutMs = m_pPlcConn->findChild<QSpinBox*>(QStringLiteral("plcTimeout"))->value();
    settings.nPollMs = m_pPlcConn->findChild<QSpinBox*>(QStringLiteral("plcPoll"))->value();
    settings.nAckTimeoutMs = m_pPlcConn->findChild<QSpinBox*>(QStringLiteral("plcAck"))->value();
    // 20261123 ZJH 换了协议：软元件用新协议的缺省；基恩士缺省端口 8501
    if (settings.strKind != strKindBefore) {
        settings.strDevice = plc_kind::devicesOf(settings.strKind).value(0);
        if (settings.strKind == QStringLiteral("kvlink") && settings.nPort == 0) {
            settings.nPort = 8501;
        }
    }
    // 20261123 ZJH 没变
    if (settings == m_ctrl.plcSettings()) {
        return;
    }
    QString strErr;
    // 20261123 ZJH 改不了：说原因，控件改回
    if (!m_ctrl.setPlcSettings(settings, strErr)) {
        showError(strErr);
        refreshPlcConn();
    }
}

// 20261123 ZJH 手动发指令、寄存器读写
QWidget* SetupView::buildPlcManual(QWidget* pParent) {
    auto* pBox = new QWidget(pParent);
    auto* pLayout = new QVBoxLayout(pBox);
    pLayout->setContentsMargins(0, 0, 0, 0);
    // 20261123 ZJH 手动发指令：视觉扮演 PLC 走一遍握手
    auto* pRowCmd = new QHBoxLayout();
    pRowCmd->addWidget(new QLabel(QStringLiteral("手动发指令"), pBox));
    auto* pCmd = named(new QComboBox(pBox), QStringLiteral("plcManualCmd"),
                       QStringLiteral("发哪条指令（给当前工位）；没有 PLC 程序时用它自检握手"));
    pCmd->addItem(QStringLiteral("检测"), plc::s_nCmdDetect);
    pCmd->addItem(QStringLiteral("一起拍"), plc::s_nCmdDetectGroup);  // 20261127 ZJH docs/11 第 11 节
    pCmd->addItem(QStringLiteral("换品种"), plc::s_nCmdSwitchRecipe);
    pCmd->addItem(QStringLiteral("查当前品种"), plc::s_nCmdQueryRecipe);
    pCmd->addItem(QStringLiteral("复位"), plc::s_nCmdReset);
    auto* pParam = named(new QSpinBox(pBox), QStringLiteral("plcManualParam"),
                         QStringLiteral("参数 1：检测填拍照号，一起拍按位选拍照号（拍 1、2、3、4 号填 15），"
                                        "换品种填品种号，别的不用填"));
    pParam->setRange(0, 999999);
    pParam->setValue(1);
    auto* pSend =
        named(new QPushButton(QStringLiteral("发送"), pBox), QStringLiteral("btnPlcSend"),
              QStringLiteral("视觉自己当一回 PLC：写参数和指令码、置触发，等视觉回结果，显示回显、结果码和用时；"
                             "生产中不能发"));
    m_pPlcManualResult = named(new QLabel(pBox), QStringLiteral("plcManualResult"),
                               QStringLiteral("上一次手动发指令的结果：回显、结果码（1 OK、2 NG、负数失败）、用时"));
    m_pPlcManualResult->setWordWrap(true);
    connect(pSend, &QPushButton::clicked, this, [this, pCmd, pParam] {
        const Station* pStation = m_ctrl.currentStation();
        QString strErr;
        QPointer<QLabel> pResult = m_pPlcManualResult;
        m_pPlcManualResult->setText(QStringLiteral("发送中…"));
        // 20261123 ZJH 发不出去：说原因
        if (!pStation || !m_ctrl.sendPlcCommandAsPlc(
                             pStation->nId, pCmd->currentData().toInt(), pParam->value(),
                             [pResult](bool bOk, const QString& strText) {
                                 if (pResult) {
                                     pResult->setText(strText);
                                     pResult->setStyleSheet(bOk ? QString() : QStringLiteral("color: #ff5c5c;"));
                                 }
                             },
                             strErr)) {
            m_pPlcManualResult->setText(QString());
            showError(pStation ? strErr : QStringLiteral("还没有工位"));
        }
    });
    pRowCmd->addWidget(pCmd);
    pRowCmd->addWidget(pParam);
    pRowCmd->addWidget(pSend);
    pRowCmd->addWidget(m_pPlcManualResult, 1);
    pLayout->addLayout(pRowCmd);
    // 20261123 ZJH 寄存器读写：不是方案的修改，不进撤销；生产中不能写
    auto* pRowRw = new QHBoxLayout();
    pRowRw->addWidget(new QLabel(QStringLiteral("寄存器"), pBox));
    auto* pAddr = named(new QSpinBox(pBox), QStringLiteral("plcRwAddr"), QStringLiteral("读写哪个地址"));
    pAddr->setRange(0, 65535);
    auto* pType = named(new QComboBox(pBox), QStringLiteral("plcRwType"),
                        QStringLiteral("按 16 位、32 位（两个字，低字在前），还是按小数位换算后的数读写"));
    pType->addItem(QStringLiteral("16 位"), 16);
    pType->addItem(QStringLiteral("32 位"), 32);
    pType->addItem(QStringLiteral("按小数位换算"), 0);
    auto* pValue =
        named(new QLineEdit(pBox), QStringLiteral("plcRwValue"), QStringLiteral("要写的数；读出来的数也显示在这里"));
    auto* pRead = named(new QPushButton(QStringLiteral("读"), pBox), QStringLiteral("btnPlcRead"),
                        QStringLiteral("从 PLC 读这个地址"));
    auto* pWrite = named(new QPushButton(QStringLiteral("写"), pBox), QStringLiteral("btnPlcWrite"),
                         QStringLiteral("把数写进 PLC 的这个地址（不是方案的修改，不能撤销）；生产中不能写"));
    m_pPlcRwResult = named(new QLabel(pBox), QStringLiteral("plcRwResult"), QStringLiteral("上一次读写的结果"));
    connect(pRead, &QPushButton::clicked, this, [this, pAddr, pType, pValue] {
        const int nType = pType->currentData().toInt();
        QList<quint16> listWords;
        QString strErr;
        // 20261123 ZJH 读不了
        if (!m_ctrl.readPlcWords(pAddr->value(), nType == 16 ? 1 : 2, listWords, strErr)) {
            m_pPlcRwResult->setText(QStringLiteral("读失败：%1").arg(strErr));
            return;
        }
        const qint32 nValue = nType == 16 ? static_cast<qint16>(listWords.value(0))
                                          : plc::joinWords(listWords.value(0), listWords.value(1));
        pValue->setText(nType == 0 ? num(nValue / std::pow(10.0, m_ctrl.plcSettings().nDecimals))
                                   : QString::number(nValue));
        m_pPlcRwResult->setText(QStringLiteral("读到了"));
    });
    connect(pWrite, &QPushButton::clicked, this, [this, pAddr, pType, pValue] {
        const int nType = pType->currentData().toInt();
        bool bOk = false;
        const double dValue = pValue->text().trimmed().toDouble(&bOk);
        // 20261123 ZJH 不是数
        if (!bOk) {
            showError(QStringLiteral("要写的“%1”不是数").arg(pValue->text()));
            return;
        }
        const qint32 nValue = nType == 0 ? plc::scaledValue(dValue, m_ctrl.plcSettings().nDecimals)
                                         : static_cast<qint32>(std::lround(dValue));
        // 20261123 ZJH 16 位放不下
        if (nType == 16 && (nValue < -32768 || nValue > 65535)) {
            showError(QStringLiteral("16 位只能写 -32768 ~ 65535"));
            return;
        }
        const QList<quint16> listWords = nType == 16 ? QList<quint16>{static_cast<quint16>(nValue)}
                                                     : QList<quint16>{plc::lowWord(nValue), plc::highWord(nValue)};
        QString strErr;
        // 20261123 ZJH 写不了
        if (!m_ctrl.writePlcWords(pAddr->value(), listWords, strErr)) {
            showError(strErr);
            return;
        }
        m_pPlcRwResult->setText(QStringLiteral("写好了"));
        refreshPlcValues();
    });
    pRowRw->addWidget(pAddr);
    pRowRw->addWidget(pType);
    pRowRw->addWidget(pValue);
    pRowRw->addWidget(pRead);
    pRowRw->addWidget(pWrite);
    pRowRw->addWidget(m_pPlcRwResult, 1);
    pLayout->addLayout(pRowRw);
    return pBox;
}

// 20261123 ZJH 寄存器表的实时值：读当前工位的 100 个字
void SetupView::refreshPlcValues() {
    const Station* pStation = m_ctrl.currentStation();
    // 20261123 ZJH 没工位、表是空的
    if (!pStation || m_pPlcTable->rowCount() == 0) {
        return;
    }
    const int nBase = pStation->nPlcBase;
    QList<quint16> listWords;
    QString strErr;
    const PlcHandshake& hs = pStation->plcHandshake;  // 20261125 ZJH 这个工位的布局
    const bool bRead = m_ctrl.readPlcWords(nBase, plc::stationAreaWords(hs), listWords, strErr);
    const double dScale = std::pow(10.0, m_ctrl.plcSettings().nDecimals);  // 20261123 ZJH 数值的倍率
    for (int i = 0; i < m_pPlcTable->rowCount(); ++i) {
        QTableWidgetItem* pAddr = m_pPlcTable->item(i, 1);
        QTableWidgetItem* pValue = m_pPlcTable->item(i, 3);
        if (!pAddr || !pValue) {
            continue;
        }
        // 20261123 ZJH 读不了：一律“—”，悬停看原因
        if (!bRead) {
            pValue->setText(QStringLiteral("—"));
            pValue->setToolTip(strErr);
            continue;
        }
        const int nOffset = pAddr->data(Qt::UserRole).toInt() - nBase;  // 20261123 ZJH 相对基址
        const bool bValues =
            nOffset >= hs.nValues && nOffset < hs.nValues + 2 * plc::s_nMaxValues;  // 20261125 ZJH 测量值区
        const bool bDword = nOffset == hs.nParam1 || nOffset == hs.nParam2 || nOffset == hs.nReplyData ||
                            bValues;  // 20261123 ZJH 双字的项
        const qint32 nValue =
            bDword ? plc::joinDword(listWords.value(nOffset), listWords.value(nOffset + 1), hs.bHighWordFirst)
                   : static_cast<qint16>(listWords.value(nOffset));
        // 20261125 ZJH 序列号那一行显示成字
        if (nOffset == hs.nSerial) {
            pValue->setText(plc::decodeAsciiWords(listWords, nOffset, hs.nSerialWords));
            pValue->setToolTip(QString());
            continue;
        }
        pValue->setText(bValues ? QStringLiteral("%1（%2）").arg(nValue).arg(num(nValue / dScale))
                                : QString::number(nValue));
        pValue->setToolTip(QString());
    }
}

// 20261123 ZJH 拍照位设置里的存图（这个拍照位）和存储（整个方案）
void SetupView::buildSavePanel() {
    m_pRightLayout->addWidget(named(new QLabel(QStringLiteral("存图（这个拍照位）"), m_pRightContent),
                                    QStringLiteral("saveTitle"),
                                    QStringLiteral("生产时这个拍照位的原图存不存、存哪些")));
    auto* pRow = new QHBoxLayout();
    auto* pMode = named(new QComboBox(m_pRightContent), QStringLiteral("saveMode"),
                        QStringLiteral("不存 / 全部 / 只存 OK / 只存 NG / 抽样；存成无损 png"));
    pMode->addItem(QStringLiteral("不存"), QStringLiteral("none"));
    pMode->addItem(QStringLiteral("全部"), QStringLiteral("all"));
    pMode->addItem(QStringLiteral("只存 OK"), QStringLiteral("ok"));
    pMode->addItem(QStringLiteral("只存 NG"), QStringLiteral("ng"));
    pMode->addItem(QStringLiteral("抽样"), QStringLiteral("sample"));
    auto* pEvery =
        named(new QSpinBox(m_pRightContent), QStringLiteral("saveEvery"), QStringLiteral("抽样：每几张存 1 张"));
    pEvery->setRange(1, 100000);
    pEvery->setPrefix(QStringLiteral("每 "));
    pEvery->setSuffix(QStringLiteral(" 张存 1 张"));
    pEvery->setKeyboardTracking(false);
    auto* pNgAll = named(new QCheckBox(QStringLiteral("NG 全存"), m_pRightContent), QStringLiteral("saveNgAll"),
                         QStringLiteral("抽样时 NG 的另外全存"));
    // 20261123 ZJH 再存一张画了结果的图（jpg）：给人翻看用，原图照样存 png
    auto* pJpg = named(
        new QCheckBox(QStringLiteral("再存一张画了结果的图（jpg）"), m_pRightContent), QStringLiteral("saveResultJpg"),
        QStringLiteral("存原图的同时，再存一张把找到的东西和 OK / NG 画在图上的 jpg（文件名后加“_结果”），"
                       "翻看方便；原图照样存无损 png"));
    auto apply = [this, pMode, pEvery, pNgAll, pJpg] {
        // 20261123 ZJH 刷新中改的值不算
        if (m_bRefreshing) {
            return;
        }
        QString strErr;
        if (!m_ctrl.setShotSave(
                {pMode->currentData().toString(), pEvery->value(), pNgAll->isChecked(), pJpg->isChecked()}, strErr)) {
            showError(strErr);
            updateSavePanelValues();
        }
    };
    connect(pMode, &QComboBox::activated, this, apply);
    connect(pEvery, &QSpinBox::valueChanged, this, apply);
    connect(pNgAll, &QCheckBox::toggled, this, apply);
    connect(pJpg, &QCheckBox::toggled, this, apply);
    pRow->addWidget(pMode);
    pRow->addWidget(pEvery);
    pRow->addWidget(pNgAll);
    pRow->addStretch(1);
    m_pRightLayout->addLayout(pRow);
    m_pRightLayout->addWidget(pJpg);
    // 20261124 ZJH 整个方案：开机自动开始生产
    auto* pAuto = named(new QCheckBox(QStringLiteral("开机后自动开始生产（整个方案）"), m_pRightContent),
                        QStringLiteral("autoStart"),
                        QStringLiteral("工控机断电重启后，软件打开这个方案就自己开始生产、等 PLC 的指令；"
                                       "打开时有报警（文件坏了用了备份、相机开不了等）不自动开，等人看过再点〔开始〕"));
    connect(pAuto, &QCheckBox::toggled, this, [this](bool bOn) {
        if (m_bRefreshing) {
            return;
        }
        QString strErr;
        if (!m_ctrl.setAutoStart(bOn, strErr)) {
            showError(strErr);
            updateSavePanelValues();
        }
    });
    m_pRightLayout->addWidget(pAuto);
    // 20261123 ZJH 整个方案：存图根、磁盘下限、保留天数
    m_pRightLayout->addWidget(named(new QLabel(QStringLiteral("存图和记录（整个方案）"), m_pRightContent),
                                    QStringLiteral("storageTitle"),
                                    QStringLiteral("图存哪、盘快满时怎么办、图和记录留几天")));
    auto* pRootRow = new QHBoxLayout();
    auto* pRoot =
        named(new QLineEdit(m_pRightContent), QStringLiteral("storageRoot"),
              QStringLiteral("图存在哪个目录下（下面按日期 / 工位 / 拍照位分）；空着就存在数据目录的 images 里"));
    auto* pPick = named(new QPushButton(QStringLiteral("选…"), m_pRightContent), QStringLiteral("btnStorageRoot"),
                        QStringLiteral("选存图的目录"));
    pRootRow->addWidget(pRoot, 1);
    pRootRow->addWidget(pPick);
    m_pRightLayout->addLayout(pRootRow);
    auto* pMinFree = named(new QSpinBox(m_pRightContent), QStringLiteral("storageMinFree"),
                           QStringLiteral("存图的盘剩余低于这么多 GB 时，从最旧的日期删起（当天的不删），并报警"));
    pMinFree->setRange(0, 100000);
    auto* pKeep = named(new QSpinBox(m_pRightContent), QStringLiteral("storageKeepDays"),
                        QStringLiteral("图留几天，过了整天删掉"));
    pKeep->setRange(1, 3650);
    auto* pRecord = named(new QSpinBox(m_pRightContent), QStringLiteral("storageRecordDays"),
                          QStringLiteral("记录库里的记录留几天"));
    pRecord->setRange(1, 3650);
    // 20261123 ZJH 一项一行：左边名字，右边数
    const QList<std::pair<QString, QSpinBox*>> listRows{{QStringLiteral("盘剩多少 GB 删旧图"), pMinFree},
                                                        {QStringLiteral("图留几天"), pKeep},
                                                        {QStringLiteral("记录留几天"), pRecord}};
    for (const auto& [strLabel, pSpin] : listRows) {
        pSpin->setKeyboardTracking(false);
        auto* pRowDays = new QHBoxLayout();
        auto* pLabel = new QLabel(strLabel, m_pRightContent);
        pLabel->setToolTip(pSpin->toolTip());
        pRowDays->addWidget(pLabel, 1);
        pRowDays->addWidget(pSpin, 1);
        m_pRightLayout->addLayout(pRowDays);
    }
    auto applyStorage = [this, pRoot, pMinFree, pKeep, pRecord] {
        // 20261123 ZJH 刷新中改的值不算
        if (m_bRefreshing || !m_ctrl.doc()) {
            return;
        }
        const StorageSetting setting{pRoot->text().trimmed(), pMinFree->value(), pKeep->value(), pRecord->value()};
        // 20261123 ZJH 没变
        if (setting == m_ctrl.doc()->project.storage) {
            return;
        }
        QString strErr;
        if (!m_ctrl.setStorage(setting, strErr)) {
            showError(strErr);
            updateSavePanelValues();
        }
    };
    connect(pRoot, &QLineEdit::editingFinished, this, applyStorage);
    for (QSpinBox* pSpin : {pMinFree, pKeep, pRecord}) {
        connect(pSpin, &QSpinBox::valueChanged, this, applyStorage);
    }
    connect(pPick, &QPushButton::clicked, this, [this, pRoot, applyStorage] {
        const QString strStart = m_ctrl.imageRoot();
        const QString strPath = m_fnPickPath
                                    ? m_fnPickPath(true, strStart)
                                    : QFileDialog::getExistingDirectory(this, QStringLiteral("选存图的目录"), strStart);
        // 20261123 ZJH 没选
        if (strPath.isEmpty()) {
            return;
        }
        pRoot->setText(QDir::fromNativeSeparators(strPath));
        applyStorage();
    });
}

// 20261123 ZJH 存图、存储的值
void SetupView::updateSavePanelValues() {
    const Shot* pShot = m_ctrl.currentShot();
    const Document* pDoc = m_ctrl.doc();
    auto* pMode = m_pRightContent->findChild<QComboBox*>(QStringLiteral("saveMode"));
    // 20261123 ZJH 面板没建
    if (!pShot || !pDoc || !pMode) {
        return;
    }
    // 20261124 ZJH 整个方案的存储、开机自动开始：管理员才能改，别人标灰并说明
    const bool bAdmin = m_ctrl.level() >= UserLevel::Admin;
    for (const char* pszName :
         {"autoStart", "storageRoot", "btnStorageRoot", "storageMinFree", "storageKeepDays", "storageRecordDays"}) {
        if (QWidget* pWidget = m_pRightContent->findChild<QWidget*>(QLatin1String(pszName))) {
            pWidget->setEnabled(bAdmin);
        }
    }
    // 20261124 ZJH 开机自动开始生产的勾
    if (auto* pAuto = m_pRightContent->findChild<QCheckBox*>(QStringLiteral("autoStart"))) {
        const QSignalBlocker blocker(pAuto);
        pAuto->setChecked(pDoc->project.bAutoStart);
    }
    const bool bWas = m_bRefreshing;
    m_bRefreshing = true;
    pMode->setCurrentIndex(std::max(0, pMode->findData(pShot->save.strMode)));
    auto* pEvery = m_pRightContent->findChild<QSpinBox*>(QStringLiteral("saveEvery"));
    auto* pNgAll = m_pRightContent->findChild<QCheckBox*>(QStringLiteral("saveNgAll"));
    pEvery->setValue(pShot->save.nEvery);
    pNgAll->setChecked(pShot->save.bNgAll);
    pEvery->setVisible(pShot->save.strMode == QStringLiteral("sample"));  // 20261123 ZJH 抽样才有
    pNgAll->setVisible(pShot->save.strMode == QStringLiteral("sample"));
    auto* pJpg = m_pRightContent->findChild<QCheckBox*>(QStringLiteral("saveResultJpg"));
    pJpg->setChecked(pShot->save.bResultJpg);
    pJpg->setVisible(pShot->save.strMode != QStringLiteral("none"));  // 20261123 ZJH 不存图时没意义
    auto* pRoot = m_pRightContent->findChild<QLineEdit*>(QStringLiteral("storageRoot"));
    if (!pRoot->hasFocus()) {
        pRoot->setText(pDoc->project.storage.strImageRoot);
    }
    pRoot->setPlaceholderText(QDir::toNativeSeparators(m_ctrl.imageRoot()));
    m_pRightContent->findChild<QSpinBox*>(QStringLiteral("storageMinFree"))->setValue(pDoc->project.storage.nMinFreeGb);
    m_pRightContent->findChild<QSpinBox*>(QStringLiteral("storageKeepDays"))->setValue(pDoc->project.storage.nKeepDays);
    m_pRightContent->findChild<QSpinBox*>(QStringLiteral("storageRecordDays"))
        ->setValue(pDoc->project.storage.nRecordKeepDays);
    m_bRefreshing = bWas;
}

// 20261123 ZJH 图像源下拉里选了海康：换这台相机（种类、序列号）、重新找、或者只是说明
void SetupView::applyCameraChoice(const QString& strData) {
    // 20261123 ZJH 重新找：重建右栏（重新枚举）
    if (strData == QStringLiteral("hik:rescan")) {
        QString strIgnored;
        m_ctrl.hikDevices(strIgnored, true);
        m_nPanelToolId = -1;
        refreshRight();
        return;
    }
    // 20261123 ZJH 说明项（没装运行库、没找到相机）
    if (strData == QStringLiteral("hik:none")) {
        updateToolPanelValues();
        return;
    }
    const int nCameraId = m_ctrl.currentCameraId();  // 20261125 ZJH 这个图像源取图的相机（分段时是本段的）
    const Camera* pCamera = nullptr;                 // 20261123 ZJH 这个拍照位实际取图的相机
    for (const Camera& camera : m_ctrl.doc()->project.listCameras) {
        if (nCameraId > 0 && camera.nId == nCameraId) {
            pCamera = &camera;
        }
    }
    // 20261123 ZJH 没相机
    if (!pCamera) {
        showError(QStringLiteral("这个拍照位没有设相机"));
        return;
    }
    Camera cfg = *pCamera;
    cfg.strKind = QStringLiteral("hik");
    cfg.strSource = strData.mid(4);
    QString strErr;
    // 20261123 ZJH 换不了
    if (!m_ctrl.setCameraConfig(cfg.nId, cfg, strErr)) {
        showError(strErr);
        updateToolPanelValues();
    }
}

// 20261123 ZJH 图像源里改了触发方式、输入线、沿；20261125 ZJH 还有像素当量
void SetupView::applyTriggerChoice() {
    // 20261123 ZJH 刷新中改的值不算
    if (m_bRefreshing) {
        return;
    }
    const int nCameraId = m_ctrl.currentCameraId();  // 20261125 ZJH 这个图像源取图的相机（分段时是本段的）
    for (const Camera& camera : m_ctrl.doc()->project.listCameras) {
        if (nCameraId <= 0 || camera.nId != nCameraId) {
            continue;
        }
        Camera cfg = camera;
        cfg.strTrigger =
            m_pRightContent->findChild<QComboBox*>(QStringLiteral("cameraTrigger"))->currentData().toString();
        cfg.strLine = m_pRightContent->findChild<QComboBox*>(QStringLiteral("cameraLine"))->currentData().toString();
        cfg.strEdge = m_pRightContent->findChild<QComboBox*>(QStringLiteral("cameraEdge"))->currentData().toString();
        cfg.nGrabTimeoutMs = m_pRightContent->findChild<QSpinBox*>(QStringLiteral("cameraGrabTimeout"))->value();
        cfg.strOrient =
            m_pRightContent->findChild<QComboBox*>(QStringLiteral("cameraOrient"))->currentData().toString();
        // 20261125 ZJH 像素当量
        // 20261126 ZJH 格子只显示 6 位小数：显示的就是现在这个数四舍五入的样子时，说明人没改，留着原来的数
        // （标定板标出来的数位数多，不能因为改了一下触发方式就被截短，还多出一步撤销）
        const auto spinValue = [this](const QString& strObj, double dNow) {
            const auto* pSpin = m_pRightContent->findChild<QDoubleSpinBox*>(strObj);
            const double dScale = std::pow(10.0, pSpin->decimals());
            return std::round(dNow * dScale) / dScale == pSpin->value() ? dNow : pSpin->value();
        };
        cfg.dMmPerPxX = spinValue(QStringLiteral("cameraMmX"), camera.dMmPerPxX);
        cfg.dMmPerPxY = spinValue(QStringLiteral("cameraMmY"), camera.dMmPerPxY);
        // 20261125 ZJH 只填了一个方向：另一个照抄（像素多半是方的；不一样再改）
        if (cfg.dMmPerPxX > 0 && cfg.dMmPerPxY <= 0) {
            cfg.dMmPerPxY = cfg.dMmPerPxX;
        } else if (cfg.dMmPerPxY > 0 && cfg.dMmPerPxX <= 0) {
            cfg.dMmPerPxX = cfg.dMmPerPxY;
        }
        // 20261123 ZJH 没变
        if (cfg == camera) {
            return;
        }
        QString strErr;
        if (!m_ctrl.setCameraConfig(cfg.nId, cfg, strErr)) {
            showError(strErr);
            updateToolPanelValues();
        }
        return;
    }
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
    m_pRightScroll->setFixedWidth(s_nRightMinWidth);  // 20261120 ZJH 窗口出来后按宽度再调（resizeEvent）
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

// 20261119 ZJH 图像源：选一张本地图片或一个图片文件夹，换成它并抓一帧
void SetupView::pickCameraSource(bool bFolder) {
    // 20261119 ZJH 实际取图的相机；20261125 ZJH 分段时是本段的
    const QList<int> listIds = m_ctrl.currentCameraId() > 0 ? QList<int>{m_ctrl.currentCameraId()} : QList<int>();
    // 20261119 ZJH 没设相机
    if (listIds.isEmpty()) {
        showError(QStringLiteral("这个拍照位没有设相机"));
        updateToolPanelValues();
        return;
    }
    QString strStartDir;  // 20261119 ZJH 从当前来源所在的目录开始选
    for (const Camera& camera : m_ctrl.doc()->project.listCameras) {
        if (camera.nId == listIds.first() && !camera.strSource.startsWith(QStringLiteral("synth:"))) {
            const QFileInfo info(camera.strSource);
            strStartDir = info.isDir() ? info.absoluteFilePath() : info.absolutePath();
        }
    }
    QString strPath;  // 20261119 ZJH 选中的路径
    if (m_fnPickPath) {
        strPath = m_fnPickPath(bFolder, strStartDir);
    } else if (bFolder) {
        strPath = QFileDialog::getExistingDirectory(this, QStringLiteral("选图片文件夹"), strStartDir);
    } else {
        QStringList listPatterns;  // 20261119 ZJH 认得的图片扩展名
        for (const QString& strSuffix : imageFileSuffixes()) {
            listPatterns << QStringLiteral("*.%1").arg(strSuffix);
        }
        strPath = QFileDialog::getOpenFileName(this, QStringLiteral("选一张图片"), strStartDir,
                                               QStringLiteral("图片 (%1)").arg(listPatterns.join(QLatin1Char(' '))));
    }
    // 20261119 ZJH 取消：下拉框退回原来的选项
    if (strPath.isEmpty()) {
        updateToolPanelValues();
        return;
    }
    QString strErr;
    // 20261119 ZJH 换不了（路径不在、不是图片）：说原因
    if (!m_ctrl.setCameraSource(listIds.first(), QDir::fromNativeSeparators(strPath), strErr)) {
        showError(strErr);
        updateToolPanelValues();
        return;
    }
    // 20261119 ZJH 换好了接着抓一帧，省一次点击；抓不到（比如文件夹里没有图）说原因
    if (!m_ctrl.grab(strErr)) {
        showError(strErr);
    }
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
        // 20261126 ZJH 每一步的悬停说明写这一步自己的状态和提示（原型每步都有；整条右边那句只写第一个没做完的）
        const QString strJump = step.strName == QStringLiteral("运行") ? QStringLiteral("点它看能不能去生产")
                                                                       : QStringLiteral("点它跳到对应的工具");
        const QString strWhy = step.strHint.isEmpty() ? QString() : QStringLiteral("：%1").arg(step.strHint);
        pButton->setToolTip(
            // 20261126 ZJH 「运行」做完的意思是前面都做完了，提示就是“可以去生产启动”，不写“做完了”（评审改）
            step.bDone ? (step.strName == QStringLiteral("运行") ? QStringLiteral("「%1」%2。%3")
                                                                 : QStringLiteral("「%1」做完了%2。%3"))
                             .arg(step.strName, strWhy, strJump)
                       : (step.bBad ? QStringLiteral("「%1」有问题%2。%3") : QStringLiteral("「%1」还没做%2。%3"))
                             .arg(step.strName, strWhy, strJump));
        if (strHint.isEmpty() && !step.bDone && !step.strHint.isEmpty()) {
            strHint = QStringLiteral("%1：%2").arg(step.strName, step.strHint);
        }
    }
    m_pStepHint->setText(strHint);
    // 20261120 ZJH 一行放不下时截短显示，整句放进悬停说明
    m_pStepHint->setToolTip(strHint.isEmpty() ? QStringLiteral("下一步该做什么")
                                              : QStringLiteral("下一步该做什么：%1").arg(strHint));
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
    const bool bSegments = pShot && !m_ctrl.segmentSources(*pShot).isEmpty();  // 20261125 ZJH 按相机分段
    int nIndex = 0;
    for (const ToolEntry& tool : pShot ? pShot->listTools : QList<ToolEntry>()) {
        ++nIndex;
        // 20261125 ZJH 按相机分段：每段的图像源那一行标上相机名
        QString strSegment;
        if (bSegments && tool.strType == QStringLiteral("source")) {
            const int nCam = static_cast<int>(m_ctrl.paramsOf(tool).number(QStringLiteral("camera")));
            const Camera* pCamera = nCam > 0 ? findCamera(m_ctrl.doc()->project, nCam) : nullptr;
            strSegment = pCamera ? QStringLiteral("【%1】").arg(pCamera->strName) : QString();
        }
        QString strStatus;
        QColor color(200, 210, 220);
        if (const ToolRun* pRun = m_ctrl.toolRun(tool.nId)) {
            if (!pRun->result.ok()) {
                strStatus =
                    pRun->result.strReason.isEmpty() ? toolStatusText(pRun->result.nStatus) : pRun->result.strReason;
                color = QColor(255, 92, 92);
            } else if (!pRun->result.listItems.isEmpty()) {
                // 20261126 ZJH 列表里放第一个算出来了的项（头一项没算出来——比如颜色工具还没记颜色时的“颜色占比”——
                // 就往后找；都没算出来只写 OK）
                const ItemValue* pShown = nullptr;
                for (const ItemValue& item : pRun->result.listItems) {
                    if (item.bValid) {
                        pShown = &item;
                        break;
                    }
                }
                strStatus =
                    pShown ? QStringLiteral("%1 %2").arg(pShown->strLabel, num(pShown->dValue)) : QStringLiteral("OK");
            } else {
                strStatus = QStringLiteral("OK");
            }
        }
        // 20261120 ZJH 列表里只放原因的第一句（逗号、括号前），整句在悬停说明里
        const qsizetype nCut = strStatus.indexOf(QRegularExpression(QStringLiteral("[，,；;（(]")));
        const QString strShort = nCut > 0 ? strStatus.left(nCut) : strStatus;
        auto* pItem = new QListWidgetItem(
            QStringLiteral("%1  %2%3  %4").arg(nIndex).arg(strSegment, tool.strName, strShort), m_pToolList);
        pItem->setData(Qt::UserRole, tool.nId);
        pItem->setForeground(color);
        pItem->setToolTip(strSegment.isEmpty() ? QStringLiteral("%1  %2").arg(tool.strName, strStatus)
                                               : QStringLiteral("%1  %2（从这里到下一个标了相机的图像源，都用%3的图）")
                                                     .arg(tool.strName, strStatus, strSegment));
        if (tool.nId == m_ctrl.currentToolId()) {
            m_pToolList->setCurrentItem(pItem);
        }
    }
}

// 20261120 ZJH 下拉框某一项能不能选（不能选时标灰，悬停说原因）
static void setComboItemEnabled(QComboBox* pCombo, int nIndex, bool bEnabled, const QString& strWhy) {
    auto* pModel = qobject_cast<QStandardItemModel*>(pCombo->model());
    if (!pModel || !pModel->item(nIndex)) {
        return;
    }
    pModel->item(nIndex)->setEnabled(bEnabled);
    pModel->item(nIndex)->setToolTip(bEnabled ? QString() : strWhy);
}

// 20261119 ZJH 当前工具的框：参数 -> 图像坐标
static EditShape shapeOfTool(AppController& ctrl, const ToolEntry& tool) {
    EditShape shape;
    ParamSet params = ctrl.paramsOf(tool);
    const FrameRef frame = FrameRef::fromParam(params.text(QStringLiteral("frame")));
    std::optional<Pose2D> pose;
    bool bLocatorLost = false;  // 20261122 ZJH 跟随的定位工具在钉图上没找到
    if (frame.nLocatorId) {
        const ToolRun* pLoc = ctrl.toolRun(frame.nLocatorId);
        if (!pLoc || !pLoc->result.ok() || !pLoc->result.pose) {
            bLocatorLost = true;
        } else {
            pose = pLoc->result.pose;
        }
    }
    // 20261119 ZJH 定位没找到：框没法放，不画（轮廓匹配的训练框是图像坐标照画，只是不画跟随的搜索范围）
    if (bLocatorLost && !isMatchToolType(tool.strType)) {
        return shape;
    }
    if (isMatchToolType(tool.strType)) {
        const JsonNode* pBox = params.value(QStringLiteral("box"));
        shape.eKind = EditShape::Kind::Rect;
        shape.ptCenter = QPointF(numOf(pBox, "x"), numOf(pBox, "y"));
        shape.dW = numOf(pBox, "w");
        shape.dH = numOf(pBox, "h");
        shape.dAngleDeg = numOf(pBox, "a");  // 20261120 ZJH 训练区域可以转
        // 20261120 ZJH 限定了搜索区域就一起画（蓝色虚线，四个角能拖）。
        // 20261122 ZJH 跟随定位时按钉图上的定位位姿放回图上，斜了画外接正框（运行时就在这个框里找）
        if (const JsonNode* pSearch = params.value(QStringLiteral("search"));
            !bLocatorLost && numOf(pSearch, "w") > 0 && numOf(pSearch, "h") > 0) {
            shape.optSearch = followedRect(pose, numOf(pSearch, "x"), numOf(pSearch, "y"), numOf(pSearch, "w"),
                                           numOf(pSearch, "h"), numOf(pSearch, "a"));
        }
        const JsonNode* pOrigin = params.value(QStringLiteral("origin"));
        shape.optOrigin = pOrigin ? QPointF(numOf(pOrigin, "x"), numOf(pOrigin, "y")) : shape.ptCenter;
        // 20261120 ZJH 画笔掩模
        if (const JsonNode* pMask = params.value(QStringLiteral("mask")); pMask && pMask->isArray()) {
            for (const JsonNode& dot : pMask->items()) {
                shape.listMask.append(MaskDot{QPointF(numOf(&dot, "x"), numOf(&dot, "y")), numOf(&dot, "r"),
                                              dot.find("e") && dot.find("e")->toBool()});
            }
        }
    } else if (tool.strType == QStringLiteral("caliper") || tool.strType == QStringLiteral("line") ||
               tool.strType == QStringLiteral("ailine") ||  // 20261127 ZJH AI 找线的框和找线一样
               tool.strType == QStringLiteral("corner") || tool.strType == QStringLiteral("rectangle") ||
               tool.strType == QStringLiteral("pitch") ||
               tool.strType == QStringLiteral("extreme") ||  // 20261127 ZJH 极值点的框也是这样的斜框
               (tool.strType == QStringLiteral("edgeflaw") &&
                params.text(QStringLiteral("edge")) != QStringLiteral("circle"))) {
        // 20261126 ZJH 找角点、找矩形、多边间距的框和卡尺一样：中心、角度、沿箭头的半长、横向的全长（width）
        const PlacedPoint pt = toImage(pose, params.number("x"), params.number("y"), params.number("angle"));
        shape.eKind = EditShape::Kind::RotRect;
        shape.ptCenter = QPointF(pt.dX, pt.dY);
        shape.dAngleDeg = pt.dAngleDeg;
        shape.dHalfLen = params.number("halfLen", 30);
        shape.dHalfWidth = tool.strType == QStringLiteral("line") || tool.strType == QStringLiteral("ailine")
                               ? params.number("length", 160) / 2
                               : params.number("width", 10) / 2;
    } else if (tool.strType == QStringLiteral("glue")) {
        // 20261126 ZJH 点胶：胶路（还没示教时不画，等〔画胶路〕）
        PlacedGluePath path;
        QString strErr;
        if (placeGluePath(params, pose, path, strErr)) {
            shape.eKind = EditShape::Kind::Path;
            shape.listPath = path.listNodes;
            shape.bClosed = path.bClosed;
            shape.ptCenter = path.ptAnchor;
        }
    } else if (isRegionTool(ctrl.toolImpl(tool))) {
        // 20261126 ZJH 区域类工具：矩形（可转）、圆、圆环，带掩模（掩模点从区域坐标放到图上）
        PlacedRegion region;
        QString strErr;
        if (!placeRegion(params, pose, region, strErr)) {
            return shape;  // 20261126 ZJH 参数坏了：不画（运行结果里报原因）
        }
        shape.ptCenter = region.ptCenter;
        shape.dAngleDeg = region.dAngleDeg;
        shape.bRegion = true;
        if (region.eKind == RegionKind::Rect) {
            shape.eKind = EditShape::Kind::Rect;
            shape.dW = region.dW;
            shape.dH = region.dH;
        } else {
            shape.eKind = region.eKind == RegionKind::Circle ? EditShape::Kind::Circle : EditShape::Kind::Annulus;
            // 20261126 ZJH 圆不用内半径（参数里留着的缺省内半径会卡住外半径往小拖；评审改）
            shape.dRIn = region.eKind == RegionKind::Circle ? 0.0 : region.dRIn;
            shape.dROut = region.dROut;
        }
        for (const RegionMaskDot& dot : region.listMask) {
            shape.listMask.append(MaskDot{dot.pt, dot.dR, dot.bErase});
        }
    } else if (tool.strType == QStringLiteral("edgeflaw")) {
        // 20261126 ZJH 边缘缺陷查整圆：圆环（圆心存在 x、y 里，和它查直边时的框共用）
        const PlacedPoint pt = toImage(pose, params.number("x"), params.number("y"));
        shape.eKind = EditShape::Kind::Annulus;
        shape.ptCenter = QPointF(pt.dX, pt.dY);
        shape.dRIn = params.number("rIn", 30);
        shape.dROut = params.number("rOut", 50);
    } else if (tool.strType == QStringLiteral("circle") || tool.strType == QStringLiteral("unwrap") ||
               tool.strType == QStringLiteral("ellipse")) {
        // 20261126 ZJH 圆环展开的圆环和找圆的一样（cx、cy、rIn、rOut）；20261127 ZJH 找椭圆也是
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
        eView == AppController::View::PlcList
            ? 1
            : (eView == AppController::View::HostApi ? 2 : (eView == AppController::View::Calib ? 3 : 0)));
    // 20261126 ZJH 标定页自己带右边那一栏（设置和结果），工具的右栏收起来
    if (m_pRightScroll) {
        m_pRightScroll->setVisible(eView != AppController::View::Calib);
    }
    if (eView == AppController::View::Calib) {
        refreshCalibPage();
    }
    const ShotImages* pImages = m_ctrl.pinned();
    const Frame* pFrame = m_ctrl.pinnedFrame();  // 20261125 ZJH 按相机分段时是当前工具那段相机的那张
    // 20261126 ZJH 显示当前工具看到的那张：前面有图像预处理时是处理后的图
    m_pCanvas->setImage(pFrame ? m_ctrl.viewImage() : Image());
    // 20261126 ZJH 钉图条两头的字：左边钉着什么、在第几件上调，右边现在调的是哪个工位的哪个拍照位、哪个品种
    {
        // 20261126 ZJH 有没有图看画面上那一张（按相机分段时当前工具那段相机可能还没图）；
        // 开着〔实时〕时图一直在换，不叫钉住（评审改）
        const bool bHasFrame = pFrame && !pFrame->image.isNull();
        QString strPin = !bHasFrame
                             ? QStringLiteral("调机图（还没有图）")
                             : (m_ctrl.live() ? QStringLiteral("调机图（实时）") : QStringLiteral("调机图（钉住）"));
        const ShotResult* pResult = m_ctrl.result();
        const int nPiece = m_ctrl.currentPieceIndex();  // 20261126 ZJH 选中的那一件（从 0 起）；没有件时 −1
        // 20261126 ZJH 一图多件：件号就是发给 PLC 的顺序，从 1 起
        if (bHasFrame && pResult && pResult->bMulti && nPiece >= 0 && nPiece < pResult->listPieces.size()) {
            strPin += QStringLiteral(" 在第 %1 件上调（共 %2 件）").arg(nPiece + 1).arg(pResult->listPieces.size());
        }
        m_pPinInfo->setText(strPin);
        QString strWhere;  // 20261126 ZJH “工位 › 拍照位 · 品种”
        const Station* pStation = m_ctrl.currentStation();
        const Shot* pShot = m_ctrl.currentShot();
        const Document* pDoc = m_ctrl.doc();
        if (pStation && pShot && pDoc) {
            strWhere = QStringLiteral("%1 › %2").arg(pStation->strName, pShot->strName);
            const auto itRecipe = pDoc->mapRecipes.constFind(m_ctrl.currentRecipeNo());
            // 20261126 ZJH 品种：号和名字
            if (itRecipe != pDoc->mapRecipes.constEnd()) {
                strWhere += QStringLiteral(" · 品种 %1「%2」").arg(itRecipe->nNo).arg(itRecipe->strName);
            }
        }
        m_pPinWhere->setText(strWhere);
        m_pPinWhere->setToolTip(strWhere.isEmpty()
                                    ? QStringLiteral("现在调的是哪个工位的哪个拍照位、哪个品种")
                                    : QStringLiteral("现在调的是：%1。归「品种」的参数只改这个品种").arg(strWhere));
    }
    // 20261124 ZJH 连拍：第几张；按钮叫〔抓一串〕
    const int nBurst = m_ctrl.burstPinnedCount();
    const bool bBurstShot = m_ctrl.currentShot() && m_ctrl.currentShot()->acquire.strMode == QStringLiteral("burst");
    m_pBtnGrab->setText(bBurstShot ? QStringLiteral("抓一串") : QStringLiteral("抓一帧"));
    m_pBurstFrame->setVisible(nBurst > 0);
    if (m_pBurstFrame->count() != nBurst) {
        const QSignalBlocker blocker(m_pBurstFrame);
        m_pBurstFrame->clear();
        for (int i = 0; i < nBurst; ++i) {
            m_pBurstFrame->addItem(QStringLiteral("第 %1 / %2 张").arg(i + 1).arg(nBurst));
        }
    }
    if (nBurst > 0 && m_pBurstFrame->currentIndex() != m_ctrl.burstFrameIndex()) {
        const QSignalBlocker blocker(m_pBurstFrame);
        m_pBurstFrame->setCurrentIndex(m_ctrl.burstFrameIndex());
    }
    // 20261119 ZJH 结果图形：每个工具找到的东西，按该工具成败上色
    QList<Graphic> listGraphics;
    QPolygonF polyPiece;  // 20261124 ZJH 一图多件选中的那一件的框
    if (const ShotResult* pResult = m_ctrl.result(); pResult && pResult->bMulti && pImages) {
        // 20261124 ZJH 一图多件：每一件找到的东西、件号和 OK / NG、NG 的红框（和生产画面一样）；选中的那件画白色虚线框
        listGraphics = resultGraphics(*pResult);
        const int nPiece = m_ctrl.currentPieceIndex();
        if (nPiece >= 0 && pResult->listPieces.size() > 1 && pResult->listPieces[nPiece].pose) {
            const PieceResult& piece = pResult->listPieces[nPiece];
            const double dHalfW = std::max(20.0, piece.dWidth / 2 + 12);  // 20261124 ZJH 比件大一圈，不压着红框
            const double dHalfH = std::max(20.0, piece.dHeight / 2 + 12);
            for (const QPointF& ptCorner : {QPointF(-1, -1), QPointF(1, -1), QPointF(1, 1), QPointF(-1, 1)}) {
                polyPiece << poseToImage(*piece.pose, QPointF(ptCorner.x() * dHalfW, ptCorner.y() * dHalfH));
            }
        }
    } else if (const ShotResult* pResult = m_ctrl.result(); pResult && !pResult->listPieces.isEmpty() && pImages) {
        const int nFrameCamera = pResult->bSegments && pFrame ? pFrame->nCameraId : 0;  // 20261125 ZJH 分段：画面上那台
        const int nViewSpace = m_ctrl.viewSpaceId();  // 20261126 ZJH 现在显示的是哪张图的坐标
        for (const ToolRun& run : pResult->listPieces[0].listTools) {
            // 20261125 ZJH 按相机分段：别的相机那段找到的东西不画在这张图上
            if (nFrameCamera > 0 && run.nCameraId > 0 && run.nCameraId != nFrameCamera) {
                continue;
            }
            // 20261126 ZJH 圆环展开前后是两张图：只画在现在显示的这张图里量的工具找到的东西
            if (run.nSpaceId != nViewSpace) {
                continue;
            }
            for (Graphic graphic : run.result.listGraphics) {
                graphic.bOk = graphic.bOk &&
                              run.result.ok();  // 20261122 ZJH 工具成功时，图形自己标的不合格（卡尺忽略的点）照样红
                listGraphics << graphic;
            }
        }
    }
    // 20261126 ZJH 阵列（拍角）：找到的每颗晶粒、按“这是角几”挑中的那颗（贴边标黄写原因）
    const std::optional<AppController::CornerView> optCorner = m_ctrl.pinCornerView();
    if (optCorner && pImages) {
        listGraphics << AppController::cornerGraphics(*optCorner);
    }
    m_pPinCorner->setVisible(m_ctrl.currentShot() && m_ctrl.currentShot()->strPieces == QStringLiteral("array"));
    if (m_pPinCorner->currentData().toInt() != m_ctrl.pinCorner()) {
        const QSignalBlocker blocker(m_pPinCorner);
        m_pPinCorner->setCurrentIndex(std::max(0, m_pPinCorner->findData(m_ctrl.pinCorner())));
    }
    m_pCanvas->setGraphics(listGraphics);
    m_pCanvas->setHighlight(polyPiece);
    const ToolEntry* pTool = m_ctrl.currentTool();
    // 20261120 ZJH 轮廓匹配在别的图上找成功：只画找到的东西，不画训练区域、搜索区域（用户 2026-11-20 定）；
    // 没训练、正看着训练图（获取训练图像、刚训练完）、没找到、正在画框或涂掩模时才画，方便改
    bool bShowEdit = pTool && pImages && eView == AppController::View::Tool;
    if (bShowEdit && isMatchToolType(pTool->strType)) {
        const ToolRun* pRun = m_ctrl.toolRun(pTool->nId);
        const bool bTrained = m_ctrl.paramsOf(*pTool).boolean(QStringLiteral("trained"));
        bShowEdit = !bTrained || m_ctrl.trainViewTool() == pTool->nId || !pRun || !pRun->result.ok() ||
                    m_nBrushMode != 0 || m_pCanvas->drawMode() != 0;
    }
    m_pCanvas->setEditShape(bShowEdit ? shapeOfTool(m_ctrl, *pTool) : EditShape{});
    m_pBtnGrabBad->setVisible(m_ctrl.canGrabBad());
    // 20261123 ZJH 实时按钮跟着状态
    {
        const QSignalBlocker blocker(m_pBtnLive);
        m_pBtnLive->setChecked(m_ctrl.live());
    }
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
    // 20261119 ZJH PLC 页：基址、寄存器对照表、拍照号表
    if (eView == AppController::View::PlcList) {
        refreshPlcPage();
    }
}

void SetupView::refreshRight() {
    const int nRecipe = m_ctrl.currentRecipeNo();
    if (m_ctrl.view() == AppController::View::Shot) {
        // 20261119 ZJH 换了拍照位、品种，或者方案里的相机变了：重建；否则只刷新值
        if (m_nPanelToolId != 0 || m_strShotPanelSig != shotPanelSignature()) {
            buildShotPanel();
            relaxRightWidths();
        } else {
            updateShotPanelValues();
        }
        return;
    }
    const ToolEntry* pTool = m_ctrl.currentTool();
    const int nToolId = pTool ? pTool->nId : -2;
    if (nToolId != m_nPanelToolId || nRecipe != m_nPanelRecipe) {
        buildToolPanel();
        relaxRightWidths();
    } else {
        updateToolPanelValues();
    }
}

// ================================================================ 右栏

// 20261120 ZJH 右栏宽度：窗口宽的 24%，夹在 340~460 之间（以前定宽 310，标题行的〔删除〕和输入框右半截被挤出去）
void SetupView::resizeEvent(QResizeEvent* pEvent) {
    QWidget::resizeEvent(pEvent);
    if (m_pRightScroll) {
        m_pRightScroll->setFixedWidth(std::clamp(width() * 24 / 100, s_nRightMinWidth, s_nRightMaxWidth));
    }
    // 20261127 ZJH 屏幕窄（1024 宽、或者 1920 屏开了 175% 以上的缩放）：左栏、工具库、右栏都是定宽，图只剩一条缝，
    // 右栏还会伸出窗口。窄到这个数时工具库自己收成窄边（点「»」照样展开）；变宽了，自己收的再自己展开，人收的不动
    const bool bNarrow = width() < s_nLibraryAutoFoldWidth;
    // 20261127 ZJH 只在跨过这条线的那一下动，窄的时候人展开了就由着人
    if (m_pLibrary && bNarrow != m_bNarrow) {
        m_bNarrow = bNarrow;
        if (bNarrow && !m_pLibrary->folded()) {
            m_pLibrary->setFolded(true);
            m_bLibraryAutoFolded = true;  // 20261127 ZJH 记下是软件收的
        } else if (!bNarrow && m_bLibraryAutoFolded) {
            m_bLibraryAutoFolded = false;
            // 20261127 ZJH 这期间人没自己展开过才由软件展开
            if (m_pLibrary->folded()) {
                m_pLibrary->setFolded(false);
            }
        }
    }
}

// 20261120 ZJH 数字框、下拉框缺省按能填的最大值、最长的选项撑宽（±100000 两位小数就一百多像素），
// 一行两三个就超出右栏；最小宽度压到 64，多出来的宽度由布局按比例分
void SetupView::relaxRightWidths() {
    for (QWidget* pWidget : m_pRightContent->findChildren<QWidget*>()) {
        // 20261120 ZJH 数字框里自带的文字框跟着数字框走，不单独设
        if (qobject_cast<QAbstractSpinBox*>(pWidget) ||
            (qobject_cast<QLineEdit*>(pWidget) && !qobject_cast<QAbstractSpinBox*>(pWidget->parentWidget()))) {
            pWidget->setMinimumWidth(std::min(pWidget->minimumSizeHint().width(), s_nRightInputMinWidth));
        } else if (auto* pCombo = qobject_cast<QComboBox*>(pWidget)) {
            pCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            pCombo->setMinimumContentsLength(4);
        }
    }
}

// 20261119 ZJH 拍照位设置面板照什么建的：拍照位、品种、方案里有哪些相机
QString SetupView::shotPanelSignature() {
    QString strSig = QStringLiteral("%1|%2|").arg(m_ctrl.currentShotId()).arg(m_ctrl.currentRecipeNo());
    for (const Camera& camera : m_ctrl.doc() ? m_ctrl.doc()->project.listCameras : QList<Camera>()) {
        strSig += QStringLiteral("%1=%2;").arg(camera.nId).arg(camera.strName);
    }
    return strSig;
}

void SetupView::buildShotPanel() {
    clearLayout(m_pRightLayout);
    m_nBrushMode = 0;  // 20261120 ZJH 拍照位设置里没有画笔：关掉，免得左键拖还在画
    m_pCanvas->setBrush(0, m_dBrushRadius);
    m_nPanelToolId = 0;
    m_nPanelRecipe = m_ctrl.currentRecipeNo();
    m_strShotPanelSig = shotPanelSignature();
    const Shot* pShot = m_ctrl.currentShot();
    if (!pShot) {
        return;
    }
    m_pRightLayout->addWidget(new QLabel(QStringLiteral("拍照位设置"), m_pRightContent));
    // 20261126 ZJH 这一页归谁（原型在参数旁标「方案」「品种」）：拍照位是机台结构，只有标定存在品种里
    auto* pShotScope =
        named(new QLabel(QStringLiteral("归「方案」：这一页的设置所有品种共用。只有下面的「标定」归「品种」。"),
                         m_pRightContent),
              QStringLiteral("shotScope"),
              QStringLiteral("归「方案」的是机台的设置，换品种不变；归「品种」的只改当前品种，换型时各品种各调各的"));
    pShotScope->setWordWrap(true);
    m_pRightLayout->addWidget(pShotScope);
    auto* pName = named(new QLineEdit(pShot->strName, m_pRightContent), QStringLiteral("shotName"),
                        QStringLiteral("拍照位的名字"));
    connect(pName, &QLineEdit::editingFinished, this, [this, pName] {
        QString strErr;
        if (m_ctrl.currentShot() && pName->text() != m_ctrl.currentShot()->strName &&
            !m_ctrl.renameShot(pName->text(), strErr)) {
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
        if (m_ctrl.currentShot() && pNo->value() != m_ctrl.currentShot()->nNo &&
            !m_ctrl.setShotNo(pNo->value(), strErr)) {
            showError(strErr);
            updateShotPanelValues();  // 20261119 ZJH 没改成：输入框改回原来的号
        }
    });
    m_pRightLayout->addWidget(pNo);
    m_pRightLayout->addWidget(new QLabel(QStringLiteral("PLC 发这个号触发它"), m_pRightContent));
    // 20261124 ZJH ① 图怎么来：单拍 / 连拍 / 线扫（docs/07 第 2、6 节）
    m_pRightLayout->addWidget(new QLabel(QStringLiteral("① 图怎么来"), m_pRightContent));
    auto* pAcquire =
        named(new QComboBox(m_pRightContent), QStringLiteral("shotAcquire"),
              QStringLiteral("① 图怎么来：单拍（PLC 发一次检测拍一张）；连拍（PLC 发连拍开始后相机连着拍一串，"
                             "逐张检）；线扫（线扫相机按趟收行，拼成一张大图再检）"));
    pAcquire->addItem(QStringLiteral("单拍"), QStringLiteral("single"));
    pAcquire->addItem(QStringLiteral("连拍"), QStringLiteral("burst"));
    pAcquire->addItem(QStringLiteral("线扫"), QStringLiteral("linescan"));
    m_pRightLayout->addWidget(pAcquire);
    // 20261124 ZJH 连拍的设置
    auto* pBurstBox = named(new QWidget(m_pRightContent), QStringLiteral("burstBox"), QString());
    auto* pBurstLayout = new QGridLayout(pBurstBox);
    pBurstLayout->setContentsMargins(0, 0, 0, 0);
    auto* pCount = named(new QSpinBox(pBurstBox), QStringLiteral("burstCount"),
                         QStringLiteral("一串几张（1~100）；PLC 连拍开始时参数 2 给了张数就按 PLC 给的"));
    pCount->setRange(1, 100);
    pCount->setPrefix(QStringLiteral("一串 "));
    pCount->setSuffix(QStringLiteral(" 张"));
    pCount->setKeyboardTracking(false);
    auto* pReply =
        named(new QComboBox(pBurstBox), QStringLiteral("burstReply"),
              QStringLiteral("逐张回：每张检完就写进结果区、PLC 看“已写张数”取；合并回：连拍结束时一次写全部"));
    pReply->addItem(QStringLiteral("合并回"), QStringLiteral("merge"));
    pReply->addItem(QStringLiteral("逐张回"), QStringLiteral("each"));
    auto* pGap = named(new QSpinBox(pBurstBox), QStringLiteral("burstGap"),
                       QStringLiteral("收到一张后最多等下一张多久（100~60000 ms），超了后面的张记漏、整串回 −3"));
    pGap->setRange(100, 60000);
    pGap->setSingleStep(100);
    pGap->setPrefix(QStringLiteral("张间最多等 "));
    pGap->setSuffix(QStringLiteral(" ms"));
    pGap->setKeyboardTracking(false);
    pBurstLayout->addWidget(pCount, 0, 0);
    pBurstLayout->addWidget(pReply, 0, 1);
    pBurstLayout->addWidget(pGap, 1, 0, 1, 2);
    m_pRightLayout->addWidget(pBurstBox);
    // 20261124 ZJH 线扫的设置
    auto* pLineBox = named(new QWidget(m_pRightContent), QStringLiteral("lineBox"), QString());
    auto* pLineLayout = new QGridLayout(pLineBox);
    pLineLayout->setContentsMargins(0, 0, 0, 0);
    auto* pLines = named(new QSpinBox(pLineBox), QStringLiteral("lineLines"),
                         QStringLiteral("每趟收多少行（1~100000）；相机一次出一块，凑满这么多行算一趟"));
    pLines->setRange(1, 100000);
    pLines->setPrefix(QStringLiteral("每趟 "));
    pLines->setSuffix(QStringLiteral(" 行"));
    pLines->setKeyboardTracking(false);
    auto* pPasses = named(new QSpinBox(pLineBox), QStringLiteral("linePasses"), QStringLiteral("一拍扫几趟（1~20）"));
    pPasses->setRange(1, 20);
    pPasses->setSuffix(QStringLiteral(" 趟"));
    pPasses->setKeyboardTracking(false);
    auto* pStitch = named(new QComboBox(pLineBox), QStringLiteral("lineStitch"),
                          QStringLiteral("几趟怎么拼：往右接（每趟是一竖条）、往下接（每趟是一横条）"));
    pStitch->addItem(QStringLiteral("往右接"), QStringLiteral("right"));
    pStitch->addItem(QStringLiteral("往下接"), QStringLiteral("down"));
    auto* pOverlap = named(new QSpinBox(pLineBox), QStringLiteral("lineOverlap"),
                           QStringLiteral("相邻两趟重叠多少像素，拼的时候去掉（0~10000）"));
    pOverlap->setRange(0, 10000);
    pOverlap->setPrefix(QStringLiteral("重叠 "));
    pOverlap->setSuffix(QStringLiteral(" 像素"));
    pOverlap->setKeyboardTracking(false);
    pLineLayout->addWidget(pLines, 0, 0);
    pLineLayout->addWidget(pPasses, 0, 1);
    pLineLayout->addWidget(pStitch, 1, 0);
    pLineLayout->addWidget(pOverlap, 1, 1);
    m_pRightLayout->addWidget(pLineBox);
    const auto applyAcquire = [this, pAcquire, pCount, pReply, pGap, pLines, pPasses, pStitch, pOverlap] {
        // 20261124 ZJH 刷新中改的值不算
        if (m_bRefreshing || !m_ctrl.currentShot()) {
            return;
        }
        AcquireSetting setting = m_ctrl.currentShot()->acquire;
        setting.strMode = pAcquire->currentData().toString();
        setting.nCount = pCount->value();
        setting.strReply = pReply->currentData().toString();
        setting.nGapMs = pGap->value();
        setting.nLines = pLines->value();
        setting.nPasses = pPasses->value();
        setting.strStitch = pStitch->currentData().toString();
        setting.nOverlap = pOverlap->value();
        QString strErr;
        if (!m_ctrl.setShotAcquire(setting, strErr)) {
            showError(strErr);
            updateShotPanelValues();
        }
    };
    connect(pAcquire, &QComboBox::activated, this, applyAcquire);
    for (QSpinBox* pSpin : {pCount, pGap, pLines, pPasses, pOverlap}) {
        connect(pSpin, &QSpinBox::valueChanged, this, applyAcquire);
    }
    for (QComboBox* pCombo : {pReply, pStitch}) {
        connect(pCombo, &QComboBox::activated, this, applyAcquire);
    }
    // 20261119 ZJH 用哪台相机：方案里的相机逐台打勾
    m_pRightLayout->addWidget(new QLabel(QStringLiteral("用哪台相机"), m_pRightContent));
    for (const Camera& camera : m_ctrl.doc()->project.listCameras) {
        auto* pCheck =
            named(new QCheckBox(camera.strName, m_pRightContent), QStringLiteral("shotCam_%1").arg(camera.nId),
                  QStringLiteral("这个拍照位用这台相机取图；至少留一台，第一台的图给工具用"));
        pCheck->setProperty("cameraId", camera.nId);
        connect(pCheck, &QCheckBox::toggled, this, [this] {
            if (m_bRefreshing) {
                return;
            }
            QList<int> listIds;  // 20261119 ZJH 打了勾的相机，按方案里的顺序
            for (const QCheckBox* pOne : m_pRightContent->findChildren<QCheckBox*>()) {
                if (pOne->objectName().startsWith(QStringLiteral("shotCam_")) && pOne->isChecked()) {
                    listIds << pOne->property("cameraId").toInt();
                }
            }
            QString strErr;
            // 20261119 ZJH 没改成（比如一台都不留）：说原因，勾改回去
            if (!m_ctrl.setShotCameras(listIds, strErr)) {
                showError(strErr);
                updateShotPanelValues();
            }
        });
        m_pRightLayout->addWidget(pCheck);
    }
    auto* pCamNote = named(new QLabel(m_pRightContent), QStringLiteral("shotCamNote"),
                           QStringLiteral("图像源里指定了相机时，取图以图像源为准"));
    pCamNote->setWordWrap(true);
    m_pRightLayout->addWidget(pCamNote);
    // 20261124 ZJH ② 一张图几件：单件 / 一图多件；20261126 ZJH 阵列（拍角）替换原来留的“散布”（docs/09 B10）
    m_pRightLayout->addWidget(new QLabel(QStringLiteral("② 一张图几件"), m_pRightContent));
    auto* pPieces =
        named(new QComboBox(m_pRightContent), QStringLiteral("shotPieces"),
              QStringLiteral("一张图里有几件：单件；一图多件（找到几件就发几件给 PLC，每件带坐标）；"
                             "阵列（拍角）：蓝膜上的晶粒排成几行几列，PLC 带着相机拍阵列的三个角，"
                             "软件推出每一颗的吸嘴轴位，PLC 再一颗一颗问「取下一颗」；"
                             "对位：找产品上的对位 Mark，和示教的目标比，算出平台还要走多少（ΔX、ΔY、Δθ）回给 PLC"));
    pPieces->addItem(QStringLiteral("单件"), QStringLiteral("single"));
    pPieces->addItem(QStringLiteral("一图多件（找到几件发几件）"), QStringLiteral("multi"));
    pPieces->addItem(QStringLiteral("阵列（拍角）· 蓝膜取料"), QStringLiteral("array"));
    pPieces->addItem(QStringLiteral("对位 · 算 ΔX、ΔY、Δθ"), QStringLiteral("align"));  // 20261126 ZJH docs/17
    connect(pPieces, &QComboBox::activated, this, [this, pPieces] {
        QString strErr;
        // 20261124 ZJH 改不了：说原因，下拉改回去
        if (!m_ctrl.setShotPieces(pPieces->currentData().toString(), strErr)) {
            showError(strErr);
            updateShotPanelValues();
            return;
        }
        if (pPieces->currentData().toString() == QStringLiteral("multi")) {
            Q_EMIT m_ctrl.toast(
                QStringLiteral("改成一图多件了：在其中一件上训练「轮廓匹配」，它会找出图里每一件，"
                               "后面的工具对每一件各跑一遍"));
        }
        // 20261126 ZJH 改成对位：说下一步
        if (pPieces->currentData().toString() == QStringLiteral("align")) {
            Q_EMIT m_ctrl.toast(
                QStringLiteral("改成对位了：每个对位 Mark 加一个「轮廓匹配」训练，让 PLC 做对位标定，"
                               "再把对好的产品拍一张〔记成目标〕"));
        }
        // 20261126 ZJH 改成阵列（拍角）：说下一步
        if (pPieces->currentData().toString() == QStringLiteral("array")) {
            Q_EMIT m_ctrl.toast(
                QStringLiteral("改成阵列（拍角）了：在一颗晶粒上训练「轮廓匹配」，下面填行数、列数、间距，"
                               "再让 PLC 做九点标定"));
        }
    });
    m_pRightLayout->addWidget(pPieces);
    // 20261124 ZJH 一图多件的设置：最多几件、应有件数、发送顺序（只在一图多件时显示）
    auto* pMulti = named(new QWidget(m_pRightContent), QStringLiteral("multiBox"), QString());
    auto* pMultiLayout = new QGridLayout(pMulti);
    pMultiLayout->setContentsMargins(0, 0, 0, 0);
    auto* pMax = named(new QSpinBox(pMulti), QStringLiteral("multiMax"),
                       QStringLiteral("一张图里最多几件（1~100）；找到的比这多时这一拍 NG，只发分数最高的这么多件"));
    pMax->setRange(1, 100);
    pMax->setPrefix(QStringLiteral("最多 "));
    pMax->setSuffix(QStringLiteral(" 件"));
    pMax->setKeyboardTracking(false);
    auto* pExpect =
        named(new QSpinBox(pMulti), QStringLiteral("multiExpect"),
              QStringLiteral("每张图应有几件；找到的不等于它这一拍 NG（碎件、歪得找不到的件不会被当成没有）。"
                             "0 = 不限，件数不定的现场用"));
    pExpect->setRange(0, 100);
    pExpect->setPrefix(QStringLiteral("应有 "));
    pExpect->setSuffix(QStringLiteral(" 件"));
    pExpect->setSpecialValueText(QStringLiteral("应有件数：不限"));
    pExpect->setKeyboardTracking(false);
    auto* pFirst = named(new QComboBox(pMulti), QStringLiteral("multiFirst"),
                         QStringLiteral("发给 PLC 的顺序先按哪个方向排；这个方向上差不到半件的算同一行（列）"));
    pFirst->addItem(QStringLiteral("先按 Y 从上到下"), QStringLiteral("y0"));
    pFirst->addItem(QStringLiteral("先按 Y 从下到上"), QStringLiteral("y1"));
    pFirst->addItem(QStringLiteral("先按 X 从左到右"), QStringLiteral("x0"));
    pFirst->addItem(QStringLiteral("先按 X 从右到左"), QStringLiteral("x1"));
    auto* pSecond =
        named(new QComboBox(pMulti), QStringLiteral("multiSecond"), QStringLiteral("同一行（列）里再按另一个方向排"));
    pSecond->addItem(QString(), false);
    pSecond->addItem(QString(), true);
    pMultiLayout->addWidget(pMax, 0, 0);
    pMultiLayout->addWidget(pExpect, 0, 1);
    pMultiLayout->addWidget(pFirst, 1, 0);
    pMultiLayout->addWidget(pSecond, 1, 1);
    auto* pMultiNote = new QLabel(QStringLiteral("工具列表对找到的每一件各跑一遍，框跟着每一件自己的位置走。"
                                                 "调工具时点图上的一件就在那一件上调，其余件自动照做。"
                                                 "件号就是发给 PLC 的顺序；坐标是毫米，要先填标定"),
                                  pMulti);
    pMultiNote->setWordWrap(true);
    pMultiLayout->addWidget(pMultiNote, 2, 0, 1, 2);
    const auto applyMulti = [this, pMax, pExpect, pFirst, pSecond] {
        // 20261124 ZJH 刷新中改的值不算
        if (m_bRefreshing) {
            return;
        }
        MultiSetting setting;
        setting.nMaxCount = pMax->value();
        setting.nExpectCount = pExpect->value();
        setting.strFirstAxis = pFirst->currentData().toString().left(1);
        setting.bFirstDesc = pFirst->currentData().toString().endsWith(QLatin1Char('1'));
        setting.bSecondDesc = pSecond->currentData().toBool();
        QString strErr;
        if (!m_ctrl.setShotMulti(setting, strErr)) {
            showError(strErr);
            updateShotPanelValues();
        }
    };
    connect(pMax, &QSpinBox::valueChanged, this, applyMulti);
    connect(pExpect, &QSpinBox::valueChanged, this, applyMulti);
    connect(pFirst, &QComboBox::activated, this, applyMulti);
    connect(pSecond, &QComboBox::activated, this, applyMulti);
    m_pRightLayout->addWidget(pMulti);
    buildRobotBox();  // 20261128 ZJH 机器人取料（只在一图多件时显示）
    buildArrayBox();  // 20261126 ZJH 阵列（拍角）的设置（只在阵列时显示）
    buildAlignBox();  // 20261126 ZJH 对位的设置（只在对位时显示）
    auto* pTools =
        named(new QLabel(m_pRightContent), QStringLiteral("shotTools"), QStringLiteral("每件按工具列表顺序检"));
    pTools->setWordWrap(true);
    m_pRightLayout->addWidget(pTools);
    // 20261125 ZJH 超限几项及以上判 NG（docs/11 Q20）
    auto* pNgItems =
        named(new QSpinBox(m_pRightContent), QStringLiteral("shotNgItems"),
              QStringLiteral("判定里超上下限的项到几项才判这一拍 NG（1 = 有一项超就 NG）；没到时这一拍算合格，"
                             "画面和记录照样标出哪一项超了。边没找到、没算出来、没定上下限的项不数，一律不合格"));
    pNgItems->setRange(1, 999);
    pNgItems->setPrefix(QStringLiteral("超限 "));
    pNgItems->setSuffix(QStringLiteral(" 项及以上判 NG"));
    pNgItems->setKeyboardTracking(false);
    connect(pNgItems, &QSpinBox::valueChanged, this, [this](int nValue) {
        QString strErr;
        // 20261125 ZJH 刷新时设的值不算
        if (m_bRefreshing || !m_ctrl.currentShot() || nValue == m_ctrl.currentShot()->nNgItems) {
            return;
        }
        if (!m_ctrl.setShotNgItems(nValue, strErr)) {
            showError(strErr);
            updateShotPanelValues();
        }
    });
    m_pRightLayout->addWidget(pNgItems);
    // 20261125 ZJH CPK 统计（docs/11 Q18 / Q22）：最近几件、按腔体号分开、每件发给 PLC
    auto* pCpkWindow = named(new QSpinBox(m_pRightContent), QStringLiteral("shotCpkWindow"),
                             QStringLiteral("CPK 按同品种最近几件算（30 ~ 1000，缺省 50）；满 30 件才有 CPK"));
    pCpkWindow->setRange(s_nCpkMinSamples, s_nCpkMaxWindow);
    pCpkWindow->setPrefix(QStringLiteral("CPK 按最近 "));
    pCpkWindow->setSuffix(QStringLiteral(" 件"));
    pCpkWindow->setKeyboardTracking(false);
    auto* pCpkCavity =
        named(new QCheckBox(QStringLiteral("按腔体号分开算"), m_pRightContent), QStringLiteral("shotCpkByCavity"),
              QStringLiteral("每个腔体号（PLC 检测时给的）各算各的 CPK；发给 PLC 的是这一件那个腔体的"));
    auto* pCpkPlc =
        named(new QCheckBox(QStringLiteral("每件把 CPK 发给 PLC"), m_pRightContent), QStringLiteral("shotCpkToPlc"),
              QStringLiteral("每检完一件，在测量值后面接着写每项的 CPK（×倍率，不够 30 件写 0）和一格"
                             "“CPK 已就绪”（1 = 每项都算出来了）；看 PLC 指令清单页的寄存器表"));
    const auto applyCpk = [this, pCpkWindow, pCpkCavity, pCpkPlc] {
        const Shot* pNow = m_ctrl.currentShot();
        // 20261125 ZJH 刷新时设的值、没变：不算
        if (m_bRefreshing || !pNow ||
            (pNow->nCpkWindow == pCpkWindow->value() && pNow->bCpkByCavity == pCpkCavity->isChecked() &&
             pNow->bCpkToPlc == pCpkPlc->isChecked())) {
            return;
        }
        QString strErr;
        if (!m_ctrl.setShotCpk(pCpkWindow->value(), pCpkCavity->isChecked(), pCpkPlc->isChecked(), strErr)) {
            showError(strErr);
            updateShotPanelValues();
        }
    };
    connect(pCpkWindow, &QSpinBox::valueChanged, this, applyCpk);
    connect(pCpkCavity, &QCheckBox::toggled, this, applyCpk);
    connect(pCpkPlc, &QCheckBox::toggled, this, applyCpk);
    m_pRightLayout->addWidget(pCpkWindow);
    m_pRightLayout->addWidget(pCpkCavity);
    m_pRightLayout->addWidget(pCpkPlc);
    // 20261119 ZJH 标定：每像素多少毫米，跟当前品种走
    const QString strCalibTip = QStringLiteral(
        "每个像素合多少毫米，跟当前品种走。0 = 没标定，判定按像素；只填一个方向时另一个方向跟着填一样的；"
        "改了标定，判定的上下限要按新单位重新定");
    auto* pCalibTitle = named(new QLabel(QStringLiteral("标定（当前品种）：每像素多少毫米"), m_pRightContent),
                              QStringLiteral("calibTitle"), strCalibTip);
    pCalibTitle->setWordWrap(true);
    m_pRightLayout->addWidget(pCalibTitle);
    auto* pCalibRow = new QGridLayout();
    QDoubleSpinBox* arrCalib[2] = {nullptr, nullptr};  // 20261119 ZJH 横向、纵向两个输入框
    for (int i = 0; i < 2; ++i) {
        pCalibRow->addWidget(new QLabel(i == 0 ? QStringLiteral("横向") : QStringLiteral("纵向"), m_pRightContent), i,
                             0);
        auto* pSpin = named(new QDoubleSpinBox(m_pRightContent),
                            i == 0 ? QStringLiteral("calibX") : QStringLiteral("calibY"), strCalibTip);
        pSpin->setDecimals(6);
        pSpin->setRange(0, 1000);
        pSpin->setSingleStep(0.001);
        pSpin->setSpecialValueText(QStringLiteral("未标定"));  // 20261119 ZJH 0 显示成“未标定”
        pSpin->setKeyboardTracking(false);
        pCalibRow->addWidget(pSpin, i, 1);
        arrCalib[i] = pSpin;
    }
    for (int i = 0; i < 2; ++i) {
        connect(arrCalib[i], &QDoubleSpinBox::valueChanged, this,
                [this, pX = arrCalib[0], pY = arrCalib[1], bIsX = (i == 0)](double) {
                    if (m_bRefreshing) {
                        return;
                    }
                    double dX = pX->value(), dY = pY->value();  // 20261119 ZJH 两个方向现在填的数
                    // 20261119 ZJH 另一个方向还没填：跟着填一样的（方像素最常见）
                    if (bIsX && dY == 0) {
                        dY = dX;
                    } else if (!bIsX && dX == 0) {
                        dX = dY;
                    }
                    QString strErr;
                    if (!m_ctrl.setCalib(dX, dY, strErr)) {
                        showError(strErr);
                        updateShotPanelValues();
                    }
                });
    }
    m_pRightLayout->addLayout(pCalibRow);
    // 20261126 ZJH 量已知尺寸算（docs/12 第 7 节）：钉图上量一段已知尺寸，算出比例填进来
    auto* pKnownRecipe =
        named(new QPushButton(QStringLiteral("量已知尺寸算"), m_pRightContent), QStringLiteral("btnKnownSizeRecipe"),
              QStringLiteral("钉一张有已知尺寸的图，选量这段的工具（卡尺边对、找圆、几何运算距离）、填真实尺寸，"
                             "算出每像素多少毫米填进上面（可撤销）"));
    connect(pKnownRecipe, &QPushButton::clicked, this, [this] {
        auto* pDialog = new KnownSizeDialog(m_ctrl, false, window());
        pDialog->setAttribute(Qt::WA_DeleteOnClose);
        pDialog->open();
    });
    m_pRightLayout->addWidget(pKnownRecipe);
    auto* pCalibHint =
        named(new QLabel(m_pRightContent), QStringLiteral("calibHint"), QStringLiteral("现在判定按毫米还是按像素"));
    pCalibHint->setWordWrap(true);
    m_pRightLayout->addWidget(pCalibHint);
    buildSavePanel();  // 20261123 ZJH 存图、存储
    // 20261119 ZJH 删除这个拍照位
    auto* pDelete =
        named(new QPushButton(QStringLiteral("删除这个拍照位"), m_pRightContent), QStringLiteral("btnDeleteShot"),
              QStringLiteral("删掉这个拍照位和它的工具（可撤销）；工位里至少留一个"));
    connect(pDelete, &QPushButton::clicked, this, [this] {
        QString strErr;
        if (!m_ctrl.removeShot(strErr)) {
            showError(strErr);
        }
    });
    m_pRightLayout->addWidget(pDelete);
    // 20261122 ZJH 删除这个工位（连它的拍照位、工具）；悬停说明在 updateShotPanelValues 里按工位名填
    auto* pDeleteStation =
        named(new QPushButton(QStringLiteral("删除这个工位"), m_pRightContent), QStringLiteral("btnDeleteStation"),
              QStringLiteral("删掉这个工位和它的拍照位、工具（可撤销）；至少留一个工位"));
    connect(pDeleteStation, &QPushButton::clicked, this, [this] {
        QString strErr;
        if (!m_ctrl.removeStation(strErr)) {
            showError(strErr);
        }
    });
    m_pRightLayout->addWidget(pDeleteStation);
    m_pRightLayout->addStretch(1);
    updateShotPanelValues();
}

// 20261119 ZJH 拍照位设置：只刷新值（撤销、重做、改了别处以后）
void SetupView::updateShotPanelValues() {
    const Shot* pShot = m_ctrl.currentShot();
    const Document* pDoc = m_ctrl.doc();
    if (!pShot || !pDoc) {
        return;
    }
    const bool bWas = m_bRefreshing;  // 20261119 ZJH 下面改控件的值不算用户改的
    m_bRefreshing = true;
    if (auto* pName = m_pRightContent->findChild<QLineEdit*>(QStringLiteral("shotName"))) {
        if (pName->text() != pShot->strName) {
            pName->setText(pShot->strName);
        }
    }
    if (auto* pNo = m_pRightContent->findChild<QSpinBox*>(QStringLiteral("shotNo"))) {
        pNo->setValue(pShot->nNo);
    }
    // 20261119 ZJH 相机的勾
    for (QCheckBox* pCheck : m_pRightContent->findChildren<QCheckBox*>()) {
        if (pCheck->objectName().startsWith(QStringLiteral("shotCam_"))) {
            pCheck->setChecked(pShot->acquire.listCameraIds.contains(pCheck->property("cameraId").toInt()));
        }
    }
    if (auto* pCamNote = m_pRightContent->findChild<QLabel*>(QStringLiteral("shotCamNote"))) {
        const QList<int> listUsed = m_ctrl.shotCameraIds(*pShot);         // 20261119 ZJH 实际取图用的相机
        const bool bSegments = !m_ctrl.segmentSources(*pShot).isEmpty();  // 20261125 ZJH 按相机分段：总要说一句
        const bool bOverride = (listUsed != pShot->acquire.listCameraIds || bSegments) && !listUsed.isEmpty();
        QStringList listNames;  // 20261125 ZJH 分段时各段相机的名字
        for (int nId : listUsed) {
            const Camera* pCamera = findCamera(m_ctrl.doc()->project, nId);
            listNames << (pCamera ? pCamera->strName : QString::number(nId));
        }
        pCamNote->setText(!bOverride   ? QString()
                          : !bSegments ? QStringLiteral("图像源里指定了相机 %1，取图只用它").arg(listUsed.first())
                                       : QStringLiteral("工具列表按相机分成 %1 段（%2），各段用各自相机的图、一起处理")
                                             .arg(listUsed.size())
                                             .arg(listNames.join(QStringLiteral("、"))));
        pCamNote->setVisible(bOverride);
    }
    if (auto* pTools = m_pRightContent->findChild<QLabel*>(QStringLiteral("shotTools"))) {
        pTools->setText(QStringLiteral("③ 每件怎么检：左边的工具列表，共 %1 个工具").arg(pShot->listTools.size()));
    }
    // 20261125 ZJH 超限几项判 NG
    if (auto* pNgItems = m_pRightContent->findChild<QSpinBox*>(QStringLiteral("shotNgItems"))) {
        const QSignalBlocker blocker(pNgItems);
        pNgItems->setValue(pShot->nNgItems);
    }
    // 20261125 ZJH CPK 设置（一图多件不算 CPK，标灰；20261126 ZJH 阵列（拍角）不判好坏，也标灰）
    const bool bCpkUsable = pShot->strPieces != QStringLiteral("multi") && pShot->strPieces != QStringLiteral("array");
    if (auto* pCpkWindow = m_pRightContent->findChild<QSpinBox*>(QStringLiteral("shotCpkWindow"))) {
        const QSignalBlocker blocker(pCpkWindow);
        pCpkWindow->setValue(pShot->nCpkWindow);
        pCpkWindow->setEnabled(bCpkUsable);
    }
    for (const auto& [strObj, bValue] : {std::pair{QStringLiteral("shotCpkByCavity"), pShot->bCpkByCavity},
                                         std::pair{QStringLiteral("shotCpkToPlc"), pShot->bCpkToPlc}}) {
        if (auto* pCheck = m_pRightContent->findChild<QCheckBox*>(strObj)) {
            const QSignalBlocker blocker(pCheck);
            pCheck->setChecked(bValue);
            pCheck->setEnabled(bCpkUsable);
        }
    }
    // 20261124 ZJH 图怎么来、连拍、线扫的设置
    const AcquireSetting& acq = pShot->acquire;
    if (auto* pAcquire = m_pRightContent->findChild<QComboBox*>(QStringLiteral("shotAcquire"))) {
        pAcquire->setCurrentIndex(std::max(0, pAcquire->findData(acq.strMode)));
    }
    if (auto* pBurstBox = m_pRightContent->findChild<QWidget*>(QStringLiteral("burstBox"))) {
        pBurstBox->setVisible(acq.strMode == QStringLiteral("burst"));
        pBurstBox->findChild<QSpinBox*>(QStringLiteral("burstCount"))->setValue(acq.nCount);
        auto* pReply = pBurstBox->findChild<QComboBox*>(QStringLiteral("burstReply"));
        pReply->setCurrentIndex(std::max(0, pReply->findData(acq.strReply)));
        pBurstBox->findChild<QSpinBox*>(QStringLiteral("burstGap"))->setValue(acq.nGapMs);
    }
    if (auto* pLineBox = m_pRightContent->findChild<QWidget*>(QStringLiteral("lineBox"))) {
        pLineBox->setVisible(acq.strMode == QStringLiteral("linescan"));
        pLineBox->findChild<QSpinBox*>(QStringLiteral("lineLines"))->setValue(acq.nLines);
        pLineBox->findChild<QSpinBox*>(QStringLiteral("linePasses"))->setValue(acq.nPasses);
        auto* pStitch = pLineBox->findChild<QComboBox*>(QStringLiteral("lineStitch"));
        pStitch->setCurrentIndex(std::max(0, pStitch->findData(acq.strStitch)));
        pLineBox->findChild<QSpinBox*>(QStringLiteral("lineOverlap"))->setValue(acq.nOverlap);
    }
    // 20261124 ZJH 一张图几件、一图多件的设置
    const bool bMulti = pShot->strPieces == QStringLiteral("multi");
    if (auto* pPieces = m_pRightContent->findChild<QComboBox*>(QStringLiteral("shotPieces"))) {
        pPieces->setCurrentIndex(std::max(0, pPieces->findData(pShot->strPieces)));
    }
    updateArrayBoxValues();  // 20261126 ZJH 阵列（拍角）那一块
    updateAlignBoxValues();  // 20261126 ZJH 对位那一块
    updateRobotBoxValues();  // 20261128 ZJH 机器人取料那一块
    if (auto* pMulti = m_pRightContent->findChild<QWidget*>(QStringLiteral("multiBox"))) {
        pMulti->setVisible(bMulti);
        const MultiSetting& setting = pShot->multi;
        if (auto* pMax = pMulti->findChild<QSpinBox*>(QStringLiteral("multiMax"))) {
            pMax->setValue(setting.nMaxCount);
        }
        if (auto* pExpect = pMulti->findChild<QSpinBox*>(QStringLiteral("multiExpect"))) {
            pExpect->setMaximum(setting.nMaxCount);
            pExpect->setValue(setting.nExpectCount);
        }
        if (auto* pFirst = pMulti->findChild<QComboBox*>(QStringLiteral("multiFirst"))) {
            pFirst->setCurrentIndex(
                std::max(0, pFirst->findData(setting.strFirstAxis +
                                             (setting.bFirstDesc ? QStringLiteral("1") : QStringLiteral("0")))));
        }
        if (auto* pSecond = pMulti->findChild<QComboBox*>(QStringLiteral("multiSecond"))) {
            const bool bFirstX = setting.strFirstAxis == QStringLiteral("x");  // 20261124 ZJH 再按的是另一个轴
            pSecond->setItemText(0, bFirstX ? QStringLiteral("再按 Y 从上到下") : QStringLiteral("再按 X 从左到右"));
            pSecond->setItemText(1, bFirstX ? QStringLiteral("再按 Y 从下到上") : QStringLiteral("再按 X 从右到左"));
            pSecond->setCurrentIndex(setting.bSecondDesc ? 1 : 0);
        }
    }
    // 20261119 ZJH 标定：当前品种的
    const auto itRecipe = pDoc->mapRecipes.constFind(m_ctrl.currentRecipeNo());
    const double dCalibX = itRecipe != pDoc->mapRecipes.constEnd() ? itRecipe->dMmPerPxX : 0;
    const double dCalibY = itRecipe != pDoc->mapRecipes.constEnd() ? itRecipe->dMmPerPxY : 0;
    if (auto* pX = m_pRightContent->findChild<QDoubleSpinBox*>(QStringLiteral("calibX"))) {
        pX->setValue(dCalibX);
    }
    if (auto* pY = m_pRightContent->findChild<QDoubleSpinBox*>(QStringLiteral("calibY"))) {
        pY->setValue(dCalibY);
    }
    if (auto* pHint = m_pRightContent->findChild<QLabel*>(QStringLiteral("calibHint"))) {
        // 20261126 ZJH 这个拍照位只用一台相机、那台相机标定过（九点、标定板、手填的像素当量）：按相机的换算，
        // 品种里填的这两格用不上（标灰）
        const Shot* pShotNow = m_ctrl.currentShot();
        const Camera* pShotCamera = pShotNow && pShotNow->acquire.listCameraIds.size() == 1
                                        ? findCamera(pDoc->project, pShotNow->acquire.listCameraIds.first())
                                        : nullptr;
        const auto [dCamMmX, dCamMmY] = pShotCamera ? bluefilm::cameraMmPerPx(*pShotCamera) : std::pair{0.0, 0.0};
        const bool bByCamera = dCamMmX > 0 && dCamMmY > 0;
        for (const QString& strObj : {QStringLiteral("calibX"), QStringLiteral("calibY")}) {
            if (auto* pSpin = m_pRightContent->findChild<QDoubleSpinBox*>(strObj)) {
                pSpin->setEnabled(!bByCamera);
            }
        }
        pHint->setText(bByCamera
                           ? QStringLiteral("%1 标定过：这个拍照位按相机的换算（每像素 X %2、Y %3 mm），判定按毫米；"
                                            "上面品种里填的用不上。相机的标定在左栏〔标定〕页")
                                 .arg(pShotCamera->strName)
                                 .arg(dCamMmX, 0, 'f', 6)
                                 .arg(dCamMmY, 0, 'f', 6)
                           : (dCalibX > 0 && dCalibY > 0
                                  ? QStringLiteral("已标定：判定按毫米")
                                  : (dCalibX > 0 || dCalibY > 0 ? QStringLiteral("横向、纵向都填了才按毫米判定")
                                                                : QStringLiteral("没标定：判定按像素"))));
    }
    if (auto* pDelete = m_pRightContent->findChild<QPushButton*>(QStringLiteral("btnDeleteShot"))) {
        const Station* pStation = m_ctrl.currentStation();
        pDelete->setEnabled(pStation && pStation->listShots.size() > 1);  // 20261119 ZJH 工位里至少留一个
    }
    updateSavePanelValues();
    if (auto* pDeleteStation = m_pRightContent->findChild<QPushButton*>(QStringLiteral("btnDeleteStation"))) {
        const Station* pStation = m_ctrl.currentStation();
        const bool bCanDelete = pStation && pDoc->project.listStations.size() > 1;  // 20261122 ZJH 至少留一个工位
        pDeleteStation->setEnabled(bCanDelete);
        // 20261122 ZJH 悬停说清删的是哪个工位；删不了时说原因
        pDeleteStation->setToolTip(bCanDelete ? QStringLiteral("删掉「%1」和它的 %2 个拍照位、所有工具（可撤销）")
                                                    .arg(pStation->strName)
                                                    .arg(pStation->listShots.size())
                                              : QStringLiteral("方案里至少要留一个工位，只剩这一个删不了"));
    }
    m_bRefreshing = bWas;
}

void SetupView::buildToolPanel() {
    clearLayout(m_pRightLayout);
    // 20261120 ZJH 换了工具（或没有工具）：画笔先关掉（只有轮廓匹配有画笔）
    m_nBrushMode = 0;
    m_pCanvas->setBrush(0, m_dBrushRadius);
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
    // 20261126 ZJH 参数归谁（原型在参数旁标「方案」「品种」）：工具参数都存在品种里，相机本身的设置在方案里；
    // 字在 updateToolPanelValues 里填（换品种时名字跟着换）
    auto* pScope = named(new QLabel(m_pRightContent), QStringLiteral("toolScope"),
                         QStringLiteral("归「品种」的参数只改当前品种，换型时各品种各调各的；"
                                        "归「方案」的是机台的设置，所有品种共用"));
    pScope->setWordWrap(true);
    pScope->setTextFormat(Qt::PlainText);  // 20261126 ZJH 里面有品种名，带 <b> 这类字时照原样写（评审改）
    m_pRightLayout->addWidget(pScope);
    if (!pImpl) {
        m_pRightLayout->addStretch(1);
        updateToolPanelValues();
        return;
    }
    // 20261120 ZJH 下面的内容分页放（用户 2026-11-20 定：不要一个面板全展开、靠滚轮找）：
    // 基本（常用参数、按钮、训练状态、定位点、搜索范围）、掩模、更多参数；每类工具记住上次停在哪一页
    auto* pTabs =
        named(new QTabWidget(m_pRightContent), QStringLiteral("toolTabs"), QStringLiteral("这个工具的设置分几页放"));
    m_pRightLayout->addWidget(pTabs);
    // 20261120 ZJH 取（没有就建）一页，返回它的布局
    const auto page = [pTabs](const QString& strObj, const QString& strTitle) {
        if (auto* pExist = pTabs->findChild<QWidget*>(strObj)) {
            return qobject_cast<QVBoxLayout*>(pExist->layout());
        }
        auto* pPage = new QWidget(pTabs);
        pPage->setObjectName(strObj);
        auto* pLayout = new QVBoxLayout(pPage);
        pLayout->setContentsMargins(4, 6, 4, 4);
        pTabs->addTab(pPage, strTitle);
        return pLayout;
    };
    QVBoxLayout* pBasic = page(QStringLiteral("pageBasic"), QStringLiteral("基本"));  // 20261120 ZJH 基本页
    // 20261119 ZJH 图像源：模拟相机的来源（合成图预设、本地图片、图片文件夹）
    if (pTool->strType == QStringLiteral("source") && m_ctrl.currentShot() &&
        !m_ctrl.shotCameraIds(*m_ctrl.currentShot()).isEmpty()) {
        auto* pSource =
            named(new QComboBox(m_pRightContent), QStringLiteral("cameraSource"),
                  QStringLiteral("模拟相机出什么图：合成图、一张本地图片，或者一个图片文件夹（按文件名顺序一张张放，"
                                 "放完从头来）；真相机 P2 接"));
        for (const QString& strPreset : synthPresetNames()) {
            pSource->addItem(QStringLiteral("合成图：%1").arg(strPreset), QStringLiteral("synth:%1").arg(strPreset));
        }
        // 20261119 ZJH 当前来源是本地路径：单列一项，悬停看全路径（值在 updateToolPanelValues 里填）
        pSource->addItem(QString(), QString());
        pSource->addItem(QStringLiteral("选本地图片…"), QStringLiteral("pick:file"));
        pSource->addItem(QStringLiteral("选图片文件夹…"), QStringLiteral("pick:folder"));
        // 20261123 ZJH 海康相机：枚举到的每台一项（序列号绑定）；枚举不到时一项说明原因
        {
            QString strHikErr;
            const QList<HikDeviceInfo> listHik = m_ctrl.hikDevices(strHikErr);
            for (const HikDeviceInfo& info : listHik) {
                pSource->addItem(QStringLiteral("海康：%1").arg(info.label()),
                                 QStringLiteral("hik:%1").arg(info.strSerial));
                pSource->setItemData(pSource->count() - 1,
                                     QStringLiteral("%1 %2").arg(info.strInterface, info.strIp).trimmed(),
                                     Qt::ToolTipRole);
            }
            // 20261123 ZJH 没枚举到：说原因（没装运行库、没接相机）
            if (listHik.isEmpty()) {
                pSource->addItem(
                    QStringLiteral("海康：%1").arg(strHikErr.isEmpty() ? QStringLiteral("没找到相机") : strHikErr),
                    QStringLiteral("hik:none"));
            }
            pSource->addItem(QStringLiteral("重新找海康相机…"), QStringLiteral("hik:rescan"));
        }
        connect(pSource, &QComboBox::activated, this, [this, pSource](int nIndex) {
            const QString strData = pSource->itemData(nIndex).toString();  // 20261119 ZJH 选中项的来源
            // 20261119 ZJH 选路径：弹选择框
            if (strData == QStringLiteral("pick:file") || strData == QStringLiteral("pick:folder")) {
                pickCameraSource(strData == QStringLiteral("pick:folder"));
                return;
            }
            // 20261123 ZJH 海康：选一台、重新找、或者那一项只是说明
            if (strData.startsWith(QStringLiteral("hik:"))) {
                applyCameraChoice(strData);
                return;
            }
            // 20261119 ZJH 当前这一项：没变
            if (strData.isEmpty() || !strData.startsWith(QStringLiteral("synth:"))) {
                return;
            }
            // 20261119 ZJH 改的是这个拍照位此刻实际取图的那台相机（图像源里指定了就是那台）
            const int nCameraId = m_ctrl.currentCameraId();  // 20261125 ZJH 分段时是本段的
            QString strErr;
            if (nCameraId <= 0) {
                showError(QStringLiteral("这个拍照位没有设相机"));
            } else if (!m_ctrl.setCameraSource(nCameraId, strData, strErr)) {
                showError(strErr);
            }
        });
        pBasic->addWidget(pSource);
        // 20261123 ZJH 真相机的触发方式：软触发 / 硬触发（输入线、沿）；模拟相机藏起来
        auto* pTrigRow = named(new QWidget(m_pRightContent), QStringLiteral("triggerRow"), QString());
        auto* pTrigLayout = new QHBoxLayout(pTrigRow);
        pTrigLayout->setContentsMargins(0, 0, 0, 0);
        pTrigLayout->addWidget(named(new QLabel(QStringLiteral("触发"), pTrigRow), QStringLiteral("triggerLabel"),
                                     QStringLiteral("生产时相机怎么拍：软触发（收到检测指令时视觉发拍照命令）"
                                                    "或硬触发（PLC 直接给相机的输入线一个信号）")));
        auto* pTrig = named(new QComboBox(pTrigRow), QStringLiteral("cameraTrigger"),
                            QStringLiteral("软触发：收到检测指令时视觉让相机拍；硬触发：PLC 给相机 IO 信号拍，"
                                           "视觉收到检测指令时取这一帧（调机时一律软触发）"));
        pTrig->addItem(QStringLiteral("软触发"), QStringLiteral("software"));
        pTrig->addItem(QStringLiteral("硬触发"), QStringLiteral("hardware"));
        auto* pLine = named(new QComboBox(pTrigRow), QStringLiteral("cameraLine"),
                            QStringLiteral("硬触发信号接在相机的哪根输入线上"));
        for (const QString& strLine :
             {QStringLiteral("Line0"), QStringLiteral("Line1"), QStringLiteral("Line2"), QStringLiteral("Line3")}) {
            pLine->addItem(strLine, strLine);
        }
        auto* pEdge =
            named(new QComboBox(pTrigRow), QStringLiteral("cameraEdge"), QStringLiteral("硬触发信号的哪个沿出帧"));
        pEdge->addItem(QStringLiteral("上升沿"), QStringLiteral("rising"));
        pEdge->addItem(QStringLiteral("下降沿"), QStringLiteral("falling"));
        for (QComboBox* pCombo : {pTrig, pLine, pEdge}) {
            pTrigLayout->addWidget(pCombo);
            connect(pCombo, &QComboBox::activated, this, [this] { applyTriggerChoice(); });
        }
        // 20261123 ZJH 取图超时：软触发等相机出帧、硬触发等 IO 出帧最多等多久
        auto* pTimeout = named(new QSpinBox(pTrigRow), QStringLiteral("cameraGrabTimeout"),
                               QStringLiteral("取图最多等多久：软触发等相机出帧、硬触发等 PLC 给的 IO 信号出帧；"
                                              "超时算采集失败，停线等复位"));
        pTimeout->setRange(1, 60000);
        pTimeout->setSingleStep(100);
        pTimeout->setSuffix(QStringLiteral(" ms"));
        pTimeout->setPrefix(QStringLiteral("超时 "));
        connect(pTimeout, &QSpinBox::editingFinished, this, [this] { applyTriggerChoice(); });
        pTrigLayout->addWidget(pTimeout);
        pTrigLayout->addStretch(1);
        pBasic->addWidget(pTrigRow);
        // 20261127 ZJH 图像方向（docs/18）：相机装反了、隔着反射镜拍时把图摆正；跟相机走，模拟相机也能设
        auto* pOrientRow = named(new QWidget(m_pRightContent), QStringLiteral("orientRow"), QString());
        auto* pOrientLayout = new QHBoxLayout(pOrientRow);
        pOrientLayout->setContentsMargins(0, 0, 0, 0);
        const QString strOrientTip = QStringLiteral(
            "相机装反了、隔着反射镜拍时把图摆正：取到图先摆好，后面的工具、标定、对位、存的图、生产画面"
            "都按摆好的图算。改了以后要重新抓一帧；这台相机上训练过的模板会标成没训练（要重新训练），"
            "各工具的框要重新摆；九点标定、对位标定自动换过去，对位目标要重新示教（可撤销）");
        pOrientLayout->addWidget(
            named(new QLabel(QStringLiteral("图像方向"), pOrientRow), QStringLiteral("orientLabel"), strOrientTip));
        auto* pOrient = named(new QComboBox(pOrientRow), QStringLiteral("cameraOrient"), strOrientTip);
        for (const QString& strOrient : orient::names()) {
            pOrient->addItem(orient::label(orient::fromName(strOrient)), strOrient);
        }
        connect(pOrient, &QComboBox::activated, this, [this] { applyTriggerChoice(); });
        pOrientLayout->addWidget(pOrient);
        pOrientLayout->addStretch(1);
        pBasic->addWidget(pOrientRow);
        // 20261125 ZJH 像素当量（docs/11 Q14 / Q24）：跟相机走，填了这台相机那段的像素量就换成毫米
        auto* pMmRow = named(new QWidget(m_pRightContent), QStringLiteral("mmPerPxRow"), QString());
        auto* pMmLayout = new QHBoxLayout(pMmRow);
        pMmLayout->setContentsMargins(0, 0, 0, 0);
        pMmLayout->addWidget(named(new QLabel(QStringLiteral("像素当量"), pMmRow), QStringLiteral("mmPerPxLabel"),
                                   QStringLiteral("这台相机一个像素是多少毫米（X 横向、Y 纵向）；填了，这台相机量出来的"
                                                  "距离、位置换成毫米；不填（0）按品种里的标定比例")));
        for (const auto& [strObj, strAxis] : {std::pair{QStringLiteral("cameraMmX"), QStringLiteral("X")},
                                              std::pair{QStringLiteral("cameraMmY"), QStringLiteral("Y")}}) {
            auto* pMm = named(new QDoubleSpinBox(pMmRow), strObj,
                              QStringLiteral("这台相机 %1 方向一个像素多少毫米；0 = 没填").arg(strAxis));
            pMm->setDecimals(6);
            pMm->setRange(0.0, 10.0);
            pMm->setSingleStep(0.0001);
            pMm->setPrefix(strAxis + QLatin1Char(' '));
            pMm->setSuffix(QStringLiteral(" mm"));
            connect(pMm, &QDoubleSpinBox::editingFinished, this, [this] { applyTriggerChoice(); });
            pMmLayout->addWidget(pMm);
        }
        // 20261126 ZJH 量已知尺寸算这台相机的像素当量
        auto* pKnownCamera =
            named(new QPushButton(QStringLiteral("量已知尺寸算"), pMmRow), QStringLiteral("btnKnownSizeCamera"),
                  QStringLiteral("钉一张有已知尺寸的图，选量这段的工具（卡尺边对、找圆、几何运算距离）、填真实尺寸，"
                                 "算出这台相机每像素多少毫米（可撤销）"));
        connect(pKnownCamera, &QPushButton::clicked, this, [this] {
            auto* pDialog = new KnownSizeDialog(m_ctrl, true, window());
            pDialog->setAttribute(Qt::WA_DeleteOnClose);
            pDialog->open();
        });
        pMmLayout->addWidget(pKnownCamera);
        pMmLayout->addStretch(1);
        pBasic->addWidget(pMmRow);
        // 20261119 ZJH 钉着的这一帧是哪张图
        auto* pFrameName = named(new QLabel(m_pRightContent), QStringLiteral("sourceFrame"),
                                 QStringLiteral("钉着的这一帧从哪来：本地图片和文件夹显示文件名，合成图显示序号"));
        pFrameName->setWordWrap(true);
        pBasic->addWidget(pFrameName);
    }
    // 20261119 ZJH 自动生成的参数控件（图上的框靠拖，不生成）；标了“更多”的放进「更多参数」页（有才建）
    QVBoxLayout* pMoreLayout = nullptr;
    for (const ParamDecl& decl : pImpl->params()) {
        if (decl.bAdvanced && !pMoreLayout) {
            pMoreLayout = page(QStringLiteral("moreParams"), QStringLiteral("更多参数"));
        }
        QVBoxLayout* pTarget = decl.bAdvanced ? pMoreLayout : pBasic;  // 20261120 ZJH 行放哪一页
        QWidget* pParentW = pTarget->parentWidget();                   // 20261120 ZJH 控件放哪
        if (decl.eKind == ParamKind::Geometry || decl.strKey == QStringLiteral("trained") ||
            decl.strKey == QStringLiteral("tested")) {
            continue;
        }
        const QString strObj = QStringLiteral("param_%1").arg(decl.strKey);
        // 20261120 ZJH 每行放进一个容器：按条件显示的行（strShowWhen）整行藏起来
        auto* pRowWidget = new QWidget(pParentW);
        pRowWidget->setObjectName(QStringLiteral("row_%1").arg(decl.strKey));
        auto* pRow = new QHBoxLayout(pRowWidget);
        pRow->setContentsMargins(0, 0, 0, 0);
        auto* pLabel = new QLabel(
            decl.strLabel + (decl.strUnit.isEmpty() ? QString() : QStringLiteral("（%1）").arg(decl.strUnit)),
            pParentW);
        pLabel->setToolTip(decl.strTip);
        pLabel->setObjectName(QStringLiteral("rowLabel"));  // 20261120 ZJH 行名（由软件自己定时后面加“自动”）
        pLabel->setProperty("gwTextBase", pLabel->text());
        pRow->addWidget(pLabel);
        const QString strKey = decl.strKey;
        if (decl.eKind == ParamKind::Number || decl.eKind == ParamKind::Integer) {
            auto* pSpin = named(new QDoubleSpinBox(pParentW), strObj, decl.strTip);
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
            auto* pCheck = named(new QCheckBox(pParentW), strObj, decl.strTip);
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
            auto* pCombo = named(new QComboBox(pParentW), strObj, decl.strTip);
            // 20261120 ZJH 选项显示现场叫法，存的是值
            for (int i = 0; i < decl.listOptions.size(); ++i) {
                pCombo->addItem(i < decl.listOptionLabels.size() ? decl.listOptionLabels[i] : decl.listOptions[i],
                                decl.listOptions[i]);
                // 20261120 ZJH 后面版本才做的选项：显示但标灰、选不了，悬停说明
                if (decl.listOptionsLater.contains(decl.listOptions[i])) {
                    setComboItemEnabled(pCombo, i, false, QStringLiteral("后面的版本做，这一版还不能选"));
                }
            }
            connect(pCombo, &QComboBox::activated, this, [this, nToolId, strKey, pCombo](int nIndex) {
                QString strErr;
                if (!m_ctrl.setParam(nToolId, strKey, JsonNode::string(pCombo->itemData(nIndex).toString()), strErr)) {
                    showError(strErr);
                }
            });
            pRow->addWidget(pCombo);
        } else if (decl.eKind == ParamKind::ToolRef) {
            // 20261122 ZJH 选前面的一个工具：列出这个拍照位里排在它前面、类型在 listOptions 里的工具（序号和名字跟
            // 左边工具列表一样），存 "tool:<id>"
            auto* pCombo = named(new QComboBox(pParentW), strObj, decl.strTip);
            pCombo->addItem(QStringLiteral("（选一个）"), QString());
            if (const Shot* pShot = m_ctrl.currentShot()) {
                for (int i = 0; i < pShot->listTools.size(); ++i) {
                    const ToolEntry& other = pShot->listTools[i];
                    // 20261122 ZJH 走到它自己就停：只能选前面的
                    if (other.nId == nToolId) {
                        break;
                    }
                    if (decl.listOptions.contains(other.strType)) {
                        pCombo->addItem(QStringLiteral("%1 %2").arg(i + 1).arg(other.strName),
                                        QStringLiteral("tool:%1").arg(other.nId));
                    }
                }
            }
            connect(pCombo, &QComboBox::activated, this, [this, nToolId, strKey, pCombo](int nIndex) {
                QString strErr;
                if (!m_ctrl.setParam(nToolId, strKey, JsonNode::string(pCombo->itemData(nIndex).toString()), strErr)) {
                    showError(strErr);
                }
            });
            pRow->addWidget(pCombo);
        } else if (decl.eKind == ParamKind::ItemRef) {
            // 20261126 ZJH 选前面某个工具的某一项（变量计算）：列出这个拍照位里排在它前面的工具声明的输出项
            // （“序号 工具名 · 项名”），存 "item:<工具id>.<项键>"
            auto* pCombo = named(new QComboBox(pParentW), strObj, decl.strTip);
            pCombo->addItem(QStringLiteral("（选一个）"), QString());
            if (const Shot* pShot = m_ctrl.currentShot()) {
                for (int i = 0; i < pShot->listTools.size(); ++i) {
                    const ToolEntry& other = pShot->listTools[i];
                    // 20261126 ZJH 走到它自己就停：只能选前面的
                    if (other.nId == nToolId) {
                        break;
                    }
                    const ITool* pOther = m_ctrl.toolImpl(other);
                    for (const ItemDecl& item : pOther ? pOther->items() : QList<ItemDecl>()) {
                        pCombo->addItem(QStringLiteral("%1 %2 · %3").arg(i + 1).arg(other.strName, item.strLabel),
                                        ItemRef{other.nId, item.strKey}.toParam());
                    }
                }
            }
            connect(pCombo, &QComboBox::activated, this, [this, nToolId, strKey, pCombo](int nIndex) {
                QString strErr;
                if (!m_ctrl.setParam(nToolId, strKey, JsonNode::string(pCombo->itemData(nIndex).toString()), strErr)) {
                    showError(strErr);
                }
            });
            pRow->addWidget(pCombo);
        } else {
            auto* pEdit = named(new QLineEdit(pParentW), strObj, decl.strTip);
            connect(pEdit, &QLineEdit::editingFinished, this, [this, nToolId, strKey, pEdit] {
                QString strErr;
                if (!m_ctrl.setParam(nToolId, strKey, JsonNode::string(pEdit->text()), strErr)) {
                    showError(strErr);
                }
            });
            pRow->addWidget(pEdit);
        }
        pTarget->addWidget(pRowWidget);
        // 20261126 ZJH 图像源的曝光下面加一根拖动条（原型有：拖着图就变亮变暗）。曝光范围跨五个数量级，
        // 拖动条按对数走（每格乘 10 的 1/100 次方），细调还用上面的数字框。拖的时候隔一小会儿才下发一次
        // （下发以后软件自动再抓一帧，一格一抓太密），松手时立刻下发最后的值
        if (pTool->strType == QStringLiteral("source") && decl.strKey == QStringLiteral("exposureUs") &&
            decl.dMax > decl.dMin && decl.dMin > 0) {
            const double dLogMin = std::log10(decl.dMin);  // 20261126 ZJH 最左边：曝光下限的对数
            const int nSteps =
                static_cast<int>(std::lround((std::log10(decl.dMax) - dLogMin) * s_nExposureStepsPerDecade));
            auto* pSlider = named(new QSlider(Qt::Horizontal, pParentW), QStringLiteral("exposureSlider"),
                                  QStringLiteral("拖着改曝光：往右越长、图越亮（按倍数走，越往右一格改得越多）；"
                                                 "调机时改了曝光软件自动再抓一帧，图跟着变；细调用上面的数字框"));
            pSlider->setRange(0, nSteps);
            pSlider->setPageStep(s_nExposureStepsPerDecade / 4);
            pSlider->setProperty("gwLogMin", dLogMin);
            // 20261126 ZJH 右栏是滚动区：没点中拖动条时滚轮是用来滚右栏的，不能路过就把曝光改了（评审改）。
            // 点过它（有焦点）以后滚轮才改曝光
            pSlider->setFocusPolicy(Qt::StrongFocus);
            pSlider->installEventFilter(this);
            auto* pApply = new QTimer(pSlider);  // 20261126 ZJH 攒一小会儿再下发
            pApply->setSingleShot(true);
            pApply->setInterval(s_nExposureApplyMs);
            const double dUsMin = decl.dMin, dUsMax = decl.dMax;  // 20261126 ZJH 曝光的上下限（微秒）
            // 20261126 ZJH bHold：这一次下发算不算在“按住拖的这一次”里（定时器那条路看滑块现在是不是按着，松手那条路算）
            const auto apply = [this, nToolId, pSlider, dLogMin, dUsMin, dUsMax](bool bHold) {
                if (m_bRefreshing) {
                    return;
                }
                // 20261126 ZJH 现在的曝光本来就在这一格上（只是点了一下滑块没拖、拖动中已经下发过这个值）：不改。
                // 不然 5000 µs 点一下会被取整成 5010、多一步撤销、多抓一帧（评审改）
                const ToolEntry* pNow = m_ctrl.doc() ? findTool(m_ctrl.doc()->project, nToolId) : nullptr;
                const double dNow = pNow ? m_ctrl.paramsOf(*pNow).number(QStringLiteral("exposureUs")) : 0;
                if (dNow > 0 &&
                    std::lround((std::log10(dNow) - dLogMin) * s_nExposureStepsPerDecade) == pSlider->value()) {
                    return;
                }
                // 20261126 ZJH 拖动条的位置换成微秒，留三位有效数字（数字框里好看，也免得来回换算越走越偏），夹在上下限以内
                const double dRaw = std::pow(10.0, dLogMin + pSlider->value() / double(s_nExposureStepsPerDecade));
                const double dUs = std::clamp(QString::number(dRaw, 'g', 3).toDouble(), dUsMin, dUsMax);
                // 20261126 ZJH 鼠标按住拖的这一次（按下到松手）用同一个 "hold:" 合并键：中间下发多少次、隔多久，
                // 在撤销里都算一步、操作记录只记一条；键盘、滚轮改的照旧按时间窗合并
                const QString strMergeKey =
                    bHold ? QStringLiteral("hold:exposure:%1:%2").arg(nToolId).arg(m_nExposureDragSerial) : QString();
                QString strErr;
                if (!m_ctrl.setParam(nToolId, QStringLiteral("exposureUs"), JsonNode::number(dUs), strErr,
                                     strMergeKey)) {
                    showError(strErr);
                }
            };
            connect(pApply, &QTimer::timeout, this, [pSlider, apply] { apply(pSlider->isSliderDown()); });
            connect(pSlider, &QSlider::valueChanged, this, [this, pApply] {
                // 20261126 ZJH 是软件在刷新数值（不是人拖的）：不下发
                if (!m_bRefreshing && !pApply->isActive()) {
                    pApply->start();
                }
            });
            // 20261126 ZJH 又按下一次：换一个合并键，和上一次拖动分成两步。不另记“正在拖”的状态（松手的消息万一没送到，
            // 状态会一直留着，后面键盘、滚轮的修改就全并进这一步；评审改），要用时现问滑块是不是按着
            connect(pSlider, &QSlider::sliderPressed, this, [this] { ++m_nExposureDragSerial; });
            connect(pSlider, &QSlider::sliderReleased, this, [pApply, apply] {
                pApply->stop();
                apply(true);  // 20261126 ZJH 松手：最后的值立刻下发（还算这一次拖动）
            });
            pTarget->addWidget(pSlider);
        }
    }
    // 20261119 ZJH 工具上的按钮
    for (const ToolAction& action : pImpl->actions()) {
        // 20261120 ZJH 轮廓匹配的〔框住整件〕换成〔绘制训练区域〕〔获取训练图像〕（用户 2026-11-20 定），放在〔训练〕前面
        if (isMatchToolType(pTool->strType) && action.strKey == QStringLiteral("fitbox")) {
            // 20261123 ZJH 多模板（「模板几个」选了多个依次试时才显示）：选在改第几个模板、加一个、删掉这个。
            // 训练框、定位点、掩模、〔训练〕都对着这里选的那个模板
            auto* pModelRowWidget = named(new QWidget(m_pRightContent), QStringLiteral("modelRow"), QString());
            // 20261123 ZJH 两行：上面“模板 + 下拉”，下面两个按钮（排一行右栏放不下）
            auto* pModelLines = new QVBoxLayout(pModelRowWidget);
            pModelLines->setContentsMargins(0, 0, 0, 0);
            auto* pModelRow = new QHBoxLayout();
            pModelRow->addWidget(named(new QLabel(QStringLiteral("模板"), pModelRowWidget),
                                       QStringLiteral("modelLabel"),
                                       QStringLiteral("这个工具有几个模板、现在改的是哪一个")));
            auto* pModelPick = named(new QComboBox(pModelRowWidget), QStringLiteral("modelPick"),
                                     QStringLiteral("现在改的是第几个模板：训练框、定位点、掩模、〔训练〕都对着它；"
                                                    "换过去时把它的训练图调回来。运行时按 1、2…的顺序试"));
            connect(pModelPick, &QComboBox::activated, this, [this, nToolId, pModelPick](int nIndex) {
                QString strErr;
                if (!m_ctrl.runAction(nToolId, QStringLiteral("modelPick%1").arg(pModelPick->itemData(nIndex).toInt()),
                                      strErr)) {
                    showError(strErr);
                    return;
                }
                // 20261123 ZJH 换过去的模板训练过：把它的训练图调回来（没训练的新模板留着当前的图，在上面训练）
                QString strNoImage;
                m_ctrl.showTrainImage(strNoImage);
            });
            pModelRow->addWidget(pModelPick, 1);
            pModelLines->addLayout(pModelRow);
            auto* pModelButtons = new QHBoxLayout();
            for (const auto& [strObj, strText, strKey, strTip] :
                 {std::tuple{
                      QStringLiteral("btnModelAdd"), QStringLiteral("加一个"), QStringLiteral("modelAdd"),
                      QStringLiteral("再加一个模板（最多 4 个）：训练框、定位点照搬当前这个；钉住另一种样子的图，"
                                     "把框挪到件上、定位点放到件上同一个地方，再点〔训练〕")},
                  std::tuple{QStringLiteral("btnModelDel"), QStringLiteral("删掉这个"), QStringLiteral("modelDel"),
                             QStringLiteral("删掉现在这个模板，后面的往前挪一个号；只剩一个时不能删")}}) {
                auto* pButton = named(new QPushButton(strText, pModelRowWidget), strObj, strTip);
                connect(pButton, &QPushButton::clicked, this, [this, nToolId, strKey] {
                    QString strErr;
                    if (!m_ctrl.runAction(nToolId, strKey, strErr)) {
                        showError(strErr);
                    }
                });
                pModelButtons->addWidget(pButton);
            }
            pModelLines->addLayout(pModelButtons);
            pBasic->addWidget(pModelRowWidget);
            auto* pDrawRow = new QHBoxLayout();
            auto* pDrawBox =
                named(new QPushButton(QStringLiteral("绘制训练区域"), m_pRightContent), QStringLiteral("btnDrawBox"),
                      QStringLiteral("按下后在图上拖出训练区域；画好后四个角都能拖，上边外面的圆点可以转方向"));
            pDrawBox->setCheckable(true);
            connect(pDrawBox, &QPushButton::clicked, this, [this] {
                m_nBrushMode = 0;
                m_pCanvas->setBrush(0, m_dBrushRadius);
                m_pCanvas->setDrawMode(m_pCanvas->drawMode() == 1 ? 0 : 1);
                refreshCenter();
                updateToolPanelValues();
            });
            auto* pTrainImage =
                named(new QPushButton(QStringLiteral("获取训练图像"), m_pRightContent), QStringLiteral("btnTrainImage"),
                      QStringLiteral("把训练时用的那张图调回来，显示训练区域和搜索区域，可以接着改"));
            connect(pTrainImage, &QPushButton::clicked, this, [this] {
                QString strErr;
                if (!m_ctrl.showTrainImage(strErr)) {
                    showError(strErr);
                }
            });
            pDrawRow->addWidget(pDrawBox);
            pDrawRow->addWidget(pTrainImage);
            pBasic->addLayout(pDrawRow);
            continue;
        }
        // 20261126 ZJH 点胶：〔画胶路〕〔沿胶自动描〕两个都是按下后在图上画（自动描是框一块）
        if (pTool->strType == QStringLiteral("glue") && action.strKey == QStringLiteral("autotrace")) {
            auto* pPathRow = new QHBoxLayout();
            auto* pDrawPath = named(
                new QPushButton(QStringLiteral("画胶路"), m_pRightContent), QStringLiteral("btnDrawPath"),
                QStringLiteral("按下后在好件图上沿胶的中线一个点一个点点出来：按住 Ctrl 点的是圆弧经过的点（和前后"
                               "两个点定一段圆弧），双击或右键结束，Esc 不要了；画好后点能拖，拖线挪整条"));
            auto* pTrace = named(new QPushButton(action.strLabel, m_pRightContent),
                                 QStringLiteral("act_%1").arg(action.strKey), action.strTip);
            for (auto [pButton, nMode] : {std::pair{pDrawPath, 3}, std::pair{pTrace, 4}}) {
                pButton->setCheckable(true);
                connect(pButton, &QPushButton::clicked, this, [this, nMode = nMode] {
                    m_nBrushMode = 0;
                    m_pCanvas->setBrush(0, m_dBrushRadius);
                    m_pCanvas->setDrawMode(m_pCanvas->drawMode() == nMode ? 0 : nMode);
                    m_pCanvas->setFocus();  // 20261126 ZJH 收 Esc
                    refreshCenter();
                    updateToolPanelValues();
                });
                pPathRow->addWidget(pButton);
            }
            pBasic->addLayout(pPathRow);
            continue;
        }
        // 20261126 ZJH 深度学习：〔导入模型包〕先选目录；〔存图给标注〕目录没填时先选
        // 20261127 ZJH AI 找线的这两个按钮一样办
        if ((pTool->strType == QStringLiteral("dl") || pTool->strType == QStringLiteral("ailine")) &&
            (action.strKey == QStringLiteral("import") || action.strKey == QStringLiteral("saveLabel"))) {
            auto* pButton = named(new QPushButton(action.strLabel, m_pRightContent),
                                  QStringLiteral("act_%1").arg(action.strKey), action.strTip);
            connect(pButton, &QPushButton::clicked, this, [this, nToolId, strKey = action.strKey] {
                const bool bImport = strKey == QStringLiteral("import");
                const ToolEntry* pNow = m_ctrl.currentTool();
                if (!pNow) {
                    return;
                }
                const QString strLabelDir = m_ctrl.paramsOf(*pNow).text(QStringLiteral("labelDir"));
                QString strDir;  // 20261126 ZJH 选的目录
                if (bImport || strLabelDir.isEmpty()) {
                    const QString strTitle =
                        bImport ? QStringLiteral("选模型包的目录") : QStringLiteral("选存图给标注的目录");
                    strDir = m_fnPickPath ? m_fnPickPath(true, QString())
                                          : QFileDialog::getExistingDirectory(this, strTitle, QString());
                    if (strDir.isEmpty()) {
                        return;  // 20261126 ZJH 没选
                    }
                }
                QString strErr, strNote;
                const QString strKeyDir = bImport ? QStringLiteral("packageDir") : QStringLiteral("labelDir");
                if ((!strDir.isEmpty() && !m_ctrl.setParam(nToolId, strKeyDir, JsonNode::string(strDir), strErr)) ||
                    !m_ctrl.runAction(nToolId, strKey, strErr, &strNote)) {
                    showError(strErr);
                } else if (!bImport) {
                    Q_EMIT m_ctrl.toast(QStringLiteral("存好了，在 %1").arg(strDir.isEmpty() ? strLabelDir : strDir));
                }
            });
            pBasic->addWidget(pButton);
            continue;
        }
        // 20261123 ZJH 多模板的加、换、删画在上面「模板」那一行
        if (isMatchToolType(pTool->strType) && action.strKey.startsWith(QStringLiteral("model"))) {
            continue;
        }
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
        pBasic->addWidget(pButton);
    }
    // 20261119 ZJH 轮廓匹配：训练状态、定位点的数字、画笔掩模、模板缩略图（训练框只在图上拖）
    if (isMatchToolType(pTool->strType)) {
        QVBoxLayout* pMask = page(QStringLiteral("pageMask"), QStringLiteral("掩模"));  // 20261120 ZJH 画笔掩模页
        auto* pTrainState = named(new QLabel(m_pRightContent), QStringLiteral("trainState"),
                                  QStringLiteral("模板训练过没有、是在哪个品种上训练的"));
        pTrainState->setWordWrap(true);
        pBasic->addWidget(pTrainState);
        // 20261120 ZJH 定位点：两个数 + 〔放到中心〕
        // 20261122 ZJH 说明折行：真字体下一行 312 像素，不折行会把右栏撑出横向滚动（离屏用例的字体窄，看不出来）
        auto* pOriginTitle =
            new QLabel(QStringLiteral("定位点（找到件时报的就是这个点；图上可以直接拖）"), m_pRightContent);
        pOriginTitle->setWordWrap(true);
        pBasic->addWidget(pOriginTitle);
        auto* pOriginRow = new QHBoxLayout();
        for (const auto& [strObj, strLabel, strTip] :
             {std::tuple{QStringLiteral("origin_x"), QStringLiteral("X"), QStringLiteral("定位点的横坐标")},
              std::tuple{QStringLiteral("origin_y"), QStringLiteral("Y"), QStringLiteral("定位点的纵坐标")}}) {
            pOriginRow->addWidget(new QLabel(strLabel, m_pRightContent));
            auto* pSpin = named(new QDoubleSpinBox(m_pRightContent), strObj, strTip);
            pSpin->setDecimals(2);
            pSpin->setRange(-100000, 100000);
            pSpin->setKeyboardTracking(false);
            connect(pSpin, &QDoubleSpinBox::valueChanged, this, [this, nToolId](double) {
                if (m_bRefreshing) {
                    return;
                }
                auto* pX = m_pRightContent->findChild<QDoubleSpinBox*>(QStringLiteral("origin_x"));
                auto* pY = m_pRightContent->findChild<QDoubleSpinBox*>(QStringLiteral("origin_y"));
                QString strErr;
                if (pX && pY &&
                    !m_ctrl.setParam(
                        nToolId, QStringLiteral("origin"),
                        JsonNode::object({{"x", JsonNode::number(pX->value())}, {"y", JsonNode::number(pY->value())}}),
                        strErr, QStringLiteral("originnum:%1").arg(nToolId))) {
                    showError(strErr);
                    updateToolPanelValues();
                }
            });
            pOriginRow->addWidget(pSpin);
        }
        auto* pCenter = named(new QPushButton(QStringLiteral("放到中心"), m_pRightContent),
                              QStringLiteral("btnOriginCenter"), QStringLiteral("把定位点放到训练框中心"));
        connect(pCenter, &QPushButton::clicked, this, [this, nToolId] {
            const ToolEntry* pNow = m_ctrl.currentTool();
            if (!pNow) {
                return;
            }
            const ParamSet paramsNow = m_ctrl.paramsOf(*pNow);  // 20261120 ZJH 留一份，下面的指针才不悬空
            const JsonNode* pBox = paramsNow.value(QStringLiteral("box"));
            QString strErr;
            if (!m_ctrl.setParam(nToolId, QStringLiteral("origin"),
                                 JsonNode::object({{"x", JsonNode::number(numOf(pBox, "x"))},
                                                   {"y", JsonNode::number(numOf(pBox, "y"))}}),
                                 strErr)) {
                showError(strErr);
            }
        });
        pOriginRow->addWidget(pCenter);
        pBasic->addLayout(pOriginRow);
        // 20261120 ZJH 搜索范围一行（〔全图找〕〔绘制搜索区域〕）放基本页定位点下面（用户 2026-11-20 定，不单占一页）；
        // 两个控件在后面建好再放进来
        auto* pSearch = new QHBoxLayout();
        pBasic->addLayout(pSearch);
        // 20261120 ZJH 模板特征图：训练图上训练区域那一块，叠上模板用来匹配的轮廓（用户 2026-11-20 定放在基本页）
        auto* pThumb = named(new QLabel(m_pRightContent), QStringLiteral("modelThumb"),
                             QStringLiteral("模板特征：训练图上训练区域那一块，绿线是用来匹配的轮廓（训练后显示）"));
        pThumb->setMinimumHeight(160);
        pThumb->setAlignment(Qt::AlignCenter);
        pThumb->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);  // 20261120 ZJH 宽度不让图片撑大（右栏放得下）
        pBasic->addWidget(pThumb);
        // 20261120 ZJH 画笔掩模：涂掉 / 擦回、笔的大小、清空
        // 20261122 ZJH 说明折行（同定位点那行）
        auto* pMaskTitle =
            new QLabel(QStringLiteral("画笔掩模（训练时不学涂掉的地方；改了要重新训练）"), m_pRightContent);
        pMaskTitle->setWordWrap(true);
        pMask->addWidget(pMaskTitle);
        auto* pBrushRow = buildBrushRow(
            nToolId, QStringLiteral("按下后在图上拖：涂掉训练框里不要学的地方（网纹、字、划痕）；再点一下收起画笔"));
        pMask->addLayout(pBrushRow);
        // 20261120 ZJH 全部涂掉：整个训练区域涂满，再用〔擦回〕把要的地方擦出来（框里要学的东西少时更省事）
        auto* pMaskAll =
            named(new QPushButton(QStringLiteral("全部涂掉"), m_pRightContent), QStringLiteral("btnMaskAll"),
                  QStringLiteral("把整个训练区域涂掉，再用〔擦回〕把要学的地方擦出来（可撤销）"));
        connect(pMaskAll, &QPushButton::clicked, this, [this, nToolId] {
            const ToolEntry* pNow = m_ctrl.currentTool();
            if (!pNow) {
                return;
            }
            const ParamSet paramsNow = m_ctrl.paramsOf(*pNow);  // 20261120 ZJH 留一份，下面的指针才不悬空
            const JsonNode* pBox = paramsNow.value(QStringLiteral("box"));
            // 20261120 ZJH 一笔圆盖住整个训练区域（半径 = 半对角线 + 1），接在已有的笔画后面
            std::vector<JsonNode> listDots;
            if (const JsonNode* pMaskNow = paramsNow.value(QStringLiteral("mask")); pMaskNow && pMaskNow->isArray()) {
                listDots = pMaskNow->items();
            }
            listDots.push_back(
                JsonNode::object({{"x", JsonNode::number(numOf(pBox, "x"))},
                                  {"y", JsonNode::number(numOf(pBox, "y"))},
                                  {"r", JsonNode::number(std::hypot(numOf(pBox, "w"), numOf(pBox, "h")) / 2 + 1)},
                                  {"e", JsonNode::boolean(false)}}));
            QString strErr;
            if (!m_ctrl.setParam(nToolId, QStringLiteral("mask"), JsonNode::array(std::move(listDots)), strErr)) {
                showError(strErr);
            }
        });
        pMask->addWidget(pMaskAll);
        auto* pMaskNote = named(new QLabel(m_pRightContent), QStringLiteral("maskNote"),
                                QStringLiteral("掩模画了多少笔；红色是涂掉的地方"));
        pMask->addWidget(pMaskNote);
        // 20261119 ZJH 搜索范围：全图，或者只在一块矩形里找。20261120 ZJH 不填数：在图上画、拖（四个角都能拖）
        auto* pWhole =
            named(new QCheckBox(QStringLiteral("全图找"), m_pRightContent), QStringLiteral("searchWhole"),
                  QStringLiteral("打勾：整张图里找工件；去掉勾：只在下面的范围里找，更快，也不会认到范围外的东西"));
        connect(pWhole, &QCheckBox::toggled, this, [this, nToolId](bool bWhole) {
            if (m_bRefreshing) {
                return;
            }
            JsonNode search = rectParam(0, 0, 0, 0);  // 20261119 ZJH 宽高为 0 = 全图
            // 20261119 ZJH 去掉勾：先给一个缺省范围（训练框放大一倍，夹在图里）
            if (!bWhole) {
                const Frame* pFrame = m_ctrl.pinnedFrame();  // 20261125 ZJH 分段时是本段相机的那张
                const ToolEntry* pNow = m_ctrl.currentTool();
                // 20261119 ZJH 没有图不知道范围该多大
                if (!pFrame || !pNow) {
                    Q_EMIT m_ctrl.toast(QStringLiteral("先抓一帧再设搜索范围"));
                    updateToolPanelValues();
                    return;
                }
                const Image& image = pFrame->image;
                const ParamSet paramsNow = m_ctrl.paramsOf(*pNow);
                const JsonNode* pBox = paramsNow.value(QStringLiteral("box"));
                double dLeft = std::max(0.0, numOf(pBox, "x") - numOf(pBox, "w"));
                double dRight = std::min(image.width() - 1.0, numOf(pBox, "x") + numOf(pBox, "w"));
                double dTop = std::max(0.0, numOf(pBox, "y") - numOf(pBox, "h"));
                double dBottom = std::min(image.height() - 1.0, numOf(pBox, "y") + numOf(pBox, "h"));
                // 20261119 ZJH 训练框在图外面：退回整张图那么大
                if (dRight <= dLeft || dBottom <= dTop) {
                    dLeft = 0;
                    dTop = 0;
                    dRight = image.width() - 1.0;
                    dBottom = image.height() - 1.0;
                }
                search = rectParam((dLeft + dRight) / 2, (dTop + dBottom) / 2, dRight - dLeft, dBottom - dTop);
            }
            QString strErr;
            const ToolEntry* pNamed = m_ctrl.currentTool();
            // 20261122 ZJH 写的是图像坐标，frame 一起改成图像坐标；提交后重挂跟随时换到该跟的定位工具坐标系
            if (!m_ctrl.setParams(nToolId,
                                  {{QStringLiteral("search"), search},
                                   {QStringLiteral("frame"), JsonNode::string(QStringLiteral("image"))}},
                                  QStringLiteral("改「%1」的搜索范围").arg(pNamed ? pNamed->strName : QString()),
                                  strErr, QString())) {
                showError(strErr);
                updateToolPanelValues();
            }
        });
        pSearch->addWidget(pWhole);
        auto* pDrawSearch =
            named(new QPushButton(QStringLiteral("绘制搜索区域"), m_pRightContent), QStringLiteral("btnDrawSearch"),
                  QStringLiteral("按下后在图上拖出搜索区域（只在这块里找，图上的蓝色虚线框）；画好后四个角都能拖、"
                                 "拖边能挪；勾着〔全图找〕时不用它"));
        pDrawSearch->setCheckable(true);
        connect(pDrawSearch, &QPushButton::clicked, this, [this] {
            m_nBrushMode = 0;
            m_pCanvas->setBrush(0, m_dBrushRadius);
            m_pCanvas->setDrawMode(m_pCanvas->drawMode() == 2 ? 0 : 2);
            refreshCenter();
            updateToolPanelValues();
        });
        pSearch->addWidget(pDrawSearch, 1);  // 20261120 ZJH 按钮占满这一行剩下的宽
    }
    // 20261126 ZJH 深度学习：导入了哪个模型包、什么种类；20261127 ZJH AI 找线：现在用的是自带的还是哪个模型包
    if (pTool->strType == QStringLiteral("dl") || pTool->strType == QStringLiteral("ailine")) {
        auto* pPackage = named(new QLabel(m_pRightContent), QStringLiteral("dlPackage"),
                               QStringLiteral("导入的模型包和它的种类；换包再按〔导入模型包〕"));
        pPackage->setWordWrap(true);
        pBasic->insertWidget(0, pPackage);
    }
    // 20261126 ZJH 区域类工具：掩模页（画笔涂掉区域里不要看的地方，跟着区域走）
    if (isRegionTool(pImpl)) {
        QVBoxLayout* pMask = page(QStringLiteral("pageMask"), QStringLiteral("掩模"));
        auto* pMaskTitle =
            new QLabel(QStringLiteral("画笔掩模（涂掉的地方不看；跟着区域一起挪、转、跟随定位）"), m_pRightContent);
        pMaskTitle->setToolTip(QStringLiteral("按〔涂掉〕后在图上拖，涂掉区域里不要看的地方；〔擦回〕把涂多的擦掉"));
        pMaskTitle->setWordWrap(true);
        pMask->addWidget(pMaskTitle);
        pMask->addLayout(buildBrushRow(
            nToolId, QStringLiteral("按下后在图上拖：涂掉区域里不要看的地方（字、孔、边上的亮线）；再点一下收起画笔")));
        pMask->addWidget(named(new QLabel(m_pRightContent), QStringLiteral("maskNote"),
                               QStringLiteral("掩模画了多少笔；红色是涂掉的地方")));
        pMask->addStretch(1);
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
            const ParamSet paramsJudge = m_ctrl.paramsOf(*m_ctrl.currentTool());  // 20261120 ZJH 留一份再取指针
            const JsonNode* pLimits = paramsJudge.value(QStringLiteral("limits"));
            JsonNode limits = pLimits ? *pLimits : JsonNode::object();
            JsonNode entry =
                limits.find(strKey) && limits.find(strKey)->isObject() ? *limits.find(strKey) : JsonNode::object();
            if (nCol == 4) {
                entry.set(QStringLiteral("on"), JsonNode::boolean(pTable->item(nRow, 4)->checkState() == Qt::Checked));
            } else {
                bool bOk = false;
                const double dValue = pTable->item(nRow, nCol)->text().toDouble(&bOk);
                if (!bOk) {
                    showError(QStringLiteral("判定：%1 的%2要填数字")
                                  .arg(pTable->item(nRow, 0)->text(),
                                       nCol == 2 ? QStringLiteral("下限") : QStringLiteral("上限")));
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
        pBasic->addWidget(pTable);
        auto* pWarn = named(new QLabel(m_pRightContent), QStringLiteral("judgeWarn"), QStringLiteral("上下限的提醒"));
        pWarn->setWordWrap(true);
        pBasic->addWidget(pWarn);
    }
    // 20261119 ZJH 发送结果：会写哪些寄存器
    if (pTool->strType == QStringLiteral("send")) {
        auto* pRegs = named(new QLabel(m_pRightContent), QStringLiteral("sendRegs"),
                            QStringLiteral("这个工具会写哪些 PLC 寄存器"));
        pRegs->setWordWrap(true);
        pBasic->addWidget(pRegs);
        auto* pSee =
            named(new QPushButton(QStringLiteral("看指令清单"), m_pRightContent), QStringLiteral("btnSeePlcList"),
                  QStringLiteral("看整张 PLC 寄存器对照表：PLC 写什么、视觉写什么、指令码、拍照号"));
        connect(pSee, &QPushButton::clicked, this, [this] { m_ctrl.setView(AppController::View::PlcList); });
        pBasic->addWidget(pSee);
    }
    for (int i = 0; i < pTabs->count(); ++i) {
        qobject_cast<QVBoxLayout*>(pTabs->widget(i)->layout())->addStretch(1);
    }
    pTabs->setCurrentIndex(std::clamp(m_mapTabIndex.value(pTool->strType, 0), 0, pTabs->count() - 1));
    connect(pTabs, &QTabWidget::currentChanged, this,
            [this, strType = pTool->strType](int nIndex) { m_mapTabIndex.insert(strType, nIndex); });
    m_pRightLayout->addStretch(1);
    updateToolPanelValues();
}

void SetupView::updateToolPanelValues() {
    const ToolEntry* pTool = m_ctrl.currentTool();
    if (!pTool) {
        return;
    }
    updateCameraMmEnabled();  // 20261126 ZJH 图像源面板：做过九点标定的相机，像素当量那两格标灰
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
    if (auto* pScope = m_pRightContent->findChild<QLabel*>(QStringLiteral("toolScope"))) {
        QString strRecipe =
            QStringLiteral("当前品种");  // 20261126 ZJH 当前品种写成“品种 号「名字」”（和钉图条右边一样）
        if (const Document* pDoc = m_ctrl.doc()) {
            const auto itRecipe = pDoc->mapRecipes.constFind(m_ctrl.currentRecipeNo());
            // 20261126 ZJH 找得到当前品种：写出号和名字
            if (itRecipe != pDoc->mapRecipes.constEnd()) {
                strRecipe = QStringLiteral("品种 %1「%2」").arg(itRecipe->nNo).arg(itRecipe->strName);
            }
        }
        // 20261126 ZJH 图像源：用哪台相机、曝光、增益存在品种里；相机出什么图、触发、像素当量是方案里相机的设置
        pScope->setText(pTool->strType == QStringLiteral("source")
                            ? QStringLiteral("归「品种」：这个图像源取哪台相机的图、曝光、增益，只改%1。\n"
                                             "归「方案」：相机出什么图、触发、像素当量，所有品种共用。")
                                  .arg(strRecipe)
                            : QStringLiteral("参数归「品种」：只改%1，别的品种不动。").arg(strRecipe));
    }
    if (auto* pSource = m_pRightContent->findChild<QComboBox*>(QStringLiteral("cameraSource"))) {
        const int nUsed = m_ctrl.currentCameraId();  // 20261119 ZJH 实际取图的相机；20261125 ZJH 分段时是本段的
        const int nPathRow = static_cast<int>(synthPresetNames().size());  // 20261119 ZJH “当前本地路径”那一项的行号
        for (const Camera& camera : m_ctrl.doc()->project.listCameras) {
            if (nUsed <= 0 || camera.nId != nUsed) {
                continue;
            }
            // 20261125 ZJH 像素当量
            if (auto* pMmX = m_pRightContent->findChild<QDoubleSpinBox*>(QStringLiteral("cameraMmX"))) {
                pMmX->setValue(camera.dMmPerPxX);
            }
            if (auto* pMmY = m_pRightContent->findChild<QDoubleSpinBox*>(QStringLiteral("cameraMmY"))) {
                pMmY->setValue(camera.dMmPerPxY);
            }
            // 20261127 ZJH 图像方向
            if (auto* pOrient = m_pRightContent->findChild<QComboBox*>(QStringLiteral("cameraOrient"))) {
                pOrient->setCurrentIndex(std::max(0, pOrient->findData(camera.strOrient)));
            }
            // 20261123 ZJH 触发设置那一行：只有真相机有
            if (auto* pTrigRow = m_pRightContent->findChild<QWidget*>(QStringLiteral("triggerRow"))) {
                pTrigRow->setVisible(camera.strKind == QStringLiteral("hik"));
                auto setData = [this](const QString& strObj, const QString& strValue) {
                    if (auto* pCombo = m_pRightContent->findChild<QComboBox*>(strObj)) {
                        pCombo->setCurrentIndex(std::max(0, pCombo->findData(strValue)));
                    }
                };
                setData(QStringLiteral("cameraTrigger"), camera.strTrigger);
                setData(QStringLiteral("cameraLine"), camera.strLine);
                setData(QStringLiteral("cameraEdge"), camera.strEdge);
                if (auto* pTimeout = m_pRightContent->findChild<QSpinBox*>(QStringLiteral("cameraGrabTimeout"))) {
                    pTimeout->setValue(camera.nGrabTimeoutMs);
                }
                if (auto* pLine = m_pRightContent->findChild<QComboBox*>(QStringLiteral("cameraLine"))) {
                    pLine->setEnabled(camera.strTrigger == QStringLiteral("hardware"));
                }
                if (auto* pEdge = m_pRightContent->findChild<QComboBox*>(QStringLiteral("cameraEdge"))) {
                    pEdge->setEnabled(camera.strTrigger == QStringLiteral("hardware"));
                }
            }
            // 20261123 ZJH 海康：选中这台（没枚举到时路径那一项写序列号）
            if (camera.strKind == QStringLiteral("hik")) {
                const int nIndex = pSource->findData(QStringLiteral("hik:%1").arg(camera.strSource));
                if (nIndex >= 0) {
                    pSource->setCurrentIndex(nIndex);
                } else {
                    pSource->setItemText(nPathRow, QStringLiteral("海康：%1（现在没找到）").arg(camera.strSource));
                    pSource->setItemData(nPathRow, QString());
                    pSource->setCurrentIndex(nPathRow);
                }
                continue;
            }
            // 20261119 ZJH 合成图：选中对应的预设，路径那一项清空
            if (camera.strSource.startsWith(QStringLiteral("synth:"))) {
                pSource->setItemText(nPathRow, QStringLiteral("（没用本地图片）"));
                pSource->setItemData(nPathRow, QString());
                pSource->setItemData(nPathRow, QString(), Qt::ToolTipRole);
                const int nIndex = pSource->findData(camera.strSource);
                if (nIndex >= 0) {
                    pSource->setCurrentIndex(nIndex);
                }
                continue;
            }
            // 20261119 ZJH 本地图片或文件夹：路径那一项显示名字，悬停看全路径
            const QFileInfo info(camera.strSource);
            pSource->setItemText(
                nPathRow,
                (info.isDir() ? QStringLiteral("图片文件夹：%1") : QStringLiteral("图片：%1")).arg(info.fileName()));
            pSource->setItemData(nPathRow, camera.strSource);
            pSource->setItemData(nPathRow, QDir::toNativeSeparators(camera.strSource), Qt::ToolTipRole);
            pSource->setCurrentIndex(nPathRow);
        }
    }
    if (auto* pFrameName = m_pRightContent->findChild<QLabel*>(QStringLiteral("sourceFrame"))) {
        const Frame* pFrame = m_ctrl.pinnedFrame();  // 20261125 ZJH 分段时是本段相机的那张
        QString strText = QStringLiteral("还没抓图");
        // 20261127 ZJH 有图：模拟相机写来源（文件名、合成图序号）；真相机的帧没有来源名，写相机的第几帧、几点拍的
        // （原来真相机抓到了图这里还写“还没抓图”，真机测图像方向时发现）
        if (pFrame && !pFrame->isNull()) {
            strText = pFrame->strSourceName.isEmpty() ? QStringLiteral("当前图：相机第 %1 帧，%2")
                                                            .arg(pFrame->nSeq)
                                                            .arg(pFrame->dtTime.toString(QStringLiteral("HH:mm:ss")))
                                                      : QStringLiteral("当前图：%1").arg(pFrame->strSourceName);
        }
        pFrameName->setText(strText);
    }
    // 20261119 ZJH 参数值
    if (pImpl) {
        const QList<ParamDecl> listShowDecls = pImpl->params();
        // 20261126 ZJH 一行该不该显示：条件满足，而且条件里看的那个参数自己的行也显示着。原来只看一层：找线切到
        // 两条边模式后「取哪条边」藏了，选过“最成线的”时「成线容差」还露着；一条线模式下「内边取哪条」藏着，
        // 「亮到几成」却露着（它的缺省值正好满足条件）。nDepth 防声明写成环
        const std::function<bool(const ParamDecl&, int)> fnRowShown = [&](const ParamDecl& decl, int nDepth) {
            if (decl.strShowWhen.isEmpty()) {
                return true;
            }
            const qsizetype nEq = decl.strShowWhen.indexOf(QLatin1Char('='));
            const QString strOther = decl.strShowWhen.left(nEq);
            const QStringList listValues = decl.strShowWhen.mid(nEq + 1).split(QLatin1Char('|'));
            if (nEq <= 0 || !listValues.contains(params.text(strOther))) {
                return false;
            }
            for (const ParamDecl& other : listShowDecls) {
                if (other.strKey == strOther && nDepth < 8) {
                    return fnRowShown(other, nDepth + 1);
                }
            }
            return true;
        };
        for (const ParamDecl& decl : listShowDecls) {
            // 20261120 ZJH 按条件显示的行：另一个参数的值在列出的几个里才显示
            if (!decl.strShowWhen.isEmpty()) {
                if (QWidget* pRowWidget =
                        m_pRightContent->findChild<QWidget*>(QStringLiteral("row_%1").arg(decl.strKey))) {
                    pRowWidget->setVisible(fnRowShown(decl, 0));
                }
            }
            // 20261120 ZJH 按条件能改的行：另一个参数的值不在列出的几个里时整行标灰，悬停说怎么才能改
            if (!decl.strEnableWhen.isEmpty()) {
                if (QWidget* pRowWidget =
                        m_pRightContent->findChild<QWidget*>(QStringLiteral("row_%1").arg(decl.strKey))) {
                    const QString strCond = decl.strEnableWhen;
                    const qsizetype nEq = strCond.indexOf(QLatin1Char('='));
                    const QString strOther = strCond.left(nEq);
                    const QStringList listValues = strCond.mid(nEq + 1).split(QLatin1Char('|'));
                    // 20261120 ZJH 被看的那个参数的声明（布尔值按 true / false 比，没存过用缺省）
                    const QList<ParamDecl> listDecls = pImpl->params();
                    const ParamDecl* pOther = nullptr;
                    for (const ParamDecl& d : listDecls) {
                        if (d.strKey == strOther) {
                            pOther = &d;
                        }
                    }
                    QString strNow = params.text(strOther);
                    if (pOther && pOther->eKind == ParamKind::Bool) {
                        strNow = params.boolean(strOther, pOther->def.toBool()) ? QStringLiteral("true")
                                                                                : QStringLiteral("false");
                    }
                    const bool bEnabled = nEq > 0 && listValues.contains(strNow);
                    pRowWidget->setEnabled(bEnabled);
                    const QString strHow =
                        pOther && pOther->eKind == ParamKind::Bool
                            ? QStringLiteral("（现在由软件自己定：去掉「%1」的勾才能改）").arg(pOther->strLabel)
                            : QStringLiteral("（「%1」改了才能改）").arg(pOther ? pOther->strLabel : strOther);
                    for (QWidget* pChild : pRowWidget->findChildren<QWidget*>()) {
                        const QString strBase = pChild->property("gwTipBase").isValid()
                                                    ? pChild->property("gwTipBase").toString()
                                                    : pChild->toolTip();
                        pChild->setProperty("gwTipBase", strBase);
                        pChild->setToolTip(bEnabled ? strBase : strBase + strHow);
                    }
                    // 20261120 ZJH 由软件自己定的行：名字后面写上“自动”（只标灰看不出是自动还是不能用）
                    if (auto* pName = pRowWidget->findChild<QLabel*>(QStringLiteral("rowLabel"))) {
                        const QString strName = pName->property("gwTextBase").toString();
                        pName->setText(!bEnabled && pOther && pOther->eKind == ParamKind::Bool
                                           ? strName + QStringLiteral("（自动）")
                                           : strName);
                    }
                }
            }
            QWidget* pWidget = m_pRightContent->findChild<QWidget*>(QStringLiteral("param_%1").arg(decl.strKey));
            if (!pWidget) {
                continue;
            }
            if (auto* pSpin = qobject_cast<QDoubleSpinBox*>(pWidget)) {
                pSpin->setValue(params.number(decl.strKey));
                // 20261126 ZJH 曝光的拖动条跟着数值走（人正拖着的时候不动它，免得手里的滑块被拽走）
                auto* pSlider = decl.strKey == QStringLiteral("exposureUs")
                                    ? m_pRightContent->findChild<QSlider*>(QStringLiteral("exposureSlider"))
                                    : nullptr;
                if (pSlider && !pSlider->isSliderDown() && params.number(decl.strKey) > 0) {
                    const double dLogMin = pSlider->property("gwLogMin").toDouble();
                    pSlider->setValue(static_cast<int>(
                        std::lround((std::log10(params.number(decl.strKey)) - dLogMin) * s_nExposureStepsPerDecade)));
                }
            } else if (auto* pCheck = qobject_cast<QCheckBox*>(pWidget)) {
                pCheck->setChecked(params.boolean(decl.strKey, decl.def.toBool()));  // 20261120 ZJH 没存过按缺省
            } else if (auto* pCombo = qobject_cast<QComboBox*>(pWidget)) {
                const int nIndex = pCombo->findData(params.text(decl.strKey));  // 20261120 ZJH 按存的值找那一项
                if (nIndex >= 0) {
                    pCombo->setCurrentIndex(nIndex);
                }
            } else if (auto* pEdit = qobject_cast<QLineEdit*>(pWidget)) {
                pEdit->setText(params.text(decl.strKey));
            }
        }
    }
    // 20261124 ZJH 一图多件的第一个定位工具：「找几个」由拍照位的「最多几件」管，标灰说原因
    if (const Shot* pShotNow = m_ctrl.currentShot(); pShotNow && pShotNow->strPieces == QStringLiteral("multi")) {
        const ToolEntry* pFirstLoc = nullptr;
        for (const ToolEntry& tool : pShotNow->listTools) {
            if (!pFirstLoc && m_ctrl.toolImpl(tool) && m_ctrl.toolImpl(tool)->isLocator()) {
                pFirstLoc = &tool;
            }
        }
        if (pFirstLoc && pFirstLoc->nId == pTool->nId) {
            if (QWidget* pRow = m_pRightContent->findChild<QWidget*>(QStringLiteral("row_count"))) {
                pRow->setEnabled(false);
                for (QWidget* pChild : pRow->findChildren<QWidget*>()) {
                    pChild->setToolTip(QStringLiteral("一图多件时找几个由拍照位设置里的「最多几件」管"));
                }
            }
        }
    }
    // 20261120 ZJH 轮廓匹配：定位点的数字（训练框只在图上拖，用户 2026-11-20 定），训练状态，掩模笔数，画笔按钮
    if (isMatchToolType(pTool->strType)) {
        // 20261120 ZJH 靠“明暗图案”认时，“大小也会变”“横竖比例各自变”“局部会反”这种方式不支持：标灰并说原因
        const bool bNcc = params.text(QStringLiteral("method")) == QStringLiteral("ncc");
        const QString strNoNcc = QStringLiteral("靠“明暗图案”认时不支持；要用先把「靠什么认」改成「轮廓」");
        if (auto* pScale = m_pRightContent->findChild<QComboBox*>(QStringLiteral("param_scaleMode"))) {
            for (const QString& strValue : {QStringLiteral("iso"), QStringLiteral("aniso")}) {
                setComboItemEnabled(pScale, pScale->findData(strValue), !bNcc, strNoNcc);
            }
        }
        if (auto* pPolarity = m_pRightContent->findChild<QComboBox*>(QStringLiteral("param_polarity"))) {
            setComboItemEnabled(pPolarity, pPolarity->findData(QStringLiteral("ignore_local_polarity")), !bNcc,
                                strNoNcc);
        }
        const JsonNode* pBox = params.value(QStringLiteral("box"));
        const JsonNode* pOrigin = params.value(QStringLiteral("origin"));
        const QList<std::pair<QString, double>> listValues{
            {QStringLiteral("origin_x"), pOrigin ? numOf(pOrigin, "x") : numOf(pBox, "x")},
            {QStringLiteral("origin_y"), pOrigin ? numOf(pOrigin, "y") : numOf(pBox, "y")},
        };
        for (const auto& [strObj, dValue] : listValues) {
            if (auto* pSpin = m_pRightContent->findChild<QDoubleSpinBox*>(strObj)) {
                pSpin->setValue(dValue);
            }
        }
        if (auto* pState = m_pRightContent->findChild<QLabel*>(QStringLiteral("trainState"))) {
            const ToolRun* pRun = m_ctrl.toolRun(pTool->nId);
            QString strRecipe;  // 20261120 ZJH 当前品种名
            if (m_ctrl.doc() && m_ctrl.doc()->mapRecipes.contains(m_ctrl.currentRecipeNo())) {
                strRecipe = m_ctrl.doc()->mapRecipes.value(m_ctrl.currentRecipeNo()).strName;
            }
            bool bStale = pRun && pRun->result.nStatus == tool_status::s_nNotTrained;  // 20261120 ZJH 要重新训练
            // 20261123 ZJH 多模板时写上是第几个模板
            const bool bMulti = params.text(QStringLiteral("modelCount")) == QStringLiteral("multi");
            const QString strWhich =
                bMulti ? QStringLiteral("模板 %1 ").arg(static_cast<int>(params.number(QStringLiteral("modelEdit"), 1)))
                       : QString();
            // 20261123 ZJH 说的是别的模板（“模板 2 还没训练”）：这个模板自己照常显示，后面括号里带上那一句
            QString strOther;
            if (bStale && bMulti && pRun->result.strReason.startsWith(QStringLiteral("模板 ")) &&
                !pRun->result.strReason.startsWith(strWhich.trimmed())) {
                bStale = false;
                strOther = QStringLiteral("（%1）").arg(pRun->result.strReason);
            }
            const bool bTrained = params.boolean(QStringLiteral("trained")) && !bStale;
            pState->setText(
                bTrained ? QStringLiteral("%1已训练 · %2%3").arg(strWhich, strRecipe, strOther)
                         : (bStale ? pRun->result.strReason : QStringLiteral("%1还没训练%2").arg(strWhich, strOther)));
            pState->setStyleSheet(bTrained ? QStringLiteral("color: #40d68c;") : QStringLiteral("color: #ffb347;"));
        }
        // 20261123 ZJH 「模板」那一行：选了多个依次试才显示；下拉列出 1～N，选中在改的那个；到 4 个不能再加、只剩 1 个不能删
        if (auto* pModelRow = m_pRightContent->findChild<QWidget*>(QStringLiteral("modelRow"))) {
            const bool bMulti = params.text(QStringLiteral("modelCount")) == QStringLiteral("multi");
            pModelRow->setVisible(bMulti);
            const JsonNode* pOthers = params.value(QStringLiteral("otherModels"));
            const int nTotal = 1 + (pOthers && pOthers->isArray() ? static_cast<int>(pOthers->items().size()) : 0);
            const int nEdit = std::clamp(static_cast<int>(params.number(QStringLiteral("modelEdit"), 1)), 1, nTotal);
            if (auto* pPick = pModelRow->findChild<QComboBox*>(QStringLiteral("modelPick"))) {
                const QSignalBlocker blocker(pPick);
                pPick->clear();
                for (int i = 1; i <= nTotal; ++i) {
                    pPick->addItem(QStringLiteral("模板 %1").arg(i), i);
                }
                pPick->setCurrentIndex(nEdit - 1);
            }
            // 20261123 ZJH 按不了时悬停说为什么
            if (auto* pAdd = pModelRow->findChild<QPushButton*>(QStringLiteral("btnModelAdd"))) {
                pAdd->setEnabled(nTotal < 4);
                pAdd->setToolTip(
                    nTotal < 4
                        ? QStringLiteral("再加一个模板（最多 4 个）：训练框、定位点照搬当前这个；钉住另一种样子的图，"
                                         "把框挪到件上、定位点放到件上同一个地方，再点〔训练〕")
                        : QStringLiteral("已经有 4 个模板了，最多 4 个；要换一种就先删掉一个"));
            }
            if (auto* pDel = pModelRow->findChild<QPushButton*>(QStringLiteral("btnModelDel"))) {
                pDel->setEnabled(nTotal > 1);
                pDel->setToolTip(nTotal > 1
                                     ? QStringLiteral("删掉现在这个模板，后面的往前挪一个号")
                                     : QStringLiteral("只有一个模板，不能删；不要多模板就把「模板几个」选回“一个”"));
            }
        }
    }
    // 20261126 ZJH 掩模笔数、画笔按钮（轮廓匹配、区域类工具都有）
    if (auto* pNote = m_pRightContent->findChild<QLabel*>(QStringLiteral("maskNote"))) {
        const JsonNode* pMask = params.value(QStringLiteral("mask"));
        const qsizetype nDots = pMask && pMask->isArray() ? static_cast<qsizetype>(pMask->items().size()) : 0;
        pNote->setText(nDots > 0 ? QStringLiteral("掩模 %1 个点（红色是涂掉的）").arg(nDots)
                                 : QStringLiteral("没有掩模"));
    }
    if (auto* pPaint = m_pRightContent->findChild<QPushButton*>(QStringLiteral("brushPaint"))) {
        pPaint->setChecked(m_nBrushMode == 1);
    }
    if (auto* pErase = m_pRightContent->findChild<QPushButton*>(QStringLiteral("brushErase"))) {
        pErase->setChecked(m_nBrushMode == 2);
    }
    // 20261120 ZJH 模板特征图：训练图（没存过就用钉图）上训练区域那一块，叠上模板轮廓
    if (auto* pThumb = m_pRightContent->findChild<QLabel*>(QStringLiteral("modelThumb"))) {
        // 20261120 ZJH 按右栏可见宽度出图（标签自己的宽度可能还没排好）
        const QPixmap pix =
            templateFeatureImage(*pTool, params, std::max(80, m_pRightScroll->viewport()->width() - 40), 156);
        if (pix.isNull()) {
            pThumb->setText(params.boolean(QStringLiteral("trained")) ? QStringLiteral("已训练")
                                                                      : QStringLiteral("还没训练"));
        } else {
            pThumb->setPixmap(pix);
        }
    }
    // 20261119 ZJH 搜索范围：宽高都大于 0 才是限定范围，否则全图
    if (auto* pWhole = m_pRightContent->findChild<QCheckBox*>(QStringLiteral("searchWhole"))) {
        const JsonNode* pSearch = params.value(QStringLiteral("search"));
        const bool bLimited = numOf(pSearch, "w") > 0 && numOf(pSearch, "h") > 0;
        pWhole->setChecked(!bLimited);
    }
    // 20261120 ZJH 绘制按钮：正在拖新框时按下
    if (auto* pDrawBox = m_pRightContent->findChild<QPushButton*>(QStringLiteral("btnDrawBox"))) {
        pDrawBox->setChecked(m_pCanvas->drawMode() == 1);
    }
    if (auto* pDrawSearch = m_pRightContent->findChild<QPushButton*>(QStringLiteral("btnDrawSearch"))) {
        pDrawSearch->setChecked(m_pCanvas->drawMode() == 2);
    }
    // 20261126 ZJH 深度学习：模型包名、种类
    if (auto* pPackage = m_pRightContent->findChild<QLabel*>(QStringLiteral("dlPackage"))) {
        const QString strPackage = params.text(QStringLiteral("package"));
        const QString strKind = params.text(QStringLiteral("kind"));
        const QString strKindText = strKind == QStringLiteral("classify")  ? QStringLiteral("分类")
                                    : strKind == QStringLiteral("anomaly") ? QStringLiteral("异常检测")
                                    : strKind == QStringLiteral("segment") ? QStringLiteral("缺陷分割")
                                    : strKind == QStringLiteral("detect")  ? QStringLiteral("目标检测")
                                                                           : strKind;
        pPackage->setText(strPackage.isEmpty() ? QStringLiteral("还没导入模型包")
                                               : QStringLiteral("模型包：%1（%2）").arg(strPackage, strKindText));
        // 20261127 ZJH AI 找线：自带模型不用导入，写清现在用的是哪个
        if (pTool->strType == QStringLiteral("ailine")) {
            const bool bPackage = params.text(QStringLiteral("model")) == QStringLiteral("package");
            pPackage->setText(!bPackage              ? QStringLiteral("用的是自带的通用边缘模型（不用训练）")
                              : strPackage.isEmpty() ? QStringLiteral("还没导入模型包")
                                                     : QStringLiteral("模型包：%1").arg(strPackage));
        }
    }
    // 20261126 ZJH 点胶：正在画胶路、正在框自动描时按下
    if (auto* pDrawPath = m_pRightContent->findChild<QPushButton*>(QStringLiteral("btnDrawPath"))) {
        pDrawPath->setChecked(m_pCanvas->drawMode() == 3);
    }
    if (auto* pTrace = m_pRightContent->findChild<QPushButton*>(QStringLiteral("act_autotrace"))) {
        pTrace->setChecked(m_pCanvas->drawMode() == 4);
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
        // 20261124 ZJH 一图多件：发件数和每件的状态、坐标，不发判定项
        const bool bMulti = m_ctrl.currentShot() && m_ctrl.currentShot()->strPieces == QStringLiteral("multi");
        QStringList listLines{bMulti ? QStringLiteral("发什么：结果码（1 = OK，2 = NG，负数 = 出错）＋ 件数和每件的"
                                                      "状态、X、Y（毫米）、角度")
                                     : QStringLiteral("发什么：结果码（1 = OK，2 = NG，负数 = 出错）＋ 各测量值 ×1000"),
                              QStringLiteral("会写这些寄存器：")};
        const QList<JudgedItem> listItems = m_ctrl.currentShot() && !bMulti
                                                ? judgedForSend(m_ctrl, *m_ctrl.currentShot(), pTool->nId)
                                                : QList<JudgedItem>();
        QList<plc::RegisterRow> listSendRows = plc::registerPlan(
            nBase, listItems, 3,
            !bMulti && m_ctrl.currentShot() && m_ctrl.currentShot()->bCpkToPlc,  // 20261125 ZJH CPK
            pStation ? pStation->plcHandshake : PlcHandshake{},
            m_ctrl.currentShot() && m_ctrl.currentShot()->bPlcRowsCustom ? &m_ctrl.currentShot()->listPlcRows
                                                                         : nullptr);  // 20261125 ZJH 逐行定
        if (bMulti && pStation) {
            listSendRows.append(plc::multiRegisterRows(*pStation));
        }
        for (const plc::RegisterRow& row : listSendRows) {
            // 20261119 ZJH 只列这个工具写的：PLC 写的那几格、心跳不归它
            if (row.strWho != QStringLiteral("视觉写") || row.strField == QStringLiteral("status") ||
                row.strField == QStringLiteral("heartbeat")) {
                continue;
            }
            listLines << QStringLiteral("D%1 %2").arg(row.nAddress).arg(row.strMeaning);
        }
        listLines << (params.boolean(QStringLiteral("tested")) ? QStringLiteral("已测过连通")
                                                               : QStringLiteral("还没测连通"));
        pRegs->setText(listLines.join(QLatin1Char('\n')));
    }
    m_bRefreshing = bWas;
}

// 20261119 ZJH 图上拖框：图像坐标 -> 参数（跟随定位的换到定位工具坐标系）
// 20261120 ZJH 模板特征图：训练图（存了的话，没存用钉图）截训练区域的外接矩形，转成训练区域自己的方向摆正，
// 叠上训练时存下的模板轮廓；没训练过、没图返回空
QPixmap SetupView::templateFeatureImage(const ToolEntry&, const ParamSet& params, int nMaxW, int nMaxH) {
    if (!params.boolean(QStringLiteral("trained"))) {
        return {};
    }
    // 20261120 ZJH 训练图解一次缓存着（2000 万像素解一次要一两百毫秒，刷新很频繁）
    const QByteArray baPng = params.models().value(QStringLiteral("tri"));
    if (!baPng.isEmpty() && baPng != m_baTrainImageKey) {
        QString strErr;
        m_imgTrainCached = decodeImageBytes(baPng, strErr);
        m_baTrainImageKey = baPng;
    }
    Image img = !baPng.isEmpty() ? m_imgTrainCached : Image();
    if (img.isNull()) {
        const Frame* pFrame = m_ctrl.pinnedFrame();  // 20261125 ZJH 分段时是本段相机的那张
        if (!pFrame) {
            return {};
        }
        img = pFrame->image;
    }
    if (img.format() != PixelFormat::Mono8) {
        return {};
    }
    const JsonNode* pBox = params.value(QStringLiteral("box"));
    const double dCx = numOf(pBox, "x"), dCy = numOf(pBox, "y"), dW = numOf(pBox, "w"), dH = numOf(pBox, "h");
    const double dAngle = numOf(pBox, "a");
    if (dW < 2 || dH < 2) {
        return {};
    }
    // 20261120 ZJH 输出图：训练区域摆正后按比例缩到给定大小以内
    const double dScale = std::min(nMaxW / dW, nMaxH / dH);
    QImage out(std::max(1, int(dW * dScale)), std::max(1, int(dH * dScale)), QImage::Format_RGB32);
    out.fill(Qt::black);
    const QImage qimg(img.constData(), img.width(), img.height(), static_cast<int>(img.stride()),
                      QImage::Format_Grayscale8);
    QPainter painter(&out);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.setRenderHint(QPainter::Antialiasing);
    // 20261120 ZJH 训练图坐标 → 输出图：平移到框中心、按框方向转回正、缩放、移到输出图中心
    QTransform xf;
    xf.translate(out.width() / 2.0, out.height() / 2.0);
    xf.scale(dScale, dScale);
    xf.rotate(dAngle);  // 20261120 ZJH 框逆时针转了 a（图像 y 向下时屏幕上是顺时针 −a），转回来
    xf.translate(-dCx, -dCy);
    painter.setTransform(xf);
    painter.drawImage(QPointF(0, 0), qimg);
    // 20261120 ZJH 模板轮廓：训练时存下的（训练图坐标），不靠这次找没找到，一直画
    painter.setPen(QPen(QColor(64, 214, 140), 1.5 / dScale));
    for (const QList<QPointF>& listPts : decodePolylines(params.models().value(QStringLiteral("tcf")))) {
        painter.drawPolyline(QPolygonF(listPts));
    }
    painter.end();
    return QPixmap::fromImage(out);
}

// 20261120 ZJH 图上拖出了新框：1 训练区域（定位点放到中心，方向归 0）、2 搜索区域（夹在图里）
void SetupView::onRectDrawn(int nMode, const QRectF& rcImage) {
    const ToolEntry* pTool = m_ctrl.currentTool();
    // 20261126 ZJH 点胶的自动描框：记下框（图像坐标），按它描
    if (pTool && pTool->strType == QStringLiteral("glue") && nMode == 4) {
        QString strErr, strNote;
        if (!m_ctrl.setParam(pTool->nId, QStringLiteral("traceBox"),
                             rectParam(rcImage.center().x(), rcImage.center().y(), rcImage.width(), rcImage.height()),
                             strErr) ||
            !m_ctrl.runAction(pTool->nId, QStringLiteral("autotrace"), strErr, &strNote)) {
            showError(strErr);
        }
        updateToolPanelValues();
        return;
    }
    if (!pTool || !isMatchToolType(pTool->strType)) {
        return;
    }
    QString strErr;
    if (nMode == 1) {
        const QPointF ptC = rcImage.center();
        const QList<JsonMember> listValues{
            {QStringLiteral("box"), JsonNode::object({{"x", JsonNode::number(ptC.x())},
                                                      {"y", JsonNode::number(ptC.y())},
                                                      {"w", JsonNode::number(rcImage.width())},
                                                      {"h", JsonNode::number(rcImage.height())},
                                                      {"a", JsonNode::number(0)}})},
            {QStringLiteral("origin"),
             JsonNode::object({{"x", JsonNode::number(ptC.x())}, {"y", JsonNode::number(ptC.y())}})}};
        if (!m_ctrl.setParams(pTool->nId, listValues, QStringLiteral("绘制「%1」的训练区域").arg(pTool->strName),
                              strErr, QString())) {
            showError(strErr);
        }
    } else if (nMode == 2) {
        const Frame* pFrame = m_ctrl.pinnedFrame();  // 20261125 ZJH 分段时是本段相机的那张
        QRectF rc = rcImage;
        if (pFrame) {
            rc = rc.intersected(QRectF(0, 0, pFrame->image.width(), pFrame->image.height()));
        }
        if (rc.width() < 8 || rc.height() < 8) {
            showError(QStringLiteral("搜索区域太小或画到图外面了"));
            return;
        }
        if (!m_ctrl.setParams(
                pTool->nId,
                // 20261122 ZJH 图像坐标，frame 一起改成图像坐标（提交后重挂跟随时换算）
                {{QStringLiteral("search"), rectParam(rc.center().x(), rc.center().y(), rc.width(), rc.height())},
                 {QStringLiteral("frame"), JsonNode::string(QStringLiteral("image"))}},
                QStringLiteral("绘制「%1」的搜索区域").arg(pTool->strName), strErr, QString())) {
            showError(strErr);
        }
    }
    updateToolPanelValues();
}

// 20261126 ZJH 画笔一行：〔涂掉〕〔擦回〕笔大小〔清空〕（轮廓匹配、区域类工具共用）
QHBoxLayout* SetupView::buildBrushRow(int nToolId, const QString& strPaintTip) {
    auto* pBrushRow = new QHBoxLayout();
    auto* pPaint =
        named(new QPushButton(QStringLiteral("涂掉"), m_pRightContent), QStringLiteral("brushPaint"), strPaintTip);
    auto* pErase = named(new QPushButton(QStringLiteral("擦回"), m_pRightContent), QStringLiteral("brushErase"),
                         QStringLiteral("按下后在图上拖：把涂多了的地方擦回来；再点一下收起画笔"));
    pPaint->setCheckable(true);
    pErase->setCheckable(true);
    const auto setMode = [this](int nMode) {
        m_nBrushMode = nMode;
        m_pCanvas->setBrush(nMode, m_dBrushRadius);
        updateToolPanelValues();
    };
    connect(pPaint, &QPushButton::clicked, this, [setMode, this] { setMode(m_nBrushMode == 1 ? 0 : 1); });
    connect(pErase, &QPushButton::clicked, this, [setMode, this] { setMode(m_nBrushMode == 2 ? 0 : 2); });
    pBrushRow->addWidget(pPaint);
    pBrushRow->addWidget(pErase);
    auto* pSizeLabel = new QLabel(QStringLiteral("笔大小"), m_pRightContent);
    pSizeLabel->setToolTip(QStringLiteral("画笔的半径（图像像素）"));
    pBrushRow->addWidget(pSizeLabel);
    auto* pSize =
        named(new QDoubleSpinBox(m_pRightContent), QStringLiteral("brushSize"), QStringLiteral("笔的半径（图像像素）"));
    pSize->setDecimals(0);
    pSize->setRange(1, 1000);
    pSize->setValue(m_dBrushRadius);
    connect(pSize, &QDoubleSpinBox::valueChanged, this, [this](double dValue) {
        m_dBrushRadius = dValue;
        m_pCanvas->setBrush(m_nBrushMode, m_dBrushRadius);
    });
    pBrushRow->addWidget(pSize);
    auto* pClear = named(new QPushButton(QStringLiteral("清空"), m_pRightContent), QStringLiteral("btnMaskClear"),
                         QStringLiteral("去掉全部掩模（可撤销）"));
    connect(pClear, &QPushButton::clicked, this, [this, nToolId] {
        QString strErr;
        if (!m_ctrl.setParam(nToolId, QStringLiteral("mask"), JsonNode::array(), strErr)) {
            showError(strErr);
        }
    });
    pBrushRow->addWidget(pClear);
    return pBrushRow;  // 20261126 ZJH 调用方放进掩模页
}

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
    if (shape.eKind == EditShape::Kind::Path) {
        listValues = gluePathParams(shape.listPath, pose);  // 20261126 ZJH 点胶：拖了点或整条
    } else if (shape.bRegion) {
        // 20261126 ZJH 区域类工具：中心、方向换到跟随的坐标系存；矩形存宽高，圆存半径，圆环存内外半径
        const PlacedPoint pt = fromImage(pose, shape.ptCenter.x(), shape.ptCenter.y(), shape.dAngleDeg);
        listValues = {{QStringLiteral("x"), JsonNode::number(pt.dX)}, {QStringLiteral("y"), JsonNode::number(pt.dY)}};
        if (shape.eKind == EditShape::Kind::Rect) {
            listValues.append({QStringLiteral("angle"), JsonNode::number(pt.dAngleDeg)});
            listValues.append({QStringLiteral("w"), JsonNode::number(shape.dW)});
            listValues.append({QStringLiteral("h"), JsonNode::number(shape.dH)});
            // 20261126 ZJH 拖角改大小时中心挪了：掩模点按图上位置不动换到新中心的区域坐标里（评审改：原来掩模跟着中心
            // 平移，盖不住原来涂的地方）。整块挪、转时宽高不变，掩模照旧跟着区域走
            PlacedRegion regionOld;
            QString strOldErr;
            if (std::abs(shape.dW - params.number(QStringLiteral("w"))) > 1e-9 ||
                std::abs(shape.dH - params.number(QStringLiteral("h"))) > 1e-9) {
                if (placeRegion(params, pose, regionOld, strOldErr) && !regionOld.listMask.isEmpty()) {
                    PlacedRegion regionNew = regionOld;
                    regionNew.ptCenter = shape.ptCenter;
                    regionNew.dAngleDeg = shape.dAngleDeg;
                    QList<RegionMaskDot> listMask;
                    for (const RegionMaskDot& dot : regionOld.listMask) {
                        listMask.append({regionNew.toLocal(dot.pt), dot.dR, dot.bErase});
                    }
                    listValues.append({QStringLiteral("mask"), regionMaskParam(listMask)});
                }
            }
        } else if (shape.eKind == EditShape::Kind::Annulus) {
            listValues.append({QStringLiteral("rIn"), JsonNode::number(shape.dRIn)});
            listValues.append({QStringLiteral("rOut"), JsonNode::number(shape.dROut)});
        } else {
            listValues.append({QStringLiteral("rOut"), JsonNode::number(shape.dROut)});
        }
    } else if (shape.eKind == EditShape::Kind::Rect) {
        listValues.append({QStringLiteral("box"), JsonNode::object({{"x", JsonNode::number(shape.ptCenter.x())},
                                                                    {"y", JsonNode::number(shape.ptCenter.y())},
                                                                    {"w", JsonNode::number(shape.dW)},
                                                                    {"h", JsonNode::number(shape.dH)},
                                                                    {"a", JsonNode::number(shape.dAngleDeg)}})});
        // 20261120 ZJH 搜索区域（拖了它才有变化；没拖时值不变）
        // 20261122 ZJH 跟随定位时换到定位工具坐标系存（和画出来时用的是同一个位姿）；位姿拿不到时画不出搜索区域，到不了这里
        if (shape.optSearch) {
            const PlacedPoint ptSearch =
                fromImage(pose, shape.optSearch->center().x(), shape.optSearch->center().y(), 0);
            JsonNode search = rectParam(ptSearch.dX, ptSearch.dY, shape.optSearch->width(), shape.optSearch->height());
            search.set(QStringLiteral("a"), JsonNode::number(ptSearch.dAngleDeg));
            listValues.append({QStringLiteral("search"), search});
        }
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
        listValues.append({pTool->strType == QStringLiteral("line") || pTool->strType == QStringLiteral("ailine")
                               ? QStringLiteral("length")
                               : QStringLiteral("width"),
                           JsonNode::number(2 * shape.dHalfWidth)});
    } else if (shape.eKind == EditShape::Kind::Annulus) {
        const PlacedPoint pt = fromImage(pose, shape.ptCenter.x(), shape.ptCenter.y());
        // 20261126 ZJH 边缘缺陷的圆心存在 x、y 里（和它查直边时的框共用），找圆、圆环展开存在 cx、cy 里
        const bool bEdgeFlaw = pTool->strType == QStringLiteral("edgeflaw");
        listValues = {{bEdgeFlaw ? QStringLiteral("x") : QStringLiteral("cx"), JsonNode::number(pt.dX)},
                      {bEdgeFlaw ? QStringLiteral("y") : QStringLiteral("cy"), JsonNode::number(pt.dY)},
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
