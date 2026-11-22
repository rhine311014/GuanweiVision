// 20261119 ZJH P0 验收（docs/02“验收”）：
// 1. gw-cli run 对合成图文件夹跑 1000 拍：记录 1000 行，序号连续，进程内存不涨（首尾差 < 5%）
// 2. tests/ 全过（由 ctest 本身保证，这里不重复）
// 3. 跑的过程中强杀进程 20 次，每次重启都能打开方案，内容是最后一次成功落盘的状态
// 4. 把 project.json 截断一半：能用 .bak 打开并报警；两份都截断：拒绝打开，提示清楚
// 5. 假工具设成耗时 5 秒：2 秒时该拍返回 −4，下一拍照常
#include <QtTest>
#include <random>

#include "../core/TestTools.h"
#include "gw/core/ProjectStore.h"
#include "gw/core/StationRunner.h"

using namespace gw;

namespace {

// 20261119 ZJH 跑程序，返回退出码，带回输出
int runExe(const QString& strExe, const QStringList& listArgs, QByteArray* pOut = nullptr, QByteArray* pErr = nullptr,
           int nTimeoutMs = 600000) {
    QProcess proc;
    proc.start(QStringLiteral(GW_BIN_DIR "/") + strExe, listArgs);
    // 20261119 ZJH 超时算失败
    if (!proc.waitForFinished(nTimeoutMs)) {
        proc.kill();
        return -1;
    }
    if (pOut) {
        *pOut = proc.readAllStandardOutput();
    }
    if (pErr) {
        *pErr = proc.readAllStandardError();
    }
    return proc.exitCode();
}

// 20261119 ZJH 生成合成图文件夹，建一个用它回放的方案，返回方案目录
QString makeProject(const QTemporaryDir& tmp) {
    const QString strImages = tmp.filePath("images");
    if (runExe("gw-cli", {"gen", "--preset", "φ8 小件", "--count", "20", "--noise", "2", "--out", strImages}) != 0) {
        return {};
    }
    QString strErr;
    auto doc = createProject("验收线", "φ8 小件", {{"工位1", 1}}, strErr);
    doc->project.listCameras[0].strSource = strImages;
    const QString strProject = tmp.filePath("projects/验收线");
    ProjectStore store(strProject);
    store.save(*doc, strErr);
    // 20261119 ZJH 再保存一次让 .bak 出现（与现场一样，方案改过不止一次）
    renameStation(*doc, doc->project.listStations[0].nId, "第0版", strErr);
    store.save(*doc, strErr);
    return strProject;
}

}  // namespace

