// 20261119 ZJH 生产画面实现
#include "ProductionView.h"

#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPointer>
#include <QPushButton>
#include <QResizeEvent>
#include <QSet>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <memory>

#include "AppController.h"
#include "ArrayMapView.h"
#include "ImageCanvas.h"
#include "MeasureChart.h"
#include "gw/core/AtomicFile.h"

namespace gw {

namespace {

constexpr int s_nTileMinWidth = 160;    // 20261127 ZJH 生产画面一块相机图最窄
constexpr int s_nTileMinHeight = 100;   // 20261127 ZJH 生产画面一块相机图最矮
const QList<Station> s_listNoStations;  // 20261128 ZJH 没开方案时找拍照位用的空表
constexpr int s_nNarrowHeight = 800;    // 20261128 ZJH 窗口比这矮算窄屏：底下统计缺省收起

// 20261128 ZJH 这一项算不算尺寸测量、进不进测量表和 CPK（用户 2026-11-28：“一个字符识别要什么 CPK”）：
// 要定了上下限、而且是一段范围（下限 < 上限；1 ~ 1 这种只是核对对不对）；
// 读码、字符识别、轮廓匹配、深度学习这类认东西的工具出的数（分数、字数、对不对）不算
bool isCpkItem(const Shot& shot, int nToolId, bool bLimits, double dLo, double dHi) {
    if (!bLimits || !(dLo < dHi)) {
        return false;
    }
    for (const auto& tool : shot.listTools) {
        if (tool.nId == nToolId) {
            const QString& strType = tool.strType;
            return strType != QStringLiteral("ocr") && strType != QStringLiteral("code") &&
                   strType != QStringLiteral("shape") && !strType.contains(QStringLiteral("match")) &&
                   !strType.startsWith(QStringLiteral("ai")) && !strType.startsWith(QStringLiteral("dl"));
        }
    }
    return true;  // 20261128 ZJH 找不到工具（删了）：按定了范围的数算
}

// 20261128 ZJH 一个工位的测量与 CPK：表格、图表两页（对象名带工位 id）
// 20261125 ZJH 表转过来排（用户 2026-11-25 定）：每项一列，行是本件值、下限、上限、结论、件数、均值、标准差、CPK
QStackedWidget* newMeasureStack(QWidget* pParent, int nStationId, QTableWidget*& pTable, MeasureChart*& pChart) {
    auto* pStack = new QStackedWidget(pParent);
    pStack->setObjectName(QStringLiteral("measureStack_%1").arg(nStationId));
    pTable = new QTableWidget(8, 0, pStack);
    pTable->setObjectName(QStringLiteral("measureTable_%1").arg(nStationId));
    pTable->setToolTip(
        QStringLiteral("这个工位每一项：这一件量出来的值、上下限、结论，和同品种最近 N 件的件数、均值、标准差、CPK"
                       "（满 30 件才算；< 1.33 黄、< 1.0 红）；不合格的值标红"));
    // 20261125 ZJH 每行的行名带自己的悬停说明（不给就落到整张表的长说明上，盖住下面几行）
    const std::pair<QString, QString> arrRows[] = {
        {QStringLiteral("本件值"), QStringLiteral("这一件量出来的值；不合格标红")},
        {QStringLiteral("下限"), QStringLiteral("这一项的下限（品种里定）")},
        {QStringLiteral("上限"), QStringLiteral("这一项的上限（品种里定）")},
        {QStringLiteral("结论"), QStringLiteral("这一件这一项 OK / NG")},
        {QStringLiteral("件数"), QStringLiteral("同品种最近 N 件里有几件进了统计")},
        {QStringLiteral("均值"), QStringLiteral("最近 N 件的平均值")},
        {QStringLiteral("标准差"), QStringLiteral("最近 N 件的标准差")},
        {QStringLiteral("CPK"), QStringLiteral("满 30 件才算；< 1.33 黄、< 1.0 红")},
    };
    for (int r = 0; r < 8; ++r) {
        auto* pRowHead = new QTableWidgetItem(arrRows[r].first);
        pRowHead->setToolTip(arrRows[r].second);
        pTable->setVerticalHeaderItem(r, pRowHead);
    }
    pTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);  // 20261125 ZJH 各项平分宽度
    pTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    pTable->setSelectionMode(QAbstractItemView::NoSelection);
    pStack->addWidget(pTable);
    pChart = new MeasureChart(pStack);
    pChart->setObjectName(QStringLiteral("measureChart_%1").arg(nStationId));
    pChart->setToolTip(
        QStringLiteral("这个工位每项一小格，格子标题写 CPK（< 1.33 黄、< 1.0 红）；超上下限的点、柱子标红"));
    pStack->addWidget(pChart);
    // 20261125 ZJH 表高按 8 行撑开，一眼看全；图表和表格一样高
    pStack->setFixedHeight(pTable->horizontalHeader()->sizeHint().height() +
                           pTable->rowCount() * pTable->verticalHeader()->defaultSectionSize() +
                           2 * pTable->frameWidth() + 2);
    pStack->setVisible(false);  // 20261128 ZJH 出了测量项才显示（refreshMeasure）
    return pStack;
}

// 20261128 ZJH 图块小标题栏开头写的位置：工位 · 拍照位 · 相机（用户 2026-11-28：每块图顶上单独一条写工位、拍照位）
QString segWhere(const Station& station, const Shot& shot, const Camera* pCamera) {
    return QStringLiteral("%1 · %2 · %3").arg(station.strName, shot.strName, pCamera ? pCamera->strName : QString());
}

// 20261128 ZJH 一句话里有没有这个名字（后面紧跟数字的不算：“拍照位1”不能认成“拍照位10”）
bool mentions(const QString& strText, const QString& strName) {
    if (strName.isEmpty()) {
        return false;
    }
    for (qsizetype nAt = strText.indexOf(strName); nAt >= 0; nAt = strText.indexOf(strName, nAt + 1)) {
        const qsizetype nEnd = nAt + strName.size();
        if (nEnd >= strText.size() || !strText.at(nEnd).isDigit()) {
            return true;
        }
    }
    return false;
}

// 20261128 ZJH 报警算不算这个拍照位的：报警只有一句话，按里面写没写这个拍照位的名字、它用的相机名认
bool alarmOfShot(const QString& strText, const Shot& shot, const Project& project) {
    if (mentions(strText, shot.strName)) {
        return true;
    }
    for (const Camera& camera : project.listCameras) {
        if (shot.acquire.listCameraIds.contains(camera.nId) && mentions(strText, camera.strName)) {
            return true;
        }
    }
    return false;
}

// 20261128 ZJH 记录页签下面那段说明：时间、拍照位、品种、结论、各项数值、用时、图
// 只给选中的那一条拼（原来每次刷新给 200 条全拼一遍，要解 200 次判定项 JSON）
QString recordDetailText(const RecordRow& row) {
    QStringList listItems;  // 20261123 ZJH 各项数值
    for (const QJsonValue& value : QJsonDocument::fromJson(row.strItems.toUtf8()).array()) {
        const QJsonObject obj = value.toObject();
        listItems << QStringLiteral("%1 = %2（%3 ~ %4）%5")
                         .arg(obj.value(QStringLiteral("label")).toString(),
                              obj.value(QStringLiteral("value")).isNull()
                                  ? QStringLiteral("—")
                                  : QString::number(obj.value(QStringLiteral("value")).toDouble(), 'f', 4))
                         .arg(obj.value(QStringLiteral("lo")).toDouble())
                         .arg(obj.value(QStringLiteral("hi")).toDouble())
                         .arg(obj.value(QStringLiteral("pass")).toBool() ? QString() : QStringLiteral(" 不合格"));
    }
    // 20261123 ZJH 用时：取图、检测；PLC 触发的还有回写、受理到写回
    QString strTimes =
        QStringLiteral("取图 %1 ms · 检测 %2 ms").arg(row.dMsGrab, 0, 'f', 1).arg(row.dMsInspect, 0, 'f', 1);
    if (row.dMsTotal > 0) {
        strTimes += QStringLiteral(" · 回写 %1 ms · 受理到写回 %2 ms")
                        .arg(row.dMsWrite, 0, 'f', 1)
                        .arg(row.dMsTotal, 0, 'f', 1);
    }
    // 20261124 ZJH 一图多件：件数和每件的结论、毫米坐标
    if (row.nPieces >= 0) {
        strTimes += QStringLiteral("\n一图多件 %1 件：%2")
                        .arg(row.nPieces)
                        .arg(row.strPieces.isEmpty() ? QStringLiteral("—") : row.strPieces);
    }
    // 20261125 ZJH PLC 给了序列号、腔体号：写在第一行后面
    QString strTag;
    if (!row.strSerial.isEmpty()) {
        strTag += QStringLiteral(" · 序列号 %1").arg(row.strSerial);
    }
    if (row.nCavity > 0) {
        strTag += QStringLiteral(" · 腔体 %1").arg(row.nCavity);
    }
    // 20261126 ZJH 读到的码 / 字
    if (!row.strText.isEmpty()) {
        strTag += QStringLiteral(" · 码 %1").arg(row.strText);
    }
    return QStringLiteral("%1 %2 · %3 · 品种「%4」%12 · 第 %5 拍 · %6（结果码 %7）%8\n%11\n%9%10")
        .arg(row.dtTime.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")), row.strStation, row.strShot, row.strRecipe)
        .arg(row.nSeq)
        .arg(row.strResult)
        .arg(row.nCode)
        .arg(row.strReason.isEmpty() ? QString() : QStringLiteral("：%1").arg(row.strReason))
        .arg(listItems.join(QStringLiteral("\n")))
        .arg(row.listImages.isEmpty()
                 ? QStringLiteral("\n没存图")
                 : QStringLiteral("\n图：%1").arg(QDir::toNativeSeparators(row.listImages.first())))
        .arg(strTimes)
        .arg(strTag);
}

}  // namespace

ProductionView::ProductionView(AppController& controller, QWidget* pParent) : QWidget(pParent), m_ctrl(controller) {
    setObjectName(QStringLiteral("productionView"));
    auto* pLayout = new QHBoxLayout(this);
    pLayout->setContentsMargins(4, 4, 4, 4);
    // 20261125 ZJH 左边：上面相机图，下面测量值和 CPK 表（用户 2026-11-25 要生产画面上同时看到 CPK 和实际量出来的数）
    auto* pLeft = new QWidget(this);
    auto* pLeftLayout = new QVBoxLayout(pLeft);
    pLeftLayout->setContentsMargins(0, 0, 0, 0);
    m_pTiles = new QWidget(pLeft);
    m_pTiles->setObjectName(QStringLiteral("tileArea"));
    // 20261128 ZJH 图块排在中间那一块里，两边各一段弹簧：按图的比例收窄时只限中间那块最宽多少，空出来的归两边弹簧。
    // 原来用排图块的边距收，边距会算进最小宽度，窄屏（1024 宽、右栏展开）上把图块挤得比最小还窄
    auto* pTilesRow = new QHBoxLayout(m_pTiles);
    pTilesRow->setContentsMargins(0, 0, 0, 0);
    pTilesRow->setSpacing(0);
    m_pTileInner = new QWidget(m_pTiles);
    m_pTileInner->setObjectName(QStringLiteral("tileInner"));
    pTilesRow->addStretch(0);
    pTilesRow->addWidget(m_pTileInner, 1);
    pTilesRow->addStretch(0);
    m_pTileGrid = new QGridLayout(m_pTileInner);
    m_pTileGrid->setContentsMargins(0, 0, 0, 0);
    m_pTileGrid->setSpacing(8);          // 20261128 ZJH 图块之间留缝（用户 2026-11-28：不要挤在一起）
    m_pTiles->installEventFilter(this);  // 20261128 ZJH 大小变了重新按图的比例排
    pLeftLayout->addWidget(m_pTiles, 1);
    // 20261128 ZJH 最底下一条（用户 2026-11-28 要能收起、能看折线图和柱状图）：切换表格、折线图、柱状图，收起、展开。
    // 表格、图表本身在各工位的框里（用户 2026-11-28 第三轮：CPK 按工位统计，不跨到别的工位底下），这一条各工位共用
    m_pMeasurePanel = new QWidget(pLeft);
    m_pMeasurePanel->setObjectName(QStringLiteral("measurePanel"));
    auto* pPanelLayout = new QVBoxLayout(m_pMeasurePanel);
    pPanelLayout->setContentsMargins(0, 2, 0, 0);
    pPanelLayout->setSpacing(2);
    auto* pHead = new QWidget(m_pMeasurePanel);
    pHead->setObjectName(QStringLiteral("measureHead"));
    auto* pHeadLayout = new QHBoxLayout(pHead);
    pHeadLayout->setContentsMargins(8, 2, 4, 2);
    pHeadLayout->setSpacing(0);
    auto* pHeadTitle = new QLabel(QStringLiteral("测量与 CPK"), pHead);
    pHeadTitle->setObjectName(QStringLiteral("measureTitle"));
    pHeadTitle->setToolTip(
        QStringLiteral("每个工位框的底下一张：这个工位单拍单件的拍照位每一项尺寸，这一件的值和同品种最近 N 件的统计"));
    pHeadLayout->addWidget(pHeadTitle);
    pHeadLayout->addStretch(1);
    // 20261128 ZJH 表格、折线图、柱状图三个贴在一起成一组切换
    const std::pair<QString, QString> arrViews[] = {
        {QStringLiteral("表格"), QStringLiteral("看表格：每项本件值、上下限、结论、件数、均值、标准差、CPK")},
        {QStringLiteral("折线图"), QStringLiteral("看折线图：每项最近 N 件的值怎么走，红虚线是上下限、灰虚线是均值")},
        {QStringLiteral("柱状图"), QStringLiteral("看柱状图：每项最近 N 件的值落在哪一段（分布），红虚线是上下限")},
    };
    const QString arrViewNames[] = {QStringLiteral("btnMeasureTable"), QStringLiteral("btnMeasureLine"),
                                    QStringLiteral("btnMeasureBar")};
    for (int k = 0; k < 3; ++k) {
        m_pViewButtons[k] = new QPushButton(arrViews[k].first, pHead);
        m_pViewButtons[k]->setObjectName(arrViewNames[k]);
        m_pViewButtons[k]->setToolTip(arrViews[k].second);
        m_pViewButtons[k]->setCheckable(true);
        m_pViewButtons[k]->setProperty("seg", k == 0 ? "first" : (k == 2 ? "last" : "mid"));
        connect(m_pViewButtons[k], &QPushButton::clicked, this, [this, k] {
            // 20261128 ZJH 收起着点了哪种图：顺手展开
            m_nMeasureView = k;
            setMeasureShown(true);
            applyPanels();
            saveUiState();
        });
        pHeadLayout->addWidget(m_pViewButtons[k]);
    }
    pHeadLayout->addSpacing(8);
    m_pMeasureFold = new QPushButton(pHead);
    m_pMeasureFold->setObjectName(QStringLiteral("btnMeasureFold"));
    m_pMeasureFold->setToolTip(QStringLiteral("收起或展开各工位的测量统计；收起后图放大"));
    connect(m_pMeasureFold, &QPushButton::clicked, this, [this] {
        setMeasureShown(!measureShown());
        applyPanels();
        saveUiState();
    });
    pHeadLayout->addWidget(m_pMeasureFold);
    pPanelLayout->addWidget(pHead);
    pLeftLayout->addWidget(m_pMeasurePanel);
    pLayout->addWidget(pLeft, 1);
    // 20261128 ZJH 右栏的把手：一条细竖条，点一下收起或展开右栏
    m_pSideToggle = new QPushButton(this);
    m_pSideToggle->setObjectName(QStringLiteral("btnSideToggle"));
    m_pSideToggle->setFixedWidth(16);
    m_pSideToggle->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    connect(m_pSideToggle, &QPushButton::clicked, this, [this] {
        m_bSideShown = !m_bSideShown;
        applyPanels();
        saveUiState();
    });
    pLayout->addWidget(m_pSideToggle);
    m_pRight = new QWidget(this);
    m_pRight->setObjectName(QStringLiteral("prodSide"));
    m_pRight->setFixedWidth(330);
    auto* pRight = m_pRight;
    auto* pRightLayout = new QVBoxLayout(pRight);
    m_pVerdict = new QLabel(QStringLiteral("未启动"), pRight);
    m_pVerdict->setObjectName(QStringLiteral("lineVerdict"));
    m_pVerdict->setToolTip(QStringLiteral("全线判定：OK / NG / 等件 / 未启动"));
    m_pVerdict->setAlignment(Qt::AlignCenter);
    m_pVerdict->setMinimumHeight(90);
    // 20261128 ZJH 用户 2026-11-28：右栏顶上不放大字了，各工位的状态写在工位框顶那一行；
    // 这个标签不显示，只留着算全线判定（右栏收起时顶栏照它显示）
    m_pVerdict->setVisible(false);
    m_pStopLabel = new QLabel(pRight);
    m_pStopLabel->setObjectName(QStringLiteral("stopLabel"));
    m_pStopLabel->setToolTip(QStringLiteral("停线原因：排除后点复位才能再启动"));
    m_pStopLabel->setWordWrap(true);
    pRightLayout->addWidget(m_pStopLabel);
    m_pReset = new QPushButton(QStringLiteral("复位"), pRight);
    m_pReset->setObjectName(QStringLiteral("btnReset"));
    m_pReset->setToolTip(QStringLiteral("排除停线原因后点它，才能再启动"));
    connect(m_pReset, &QPushButton::clicked, this, [this] { m_ctrl.resetLine(); });
    pRightLayout->addWidget(m_pReset);
    // 20261123 ZJH PLC 状态
    m_pPlcLabel = new QLabel(pRight);
    m_pPlcLabel->setObjectName(QStringLiteral("plcStatus"));
    m_pPlcLabel->setToolTip(QStringLiteral("PLC 连没连上；断开时每秒自己重连"));
    m_pPlcLabel->setWordWrap(true);
    // 20261128 ZJH PLC 状态这一行右边一个明显的〔隐藏〕（用户 2026-11-28 要右栏能隐藏，原来那条细把手找不到）
    auto* pPlcRow = new QHBoxLayout();
    pPlcRow->setContentsMargins(0, 0, 0, 0);
    pPlcRow->addWidget(m_pPlcLabel, 1);
    m_pSideHide = new QPushButton(QStringLiteral("隐藏 ›"), pRight);
    m_pSideHide->setObjectName(QStringLiteral("btnSideHide"));
    m_pSideHide->setToolTip(
        QStringLiteral("把右栏（检查项、报警、记录、操作、统计）收起来，图放大；收起后点右边的〔展开〕拿回来"));
    connect(m_pSideHide, &QPushButton::clicked, this, [this] {
        m_bSideShown = false;
        applyPanels();
        saveUiState();
    });
    pPlcRow->addWidget(m_pSideHide, 0, Qt::AlignTop);
    pRightLayout->addLayout(pPlcRow);
    m_pTabs = new QTabWidget(pRight);
    m_pTabs->setObjectName(QStringLiteral("prodTabs"));
    m_pTabs->setToolTip(QStringLiteral("检查项和报警"));
    m_pItems = new QTableWidget(0, 4, m_pTabs);
    m_pItems->setObjectName(QStringLiteral("itemTable"));
    m_pItems->setToolTip(QStringLiteral("最新一拍的检查项；悬停看原因"));
    m_pItems->setHorizontalHeaderLabels(
        {QStringLiteral("拍照位"), QStringLiteral("项"), QStringLiteral("值"), QStringLiteral("结果")});
    // 20261125 ZJH 右边栏只有 330 宽：项名那列占剩下的，其余按内容；不出横向滚动条，行号不要
    m_pItems->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_pItems->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_pItems->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_pItems->verticalHeader()->setVisible(false);
    m_pItems->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_pTabs->addTab(m_pItems, QStringLiteral("检查项"));
    auto* pAlarmPage = new QWidget(m_pTabs);
    auto* pAlarmLayout = new QVBoxLayout(pAlarmPage);
    m_pAlarms = new QListWidget(pAlarmPage);
    m_pAlarms->setObjectName(QStringLiteral("alarmList"));
    m_pAlarms->setToolTip(QStringLiteral("报警保留到确认"));
    pAlarmLayout->addWidget(m_pAlarms);
    auto* pAck = new QPushButton(QStringLiteral("全部确认"), pAlarmPage);
    pAck->setObjectName(QStringLiteral("btnAckAll"));
    pAck->setToolTip(QStringLiteral("把所有报警标为已确认"));
    connect(pAck, &QPushButton::clicked, this, [this] { m_ctrl.ackAllAlarms(); });
    pAlarmLayout->addWidget(pAck);
    m_pTabs->addTab(pAlarmPage, QStringLiteral("报警"));
    // 20261123 ZJH 记录页签：筛选、表、看一条、打开图、导出
    m_pRecordPage = new QWidget(m_pTabs);
    auto* pRecLayout = new QVBoxLayout(m_pRecordPage);
    auto* pFilter = new QGridLayout();
    auto combo = [this](const QString& strObj, const QString& strTip) {
        auto* pCombo = new QComboBox(m_pRecordPage);
        pCombo->setObjectName(strObj);
        pCombo->setToolTip(strTip);
        connect(pCombo, &QComboBox::activated, this, [this] { refreshRecords(); });
        return pCombo;
    };
    m_pRecRange = combo(QStringLiteral("recRange"), QStringLiteral("看哪段时间的记录"));
    m_pRecRange->addItem(QStringLiteral("最近 1 小时"), 3600);
    m_pRecRange->addItem(QStringLiteral("今天"), -1);
    m_pRecRange->addItem(QStringLiteral("最近 7 天"), 7 * 86400);
    m_pRecRange->addItem(QStringLiteral("全部"), 0);
    m_pRecResult = combo(QStringLiteral("recResult"), QStringLiteral("只看 OK、只看 NG，或者都看"));
    m_pRecResult->addItem(QStringLiteral("OK 和 NG"), QString());
    m_pRecResult->addItem(QStringLiteral("只看 OK"), QStringLiteral("OK"));
    m_pRecResult->addItem(QStringLiteral("只看 NG"), QStringLiteral("NG"));
    m_pRecRecipe = combo(QStringLiteral("recRecipe"), QStringLiteral("只看某个品种"));
    m_pRecShot = combo(QStringLiteral("recShot"), QStringLiteral("只看某个工位的某个拍照位"));
    pFilter->addWidget(m_pRecRange, 0, 0);
    pFilter->addWidget(m_pRecResult, 0, 1);
    pFilter->addWidget(m_pRecRecipe, 1, 0);
    pFilter->addWidget(m_pRecShot, 1, 1);
    // 20261125 ZJH 序列号、腔体号（PLC 给的，docs/11 Q19）
    m_pRecSerial = new QLineEdit(m_pRecordPage);
    m_pRecSerial->setObjectName(QStringLiteral("recSerial"));
    m_pRecSerial->setPlaceholderText(QStringLiteral("序列号里含…"));
    m_pRecSerial->setToolTip(QStringLiteral("只看序列号里含这段字的（不分大小写）；空着不按序列号筛"));
    m_pRecSerial->setClearButtonEnabled(true);
    connect(m_pRecSerial, &QLineEdit::editingFinished, this, [this] { refreshRecords(); });
    m_pRecCavity = new QSpinBox(m_pRecordPage);
    m_pRecCavity->setObjectName(QStringLiteral("recCavity"));
    m_pRecCavity->setToolTip(QStringLiteral("只看某个腔体号（PLC 检测时给的）；0 = 全部腔体"));
    m_pRecCavity->setRange(0, 999);
    m_pRecCavity->setPrefix(QStringLiteral("腔体 "));
    m_pRecCavity->setSpecialValueText(QStringLiteral("全部腔体"));
    m_pRecCavity->setKeyboardTracking(false);
    connect(m_pRecCavity, &QSpinBox::valueChanged, this, [this] { refreshRecords(); });
    pFilter->addWidget(m_pRecSerial, 2, 0);
    pFilter->addWidget(m_pRecCavity, 2, 1);
    pRecLayout->addLayout(pFilter);
    m_pRecTable = new QTableWidget(0, 4, m_pRecordPage);
    m_pRecTable->setObjectName(QStringLiteral("recTable"));
    m_pRecTable->setToolTip(QStringLiteral("最近 200 条，最新的在上面；点一条看各项数值"));
    m_pRecTable->setHorizontalHeaderLabels(
        {QStringLiteral("时间"), QStringLiteral("拍照位"), QStringLiteral("品种"), QStringLiteral("结果")});
    // 20261123 ZJH 右栏窄：时间、结果按内容宽，拍照位、品种分剩下的；不要行号
    // 20261128 ZJH 时间、结果两列不能设“按内容自动定宽”：那样每放一个格子 Qt 就把整列重量一遍，
    // 200 行一刷新要近 2 秒、界面卡死（用户现场记录页签很卡）；改成填完表在 refreshRecords 里量一次
    m_pRecTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Interactive);
    m_pRecTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_pRecTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_pRecTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Interactive);
    m_pRecTable->verticalHeader()->setVisible(false);
    m_pRecTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_pRecTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_pRecTable->setSelectionMode(QAbstractItemView::SingleSelection);
    pRecLayout->addWidget(m_pRecTable, 1);
    m_pRecCount = new QLabel(m_pRecordPage);
    m_pRecCount->setObjectName(QStringLiteral("recCount"));
    m_pRecCount->setToolTip(QStringLiteral("符合筛选的一共几条（表里最多列 200 条）"));
    pRecLayout->addWidget(m_pRecCount);
    m_pRecDetail = new QLabel(m_pRecordPage);
    m_pRecDetail->setObjectName(QStringLiteral("recDetail"));
    m_pRecDetail->setToolTip(QStringLiteral("选中的这一条：原因、各项数值和上下限、存下的图"));
    m_pRecDetail->setWordWrap(true);
    pRecLayout->addWidget(m_pRecDetail);
    auto* pRecButtons = new QHBoxLayout();
    m_pRecOpen = new QPushButton(QStringLiteral("打开图"), m_pRecordPage);
    m_pRecOpen->setObjectName(QStringLiteral("btnRecOpen"));
    m_pRecOpen->setToolTip(QStringLiteral("用系统的看图软件打开这一条存下的原图"));
    connect(m_pRecOpen, &QPushButton::clicked, this, [this] {
        const QString strPath = m_pRecOpen->property("path").toString();
        // 20261123 ZJH 图没了（过期删了、存图根换了）
        if (strPath.isEmpty() || !QFileInfo::exists(strPath)) {
            Q_EMIT m_ctrl.toast(QStringLiteral("图不在了：%1").arg(QDir::toNativeSeparators(strPath)));
            return;
        }
        QDesktopServices::openUrl(QUrl::fromLocalFile(strPath));
    });
    auto* pExport = new QPushButton(QStringLiteral("导出"), m_pRecordPage);
    pExport->setObjectName(QStringLiteral("btnRecExport"));
    pExport->setToolTip(QStringLiteral("把符合筛选的全部记录导出成 CSV（Excel 能直接打开）"));
    connect(pExport, &QPushButton::clicked, this, [this] {
        const QString strSuggested =
            QDir(m_ctrl.dataRoot())
                .filePath(QStringLiteral("记录_%1.csv")
                              .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"))));
        const QString strPath = m_fnPickSave
                                    ? m_fnPickSave(strSuggested)
                                    : QFileDialog::getSaveFileName(this, QStringLiteral("导出记录"), strSuggested,
                                                                   QStringLiteral("CSV (*.csv)"));
        // 20261123 ZJH 没选
        if (strPath.isEmpty()) {
            return;
        }
        const RecordFilter filter = m_filterRec;
        QString strErr;
        // 20261123 ZJH 导不出
        if (!m_ctrl.recordDb().exportCsv(filter, strPath, strErr)) {
            Q_EMIT m_ctrl.toast(QStringLiteral("导出失败：%1").arg(strErr));
            return;
        }
        Q_EMIT m_ctrl.toast(QStringLiteral("导出到 %1").arg(QDir::toNativeSeparators(strPath)));
    });
    pRecButtons->addWidget(m_pRecOpen);
    pRecButtons->addStretch(1);
    pRecButtons->addWidget(pExport);
    pRecLayout->addLayout(pRecButtons);
    m_pTabs->addTab(m_pRecordPage, QStringLiteral("记录"));
    // 20261124 ZJH 操作页签：谁、什么时候、做了什么（docs/08 第 5 节）
    m_pOpsPage = new QWidget(m_pTabs);
    m_pOpsPage->setObjectName(QStringLiteral("opsPage"));
    auto* pOpsLayout = new QVBoxLayout(m_pOpsPage);
    m_pOpsTable = new QTableWidget(0, 3, m_pOpsPage);
    m_pOpsTable->setObjectName(QStringLiteral("opsTable"));
    m_pOpsTable->setToolTip(QStringLiteral("最近 200 条操作，最新的在上面：谁、什么时候、做了什么"));
    m_pOpsTable->setHorizontalHeaderLabels({QStringLiteral("时间"), QStringLiteral("谁"), QStringLiteral("做了什么")});
    // 20261128 ZJH 时间、谁两列不设“按内容自动定宽”（200 行一刷新要卡近 2 秒，同记录表），refreshOps 填完量一次
    m_pOpsTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Interactive);
    m_pOpsTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Interactive);
    m_pOpsTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_pOpsTable->verticalHeader()->setVisible(false);
    m_pOpsTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_pOpsTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    pOpsLayout->addWidget(m_pOpsTable, 1);
    auto* pOpsExport = new QPushButton(QStringLiteral("导出"), m_pOpsPage);
    pOpsExport->setObjectName(QStringLiteral("btnOpsExport"));
    pOpsExport->setToolTip(QStringLiteral("把全部操作记录导出成 CSV（Excel 能直接打开）"));
    connect(pOpsExport, &QPushButton::clicked, this, [this] {
        const QString strSuggested =
            QDir(m_ctrl.dataRoot())
                .filePath(QStringLiteral("操作记录_%1.csv")
                              .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"))));
        const QString strPath = m_fnPickSave
                                    ? m_fnPickSave(strSuggested)
                                    : QFileDialog::getSaveFileName(this, QStringLiteral("导出操作记录"), strSuggested,
                                                                   QStringLiteral("CSV (*.csv)"));
        // 20261124 ZJH 没选
        if (strPath.isEmpty()) {
            return;
        }
        QString strErr;
        if (!m_ctrl.recordDb().exportOpsCsv(strPath, strErr)) {
            Q_EMIT m_ctrl.toast(QStringLiteral("导出失败：%1").arg(strErr));
            return;
        }
        Q_EMIT m_ctrl.toast(QStringLiteral("导出到 %1").arg(QDir::toNativeSeparators(strPath)));
    });
    pOpsLayout->addWidget(pOpsExport, 0, Qt::AlignRight);
    m_pTabs->addTab(m_pOpsPage, QStringLiteral("操作"));
    // 20261125 ZJH 统计页签（docs/11 Q18）：当前品种、每个拍照位每项一行；CPK < 1.33 黄、< 1.0 红
    m_pStatsPage = new QWidget(m_pTabs);
    auto* pStatsLayout = new QVBoxLayout(m_pStatsPage);
    m_pStatsCavity = new QComboBox(m_pStatsPage);
    m_pStatsCavity->setObjectName(QStringLiteral("statsCavity"));
    m_pStatsCavity->setToolTip(
        QStringLiteral("看全部腔体合起来算的，还是某个腔体单算的（拍照位设置里勾了“按腔体号分开”才有分开的）"));
    connect(m_pStatsCavity, &QComboBox::activated, this, [this] { refreshStats(); });
    pStatsLayout->addWidget(m_pStatsCavity);
    m_pStatsTable = new QTableWidget(0, 5, m_pStatsPage);
    m_pStatsTable->setObjectName(QStringLiteral("statsTable"));
    m_pStatsTable->setToolTip(
        QStringLiteral("每项最近 N 件（拍照位设置里定，缺省 50）的件数、均值、标准差、CPK；够 30 件才算 CPK；"
                       "规格限用判定的上下限；CPK 小于 1.33 标黄、小于 1.0 标红"));
    // 20261125 ZJH 右栏窄：CPK 紧跟项名放第二列，别的列按内容宽，项名占剩下的
    m_pStatsTable->setHorizontalHeaderLabels({QStringLiteral("项"), QStringLiteral("CPK"), QStringLiteral("件数"),
                                              QStringLiteral("均值"), QStringLiteral("标准差")});
    m_pStatsTable->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_pStatsTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_pStatsTable->verticalHeader()->setVisible(false);
    m_pStatsTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    pStatsLayout->addWidget(m_pStatsTable, 1);
    auto* pStatsExport = new QPushButton(QStringLiteral("导出"), m_pStatsPage);
    pStatsExport->setObjectName(QStringLiteral("btnStatsExport"));
    pStatsExport->setToolTip(QStringLiteral("把当前品种各拍照位每项的统计导出成 CSV（按腔体分开的每个腔体各一段）"));
    connect(pStatsExport, &QPushButton::clicked, this, [this] {
        const QString strSuggested =
            QDir(m_ctrl.dataRoot())
                .filePath(QStringLiteral("统计_%1.csv")
                              .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"))));
        const QString strPath = m_fnPickSave
                                    ? m_fnPickSave(strSuggested)
                                    : QFileDialog::getSaveFileName(this, QStringLiteral("导出统计"), strSuggested,
                                                                   QStringLiteral("CSV (*.csv)"));
        // 20261125 ZJH 没选
        if (strPath.isEmpty()) {
            return;
        }
        QString strErr;
        if (!m_ctrl.exportCpkCsv(strPath, strErr)) {
            Q_EMIT m_ctrl.toast(QStringLiteral("导出失败：%1").arg(strErr));
            return;
        }
        Q_EMIT m_ctrl.toast(QStringLiteral("统计导出到 %1").arg(QDir::toNativeSeparators(strPath)));
    });
    pStatsLayout->addWidget(pStatsExport, 0, Qt::AlignRight);
    m_pTabs->addTab(m_pStatsPage, QStringLiteral("统计"));
    // 20261128 ZJH 人点了一条：记下记录号（之后刷新跟着这一条，不跟行号），点了哪一条才拼哪一条的说明
    // （refreshRecords 自己选中时挡了信号，到这里的都是人点的）
    connect(m_pRecTable, &QTableWidget::currentCellChanged, this, [this](int nRow) {
        m_nRecPickedId = nRow >= 0 && nRow < m_listRecRows.size() ? m_listRecRows[nRow].nId : 0;
        showRecordDetail(nRow);
    });
    connect(m_pTabs, &QTabWidget::currentChanged, this, [this] {
        if (m_pTabs->currentWidget() == m_pRecordPage) {
            refreshRecords();
        } else if (m_pTabs->currentWidget() == m_pOpsPage) {
            refreshOps();  // 20261124 ZJH 切到操作页签时重查
        } else if (m_pTabs->currentWidget() == m_pStatsPage) {
            refreshStats();  // 20261125 ZJH 切到统计页签时重算
        }
    });
    // 20261123 ZJH 生产中、看着记录页签时每秒重查
    m_pRecTimer = new QTimer(this);
    m_pRecTimer->setInterval(1000);
    connect(m_pRecTimer, &QTimer::timeout, this, [this] {
        if (m_ctrl.running() && m_pRecordPage->isVisible()) {
            refreshRecords();
        }
        // 20261125 ZJH 统计页签开着：每秒重算
        if (m_ctrl.running() && m_pStatsPage->isVisible()) {
            refreshStats();
        }
    });
    m_pRecTimer->start();
    pRightLayout->addWidget(m_pTabs, 1);
    // 20261126 ZJH 右栏最底下一句说明（原型有）：生产时谁来触发、要改参数去哪；字在 refresh 里按有没有设 PLC 填
    m_pRunNote = new QLabel(pRight);
    m_pRunNote->setObjectName(QStringLiteral("runNote"));
    m_pRunNote->setToolTip(QStringLiteral("生产时由谁触发检测；生产画面不能改参数，要改先停止再切到调机"));
    m_pRunNote->setWordWrap(true);
    pRightLayout->addWidget(m_pRunNote);
    pLayout->addWidget(pRight);
    loadUiState();
    applyPanels();
}

QString ProductionView::lineText() const {
    return m_pVerdict->text();
}

QString ProductionView::lineState() const {
    return m_pVerdict->property("state").toString();
}

bool ProductionView::sideShown() const {
    return m_bSideShown || m_ctrl.lineStopped();
}

// 20261128 ZJH 放图块的那块、各块图大小变了：等这一轮排完再按图的比例收一次（排的时候量到的大小还是旧的）
// 20261128 ZJH 双击图块上面的标题栏：弹这个工位拍照位的报警和记录（用户 2026-11-28；双击图不算，图照旧复位）
bool ProductionView::eventFilter(QObject* pWatched, QEvent* pEvent) {
    if (pEvent->type() == QEvent::MouseButtonDblClick) {
        const QVariant varShot = pWatched->property("gwShotId");
        if (varShot.isValid()) {
            showShotDetail(varShot.toInt());
            return true;
        }
    }
    if (pEvent->type() == QEvent::Resize && !m_bPackPending) {
        m_bPackPending = true;
        QTimer::singleShot(0, this, [this] { packTiles(); });
    }
    return QWidget::eventFilter(pWatched, pEvent);
}

// 20261128 ZJH 图块按图的比例收在中间（用户 2026-11-28：图两边的空白太多）。
// 图是按高度撑满的时候，每块图两边会空出来；把空出来的宽度挪到整块图的左右两边，图块挨在一起不留空列。
// 不用公式推，直接量排好以后每块图多大：每一行（同一高度的几块图）比图本身宽出来多少，取最少的那一行，
// 中间那块（m_pTileInner）最宽就限到现在的宽度减掉它；图本来就被宽度卡着（宽出来是负的）就放宽回去。
// 只限最宽、不加边距：地方不够时中间那块照样能缩到图块的最小宽度（1024 宽右栏展开时四块图不再被挤掉）。
// 阵列图块不是这种图，不收
void ProductionView::packTiles() {
    m_bPackPending = false;
    if (!m_pTiles->isVisible()) {
        return;
    }
    QSet<ImageCanvas*> setCanvas;
    for (ImageCanvas* pCanvas : std::as_const(m_mapCanvas)) {
        setCanvas.insert(pCanvas);
    }
    for (const auto& listCams : std::as_const(m_mapSegmentCanvas)) {
        for (const auto& [nCameraId, pCam] : listCams) {
            Q_UNUSED(nCameraId);
            setCanvas.insert(pCam);
        }
    }
    QMap<int, double> mapRowSlack;  // 20261128 ZJH 每一行（图顶上的高度）这几块图一共宽出来多少
    for (ImageCanvas* pCanvas : std::as_const(setCanvas)) {
        if (!pCanvas->isVisible() || pCanvas->height() <= 0) {
            continue;
        }
        const int nTop = pCanvas->mapTo(m_pTiles, QPoint(0, 0)).y();
        const QSize sizeImage = pCanvas->imageSize();
        double dWant = pCanvas->width();  // 20261128 ZJH 没图的不动
        if (!sizeImage.isEmpty()) {
            dWant = std::max<double>(static_cast<double>(pCanvas->height()) * sizeImage.width() / sizeImage.height(),
                                     pCanvas->minimumWidth());
        }
        mapRowSlack[nTop] += pCanvas->width() - dWant;
    }
    const int nOldMax = m_pTileInner->maximumWidth();
    int nNewMax = QWIDGETSIZE_MAX;  // 20261128 ZJH 阵列图块、一块图都没有：不限
    if (m_mapArrayTile.isEmpty() && !mapRowSlack.isEmpty()) {
        const double dSlack = *std::min_element(mapRowSlack.cbegin(), mapRowSlack.cend());
        // 20261128 ZJH 不能比图块排得下的最小宽度还窄（标题字长的时候）
        nNewMax = std::max(m_pTileInner->width() - static_cast<int>(std::floor(dSlack)),
                           m_pTileInner->minimumSizeHint().width());
        if (nNewMax >= m_pTiles->width()) {
            nNewMax = QWIDGETSIZE_MAX;  // 20261128 ZJH 整块都用得上：不限
        }
    }
    // 20261128 ZJH 差几个像素不动（几块图分像素时有零头，不然会来回跳）
    if (nNewMax != QWIDGETSIZE_MAX && nOldMax != QWIDGETSIZE_MAX && std::abs(nNewMax - nOldMax) <= 4) {
        return;
    }
    if (nNewMax != nOldMax) {
        m_pTileInner->setMaximumWidth(nNewMax);
    }
}

// 20261128 ZJH 人点了收起 / 展开：记到现在这种屏幕（窄屏、宽屏）名下
void ProductionView::setMeasureShown(bool bShown) {
    (m_bNarrow ? m_bMeasureShownNarrow : m_bMeasureShown) = bShown;
}

// 20261128 ZJH 用户 2026-11-28：窄屏时底下的表缺省收起。窗口不到 s_nNarrowHeight 高（1024×700、1280×720、1366×768）算窄屏；
// 窄屏、宽屏的收起状态各记各的，窗口变了就换成那一种的
void ProductionView::resizeEvent(QResizeEvent* pEvent) {
    QWidget::resizeEvent(pEvent);
    const bool bNarrow = window()->height() < s_nNarrowHeight;
    if (bNarrow != m_bNarrow) {
        m_bNarrow = bNarrow;
        applyPanels();
    }
}

// 20261128 ZJH 按记下的状态收起、展开统计和右栏，换表格 / 图表
void ProductionView::applyPanels() {
    const bool bMeasure = measureShown();
    // 20261128 ZJH 各工位框底下的表一起收、一起换；没有尺寸测量项的工位一直不显示
    for (const StationMeasure& measure : std::as_const(m_mapStationMeasure)) {
        measure.pStack->setVisible(bMeasure && measure.bHasItems);
        measure.pStack->setCurrentIndex(m_nMeasureView == 0 ? 0 : 1);
        measure.pChart->setKind(m_nMeasureView == 2 ? MeasureChart::Kind::Bar : MeasureChart::Kind::Line);
    }
    for (int k = 0; k < 3; ++k) {
        m_pViewButtons[k]->setChecked(bMeasure && k == m_nMeasureView);
    }
    m_pMeasureFold->setText(bMeasure ? QStringLiteral("收起 ▾") : QStringLiteral("展开 ▴"));
    // 20261128 ZJH 停线时右栏一直开着：复位按钮、停线原因都在右栏上（硬规则 9：要人工复位）
    const bool bStopped = m_ctrl.lineStopped();
    const bool bSide = sideShown();
    const bool bSideChanged = m_pRight->isVisibleTo(this) != bSide;
    m_pRight->setVisible(bSide);
    // 20261128 ZJH 收起后把手上竖着写〔展开〕（用户 2026-11-28：一个箭头看不出来能点）
    m_pSideToggle->setText(bSide ? QStringLiteral("›") : QStringLiteral("‹\n\n展\n开"));
    m_pSideToggle->setFixedWidth(bSide ? 16 : 24);
    m_pSideHide->setVisible(!bStopped);  // 20261128 ZJH 停线时右栏一直开着，不给隐藏
    m_pSideToggle->setToolTip(
        bStopped
            ? QStringLiteral("停线了，右栏一直开着：排除原因后在右栏点〔复位〕")
            : (bSide ? QStringLiteral("收起右栏（全线判定、检查项、报警、记录、统计），图放大；收起后顶栏显示全线判定")
                     : QStringLiteral("展开右栏：全线判定、检查项、报警、记录、统计")));
    if (bSideChanged) {
        Q_EMIT lineStateChanged();
    }
}

// 20261128 ZJH 读 ui.json：读不到、内容不对都按缺省（统计展开看表格、右栏展开）
void ProductionView::loadUiState() {
    const BackupReadResult read = readFileWithBackup(
        QDir(m_ctrl.dataRoot()).filePath(QStringLiteral("ui.json")), [](const QByteArray& baData, QString& strWhy) {
            QJsonParseError err;
            const QJsonDocument doc = QJsonDocument::fromJson(baData, &err);
            if (!doc.isObject()) {
                strWhy = QStringLiteral("ui.json 不是一个 JSON 对象：%1").arg(err.errorString());
                return false;
            }
            return true;
        });
    if (!read.bOk) {
        return;
    }
    const QJsonObject obj = QJsonDocument::fromJson(read.baData).object();
    m_bMeasureShown = obj.value(QStringLiteral("measureShown")).toBool(true);
    m_bMeasureShownNarrow = obj.value(QStringLiteral("measureShownNarrow")).toBool(false);
    m_bSideShown = obj.value(QStringLiteral("sideShown")).toBool(true);
    const QString strView = obj.value(QStringLiteral("measureView")).toString();
    // 20261128 ZJH 认不得的按表格
    m_nMeasureView = strView == QStringLiteral("line") ? 1 : (strView == QStringLiteral("bar") ? 2 : 0);
}

// 20261128 ZJH 写 ui.json（改了就落盘，硬规则 2）；写不下去提示一句，界面照样按新的来
void ProductionView::saveUiState() {
    const char* arrViews[] = {"table", "line", "bar"};
    const QJsonObject obj{{QStringLiteral("measureShown"), m_bMeasureShown},
                          {QStringLiteral("measureShownNarrow"), m_bMeasureShownNarrow},
                          {QStringLiteral("measureView"), QString::fromLatin1(arrViews[m_nMeasureView])},
                          {QStringLiteral("sideShown"), m_bSideShown}};
    QDir().mkpath(m_ctrl.dataRoot());
    QString strErr;
    if (!writeFileAtomic(QDir(m_ctrl.dataRoot()).filePath(QStringLiteral("ui.json")),
                         QJsonDocument(obj).toJson(QJsonDocument::Indented), strErr)) {
        Q_EMIT m_ctrl.toast(QStringLiteral("生产画面收起、展开的状态没存下：%1").arg(strErr));
    }
}

// 20261119 ZJH 按拍照位数重建图块：1 个占满，2–4 个两列，更多三列
// 20261128 ZJH 用户 2026-11-28：一个工位的要在一起，不要一字排开。每个工位一个框，框顶一条标题栏：左边工位名，
// 右边这个工位的状态（用户第二轮：右栏顶上的大字挪到这一行）；工位的框按同样的规矩排，框里拍照位的图块也按同样的规矩排。
// 只有一个工位也套框（状态要有地方放）。测量和 CPK 按工位统计，放在这个工位框里的底下、和框一样宽
// （用户第二轮：不按拍照位放在每张图下面；第三轮：不跨到别的工位底下）
void ProductionView::rebuildTiles() {
    QStringList listSig;
    const Document* pDoc = m_ctrl.doc();
    QList<std::pair<const Station*, QList<const Shot*>>> listStations;  // 20261128 ZJH 有拍照位的工位，各自的拍照位
    // 20261128 ZJH 直接引用方案里的表（下面记的是指针，不能指到临时拷贝里）
    const QList<Station>& listAll = pDoc ? pDoc->project.listStations : s_listNoStations;
    for (const Station& station : listAll) {
        QList<const Shot*> listShots;
        for (const Shot& shot : station.listShots) {
            listShots.append(&shot);
            // 20261125 ZJH 分段的相机变了也要重建
            QStringList listCams;
            for (const auto& [nCameraId, params] : m_ctrl.segmentSources(shot)) {
                listCams << QString::number(nCameraId);
            }
            // 20261126 ZJH 改成阵列（拍角）或者改回去也要重建（阵列的图块是阵列图）；单件、多件之间改不重建
            listSig << QString::number(shot.nId) + QLatin1Char(':') + listCams.join('/') +
                           (shot.strPieces == QStringLiteral("array") ? QStringLiteral(":array") : QString());
        }
        if (!listShots.isEmpty()) {
            listStations.append({&station, listShots});
            listSig << QStringLiteral("S%1").arg(station.nId);  // 20261128 ZJH 拍照位换了工位也要重建
        }
    }
    const QString strSig = listSig.join(',');
    if (strSig == m_strTileSignature) {
        return;
    }
    m_strTileSignature = strSig;
    while (QLayoutItem* pItem = m_pTileGrid->takeAt(0)) {
        delete pItem->widget();
        delete pItem;
    }
    m_mapCanvas.clear();
    m_mapSegmentCanvas.clear();
    m_mapSegmentTitle.clear();
    m_mapTitle.clear();
    m_mapArrayTile.clear();
    m_mapStationVerdict.clear();
    m_mapStationMeasure.clear();
    m_pTileInner->setMaximumWidth(QWIDGETSIZE_MAX);  // 20261128 ZJH 重建后重新按图的比例收
    // 20261128 ZJH 几块排几列：1 个占满，2–4 个两列，更多三列（工位的框、框里的卡片都按这个）
    const auto colsFor = [](qsizetype nCount) { return nCount <= 1 ? 1 : (nCount <= 4 ? 2 : 3); };
    // 20261128 ZJH 用户 2026-11-28：图块不要挤在一起，每块单独有边框、顶上单独一条标题栏写工位、拍照位，不压在图上；
    // 双击哪块的标题栏弹那个工位拍照位的报警和记录（用户 2026-11-28 定：只认标题栏，双击图照旧是复位到整张）。
    // 标题栏记上拍照位 id（gwShotId），在 eventFilter 里认
    const auto watchDoubleClick = [this](QWidget* pWidget, int nShotId) {
        pWidget->setProperty("gwShotId", nShotId);
        pWidget->installEventFilter(this);
    };
    const QString strDblTip = QStringLiteral("双击看这个工位拍照位的报警和记录");
    const int nStationCols = colsFor(listStations.size());
    for (int s = 0; s < listStations.size(); ++s) {
        const Station& station = *listStations[s].first;
        const QList<const Shot*>& listShots = listStations[s].second;
        auto* pGroup = new QWidget(this);
        pGroup->setObjectName(QStringLiteral("stationGroup_%1").arg(station.nId));
        pGroup->setAttribute(Qt::WA_StyledBackground);
        pGroup->setProperty("stationGroup", true);
        auto* pGroupLayout = new QVBoxLayout(pGroup);
        pGroupLayout->setContentsMargins(6, 2, 6, 6);
        pGroupLayout->setSpacing(4);
        // 20261128 ZJH 框顶一条：工位名在左，状态在右
        auto* pHeadRow = new QHBoxLayout();
        pHeadRow->setContentsMargins(0, 0, 0, 0);
        auto* pStationTitle = new QLabel(station.strName, pGroup);
        pStationTitle->setObjectName(QStringLiteral("stationTitle_%1").arg(station.nId));
        pStationTitle->setToolTip(QStringLiteral("这个工位的拍照位都排在这一个框里"));
        pStationTitle->setProperty("tileHead", QStringLiteral("station"));
        pStationTitle->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        pHeadRow->addWidget(pStationTitle, 1);
        auto* pStationVerdict = new QLabel(QStringLiteral("未启动"), pGroup);
        pStationVerdict->setObjectName(QStringLiteral("stationVerdict_%1").arg(station.nId));
        pStationVerdict->setToolTip(
            QStringLiteral("这个工位最新一轮的结果：未启动 / 等件 / OK / NG / 停线（它的拍照位有一个 NG 就是 NG）"));
        pStationVerdict->setProperty("stationVerdict", true);  // 20261128 ZJH 样式表按它认
        pStationVerdict->setProperty("state", QStringLiteral("idle"));
        pStationVerdict->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        pHeadRow->addWidget(pStationVerdict);
        pGroupLayout->addLayout(pHeadRow);
        auto* pGrid = new QGridLayout();  // 20261128 ZJH 这个工位的图块排在这里
        pGrid->setContentsMargins(0, 0, 0, 0);
        pGrid->setSpacing(6);
        pGroupLayout->addLayout(pGrid, 1);
        StationMeasure measure;  // 20261128 ZJH 框里最底下：这个工位的测量与 CPK
        measure.pStack = newMeasureStack(pGroup, station.nId, measure.pTable, measure.pChart);
        pGroupLayout->addWidget(measure.pStack);
        m_mapStationMeasure.insert(station.nId, measure);
        m_pTileGrid->addWidget(pGroup, s / nStationCols, s % nStationCols);
        m_mapStationVerdict.insert(station.nId, pStationVerdict);
        const int nCols = colsFor(listShots.size());
        for (int i = 0; i < listShots.size(); ++i) {
            const Shot& shot = *listShots[i];
            const int nShotId = shot.nId;
            auto* pTile = new QWidget(this);
            pTile->setObjectName(QStringLiteral("tile_%1").arg(nShotId));
            pTile->setAttribute(Qt::WA_StyledBackground);
            auto* pTileLayout = new QVBoxLayout(pTile);
            pTileLayout->setContentsMargins(0, 0, 0, 0);
            pTileLayout->setSpacing(6);
            auto* pTitle = new QLabel(pTile);
            pTitle->setObjectName(QStringLiteral("tileTitle_%1").arg(nShotId));
            pTitle->setToolTip(QStringLiteral("工位、拍照位、相机、OK/NG 计数、本次结果；") + strDblTip);
            pTitle->setProperty("tileHead", QStringLiteral("bar"));
            // 20261128 ZJH 标题字长（NG 原因、计数）不撑宽图块：窄屏上图块照样缩到图的最小宽度，字放不下就截掉
            pTitle->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            watchDoubleClick(pTitle, nShotId);
            pTileLayout->addWidget(pTitle);
            pGrid->addWidget(pTile, i / nCols, i % nCols);
            m_mapTitle.insert(nShotId, pTitle);
            // 20261126 ZJH 阵列（拍角）：图块换成阵列图、汇总、四个角的小图
            if (shot.strPieces == QStringLiteral("array")) {
                pTile->setProperty("tileCell", true);  // 20261128 ZJH 整块一个框，标题栏在框里顶上
                pTileLayout->setContentsMargins(1, 1, 1, 1);
                pTileLayout->setSpacing(0);
                auto* pArray = new ArrayTile(nShotId, pTile);
                pTileLayout->addWidget(pArray, 1);
                m_mapArrayTile.insert(nShotId, pArray);
                continue;
            }
            auto* pCanvas = new ImageCanvas(pTile);
            pCanvas->setObjectName(QStringLiteral("tileCanvas_%1").arg(nShotId));
            pCanvas->setPlaceholder(QStringLiteral("等件"));
            // 20261127 ZJH 图块最小放到 160×100（画布缺省 320×240）：四台相机两行图加下面的测量表，
            // 矮屏幕（1920×1080 开 150% 缩放只有 720 高）上按缺省放不下
            pCanvas->setMinimumSize(s_nTileMinWidth, s_nTileMinHeight);
            pCanvas->installEventFilter(this);  // 20261128 ZJH 图块大小变了重新按图的比例收
            // 20261125 ZJH 按相机分段的拍照位（docs/11 Q23）：一台相机一块图，两列；第一块就是 tileCanvas_<拍照位>
            const QList<std::pair<int, ParamSet>> listSegments = m_ctrl.segmentSources(shot);
            if (listSegments.isEmpty()) {
                // 20261128 ZJH 一台相机：整块一个框，标题栏在框里顶上，图在下面
                pTile->setProperty("tileCell", true);
                pTileLayout->setContentsMargins(1, 1, 1, 1);
                pTileLayout->setSpacing(0);
                pTileLayout->addWidget(pCanvas, 1);
            } else {
                // 20261128 ZJH 分段：上面一条拍照位的总标题（计数、本次），下面每台相机一块，各自一个框、留缝
                pTitle->setProperty("tileHead", QStringLiteral("group"));
                auto* pCamGrid = new QGridLayout();
                pCamGrid->setSpacing(6);
                for (int k = 0; k < listSegments.size(); ++k) {
                    ImageCanvas* pCam = k == 0 ? pCanvas : new ImageCanvas(pTile);
                    if (k > 0) {
                        pCam->setObjectName(QStringLiteral("tileCanvas_%1_%2").arg(nShotId).arg(k + 1));
                        pCam->setPlaceholder(QStringLiteral("等件"));
                        pCam->setMinimumSize(s_nTileMinWidth, s_nTileMinHeight);  // 20261127 ZJH 同上
                        pCam->installEventFilter(this);                           // 20261128 ZJH 同上
                    }
                    // 20261125 ZJH 每块图上方一条标题：工位 · 拍照位 · 相机、这个位置这一拍的 OK / NG（原型每块图都有）
                    auto* pCell = new QWidget(pTile);
                    pCell->setObjectName(QStringLiteral("tileCell_%1_%2").arg(nShotId).arg(k + 1));
                    pCell->setAttribute(Qt::WA_StyledBackground);
                    pCell->setProperty("tileCell", true);
                    auto* pCellLayout = new QVBoxLayout(pCell);
                    pCellLayout->setContentsMargins(1, 1, 1, 1);
                    pCellLayout->setSpacing(0);
                    auto* pSegTitle = new QLabel(pCell);
                    pSegTitle->setObjectName(QStringLiteral("tileSegTitle_%1_%2").arg(nShotId).arg(k + 1));
                    pSegTitle->setToolTip(QStringLiteral("工位、拍照位、这台相机；这一拍 OK / NG，NG 时写是哪一项；") +
                                          strDblTip);
                    pSegTitle->setProperty("tileHead", QStringLiteral("bar"));
                    pSegTitle->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);  // 20261128 ZJH 同上
                    watchDoubleClick(pSegTitle, nShotId);
                    pCellLayout->addWidget(pSegTitle);
                    pCellLayout->addWidget(pCam, 1);
                    pCamGrid->addWidget(pCell, k / 2, k % 2);
                    m_mapSegmentCanvas[nShotId].append({listSegments[k].first, pCam});
                    m_mapSegmentTitle[nShotId].append(pSegTitle);
                }
                pTileLayout->addLayout(pCamGrid, 1);
            }
            m_mapCanvas.insert(nShotId, pCanvas);
        }
    }
}

