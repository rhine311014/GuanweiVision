// 20261123 ZJH 记录库实现（SQLite）
#include "gw/store/RecordDb.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QThread>
#include <QVariant>

#include "gw/core/AtomicFile.h"
#include "gw/core/Log.h"

namespace gw {

namespace {

constexpr int s_nBatch = 200;                    // 20261123 ZJH 一个事务最多写几条
constexpr qint64 s_nPurgeEveryMs = 3600000;      // 20261123 ZJH 每小时清一次过期的
constexpr qint64 s_nDayMs = 24LL * 3600 * 1000;  // 20261123 ZJH 一天的毫秒数

// 20261123 ZJH 建表、建索引
const char* const s_arrSchema[] = {
    "CREATE TABLE IF NOT EXISTS shots ("
    " id INTEGER PRIMARY KEY AUTOINCREMENT,"
    " time_ms INTEGER NOT NULL, time TEXT NOT NULL,"
    " station INTEGER NOT NULL, station_name TEXT, shot_no INTEGER NOT NULL, shot_name TEXT,"
    " recipe INTEGER NOT NULL, recipe_name TEXT, seq INTEGER, result TEXT NOT NULL, code INTEGER,"
    " reason TEXT, ms_grab REAL, ms_inspect REAL, items TEXT, images TEXT, ms_write REAL, ms_total REAL,"
    " pieces INTEGER, piece_list TEXT, cavity INTEGER, serial TEXT, project TEXT, code_text TEXT)",
    "CREATE INDEX IF NOT EXISTS idx_shots_time ON shots(time_ms)",
    // 20261124 ZJH 操作记录（docs/08 第 5 节）
    "CREATE TABLE IF NOT EXISTS ops ("
    " id INTEGER PRIMARY KEY AUTOINCREMENT, time_ms INTEGER NOT NULL, time TEXT NOT NULL,"
    " user TEXT, level TEXT, action TEXT, project TEXT, recipe TEXT)",
    "CREATE INDEX IF NOT EXISTS idx_shots_result ON shots(result, time_ms)",
    "CREATE INDEX IF NOT EXISTS idx_shots_recipe ON shots(recipe, time_ms)",
};

// 20261123 ZJH 拼 WHERE 和要绑的值
QString whereOf(const RecordFilter& filter, QVariantList& listBinds) {
    QStringList listConds;  // 20261123 ZJH 各个条件
    // 20261123 ZJH 时间段
    if (filter.dtFrom.isValid()) {
        listConds << QStringLiteral("time_ms >= ?");
        listBinds << filter.dtFrom.toMSecsSinceEpoch();
    }
    if (filter.dtTo.isValid()) {
        listConds << QStringLiteral("time_ms <= ?");
        listBinds << filter.dtTo.toMSecsSinceEpoch();
    }
    // 20261123 ZJH 工位、拍照号、品种、结果
    if (filter.nStationId > 0) {
        listConds << QStringLiteral("station = ?");
        listBinds << filter.nStationId;
    }
    if (filter.nShotNo > 0) {
        listConds << QStringLiteral("shot_no = ?");
        listBinds << filter.nShotNo;
    }
    if (filter.nRecipeNo > 0) {
        listConds << QStringLiteral("recipe = ?");
        listBinds << filter.nRecipeNo;
    }
    if (!filter.strResult.isEmpty()) {
        listConds << QStringLiteral("result = ?");
        listBinds << filter.strResult;
    }
    // 20261125 ZJH 腔体号、序列号（序列号按包含找，% 和 _ 当普通字符）
    if (!filter.strProject.isEmpty()) {
        listConds << QStringLiteral("project = ?");  // 20261125 ZJH 方案
        listBinds << filter.strProject;
    }
    if (filter.nCavity > 0) {
        listConds << QStringLiteral("cavity = ?");
        listBinds << filter.nCavity;
    }
    if (!filter.strSerial.trimmed().isEmpty()) {
        QString strLike = filter.strSerial.trimmed();  // 20261125 ZJH 用 ! 当转义符：! % _ 前面加 !
        strLike.replace(QLatin1Char('!'), QStringLiteral("!!"))
            .replace(QLatin1Char('%'), QStringLiteral("!%"))
            .replace(QLatin1Char('_'), QStringLiteral("!_"));
        listConds << QStringLiteral("serial LIKE ? ESCAPE '!'");
        listBinds << QStringLiteral("%") + strLike + QStringLiteral("%");
    }
    return listConds.isEmpty() ? QString() : QStringLiteral(" WHERE ") + listConds.join(QStringLiteral(" AND "));
}

// 20261123 ZJH 一行查询结果 -> 记录
RecordRow rowOf(const QSqlQuery& query) {
    RecordRow row;
    row.nId = query.value(0).toLongLong();
    row.dtTime = QDateTime::fromMSecsSinceEpoch(query.value(1).toLongLong());
    row.nStationId = query.value(2).toInt();
    row.strStation = query.value(3).toString();
    row.nShotNo = query.value(4).toInt();
    row.strShot = query.value(5).toString();
    row.nRecipeNo = query.value(6).toInt();
    row.strRecipe = query.value(7).toString();
    row.nSeq = query.value(8).toULongLong();
    row.strResult = query.value(9).toString();
    row.nCode = query.value(10).toInt();
    row.strReason = query.value(11).toString();
    row.dMsGrab = query.value(12).toDouble();
    row.dMsInspect = query.value(13).toDouble();
    row.strItems = query.value(14).toString();
    row.dMsWrite = query.value(16).toDouble();  // 20261123 ZJH 老记录为 NULL，读出 0
    row.dMsTotal = query.value(17).toDouble();
    row.nPieces = query.value(18).isNull() ? -1 : query.value(18).toInt();  // 20261124 ZJH 单件、老记录为 NULL
    row.strPieces = query.value(19).toString();
    row.nCavity = query.value(20).toInt();  // 20261125 ZJH 老记录为 NULL，读出 0
    row.strSerial = query.value(21).toString();
    row.strProject = query.value(22).toString();  // 20261125 ZJH 老记录为空
    row.strText = query.value(23).toString();     // 20261126 ZJH 码；老记录为空
    // 20261123 ZJH 图：JSON 数组
    for (const QJsonValue& value : QJsonDocument::fromJson(query.value(15).toString().toUtf8()).array()) {
        row.listImages << value.toString();
    }
    return row;
}

const char* const
    s_pszColumns =
        "id, time_ms, station, station_name, shot_no, shot_name, recipe, recipe_name, seq, result, code, reason, "
        "ms_grab, ms_inspect, items, images, ms_write, ms_total, pieces, piece_list, cavity, serial, project, "
        "code_text";  // 20261123 ZJH 查询的列（顺序同 rowOf）

// 20261123 ZJH CSV 一格：有逗号、引号、换行的加引号
QString csvCell(const QString& strValue) {
    // 20261123 ZJH 要加引号
    if (strValue.contains(QLatin1Char(',')) || strValue.contains(QLatin1Char('"')) ||
        strValue.contains(QLatin1Char('\n')) || strValue.contains(QLatin1Char('\r'))) {
        QString strQuoted = strValue;
        strQuoted.replace(QStringLiteral("\""), QStringLiteral("\"\""));
        return QStringLiteral("\"%1\"").arg(strQuoted);
    }
    return strValue;
}

// 20261123 ZJH 判定项 JSON 变成一格文字：“直径=8.012 [7.9, 8.1]; …”
QString itemsText(const QString& strItems) {
    QStringList listParts;
    for (const QJsonValue& value : QJsonDocument::fromJson(strItems.toUtf8()).array()) {
        const QJsonObject obj = value.toObject();
        const QString strValue = obj.value(QStringLiteral("value")).isNull()
                                     ? QStringLiteral("—")
                                     : QString::number(obj.value(QStringLiteral("value")).toDouble(), 'g', 10);
        listParts << QStringLiteral("%1=%2 [%3, %4]%5")
                         .arg(obj.value(QStringLiteral("label")).toString(), strValue)
                         .arg(obj.value(QStringLiteral("lo")).toDouble())
                         .arg(obj.value(QStringLiteral("hi")).toDouble())
                         .arg(obj.value(QStringLiteral("pass")).toBool() ? QString() : QStringLiteral(" 不合格"));
    }
    return listParts.join(QStringLiteral("; "));
}

}  // namespace

// 20261123 ZJH 从一拍的结果建
RecordRow RecordRow::fromResult(const ShotResult& result, const QString& strStation, const QString& strShot,
                                const QString& strRecipe, const QStringList& listImages) {
    RecordRow row;
    row.dtTime = result.dtTime.isValid() ? result.dtTime : QDateTime::currentDateTime();
    row.nStationId = result.nStationId;
    row.strStation = strStation;
    row.nShotNo = result.nShotNo;
    row.strShot = strShot;
    row.nRecipeNo = result.nRecipeNo;
    row.strRecipe = strRecipe;
    row.nSeq = result.nSeq;
    row.strResult = verdictText(result.eVerdict);
    row.nCode = result.nCode;
    row.nCavity = result.nCavity;      // 20261125 ZJH 腔体号
    row.strSerial = result.strSerial;  // 20261125 ZJH 序列号
    row.strText = shotTextOf(result);  // 20261126 ZJH 读到的码 / 字
    row.strReason = result.strReason;
    row.dMsGrab = result.dMsGrab;
    row.dMsInspect = result.dMsInspect;
    QJsonArray arrItems;     // 20261123 ZJH 启用的判定项
    QStringList listPieces;  // 20261124 ZJH 一图多件：每件一段
    // 20261124 ZJH 单件只有第 1 件；一图多件每件都记，项名前加件号
    for (const PieceResult& piece : result.listPieces) {
        if (!result.bMulti && piece.nIndex != result.listPieces.front().nIndex) {
            break;
        }
        if (result.bMulti) {
            listPieces << (piece.poseMm
                               ? QStringLiteral("%1:%2(%3,%4,%5°)")
                                     .arg(piece.nIndex)
                                     .arg(piece.eState == PieceState::Ok ? QStringLiteral("OK") : QStringLiteral("NG"))
                                     .arg(piece.poseMm->dX, 0, 'f', 3)
                                     .arg(piece.poseMm->dY, 0, 'f', 3)
                                     .arg(piece.poseMm->dAngleDeg, 0, 'f', 2)
                               : QStringLiteral("%1:%2")
                                     .arg(piece.nIndex)
                                     .arg(piece.eState == PieceState::Ok ? QStringLiteral("OK")
                                                                         : QStringLiteral("NG")));
        }
        for (const JudgedItem& item : piece.listItems) {
            if (item.bOn) {
                arrItems.append(
                    QJsonObject{{"label", result.bMulti ? QStringLiteral("件%1 %2").arg(piece.nIndex).arg(item.strLabel)
                                                        : item.strLabel},
                                {"value", item.bValid ? QJsonValue(item.dValue) : QJsonValue()},
                                {"lo", item.dLo},
                                {"hi", item.dHi},
                                {"pass", item.bPass},
                                // 20261125 ZJH 项的键、定没定上下限：重开软件后从记录补 CPK 用
                                {"key", QStringLiteral("%1.%2").arg(item.nToolId).arg(item.strKey)},
                                {"limits", item.bHasLimits},
                                {"unit", item.strUnit}});
            }
        }
    }
    // 20261124 ZJH 连拍：张数、每张的结论放在件数、每件两列；判定项名前加“第k张”
    if (result.bBurst) {
        arrItems = QJsonArray();
        listPieces.clear();
        for (const BurstFrame& frame : result.listFrames) {
            const QString strState = !frame.pResult                    ? QStringLiteral("漏")
                                     : frame.nCode == shot_code::s_nOk ? QStringLiteral("OK")
                                     : frame.nCode == shot_code::s_nNg ? QStringLiteral("NG")
                                                                       : QString::number(frame.nCode);
            listPieces << QStringLiteral("第%1张:%2").arg(frame.nNo).arg(strState);
            if (!frame.pResult || frame.pResult->listPieces.isEmpty()) {
                continue;
            }
            for (const JudgedItem& item : frame.pResult->listPieces.front().listItems) {
                if (item.bOn) {
                    arrItems.append(
                        QJsonObject{{"label", QStringLiteral("第%1张 %2").arg(frame.nNo).arg(item.strLabel)},
                                    {"value", item.bValid ? QJsonValue(item.dValue) : QJsonValue()},
                                    {"lo", item.dLo},
                                    {"hi", item.dHi},
                                    {"pass", item.bPass}});
                }
            }
        }
        if (result.nBurstExtra > 0) {
            listPieces << QStringLiteral("多%1张").arg(result.nBurstExtra);
        }
    }
    row.strItems = QString::fromUtf8(QJsonDocument(arrItems).toJson(QJsonDocument::Compact));
    row.nPieces =
        result.bMulti ? static_cast<int>(result.listPieces.size()) : (result.bBurst ? result.nBurstCount : -1);
    row.strPieces = listPieces.join(QLatin1Char(' '));
    row.listImages = listImages;
    return row;
}

RecordDb::RecordDb(const QString& strPath, int nKeepDays, std::size_t nQueue)
    : m_strPath(strPath), m_nKeepDays(nKeepDays), m_nQueue(nQueue), m_queue(nQueue) {
    m_bOpen = openOrRecover();
    m_thread = std::thread([this] { writerLoop(); });  // 20261123 ZJH 写线程
}

RecordDb::~RecordDb() {
    flush(5000);
    m_bStop = true;
    if (m_thread.joinable()) {
        m_thread.join();
    }
}

void RecordDb::alarm(const QString& strText) {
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

void RecordDb::setAlarmCallback(AlarmCallback fnAlarm) {
    std::lock_guard<std::mutex> lock(m_mutexAlarm);
    m_fnAlarm = std::move(fnAlarm);
}

// 20261123 ZJH 连接名：库、用途、对象、序号都不同（Qt 的连接只能在建它的线程里用）
QString RecordDb::connectionName(const char* pszWhat) const {
    static std::atomic<quint64> s_nNext{1};
    return QStringLiteral("gw-records-%1-%2-%3")
        .arg(QString::fromLatin1(pszWhat))
        .arg(reinterpret_cast<quintptr>(this))
        .arg(s_nNext++);
}

// 20261123 ZJH 打开；坏了改名另起新库
bool RecordDb::openOrRecover() {
    QDir().mkpath(QFileInfo(m_strPath).absolutePath());
    // 20261123 ZJH 最多试两次：原库、改名后的新库
    for (int nTry = 0; nTry < 2; ++nTry) {
        const QString strConn = connectionName("open");
        bool bOk = false;  // 20261123 ZJH 这次打开好了
        QString strWhy;    // 20261123 ZJH 不好的原因
        {
            QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), strConn);
            db.setDatabaseName(m_strPath);
            // 20261123 ZJH 驱动、文件打不开
            if (!db.open()) {
                strWhy = db.lastError().text();
            } else {
                QSqlQuery query(db);
                // 20261123 ZJH 先查库是不是好的（坏文件在这里报“不是数据库”）
                if (!query.exec(QStringLiteral("PRAGMA quick_check")) || !query.next() ||
                    query.value(0).toString() != QStringLiteral("ok")) {
                    strWhy = query.lastError().text().isEmpty() ? query.value(0).toString() : query.lastError().text();
                } else {
                    bOk = query.exec(QStringLiteral("PRAGMA journal_mode=WAL"));
                    for (const char* pszSql : s_arrSchema) {
                        bOk = bOk && query.exec(QString::fromLatin1(pszSql));
                    }
                    // 20261123 ZJH 老库没有回写、总用时两列：补上（老记录这两列为空）
                    QStringList listHave;
                    if (bOk && query.exec(QStringLiteral("PRAGMA table_info(shots)"))) {
                        while (query.next()) {
                            listHave << query.value(1).toString();
                        }
                    }
                    // 20261124 ZJH 老库也没有一图多件的两列
                    const QList<QPair<QString, QString>> listCols{
                        {QStringLiteral("ms_write"), QStringLiteral("REAL")},
                        {QStringLiteral("ms_total"), QStringLiteral("REAL")},
                        {QStringLiteral("pieces"), QStringLiteral("INTEGER")},
                        {QStringLiteral("piece_list"), QStringLiteral("TEXT")},
                        {QStringLiteral("cavity"), QStringLiteral("INTEGER")},  // 20261125 ZJH 腔体号、序列号
                        {QStringLiteral("serial"), QStringLiteral("TEXT")},
                        {QStringLiteral("project"), QStringLiteral("TEXT")},     // 20261125 ZJH 方案名
                        {QStringLiteral("code_text"), QStringLiteral("TEXT")}};  // 20261126 ZJH 码（老库自动补）
                    for (const auto& [strCol, strType] : listCols) {
                        if (bOk && !listHave.contains(strCol)) {
                            bOk = query.exec(QStringLiteral("ALTER TABLE shots ADD COLUMN %1 %2").arg(strCol, strType));
                        }
                    }
                    strWhy = bOk ? QString() : query.lastError().text();
                }
                db.close();
            }
        }
        QSqlDatabase::removeDatabase(strConn);
        // 20261123 ZJH 好了
        if (bOk) {
            return true;
        }
        // 20261123 ZJH 第二次（新库）还不行：多半是目录没权限或没有 SQLite 驱动
        if (nTry > 0 || !QFileInfo::exists(m_strPath)) {
            m_strOpenWarning = QStringLiteral("记录库打不开（%1）：%2；生产记录只写按天的文本文件")
                                   .arg(QDir::toNativeSeparators(m_strPath), strWhy);
            return false;
        }
        // 20261123 ZJH 库坏了：改名留着，另起新库
        const QString strBad =
            QStringLiteral("%1.bad-%2")
                .arg(m_strPath, QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMddHHmmss")));
        QFile::rename(m_strPath, strBad);
        QFile::remove(m_strPath + QStringLiteral("-wal"));
        QFile::remove(m_strPath + QStringLiteral("-shm"));
        m_strOpenWarning = QStringLiteral("记录库坏了（%1），旧的改名留在 %2，另起了一个新库")
                               .arg(strWhy, QDir::toNativeSeparators(strBad));
    }
    return false;
}

// 20261123 ZJH 记一拍
void RecordDb::add(const RecordRow& row) {
    ++m_nAdded;
    // 20261123 ZJH 满了丢最旧的：丢的算处理完，报警一次
    if (m_queue.push(row)) {
        ++m_nFailed;
        if (!m_bDropAlarmed.exchange(true)) {
            alarm(QStringLiteral("记录库写不过来，丢了记录（队列 %1 条满了）").arg(m_nQueue));
        }
    }
}

// 20261123 ZJH 补回写用时：和记录走同一个队列，保证排在那一拍后面
void RecordDb::setReplyTimes(int nStationId, quint64 nSeq, const QDateTime& dtTime, double dMsTotal, double dMsWrite) {
    RecordRow row;
    row.bTimesOnly = true;
    row.nStationId = nStationId;
    row.nSeq = nSeq;
    row.dtTime = dtTime;
    row.dMsTotal = dMsTotal;
    row.dMsWrite = dMsWrite;
    ++m_nTimesAdded;
    // 20261123 ZJH 满了丢最旧的：丢的算处理完
    if (m_queue.push(row)) {
        ++m_nTimesDone;
    }
}

// 20261123 ZJH 等写空
bool RecordDb::flush(int nTimeoutMs) {
    QElapsedTimer timer;
    timer.start();
    // 20261123 ZJH 写了 + 失败（含丢的）= 入过队的；补用时的也都做完
    while (m_nWritten + m_nFailed < m_nAdded || m_nTimesDone < m_nTimesAdded) {
        if (timer.elapsed() > nTimeoutMs) {
            return false;
        }
        QThread::msleep(2);
    }
    return true;
}

// 20261123 ZJH 写线程
void RecordDb::writerLoop() {
    const QString strConn = connectionName("writer");
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), strConn);
        db.setDatabaseName(m_strPath);
        const bool bDbOk = m_bOpen && db.open();  // 20261123 ZJH 写连接开好了
        QElapsedTimer timerPurge;                 // 20261123 ZJH 离上次清理多久
        timerPurge.start();
        bool bFirstPurge = true;  // 20261123 ZJH 一开始先清一次
        // 20261123 ZJH 停了就退出（析构时先等了 5 秒写空）
        while (!m_bStop) {
            // 20261123 ZJH 清过期的
            if (bDbOk && (bFirstPurge || m_bPurgeNow || timerPurge.elapsed() >= s_nPurgeEveryMs)) {
                QSqlQuery query(db);
                query.prepare(QStringLiteral("DELETE FROM shots WHERE time_ms < ?"));
                query.addBindValue(QDateTime::currentMSecsSinceEpoch() - m_nKeepDays * s_nDayMs);
                m_nPurged = query.exec() ? query.numRowsAffected() : -1;
                bFirstPurge = false;
                m_bPurgeNow = false;
                timerPurge.restart();
            }
            std::optional<RecordRow> optRow = m_queue.pop(50);  // 20261123 ZJH 最多等 50 ms
            // 20261123 ZJH 没活
            if (!optRow) {
                continue;
            }
            QList<RecordRow> listBatch{*optRow};  // 20261123 ZJH 这一批
            while (listBatch.size() < s_nBatch) {
                std::optional<RecordRow> optMore = m_queue.pop(0);
                if (!optMore) {
                    break;
                }
                listBatch.append(*optMore);
            }
            bool bOk = bDbOk && db.transaction();  // 20261123 ZJH 一批一个事务
            QSqlQuery query(db);
            bOk = bOk && query.prepare(QStringLiteral(
                             "INSERT INTO shots (time_ms, time, station, station_name, shot_no, shot_name, recipe, "
                             "recipe_name, seq, result, code, reason, ms_grab, ms_inspect, items, images, pieces, "
                             "piece_list, cavity, serial, project, code_text) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, "
                             "?, ?, ?, ?, "
                             "?, ?, ?, ?, ?, ?, ?)"));
            QSqlQuery queryTimes(db);  // 20261123 ZJH 补回写用时
            bOk = bOk &&
                  queryTimes.prepare(QStringLiteral(
                      "UPDATE shots SET ms_write = ?, ms_total = ? WHERE station = ? AND seq = ? AND time_ms = ?"));
            int nTimes = 0;  // 20261123 ZJH 这一批里补用时的几项
            for (const RecordRow& row : listBatch) {
                // 20261123 ZJH 补用时的项（成败都算做完）
                if (row.bTimesOnly) {
                    ++nTimes;
                }
                // 20261123 ZJH 前面已经失败：这一批都不写了
                if (!bOk) {
                    continue;
                }
                // 20261123 ZJH 补用时：对不上（那一拍丢了、库换了）就没改到，不算错
                if (row.bTimesOnly) {
                    queryTimes.addBindValue(row.dMsWrite);
                    queryTimes.addBindValue(row.dMsTotal);
                    queryTimes.addBindValue(row.nStationId);
                    queryTimes.addBindValue(static_cast<qint64>(row.nSeq));
                    queryTimes.addBindValue(row.dtTime.toMSecsSinceEpoch());
                    bOk = queryTimes.exec();
                    continue;
                }
                query.addBindValue(row.dtTime.toMSecsSinceEpoch());
                query.addBindValue(row.dtTime.toString(Qt::ISODateWithMs));
                query.addBindValue(row.nStationId);
                query.addBindValue(row.strStation);
                query.addBindValue(row.nShotNo);
                query.addBindValue(row.strShot);
                query.addBindValue(row.nRecipeNo);
                query.addBindValue(row.strRecipe);
                query.addBindValue(static_cast<qint64>(row.nSeq));
                query.addBindValue(row.strResult);
                query.addBindValue(row.nCode);
                query.addBindValue(row.strReason);
                query.addBindValue(row.dMsGrab);
                query.addBindValue(row.dMsInspect);
                query.addBindValue(row.strItems);
                query.addBindValue(QString::fromUtf8(
                    QJsonDocument(QJsonArray::fromStringList(row.listImages)).toJson(QJsonDocument::Compact)));
                // 20261124 ZJH 一图多件的件数、每件；单件写 NULL
                query.addBindValue(row.nPieces < 0 ? QVariant() : QVariant(row.nPieces));
                query.addBindValue(row.strPieces);
                // 20261125 ZJH 腔体号、序列号：没给写 NULL
                query.addBindValue(row.nCavity > 0 ? QVariant(row.nCavity) : QVariant());
                query.addBindValue(row.strSerial.isEmpty() ? QVariant() : QVariant(row.strSerial));
                query.addBindValue(row.strProject.isEmpty() ? QVariant()
                                                            : QVariant(row.strProject));         // 20261125 ZJH 方案
                query.addBindValue(row.strText.isEmpty() ? QVariant() : QVariant(row.strText));  // 20261126 ZJH 码
                bOk = query.exec();
            }
            bOk = bOk && db.commit();
            m_nTimesDone += static_cast<quint64>(nTimes);  // 20261123 ZJH 补用时的成败都算做完（失败下面报警）
            // 20261123 ZJH 写好了
            if (bOk) {
                m_nWritten += static_cast<quint64>(listBatch.size() - nTimes);
                continue;
            }
            const QString strWhy = bDbOk ? query.lastError().text() : QStringLiteral("记录库没打开");
            // 20261123 ZJH 写失败：回滚，这一批算失败，报一次
            if (bDbOk) {
                db.rollback();
            }
            m_nFailed += static_cast<quint64>(listBatch.size() - nTimes);
            if (!m_bFailAlarmed.exchange(true)) {
                alarm(QStringLiteral("记录库写不进：%1（按天的文本记录照写）").arg(strWhy));
            }
        }
        db.close();
    }
    QSqlDatabase::removeDatabase(strConn);
}

