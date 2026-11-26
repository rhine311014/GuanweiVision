// 20261126 ZJH 调机画面的蓝膜部分（docs/09 第 6 节）：
//   拍照位设置里「② 一张图几件」选“阵列（拍角）”时多出的那一块：品种里的行列数、间距、阵列方向，取料顺序、角 4 核对、
//   标定 Mark 用哪个工具；
//   图像源的「标定」页：九点标定的结果（每点目标、实到、残差，整体 RMS，标定时间）、吸嘴偏移、走位设置。
// 改了就生效并落盘（硬规则 2），每个控件有悬停说明（硬规则 12）。
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

#include "AppController.h"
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

}  // namespace

// ================================================================ 拍照位设置：阵列（拍角）

void SetupView::buildArrayBox() {
    auto* pBox = tagged(new QWidget(m_pRightContent), QStringLiteral("arrayBox"), QString());
    auto* pLayout = new QGridLayout(pBox);
    pLayout->setContentsMargins(0, 0, 0, 0);
    int nRow = 0;  // 20261126 ZJH 下一行放在第几行
    // 20261126 ZJH ---- 品种里的：行列数、标称间距、容差、阵列方向（尺寸参数归品种，硬规则 6）
    auto* pSizeTitle =
        tagged(new QLabel(QStringLiteral("阵列（跟当前品种走）"), pBox), QStringLiteral("arraySizeTitle"),
               QStringLiteral("蓝膜上的晶粒排成几行几列、相邻两行两列隔多远；换品种这些跟着换"));
    pLayout->addWidget(pSizeTitle, nRow++, 0, 1, 2);
    auto* pRows = tagged(new QSpinBox(pBox), QStringLiteral("arrayRows"),
                         QStringLiteral("阵列有几行（1 ~ 1000）；填错了拍完角核对行距会报出来"));
    auto* pCols = tagged(new QSpinBox(pBox), QStringLiteral("arrayCols"),
                         QStringLiteral("阵列有几列（1 ~ 1000）；填错了拍完角核对列距会报出来"));
    for (QSpinBox* pSpin : {pRows, pCols}) {
        pSpin->setRange(0, 1000);
        pSpin->setSpecialValueText(pSpin == pRows ? QStringLiteral("行数：没填") : QStringLiteral("列数：没填"));
        pSpin->setKeyboardTracking(false);
    }
    pRows->setSuffix(QStringLiteral(" 行"));
    pCols->setSuffix(QStringLiteral(" 列"));
    pLayout->addWidget(pRows, nRow, 0);
    pLayout->addWidget(pCols, nRow++, 1);
    auto* pPitchRow = mmSpin(pBox, QStringLiteral("arrayPitchRow"),
                             QStringLiteral("标称行距：相邻两行晶粒中心隔多远（mm）；只有 1 行不用填"), 0, 1000);
    auto* pPitchCol = mmSpin(pBox, QStringLiteral("arrayPitchCol"),
                             QStringLiteral("标称列距：相邻两列晶粒中心隔多远（mm）；只有 1 列不用填"), 0, 1000);
    pPitchRow->setPrefix(QStringLiteral("行距 "));
    pPitchCol->setPrefix(QStringLiteral("列距 "));
    pLayout->addWidget(pPitchRow, nRow, 0);
    pLayout->addWidget(pPitchCol, nRow++, 1);
    auto* pTol =
        tagged(new QDoubleSpinBox(pBox), QStringLiteral("arrayTol"),
               QStringLiteral("间距容差：拍完角算出来的实际行距、列距和标称差超过这么多就不给取（多半是行列数填错"
                              "或者角找错了一颗）；缺省 ±10%"));
    pTol->setRange(0, 100);
    pTol->setDecimals(1);
    pTol->setPrefix(QStringLiteral("间距容差 ±"));
    pTol->setSuffix(QStringLiteral(" %"));
    pTol->setKeyboardTracking(false);
    pLayout->addWidget(pTol, nRow++, 0, 1, 2);
    auto* pOrigin = tagged(new QComboBox(pBox), QStringLiteral("arrayOrigin"),
                           QStringLiteral("第 1 行第 1 列那颗在阵列的哪个角，按机台 X 向右、Y 向上看；"
                                          "拍角时角 1 就拍这个角"));
    pOrigin->addItem(QStringLiteral("第 1 行第 1 列在左上"), QStringLiteral("ul"));
    pOrigin->addItem(QStringLiteral("第 1 行第 1 列在右上"), QStringLiteral("ur"));
    pOrigin->addItem(QStringLiteral("第 1 行第 1 列在左下"), QStringLiteral("ll"));
    pOrigin->addItem(QStringLiteral("第 1 行第 1 列在右下"), QStringLiteral("lr"));
    auto* pAlong = tagged(new QComboBox(pBox), QStringLiteral("arrayAlong"),
                          QStringLiteral("一行晶粒沿机台哪个轴排：沿 X（列号沿 X 变）还是沿 Y"));
    pAlong->addItem(QStringLiteral("一行沿 X 排"), true);
    pAlong->addItem(QStringLiteral("一行沿 Y 排"), false);
    pLayout->addWidget(pOrigin, nRow, 0);
    pLayout->addWidget(pAlong, nRow++, 1);
    const auto applyRecipe = [this, pRows, pCols, pPitchRow, pPitchCol, pTol, pOrigin, pAlong] {
        const Shot* pShot = m_ctrl.currentShot();
        // 20261126 ZJH 刷新中改的值不算
        if (m_bRefreshing || !pShot) {
            return;
        }
        ArrayRecipe recipe = m_ctrl.arrayRecipe(pShot->nId);
        const ArrayRecipe recipeBefore = recipe;
        recipe.nRows = pRows->value();
        recipe.nCols = pCols->value();
        recipe.dPitchRow = pPitchRow->value();
        recipe.dPitchCol = pPitchCol->value();
        recipe.dTolPct = pTol->value();
        recipe.strOrigin = pOrigin->currentData().toString();
        recipe.bRowsAlongX = pAlong->currentData().toBool();
        QString strErr;
        // 20261126 ZJH 没变不提交；没改成说原因、改回去
        if (!(recipe == recipeBefore) && !m_ctrl.setArrayRecipe(recipe, strErr)) {
            showError(strErr);
            updateArrayBoxValues();
        }
    };
    connect(pRows, &QSpinBox::valueChanged, this, applyRecipe);
    connect(pCols, &QSpinBox::valueChanged, this, applyRecipe);
    connect(pPitchRow, &QDoubleSpinBox::valueChanged, this, applyRecipe);
    connect(pPitchCol, &QDoubleSpinBox::valueChanged, this, applyRecipe);
    connect(pTol, &QDoubleSpinBox::valueChanged, this, applyRecipe);
    connect(pOrigin, &QComboBox::activated, this, applyRecipe);
    connect(pAlong, &QComboBox::activated, this, applyRecipe);
    // 20261126 ZJH ---- 拍照位里的：取料顺序、角 4 核对、一张图最多找几颗、标定 Mark 的工具
    auto* pPickTitle = tagged(new QLabel(QStringLiteral("取料和核对"), pBox), QStringLiteral("arrayPickTitle"),
                              QStringLiteral("PLC 问「取下一颗」时按什么顺序给；拍完角怎么核对"));
    pLayout->addWidget(pPickTitle, nRow++, 0, 1, 2);
    auto* pStart = tagged(new QComboBox(pBox), QStringLiteral("arrayStart"),
                          QStringLiteral("取料从哪个角起（角号和拍角一样：角 1 第 1 行第 1 列、角 2 第 1 行最后一列、"
                                         "角 3 最后一行第 1 列、角 4 最后一行最后一列）"));
    for (int nCorner = 1; nCorner <= 4; ++nCorner) {
        pStart->addItem(QStringLiteral("从角 %1 起取").arg(nCorner), nCorner);
    }
    auto* pOrder =
        tagged(new QComboBox(pBox), QStringLiteral("arrayOrder"),
               QStringLiteral("按行蛇形：先行后列 = 一行取完换下一行、下一行反着走；先列后行 = 一列取完换下一列"));
    pOrder->addItem(QStringLiteral("先行后列"), true);
    pOrder->addItem(QStringLiteral("先列后行"), false);
    pLayout->addWidget(pStart, nRow, 0);
    pLayout->addWidget(pOrder, nRow++, 1);
    auto* pCheck4 =
        tagged(new QCheckBox(QStringLiteral("拍第 4 个角核对"), pBox), QStringLiteral("arrayCheck4"),
               QStringLiteral("三个角定出阵列后再拍第 4 个角：实测和推算差得多（扩膜不均）就不给取，等人看；"
                              "嫌慢可以关（只有 1 行或 1 列时不拍）"));
    auto* pCheckTol =
        mmSpin(pBox, QStringLiteral("arrayCheckTol"),
               QStringLiteral("第 4 个角实测和推算最多差多少；0 = 自动，取行距、列距里小的那个的 1/4"), 0, 100);
    pCheckTol->setPrefix(QStringLiteral("容差 "));
    pCheckTol->setSpecialValueText(QStringLiteral("容差：自动"));
    pLayout->addWidget(pCheck4, nRow, 0);
    pLayout->addWidget(pCheckTol, nRow++, 1);
    auto* pMaxFind = tagged(new QSpinBox(pBox), QStringLiteral("arrayMaxFind"),
                            QStringLiteral("一张角上的图里最多找几颗晶粒（1 ~ 100）；视野里的晶粒比这多时调大"));
    pMaxFind->setRange(1, 100);
    pMaxFind->setPrefix(QStringLiteral("一张图最多找 "));
    pMaxFind->setSuffix(QStringLiteral(" 颗"));
    pMaxFind->setKeyboardTracking(false);
    pLayout->addWidget(pMaxFind, nRow++, 0, 1, 2);
    auto* pCalibTool = tagged(
        new QComboBox(pBox), QStringLiteral("arrayCalibTool"),
        QStringLiteral("九点标定时拿哪个工具找标定 Mark：在工具列表里再加一个「轮廓匹配」，在 Mark 上训练（全图找），"
                       "在这里选它。PLC 发「标定开始」「走位完成」时带这个拍照位的拍照号"));
    pLayout->addWidget(pCalibTool, nRow++, 0, 1, 2);
    const auto applySetting = [this, pStart, pOrder, pCheck4, pCheckTol, pMaxFind, pCalibTool] {
        const Shot* pShot = m_ctrl.currentShot();
        if (m_bRefreshing || !pShot) {
            return;
        }
        ArraySetting setting = pShot->array;
        setting.nStartCorner = pStart->currentData().toInt();
        setting.bRowFirst = pOrder->currentData().toBool();
        setting.bCheckCorner4 = pCheck4->isChecked();
        setting.dCheckTolMm = pCheckTol->value();
        setting.nMaxFind = pMaxFind->value();
        setting.nCalibToolId = pCalibTool->currentData().toInt();
        QString strErr;
        if (!(setting == pShot->array) && !m_ctrl.setShotArray(setting, strErr)) {
            showError(strErr);
            updateArrayBoxValues();
        }
    };
    connect(pStart, &QComboBox::activated, this, applySetting);
    connect(pOrder, &QComboBox::activated, this, applySetting);
    connect(pCheck4, &QCheckBox::toggled, this, applySetting);
    connect(pCheckTol, &QDoubleSpinBox::valueChanged, this, applySetting);
    connect(pMaxFind, &QSpinBox::valueChanged, this, applySetting);
    connect(pCalibTool, &QComboBox::activated, this, applySetting);
    auto* pNote =
        tagged(new QLabel(pBox), QStringLiteral("arrayNote"), QStringLiteral("阵列（拍角）现在缺什么、PLC 该怎么发"));
    pNote->setWordWrap(true);
    pLayout->addWidget(pNote, nRow++, 0, 1, 2);
    m_pRightLayout->addWidget(pBox);
}