void ProductionView::refresh() {
    rebuildTiles();
    m_pStopLabel->setText(m_ctrl.lineStopped() ? QStringLiteral("停线：%1").arg(m_ctrl.stopReason()) : QString());
    m_pStopLabel->setVisible(m_ctrl.lineStopped());
    m_pReset->setVisible(m_ctrl.lineStopped());
    m_pAlarms->clear();
    for (const AppController::Alarm& alarm : m_ctrl.alarms()) {
        auto* pItem = new QListWidgetItem(
            QStringLiteral("%1 %2").arg(alarm.dtTime.toString(QStringLiteral("HH:mm:ss")), alarm.strText), m_pAlarms);
        pItem->setForeground(alarm.bAcked ? QColor(141, 154, 173) : QColor(255, 92, 92));
        pItem->setToolTip(alarm.strText);
    }
    const int nUnacked = m_ctrl.unackedAlarms();
    m_pTabs->setTabText(1, nUnacked ? QStringLiteral("报警（%1）").arg(nUnacked) : QStringLiteral("报警"));
    // 20261123 ZJH PLC 状态：连上绿、断开红、没设灰
    const AppController::PlcState eState = m_ctrl.plcState();
    m_pPlcLabel->setText(m_ctrl.plcStatusText());
    // 20261126 ZJH 底下那句说明：设了 PLC 只响应 PLC；没设时软件自己按间隔触发（调试用）
    m_pRunNote->setText(eState == AppController::PlcState::None
                            ? QStringLiteral("没设 PLC：生产时软件自己按间隔触发。改参数请切到调机。")
                            : QStringLiteral("生产时只响应 PLC。改参数请切到调机。"));
    m_pPlcLabel->setStyleSheet(eState == AppController::PlcState::Connected
                                   ? QStringLiteral("color: #3ccf6e;")
                                   : (eState == AppController::PlcState::Disconnected
                                          ? QStringLiteral("color: #ff5c5c;")
                                          : QStringLiteral("color: #9aa3ad;")));
    // 20261123 ZJH 记录页签的品种、拍照位下拉：方案变了才重建
    if (const Document* pDoc = m_ctrl.doc()) {
        QString strSig;
        for (const Recipe& recipe : pDoc->mapRecipes) {
            strSig += QStringLiteral("%1=%2;").arg(recipe.nNo).arg(recipe.strName);
        }
        for (const Station& station : pDoc->project.listStations) {
            for (const Shot& shot : station.listShots) {
                strSig += QStringLiteral("|%1/%2/%3/%4")
                              .arg(station.nId)
                              .arg(station.strName)
                              .arg(shot.nNo)
                              .arg(shot.strName);
            }
        }
        if (strSig != m_strRecipeSig) {
            m_strRecipeSig = strSig;
            m_pRecRecipe->clear();
            m_pRecRecipe->addItem(QStringLiteral("全部品种"), 0);
            for (const Recipe& recipe : pDoc->mapRecipes) {
                m_pRecRecipe->addItem(QStringLiteral("%1 %2").arg(recipe.nNo).arg(recipe.strName), recipe.nNo);
            }
            m_pRecShot->clear();
            m_pRecShot->addItem(QStringLiteral("全部拍照位"), QPoint());
            for (const Station& station : pDoc->project.listStations) {
                for (const Shot& shot : station.listShots) {
                    m_pRecShot->addItem(QStringLiteral("%1 · %2").arg(station.strName, shot.strName),
                                        QPoint(station.nId, shot.nNo));
                }
            }
        }
    }
    if (m_pRecordPage->isVisible()) {
        refreshRecords();
    }
    refreshResults();
}

