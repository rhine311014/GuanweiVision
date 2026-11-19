// 20261119 ZJH 方案文件用例（docs/04 P0“文件”）：存取往返相等；原子写中途断电；主文件坏读备份；两份都坏拒绝；
// 读到更高 format 拒绝；只写变化的文件；品种改名、删除清旧目录
#include <QtTest>

#include "gw/core/AtomicFile.h"
#include "gw/core/ModelEdit.h"
#include "gw/core/ModelJson.h"
#include "gw/core/ProjectStore.h"

namespace {

// 20261119 ZJH 带一个模板匹配、两个品种、模板文件的方案
gw::Document sampleDoc() {
    QString strErr;
    auto doc = gw::createProject(QStringLiteral("外壳检测线"), QStringLiteral("φ8 小件"),
                                 {{QStringLiteral("工位1"), 1}}, strErr);
    const int nShot = doc->project.listStations[0].listShots[0].nId;
    const int nSource = doc->project.listStations[0].listShots[0].listTools[0].nId;
    const int nTool = gw::insertTool(*doc, nShot, nSource, QStringLiteral("shape"), QStringLiteral("模板匹配"), strErr);
    gw::setToolParams(
        *doc, 1, nTool,
        gw::JsonNode::object({{"minScore", gw::JsonNode::number(0.6)}, {"trained", gw::JsonNode::boolean(true)}}),
        strErr);
    gw::setToolModel(*doc, 1, nTool, QStringLiteral("shm"), QByteArray(4096, 'm'), strErr);
    gw::addRecipe(*doc, QStringLiteral("φ12 大件"), 1, strErr);
    return *doc;
}

// 20261119 ZJH 读整个文件
QByteArray readAll(const QString& strPath) {
    QFile file(strPath);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// 20261119 ZJH 写整个文件
void writeAll(const QString& strPath, const QByteArray& baData) {
    QFile file(strPath);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(baData);
}

}  // namespace

// 20261119 ZJH 方案文件测试类
class TstProjectStore : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261119 ZJH 每个用例后恢复不断电
    void cleanup() { gw::setAtomicWriteFailPointForTest(gw::AtomicWriteFailPoint::None); }

    // 20261119 ZJH 存取往返相等，磁盘布局符合文档
    void roundTrip() {
        QTemporaryDir tmp;
        const gw::Document doc = sampleDoc();
        gw::ProjectStore store(tmp.path());
        QString strErr;
        QVERIFY2(store.save(doc, strErr), qPrintable(strErr));
        QVERIFY(QFile::exists(tmp.filePath("project.json")));
        QVERIFY(QFile::exists(tmp.filePath("recipes/001-φ8 小件/recipe.json")));
        QVERIFY(QFile::exists(tmp.filePath("recipes/001-φ8 小件/models/tool5.shm")));
        QVERIFY(QFile::exists(tmp.filePath("recipes/002-φ12 大件/models/tool5.shm")));  // 20261119 ZJH 复制品种带模板

        gw::ProjectStore store2(tmp.path());
        const gw::OpenResult opened = store2.open();
        QVERIFY2(opened.bOk, qPrintable(opened.strErr));
        QVERIFY(opened.listWarnings.isEmpty());
        QVERIFY(opened.doc == doc);  // 20261119 ZJH 内容完全相等
        // 20261119 ZJH 再存一次：没有变化，什么都不写（不产生 .bak）
        QVERIFY(store2.save(opened.doc, strErr));
        QVERIFY(!QFile::exists(tmp.filePath("project.json.bak")));
    }

    // 20261119 ZJH 只写变化的文件；品种改名换目录，删工具删模板，删品种删目录
    void incrementalSave() {
        QTemporaryDir tmp;
        gw::Document doc = sampleDoc();
        gw::ProjectStore store(tmp.path());
        QString strErr;
        QVERIFY(store.save(doc, strErr));
        const QByteArray baProject = readAll(tmp.filePath("project.json"));

        QVERIFY(gw::renameRecipe(doc, 2, QStringLiteral("大件"), strErr));
        QVERIFY(store.save(doc, strErr));
        QVERIFY(!QFileInfo::exists(tmp.filePath("recipes/002-φ12 大件")));  // 20261119 ZJH 旧目录整个删掉
        QVERIFY(QFile::exists(tmp.filePath("recipes/002-大件/models/tool5.shm")));
        QVERIFY(!QFile::exists(tmp.filePath("project.json.bak")));  // 20261119 ZJH 方案文件没动

        QVERIFY(gw::removeTool(doc, 5, strErr));
        QVERIFY(store.save(doc, strErr));
        QVERIFY(!QFile::exists(tmp.filePath("recipes/001-φ8 小件/models/tool5.shm")));
        QVERIFY(QFile::exists(tmp.filePath("project.json.bak")));  // 20261119 ZJH 方案变了，旧的成了备份
        QCOMPARE(readAll(tmp.filePath("project.json.bak")), baProject);

        QVERIFY(gw::removeRecipe(doc, 2, strErr));
        QVERIFY(store.save(doc, strErr));
        QVERIFY(!QFileInfo::exists(tmp.filePath("recipes/002-大件")));
        QVERIFY(QFileInfo::exists(tmp.filePath("recipes/001-φ8 小件/recipe.json")));
    }