// 20261123 ZJH 删过期的（交给写线程做，等它做完）
qint64 RecordDb::purgeNow() {
    m_nPurged = -2;
    m_bPurgeNow = true;
    QElapsedTimer timer;
    timer.start();
    // 20261123 ZJH 最多等 5 秒
    while (m_nPurged == -2 && timer.elapsed() < 5000) {
        QThread::msleep(2);
    }
    return m_nPurged == -2 ? -1 : m_nPurged.load();
}

// 20261123 ZJH 查
QList<RecordRow> RecordDb::query(const RecordFilter& filter, QString& strErr) const {
    QList<RecordRow> listRows;
    const QString strConn = connectionName("query");
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), strConn);
        db.setDatabaseName(m_strPath);
        // 20261123 ZJH 打不开
        if (!m_bOpen || !db.open()) {
            strErr = m_bOpen ? db.lastError().text() : m_strOpenWarning;
        } else {
            QVariantList listBinds;
            QString strSql = QStringLiteral("SELECT %1 FROM shots%2 ORDER BY time_ms DESC, id DESC")
                                 .arg(QString::fromLatin1(s_pszColumns), whereOf(filter, listBinds));
            // 20261123 ZJH 限条数
            if (filter.nLimit > 0) {
                strSql += QStringLiteral(" LIMIT %1").arg(filter.nLimit);
            }
            QSqlQuery query(db);
            query.prepare(strSql);
            for (const QVariant& value : listBinds) {
                query.addBindValue(value);
            }
            // 20261123 ZJH 查失败
            if (!query.exec()) {
                strErr = query.lastError().text();
            }
            while (query.next()) {
                listRows.append(rowOf(query));
            }
            db.close();
        }
    }
    QSqlDatabase::removeDatabase(strConn);
    return listRows;
}

