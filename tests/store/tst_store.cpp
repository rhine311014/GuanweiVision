// 20261123 ZJH 存图、记录库（docs/05 第 13 节验收 6、7，第 14 节“存图”“记录库”）
#include <QGuiApplication>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QtTest>
#include <mutex>

#include "gw/acq/ImageFile.h"
#include "gw/store/ImageSaver.h"
#include "gw/store/RecordDb.h"

using namespace gw;

namespace {

// 20261123 ZJH 一拍的结果
ShotResult makeResult(int nShotId, quint64 nSeq, bool bOk, int nRecipeNo = 1, QDateTime dtTime = {}) {
    ShotResult result;
    result.nStationId = 1;
    result.nShotId = nShotId;
    result.nShotNo = 1;
    result.nRecipeNo = nRecipeNo;
    result.nSeq = nSeq;
    result.dtTime = dtTime.isValid() ? dtTime : QDateTime::currentDateTime();
    result.bOk = bOk;
    result.eVerdict = bOk ? Verdict::Ok : Verdict::Ng;
    result.nCode = bOk ? 1 : 2;
    result.strReason = bOk ? QString() : QStringLiteral("直径 8.3 超上限 8.1");
    PieceResult piece;
    JudgedItem item;
    item.strLabel = QStringLiteral("找圆 · 直径");
    item.dValue = bOk ? 8.0 : 8.3;
    item.bValid = true;
    item.dLo = 7.9;
    item.dHi = 8.1;
    item.bPass = bOk;
    piece.listItems.append(item);
    result.listPieces.append(piece);
    return result;
}

// 20261123 ZJH 一张 16×8 的灰度图
ShotImages makeImages(int nCount = 1) {
    ShotImages images;
    for (int i = 0; i < nCount; ++i) {
        Frame frame;
        frame.image = Image::create(16, 8, PixelFormat::Mono8, [i](int nPlane, uchar* pData, qsizetype nStride) {
            Q_UNUSED(nPlane);
            for (int y = 0; y < 8; ++y) {
                memset(pData + y * nStride, 10 * (i + 1) + y, 16);
            }
        });
        images.append(frame);
    }
    return images;
}

// 20261123 ZJH 报警收集
struct Alarms {
    std::mutex mutex;
    QStringList list;
    void add(const QString& str) {
        std::lock_guard<std::mutex> lock(mutex);
        list << str;
    }
    int count(const QString& strPart) {
        std::lock_guard<std::mutex> lock(mutex);
        int n = 0;
        for (const QString& str : list) {
            n += str.contains(strPart) ? 1 : 0;
        }
        return n;
    }
};

// 20261123 ZJH 目录下（含子目录）有几个 png
int countPng(const QString& strDir) {
    int n = 0;
    QDirIterator it(strDir, {QStringLiteral("*.png")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        ++n;
    }
    return n;
}

}  // namespace

class TestStore : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261123 ZJH 五种设定存不存
    void shouldSave() {
        ImageSaveSetting setting;
        setting.strMode = QStringLiteral("none");
        QVERIFY(!ImageSaver::shouldSave(setting, true, 1) && !ImageSaver::shouldSave(setting, false, 1));
        setting.strMode = QStringLiteral("all");
        QVERIFY(ImageSaver::shouldSave(setting, true, 1) && ImageSaver::shouldSave(setting, false, 2));
        setting.strMode = QStringLiteral("ok");
        QVERIFY(ImageSaver::shouldSave(setting, true, 1) && !ImageSaver::shouldSave(setting, false, 1));
        setting.strMode = QStringLiteral("ng");
        QVERIFY(!ImageSaver::shouldSave(setting, true, 1) && ImageSaver::shouldSave(setting, false, 1));
        setting.strMode = QStringLiteral("sample");
        setting.nEvery = 10;
        setting.bNgAll = false;
        QVERIFY(ImageSaver::shouldSave(setting, true, 1));  // 20261123 ZJH 第 1 张存
        QVERIFY(!ImageSaver::shouldSave(setting, true, 2));
        QVERIFY(ImageSaver::shouldSave(setting, true, 11));   // 20261123 ZJH 第 11 张存
        QVERIFY(!ImageSaver::shouldSave(setting, false, 5));  // 20261123 ZJH NG 不另外存
        setting.bNgAll = true;
        QVERIFY(ImageSaver::shouldSave(setting, false, 5));  // 20261123 ZJH NG 另外全存
    }