    // 20261119 ZJH 中途断电：临时文件阶段、改名阶段各一次。一次保存同时改方案、品种参数、模板三个文件：
    // 临时文件阶段断电 → 重开是旧的一整套；改名阶段断电（保存日志已放上）→ 重开时补完，是新的一整套，并报警
    // 不能出现方案是新的、模板是旧的这种混合状态
    void powerLoss_data() {
        QTest::addColumn<int>("nPoint");
        QTest::newRow("临时文件阶段") << int(gw::AtomicWriteFailPoint::AfterTempWritten);
        QTest::newRow("改名阶段") << int(gw::AtomicWriteFailPoint::AfterOldRenamed);
    }
    void powerLoss() {
        QFETCH(int, nPoint);
        QTemporaryDir tmp;
        gw::Document doc = sampleDoc();
        QString strErr;
        {
            gw::ProjectStore store(tmp.path());
            QVERIFY(store.save(doc, strErr));
        }
        const gw::Document docV1 = doc;  // 20261119 ZJH 断电前最后一次完整落盘
        QVERIFY(gw::renameStation(doc, doc.project.listStations[0].nId, QStringLiteral("改过的名字"), strErr));
        QVERIFY(gw::setToolParams(doc, 1, 5, gw::JsonNode::object({{"minScore", gw::JsonNode::number(0.7)}}), strErr));
        QVERIFY(gw::setToolModel(doc, 1, 5, QStringLiteral("shm"), QByteArray(4096, 'n'), strErr));
        {
            gw::ProjectStore store(tmp.path());
            QVERIFY(store.open().bOk);
            gw::setAtomicWriteFailPointForTest(static_cast<gw::AtomicWriteFailPoint>(nPoint));
            QVERIFY(!store.save(doc, strErr));  // 20261119 ZJH “断电”
            gw::setAtomicWriteFailPointForTest(gw::AtomicWriteFailPoint::None);
        }
        // 20261119 ZJH 重启后打开
        gw::ProjectStore store(tmp.path());
        const gw::OpenResult opened = store.open();
        QVERIFY2(opened.bOk, qPrintable(opened.strErr));
        if (nPoint == int(gw::AtomicWriteFailPoint::AfterTempWritten)) {
            QVERIFY(opened.doc == docV1);  // 20261119 ZJH 旧的一整套
            QVERIFY(opened.listWarnings.isEmpty());
        } else {
            QVERIFY(opened.doc == doc);  // 20261119 ZJH 补完：新的一整套
            QCOMPARE(opened.listWarnings.size(), 1);
            QVERIFY2(opened.listWarnings[0].startsWith(QStringLiteral("上次保存被打断，已补完")),
                     qPrintable(opened.listWarnings[0]));
        }
        // 20261119 ZJH 不留临时文件和保存日志
        QDirIterator it(tmp.path(), {"*.tmp", "save.journal"}, QDir::Files, QDirIterator::Subdirectories);
        QVERIFY2(!it.hasNext(), qPrintable(it.hasNext() ? it.next() : QString()));
        // 20261119 ZJH 来电后正常保存
        QVERIFY(store.save(doc, strErr));
        QVERIFY(gw::ProjectStore(tmp.path()).open().doc == doc);
    }

    // 20261119 ZJH 提交阶段失败后同一个会话接着保存：先补完上次的，再全部重写，结果正确
    void saveAfterFailedCommit() {
        QTemporaryDir tmp;
        gw::Document doc = sampleDoc();
        QString strErr;
        gw::ProjectStore store(tmp.path());
        QVERIFY(store.save(doc, strErr));
        QVERIFY(gw::renameRecipe(doc, 2, QStringLiteral("大件"), strErr));  // 20261119 ZJH 改名：要写新目录、删旧目录
        gw::setAtomicWriteFailPointForTest(gw::AtomicWriteFailPoint::AfterOldRenamed);
        QVERIFY(!store.save(doc, strErr));
        gw::setAtomicWriteFailPointForTest(gw::AtomicWriteFailPoint::None);
        QVERIFY(gw::setRecipeCalib(doc, 1, 0.02, 0.02, strErr));
        QVERIFY2(store.save(doc, strErr), qPrintable(strErr));
        const gw::OpenResult opened = gw::ProjectStore(tmp.path()).open();
        QVERIFY(opened.bOk);
        QVERIFY(opened.listWarnings.isEmpty());
        QVERIFY(opened.doc == doc);
        QVERIFY(!QFileInfo::exists(tmp.filePath("recipes/002-φ12 大件")));
    }

