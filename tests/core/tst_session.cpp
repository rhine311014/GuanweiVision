// 20261119 ZJH 撤销与落盘用例（docs/04 P0“撤销”）：每种命令 做 → 撤 → 重做 后文件逐字节相同；连续拖动合并为一步；
// 删工具再撤销，各品种里的参数和模板文件都回来；撤销到底回到没有方案；内存上限；自动落盘延时
// 20261129 ZJH 和上位机接口同时开着一个方案：调机中标记、看到别人存的品种改动并换上（撤销栈里无关的步留着）
#include <QSignalSpy>
#include <QtTest>

#include "gw/core/ModelEdit.h"
#include "gw/core/ProjectStore.h"
#include "gw/core/Session.h"

namespace {

// 20261119 ZJH 样例方案：两个工位、轮廓匹配带参数和模板、两个品种
// id：工位1=1、相机=2、拍照位=3、图像源=4、轮廓匹配=5、找圆=6，工位2 从 7 起
gw::Document sampleDoc() {
    QString strErr;
    auto doc = gw::createProject(QStringLiteral("外壳检测线"), QStringLiteral("φ8 小件"),
                                 {{QStringLiteral("工位1"), 1}}, strErr);
    const gw::Shot& shot = doc->project.listStations[0].listShots[0];
    const int nTool = gw::insertTool(*doc, shot.nId, shot.listTools[0].nId, QStringLiteral("shape"),
                                     QStringLiteral("轮廓匹配"), strErr);
    gw::insertTool(*doc, shot.nId, nTool, QStringLiteral("circle"), QStringLiteral("找圆"), strErr);
    gw::setToolParams(*doc, 1, nTool, gw::JsonNode::object({{"trained", gw::JsonNode::boolean(true)}}), strErr);
    gw::setToolModel(*doc, 1, nTool, QStringLiteral("shm"), QByteArray(1000, 'a'), strErr);
    gw::addStation(*doc, QStringLiteral("工位2"), 1, strErr);
    gw::addRecipe(*doc, QStringLiteral("φ12 大件"), 1, strErr);
    return *doc;
}

// 20261119 ZJH 目录下全部正式文件（不含 .bak、.tmp、state.json）：相对路径 -> 内容
// 20261129 ZJH 保存记录 lastsave.json（谁、什么时候存的）和锁文件也不比：不是方案内容
QMap<QString, QByteArray> filesIn(const QString& strDir) {
    QMap<QString, QByteArray> mapFiles;
    QDirIterator it(strDir, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString strPath = it.next();
        // 20261119 ZJH 只比正式文件
        if (strPath.endsWith(".bak") || strPath.endsWith(".tmp") || strPath.endsWith("state.json") ||
            strPath.endsWith("lastsave.json") || strPath.endsWith(".lock")) {
            continue;
        }
        QFile file(strPath);
        // 20261119 ZJH 打不开记成空内容，比较时会暴露出来
        mapFiles.insert(QDir(strDir).relativeFilePath(strPath),
                        file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray());
    }
    return mapFiles;
}

// 20261119 ZJH 把样例方案写到目录里，再用会话打开
void openSample(gw::Session& session, const QString& strDir) {
    QString strErr;
    gw::ProjectStore store(strDir);
    QVERIFY(store.save(sampleDoc(), strErr));
    QStringList listWarnings;
    QVERIFY2(session.openProject(strDir, listWarnings, strErr), qPrintable(strErr));
}

// 20261119 ZJH 一条命令：名字 + 修改函数
struct Cmd {
    QString strName;
    gw::Session::EditFn fn;
};

// 20261119 ZJH 每种命令（工具 5 轮廓匹配、6 找圆，工位 1、7，拍照位 3）
QList<Cmd> allCommands() {
    using gw::Document;
    return {
        {"加工位", [](Document& d, QString& e) { return gw::addStation(d, "工位3", 2, e) > 0; }},
        {"删工位", [](Document& d, QString& e) { return gw::removeStation(d, d.project.listStations[1].nId, e); }},
        {"改工位名", [](Document& d, QString& e) { return gw::renameStation(d, 1, "上料", e); }},
        {"改基址", [](Document& d, QString& e) { return gw::setStationPlcBase(d, 1, 500, e); }},
        {"加拍照位", [](Document& d, QString& e) { return gw::addShot(d, 1, "拍照位2", e) > 0; }},
        {"删拍照位",
         [](Document& d, QString& e) {
             const int nShot = gw::addShot(d, 1, "拍照位2", e);
             return gw::removeShot(d, d.project.listStations[0].listShots[0].nId, e) && nShot > 0;
         }},
        {"改拍照位名", [](Document& d, QString& e) { return gw::renameShot(d, 3, "主拍", e); }},
        {"改拍照号", [](Document& d, QString& e) { return gw::setShotNo(d, 3, 7, e); }},
        {"插工具", [](Document& d, QString& e) { return gw::insertTool(d, 3, 5, "caliper", "卡尺", e) > 0; }},
        {"删工具", [](Document& d, QString& e) { return gw::removeTool(d, 5, e); }},
        {"挪工具", [](Document& d, QString& e) { return gw::moveTool(d, 6, 1, e); }},
        {"改工具名", [](Document& d, QString& e) { return gw::renameTool(d, 6, "找孔", e); }},
        {"改参数",
         [](Document& d, QString& e) {
             return gw::setToolParams(d, 2, 6, gw::JsonNode::object({{"rIn", gw::JsonNode::number(12.5)}}), e);
         }},
        {"训练模板",
         [](Document& d, QString& e) { return gw::setToolModel(d, 2, 5, "shm", QByteArray(2000, 'b'), e); }},
        {"新建品种", [](Document& d, QString& e) { return gw::addRecipe(d, "φ10", 2, e) > 0; }},
        {"删除品种", [](Document& d, QString& e) { return gw::removeRecipe(d, 2, e); }},
        {"改品种名", [](Document& d, QString& e) { return gw::renameRecipe(d, 1, "小件", e); }},
        {"改标定", [](Document& d, QString& e) { return gw::setRecipeCalib(d, 1, 0.05, 0.04, e); }},
    };
}

}  // namespace

