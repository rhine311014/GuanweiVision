// 20261124 ZJH 用户和口令（docs/08 第 3 节，验收 2）：PBKDF2 对上标准测试向量；第一个账号要是管理员；口令只存哈希；
// 核对口令、连错 5 次锁 5 分钟、锁到点自己解；至少留一个管理员；文件坏了读备份、两份都坏明确失败（不当成没用户）
#include <QtTest>

#include "gw/store/UserStore.h"

using namespace gw;

class TstUsers : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261124 ZJH PBKDF2-HMAC-SHA256 标准测试向量（RFC 7914 第 11 节同款参数）
    void pbkdf2Vectors() {
        QCOMPARE(hashPassword(QStringLiteral("password"), "salt", 1).toHex(),
                 QByteArray("120fb6cffcf8b32c43e7225256c4f837a86548c92ccc35480805987cb70be17b"));
        QCOMPARE(hashPassword(QStringLiteral("password"), "salt", 2).toHex(),
                 QByteArray("ae4d0c95af6b46d32d0adff928f06dd02a303f8ef3c251dfd6e2d85a95474c43"));
        QCOMPARE(hashPassword(QStringLiteral("password"), "salt", 4096).toHex(),
                 QByteArray("c5e478d59288c841aa530db6845c4c8d962893a001ce4e11a4963873aa98134a"));
        QVERIFY(randomSalt() != randomSalt());
    }

    // 20261124 ZJH 建人、核对、口令不落明文、重开还在
    void usersAndPasswords() {
        QTemporaryDir tmp;
        const QString strPath = tmp.filePath("users.json");
        UserStore store(strPath);
        QString strWarn, strErr;
        QVERIFY(store.load(strWarn, strErr));
        QVERIFY(!store.hasUsers());
        QVERIFY(!store.addUser(QStringLiteral("张三"), UserLevel::Engineer, QStringLiteral("1234"), strErr));
        QVERIFY2(strErr.contains(QStringLiteral("管理员")), qPrintable(strErr));  // 20261124 ZJH 第一个要是管理员
        QVERIFY(!store.addUser(QStringLiteral("老王"), UserLevel::Admin, QStringLiteral("12"),
                               strErr));  // 20261124 ZJH 太短
        QVERIFY2(store.addUser(QStringLiteral("老王"), UserLevel::Admin, QStringLiteral("admin-pw"), strErr),
                 qPrintable(strErr));
        QVERIFY(store.addUser(QStringLiteral("张三"), UserLevel::Engineer, QStringLiteral("eng-pw"), strErr));
        QVERIFY(!store.addUser(QStringLiteral("张三"), UserLevel::Operator, QStringLiteral("xxxx"),
                               strErr));  // 20261124 ZJH 重名
        // 20261124 ZJH 文件里没有明文口令
        QFile file(strPath);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray baFile = file.readAll();
        file.close();  // 20261124 ZJH 开着的文件 Windows 上改不了名，后面还要写
        QVERIFY(!baFile.contains("admin-pw") && !baFile.contains("eng-pw"));
        UserStore again(strPath);
        QVERIFY2(again.load(strWarn, strErr), qPrintable(strErr));
        UserLevel eLevel = UserLevel::Operator;
        QVERIFY2(again.verify(QStringLiteral("张三"), QStringLiteral("eng-pw"), eLevel, strErr), qPrintable(strErr));
        QCOMPARE(eLevel, UserLevel::Engineer);
        QVERIFY(!again.verify(QStringLiteral("张三"), QStringLiteral("wrong"), eLevel, strErr));
        QVERIFY(!again.verify(QStringLiteral("没这人"), QStringLiteral("eng-pw"), eLevel, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("用户名或口令不对")), qPrintable(strErr));  // 20261124 ZJH 不说是哪个错
        // 20261124 ZJH 改口令、改级别；最后一个管理员不能降级、不能删
        QVERIFY(again.setPassword(QStringLiteral("张三"), QStringLiteral("new-pw"), strErr));
        QVERIFY(again.verify(QStringLiteral("张三"), QStringLiteral("new-pw"), eLevel, strErr));
        QVERIFY(!again.setLevel(QStringLiteral("老王"), UserLevel::Engineer, strErr));
        QVERIFY(!again.removeUser(QStringLiteral("老王"), strErr));
        QVERIFY2(strErr.contains(QStringLiteral("至少要留一个管理员")), qPrintable(strErr));
        QVERIFY(again.setLevel(QStringLiteral("张三"), UserLevel::Admin, strErr));
        QVERIFY(again.setLevel(QStringLiteral("老王"), UserLevel::Operator, strErr));  // 20261124 ZJH 有两个管理员了
        QVERIFY(again.removeUser(QStringLiteral("老王"), strErr));
        QVERIFY(again.setIdleMinutes(15, strErr));
        QVERIFY(!again.setIdleMinutes(0, strErr));
        UserStore third(strPath);
        QVERIFY(third.load(strWarn, strErr));
        QCOMPARE(third.idleMinutes(), 15);
        QCOMPARE(third.users().size(), 1);
    }

    // 20261124 ZJH 连错 5 次锁 5 分钟；锁着时口令对了也不行；到点自己解
    void lockout() {
        QTemporaryDir tmp;
        UserStore store(tmp.filePath("users.json"));
        QString strWarn, strErr;
        QVERIFY(store.load(strWarn, strErr));
        QVERIFY(store.addUser(QStringLiteral("老王"), UserLevel::Admin, QStringLiteral("right"), strErr));
        const QDateTime dtNow = QDateTime::currentDateTime();
        UserLevel eLevel = UserLevel::Operator;
        for (int i = 0; i < 4; ++i) {
            QVERIFY(!store.verify(QStringLiteral("老王"), QStringLiteral("bad"), eLevel, strErr, dtNow));
        }
        QVERIFY(!store.verify(QStringLiteral("老王"), QStringLiteral("bad"), eLevel, strErr, dtNow));
        QVERIFY2(strErr.contains(QStringLiteral("锁 5 分钟")), qPrintable(strErr));
        QVERIFY(!store.verify(QStringLiteral("老王"), QStringLiteral("right"), eLevel, strErr, dtNow.addSecs(60)));
        QVERIFY2(strErr.contains(QStringLiteral("锁到")), qPrintable(strErr));
        QVERIFY(store.verify(QStringLiteral("老王"), QStringLiteral("right"), eLevel, strErr, dtNow.addSecs(301)));
    }

    // 20261124 ZJH 文件坏了读备份；两份都坏：明确失败，不当成“没有用户”
    void corruptFile() {
        QTemporaryDir tmp;
        const QString strPath = tmp.filePath("users.json");
        {
            UserStore store(strPath);
            QString strWarn, strErr;
            QVERIFY(store.load(strWarn, strErr));
            QVERIFY(store.addUser(QStringLiteral("老王"), UserLevel::Admin, QStringLiteral("right"), strErr));
            QVERIFY(store.addUser(QStringLiteral("张三"), UserLevel::Engineer, QStringLiteral("right"), strErr));
        }
        QFile file(strPath);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write("{ 坏");
        file.close();
        UserStore store(strPath);
        QString strWarn, strErr;
        QVERIFY2(store.load(strWarn, strErr), qPrintable(strErr));
        QVERIFY2(strWarn.contains(QStringLiteral("备份")), qPrintable(strWarn));
        QVERIFY(store.find(QStringLiteral("老王")));
        QFile fileBak(strPath + ".bak");
        QVERIFY(fileBak.open(QIODevice::WriteOnly | QIODevice::Truncate));
        fileBak.write("坏");
        fileBak.close();
        UserStore broken(strPath);
        QVERIFY(!broken.load(strWarn, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("用户文件读不了")), qPrintable(strErr));
    }
};

QTEST_GUILESS_MAIN(TstUsers)
#include "tst_users.moc"
