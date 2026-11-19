// 20261119 ZJH 方案文件读写测试（任务 3.1 / 3.2 / 3.6）
// 完成标准：两份样例流程读入再写出逐字节一致；两份样例通过校验
#include <QtTest>

#include "StubUnits.h"
#include "gw/core/FlowIo.h"
#include "gw/core/FlowValidator.h"

// 20261119 ZJH 读样例文件原始字节
static QByteArray readSample(const QString& strName) {
    QFile file(QStringLiteral(GW_TEST_DATA_DIR "/flows/") + strName);
    if (!file.open(QIODevice::ReadOnly)) {
        qWarning("cannot open %s", qPrintable(file.fileName()));
        return {};
    }
    return file.readAll();
}

// 20261119 ZJH 把校验问题拼成一段文字，失败时打印
static QString issuesText(const QList<gw::Status>& listIssues) {
    QStringList listLines;
    for (const gw::Status& st : listIssues) {
        listLines << st.toDebugString();
    }
    return listLines.join('\n');
}

// 20261119 ZJH 方案读写测试类
class TstFlowIo : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261119 ZJH 3.2 完成标准：两份样例读入再写出，逐字节一致
    void samplesRoundTripByteExact_data() {
        QTest::addColumn<QString>("file");
        QTest::newRow("pickAndPlace") << "pickAndPlace.json";
        QTest::newRow("twoCameraAlign") << "twoCameraAlign.json";
    }
    void samplesRoundTripByteExact() {
        QFETCH(QString, file);
        const QByteArray baOriginal = readSample(file);
        QVERIFY(!baOriginal.isEmpty());
        gw::AppDoc doc;
        const gw::Status st = gw::readAppDoc(baOriginal, doc);
        QVERIFY2(st.isOk(), qPrintable(st.toDebugString()));
        const QByteArray baWritten = gw::writeAppDoc(doc);
        // 20261119 ZJH 不一致时找出第一处不同，便于定位
        if (baWritten != baOriginal) {
            qsizetype i = 0;
            while (i < baWritten.size() && i < baOriginal.size() && baWritten[i] == baOriginal[i]) {
                ++i;
            }
            qWarning("first difference at byte %lld:\n--- original\n%s\n--- written\n%s", qlonglong(i),
                     baOriginal.mid(std::max<qsizetype>(0, i - 80), 160).constData(),
                     baWritten.mid(std::max<qsizetype>(0, i - 80), 160).constData());
        }
        QCOMPARE(baWritten, baOriginal);
    }

    // 20261119 ZJH 3.1：七种结构都能表示（样例里有 loop、branch、parallel、continue、stop、setResult、顺序）
    void modelRepresentsAllBlocks() {
        gw::AppDoc docPick, docAlign;
        QVERIFY(gw::readAppDoc(readSample("pickAndPlace.json"), docPick).isOk());
        QVERIFY(gw::readAppDoc(readSample("twoCameraAlign.json"), docAlign).isOk());
        const gw::Flow* pMain = docPick.flow("main");
        QVERIFY(pMain);
        const gw::UnitNode* pLoop = gw::findUnit(pMain->vecBody, "u3");
        QVERIFY(pLoop && pLoop->bHasBody &&
                pLoop->vecBody.size() == 8);  // 20261119 ZJH 循环体直接子单元：u4 u5 u8 u9 u12 u13 u14 u17
        const gw::UnitNode* pBranch = gw::findUnit(pMain->vecBody, "u5");
        QVERIFY(pBranch && pBranch->bHasThen && pBranch->vecThen.empty() && pBranch->vecElse.size() == 2);
        QCOMPARE(gw::findUnit(pMain->vecBody, "u7")->strType, QString("continue"));
        QVERIFY(!gw::findUnit(pMain->vecBody, "u7")->bHasPins);
        const gw::UnitNode* pMatch = gw::findUnit(pMain->vecBody, "u8");
        QCOMPARE(pMatch->optName.value_or(""), QString("找产品"));
        QVERIFY(pMatch->pin("minScore")->bRecipe);
        QCOMPARE(pMatch->pin("minScore")->optOperatorRange->second, 0.9);
        QCOMPARE(pMatch->pin("model")->eKind, gw::BindingKind::File);
        QCOMPARE(pMatch->pin("image")->strLinkUnit, QString("u1"));
        const gw::UnitNode* pParallel = gw::findUnit(docAlign.vecFlows[0].vecBody, "u1");
        QVERIFY(pParallel && pParallel->vecLanes.size() == 2);
        QCOMPARE(gw::findUnit(docAlign.vecFlows[0].vecBody, "u12")->strType, QString("stop"));
    }

    // 20261119 ZJH 3.6 完成标准：两份样例通过校验
    void samplesPassValidation_data() { samplesRoundTripByteExact_data(); }
    void samplesPassValidation() {
        QFETCH(QString, file);
        gw::UnitRegistry registry;
        stub::registerAll(registry);
        gw::AppDoc doc;
        QVERIFY(gw::readAppDoc(readSample(file), doc).isOk());
        const QList<gw::Status> listIssues = gw::validateAppDoc(doc, registry);
        QVERIFY2(listIssues.isEmpty(), qPrintable(issuesText(listIssues)));
    }

    // 20261119 ZJH 不认识的键原样保留，写回时排在已知键之后
    void unknownKeysPreserved() {
        const QByteArray baIn =
            R"({"format":2,"app":{},"flows":[{"id":"f","name":"n","trigger":{},"body":[)"
            R"({"id":"u1","type":"x","ver":1,"future":[1,2],"note":"备注"}],"lane":"A"}],"vendor":{"k":1}})";
        gw::AppDoc doc;
        QVERIFY(gw::readAppDoc(baIn, doc).isOk());
        QCOMPARE(doc.vecExtra.size(), size_t(1));
        QCOMPARE(doc.vecFlows[0].vecExtra.size(), size_t(1));
        QCOMPARE(doc.vecFlows[0].vecBody[0].vecExtra[0].first, QString("future"));
        // 20261119 ZJH 再读一次写出的结果，内容相同
        gw::AppDoc docBack;
        QVERIFY(gw::readAppDoc(gw::writeAppDoc(doc), docBack).isOk());
        QVERIFY(docBack == doc);
        const QByteArray baOut = gw::writeAppDoc(doc);
        QVERIFY(baOut.indexOf("\"note\"") < baOut.indexOf("\"future\""));  // 20261119 ZJH 已知键在前
    }

    // 20261119 ZJH 结构错误：给出路径，已知时指明单元
    void structureErrors_data() {
        QTest::addColumn<QByteArray>("text");
        QTest::addColumn<QString>("reason");
        QTest::addColumn<QString>("unit");
        const QByteArray baHead = R"({"format":2,"app":{},"flows":[{"id":"f","name":"n","trigger":{},"body":[)";
        const QByteArray baTail = "]}]}";
        QTest::newRow("syntax") << QByteArray("{") << "flow.jsonSyntax" << "";
        QTest::newRow("format 3") << QByteArray(R"({"format":3,"app":{},"flows":[]})") << "flow.formatUnsupported"
                                  << "";
        QTest::newRow("no ver") << baHead + R"({"id":"u1","type":"x"})" + baTail << "flow.badStructure" << "u1";
        QTest::newRow("two kinds") << baHead + R"({"id":"u2","type":"x","ver":1,"pins":{"p":{"const":1,"file":"a"}}})" +
                                          baTail
                                   << "flow.badStructure" << "u2";
        QTest::newRow("bad link") << baHead + R"({"id":"u3","type":"x","ver":1,"pins":{"p":{"link":["u1"]}}})" + baTail
                                  << "flow.badStructure" << "u3";
        QTest::newRow("bad operator")
            << baHead + R"({"id":"u4","type":"x","ver":1,"pins":{"p":{"const":1,"operator":[2,1]}}})" + baTail
            << "flow.badStructure" << "u4";
        QTest::newRow("no trigger") << QByteArray(R"({"format":2,"app":{},"flows":[{"id":"f","name":"n","body":[]}]})")
                                    << "flow.badStructure" << "";
    }
    void structureErrors() {
        QFETCH(QByteArray, text);
        QFETCH(QString, reason);
        QFETCH(QString, unit);
        gw::AppDoc doc;
        const gw::Status st = gw::readAppDoc(text, doc);
        QCOMPARE(st.reasonKey(), reason);
        QCOMPARE(st.unitId(), unit);
        QVERIFY(doc.vecFlows.empty());  // 20261119 ZJH 失败时输出被清空
    }

    // 20261119 ZJH 文件读写（原子写）
    void fileRoundTrip() {
        QTemporaryDir tmpDir;
        gw::AppDoc doc;
        QVERIFY(gw::readAppDoc(readSample("twoCameraAlign.json"), doc).isOk());
        const QString strPath = tmpDir.filePath("a.json");
        QVERIFY(gw::writeAppDocFile(strPath, doc).isOk());
        gw::AppDoc docBack;
        QVERIFY(gw::readAppDocFile(strPath, docBack).isOk());
        QVERIFY(docBack == doc);
        QCOMPARE(gw::readAppDocFile(tmpDir.filePath("missing.json"), docBack).reasonKey(), QString("flow.fileRead"));
    }
};

QTEST_GUILESS_MAIN(TstFlowIo)
#include "tst_flow_io.moc"
