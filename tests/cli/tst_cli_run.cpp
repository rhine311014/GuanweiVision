// 20261119 ZJH gw-cli run 用例：合成图文件夹 → 方案 → 跑 N 拍 → 记录 N 行、序号连续；参数不对明确失败
#include <QtTest>

#include "gw/core/ModelEdit.h"
#include "gw/core/ProjectStore.h"

namespace {

// 20261119 ZJH 跑 gw-cli，返回退出码，带回标准输出和错误
int runCli(const QStringList& listArgs, QByteArray* pOut = nullptr, QByteArray* pErr = nullptr) {
    QProcess proc;
    proc.start(QStringLiteral(GW_BIN_DIR "/gw-cli"), listArgs);
    // 20261119 ZJH 120 秒超时
    if (!proc.waitForFinished(120000)) {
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

}  // namespace

// 20261119 ZJH gw-cli run 测试类
class TstCliRun : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261119 ZJH 跑 30 拍：记录 30 行，序号 1..30，汇总行正确
    void runFolder() {
        QTemporaryDir tmp;
        const QString strImages = tmp.filePath("images");
        QCOMPARE(runCli({"gen", "--preset", "φ8 小件", "--count", "12", "--out", strImages}), 0);
        QString strErr;
        auto doc = gw::createProject("测试线", "φ8 小件", {{"工位1", 1}}, strErr);
        doc->project.listCameras[0].strSource = strImages;  // 20261119 ZJH 回放文件夹（混着真值 JSON，会被跳过）
        const QString strProject = tmp.filePath("projects/测试线");
        QVERIFY(gw::ProjectStore(strProject).save(*doc, strErr));
        const QString strData = tmp.filePath("data");
        QByteArray baOut, baErr;
        const int nRet = runCli({"run", "--project", strProject, "--shot", "1/1", "--count", "30", "--data", strData},
                                &baOut, &baErr);
        QVERIFY2(nRet == 0, baErr.constData());
        const QString strOut = QString::fromUtf8(baOut);
        QVERIFY2(strOut.contains(QStringLiteral("共 30 拍")), qPrintable(strOut));
        QVERIFY2(strOut.contains(QStringLiteral("写入 30 行")), qPrintable(strOut));
        const QStringList listFiles = QDir(strData + "/records").entryList({"*.jsonl"});
        QCOMPARE(listFiles.size(), 1);
        QFile file(strData + "/records/" + listFiles[0]);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QList<QByteArray> listLines = file.readAll().trimmed().split('\n');
        QCOMPARE(listLines.size(), 30);
        for (int i = 0; i < 30; ++i) {
            const QJsonObject obj = QJsonDocument::fromJson(listLines[i]).object();
            QCOMPARE(obj["seq"].toInt(), i + 1);
            QCOMPARE(obj["result"].toString(), QStringLiteral("—"));  // 20261119 ZJH 只有图像源，没有判定
        }
        QVERIFY(QDir(strData + "/logs").entryList({"gw-cli_*.log"}).size() == 1);  // 20261119 ZJH 日志写了
        // 20261119 ZJH 方案文件没被改（命令行只读）
        QVERIFY(!QFile::exists(strProject + "/project.json.bak"));
    }

    // 20261119 ZJH 参数不对：缺参数、拍照号不存在、工位不存在回 2；方案打不开、相机打不开回 1
    void badArgs() {
        QTemporaryDir tmp;
        QString strErr;
        auto doc = gw::createProject("测试线", "品种1", {{"工位1", 1}}, strErr);
        doc->project.listCameras[0].strSource = tmp.filePath("没有这个文件夹");
        const QString strProject = tmp.filePath("p");
        QVERIFY(gw::ProjectStore(strProject).save(*doc, strErr));
        QByteArray baErr;
        QCOMPARE(runCli({"run", "--project", strProject}, nullptr, &baErr), 2);
        QCOMPARE(runCli({"run", "--project", strProject, "--shot", "1/9", "--data", tmp.path()}, nullptr, &baErr), 2);
        QCOMPARE(runCli({"run", "--project", strProject, "--shot", "工位9/1", "--data", tmp.path()}, nullptr, &baErr),
                 2);
        QCOMPARE(runCli({"run", "--project", strProject, "--shot", "1/0", "--data", tmp.path()}, nullptr, &baErr), 2);
        QCOMPARE(
            runCli({"run", "--project", tmp.filePath("nope"), "--shot", "1/1", "--data", tmp.path()}, nullptr, &baErr),
            1);
        QCOMPARE(runCli({"run", "--project", strProject, "--shot", "1/1", "--data", tmp.path()}, nullptr, &baErr), 1);
        QVERIFY2(QString::fromUtf8(baErr).contains(QStringLiteral("不存在")), baErr.constData());
    }
};

QTEST_GUILESS_MAIN(TstCliRun)
#include "tst_cli_run.moc"
