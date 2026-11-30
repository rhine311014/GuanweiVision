// 20261126 ZJH P6b 检测工具的调机画面（docs/12）：工具库里加斑点，区域跟随定位、在图上拖（矩形、圆、圆环）、
// 掩模页画笔涂掉（跟着区域走）、改参数和按钮都能撤销重做、每个控件有悬停说明；设了 GW_UI_SHOTS 时截一张调机画面；
// 量已知尺寸算比例（品种标定、相机像素当量），工具库里没有“像素转物理”；点胶：画胶路（Ctrl 点圆弧点）、拖点、
// 沿胶自动描（最后跑：换成一张胶圈的图）
#include <QtTest>

#include <QAbstractButton>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QTabWidget>
#include <algorithm>
#include <cmath>

#include "AppController.h"
#include "ImageCanvas.h"
#include "MainWindow.h"
#include "SetupView.h"
#include "Theme.h"
#include "gw/acq/ImageFile.h"
#include "gw/core/FakePlc.h"
#include "gw/core/Follow.h"
#include "gw/core/Region.h"

using namespace gw;

class TstUiInspect : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_tmp;  // 20261126 ZJH 数据根
    std::unique_ptr<AppController> m_pCtrl;
    std::unique_ptr<MainWindow> m_pWindow;
    int m_nShape = 0;  // 20261126 ZJH 训练好的轮廓匹配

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
        QVERIFY2(nIndex >= 0, qPrintable(strData));
        pCombo->setCurrentIndex(nIndex);
        Q_EMIT pCombo->activated(nIndex);
        QCoreApplication::processEvents();
    }

    // 20261126 ZJH 右栏切到某一页
    void showTab(const QString& strPage) {
        auto* pTabs = find<QTabWidget>("toolTabs");
        QVERIFY2(pTabs && find(strPage), qPrintable(strPage));
        pTabs->setCurrentWidget(find(strPage));
        QCoreApplication::processEvents();
    }

    // 20261126 ZJH 看得见的可交互控件都要有悬停说明；返回缺的
    QStringList missingTips() {
        QStringList listMissing;
        for (QWidget* pWidget : m_pWindow->findChildren<QWidget*>()) {
            const bool bInteractive = qobject_cast<QAbstractButton*>(pWidget) || qobject_cast<QComboBox*>(pWidget) ||
                                      qobject_cast<QLineEdit*>(pWidget) || qobject_cast<QAbstractSpinBox*>(pWidget);
            if (bInteractive && pWidget->isVisible() && !pWidget->objectName().isEmpty() &&
                !pWidget->objectName().startsWith(QStringLiteral("qt_")) && pWidget->toolTip().isEmpty()) {
                listMissing << pWidget->objectName();
            }
        }
        return listMissing;
    }

    // 20261126 ZJH 某工具在当前品种里的参数
    ParamSet paramsOf(int nToolId) { return m_pCtrl->paramsOf(*findTool(m_pCtrl->doc()->project, nToolId)); }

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
        m_pWindow->resize(1440, 860);
        m_pWindow->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_pWindow.get()));
        QString strErr;
        QVERIFY2(m_pCtrl->newProject("检测工具", "φ8 小件", {{"工位1", 1}}, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        // 20261126 ZJH 先训练一个轮廓匹配，后面的检测工具跟随它
        m_pCtrl->selectTool(m_pCtrl->currentShot()->listTools[0].nId);
        QVERIFY2(m_pCtrl->addTool("shape", strErr), qPrintable(strErr));
        m_nShape = m_pCtrl->currentToolId();
        QVERIFY2(m_pCtrl->runAction(m_nShape, "fitbox", strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->runAction(m_nShape, "train", strErr), qPrintable(strErr));
        QCoreApplication::processEvents();
    }

    // 20261126 ZJH 斑点：加在定位后面自动跟随；区域在图上拖、换圆和圆环；掩模页画笔涂掉、撤销重做；〔按这张定灰度〕
    void blobSetup() {
        QString strErr;
        m_pCtrl->selectTool(m_nShape);
        QVERIFY2(m_pCtrl->addTool("blob", strErr), qPrintable(strErr));
        const int nBlob = m_pCtrl->currentToolId();
        QCoreApplication::processEvents();
        // 20261126 ZJH 跟随定位；区域摆在图中间（件坐标原点附近），钉图上跑成了，件上的孔是一个暗斑点
        QCOMPARE(FrameRef::fromParam(paramsOf(nBlob).text("frame")).nLocatorId, m_nShape);
        QVERIFY(m_pCtrl->toolRun(nBlob));
        QVERIFY2(m_pCtrl->toolRun(nBlob)->result.ok(), qPrintable(m_pCtrl->toolRun(nBlob)->result.strReason));
        // 20261126 ZJH 画布上是可拖的区域（矩形）
        auto* pCanvas = find<ImageCanvas>("canvas");
        QCOMPARE(pCanvas->editShape().eKind, EditShape::Kind::Rect);
        QVERIFY(pCanvas->editShape().bRegion);
        const QPointF ptC = pCanvas->editShape().ptCenter;
        // 20261126 ZJH 拖整块：图上挪 (20, 10)，参数存在定位坐标里，画出来跟着挪
        drag(ptC, ptC + QPointF(20, 10));
        QVERIFY2(
            QLineF(pCanvas->editShape().ptCenter, ptC + QPointF(20, 10)).length() < 1.5,
            qPrintable(
                QStringLiteral("%1,%2").arg(pCanvas->editShape().ptCenter.x()).arg(pCanvas->editShape().ptCenter.y())));
        QCOMPARE(FrameRef::fromParam(paramsOf(nBlob).text("frame")).nLocatorId, m_nShape);
        // 20261126 ZJH 撤销回原处：一次拖动的几下挪在 300 ms 内并成一步；机器忙、两下隔过 300 ms 时是两步，再撤一次
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        if (QLineF(find<ImageCanvas>("canvas")->editShape().ptCenter, ptC).length() >= 0.5) {
            QVERIFY(m_pCtrl->undo());
            QCoreApplication::processEvents();
        }
        QVERIFY(QLineF(find<ImageCanvas>("canvas")->editShape().ptCenter, ptC).length() < 0.5);
        // 20261126 ZJH 换成圆：画布上是圆，拖半径手柄改半径
        choose("param_region", "circle");
        QCOMPARE(paramsOf(nBlob).text("region"), QStringLiteral("circle"));
        QCOMPARE(pCanvas->editShape().eKind, EditShape::Kind::Circle);
        const double dR = pCanvas->editShape().dROut;
        drag(ptC + QPointF(dR, 0), ptC + QPointF(dR + 15, 0));
        QVERIFY2(std::abs(paramsOf(nBlob).number("rOut") - (dR + 15)) < 1.5,
                 qPrintable(QString::number(paramsOf(nBlob).number("rOut"))));
        // 20261126 ZJH 换成圆环：内外两个手柄
        choose("param_region", "ring");
        QCOMPARE(pCanvas->editShape().eKind, EditShape::Kind::Annulus);
        QVERIFY(m_pCtrl->toolRun(nBlob)->result.ok());
        choose("param_region", "rect");
        // 20261126 ZJH 掩模页：涂掉一笔，存在区域坐标里；笔数显示；撤销没了、重做回来
        showTab("pageMask");
        click("brushPaint");
        QCOMPARE(pCanvas->brushMode(), 1);
        const QPointF ptCenterNow = pCanvas->editShape().ptCenter;
        drag(ptCenterNow, ptCenterNow + QPointF(30, 0));
        click("brushPaint");  // 20261126 ZJH 收起画笔
        const QList<RegionMaskDot> listMask = regionMaskOf(paramsOf(nBlob));
        QVERIFY(!listMask.isEmpty());
        QVERIFY2(std::abs(listMask.first().pt.x()) < 1.5 && std::abs(listMask.first().pt.y()) < 1.5,
                 qPrintable(QStringLiteral("%1,%2").arg(listMask.first().pt.x()).arg(listMask.first().pt.y())));
        QVERIFY(!pCanvas->editShape().listMask.isEmpty());
        QVERIFY(find<QLabel>("maskNote")->text().contains(QStringLiteral("个点")));
        QVERIFY(m_pCtrl->undo());
        QVERIFY(regionMaskOf(paramsOf(nBlob)).isEmpty());
        QVERIFY(m_pCtrl->redo());
        QCOMPARE(regionMaskOf(paramsOf(nBlob)).size(), listMask.size());
        // 20261126 ZJH 评审改：拖右下角把框加大（中心跟着挪），掩模在图上的位置不动
        {
            const QPointF ptMaskBefore = pCanvas->editShape().listMask.first().pt;
            const EditShape shapeNow = pCanvas->editShape();
            const QPointF ptCorner =
                shapeNow.ptCenter + QPointF(shapeNow.dW / 2, shapeNow.dH / 2);  // 20261126 ZJH 方向 0
            drag(ptCorner, ptCorner + QPointF(40, 30));
            QVERIFY(std::abs(pCanvas->editShape().dW - shapeNow.dW - 40) < 2);
            const QPointF ptMaskAfter = pCanvas->editShape().listMask.first().pt;
            QVERIFY2(QLineF(ptMaskBefore, ptMaskAfter).length() < 0.5, qPrintable(QStringLiteral("%1,%2 → %3,%4")
                                                                                      .arg(ptMaskBefore.x())
                                                                                      .arg(ptMaskBefore.y())
                                                                                      .arg(ptMaskAfter.x())
                                                                                      .arg(ptMaskAfter.y())));
            QVERIFY(m_pCtrl->undo());
        }
        click("btnMaskClear");
        QVERIFY(regionMaskOf(paramsOf(nBlob)).isEmpty());
        // 20261126 ZJH 参数页：怎么分改成和周围比，〔按这张定灰度〕改回固定灰度，撤销回和周围比
        showTab("pageBasic");
        choose("param_method", "local");
        QVERIFY(find("row_localDiff")->isVisible());
        QVERIFY(!find("row_grayLo")->isVisible());
        click("act_fixGray");
        QCOMPARE(paramsOf(nBlob).text("method"), QStringLiteral("fixed"));
        QVERIFY(m_pCtrl->undo());
        QCOMPARE(paramsOf(nBlob).text("method"), QStringLiteral("local"));
        choose("param_method", "auto");
        QVERIFY2(missingTips().isEmpty(), qPrintable(missingTips().join(',')));
        shot(QStringLiteral("p6b_blob_setup"));
    }

    // 20261126 ZJH 读码、字符识别的区域（docs/12 第 2、6、9 节）：加在定位后面自动跟随；矩形在图上拖、拖上边外的圆点转方向
    // （存在定位坐标里），换圆、圆环拖半径；每一步能撤销；有掩模页；步骤条里算“测量”
    void codeOcrRegions_data() {
        QTest::addColumn<QString>("type");
        QTest::newRow("读码") << "code";
        QTest::newRow("字符识别") << "ocr";
    }
    void codeOcrRegions() {
        QFETCH(QString, type);
        QString strErr;
        m_pCtrl->selectTool(m_nShape);
        QVERIFY2(m_pCtrl->addTool(type, strErr), qPrintable(strErr));
        const int nTool = m_pCtrl->currentToolId();
        QCoreApplication::processEvents();
        QCOMPARE(FrameRef::fromParam(paramsOf(nTool).text("frame")).nLocatorId, m_nShape);
        QVERIFY(m_pCtrl->toolRun(nTool));
        QVERIFY2(m_pCtrl->toolRun(nTool)->result.ok(), qPrintable(m_pCtrl->toolRun(nTool)->result.strReason));
        auto* pCanvas = find<ImageCanvas>("canvas");
        QCOMPARE(pCanvas->editShape().eKind, EditShape::Kind::Rect);
        QVERIFY(pCanvas->editShape().bRegion);
        QVERIFY(find("pageMask"));
        const int nUndo = m_pCtrl->session().undoCount();
        // 20261126 ZJH 拖整块挪 (25, -15)
        const QPointF ptC = pCanvas->editShape().ptCenter;
        drag(ptC, ptC + QPointF(25, -15));
        QVERIFY(QLineF(pCanvas->editShape().ptCenter, ptC + QPointF(25, -15)).length() < 1.5);
        QCOMPARE(FrameRef::fromParam(paramsOf(nTool).text("frame")).nLocatorId, m_nShape);
        // 20261126 ZJH 拖转方向圆点（上边中点再往外 24 个窗口像素）到中心的左上方：转成逆时针 30°
        {
            const EditShape shapeNow = pCanvas->editShape();
            const QPointF ptTop = shapeNow.ptCenter - QPointF(0, shapeNow.dH / 2);
            const QPoint ptA = (pCanvas->toWidget(ptTop) - QPointF(0, 24)).toPoint();
            const QPointF ptAim = shapeNow.ptCenter + QPointF(-std::sin(M_PI / 6), -std::cos(M_PI / 6)) * 80;
            const QPoint ptB = pCanvas->toWidget(ptAim).toPoint();
            QTest::mousePress(pCanvas, Qt::LeftButton, {}, ptA);
            QTest::mouseMove(pCanvas, (ptA + ptB) / 2);
            QTest::mouseMove(pCanvas, ptB);
            QTest::mouseRelease(pCanvas, Qt::LeftButton, {}, ptB);
            QCoreApplication::processEvents();
            QVERIFY2(std::abs(pCanvas->editShape().dAngleDeg - 30) < 2,
                     qPrintable(QString::number(pCanvas->editShape().dAngleDeg)));
            // 20261126 ZJH 参数存在定位坐标里：件角度 + 参数角度 = 图上的角度
            QVERIFY(m_pCtrl->toolRun(nTool)->result.ok());
        }
        // 20261126 ZJH 换圆、拖半径；换圆环
        choose("param_region", "circle");
        QCOMPARE(pCanvas->editShape().eKind, EditShape::Kind::Circle);
        const QPointF ptCircle = pCanvas->editShape().ptCenter;
        const double dR = pCanvas->editShape().dROut;
        drag(ptCircle + QPointF(dR, 0), ptCircle + QPointF(dR + 12, 0));
        QVERIFY2(std::abs(paramsOf(nTool).number("rOut") - (dR + 12)) < 1.5,
                 qPrintable(QString::number(paramsOf(nTool).number("rOut"))));
        choose("param_region", "ring");
        QCOMPARE(pCanvas->editShape().eKind, EditShape::Kind::Annulus);
        QVERIFY2(m_pCtrl->toolRun(nTool)->result.ok(), qPrintable(m_pCtrl->toolRun(nTool)->result.strReason));
        // 20261126 ZJH 一步步撤回去：区域回到加工具时的矩形、原处
        while (m_pCtrl->session().undoCount() > nUndo) {
            QVERIFY(m_pCtrl->undo());
        }
        QCoreApplication::processEvents();
        QCOMPARE(paramsOf(nTool).text("region"), QStringLiteral("rect"));
        QCOMPARE(find<ImageCanvas>("canvas")->editShape().eKind, EditShape::Kind::Rect);
        QVERIFY(QLineF(find<ImageCanvas>("canvas")->editShape().ptCenter, ptC).length() < 0.5);
        // 20261126 ZJH 读码有〔按这张学〕；字符识别选自己训的字库后出“这张图上的字”和三个训练按钮
        if (type == QStringLiteral("code")) {
            QVERIFY(find("act_learn"));
        } else {
            QVERIFY(!find("row_sampleText")->isVisible());
            choose("param_reader", "custom");
            QVERIFY(find("row_sampleText")->isVisible());
            QVERIFY(find("act_addSample") && find("act_trainFont") && find("act_clearSamples"));
            QVERIFY(m_pCtrl->undo());
        }
        QVERIFY2(missingTips().isEmpty(), qPrintable(missingTips().join(',')));
        shot(QStringLiteral("p6b_%1_region").arg(type));
        // 20261126 ZJH 删掉，不影响后面的用例
        QVERIFY(m_pCtrl->undo());
        QVERIFY(!findTool(m_pCtrl->doc()->project, nTool));
    }

    // 20261126 ZJH 浓淡检测：加在定位后面自动跟随；有区域和掩模页；〔记下好件〕记进品种、出和好件差，能撤销
    void shadingSetup() {
        QString strErr;
        m_pCtrl->selectTool(m_nShape);
        QVERIFY2(m_pCtrl->addTool("shading", strErr), qPrintable(strErr));
        const int nShading = m_pCtrl->currentToolId();
        QCoreApplication::processEvents();
        QCOMPARE(FrameRef::fromParam(paramsOf(nShading).text("frame")).nLocatorId, m_nShape);
        QVERIFY2(m_pCtrl->toolRun(nShading)->result.ok(), qPrintable(m_pCtrl->toolRun(nShading)->result.strReason));
        QVERIFY(find<ImageCanvas>("canvas")->editShape().bRegion);
        QVERIFY(find("pageMask") && find("param_brightLevel") && find("param_darkLevel"));
        QVERIFY(!find("param_goodMean"));  // 20261126 ZJH 好件值按钮记，不出格子
        click("act_learnGood");
        QVERIFY(paramsOf(nShading).number("goodMean") > 0);
        bool bDiff = false;
        for (const ItemValue& item : m_pCtrl->toolRun(nShading)->result.listItems) {
            bDiff = bDiff || (item.strKey == QStringLiteral("diffGood") && std::abs(item.dValue) < 0.01);
        }
        QVERIFY(bDiff);
        QVERIFY(m_pCtrl->undo());
        QVERIFY(paramsOf(nShading).number("goodMean") < 0);
        QVERIFY(m_pCtrl->redo());
        QVERIFY2(missingTips().isEmpty(), qPrintable(missingTips().join(',')));
        shot(QStringLiteral("p6b_shading_setup"));
    }

    // 20261126 ZJH 几何运算：算什么换了，下拉跟着换成选点 / 线 / 圆；下拉只列排在前面、给得出所需几何的工具；
    // 选两个找圆算圆心距（同一个孔，距离 0）；画出量的那一段；能撤销
    void geometrySetup() {
        QString strErr;
        m_pCtrl->selectTool(m_nShape);
        QVERIFY2(m_pCtrl->addTool("circle", strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->runAction(m_pCtrl->currentToolId(), "snap", strErr), qPrintable(strErr));
        const int nCircle = m_pCtrl->currentToolId();
        QVERIFY2(m_pCtrl->addTool("geometry", strErr), qPrintable(strErr));
        const int nGeo = m_pCtrl->currentToolId();
        QCoreApplication::processEvents();
        QVERIFY(find("row_pointA")->isVisible() && find("row_pointB")->isVisible());
        QVERIFY(!find("row_lineA")->isVisible() && !find("row_circleA")->isVisible());
        // 20261126 ZJH 点的下拉里有轮廓匹配、找圆、斑点、浓淡检测没有
        auto* pPointA = find<QComboBox>("param_pointA");
        QVERIFY(pPointA->findData(QStringLiteral("tool:%1").arg(m_nShape)) >= 0);
        QVERIFY(pPointA->findData(QStringLiteral("tool:%1").arg(nCircle)) >= 0);
        choose("param_op", "c2c");
        QVERIFY(find("row_circleA")->isVisible() && !find("row_pointA")->isVisible());
        choose("param_circleA", QStringLiteral("tool:%1").arg(nCircle));
        choose("param_circleB", QStringLiteral("tool:%1").arg(nCircle));
        const ToolRun* pRun = m_pCtrl->toolRun(nGeo);
        QVERIFY2(pRun && pRun->result.ok(), qPrintable(pRun ? pRun->result.strReason : QString()));
        QVERIFY(std::abs(pRun->result.listItems.first().dValue) < 1e-9);
        // 20261126 ZJH 换点到点：第一个点选轮廓匹配、第二个点选找圆（定位点到孔心）
        choose("param_op", "p2p");
        choose("param_pointA", QStringLiteral("tool:%1").arg(m_nShape));
        choose("param_pointB", QStringLiteral("tool:%1").arg(nCircle));
        pRun = m_pCtrl->toolRun(nGeo);
        QVERIFY2(pRun->result.ok(), qPrintable(pRun->result.strReason));
        QVERIFY(pRun->result.listItems.first().dValue > 10);
        QVERIFY(!pRun->result.listGraphics.isEmpty());
        QVERIFY2(missingTips().isEmpty(), qPrintable(missingTips().join(',')));
        shot(QStringLiteral("p6b_geometry_setup"));
        QVERIFY(m_pCtrl->undo());
        QCOMPARE(paramsOf(nGeo).text("pointB"), QString());
    }

    // 20261126 ZJH 量已知尺寸算（docs/12 第 7 节）：卡尺边对量到宽度 w 像素，真实 2.6 mm → 品种标定横竖都是 2.6 / w；
    // 能撤销；图像源那边算的填进相机像素当量；没量到长度时按钮不可点、说怎么办；工具库里没有“像素转物理”
    void knownSize() {
        QString strErr;
        for (const ToolTypeInfo& info : m_pCtrl->registry().all()) {
            QVERIFY2(info.strType != QStringLiteral("calib"), "像素转物理不该在工具库里");
        }
        m_pCtrl->selectTool(m_nShape);
        QVERIFY2(m_pCtrl->addTool("caliper", strErr), qPrintable(strErr));
        const int nCaliper = m_pCtrl->currentToolId();
        QVERIFY2(m_pCtrl->runAction(nCaliper, "autopair", strErr), qPrintable(strErr));
        double dWidth = 0;
        for (const ItemValue& item : m_pCtrl->toolRun(nCaliper)->result.listItems) {
            dWidth = item.strKey == QStringLiteral("width") ? item.dValue : dWidth;
        }
        QVERIFY(dWidth > 5);
        // 20261126 ZJH 拍照位设置里的〔量已知尺寸算〕：小框里选卡尺、填 2.6 mm
        m_pCtrl->selectShot(m_pCtrl->currentShotId());
        QCoreApplication::processEvents();
        click("btnKnownSizeRecipe");
        auto* pTool = find<QComboBox>("dlgKnownTool");
        QVERIFY(pTool);
        const int nIndex = pTool->findData(nCaliper);
        QVERIFY2(nIndex >= 0, qPrintable(QString::number(pTool->count())));
        pTool->setCurrentIndex(nIndex);
        find<QDoubleSpinBox>("dlgKnownMm")->setValue(2.6);
        QVERIFY2(missingTips().isEmpty(), qPrintable(missingTips().join(',')));
        shot(QStringLiteral("p6b_known_size"));
        click("btnKnownSizeApply");
        const Recipe& recipe = m_pCtrl->doc()->mapRecipes.value(m_pCtrl->currentRecipeNo());
        QVERIFY2(std::abs(recipe.dMmPerPxX - 2.6 / dWidth) < 1e-9, qPrintable(QString::number(recipe.dMmPerPxX)));
        QCOMPARE(recipe.dMmPerPxY, recipe.dMmPerPxX);
        QVERIFY(m_pCtrl->undo());
        QCOMPARE(m_pCtrl->doc()->mapRecipes.value(m_pCtrl->currentRecipeNo()).dMmPerPxX, 0.0);
        // 20261126 ZJH 图像源里的〔量已知尺寸算〕：填进相机像素当量
        m_pCtrl->selectTool(m_pCtrl->currentShot()->listTools[0].nId);
        QCoreApplication::processEvents();
        click("btnKnownSizeCamera");
        auto* pToolCam = find<QComboBox>("dlgKnownTool");
        pToolCam->setCurrentIndex(pToolCam->findData(nCaliper));
        find<QDoubleSpinBox>("dlgKnownMm")->setValue(1.3);
        click("btnKnownSizeApply");
        const int nCamera = m_pCtrl->currentCameraId();
        for (const Camera& camera : m_pCtrl->doc()->project.listCameras) {
            if (camera.nId == nCamera) {
                QVERIFY2(std::abs(camera.dMmPerPxX - 1.3 / dWidth) < 1e-9,
                         qPrintable(QString::number(camera.dMmPerPxX)));
            }
        }
        QVERIFY(m_pCtrl->undo());
        // 20261126 ZJH 真实尺寸 0：算不了，说原因
        QVERIFY(!m_pCtrl->applyKnownSize(nCaliper, 0, false, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("大于 0")), qPrintable(strErr));
        // 20261126 ZJH 卡尺改成单边：没有宽度，列表里没有它
        QVERIFY(
            m_pCtrl->setParam(nCaliper, QStringLiteral("mode"), JsonNode::string(QStringLiteral("single")), strErr));
        for (const AppController::KnownSizeSource& source : m_pCtrl->knownSizeSources()) {
            QVERIFY(source.nToolId != nCaliper);
        }
        QVERIFY(!m_pCtrl->applyKnownSize(nCaliper, 2.6, false, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("没量到长度")), qPrintable(strErr));
    }

    // 20261126 ZJH 点胶（最后跑：相机换成一张胶圈的图）：加在图像源后面不跟随；〔画胶路〕点四个点（上下两个按住 Ctrl
    // 是圆弧点）右键结束、勾首尾相连 → 每把都量到、胶宽 ≈ 10、没断；拖一个点、撤销；〔沿胶自动描〕框住整圈描出一圈
    void glueSetup() {
        QString strErr;
        // 20261126 ZJH 一圈亮胶：圆心 (450, 290)、中线半径 100、宽 10
        const Image img = Image::create(900, 580, PixelFormat::Mono8, [](int, uchar* p, qsizetype nStride) {
            for (int y = 0; y < 580; ++y) {
                for (int x = 0; x < 900; ++x) {
                    p[y * nStride + x] = std::abs(std::hypot(x - 450.0, y - 290.0) - 100) <= 5 ? 210 : 70;
                }
            }
        });
        const QString strPath = m_tmp.filePath("glue.png");
        QVERIFY2(writeImageFile(img, strPath, strErr), qPrintable(strErr));
        const int nSource = m_pCtrl->currentShot()->listTools[0].nId;
        m_pCtrl->selectTool(nSource);
        QVERIFY2(m_pCtrl->setCameraSource(m_pCtrl->currentCameraId(), strPath, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->grab(strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->addTool("glue", strErr), qPrintable(strErr));
        const int nGlue = m_pCtrl->currentToolId();
        QCoreApplication::processEvents();
        QCOMPARE(m_pCtrl->toolRun(nGlue)->result.nStatus, tool_status::s_nNotTrained);
        // 20261126 ZJH 画胶路
        click("btnDrawPath");
        auto* pCanvas = find<ImageCanvas>("canvas");
        QCOMPARE(pCanvas->drawMode(), 3);
        for (const auto& [ptImage, bArc] : {std::pair{QPointF(550, 290), false}, std::pair{QPointF(450, 190), true},
                                            std::pair{QPointF(350, 290), false}, std::pair{QPointF(450, 390), true}}) {
            QTest::mouseClick(pCanvas, Qt::LeftButton, bArc ? Qt::ControlModifier : Qt::KeyboardModifiers(),
                              pCanvas->toWidget(ptImage).toPoint());
        }
        QTest::mouseClick(pCanvas, Qt::RightButton, {}, pCanvas->toWidget(QPointF(450, 390)).toPoint());
        QCoreApplication::processEvents();
        QCOMPARE(pCanvas->drawMode(), 0);
        QCOMPARE(pCanvas->editShape().eKind, EditShape::Kind::Path);
        QCOMPARE(pCanvas->editShape().listPath.size(), 4);
        QVERIFY(pCanvas->editShape().listPath[1].bArc && !pCanvas->editShape().listPath[2].bArc);
        auto* pClosed = find<QCheckBox>("param_closed");
        QVERIFY(pClosed);
        pClosed->setChecked(true);
        QCoreApplication::processEvents();
        const auto valueOf = [&](const char* pKey) {
            for (const ItemValue& item : m_pCtrl->toolRun(nGlue)->result.listItems) {
                if (item.strKey == QLatin1String(pKey)) {
                    return item.dValue;
                }
            }
            return std::nan("");
        };
        QVERIFY2(m_pCtrl->toolRun(nGlue)->result.ok(), qPrintable(m_pCtrl->toolRun(nGlue)->result.strReason));
        QCOMPARE(valueOf("breakCount"), 0.0);
        // 20261126 ZJH 画的点有一两像素误差，胶路半径差一点不影响胶宽
        QVERIFY2(std::abs(valueOf("minWidth") - 10) < 1.0 && std::abs(valueOf("maxWidth") - 10) < 1.0,
                 qPrintable(QStringLiteral("%1 %2").arg(valueOf("minWidth")).arg(valueOf("maxWidth"))));
        shot(QStringLiteral("p6b_glue_setup"));
        // 20261126 ZJH 拖右边那个点往外 30：胶路偏出去，最大偏位变大；撤销回来
        const double dOffsetBefore = valueOf("maxOffset");
        const QPointF ptRight = pCanvas->editShape().listPath[0].pt;
        drag(ptRight, ptRight + QPointF(30, 0));
        QVERIFY(std::abs(pCanvas->editShape().listPath[0].pt.x() - ptRight.x() - 30) < 1.5);
        QVERIFY(valueOf("maxOffset") > dOffsetBefore + 5 || valueOf("breakCount") > 0);
        QVERIFY(m_pCtrl->undo());
        QCoreApplication::processEvents();
        QVERIFY(std::abs(find<ImageCanvas>("canvas")->editShape().listPath[0].pt.x() - ptRight.x()) < 0.5);
        // 20261126 ZJH 沿胶自动描：按下后框住整圈
        click("act_autotrace");
        QCOMPARE(pCanvas->drawMode(), 4);
        drag(QPointF(320, 160), QPointF(580, 420));
        QCOMPARE(pCanvas->drawMode(), 0);
        QVERIFY(paramsOf(nGlue).boolean("closed"));
        QVERIFY(std::abs(paramsOf(nGlue).number("glueWidth") - 10) < 2);
        QVERIFY2(m_pCtrl->toolRun(nGlue)->result.ok(), qPrintable(m_pCtrl->toolRun(nGlue)->result.strReason));
        QCOMPARE(valueOf("breakCount"), 0.0);
        QVERIFY2(missingTips().isEmpty(), qPrintable(missingTips().join(',')));
        shot(QStringLiteral("p6b_glue_traced"));
        // 20261126 ZJH 评审改：现在钉的是胶圈图，前面跟随轮廓匹配的浓淡检测找不到件；按〔记下好件〕要明确报失败，
        // 不能在错的位置量了存成好件值
        int nShading = 0;
        for (const ToolEntry& tool : m_pCtrl->currentShot()->listTools) {
            nShading = tool.strType == QStringLiteral("shading") ? tool.nId : nShading;
        }
        QVERIFY(nShading > 0);
        const double dGoodBefore = paramsOf(nShading).number("goodMean");
        QVERIFY(!m_pCtrl->runAction(nShading, "learnGood", strErr));
        QVERIFY2(strErr.contains(QStringLiteral("没找到")), qPrintable(strErr));
        QCOMPARE(paramsOf(nShading).number("goodMean"), dGoodBefore);
    }

    // 20261126 ZJH 深度学习（有本机测试模型包才跑）：〔导入模型包〕选目录导入异常检测包，右栏显示包名和种类、
    // 只显示异常检测用的参数；钉图上跑成了；撤销回到没导入；〔存图给标注〕选目录存一张
    void dlSetup() {
        QString strPackage = qEnvironmentVariable("GW_DL_PACKAGES");
        if (strPackage.isEmpty()) {
            strPackage = QStringLiteral("E:/DevelopmentTools/QuartzDeepLearningTool/testdata/_deploy_out");
        }
        strPackage += QStringLiteral("/异常检测（含缺陷样本）_20260923-004148");
        if (!QFileInfo::exists(strPackage + QStringLiteral("/manifest.json"))) {
            QSKIP("没有异常检测测试包");
        }
        QString strErr;
        m_pCtrl->selectTool(m_pCtrl->currentShot()->listTools[0].nId);
        QVERIFY2(m_pCtrl->addTool("dl", strErr), qPrintable(strErr));
        const int nDl = m_pCtrl->currentToolId();
        QCoreApplication::processEvents();
        QVERIFY(find<QLabel>("dlPackage")->text().contains(QStringLiteral("还没导入")));
        auto* pSetup = m_pWindow->findChild<SetupView*>();
        pSetup->setPathPicker([strPackage](bool, const QString&) { return strPackage; });
        click("act_import");
        QVERIFY2(m_pCtrl->toolRun(nDl) && m_pCtrl->toolRun(nDl)->result.ok(),
                 qPrintable(m_pCtrl->toolRun(nDl) ? m_pCtrl->toolRun(nDl)->result.strReason : QString()));
        QVERIFY2(find<QLabel>("dlPackage")->text().contains(QStringLiteral("异常检测")),
                 qPrintable(find<QLabel>("dlPackage")->text()));
        QVERIFY(find("row_anomalyThreshold")->isVisible() && !find("row_goodClass")->isVisible());
        QVERIFY(paramsOf(nDl).text("packageDir").isEmpty());
        QVERIFY2(missingTips().isEmpty(), qPrintable(missingTips().join(',')));
        shot(QStringLiteral("p6b_dl_setup"));
        // 20261126 ZJH 存图给标注
        const QString strLabelDir = m_tmp.filePath("标注");
        pSetup->setPathPicker([strLabelDir](bool, const QString&) { return strLabelDir; });
        click("act_saveLabel");
        QCOMPARE(QDir(strLabelDir).entryList({QStringLiteral("*.png")}).size(), 1);
        pSetup->setPathPicker({});
        // 20261126 ZJH 撤销：先撤存图目录，再撤导入
        QVERIFY(m_pCtrl->undo());
        QVERIFY(m_pCtrl->undo());
        QCOMPARE(paramsOf(nDl).text("package"), QString());
        QCOMPARE(m_pCtrl->toolRun(nDl)->result.nStatus, tool_status::s_nNotTrained);
    }

    // 20261129 ZJH 异常检测（docs/21，有本机测试模型包才跑）：工具库「检测」里加上，右栏说还没导入；〔导入模型包〕后
    // 右栏写包名和包里的线、钉图上跑成了、图上有热力图；每个控件有悬停说明；〔存图给标注〕存摆正的区域；撤销回到没导入
    void anomalySetup() {
        QString strPackage = qEnvironmentVariable("GW_DL_PACKAGES");
        if (strPackage.isEmpty()) {
            strPackage = QStringLiteral("E:/DevelopmentTools/QuartzDeepLearningTool/testdata/_deploy_out");
        }
        strPackage += QStringLiteral("/异常检测（含缺陷样本）_20260923-004148");
        if (!QFileInfo::exists(strPackage + QStringLiteral("/manifest.json"))) {
            QSKIP("没有异常检测测试包");
        }
        QString strErr;
        m_pCtrl->selectTool(m_pCtrl->currentShot()->listTools[0].nId);
        QVERIFY2(m_pCtrl->addTool("anomaly", strErr), qPrintable(strErr));
        const int nTool = m_pCtrl->currentToolId();
        QCoreApplication::processEvents();
        QVERIFY(find<QLabel>("dlPackage")->text().contains(QStringLiteral("还没导入")));
        QCOMPARE(m_pCtrl->toolRun(nTool)->result.nStatus, tool_status::s_nNotTrained);
        QVERIFY(find("row_scoreThreshold")->isVisible() && find("row_segThreshold")->isVisible() &&
                find("row_minArea")->isVisible());
        auto* pSetup = m_pWindow->findChild<SetupView*>();
        pSetup->setPathPicker([strPackage](bool, const QString&) { return strPackage; });
        click("act_import");
        QVERIFY2(m_pCtrl->toolRun(nTool) && m_pCtrl->toolRun(nTool)->result.ok(),
                 qPrintable(m_pCtrl->toolRun(nTool) ? m_pCtrl->toolRun(nTool)->result.strReason : QString()));
        QVERIFY2(find<QLabel>("dlPackage")->text().contains(QStringLiteral("包里判异常的分数")),
                 qPrintable(find<QLabel>("dlPackage")->text()));
        const QList<Graphic>& listGraphics = m_pCtrl->toolRun(nTool)->result.listGraphics;
        QVERIFY(std::any_of(listGraphics.begin(), listGraphics.end(),
                            [](const Graphic& g) { return g.eKind == Graphic::Kind::Heatmap; }));
        QVERIFY(paramsOf(nTool).text("packageDir").isEmpty());
        QVERIFY2(missingTips().isEmpty(), qPrintable(missingTips().join(',')));
        shot(QStringLiteral("anomaly_setup"));
        // 20261129 ZJH 存图给标注：存的是区域那么大（缺省 320 × 240）
        const QString strLabelDir = m_tmp.filePath("异常标注");
        pSetup->setPathPicker([strLabelDir](bool, const QString&) { return strLabelDir; });
        click("act_saveLabel");
        const QStringList listSaved = QDir(strLabelDir).entryList({QStringLiteral("*.png")});
        QCOMPARE(listSaved.size(), 1);
        QCOMPARE(QImage(QDir(strLabelDir).filePath(listSaved.first())).size(), QSize(320, 240));
        pSetup->setPathPicker({});
        // 20261129 ZJH 撤销：先撤存图目录，再撤导入
        QVERIFY(m_pCtrl->undo());
        QVERIFY(m_pCtrl->undo());
        QCOMPARE(paramsOf(nTool).text("package"), QString());
        QCOMPARE(m_pCtrl->toolRun(nTool)->result.nStatus, tool_status::s_nNotTrained);
    }
};

QTEST_MAIN(TstUiInspect)
#include "tst_ui_inspect.moc"