    // 20261123 ZJH 五种设定各跑 100 拍（每 3 拍 1 个 NG），存下的张数对；文件名、目录对
    void saveCounts_data() {
        QTest::addColumn<QString>("mode");
        QTest::addColumn<int>("want");
        // 20261123 ZJH 100 拍里 NG 是第 3、6、…、99 拍，共 33 拍
        QTest::newRow("none") << "none" << 0;
        QTest::newRow("all") << "all" << 100;
        QTest::newRow("ok") << "ok" << 67;
        QTest::newRow("ng") << "ng" << 33;
        // 20261123 ZJH 抽样每 10 张存 1 张（第 1、11、…、91 张，10 张）+ NG 全存（33 张），重合的是第 21、51、81 张
        QTest::newRow("sample") << "sample" << 10 + 33 - 3;
    }
    void saveCounts() {
        QFETCH(QString, mode);
        QFETCH(int, want);
        QTemporaryDir tmp;
        ImageSaver::Options options;
        options.strRoot = tmp.filePath("images");
        options.nMinFreeBytes = 0;
        options.nQueue = 1000;
        ImageSaver saver(options);
        ImageSaveSetting setting;
        setting.strMode = mode;
        int nPlanned = 0;
        QString strFirst;
        for (int i = 1; i <= 100; ++i) {
            const QStringList listPaths = saver.add(makeResult(7, i, i % 3 != 0), makeImages(), setting,
                                                    QStringLiteral("工位1"), QStringLiteral("拍照位:1"));
            nPlanned += static_cast<int>(listPaths.size());
            if (strFirst.isEmpty() && !listPaths.isEmpty()) {
                strFirst = listPaths.front();
            }
        }
        QVERIFY(saver.flush(10000));
        QCOMPARE(nPlanned, want);
        QCOMPARE(int(saver.saved()), want);
        QCOMPARE(countPng(options.strRoot), want);
        // 20261123 ZJH 文件名：<根>/<日期>/<工位>/<拍照位，冒号换成 _>/<时分秒毫秒>_<序号>_<OK|NG>.png
        if (!strFirst.isEmpty()) {
            const QString strRel = QDir(options.strRoot).relativeFilePath(strFirst);
            const QRegularExpression re(QStringLiteral(R"re(^\d{8}/工位1/拍照位_1/\d{9}_\d+_(OK|NG)\.png$)re"));
            QVERIFY2(re.match(strRel).hasMatch(), qPrintable(strRel));
            QString strErr;
            const Image img = readImageFile(strFirst, strErr);  // 20261123 ZJH 无损：读回来像素一样
            QCOMPARE(img.width(), 16);
            QCOMPARE(int(img.constData()[16 * 0]), 10);
        }
    }

    // 20261123 ZJH 一拍两张图：文件名后加第几张
    void twoImages() {
        QTemporaryDir tmp;
        ImageSaver::Options options;
        options.strRoot = tmp.filePath("images");
        options.nMinFreeBytes = 0;
        ImageSaver saver(options);
        ImageSaveSetting setting;
        setting.strMode = QStringLiteral("all");
        const QStringList listPaths = saver.add(makeResult(1, 5, true), makeImages(2), setting, QStringLiteral("工位1"),
                                                QStringLiteral("拍照位1"));
        QCOMPARE(listPaths.size(), 2);
        QVERIFY(listPaths[0].endsWith(QStringLiteral("_5_OK_1.png")));
        QVERIFY(listPaths[1].endsWith(QStringLiteral("_5_OK_2.png")));
        QVERIFY(saver.flush(5000));
        QCOMPARE(countPng(options.strRoot), 2);
        // 20261123 ZJH 没取到图的拍（采集失败）：不存
        QVERIFY(saver.add(makeResult(1, 6, false), {}, setting, QStringLiteral("工位1"), QStringLiteral("拍照位1"))
                    .isEmpty());
    }

