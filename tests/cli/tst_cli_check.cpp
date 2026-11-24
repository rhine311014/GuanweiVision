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
};

QTEST_GUILESS_MAIN(TstCliCheck)
#include "tst_cli_check.moc"
