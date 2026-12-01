// 20261119 ZJH 方案文件用例（docs/04 P0“文件”）：存取往返相等；原子写中途断电；主文件坏读备份；两份都坏拒绝；
// 读到更高 format 拒绝；只写变化的文件；品种改名、删除清旧目录
// 20261129 ZJH 两个程序同时用一个方案目录：另一个程序正在写时等有限时间后明确失败、只读打开不动盘；
// 保存日志里的文件对不上时打开失败；盘上文件被别人改过时保存失败，不覆盖；
// 观微和上位机接口能同时可写打开，后保存的失败并说清品种和谁改的；调机中标记挡住上位机改参数；看得出别人改了哪个品种
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QLockFile>
#include <QProcess>
#include <QtTest>

#include "gw/core/AtomicFile.h"
#include "gw/core/ModelEdit.h"
#include "gw/core/ModelJson.h"
#include "gw/core/ProjectStore.h"

namespace {

// 20261119 ZJH 带一个轮廓匹配、两个品种、模板文件的方案
gw::Document sampleDoc() {
    QString strErr;
    auto doc = gw::createProject(QStringLiteral("外壳检测线"), QStringLiteral("φ8 小件"),
                                 {{QStringLiteral("工位1"), 1}}, strErr);
    const int nShot = doc->project.listStations[0].listShots[0].nId;
    const int nSource = doc->project.listStations[0].listShots[0].listTools[0].nId;
    const int nTool = gw::insertTool(*doc, nShot, nSource, QStringLiteral("shape"), QStringLiteral("轮廓匹配"), strErr);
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

    // 20261129 ZJH 别的程序正在写盘（拿着写锁）：可写打开、保存、写 state.json 等有限时间后明确失败并说清原因；
    // 只读打开照样能读；那边放手后都能做。平时不留锁文件（用户 2026-11-29：观微和上位机接口要能同时打开）
    void writeLockedByOtherProgram() {
        QTemporaryDir tmp;
        const gw::Document doc = sampleDoc();
        QString strErr;
        QVERIFY(gw::ProjectStore(tmp.path()).save(doc, strErr));
        QVERIFY(!QFile::exists(tmp.filePath("project.lock")));  // 20261129 ZJH 用完放手，锁文件删掉
        // 20261129 ZJH 用例里拿一个不经 ProjectStore 的锁冒充另一个程序（同进程号也不算过期）
        QLockFile foreign(tmp.filePath("project.lock"));
        QVERIFY(foreign.tryLock(0));
        {
            gw::ProjectStore store(tmp.path());
            store.setLockWaitMs(100);
            QElapsedTimer timer;
            timer.start();
            const gw::OpenResult opened = store.open();
            QVERIFY(!opened.bOk);
            QVERIFY2(opened.strErr.contains(QStringLiteral("正在写")), qPrintable(opened.strErr));
            QVERIFY(!store.save(doc, strErr));
            QCOMPARE(store.lastSaveFail(), gw::SaveFail::Busy);
            QVERIFY2(strErr.contains(QStringLiteral("正在写")), qPrintable(strErr));
            QVERIFY(!store.writeState({1}, strErr));
            QVERIFY(timer.elapsed() < 3000);  // 20261129 ZJH 三次都只等了 100 毫秒上下（硬规则 8：等待有超时）
        }
        {
            gw::ProjectStore store(tmp.path(), gw::StoreMode::ReadOnly);
            const gw::OpenResult opened = store.open();
            QVERIFY2(opened.bOk, qPrintable(opened.strErr));
            QVERIFY(opened.doc == doc);
        }
        foreign.unlock();
        gw::ProjectStore store(tmp.path());
        const gw::OpenResult opened = store.open();
        QVERIFY2(opened.bOk, qPrintable(opened.strErr));
        QVERIFY(store.save(opened.doc, strErr));
        QCOMPARE(store.lastSaveFail(), gw::SaveFail::None);
    }

    // 20261129 ZJH 两个程序同时可写打开同一个方案：各改各的品种都能存；改了同一个品种，后保存的失败，
    // 原因说清是哪个品种、被谁改的，盘上留先保存的（用户 2026-11-29）
    void twoWritersLaterSaveFails() {
        QTemporaryDir tmp;
        const gw::Document doc = sampleDoc();
        QString strErr;
        QVERIFY(gw::ProjectStore(tmp.path()).save(doc, strErr));
        gw::ProjectStore storeA(tmp.path());
        storeA.setWriterName(QStringLiteral("观微"));
        gw::ProjectStore storeB(tmp.path());
        storeB.setWriterName(QStringLiteral("上位机接口"));
        gw::OpenResult openedA = storeA.open();
        gw::OpenResult openedB = storeB.open();
        QVERIFY2(openedA.bOk, qPrintable(openedA.strErr));
        QVERIFY2(openedB.bOk, qPrintable(openedB.strErr));
        const int nTool = doc.project.listStations[0].listShots[0].listTools[1].nId;
        const auto setScore = [&](gw::Document& docEdit, int nRecipe, double dScore) {
            QVERIFY(gw::setToolParams(docEdit, nRecipe, nTool,
                                      gw::JsonNode::object({{"minScore", gw::JsonNode::number(dScore)},
                                                            {"trained", gw::JsonNode::boolean(true)}}),
                                      strErr));
        };
        // 20261129 ZJH 甲改品种 1、乙改品种 2：不冲突
        setScore(openedA.doc, 1, 0.7);
        QVERIFY2(storeA.save(openedA.doc, strErr), qPrintable(strErr));
        setScore(openedB.doc, 2, 0.8);
        QVERIFY2(storeB.save(openedB.doc, strErr), qPrintable(strErr));
        // 20261129 ZJH 乙再改品种 1（乙手里的品种 1 还是打开时的）：后保存的失败，盘上留甲的
        const QByteArray baA = readAll(tmp.filePath("recipes/001-φ8 小件/recipe.json"));
        setScore(openedB.doc, 1, 0.9);
        QVERIFY(!storeB.save(openedB.doc, strErr));
        QCOMPARE(storeB.lastSaveFail(), gw::SaveFail::Conflict);
        QVERIFY2(strErr.contains(QStringLiteral("品种 1「φ8 小件」")) && strErr.contains(QStringLiteral("观微")) &&
                     strErr.contains(QStringLiteral("进程号")),
                 qPrintable(strErr));
        QCOMPARE(readAll(tmp.filePath("recipes/001-φ8 小件/recipe.json")), baA);
        QVERIFY(!QFile::exists(tmp.filePath("project.lock")));
    }

    // 20261129 ZJH 调机中标记：观微占着时，设了“别人调机时不保存”的（上位机接口）保存失败、不动盘，原因说是在调机；
    // 不设的照常存；另一个也想调机的等有限时间后失败；放掉以后都能做
    void tuningMarkBlocksRefusingWriter() {
        QTemporaryDir tmp;
        gw::Document doc = sampleDoc();
        QString strErr;
        QVERIFY(gw::ProjectStore(tmp.path()).save(doc, strErr));
        gw::ProjectStore storeApp(tmp.path());
        QVERIFY(storeApp.open().bOk);
        QVERIFY2(storeApp.beginTuning(strErr), qPrintable(strErr));
        QVERIFY(storeApp.holdsTuning());
        QVERIFY(QFile::exists(tmp.filePath("tuning.lock")));
        QVERIFY(storeApp.beginTuning(strErr));  // 20261129 ZJH 已占着：直接成功

        gw::ProjectStore storeHost(tmp.path());
        storeHost.setRefuseWhileTuning(true);
        storeHost.setLockWaitMs(100);
        gw::OpenResult opened = storeHost.open();
        QVERIFY2(opened.bOk, qPrintable(opened.strErr));  // 20261129 ZJH 调机中照样能打开
        QVERIFY(gw::renameRecipe(opened.doc, 1, QStringLiteral("上位机改的"), strErr));
        const QMap<QString, QByteArray> mapBefore = gw::ProjectStore::filesOf(doc);
        QVERIFY(!storeHost.save(opened.doc, strErr));
        QCOMPARE(storeHost.lastSaveFail(), gw::SaveFail::Tuning);
        QVERIFY2(strErr.contains(QStringLiteral("观微正在调机")), qPrintable(strErr));
        QVERIFY(QFile::exists(tmp.filePath("recipes/001-φ8 小件/recipe.json")));  // 20261129 ZJH 没动盘
        QVERIFY(!QFile::exists(tmp.filePath("recipes/001-上位机改的/recipe.json")));

        gw::ProjectStore storeOther(tmp.path());
        storeOther.setLockWaitMs(100);
        QVERIFY(storeOther.open().bOk);
        QVERIFY(!storeOther.beginTuning(strErr));  // 20261129 ZJH 不能两处同时调机
        QVERIFY2(strErr.contains(QStringLiteral("调机")), qPrintable(strErr));

        storeApp.endTuning();
        QVERIFY(!storeApp.holdsTuning());
        QVERIFY(!QFile::exists(tmp.filePath("tuning.lock")));
        QVERIFY2(storeHost.save(opened.doc, strErr), qPrintable(strErr));
        QVERIFY(QFile::exists(tmp.filePath("recipes/001-上位机改的/recipe.json")));
        QVERIFY(!QFile::exists(tmp.filePath("tuning.lock")));  // 20261129 ZJH 上位机看完标记就放手
        QVERIFY2(storeOther.beginTuning(strErr), qPrintable(strErr));
    }

    // 20261129 ZJH 占着调机中标记的程序被强杀（锁文件留着、进程已经不在）：当残留的清掉，上位机照常能存
    void staleTuningMarkCleared() {
        QTemporaryDir tmp;
        gw::Document doc = sampleDoc();
        QString strErr;
        QVERIFY(gw::ProjectStore(tmp.path()).save(doc, strErr));
        // 20261129 ZJH 照 QLockFile 自己写的样子造一个锁文件，进程号换成一个刚退出的子进程
        QByteArray baLock;
        {
            QLockFile probe(tmp.filePath("tuning.lock"));
            QVERIFY(probe.tryLock(0));
            baLock = readAll(tmp.filePath("tuning.lock"));
        }
        QProcess proc;
        proc.start(QCoreApplication::applicationFilePath(), {QStringLiteral("-functions")});
        QVERIFY(proc.waitForStarted(10000));
        const qint64 nDeadPid = proc.processId();
        QVERIFY(proc.waitForFinished(30000));
        const int nEol = baLock.indexOf('\n');
        QVERIFY(nEol > 0);
        writeAll(tmp.filePath("tuning.lock"), QByteArray::number(nDeadPid) + baLock.mid(nEol));
        gw::ProjectStore storeHost(tmp.path());
        storeHost.setRefuseWhileTuning(true);
        storeHost.setLockWaitMs(100);
        gw::OpenResult opened = storeHost.open();
        QVERIFY(opened.bOk);
        QVERIFY(gw::renameRecipe(opened.doc, 1, QStringLiteral("强杀以后"), strErr));
        QVERIFY2(storeHost.save(opened.doc, strErr), qPrintable(strErr));
    }

    // 20261129 ZJH 别人保存过的改动：看得出是哪个品种、谁改的；自己写的不算；读回来换上以后不再算、再存不冲突；
    // 别人正在提交时说“忙”；改了方案文件算结构变了
    void externalChangesSeen() {
        QTemporaryDir tmp;
        const gw::Document doc = sampleDoc();
        QString strErr;
        QVERIFY(gw::ProjectStore(tmp.path()).save(doc, strErr));
        gw::ProjectStore storeApp(tmp.path());
        storeApp.setWriterName(QStringLiteral("观微"));
        gw::OpenResult openedApp = storeApp.open();
        QVERIFY(openedApp.bOk);
        QVERIFY(storeApp.externalChanges().isEmpty());
        const QByteArray baStamp0 = storeApp.saveRecordStamp();

        gw::ProjectStore storeHost(tmp.path());
        storeHost.setWriterName(QStringLiteral("上位机接口"));
        gw::OpenResult openedHost = storeHost.open();
        QVERIFY(openedHost.bOk);
        const int nTool = doc.project.listStations[0].listShots[0].listTools[1].nId;
        QVERIFY(gw::setToolParams(
            openedHost.doc, 1, nTool,
            gw::JsonNode::object({{"minScore", gw::JsonNode::number(0.95)}, {"trained", gw::JsonNode::boolean(true)}}),
            strErr));
        QVERIFY(storeHost.save(openedHost.doc, strErr));
        QVERIFY(storeApp.saveRecordStamp() != baStamp0);
        QVERIFY(storeHost.externalChanges().isEmpty());  // 20261129 ZJH 自己写的不算

        gw::ExternalChanges changes = storeApp.externalChanges();
        QVERIFY(!changes.bBusy);
        QVERIFY(!changes.bStructure);
        QCOMPARE(changes.listRecipeNos, QList<int>{1});
        QVERIFY2(changes.listWhat.join('\n').contains(QStringLiteral("品种 1「φ8 小件」")) &&
                     changes.listWhat.join('\n').contains(QStringLiteral("上位机接口")),
                 qPrintable(changes.listWhat.join('\n')));
        gw::Document docDisk;
        QVERIFY2(storeApp.readFromDisk(docDisk, strErr), qPrintable(strErr));
        QCOMPARE(docDisk.mapRecipes[1], openedHost.doc.mapRecipes[1]);
        openedApp.doc.mapRecipes[1] = docDisk.mapRecipes[1];
        storeApp.adoptRecipes(docDisk, {1});
        QVERIFY(storeApp.externalChanges().isEmpty());
        // 20261129 ZJH 换上以后接着改品种 1：不算冲突
        QVERIFY(gw::renameRecipe(openedApp.doc, 1, QStringLiteral("观微改名"), strErr));
        QVERIFY2(storeApp.save(openedApp.doc, strErr), qPrintable(strErr));
        QVERIFY(storeApp.externalChanges().isEmpty());
        // 20261129 ZJH 上位机那边看得到：品种 1 改名了（旧目录删、新目录建都算品种 1）
        changes = storeHost.externalChanges();
        QCOMPARE(changes.listRecipeNos, QList<int>{1});
        QVERIFY2(changes.listWhat.join('\n').contains(QStringLiteral("观微")), qPrintable(changes.listWhat.join('\n')));

        // 20261129 ZJH 别人正在提交
        writeAll(tmp.filePath("save.journal"), R"({"write":[],"delete":[]})");
        QVERIFY(storeHost.externalChanges().bBusy);
        QFile::remove(tmp.filePath("save.journal"));

        // 20261129 ZJH 结构变了（工位改名在方案文件里）
        QVERIFY(
            gw::renameStation(openedApp.doc, doc.project.listStations[0].nId, QStringLiteral("改名的工位"), strErr));
        QVERIFY(storeApp.save(openedApp.doc, strErr));
        changes = storeHost.externalChanges();
        QVERIFY(changes.bStructure);
    }

    // 20261129 ZJH 当前品种两边跟随（用户 2026-11-29，R1e）：别人写了 state.json 看得出换到几号、谁换的；
    // 自己写的不算；换上以后不再算；跟着写同一个号不会让对方再当成变化（不来回触发）
    void stateFollow() {
        QTemporaryDir tmp;
        const gw::Document doc = sampleDoc();
        QString strErr;
        QVERIFY(gw::ProjectStore(tmp.path()).save(doc, strErr));
        gw::ProjectStore storeApp(tmp.path());
        storeApp.setWriterName(QStringLiteral("观微"));
        gw::OpenResult openedApp = storeApp.open();
        QVERIFY(openedApp.bOk);
        QCOMPARE(storeApp.readState().nCurrentRecipeNo, 0);
        gw::ProjectStore storeHost(tmp.path());
        storeHost.setWriterName(QStringLiteral("上位机接口"));
        QVERIFY(storeHost.open().bOk);
        storeHost.readState();
        const QByteArray baStamp = storeApp.saveRecordStamp();
        QVERIFY(storeHost.writeState({2}, strErr));
        QVERIFY(storeApp.saveRecordStamp() != baStamp);  // 20261129 ZJH 换品种也让对方的监视看得到
        QVERIFY(storeHost.externalChanges().isEmpty());  // 20261129 ZJH 自己写的
        gw::ExternalChanges changes = storeApp.externalChanges();
        QCOMPARE(changes.nStateRecipe, 2);
        QVERIFY(changes.listRecipeNos.isEmpty());
        QVERIFY(!changes.bStructure);
        QVERIFY2(changes.listWhat.join('\n').contains(QStringLiteral("上位机接口")) &&
                     changes.listWhat.join('\n').contains(QStringLiteral("品种 2")),
                 qPrintable(changes.listWhat.join('\n')));
        // 20261129 ZJH 只换了品种：读好的新文档就是原来的
        const gw::ExternalReload reload = storeApp.prepareReload(openedApp.doc);
        QCOMPARE(reload.eKind, gw::ExternalReload::Kind::Ready);
        QCOMPARE(reload.nStateRecipe, 2);
        QVERIFY(reload.pDocNew && *reload.pDocNew == openedApp.doc);
        storeApp.adoptState(reload.baState);
        QVERIFY(storeApp.externalChanges().isEmpty());
        // 20261129 ZJH 跟着写同一个号：对方不当变化
        QVERIFY(storeApp.writeState({2}, strErr));
        QVERIFY(storeHost.externalChanges().isEmpty());
        // 20261129 ZJH 观微换到 1：上位机看得到
        QVERIFY(storeApp.writeState({1}, strErr));
        QCOMPARE(storeHost.externalChanges().nStateRecipe, 1);
    }

    // 20261129 ZJH 方案结构被改了：prepareReload 说失败（开着的不能只换品种）；整份换上（adoptAll）以后不再算
    void structureChangeAndAdoptAll() {
        QTemporaryDir tmp;
        gw::Document doc = sampleDoc();
        QString strErr;
        QVERIFY(gw::ProjectStore(tmp.path()).save(doc, strErr));
        gw::ProjectStore storeHost(tmp.path());
        gw::OpenResult openedHost = storeHost.open();
        QVERIFY(openedHost.bOk);
        gw::ProjectStore storeApp(tmp.path());
        storeApp.setWriterName(QStringLiteral("观微"));
        gw::OpenResult openedApp = storeApp.open();
        QVERIFY(gw::renameStation(openedApp.doc, doc.project.listStations[0].nId, QStringLiteral("新工位名"), strErr));
        QVERIFY(storeApp.save(openedApp.doc, strErr));
        gw::ExternalReload reload = storeHost.prepareReload(openedHost.doc);
        QCOMPARE(reload.eKind, gw::ExternalReload::Kind::Failed);
        QVERIFY(reload.bStructure);
        QVERIFY2(reload.strErr.contains(QStringLiteral("观微")), qPrintable(reload.strErr));
        gw::Document docDisk;
        QVERIFY(storeHost.readFromDisk(docDisk, strErr));
        storeHost.adoptAll(docDisk);
        QVERIFY(storeHost.externalChanges().isEmpty());
        QCOMPARE(storeHost.prepareReload(docDisk).eKind, gw::ExternalReload::Kind::None);
    }

    // 20261129 ZJH 写锁、调机中标记的锁文件是空的（拿锁的进程刚建好文件、还没写进程号就被强杀；P0 验收杀进程 20 次碰到过）：
    // 空了一会儿（2 秒以上）当残留的清掉；刚建的空文件不动（那边马上就写进程号）
    void emptyLockFileFromKilledWriter() {
        QTemporaryDir tmp;
        gw::Document doc = sampleDoc();
        QString strErr;
        QVERIFY(gw::ProjectStore(tmp.path()).save(doc, strErr));
        const auto makeEmpty = [&](const char* pszName, int nAgeSec) {
            QFile file(tmp.filePath(pszName));
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QVERIFY(
                file.setFileTime(QDateTime::currentDateTime().addSecs(-nAgeSec), QFileDevice::FileModificationTime));
        };
        gw::ProjectStore store(tmp.path());
        store.setLockWaitMs(100);
        store.setRefuseWhileTuning(true);
        gw::OpenResult opened = store.open();
        QVERIFY(opened.bOk);
        makeEmpty("project.lock", 0);
        QVERIFY(!store.writeState({1}, strErr));  // 20261129 ZJH 刚建的：不动
        QCOMPARE(store.lastSaveFail(), gw::SaveFail::Busy);
        makeEmpty("project.lock", 10);
        QVERIFY2(store.writeState({1}, strErr), qPrintable(strErr));
        QVERIFY(!QFile::exists(tmp.filePath("project.lock")));
        makeEmpty("tuning.lock", 10);
        QVERIFY(gw::renameRecipe(opened.doc, 1, QStringLiteral("空锁以后"), strErr));
        QVERIFY2(store.save(opened.doc, strErr), qPrintable(strErr));
        makeEmpty("tuning.lock", 10);
        gw::ProjectStore storeApp(tmp.path());
        QVERIFY(storeApp.open().bOk);
        QVERIFY2(storeApp.beginTuning(strErr), qPrintable(strErr));
    }

    // 20261129 ZJH 盘上读回来时品种文件坏了、只能用备份：算失败，不拿备份里的旧参数顶替
    void readFromDiskRejectsBackup() {
        QTemporaryDir tmp;
        gw::Document doc = sampleDoc();
        QString strErr;
        gw::ProjectStore store(tmp.path());
        QVERIFY(store.save(doc, strErr));
        QVERIFY(gw::renameStation(doc, doc.project.listStations[0].nId, QStringLiteral("再存一次"), strErr));
        QVERIFY(store.save(doc, strErr));
        QVERIFY(QFile::exists(tmp.filePath("project.json.bak")));
        writeAll(tmp.filePath("project.json"), "{坏的");
        gw::Document docDisk;
        QVERIFY(!store.readFromDisk(docDisk, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("备份")), qPrintable(strErr));
    }

    // 20261129 ZJH 只读打开不动盘：别人正在写的临时文件不删；不能保存；有保存日志（别人正在提交）时拒绝
    void readOnlyLeavesDiskAlone() {
        QTemporaryDir tmp;
        const gw::Document doc = sampleDoc();
        QString strErr;
        QVERIFY(gw::ProjectStore(tmp.path()).save(doc, strErr));
        const QString strTmp = tmp.filePath("recipes/001-φ8 小件/recipe.json.tmp");
        writeAll(strTmp, "{}");  // 20261129 ZJH 冒充另一个程序写到一半的临时文件
        gw::ProjectStore store(tmp.path(), gw::StoreMode::ReadOnly);
        const gw::OpenResult opened = store.open();
        QVERIFY2(opened.bOk, qPrintable(opened.strErr));
        QVERIFY(opened.doc == doc);
        QVERIFY(QFile::exists(strTmp));                         // 20261129 ZJH 没删
        QVERIFY(!QFile::exists(tmp.filePath("project.lock")));  // 20261129 ZJH 只读不占锁
        QVERIFY(!store.save(doc, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("只读")), qPrintable(strErr));
        QVERIFY(!store.writeState({1}, strErr));

        writeAll(tmp.filePath("save.journal"), R"({"write":["project.json"],"delete":[]})");
        const gw::OpenResult opened2 = gw::ProjectStore(tmp.path(), gw::StoreMode::ReadOnly).open();
        QVERIFY(!opened2.bOk);
        QVERIFY2(opened2.strErr.contains(QStringLiteral("保存日志")), qPrintable(opened2.strErr));
        QVERIFY(QFile::exists(tmp.filePath("save.journal")));  // 20261129 ZJH 只读不补
    }

    // 20261129 ZJH 保存日志里要提交的文件既没有临时文件、正式文件也不是这次的内容（或根本没有）：打开失败，不当补完了
    void journalMismatchFails_data() {
        QTest::addColumn<bool>("bMissing");
        QTest::newRow("正式文件内容不对") << false;
        QTest::newRow("正式文件不在") << true;
    }
    void journalMismatchFails() {
        QFETCH(bool, bMissing);
        QTemporaryDir tmp;
        const gw::Document doc = sampleDoc();
        QString strErr;
        QVERIFY(gw::ProjectStore(tmp.path()).save(doc, strErr));
        const QString strRel =
            bMissing ? QStringLiteral("recipes/009-没有/recipe.json") : QStringLiteral("project.json");
        const QByteArray baSha = QCryptographicHash::hash("别的内容", QCryptographicHash::Sha256).toHex();
        writeAll(tmp.filePath("save.journal"), QStringLiteral(R"({"write":["%1"],"delete":[],"sha256":{"%1":"%2"}})")
                                                   .arg(strRel, QString::fromLatin1(baSha))
                                                   .toUtf8());
        const gw::OpenResult opened = gw::ProjectStore(tmp.path()).open();
        QVERIFY(!opened.bOk);
        QVERIFY2(opened.strErr.contains(strRel) && opened.strErr.contains(QStringLiteral("不确定")),
                 qPrintable(opened.strErr));
        QVERIFY(QFile::exists(tmp.filePath("save.journal")));  // 20261129 ZJH 留着等人看
    }

    // 20261129 ZJH 盘上的文件在打开之后被别人改过：保存失败并说明，不拿旧的落盘记录覆盖别人的改动
    void externalChangeNotOverwritten() {
        QTemporaryDir tmp;
        gw::Document doc = sampleDoc();
        QString strErr;
        QVERIFY(gw::ProjectStore(tmp.path()).save(doc, strErr));
        gw::ProjectStore store(tmp.path());
        QVERIFY(store.open().bOk);
        // 20261129 ZJH 别人（比如手改、旧版程序）把方案文件改了
        gw::Document docOther = doc;
        QVERIFY(gw::renameStation(docOther, doc.project.listStations[0].nId, QStringLiteral("别人改的"), strErr));
        const QByteArray baOther = gw::projectToBytes(docOther.project);
        writeAll(tmp.filePath("project.json"), baOther);
        QVERIFY(gw::renameStation(doc, doc.project.listStations[0].nId, QStringLiteral("我改的"), strErr));
        QVERIFY(!store.save(doc, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("project.json")) && strErr.contains(QStringLiteral("改过")),
                 qPrintable(strErr));
        QCOMPARE(readAll(tmp.filePath("project.json")), baOther);  // 20261129 ZJH 别人的改动还在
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
        // 20261129 ZJH 坏的品种号（小数、超出 int、0）当没选
        for (const char* pszNo : {"1.5", "1e20", "0", "-3"}) {
            writeAll(tmp.filePath("state.json"), QByteArray(R"({"format":1,"currentRecipe":)") + pszNo + "}");
            QCOMPARE(store.readState().nCurrentRecipeNo, 0);
        }
    }
};

QTEST_GUILESS_MAIN(TstProjectStore)
#include "tst_project_store.moc"