    // 20261119 ZJH 主文件截断一半读备份并报警；两份都截断拒绝打开
    void corruptFiles() {
        QTemporaryDir tmp;
        gw::Document doc = sampleDoc();
        QString strErr;
        gw::ProjectStore store(tmp.path());
        QVERIFY(store.save(doc, strErr));
        const gw::Document docV1 = doc;
        QVERIFY(gw::renameStation(doc, doc.project.listStations[0].nId, QStringLiteral("第二版"), strErr));
        QVERIFY(store.save(doc, strErr));  // 20261119 ZJH 现在 .bak 是 V1

        const QString strMain = tmp.filePath("project.json");
        const QByteArray baMain = readAll(strMain);
        writeAll(strMain, baMain.left(baMain.size() / 2));  // 20261119 ZJH 截断一半
        gw::OpenResult opened = gw::ProjectStore(tmp.path()).open();
        QVERIFY2(opened.bOk, qPrintable(opened.strErr));
        QVERIFY(opened.doc == docV1);  // 20261119 ZJH 备份里是上一版
        QCOMPARE(opened.listWarnings.size(), 1);
        QVERIFY2(opened.listWarnings[0].startsWith(QStringLiteral("方案文件损坏，已用备份")),
                 qPrintable(opened.listWarnings[0]));

        const QByteArray baBak = readAll(strMain + ".bak");
        writeAll(strMain + ".bak", baBak.left(baBak.size() / 2));  // 20261119 ZJH 备份也截断
        opened = gw::ProjectStore(tmp.path()).open();
        QVERIFY(!opened.bOk);  // 20261119 ZJH 拒绝打开，不生成空方案
        QVERIFY2(opened.strErr.contains(QStringLiteral("打不开方案")), qPrintable(opened.strErr));
        QVERIFY2(opened.strErr.contains(QStringLiteral("备份")), qPrintable(opened.strErr));
    }

    // 20261119 ZJH 品种文件两份都坏：拒绝打开；只坏一份用备份
    void corruptRecipe() {
        QTemporaryDir tmp;
        gw::Document doc = sampleDoc();
        QString strErr;
        gw::ProjectStore store(tmp.path());
        QVERIFY(store.save(doc, strErr));
        QVERIFY(gw::setRecipeCalib(doc, 1, 0.1, 0.1, strErr));
        QVERIFY(store.save(doc, strErr));
        const QString strRecipe = tmp.filePath("recipes/001-φ8 小件/recipe.json");
        writeAll(strRecipe, "{");
        gw::OpenResult opened = gw::ProjectStore(tmp.path()).open();
        QVERIFY(opened.bOk);
        QCOMPARE(opened.listWarnings.size(), 1);
        QCOMPARE(opened.doc.mapRecipes[1].dMmPerPxX, 0.0);  // 20261119 ZJH 备份是改之前的
        writeAll(strRecipe + ".bak", "");
        opened = gw::ProjectStore(tmp.path()).open();
        QVERIFY(!opened.bOk);
        QVERIFY2(opened.strErr.contains(QStringLiteral("打不开品种 001-φ8 小件")), qPrintable(opened.strErr));
    }

    // 20261119 ZJH 读到更高 format：拒绝并说明（备份也是新版本时同样拒绝）
    void newerFormatRejected() {
        QTemporaryDir tmp;
        gw::JsonNode node = gw::projectToJson(sampleDoc().project);
        node.set("format", gw::JsonNode::number(2));
        writeAll(tmp.filePath("project.json"), gw::writeJson(node));
        const gw::OpenResult opened = gw::ProjectStore(tmp.path()).open();
        QVERIFY(!opened.bOk);
        QVERIFY2(opened.strErr.contains(QStringLiteral("请用新版软件打开")), qPrintable(opened.strErr));
    }

    // 20261119 ZJH 没有 nextRecipeNo 的文件：按现有品种补齐，保证不复用
    void nextRecipeNoFilledIn() {
        QTemporaryDir tmp;
        gw::Document doc = sampleDoc();
        QString strErr;
        QVERIFY(gw::ProjectStore(tmp.path()).save(doc, strErr));
        gw::JsonNode node = gw::projectToJson(doc.project);
        auto& members = node.members();
        members.erase(std::find_if(members.begin(), members.end(),
                                   [](const gw::JsonMember& m) { return m.first == "nextRecipeNo"; }));
        writeAll(tmp.filePath("project.json"), gw::writeJson(node));
        const gw::OpenResult opened = gw::ProjectStore(tmp.path()).open();
        QVERIFY2(opened.bOk, qPrintable(opened.strErr));
        QCOMPARE(opened.doc.project.nNextRecipeNo, 3);
    }

    // 20261119 ZJH state.json 存取；没有文件时取缺省
    void stateFile() {
        QTemporaryDir tmp;
        gw::ProjectStore store(tmp.path());
        QCOMPARE(store.readState().nCurrentRecipeNo, 0);
        QString strErr;
        QVERIFY(store.writeState({2}, strErr));
        QCOMPARE(store.readState().nCurrentRecipeNo, 2);
    }
};

QTEST_GUILESS_MAIN(TstProjectStore)
#include "tst_project_store.moc"