// 20261119 ZJH 撤销与落盘测试类
class TstSession : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261119 ZJH 每种命令：做 → 撤 → 重做 后文件与只做一次逐字节相同；撤销后与做之前相同
    void doUndoRedoBytes_data() {
        QTest::addColumn<int>("nIndex");
        const QList<Cmd> listCmds = allCommands();
        for (int i = 0; i < listCmds.size(); ++i) {
            QTest::newRow(qPrintable(listCmds[i].strName)) << i;
        }
    }
    void doUndoRedoBytes() {
        QFETCH(int, nIndex);
        const Cmd cmd = allCommands()[nIndex];
        QString strErr;
        // 20261119 ZJH 只做一次
        QTemporaryDir tmpOnce;
        QMap<QString, QByteArray> mapOnce;
        {
            gw::Session session;
            openSample(session, tmpOnce.path());
            QVERIFY2(session.execute(cmd.strName, cmd.fn, strErr), qPrintable(strErr));
            QVERIFY(session.flush(strErr));
            mapOnce = filesIn(tmpOnce.path());
        }
        // 20261119 ZJH 做 → 撤 → 重做，每步都落盘
        QTemporaryDir tmp;
        gw::Session session;
        openSample(session, tmp.path());
        const QMap<QString, QByteArray> mapBefore = filesIn(tmp.path());
        QVERIFY(session.execute(cmd.strName, cmd.fn, strErr));
        QCOMPARE(session.undoName(), cmd.strName);
        QVERIFY(session.flush(strErr));
        QVERIFY(mapOnce != mapBefore);  // 20261119 ZJH 命令确实改了文件
        QVERIFY(session.undo());
        QVERIFY(session.flush(strErr));
        QCOMPARE(filesIn(tmp.path()), mapBefore);  // 20261119 ZJH 撤销后回到做之前
        QCOMPARE(session.redoName(), cmd.strName);
        QVERIFY(session.redo());
        QVERIFY(session.flush(strErr));
        QCOMPARE(filesIn(tmp.path()), mapOnce);  // 20261119 ZJH 逐字节相同
    }

    // 20261119 ZJH 连续拖动合并为一步；隔开超过窗口的算新的一步
    void holdMerge() {
        QTemporaryDir tmp;
        gw::Session session;
        qint64 nNow = 1000;  // 20261126 ZJH 假时钟
        session.setClockForTest([&] { return nNow; });
        openSample(session, tmp.path());
        QString strErr;
        const auto setCx = [&](double dValue, const char* pKey) {
            return session.execute(
                "拖曝光",
                [dValue](gw::Document& d, QString& e) {
                    return gw::setToolParams(d, 1, 6, gw::JsonNode::object({{"cx", gw::JsonNode::number(dValue)}}), e);
                },
                strErr, pKey);
        };
        QVERIFY(gw::Session::isHoldKey("hold:a") && !gw::Session::isHoldKey("drag:6") && !gw::Session::isHoldKey(""));
        const int nBase = session.undoCount();
        // 20261126 ZJH 第一次另起一步；隔 5 秒同一个键再改：并进去
        QVERIFY(setCx(1, "hold:a"));
        QVERIFY(!session.lastExecuteMerged());
        nNow += 5000;
        QVERIFY(setCx(2, "hold:a"));
        QVERIFY(session.lastExecuteMerged());
        QCOMPARE(session.undoCount(), nBase + 1);
        // 20261126 ZJH 中间插了别的一步，再用原来的键：栈顶不是它了，不并
        QVERIFY(setCx(3, "other"));
        QVERIFY(!session.lastExecuteMerged());
        QVERIFY(setCx(4, "hold:a"));
        QVERIFY(!session.lastExecuteMerged());
        QCOMPARE(session.undoCount(), nBase + 3);
        // 20261126 ZJH 改成原值（文档没变）：不算一步，也不算合并
        QVERIFY(setCx(4, "hold:a"));
        QVERIFY(!session.lastExecuteMerged());
        QCOMPARE(session.undoCount(), nBase + 3);
        // 20261126 ZJH 撤销栈内存上限调到很小：另起一步时最旧的被丢掉，步数没涨，但这不是合并
        session.setMemoryLimitBytes(1);
        const int nBefore = session.undoCount();
        QVERIFY(setCx(5, "hold:b"));
        QVERIFY(!session.lastExecuteMerged());
        QVERIFY(session.undoCount() <= nBefore);
        QVERIFY(setCx(6, "hold:b"));
        QVERIFY(session.lastExecuteMerged());
    }

    void mergeDrag() {
        QTemporaryDir tmp;
        gw::Session session;
        qint64 nNow = 1000;  // 20261119 ZJH 假时钟
        session.setClockForTest([&] { return nNow; });
        openSample(session, tmp.path());
        const gw::Document docBefore = *session.doc();
        QString strErr;
        // 20261119 ZJH 每 50 ms 挪一次，共 10 次
        for (int i = 1; i <= 10; ++i) {
            nNow += 50;
            QVERIFY(session.execute(
                "移动找圆",
                [i](gw::Document& d, QString& e) {
                    return gw::setToolParams(d, 1, 6, gw::JsonNode::object({{"cx", gw::JsonNode::number(i)}}), e);
                },
                strErr, "drag:6"));
        }
        QCOMPARE(session.undoCount(), 1);  // 20261119 ZJH 合并成一步
        nNow += 400;                       // 20261119 ZJH 停了 400 ms 再拖
        QVERIFY(session.execute(
            "移动找圆",
            [](gw::Document& d, QString& e) {
                return gw::setToolParams(d, 1, 6, gw::JsonNode::object({{"cx", gw::JsonNode::number(99)}}), e);
            },
            strErr, "drag:6"));
        QCOMPARE(session.undoCount(), 2);
        // 20261126 ZJH "hold:" 开头的合并键不看合并窗口：同一次按住拖动隔 400 ms、2 秒再改都并进同一步；
        // 换一个键（又按下一次）才另起一步；一步撤销回到这次拖动之前
        const gw::Document docBeforeHold = *session.doc();
        for (int i = 1; i <= 3; ++i) {
            nNow += i == 3 ? 2000 : 400;
            QVERIFY(session.execute(
                "拖曝光",
                [i](gw::Document& d, QString& e) {
                    return gw::setToolParams(d, 1, 6, gw::JsonNode::object({{"cx", gw::JsonNode::number(200 + i)}}), e);
                },
                strErr, "hold:6:1"));
        }
        QCOMPARE(session.undoCount(), 3);
        nNow += 10;
        QVERIFY(session.execute(
            "拖曝光",
            [](gw::Document& d, QString& e) {
                return gw::setToolParams(d, 1, 6, gw::JsonNode::object({{"cx", gw::JsonNode::number(300)}}), e);
            },
            strErr, "hold:6:2"));
        QCOMPARE(session.undoCount(), 4);
        session.undo();
        session.undo();
        QVERIFY(*session.doc() == docBeforeHold);  // 20261126 ZJH 两步撤回两次按住拖动；下面接着查原来那两步
        QVERIFY(session.undo());
        QCOMPARE(session.doc()->mapRecipes[1].mapToolParams[6].find("cx")->toNumber(), 10.0);
        QVERIFY(session.undo());
        QVERIFY(*session.doc() == docBefore);  // 20261119 ZJH 一步撤回拖动前
    }

    // 20261119 ZJH 删工具再撤销：各品种里的参数和模板文件都回来（磁盘上）
    void removeToolUndoRestoresFiles() {
        QTemporaryDir tmp;
        gw::Session session;
        openSample(session, tmp.path());
        QString strErr;
        const QString strModel1 = tmp.filePath("recipes/001-φ8 小件/models/tool5.shm");
        const QString strModel2 = tmp.filePath("recipes/002-φ12 大件/models/tool5.shm");
        QVERIFY(QFile::exists(strModel1) && QFile::exists(strModel2));
        QVERIFY(session.execute(
            "删除轮廓匹配", [](gw::Document& d, QString& e) { return gw::removeTool(d, 5, e); }, strErr));
        QVERIFY(session.flush(strErr));
        QVERIFY(!QFile::exists(strModel1) && !QFile::exists(strModel2));
        QVERIFY(session.undo());
        QVERIFY(session.flush(strErr));
        QVERIFY(QFile::exists(strModel1) && QFile::exists(strModel2));
        QVERIFY(session.doc()->mapRecipes[2].mapToolParams.contains(5));
    }

    // 20261119 ZJH 新建方案后撤销到底：回到没有方案；重做到头：文件与撤销前逐字节相同
    void undoToEmptyAndBack() {
        QTemporaryDir tmp;
        const QString strDir = tmp.filePath("projects/外壳检测线");
        gw::Session session;
        QString strErr;
        QVERIFY(session.createProject(strDir, sampleDoc(), strErr));
        const QList<Cmd> listCmds = allCommands();
        // 20261119 ZJH 做几条不同的命令
        for (int i : {0, 8, 12, 14}) {
            QVERIFY2(session.execute(listCmds[i].strName, listCmds[i].fn, strErr), qPrintable(strErr));
        }
        QVERIFY(session.flush(strErr));
        const QMap<QString, QByteArray> mapEnd = filesIn(strDir);
        const int nSteps = session.undoCount();
        QCOMPARE(nSteps, 5);
        // 20261119 ZJH 撤销到底
        while (session.undo()) {
        }
        QVERIFY(!session.hasProject());
        QVERIFY(!session.canUndo());
        QVERIFY(session.flush(strErr));
        QVERIFY(!QFileInfo::exists(strDir));  // 20261119 ZJH 新建写下的文件和目录都删了
        QVERIFY(session.execute(
                    "x", [](gw::Document&, QString&) { return true; }, strErr) ==
                false);  // 20261119 ZJH 没有方案不能改
        // 20261119 ZJH 重做到头
        while (session.redo()) {
        }
        QVERIFY(session.flush(strErr));
        QCOMPARE(filesIn(strDir), mapEnd);
        // 20261119 ZJH 已有方案的目录不能再新建
        gw::Session session2;
        QVERIFY(!session2.createProject(strDir, sampleDoc(), strErr));
    }

    // 20261119 ZJH 失败的命令、没改变内容的命令都不进撤销栈；新命令清掉重做
    void stackRules() {
        QTemporaryDir tmp;
        gw::Session session;
        openSample(session, tmp.path());
        QString strErr;
        QVERIFY(!session.execute(
            "改拍照号", [](gw::Document& d, QString& e) { return gw::setShotNo(d, 3, 0, e); }, strErr));
        QVERIFY(!strErr.isEmpty());
        QCOMPARE(session.undoCount(), 0);
        QVERIFY(session.execute(
            "改成原名", [](gw::Document& d, QString& e) { return gw::renameShot(d, 3, "拍照位1", e); }, strErr));
        QCOMPARE(session.undoCount(), 0);  // 20261119 ZJH 内容没变
        QVERIFY(!session.hasUnsavedChanges());
        QVERIFY(
            session.execute("改名", [](gw::Document& d, QString& e) { return gw::renameShot(d, 3, "A", e); }, strErr));
        QVERIFY(session.undo());
        QVERIFY(session.canRedo());
        QVERIFY(
            session.execute("改名", [](gw::Document& d, QString& e) { return gw::renameShot(d, 3, "B", e); }, strErr));
        QVERIFY(!session.canRedo());  // 20261119 ZJH 重做被清掉
        QCOMPARE(session.undoName(), QString("改名"));
    }

    // 20261119 ZJH 内存上限：超了丢最旧的步，最近的仍可撤销
    void memoryLimit() {
        QTemporaryDir tmp;
        gw::Session session;
        openSample(session, tmp.path());
        session.setMemoryLimitBytes(200 * 1024);  // 20261119 ZJH 200 KB
        QString strErr;
        // 20261119 ZJH 每步换一个 50 KB 的模板
        for (int i = 0; i < 20; ++i) {
            QVERIFY(session.execute(
                "训练模板",
                [i](gw::Document& d, QString& e) {
                    return gw::setToolModel(d, 1, 5, "shm", QByteArray(50 * 1024, char('a' + i)), e);
                },
                strErr));
        }
        QVERIFY(session.undoCount() < 20);
        QVERIFY(session.undoCount() >= 1);
        QVERIFY(session.undo());
        QCOMPARE(session.doc()->mapRecipes[1].mapModels["tool5.shm"].at(0), char('a' + 18));
    }

    // 20261119 ZJH 自动落盘：改完不立即写，静止一个窗口后自动写
    void autosaveDebounce() {
        QTemporaryDir tmp;
        gw::Session session;
        openSample(session, tmp.path());
        QString strErr;
        QVERIFY(
            session.execute("改名", [](gw::Document& d, QString& e) { return gw::renameShot(d, 3, "A", e); }, strErr));
        QVERIFY(session.hasUnsavedChanges());
        QVERIFY(!QFile::exists(tmp.filePath("project.json.bak")));  // 20261119 ZJH 还没写
        QTRY_VERIFY_WITH_TIMEOUT(!session.hasUnsavedChanges(), 2000);
        QVERIFY(QFile::exists(tmp.filePath("project.json.bak")));  // 20261119 ZJH 写了（旧的成了备份）
        // 20261119 ZJH 析构时把没写的写掉
        {
            gw::Session session2;
            QStringList listWarnings;
            QVERIFY(session2.openProject(tmp.path(), listWarnings, strErr));
            QVERIFY(session2.execute(
                "改名", [](gw::Document& d, QString& e) { return gw::renameShot(d, 3, "C", e); }, strErr));
        }
        gw::ProjectStore store(tmp.path());
        QCOMPARE(gw::findShot(store.open().doc.project, 3)->strName, QString("C"));
    }

    // 20261119 ZJH 当前品种存 state.json、不进撤销；当前品种被撤销掉后退到最小号
    void currentRecipe() {
        QTemporaryDir tmp;
        gw::Session session;
        openSample(session, tmp.path());
        QString strErr;
        QCOMPARE(session.currentRecipeNo(), 1);
        QVERIFY(session.execute(
            "新建品种", [](gw::Document& d, QString& e) { return gw::addRecipe(d, "φ10", 1, e) > 0; }, strErr));
        QVERIFY(session.setCurrentRecipe(3, strErr));
        QCOMPARE(session.undoCount(), 1);  // 20261119 ZJH 切品种不进撤销栈
        QVERIFY(!session.setCurrentRecipe(9, strErr));
        QCOMPARE(gw::ProjectStore(tmp.path()).readState().nCurrentRecipeNo, 3);
        QVERIFY(session.undo());
        QCOMPARE(session.currentRecipeNo(), 1);  // 20261119 ZJH 品种 3 没了
        QVERIFY(session.redo());
        QCOMPARE(session.currentRecipeNo(), 3);  // 20261119 ZJH 回来了，state 里记的仍是 3
    }

    // 20261129 ZJH 调机中标记跟着会话：进调机占着，上位机接口那样的（不许别人调机时存）存不了；退调机、关方案都放掉
    void tuningMark() {
        QTemporaryDir tmp;
        gw::Session session;
        openSample(session, tmp.path());
        QString strErr;
        QVERIFY(!session.tuning());
        QVERIFY2(session.setTuning(true, strErr), qPrintable(strErr));
        QVERIFY(session.tuning());
        gw::ProjectStore host(tmp.path());
        host.setRefuseWhileTuning(true);
        host.setLockWaitMs(100);
        gw::OpenResult opened = host.open();
        QVERIFY(opened.bOk);
        QVERIFY(gw::renameShot(opened.doc, 3, "上位机", strErr));
        QVERIFY(!host.save(opened.doc, strErr));
        QCOMPARE(host.lastSaveFail(), gw::SaveFail::Tuning);
        QVERIFY(session.setTuning(false, strErr));
        QVERIFY(!session.tuning());
        QVERIFY2(host.save(opened.doc, strErr), qPrintable(strErr));
        QVERIFY(session.setTuning(true, strErr));
        session.closeProject();
        QVERIFY(!session.tuning());
        QVERIFY(!QFile::exists(QDir(tmp.path()).filePath("tuning.lock")));
        QVERIFY(!session.setTuning(true, strErr));  // 20261129 ZJH 没有方案
    }

    // 20261129 ZJH 别人（上位机接口）存了品种 1：会话收到通知（监视方案目录），读回来换上，
    // 撤销栈里和品种 1 无关的步留着、撤销它们不会把别人的改动盖回去；自己存的不算别人的改动
    void externalRecipeReload() {
        QTemporaryDir tmp;
        gw::Session session;
        session.setMergeWindowMs(0);
        openSample(session, tmp.path());
        QString strErr;
        QSignalSpy spy(&session, &gw::Session::externalSaved);
        // 20261129 ZJH 观微这边先改品种 2、改拍照位名：和品种 1 无关
        QVERIFY(session.execute(
            "改名", [](gw::Document& d, QString& e) { return gw::renameShot(d, 3, "观微改的", e); }, strErr));
        QVERIFY(session.execute(
            "品种2", [](gw::Document& d, QString& e) { return gw::renameRecipe(d, 2, "大件改", e); }, strErr));
        QVERIFY(session.flush(strErr));
        // 20261129 ZJH 自己存的：有通知也没有别人的改动
        QTRY_VERIFY_WITH_TIMEOUT(spy.count() >= 1, 5000);
        gw::Session::ExternalReload reload = session.prepareExternal();
        QCOMPARE(reload.eKind, gw::Session::ExternalReload::Kind::None);
        spy.clear();

        gw::ProjectStore host(tmp.path());
        host.setWriterName(QStringLiteral("上位机接口"));
        gw::OpenResult opened = host.open();
        QVERIFY(opened.bOk);
        QVERIFY(gw::setToolParams(
            opened.doc, 1, 5,
            gw::JsonNode::object({{"trained", gw::JsonNode::boolean(true)}, {"minScore", gw::JsonNode::number(0.77)}}),
            strErr));
        QVERIFY(host.save(opened.doc, strErr));
        QTRY_VERIFY_WITH_TIMEOUT(spy.count() >= 1, 5000);
        reload = session.prepareExternal();
        QCOMPARE(reload.eKind, gw::Session::ExternalReload::Kind::Ready);
        QCOMPARE(reload.listRecipeNos, QList<int>{1});
        QVERIFY2(reload.listWhat.join("；").contains("上位机接口"), qPrintable(reload.listWhat.join("；")));
        QVERIFY(reload.pDocNew);
        QCOMPARE(reload.pDocNew->mapRecipes[1], opened.doc.mapRecipes[1]);
        QCOMPARE(reload.pDocNew->mapRecipes[2].strName, QString("大件改"));  // 20261129 ZJH 别的品种用观微的
        QCOMPARE(session.doc()->mapRecipes[1].mapToolParams.value(5).find("minScore"), nullptr);  // 20261129 ZJH 还没换
        QSignalSpy spyDoc(&session, &gw::Session::documentChanged);
        session.adoptExternal(reload);
        QCOMPARE(spyDoc.count(), 1);
        QCOMPARE(session.doc()->mapRecipes[1], opened.doc.mapRecipes[1]);
        QVERIFY(!session.hasUnsavedChanges());
        QCOMPARE(session.undoCount(), 2);  // 20261129 ZJH 两步都和品种 1 无关，留着
        QCOMPARE(session.prepareExternal().eKind, gw::Session::ExternalReload::Kind::None);
        // 20261129 ZJH 撤销一步：品种 2 回去，品种 1 还是上位机改的，存盘也不冲突
        QVERIFY(session.undo());
        QVERIFY2(session.flush(strErr), qPrintable(strErr));
        gw::ProjectStore check(tmp.path(), gw::StoreMode::ReadOnly);
        const gw::OpenResult reread = check.open();
        QVERIFY(reread.bOk);
        QCOMPARE(reread.doc.mapRecipes[1], opened.doc.mapRecipes[1]);
        QCOMPARE(reread.doc.mapRecipes[2].strName, QString("φ12 大件"));
        QVERIFY(session.redo());
        QVERIFY(session.flush(strErr));

        // 20261129 ZJH 观微改过品种 1 的那一步以前的都撤不了了（撤回去会把别人的改动盖掉）
        QVERIFY(session.execute(
            "品种1", [](gw::Document& d, QString& e) { return gw::renameRecipe(d, 1, "小件改", e); }, strErr));
        QVERIFY(session.execute(
            "改名2", [](gw::Document& d, QString& e) { return gw::renameShot(d, 3, "再改", e); }, strErr));
        QVERIFY(session.flush(strErr));
        opened = host.open();
        QVERIFY(opened.bOk);
        QVERIFY(gw::renameRecipe(opened.doc, 1, "上位机又改", strErr));
        spy.clear();
        QVERIFY(host.save(opened.doc, strErr));
        QTRY_VERIFY_WITH_TIMEOUT(spy.count() >= 1, 5000);
        reload = session.prepareExternal();
        QCOMPARE(reload.eKind, gw::Session::ExternalReload::Kind::Ready);
        session.adoptExternal(reload);
        QCOMPARE(session.doc()->mapRecipes[1].strName, QString("上位机又改"));
        QCOMPARE(session.undoCount(), 1);  // 20261129 ZJH 只剩“改名2”
        QCOMPARE(session.undoName(), QString("改名2"));
    }

    // 20261129 ZJH 观微有没存上的改动、和别人改的冲突（后保存的失败）：说清原因，不换；方案文件被改了：要重新打开
    void externalConflictAndStructure() {
        QTemporaryDir tmp;
        gw::Session session;
        session.setMergeWindowMs(60000);  // 20261129 ZJH 不让它自己落盘
        openSample(session, tmp.path());
        QString strErr;
        gw::ProjectStore host(tmp.path());
        host.setWriterName(QStringLiteral("上位机接口"));
        gw::OpenResult opened = host.open();
        QVERIFY(opened.bOk);
        QVERIFY(gw::renameRecipe(opened.doc, 1, "上位机改", strErr));
        QVERIFY(host.save(opened.doc, strErr));
        QVERIFY(session.execute(
            "品种1", [](gw::Document& d, QString& e) { return gw::renameRecipe(d, 1, "观微改", e); }, strErr));
        gw::Session::ExternalReload reload = session.prepareExternal();
        QCOMPARE(reload.eKind, gw::Session::ExternalReload::Kind::Failed);
        QVERIFY2(reload.strErr.contains("上位机接口") && reload.strErr.contains("品种 1"), qPrintable(reload.strErr));
        QCOMPARE(session.doc()->mapRecipes[1].strName, QString("观微改"));

        QTemporaryDir tmp2;
        gw::Session session2;
        openSample(session2, tmp2.path());
        gw::ProjectStore host2(tmp2.path());
        host2.setWriterName(QStringLiteral("上位机接口"));
        opened = host2.open();
        QVERIFY(gw::renameShot(opened.doc, 3, "结构", strErr));
        QVERIFY(host2.save(opened.doc, strErr));
        reload = session2.prepareExternal();
        QCOMPARE(reload.eKind, gw::Session::ExternalReload::Kind::Failed);
        QVERIFY2(reload.strErr.contains("重新打开"), qPrintable(reload.strErr));
    }

    // 20261129 ZJH 当前品种跟随（R1e）：上位机换了品种，会话收到通知，换上（不再写 state.json，不来回触发）
    void externalStateFollow() {
        QTemporaryDir tmp;
        gw::Session session;
        openSample(session, tmp.path());
        QString strErr;
        QCOMPARE(session.currentRecipeNo(), 1);
        QSignalSpy spy(&session, &gw::Session::externalSaved);
        gw::ProjectStore host(tmp.path());
        host.setWriterName(QStringLiteral("上位机接口"));
        QVERIFY(host.open().bOk);
        host.readState();
        QVERIFY(host.writeState({2}, strErr));
        QTRY_VERIFY_WITH_TIMEOUT(spy.count() >= 1, 5000);
        gw::Session::ExternalReload reload = session.prepareExternal();
        QCOMPARE(reload.eKind, gw::Session::ExternalReload::Kind::Ready);
        QCOMPARE(reload.nStateRecipe, 2);
        QSignalSpy spyDoc(&session, &gw::Session::documentChanged);
        session.adoptExternal(reload);
        QCOMPARE(session.currentRecipeNo(), 2);
        QVERIFY(spyDoc.count() >= 1);
        QVERIFY(host.externalChanges().isEmpty());  // 20261129 ZJH 观微跟着换没再写，上位机不会再当成变化
        QCOMPARE(session.prepareExternal().eKind, gw::Session::ExternalReload::Kind::None);
        // 20261129 ZJH 观微自己换：上位机看得到
        QVERIFY(session.setCurrentRecipe(1, strErr));
        QCOMPARE(host.externalChanges().nStateRecipe, 1);
        // 20261129 ZJH 上位机换到一个观微这里没有的品种：换不上，说清
        QVERIFY(host.writeState({9}, strErr));
        reload = session.prepareExternal();
        QCOMPARE(reload.eKind, gw::Session::ExternalReload::Kind::Failed);
        QVERIFY2(reload.strErr.contains("品种 9"), qPrintable(reload.strErr));
    }
};

QTEST_GUILESS_MAIN(TstSession)
#include "tst_session.moc"
