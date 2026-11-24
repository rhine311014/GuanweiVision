// 20261124 ZJH 用户和口令（docs/08 第 3 节）：三级（操作员、工程师、管理员），口令只存加盐哈希（PBKDF2-HMAC-SHA256）。
// 存在 <数据根>/users.json（原子写入加备份）；文件不在 = 还没建用户（谁都能改，界面挂红字让管理员先建账号）。
// 没有后门、没有写死的口令（硬规则 13）：管理员忘了口令，只能重装时清掉用户文件。
// 口令连错 5 次锁 5 分钟（问题 7）。只依赖 Qt Core。
#pragma once

#include <QDateTime>
#include <QList>
#include <QMap>
#include <QString>

namespace gw {

// 20261124 ZJH 权限级别；数大的能做数小的能做的
enum class UserLevel { Operator = 1, Engineer = 2, Admin = 3 };

QString userLevelText(UserLevel eLevel);  // 20261124 ZJH 操作员 / 工程师 / 管理员

// 20261124 ZJH 加盐哈希（PBKDF2-HMAC-SHA256）；方案口令锁也用它
QByteArray hashPassword(const QString& strPassword, const QByteArray& baSalt, int nIterations);
QByteArray randomSalt();  // 20261124 ZJH 16 字节随机盐

class UserStore {
public:
    struct User {
        QString strName;  // 20261124 ZJH 用户名（唯一）
        UserLevel eLevel = UserLevel::Operator;
        QByteArray baSalt;    // 20261124 ZJH 盐
        QByteArray baHash;    // 20261124 ZJH 口令哈希
        int nIterations = 0;  // 20261124 ZJH 迭代次数
    };

    explicit UserStore(const QString& strPath);  // 20261124 ZJH 不读文件，load 才读

    // 20261124 ZJH 读文件：不在返回 true（没有用户）；坏了读备份（strWarn 写一句）；两份都坏返回 false 并说原因
    bool load(QString& strWarn, QString& strErr);
    bool hasUsers() const { return !m_listUsers.isEmpty(); }
    QList<User> users() const { return m_listUsers; }
    const User* find(const QString& strName) const;

    // 20261124 ZJH 核对口令：对了返回 true 填级别；错了、被锁、没这个人返回 false 并说原因（不说是名字错还是口令错）
    bool verify(const QString& strName, const QString& strPassword, UserLevel& eLevelOut, QString& strErr,
                const QDateTime& dtNow = QDateTime::currentDateTime());
    // 20261124 ZJH 加人、改口令、改级别、删人（都马上落盘）。至少留一个管理员；口令至少 4 位
    bool addUser(const QString& strName, UserLevel eLevel, const QString& strPassword, QString& strErr);
    bool setPassword(const QString& strName, const QString& strPassword, QString& strErr);
    bool setLevel(const QString& strName, UserLevel eLevel, QString& strErr);
    bool removeUser(const QString& strName, QString& strErr);

    // 20261124 ZJH 多久不动退回操作员（分钟，1~240，缺省 10）
    int idleMinutes() const { return m_nIdleMinutes; }
    bool setIdleMinutes(int nMinutes, QString& strErr);

    static constexpr int s_nMaxFails = 5;     // 20261124 ZJH 连错几次锁
    static constexpr int s_nLockMinutes = 5;  // 20261124 ZJH 锁几分钟

private:
    bool save(QString& strErr) const;
    int adminCount() const;

    QString m_strPath;                     // 20261124 ZJH 文件路径
    QList<User> m_listUsers;               // 20261124 ZJH 用户
    int m_nIdleMinutes = 10;               // 20261124 ZJH 不动多久退回操作员
    QMap<QString, int> m_mapFails;         // 20261124 ZJH 用户名 -> 连错次数（只在内存里）
    QMap<QString, QDateTime> m_mapLocked;  // 20261124 ZJH 用户名 -> 锁到什么时候
};

}  // namespace gw
