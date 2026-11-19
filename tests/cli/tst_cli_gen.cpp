// 20261119 ZJH gw-cli gen 用例：图和真值成对生成；同种子两次输出逐字节相同；参数不对回用法错误
#include <QtTest>

#include "gw/acq/ImageFile.h"
#include "gw/acq/Synth.h"

namespace {

// 20261119 ZJH 跑 gw-cli，返回退出码
int runCli(const QStringList& listArgs, QByteArray* pStdErr = nullptr) {
    QProcess proc;
    proc.start(QStringLiteral(GW_BIN_DIR "/gw-cli"), listArgs);
    // 20261119 ZJH 60 秒超时：跑不完算失败
    if (!proc.waitForFinished(60000)) {
        proc.kill();
        return -1;
    }
    if (pStdErr) {
        *pStdErr = proc.readAllStandardError();
    }
    return proc.exitCode();
}

// 20261119 ZJH 读整个文件
QByteArray readAll(const QString& strPath) {
    QFile file(strPath);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

}  // namespace

// 20261119 ZJH gw-cli gen 测试类
class TstCliGen : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261119 ZJH 生成：图、真值成对；同种子逐字节相同；真值和图一致
    void generate() {
        QTemporaryDir tmpA;
        QTemporaryDir tmpB;
        const QStringList listCommon{"gen", "--preset",    "φ8 小件", "--count", "5", "--seed",
                                     "42",  "--bad-ratio", "0.4",     "--noise", "2"};
        QCOMPARE(runCli(listCommon + QStringList{"--out", tmpA.path()}), 0);
        QCOMPARE(runCli(listCommon + QStringList{"--out", tmpB.path()}), 0);
        for (int i = 1; i <= 5; ++i) {
            const QString strBase = QStringLiteral("%1").arg(i, 4, 10, QLatin1Char('0'));
            const QByteArray baPng = readAll(tmpA.filePath(strBase + ".png"));
            QVERIFY(!baPng.isEmpty());
            QCOMPARE(readAll(tmpB.filePath(strBase + ".png")), baPng);  // 20261119 ZJH 逐字节相同
            const QJsonObject objTruth =
                QJsonDocument::fromJson(readAll(tmpA.filePath(strBase + ".truth.json"))).object();
            const auto truth = gw::SynthTruth::fromJson(objTruth);
            QVERIFY(truth);
            // 20261119 ZJH 真值就是第 i 张的参数算出来的
            gw::SynthSeries series;
            series.part = *gw::synthPreset("φ8 小件");
            series.nSeed = 42;
            series.dBadRatio = 0.4;
            series.dNoiseSigma = 2;
            gw::SynthTruth truthExpected;
            const gw::Image img = gw::renderSynth(gw::synthSeriesParams(series, i), &truthExpected);
            QCOMPARE(truth->dHoleDiameter, truthExpected.dHoleDiameter);
            QCOMPARE(truth->bBad, truthExpected.bBad);
            QString strErr;
            QVERIFY(gw::readImageFile(tmpA.filePath(strBase + ".png"), strErr) == img);  // 20261119 ZJH PNG 无损
        }
    }

    // 20261119 ZJH 参数不对：缺必填、预设不认识、数字写错、不认识的选项都回 2
    void badArgs() {
        QTemporaryDir tmp;
        QByteArray baErr;
        QCOMPARE(runCli({"gen", "--out", tmp.path()}, &baErr), 2);
        QCOMPARE(runCli({"gen", "--preset", "φ99", "--out", tmp.path()}, &baErr), 2);
        QVERIFY(QString::fromUtf8(baErr).contains("φ99"));
        QCOMPARE(runCli({"gen", "--preset", "φ8 小件", "--out", tmp.path(), "--noise", "abc"}, &baErr), 2);
        QCOMPARE(runCli({"gen", "--preset", "φ8 小件", "--out", tmp.path(), "--bogus"}, &baErr), 2);
        QCOMPARE(runCli({"gen", "--preset", "φ8 小件", "--out", tmp.path(), "--count", "0"}, &baErr), 2);
        QCOMPARE(runCli({"frobnicate"}, &baErr), 2);
        QVERIFY(QDir(tmp.path()).entryList(QDir::Files).isEmpty());  // 20261119 ZJH 什么都没生成
    }
};

QTEST_GUILESS_MAIN(TstCliGen)
#include "tst_cli_gen.moc"