void ProductionView::refreshResults() {
    const Document* pDoc = m_ctrl.doc();
    if (!pDoc) {
        return;
    }
    bool bAnyResult = false, bAllOk = true;
    QList<QStringList> listRows;  // 20261119 ZJH 检查项表
    QList<bool> listPass;
    QList<QString> listWhy;
    QMap<int, std::pair<bool, bool>> mapStation;  // 20261128 ZJH 工位 id -> （出过结果没有、都 OK 没有）
    for (const Station& station : pDoc->project.listStations) {
        mapStation.insert(station.nId, {false, true});
        for (const Shot& shot : station.listShots) {
            const auto pOut = m_ctrl.lastOutput(shot.nId);
            const AppController::ShotStat stat = m_ctrl.stat(shot.nId);
            QStringList listCameraNames;  // 20261125 ZJH 拍照位用的每台相机（一个拍照位多台相机时都写上）
            for (const Camera& camera : pDoc->project.listCameras) {
                if (shot.acquire.listCameraIds.contains(camera.nId)) {
                    // 20261123 ZJH 相机掉线了写出来
                    listCameraNames << (m_ctrl.cameraOnline(camera.nId)
                                            ? camera.strName
                                            : QStringLiteral("%1（掉线）").arg(camera.strName));
                }
            }
            const QString strCamera = listCameraNames.join(QStringLiteral("、"));
            // 20261126 ZJH 阵列（拍角）：不判好坏，不进全线判定和检查项表；画阵列图
            if (shot.strPieces == QStringLiteral("array")) {
                if (QLabel* pTitle = m_mapTitle.value(shot.nId)) {
                    pTitle->setText(
                        QStringLiteral("%1 · %2 · %3 · 阵列（拍角）").arg(station.strName, shot.strName, strCamera));
                }
                // 20261126 ZJH 片的状态没变就不重画（阵列大时拷一份也要时间）
                // 20261126 ZJH 先记版本、后取状态（两个实参的求值顺序不定；反过来的话旧状态会标成新版本，图停在旧的上）
                const quint64 nFilmVersion = m_ctrl.filmVersion();
                if (ArrayTile* pArray = m_mapArrayTile.value(shot.nId); pArray && pArray->version() != nFilmVersion) {
                    const ArrayRecipe recipe = m_ctrl.arrayRecipe(shot.nId);
                    pArray->setState(m_ctrl.filmState(shot.nId), nFilmVersion,
                                     recipe.isSet()
                                         ? QStringLiteral("%1 行 × %2 列").arg(recipe.nRows).arg(recipe.nCols)
                                         : QStringLiteral("品种里行数、列数还没填"));
                }
                continue;
            }
            // 20261126 ZJH 还没出过结果，分三种（原型没启动时图块上写“未启动：点右上「启动」”；20261128 ZJH 启动挪到顶栏左边，改叫点顶栏）：
            // 停线了要先复位（这时点启动会被拦，不能还叫人去点启动；评审改）、启动了等件、没启动点启动
            const bool bStopped = m_ctrl.lineStopped();
            const bool bRunning = m_ctrl.running();
            const QString strNow = pOut ? verdictText(pOut->pResult->eVerdict)
                                        : (bStopped ? QStringLiteral("停线")
                                                    : (bRunning ? QStringLiteral("等件") : QStringLiteral("未启动")));
            // 20261124 ZJH 一图多件：标题加“多件”和这一拍几件
            QString strKind;
            if (shot.strPieces == QStringLiteral("multi")) {
                strKind = pOut ? QStringLiteral(" · 多件 %1 件").arg(pOut->pResult->listPieces.size())
                               : QStringLiteral(" · 多件");
            }
            // 20261124 ZJH 连拍：收了几张、漏几张、多几张
            if (shot.acquire.strMode == QStringLiteral("burst")) {
                strKind += QStringLiteral(" · 连拍");
                if (pOut && pOut->pResult->bBurst) {
                    const ShotResult& series = *pOut->pResult;
                    strKind += QStringLiteral(" 收 %1 / %2 张").arg(series.nBurstReceived).arg(series.nBurstCount);
                    const int nMissed = series.nBurstCount - series.nBurstReceived;
                    if (nMissed > 0) {
                        strKind += QStringLiteral("，漏 %1").arg(nMissed);
                    }
                    if (series.nBurstExtra > 0) {
                        strKind += QStringLiteral("，多 %1").arg(series.nBurstExtra);
                    }
                }
            } else if (shot.acquire.strMode == QStringLiteral("linescan")) {
                strKind += QStringLiteral(" · 线扫 %1 趟").arg(shot.acquire.nPasses);
            }
            // 20261126 ZJH 对位（docs/17 第 5 节）：不判好坏，标题写最近一次的 ΔX、ΔY、Δθ 和到位没有，不写 OK / NG 计数。
            // 20261202 ZJH 对位按工位算：工位里抓点的各拍照位标题上写的都是这个工位最近一次对位
            if (shot.strPieces == QStringLiteral("align")) {
                const AppController::AlignState state = m_ctrl.alignState(station.nId);
                QString strAlign = QStringLiteral("还没对过");
                if (state.bHas && state.solution.bOk) {
                    strAlign = QStringLiteral("ΔX %1　ΔY %2 mm　Δθ %3°　%4")
                                   .arg(state.solution.dX, 0, 'f', 4)
                                   .arg(state.solution.dY, 0, 'f', 4)
                                   .arg(state.solution.dT, 0, 'f', 4)
                                   .arg(state.solution.bInPosition ? QStringLiteral("到位") : QStringLiteral("没到位"));
                } else if (state.bHas) {
                    strAlign = QStringLiteral("没成（%1）：%2").arg(state.solution.nCode).arg(state.solution.strWhy);
                }
                if (QLabel* pTitle = m_mapTitle.value(shot.nId)) {
                    pTitle->setText(
                        QStringLiteral("%1 · %2 · %3 · %4　%5 对位第 %6 次　%7")
                            .arg(station.strName, shot.strName, strCamera,
                                 shot.alignment.isTarget() ? QStringLiteral("抓目标点") : QStringLiteral("抓对象点"),
                                 align::modeName(station.align.nPairs))
                            .arg(state.nCount)
                            .arg(strAlign));
                    pTitle->setToolTip(
                        QStringLiteral("工位、拍照位、相机、这个拍照位抓的是对象点还是目标点；"
                                       "这个工位最近一次对位算出来的补偿量（给 PLC 的）和到位没有"));
                }
            } else if (QLabel* pTitle = m_mapTitle.value(shot.nId)) {
                pTitle->setText(QStringLiteral("%1 · %2 · %3%7　OK %4　NG %5　本次 %6")
                                    .arg(station.strName, shot.strName, strCamera)
                                    .arg(stat.nOk)
                                    .arg(stat.nNg)
                                    .arg(strNow)
                                    .arg(strKind));
            }
            if (!pOut) {
                // 20261126 ZJH 没图的图块上写现在该复位、该等还是该点启动（分段的拍照位每一块都写）
                const QString strHolder =
                    bStopped ? QStringLiteral("停线了：先点右边的〔复位〕")
                             : (bRunning ? QStringLiteral("等件") : QStringLiteral("未启动：点顶栏〔启动〕"));
                // 20261126 ZJH 连图和画的东西一起清掉：再启动以后上一轮的结果已经不作数（开始生产时清了），
                // 图块上不能还留着上一轮的图和 OK / NG（用户 2026-11-26 授权后定：清掉；停止以后、再启动之前不清，还看得到最后一拍）
                if (ImageCanvas* pCanvas = m_mapCanvas.value(shot.nId)) {
                    pCanvas->setImage(Image());
                    pCanvas->setGraphics({});
                    pCanvas->setPlaceholder(strHolder);
                }
                for (const auto& [nCameraId, pCam] : m_mapSegmentCanvas.value(shot.nId)) {
                    Q_UNUSED(nCameraId);
                    pCam->setImage(Image());
                    pCam->setGraphics({});
                    pCam->setPlaceholder(strHolder);
                }
                // 20261126 ZJH 分段的拍照位每块上方的小标题清掉这一拍的 OK / NG；
                // 20261128 ZJH 工位 · 拍照位 · 相机留着（用户 2026-11-28：标题栏一直写着是哪个工位拍照位）
                const QList<std::pair<int, ImageCanvas*>> listIdle = m_mapSegmentCanvas.value(shot.nId);
                const QList<QLabel*> listIdleTitles = m_mapSegmentTitle.value(shot.nId);
                for (qsizetype k = 0; k < listIdleTitles.size() && k < listIdle.size(); ++k) {
                    listIdleTitles[k]->setTextFormat(Qt::PlainText);
                    listIdleTitles[k]->setText(segWhere(station, shot, findCamera(pDoc->project, listIdle[k].first)));
                }
                continue;
            }
            // 20261126 ZJH 对位的拍不判好坏，不进全线判定
            if (!pOut->pResult->bAlign) {
                bAnyResult = true;
                bAllOk = bAllOk && pOut->pResult->bOk;
                auto& [bStationAny, bStationOk] = mapStation[station.nId];
                bStationAny = true;
                bStationOk = bStationOk && pOut->pResult->bOk;
            }
            // 20261203 ZJH 只取图的标定拍（运行器给的：没跑工具、码 0、带着 bAlign）落在按相机分段的拍照位上
            const bool bCalibTiles = m_mapSegmentCanvas.contains(shot.nId) && pOut->pResult->bAlign &&
                                     pOut->pResult->listPieces.isEmpty() && pOut->pResult->nCode >= 0;
            // 20261125 ZJH 按相机分段：每块图放它那台相机的图、画它那段的结果（和存图一样）
            if (m_mapSegmentCanvas.contains(shot.nId) && pOut->pResult->bSegments) {
                const QList<std::pair<int, ImageCanvas*>> listCams = m_mapSegmentCanvas.value(shot.nId);
                const QList<QLabel*> listTitles = m_mapSegmentTitle.value(shot.nId);
                for (qsizetype k = 0; k < listCams.size(); ++k) {
                    const auto& [nCameraId, pCam] = listCams[k];
                    Image img;
                    for (const Frame& frame : pOut->images) {
                        if (frame.nCameraId == nCameraId) {
                            img = frame.image;
                        }
                    }
                    pCam->setImage(img);
                    pCam->setGraphics(resultGraphics(*pOut->pResult, nCameraId));
                    // 20261125 ZJH 这个位置的结论：这台相机那段的工具都成功、它们的判定项都过才 OK
                    QString strWhy;  // 20261125 ZJH NG 时第一条原因
                    bool bSegFail =
                        false;  // 20261203 ZJH 这一段有没有不成的（原因可能是空的，不能拿原因空不空当成没成；评审改）
                    const PieceResult& piece = pOut->pResult->listPieces.value(0);
                    QList<int> listSegTools;
                    for (const ToolRun& run : piece.listTools) {
                        if (run.nCameraId == nCameraId) {
                            listSegTools << run.nToolId;
                            if (!run.result.ok()) {
                                bSegFail = true;
                                strWhy = strWhy.isEmpty() ? run.result.strReason : strWhy;
                            }
                        }
                    }
                    // 20261203 ZJH 对位的拍不判好坏：判定项不算（新建拍照位自带的「判定」没定上下限时每块都会标成 NG），
                    // 只看这一段的工具成没成；写“找到 / 没找到”，不写 OK / NG
                    const bool bAlignShot = pOut->pResult->bAlign;
                    for (const JudgedItem& item : piece.listItems) {
                        if (!bAlignShot && item.bOn && !item.bPass && listSegTools.contains(item.nToolId)) {
                            bSegFail = true;
                            strWhy = strWhy.isEmpty() ? item.strReason : strWhy;
                        }
                    }
                    const Camera* pCamera = findCamera(pDoc->project, nCameraId);
                    if (QLabel* pSegTitle = listTitles.value(k)) {
                        const bool bSegOk = !bSegFail;
                        pSegTitle->setTextFormat(Qt::RichText);
                        pSegTitle->setText(
                            QStringLiteral("%1　<b style=\"color:%2\">%3</b>%4")
                                .arg(segWhere(station, shot, pCamera).toHtmlEscaped())
                                .arg(bSegOk ? QStringLiteral("#40d68c") : QStringLiteral("#ff5c5c"))
                                .arg(bAlignShot ? (bSegOk ? QStringLiteral("找到") : QStringLiteral("没找到"))
                                                : (bSegOk ? QStringLiteral("OK") : QStringLiteral("NG")))
                                .arg(bSegOk ? QString() : QStringLiteral("　") + strWhy.toHtmlEscaped()));
                    }
                }
            } else if (bCalibTiles) {
                // 20261203 ZJH 分段的拍照位上只取图的标定拍（生产中做对位标定）：不是没检成，原来每块都红字“没检成：”（评审指出）。
                // 每块放这一拍里它那台相机的图（标定只拍一台，别的块清掉、写明），标题灰字“标定取图”
                const QList<std::pair<int, ImageCanvas*>> listCams = m_mapSegmentCanvas.value(shot.nId);
                const QList<QLabel*> listCalibTitles = m_mapSegmentTitle.value(shot.nId);
                for (qsizetype k = 0; k < listCams.size(); ++k) {
                    const auto& [nCameraId, pCam] = listCams[k];
                    Image imgCalib;  // 20261203 ZJH 这一拍里这台相机的图；没拍它就是空的
                    for (const Frame& frame : pOut->images) {
                        if (frame.nCameraId == nCameraId) {
                            imgCalib = frame.image;
                        }
                    }
                    pCam->setImage(imgCalib);
                    pCam->setGraphics({});
                    if (imgCalib.isNull()) {
                        pCam->setPlaceholder(QStringLiteral("标定取图：这一拍没用这台相机"));
                    }
                    if (QLabel* pSegTitle = listCalibTitles.value(k)) {
                        pSegTitle->setTextFormat(Qt::RichText);
                        pSegTitle->setText(
                            QStringLiteral("%1　<span style=\"color:#8c96a0\">标定取图</span>")
                                .arg(segWhere(station, shot, findCamera(pDoc->project, nCameraId)).toHtmlEscaped()));
                    }
                }
            } else if (m_mapSegmentCanvas.contains(shot.nId)) {
                // 20261125 ZJH 分段的拍照位这一拍没检成（取图失败、参数错）：第 2 块起清掉上一拍的图和图形，写没检成，
                // 不能留着上一拍的 OK 画面（硬规则 8）；第 1 块下面照常画
                const QList<std::pair<int, ImageCanvas*>> listCams = m_mapSegmentCanvas.value(shot.nId);
                // 20261125 ZJH 每块的标题也写没检成（20261128 ZJH 前面照样写工位 · 拍照位 · 相机）
                const QList<QLabel*> listFailTitles = m_mapSegmentTitle.value(shot.nId);
                for (qsizetype k = 0; k < listFailTitles.size() && k < listCams.size(); ++k) {
                    listFailTitles[k]->setTextFormat(Qt::RichText);
                    listFailTitles[k]->setText(
                        QStringLiteral("%1　<b style=\"color:#ff5c5c\">没检成</b>")
                            .arg(
                                segWhere(station, shot, findCamera(pDoc->project, listCams[k].first)).toHtmlEscaped()));
                }
                for (qsizetype k = 1; k < listCams.size(); ++k) {
                    listCams[k].second->setImage(Image());
                    listCams[k].second->setGraphics({});
                    listCams[k].second->setPlaceholder(QStringLiteral("没检成：%1").arg(pOut->pResult->strReason));
                }
            }
            if (ImageCanvas* pCanvas = m_mapCanvas.value(shot.nId)) {
                const bool bSegmentTiles = m_mapSegmentCanvas.contains(shot.nId) && pOut->pResult->bSegments;
                // 20261203 ZJH 标定取图的各块上面已经放好了，这里不再拿第一张图盖第 1 块
                if (!bSegmentTiles && !bCalibTiles) {
                    pCanvas->setImage(pOut->images.isEmpty() ? Image() : pOut->images.first().image);
                    // 20261126 ZJH 这一拍没取到图（取图失败、超时）：图块上写没检成和原因，不能还停在“等件”（评审改）
                    if (pOut->images.isEmpty()) {
                        pCanvas->setPlaceholder(QStringLiteral("没检成：%1").arg(pOut->pResult->strReason));
                    }
                }
                const QList<Graphic> listGraphics = resultGraphics(*pOut->pResult);  // 20261123 ZJH 和存图画的一样
                const ShotResult& result = *pOut->pResult;
                // 20261124 ZJH 连拍：按张列，每张一行结论（漏的写“漏”），再列这张的判定项
                if (result.bBurst) {
                    for (const BurstFrame& frame : result.listFrames) {
                        const QString strWho = QStringLiteral("%1 第%2张").arg(shot.strName).arg(frame.nNo);
                        const bool bPass = frame.nCode == shot_code::s_nOk;
                        listRows.append({strWho, QStringLiteral("结论"),
                                         !frame.pResult    ? QStringLiteral("漏")
                                         : frame.nCode < 0 ? QStringLiteral("没检成 %1").arg(frame.nCode)
                                                           : verdictText(frame.pResult->eVerdict),
                                         bPass ? QStringLiteral("OK") : QStringLiteral("NG")});
                        listPass << bPass;
                        listWhy << frame.strReason;
                        if (!frame.pResult || frame.pResult->listPieces.isEmpty()) {
                            continue;
                        }
                        for (const JudgedItem& item : frame.pResult->listPieces.front().listItems) {
                            if (!item.bOn) {
                                continue;
                            }
                            listRows.append({strWho, item.strLabel,
                                             item.bValid ? QStringLiteral("%1 %2").arg(
                                                               QString::number(item.dValue, 'f', 4), item.strUnit)
                                                         : QStringLiteral("—"),
                                             item.bPass ? QStringLiteral("OK") : QStringLiteral("NG")});
                            listPass << item.bPass;
                            listWhy << item.strReason;
                        }
                    }
                    pCanvas->setGraphics(listGraphics);
                    continue;
                }
                // 20261124 ZJH 一图多件没有件（空盘、没检成）：一行原因
                if (result.bMulti && result.listPieces.isEmpty()) {
                    listRows.append({shot.strName, QStringLiteral("件数"), QStringLiteral("0"), QStringLiteral("NG")});
                    listPass << false;
                    listWhy << result.strReason;
                }
                // 20261203 ZJH 对位抓点的拍照位不判好坏：不列判定项（新建拍照位自带的「判定」没定上下限时是一排红的 NG，
                // 和标题上的“到位”对不上）；列每个对位点找到没有、在图上哪儿，哪个 Mark 没找到一眼看得出。
                // 按拍照位的用途认，不按 result.bAlign：只取图的标定拍（生产中做对位标定、九点标定）也带着 bAlign，
                // 机器人取料的拍照位做标定时也是，它们没跑工具，不能列成一排“没找到”（评审改）
                if (shot.strPieces == QStringLiteral("align")) {
                    if (result.listPieces.isEmpty()) {
                        // 20261203 ZJH 没跑工具的拍：没拍成（取图失败、参数错，码是负的）列一行原因；
                        // 标定只取图（码 0）的一行不列——这一拍本来就不找对位点
                        if (result.nCode < 0) {
                            listRows.append({shot.strName, QStringLiteral("对位点"), QStringLiteral("—"),
                                             QStringLiteral("没拍成")});
                            listPass << false;
                            listWhy << (result.strReason.isEmpty()
                                            ? QStringLiteral("这一拍没拍成（码 %1）").arg(result.nCode)
                                            : result.strReason);
                        }
                    } else {
                        const bool bTargetShot = shot.alignment.isTarget();  // 20261203 ZJH 这个拍照位抓的是目标点
                        // 20261203 ZJH 点号按工位排（和调机里的点一览一个编法）：前面同一边的拍照位已经占了几个号
                        int nBase = 0;
                        for (const align::ShotPoints& shotPoints : align::rolePoints(station, bTargetShot)) {
                            if (shotPoints.nShotId == shot.nId) {
                                break;  // 20261203 ZJH 排到自己了
                            }
                            nBase += static_cast<int>(shotPoints.listToolIds.size());
                        }
                        const QList<int> listPointTools = align::pointToolIds(shot);  // 20261203 ZJH 各对位点用的工具
                        const PieceResult& pieceAlign =
                            result.listPieces.front();  // 20261203 ZJH 对位的拍照单件跑，只有一件
                        for (qsizetype k = 0; k < listPointTools.size(); ++k) {
                            const ToolRun* pRun = nullptr;  // 20261203 ZJH 这个对位点的工具这一拍跑出来的
                            for (const ToolRun& run : pieceAlign.listTools) {
                                if (run.nToolId == listPointTools[k]) {
                                    pRun = &run;
                                }
                            }
                            // 20261203 ZJH 点怎么取和算对位时一样（align::pointsOf）：有几何点用几何点，没有用定位的位姿
                            std::optional<QPointF> optPoint;
                            if (pRun && pRun->result.ok()) {
                                if (pRun->result.geo.optPoint) {
                                    optPoint = *pRun->result.geo.optPoint;
                                } else if (pRun->result.pose) {
                                    optPoint = QPointF(pRun->result.pose->dX, pRun->result.pose->dY);
                                }
                            }
                            const bool bFound = optPoint.has_value();  // 20261203 ZJH 工具成功而且给出了点才算找到
                            const ToolEntry* pTool = findTool(pDoc->project, listPointTools[k]);
                            const QString strItem =
                                QStringLiteral("%1点 %2 · %3")
                                    .arg(bTargetShot ? QStringLiteral("目标") : QStringLiteral("对象"))
                                    .arg(nBase + k + 1)
                                    .arg(pTool ? pTool->strName : QStringLiteral("（工具没了）"));
                            const QString strPos = bFound ? QStringLiteral("%1, %2 像素")
                                                                .arg(QString::number(optPoint->x(), 'f', 1),
                                                                     QString::number(optPoint->y(), 'f', 1))
                                                          : QStringLiteral("—");
                            // 20261203 ZJH 没找到的原因：工具自己说的；工具没跑到（前面的工具超时之类）用这一拍的；都没有也给一句
                            QString strWhyPoint;
                            if (!bFound) {
                                strWhyPoint = pRun && !pRun->result.strReason.isEmpty() ? pRun->result.strReason
                                                                                        : result.strReason;
                                if (strWhyPoint.isEmpty()) {
                                    strWhyPoint = pRun ? QStringLiteral("这个工具没给出点")
                                                       : QStringLiteral("这个工具这一拍没跑");
                                }
                            }
                            listRows.append({shot.strName, strItem, strPos,
                                             bFound ? QStringLiteral("找到") : QStringLiteral("没找到")});
                            listPass << bFound;
                            // 20261203 ZJH 悬停：项名在表里会被截断，整句写全
                            listWhy << (bFound ? QStringLiteral("%1：在图上 %2").arg(strItem, strPos)
                                               : QStringLiteral("%1 没找到：%2").arg(strItem, strWhyPoint));
                        }
                    }
                    if (!bSegmentTiles && !bCalibTiles) {
                        pCanvas->setGraphics(listGraphics);  // 20261203 ZJH 图上照常画找到的东西
                    }
                    continue;
                }
                for (const PieceResult& piece : result.listPieces) {
                    // 20261124 ZJH 一图多件：按件列，先一行这件的位置和结论
                    const QString strWho =
                        result.bMulti ? QStringLiteral("%1 件%2").arg(shot.strName).arg(piece.nIndex) : shot.strName;
                    if (result.bMulti) {
                        const QString strPos = piece.poseMm ? QStringLiteral("%1, %2 mm  %3°")
                                                                  .arg(QString::number(piece.poseMm->dX, 'f', 3),
                                                                       QString::number(piece.poseMm->dY, 'f', 3),
                                                                       QString::number(piece.poseMm->dAngleDeg, 'f', 2))
                                                            : QStringLiteral("—");
                        listRows.append({strWho, QStringLiteral("位置"), strPos,
                                         piece.eState == PieceState::Ok ? QStringLiteral("OK") : QStringLiteral("NG")});
                        listPass << (piece.eState == PieceState::Ok);
                        listWhy << piece.strReason;
                    }
                    for (const JudgedItem& item : piece.listItems) {
                        if (!item.bOn) {
                            continue;
                        }
                        listRows.append({strWho, item.strLabel,
                                         item.bValid ? QStringLiteral("%1 %2").arg(QString::number(item.dValue, 'f', 4),
                                                                                   item.strUnit)
                                                     : QStringLiteral("—"),
                                         item.bPass ? QStringLiteral("OK") : QStringLiteral("NG")});
                        listPass << item.bPass;
                        listWhy << item.strReason;
                    }
                    // 20261126 ZJH 读码、字符识别读到的内容放在“值”一格（docs/12 第 11 节）；结果跟这个工具的判定项走
                    for (const ToolRun& run : piece.listTools) {
                        if (run.strType != QStringLiteral("code") && run.strType != QStringLiteral("ocr")) {
                            continue;
                        }
                        bool bToolPass = run.result.ok();
                        QString strToolWhy = run.result.strReason;
                        for (const JudgedItem& item : piece.listItems) {
                            if (item.nToolId == run.nToolId && item.bOn && !item.bPass) {
                                bToolPass = false;
                                strToolWhy = strToolWhy.isEmpty() ? item.strReason : strToolWhy;
                            }
                        }
                        listRows.append({strWho, QStringLiteral("%1 · 内容").arg(run.strName),
                                         run.result.strText.isEmpty() ? QStringLiteral("没读到") : run.result.strText,
                                         bToolPass ? QStringLiteral("OK") : QStringLiteral("NG")});
                        listPass << bToolPass;
                        listWhy << strToolWhy;
                    }
                }
                if (!bSegmentTiles) {
                    pCanvas->setGraphics(listGraphics);
                }
            }
        }
    }
    m_pItems->setRowCount(listRows.size());
    for (int i = 0; i < listRows.size(); ++i) {
        for (int k = 0; k < 4; ++k) {
            auto* pItem = new QTableWidgetItem(listRows[i][k]);
            pItem->setToolTip(listWhy[i].isEmpty() ? listRows[i][1] : listWhy[i]);
            pItem->setForeground(listPass[i] ? QColor(64, 214, 140) : QColor(255, 92, 92));
            m_pItems->setItem(i, k, pItem);
        }
    }
    // 20261119 ZJH 全线判定大字
    QString strVerdict = QStringLiteral("未启动");
    if (m_ctrl.running()) {
        strVerdict = !bAnyResult ? QStringLiteral("等件") : (bAllOk ? QStringLiteral("OK") : QStringLiteral("NG"));
    } else if (m_ctrl.lineStopped()) {
        strVerdict = QStringLiteral("停线");
    }
    // 20261128 ZJH 每个工位框顶右边的状态（用户 2026-11-28：右栏顶上的大字挪到工位那一行）：规则和全线判定一样，只看这个工位
    for (auto it = m_mapStationVerdict.cbegin(); it != m_mapStationVerdict.cend(); ++it) {
        const auto [bStationAny, bStationOk] = mapStation.value(it.key(), {false, true});
        QString strStation = QStringLiteral("未启动");
        if (m_ctrl.running()) {
            strStation =
                !bStationAny ? QStringLiteral("等件") : (bStationOk ? QStringLiteral("OK") : QStringLiteral("NG"));
        } else if (m_ctrl.lineStopped()) {
            strStation = QStringLiteral("停线");
        }
        const QString strState =
            strStation == QStringLiteral("OK")
                ? QStringLiteral("ok")
                : (strStation == QStringLiteral("NG") || strStation == QStringLiteral("停线") ? QStringLiteral("ng")
                                                                                              : QStringLiteral("idle"));
        QLabel* pLabel = it.value();
        if (pLabel->text() != strStation || pLabel->property("state").toString() != strState) {
            pLabel->setText(strStation);
            pLabel->setProperty("state", strState);
            pLabel->style()->unpolish(pLabel);
            pLabel->style()->polish(pLabel);
        }
    }
    refreshMeasure();  // 20261128 ZJH 各工位框底下的测量值和 CPK 表
    m_pVerdict->setText(strVerdict);
    m_pVerdict->setProperty(
        "state", strVerdict == QStringLiteral("OK")
                     ? "ok"
                     : (strVerdict == QStringLiteral("NG") || strVerdict == QStringLiteral("停线") ? "ng" : "idle"));
    m_pVerdict->style()->unpolish(m_pVerdict);
    m_pVerdict->style()->polish(m_pVerdict);
    // 20261128 ZJH 停线了右栏要展开（复位在右栏上）；全线判定变了告诉顶栏
    applyPanels();
    if (strVerdict != m_strLineText) {
        m_strLineText = strVerdict;
        Q_EMIT lineStateChanged();
    }
    // 20261128 ZJH 图换了（第一张图来了、换了相机）：按新图的比例再收一次
    if (!m_bPackPending) {
        m_bPackPending = true;
        QTimer::singleShot(0, this, [this] { packTiles(); });
    }
}

