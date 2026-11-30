// 20261123 ZJH 存图实现
#include "gw/store/ImageSaver.h"
#include <QDate>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMap>
#include <QPainter>
#include <QRegularExpression>
#include <QStorageInfo>
#include <QThread>

#include "gw/acq/ImageFile.h"
#include "gw/core/Log.h"
#include "gw/store/HeatmapPaint.h"

namespace gw {

namespace {

constexpr int s_nGb = 1 << 30;  // 20261123 ZJH 1 GB

// 20261123 ZJH 日期目录名 yyyyMMdd -> 日期；不是日期目录返回无效日期
QDate dayOf(const QString& strName) {
    // 20261123 ZJH 只认 8 位数字
    if (strName.size() != 8) {
        return {};
    }
    return QDate::fromString(strName, QStringLiteral("yyyyMMdd"));
}

}  // namespace

ImageSaver::ImageSaver(const Options& options) : m_options(options), m_queue(options.nQueue) {
    m_thread = std::thread([this] { writerLoop(); });  // 20261123 ZJH 写盘线程
}

ImageSaver::~ImageSaver() {
    flush(5000);  // 20261123 ZJH 剩下的尽量写完
    m_bStop = true;
    if (m_thread.joinable()) {
        m_thread.join();
    }
}

void ImageSaver::alarm(const QString& strText) {
    qCWarning(lcCore).noquote() << strText;
    AlarmCallback fnAlarm;  // 20261123 ZJH 锁里取一份（写盘线程一开始就可能报警，回调可能正在设）
    {
        std::lock_guard<std::mutex> lock(m_mutexAlarm);
        fnAlarm = m_fnAlarm;
    }
    // 20261123 ZJH 有人要报警
    if (fnAlarm) {
        fnAlarm(strText);
    }
}

void ImageSaver::setAlarmCallback(AlarmCallback fnAlarm) {
    std::lock_guard<std::mutex> lock(m_mutexAlarm);
    m_fnAlarm = std::move(fnAlarm);
}

// 20261123 ZJH 存不存
bool ImageSaver::shouldSave(const ImageSaveSetting& setting, bool bOk, quint64 nCount) {
    // 20261123 ZJH 按方式
    if (setting.strMode == QStringLiteral("all")) {
        return true;
    }
    if (setting.strMode == QStringLiteral("ok")) {
        return bOk;
    }
    if (setting.strMode == QStringLiteral("ng")) {
        return !bOk;
    }
    if (setting.strMode == QStringLiteral("sample")) {
        const quint64 nEvery = static_cast<quint64>(std::max(1, setting.nEvery));  // 20261123 ZJH 每几张存 1 张
        return (setting.bNgAll && !bOk) || (nCount > 0 && (nCount - 1) % nEvery == 0);
    }
    return false;  // 20261123 ZJH none
}

// 20261123 ZJH 目录名里不能有的字符换成 _
QString ImageSaver::safeName(const QString& strName) {
    static const QRegularExpression s_re(QStringLiteral(R"re([\\/:*?"<>|\x00-\x1f])re"));
    QString strSafe = strName.trimmed();
    strSafe.replace(s_re, QStringLiteral("_"));
    // 20261123 ZJH 空名、只有点
    if (strSafe.isEmpty() || strSafe == QStringLiteral(".") || strSafe == QStringLiteral("..")) {
        strSafe = QStringLiteral("_");
    }
    return strSafe;
}

// 20261123 ZJH 一拍结束：定存不存、存哪，排队
QStringList ImageSaver::add(const ShotResult& result, const ShotImages& images, const ImageSaveSetting& setting,
                            const QString& strStationName, const QString& strShotName,
                            const QStringList& listSuffixes) {
    quint64 nCount = 0;  // 20261123 ZJH 这个拍照位第几拍
    {
        std::lock_guard<std::mutex> lock(m_mutexCount);
        nCount = ++m_mapCount[result.nShotId];
    }
    // 20261126 ZJH 阵列（拍角）的拍不判好坏（docs/09 问题 A4），没有 OK / NG 可言：只要不是“不存”就存（一片只有三四张）
    const bool bSave =
        // 20261126 ZJH 对位的拍（docs/17）也不判好坏：工具都成功的当 OK、有工具失败（对位点没找到）的当 NG 按设定存
        result.bArray ? setting.strMode != QStringLiteral("none")
                      : shouldSave(setting, result.bAlign ? result.nCode >= 0 : result.bOk, nCount);
    // 20261123 ZJH 不存，或者这一拍没取到图
    if (images.isEmpty() || !bSave) {
        return {};
    }
    const QDateTime dtTime = result.dtTime.isValid() ? result.dtTime : QDateTime::currentDateTime();
    const QString strDir = QDir(m_options.strRoot)
                               .filePath(QStringLiteral("%1/%2/%3")
                                             .arg(dtTime.toString(QStringLiteral("yyyyMMdd")), safeName(strStationName),
                                                  safeName(strShotName)));
    QString strBase =
        QStringLiteral("%1_%2_%3")
            .arg(dtTime.toString(QStringLiteral("HHmmsszzz")))
            .arg(result.nSeq)
            // 20261126 ZJH 阵列的拍文件名不写 OK / NG；对位的拍写“对位”
            .arg(result.bArray ? QStringLiteral("拍角")
                               : (result.bAlign ? QStringLiteral("对位")
                                                : (result.bOk ? QStringLiteral("OK") : QStringLiteral("NG"))));
    // 20261125 ZJH PLC 给了序列号、腔体号：放在最前面（序列号_CH腔体号_时间…，和现场原来的存图一样好找）
    if (result.nCavity > 0) {
        strBase = QStringLiteral("CH%1_%2").arg(result.nCavity).arg(strBase);
    }
    if (!result.strSerial.isEmpty()) {
        strBase = QStringLiteral("%1_%2").arg(safeName(result.strSerial), strBase);
    }
    // 20261126 ZJH 读码勾了“内容写进存图名”：读到的内容放最前面（太长的截到 60 个字）
    const QString strText = shotFileTextOf(result);
    if (!strText.isEmpty()) {
        strBase = QStringLiteral("%1_%2").arg(safeName(strText.left(60)), strBase);
    }
    Job job;
    job.images = images;
    // 20261123 ZJH 一拍几张图：序号后加第几张
    for (int i = 0; i < images.size(); ++i) {
        QString strName = images.size() > 1 ? QStringLiteral("%1_%2.png").arg(strBase).arg(i + 1)
                                            : QStringLiteral("%1.png").arg(strBase);
        // 20261124 ZJH 给了后缀（连拍“张k”）：按后缀
        if (listSuffixes.size() == images.size()) {
            strName = QStringLiteral("%1_%2.png").arg(strBase, listSuffixes[i]);
        }
        job.listPaths.append(QDir(strDir).filePath(strName));
    }
    QStringList listPaths = job.listPaths;
    // 20261123 ZJH 再存一张画了结果的（jpg）
    if (setting.bResultJpg && result.bSegments && images.size() > 1) {
        // 20261125 ZJH 按相机分段：每张图画它那台相机那段的结果
        for (int i = 0; i < images.size(); ++i) {
            job.listResults.append({i, QDir(strDir).filePath(QStringLiteral("%1_%2_结果.jpg").arg(strBase).arg(i + 1)),
                                    resultGraphics(result, images[i].nCameraId)});
            listPaths.append(job.listResults.last().strPath);
        }
    } else if (setting.bResultJpg) {
        job.listResults.append(
            {0, QDir(strDir).filePath(QStringLiteral("%1_结果.jpg").arg(strBase)), resultGraphics(result)});
        listPaths.append(job.listResults.last().strPath);
    }
    ++m_nAdded;
    // 20261123 ZJH 满了丢最旧的：丢的那一拍算写完（flush 不会一直等），报警一次
    if (m_queue.push(std::move(job))) {
        ++m_nDone;
        if (!m_bDropAlarmed.exchange(true)) {
            alarm(QStringLiteral("存图跟不上，丢了图（队列 %1 拍满了）；检测照常").arg(m_options.nQueue));
        }
    }
    return listPaths;
}

// 20261123 ZJH 等写空
bool ImageSaver::flush(int nTimeoutMs) {
    QElapsedTimer timer;
    timer.start();
    // 20261123 ZJH 写完的 = 入过队的
    while (m_nDone < m_nAdded) {
        if (timer.elapsed() > nTimeoutMs) {
            return false;
        }
        QThread::msleep(2);
    }
    return true;
}

void ImageSaver::cleanupNow() {
    m_bCleanupNow = true;
    QElapsedTimer timer;
    timer.start();
    // 20261123 ZJH 等写盘线程做完（最多 5 秒）
    while (m_bCleanupNow && timer.elapsed() < 5000) {
        QThread::msleep(2);
    }
}

// 20261123 ZJH 写盘线程
void ImageSaver::writerLoop() {
    QElapsedTimer timerCleanup;  // 20261123 ZJH 离上次清理多久
    timerCleanup.start();
    bool bFirst = true;  // 20261123 ZJH 一开始 1 秒后先清一次（等调用方设好报警回调）
    // 20261123 ZJH 停了就退出（析构时先等了 5 秒写空；还剩的不再写，免得存图根是卡死的网络盘时关不掉）
    while (!m_bStop) {
        // 20261123 ZJH 到点或有人要：清理
        if (m_bCleanupNow || timerCleanup.elapsed() >= (bFirst ? 1000 : m_options.nCleanupEveryMs)) {
            bFirst = false;
            cleanup();
            timerCleanup.restart();
            m_bCleanupNow = false;
        }
        std::optional<Job> optJob = m_queue.pop(50);  // 20261123 ZJH 最多等 50 ms，便于响应停止和清理
        // 20261123 ZJH 没活
        if (!optJob) {
            continue;
        }
        writeJob(*optJob);
        ++m_nDone;
    }
}

// 20261123 ZJH 写一拍的图
void ImageSaver::writeJob(const Job& job) {
    // 20261123 ZJH 用例模拟磁盘慢
    if (m_nDelayMs > 0) {
        QThread::msleep(static_cast<unsigned long>(m_nDelayMs.load()));
    }
    const int nImages = static_cast<int>(std::min(job.images.size(), job.listPaths.size()));  // 20261123 ZJH 原图几张
    for (int i = 0; i < nImages + static_cast<int>(job.listResults.size()); ++i) {
        const bool bResult = i >= nImages;  // 20261123 ZJH 原图后面是画了结果的 jpg
        const Job::ResultJpg* pResult = bResult ? &job.listResults[i - nImages] : nullptr;
        const QString& strPath = bResult ? pResult->strPath : job.listPaths[i];
        QString strErr;
        // 20261123 ZJH 先建目录再写
        const bool bOk =
            QDir().mkpath(QFileInfo(strPath).absolutePath()) &&
            (bResult ? pResult->nImage < job.images.size() &&
                           writeResultJpg(job.images[pResult->nImage].image, pResult->listGraphics, strPath, strErr)
                     : writeImageFile(job.images[i].image, strPath, strErr));
        // 20261123 ZJH 写成功：写不进的报警可以再报
        if (bOk) {
            ++m_nSaved;
            m_bFailAlarmed = false;
            continue;
        }
        ++m_nFailed;
        // 20261123 ZJH 这一串失败只报一次
        if (!m_bFailAlarmed) {
            m_bFailAlarmed = true;
            alarm(
                QStringLiteral("存图写不进 %1：%2（检测照常，图没存下）")
                    .arg(QDir::toNativeSeparators(strPath), strErr.isEmpty() ? QStringLiteral("建不了目录") : strErr));
        }
    }
}

// 20261123 ZJH 把结果画到图上存成 jpg：颜色和生产画面一样（合格绿、不合格红），线宽随图大小
bool ImageSaver::writeResultJpg(const Image& img, const QList<Graphic>& listGraphics, const QString& strPath,
                                QString& strErr) {
    QImage qimg = imageToQImage(img, strErr);
    // 20261123 ZJH 格式不支持（16 位、浮点）
    if (qimg.isNull()) {
        return false;
    }
    qimg = qimg.convertToFormat(QImage::Format_RGB888);  // 20261123 ZJH 黑白图也要画彩色
    {
        QPainter painter(&qimg);
        painter.setRenderHint(QPainter::Antialiasing);
        const double dPen = std::max(2.0, std::max(qimg.width(), qimg.height()) / 500.0);  // 20261123 ZJH 线宽
        // 20261123 ZJH 写字要字体库：只有 QGuiApplication 在时才写（命令行、无界面时只画线）
        const bool bText = qobject_cast<QGuiApplication*>(QCoreApplication::instance()) != nullptr;
        if (bText) {
            QFont font = painter.font();
            font.setPixelSize(std::max(12, qimg.height() / 30));
            font.setBold(true);
            painter.setFont(font);
        }
        for (const Graphic& graphic : listGraphics) {
            // 20261126 ZJH 不合格红、要提醒黄（字符识别置信度低）、合格绿，和画面一样
            const QColor color = !graphic.bOk    ? QColor(255, 92, 92)
                                 : graphic.bWarn ? QColor(255, 200, 60)
                                                 : QColor(64, 214, 140);
            painter.setPen(QPen(color, graphic.eKind == Graphic::Kind::Polyline ? dPen * 0.75 : dPen));
            painter.setBrush(Qt::NoBrush);
            switch (graphic.eKind) {
                case Graphic::Kind::Cross: {
                    const double dR = std::max(dPen * 8, graphic.dRadius);  // 20261123 ZJH 臂长
                    painter.drawLine(graphic.pt1 - QPointF(dR, 0), graphic.pt1 + QPointF(dR, 0));
                    painter.drawLine(graphic.pt1 - QPointF(0, dR), graphic.pt1 + QPointF(0, dR));
                    break;
                }
                case Graphic::Kind::Line:
                    painter.drawLine(graphic.pt1, graphic.pt2);
                    break;
                case Graphic::Kind::Circle:
                    painter.drawEllipse(graphic.pt1, graphic.dRadius, graphic.dRadius);
                    break;
                case Graphic::Kind::Polyline:
                    painter.drawPolyline(QPolygonF(graphic.listPoints));
                    break;
                case Graphic::Kind::Text:
                    if (bText) {
                        painter.drawText(graphic.pt1, graphic.strText);
                    }
                    break;
                case Graphic::Kind::Heatmap:
                    // 20261129 ZJH 异常检测的热力图：和画面上一样贴上去
                    paintHeatmap(painter, graphic, QTransform());
                    break;
            }
        }
    }
    // 20261123 ZJH 写不进
    if (!qimg.save(strPath, "JPG", 90)) {
        strErr = QStringLiteral("jpg 写不进");
        return false;
    }
    return true;
}

// 20261123 ZJH 存图根所在盘剩余
qint64 ImageSaver::freeBytes() const {
    // 20261123 ZJH 用例假装的
    if (m_nFakeFree >= 0) {
        return m_nFakeFree;
    }
    QDir().mkpath(m_options.strRoot);
    const QStorageInfo info(m_options.strRoot);
    return info.isValid() ? info.bytesAvailable() : -1;
}

// 20261123 ZJH 删过期的日期目录；磁盘不够时从最旧的删起
void ImageSaver::cleanup() {
    QDir dirRoot(m_options.strRoot);
    // 20261123 ZJH 还没存过
    if (!dirRoot.exists()) {
        return;
    }
    const QDate dateToday = QDate::currentDate();
    QMap<QDate, QString> mapDays;  // 20261123 ZJH 日期 -> 目录（按日期从旧到新）
    for (const QString& strName : dirRoot.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const QDate date = dayOf(strName);
        // 20261123 ZJH 只管日期目录，别的不碰
        if (date.isValid()) {
            mapDays.insert(date, dirRoot.filePath(strName));
        }
    }
    // 20261123 ZJH 过期：保留最近 nKeepDays 天（含今天）
    for (auto it = mapDays.begin(); it != mapDays.end();) {
        if (it.key().daysTo(dateToday) >= m_options.nKeepDays) {
            QDir(it.value()).removeRecursively();
            ++m_nDeletedDays;
            it = mapDays.erase(it);
        } else {
            ++it;
        }
    }
    // 20261123 ZJH 磁盘不够：从最旧的删起，当天的不删
    qint64 nFree = freeBytes();
    int nDeleted = 0;  // 20261123 ZJH 这次因为磁盘删了几天
    while (nFree >= 0 && nFree < m_options.nMinFreeBytes && !mapDays.isEmpty() && mapDays.firstKey() < dateToday) {
        QDir(mapDays.first()).removeRecursively();
        mapDays.erase(mapDays.begin());
        ++m_nDeletedDays;
        ++nDeleted;
        nFree = freeBytes();
    }
    const bool bLow = nFree >= 0 && nFree < m_options.nMinFreeBytes;  // 20261123 ZJH 删完还不够
    // 20261123 ZJH 删了或者删完还不够：报一次
    if ((nDeleted > 0 || bLow) && !m_bDiskAlarmed) {
        m_bDiskAlarmed = true;
        alarm(bLow ? QStringLiteral("存图的盘只剩 %1 GB，低于下限 %2 GB，旧图已经删完（删了 %3 天）；检测照常")
                         .arg(static_cast<double>(nFree) / s_nGb, 0, 'f', 1)
                         .arg(static_cast<double>(m_options.nMinFreeBytes) / s_nGb, 0, 'f', 0)
                         .arg(nDeleted)
                   : QStringLiteral("存图的盘剩余低于下限 %1 GB，删了最旧的 %2 天的图")
                         .arg(static_cast<double>(m_options.nMinFreeBytes) / s_nGb, 0, 'f', 0)
                         .arg(nDeleted));
    } else if (nDeleted == 0 && !bLow) {
        m_bDiskAlarmed = false;  // 20261123 ZJH 够了：下次不够再报
    }
}

}  // namespace gw