// 20261124 ZJH 写一条操作记录
bool RecordDb::addOp(const OpRow& row, QString& strErr) {
    bool bOk = false;
    const QString strConn = connectionName("op");
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), strConn);
        db.setDatabaseName(m_strPath);
        if (!m_bOpen || !db.open()) {
            strErr = m_bOpen ? db.lastError().text() : m_strOpenWarning;
        } else {
            QSqlQuery query(db);
            query.exec(QStringLiteral("PRAGMA busy_timeout=2000"));  // 20261124 ZJH 写线程正在写时等一会儿
            query.prepare(QStringLiteral(
                "INSERT INTO ops (time_ms, time, user, level, action, project, recipe) VALUES (?, ?, ?, ?, ?, ?, ?)"));
            query.addBindValue(row.dtTime.toMSecsSinceEpoch());
            query.addBindValue(row.dtTime.toString(Qt::ISODateWithMs));
            query.addBindValue(row.strUser);
            query.addBindValue(row.strLevel);
            query.addBindValue(row.strAction);
            query.addBindValue(row.strProject);
            query.addBindValue(row.strRecipe);
            bOk = query.exec();
            if (!bOk) {
                strErr = query.lastError().text();
            }
            db.close();
        }
    }
    QSqlDatabase::removeDatabase(strConn);
    return bOk;
}