// 20261124 ZJH 操作页签：最近 200 条
void ProductionView::refreshOps() {
    QString strErr;
    const QList<OpRow> listOps = m_ctrl.recordDb().queryOps(200, strErr);
    // 20261124 ZJH 查不了：表里写原因
    if (!strErr.isEmpty()) {
        m_pOpsTable->setRowCount(1);
        m_pOpsTable->setItem(0, 0, new QTableWidgetItem(QString()));
        m_pOpsTable->setItem(0, 1, new QTableWidgetItem(QString()));
        m_pOpsTable->setItem(0, 2, new QTableWidgetItem(QStringLiteral("查不了操作记录：%1").arg(strErr)));
        return;
    }
    m_pOpsTable->setRowCount(static_cast<int>(listOps.size()));
    for (int i = 0; i < listOps.size(); ++i) {
        const OpRow& row = listOps[i];
        const QStringList listCells{row.dtTime.toString(QStringLiteral("MM-dd HH:mm:ss")),
                                    QStringLiteral("%1 %2").arg(row.strLevel, row.strUser), row.strAction};
        for (int k = 0; k < listCells.size(); ++k) {
            auto* pItem = new QTableWidgetItem(listCells[k]);
            pItem->setToolTip(
                QStringLiteral("%1 · 方案「%2」· 品种「%3」")
                    .arg(row.dtTime.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")), row.strProject, row.strRecipe));
            m_pOpsTable->setItem(i, k, pItem);
        }
    }
    // 20261128 ZJH 时间、谁两列填完量一次宽
    m_pOpsTable->resizeColumnToContents(0);
    m_pOpsTable->resizeColumnToContents(1);
}

// 20261125 ZJH 测量值和 CPK 表：单件单拍的拍照位，每个启用的尺寸判定项一列
// 20261128 ZJH 用户 2026-11-28：CPK 按工位统计。每个工位一张，放在这个工位框的底下，只列这个工位的项；
// 一项都没有的工位（全是字符识别、读码这类，或还没定上下限）不显示表
void ProductionView::refreshMeasure() {
    const Document* pDoc = m_ctrl.doc();
    const int nRecipeNo = m_ctrl.currentRecipeNo();
    const QList<Station>& listAll = pDoc ? pDoc->project.listStations : s_listNoStations;
    bool bAny = false;  // 20261128 ZJH 有没有哪个工位有表（都没有时最底下那条切换也藏掉）
    for (const Station& station : listAll) {
        auto itMeasure = m_mapStationMeasure.find(station.nId);
        if (itMeasure == m_mapStationMeasure.end()) {
            continue;  // 20261128 ZJH 没有拍照位的工位没有框
        }
        StationMeasure& measure = itMeasure.value();
        QList<QStringList> listCells;          // 20261125 ZJH 每项十格
        QList<int> listPass;                   // 20261125 ZJH 本件这一项：1 合格、0 不合格、−1 没有本件值
        QList<std::optional<double>> listCpk;  // 20261125 ZJH CPK（上色用）
        int nShots = 0;                        // 20261125 ZJH 这个工位有几个拍照位上了表（只有一个时列头不写拍照位）
        QStringList listTips;                  // 20261125 ZJH 每项的悬停说明：工位、拍照位、项的全名
        QList<ChartSeries> listSeries;         // 20261128 ZJH 折线图、柱状图每项一格（和表同一份统计）
        QStringList listShotNames;             // 20261128 ZJH 每项是哪个拍照位的（几个拍照位时写上）
        for (const Shot& shot : station.listShots) {
            const QString strWhere = shot.strName;
            // 20261125 ZJH 一图多件、连拍按件 / 按张列在右边「检查项」里，这里不列
            // 20261126 ZJH 阵列（拍角）不判好坏，也不列
            // 20261126 ZJH 对位只出补偿量，也不列
            if (shot.strPieces == QStringLiteral("multi") || shot.strPieces == QStringLiteral("array") ||
                shot.strPieces == QStringLiteral("align") || shot.acquire.strMode != QStringLiteral("single")) {
                continue;
            }
            const auto pOut = m_ctrl.lastOutput(shot.nId);
            const ShotResult* pResult = pOut ? pOut->pResult.get() : nullptr;
            const QList<JudgedItem> listItems =
                pResult && !pResult->listPieces.isEmpty() ? pResult->listPieces.front().listItems : QList<JudgedItem>();
            const int nCavity =
                shot.bCpkByCavity && pResult ? pResult->nCavity : 0;  // 20261125 ZJH 按腔体分开时看这一件的腔体
            const QList<CpkRow> listRows = m_ctrl.cpk().rows(shot.nId, nRecipeNo, nCavity, shot.nCpkWindow);
            QStringList listKeys;  // 20261125 ZJH 这一拍的项（按判定顺序）；还没出过结果时按统计里有的项
            // 20261128 ZJH 只列尺寸测量（isCpkItem）：字符识别、读码、匹配分数、没定上下限的项不进这张表
            for (const JudgedItem& item : listItems) {
                if (item.bOn && isCpkItem(shot, item.nToolId, item.bHasLimits, item.dLo, item.dHi)) {
                    listKeys << QStringLiteral("%1.%2").arg(item.nToolId).arg(item.strKey);
                }
            }
            if (listKeys.isEmpty()) {
                for (const CpkRow& row : listRows) {
                    if (isCpkItem(shot, row.strKey.section(QLatin1Char('.'), 0, 0).toInt(), true, row.dLo, row.dHi)) {
                        listKeys << row.strKey;
                    }
                }
            }
            nShots += listKeys.isEmpty() ? 0 : 1;
            for (const QString& strKey : listKeys) {
                const JudgedItem* pItem = nullptr;
                for (const JudgedItem& item : listItems) {
                    pItem = QStringLiteral("%1.%2").arg(item.nToolId).arg(item.strKey) == strKey ? &item : pItem;
                }
                const CpkRow* pRow = nullptr;
                for (const CpkRow& row : listRows) {
                    pRow = row.strKey == strKey ? &row : pRow;
                }
                const QString strLabel = pItem ? pItem->strLabel : (pRow ? pRow->strLabel : strKey);
                const QString strUnit = pItem ? pItem->strUnit : (pRow ? pRow->strUnit : QString());
                const bool bLimits = pItem ? pItem->bHasLimits : pRow != nullptr;
                const double dLo = pItem ? pItem->dLo : (pRow ? pRow->dLo : 0);
                const double dHi = pItem ? pItem->dHi : (pRow ? pRow->dHi : 0);
                listCells.append(
                    {strWhere, strLabel.section(QStringLiteral(" · "), 0, 0),  // 20261125 ZJH 项名只写工具名
                     pItem && pItem->bValid
                         ? QStringLiteral("%1 %2").arg(QString::number(pItem->dValue, 'f', 4), strUnit)
                         : QStringLiteral("—"),
                     bLimits ? QString::number(dLo, 'f', 4) : QStringLiteral("—"),
                     bLimits ? QString::number(dHi, 'f', 4) : QStringLiteral("—"),
                     !pItem ? QStringLiteral("—") : (pItem->bPass ? QStringLiteral("OK") : QStringLiteral("NG")),
                     pRow ? QString::number(pRow->nCount) : QStringLiteral("0"),
                     pRow ? QString::number(pRow->dMean, 'f', 4) : QStringLiteral("—"),
                     pRow ? QString::number(pRow->dStd, 'f', 4) : QStringLiteral("—"),
                     pRow && pRow->optCpk ? QString::number(*pRow->optCpk, 'f', 2)
                                          : QStringLiteral("—（满 %1 件）").arg(s_nCpkMinSamples)});
                listPass.append(!pItem ? -1 : (pItem->bPass ? 1 : 0));
                listTips.append(QStringLiteral("%1 · %2：%3").arg(station.strName, strWhere, strLabel));
                listCpk.append(pRow ? pRow->optCpk : std::nullopt);
                ChartSeries series;
                series.strTitle = strLabel.section(QStringLiteral(" · "), 0, 0);
                series.strUnit = strUnit;
                series.listValues = pRow ? pRow->listValues : QList<double>();
                series.bLimits = bLimits;
                series.dLo = dLo;
                series.dHi = dHi;
                series.optCpk = pRow ? pRow->optCpk : std::nullopt;
                listSeries.append(series);
                listShotNames.append(strWhere);
            }
        }
        QTableWidget* pTable = measure.pTable;
        // 20261125 ZJH 每项一列：列头是项名（这个工位几个拍照位时前面加拍照位），行是各指标
        pTable->setColumnCount(static_cast<int>(listCells.size()));
        QStringList listHeads;
        for (const QStringList& listOne : listCells) {
            listHeads << (nShots > 1 ? QStringLiteral("%1\n%2").arg(listOne[0], listOne[1]) : listOne[1]);
        }
        pTable->setHorizontalHeaderLabels(listHeads);
        if (nShots > 1) {
            for (qsizetype i = 0; i < listSeries.size(); ++i) {
                listSeries[i].strTitle = QStringLiteral("%1 · %2").arg(listShotNames[i], listSeries[i].strTitle);
            }
        }
        measure.pChart->setSeries(listSeries);
        // 20261128 ZJH 列数变了以后再说一遍各项平分宽度、最后一列撑满（不然表右边空一截）
        pTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        pTable->horizontalHeader()->setStretchLastSection(true);
        // 20261128 ZJH 列头填了字（几个拍照位时两行）以后再量表高：8 行一眼看全，不出竖滚动条（建的时候列头还是空的，量矮了）
        pTable->ensurePolished();
        measure.pStack->setFixedHeight(pTable->horizontalHeader()->sizeHint().height() +
                                       pTable->rowCount() * pTable->verticalHeader()->defaultSectionSize() +
                                       2 * pTable->frameWidth() + 2);
        // 20261128 ZJH 这个工位一项都没有时不显示；有没有记下来，收起、展开时照它（applyPanels）
        measure.bHasItems = !listCells.isEmpty();
        measure.pStack->setVisible(measureShown() && measure.bHasItems);
        bAny = bAny || measure.bHasItems;
        for (int i = 0; i < listCells.size(); ++i) {
            // 20261125 ZJH 本件值、结论：合格绿、不合格红；CPK：< 1.0 红、< 1.33 黄、够了绿、没有灰
            const QColor colorPass = listPass[i] < 0 ? QColor(141, 154, 173)
                                     : listPass[i]   ? QColor(64, 214, 140)
                                                     : QColor(255, 92, 92);
            const QColor colorCpk = !listCpk[i]          ? QColor(141, 154, 173)
                                    : *listCpk[i] < 1.0  ? QColor(255, 92, 92)
                                    : *listCpk[i] < 1.33 ? QColor(255, 200, 80)
                                                         : QColor(64, 214, 140);
            // 20261125 ZJH listCells 每项十格：0 拍照位、1 项、2~9 依次是这一列的 8 行
            for (int r = 0; r < 8; ++r) {
                QTableWidgetItem* pItem = pTable->item(r, i);
                // 20261125 ZJH 格子复用，每拍只改字和颜色（不闪）
                if (!pItem) {
                    pItem = new QTableWidgetItem();
                    pItem->setTextAlignment(Qt::AlignCenter);
                    pTable->setItem(r, i, pItem);
                }
                pItem->setText(listCells[i][r + 2]);
                pItem->setToolTip(listTips[i]);  // 20261125 ZJH 工位、拍照位、项的全名
                if (r == 0 || r == 3) {
                    pItem->setForeground(colorPass);
                } else if (r == 7) {
                    pItem->setForeground(colorCpk);
                }
            }
        }
    }
    // 20261128 ZJH 哪个工位都没有表时，最底下那条切换、收起也不要
    m_pMeasurePanel->setVisible(bAny);
}

// 20261125 ZJH 统计页签
void ProductionView::refreshStats() {
    const Document* pDoc = m_ctrl.doc();
    const int nRecipeNo = m_ctrl.currentRecipeNo();
    // 20261125 ZJH 腔体下拉：全部 + 各拍照位进过的腔体号（保持选中）
    const int nCavityNow = m_pStatsCavity->currentData().toInt();
    QList<int> listCavities;
    for (const Station& station : pDoc ? pDoc->project.listStations : QList<Station>()) {
        for (const Shot& shot : station.listShots) {
            for (int nCavity : m_ctrl.cpk().cavities(shot.nId, nRecipeNo)) {
                if (!listCavities.contains(nCavity)) {
                    listCavities.append(nCavity);
                }
            }
        }
    }
    std::sort(listCavities.begin(), listCavities.end());
    QList<int> listShown;  // 20261125 ZJH 下拉里现在有的腔体号（内容变了就重建，不只看条数）
    for (int k = 1; k < m_pStatsCavity->count(); ++k) {
        listShown.append(m_pStatsCavity->itemData(k).toInt());
    }
    if (m_pStatsCavity->count() == 0 || listShown != listCavities) {
        const QSignalBlocker blocker(m_pStatsCavity);
        m_pStatsCavity->clear();
        m_pStatsCavity->addItem(QStringLiteral("全部腔体"), 0);
        for (int nCavity : listCavities) {
            m_pStatsCavity->addItem(QStringLiteral("腔体 %1").arg(nCavity), nCavity);
        }
        m_pStatsCavity->setCurrentIndex(std::max(0, m_pStatsCavity->findData(nCavityNow)));
    }
    const int nCavity = m_pStatsCavity->currentData().toInt();  // 20261125 ZJH 0 = 全部腔体
    QList<QStringList> listCells;                               // 20261125 ZJH 每行的格子
    QList<std::optional<double>> listCpk;                       // 20261125 ZJH 每行的 CPK（上色用）
    QStringList listTips;                                       // 20261125 ZJH 每行的悬停说明：拍照位、全名
    for (const Station& station : pDoc ? pDoc->project.listStations : QList<Station>()) {
        for (const Shot& shot : station.listShots) {
            // 20261125 ZJH 选了某个腔体：只看按腔体分开的拍照位
            if (nCavity > 0 && !shot.bCpkByCavity) {
                continue;
            }
            for (const CpkRow& row : m_ctrl.cpk().rows(shot.nId, nRecipeNo, nCavity, shot.nCpkWindow)) {
                // 20261128 ZJH 字符识别、读码、匹配分数这类不是尺寸，不列 CPK（同测量表）
                if (!isCpkItem(shot, row.strKey.section(QLatin1Char('.'), 0, 0).toInt(), true, row.dLo, row.dHi)) {
                    continue;
                }
                // 20261125 ZJH 项名只放工具那半（“位置1上边 · 两边距离”写成“位置1上边”），全名、拍照位在悬停说明里
                const QString strShort = row.strLabel.section(QStringLiteral(" · "), 0, 0);
                listTips.append(QStringLiteral("%1：%2").arg(shot.strName, row.strLabel));
                listCells.append({strShort,
                                  row.optCpk ? QString::number(*row.optCpk, 'f', 2)
                                             : QStringLiteral("—（满 %1 件才算）").arg(s_nCpkMinSamples),
                                  QString::number(row.nCount),
                                  QStringLiteral("%1 %2").arg(QString::number(row.dMean, 'f', 4), row.strUnit),
                                  QString::number(row.dStd, 'f', 4)});
                listCpk.append(row.optCpk);
            }
        }
    }
    m_pStatsTable->setRowCount(static_cast<int>(listCells.size()));
    for (int i = 0; i < listCells.size(); ++i) {
        // 20261125 ZJH CPK 上色：< 1.0 红、< 1.33 黄、够了绿；没有灰
        const QColor color = !listCpk[i]          ? QColor(141, 154, 173)
                             : *listCpk[i] < 1.0  ? QColor(255, 92, 92)
                             : *listCpk[i] < 1.33 ? QColor(255, 200, 80)
                                                  : QColor(64, 214, 140);
        for (int k = 0; k < listCells[i].size(); ++k) {
            auto* pItem = new QTableWidgetItem(listCells[i][k]);
            if (k == 1) {
                pItem->setForeground(color);  // 20261125 ZJH CPK 那一格上色
            }
            pItem->setToolTip(listTips[i]);  // 20261125 ZJH 悬停看拍照位和项的全名
            m_pStatsTable->setItem(i, k, pItem);
        }
    }
}

// 20261128 ZJH 记录页签下面的说明、打开图换成表里第 nRow 行那一条（行号对应 m_listRecRows；越界就清空）
void ProductionView::showRecordDetail(int nRow) {
    const bool bHas = nRow >= 0 && nRow < m_listRecRows.size();  // 20261128 ZJH 是表里的一条
    m_pRecDetail->setText(bHas ? recordDetailText(m_listRecRows[nRow]) : QString());
    const QString strImage = bHas ? m_listRecRows[nRow].listImages.value(0) : QString();  // 20261128 ZJH 存下的第一张图
    m_pRecOpen->setProperty("path", strImage);
    m_pRecOpen->setEnabled(!strImage.isEmpty());
}

// 20261123 ZJH 记录页签：按筛选查最近 200 条
void ProductionView::refreshRecords() {
    RecordFilter filter;
    const int nRange = m_pRecRange->currentData().toInt();  // 20261123 ZJH 秒数；-1 今天；0 全部
    if (nRange > 0) {
        filter.dtFrom = QDateTime::currentDateTime().addSecs(-nRange);
    } else if (nRange < 0) {
        filter.dtFrom = QDateTime(QDate::currentDate(), QTime(0, 0));
    }
    filter.strResult = m_pRecResult->currentData().toString();
    filter.nRecipeNo = m_pRecRecipe->currentData().toInt();
    const QPoint ptShot = m_pRecShot->currentData().toPoint();  // 20261123 ZJH (工位 id, 拍照号)
    filter.nStationId = ptShot.x();
    filter.nShotNo = ptShot.y();
    filter.strSerial = m_pRecSerial->text().trimmed();  // 20261125 ZJH 序列号、腔体号
    filter.nCavity = m_pRecCavity->value();
    m_filterRec = filter;  // 20261123 ZJH 导出按同一个筛选
    // 20261128 ZJH 筛选换了：人点的那一条不再跟（表换了一批），回到跟着最新的
    const QString strFilterSig = QStringLiteral("%1|%2|%3|%4|%5|%6|%7")
                                     .arg(nRange)
                                     .arg(filter.strResult)
                                     .arg(filter.nRecipeNo)
                                     .arg(filter.nStationId)
                                     .arg(filter.nShotNo)
                                     .arg(filter.strSerial)
                                     .arg(filter.nCavity);
    if (strFilterSig != m_strRecFilterSig) {
        m_strRecFilterSig = strFilterSig;
        m_nRecPickedId = 0;
    }
    QString strErr;
    RecordDb& db = m_ctrl.recordDb();
    const QList<RecordRow> listRows = db.query(filter, strErr);
    const qint64 nCount = db.count(filter, strErr);
    // 20261123 ZJH 查不了：说原因
    if (!strErr.isEmpty()) {
        m_pRecCount->setText(QStringLiteral("查不了记录：%1").arg(strErr));
        m_listRecRows.clear();  // 20261128 ZJH 先清，下面清表时选中变了说明跟着清空
        m_pRecTable->setRowCount(0);
        return;
    }
    m_pRecCount->setText(QStringLiteral("一共 %1 条").arg(nCount));
    {
        // 20261128 ZJH 填表时不发选中变了（行数变、格子换都会发），填完再按记录号定选中
        const QSignalBlocker blocker(m_pRecTable);
        m_listRecRows = listRows;
        m_pRecTable->setRowCount(static_cast<int>(listRows.size()));
        for (int i = 0; i < listRows.size(); ++i) {
            const RecordRow& row = listRows[i];
            const QStringList listCells{row.dtTime.toString(QStringLiteral("HH:mm:ss")), row.strShot, row.strRecipe,
                                        row.strResult};
            for (int k = 0; k < listCells.size(); ++k) {
                auto* pItem = new QTableWidgetItem(listCells[k]);
                pItem->setToolTip(row.strReason.isEmpty() ? row.strResult : row.strReason);
                pItem->setForeground(row.strResult == QStringLiteral("OK") ? QColor(64, 214, 140)
                                                                           : QColor(255, 92, 92));
                m_pRecTable->setItem(i, k, pItem);
            }
        }
    }
    // 20261128 ZJH 时间、结果两列填完量一次宽（不用按内容自动定宽，见构造函数）
    m_pRecTable->resizeColumnToContents(0);
    m_pRecTable->resizeColumnToContents(3);
    // 20261123 ZJH 表空了：说明、打开图都清掉
    if (listRows.isEmpty()) {
        m_pRecDetail->clear();
        m_pRecOpen->setEnabled(false);
        return;
    }
    int nTarget = m_nRecPickedId > 0 ? -1 : 0;  // 20261128 ZJH 要选中的行：没人点过就选第一行（最新的）
    for (int i = 0; m_nRecPickedId > 0 && i < listRows.size(); ++i) {
        // 20261128 ZJH 人点的那一条还在表里：跟着它挪到新的行（新记录插在最上面，行号会变）
        if (listRows[i].nId == m_nRecPickedId) {
            nTarget = i;
            break;
        }
    }
    // 20261128 ZJH 人点的那一条已经挤出最近 200 条：表里不选，下面的说明、打开图还留着那一条，不跳到别的记录
    if (nTarget < 0) {
        const QSignalBlocker blocker(m_pRecTable);
        m_pRecTable->setCurrentCell(-1, -1);
        return;
    }
    // 20261128 ZJH 选中时不发信号：发了会被当成人点的
    {
        const QSignalBlocker blocker(m_pRecTable);
        m_pRecTable->setCurrentCell(nTarget, 0);
    }
    showRecordDetail(nTarget);  // 20261128 ZJH 同一条也重拼：PLC 回写用时可能刚补进库
}

// 20261128 ZJH 双击图块标题栏弹的小框（用户 2026-11-28：双击上面的状态栏打开，里面显示详细报警信息和记录）。
// 上面一行：工位 · 拍照位 · 相机、OK / NG 计数；下面两个页签：报警（内容里写了这个拍照位或它的相机的）、
// 记录（这个工位这个拍照号最近 100 条，点一条看各项数值、用时、图）。只看不改；开着时每秒刷新一次，不挡生产
void ProductionView::showShotDetail(int nShotId) {
    if (m_pDetail) {
        m_pDetail->close();  // 20261128 ZJH 只开一个：先关掉上一个（关掉就删）
    }
    auto* pDlg = new QDialog(this);
    m_pDetail = pDlg;
    pDlg->setAttribute(Qt::WA_DeleteOnClose);
    pDlg->setObjectName(QStringLiteral("shotDetail"));
    pDlg->resize(760, 520);
    auto* pLayout = new QVBoxLayout(pDlg);
    auto* pHead = new QLabel(pDlg);
    pHead->setObjectName(QStringLiteral("shotDetailHead"));
    pHead->setToolTip(QStringLiteral("工位、拍照位、相机，这个拍照位的 OK / NG 计数"));
    pHead->setWordWrap(true);
    pLayout->addWidget(pHead);
    auto* pTabs = new QTabWidget(pDlg);
    pTabs->setObjectName(QStringLiteral("shotDetailTabs"));
    auto* pAlarms = new QListWidget(pTabs);
    pAlarms->setObjectName(QStringLiteral("shotDetailAlarms"));
    pAlarms->setToolTip(
        QStringLiteral("这个拍照位的报警（内容里写了这个拍照位或它用的相机的），新的在上面；红色是还没确认的"));
    pTabs->addTab(pAlarms, QStringLiteral("报警"));
    auto* pRecPage = new QWidget(pTabs);
    auto* pRecLayout = new QVBoxLayout(pRecPage);
    auto* pRecCount = new QLabel(pRecPage);
    pRecCount->setObjectName(QStringLiteral("shotDetailCount"));
    pRecCount->setToolTip(QStringLiteral("这个工位这个拍照号的记录一共几条（下面列最近 100 条）"));
    pRecLayout->addWidget(pRecCount);
    auto* pRecTable = new QTableWidget(0, 4, pRecPage);
    pRecTable->setObjectName(QStringLiteral("shotDetailRecords"));
    pRecTable->setToolTip(QStringLiteral("这个拍照位最近的记录，新的在上面；点一行看下面的详细"));
    pRecTable->setHorizontalHeaderLabels(
        {QStringLiteral("时间"), QStringLiteral("结论"), QStringLiteral("原因"), QStringLiteral("序列号")});
    pRecTable->verticalHeader()->setVisible(false);
    pRecTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    pRecTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    pRecTable->setSelectionMode(QAbstractItemView::SingleSelection);
    pRecTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    pRecLayout->addWidget(pRecTable, 1);
    auto* pRecDetail = new QLabel(pRecPage);
    pRecDetail->setObjectName(QStringLiteral("shotDetailRecord"));
    pRecDetail->setToolTip(QStringLiteral("选中那一条的时间、品种、结论、各项数值、用时、图"));
    pRecDetail->setWordWrap(true);
    pRecDetail->setTextInteractionFlags(Qt::TextSelectableByMouse);
    pRecLayout->addWidget(pRecDetail);
    pTabs->addTab(pRecPage, QStringLiteral("记录"));
    pLayout->addWidget(pTabs, 1);
    auto* pClose = new QPushButton(QStringLiteral("关掉"), pDlg);
    pClose->setObjectName(QStringLiteral("shotDetailClose"));
    pClose->setToolTip(QStringLiteral("关掉这个小框"));
    connect(pClose, &QPushButton::clicked, pDlg, &QDialog::close);
    pLayout->addWidget(pClose, 0, Qt::AlignRight);

    // 20261128 ZJH 表里现在的各条、人点的那一条（0 = 没点，跟着最新的）
    auto pRows = std::make_shared<QList<RecordRow>>();
    auto pPicked = std::make_shared<qint64>(0);
    const auto fill = [this, pDlg, nShotId, pHead, pAlarms, pRecCount, pRecTable, pRecDetail, pRows, pPicked] {
        // 20261128 ZJH 每次按 id 重新找：开着小框时方案可能换了、拍照位可能删了
        const Document* pDoc = m_ctrl.doc();
        const Station* pStation = nullptr;
        const Shot* pShot = nullptr;
        // 20261128 ZJH 直接在方案里找（指针后面还要用，不能指到临时拷出来的表里）
        for (const Station& station : pDoc ? pDoc->project.listStations : s_listNoStations) {
            for (const Shot& shot : station.listShots) {
                if (shot.nId == nShotId) {
                    pStation = &station;
                    pShot = &shot;
                }
            }
        }
        if (!pStation || !pShot) {
            pHead->setText(QStringLiteral("这个拍照位已经不在方案里了"));
            pAlarms->clear();
            pRecTable->setRowCount(0);
            pRecDetail->clear();
            return;
        }
        QStringList listCameras;
        for (const Camera& camera : pDoc->project.listCameras) {
            if (pShot->acquire.listCameraIds.contains(camera.nId)) {
                listCameras << camera.strName;
            }
        }
        const AppController::ShotStat stat = m_ctrl.stat(nShotId);
        pDlg->setWindowTitle(QStringLiteral("%1 · %2：报警和记录").arg(pStation->strName, pShot->strName));
        pHead->setText(QStringLiteral("%1 · %2 · %3　OK %4　NG %5　连续 NG %6")
                           .arg(pStation->strName, pShot->strName, listCameras.join(QStringLiteral("、")))
                           .arg(stat.nOk)
                           .arg(stat.nNg)
                           .arg(stat.nConsecNg));
        // 20261128 ZJH 报警：新的在上面
        pAlarms->clear();
        const QList<AppController::Alarm> listAlarms = m_ctrl.alarms();
        for (auto it = listAlarms.crbegin(); it != listAlarms.crend(); ++it) {
            if (!alarmOfShot(it->strText, *pShot, pDoc->project)) {
                continue;
            }
            auto* pItem = new QListWidgetItem(
                QStringLiteral("%1 %2%3").arg(it->dtTime.toString(QStringLiteral("MM-dd HH:mm:ss")), it->strText,
                                              it->bAcked ? QStringLiteral("（已确认）") : QString()),
                pAlarms);
            pItem->setForeground(it->bAcked ? QColor(141, 154, 173) : QColor(255, 92, 92));
            pItem->setToolTip(it->strText);
        }
        if (pAlarms->count() == 0) {
            auto* pItem = new QListWidgetItem(QStringLiteral("这个拍照位没有报警"), pAlarms);
            pItem->setForeground(QColor(141, 154, 173));
            pItem->setFlags(Qt::NoItemFlags);
        }
        // 20261128 ZJH 记录：这个方案、这个工位、这个拍照号最近 100 条
        RecordFilter filter;
        filter.nStationId = pStation->nId;
        filter.nShotNo = pShot->nNo;
        filter.strProject = pDoc->project.strName;
        filter.nLimit = 100;
        QString strErr;
        const QList<RecordRow> listRows = m_ctrl.recordDb().query(filter, strErr);
        const qint64 nCount = strErr.isEmpty() ? m_ctrl.recordDb().count(filter, strErr) : -1;
        if (!strErr.isEmpty()) {
            pRecCount->setText(QStringLiteral("查不了记录：%1").arg(strErr));
            pRows->clear();
            pRecTable->setRowCount(0);
            pRecDetail->clear();
            return;
        }
        pRecCount->setText(QStringLiteral("一共 %1 条").arg(nCount));
        int nTarget = listRows.isEmpty() ? -1 : 0;  // 20261128 ZJH 没人点过选最新的；人点的那条还在就跟着它
        {
            const QSignalBlocker blocker(pRecTable);  // 20261128 ZJH 填表、选中都不算人点的
            *pRows = listRows;
            pRecTable->setRowCount(static_cast<int>(listRows.size()));
            for (int i = 0; i < listRows.size(); ++i) {
                const RecordRow& row = listRows[i];
                if (*pPicked > 0 && row.nId == *pPicked) {
                    nTarget = i;
                }
                const QStringList listCells{row.dtTime.toString(QStringLiteral("MM-dd HH:mm:ss")), row.strResult,
                                            row.strReason, row.strSerial};
                for (int k = 0; k < listCells.size(); ++k) {
                    auto* pItem = new QTableWidgetItem(listCells[k]);
                    pItem->setToolTip(row.strReason.isEmpty() ? row.strResult : row.strReason);
                    pItem->setForeground(row.strResult == QStringLiteral("OK") ? QColor(64, 214, 140)
                                                                               : QColor(255, 92, 92));
                    pRecTable->setItem(i, k, pItem);
                }
            }
            pRecTable->setCurrentCell(nTarget, 0);
        }
        pRecTable->resizeColumnToContents(0);
        pRecTable->resizeColumnToContents(1);
        pRecDetail->setText(nTarget >= 0 ? recordDetailText(listRows[nTarget]) : QStringLiteral("还没有记录"));
    };
    connect(pRecTable, &QTableWidget::currentCellChanged, pDlg, [pRows, pPicked, pRecDetail](int nRow) {
        if (nRow >= 0 && nRow < pRows->size()) {
            *pPicked = (*pRows)[nRow].nId;
            pRecDetail->setText(recordDetailText((*pRows)[nRow]));
        }
    });
    fill();
    auto* pTimer = new QTimer(pDlg);
    connect(pTimer, &QTimer::timeout, pDlg, fill);
    pTimer->start(1000);
    pDlg->show();
}

}  // namespace gw
