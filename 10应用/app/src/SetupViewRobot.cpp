// 20261128 ZJH 调机画面的机器人取料部分（docs/20 第 3 节）：
//   拍照位设置里「一图多件」下面那一块：是不是机器人取料（相机固定 / 相机在机器人上）、示教标准抓取的两步、
//   对称、补偿偏置、最大移动量，钉图上当前件的抓取位，还缺什么。
// 改了就生效并落盘（硬规则 2），每个控件有悬停说明（硬规则 12）。
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include "AppController.h"
#include "SetupView.h"

namespace gw {

namespace {

// 20261128 ZJH 设 objectName 和悬停说明（同 SetupView.cpp 里的 named）
template <typename W>
W* tagged(W* pWidget, const QString& strName, const QString& strTip) {
    pWidget->setObjectName(strName);
    pWidget->setToolTip(strTip);
    return pWidget;
}

// 20261128 ZJH 一个数的输入框：3 位小数、带前后缀、不跟着每个按键提交
QDoubleSpinBox* numSpin(QWidget* pParent, const QString& strName, const QString& strTip, double dMin, double dMax,
                        const QString& strPrefix, const QString& strSuffix = QString()) {
    auto* pSpin = tagged(new QDoubleSpinBox(pParent), strName, strTip);
    pSpin->setDecimals(3);
    pSpin->setRange(dMin, dMax);
    pSpin->setSingleStep(0.01);
    pSpin->setPrefix(strPrefix);
    pSpin->setSuffix(strSuffix);
    pSpin->setKeyboardTracking(false);
    return pSpin;
}

}  // namespace

void SetupView::buildRobotBox() {
    auto* pBox = tagged(new QWidget(m_pRightContent), QStringLiteral("robotBox"), QString());
    auto* pLayout = new QGridLayout(pBox);
    pLayout->setContentsMargins(0, 0, 0, 0);
    int nRow = 0;
    auto* pMode = tagged(
        new QComboBox(pBox), QStringLiteral("robotMode"),
        QStringLiteral(
            "一图多件交给机器人取：发给 PLC 的每件 X、Y、θ 换成机器人该去的抓取位（机器人坐标），不是图上的毫米。"
            "相机固定 = 相机装在架子上、机器人带工件 / 夹爪在下面走，用对位标定；"
            "相机在机器人上 = 相机装在机器人末端跟着走，用手眼标定，每次「检测」PLC 要写好拍照时机器人的位姿"));
    pMode->addItem(QStringLiteral("不是机器人取料"), QString());
    pMode->addItem(QStringLiteral("机器人取料：相机固定"), QStringLiteral("fixed"));
    pMode->addItem(QStringLiteral("机器人取料：相机在机器人上"), QStringLiteral("onRobot"));
    pLayout->addWidget(pMode, nRow++, 0, 1, 3);
    connect(pMode, &QComboBox::activated, this, [this, pMode] {
        if (m_bRefreshing) {
            return;
        }
        QString strErr;
        if (!m_ctrl.setShotRobot(pMode->currentData().toString(), strErr)) {
            showError(strErr);
            updateRobotBoxValues();
        }
    });
    auto* pDetail = tagged(new QWidget(pBox), QStringLiteral("robotDetail"), QString());
    auto* pDetailLayout = new QGridLayout(pDetail);
    pDetailLayout->setContentsMargins(0, 0, 0, 0);
    int nDetailRow = 0;
    // 20261128 ZJH ---- 示教第一步：记下这一件
    auto* pTeachPiece =
        tagged(new QPushButton(QStringLiteral("① 记下这一件"), pDetail), QStringLiteral("btnRobotTeachPiece"),
               QStringLiteral("示教第一步：放一件，〔抓一帧〕，在图上点这一件，点它——记下这一件在图里的位置和角度"
                              "（相机在机器人上还记抓图时 PLC 写的机器人位姿）。存进当前品种，可撤销"));
    connect(pTeachPiece, &QPushButton::clicked, this, [this] {
        QString strErr;
        if (!m_ctrl.teachRobotPiece(strErr)) {
            showError(strErr);
            return;
        }
        Q_EMIT m_ctrl.toast(QStringLiteral("这一件记好了：现在手动把机器人走到正好抓得起它的位置，记抓取位"));
    });
    pDetailLayout->addWidget(pTeachPiece, nDetailRow++, 0, 1, 3);
    // 20261128 ZJH ---- 示教第二步：抓取位（从 PLC 读，或手填）
    const QString strGripTip = QStringLiteral(
        "抓起示教那一件时机器人的位姿（PLC 写的那个坐标系，mm、度）。点〔② 记下机器人现在的位置〕从 PLC 读；"
        "读不到就在这三格手填，再点〔按填的记〕");
    auto* pGripX = numSpin(pDetail, QStringLiteral("robotGripX"), strGripTip, -100000, 100000, QStringLiteral("X "));
    auto* pGripY = numSpin(pDetail, QStringLiteral("robotGripY"), strGripTip, -100000, 100000, QStringLiteral("Y "));
    auto* pGripT = numSpin(pDetail, QStringLiteral("robotGripT"), strGripTip, -3600, 3600, QStringLiteral("θ "));
    pDetailLayout->addWidget(pGripX, nDetailRow, 0);
    pDetailLayout->addWidget(pGripY, nDetailRow, 1);
    pDetailLayout->addWidget(pGripT, nDetailRow++, 2);
    auto* pReadGrip = tagged(
        new QPushButton(QStringLiteral("② 记下机器人现在的位置当抓取位"), pDetail), QStringLiteral("btnRobotReadGrip"),
        QStringLiteral("示教第二步：手动把机器人走到正好能抓起刚才那一件的位置，点它——从 PLC 读当前轴位、当前角度"
                       "记成抓取位（夹爪偏多少、转多少都在里面了，不用另外填）。可撤销"));
    auto* pManualGrip =
        tagged(new QPushButton(QStringLiteral("按填的记"), pDetail), QStringLiteral("btnRobotManualGrip"),
               QStringLiteral("PLC 读不到时：把示教器上看到的机器人位姿填进上面三格，点它记成抓取位"));
    connect(pReadGrip, &QPushButton::clicked, this, [this] {
        align::StagePose pose;
        if (!m_ctrl.readRobotPose(pose)) {
            showError(
                QStringLiteral("从 PLC 读不到机器人现在的位姿：查 PLC 连没连上、工位的当前轴位和当前角度地址；"
                               "也可以把示教器上的值填进上面三格，点〔按填的记〕"));
            return;
        }
        QString strErr;
        if (!m_ctrl.teachRobotGrip(pose, strErr)) {
            showError(strErr);
            return;
        }
        Q_EMIT m_ctrl.toast(QStringLiteral("抓取位记好了（X %1、Y %2、θ %3）")
                                .arg(pose.dX, 0, 'f', 3)
                                .arg(pose.dY, 0, 'f', 3)
                                .arg(pose.dT, 0, 'f', 3));
    });
    connect(pManualGrip, &QPushButton::clicked, this, [this, pGripX, pGripY, pGripT] {
        QString strErr;
        if (!m_ctrl.teachRobotGrip({pGripX->value(), pGripY->value(), pGripT->value()}, strErr)) {
            showError(strErr);
            return;
        }
        Q_EMIT m_ctrl.toast(QStringLiteral("抓取位记好了"));
    });
    pDetailLayout->addWidget(pReadGrip, nDetailRow++, 0, 1, 3);
    pDetailLayout->addWidget(pManualGrip, nDetailRow++, 0, 1, 3);
    auto* pTaught = tagged(new QLabel(pDetail), QStringLiteral("robotTaught"),
                           QStringLiteral("当前品种示教到哪一步了、什么时候示教的"));
    pTaught->setWordWrap(true);
    pDetailLayout->addWidget(pTaught, nDetailRow++, 0, 1, 3);
    // 20261128 ZJH ---- 品种参数：对称、偏置、最大移动量
    auto* pSymmetry =
        tagged(new QComboBox(pDetail), QStringLiteral("robotSymmetry"),
               QStringLiteral("件转多少度看起来和原来一样：长方形转 180° 一样（2 重），正方形转 90° 一样（4 重）。"
                              "填对了机器人抓的时候少转（最多转半圈 / 四分之一圈）；有方向的件填“不对称”"));
    pSymmetry->addItem(QStringLiteral("件不对称（转一圈才一样）"), 1);
    pSymmetry->addItem(QStringLiteral("转 180° 一样"), 2);
    pSymmetry->addItem(QStringLiteral("转 120° 一样"), 3);
    pSymmetry->addItem(QStringLiteral("转 90° 一样"), 4);
    pSymmetry->addItem(QStringLiteral("转 60° 一样"), 6);
    pDetailLayout->addWidget(pSymmetry, nDetailRow++, 0, 1, 3);
    const QString strOffTip =
        QStringLiteral("补偿偏置（mm、度，可正可负）：加在每件的抓取位上。抓完以后实物总是偏同一个方向时在这里修");
    pDetailLayout->addWidget(tagged(new QLabel(QStringLiteral("补偿偏置（X、Y 毫米，θ 度）"), pDetail),
                                    QStringLiteral("robotOffLabel"), strOffTip),
                             nDetailRow++, 0, 1, 3);
    pDetailLayout->addWidget(
        numSpin(pDetail, QStringLiteral("robotOffX"), strOffTip, -1000, 1000, QStringLiteral("X ")), nDetailRow, 0);
    pDetailLayout->addWidget(
        numSpin(pDetail, QStringLiteral("robotOffY"), strOffTip, -1000, 1000, QStringLiteral("Y ")), nDetailRow, 1);
    pDetailLayout->addWidget(numSpin(pDetail, QStringLiteral("robotOffT"), strOffTip, -360, 360, QStringLiteral("θ ")),
                             nDetailRow++, 2);
    auto* pMaxMm =
        numSpin(pDetail, QStringLiteral("robotMaxMm"),
                QStringLiteral("一件的抓取位离示教的抓取位最远多少 mm；超了这一件写 NG（不让机器人猛走）。0 = 不限"), 0,
                100000, QStringLiteral("最远 "), QStringLiteral(" mm"));
    pMaxMm->setSpecialValueText(QStringLiteral("最远：不限"));
    auto* pMaxDeg = numSpin(pDetail, QStringLiteral("robotMaxDeg"),
                            QStringLiteral("一件比示教的抓取位最多多转多少度；超了这一件写 NG。0 = 不限"), 0, 360,
                            QStringLiteral("最多转 "), QStringLiteral(" °"));
    pMaxDeg->setSpecialValueText(QStringLiteral("最多转：不限"));
    pDetailLayout->addWidget(pMaxMm, nDetailRow, 0, 1, 2);
    pDetailLayout->addWidget(pMaxDeg, nDetailRow++, 2);
    const auto applyRecipe = [this, pDetail, pSymmetry] {
        const Shot* pShot = m_ctrl.currentShot();
        if (m_bRefreshing || !pShot) {
            return;
        }
        const auto value = [pDetail](const QString& strObj) {
            return pDetail->findChild<QDoubleSpinBox*>(strObj)->value();
        };
        RobotRecipe recipe = m_ctrl.robotRecipe(pShot->nId);
        const RobotRecipe recipeBefore = recipe;
        recipe.nSymmetry = pSymmetry->currentData().toInt();
        recipe.dOffsetX = value(QStringLiteral("robotOffX"));
        recipe.dOffsetY = value(QStringLiteral("robotOffY"));
        recipe.dOffsetT = value(QStringLiteral("robotOffT"));
        recipe.dMaxMoveMm = value(QStringLiteral("robotMaxMm"));
        recipe.dMaxMoveDeg = value(QStringLiteral("robotMaxDeg"));
        QString strErr;
        // 20261128 ZJH 没变不提交；没改成说原因、改回去
        if (!(recipe == recipeBefore) && !m_ctrl.setRobotRecipe(recipe, strErr)) {
            showError(strErr);
            updateRobotBoxValues();
        }
    };
    connect(pSymmetry, &QComboBox::activated, this, applyRecipe);
    for (QDoubleSpinBox* pSpin : pDetail->findChildren<QDoubleSpinBox*>()) {
        // 20261128 ZJH 抓取位那三格只给〔按填的记〕用，改了不提交
        if (pSpin->objectName().startsWith(QStringLiteral("robotOff")) ||
            pSpin->objectName().startsWith(QStringLiteral("robotMax"))) {
            connect(pSpin, &QDoubleSpinBox::valueChanged, this, applyRecipe);
        }
    }
    auto* pPreview = tagged(new QLabel(pDetail), QStringLiteral("robotPreview"),
                            QStringLiteral("钉图上选中的那一件换出来的抓取位：调机时看示教、标定对不对；"
                                           "生产时每拍按当时的图算，写进一图多件结果区"));
    pPreview->setWordWrap(true);
    pDetailLayout->addWidget(pPreview, nDetailRow++, 0, 1, 3);
    auto* pNote = tagged(new QLabel(pDetail), QStringLiteral("robotNote"),
                         QStringLiteral("机器人取料现在还缺什么、PLC 该怎么发"));
    pNote->setWordWrap(true);
    pDetailLayout->addWidget(pNote, nDetailRow++, 0, 1, 3);
    pLayout->addWidget(pDetail, nRow++, 0, 1, 3);
    m_pRightLayout->addWidget(pBox);
}

void SetupView::updateRobotBoxValues() {
    auto* pBox = m_pRightContent->findChild<QWidget*>(QStringLiteral("robotBox"));
    const Shot* pShot = m_ctrl.currentShot();
    if (!pBox || !pShot || !m_ctrl.doc()) {
        return;
    }
    const bool bMulti = pShot->strPieces == QStringLiteral("multi");
    pBox->setVisible(bMulti);
    if (!bMulti) {
        return;
    }
    const bool bWas = m_bRefreshing;  // 20261128 ZJH 下面改控件的值不算用户改的
    m_bRefreshing = true;
    auto* pMode = pBox->findChild<QComboBox*>(QStringLiteral("robotMode"));
    pMode->setCurrentIndex(std::max(0, pMode->findData(pShot->multi.strRobot)));
    const bool bRobot = pShot->multi.isRobot();
    const bool bOnHand = pShot->multi.robotOnHand();
    auto* pDetail = pBox->findChild<QWidget*>(QStringLiteral("robotDetail"));
    pDetail->setVisible(bRobot);
    if (!bRobot) {
        m_bRefreshing = bWas;
        return;
    }
    const RobotRecipe recipe = m_ctrl.robotRecipe(pShot->nId);
    const auto setSpin = [pDetail](const QString& strObj, double dValue) {
        pDetail->findChild<QDoubleSpinBox*>(strObj)->setValue(dValue);
    };
    setSpin(QStringLiteral("robotOffX"), recipe.dOffsetX);
    setSpin(QStringLiteral("robotOffY"), recipe.dOffsetY);
    setSpin(QStringLiteral("robotOffT"), recipe.dOffsetT);
    setSpin(QStringLiteral("robotMaxMm"), recipe.dMaxMoveMm);
    setSpin(QStringLiteral("robotMaxDeg"), recipe.dMaxMoveDeg);
    // 20261128 ZJH 抓取位三格：示教过就显示示教的值（手填改了还没记的不覆盖：只在示教过的值变了时刷）
    if (recipe.bGripTaught) {
        setSpin(QStringLiteral("robotGripX"), recipe.dGripX);
        setSpin(QStringLiteral("robotGripY"), recipe.dGripY);
        setSpin(QStringLiteral("robotGripT"), recipe.dGripT);
    }
    auto* pSymmetry = pDetail->findChild<QComboBox*>(QStringLiteral("robotSymmetry"));
    pSymmetry->setCurrentIndex(std::max(0, pSymmetry->findData(recipe.nSymmetry)));
    // 20261128 ZJH ---- 示教到哪一步
    QString strTaught;
    if (!recipe.bPieceTaught) {
        strTaught = QStringLiteral("示教：还没记那一件（第 ① 步）");
    } else if (!recipe.bGripTaught) {
        strTaught = QStringLiteral("示教：那一件记好了（图里 %1, %2 像素、%3°），还差抓取位（第 ② 步）")
                        .arg(recipe.dPxX, 0, 'f', 1)
                        .arg(recipe.dPxY, 0, 'f', 1)
                        .arg(recipe.dPxAngle, 0, 'f', 2);
    } else {
        strTaught = QStringLiteral("示教过了（%1）：抓取位 X %2、Y %3、θ %4")
                        .arg(recipe.strTaughtTime)
                        .arg(recipe.dGripX, 0, 'f', 3)
                        .arg(recipe.dGripY, 0, 'f', 3)
                        .arg(recipe.dGripT, 0, 'f', 3);
    }
    pDetail->findChild<QLabel*>(QStringLiteral("robotTaught"))->setText(strTaught);
    pDetail->findChild<QPushButton*>(QStringLiteral("btnRobotReadGrip"))->setEnabled(recipe.bPieceTaught);
    pDetail->findChild<QPushButton*>(QStringLiteral("btnRobotManualGrip"))->setEnabled(recipe.bPieceTaught);
    // 20261128 ZJH ---- 钉图上当前件的抓取位
    const ShotResult* pResult = m_ctrl.result();
    const int nPiece = m_ctrl.currentPieceIndex();
    QString strPreview;
    if (!pResult) {
        strPreview = QStringLiteral("抓取位：还没有图，先〔抓一帧〕");
    } else if (!pResult->bRobotGrip) {
        strPreview =
            QStringLiteral("抓取位：这张图换不出来%1")
                .arg(pResult->strReason.isEmpty() ? QString() : QStringLiteral("（%1）").arg(pResult->strReason));
    } else if (nPiece < 0 || nPiece >= pResult->listPieces.size() || !pResult->listPieces[nPiece].poseMm) {
        strPreview = QStringLiteral("抓取位：点图上的一件看它的抓取位");
    } else {
        const PieceResult& piece = pResult->listPieces[nPiece];
        strPreview =
            QStringLiteral("第 %1 件的抓取位：X %2、Y %3、θ %4%5")
                .arg(piece.nIndex)
                .arg(piece.poseMm->dX, 0, 'f', 3)
                .arg(piece.poseMm->dY, 0, 'f', 3)
                .arg(piece.poseMm->dAngleDeg, 0, 'f', 3)
                .arg(piece.eState == PieceState::Ok ? QString() : QStringLiteral("（NG：%1）").arg(piece.strReason));
    }
    pDetail->findChild<QLabel*>(QStringLiteral("robotPreview"))->setText(strPreview);
    // 20261128 ZJH ---- 一句话：现在缺什么
    QStringList listMissing;
    if (pShot->acquire.listCameraIds.size() != 1) {
        listMissing << QStringLiteral("机器人取料只能用一台相机");
    } else {
        const Camera* pCamera = findCamera(m_ctrl.doc()->project, pShot->acquire.listCameraIds.first());
        if (pCamera && !(bOnHand ? pCamera->handEye.isValid() : pCamera->align.isValid())) {
            listMissing << QStringLiteral("给%1做%2（左栏〔标定〕页，PLC 发「对位标定开始」走 13 个点）")
                               .arg(pCamera->strName,
                                    bOnHand ? QStringLiteral("手眼标定") : QStringLiteral("对位标定"));
        }
    }
    if (!recipe.isTaught()) {
        listMissing << QStringLiteral("示教抓取（①、② 两步）");
    }
    const Station* pStation = m_ctrl.currentStation();
    if (pStation && (pStation->plcHandshake.nAxis < 0 || pStation->plcHandshake.nAxisTheta < 0)) {
        listMissing << QStringLiteral("到 PLC 指令清单页给「当前轴位」「当前角度」填地址");
    }
    pDetail->findChild<QLabel*>(QStringLiteral("robotNote"))
        ->setText(
            !listMissing.isEmpty()
                ? QStringLiteral("还差：%1").arg(listMissing.join(QStringLiteral("；")))
                : (bOnHand ? QStringLiteral("PLC 把机器人停到拍照位置、在当前轴位和当前角度写好机器人位姿，发「检测」；"
                                            "结果区每件写抓取位。也可以发「取下一颗」一件一件要")
                           : QStringLiteral("PLC 发「检测」，结果区每件写抓取位（机器人坐标）；"
                                            "也可以发「取下一颗」一件一件要，抓失败发「取失败」")));
    m_bRefreshing = bWas;
}

}  // namespace gw