void SetupView::updateArrayBoxValues() {
    auto* pBox = m_pRightContent->findChild<QWidget*>(QStringLiteral("arrayBox"));
    const Shot* pShot = m_ctrl.currentShot();
    if (!pBox || !pShot || !m_ctrl.doc()) {
        return;
    }
    const bool bArray = pShot->strPieces == QStringLiteral("array");
    pBox->setVisible(bArray);
    if (!bArray) {
        return;
    }
    const bool bWas = m_bRefreshing;  // 20261126 ZJH 下面改控件的值不算用户改的
    m_bRefreshing = true;
    const ArrayRecipe recipe = m_ctrl.arrayRecipe(pShot->nId);
    const ArraySetting& setting = pShot->array;
    pBox->findChild<QSpinBox*>(QStringLiteral("arrayRows"))->setValue(recipe.nRows);
    pBox->findChild<QSpinBox*>(QStringLiteral("arrayCols"))->setValue(recipe.nCols);
    pBox->findChild<QDoubleSpinBox*>(QStringLiteral("arrayPitchRow"))->setValue(recipe.dPitchRow);
    pBox->findChild<QDoubleSpinBox*>(QStringLiteral("arrayPitchCol"))->setValue(recipe.dPitchCol);
    pBox->findChild<QDoubleSpinBox*>(QStringLiteral("arrayTol"))->setValue(recipe.dTolPct);
    auto* pOrigin = pBox->findChild<QComboBox*>(QStringLiteral("arrayOrigin"));
    pOrigin->setCurrentIndex(std::max(0, pOrigin->findData(recipe.strOrigin)));
    pBox->findChild<QComboBox*>(QStringLiteral("arrayAlong"))->setCurrentIndex(recipe.bRowsAlongX ? 0 : 1);
    auto* pStart = pBox->findChild<QComboBox*>(QStringLiteral("arrayStart"));
    pStart->setCurrentIndex(std::max(0, pStart->findData(setting.nStartCorner)));
    pBox->findChild<QComboBox*>(QStringLiteral("arrayOrder"))->setCurrentIndex(setting.bRowFirst ? 0 : 1);
    pBox->findChild<QCheckBox*>(QStringLiteral("arrayCheck4"))->setChecked(setting.bCheckCorner4);
    auto* pCheckTol = pBox->findChild<QDoubleSpinBox*>(QStringLiteral("arrayCheckTol"));
    pCheckTol->setValue(setting.dCheckTolMm);
    pCheckTol->setEnabled(setting.bCheckCorner4);
    pBox->findChild<QSpinBox*>(QStringLiteral("arrayMaxFind"))->setValue(setting.nMaxFind);
    // 20261126 ZJH 标定 Mark 的工具：列这个拍照位里的轮廓匹配（工具增删了跟着变）
    auto* pCalibTool = pBox->findChild<QComboBox*>(QStringLiteral("arrayCalibTool"));
    pCalibTool->clear();
    pCalibTool->addItem(QStringLiteral("标定 Mark 的工具：还没指定"), 0);
    int nLocators = 0;  // 20261126 ZJH 找晶粒的定位工具有几个（标定 Mark 的那个不算）
    for (int i = 0; i < pShot->listTools.size(); ++i) {
        const ToolEntry& tool = pShot->listTools[i];
        if (tool.strType != QStringLiteral("shape")) {
            continue;
        }
        pCalibTool->addItem(QStringLiteral("标定 Mark 用：%1 %2").arg(i + 1).arg(tool.strName), tool.nId);
        nLocators += tool.nId != setting.nCalibToolId ? 1 : 0;
    }
    pCalibTool->setCurrentIndex(std::max(0, pCalibTool->findData(setting.nCalibToolId)));
    // 20261126 ZJH 一句话：现在缺什么
    QStringList listMissing;
    if (nLocators == 0) {
        listMissing << QStringLiteral("加一个「轮廓匹配」在一颗晶粒上训练");
    }
    if (!recipe.isSet()) {
        listMissing << QStringLiteral("填行数、列数、行距、列距");
    }
    const Camera* pCamera = pShot->acquire.listCameraIds.isEmpty()
                                ? nullptr
                                : findCamera(m_ctrl.doc()->project, pShot->acquire.listCameraIds.first());
    if (!pCamera || !pCamera->calib.isValid()) {
        listMissing << QStringLiteral("做九点标定（图像源的「标定」页）");
    }
    const Station* pStation = m_ctrl.currentStation();
    if (pStation && pStation->plcHandshake.nAxis < 0) {
        listMissing << QStringLiteral("到 PLC 指令清单页给「当前轴位」填地址");
    }
    const QList<int> listCorners = recipe.isSet() ? bluefilm::cornersNeeded(recipe, setting) : QList<int>();
    QStringList listCornerText;
    for (const int nCorner : listCorners) {
        listCornerText << QString::number(nCorner);
    }
    pBox->findChild<QLabel*>(QStringLiteral("arrayNote"))
        ->setText(!listMissing.isEmpty()
                      ? QStringLiteral("还差：%1").arg(listMissing.join(QStringLiteral("；")))
                      : QStringLiteral("每片 PLC 带着相机依次拍角 %1（先拍角 1），拍全了软件定出 %2 × %3 颗的吸嘴轴位；"
                                       "之后 PLC 每次发「取下一颗」。钉图上方选“这是角几”能看挑的是哪一颗")
                            .arg(listCornerText.join(QStringLiteral("、")))
                            .arg(recipe.nRows)
                            .arg(recipe.nCols));
    m_bRefreshing = bWas;
}

