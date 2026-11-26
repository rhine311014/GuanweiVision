// 20261126 ZJH 调机画面的对位部分（docs/17 第 5 节）：
//   拍照位设置里「② 一张图几件」选“对位”时多出的那一块：对位点一览、示教、到位容差、最大补偿量、补偿偏置、形状容差，
//   钉图上有结果时写出“按这张图：ΔX、ΔY、Δθ”；
//   标定页里对位标定的那一块：结果、旋转步距、角度到位容差、清掉。
// 改了就生效并落盘（硬规则 2），每个控件有悬停说明（硬规则 12）。
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include "AppController.h"
#include "SetupView.h"
#include "gw/core/Align.h"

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
    auto* pTitle =
        tagged(new QLabel(QStringLiteral("对位（跟当前品种走）"), pBox), QStringLiteral("alignTitle"),
               QStringLiteral("PLC 发「对位」时，按产品上的对位点和示教的目标算平台还要走多少（ΔX、ΔY、Δθ）；"
                              "目标、容差换品种跟着换"));
    pLayout->addWidget(pTitle, nRow++, 0, 1, 3);
    auto* pPoints =
        tagged(new QLabel(pBox), QStringLiteral("alignPoints"),
               QStringLiteral("对位点 = 这个拍照位里的每个「轮廓匹配」，按工具顺序是点 1、点 2……（最多 4 个）；"
                              "两个点及以上按各点对拢算角度，只有一个点时角度用 Mark 自己的角度"));
    pPoints->setWordWrap(true);
    pLayout->addWidget(pPoints, nRow++, 0, 1, 3);
    auto* pTeach =
        tagged(new QPushButton(QStringLiteral("把现在这张图记成目标"), pBox), QStringLiteral("btnAlignTeach"),
               QStringLiteral("示教：把对好的产品放到位、〔抓一帧〕，各对位点都找到以后点它，"
                              "把它们现在在图里的位置记成目标（存进当前品种，可撤销）"));
    connect(pTeach, &QPushButton::clicked, this, [this] {
        QString strErr;
        if (!m_ctrl.teachAlignTarget(strErr)) {
            showError(strErr);
            return;
        }
        Q_EMIT m_ctrl.toast(QStringLiteral("目标记好了：之后「对位」都往这张图上各对位点的位置对"));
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
        {QStringLiteral("alignTol"), QStringLiteral("到位容差"),
         QStringLiteral("算出来的 ΔX、ΔY、Δθ 都不超过它就算到位：回给 PLC 的“到位”写 1，PLC 不用再动；"
                        "有一项超了写 0，PLC 走完补偿再发一次对位复拍"),
         0.0},
        {QStringLiteral("alignMax"), QStringLiteral("最大补偿量"),
         QStringLiteral("算出来的补偿量哪一项超过它就不给（回 −7 并报警），免得找错 Mark 时平台猛走；0 = 这一项不限"),
         0.0},
        {QStringLiteral("alignOff"), QStringLiteral("补偿偏置"),
         QStringLiteral("加在算出来的补偿量上（可正可负）：对完以后实物总是偏同一个方向时，在这里修"), -1000.0},
    };
    for (const RowSpec& row : listRows) {
        auto* pLabel = tagged(new QLabel(row.strLabel, pBox), row.strKey + QStringLiteral("Label"), row.strTip);
        pLayout->addWidget(pLabel, nRow++, 0, 1, 3);
        pLayout->addWidget(
            numSpin(pBox, row.strKey + QStringLiteral("X"), row.strTip, row.dMin, 1000, QStringLiteral("X "), s_strMm),
            nRow, 0);
        pLayout->addWidget(
            numSpin(pBox, row.strKey + QStringLiteral("Y"), row.strTip, row.dMin, 1000, QStringLiteral("Y "), s_strMm),
            nRow, 1);
        pLayout->addWidget(numSpin(pBox, row.strKey + QStringLiteral("T"), row.strTip, row.dMin < 0 ? -360.0 : 0.0, 360,
                                   QStringLiteral("θ "), s_strDeg),
                           nRow++, 2);
    }
    auto* pShape = numSpin(
        pBox, QStringLiteral("alignShapeTol"),
        QStringLiteral("两个对位点及以上时：对拢以后每个点离目标最多差多少；超了多半是找错了 Mark 或来料尺寸不对，"
                       "不给补偿（回 −7）。0 = 不查"),
        0, 1000, QStringLiteral("形状容差 "), s_strMm);
    pShape->setSpecialValueText(QStringLiteral("形状容差：不查"));
    pLayout->addWidget(pShape, nRow++, 0, 1, 3);
    const auto applyRecipe = [this, pBox] {
        const Shot* pShot = m_ctrl.currentShot();
        // 20261126 ZJH 刷新中改的值不算
        if (m_bRefreshing || !pShot) {
            return;
        }
        const auto value = [pBox](const QString& strObj) { return pBox->findChild<QDoubleSpinBox*>(strObj)->value(); };
        AlignRecipe recipe = m_ctrl.alignRecipe(pShot->nId);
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
        if (!(recipe == recipeBefore) && !m_ctrl.setAlignRecipe(recipe, strErr)) {
            showError(strErr);
            updateAlignBoxValues();
        }
    };
    for (QDoubleSpinBox* pSpin : pBox->findChildren<QDoubleSpinBox*>()) {
        connect(pSpin, &QDoubleSpinBox::valueChanged, this, applyRecipe);
    }
    auto* pPreview =
        tagged(new QLabel(pBox), QStringLiteral("alignPreview"),
               QStringLiteral("按钉着的这张图算出来的补偿量：调机时用来看示教、标定对不对；生产时每次按当时拍的图算"));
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
    if (!pBox || !pShot || !m_ctrl.doc()) {
        return;
    }
    const bool bAlign = pShot->strPieces == QStringLiteral("align");
    pBox->setVisible(bAlign);
    if (!bAlign) {
        return;
    }
    const bool bWas = m_bRefreshing;  // 20261126 ZJH 下面改控件的值不算用户改的
    m_bRefreshing = true;
    const AlignRecipe recipe = m_ctrl.alignRecipe(pShot->nId);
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
    // 20261126 ZJH ---- 对位点一览：点几是哪个工具
    const QList<int> listToolIds = align::pointToolIds(*pShot);
    QStringList listPointText;
    for (qsizetype i = 0; i < listToolIds.size(); ++i) {
        const ToolEntry* pTool = findTool(m_ctrl.doc()->project, listToolIds[i]);
        listPointText
            << QStringLiteral("点 %1 = %2").arg(i + 1).arg(pTool ? pTool->strName : QStringLiteral("（工具没了）"));
    }
    pBox->findChild<QLabel*>(QStringLiteral("alignPoints"))
        ->setText(listPointText.isEmpty()
                      ? QStringLiteral("对位点：还没有。加一个「轮廓匹配」在产品的对位 Mark 上训练，每个对位点一个")
                      : QStringLiteral("对位点：%1").arg(listPointText.join(QStringLiteral("；"))));
    // 20261126 ZJH ---- 示教过没有
    QString strTeachWhy;
    const bool bTaughtOk = align::targetsMatchTools(recipe.listTargets, listToolIds, strTeachWhy);
    pBox->findChild<QLabel*>(QStringLiteral("alignTaught"))
        ->setText(bTaughtOk ? QStringLiteral("目标：示教过了（%1，%2 个点）")
                                  .arg(recipe.strTaughtTime)
                                  .arg(recipe.listTargets.size())
                            : QStringLiteral("目标：%1").arg(strTeachWhy));
    // 20261126 ZJH ---- 按这张图算一遍
    const AppController::AlignPreview preview = m_ctrl.alignPreview();
    pBox->findChild<QPushButton*>(QStringLiteral("btnAlignTeach"))
        ->setEnabled(preview.bAlign && !preview.listPoints.isEmpty());
    QString strPreview;
    if (!preview.bAlign) {
        strPreview = QStringLiteral("按这张图：还没有图，先〔抓一帧〕");
    } else if (preview.listPoints.isEmpty()) {
        strPreview = QStringLiteral("按这张图：%1").arg(preview.strPointsWhy);
    } else if (!preview.solution.bOk) {
        strPreview = QStringLiteral("按这张图算不出补偿：%1").arg(preview.solution.strWhy);
    } else {
        strPreview =
            QStringLiteral("按这张图：ΔX %1、ΔY %2 mm，Δθ %3°，%4%5（%6）")
                .arg(preview.solution.dX, 0, 'f', 4)
                .arg(preview.solution.dY, 0, 'f', 4)
                .arg(preview.solution.dT, 0, 'f', 4)
                .arg(preview.solution.bInPosition ? QStringLiteral("到位") : QStringLiteral("没到位"))
                .arg(preview.listPoints.size() >= 2
                         ? QStringLiteral("，对拢后最大差 %1 mm").arg(preview.solution.dMaxResidualMm, 0, 'f', 4)
                         : QString())
                .arg(preview.bAxisFromPlc ? QStringLiteral("轴位取 PLC 现在写的 X %1、Y %2")
                                                .arg(preview.pose.dX, 0, 'f', 3)
                                                .arg(preview.pose.dY, 0, 'f', 3)
                                          : QStringLiteral("PLC 的当前轴位读不到，按对位标定时平台停的位置算"));
    }
    pBox->findChild<QLabel*>(QStringLiteral("alignPreview"))->setText(strPreview);
    // 20261126 ZJH ---- 一句话：现在缺什么
    QStringList listMissing;
    if (listToolIds.isEmpty()) {
        listMissing << QStringLiteral("加「轮廓匹配」在对位 Mark 上训练");
    } else if (listToolIds.size() > align::s_nMaxPoints) {
        listMissing << QStringLiteral("对位点最多 %1 个，现在 %2 个").arg(align::s_nMaxPoints).arg(listToolIds.size());
    }
    QStringList listUncalibrated;  // 20261126 ZJH 没做对位标定的相机
    for (const int nCameraId : pShot->acquire.listCameraIds) {
        const Camera* pCamera = findCamera(m_ctrl.doc()->project, nCameraId);
        if (pCamera && !pCamera->align.isValid()) {
            listUncalibrated << pCamera->strName;
        }
    }
    if (!listUncalibrated.isEmpty()) {
        listMissing
            << QStringLiteral("给%1做对位标定（左栏〔标定〕页）").arg(listUncalibrated.join(QStringLiteral("、")));
    }
    if (!bTaughtOk) {
        listMissing << QStringLiteral("示教目标");
    }
    const Station* pStation = m_ctrl.currentStation();
    if (pStation && (pStation->plcHandshake.nAxis < 0 || pStation->plcHandshake.nAxisTheta < 0)) {
        listMissing << QStringLiteral("到 PLC 指令清单页给「当前轴位」「当前角度」填地址");
    }
    pBox->findChild<QLabel*>(QStringLiteral("alignNote"))
        ->setText(!listMissing.isEmpty()
                      ? QStringLiteral("还差：%1").arg(listMissing.join(QStringLiteral("；")))
                      : QStringLiteral("PLC 每次把产品放上平台、写好当前轴位，发「对位」（参数 1 = 这个拍照号）；"
                                       "回复区是 ΔX、ΔY、Δθ 和到位。没到位就按补偿走完再发一次"));
    m_bRefreshing = bWas;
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
                                         "旋转中心在哪、平台 θ 往哪边转。和上面蓝膜的九点标定是两份，互不影响"));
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
                         0.01, 45, QStringLiteral("旋转步距 "), s_strDeg);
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
    auto* pHow = tagged(
        new QLabel(
            QStringLiteral(
                "怎么标：① 标定 Mark 的模板和上面共用（要用有方向的 Mark，圆形的看不出平台往哪边转）。"
                "② PLC 把带着 Mark 的平台停到拍照的位置、写好当前轴位和当前角度，发「对位标定开始」"
                "（参数 1 = 对位拍照号，参数 2 = 第几台相机），之后照回复的 X、Y、θ 走、每到一点发「对位走位完成」，"
                "走完 13 个点自动算好存进方案，最后回复区是起点，PLC 走回去。步长、到位容差、残差上限用上面那三格"),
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
    QString strState = QStringLiteral("还没做对位标定；对位拍照位要标定了才能生产");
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
}

}  // namespace gw
