// 20261126 ZJH 调机画面的蓝膜部分（docs/09 第 6 节）：
//   拍照位设置里「② 一张图几件」选“阵列（拍角）”时多出的那一块：品种里的行列数、间距、阵列方向，取料顺序、角 4 核对。
//   标定（Mark 模板、九点标定的结果、吸嘴偏移、走位设置）在单独的标定页，见 SetupViewCalib.cpp。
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
    const auto applySetting = [this, pStart, pOrder, pCheck4, pCheckTol, pMaxFind] {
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
    int nLocators = 0;  // 20261126 ZJH 找晶粒的定位工具有几个
    for (const ToolEntry& tool : pShot->listTools) {
        nLocators += tool.strType == QStringLiteral("shape") ? 1 : 0;
    }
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
        listMissing << QStringLiteral("做九点标定（左栏〔标定〕页）");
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

// ================================================================ 图像源面板：像素当量那两格

// 20261126 ZJH 做过九点标定的相机：像素当量那两格标灰（按标定换算，docs/09 第 2 节）
void SetupView::updateCameraMmEnabled() {
    const Camera* pCamera = m_ctrl.doc() ? findCamera(m_ctrl.doc()->project, m_ctrl.currentCameraId()) : nullptr;
    if (!pCamera) {
        return;
    }
    const bool bNine = pCamera->calib.isValid();
    for (const QString& strObj : {QStringLiteral("cameraMmX"), QStringLiteral("cameraMmY")}) {
        if (auto* pMm = m_pRightContent->findChild<QDoubleSpinBox*>(strObj)) {
            pMm->setEnabled(!bNine);
            pMm->setToolTip(
                bNine ? QStringLiteral("已做九点标定，按标定换算（像素当量不用了）；标定在左栏〔标定〕页")
                      : QStringLiteral("这台相机 %1 方向一个像素多少毫米；0 = 没填。"
                                       "有标定板的话到左栏〔标定〕页标")
                            .arg(strObj.endsWith(QLatin1Char('X')) ? QStringLiteral("X") : QStringLiteral("Y")));
        }
    }
}

}  // namespace gw
