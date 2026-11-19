// 20261119 ZJH 统一日志测试（任务 1.5）：不同模块的日志分类经同一处理器输出，格式统一、写文件、可挂接收器
#include <QtTest>

#include "gw/core/Log.h"
#include "gw/devices/ModuleInfo.h"

// 20261119 ZJH 日志测试类
class TstLog : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261119 ZJH 每个用例后卸载处理器，避免影响 QtTest 自己的输出
    void cleanup() { gw::uninstallLogHandler(); }

    // 20261119 ZJH gw_core 与 gw_devices 两个模块的日志进同一个接收器和同一个文件
    void modulesShareHandler() {
        QTemporaryDir tmpDir;  // 20261119 ZJH 临时日志目录，用例结束自动删除
        QVERIFY(tmpDir.isValid());
        gw::LogConfig cfg;
        cfg.strDir = tmpDir.path();
        cfg.bConsole = false;  // 20261119 ZJH 测试时不刷屏
        gw::installLogHandler(cfg);

        QList<gw::LogRecord> listRecords;  // 20261119 ZJH 接收器收到的日志
        const int nSink = gw::addLogSink([&](const gw::LogRecord& r) { listRecords << r; });
        qCInfo(lcCore) << "core hello";
        qCWarning(lcDevices) << "camera lost";
        gw::removeLogSink(nSink);
        qCInfo(lcCore) << "after remove";  // 20261119 ZJH 摘除后不应再收到

        QCOMPARE(listRecords.size(), 2);
        QCOMPARE(listRecords[0].strCategory, QString("gw.core"));
        QCOMPARE(listRecords[1].strCategory, QString("gw.devices"));
        QCOMPARE(listRecords[1].eType, QtWarningMsg);

        gw::uninstallLogHandler();  // 20261119 ZJH 关闭文件后再读
        const QString strFile = tmpDir.filePath(QString("gw_%1.log").arg(QDate::currentDate().toString("yyyyMMdd")));
        QFile file(strFile);
        QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(strFile));
        const QStringList listLines = QString::fromUtf8(file.readAll()).split('\n', Qt::SkipEmptyParts);
        QCOMPARE(listLines.size(), 3);
        // 20261119 ZJH 统一格式：日期 时间 级别 分类 [线程] 正文
        static const QRegularExpression s_reLine(
            R"re(^\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}\.\d{3} [DIWEF] gw\.\w+ \[[0-9a-f]+\] .+$)re");
        for (const QString& strLine : listLines) {
            QVERIFY2(s_reLine.match(strLine).hasMatch(), qPrintable(strLine));
        }
        QVERIFY(listLines[1].contains(" W gw.devices "));
    }

    // 20261119 ZJH 低于最低级别的日志被丢弃
    void minLevelFilters() {
        gw::LogConfig cfg;
        cfg.bConsole = false;
        cfg.eMinLevel = QtWarningMsg;
        gw::installLogHandler(cfg);
        int nCount = 0;  // 20261119 ZJH 收到条数
        const int nSink = gw::addLogSink([&](const gw::LogRecord&) { ++nCount; });
        qCDebug(lcCore) << "drop";
        qCInfo(lcCore) << "drop";
        qCWarning(lcCore) << "keep";
        gw::removeLogSink(nSink);
        QCOMPARE(nCount, 1);
    }
};

QTEST_GUILESS_MAIN(TstLog)
#include "tst_log.moc"
