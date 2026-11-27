// 20261126 ZJH 调机画面的工具库（按分类的一整栏）：每个进工具库的工具都在自己那一类里、带图标和悬停说明；
// 读码、字符识别都露出来；点一下加到拍照位；鼠标停上去栏底说它是干什么的；分类能收起、整栏能收成窄边；
// 设了 GW_UI_SHOTS 时截调机画面
#include <QtTest>

#include <QAbstractButton>
#include <QComboBox>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <algorithm>
#include <cmath>

#include "AppController.h"
#include "ImageCanvas.h"
#include "MainWindow.h"
#include "SetupView.h"
#include "Theme.h"
#include "ToolLibrary.h"
#include "gw/acq/ImageFile.h"
#include "gw/core/FakePlc.h"
#include "gw/tools/Builtin.h"

using namespace gw;

class TstUiToolbox : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_tmp;  // 20261126 ZJH 数据根
    std::unique_ptr<AppController> m_pCtrl;
    std::unique_ptr<MainWindow> m_pWindow;

    // 20261126 ZJH 找控件
    template <typename W = QWidget>
    W* find(const QString& strName) {
        return m_pWindow->findChild<W*>(strName);
    }

    // 20261126 ZJH 点一个按钮
    void click(const QString& strName) {
        QAbstractButton* pButton = find<QAbstractButton>(strName);
        QVERIFY2(pButton, qPrintable(QStringLiteral("找不到按钮 %1").arg(strName)));
        QVERIFY2(pButton->isVisible() && pButton->isEnabled(), qPrintable(strName));
        QTest::mouseClick(pButton, Qt::LeftButton);
        QCoreApplication::processEvents();
    }

    // 20261126 ZJH 下拉框选存的值是 strData 的那一项
    void choose(const QString& strName, const QString& strData) {
        auto* pCombo = find<QComboBox>(strName);
        QVERIFY2(pCombo, qPrintable(strName));
        const int nIndex = pCombo->findData(strData);
        QVERIFY2(nIndex >= 0, qPrintable(strName + QStringLiteral(" 里没有 ") + strData));
        pCombo->setCurrentIndex(nIndex);
        Q_EMIT pCombo->activated(nIndex);
        QCoreApplication::processEvents();
    }

    // 20261126 ZJH 某工具在钉图上某一项的值；没跑、没这一项返回 NaN
    double itemOf(int nToolId, const char* pKey) {
        const ToolRun* pRun = m_pCtrl->toolRun(nToolId);
        for (const ItemValue& item : pRun ? pRun->result.listItems : QList<ItemValue>()) {
            if (item.strKey == QLatin1String(pKey) && item.bValid) {
                return item.dValue;
            }
        }
        return std::nan("");
    }

    // 20261126 ZJH 在画布上从 ptFrom 拖到 ptTo（图像坐标）
    void drag(const QPointF& ptFrom, const QPointF& ptTo) {
        auto* pCanvas = find<ImageCanvas>("canvas");
        const QPoint ptA = pCanvas->toWidget(ptFrom).toPoint();
        const QPoint ptB = pCanvas->toWidget(ptTo).toPoint();
        QTest::mousePress(pCanvas, Qt::LeftButton, {}, ptA);
        QTest::mouseMove(pCanvas, (ptA + ptB) / 2);
        QTest::mouseMove(pCanvas, ptB);
        QTest::mouseRelease(pCanvas, Qt::LeftButton, {}, ptB);
        QCoreApplication::processEvents();
    }

    // 20261126 ZJH 设了 GW_UI_SHOTS 时截一张整窗口图
    void shot(const QString& strName) {
        const QString strDir = qEnvironmentVariable("GW_UI_SHOTS");
        if (strDir.isEmpty()) {
            return;
        }
        QDir().mkpath(strDir);
        m_pWindow->grab().save(QStringLiteral("%1/%2.png").arg(strDir, strName));
    }