    // 20261123 ZJH 再存一张画了结果的图（jpg，docs/05 第 7 节）：和原图同名加“_结果”，大小一样，线画在图上
    void resultJpg() {
        QTemporaryDir tmp;
        ImageSaver::Options options;
        options.strRoot = tmp.filePath("images");
        options.nMinFreeBytes = 0;
        ImageSaver saver(options);
        ImageSaveSetting setting;
        setting.strMode = QStringLiteral("all");
        setting.bResultJpg = true;
        ShotResult result = makeResult(1, 3, true);
        ToolRun run;
        run.result.nStatus = tool_status::s_nOk;
        Graphic line;
        line.eKind = Graphic::Kind::Line;
        line.pt1 = QPointF(0, 4);
        line.pt2 = QPointF(15, 4);
        run.result.listGraphics = {line};
        result.listPieces[0].listTools = {run};
        result.listPieces[0].eState = PieceState::Ok;
        const QStringList listPaths =
            saver.add(result, makeImages(), setting, QStringLiteral("工位1"), QStringLiteral("拍照位1"));
        QCOMPARE(listPaths.size(), 2);
        QVERIFY(listPaths[0].endsWith(QStringLiteral("_3_OK.png")));
        QVERIFY(listPaths[1].endsWith(QStringLiteral("_3_OK_结果.jpg")));
        QVERIFY(saver.flush(5000));
        QString strErr;
        const Image imgJpg = readImageFile(listPaths[1], strErr);
        QVERIFY2(!imgJpg.isNull(), qPrintable(strErr));
        QCOMPARE(imgJpg.width(), 16);
        QCOMPARE(imgJpg.height(), 8);
        QCOMPARE(imgJpg.format(), PixelFormat::Rgb8);           // 20261123 ZJH 黑白原图画上彩色线，存成彩色
        const uchar* pPixel = imgJpg.constScanLine(4) + 8 * 3;  // 20261123 ZJH 线上 (8, 4)
        QVERIFY2(pPixel[1] > pPixel[0] + 40,
                 qPrintable(QStringLiteral("%1 %2 %3").arg(pPixel[0]).arg(pPixel[1]).arg(pPixel[2])));
        // 20261123 ZJH 件上写 OK：定位点附近有绿色的字
        ShotImages imagesBig;
        Frame frameBig;
        frameBig.image = Image::create(300, 200, PixelFormat::Mono8, [](int, uchar* pData, qsizetype nStride) {
            for (int y = 0; y < 200; ++y) {
                memset(pData + y * nStride, 30, 300);
            }
        });
        imagesBig.append(frameBig);
        ShotResult resultMark = makeResult(1, 4, true);
        resultMark.listPieces[0].eState = PieceState::Ok;
        resultMark.listPieces[0].pose = Pose2D{50, 120, 0};
        const QStringList listMark =
            saver.add(resultMark, imagesBig, setting, QStringLiteral("工位1"), QStringLiteral("拍照位1"));
        QVERIFY(saver.flush(5000));
        const Image imgMark = readImageFile(listMark.value(1), strErr);
        QVERIFY2(!imgMark.isNull(), qPrintable(strErr));
        int nGreen = 0;  // 20261123 ZJH 字附近的绿色像素
        for (int y = 95; y <= 122; ++y) {
            const uchar* pRow = imgMark.constScanLine(y);
            for (int x = 48; x <= 100; ++x) {
                nGreen += pRow[x * 3 + 1] > pRow[x * 3] + 60 ? 1 : 0;
            }
        }
        QVERIFY2(nGreen > 15, qPrintable(QString::number(nGreen)));
        // 20261123 ZJH 没开：只存原图
        setting.bResultJpg = false;
        QCOMPARE(saver.add(result, makeImages(), setting, QStringLiteral("工位1"), QStringLiteral("拍照位1")).size(),
                 1);
    }

    // 20261125 ZJH 按相机分段（docs/11 Q23）：每台相机一张结果 jpg，各画各段的线（相机 7 的线在第 2 行、相机 8 的在第 6 行）
    void resultJpgSegments() {
        QTemporaryDir tmp;
        ImageSaver::Options options;
        options.strRoot = tmp.filePath("images");
        options.nMinFreeBytes = 0;
        ImageSaver saver(options);
        ImageSaveSetting setting;
        setting.strMode = QStringLiteral("all");
        setting.bResultJpg = true;
        ShotResult result = makeResult(1, 9, true);
        result.bSegments = true;
        result.listPieces[0].eState = PieceState::Ok;
        for (const auto& [nCam, nRow] : {std::pair{7, 2}, std::pair{8, 6}}) {
            ToolRun run;
            run.nCameraId = nCam;
            run.result.nStatus = tool_status::s_nOk;
            Graphic line;
            line.eKind = Graphic::Kind::Line;
            line.pt1 = QPointF(0, nRow);
            line.pt2 = QPointF(15, nRow);
            run.result.listGraphics = {line};
            result.listPieces[0].listTools.append(run);
        }
        ShotImages images = makeImages(2);
        images[0].nCameraId = 7;
        images[1].nCameraId = 8;
        const QStringList listPaths =
            saver.add(result, images, setting, QStringLiteral("工位1"), QStringLiteral("拍照位1"));
        QCOMPARE(listPaths.size(), 4);
        QVERIFY(listPaths[2].endsWith(QStringLiteral("_9_OK_1_结果.jpg")));
        QVERIFY(listPaths[3].endsWith(QStringLiteral("_9_OK_2_结果.jpg")));
        QVERIFY(saver.flush(5000));
        QString strErr;
        // 20261125 ZJH 行 nRow 第 12 列是不是绿线
        auto greenAt = [&strErr](const QString& strPath, int nRow) {
            const Image img = readImageFile(strPath, strErr);
            const uchar* pPixel = img.constScanLine(nRow) + 12 * 3;
            return pPixel[1] > pPixel[0] + 40;
        };
        QVERIFY(greenAt(listPaths[2], 2));
        QVERIFY(!greenAt(listPaths[2], 6));
        QVERIFY(greenAt(listPaths[3], 6));
        QVERIFY(!greenAt(listPaths[3], 2));
    }

