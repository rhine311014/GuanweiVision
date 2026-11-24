// 20261124 ZJH 用户和口令实现
#include "gw/store/UserStore.h"

#include <QCryptographicHash>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageAuthenticationCode>
#include <QRandomGenerator>

#include "gw/core/AtomicFile.h"
#include "gw/core/Log.h"

namespace gw {

namespace {

constexpr int s_nIterations = 60000;  // 20261124 ZJH PBKDF2 迭代次数（一次核对几十毫秒）
constexpr int s_nMinPassword = 4;     // 20261124 ZJH 口令最短几位

// 20261124 ZJH 级别 <-> 文件里的字
QString levelKey(UserLevel eLevel) {
    return eLevel == UserLevel::Admin      ? QStringLiteral("admin")
           : eLevel == UserLevel::Engineer ? QStringLiteral("engineer")
                                           : QStringLiteral("operator");
}
bool levelFromKey(const QString& strKey, UserLevel& eOut) {
    if (strKey == QStringLiteral("admin")) {
        eOut = UserLevel::Admin;
    } else if (strKey == QStringLiteral("engineer")) {
        eOut = UserLevel::Engineer;
    } else if (strKey == QStringLiteral("operator")) {
        eOut = UserLevel::Operator;
    } else {
        return false;
    }
    return true;
}

// 20261124 ZJH 两段字节等长比较（不提前退出）
bool sameBytes(const QByteArray& baA, const QByteArray& baB) {
    if (baA.size() != baB.size()) {
        return false;
    }
    int nDiff = 0;
    for (qsizetype i = 0; i < baA.size(); ++i) {
        nDiff |= baA[i] ^ baB[i];
    }
    return nDiff == 0;
}

}  // namespace

QString userLevelText(UserLevel eLevel) {
    return eLevel == UserLevel::Admin      ? QStringLiteral("管理员")
           : eLevel == UserLevel::Engineer ? QStringLiteral("工程师")
                                           : QStringLiteral("操作员");
}

// 20261124 ZJH PBKDF2-HMAC-SHA256（RFC 8018），取 32 字节
QByteArray hashPassword(const QString& strPassword, const QByteArray& baSalt, int nIterations) {
    const QByteArray baKey = strPassword.toUtf8();
    QMessageAuthenticationCode mac(QCryptographicHash::Sha256, baKey);
    mac.addData(baSalt);
    mac.addData(QByteArray::fromHex("00000001"));  // 20261124 ZJH 第 1 块
    QByteArray baU = mac.result();
    QByteArray baOut = baU;
    for (int i = 1; i < nIterations; ++i) {
        mac.reset();
        mac.addData(baU);
        baU = mac.result();
        for (qsizetype k = 0; k < baOut.size(); ++k) {
            baOut[k] = static_cast<char>(baOut[k] ^ baU[k]);
        }
    }
    return baOut;
}

QByteArray randomSalt() {
    QByteArray baSalt(16, 0);
    for (qsizetype i = 0; i < baSalt.size(); ++i) {
        baSalt[i] = static_cast<char>(QRandomGenerator::system()->bounded(256));
    }
    return baSalt;
}

UserStore::UserStore(const QString& strPath) : m_strPath(strPath) {}

// 20261124 ZJH 读文件
bool UserStore::load(QString& strWarn, QString& strErr) {
    m_listUsers.clear();
    if (!QFileInfo::exists(m_strPath) && !QFileInfo::exists(m_strPath + QStringLiteral(".bak"))) {
        return true;  // 20261124 ZJH 还没建用户
    }
    const BackupReadResult read = readFileWithBackup(m_strPath, [](const QByteArray& baData, QString& strWhy) {
        QJsonParseError err;
        const QJsonDocument docJson = QJsonDocument::fromJson(baData, &err);
        if (err.error != QJsonParseError::NoError || !docJson.isObject()) {
            strWhy = QStringLiteral("用户文件内容损坏（%1）").arg(err.errorString());
            return false;
        }
        return true;
    });
    // 20261124 ZJH 两份都坏：不当成“没有用户”（那样谁都能改），明确失败
    if (!read.bOk) {
        strErr = QStringLiteral("用户文件读不了：%1").arg(read.strErr);
        return false;
    }
    if (read.bUsedBackup) {
        strWarn = QStringLiteral("用户文件损坏，已用备份");
    }
    const QJsonObject obj = QJsonDocument::fromJson(read.baData).object();
    m_nIdleMinutes = std::clamp(obj.value("idleMinutes").toInt(10), 1, 240);
    for (const QJsonValue& value : obj.value("users").toArray()) {
        const QJsonObject objUser = value.toObject();
        User user;
        user.strName = objUser.value("name").toString();
        user.baSalt = QByteArray::fromBase64(objUser.value("salt").toString().toLatin1());
        user.baHash = QByteArray::fromBase64(objUser.value("hash").toString().toLatin1());
        user.nIterations = objUser.value("iterations").toInt();
        // 20261124 ZJH 一项不对就整个文件不认（不能少认一个管理员）
        if (user.strName.isEmpty() || !levelFromKey(objUser.value("level").toString(), user.eLevel) ||
            user.baSalt.isEmpty() || user.baHash.isEmpty() || user.nIterations < 1000 || user.nIterations > 1000000) {
            strErr = QStringLiteral("用户文件里“%1”这一项不对").arg(user.strName);
            m_listUsers.clear();
            return false;
        }
        m_listUsers.append(user);
    }
    return true;
}

const UserStore::User* UserStore::find(const QString& strName) const {
    for (const User& user : m_listUsers) {
        if (user.strName == strName) {
            return &user;
        }
    }
    return nullptr;
}

// 20261124 ZJH 核对口令
bool UserStore::verify(const QString& strName, const QString& strPassword, UserLevel& eLevelOut, QString& strErr,
                       const QDateTime& dtNow) {
    // 20261124 ZJH 锁着
    if (m_mapLocked.contains(strName) && dtNow < m_mapLocked.value(strName)) {
        strErr = QStringLiteral("口令连错 %1 次，锁到 %2，到时再试")
                     .arg(s_nMaxFails)
                     .arg(m_mapLocked.value(strName).toString(QStringLiteral("HH:mm:ss")));
        return false;
    }
    const User* pUser = find(strName);
    if (pUser && sameBytes(hashPassword(strPassword, pUser->baSalt, pUser->nIterations), pUser->baHash)) {
        m_mapFails.remove(strName);
        m_mapLocked.remove(strName);
        eLevelOut = pUser->eLevel;
        return true;
    }
    // 20261124 ZJH 错了：记次数，到 5 次锁 5 分钟（不说是名字错还是口令错）
    const int nFails = m_mapFails.value(strName) + 1;
    m_mapFails[strName] = nFails;
    if (nFails >= s_nMaxFails) {
        m_mapFails.remove(strName);
        m_mapLocked[strName] = dtNow.addSecs(s_nLockMinutes * 60);
        strErr = QStringLiteral("用户名或口令不对，连错 %1 次，锁 %2 分钟").arg(s_nMaxFails).arg(s_nLockMinutes);
    } else {
        strErr =
            QStringLiteral("用户名或口令不对（再错 %1 次锁 %2 分钟）").arg(s_nMaxFails - nFails).arg(s_nLockMinutes);
    }
    qCWarning(lcCore).noquote() << "登录失败：" << strName;
    return false;
}

// 20261124 ZJH 加人
bool UserStore::addUser(const QString& strName, UserLevel eLevel, const QString& strPassword, QString& strErr) {
    const QString strTrimmed = strName.trimmed();
    if (strTrimmed.isEmpty() || find(strTrimmed)) {
        strErr = strTrimmed.isEmpty() ? QStringLiteral("用户名不能空") : QStringLiteral("已经有“%1”了").arg(strTrimmed);
        return false;
    }
    if (strPassword.size() < s_nMinPassword) {
        strErr = QStringLiteral("口令至少 %1 位").arg(s_nMinPassword);
        return false;
    }
    // 20261124 ZJH 第一个用户必须是管理员（不然没人能管）
    if (m_listUsers.isEmpty() && eLevel != UserLevel::Admin) {
        strErr = QStringLiteral("第一个账号要是管理员");
        return false;
    }
    User user{strTrimmed, eLevel, randomSalt(), {}, s_nIterations};
    user.baHash = hashPassword(strPassword, user.baSalt, user.nIterations);
    m_listUsers.append(user);
    if (!save(strErr)) {
        m_listUsers.removeLast();
        return false;
    }
    return true;
}

bool UserStore::setPassword(const QString& strName, const QString& strPassword, QString& strErr) {
    if (strPassword.size() < s_nMinPassword) {
        strErr = QStringLiteral("口令至少 %1 位").arg(s_nMinPassword);
        return false;
    }
    for (User& user : m_listUsers) {
        if (user.strName == strName) {
            const User old = user;
            user.baSalt = randomSalt();
            user.nIterations = s_nIterations;
            user.baHash = hashPassword(strPassword, user.baSalt, user.nIterations);
            if (!save(strErr)) {
                user = old;
                return false;
            }
            m_mapLocked.remove(strName);  // 20261124 ZJH 管理员改了口令：解锁
            return true;
        }
    }
    strErr = QStringLiteral("没有“%1”").arg(strName);
    return false;
}

bool UserStore::setLevel(const QString& strName, UserLevel eLevel, QString& strErr) {
    for (User& user : m_listUsers) {
        if (user.strName == strName) {
            // 20261124 ZJH 最后一个管理员不能降级
            if (user.eLevel == UserLevel::Admin && eLevel != UserLevel::Admin && adminCount() == 1) {
                strErr = QStringLiteral("至少要留一个管理员");
                return false;
            }
            const UserLevel eOld = user.eLevel;
            user.eLevel = eLevel;
            if (!save(strErr)) {
                user.eLevel = eOld;
                return false;
            }
            return true;
        }
    }
    strErr = QStringLiteral("没有“%1”").arg(strName);
    return false;
}

bool UserStore::removeUser(const QString& strName, QString& strErr) {
    for (qsizetype i = 0; i < m_listUsers.size(); ++i) {
        if (m_listUsers[i].strName == strName) {
            if (m_listUsers[i].eLevel == UserLevel::Admin && adminCount() == 1) {
                strErr = QStringLiteral("至少要留一个管理员");
                return false;
            }
            const User old = m_listUsers.takeAt(i);
            if (!save(strErr)) {
                m_listUsers.insert(i, old);
                return false;
            }
            return true;
        }
    }
    strErr = QStringLiteral("没有“%1”").arg(strName);
    return false;
}

bool UserStore::setIdleMinutes(int nMinutes, QString& strErr) {
    if (nMinutes < 1 || nMinutes > 240) {
        strErr = QStringLiteral("不动多久退回操作员：1~240 分钟");
        return false;
    }
    const int nOld = m_nIdleMinutes;
    m_nIdleMinutes = nMinutes;
    if (!save(strErr)) {
        m_nIdleMinutes = nOld;
        return false;
    }
    return true;
}

int UserStore::adminCount() const {
    return static_cast<int>(std::count_if(m_listUsers.begin(), m_listUsers.end(),
                                          [](const User& user) { return user.eLevel == UserLevel::Admin; }));
}

// 20261124 ZJH 落盘（原子写入加备份）
bool UserStore::save(QString& strErr) const {
    QJsonArray arrUsers;
    for (const User& user : m_listUsers) {
        arrUsers.append(QJsonObject{{"name", user.strName},
                                    {"level", levelKey(user.eLevel)},
                                    {"salt", QString::fromLatin1(user.baSalt.toBase64())},
                                    {"hash", QString::fromLatin1(user.baHash.toBase64())},
                                    {"iterations", user.nIterations}});
    }
    const QJsonObject obj{{"format", 1}, {"idleMinutes", m_nIdleMinutes}, {"users", arrUsers}};
    return writeFileAtomic(m_strPath, QJsonDocument(obj).toJson(QJsonDocument::Indented), strErr);
}

}  // namespace gw
