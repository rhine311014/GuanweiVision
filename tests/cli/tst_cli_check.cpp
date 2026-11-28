// 20261124 ZJH gw-cli check 自检（docs/08 第 2 节，验收 1）：HALCON 是延迟加载的，PATH 里没有 HALCON 时程序照样能开，
// 明确说“没装 HALCON 运行时”并返回 1；有 HALCON 时报版本、返回 0
#include <QtTest>

#include "gw/tools/Builtin.h"

class TstCliCheck : public QObject {
    Q_OBJECT

private:
    // 20261124 ZJH 跑一次 gw-cli check；env 为空时照抄当前环境
    static int runCheck(const QProcessEnvironment& env, QString& strOut) {
        QProcess proc;
        proc.setProcessEnvironment(env);
        proc.start(QStringLiteral(GW_BIN_DIR "/gw-cli"), {QStringLiteral("check")});
        if (!proc.waitForFinished(60000)) {
            proc.kill();
            return -100;
        }
        strOut = QString::fromUtf8(proc.readAllStandardOutput() + proc.readAllStandardError());
        return proc.exitStatus() == QProcess::NormalExit ? proc.exitCode() : -101;
    }

private Q_SLOTS:
    // 20261124 ZJH 没有 HALCON：能开、说清、返回 1
    void withoutHalcon() {
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        const QString strSys = qEnvironmentVariable("SystemRoot", QStringLiteral("C:\\Windows"));
        env.insert(QStringLiteral("PATH"), QStringLiteral("%1\\System32;%1").arg(strSys));
        env.remove(QStringLiteral("HALCONROOT"));
        QString strOut;
        const int nCode = runCheck(env, strOut);
        QVERIFY2(nCode == 1, qPrintable(QStringLiteral("退出码 %1：%2").arg(nCode).arg(strOut)));
        QVERIFY2(strOut.contains(QStringLiteral("没装 HALCON 运行时")), qPrintable(strOut));
        // 20261127 ZJH HALCON 用不了时不去查字库、深度学习（查也查不了），不多写两行让人误会
        QVERIFY2(!strOut.contains(QStringLiteral("字符识别自带字库")), qPrintable(strOut));
        QVERIFY2(strOut.contains(QStringLiteral(GW_VERSION_STRING)), qPrintable(strOut));
    }

    // 20261124 ZJH 有 HALCON（用例环境 PATH 里有）：报版本、返回 0
    void withHalcon() {
        if (!gw::toolsHaveHalcon()) {
            QSKIP("本次构建没带 HALCON");
        }
        QString strOut;
        const int nCode = runCheck(QProcessEnvironment::systemEnvironment(), strOut);
        QVERIFY2(nCode == 0, qPrintable(QStringLiteral("退出码 %1：%2").arg(nCode).arg(strOut)));
        QVERIFY2(strOut.contains(QStringLiteral("HALCON：26.05")), qPrintable(strOut));
    }

    // 20261127 ZJH HALCON 能用时再多查两样（上线差距清单）：字符识别的自带字库读不读得到、HALCON 深度学习认不认得到
    // 设备。安装包里只带 halcon.dll、halconcpp.dll 的机器上这两样可能没有，装完当场写出来，不等到现场用到才发现。
    // 这两样不影响退出码（HALCON 本身能用就是 0）
    void extras() {
        if (!gw::toolsHaveHalcon()) {
            QSKIP("本次构建没带 HALCON");
        }
        // 20261127 ZJH 本机 HALCON 用不了：这两行不会出现，跳过
        if (QString strWhy; !gw::halconRuntimeOk(strWhy)) {
            QSKIP(qPrintable(QStringLiteral("本机 HALCON 用不了：%1").arg(strWhy)));
        }
        QString strOut;
        const int nCode = runCheck(QProcessEnvironment::systemEnvironment(), strOut);
        QVERIFY2(nCode == 0, qPrintable(QStringLiteral("退出码 %1：%2").arg(nCode).arg(strOut)));
        QVERIFY2(strOut.contains(QStringLiteral("字符识别自带字库：")), qPrintable(strOut));
        QVERIFY2(strOut.contains(QStringLiteral("HALCON 深度学习：")), qPrintable(strOut));
        QVERIFY2(strOut.contains(QStringLiteral("Deep OCR 预训练模型：")), qPrintable(strOut));
        QVERIFY2(strOut.contains(QStringLiteral("AI 找线的边缘模型：")), qPrintable(strOut));
        QVERIFY2(strOut.contains(QStringLiteral("AI 匹配的模型：")), qPrintable(strOut));
        // 20261128 ZJH 标定板描述文件（HALCON 标定板、镜头畸变要）：发布文件夹里也要带，见 build_installer.sh
        QVERIFY2(strOut.contains(QStringLiteral("标定板描述文件：")), qPrintable(strOut));
        QVERIFY2(!strOut.contains(QStringLiteral("没回应")), qPrintable(strOut));
        // 20261127 ZJH 用例环境里有 HALCONROOT（装的是完整的 HALCON）：字库读得到
        if (!qEnvironmentVariableIsEmpty("HALCONROOT")) {
            QVERIFY2(strOut.contains(QStringLiteral("字符识别自带字库：在")), qPrintable(strOut));
            QVERIFY2(strOut.contains(QStringLiteral("标定板描述文件：在")), qPrintable(strOut));
        }
    }

