// 20261119 ZJH 崩溃记录用例：访问违例和未捕获异常都写出 dump 文件
#include <QtTest>

// 20261119 ZJH 崩溃记录测试类
class TstCrash : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261119 ZJH 两种崩溃方式
    void writesDump_data() {
        QTest::addColumn<QString>("strMode");
        QTest::newRow("访问违例") << "av";
        QTest::newRow("未捕获异常") << "throw";
    }

    // 20261119 ZJH 子进程崩溃后目录里有一个非空 .dmp
    void writesDump() {
        QFETCH(QString, strMode);
        QTemporaryDir tmpDir;
        QVERIFY(tmpDir.isValid());
        QProcess proc;  // 20261119 ZJH 跑辅助程序
        proc.start(QStringLiteral(GW_BIN_DIR "/gw_crash_helper"), {tmpDir.path(), strMode});
        QVERIFY(proc.waitForFinished(30000));  // 20261119 ZJH 等它崩完，30 秒超时
        QVERIFY(proc.exitCode() != 0);         // 20261119 ZJH 崩溃退出码非 0
        const QFileInfoList listDumps = QDir(tmpDir.path()).entryInfoList({"crash_*.dmp"}, QDir::Files);
        QCOMPARE(listDumps.size(), 1);             // 20261119 ZJH 恰好一个 dump
        QVERIFY(listDumps.first().size() > 1000);  // 20261119 ZJH 不是空文件
    }

    // 20261124 ZJH 崩了自己重开（docs/08 第 1 节）：写完记录再起一个本程序；开了不到最短时间就崩的不重开
    void restartsAfterCrash() {
        QTemporaryDir tmpDir;
        QVERIFY(tmpDir.isValid());
        QProcess proc;
        // 20261124 ZJH 目录带结尾反斜杠：重开的命令行引号不能被它吃掉
        proc.start(QStringLiteral(GW_BIN_DIR "/gw_crash_helper"),
                   {QDir::toNativeSeparators(tmpDir.path()) + QLatin1Char('\\'), QStringLiteral("av-restart")});
        QVERIFY(proc.waitForFinished(30000));
        QVERIFY(proc.exitCode() != 0);
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(tmpDir.filePath("restarted.txt")), 10000);
        QCOMPARE(QDir(tmpDir.path()).entryInfoList({"crash_*.dmp"}, QDir::Files).size(), 1);
    }
    void noRestartWhenYoung() {
        QTemporaryDir tmpDir;
        QVERIFY(tmpDir.isValid());
        QProcess proc;
        proc.start(QStringLiteral(GW_BIN_DIR "/gw_crash_helper"), {tmpDir.path(), QStringLiteral("av-restart-young")});
        QVERIFY(proc.waitForFinished(30000));
        QVERIFY(proc.exitCode() != 0);
        QTest::qWait(3000);
        QVERIFY(!QFileInfo::exists(tmpDir.filePath("restarted.txt")));
    }
};

QTEST_GUILESS_MAIN(TstCrash)
#include "tst_crash.moc"
