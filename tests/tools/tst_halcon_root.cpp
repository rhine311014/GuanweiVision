// 20261127 ZJH 发布文件夹里带了 HALCON 的字库、预训练模型（<程序所在文件夹>/halcon）时，没装 HALCON 的机器上要把
// HALCONROOT 指过去，HALCON 才找得到；机器上装了 HALCON（HALCONROOT 已经有值）时不动它——许可、字库都用机器自己那一份
#include <QtTest>

#include "../../06检测工具/tools/src/HalconRoot.h"

using namespace gw;

class TstHalconRoot : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261127 ZJH 机器上没设 HALCONROOT、程序旁边有 halcon 文件夹：用它，给的是本机写法的绝对路径
    void usesBundledWhenEnvEmpty() {
        QTemporaryDir tmp;  // 20261127 ZJH 当作程序所在的文件夹
        QVERIFY(QDir(tmp.path()).mkpath(QStringLiteral("halcon/ocr")));
        const QString strRoot = pickBundledHalconRoot(QString(), tmp.path());
        QCOMPARE(strRoot, QDir::toNativeSeparators(QDir(tmp.path()).absoluteFilePath(QStringLiteral("halcon"))));
        QVERIFY(QDir(strRoot).exists());
    }

    // 20261127 ZJH 机器上已经设了 HALCONROOT（装了 HALCON）：不改，哪怕程序旁边也带着一份
    void keepsMachineRoot() {
        QTemporaryDir tmp;
        QVERIFY(QDir(tmp.path()).mkpath(QStringLiteral("halcon/ocr")));
        QVERIFY(pickBundledHalconRoot(QStringLiteral("C:\\Program Files\\MVTec\\HALCON-26.05"), tmp.path()).isEmpty());
    }

    // 20261127 ZJH 程序旁边没有 halcon 文件夹（包里没带、或者是开发时的编译目录）：不设
    void nothingBundled() {
        QTemporaryDir tmp;
        QVERIFY(pickBundledHalconRoot(QString(), tmp.path()).isEmpty());
        // 20261127 ZJH 叫 halcon 的是个文件、不是文件夹：也不算
        QFile file(QDir(tmp.path()).filePath(QStringLiteral("halcon")));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
        QVERIFY(pickBundledHalconRoot(QString(), tmp.path()).isEmpty());
    }

    // 20261127 ZJH 程序所在的文件夹没给（拿不到）：不设，不乱猜
    void emptyModuleDir() { QVERIFY(pickBundledHalconRoot(QString(), QString()).isEmpty()); }
};

QTEST_GUILESS_MAIN(TstHalconRoot)
#include "tst_halcon_root.moc"