private Q_SLOTS:
    void initTestCase() {
        QVERIFY(m_tmp.isValid());
        applyTheme(*qApp);
        FakePlc::instance().clear();
        m_pCtrl = std::make_unique<AppController>(m_tmp.filePath("data"));
        m_pWindow = std::make_unique<MainWindow>(*m_pCtrl);
        m_pWindow->resize(1920, 1040);
        m_pWindow->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_pWindow.get()));
        QString strErr;
        QVERIFY2(m_pCtrl->newProject("工具库", "φ8 小件", {{"工位1", 1}}, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
    }

    // 20261126 ZJH 分类和内容：进工具库的工具一个不少，各在自己那一类里；标题上写着个数；图标、悬停说明都有；
    // 可用的能点、不可用的标灰
    void categories() {
        auto* pLibrary = find<ToolLibrary>("toolLibrary");
        QVERIFY(pLibrary);
        QVERIFY(pLibrary->isVisible());
        QCOMPARE(pLibrary->categories(),
                 (QStringList{QStringLiteral("采集"), QStringLiteral("图像处理"), QStringLiteral("定位"),
                              QStringLiteral("测量"), QStringLiteral("检测"), QStringLiteral("识别"),
                              QStringLiteral("深度学习"), QStringLiteral("判定与输出")}));
        QHash<QString, int> mapCount;  // 20261126 ZJH 每一类该有几个
        for (const ToolTypeInfo& info : m_pCtrl->registry().all()) {
            if (!info.bInLibrary) {
                continue;
            }
            QVERIFY2(!info.strCategory.isEmpty(), qPrintable(info.strType + QStringLiteral(" 没标分类")));
            ++mapCount[info.strCategory];
            auto* pButton = find<QPushButton>(QStringLiteral("lib_%1").arg(info.strType));
            QVERIFY2(pButton, qPrintable(info.strType));
            QVERIFY2(pButton->isVisible(), qPrintable(info.strType));
            QCOMPARE(pButton->text(), info.strName);
            QCOMPARE(pButton->toolTip(), info.strTip);
            QVERIFY2(!pButton->icon().isNull(), qPrintable(info.strType));
            QCOMPARE(pButton->isEnabled(), info.bAvailable);
            // 20261126 ZJH 按钮在自己那一类的标题下面、下一类的标题上面
            auto* pHeader = find<QPushButton>(QStringLiteral("libcat_%1").arg(info.strCategory));
            QVERIFY2(pHeader, qPrintable(info.strCategory));
            QVERIFY(pButton->mapTo(pLibrary, QPoint(0, 0)).y() > pHeader->mapTo(pLibrary, QPoint(0, 0)).y());
        }
        QCOMPARE(mapCount.size(), pLibrary->categories().size());
        for (const QString& strCategory : pLibrary->categories()) {
            auto* pHeader = find<QPushButton>(QStringLiteral("libcat_%1").arg(strCategory));
            QVERIFY2(pHeader->text().contains(QStringLiteral("%1（%2）").arg(strCategory).arg(mapCount[strCategory])),
                     qPrintable(pHeader->text()));
            QVERIFY(!pHeader->toolTip().isEmpty());
        }
        QVERIFY(!find<QPushButton>("libFold")->toolTip().isEmpty());
        // 20261126 ZJH 测试用的假工具不在工具库里
        QVERIFY(!find<QPushButton>("lib_fake"));
    }

    // 20261126 ZJH 读码、字符识别都在「识别」里露出来；带 HALCON 且本机能用时可点
    void codeAndOcrShown() {
        for (const char* pType : {"code", "ocr"}) {
            const ToolTypeInfo* pInfo = m_pCtrl->registry().find(QLatin1String(pType));
            QVERIFY2(pInfo, pType);
            QCOMPARE(pInfo->strCategory, QStringLiteral("识别"));
            auto* pButton = find<QPushButton>(QStringLiteral("lib_%1").arg(QLatin1String(pType)));
            QVERIFY2(pButton && pButton->isVisible(), pType);
            QString strWhy;
            if (toolsHaveHalcon() && halconRuntimeOk(strWhy)) {
                QVERIFY2(pButton->isEnabled(), pType);
            }
        }
    }

    // 20261126 ZJH 点一下：插到选中工具后面并选中它（和以前一样一次点击）
    void clickAdds() {
        m_pCtrl->selectTool(m_pCtrl->currentShot()->listTools[0].nId);
        const qsizetype nBefore = m_pCtrl->currentShot()->listTools.size();
        click("lib_distance");
        QCOMPARE(m_pCtrl->currentShot()->listTools.size(), nBefore + 1);
        QCOMPARE(m_pCtrl->currentTool()->strType, QStringLiteral("distance"));
        QCOMPARE(m_pCtrl->currentShot()->listTools[1].strType, QStringLiteral("distance"));
        QVERIFY(m_pCtrl->undo());
        QCOMPARE(m_pCtrl->currentShot()->listTools.size(), nBefore);
        QCoreApplication::processEvents();
    }

    // 20261126 ZJH 鼠标停在工具上：栏底说明换成它的名字和说明；移开换回提示
    void hoverDescription() {
        auto* pDesc = find<QLabel>("libDesc");
        QVERIFY(pDesc);
        const QString strIdle = pDesc->text();
        auto* pButton = find<QPushButton>("lib_judge");
        QEvent eventEnter(QEvent::Enter);
        QCoreApplication::sendEvent(pButton, &eventEnter);
        QVERIFY2(pDesc->text().contains(QStringLiteral("判定")), qPrintable(pDesc->text()));
        QVERIFY2(pDesc->text().contains(QStringLiteral("定上下限")), qPrintable(pDesc->text()));
        shot(QStringLiteral("toolbox_hover"));
        QEvent eventLeave(QEvent::Leave);
        QCoreApplication::sendEvent(pButton, &eventLeave);
        QCOMPARE(pDesc->text(), strIdle);
    }

    // 20261126 ZJH 分类点标题收起：这一类的工具看不见，别的类不动；再点展开
    void foldCategory() {
        auto* pLibrary = find<ToolLibrary>("toolLibrary");
        click(QStringLiteral("libcat_测量"));
        QVERIFY(pLibrary->categoryFolded(QStringLiteral("测量")));
        QVERIFY(!find<QPushButton>("lib_caliper")->isVisible());
        QVERIFY(find<QPushButton>("lib_blob")->isVisible());
        QVERIFY(find<QPushButton>(QStringLiteral("libcat_测量"))->text().startsWith(QStringLiteral("▸")));
        click(QStringLiteral("libcat_测量"));
        QVERIFY(!pLibrary->categoryFolded(QStringLiteral("测量")));
        QVERIFY(find<QPushButton>("lib_caliper")->isVisible());
    }

    // 20261126 ZJH 第一批补的工具在调机画面里能用（都要 HALCON）：找矩形、找角点、多边间距点一下就加，图上是能拖的
    // 斜框（和卡尺一样），拖了参数跟着变、能撤销；找矩形在合成图的小件上量出 300 × 190；
    // 变量计算的下拉里列出前面工具的输出项，选了就算，算式那一行只在“自己写算式”时出现
    void firstBatchTools() {
        QString strWhy;
        if (!toolsHaveHalcon() || !halconRuntimeOk(strWhy)) {
            QSKIP("本机没有 HALCON");
        }
        auto* pCanvas = find<ImageCanvas>("canvas");
        m_pCtrl->selectTool(m_pCtrl->currentShot()->listTools[0].nId);
        // 20261126 ZJH 找矩形：合成图的件有 ±25 像素的偏移，「找多远」放到 60 保证套得住
        click("lib_rectangle");
        const int nRect = m_pCtrl->currentToolId();
        QCOMPARE(m_pCtrl->currentTool()->strType, QStringLiteral("rectangle"));
        QCOMPARE(pCanvas->editShape().eKind, EditShape::Kind::RotRect);
        QCOMPARE(pCanvas->editShape().dHalfLen, 150.0);
        QCOMPARE(pCanvas->editShape().dHalfWidth, 95.0);
        QString strErr;
        QVERIFY2(m_pCtrl->setParam(nRect, "search", JsonNode::number(60), strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        QVERIFY(m_pCtrl->toolRun(nRect));
        QVERIFY2(m_pCtrl->toolRun(nRect)->result.ok(), qPrintable(m_pCtrl->toolRun(nRect)->result.strReason));
        QVERIFY2(std::abs(itemOf(nRect, "width") - 300) < 1.5, qPrintable(QString::number(itemOf(nRect, "width"))));
        QVERIFY2(std::abs(itemOf(nRect, "height") - 190) < 1.5, qPrintable(QString::number(itemOf(nRect, "height"))));
        // 20261126 ZJH 拖整块：图上挪 (12, −8)，参数跟着变；撤销回原处（几下挪动在合并窗口里算一步，机器忙时两步）
        const QPointF ptCenter = pCanvas->editShape().ptCenter;
        drag(ptCenter, ptCenter + QPointF(12, -8));
        QVERIFY2(
            QLineF(pCanvas->editShape().ptCenter, ptCenter + QPointF(12, -8)).length() < 1.5,
            qPrintable(
                QStringLiteral("%1,%2").arg(pCanvas->editShape().ptCenter.x()).arg(pCanvas->editShape().ptCenter.y())));
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        if (QLineF(pCanvas->editShape().ptCenter, ptCenter).length() >= 0.5) {
            QVERIFY(m_pCtrl->undo());
            QCoreApplication::processEvents();
        }
        QVERIFY(QLineF(pCanvas->editShape().ptCenter, ptCenter).length() < 0.5);
        shot(QStringLiteral("toolbox_rectangle"));
        // 20261126 ZJH 找角点、多边间距：图上也是斜框；右栏参数是照声明自动生成的
        click("lib_corner");
        QCOMPARE(m_pCtrl->currentTool()->strType, QStringLiteral("corner"));
        QCOMPARE(pCanvas->editShape().eKind, EditShape::Kind::RotRect);
        QVERIFY(find("param_calipers") && find("param_polarity") && find("param_edgeSelect"));
        shot(QStringLiteral("toolbox_corner"));
        click("lib_pitch");
        const int nPitch = m_pCtrl->currentToolId();
        QCOMPARE(m_pCtrl->currentTool()->strType, QStringLiteral("pitch"));
        QCOMPARE(pCanvas->editShape().eKind, EditShape::Kind::RotRect);
        QVERIFY(find("param_what"));
        // 20261126 ZJH 卡尺横穿小件：读数条下面有灰度曲线（和卡尺一样）
        QVERIFY(m_pCtrl->toolRun(nPitch));
        QVERIFY(!m_pCtrl->toolRun(nPitch)->result.listProfile.isEmpty());
        QVERIFY(find("profile")->isVisible());
        shot(QStringLiteral("toolbox_pitch"));
        // 20261126 ZJH 变量计算：A、B 的下拉里有找矩形的宽、高；选了就出 宽 − 高
        click("lib_calc");
        const int nCalc = m_pCtrl->currentToolId();
        QCOMPARE(m_pCtrl->currentTool()->strType, QStringLiteral("calc"));
        const QString strWidth = ItemRef{nRect, QStringLiteral("width")}.toParam();
        const QString strHeight = ItemRef{nRect, QStringLiteral("height")}.toParam();
        auto* pPickA = find<QComboBox>("param_a");
        QVERIFY(pPickA);
        QVERIFY2(pPickA->itemText(pPickA->findData(strWidth)).contains(QStringLiteral("找矩形 · 宽")),
                 qPrintable(pPickA->itemText(pPickA->findData(strWidth))));
        // 20261126 ZJH 只列排在它前面的工具：自己不在里面
        QCOMPARE(pPickA->findData(ItemRef{nCalc, QStringLiteral("value")}.toParam()), -1);
        choose("param_a", strWidth);
        choose("param_b", strHeight);
        QVERIFY2(m_pCtrl->toolRun(nCalc) && m_pCtrl->toolRun(nCalc)->result.ok(),
                 qPrintable(m_pCtrl->toolRun(nCalc) ? m_pCtrl->toolRun(nCalc)->result.strReason : QString()));
        QVERIFY(std::abs(itemOf(nCalc, "value") - (itemOf(nRect, "width") - itemOf(nRect, "height"))) < 1e-9);
        // 20261126 ZJH C、D、算式那几行只在用得上的算法时出现
        QVERIFY(!find("row_c")->isVisible());
        QVERIFY(!find("row_formula")->isVisible());
        choose("param_op", QStringLiteral("formula"));
        QVERIFY(find("row_c")->isVisible());
        QVERIFY(find("row_formula")->isVisible());
        auto* pFormula = find<QLineEdit>("param_formula");
        QVERIFY(pFormula);
        pFormula->setText(QStringLiteral("(A + B) * 2"));
        Q_EMIT pFormula->editingFinished();
        QCoreApplication::processEvents();
        QVERIFY2(std::abs(itemOf(nCalc, "value") - 2 * (itemOf(nRect, "width") + itemOf(nRect, "height"))) < 1e-9,
                 qPrintable(QString::number(itemOf(nCalc, "value"))));
        // 20261126 ZJH 算式写错：说清哪里看不懂
        pFormula->setText(QStringLiteral("(A + B"));
        Q_EMIT pFormula->editingFinished();
        QCoreApplication::processEvents();
        QVERIFY(!m_pCtrl->toolRun(nCalc)->result.ok());
        QVERIFY2(m_pCtrl->toolRun(nCalc)->result.strReason.contains(QStringLiteral("右括号")),
                 qPrintable(m_pCtrl->toolRun(nCalc)->result.strReason));
        shot(QStringLiteral("toolbox_calc"));
        // 20261126 ZJH 新工具的右栏控件都有悬停说明
        for (const char* pName : {"param_op", "param_a", "param_b", "param_formula"}) {
            QVERIFY2(!find(pName)->toolTip().isEmpty(), pName);
        }
        // 20261126 ZJH 第三批：几何运算加的垂足、中线。「算什么」选了哪种，右栏就只列那种要选的点、线
        click("lib_geometry");
        const int nGeo = m_pCtrl->currentToolId();
        const auto shown = [this](const char* pName) {
            QWidget* pWidget = find(pName);
            return pWidget && pWidget->isVisible();
        };
        const QString strRect = QStringLiteral("tool:%1").arg(nRect);
        choose("param_op", QStringLiteral("foot"));
        QVERIFY(shown("param_pointA") && shown("param_lineB") && !shown("param_lineA") && !shown("param_pointB"));
        // 20261126 ZJH 找矩形的中心到它自己一条边的垂足：离中心半个宽或半个高
        choose("param_pointA", strRect);
        choose("param_lineB", strRect);
        QVERIFY2(m_pCtrl->toolRun(nGeo)->result.ok(), qPrintable(m_pCtrl->toolRun(nGeo)->result.strReason));
        const double dToEdge =
            std::hypot(itemOf(nGeo, "x") - itemOf(nRect, "cx"), itemOf(nGeo, "y") - itemOf(nRect, "cy"));
        QVERIFY2(
            std::abs(dToEdge - itemOf(nRect, "width") / 2) < 1 || std::abs(dToEdge - itemOf(nRect, "height") / 2) < 1,
            qPrintable(QString::number(dToEdge)));
        choose("param_op", QStringLiteral("midline"));
        QVERIFY(shown("param_lineA") && shown("param_lineB") && !shown("param_pointA"));
        choose("param_lineA", strRect);
        QVERIFY2(m_pCtrl->toolRun(nGeo)->result.ok(), qPrintable(m_pCtrl->toolRun(nGeo)->result.strReason));
        QVERIFY(!std::isnan(itemOf(nGeo, "lineAngle")));
        choose("param_op", QStringLiteral("mid"));
        QVERIFY(shown("param_pointA") && shown("param_pointB") && !shown("param_lineB"));
        QVERIFY2(!find("param_op")->toolTip().isEmpty(), "几何运算的算什么");
        shot(QStringLiteral("toolbox_geometry_more"));
    }

    // 20261126 ZJH 图像预处理在调机画面里：选中它时图上是处理后的效果，排在它后面的工具看到的、量到的也是处理后的图，
    // 按钮（记下好件）也在处理后的图上做；选回图像源是原图；「大小」「阈值」那几行只在用得上时出现。
    // 颜色工具放在灰度图上明确说量不了
    void imageTools() {
        QString strWhy;
        if (!toolsHaveHalcon() || !halconRuntimeOk(strWhy)) {
            QSKIP("本机没有 HALCON");
        }
        const int nSource = m_pCtrl->currentShot()->listTools[0].nId;
        m_pCtrl->selectTool(nSource);
        const Image imgOriginal = m_pCtrl->pinnedFrame()->image;
        QVERIFY(m_pCtrl->viewImage().sharesBufferWith(imgOriginal));
        const int nCorner = imgOriginal.constScanLine(2)[2];  // 20261126 ZJH 图角上的灰度（背景）
        click("lib_preprocess");
        const int nPre = m_pCtrl->currentToolId();
        QCOMPARE(m_pCtrl->currentTool()->strType, QStringLiteral("preprocess"));
        // 20261126 ZJH 缺省第一步是均值滤波：有「大小」那一行，没有「阈值」「强度」
        QVERIFY(find("row_size1")->isVisible());
        QVERIFY(!find("row_level1")->isVisible());
        QVERIFY(!find("row_gain1")->isVisible());
        QVERIFY(!find("row_size2")->isVisible());
        choose("param_step1", QStringLiteral("threshold"));
        QVERIFY(!find("row_size1")->isVisible());
        QVERIFY(find("row_level1")->isVisible());
        choose("param_step1", QStringLiteral("invert"));
        QVERIFY(!find("row_level1")->isVisible());
        QVERIFY2(m_pCtrl->toolRun(nPre) && m_pCtrl->toolRun(nPre)->result.ok(),
                 qPrintable(m_pCtrl->toolRun(nPre) ? m_pCtrl->toolRun(nPre)->result.strReason : QString()));
        // 20261126 ZJH 选着图像预处理：图上是反色后的
        const Image imgSeen = m_pCtrl->viewImage();
        QVERIFY(!imgSeen.sharesBufferWith(imgOriginal));
        QCOMPARE(static_cast<int>(imgSeen.constScanLine(2)[2]), 255 - nCorner);
        shot(QStringLiteral("toolbox_preprocess"));
        // 20261126 ZJH 后面加一个浓淡检测：看到的是处理后的图，量到的平均灰度也是；〔记下好件〕记的是处理后的
        click("lib_shading");
        const int nShading = m_pCtrl->currentToolId();
        QVERIFY(m_pCtrl->viewImage() == imgSeen);  // 20261126 ZJH 加了工具整拍重跑过：是新算的一张，内容一样
        QString strErr;
        // 20261126 ZJH 区域放到图角上的一小块背景里（合成图的背景是平的）
        QVERIFY2(m_pCtrl->setParams(nShading,
                                    {{QStringLiteral("x"), JsonNode::number(40)},
                                     {QStringLiteral("y"), JsonNode::number(30)},
                                     {QStringLiteral("w"), JsonNode::number(40)},
                                     {QStringLiteral("h"), JsonNode::number(30)}},
                                    QStringLiteral("挪区域"), strErr, QString()),
                 qPrintable(strErr));
        QCoreApplication::processEvents();
        QVERIFY2(m_pCtrl->toolRun(nShading)->result.ok(), qPrintable(m_pCtrl->toolRun(nShading)->result.strReason));
        QVERIFY2(std::abs(itemOf(nShading, "mean") - (255 - nCorner)) < 1.0,
                 qPrintable(QString::number(itemOf(nShading, "mean"))));
        QVERIFY2(m_pCtrl->runAction(nShading, QStringLiteral("learnGood"), strErr), qPrintable(strErr));
        QVERIFY(std::abs(m_pCtrl->paramsOf(*m_pCtrl->currentTool()).number(QStringLiteral("goodMean")) -
                         (255 - nCorner)) < 1.0);
        // 20261126 ZJH 选回图像源：原图
        m_pCtrl->selectTool(nSource);
        QVERIFY(m_pCtrl->viewImage().sharesBufferWith(imgOriginal));
        // 20261126 ZJH 图像预处理没处理成（高斯大小 6）：它后面的浓淡检测没有图，画面上还显示钉住的那张
        QVERIFY(m_pCtrl->setParams(nPre,
                                   {{QStringLiteral("step1"), JsonNode::string(QStringLiteral("gauss"))},
                                    {QStringLiteral("size1"), JsonNode::number(6)}},
                                   QStringLiteral("改预处理"), strErr, QString()));
        QCoreApplication::processEvents();
        QVERIFY(!m_pCtrl->toolRun(nPre)->result.ok());
        QVERIFY(!m_pCtrl->toolRun(nShading)->result.ok());
        // 20261126 ZJH 评审改：步骤条“相机”这一步跟着变红，提示里说是图像预处理的事
        for (const AppController::Step& step : m_pCtrl->steps()) {
            if (step.strName == QStringLiteral("相机")) {
                QVERIFY(step.bBad && !step.bDone);
                QVERIFY2(step.strHint.contains(QStringLiteral("图像预处理")), qPrintable(step.strHint));
            }
        }
        m_pCtrl->selectTool(nShading);
        QVERIFY(m_pCtrl->viewImage().sharesBufferWith(imgOriginal));
        // 20261126 ZJH 这时按〔记下好件〕：说清是前面的图像预处理没成
        QVERIFY(!m_pCtrl->runAction(nShading, QStringLiteral("learnGood"), strErr));
        QVERIFY2(strErr.contains(QStringLiteral("图像预处理")), qPrintable(strErr));
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        // 20261126 ZJH 颜色工具：合成图是灰度的，明确说量不了
        m_pCtrl->selectTool(nSource);
        click("lib_color");
        const int nColor = m_pCtrl->currentToolId();
        QCOMPARE(m_pCtrl->currentTool()->strType, QStringLiteral("color"));
        QVERIFY(m_pCtrl->toolRun(nColor));
        QVERIFY2(m_pCtrl->toolRun(nColor)->result.strReason.contains(QStringLiteral("不是彩色")),
                 qPrintable(m_pCtrl->toolRun(nColor)->result.strReason));
        QVERIFY(find("param_hTol") && find("act_learnColor"));
        QVERIFY(!find("act_learnColor")->toolTip().isEmpty());
        shot(QStringLiteral("toolbox_color"));
        // 20261126 ZJH 评审改：轮廓匹配排在图像预处理后面训练：看到的是处理后的图，但存进方案的训练图是拍到的原图
        // （〔获取训练图像〕把它当原图钉回来，流程自己再处理一遍；存处理后的就成了处理两遍）
        m_pCtrl->selectTool(nPre);
        click("lib_shape");
        const int nShape = m_pCtrl->currentToolId();
        QVERIFY(m_pCtrl->viewImage() == imgSeen);
        QVERIFY2(m_pCtrl->setParams(
                     nShape,
                     {{QStringLiteral("box"), JsonNode::object({{QStringLiteral("x"), JsonNode::number(450)},
                                                                {QStringLiteral("y"), JsonNode::number(290)},
                                                                {QStringLiteral("w"), JsonNode::number(420)},
                                                                {QStringLiteral("h"), JsonNode::number(300)}})},
                      {QStringLiteral("origin"), JsonNode::object({{QStringLiteral("x"), JsonNode::number(450)},
                                                                   {QStringLiteral("y"), JsonNode::number(290)}})}},
                     QStringLiteral("摆训练框"), strErr, QString()),
                 qPrintable(strErr));
        QVERIFY2(m_pCtrl->runAction(nShape, QStringLiteral("train"), strErr), qPrintable(strErr));
        const QByteArray baTrainImage =
            m_pCtrl->paramsOf(*m_pCtrl->currentTool()).models().value(QStringLiteral("tri"));
        QVERIFY(!baTrainImage.isEmpty());
        QString strDecodeErr;
        QVERIFY2(decodeImageBytes(baTrainImage, strDecodeErr) == imgOriginal, qPrintable(strDecodeErr));
        // 20261126 ZJH 调回训练图：钉的是原图，流程再处理一遍，轮廓匹配照样找得到
        QVERIFY2(m_pCtrl->showTrainImage(strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
        QVERIFY2(m_pCtrl->toolRun(nShape) && m_pCtrl->toolRun(nShape)->result.ok(),
                 qPrintable(m_pCtrl->toolRun(nShape) ? m_pCtrl->toolRun(nShape)->result.strReason : QString()));
    }

    // 20261126 ZJH 第二批补的工具在调机画面里能用（都要 HALCON，多点拟合除外）：边缘缺陷查直边是斜框、查整圆换成圆环，
    // 拖圆环改的是它自己的圆心；划痕、模板比对、字符核对、清晰度是区域，带各自的按钮，记下好件后和自己比没有缺陷；
    // 多点拟合的下拉列出前面给得出点的工具；圆环展开选中时看的是展开前的图，它后面加的工具看的是展开后的图、
    // 摆在展开后的图中间，展开前的工具找到的东西不画在展开后的图上
    void secondBatchTools() {
        QString strWhy;
        if (!toolsHaveHalcon() || !halconRuntimeOk(strWhy)) {
            QSKIP("本机没有 HALCON");
        }
        auto* pCanvas = find<ImageCanvas>("canvas");
        const int nSource = m_pCtrl->currentShot()->listTools[0].nId;
        const Image imgOriginal = m_pCtrl->pinnedFrame()->image;
        QString strErr;
        // 20261126 ZJH 边缘缺陷：直边是斜框；换成整圆是圆环，拖它改 x、y
        m_pCtrl->selectTool(nSource);
        click("lib_edgeflaw");
        const int nFlaw = m_pCtrl->currentToolId();
        QCOMPARE(m_pCtrl->currentTool()->strType, QStringLiteral("edgeflaw"));
        QCOMPARE(pCanvas->editShape().eKind, EditShape::Kind::RotRect);
        QVERIFY(find("row_halfLen")->isVisible());
        choose("param_edge", QStringLiteral("circle"));
        QCOMPARE(pCanvas->editShape().eKind, EditShape::Kind::Annulus);
        QVERIFY(!find("row_halfLen")->isVisible());
        const QPointF ptRing = pCanvas->editShape().ptCenter;
        const double dXBefore = m_pCtrl->paramsOf(*m_pCtrl->currentTool()).number(QStringLiteral("x"));
        // 20261126 ZJH 抓着内外圈中间的环带拖整个圆环
        const double dMid = (pCanvas->editShape().dRIn + pCanvas->editShape().dROut) / 2;
        drag(ptRing + QPointF(dMid, 0), ptRing + QPointF(dMid + 15, 0));
        const ParamSet paramsFlaw = m_pCtrl->paramsOf(*m_pCtrl->currentTool());
        QVERIFY2(std::abs(paramsFlaw.number(QStringLiteral("x")) - dXBefore) > 5 ||
                     std::abs(paramsFlaw.number(QStringLiteral("rOut")) - 50) > 5,
                 "拖圆环没有改到边缘缺陷的参数");
        QVERIFY(paramsFlaw.value(QStringLiteral("cx")) == nullptr);  // 20261126 ZJH 没有写到找圆用的键上
        shot(QStringLiteral("toolbox_edgeflaw"));
        // 20261126 ZJH 划痕、清晰度：区域类工具（图上是能拖的区域，有掩模页）
        m_pCtrl->selectTool(nFlaw);
        click("lib_scratch");
        QCOMPARE(m_pCtrl->currentTool()->strType, QStringLiteral("scratch"));
        QVERIFY(pCanvas->editShape().bRegion);
        QVERIFY(find("pageMask") && find("param_lineWidth") && find("param_what"));
        click("lib_sharpness");
        const int nSharp = m_pCtrl->currentToolId();
        QVERIFY(pCanvas->editShape().bRegion);
        QVERIFY(!find("act_learnBest")->toolTip().isEmpty());
        QVERIFY2(m_pCtrl->runAction(nSharp, QStringLiteral("learnBest"), strErr), qPrintable(strErr));
        QVERIFY(std::abs(itemOf(nSharp, "percent") - 100) < 0.01);
        // 20261126 ZJH 模板比对：没记好件时说怎么办；〔记下好件〕后和自己比没有缺陷；撤销回到没记
        click("lib_compare");
        const int nCompare = m_pCtrl->currentToolId();
        QVERIFY(pCanvas->editShape().bRegion);
        QVERIFY2(m_pCtrl->toolRun(nCompare)->result.strReason.contains(QStringLiteral("记下好件")),
                 qPrintable(m_pCtrl->toolRun(nCompare)->result.strReason));
        click("act_learnGood");
        QVERIFY2(m_pCtrl->toolRun(nCompare)->result.ok(), qPrintable(m_pCtrl->toolRun(nCompare)->result.strReason));
        QCOMPARE(itemOf(nCompare, "count"), 0.0);
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        QVERIFY(!m_pCtrl->toolRun(nCompare)->result.ok());
        QVERIFY(m_pCtrl->redo());
        QCoreApplication::processEvents();
        QVERIFY(m_pCtrl->toolRun(nCompare)->result.ok());
        shot(QStringLiteral("toolbox_compare"));
        // 20261126 ZJH 字符核对：记下好件后相似度 100
        click("lib_printcheck");
        const int nPrint = m_pCtrl->currentToolId();
        click("act_learnGood");
        QVERIFY2(m_pCtrl->toolRun(nPrint)->result.ok(), qPrintable(m_pCtrl->toolRun(nPrint)->result.strReason));
        QVERIFY(itemOf(nPrint, "quality") > 99.9);
        // 20261126 ZJH 多点拟合：下拉里有前面的边缘缺陷（给得出点），没有划痕（给不出）
        click("lib_fit");
        QCOMPARE(m_pCtrl->currentTool()->strType, QStringLiteral("fit"));
        auto* pPick = find<QComboBox>("param_p1");
        QVERIFY(pPick && find<QComboBox>("param_p6"));
        QVERIFY(pPick->findData(QStringLiteral("tool:%1").arg(nFlaw)) >= 0);
        QVERIFY(pPick->findData(QStringLiteral("tool:%1").arg(nSharp)) < 0);
        // 20261126 ZJH 圆环展开：加在图像源后面。选着它：图上是圆环、看的是展开前的图
        m_pCtrl->selectTool(nSource);
        click("lib_unwrap");
        const int nUnwrap = m_pCtrl->currentToolId();
        QCOMPARE(m_pCtrl->currentTool()->strType, QStringLiteral("unwrap"));
        QCOMPARE(pCanvas->editShape().eKind, EditShape::Kind::Annulus);
        QVERIFY2(m_pCtrl->toolRun(nUnwrap)->result.ok(), qPrintable(m_pCtrl->toolRun(nUnwrap)->result.strReason));
        QVERIFY(m_pCtrl->viewImage().sharesBufferWith(imgOriginal));
        QCOMPARE(m_pCtrl->viewSpaceId(), 0);
        shot(QStringLiteral("toolbox_unwrap"));
        // 20261126 ZJH 它后面加一个浓淡检测：看的是展开后的图（宽 = 中间那一圈的周长 408，高 = 环宽 50），
        // 新工具的区域摆在展开后的图中间，不是原图中间
        click("lib_shading");
        const int nStrip = m_pCtrl->currentToolId();
        const Image imgStrip = m_pCtrl->viewImage();
        QCOMPARE(imgStrip.width(), 408);
        QCOMPARE(imgStrip.height(), 50);
        QCOMPARE(m_pCtrl->viewSpaceId(), nUnwrap);
        const ParamSet paramsStrip = m_pCtrl->paramsOf(*m_pCtrl->currentTool());
        QCOMPARE(paramsStrip.number(QStringLiteral("x")), 204.0);
        QCOMPARE(paramsStrip.number(QStringLiteral("y")), 25.0);
        // 20261126 ZJH 区域收到展开图里放得下：量得出来，是在展开后的图里量的
        QVERIFY2(m_pCtrl->setParams(
                     nStrip, {{QStringLiteral("w"), JsonNode::number(60)}, {QStringLiteral("h"), JsonNode::number(30)}},
                     QStringLiteral("收区域"), strErr, QString()),
                 qPrintable(strErr));
        QCoreApplication::processEvents();
        QVERIFY2(m_pCtrl->toolRun(nStrip)->result.ok(), qPrintable(m_pCtrl->toolRun(nStrip)->result.strReason));
        QCOMPARE(m_pCtrl->toolRun(nStrip)->nSpaceId, nUnwrap);
        shot(QStringLiteral("toolbox_unwrap_after"));
        // 20261126 ZJH 排在后面的边缘缺陷（原来在原图上）现在也在展开后的图里了：选中它看到的是展开后的图
        m_pCtrl->selectTool(nFlaw);
        QCOMPARE(m_pCtrl->viewImage().width(), 408);
        // 20261126 ZJH 选回图像源：原图，只画原图上的东西
        m_pCtrl->selectTool(nSource);
        QVERIFY(m_pCtrl->viewImage().sharesBufferWith(imgOriginal));
        QCOMPARE(m_pCtrl->viewSpaceId(), 0);
    }

    // 20261126 ZJH 合成图上演示不了的三个工具，在自己画的一张彩色图上从界面走一遍：图像源换成这张图（灰底，
    // 左上一块红、中间几条暗的竖条当印字、右下一条暗的细线当划痕）。颜色：区域挪到红块上、〔记下这个颜色〕后占比 100%；
    // 字符核对：区域框住竖条、〔记下好件〕后相似度 100；划痕：区域盖住细线，量出 1 条、长度对
    void colorPrintScratchOnOwnImage() {
        QString strWhy;
        if (!toolsHaveHalcon() || !halconRuntimeOk(strWhy)) {
            QSKIP("本机没有 HALCON");
        }
        // 20261126 ZJH 画图：900 × 580 的彩色图
        const Image imgColor = Image::create(900, 580, PixelFormat::Rgb8, [](int, uchar* p, qsizetype nStride) {
            for (int nY = 0; nY < 580; ++nY) {
                for (int nX = 0; nX < 900; ++nX) {
                    int nR = 150, nG = 150, nB = 150;  // 20261126 ZJH 灰底
                    if (nX >= 100 && nX < 220 && nY >= 100 && nY < 200) {
                        nR = 220;  // 20261126 ZJH 红块
                        nG = nB = 40;
                    }
                    // 20261126 ZJH 印字：中间五条暗的竖条（左边 x、宽、上 y、下 y，相对图中心）
                    const int arrBars[5][4] = {
                        {-80, 8, -20, 20}, {-50, 14, -20, 20}, {-15, 6, -10, 20}, {15, 10, -20, 5}, {50, 18, -20, 20}};
                    for (const auto& bar : arrBars) {
                        if (nX - 450 >= bar[0] && nX - 450 < bar[0] + bar[1] && nY - 290 >= bar[2] &&
                            nY - 290 < bar[3]) {
                            nR = nG = nB = 40;
                        }
                    }
                    // 20261126 ZJH 划痕：(600, 400) 到 (800, 470) 的一条 3 宽的暗线
                    const double dT =
                        std::clamp(((nX - 600) * 200.0 + (nY - 400) * 70.0) / (200.0 * 200 + 70.0 * 70), 0.0, 1.0);
                    if (std::hypot(nX - (600 + 200 * dT), nY - (400 + 70 * dT)) <= 1.5) {
                        nR = nG = nB = 90;
                    }
                    // 20261127 ZJH 一个暗的椭圆（thirdBatchTools 的找椭圆用）：中心 (700, 150)，长半轴 70、短半轴 40，
                    // 长轴朝 20°（逆时针为正，y 向下）
                    const double dRad = 20 * 3.14159265358979 / 180;
                    const double dU = (nX - 700) * std::cos(dRad) - (nY - 150) * std::sin(dRad);
                    const double dV = (nX - 700) * std::sin(dRad) + (nY - 150) * std::cos(dRad);
                    if ((dU / 70) * (dU / 70) + (dV / 40) * (dV / 40) <= 1.0) {
                        nR = nG = nB = 60;
                    }
                    p[nY * nStride + nX * 3] = static_cast<uchar>(nR);
                    p[nY * nStride + nX * 3 + 1] = static_cast<uchar>(nG);
                    p[nY * nStride + nX * 3 + 2] = static_cast<uchar>(nB);
                }
            }
        });
        const QString strFile = m_tmp.filePath(QStringLiteral("彩色图.png"));
        QString strErr;
        QVERIFY2(writeImageFile(imgColor, strFile, strErr), qPrintable(strErr));
        // 20261126 ZJH 图像源换成这张图
        const int nSource = m_pCtrl->currentShot()->listTools[0].nId;
        m_pCtrl->selectTool(nSource);
        QCoreApplication::processEvents();
        auto* pSetup = m_pWindow->findChild<SetupView*>();
        QVERIFY(pSetup);
        pSetup->setPathPicker([strFile](bool, const QString&) { return strFile; });
        choose("cameraSource", QStringLiteral("pick:file"));
        pSetup->setPathPicker({});
        QVERIFY(m_pCtrl->pinnedFrame());
        QCOMPARE(m_pCtrl->pinnedFrame()->image.format(), PixelFormat::Rgb8);
        // 20261126 ZJH 颜色：加在图像源后面（看到的是彩色的原图）；区域挪到红块上，记下这个颜色
        click("lib_color");
        const int nColor = m_pCtrl->currentToolId();
        QCOMPARE(m_pCtrl->viewImage().format(), PixelFormat::Rgb8);
        QVERIFY2(m_pCtrl->setParams(nColor,
                                    {{QStringLiteral("x"), JsonNode::number(160)},
                                     {QStringLiteral("y"), JsonNode::number(150)},
                                     {QStringLiteral("w"), JsonNode::number(80)},
                                     {QStringLiteral("h"), JsonNode::number(60)}},
                                    QStringLiteral("挪区域"), strErr, QString()),
                 qPrintable(strErr));
        QCoreApplication::processEvents();
        QVERIFY2(m_pCtrl->toolRun(nColor)->result.ok(), qPrintable(m_pCtrl->toolRun(nColor)->result.strReason));
        QVERIFY(std::abs(itemOf(nColor, "r") - 220) < 1 && std::abs(itemOf(nColor, "g") - 40) < 1);
        QVERIFY(std::isnan(itemOf(nColor, "ratio")));  // 20261126 ZJH 还没记颜色：没有占比
        click("act_learnColor");
        QVERIFY2(m_pCtrl->toolRun(nColor)->result.ok(), qPrintable(m_pCtrl->toolRun(nColor)->result.strReason));
        QCOMPARE(itemOf(nColor, "ratio"), 100.0);
        QVERIFY(itemOf(nColor, "diff") < 1);
        // 20261126 ZJH 区域挪到灰底上：不是这个颜色了；撤销挪回去
        QVERIFY(m_pCtrl->setParams(nColor, {{QStringLiteral("x"), JsonNode::number(400)}}, QStringLiteral("挪区域"),
                                   strErr, QString()));
        QCoreApplication::processEvents();
        QCOMPARE(itemOf(nColor, "ratio"), 0.0);
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        QCOMPARE(itemOf(nColor, "ratio"), 100.0);
        shot(QStringLiteral("toolbox_color_learned"));
        // 20261126 ZJH 字符核对：缺省的区域（220 × 70）在图中间，正好框住那几条竖条；记下好件
        click("lib_printcheck");
        const int nPrint = m_pCtrl->currentToolId();
        click("act_learnGood");
        QVERIFY2(m_pCtrl->toolRun(nPrint)->result.ok(), qPrintable(m_pCtrl->toolRun(nPrint)->result.strReason));
        QVERIFY(itemOf(nPrint, "quality") > 99.9);
        QCOMPARE(itemOf(nPrint, "ink"), 100.0);
        QCOMPARE(itemOf(nPrint, "shiftX"), 0.0);
        // 20261126 ZJH 区域往右挪 2 个像素：等于印字偏了 2，量得出来，相似度还是高
        QVERIFY(m_pCtrl->setParams(nPrint, {{QStringLiteral("x"), JsonNode::number(452)}}, QStringLiteral("挪区域"),
                                   strErr, QString()));
        QCoreApplication::processEvents();
        QCOMPARE(std::abs(itemOf(nPrint, "shiftX")), 2.0);
        QVERIFY(itemOf(nPrint, "quality") > 99);
        // 20261126 ZJH 划痕：区域盖住右下那条细线，1 条、长约 212
        click("lib_scratch");
        const int nScratch = m_pCtrl->currentToolId();
        QVERIFY2(m_pCtrl->setParams(nScratch,
                                    {{QStringLiteral("x"), JsonNode::number(700)},
                                     {QStringLiteral("y"), JsonNode::number(435)},
                                     {QStringLiteral("w"), JsonNode::number(260)},
                                     {QStringLiteral("h"), JsonNode::number(140)}},
                                    QStringLiteral("挪区域"), strErr, QString()),
                 qPrintable(strErr));
        QCoreApplication::processEvents();
        QVERIFY2(m_pCtrl->toolRun(nScratch)->result.ok(), qPrintable(m_pCtrl->toolRun(nScratch)->result.strReason));
        QCOMPARE(itemOf(nScratch, "count"), 1.0);
        QVERIFY2(std::abs(itemOf(nScratch, "maxLen") - 212) < 20,
                 qPrintable(QString::number(itemOf(nScratch, "maxLen"))));
        shot(QStringLiteral("toolbox_scratch"));
    }

    // 20261127 ZJH 第三批（docs/16）在界面上走一遍，接着上一条那张自己画的彩色图：
    // 极值点——斜框，框住中间那几条暗竖条、箭头朝上，量出最高的顶离框底边多远，「找哪个点」换成最近的读数跟着变；
    // 找椭圆——圆环，套到右上那个暗椭圆上，长轴、短轴、角度量得对，圆环能拖；
    // 图像预处理——「取哪个颜色」选红、绿，图上就是那一层
    void thirdBatchTools() {
        QString strWhy;
        if (!toolsHaveHalcon() || !halconRuntimeOk(strWhy)) {
            QSKIP("本机没有 HALCON");
        }
        QVERIFY(m_pCtrl->pinnedFrame());
        // 20261127 ZJH 评审改：不是彩色图就算不过（原来是跳过，上一条出了毛病这一条会悄悄不验）
        QVERIFY2(m_pCtrl->pinnedFrame()->image.format() == PixelFormat::Rgb8,
                 "要接着上一条 colorPrintScratchOnOwnImage 换好的彩色图跑");
        auto* pCanvas = find<ImageCanvas>("canvas");
        QString strErr;
        m_pCtrl->selectTool(m_pCtrl->currentShot()->listTools[0].nId);
        QCoreApplication::processEvents();
        // 20261127 ZJH 极值点：图上是能拖的斜框；右栏参数照声明自动生成，都有悬停说明
        click("lib_extreme");
        const int nExtreme = m_pCtrl->currentToolId();
        QCOMPARE(m_pCtrl->currentTool()->strType, QStringLiteral("extreme"));
        QCOMPARE(pCanvas->editShape().eKind, EditShape::Kind::RotRect);
        for (const char* pName :
             {"param_which", "param_calipers", "param_caliperWidth", "param_polarity", "param_angle"}) {
            QVERIFY2(find(pName) && !find(pName)->toolTip().isEmpty(), pName);
        }
        // 20261127 ZJH 框住那五条暗竖条（x 370 ~ 518，四条的顶在 269.5、一条在 279.5），箭头朝上，框底边在 y = 330
        QVERIFY2(m_pCtrl->setParams(nExtreme,
                                    {{QStringLiteral("x"), JsonNode::number(450)},
                                     {QStringLiteral("y"), JsonNode::number(290)},
                                     {QStringLiteral("angle"), JsonNode::number(90)},
                                     {QStringLiteral("halfLen"), JsonNode::number(40)},
                                     {QStringLiteral("width"), JsonNode::number(200)},
                                     {QStringLiteral("calipers"), JsonNode::number(100)},
                                     {QStringLiteral("caliperWidth"), JsonNode::number(2)}},
                                    QStringLiteral("摆框"), strErr, QString()),
                 qPrintable(strErr));
        QCoreApplication::processEvents();
        QVERIFY2(m_pCtrl->toolRun(nExtreme)->result.ok(), qPrintable(m_pCtrl->toolRun(nExtreme)->result.strReason));
        QVERIFY2(std::abs(itemOf(nExtreme, "height") - 60.5) < 0.6,
                 qPrintable(QString::number(itemOf(nExtreme, "height"))));
        QVERIFY2(std::abs(itemOf(nExtreme, "y") - 269.5) < 0.6, qPrintable(QString::number(itemOf(nExtreme, "y"))));
        // 20261127 ZJH 四条一样高：极值点落在其中一条的顶的正中间（中心 x：374、407、470、509），不落在空当里
        const double dExtremeX = itemOf(nExtreme, "x");
        QVERIFY2(std::abs(dExtremeX - 374) <= 1.5 || std::abs(dExtremeX - 407) <= 1.5 ||
                     std::abs(dExtremeX - 470) <= 1.5 || std::abs(dExtremeX - 509) <= 1.5,
                 qPrintable(QString::number(dExtremeX)));
        QVERIFY2(std::abs(itemOf(nExtreme, "range") - 10) < 0.8,
                 qPrintable(QString::number(itemOf(nExtreme, "range"))));
        shot(QStringLiteral("toolbox_extreme"));
        // 20261127 ZJH 换成找最近的：每把取第一条边（竖条的底），最近的底在 y = 309.5，离框底边 20.5；撤销回来
        choose("param_which", QStringLiteral("near"));
        QVERIFY2(std::abs(itemOf(nExtreme, "height") - 20.5) < 0.6,
                 qPrintable(QString::number(itemOf(nExtreme, "height"))));
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        QVERIFY(std::abs(itemOf(nExtreme, "height") - 60.5) < 0.6);
        // 20261127 ZJH 找椭圆：图上是圆环；套到右上那个暗椭圆上
        click("lib_ellipse");
        const int nEllipse = m_pCtrl->currentToolId();
        QCOMPARE(m_pCtrl->currentTool()->strType, QStringLiteral("ellipse"));
        QCOMPARE(pCanvas->editShape().eKind, EditShape::Kind::Annulus);
        for (const char* pName : {"param_rIn", "param_rOut", "param_polarity", "param_edgeSelect", "param_calipers"}) {
            QVERIFY2(find(pName) && !find(pName)->toolTip().isEmpty(), pName);
        }
        QVERIFY2(m_pCtrl->setParams(nEllipse,
                                    {{QStringLiteral("cx"), JsonNode::number(700)},
                                     {QStringLiteral("cy"), JsonNode::number(150)},
                                     {QStringLiteral("rIn"), JsonNode::number(20)},
                                     {QStringLiteral("rOut"), JsonNode::number(95)}},
                                    QStringLiteral("摆圆环"), strErr, QString()),
                 qPrintable(strErr));
        QCoreApplication::processEvents();
        QVERIFY2(m_pCtrl->toolRun(nEllipse)->result.ok(), qPrintable(m_pCtrl->toolRun(nEllipse)->result.strReason));
        QVERIFY2(std::abs(itemOf(nEllipse, "major") - 140) < 1.5,
                 qPrintable(QString::number(itemOf(nEllipse, "major"))));
        QVERIFY2(std::abs(itemOf(nEllipse, "minor") - 80) < 1.5,
                 qPrintable(QString::number(itemOf(nEllipse, "minor"))));
        QVERIFY2(std::abs(itemOf(nEllipse, "angle") - 20) < 1.5,
                 qPrintable(QString::number(itemOf(nEllipse, "angle"))));
        QVERIFY(std::abs(itemOf(nEllipse, "centerX") - 700) < 1 && std::abs(itemOf(nEllipse, "centerY") - 150) < 1);
        QVERIFY(QLineF(pCanvas->editShape().ptCenter, QPointF(700, 150)).length() < 0.5);
        shot(QStringLiteral("toolbox_ellipse"));
        // 20261127 ZJH 按住圆环上边那一段拖 (10, 5)：圆环中心跟着挪，椭圆还在环里、量出来不变；撤销回原处
        drag(QPointF(700, 150 - 57), QPointF(710, 155 - 57));
        QVERIFY2(
            QLineF(pCanvas->editShape().ptCenter, QPointF(710, 155)).length() < 1.5,
            qPrintable(
                QStringLiteral("%1,%2").arg(pCanvas->editShape().ptCenter.x()).arg(pCanvas->editShape().ptCenter.y())));
        QVERIFY(std::abs(itemOf(nEllipse, "major") - 140) < 1.5);
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        if (QLineF(pCanvas->editShape().ptCenter, QPointF(700, 150)).length() >= 0.5) {
            QVERIFY(m_pCtrl->undo());
            QCoreApplication::processEvents();
        }
        QVERIFY(QLineF(pCanvas->editShape().ptCenter, QPointF(700, 150)).length() < 0.5);
        // 20261127 ZJH 图像预处理：「取哪个颜色」选红——选着它时图上是红的那一层（红块 220、灰底 150）；
        // 选绿——红块 40；选回“不取”是按亮度的灰度（红块 94）
        click("lib_preprocess");
        const int nPre = m_pCtrl->currentToolId();
        QVERIFY2(find("param_channel") && !find("param_channel")->toolTip().isEmpty(), "param_channel");
        choose("param_step1", QStringLiteral("none"));
        choose("param_channel", QStringLiteral("r"));
        QVERIFY2(m_pCtrl->toolRun(nPre)->result.ok(), qPrintable(m_pCtrl->toolRun(nPre)->result.strReason));
        QCOMPARE(m_pCtrl->viewImage().format(), PixelFormat::Mono8);
        QCOMPARE(static_cast<int>(m_pCtrl->viewImage().constScanLine(150)[150]), 220);
        QCOMPARE(static_cast<int>(m_pCtrl->viewImage().constScanLine(500)[100]), 150);
        shot(QStringLiteral("toolbox_channel"));
        choose("param_channel", QStringLiteral("g"));
        QCOMPARE(static_cast<int>(m_pCtrl->viewImage().constScanLine(150)[150]), 40);
        choose("param_channel", QStringLiteral("gray"));
        QCOMPARE(static_cast<int>(m_pCtrl->viewImage().constScanLine(150)[150]), 94);
    }

    // 20261127 ZJH AI 找线、AI 匹配（docs/19）：从工具库加得进来。AI 找线图上是能拖的斜框，右栏写着用的是自带的模型，
    // 〔导入模型包〕〔存图给标注〕都在；AI 匹配图上是训练框，右栏和轮廓匹配一样有〔绘制训练区域〕〔获取训练图像〕〔训练〕、
    // 定位点、搜索范围，没有多模板那一行；在右上那个暗椭圆上训练，训练完在钉图上找得到，定位点就在椭圆中心
    void aiTools() {
        QString strWhy;
        if (!toolsHaveHalcon() || !halconRuntimeOk(strWhy)) {
            QSKIP("本机没有 HALCON");
        }
        QVERIFY(m_pCtrl->pinnedFrame());
        auto* pCanvas = find<ImageCanvas>("canvas");
        QString strErr;
        click("lib_ailine");
        const int nLine = m_pCtrl->currentToolId();
        QCOMPARE(m_pCtrl->currentTool()->strType, QStringLiteral("ailine"));
        QCOMPARE(pCanvas->editShape().eKind, EditShape::Kind::RotRect);
        for (const char* pName : {"param_model", "param_aiSize", "param_minConf", "param_aiTol", "param_fill",
                                  "param_calipers", "act_import", "act_saveLabel"}) {
            QVERIFY2(find(pName) && !find(pName)->toolTip().isEmpty(), pName);
        }
        QVERIFY(find<QLabel>("dlPackage")->text().contains(QStringLiteral("自带")));
        // 20261127 ZJH 跑过了：成了，或者有一句说得清的原因（没有深度学习授权的机器上是后者）
        QVERIFY(m_pCtrl->toolRun(nLine));
        QVERIFY(m_pCtrl->toolRun(nLine)->result.ok() || !m_pCtrl->toolRun(nLine)->result.strReason.isEmpty());
        // 20261127 ZJH 框的长边存在「线长」里（和找线一样），拖一下跟着走
        QCOMPARE(pCanvas->editShape().dHalfWidth, m_pCtrl->paramsOf(*m_pCtrl->currentTool()).number("length") / 2);
        shot(QStringLiteral("toolbox_ailine"));
        click("lib_aimatch");
        const int nMatch = m_pCtrl->currentToolId();
        QCOMPARE(m_pCtrl->currentTool()->strType, QStringLiteral("aimatch"));
        QCOMPARE(pCanvas->editShape().eKind, EditShape::Kind::Rect);
        for (const char* pName :
             {"param_aiScore", "param_aiFine", "param_aiOnFail", "param_device", "param_angleRange", "btnDrawBox",
              "btnTrainImage", "act_train", "origin_x", "searchWhole", "btnDrawSearch"}) {
            QVERIFY2(find(pName) && !find(pName)->toolTip().isEmpty(), pName);
        }
        QVERIFY(!m_pWindow->findChild<QWidget*>(QStringLiteral("param_modelCount")));
        QVERIFY(!find<QWidget>("modelRow")->isVisible());
        // 20261127 ZJH 训练框套在右上那个暗椭圆上（中心 (700, 150)），定位点在框中心
        QVERIFY2(m_pCtrl->setParams(
                     nMatch,
                     {{QStringLiteral("box"), JsonNode::object({{QStringLiteral("x"), JsonNode::number(700)},
                                                                {QStringLiteral("y"), JsonNode::number(150)},
                                                                {QStringLiteral("w"), JsonNode::number(190)},
                                                                {QStringLiteral("h"), JsonNode::number(150)}})},
                      {QStringLiteral("origin"), JsonNode::object({{QStringLiteral("x"), JsonNode::number(700)},
                                                                   {QStringLiteral("y"), JsonNode::number(150)}})}},
                     QStringLiteral("摆框"), strErr, QString()),
                 qPrintable(strErr));
        QCoreApplication::processEvents();
        const bool bTrained = m_pCtrl->runAction(nMatch, QStringLiteral("train"), strErr);
        QCoreApplication::processEvents();
        const ToolRun* pRun = m_pCtrl->toolRun(nMatch);
        QVERIFY(pRun);
        // 20261127 ZJH 没有深度学习授权、没装全的机器：有一句说得清的原因就行
        if (!bTrained || !pRun->result.ok()) {
            QVERIFY2(!strErr.isEmpty() || !pRun->result.strReason.isEmpty(), "训练没成又没说原因");
            QSKIP(qPrintable(strErr.isEmpty() ? pRun->result.strReason : strErr));
        }
        QVERIFY(pRun->result.pose);
        QVERIFY2(std::hypot(pRun->result.pose->dX - 700, pRun->result.pose->dY - 150) < 1.0,
                 qPrintable(QStringLiteral("%1, %2").arg(pRun->result.pose->dX).arg(pRun->result.pose->dY)));
        QCOMPARE(itemOf(nMatch, "count"), 1.0);
        QCOMPARE(itemOf(nMatch, "fineCount"), 1.0);
        shot(QStringLiteral("toolbox_aimatch"));
        // 20261127 ZJH 训练图存进了方案：〔获取训练图像〕调得回来
        QVERIFY2(m_pCtrl->showTrainImage(strErr), qPrintable(strErr));
    }

    // 20261126 ZJH 整栏收成窄边：工具看不见、栏变窄、图变宽；再点展开回原样
    void foldPanel() {
        auto* pLibrary = find<ToolLibrary>("toolLibrary");
        QWidget* pCanvas = find("canvas");
        shot(QStringLiteral("toolbox_open"));
        const int nWidth = pLibrary->width();
        const int nCanvasWidth = pCanvas->width();
        click("libFold");
        QVERIFY(pLibrary->folded());
        QVERIFY(pLibrary->width() < 40);
        QVERIFY(!find<QPushButton>("lib_shape")->isVisible());
        QVERIFY(pCanvas->width() > nCanvasWidth);
        shot(QStringLiteral("toolbox_folded"));
        click("libFold");
        QVERIFY(!pLibrary->folded());
        QCOMPARE(pLibrary->width(), nWidth);
        QVERIFY(find<QPushButton>("lib_shape")->isVisible());
    }
};

QTEST_MAIN(TstUiToolbox)
#include "tst_ui_toolbox.moc"
