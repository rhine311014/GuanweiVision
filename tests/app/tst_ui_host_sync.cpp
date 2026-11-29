// 20261129 ZJH 观微和上位机接口同时开着一个方案（用户 2026-11-29，待确认 R1）：
// 调机时占着调机中标记，上位机改参数失败并说是在调机；生产时上位机改了品种参数，观微自动重新加载
// （正在生产时在两拍之间换，下一拍就用新参数）；加载失败停线报错，不拿旧参数接着做（硬规则 9）。
// 上位机这边用内核的 ProjectStore 照上位机接口的设置扮演（同一套保存、核对、调机中标记）
#include <QtTest>

#include <QJsonDocument>
#include <QJsonObject>

#include "AppController.h"
#include "gw/core/ProjectStore.h"

using namespace gw;

class TstUiHostSync : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_tmp;  // 20261129 ZJH 数据根
    std::unique_ptr<AppController> m_pCtrl;
    QString m_strDir;  // 20261129 ZJH 方案目录
    int m_nFake = 0;  // 20261129 ZJH 假工具（参数“输出值”原样出在结果里，看得出用的是哪份参数）
    QStringList m_listToasts;

    // 20261129 ZJH 扮演上位机接口改品种 nRecipe 里假工具的输出值；bRefuse = 照上位机接口那样调机时不存
    bool hostSetValue(int nRecipe, double dValue, QString& strErr, SaveFail* pFail = nullptr, bool bRefuse = true) {
        ProjectStore store(m_strDir);
        store.setWriterName(QStringLiteral("上位机接口"));
        store.setRefuseWhileTuning(bRefuse);
        store.setLockWaitMs(500);
        OpenResult opened = store.open();
        if (!opened.bOk) {
            strErr = opened.strErr;
            return false;
        }
        JsonNode params = opened.doc.mapRecipes.value(nRecipe).mapToolParams.value(m_nFake);
        if (!params.isObject()) {
            params = JsonNode::object();
        }
        params.set(QStringLiteral("value"), JsonNode::number(dValue));
        if (!setToolParams(opened.doc, nRecipe, m_nFake, params, strErr)) {
            return false;
        }
        const bool bOk = store.save(opened.doc, strErr);
        if (pFail) {
            *pFail = store.lastSaveFail();
        }
        return bOk;
    }

    // 20261129 ZJH 观微文档里品种 nRecipe 假工具的输出值参数
    double docValue(int nRecipe) const {
        const JsonNode params = m_pCtrl->doc()->mapRecipes.value(nRecipe).mapToolParams.value(m_nFake);
        const JsonNode* pValue = params.find(QStringLiteral("value"));
        return pValue ? pValue->toNumber() : -1;
    }

    // 20261129 ZJH 最近一拍里假工具出的值；还没有为 −1
    double lastShotValue() const {
        const auto pOutput = m_pCtrl->lastOutput(m_pCtrl->currentShotId());
        if (!pOutput || pOutput->pResult->listPieces.isEmpty()) {
            return -1;
        }
        for (const ToolRun& run : pOutput->pResult->listPieces.first().listTools) {
            if (run.nToolId == m_nFake && !run.result.listItems.isEmpty()) {
                return run.result.listItems.first().dValue;
            }
        }
        return -1;
    }