// 20261124 ZJH 最近的操作记录
QList<OpRow> RecordDb::queryOps(int nLimit, QString& strErr) const {
    QList<OpRow> listRows;
    const QString strConn = connectionName("ops");
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), strConn);
        db.setDatabaseName(m_strPath);
        if (!m_bOpen || !db.open()) {
            strErr = m_bOpen ? db.lastError().text() : m_strOpenWarning;
        } else {
            QSqlQuery query(db);
            QString strSql = QStringLiteral(
                "SELECT time_ms, user, level, action, project, recipe FROM ops ORDER BY time_ms DESC, id DESC");
            if (nLimit > 0) {
                strSql += QStringLiteral(" LIMIT %1").arg(nLimit);
            }
            if (!query.exec(strSql)) {
                strErr = query.lastError().text();
            }
            while (query.next()) {
                listRows.append(OpRow{QDateTime::fromMSecsSinceEpoch(query.value(0).toLongLong()),
                                      query.value(1).toString(), query.value(2).toString(), query.value(3).toString(),
                                      query.value(4).toString(), query.value(5).toString()});
            }
            db.close();
        }
    }
    QSqlDatabase::removeDatabase(strConn);
    return listRows;
}

// 20261124 ZJH 导出操作记录
bool RecordDb::exportOpsCsv(const QString& strCsvPath, QString& strErr) const {
    QString strQueryErr;
    const QList<OpRow> listRows = queryOps(0, strQueryErr);
    if (!strQueryErr.isEmpty()) {
        strErr = QStringLiteral("查操作记录失败：%1").arg(strQueryErr);
        return false;
    }
    QString strCsv = QStringLiteral("时间,用户,级别,做了什么,方案,品种\r\n");
    for (auto it = listRows.crbegin(); it != listRows.crend(); ++it) {
        QStringList listCells;
        for (const QString& strCell : {it->dtTime.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")), it->strUser,
                                       it->strLevel, it->strAction, it->strProject, it->strRecipe}) {
            listCells << csvCell(strCell);
        }
        strCsv += listCells.join(QLatin1Char(',')) + QStringLiteral("\r\n");
    }
    return writeFileAtomic(strCsvPath, QByteArray("\xEF\xBB\xBF") + strCsv.toUtf8(), strErr);
}