// ================================================================ 图像源的「标定」页

void SetupView::buildCalibPage(QVBoxLayout* pLayout) {
    QWidget* pPage = pLayout->parentWidget();
    auto* pState = tagged(new QLabel(pPage), QStringLiteral("calibState"),
                          QStringLiteral("这台相机做没做过九点标定、什么时候做的、整体残差和比例"));
    pState->setWordWrap(true);
    pLayout->addWidget(pState);
    auto* pNote = tagged(new QLabel(pPage), QStringLiteral("calibNote"),
                         QStringLiteral("PLC 触发的标定走到第几点了，或者上一次的结果、失败原因"));
    pNote->setWordWrap(true);
    pLayout->addWidget(pNote);
    // 20261126 ZJH 每一点：目标、实到、残差
    auto* pTable =
        tagged(new QTableWidget(0, 4, pPage), QStringLiteral("calibTable"),
               QStringLiteral("九个点各自让 PLC 走到哪（目标）、实际走到哪（实到）、拟合后差多少像素（残差）"));
    pTable->setHorizontalHeaderLabels(
        {QStringLiteral("点"), QStringLiteral("目标 X, Y"), QStringLiteral("实到 X, Y"), QStringLiteral("残差")});
    pTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    pTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    pTable->verticalHeader()->setVisible(false);
    pTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    pTable->setMinimumHeight(120);
    pLayout->addWidget(pTable, 1);
    // 20261126 ZJH 吸嘴偏移（手填）
    auto* pGrid = new QGridLayout();
    const QString strNozzleTip = QStringLiteral(
        "吸嘴中心相对相机视野中心的位置（mm，机台 X 向右、Y 向上）：吸嘴在视野中心右边 X 为正、上边 Y 为正。"
        "填错了整片一起偏，用已知尺寸的标准件核一下");
    pGrid->addWidget(tagged(new QLabel(QStringLiteral("吸嘴偏移"), pPage), QStringLiteral("nozzleLabel"), strNozzleTip),
                     0, 0);
    auto* pNozzleX = mmSpin(pPage, QStringLiteral("nozzleX"), strNozzleTip, -10000, 10000);
    auto* pNozzleY = mmSpin(pPage, QStringLiteral("nozzleY"), strNozzleTip, -10000, 10000);
    pNozzleX->setPrefix(QStringLiteral("X "));
    pNozzleY->setPrefix(QStringLiteral("Y "));
    pGrid->addWidget(pNozzleX, 0, 1);
    pGrid->addWidget(pNozzleY, 0, 2);
    // 20261126 ZJH 走位设置：步长、到位容差、残差上限
    pGrid->addWidget(tagged(new QLabel(QStringLiteral("标定走位"), pPage), QStringLiteral("calibSetLabel"),
                            QStringLiteral("九点标定时软件让 PLC 走的步长、PLC 走到位的容差、拟合残差的上限")),
                     1, 0);
    auto* pStep = mmSpin(pPage, QStringLiteral("calibStep"),
                         QStringLiteral("九点的步长：以标定开始时的位置为中心，上下左右各走这么远（缺省 2 mm）；"
                                        "走到最边上的点时 Mark 要还在视野里"),
                         0.001, 1000);
    pStep->setPrefix(QStringLiteral("步长 "));
    auto* pTolPos = mmSpin(
        pPage, QStringLiteral("calibTol"),
        QStringLiteral("到位容差：PLC 报的实到轴位和目标差超过这么多，标定中止、回 −5（缺省 0.01 mm）"), 0.0001, 10);
    pTolPos->setPrefix(QStringLiteral("到位 ±"));
    auto* pMaxRes =
        tagged(new QDoubleSpinBox(pPage), QStringLiteral("calibMaxRes"),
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
    pLayout->addLayout(pGrid);
    const auto applyCamera = [this, pNozzleX, pNozzleY, pStep, pTolPos, pMaxRes] {
        const int nCameraId = m_ctrl.currentCameraId();
        const Camera* pCamera = m_ctrl.doc() ? findCamera(m_ctrl.doc()->project, nCameraId) : nullptr;
        // 20261126 ZJH 刷新中改的值、没变：不算
        if (m_bRefreshing || !pCamera ||
            (pCamera->dNozzleX == pNozzleX->value() && pCamera->dNozzleY == pNozzleY->value() &&
             pCamera->dCalibStepMm == pStep->value() && pCamera->dCalibTolMm == pTolPos->value() &&
             pCamera->dCalibMaxResPx == pMaxRes->value())) {
            return;
        }
        QString strErr;
        if (!m_ctrl.setCameraFilm(nCameraId, pNozzleX->value(), pNozzleY->value(), pStep->value(), pTolPos->value(),
                                  pMaxRes->value(), strErr)) {
            showError(strErr);
            updateCalibPageValues();
        }
    };
    for (QDoubleSpinBox* pSpin : {pNozzleX, pNozzleY, pStep, pTolPos, pMaxRes}) {
        connect(pSpin, &QDoubleSpinBox::valueChanged, this, applyCamera);
    }
    auto* pClear =
        tagged(new QPushButton(QStringLiteral("清掉九点标定"), pPage), QStringLiteral("btnClearCalib"),
               QStringLiteral("把这台相机的九点标定清掉，回到按像素当量换算（可撤销）；阵列拍照位没有标定不能生产"));
    connect(pClear, &QPushButton::clicked, this, [this] {
        QString strErr;
        if (!m_ctrl.clearCameraCalib(m_ctrl.currentCameraId(), strErr)) {
            showError(strErr);
        }
    });
    pLayout->addWidget(pClear);
    auto* pHow =
        tagged(new QLabel(QStringLiteral("怎么标：阵列拍照位里加一个「轮廓匹配」在标定 Mark 上训练，拍照位设置里选它；"
                                         "PLC 把 Mark 走到视野中间、写好当前轴位，发「标定开始」（参数 1 = 拍照号），"
                                         "之后照回复的坐标走、每到一点发「走位完成」，走完九个点自动算好存进方案"),
                          pPage),
               QStringLiteral("calibHow"), QStringLiteral("九点标定由 PLC 触发走位，软件上不用点开始"));
    pHow->setWordWrap(true);
    pLayout->addWidget(pHow);
}

void SetupView::updateCalibPageValues() {
    auto* pState = m_pRightContent->findChild<QLabel*>(QStringLiteral("calibState"));
    const int nCameraId = m_ctrl.currentCameraId();
    const Camera* pCamera = m_ctrl.doc() ? findCamera(m_ctrl.doc()->project, nCameraId) : nullptr;
    if (!pState || !pCamera) {
        return;
    }
    const bool bWas = m_bRefreshing;
    m_bRefreshing = true;
    const CameraCalib& calib = pCamera->calib;
    if (calib.isValid()) {
        const auto [dScaleX, dScaleY] = bluefilm::calibScale(calib);
        pState->setText(QStringLiteral("已做九点标定：%1，整体 RMS %2 像素；每像素 X %3、Y %4 mm（图 %5 × %6）")
                            .arg(calib.strTime)
                            .arg(calib.dRmsPx, 0, 'f', 3)
                            .arg(dScaleX, 0, 'f', 6)
                            .arg(dScaleY, 0, 'f', 6)
                            .arg(calib.nImageWidth)
                            .arg(calib.nImageHeight));
    } else {
        pState->setText(QStringLiteral("还没做九点标定：这台相机按像素当量换算；阵列（拍角）拍照位要标定了才能生产"));
    }
    if (auto* pNote = m_pRightContent->findChild<QLabel*>(QStringLiteral("calibNote"))) {
        const QString strNote = m_ctrl.calibNote(nCameraId);
        pNote->setText(strNote);
        pNote->setVisible(!strNote.isEmpty());
    }
    if (auto* pTable = m_pRightContent->findChild<QTableWidget*>(QStringLiteral("calibTable"))) {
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
    }
    const auto setSpin = [this](const QString& strObj, double dValue) {
        if (auto* pSpin = m_pRightContent->findChild<QDoubleSpinBox*>(strObj)) {
            pSpin->setValue(dValue);
        }
    };
    setSpin(QStringLiteral("nozzleX"), pCamera->dNozzleX);
    setSpin(QStringLiteral("nozzleY"), pCamera->dNozzleY);
    setSpin(QStringLiteral("calibStep"), pCamera->dCalibStepMm);
    setSpin(QStringLiteral("calibTol"), pCamera->dCalibTolMm);
    setSpin(QStringLiteral("calibMaxRes"), pCamera->dCalibMaxResPx);
    if (auto* pClear = m_pRightContent->findChild<QPushButton*>(QStringLiteral("btnClearCalib"))) {
        pClear->setEnabled(calib.isValid());
    }
    // 20261126 ZJH 做过九点标定：像素当量那两格标灰（按标定换算，docs/09 第 2 节）
    for (const QString& strObj : {QStringLiteral("cameraMmX"), QStringLiteral("cameraMmY")}) {
        if (auto* pMm = m_pRightContent->findChild<QDoubleSpinBox*>(strObj)) {
            pMm->setEnabled(!calib.isValid());
            pMm->setToolTip(calib.isValid() ? QStringLiteral("已做九点标定，按标定换算（像素当量不用了）")
                                            : QStringLiteral("这台相机 %1 方向一个像素多少毫米；0 = 没填")
                                                  .arg(strObj.endsWith(QLatin1Char('X')) ? QStringLiteral("X")
                                                                                         : QStringLiteral("Y")));
        }
    }
    m_bRefreshing = bWas;
}

}  // namespace gw