    // 20261123 ZJH 队列满：丢最旧的、计数、报警一次，不拖调用方
    void queueFull() {
        QTemporaryDir tmp;
        ImageSaver::Options options;
        options.strRoot = tmp.filePath("images");
        options.nMinFreeBytes = 0;
        options.nQueue = 2;
        ImageSaver saver(options);
        Alarms alarms;
        saver.setAlarmCallback([&alarms](const QString& str) { alarms.add(str); });
        saver.setWriteDelayForTest(100);
        ImageSaveSetting setting;
        setting.strMode = QStringLiteral("all");
        QElapsedTimer timer;
        timer.start();
        for (int i = 1; i <= 20; ++i) {
            saver.add(makeResult(1, i, true), makeImages(), setting, QStringLiteral("工位1"),
                      QStringLiteral("拍照位1"));
        }
        QVERIFY2(timer.elapsed() < 200, qPrintable(QString::number(timer.elapsed())));  // 20261123 ZJH 不拖检测
        QVERIFY(saver.flush(10000));
        QVERIFY(saver.dropped() >= 15);
        QCOMPARE(int(saver.saved() + saver.dropped()), 20);
        QCOMPARE(alarms.count(QStringLiteral("丢了图")), 1);
    }

    // 20261123 ZJH 存图根写不进：报警一次，add 照常返回、不卡
    void unwritableRoot() {
        QTemporaryDir tmp;
        QFile file(tmp.filePath("notadir"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
        ImageSaver::Options options;
        options.strRoot = tmp.filePath("notadir/images");  // 20261123 ZJH 上一级是个文件，建不了目录
        options.nMinFreeBytes = 0;
        ImageSaver saver(options);
        Alarms alarms;
        saver.setAlarmCallback([&alarms](const QString& str) { alarms.add(str); });
        ImageSaveSetting setting;
        setting.strMode = QStringLiteral("all");
        for (int i = 1; i <= 5; ++i) {
            saver.add(makeResult(1, i, true), makeImages(), setting, QStringLiteral("工位1"),
                      QStringLiteral("拍照位1"));
        }
        QVERIFY(saver.flush(5000));
        QCOMPARE(int(saver.failed()), 5);
        QCOMPARE(alarms.count(QStringLiteral("写不进")), 1);
    }

    // 20261123 ZJH 过期删日期目录；磁盘不够从最旧删起（当天不删），报警一次；不是日期的目录不碰
    void cleanup() {
        QTemporaryDir tmp;
        const QString strRoot = tmp.filePath("images");
        const QDate dateToday = QDate::currentDate();
        // 20261123 ZJH 今天、5 天前、40 天前各一个日期目录，加一个别的目录
        for (const int nAgo : {0, 5, 40}) {
            QDir().mkpath(QDir(strRoot).filePath(dateToday.addDays(-nAgo).toString("yyyyMMdd") + "/工位1"));
        }
        QDir().mkpath(QDir(strRoot).filePath("手动放的"));
        ImageSaver::Options options;
        options.strRoot = strRoot;
        options.nMinFreeBytes = 0;
        options.nKeepDays = 30;
        {
            ImageSaver saver(options);
            saver.cleanupNow();
            QVERIFY(!QDir(QDir(strRoot).filePath(dateToday.addDays(-40).toString("yyyyMMdd"))).exists());
            QVERIFY(QDir(QDir(strRoot).filePath(dateToday.addDays(-5).toString("yyyyMMdd"))).exists());
        }
        // 20261123 ZJH 磁盘不够：5 天前的删掉，今天的留着，报警说旧图删完了
        options.nMinFreeBytes = 10LL << 30;
        ImageSaver saver(options);
        Alarms alarms;
        saver.setAlarmCallback([&alarms](const QString& str) { alarms.add(str); });
        saver.setFreeBytesForTest(1LL << 30);
        saver.cleanupNow();
        QVERIFY(!QDir(QDir(strRoot).filePath(dateToday.addDays(-5).toString("yyyyMMdd"))).exists());
        QVERIFY(QDir(QDir(strRoot).filePath(dateToday.toString("yyyyMMdd"))).exists());
        QVERIFY(QDir(QDir(strRoot).filePath("手动放的")).exists());
        QCOMPARE(alarms.count(QStringLiteral("删完")), 1);
        saver.cleanupNow();
        QCOMPARE(alarms.count(QStringLiteral("GB")), 1);  // 20261123 ZJH 不重复报
    }

    // 20261123 ZJH 记录库：1 万拍后按结果、品种、工位筛选的条数对；最新的在前；导出的 CSV 和库里一致
    void records10k() {
        QTemporaryDir tmp;
        const QString strDb = tmp.filePath("records/records.db");
        RecordDb db(strDb, 90);
        QVERIFY2(db.isOpen(), qPrintable(db.openWarning()));
        const QDateTime dtStart = QDateTime::currentDateTime().addSecs(-20000);
        // 20261123 ZJH 1 万拍：每 4 拍 1 个 NG，品种 1、2 交替
        for (int i = 1; i <= 10000; ++i) {
            const ShotResult result = makeResult(1, i, i % 4 != 0, 1 + i % 2, dtStart.addMSecs(i * 1000LL));
            db.add(RecordRow::fromResult(result, QStringLiteral("工位1"), QStringLiteral("拍照位1"),
                                         QStringLiteral("品种%1").arg(1 + i % 2), {QStringLiteral("D:/a,b.png")}));
            // 20261123 ZJH 每 1000 拍等写完一次（生产时一秒几十拍，不会一下子来 1 万拍）
            if (i % 1000 == 0) {
                QVERIFY(db.flush(10000));
            }
        }
        QCOMPARE(int(db.dropped()), 0);
        QVERIFY(db.flush(30000));
        QCOMPARE(int(db.written()), 10000);
        QString strErr;
        RecordFilter filter;
        QCOMPARE(db.count(filter, strErr), qint64(10000));
        filter.strResult = QStringLiteral("NG");
        QCOMPARE(db.count(filter, strErr), qint64(2500));
        filter.nRecipeNo = 1;  // 20261123 ZJH NG 都在 i 为 4 的倍数（偶数）上，品种号 1 + i % 2 = 1
        QCOMPARE(db.count(filter, strErr), qint64(2500));
        filter.nRecipeNo = 2;
        QCOMPARE(db.count(filter, strErr), qint64(0));
        filter = RecordFilter{};
        filter.dtFrom = dtStart.addMSecs(1000LL * 101);
        filter.dtTo = dtStart.addMSecs(1000LL * 200);
        QCOMPARE(db.count(filter, strErr), qint64(100));
        // 20261123 ZJH 查：最新的在前，最多 200 条
        filter = RecordFilter{};
        const QList<RecordRow> listRows = db.query(filter, strErr);
        QVERIFY2(strErr.isEmpty(), qPrintable(strErr));
        QCOMPARE(listRows.size(), 200);
        QCOMPARE(listRows.front().nSeq, quint64(10000));
        QCOMPARE(listRows.front().strResult, QStringLiteral("NG"));
        QVERIFY(listRows.front().strItems.contains(QStringLiteral("直径")));
        QCOMPARE(listRows.front().listImages, QStringList{QStringLiteral("D:/a,b.png")});
        QCOMPARE(listRows.front().strRecipe, QStringLiteral("品种1"));
        // 20261123 ZJH 导出 NG：2500 行 + 表头，带 BOM，含逗号的格加了引号
        filter.strResult = QStringLiteral("NG");
        const QString strCsv = tmp.filePath("ng.csv");
        QVERIFY2(db.exportCsv(filter, strCsv, strErr), qPrintable(strErr));
        QFile file(strCsv);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray baAll = file.readAll();
        QVERIFY(baAll.startsWith("\xEF\xBB\xBF"));
        const QStringList listLines = QString::fromUtf8(baAll.mid(3)).split(QStringLiteral("\r\n"), Qt::SkipEmptyParts);
        QCOMPARE(listLines.size(), 2501);
        QVERIFY(listLines[0].startsWith(QStringLiteral("时间,工位")));
        QVERIFY(listLines[1].contains(QStringLiteral("\"D:/a,b.png\"")));
        QVERIFY(listLines[1].contains(QStringLiteral("找圆 · 直径=8.3 [7.9, 8.1] 不合格")));
        QVERIFY(listLines[1].contains(QStringLiteral(",NG,2,")));
    }

    // 20261123 ZJH PLC 回写以后补“受理到写回”总用时和回写那一段（docs/05 第 9 节）；CSV 带这两列
    void replyTimes() {
        QTemporaryDir tmp;
        RecordDb db(tmp.filePath("records.db"), 30);
        const QDateTime dtNow = QDateTime::currentDateTime();
        for (int i = 1; i <= 2; ++i) {
            db.add(RecordRow::fromResult(makeResult(1, i, true, 1, dtNow.addMSecs(i)), QStringLiteral("工位1"),
                                         QStringLiteral("拍照位1"), QStringLiteral("品种1"), {}));
        }
        db.setReplyTimes(1, 2, dtNow.addMSecs(2), 123.4, 5.6);
        db.setReplyTimes(1, 9, dtNow.addMSecs(9), 1, 1);  // 20261123 ZJH 对不上的不改别的
        QVERIFY(db.flush(5000));
        QString strErr;
        const QList<RecordRow> listRows = db.query(RecordFilter{}, strErr);
        QCOMPARE(listRows.size(), 2);
        QCOMPARE(listRows[0].nSeq, quint64(2));
        QCOMPARE(listRows[0].dMsTotal, 123.4);
        QCOMPARE(listRows[0].dMsWrite, 5.6);
        QCOMPARE(listRows[1].dMsTotal, 0.0);  // 20261123 ZJH 没有 PLC 回写的为 0
        const QString strCsv = tmp.filePath("all.csv");
        QVERIFY2(db.exportCsv(RecordFilter{}, strCsv, strErr), qPrintable(strErr));
        QFile file(strCsv);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QStringList listLines =
            QString::fromUtf8(file.readAll().mid(3)).split(QStringLiteral("\r\n"), Qt::SkipEmptyParts);
        QVERIFY2(listLines[0].contains(QStringLiteral("回写(ms),受理到写回(ms)")), qPrintable(listLines[0]));
        QVERIFY2(listLines[2].contains(QStringLiteral(",5.6,123.4")),
                 qPrintable(listLines[2]));  // 20261123 ZJH 从旧到新，第 2 拍在第三行
    }

    // 20261124 ZJH 操作记录（docs/08 第 5 节）：写进 ops 表，新的在前，导出 CSV 旧的在前
    void opsLog() {
        QTemporaryDir tmp;
        RecordDb db(tmp.filePath("records.db"), 30);
        const QDateTime dtNow = QDateTime::currentDateTime();
        QString strErr;
        for (int i = 1; i <= 3; ++i) {
            QVERIFY2(db.addOp(OpRow{dtNow.addSecs(i), QStringLiteral("张三"), QStringLiteral("工程师"),
                                    QStringLiteral("动作%1").arg(i), QStringLiteral("线1"), QStringLiteral("品种1")},
                              strErr),
                     qPrintable(strErr));
        }
        const QList<OpRow> listOps = db.queryOps(10, strErr);
        QCOMPARE(listOps.size(), 3);
        QCOMPARE(listOps.first().strAction, QStringLiteral("动作3"));
        QCOMPARE(listOps.first().strUser, QStringLiteral("张三"));
        const QString strCsv = tmp.filePath("ops.csv");
        QVERIFY2(db.exportOpsCsv(strCsv, strErr), qPrintable(strErr));
        QFile file(strCsv);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QStringList listLines =
            QString::fromUtf8(file.readAll().mid(3)).split(QStringLiteral("\r\n"), Qt::SkipEmptyParts);
        QCOMPARE(listLines.size(), 4);
        QVERIFY2(listLines[1].contains(QStringLiteral("动作1")), qPrintable(listLines[1]));
    }

    // 20261124 ZJH 一图多件（docs/06 第 9 节）：记件数和每件的结论、毫米坐标，判定项名前加件号；单件这两列空；CSV 带这两列
    void multiRecord() {
        QTemporaryDir tmp;
        RecordDb db(tmp.filePath("records.db"), 30);
        ShotResult result = makeResult(1, 1, false);
        result.bMulti = true;
        PieceResult piece2 = result.listPieces[0];
        result.listPieces[0].nIndex = 1;
        result.listPieces[0].eState = PieceState::Ok;
        result.listPieces[0].poseMm = Pose2D{10, 11, 0};
        piece2.nIndex = 2;
        piece2.eState = PieceState::Ng;
        piece2.poseMm = Pose2D{20.5, 11.25, -3.5};
        result.listPieces.append(piece2);
        db.add(RecordRow::fromResult(result, QStringLiteral("工位1"), QStringLiteral("拍照位1"),
                                     QStringLiteral("品种1"), {}));
        db.add(RecordRow::fromResult(makeResult(1, 2, true), QStringLiteral("工位1"), QStringLiteral("拍照位1"),
                                     QStringLiteral("品种1"), {}));
        QVERIFY(db.flush(5000));
        QString strErr;
        const QList<RecordRow> listRows = db.query(RecordFilter{}, strErr);
        QCOMPARE(listRows.size(), 2);
        QCOMPARE(listRows[1].nPieces, 2);
        QCOMPARE(listRows[1].strPieces, QStringLiteral("1:OK(10.000,11.000,0.00°) 2:NG(20.500,11.250,-3.50°)"));
        QVERIFY2(listRows[1].strItems.contains(QStringLiteral("件2 找圆 · 直径")), qPrintable(listRows[1].strItems));
        QCOMPARE(listRows[0].nPieces, -1);  // 20261124 ZJH 单件
        QVERIFY(listRows[0].strPieces.isEmpty());
        const QString strCsv = tmp.filePath("all.csv");
        QVERIFY2(db.exportCsv(RecordFilter{}, strCsv, strErr), qPrintable(strErr));
        QFile file(strCsv);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QStringList listLines =
            QString::fromUtf8(file.readAll().mid(3)).split(QStringLiteral("\r\n"), Qt::SkipEmptyParts);
        QVERIFY2(listLines[0].contains(QStringLiteral("受理到写回(ms),件数/张数,每件/每张,判定项")),
                 qPrintable(listLines[0]));
        QVERIFY2(listLines[1].contains(QStringLiteral(",2,\"1:OK(10.000,11.000,0.00°) 2:NG")),
                 qPrintable(listLines[1]));
    }

    // 20261125 ZJH 腔体号、序列号（docs/11 Q19）：记进库、按腔体号筛、按序列号包含筛（% _ 当普通字符、不分大小写）、
    // 导出 CSV 有这两列；存图文件名以“序列号_CH腔体号_”开头
    void tagRecord() {
        QTemporaryDir tmp;
        RecordDb db(tmp.filePath("records.db"), 30);
        ShotResult resultA = makeResult(1, 1, true);
        resultA.nCavity = 4;
        resultA.strSerial = QStringLiteral("W62CPF206A0202");
        // 20261126 ZJH 读码读到的内容（docs/12 第 6 节）：进记录库“码”列、CSV
        ToolRun codeRun;
        codeRun.nToolId = 9;
        codeRun.strType = QStringLiteral("code");
        codeRun.result.strText = QStringLiteral("QR-1,A");
        resultA.listPieces[0].listTools.append(codeRun);
        ShotResult resultB = makeResult(1, 2, false);
        resultB.nCavity = 2;
        resultB.strSerial = QStringLiteral("X_1%");
        for (const ShotResult& result : {resultA, resultB, makeResult(1, 3, true)}) {
            db.add(RecordRow::fromResult(result, QStringLiteral("工位1"), QStringLiteral("拍照位1"),
                                         QStringLiteral("品种1"), {}));
        }
        QVERIFY(db.flush(5000));
        QString strErr;
        RecordFilter filter;
        filter.nCavity = 4;
        QList<RecordRow> listRows = db.query(filter, strErr);
        QCOMPARE(listRows.size(), 1);
        QCOMPARE(listRows[0].strSerial, QStringLiteral("W62CPF206A0202"));
        QCOMPARE(listRows[0].nCavity, 4);
        QCOMPARE(listRows[0].strText, QStringLiteral("QR-1,A"));
        filter = RecordFilter{};
        filter.strSerial = QStringLiteral("cpf206");
        QCOMPARE(db.query(filter, strErr).size(), 1);
        filter.strSerial = QStringLiteral("_1%");
        listRows = db.query(filter, strErr);
        QCOMPARE(listRows.size(), 1);
        QCOMPARE(listRows[0].nCavity, 2);
        filter.strSerial = QStringLiteral("%");
        QCOMPARE(db.query(filter, strErr).size(), 1);  // 20261125 ZJH % 只配真有 % 的那条
        listRows = db.query(RecordFilter{}, strErr);
        QCOMPARE(listRows[0].nCavity, 0);  // 20261125 ZJH 没给的
        // 20261125 ZJH 按方案名筛（记录库按数据根共用；补 CPK 只要这个方案的）
        RecordRow rowOther = RecordRow::fromResult(makeResult(1, 4, true), QStringLiteral("工位1"),
                                                   QStringLiteral("拍照位1"), QStringLiteral("品种1"), {});
        rowOther.strProject = QStringLiteral("别的方案");
        db.add(rowOther);
        QVERIFY(db.flush(5000));
        filter = RecordFilter{};
        filter.strProject = QStringLiteral("别的方案");
        listRows = db.query(filter, strErr);
        QCOMPARE(listRows.size(), 1);
        QCOMPARE(listRows[0].strProject, QStringLiteral("别的方案"));
        listRows = db.query(RecordFilter{}, strErr);
        QVERIFY(listRows[0].strSerial.isEmpty());
        const QString strCsv = tmp.filePath("tag.csv");
        QVERIFY2(db.exportCsv(RecordFilter{}, strCsv, strErr), qPrintable(strErr));
        QFile file(strCsv);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QString strText = QString::fromUtf8(file.readAll());
        QVERIFY(strText.contains(QStringLiteral("序号,序列号,腔体号,码,结果")));
        QVERIFY2(strText.contains(QStringLiteral(",W62CPF206A0202,4,\"QR-1,A\",OK,")), qPrintable(strText));
        // 20261126 ZJH 记录 JSONL 也带上
        QCOMPARE(resultA.toRecordJson().value(QStringLiteral("text")).toString(), QStringLiteral("QR-1,A"));
        QVERIFY(!makeResult(1, 9, true).toRecordJson().contains(QStringLiteral("text")));
        // 20261125 ZJH 存图文件名
        ImageSaver::Options options;
        options.strRoot = tmp.filePath("images");
        options.nMinFreeBytes = 0;
        ImageSaver saver(options);
        ImageSaveSetting setting;
        setting.strMode = QStringLiteral("all");
        const QStringList listPaths =
            saver.add(resultA, makeImages(), setting, QStringLiteral("工位1"), QStringLiteral("拍照位1"));
        QVERIFY2(QFileInfo(listPaths.value(0)).fileName().startsWith(QStringLiteral("W62CPF206A0202_CH4_")),
                 qPrintable(listPaths.value(0)));
        // 20261126 ZJH 读码勾了“内容写进存图名”：码放最前面（文件名里不能有的字换掉）
        resultA.listPieces[0].listTools.last().result.bTextInFileName = true;
        resultA.listPieces[0].listTools.last().result.strText = QStringLiteral("QR/1");
        const QStringList listCoded =
            saver.add(resultA, makeImages(), setting, QStringLiteral("工位1"), QStringLiteral("拍照位1"));
        QVERIFY2(QFileInfo(listCoded.value(0)).fileName().startsWith(QStringLiteral("QR_1_W62CPF206A0202_CH4_")),
                 qPrintable(listCoded.value(0)));
        QVERIFY(saver.flush(5000));
    }

    // 20261123 ZJH 老的库（没有回写、总用时两列）：打开时补上列，老记录照样能查
    void recordsOldSchema() {
        QTemporaryDir tmp;
        const QString strDb = tmp.filePath("records.db");
        {
            QSqlDatabase dbOld = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("old"));
            dbOld.setDatabaseName(strDb);
            QVERIFY(dbOld.open());
            QSqlQuery query(dbOld);
            QVERIFY(query.exec(QStringLiteral(
                "CREATE TABLE shots (id INTEGER PRIMARY KEY AUTOINCREMENT, time_ms INTEGER NOT NULL, time TEXT NOT "
                "NULL, station INTEGER NOT NULL, station_name TEXT, shot_no INTEGER NOT NULL, shot_name TEXT, recipe "
                "INTEGER NOT NULL, recipe_name TEXT, seq INTEGER, result TEXT NOT NULL, code INTEGER, reason TEXT, "
                "ms_grab REAL, ms_inspect REAL, items TEXT, images TEXT)")));
            QVERIFY(query.exec(QStringLiteral("INSERT INTO shots (time_ms, time, station, shot_no, recipe, seq, "
                                              "result) VALUES (%1, 'x', 1, 1, 1, 7, "
                                              "'OK')")
                                   .arg(QDateTime::currentMSecsSinceEpoch())));
            dbOld.close();
        }
        QSqlDatabase::removeDatabase(QStringLiteral("old"));
        RecordDb db(strDb, 30);
        QVERIFY2(db.isOpen() && db.openWarning().isEmpty(), qPrintable(db.openWarning()));
        QString strErr;
        const QList<RecordRow> listRows = db.query(RecordFilter{}, strErr);
        QVERIFY2(strErr.isEmpty(), qPrintable(strErr));
        QCOMPARE(listRows.size(), 1);
        QCOMPARE(listRows[0].nSeq, quint64(7));
        QCOMPARE(listRows[0].dMsTotal, 0.0);
        QVERIFY(listRows[0].strText.isEmpty());  // 20261126 ZJH 老库补了“码”列，老记录为空
        // 20261126 ZJH 补列以后新记录的码照样写得进、查得出
        RecordRow row = RecordRow::fromResult(makeResult(1, 8, true), "工位1", "拍照位1", "品种1", {});
        row.strText = QStringLiteral("DM-8");
        db.add(row);
        QVERIFY(db.flush(5000));
        QCOMPARE(db.query(RecordFilter{}, strErr).value(0).strText, QStringLiteral("DM-8"));
    }

    // 20261123 ZJH 保留天数：过期的删掉
    void recordsPurge() {
        QTemporaryDir tmp;
        RecordDb db(tmp.filePath("records.db"), 30);
        const QDateTime dtNow = QDateTime::currentDateTime();
        for (const int nDaysAgo : {1, 10, 29, 31, 100}) {
            db.add(RecordRow::fromResult(makeResult(1, nDaysAgo, true, 1, dtNow.addDays(-nDaysAgo)), "工位1", "拍照位1",
                                         "品种1", {}));
        }
        QVERIFY(db.flush(5000));
        QCOMPARE(db.purgeNow(), qint64(2));
        QString strErr;
        QCOMPARE(db.count({}, strErr), qint64(3));
    }

    // 20261123 ZJH 库坏了：报警（openWarning），旧的改名留着，另起一个新库能用
    void recordsCorrupt() {
        QTemporaryDir tmp;
        const QString strDb = tmp.filePath("records.db");
        QFile file(strDb);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QByteArray(8192, 'x'));
        file.close();
        RecordDb db(strDb, 90);
        QVERIFY(db.isOpen());
        QVERIFY2(db.openWarning().contains(QStringLiteral("坏了")), qPrintable(db.openWarning()));
        QVERIFY(!QDir(tmp.path()).entryList({QStringLiteral("records.db.bad-*")}).isEmpty());
        db.add(RecordRow::fromResult(makeResult(1, 1, true), "工位1", "拍照位1", "品种1", {}));
        QVERIFY(db.flush(5000));
        QString strErr;
        QCOMPARE(db.count({}, strErr), qint64(1));
    }
};

// 20261123 ZJH 要 QGuiApplication：画了结果的 jpg 写 OK / NG 字要字体库（软件里是 QApplication）
int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    TestStore test;
    return QTest::qExec(&test, argc, argv);
}
#include "tst_store.moc"