// 20261119 ZJH P0 验收测试类
class TstP0Acceptance : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261119 ZJH 验收 1：1000 拍
    void run1000Shots() {
        QTemporaryDir tmp;
        const QString strProject = makeProject(tmp);
        QVERIFY(!strProject.isEmpty());
        const QString strData = tmp.filePath("data");
        QByteArray baOut, baErr;
        QCOMPARE(
            runExe("gw-cli", {"run", "--project", strProject, "--shot", "1/1", "--count", "1000", "--data", strData},
                   &baOut, &baErr),
            0);
        const QString strOut = QString::fromUtf8(baOut);
        qInfo().noquote() << strOut;
        QVERIFY2(strOut.contains(QStringLiteral("写入 1000 行，丢弃 0 行")), qPrintable(strOut));
        // 20261119 ZJH 记录 1000 行、序号连续
        const QStringList listFiles = QDir(strData + "/records").entryList({"*.jsonl"});
        QCOMPARE(listFiles.size(), 1);
        QFile file(strData + "/records/" + listFiles[0]);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QList<QByteArray> listLines = file.readAll().trimmed().split('\n');
        QCOMPARE(listLines.size(), 1000);
        for (int i = 0; i < 1000; ++i) {
            QCOMPARE(QJsonDocument::fromJson(listLines[i]).object()["seq"].toInt(), i + 1);
        }
        // 20261119 ZJH 内存首尾差 < 5%：从汇总行里取“变化 x%”
        static const QRegularExpression s_reGrowth(QStringLiteral("变化 (-?[0-9.]+)%"));
        const QRegularExpressionMatch match = s_reGrowth.match(strOut);
        QVERIFY(match.hasMatch());
        // 20261122 ZJH 内存那一行照打出来（偶发超 5% 时看得到首尾各是多少）
        static const QRegularExpression s_reMemLine(QStringLiteral("堆上在用内存[^\n]*"));
        qInfo().noquote() << s_reMemLine.match(strOut).captured(0);
        QVERIFY2(match.captured(1).toDouble() < 5.0, qPrintable(match.captured(0)));
        // 20261122 ZJH 内存里扣掉了在途图像，另查图像张数没越积越多（队列、显示槽里有限几张）
        static const QRegularExpression s_reImages(QStringLiteral("结束时在途图像 ([0-9]+) 张"));
        const QRegularExpressionMatch matchImages = s_reImages.match(strOut);
        QVERIFY2(matchImages.hasMatch(), qPrintable(strOut));
        QVERIFY2(matchImages.captured(1).toInt() <= 10, qPrintable(matchImages.captured(0)));
    }

    // 20261119 ZJH 验收 3：边改边存时强杀 20 次，每次都能打开，内容是最后一次成功落盘（或正在落的那一次）
    void kill20Times() {
        QTemporaryDir tmp;
        const QString strProject = makeProject(tmp);
        QVERIFY(!strProject.isEmpty());
        std::mt19937 gen(20261119);  // 20261119 ZJH 杀的时刻随机但可复现
        int nLastSeen = 0;           // 20261119 ZJH 上一轮看到的版本
        for (int nRound = 1; nRound <= 20; ++nRound) {
            QProcess proc;
            proc.start(QStringLiteral(GW_BIN_DIR "/gw_edit_helper"), {strProject});
            QVERIFY(proc.waitForStarted(10000));
            // 20261119 ZJH 等它至少存过一次（进程启动快慢不一），再在随机时刻杀掉
            QByteArray baOut;  // 20261119 ZJH 累积的标准输出
            QElapsedTimer timerStart;
            timerStart.start();
            while (!baOut.contains("saved") && timerStart.elapsed() < 10000) {
                proc.waitForReadyRead(50);
                baOut += proc.readAllStandardOutput();
            }
            QVERIFY2(baOut.contains("saved"), "辅助程序 10 秒内没存过");
            QTest::qWait(static_cast<int>(gen() % 300));
            proc.kill();  // 20261119 ZJH Windows 上是 TerminateProcess，不给进程任何收尾机会
            QVERIFY(proc.waitForFinished(10000));
            baOut += proc.readAllStandardOutput();
            int nLastSaved = 0;  // 20261119 ZJH 进程报告的最后一次成功落盘
            const QList<QByteArray> listLines = baOut.split('\n');
            for (const QByteArray& baLine : listLines) {
                if (baLine.startsWith("saved ")) {
                    nLastSaved = baLine.mid(6).trimmed().toInt();
                }
            }
            // 20261119 ZJH 重启打开
            const OpenResult opened = ProjectStore(strProject).open();
            QVERIFY2(opened.bOk, qPrintable(QStringLiteral("第 %1 次：%2").arg(nRound).arg(opened.strErr)));
            const QString strName = opened.doc.project.listStations[0].strName;
            const int nVersion = strName.mid(1).chopped(1).toInt();
            QVERIFY2(nLastSaved > nLastSeen, qPrintable(QStringLiteral("第 %1 次：进程被杀前没存过").arg(nRound)));
            // 20261119 ZJH 内容是最后报告的版本，或者杀的时候刚写完、还没来得及报告的下一版
            QVERIFY2(
                nVersion == nLastSaved || nVersion == nLastSaved + 1,
                qPrintable(QStringLiteral("第 %1 次：报告 %2，打开是 %3").arg(nRound).arg(nLastSaved).arg(strName)));
            // 20261119 ZJH 模板文件和方案是同一版（同一次落盘写的）
            const QByteArray baModel = opened.doc.mapRecipes[1].mapModels.value("tool4.bin");
            if (nVersion > 0 && !baModel.isEmpty()) {
                QCOMPARE(baModel.at(0), static_cast<char>('a' + nVersion % 26));
            }
            nLastSeen = nVersion;
        }
    }

    // 20261119 ZJH 验收 4：截断一半用备份并报警；两份都截断拒绝打开、提示清楚（经命令行）
    void truncatedProject() {
        QTemporaryDir tmp;
        const QString strProject = makeProject(tmp);
        const QString strMain = strProject + "/project.json";
        // 20261119 ZJH 截断文件的一半
        const auto truncateHalf = [](const QString& strPath) {
            QFile file(strPath);
            QVERIFY(file.open(QIODevice::ReadWrite));
            QVERIFY(file.resize(file.size() / 2));
        };
        truncateHalf(strMain);
        QByteArray baOut, baErr;
        QCOMPARE(runExe("gw-cli", {"run", "--project", strProject, "--shot", "1/1", "--data", tmp.filePath("d")},
                        &baOut, &baErr),
                 0);
        QVERIFY2(QString::fromUtf8(baErr).contains(QStringLiteral("方案文件损坏，已用备份")), baErr.constData());
        truncateHalf(strMain + ".bak");
        QCOMPARE(runExe("gw-cli", {"run", "--project", strProject, "--shot", "1/1", "--data", tmp.filePath("d")},
                        &baOut, &baErr),
                 1);
        const QString strErr = QString::fromUtf8(baErr);
        QVERIFY2(strErr.contains(QStringLiteral("打不开方案")) && strErr.contains(QStringLiteral("备份")),
                 qPrintable(strErr));
    }

    // 20261119 ZJH 验收 5：假工具 5 秒，缺省总超时 2 秒：该拍约 2 秒时回 −4；下一拍照常
    void fiveSecondToolTimesOut() {
        ToolRegistry registry;
        test::makeRegistry(registry);
        int nShot = 0, nSource = 0;
        Document doc = test::oneShotDoc(nShot, nSource);
        const int nFake =
            test::appendTool(doc, nShot, "fake", "慢工具", JsonNode::object({{"delayMs", JsonNode::number(5000)}}));
        // 20261119 ZJH 取图给一张固定的图
        class FixedSource : public IImageSource {
        public:
            bool grab(const Shot&, const ParamSet*, int, ShotImages& out, QString&) override {
                out = {test::grayFrame()};
                return true;
            }
        } source;
        StationRunner runner(registry, source,
                             doc.project.listStations[0].nId);  // 20261119 ZJH 缺省设置：总超时 2000 ms
        runner.setDocument(std::make_shared<const Document>(doc), 1);
        QList<std::shared_ptr<const ShotResult>> listResults;
        std::mutex mutex;
        runner.setOutputCallback([&](const ShotOutput& out) {
            std::lock_guard<std::mutex> lock(mutex);
            listResults << out.pResult;
        });
        QString strErr;
        QElapsedTimer timer;
        timer.start();
        QVERIFY(runner.trigger(1, strErr));
        QVERIFY(runner.waitIdle(10000));
        const qint64 nMs = timer.elapsed();
        QVERIFY2(nMs >= 1900 && nMs < 2600, qPrintable(QString::number(nMs)));  // 20261119 ZJH 2 秒左右，不是 5 秒
        QCOMPARE(listResults[0]->nCode, shot_code::s_nTimeout);
        // 20261119 ZJH 下一拍照常（工具改回不耗时）
        QVERIFY(setToolParams(doc, 1, nFake, JsonNode::object({{"delayMs", JsonNode::number(0)}}), strErr));
        runner.setDocument(std::make_shared<const Document>(doc), 1);
        QVERIFY(runner.trigger(1, strErr));
        QVERIFY(runner.waitIdle(10000));
        QCOMPARE(listResults[1]->nCode, shot_code::s_nNone);
        QVERIFY(listResults[1]->listPieces[0].listTools[1].result.ok());
    }
};

QTEST_GUILESS_MAIN(TstP0Acceptance)
#include "tst_p0_acceptance.moc"