    // 20261124 ZJH --out：安装包最后一页读的文件，UTF-8 带 BOM，和屏幕上的一样
    void outFile() {
        QTemporaryDir tmp;
        const QString strFile = tmp.filePath("check.txt");
        QProcess proc;
        proc.start(QStringLiteral(GW_BIN_DIR "/gw-cli"), {QStringLiteral("check"), QStringLiteral("--out"), strFile});
        QVERIFY(proc.waitForFinished(60000));
        QFile file(strFile);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray baText = file.readAll();
        QVERIFY(baText.startsWith("\xEF\xBB\xBF"));
        QVERIFY2(QString::fromUtf8(baText.mid(3)).contains(QStringLiteral("观微 " GW_VERSION_STRING)),
                 baText.constData());
        QVERIFY(QString::fromUtf8(baText).contains(QStringLiteral("HALCON：")));
    }

    // 20261127 ZJH 自检有时限（待确认 260 ②）：HALCON 在给的时间里没回话（浮动许可查不到时会一直等）就不再等，
    // 说清“没回应”、返回 1，进程自己退得掉——安装包最后一页等的就是它退出。给 1 ms：真的 HALCON 来不及回话
    void probeTimeout() {
        if (!gw::toolsHaveHalcon()) {
            QSKIP("本次构建没带 HALCON");
        }
        // 20261127 ZJH 这台机器上 HALCON 本来就用不了（没装运行时、没许可）：很快就报“没装”，轮不到超时，跳过
        if (QString strWhy; !gw::halconRuntimeOk(strWhy)) {
            QSKIP(qPrintable(QStringLiteral("本机 HALCON 用不了，测不了超时：%1").arg(strWhy)));
        }
        QTemporaryDir tmp;
        const QString strFile = tmp.filePath("check.txt");  // 20261127 ZJH 安装包读的那份
        QProcess proc;
        QElapsedTimer timer;  // 20261127 ZJH 量它多久退出
        timer.start();
        proc.start(QStringLiteral(GW_BIN_DIR "/gw-cli"), {QStringLiteral("check"), QStringLiteral("--timeout-ms"),
                                                          QStringLiteral("1"), QStringLiteral("--out"), strFile});
        QVERIFY2(proc.waitForFinished(20000), "gw-cli check 20 秒没退出");
        const QString strOut = QString::fromUtf8(proc.readAllStandardOutput() + proc.readAllStandardError());
        QVERIFY2(timer.elapsed() < 15000, qPrintable(QStringLiteral("%1 ms 才退出").arg(timer.elapsed())));
        QCOMPARE(proc.exitCode(), 1);
        QVERIFY2(strOut.contains(QStringLiteral("没回应")), qPrintable(strOut));
        QFile file(strFile);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QString strFileText = QString::fromUtf8(file.readAll());
        QVERIFY2(strFileText.contains(QStringLiteral("没回应")), qPrintable(strFileText));
    }

    // 20261127 ZJH --timeout-ms 后面不是正整数：用法错误（退出码 2），不当成缺省值悄悄跑
    void badTimeout() {
        for (const QString& strBad : {QStringLiteral("abc"), QStringLiteral("0"), QStringLiteral("-5")}) {
            QProcess proc;
            proc.start(QStringLiteral(GW_BIN_DIR "/gw-cli"),
                       {QStringLiteral("check"), QStringLiteral("--timeout-ms"), strBad});
            QVERIFY(proc.waitForFinished(60000));
            QVERIFY2(proc.exitCode() == 2,
                     qPrintable(QStringLiteral("“%1”退出码 %2").arg(strBad).arg(proc.exitCode())));
        }
        // 20261127 ZJH 后面什么也没跟：同样是用法错误
        QProcess proc;
        proc.start(QStringLiteral(GW_BIN_DIR "/gw-cli"), {QStringLiteral("check"), QStringLiteral("--timeout-ms")});
        QVERIFY(proc.waitForFinished(60000));
        QCOMPARE(proc.exitCode(), 2);
    }

    // 20261127 ZJH check 不认识的参数、拼错的、写成 --timeout-ms=5000 的、同一个给两次的、--out 后面没跟文件的：
    // 都是用法错误（退出码 2），并说出是哪一个，不悄悄按缺省值跑（硬规则 8）
    void unknownArgs() {
        const QList<QStringList> listBad{
            {QStringLiteral("--timeout-ms=5000")},
            {QStringLiteral("--timeout"), QStringLiteral("5000")},
            {QStringLiteral("--timeout-ms"), QStringLiteral("5000"), QStringLiteral("--timeout-ms"),
             QStringLiteral("6000")},
            {QStringLiteral("--out")},
            {QStringLiteral("whatever")},
        };
        for (const QStringList& listArgs : listBad) {
            QProcess proc;
            proc.start(QStringLiteral(GW_BIN_DIR "/gw-cli"), QStringList{QStringLiteral("check")} + listArgs);
            QVERIFY(proc.waitForFinished(60000));
            const QString strOut = QString::fromUtf8(proc.readAllStandardOutput() + proc.readAllStandardError());
            QVERIFY2(proc.exitCode() == 2,
                     qPrintable(
                         QStringLiteral("“%1”退出码 %2：%3").arg(listArgs.join(' ')).arg(proc.exitCode()).arg(strOut)));
            QVERIFY2(
                strOut.contains(QStringLiteral("参数不对")) || strOut.contains(QStringLiteral("--timeout-ms 后面")),
                qPrintable(strOut));
        }
    }
};

QTEST_GUILESS_MAIN(TstCliCheck)
#include "tst_cli_check.moc"
