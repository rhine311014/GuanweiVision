// 20261126 ZJH 调机画面的标定页（用户 2026-11-26 定：标定单独一个界面，不放在拍照位的工具列表里）。
// 左栏点〔标定〕进来，按相机做：
//   PLC 九点标定 —— 在这一页抓图、把框拖到标定 Mark 上、〔训练〕；之后 PLC 发「标定开始」「走位完成」走完九个点。
//                    吸嘴偏移、步长、到位容差、残差上限、九个点的残差也在这一页。
//   标定板标定   —— 棋盘格、圆点：填相邻两点隔多少毫米，〔抓一帧〕，〔标定〕，出 X、Y 像素当量和每点残差。
// 改了就生效并落盘（硬规则 2），每个控件有悬停说明（硬规则 12）。
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>

#include "AppController.h"
#include "ImageCanvas.h"
#include "SetupView.h"
#include "gw/core/BlueFilm.h"

namespace gw {

namespace {

// 20261126 ZJH 设 objectName 和悬停说明（同 SetupView.cpp 里的 named）
template <typename W>
W* tagged(W* pWidget, const QString& strName, const QString& strTip) {
    pWidget->setObjectName(strName);
    pWidget->setToolTip(strTip);
    return pWidget;
}

// 20261126 ZJH 毫米数的输入框：4 位小数、不跟着每个按键提交
QDoubleSpinBox* mmSpin(QWidget* pParent, const QString& strName, const QString& strTip, double dMin, double dMax) {
    auto* pSpin = tagged(new QDoubleSpinBox(pParent), strName, strTip);
    pSpin->setDecimals(4);
    pSpin->setRange(dMin, dMax);
    pSpin->setSingleStep(0.01);
    pSpin->setSuffix(QStringLiteral(" mm"));
    pSpin->setKeyboardTracking(false);
    return pSpin;
}

constexpr int s_nBoardRowsShown = 200;        // 20261126 ZJH 标定板的点很多：表里只列差得最多的这么多个
constexpr int s_nCalibRightWidth = 420;       // 20261126 ZJH 标定页右边那一栏多宽
constexpr int s_nCalibRightMinWidth = 340;    // 20261203 ZJH 窗口窄时右边那一栏最窄让到多少
constexpr int s_nCalibCanvasMinWidth = 240;   // 20261127 ZJH 标定页的图最窄
constexpr int s_nCalibCanvasMinHeight = 180;  // 20261127 ZJH 标定页的图最矮

}  // namespace

QWidget* SetupView::lendCalibPage() {
    // 20261128 ZJH 还没建、已经借出去了
    if (!m_pCalibPage || m_pCalibStandIn) {
        return nullptr;
    }
    const int nIndex = m_pCenterStack->indexOf(m_pCalibPage);  // 20261128 ZJH 它在中间那一叠里的位置（第 4 页）
    auto* pStandIn = tagged(new QLabel(QStringLiteral("标定页开在系统设置里，关了系统设置就回到这里"), m_pCenterStack),
                            QStringLiteral("calibStandIn"), QStringLiteral("标定页现在借给了系统设置"));
    pStandIn->setAlignment(Qt::AlignCenter);
    m_pCalibStandIn = pStandIn;
    m_pCenterStack->removeWidget(m_pCalibPage);
    m_pCenterStack->insertWidget(nIndex, m_pCalibStandIn);  // 20261128 ZJH 顶在原位，页号不乱
    m_pCalibPage->setParent(nullptr);                       // 20261128 ZJH 由系统设置接着（放进它的页签）
    return m_pCalibPage;                                    // 20261128 ZJH 返回借出去的那一页
}

void SetupView::takeBackCalibPage() {
    // 20261128 ZJH 没借出去
    if (!m_pCalibStandIn) {
        return;
    }
    const int nIndex = m_pCenterStack->indexOf(m_pCalibStandIn);  // 20261128 ZJH 原来的位置
    m_pCenterStack->removeWidget(m_pCalibStandIn);
    delete m_pCalibStandIn;
    m_pCalibStandIn = nullptr;
    m_pCalibPage->setEnabled(true);                      // 20261128 ZJH 系统设置里可能因为生产中标灰过
    m_pCenterStack->insertWidget(nIndex, m_pCalibPage);  // 20261128 ZJH 放回原位（从系统设置的页签里拿出来）
    refreshCalibPage();
}

QWidget* SetupView::buildCalibPage() {
    auto* pPage = new QWidget(this);
    pPage->setObjectName(QStringLiteral("calibPage"));
    auto* pPageLayout = new QHBoxLayout(pPage);
    pPageLayout->setContentsMargins(0, 0, 0, 0);
    // ---------------------------------------------------------------- 左：选相机、方式，图
    auto* pLeft = new QVBoxLayout();
    auto* pTop = new QHBoxLayout();
    pTop->addWidget(new QLabel(QStringLiteral("相机"), pPage));
    auto* pCamera =
        tagged(new QComboBox(pPage), QStringLiteral("calibCamera"), QStringLiteral("给哪台相机标定：一台相机一份标定"));
    connect(pCamera, &QComboBox::activated, this, [this, pCamera] {
        if (!m_bRefreshing) {
            m_ctrl.setCalibCamera(pCamera->currentData().toInt());
        }
    });
    pTop->addWidget(pCamera);
    pTop->addWidget(new QLabel(QStringLiteral("方式"), pPage));
    auto* pMethod = tagged(
        new QComboBox(pPage), QStringLiteral("calibMethod"),
        QStringLiteral(
            "怎么标：PLC 九点 = PLC 带着相机走九个点，标出相机和机台 X、Y 的关系（蓝膜取料要它）；"
            "棋盘格、圆点、HALCON 标定板 = 拍一张标定板，标出每像素多少毫米（检测、测量用）。"
            "HALCON 标定板是带定位图案的圆点板（六角排的 calplate、带框的 caltab），板只拍到一部分、转着放都认"));
    pMethod->addItem(QStringLiteral("PLC 九点"), QStringLiteral("nine"));
    pMethod->addItem(QStringLiteral("棋盘格标定板"), QStringLiteral("chess"));
    pMethod->addItem(QStringLiteral("圆点标定板"), QStringLiteral("dots"));
    pMethod->addItem(QStringLiteral("HALCON 标定板"), QStringLiteral("plate"));
    connect(pMethod, &QComboBox::activated, this, [this, pMethod] {
        QString strErr;
        if (!m_bRefreshing &&
            !m_ctrl.setCameraCalibMethod(m_ctrl.calibCameraId(), pMethod->currentData().toString(), strErr)) {
            showError(strErr);
            refreshCalibPage();
        }
    });
    pTop->addWidget(pMethod);
    auto* pGrab = tagged(new QPushButton(QStringLiteral("抓一帧"), pPage), QStringLiteral("btnCalibGrab"),
                         QStringLiteral("这台相机拍一张，显示在下面：九点标定先把 Mark 走到视野里再抓；"
                                        "标定板标定先把板放进视野、放平再抓"));
    connect(pGrab, &QPushButton::clicked, this, [this] {
        QString strErr;
        if (!m_ctrl.calibGrab(strErr)) {
            showError(strErr);
        }
    });
    pTop->addWidget(pGrab);
    pTop->addStretch(1);
    pLeft->addLayout(pTop);
    m_pCalibCanvas = new ImageCanvas(pPage);
    m_pCalibCanvas->setObjectName(QStringLiteral("calibCanvas"));
    // 20261127 ZJH 标定页右边那一栏定宽 420：图最小放到 240×180（画布缺省 320×240），1024 宽的窗口才放得下这一页
    m_pCalibCanvas->setMinimumSize(s_nCalibCanvasMinWidth, s_nCalibCanvasMinHeight);
    m_pCalibCanvas->setToolTip(
        QStringLiteral("标定用的图。PLC 九点：把框拖到标定 Mark 上（拖角改大小）再点〔训练〕，绿色是找到的 Mark；"
                       "标定板：十字是找到的点，黄的是差得多的点"));
    m_pCalibCanvas->setPlaceholder(QStringLiteral("还没有图：点〔抓一帧〕"));
    connect(m_pCalibCanvas, &ImageCanvas::shapeDragged, this, [this](const EditShape& shape) {
        if (m_bRefreshing || shape.eKind != EditShape::Kind::Rect) {
            return;
        }
        AppController::MarkBox box;
        box.ptCenter = shape.ptCenter;
        box.dW = shape.dW;
        box.dH = shape.dH;
        box.dAngleDeg = shape.dAngleDeg;
        box.ptOrigin = shape.optOrigin ? *shape.optOrigin : shape.ptCenter;
        QString strErr;
        if (!m_ctrl.setCalibMarkBox(m_ctrl.calibCameraId(), box, strErr)) {
            showError(strErr);
        }
    });
    pLeft->addWidget(m_pCalibCanvas, 1);
    auto* pImageNote = tagged(new QLabel(pPage), QStringLiteral("calibImageNote"),
                              QStringLiteral("这张图上找到了什么：标定 Mark 在哪，或者标定板找到几个点；没找到写原因"));
    pImageNote->setWordWrap(true);
    pLeft->addWidget(pImageNote);
    pPageLayout->addLayout(pLeft, 1);
    // ---------------------------------------------------------------- 右：设置和结果
    auto* pScroll = new QScrollArea(pPage);
    pScroll->setWidgetResizable(true);
    // 20261203 ZJH 这一栏平时 420 宽；窗口窄到左边的图和上面那排下拉框放不下时让到 s_nCalibRightMinWidth，
    // 不把整页撑到窗口外面去（1024 宽的窗口上原来右边伸出去几十个像素，横向又滚不了；待确认 W15）
    pScroll->setMinimumWidth(s_nCalibRightMinWidth);
    pScroll->setMaximumWidth(s_nCalibRightWidth);
    pScroll->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    pScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* pRight = new QWidget(pScroll);
    auto* pRightLayout = new QVBoxLayout(pRight);
    pScroll->setWidget(pRight);
    pPageLayout->addWidget(pScroll);
    auto* pScale = tagged(new QLabel(pRight), QStringLiteral("calibScale"),
                          QStringLiteral("这台相机现在按什么把像素换成毫米：九点标定、标定板标定，还是手填的像素当量"));
    pScale->setWordWrap(true);
    pRightLayout->addWidget(pScale);

    // ---- PLC 九点
    auto* pNine = new QWidget(pRight);
    pNine->setObjectName(QStringLiteral("calibNineBox"));
    auto* pNineLayout = new QVBoxLayout(pNine);
    pNineLayout->setContentsMargins(0, 0, 0, 0);
    auto* pMarkState = tagged(new QLabel(pNine), QStringLiteral("calibMarkState"),
                              QStringLiteral("标定 Mark 的模板训练过没有；框动过要重新训练"));
    pMarkState->setWordWrap(true);
    pNineLayout->addWidget(pMarkState);
    auto* pTrain = tagged(new QPushButton(QStringLiteral("训练标定 Mark"), pNine), QStringLiteral("btnTrainMark"),
                          QStringLiteral("照图上框住的样子学标定 Mark（存在这台相机下面，换品种不用重学；可撤销）。"
                                         "先〔抓一帧〕、把框拖到 Mark 上。训练完定位点自动放到 Mark 上"
                                         "（离 Mark 越近标得越准），自己单独拖过定位点的不动"));
    connect(pTrain, &QPushButton::clicked, this, [this] {
        QString strErr;
        if (!m_ctrl.trainCalibMark(strErr)) {
            showError(strErr);
        }
    });
    pNineLayout->addWidget(pTrain);
    auto* pState = tagged(new QLabel(pNine), QStringLiteral("calibState"),
                          QStringLiteral("这台相机做没做过九点标定、什么时候做的、整体残差和比例"));
    pState->setWordWrap(true);
    pNineLayout->addWidget(pState);
    auto* pNote = tagged(new QLabel(pNine), QStringLiteral("calibNote"),
                         QStringLiteral("PLC 触发的标定走到第几点了，或者上一次的结果、失败原因"));
    pNote->setWordWrap(true);
    pNineLayout->addWidget(pNote);
    // 20261126 ZJH 每一点：目标、实到、残差
    auto* pTable =
        tagged(new QTableWidget(0, 4, pNine), QStringLiteral("calibTable"),
               QStringLiteral("九个点各自让 PLC 走到哪（目标）、实际走到哪（实到）、拟合后差多少像素（残差）"));
    pTable->setHorizontalHeaderLabels(
        {QStringLiteral("点"), QStringLiteral("目标 X, Y"), QStringLiteral("实到 X, Y"), QStringLiteral("残差")});
    pTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    pTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    pTable->verticalHeader()->setVisible(false);
    pTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    pTable->setMinimumHeight(150);
    pNineLayout->addWidget(pTable, 1);
    // 20261126 ZJH 吸嘴偏移（手填）
    auto* pGrid = new QGridLayout();
    const QString strNozzleTip = QStringLiteral(
        "吸嘴中心相对相机视野中心的位置（mm，机台 X 向右、Y 向上）：吸嘴在视野中心右边 X 为正、上边 Y 为正。"
        "填错了整片一起偏，用已知尺寸的标准件核一下");
    pGrid->addWidget(tagged(new QLabel(QStringLiteral("吸嘴偏移"), pNine), QStringLiteral("nozzleLabel"), strNozzleTip),
                     0, 0);
    auto* pNozzleX = mmSpin(pNine, QStringLiteral("nozzleX"), strNozzleTip, -10000, 10000);
    auto* pNozzleY = mmSpin(pNine, QStringLiteral("nozzleY"), strNozzleTip, -10000, 10000);
    pNozzleX->setPrefix(QStringLiteral("X "));
    pNozzleY->setPrefix(QStringLiteral("Y "));
    pGrid->addWidget(pNozzleX, 0, 1);
    pGrid->addWidget(pNozzleY, 0, 2);
    // 20261126 ZJH 走位设置：步长、到位容差、残差上限
    pGrid->addWidget(tagged(new QLabel(QStringLiteral("标定走位"), pNine), QStringLiteral("calibSetLabel"),
                            QStringLiteral("九点标定时软件让 PLC 走的步长、PLC 走到位的容差、拟合残差的上限")),
                     1, 0);
    auto* pStep = mmSpin(pNine, QStringLiteral("calibStep"),
                         QStringLiteral("九点的步长：以标定开始时的位置为中心，上下左右各走这么远（缺省 2 mm）；"
                                        "走到最边上的点时 Mark 要还在视野里"),
                         0.001, 1000);
    pStep->setPrefix(QStringLiteral("步长 "));
    auto* pTolPos = mmSpin(
        pNine, QStringLiteral("calibTol"),
        QStringLiteral("到位容差：PLC 报的实到轴位和目标差超过这么多，标定中止、回 −5（缺省 0.01 mm）"), 0.0001, 10);
    pTolPos->setPrefix(QStringLiteral("到位 ±"));
    auto* pMaxRes =
        tagged(new QDoubleSpinBox(pNine), QStringLiteral("calibMaxRes"),
               QStringLiteral("残差上限：有一个点拟合后差超过这么多像素，标定不过、回 −7，原来的标定不动（缺省 0.5）"));
    pMaxRes->setDecimals(2);
    pMaxRes->setRange(0.01, 100);
    pMaxRes->setSingleStep(0.1);
    pMaxRes->setPrefix(QStringLiteral("残差 ≤ "));
    pMaxRes->setSuffix(QStringLiteral(" 像素"));
    pMaxRes->setKeyboardTracking(false);
    pGrid->addWidget(pStep, 1, 1);
    pGrid->addWidget(pTolPos, 1, 2);
    pGrid->addWidget(pMaxRes, 2, 1, 1, 2);
    pNineLayout->addLayout(pGrid);
    const auto applyCamera = [this, pNozzleX, pNozzleY, pStep, pTolPos, pMaxRes] {
        const int nCameraId = m_ctrl.calibCameraId();
        const Camera* pCameraNow = m_ctrl.doc() ? findCamera(m_ctrl.doc()->project, nCameraId) : nullptr;
        // 20261126 ZJH 刷新中改的值、没变：不算
        if (m_bRefreshing || !pCameraNow ||
            (pCameraNow->dNozzleX == pNozzleX->value() && pCameraNow->dNozzleY == pNozzleY->value() &&
             pCameraNow->dCalibStepMm == pStep->value() && pCameraNow->dCalibTolMm == pTolPos->value() &&
             pCameraNow->dCalibMaxResPx == pMaxRes->value())) {
            return;
        }
        QString strErr;
        if (!m_ctrl.setCameraFilm(nCameraId, pNozzleX->value(), pNozzleY->value(), pStep->value(), pTolPos->value(),
                                  pMaxRes->value(), strErr)) {
            showError(strErr);
            refreshCalibPage();
        }
    };
    for (QDoubleSpinBox* pSpin : {pNozzleX, pNozzleY, pStep, pTolPos, pMaxRes}) {
        connect(pSpin, &QDoubleSpinBox::valueChanged, this, applyCamera);
    }
    auto* pClear =
        tagged(new QPushButton(QStringLiteral("清掉九点标定"), pNine), QStringLiteral("btnClearCalib"),
               QStringLiteral("把这台相机的九点标定清掉，回到按像素当量换算（可撤销）；阵列拍照位没有标定不能生产"));
    connect(pClear, &QPushButton::clicked, this, [this] {
        QString strErr;
        if (!m_ctrl.clearCameraCalib(m_ctrl.calibCameraId(), strErr)) {
            showError(strErr);
        }
    });
    pNineLayout->addWidget(pClear);
    auto* pHow = tagged(
        new QLabel(
            QStringLiteral("怎么标：① 把标定 Mark 走到视野里，〔抓一帧〕，把图上的框拖到 Mark 上，〔训练标定 Mark〕。"
                           "② PLC 把 Mark 走到视野中间、写好当前轴位，发「标定开始」（参数 1 = 用这台相机的拍照号），"
                           "之后照回复的坐标走、每到一点发「走位完成」，走完九个点自动算好存进方案。"
                           "调机、生产两个状态都能做"),
            pNine),
        QStringLiteral("calibHow"), QStringLiteral("九点标定由 PLC 触发走位，软件上不用点开始"));
    pHow->setWordWrap(true);
    pNineLayout->addWidget(pHow);
    // 20261126 ZJH 对位标定（docs/17）：和九点共用标定 Mark 的模板、步长、到位容差、残差上限，放在同一栏下面
    pNineLayout->addWidget(buildAlignCalibBox(pNine));
    pRightLayout->addWidget(pNine, 1);

    // ---- 标定板
    auto* pBoard = new QWidget(pRight);
    pBoard->setObjectName(QStringLiteral("calibBoardBox"));
    auto* pBoardLayout = new QVBoxLayout(pBoard);
    pBoardLayout->setContentsMargins(0, 0, 0, 0);
    auto* pPitch =
        mmSpin(pBoard, QStringLiteral("boardPitch"),
               QStringLiteral("标定板上相邻两点隔多少毫米：棋盘格 = 一格的边长，圆点 = 相邻两个圆点的圆心距。"
                              "照标定板上印的填"),
               0, 1000);
    pPitch->setPrefix(QStringLiteral("相邻两点 "));
    pPitch->setSpecialValueText(QStringLiteral("相邻两点隔多少毫米：还没填"));
    connect(pPitch, &QDoubleSpinBox::valueChanged, this, [this, pPitch] {
        const int nCameraId = m_ctrl.calibCameraId();
        const Camera* pCameraNow = m_ctrl.doc() ? findCamera(m_ctrl.doc()->project, nCameraId) : nullptr;
        QString strErr;
        if (!m_bRefreshing && pCameraNow && pCameraNow->dBoardPitchMm != pPitch->value() &&
            !m_ctrl.setCameraBoardPitch(nCameraId, pPitch->value(), strErr)) {
            showError(strErr);
            refreshCalibPage();
        }
    });
    pBoardLayout->addWidget(pPitch);
    // 20261126 ZJH HALCON 标定板：选描述文件（HALCON 的 calib 目录下的）
    auto* pPlate = tagged(
        new QComboBox(pBoard), QStringLiteral("boardPlate"),
        QStringLiteral(
            "手上这块 HALCON 标定板对应的描述文件（HALCON 安装目录 calib 下的）：calplate_xxmm.cpd 是六角排的圆点板，"
            "caltab_xx.descr 是带框的方阵圆点板，名字里的尺寸是板的大小。自己做的板把描述文件放进那个目录就能选到"));
    connect(pPlate, &QComboBox::activated, this, [this, pPlate] {
        QString strErr;
        if (!m_bRefreshing &&
            !m_ctrl.setCameraPlateFile(m_ctrl.calibCameraId(), pPlate->currentData().toString(), strErr)) {
            showError(strErr);
            refreshCalibPage();
        }
    });
    pBoardLayout->addWidget(pPlate);
    auto* pRun = tagged(new QPushButton(QStringLiteral("标定"), pBoard), QStringLiteral("btnBoardCalib"),
                        QStringLiteral("在现在这张图上找标定板的点，算出 X、Y 两个方向每像素多少毫米，"
                                       "填进这台相机的像素当量（可撤销）。先把板放进视野、放平，〔抓一帧〕"));
    connect(pRun, &QPushButton::clicked, this, [this] {
        QString strErr;
        if (!m_ctrl.runBoardCalib(strErr)) {
            showError(strErr);
        }
    });
    pBoardLayout->addWidget(pRun);
    auto* pBoardState =
        tagged(new QLabel(pBoard), QStringLiteral("boardState"),
               QStringLiteral("上一次标定板标定的结果：每像素多少毫米、用了几个点、残差多大、什么时候做的"));
    pBoardState->setWordWrap(true);
    pBoardLayout->addWidget(pBoardState);
    auto* pBoardTable =
        tagged(new QTableWidget(0, 3, pBoard), QStringLiteral("boardTable"),
               QStringLiteral(
                   "这一次标定用到的点，按残差从大到小排（点多时只列前 %1 个）：第几列第几行、图里的位置、差多少像素。"
                   "边上的点残差明显比中间大，说明镜头畸变大")
                   .arg(s_nBoardRowsShown));
    pBoardTable->setHorizontalHeaderLabels(
        {QStringLiteral("列, 行 / 第几个"), QStringLiteral("图里 X, Y"), QStringLiteral("残差")});
    pBoardTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    pBoardTable->verticalHeader()->setVisible(false);
    pBoardTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    pBoardTable->setMinimumHeight(180);
    pBoardLayout->addWidget(pBoardTable, 1);
    auto* pClearBoard =
        tagged(new QPushButton(QStringLiteral("清掉标定板标定"), pBoard), QStringLiteral("btnClearBoard"),
               QStringLiteral("把这台相机的标定板标定清掉，像素当量一起清成没填（可撤销）"));
    connect(pClearBoard, &QPushButton::clicked, this, [this] {
        QString strErr;
        if (!m_ctrl.clearBoardCalib(m_ctrl.calibCameraId(), strErr)) {
            showError(strErr);
        }
    });
    pBoardLayout->addWidget(pClearBoard);
    auto* pBoardHow = tagged(
        new QLabel(QStringLiteral("怎么标：把标定板放进视野、放平、对好焦，填相邻两点隔多少毫米，〔抓一帧〕，〔标定〕。"
                                  "只标每像素多少毫米（检测、测量用），不校镜头畸变；残差大说明畸变大或者板没放平。"
                                  "蓝膜取料要知道相机和机台 X、Y 的关系，还得做 PLC 九点"),
                   pBoard),
        QStringLiteral("boardHow"), QStringLiteral("标定板标定是手动的：放板、抓图、点标定"));
    pBoardHow->setWordWrap(true);
    pBoardHow->setText(pBoardHow->text() + QStringLiteral("。只认行列横平竖直排的板（交错排的圆点板不行）"));
    pBoardHow->setProperty("gridText",
                           pBoardHow->text());  // 20261126 ZJH 棋盘格、圆点的说法留着，HALCON 标定板另有一段
    pBoardLayout->addWidget(pBoardHow);
    pBoardLayout->addWidget(buildLensBox(pBoard));  // 20261128 ZJH 镜头畸变（HALCON 标定板时显示）
    pRightLayout->addWidget(pBoard, 1);
    // 20261126 ZJH 数字框缺省按能填的最大值撑宽，一行两三个就超出这一栏：最小宽度压小，多出来的由布局分
    for (QAbstractSpinBox* pSpin : pRight->findChildren<QAbstractSpinBox*>()) {
        pSpin->setMinimumWidth(64);
    }
    // 20261203 ZJH 右栏里的下拉框不按最长的那一项要宽度（待确认 W15）：这一栏定宽、横向滚不了，标定片的文件名这类长选项
    // 会把整栏撑得比看得到的宽，右边一截被切掉。平时看不出来——下拉框第一次显示时选项还短，算好的宽度一直留着；
    // 这一页借给〔系统设置〕再还回来（换了窗口，宽度重算）以后就露出来了。改成按固定的几个字要宽度，长选项在框里省略着显示
    for (QComboBox* pCombo : pRight->findChildren<QComboBox*>()) {
        pCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        pCombo->setMinimumContentsLength(8);
    }
    return pPage;
}

void SetupView::refreshCalibPage() {
    if (!m_pCalibPage || !m_ctrl.doc()) {
        return;
    }
    const bool bWas = m_bRefreshing;  // 20261126 ZJH 下面改控件的值不算用户改的
    m_bRefreshing = true;
    const int nCameraId = m_ctrl.calibCameraId();
    const Camera* pCamera = findCamera(m_ctrl.doc()->project, nCameraId);
    // 20261126 ZJH 相机下拉：方案里的相机变了才重填
    auto* pCameraBox = m_pCalibPage->findChild<QComboBox*>(QStringLiteral("calibCamera"));
    QStringList listNames;
    for (const Camera& camera : m_ctrl.doc()->project.listCameras) {
        listNames << QStringLiteral("%1:%2").arg(camera.nId).arg(camera.strName);
    }
    if (pCameraBox->property("sig").toStringList() != listNames) {
        pCameraBox->clear();
        for (const Camera& camera : m_ctrl.doc()->project.listCameras) {
            pCameraBox->addItem(camera.strName, camera.nId);
        }
        pCameraBox->setProperty("sig", listNames);
    }
    pCameraBox->setCurrentIndex(pCameraBox->findData(nCameraId));
    auto* pNine = m_pCalibPage->findChild<QWidget*>(QStringLiteral("calibNineBox"));
    auto* pBoard = m_pCalibPage->findChild<QWidget*>(QStringLiteral("calibBoardBox"));
    // 20261126 ZJH 没有相机：都收起来
    if (!pCamera) {
        pNine->setVisible(false);
        pBoard->setVisible(false);
        m_pCalibCanvas->setImage(Image());
        m_pCalibCanvas->setGraphics({});
        m_pCalibCanvas->setEditShape(EditShape{});
        m_pCalibPage->findChild<QLabel*>(QStringLiteral("calibScale"))->setText(QStringLiteral("方案里还没有相机"));
        m_pCalibPage->findChild<QLabel*>(QStringLiteral("calibImageNote"))->clear();
        m_bRefreshing = bWas;
        return;
    }
    const bool bNine = pCamera->strCalibMethod == QStringLiteral("nine");
    auto* pMethod = m_pCalibPage->findChild<QComboBox*>(QStringLiteral("calibMethod"));
    pMethod->setCurrentIndex(std::max(0, pMethod->findData(pCamera->strCalibMethod)));
    pNine->setVisible(bNine);
    pBoard->setVisible(!bNine);
    // ---- 图
    const AppController::CalibView view = m_ctrl.calibView(nCameraId);
    m_pCalibCanvas->setImage(view.frame.isNull() ? Image() : view.frame.image);
    // 20261126 ZJH 图上画的是某一次标定板标定的点：那一次已经不是方案里现在的结果了（撤销了、清掉了），就不画、不写
    const bool bBoardMarks = !view.strBoardTime.isEmpty();
    // 20261202 ZJH 也可能是某一次相机映射的点（这台相机的，或者别的相机从它映射过来的那一次）
    bool bMapMarks = false;
    for (const Camera& other : m_ctrl.doc()->project.listCameras) {
        bMapMarks =
            bMapMarks || (bBoardMarks && other.alignMap.isValid() && other.alignMap.strTime == view.strBoardTime &&
                          (other.nId == nCameraId || other.alignMap.nFromCameraId == nCameraId));
    }
    const bool bShowMarks =
        !bBoardMarks || bMapMarks || (pCamera->board.isValid() && pCamera->board.strTime == view.strBoardTime);
    m_pCalibCanvas->setGraphics(bShowMarks ? view.listGraphics : QList<Graphic>());
    EditShape shape;
    // 20261126 ZJH 九点：图上有标定 Mark 的训练框（能拖）；标定板：不用框
    if (bNine && !view.frame.isNull()) {
        const AppController::MarkBox box = m_ctrl.calibMarkBox(nCameraId);
        shape.eKind = EditShape::Kind::Rect;
        shape.ptCenter = box.ptCenter;
        shape.dW = box.dW;
        shape.dH = box.dH;
        shape.dAngleDeg = box.dAngleDeg;
        shape.optOrigin = box.ptOrigin;
    }
    m_pCalibCanvas->setEditShape(shape);
    auto* pImageNote = m_pCalibPage->findChild<QLabel*>(QStringLiteral("calibImageNote"));
    pImageNote->setText(bShowMarks ? view.strNote : QString());
    pImageNote->setVisible(bShowMarks && !view.strNote.isEmpty());
    // ---- 现在按什么换毫米
    const CameraCalib& calib = pCamera->calib;
    QString strScale;
    if (calib.isValid()) {
        const auto [dScaleX, dScaleY] = bluefilm::calibScale(calib);
        strScale =
            QStringLiteral("现在按九点标定换算：每像素 X %1、Y %2 mm").arg(dScaleX, 0, 'f', 6).arg(dScaleY, 0, 'f', 6);
    } else if (pCamera->dMmPerPxX > 0 && pCamera->dMmPerPxY > 0) {
        strScale = QStringLiteral("现在的像素当量：每像素 X %1、Y %2 mm（%3）")
                       .arg(pCamera->dMmPerPxX, 0, 'f', 6)
                       .arg(pCamera->dMmPerPxY, 0, 'f', 6)
                       .arg(pCamera->board.isValid() && pCamera->board.dMmPerPxX == pCamera->dMmPerPxX &&
                                    pCamera->board.dMmPerPxY == pCamera->dMmPerPxY
                                ? QStringLiteral("标定板标的")
                                : QStringLiteral("手填的"));
    } else {
        strScale = QStringLiteral("这台相机还没有像素当量：做一次标定，或者在「图像源」里手填");
    }
    m_pCalibPage->findChild<QLabel*>(QStringLiteral("calibScale"))->setText(strScale);
    const auto setSpin = [this](const QString& strObj, double dValue) {
        if (auto* pSpin = m_pCalibPage->findChild<QDoubleSpinBox*>(strObj)) {
            pSpin->setValue(dValue);
        }
    };
    if (bNine) {
        // ---- Mark 模板
        const AppController::MarkState eMark = m_ctrl.calibMarkState(nCameraId);
        m_pCalibPage->findChild<QLabel*>(QStringLiteral("calibMarkState"))
            ->setText(eMark == AppController::MarkState::None
                          ? QStringLiteral(
                                "标定 Mark 的模板：还没训练。〔抓一帧〕后把图上的框拖到 Mark 上，点〔训练标定 Mark〕")
                          : (eMark == AppController::MarkState::Stale
                                 ? QStringLiteral("标定 Mark 的模板：训练过，但框动过了，原来的模板不能用了，"
                                                  "要重新点〔训练标定 Mark〕（不重新训练，PLC 发标定开始会回 −8）")
                                 : QStringLiteral("标定 Mark 的模板：训练过了")));
        m_pCalibPage->findChild<QPushButton*>(QStringLiteral("btnTrainMark"))->setEnabled(!view.frame.isNull());
        // ---- 九点标定的结果
        m_pCalibPage->findChild<QLabel*>(QStringLiteral("calibState"))
            ->setText(calib.isValid() ? QStringLiteral("已做九点标定：%1，整体 RMS %2 像素（图 %3 × %4）")
                                            .arg(calib.strTime)
                                            .arg(calib.dRmsPx, 0, 'f', 3)
                                            .arg(calib.nImageWidth)
                                            .arg(calib.nImageHeight)
                                      : QStringLiteral("还没做九点标定；阵列（拍角）拍照位要标定了才能生产"));
        auto* pNote = m_pCalibPage->findChild<QLabel*>(QStringLiteral("calibNote"));
        const QString strNote = m_ctrl.calibNote(nCameraId);
        pNote->setText(strNote);
        pNote->setVisible(!strNote.isEmpty());
        auto* pTable = m_pCalibPage->findChild<QTableWidget*>(QStringLiteral("calibTable"));
        pTable->setRowCount(static_cast<int>(calib.listPoints.size()));
        for (int i = 0; i < calib.listPoints.size(); ++i) {
            const CalibPoint& point = calib.listPoints[i];
            const QStringList listCells{
                QString::number(i + 1),
                QStringLiteral("%1, %2").arg(point.dTargetX, 0, 'f', 3).arg(point.dTargetY, 0, 'f', 3),
                QStringLiteral("%1, %2").arg(point.dAxisX, 0, 'f', 3).arg(point.dAxisY, 0, 'f', 3),
                QStringLiteral("%1 像素").arg(point.dResidualPx, 0, 'f', 3),
            };
            for (int k = 0; k < listCells.size(); ++k) {
                pTable->setItem(i, k, new QTableWidgetItem(listCells[k]));
            }
        }
        setSpin(QStringLiteral("nozzleX"), pCamera->dNozzleX);
        setSpin(QStringLiteral("nozzleY"), pCamera->dNozzleY);
        setSpin(QStringLiteral("calibStep"), pCamera->dCalibStepMm);
        setSpin(QStringLiteral("calibTol"), pCamera->dCalibTolMm);
        setSpin(QStringLiteral("calibMaxRes"), pCamera->dCalibMaxResPx);
        m_pCalibPage->findChild<QPushButton*>(QStringLiteral("btnClearCalib"))->setEnabled(calib.isValid());
        refreshAlignCalibBox(*pCamera);  // 20261126 ZJH 对位标定那一块
    } else {
        // ---- 标定板
        const bool bChess = pCamera->strCalibMethod == QStringLiteral("chess");
        const bool bPlate = pCamera->strCalibMethod == QStringLiteral("plate");  // 20261126 ZJH HALCON 标定板
        // 20261126 ZJH HALCON 标定板：不用填间距（描述文件里有），选描述文件；别的板反过来
        auto* pPlate = m_pCalibPage->findChild<QComboBox*>(QStringLiteral("boardPlate"));
        pPlate->setVisible(bPlate);
        if (bPlate) {
            const QStringList listFiles = m_ctrl.plateFiles();
            if (pPlate->property("sig").toStringList() != listFiles) {
                pPlate->clear();
                pPlate->addItem(listFiles.isEmpty() ? QStringLiteral("没找到 HALCON 的标定板描述文件")
                                                    : QStringLiteral("选标定板的描述文件…"),
                                QString());
                for (const QString& strFile : listFiles) {
                    pPlate->addItem(strFile, strFile);
                }
                pPlate->setProperty("sig", listFiles);
            }
            pPlate->setCurrentIndex(std::max(0, pPlate->findData(pCamera->strPlateFile)));
        }
        auto* pPitch = m_pCalibPage->findChild<QDoubleSpinBox*>(QStringLiteral("boardPitch"));
        pPitch->setVisible(!bPlate);
        // 20261126 ZJH 怎么标：HALCON 标定板和棋盘格、圆点的做法不一样
        auto* pBoardHow = m_pCalibPage->findChild<QLabel*>(QStringLiteral("boardHow"));
        pBoardHow->setText(
            bPlate ? QStringLiteral(
                         "怎么标：选和手上这块板对应的描述文件，把板放进视野、放平、对好焦，〔抓一帧〕，〔标定〕。"
                         "板只拍到一部分、转着放都行，但定位图案至少要拍到一个（六角板上带黑点的那几个圆；"
                         "方阵板的外框和角上的三角）；六角板的圆点在图里至少要 20 个像素宽，太小就拍近一些。"
                         "只标每像素多少毫米（检测、测量用），不校镜头畸变；蓝膜取料还得做 PLC 九点")
                   : pBoardHow->property("gridText").toString());
        pPitch->setPrefix(bChess ? QStringLiteral("一格边长 ") : QStringLiteral("圆心距 "));
        pPitch->setSpecialValueText(bChess ? QStringLiteral("棋盘格一格的边长：还没填")
                                           : QStringLiteral("相邻两个圆点的圆心距：还没填"));
        pPitch->setValue(pCamera->dBoardPitchMm);
        m_pCalibPage->findChild<QPushButton*>(QStringLiteral("btnBoardCalib"))
            ->setEnabled(!view.frame.isNull() &&
                         (bPlate ? !pCamera->strPlateFile.isEmpty() : pCamera->dBoardPitchMm > 0));
        const BoardCalib& board = pCamera->board;
        m_pCalibPage->findChild<QLabel*>(QStringLiteral("boardState"))
            ->setText(
                board.isValid()
                    ? QStringLiteral("已做标定板标定（%1，%2）：每像素 X %3、Y %4 mm；用了 %5 个点（%6）；"
                                     "残差 RMS %7 像素、最大 %8 像素%9")
                          .arg(board.strKind == QStringLiteral("chess")
                                   ? QStringLiteral("棋盘格")
                                   : (board.strKind == QStringLiteral("plate")
                                          ? QStringLiteral("HALCON 标定板 %1").arg(board.strPlate)
                                          : QStringLiteral("圆点")),
                               board.strTime)
                          .arg(board.dMmPerPxX, 0, 'f', 6)
                          .arg(board.dMmPerPxY, 0, 'f', 6)
                          .arg(board.nPoints)
                          .arg(board.strKind == QStringLiteral("plate")
                                   ? QStringLiteral("板上相邻两点 %1 mm").arg(board.dPitchMm, 0, 'f', 3)
                                   : QStringLiteral("%1 列 × %2 行，相邻两点 %3 mm")
                                         .arg(board.nCols)
                                         .arg(board.nRows)
                                         .arg(board.dPitchMm))
                          .arg(board.dRmsPx, 0, 'f', 3)
                          .arg(board.dMaxPx, 0, 'f', 3)
                          .arg(calib.isValid() ? QStringLiteral("。这台相机做过九点标定，换算按九点的") : QString())
                    : QStringLiteral("还没做标定板标定"));
        // 20261126 ZJH 这一次用到的点：按残差从大到小，只列前面一些
        QList<boardcalib::GridPoint> listPoints = m_ctrl.boardPoints(nCameraId);
        std::sort(listPoints.begin(), listPoints.end(),
                  [](const boardcalib::GridPoint& a, const boardcalib::GridPoint& b) { return a.dResPx > b.dResPx; });
        auto* pBoardTable = m_pCalibPage->findChild<QTableWidget*>(QStringLiteral("boardTable"));
        const int nRows = std::min(s_nBoardRowsShown, static_cast<int>(listPoints.size()));
        pBoardTable->setRowCount(nRows);
        for (int i = 0; i < nRows; ++i) {
            const boardcalib::GridPoint& point = listPoints[i];
            const QStringList listCells{
                // 20261126 ZJH HALCON 标定板的点不排行列：写它是板上第几个
                point.nIndex >= 0 ? QStringLiteral("第 %1 个").arg(point.nIndex + 1)
                                  : QStringLiteral("%1, %2").arg(point.nCol + 1).arg(point.nRow + 1),
                QStringLiteral("%1, %2").arg(point.ptPx.x(), 0, 'f', 2).arg(point.ptPx.y(), 0, 'f', 2),
                QStringLiteral("%1 像素").arg(point.dResPx, 0, 'f', 3),
            };
            for (int k = 0; k < listCells.size(); ++k) {
                pBoardTable->setItem(i, k, new QTableWidgetItem(listCells[k]));
            }
        }
        m_pCalibPage->findChild<QPushButton*>(QStringLiteral("btnClearBoard"))->setEnabled(board.isValid());
        refreshLensBox(*pCamera, bPlate, !view.frame.isNull());  // 20261128 ZJH 镜头畸变那一块
    }
    m_bRefreshing = bWas;
}

// ================================================================ 镜头畸变（docs/20 第 4 节）

QWidget* SetupView::buildLensBox(QWidget* pParent) {
    auto* pBox = tagged(new QWidget(pParent), QStringLiteral("lensBox"), QString());
    auto* pLayout = new QGridLayout(pBox);
    pLayout->setContentsMargins(0, 0, 0, 0);
    int nRow = 0;
    pLayout->addWidget(
        tagged(new QLabel(QStringLiteral("镜头畸变"), pBox), QStringLiteral("lensTitle"),
               QStringLiteral("镜头边上的图会弯（桶形 / 枕形畸变），视野边上的尺寸、位置就不准。用 HALCON 标定板"
                              "换位置、倾斜着拍几张，标出镜头的畸变，之后这台相机取到的图先去畸变再给后面用")),
        nRow++, 0, 1, 2);
    auto* pFocus = tagged(new QDoubleSpinBox(pBox), QStringLiteral("lensFocus"),
                          QStringLiteral("镜头焦距（看镜头上印的，mm）：标定从这个值开始算，差一点没关系"));
    pFocus->setRange(0.1, 1000);
    pFocus->setDecimals(2);
    pFocus->setPrefix(QStringLiteral("焦距 "));
    pFocus->setSuffix(QStringLiteral(" mm"));
    pFocus->setKeyboardTracking(false);
    auto* pPixel = tagged(new QDoubleSpinBox(pBox), QStringLiteral("lensPixel"),
                          QStringLiteral("相机像元尺寸（看相机说明书，微米）：标定从这个值开始算"));
    pPixel->setRange(0.1, 100);
    pPixel->setDecimals(2);
    pPixel->setPrefix(QStringLiteral("像元 "));
    pPixel->setSuffix(QStringLiteral(" µm"));
    pPixel->setKeyboardTracking(false);
    pLayout->addWidget(pFocus, nRow, 0);
    pLayout->addWidget(pPixel, nRow++, 1);
    const auto applyStart = [this, pFocus, pPixel] {
        const int nCameraId = m_ctrl.calibCameraId();
        const Camera* pCamera = m_ctrl.doc() ? findCamera(m_ctrl.doc()->project, nCameraId) : nullptr;
        if (m_bRefreshing || !pCamera ||
            (pCamera->lens.dFocusMm == pFocus->value() && pCamera->lens.dPixelUm == pPixel->value())) {
            return;
        }
        QString strErr;
        if (!m_ctrl.setLensStart(nCameraId, pFocus->value(), pPixel->value(), strErr)) {
            showError(strErr);
            refreshCalibPage();
        }
    };
    connect(pFocus, &QDoubleSpinBox::valueChanged, this, applyStart);
    connect(pPixel, &QDoubleSpinBox::valueChanged, this, applyStart);
    auto* pAdd = tagged(new QPushButton(QStringLiteral("加这张图"), pBox), QStringLiteral("btnLensAdd"),
                        QStringLiteral("把现在这张标定板的图攒起来（要认得出板）。每张换个位置、倾斜一点，"
                                       "视野四角都要有板拍到过；至少 5 张，10 ~ 15 张更准"));
    connect(pAdd, &QPushButton::clicked, this, [this] {
        QString strErr;
        if (!m_ctrl.addLensImage(strErr)) {
            showError(strErr);
        }
    });
    auto* pClearImages =
        tagged(new QPushButton(QStringLiteral("清掉攒的图"), pBox), QStringLiteral("btnLensClearImages"),
               QStringLiteral("把攒的标定板的图都扔掉（还没标的）"));
    connect(pClearImages, &QPushButton::clicked, this, [this] { m_ctrl.clearLensImages(m_ctrl.calibCameraId()); });
    pLayout->addWidget(pAdd, nRow, 0);
    pLayout->addWidget(pClearImages, nRow++, 1);
    auto* pCount = tagged(new QLabel(pBox), QStringLiteral("lensCount"), QStringLiteral("攒了几张标定板的图"));
    pLayout->addWidget(pCount, nRow++, 0, 1, 2);
    auto* pRun = tagged(new QPushButton(QStringLiteral("标镜头畸变"), pBox), QStringLiteral("btnLensCalib"),
                        QStringLiteral("用攒的图标出镜头畸变（HALCON calibrate_cameras），存进这台相机（可撤销）。"
                                       "标完先关着，勾上“取图后去畸变”才生效"));
    connect(pRun, &QPushButton::clicked, this, [this] {
        QString strNote;
        QString strErr;
        if (!m_ctrl.calibrateLens(strNote, strErr)) {
            showError(strErr);
            return;
        }
        Q_EMIT m_ctrl.toast(strNote);
    });
    pLayout->addWidget(pRun, nRow++, 0, 1, 2);
    auto* pState = tagged(new QLabel(pBox), QStringLiteral("lensState"),
                          QStringLiteral("标没标过镜头畸变、什么时候、用了几张、反投影误差"));
    pState->setWordWrap(true);
    pLayout->addWidget(pState, nRow++, 0, 1, 2);
    auto* pEnabled = tagged(
        new QCheckBox(QStringLiteral("取图后去畸变"), pBox), QStringLiteral("lensEnabled"),
        QStringLiteral("勾上：这台相机取到的每张图摆正以后先去畸变再给检测、标定用。开、关都会把这台相机的九点、对位、"
                       "手眼、标定板标定清掉（图的几何变了，要重新标；撤销可以恢复）"));
    connect(pEnabled, &QCheckBox::toggled, this, [this](bool bOn) {
        if (m_bRefreshing) {
            return;
        }
        QString strErr;
        if (!m_ctrl.setLensEnabled(m_ctrl.calibCameraId(), bOn, strErr)) {
            showError(strErr);
            refreshCalibPage();
        }
    });
    auto* pClear = tagged(new QPushButton(QStringLiteral("清掉镜头畸变"), pBox), QStringLiteral("btnLensClear"),
                          QStringLiteral("把这台相机的镜头畸变标定清掉（开着的一起关掉，其他标定也要重做；可撤销）"));
    connect(pClear, &QPushButton::clicked, this, [this] {
        QString strErr;
        if (!m_ctrl.clearLens(m_ctrl.calibCameraId(), strErr)) {
            showError(strErr);
        }
    });
    pLayout->addWidget(pEnabled, nRow, 0);
    pLayout->addWidget(pClear, nRow++, 1);
    return pBox;
}

void SetupView::refreshLensBox(const Camera& camera, bool bPlate, bool bHasImage) {
    auto* pBox = m_pCalibPage ? m_pCalibPage->findChild<QWidget*>(QStringLiteral("lensBox")) : nullptr;
    if (!pBox) {
        return;
    }
    const LensCalib& lens = camera.lens;
    // 20261128 ZJH 选了 HALCON 标定板才能标；标过的换了别的方式也照样看得到、关得掉
    pBox->setVisible(bPlate || lens.isValid() || lens.bEnabled);
    pBox->findChild<QDoubleSpinBox*>(QStringLiteral("lensFocus"))->setValue(lens.dFocusMm);
    pBox->findChild<QDoubleSpinBox*>(QStringLiteral("lensPixel"))->setValue(lens.dPixelUm);
    const int nImages = m_ctrl.lensImageCount(camera.nId);
    pBox->findChild<QLabel*>(QStringLiteral("lensCount"))
        ->setText(QStringLiteral("攒了 %1 张（至少 5 张）").arg(nImages));
    pBox->findChild<QPushButton*>(QStringLiteral("btnLensAdd"))
        ->setEnabled(bPlate && bHasImage && !lens.bEnabled && !camera.strPlateFile.isEmpty());
    pBox->findChild<QPushButton*>(QStringLiteral("btnLensClearImages"))->setEnabled(nImages > 0);
    pBox->findChild<QPushButton*>(QStringLiteral("btnLensCalib"))->setEnabled(bPlate && nImages >= 5 && !lens.bEnabled);
    pBox->findChild<QLabel*>(QStringLiteral("lensState"))
        ->setText(lens.isValid() ? QStringLiteral("已标镜头畸变（%1）：%2 张，反投影误差 %3 像素，图 %4 × %5；%6")
                                       .arg(lens.strTime)
                                       .arg(lens.nImages)
                                       .arg(lens.dErrorPx, 0, 'f', 3)
                                       .arg(lens.nImageWidth)
                                       .arg(lens.nImageHeight)
                                       .arg(lens.bEnabled ? QStringLiteral("取图后去畸变：开着")
                                                          : QStringLiteral("取图后去畸变：关着"))
                                 : QStringLiteral("还没标镜头畸变（缺省不去畸变）"));
    auto* pEnabled = pBox->findChild<QCheckBox*>(QStringLiteral("lensEnabled"));
    pEnabled->setChecked(lens.bEnabled);
    pEnabled->setEnabled(lens.isValid());
    pBox->findChild<QPushButton*>(QStringLiteral("btnLensClear"))->setEnabled(lens.isValid() || lens.bEnabled);
}

}  // namespace gw