// 20261123 ZJH 数
qint64 RecordDb::count(const RecordFilter& filter, QString& strErr) const {
    qint64 nCount = -1;
    const QString strConn = connectionName("count");
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), strConn);
        db.setDatabaseName(m_strPath);
        // 20261123 ZJH 打不开
        if (!m_bOpen || !db.open()) {
            strErr = m_bOpen ? db.lastError().text() : m_strOpenWarning;
        } else {
            QVariantList listBinds;
            QSqlQuery query(db);
            query.prepare(QStringLiteral("SELECT COUNT(*) FROM shots%1").arg(whereOf(filter, listBinds)));
            for (const QVariant& value : listBinds) {
                query.addBindValue(value);
            }
            // 20261123 ZJH 查成功
            if (query.exec() && query.next()) {
                nCount = query.value(0).toLongLong();
            } else {
                strErr = query.lastError().text();
            }
            db.close();
        }
    }
    QSqlDatabase::removeDatabase(strConn);
    return nCount;
}

// 20261123 ZJH 导出 CSV
bool RecordDb::exportCsv(const RecordFilter& filter, const QString& strCsvPath, QString& strErr) const {
    RecordFilter filterAll = filter;
    filterAll.nLimit = 0;  // 20261123 ZJH 导出全部符合的
    QString strQueryErr;
    const QList<RecordRow> listRows = query(filterAll, strQueryErr);
    // 20261123 ZJH 查不出来
    if (!strQueryErr.isEmpty()) {
        strErr = QStringLiteral("查记录失败：%1").arg(strQueryErr);
        return false;
    }
    QString strCsv = QStringLiteral(
        "时间,工位,拍照号,拍照位,品种号,品种,序号,序列号,腔体号,码,结果,结果码,原因,取图(ms),检测(ms),回写(ms),"
        "受理到写回(ms),件数/张数,每件/每张,判定项,图\r\n");
    // 20261123 ZJH 从旧到新写（查出来是新的在前）
    for (auto it = listRows.crbegin(); it != listRows.crend(); ++it) {
        const RecordRow& row = *it;
        const QStringList listCells{row.dtTime.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")),
                                    row.strStation,
                                    QString::number(row.nShotNo),
                                    row.strShot,
                                    QString::number(row.nRecipeNo),
                                    row.strRecipe,
                                    QString::number(row.nSeq),
                                    row.strSerial,
                                    row.nCavity > 0 ? QString::number(row.nCavity) : QString(),
                                    row.strText,
                                    row.strResult,
                                    QString::number(row.nCode),
                                    row.strReason,
                                    QString::number(row.dMsGrab, 'f', 1),
                                    QString::number(row.dMsInspect, 'f', 1),
                                    QString::number(row.dMsWrite, 'f', 1),
                                    QString::number(row.dMsTotal, 'f', 1),
                                    row.nPieces < 0 ? QString() : QString::number(row.nPieces),
                                    row.strPieces,
                                    itemsText(row.strItems),
                                    row.listImages.join(QStringLiteral("; "))};
        QStringList listEscaped;
        for (const QString& strCell : listCells) {
            listEscaped << csvCell(strCell);
        }
        strCsv += listEscaped.join(QLatin1Char(',')) + QStringLiteral("\r\n");
    }
    const QByteArray baCsv = QByteArray("\xEF\xBB\xBF") + strCsv.toUtf8();  // 20261123 ZJH 带 BOM，Excel 认 UTF-8
    // 20261123 ZJH 写不进
    if (!writeFileAtomic(strCsvPath, baCsv, strErr)) {
        return false;
    }
    return true;
}

}  // namespace gw
