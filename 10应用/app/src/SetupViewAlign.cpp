// 20261126 ZJH 调机画面的对位部分（docs/17 第 5 节）：
//   拍照位设置里「② 一张图几件」选“对位抓点”时多出的那一块：这个工位的对位方式、算法、目标、机构、平台（按工位配，
//   用户 2026-12-02 定），这个拍照位抓对象还是目标、点一览、示教、到位容差、最大补偿量、补偿偏置、形状容差，
//   钉图上有结果时写出“按这张图：ΔX、ΔY、Δθ”；
//   标定页里对位标定的那一块：结果、旋转步距、角度到位容差、清掉。
// 改了就生效并落盘（硬规则 2），每个控件有悬停说明（硬规则 12）。
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QLabel>
#include <QPushButton>
#include <QSet>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

#include "AppController.h"
#include "SetupView.h"
#include "gw/core/Align.h"
#include "gw/core/Uvw.h"
#include "gw/tools/BoardFinder.h"

namespace gw {

namespace {

// 20261126 ZJH 设 objectName 和悬停说明（同 SetupView.cpp 里的 named）
template <typename W>
W* tagged(W* pWidget, const QString& strName, const QString& strTip) {
    pWidget->setObjectName(strName);
    pWidget->setToolTip(strTip);
    return pWidget;
}

// 20261126 ZJH 一个数的输入框：4 位小数、带前后缀、不跟着每个按键提交
QDoubleSpinBox* numSpin(QWidget* pParent, const QString& strName, const QString& strTip, double dMin, double dMax,
                        const QString& strPrefix, const QString& strSuffix) {
    auto* pSpin = tagged(new QDoubleSpinBox(pParent), strName, strTip);
    pSpin->setDecimals(4);
    pSpin->setRange(dMin, dMax);
    pSpin->setSingleStep(0.01);
    pSpin->setPrefix(strPrefix);
    pSpin->setSuffix(strSuffix);
    pSpin->setKeyboardTracking(false);
    return pSpin;
}

const QString s_strMm = QStringLiteral(" mm");
const QString s_strDeg = QStringLiteral(" °");

}  // namespace

// ================================================================ 拍照位设置：对位

void SetupView::buildAlignBox() {
    auto* pBox = tagged(new QWidget(m_pRightContent), QStringLiteral("alignBox"), QString());
    auto* pLayout = new QGridLayout(pBox);
    pLayout->setContentsMargins(0, 0, 0, 0);
    int nRow = 0;  // 20261126 ZJH 下一行放在第几行
    // 20261202 ZJH 对位按工位配（用户 2026-12-02 定）：这一块上半截是这个工位的设置（工位里每个抓点的拍照位上看到的都一样），
    // 下半截是这个拍照位抓的点、示教、容差
    auto* pTitle =
        tagged(new QLabel(pBox), QStringLiteral("alignTitle"),
               QStringLiteral("对位是按工位配的：工位里「对位抓点」的拍照位各抓几个点，合起来算一次。PLC 发「对位」时，"
                              "按对象点和目标点算平台还要走多少（ΔX、ΔY、Δθ）；这几行设置改的是整个工位的"));
    pLayout->addWidget(pTitle, nRow++, 0, 1, 3);
    auto* pMode =
        tagged(new QComboBox(pBox), QStringLiteral("alignMode"),
               QStringLiteral(
                   "对位方式：几个对象点对几个目标点。2V2 = 两个点对两个点……点数 = 工位里抓对象的各拍照位的对位点加起来"
                   "（目标现拍时抓目标的也要一样多）。一个点定不出角度，不做"));
    for (int nPairs = align::s_nMinPoints; nPairs <= align::s_nMaxPoints; ++nPairs) {
        pMode->addItem(QStringLiteral("对位方式：%1").arg(align::modeName(nPairs)), nPairs);
    }
    pLayout->addWidget(pMode, nRow++, 0, 1, 3);
    auto* pMethod = tagged(
        new QComboBox(pBox), QStringLiteral("alignMethod"),
        QStringLiteral("怎么把对象点对到目标点上：最小二乘 = 各点的差均摊（2V2 时就是两点连线的角度、中点对齐）；"
                       "对角线交点对中心 = 只有 4V4 能用，点 1、3 和点 2、4 各连一条对角线，两边的交点对齐，"
                       "来料比目标大一圈、小一圈时中心照样对得正（4 个点要绕一圈按顺序排）"));
    pMethod->addItem(QStringLiteral("算法：最小二乘（各点均摊）"), QStringLiteral("lsq"));
    pMethod->addItem(QStringLiteral("算法：对角线交点对中心（4V4）"), QStringLiteral("diag"));
    pLayout->addWidget(pMethod, nRow++, 0, 1, 3);
    auto* pTarget =
        tagged(new QComboBox(pBox), QStringLiteral("alignTargetFrom"),
               QStringLiteral("目标点从哪来：示教 = 把对好的产品拍一次记下来，以后都对到那个位置（记在品种里）；"
                              "现拍 = 每次都拍目标（工位里要有设成“抓目标”的拍照位，目标不跟着平台动）"));
    pTarget->addItem(QStringLiteral("目标：示教一次"), QStringLiteral("teach"));
    pTarget->addItem(QStringLiteral("目标：每次现拍"), QStringLiteral("live"));
    pLayout->addWidget(pTarget, nRow++, 0, 1, 3);
    // 20261127 ZJH ---- 机构（方案管机台）：相机固定、平台带着产品动 | 相机跟着轴走、产品不动
    auto* pMount = tagged(
        new QComboBox(pBox), QStringLiteral("alignMount"),
        QStringLiteral("机台是哪一种：①相机固定不动，产品放在对位平台上跟着平台动——回的是平台还要走多少，走完可以复拍；"
                       "②相机装在 X、Y 轴上跟着走，产品不动——一个位置一个拍照位，回的是产品相对示教时挪了多少、"
                       "转了多少，PLC 把加工 / 贴装的位置照这个量跟过去（目标只能示教）"));
    pMount->addItem(QStringLiteral("相机固定，平台带产品动"), QStringLiteral("fixed"));
    pMount->addItem(QStringLiteral("相机移动，产品不动"), QStringLiteral("moving"));
    pLayout->addWidget(pMount, nRow++, 0, 1, 3);
    const auto applySetting = [this, pMode, pMethod, pTarget, pMount] {
        const Station* pStation = m_ctrl.currentStation();
        if (m_bRefreshing || !pStation) {
            return;
        }
        StationAlign setting = pStation->align;
        setting.nPairs = pMode->currentData().toInt();
        setting.strMethod = pMethod->currentData().toString();
        setting.strTarget = pTarget->currentData().toString();
        setting.strMount = pMount->currentData().toString();
        // 20261202 ZJH 对位方式改成不是 4V4：对角线交点用不了，算法跟着退回最小二乘（一步改完，不让人先去改算法）
        if (setting.nPairs != pStation->align.nPairs && setting.nPairs != 4) {
            setting.strMethod = QStringLiteral("lsq");
        }
        QString strErr;
        // 20261127 ZJH 没变不提交；没改成说原因、改回去
        if (!(setting == pStation->align) && !m_ctrl.setStationAlign(pStation->nId, setting, strErr)) {
            showError(strErr);
            updateAlignBoxValues();
        }
    };
    for (QComboBox* pCombo : {pMode, pMethod, pTarget, pMount}) {
        connect(pCombo, &QComboBox::activated, this, applySetting);
    }
    buildUvwRows(pBox, pLayout, nRow);  // 20261128 ZJH 平台 XYθ / UVW（docs/20 第 2 节）
    // 20261202 ZJH ---- 这个拍照位抓的是哪一边的点
    auto* pRole =
        tagged(new QComboBox(pBox), QStringLiteral("alignRole"),
               QStringLiteral(
                   "这个拍照位抓的是哪一边的点：对象 = 要挪去对的那一件上的点；目标 = 要对到的那一件上的点"
                   "（工位的目标选“每次现拍”时才用得上）。比如 2V2：一个拍照位抓对象的两个点，另一个抓目标的两个点"));
    pRole->addItem(QStringLiteral("这个拍照位抓：对象的点"), QStringLiteral("object"));
    pRole->addItem(QStringLiteral("这个拍照位抓：目标的点"), QStringLiteral("target"));
    connect(pRole, &QComboBox::activated, this, [this, pRole] {
        const Shot* pShot = m_ctrl.currentShot();
        if (m_bRefreshing || !pShot || pShot->alignment.strRole == pRole->currentData().toString()) {
            return;
        }
        QString strErr;
        if (!m_ctrl.setShotAlignRole(pShot->nId, pRole->currentData().toString(), strErr)) {
            showError(strErr);
            updateAlignBoxValues();
        }
    });
    pLayout->addWidget(pRole, nRow++, 0, 1, 3);
    auto* pPoints = tagged(new QLabel(pBox), QStringLiteral("alignPoints"),
                           QStringLiteral("这个工位的对象点、目标点各是哪个拍照位的哪个工具：按拍照号从小到大、"
                                          "拍照位里按「轮廓匹配」的顺序排；对象点 1 对目标点 1，依此类推"));
    pPoints->setWordWrap(true);
    pLayout->addWidget(pPoints, nRow++, 0, 1, 3);
    auto* pTeach =
        tagged(new QPushButton(QStringLiteral("把现在这张图记成目标"), pBox), QStringLiteral("btnAlignTeach"),
               QStringLiteral("示教：把对好的产品放到位、〔抓一帧〕，这个拍照位的对位点都找到以后点它，"
                              "把它们现在在图里的位置记成目标（存进当前品种，可撤销）。"
                              "工位里抓对象的拍照位各记一次，只换这个拍照位的"));
    connect(pTeach, &QPushButton::clicked, this, [this] {
        QString strErr;
        if (!m_ctrl.teachAlignTarget(strErr)) {
            showError(strErr);
            return;
        }
        Q_EMIT m_ctrl.toast(QStringLiteral("目标记好了：之后「对位」都拿这张图上各对位点的位置当基准"));
    });
    pLayout->addWidget(pTeach, nRow++, 0, 1, 3);
    auto* pTaught = tagged(new QLabel(pBox), QStringLiteral("alignTaught"),
                           QStringLiteral("当前品种示教过没有、什么时候示教的；改过对位点的工具要重新示教"));
    pTaught->setWordWrap(true);
    pLayout->addWidget(pTaught, nRow++, 0, 1, 3);
    // 20261126 ZJH ---- 三行：到位容差、最大补偿量、补偿偏置，各 X、Y、θ 三格
    struct RowSpec {
        QString strKey;    // 20261126 ZJH 控件名前缀
        QString strLabel;  // 20261126 ZJH 这一行叫什么
        QString strTip;    // 20261126 ZJH 悬停说明
        double dMin;       // 20261126 ZJH 能填的最小值
    };
    const QList<RowSpec> listRows{
        {QStringLiteral("alignTol"), QStringLiteral("到位容差（X、Y 毫米，θ 度；跟当前品种走）"),
         QStringLiteral("算出来的 ΔX、ΔY、Δθ 都不超过它就算到位：回给 PLC 的“到位”写 1，PLC 不用再动；"
                        "有一项超了写 0，PLC 走完补偿再发一次对位复拍"),
         0.0},
        {QStringLiteral("alignMax"), QStringLiteral("最大补偿量（X、Y 毫米，θ 度）"),
         QStringLiteral("算出来的补偿量哪一项超过它就不给（回 −7 并报警），免得找错 Mark 时平台猛走；0 = 这一项不限"),
         0.0},
        {QStringLiteral("alignOff"), QStringLiteral("补偿偏置（X、Y 毫米，θ 度）"),
         QStringLiteral("加在算出来的补偿量上（可正可负）：对完以后实物总是偏同一个方向时，在这里修"), -1000.0},
    };
    for (const RowSpec& row : listRows) {
        auto* pLabel = tagged(new QLabel(row.strLabel, pBox), row.strKey + QStringLiteral("Label"), row.strTip);
        pLayout->addWidget(pLabel, nRow++, 0, 1, 3);
        pLayout->addWidget(numSpin(pBox, row.strKey + QStringLiteral("X"), row.strTip, row.dMin, 1000,
                                   QStringLiteral("X "), QString()),
                           nRow, 0);
        pLayout->addWidget(numSpin(pBox, row.strKey + QStringLiteral("Y"), row.strTip, row.dMin, 1000,
                                   QStringLiteral("Y "), QString()),
                           nRow, 1);
        pLayout->addWidget(numSpin(pBox, row.strKey + QStringLiteral("T"), row.strTip, row.dMin < 0 ? -360.0 : 0.0, 360,
                                   QStringLiteral("θ "), QString()),
                           nRow++, 2);
    }
    auto* pShape =
        numSpin(pBox, QStringLiteral("alignShapeTol"),
                QStringLiteral("对拢以后每个对象点离它的目标点最多差多少；超了多半是找错了 Mark 或来料尺寸不对，"
                               "不给补偿（回 −7）。0 = 不查"),
                0, 1000, QStringLiteral("形状容差 "), s_strMm);
    pShape->setSpecialValueText(QStringLiteral("形状容差：不查"));
    pLayout->addWidget(pShape, nRow++, 0, 1, 3);
    const auto applyRecipe = [this, pBox] {
        const Station* pStation = m_ctrl.currentStation();
        // 20261126 ZJH 刷新中改的值不算
        if (m_bRefreshing || !pStation) {
            return;
        }
        const auto value = [pBox](const QString& strObj) { return pBox->findChild<QDoubleSpinBox*>(strObj)->value(); };
        AlignRecipe recipe = m_ctrl.alignRecipe(pStation->nId);
        const AlignRecipe recipeBefore = recipe;
        recipe.dTolX = value(QStringLiteral("alignTolX"));
        recipe.dTolY = value(QStringLiteral("alignTolY"));
        recipe.dTolT = value(QStringLiteral("alignTolT"));
        recipe.dMaxX = value(QStringLiteral("alignMaxX"));
        recipe.dMaxY = value(QStringLiteral("alignMaxY"));
        recipe.dMaxT = value(QStringLiteral("alignMaxT"));
        recipe.dOffsetX = value(QStringLiteral("alignOffX"));
        recipe.dOffsetY = value(QStringLiteral("alignOffY"));
        recipe.dOffsetT = value(QStringLiteral("alignOffT"));
        recipe.dShapeTolMm = value(QStringLiteral("alignShapeTol"));
        QString strErr;
        // 20261126 ZJH 没变不提交；没改成说原因、改回去
        if (!(recipe == recipeBefore) && !m_ctrl.setAlignRecipe(pStation->nId, recipe, strErr)) {
            showError(strErr);
            updateAlignBoxValues();
        }
    };
    for (QDoubleSpinBox* pSpin : pBox->findChildren<QDoubleSpinBox*>()) {
        // 20261128 ZJH UVW 三根轴的输入框另外提交（改的是方案里的工位，不是品种）
        if (pSpin->objectName().startsWith(QStringLiteral("align"))) {
            connect(pSpin, &QDoubleSpinBox::valueChanged, this, applyRecipe);
        }
    }
    auto* pPreview =
        tagged(new QLabel(pBox), QStringLiteral("alignPreview"),
               QStringLiteral("按工位里各抓点拍照位现在钉着的图算出来的补偿量：调机时用来看示教、标定对不对；"
                              "生产时每次按当时拍的图算"));
    pPreview->setWordWrap(true);
    pLayout->addWidget(pPreview, nRow++, 0, 1, 3);
    auto* pNote =
        tagged(new QLabel(pBox), QStringLiteral("alignNote"), QStringLiteral("对位现在还缺什么、PLC 该怎么发"));
    pNote->setWordWrap(true);
    pLayout->addWidget(pNote, nRow++, 0, 1, 3);
    m_pRightLayout->addWidget(pBox);
}

void SetupView::updateAlignBoxValues() {
    auto* pBox = m_pRightContent->findChild<QWidget*>(QStringLiteral("alignBox"));
    const Shot* pShot = m_ctrl.currentShot();
    const Station* pStation = m_ctrl.currentStation();
    if (!pBox || !pShot || !pStation || !m_ctrl.doc()) {
        return;
    }
    const bool bAlign = pShot->strPieces == QStringLiteral("align");
    pBox->setVisible(bAlign);
    if (!bAlign) {
        return;
    }
    const bool bWas = m_bRefreshing;  // 20261126 ZJH 下面改控件的值不算用户改的
    m_bRefreshing = true;
    const StationAlign& setting = pStation->align;
    const AlignRecipe recipe = m_ctrl.alignRecipe(pStation->nId);
    const auto setSpin = [pBox](const QString& strObj, double dValue) {
        pBox->findChild<QDoubleSpinBox*>(strObj)->setValue(dValue);
    };
    setSpin(QStringLiteral("alignTolX"), recipe.dTolX);
    setSpin(QStringLiteral("alignTolY"), recipe.dTolY);
    setSpin(QStringLiteral("alignTolT"), recipe.dTolT);
    setSpin(QStringLiteral("alignMaxX"), recipe.dMaxX);
    setSpin(QStringLiteral("alignMaxY"), recipe.dMaxY);
    setSpin(QStringLiteral("alignMaxT"), recipe.dMaxT);
    setSpin(QStringLiteral("alignOffX"), recipe.dOffsetX);
    setSpin(QStringLiteral("alignOffY"), recipe.dOffsetY);
    setSpin(QStringLiteral("alignOffT"), recipe.dOffsetT);
    setSpin(QStringLiteral("alignShapeTol"), recipe.dShapeTolMm);
    // 20261202 ZJH ---- 工位的设置：对位方式、算法、目标、机构
    const bool bMoving = setting.isMoving();
    const bool bLive = setting.isLive();
    pBox->findChild<QLabel*>(QStringLiteral("alignTitle"))
        ->setText(QStringLiteral("%1 的对位（按工位配；容差跟当前品种走）").arg(pStation->strName));
    const auto setCombo = [pBox](const QString& strObj, const QVariant& value) {
        auto* pCombo = pBox->findChild<QComboBox*>(strObj);
        pCombo->setCurrentIndex(std::max(0, pCombo->findData(value)));
    };
    setCombo(QStringLiteral("alignMode"), setting.nPairs);
    setCombo(QStringLiteral("alignMethod"), setting.strMethod);
    setCombo(QStringLiteral("alignTargetFrom"), setting.strTarget);
    setCombo(QStringLiteral("alignMount"), setting.strMount);
    setCombo(QStringLiteral("alignRole"), pShot->alignment.strRole);
    updateUvwRows(pBox, setting);  // 20261128 ZJH 平台、三根轴、回什么
    // 20261202 ZJH ---- 点一览：这个工位的对象点、目标点各是哪个拍照位的哪个工具
    const QList<align::ShotPoints> listObject = align::rolePoints(*pStation, false);
    const QList<align::ShotPoints> listTarget = align::rolePoints(*pStation, true);
    const auto pointText = [this](const QList<align::ShotPoints>& listShots) {
        QStringList listText;
        int nPoint = 0;
        for (const align::ShotPoints& shot : listShots) {
            for (const int nToolId : shot.listToolIds) {
                const ToolEntry* pTool = findTool(m_ctrl.doc()->project, nToolId);
                listText << QStringLiteral("点 %1 = %2 · %3")
                                .arg(++nPoint)
                                .arg(shot.strName, pTool ? pTool->strName : QStringLiteral("（工具没了）"));
            }
        }
        return listText;
    };
    const QStringList listObjectText = pointText(listObject);
    const QStringList listTargetText = pointText(listTarget);
    const QString strSemi = QStringLiteral("；");
    pBox->findChild<QLabel*>(QStringLiteral("alignPoints"))
        ->setText(QStringLiteral("对象点（%1 个）：%2\n目标点%3")
                      .arg(listObjectText.size())
                      .arg(listObjectText.isEmpty()
                               ? QStringLiteral("还没有。在抓对象的拍照位里每个对位 Mark 加一个「轮廓匹配」训练")
                               : listObjectText.join(strSemi),
                           // 20261203 ZJH 写法和上面那行对齐：“目标点（2 个）：点 1 = ……”
                           !bLive                     ? QStringLiteral("：示教（记在品种里）")
                           : listTargetText.isEmpty() ? QStringLiteral("：还没有。加一个拍照位设成“抓目标的点”")
                                                      : QStringLiteral("（%1 个）：%2")
                                                            .arg(listTargetText.size())
                                                            .arg(listTargetText.join(strSemi))));
    // 20261126 ZJH ---- 示教过没有（目标现拍的不用示教）
    QString strTeachWhy;
    const bool bTaughtOk = bLive || align::targetsMatchShots(recipe.listTargets, listObject, strTeachWhy);
    pBox->findChild<QLabel*>(QStringLiteral("alignTaught"))
        ->setText(bLive       ? QStringLiteral("目标：每次现拍，不用示教")
                  : bTaughtOk ? QStringLiteral("目标：示教过了（%1，%2 个点）")
                                    .arg(recipe.strTaughtTime)
                                    .arg(recipe.listTargets.size())
                              : QStringLiteral("目标：%1").arg(strTeachWhy));
    // 20261126 ZJH ---- 按这张图算一遍
    const AppController::AlignPreview preview = m_ctrl.alignPreview();
    auto* pTeach = pBox->findChild<QPushButton*>(QStringLiteral("btnAlignTeach"));
    pTeach->setVisible(!bLive);
    pTeach->setEnabled(preview.bAlign && !preview.listPoints.isEmpty() && !pShot->alignment.isTarget());
    QString strPreview;
    if (!preview.bAlign) {
        strPreview = QStringLiteral("按这张图：还没有图，先〔抓一帧〕");
    } else if (preview.listPoints.isEmpty()) {
        strPreview = QStringLiteral("按这张图：%1").arg(preview.strPointsWhy);
    } else if (preview.bNeedsMore) {
        // 20261202 ZJH 工位里别的抓点拍照位还没有图：凑不齐
        strPreview = QStringLiteral("这张图上找到了 %1 个对位点；%2，凑齐了才算得出补偿")
                         .arg(preview.listPoints.size())
                         .arg(preview.strNeeds);
    } else if (!preview.solution.bOk) {
        strPreview = QStringLiteral("按这张图算不出补偿：%1").arg(preview.solution.strWhy);
    } else {
        strPreview =
            QStringLiteral("按这张图（%1）：ΔX %2、ΔY %3 mm，Δθ %4°，%5，对拢后最大差 %6 mm（%7）")
                .arg(align::modeName(setting.nPairs))
                .arg(preview.solution.dX, 0, 'f', 4)
                .arg(preview.solution.dY, 0, 'f', 4)
                .arg(preview.solution.dT, 0, 'f', 4)
                .arg(preview.solution.bInPosition ? QStringLiteral("到位") : QStringLiteral("没到位"))
                .arg(preview.solution.dMaxResidualMm, 0, 'f', 4)
                .arg(preview.bAxisFromPlc ? QStringLiteral("轴位取抓图时 PLC 写的 X %1、Y %2")
                                                .arg(preview.pose.dX, 0, 'f', 3)
                                                .arg(preview.pose.dY, 0, 'f', 3)
                                          : QStringLiteral("PLC 的当前轴位读不到，按对位标定时平台停的位置算"));
    }
    pBox->findChild<QLabel*>(QStringLiteral("alignPreview"))->setText(strPreview);
    // 20261126 ZJH ---- 一句话：现在缺什么
    QStringList listMissing;
    QString strShotsWhy;
    if (!align::checkStationShots(*pStation, strShotsWhy)) {
        listMissing << strShotsWhy;
    }
    QStringList listUncalibrated;  // 20261126 ZJH 没做标定的相机（相机固定看对位标定，相机移动看九点标定）
    QSet<int> setCameraIds;        // 20261202 ZJH 抓点的各拍照位用到的相机
    for (const Shot* pEach : align::alignShots(*pStation)) {
        for (const int nCameraId : pEach->acquire.listCameraIds) {
            const Camera* pCamera = findCamera(m_ctrl.doc()->project, nCameraId);
            AlignCalib calibUse;  // 20261202 ZJH 相机固定：自己的对位标定，或者相机映射 + 来源相机的
            QString strCalibWhy;
            if (pCamera && !setCameraIds.contains(nCameraId) &&
                !(bMoving ? pCamera->calib.isValid()
                          : align::effectiveCalib(m_ctrl.doc()->project, nCameraId, calibUse, strCalibWhy))) {
                listUncalibrated << pCamera->strName;
            }
            setCameraIds.insert(nCameraId);
        }
    }
    if (!listUncalibrated.isEmpty()) {
        listMissing << QStringLiteral("给%1做%2（左栏〔标定〕页）")
                           .arg(listUncalibrated.join(QStringLiteral("、")),
                                bMoving ? QStringLiteral("九点标定") : QStringLiteral("对位标定（或者相机映射）"));
    }
    if (bMoving && setCameraIds.size() != 1) {
        listMissing << QStringLiteral("相机移动的机构抓点的拍照位要都用同一台相机");
    }
    if (!bTaughtOk) {
        listMissing << QStringLiteral("示教目标");
    }
    if (pStation->plcHandshake.nAxis < 0 || pStation->plcHandshake.nAxisTheta < 0) {
        listMissing << QStringLiteral("到 PLC 指令清单页给「当前轴位」「当前角度」填地址");
    }
    const QString strWhat = bMoving ? QStringLiteral("产品挪了多少、转了多少")
                            : setting.isUvw()
                                ? QStringLiteral("三根轴%1的量")
                                      .arg(setting.strUvwReply == QStringLiteral("target") ? QStringLiteral("该走到")
                                                                                           : QStringLiteral("还要走"))
                                : QStringLiteral("ΔX、ΔY、Δθ");
    pBox->findChild<QLabel*>(QStringLiteral("alignNote"))
        ->setText(!listMissing.isEmpty()
                      ? QStringLiteral("还差：%1").arg(listMissing.join(strSemi))
                      : QStringLiteral("PLC 写好当前轴位%1：发「对位（全拍）」一条指令把抓点的拍照位拍完；"
                                       "或者按拍照号从小到大一个一个发「对位」（参数 1 = 拍照号），没拍全回 102。"
                                       "拍全了回复区是%2和到位%3")
                            .arg(setting.isUvw() ? QStringLiteral("（三格里写现在的 U、V、W）") : QString(), strWhat,
                                 bMoving ? QString() : QStringLiteral("；没到位就走完补偿再拍一次")));
    m_bRefreshing = bWas;
}

// ================================================================ 拍照位设置：UVW 平台（docs/20 第 2 节）

// 20261128 ZJH 平台下拉、三根轴（排法预设、各轴支点和驱动方向）、回什么
void SetupView::buildUvwRows(QWidget* pBox, QGridLayout* pLayout, int& nRow) {
    auto* pStage =
        tagged(new QComboBox(pBox), QStringLiteral("alignStage"),
               QStringLiteral("对位平台是哪种：XYθ 平台 PLC 写、收的是 X、Y、θ；UVW 平台（三根直线轴推一块台面）"
                              "PLC 写现在的 U、V、W，视觉换成平台位置算补偿，再换回三根轴的量回给 PLC，PLC 不用自己算。"
                              "只有相机固定、平台带产品动的机构有这一项"));
    pStage->addItem(QStringLiteral("平台：XYθ"), QStringLiteral("xyt"));
    pStage->addItem(QStringLiteral("平台：UVW（视觉换算三根轴）"), QStringLiteral("uvw"));
    pLayout->addWidget(pStage, nRow++, 0, 1, 3);
    auto* pUvw = tagged(new QWidget(pBox), QStringLiteral("uvwBox"), QString());
    auto* pUvwLayout = new QGridLayout(pUvw);
    pUvwLayout->setContentsMargins(0, 0, 0, 0);
    int nUvwRow = 0;
    auto* pPreset =
        tagged(new QComboBox(pUvw), QStringLiteral("uvwPreset"),
               QStringLiteral("常见的两种排法：XXY = 两根轴推 X（支点在左上、左下）、一根推 Y（支点在右边）；"
                              "XYY = 一根推 X（支点在下边）、两根推 Y（支点在左上、右上）。"
                              "选好、填支点离中心多远，点〔按排法填〕；不是这两种就直接改下面三行"));
    pPreset->addItem(QStringLiteral("XXY"), QStringLiteral("xxy"));
    pPreset->addItem(QStringLiteral("XYY"), QStringLiteral("xyy"));
    auto* pRadius = numSpin(pUvw, QStringLiteral("uvwRadius"),
                            QStringLiteral("排法预设用：三根轴的支点离旋转中心（平台零位时的中心）多远，看平台说明书"),
                            1, 2000, QStringLiteral("支点离中心 "), s_strMm);
    pRadius->setValue(60);
    auto* pFill = tagged(new QPushButton(QStringLiteral("按排法填"), pUvw), QStringLiteral("btnUvwPreset"),
                         QStringLiteral("按左边选的排法和支点距离把下面三根轴填好（可撤销）"));
    pUvwLayout->addWidget(pPreset, nUvwRow, 0);
    pUvwLayout->addWidget(pRadius, nUvwRow, 1);
    pUvwLayout->addWidget(pFill, nUvwRow++, 2);
    const QString strAxisTip = QStringLiteral(
        "%1 轴：支点在哪（平台坐标，零位时，原点是旋转中心，mm），往哪个方向推（度，X 轴 = 0°、Y 轴 = 90°）。"
        "轴值 = 支点沿驱动方向走了多少，零位时为 0");
    pUvwLayout->addWidget(
        tagged(new QLabel(QStringLiteral("三根轴（支点 X、Y，驱动方向）"), pUvw), QStringLiteral("uvwAxesLabel"),
               QStringLiteral("U、V、W 三根轴在平台上的位置和方向；排法定不住平台（比如三根都推同一个方向）改不进去")),
        nUvwRow++, 0, 1, 3);
    for (int i = 0; i < uvw::s_nAxes; ++i) {
        const QString strAxis = QString(QLatin1Char("UVW"[i]));
        const QString strTip = strAxisTip.arg(strAxis);
        pUvwLayout->addWidget(numSpin(pUvw, QStringLiteral("uvw%1X").arg(i), strTip, -5000, 5000,
                                      QStringLiteral("%1 X ").arg(strAxis), QString()),
                              nUvwRow, 0);
        pUvwLayout->addWidget(
            numSpin(pUvw, QStringLiteral("uvw%1Y").arg(i), strTip, -5000, 5000, QStringLiteral("Y "), QString()),
            nUvwRow, 1);
        pUvwLayout->addWidget(
            numSpin(pUvw, QStringLiteral("uvw%1Dir").arg(i), strTip, -360, 360, QStringLiteral("方向 "), s_strDeg),
            nUvwRow++, 2);
    }
    auto* pReply = tagged(new QComboBox(pUvw), QStringLiteral("uvwReply"),
                          QStringLiteral("「对位」回给 PLC 的三根轴的量：还要走多少（每根轴的增量，PLC 相对走）"
                                         "或者走到哪（每根轴的目标值，PLC 绝对走）。标定走位、起点总是绝对值"));
    pReply->addItem(QStringLiteral("回：三根轴还要走多少"), QStringLiteral("delta"));
    pReply->addItem(QStringLiteral("回：三根轴走到哪"), QStringLiteral("target"));
    pUvwLayout->addWidget(pReply, nUvwRow++, 0, 1, 3);
    pLayout->addWidget(pUvw, nRow++, 0, 1, 3);
    // 20261128 ZJH 提交：没变不提交；没改成说原因、改回去（20261202 ZJH 改的是工位的对位设置）
    const auto fnCommit = [this](const StationAlign& setting) {
        const Station* pStation = m_ctrl.currentStation();
        QString strErr;
        if (pStation && !(setting == pStation->align) && !m_ctrl.setStationAlign(pStation->nId, setting, strErr)) {
            showError(strErr);
            updateAlignBoxValues();
        }
    };
    const auto applyUvw = [this, pStage, pUvw, pReply, fnCommit] {
        const Station* pStation = m_ctrl.currentStation();
        if (m_bRefreshing || !pStation) {
            return;
        }
        StationAlign setting = pStation->align;
        setting.strStage = pStage->currentData().toString();
        setting.strUvwReply = pReply->currentData().toString();
        QList<UvwAxis> listAxes;
        for (int i = 0; i < uvw::s_nAxes; ++i) {
            const auto value = [pUvw, i](const char* pszWhat) {
                return pUvw->findChild<QDoubleSpinBox*>(QStringLiteral("uvw%1%2").arg(i).arg(QLatin1String(pszWhat)))
                    ->value();
            };
            listAxes.append(UvwAxis{value("X"), value("Y"), value("Dir")});
        }
        setting.listUvw = listAxes;
        fnCommit(setting);
    };
    connect(pStage, &QComboBox::activated, this, applyUvw);
    connect(pReply, &QComboBox::activated, this, applyUvw);
    for (QDoubleSpinBox* pSpin : pUvw->findChildren<QDoubleSpinBox*>()) {
        if (pSpin != pRadius) {
            connect(pSpin, &QDoubleSpinBox::valueChanged, this, applyUvw);
        }
    }
    connect(pFill, &QPushButton::clicked, this, [this, pPreset, pRadius, fnCommit] {
        const Station* pStation = m_ctrl.currentStation();
        if (!pStation) {
            return;
        }
        StationAlign setting = pStation->align;
        setting.listUvw = uvw::preset(pPreset->currentData().toString(), pRadius->value());
        fnCommit(setting);
    });
}

void SetupView::updateUvwRows(QWidget* pBox, const StationAlign& setting) {
    const bool bFixed = !setting.isMoving();
    auto* pStage = pBox->findChild<QComboBox*>(QStringLiteral("alignStage"));
    pStage->setVisible(bFixed);
    pStage->setCurrentIndex(std::max(0, pStage->findData(setting.strStage)));
    auto* pUvw = pBox->findChild<QWidget*>(QStringLiteral("uvwBox"));
    pUvw->setVisible(setting.isUvw());
    for (int i = 0; i < uvw::s_nAxes && i < setting.listUvw.size(); ++i) {
        const UvwAxis& axis = setting.listUvw[i];
        pUvw->findChild<QDoubleSpinBox*>(QStringLiteral("uvw%1X").arg(i))->setValue(axis.dX);
        pUvw->findChild<QDoubleSpinBox*>(QStringLiteral("uvw%1Y").arg(i))->setValue(axis.dY);
        pUvw->findChild<QDoubleSpinBox*>(QStringLiteral("uvw%1Dir").arg(i))->setValue(axis.dDirDeg);
    }
    auto* pReply = pUvw->findChild<QComboBox*>(QStringLiteral("uvwReply"));
    pReply->setCurrentIndex(std::max(0, pReply->findData(setting.strUvwReply)));
}

// ================================================================ 标定页：对位标定那一块

QWidget* SetupView::buildAlignCalibBox(QWidget* pParent) {
    auto* pBox = new QWidget(pParent);
    pBox->setObjectName(QStringLiteral("calibAlignBox"));
    auto* pLayout = new QGridLayout(pBox);
    pLayout->setContentsMargins(0, 0, 0, 0);
    int nRow = 0;
    auto* pTitle = tagged(new QLabel(QStringLiteral("对位标定（相机固定、平台带着 Mark 动）"), pBox),
                          QStringLiteral("alignCalibTitle"),
                          QStringLiteral("对位拍照位用的标定：九点平移加四点旋转，得到图里每个像素对着平台坐标的哪里、"
                                         "旋转中心在哪、平台 θ 往哪边转。和上面的九点标定是两份，互不影响；"
                                         "机构是“相机移动、产品不动”的对位拍照位用上面那份九点标定"
                                         "（PLC 发「标定开始」「走位完成」）"));
    pLayout->addWidget(pTitle, nRow++, 0, 1, 2);
    auto* pState =
        tagged(new QLabel(pBox), QStringLiteral("alignCalibState"),
               QStringLiteral("这台相机做没做过对位标定、什么时候做的、残差、比例、旋转中心在图里的位置、θ 方向"));
    pState->setWordWrap(true);
    pLayout->addWidget(pState, nRow++, 0, 1, 2);
    auto* pNote = tagged(new QLabel(pBox), QStringLiteral("alignCalibNote"),
                         QStringLiteral("PLC 触发的对位标定走到第几点了，或者上一次的结果、失败原因"));
    pNote->setWordWrap(true);
    pLayout->addWidget(pNote, nRow++, 0, 1, 2);
    auto* pRot = numSpin(pBox, QStringLiteral("alignRotDeg"),
                         QStringLiteral("四点旋转时平台 θ 最多转多少度（走 −α、−α/2、+α/2、+α）。"
                                        "转得越大旋转中心越准，但 Mark 不能转出视野；缺省 1°"),
                         0.1, 45, QStringLiteral("旋转步距 "), s_strDeg);
    auto* pTolDeg =
        numSpin(pBox, QStringLiteral("alignTolDeg"),
                QStringLiteral("对位标定走位时，PLC 报的角度和该到的角度最多差多少；超了标定中止（回 −5）。缺省 0.01°"),
                0.0001, 10, QStringLiteral("角度到位容差 "), s_strDeg);
    pLayout->addWidget(pRot, nRow, 0);
    pLayout->addWidget(pTolDeg, nRow++, 1);
    const auto applyCamera = [this, pRot, pTolDeg] {
        if (m_bRefreshing) {
            return;
        }
        const int nCameraId = m_ctrl.calibCameraId();
        const Camera* pCamera = m_ctrl.doc() ? findCamera(m_ctrl.doc()->project, nCameraId) : nullptr;
        // 20261126 ZJH 没变不提交
        if (!pCamera || (pCamera->dAlignRotDeg == pRot->value() && pCamera->dAlignTolDeg == pTolDeg->value())) {
            return;
        }
        QString strErr;
        if (!m_ctrl.setCameraAlign(nCameraId, pRot->value(), pTolDeg->value(), strErr)) {
            showError(strErr);
            refreshCalibPage();
        }
    };
    connect(pRot, &QDoubleSpinBox::valueChanged, this, applyCamera);
    connect(pTolDeg, &QDoubleSpinBox::valueChanged, this, applyCamera);
    auto* pClear = tagged(new QPushButton(QStringLiteral("清掉对位标定"), pBox), QStringLiteral("btnClearAlignCalib"),
                          QStringLiteral("把这台相机的对位标定清掉（可撤销）；对位拍照位没有标定不能生产"));
    connect(pClear, &QPushButton::clicked, this, [this] {
        QString strErr;
        if (!m_ctrl.clearAlignCalib(m_ctrl.calibCameraId(), strErr)) {
            showError(strErr);
        }
    });
    pLayout->addWidget(pClear, nRow++, 0, 1, 2);
    // 20261202 ZJH ---- 相机映射（docs/17 第 2.5 节；用户 2026-12-02：抓目标的相机下面的机构动不了，从拍对象的相机映射过去）
    auto* pMapState = tagged(
        new QLabel(pBox), QStringLiteral("camMapState"),
        QStringLiteral(
            "相机映射：这台相机下面的东西不跟着平台动、做不了对位标定时用。和一台做过对位标定的相机各拍同一块 "
            "标定片（透明的，上下对拍也行；棋盘格、圆点片、HALCON 标定板都行），软件按片上同一批点算出这台相机的图对着"
            "那台相机的图的哪里；"
            "对位时这台相机上的点先换到那台相机，再按那台相机的对位标定换成平台坐标。"
            "这台相机自己做过对位标定的话用自己的，映射不用"));
    pMapState->setWordWrap(true);
    pLayout->addWidget(pMapState, nRow++, 0, 1, 2);
    auto* pMapFrom = tagged(new QComboBox(pBox), QStringLiteral("camMapFrom"),
                            QStringLiteral("从哪台相机映射过来：选拍对象的那台（它要做过对位标定）"));
    pLayout->addWidget(pMapFrom, nRow++, 0, 1, 2);
    auto* pMapPlate = tagged(
        new QComboBox(pBox), QStringLiteral("camMapPlate"),
        QStringLiteral("两台相机一起拍的是哪种标定片：HALCON 六角圆点板（calplate，板上的点有编号，各看到一部分也行，"
                       "正反自己认）；HALCON 方阵板（caltab）；棋盘格；圆点片。棋盘格、圆点片上的点长得都一样，"
                       "要整块片都在两台相机的视野里才配得上"));
    auto* pMapRelation =
        tagged(new QComboBox(pBox), QStringLiteral("camMapRelation"),
               QStringLiteral(
                   "这台相机的图和来源相机的图是什么关系：上下对拍的两台相机，图是左右相反的（最常见）或者上下相反的；"
                   "同一侧同方向装的是一样的；同侧倒着装是转了 180°。六角圆点板自己认得出，不看这一项；"
                   "方阵板、棋盘格、圆点片认不出，全靠它——做完映射看两张图上黄圈圈住的“核对点”是不是片上的同一个点（片"
                   "上没记号的，拿笔尖指着片的一个角再做一次）"));
    pMapRelation->addItem(QStringLiteral("两台相机的图：左右相反（上下对拍）"), QStringLiteral("leftright"));
    pMapRelation->addItem(QStringLiteral("两台相机的图：上下相反（上下对拍）"), QStringLiteral("updown"));
    pMapRelation->addItem(QStringLiteral("两台相机的图：一样（同侧同向）"), QStringLiteral("none"));
    pMapRelation->addItem(QStringLiteral("两台相机的图：转了 180°"), QStringLiteral("rot180"));
    const auto applyMapSetup = [this, pMapPlate, pMapRelation](bool bPlate) {
        const Camera* pCamera = m_ctrl.doc() ? findCamera(m_ctrl.doc()->project, m_ctrl.calibCameraId()) : nullptr;
        if (m_bRefreshing || !pCamera) {
            return;
        }
        // 20261202 ZJH 评审改：人动的是哪个下拉就只改哪一项，另一项用方案里存的（不拿另一个下拉现在显示的去写）
        const QString strBoard = bPlate ? pMapPlate->currentData().toString() : pCamera->strMapBoard;
        const QString strRelation = bPlate ? pCamera->strMapRelation : pMapRelation->currentData().toString();
        QString strErr;
        // 20261202 ZJH 没变不提交；没改成说原因
        if ((pCamera->strMapBoard != strBoard || pCamera->strMapRelation != strRelation) &&
            !m_ctrl.setCameraMapSetup(pCamera->nId, strBoard, strRelation, strErr)) {
            showError(strErr);
        }
    };
    connect(pMapPlate, &QComboBox::activated, this, [applyMapSetup] { applyMapSetup(true); });
    connect(pMapRelation, &QComboBox::activated, this, [applyMapSetup] { applyMapSetup(false); });
    pLayout->addWidget(pMapPlate, nRow++, 0, 1, 2);
    pLayout->addWidget(pMapRelation, nRow++, 0, 1, 2);
    auto* pMapRun = tagged(
        new QPushButton(QStringLiteral("两台各抓一帧，算映射"), pBox), QStringLiteral("btnCamMap"),
        QStringLiteral("把标定片放到两台相机都看得到的地方（六角圆点板各看到一部分也行；别的片要整块都看得到）、放平、"
                       "对好焦，点它："
                       "两台相机各拍一张、各找一遍板上的点，算出映射存进方案（可撤销）；残差超过上面的“残差上限”不认"));
    connect(pMapRun, &QPushButton::clicked, this, [this, pMapFrom] {
        QString strErr;
        if (!m_ctrl.mapCameraFrom(pMapFrom->currentData().toInt(), strErr)) {
            showError(strErr);
        }
    });
    pLayout->addWidget(pMapRun, nRow, 0);
    auto* pMapClear = tagged(new QPushButton(QStringLiteral("清掉相机映射"), pBox), QStringLiteral("btnClearCamMap"),
                             QStringLiteral("把这台相机的相机映射清掉（可撤销）"));
    connect(pMapClear, &QPushButton::clicked, this, [this] {
        QString strErr;
        if (!m_ctrl.clearCameraMap(m_ctrl.calibCameraId(), strErr)) {
            showError(strErr);
        }
    });
    pLayout->addWidget(pMapClear, nRow++, 1);
    // 20261128 ZJH ---- 手眼标定（docs/20 第 3.1 节）：相机装在机器人上的取料拍照位用，走法和对位标定一样
    auto* pHandEye = tagged(
        new QLabel(pBox), QStringLiteral("handEyeState"),
        QStringLiteral("相机装在机器人上（机器人取料）用的手眼标定：Mark 固定在台面上，机器人带着相机走同样 13 个点，"
                       "得到图里每个像素对着机器人法兰的哪里。PLC 发「对位标定开始」时参数 1 填这个机器人取料拍照号，"
                       "就标这一份（和对位标定是两份，互不影响）"));
    pHandEye->setWordWrap(true);
    pLayout->addWidget(pHandEye, nRow++, 0, 1, 2);
    auto* pClearHandEye =
        tagged(new QPushButton(QStringLiteral("清掉手眼标定"), pBox), QStringLiteral("btnClearHandEye"),
               QStringLiteral("把这台相机的手眼标定清掉（可撤销）；相机在机器人上的取料拍照位没有它不能生产"));
    connect(pClearHandEye, &QPushButton::clicked, this, [this] {
        QString strErr;
        if (!m_ctrl.clearHandEye(m_ctrl.calibCameraId(), strErr)) {
            showError(strErr);
        }
    });
    pLayout->addWidget(pClearHandEye, nRow++, 0, 1, 2);
    auto* pHow = tagged(
        new QLabel(
            QStringLiteral(
                "怎么标：① 标定 Mark 的模板和上面共用（要用有方向的 Mark，圆形的看不出平台往哪边转）。"
                "② PLC 把带着 Mark 的平台停到拍照的位置、写好当前轴位和当前角度，发「对位标定开始」"
                "（参数 1 = 对位拍照号，参数 2 = 第几台相机），之后照回复的 X、Y、θ 走、每到一点发「对位走位完成」，"
                "走完 13 个点自动算好存进方案，最后回复区是起点，PLC 走回去。步长、到位容差、残差上限用上面那三格。"
                "③ UVW 平台：PLC 写、收的都是 U、V、W，视觉换算。④ 机器人取料：参数 1 填机器人取料拍照号，"
                "相机固定的标对位标定，相机在机器人上的标手眼标定（Mark 放台面上不动，机器人带相机走）"),
            pBox),
        QStringLiteral("alignCalibHow"), QStringLiteral("对位标定由 PLC 触发走位，软件上不用点开始"));
    pHow->setWordWrap(true);
    pLayout->addWidget(pHow, nRow++, 0, 1, 2);
    return pBox;
}

void SetupView::refreshAlignCalibBox(const Camera& camera) {
    auto* pBox = m_pCalibPage ? m_pCalibPage->findChild<QWidget*>(QStringLiteral("calibAlignBox")) : nullptr;
    if (!pBox) {
        return;
    }
    const AlignCalib& calib = camera.align;
    QString strState = QStringLiteral("还没做对位标定；抓对位点的相机要标定了（或者做了下面的相机映射）才能生产");
    if (calib.isValid()) {
        const auto [dScaleX, dScaleY] = align::calibScale(calib);
        // 20261126 ZJH 旋转中心在图里的位置：标定时平台停的地方（九点的中心 = 第 5 个点）对应的平台坐标换回像素
        QString strCenter;
        if (calib.listPoints.size() >= 5) {
            const QPointF ptCenterPx =
                align::stageToPixel(calib, QPointF(calib.listPoints[4].dAxisX, calib.listPoints[4].dAxisY));
            strCenter = QStringLiteral("，标定时旋转中心在图里 (%1, %2) 像素")
                            .arg(ptCenterPx.x(), 0, 'f', 1)
                            .arg(ptCenterPx.y(), 0, 'f', 1);
        }
        strState =
            QStringLiteral(
                "已做对位标定：%1，平移 RMS %2、旋转 RMS %3 像素；每像素 X %4、Y %5 mm%6；"
                "平台 θ 增大在图上看是%7转（图 %8 × %9）")
                .arg(calib.strTime)
                .arg(calib.dRmsPx, 0, 'f', 3)
                .arg(calib.dRotRmsPx, 0, 'f', 3)
                .arg(dScaleX, 0, 'f', 6)
                .arg(dScaleY, 0, 'f', 6)
                .arg(strCenter)
                // 20261126 ZJH 平台坐标里的转向再过一次“图像是不是镜像”（换算的行列式的符号），才是图上看到的转向
                .arg((calib.nThetaSign > 0) == ((calib.dA * calib.dE - calib.dB * calib.dD) < 0)
                         ? QStringLiteral("逆时针")
                         : QStringLiteral("顺时针"))
                .arg(calib.nImageWidth)
                .arg(calib.nImageHeight);
    }
    pBox->findChild<QLabel*>(QStringLiteral("alignCalibState"))->setText(strState);
    auto* pNote = pBox->findChild<QLabel*>(QStringLiteral("alignCalibNote"));
    const QString strNote = m_ctrl.alignCalibNote(camera.nId);
    pNote->setText(strNote);
    pNote->setVisible(!strNote.isEmpty());
    pBox->findChild<QDoubleSpinBox*>(QStringLiteral("alignRotDeg"))->setValue(camera.dAlignRotDeg);
    pBox->findChild<QDoubleSpinBox*>(QStringLiteral("alignTolDeg"))->setValue(camera.dAlignTolDeg);
    pBox->findChild<QPushButton*>(QStringLiteral("btnClearAlignCalib"))->setEnabled(calib.isValid());
    // 20261202 ZJH ---- 相机映射
    const bool bWasRefreshing = m_bRefreshing;  // 20261202 ZJH 下面改下拉的值不算人改的
    m_bRefreshing = true;
    const CameraMap& map = camera.alignMap;
    const Camera* pMapFromCamera = m_ctrl.doc() ? findCamera(m_ctrl.doc()->project, map.nFromCameraId) : nullptr;
    QString strMap = QStringLiteral("相机映射：没做（这台相机下面的机构动不了、做不了对位标定时才要）");
    if (map.isValid()) {
        AlignCalib calibMapped;
        QString strMapWhy;
        const bool bUsable = pMapFromCamera && align::composeCalib(map, pMapFromCamera->align, calibMapped, strMapWhy);
        strMap = QStringLiteral("已做相机映射：从%1映射过来，%2，用了%3上 %4 个点，残差 RMS %5、最大 %6 像素%7")
                     .arg(pMapFromCamera ? pMapFromCamera->strName : QStringLiteral("（相机没了）"), map.strTime,
                          map.strPlate == QStringLiteral("chess")  ? QStringLiteral("棋盘格")
                          : map.strPlate == QStringLiteral("dots") ? QStringLiteral("圆点片")
                                                                   : QStringLiteral("标定板 %1 ").arg(map.strPlate))
                     .arg(map.nPoints)
                     .arg(map.dRmsPx, 0, 'f', 3)
                     .arg(map.dMaxPx, 0, 'f', 3)
                     .arg(calib.isValid() ? QStringLiteral("。这台相机自己做过对位标定，对位用自己的，映射没在用")
                          : bUsable       ? QStringLiteral("。对位时这台相机按它算")
                                          : QStringLiteral("。现在还用不了：%1").arg(strMapWhy));
    }
    // 20261202 ZJH 评审改：现在选的片、对应关系和做这份映射时不一样：提醒改了要再做一次才生效
    // （人看了核对点去改对应关系、却忘了重做时，用着的还是原来那份）
    if (map.isValid() && (map.strPlate != camera.strMapBoard ||
                          (!map.strRelation.isEmpty() && map.strRelation != camera.strMapRelation))) {
        strMap += QStringLiteral(
            "。下面选的标定片 / 两台相机的图和做这份映射时不一样了：点〔两台各抓一帧，算映射〕"
            "再做一次才生效");
    }
    pBox->findChild<QLabel*>(QStringLiteral("camMapState"))->setText(strMap);
    // 20261202 ZJH 来源相机的下拉：方案里别的相机（相机加了、改名了跟着变）；选着的留着，没选过选映射里记的那台
    auto* pMapFrom = pBox->findChild<QComboBox*>(QStringLiteral("camMapFrom"));
    QStringList listCamNames;
    QStringList listCamKeys;  // 20261202 ZJH 每一项的 id 加文字（比有没有变用）
    QList<int> listCamIds;
    if (m_ctrl.doc()) {
        for (const Camera& other : m_ctrl.doc()->project.listCameras) {
            if (other.nId != camera.nId) {
                // 20261202 ZJH 评审改：条目里的字带着相机 id 一起比（换了方案、相机同名不同 id 也要重填）
                listCamNames << QStringLiteral("从%1映射%2")
                                    .arg(other.strName,
                                         other.align.isValid() ? QString() : QStringLiteral("（它还没做对位标定）"));
                listCamKeys << QStringLiteral("%1|%2").arg(other.nId).arg(listCamNames.last());
                listCamIds << other.nId;
            }
        }
    }
    QStringList listShown;
    for (int i = 0; i < pMapFrom->count(); ++i) {
        listShown << QStringLiteral("%1|%2").arg(pMapFrom->itemData(i).toInt()).arg(pMapFrom->itemText(i));
    }
    if (listShown != listCamKeys || pMapFrom->property("forCamera").toInt() != camera.nId) {
        const int nKeep = pMapFrom->property("forCamera").toInt() == camera.nId ? pMapFrom->currentData().toInt() : 0;
        pMapFrom->clear();
        for (qsizetype i = 0; i < listCamIds.size(); ++i) {
            pMapFrom->addItem(listCamNames[i], listCamIds[i]);
        }
        pMapFrom->setProperty("forCamera", camera.nId);
        const int nWant = nKeep > 0 ? nKeep : map.nFromCameraId;
        pMapFrom->setCurrentIndex(std::max(0, pMapFrom->findData(nWant)));
    }
    auto* pMapPlate = pBox->findChild<QComboBox*>(QStringLiteral("camMapPlate"));
    const QStringList listPlates = halconPlateFiles();
    // 20261202 ZJH 评审改：方案里存的片这台电脑上没有（方案是拷来的、HALCON 目录里没那个描述文件）：照样列出来、
    // 写明没有，不退到“还没选”（不然下拉显示的和方案里存的不一样）
    const bool bBoardMissing = !camera.strMapBoard.isEmpty() && camera.strMapBoard != QStringLiteral("chess") &&
                               camera.strMapBoard != QStringLiteral("dots") && !listPlates.contains(camera.strMapBoard);
    const QString strPlateSig = listPlates.join(QLatin1Char('|')) + QLatin1Char('#') +
                                (bBoardMissing ? camera.strMapBoard : QString());  // 20261202 ZJH 列表变没变
    if (pMapPlate->property("sig").toString() != strPlateSig || pMapPlate->count() == 0) {
        pMapPlate->setProperty("sig", strPlateSig);
        pMapPlate->clear();
        pMapPlate->addItem(QStringLiteral("标定片：还没选"), QString());
        pMapPlate->addItem(QStringLiteral("标定片：棋盘格（整块都要拍到）"), QStringLiteral("chess"));
        pMapPlate->addItem(QStringLiteral("标定片：圆点片（整块都要拍到）"), QStringLiteral("dots"));
        for (const QString& strFile : listPlates) {
            pMapPlate->addItem(QStringLiteral("标定片：HALCON %1 %2")
                                   .arg(strFile.endsWith(QStringLiteral(".cpd")) ? QStringLiteral("六角圆点板")
                                                                                 : QStringLiteral("方阵板"),
                                        strFile),
                               strFile);
        }
        if (bBoardMissing) {
            pMapPlate->addItem(QStringLiteral("标定片：%1（这台电脑上没有这个描述文件）").arg(camera.strMapBoard),
                               camera.strMapBoard);
        }
    }
    pMapPlate->setCurrentIndex(std::max(0, pMapPlate->findData(camera.strMapBoard)));
    auto* pMapRelation = pBox->findChild<QComboBox*>(QStringLiteral("camMapRelation"));
    pMapRelation->setCurrentIndex(std::max(0, pMapRelation->findData(camera.strMapRelation)));
    pBox->findChild<QPushButton*>(QStringLiteral("btnCamMap"))
        ->setEnabled(!listCamIds.isEmpty() && !camera.strMapBoard.isEmpty());
    pBox->findChild<QPushButton*>(QStringLiteral("btnClearCamMap"))->setEnabled(!map.strTime.isEmpty());
    m_bRefreshing = bWasRefreshing;
    // 20261128 ZJH 手眼标定
    const AlignCalib& handEye = camera.handEye;
    pBox->findChild<QLabel*>(QStringLiteral("handEyeState"))
        ->setText(
            handEye.isValid()
                ? QStringLiteral("已做手眼标定（相机在机器人上）：%1，平移 RMS %2、旋转 RMS %3 像素（图 %4 × %5）")
                      .arg(handEye.strTime)
                      .arg(handEye.dRmsPx, 0, 'f', 3)
                      .arg(handEye.dRotRmsPx, 0, 'f', 3)
                      .arg(handEye.nImageWidth)
                      .arg(handEye.nImageHeight)
                : QStringLiteral("手眼标定：没做（相机装在机器人上取料才要）"));
    pBox->findChild<QPushButton*>(QStringLiteral("btnClearHandEye"))->setEnabled(handEye.isValid());
}

}  // namespace gw