private Q_SLOTS:
    void initTestCase() {
        QVERIFY(m_tmp.isValid());
        m_pCtrl = std::make_unique<AppController>(m_tmp.filePath("data"), nullptr, true);
        m_pCtrl->setProductionIntervalMs(50);
        connect(m_pCtrl.get(), &AppController::toast, this,
                [this](const QString& strText) { m_listToasts << strText; });
        QString strErr;
        QVERIFY2(m_pCtrl->newProject("同开", "品种1", {{"工位1", 1}}, strErr), qPrintable(strErr));
        m_pCtrl->selectTool(m_pCtrl->currentShot()->listTools[0].nId);
        QVERIFY2(m_pCtrl->addTool("fake", strErr), qPrintable(strErr));
        m_nFake = m_pCtrl->currentToolId();
        QVERIFY2(m_pCtrl->newRecipe("品种2", true, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->switchRecipe(1, strErr), qPrintable(strErr));
        QVERIFY2(m_pCtrl->session().flush(strErr), qPrintable(strErr));
        m_strDir = m_pCtrl->currentProjectDir();
    }

    // 20261129 ZJH 调机时：观微占着调机中标记，上位机改参数失败、说是在调机，盘上没动
    void setupBlocksHost() {
        QCOMPARE(m_pCtrl->mode(), AppController::Mode::Setup);
        QVERIFY(m_pCtrl->session().tuning());
        QString strErr;
        SaveFail eFail = SaveFail::None;
        QVERIFY(!hostSetValue(1, 5, strErr, &eFail));
        QCOMPARE(eFail, SaveFail::Tuning);
        QVERIFY2(strErr.contains(QStringLiteral("观微正在调机")), qPrintable(strErr));
    }

    // 20261129 ZJH 调机时别的程序（不看调机中标记的）存了：观微这边先不换（人正在调）；回到生产时换上
    void setupDefersReloadUntilProduction() {
        QString strErr;
        QVERIFY2(hostSetValue(2, 7, strErr, nullptr, false), qPrintable(strErr));
        QTest::qWait(400);  // 20261129 ZJH 监视目录、攒一会儿的时间都过了
        QVERIFY(docValue(2) != 7);
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Production, strErr), qPrintable(strErr));
        QVERIFY(!m_pCtrl->session().tuning());
        QTRY_COMPARE_WITH_TIMEOUT(docValue(2), 7.0, 5000);
        QVERIFY(!m_pCtrl->lineStopped());
    }

    // 20261129 ZJH 生产画面（没在跑）：上位机能改，观微自动换上、提示是谁改了哪个品种；再进调机又挡住
    void productionAllowsHost() {
        QCOMPARE(m_pCtrl->mode(), AppController::Mode::Production);
        m_listToasts.clear();
        QString strErr;
        QVERIFY2(hostSetValue(1, 5, strErr), qPrintable(strErr));
        QTRY_COMPARE_WITH_TIMEOUT(docValue(1), 5.0, 5000);
        QVERIFY2(m_listToasts.join('|').contains(QStringLiteral("上位机接口")), qPrintable(m_listToasts.join('|')));
        QVERIFY(!m_pCtrl->session().hasUnsavedChanges());
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Setup, strErr), qPrintable(strErr));
        QVERIFY(m_pCtrl->session().tuning());
        SaveFail eFail = SaveFail::None;
        QVERIFY(!hostSetValue(1, 6, strErr, &eFail));
        QCOMPARE(eFail, SaveFail::Tuning);
        QVERIFY2(m_pCtrl->setMode(AppController::Mode::Production, strErr), qPrintable(strErr));
    }

    // 20261129 ZJH 正在生产时上位机改了当前品种：两拍之间换，之后的拍用新参数；一直在跑、不停线
    void reloadWhileRunning() {
        QString strErr;
        QVERIFY2(m_pCtrl->start(strErr), qPrintable(strErr));
        QTRY_COMPARE_WITH_TIMEOUT(lastShotValue(), 5.0, 10000);
        QVERIFY2(hostSetValue(1, 42, strErr), qPrintable(strErr));
        QTRY_COMPARE_WITH_TIMEOUT(lastShotValue(), 42.0, 10000);
        QVERIFY(m_pCtrl->running());
        QVERIFY(!m_pCtrl->lineStopped());
        QCOMPARE(docValue(1), 42.0);
        // 20261129 ZJH 改别的品种：观微也换上，当前品种照旧
        QVERIFY2(hostSetValue(2, 8, strErr), qPrintable(strErr));
        QTRY_COMPARE_WITH_TIMEOUT(docValue(2), 8.0, 5000);
        QTest::qWait(200);
        QCOMPARE(lastShotValue(), 42.0);
        QVERIFY(m_pCtrl->running());
    }

    // 20261129 ZJH 生产中上位机改的品种读不回来（文件坏了、备份也坏）：停线报错说清品种，不拿旧参数接着做
    void reloadFailureStopsLine() {
        QVERIFY(m_pCtrl->running());
        const QString strRecipe = QDir(m_strDir).filePath(QStringLiteral("recipes/001-品种1/recipe.json"));
        // 20261129 ZJH 造“上位机写了品种 1、可内容坏了”：先把文件写坏，再改保存记录（原子替换，像真保存那样）
        for (const QString& strPath : {strRecipe, strRecipe + QStringLiteral(".bak")}) {
            QFile file(strPath);
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            file.write("{坏的");
        }
        const QString strRecord = QDir(m_strDir).filePath(QStringLiteral("lastsave.json"));
        QFile fileRecord(strRecord);
        QVERIFY(fileRecord.open(QIODevice::ReadOnly));
        QJsonObject objRecord = QJsonDocument::fromJson(fileRecord.readAll()).object();
        fileRecord.close();
        QJsonObject objFiles = objRecord["files"].toObject();
        QJsonObject objEntry = objFiles["recipes/001-品种1/recipe.json"].toObject();
        objEntry["sha256"] = QString(64, QLatin1Char('0'));
        objEntry["by"] = QStringLiteral("上位机接口");
        objFiles["recipes/001-品种1/recipe.json"] = objEntry;
        objRecord["files"] = objFiles;
        {
            QFile fileTmp(strRecord + QStringLiteral(".x"));
            QVERIFY(fileTmp.open(QIODevice::WriteOnly));
            fileTmp.write(QJsonDocument(objRecord).toJson());
        }
        QFile::remove(strRecord);
        QVERIFY(QFile::rename(strRecord + QStringLiteral(".x"), strRecord));
        QTRY_VERIFY_WITH_TIMEOUT(m_pCtrl->lineStopped(), 5000);
        QVERIFY(!m_pCtrl->running());
        QVERIFY2(m_pCtrl->stopReason().contains(QStringLiteral("品种 1")), qPrintable(m_pCtrl->stopReason()));
        QString strWhy;
        QVERIFY(!m_pCtrl->canStart(strWhy));
    }
};

QTEST_MAIN(TstUiHostSync)
#include "tst_ui_host_sync.moc"
