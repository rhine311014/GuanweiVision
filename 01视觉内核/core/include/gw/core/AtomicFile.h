// 20261119 ZJH 原子写入加备份（docs/01 第 2 节）
// 写：写到同目录临时文件 <名>.tmp → 刷盘 → 旧文件改名为 <名>.bak → 临时文件改名为正式名。
// 读：正式文件读不到或解析失败则读 .bak，并告诉调用方“用了备份”；两份都不行则失败。
// 任何一步断电，磁盘上总有一份完整的旧内容或新内容。
#pragma once

#include <QByteArray>
#include <QString>
#include <functional>

namespace gw {

// 20261119 ZJH 原子写入；失败返回 false，strErr 为中文原因
bool writeFileAtomic(const QString& strPath, const QByteArray& baData, QString& strErr);

// 20261119 ZJH 分两步用（一次保存要改好几个文件、要么全成要么全不成时，见 ProjectStore）：
// 先把每个文件写成 <名>.tmp 并刷盘，再逐个提交（旧文件改 .bak，<名>.tmp 改成正式名）
bool writeTempFile(const QString& strTmpPath, const QByteArray& baData, QString& strErr);
bool commitTempFile(const QString& strPath, QString& strErr);
// 20261119 ZJH 覆盖式改名，改名本身写穿到磁盘
bool replaceFile(const QString& strFrom, const QString& strTo, QString& strErr);

// 20261119 ZJH 带备份读取的结果
struct BackupReadResult {
    bool bOk = false;          // 20261119 ZJH 读到并通过校验
    bool bUsedBackup = false;  // 20261119 ZJH 正式文件不行，用的是 .bak
    QByteArray baData;         // 20261119 ZJH 读到的内容
    QString strErr;            // 20261119 ZJH 失败时的中文原因（正式文件和备份各自为什么不行）
};

// 20261119 ZJH 校验回调：内容能用返回 true；不能用返回 false 并填原因（例如 JSON 解析失败）
using ContentCheck = std::function<bool(const QByteArray& baData, QString& strWhy)>;

// 20261119 ZJH 读文件：先正式文件，不行再 .bak
BackupReadResult readFileWithBackup(const QString& strPath, const ContentCheck& fnCheck);

// 20261119 ZJH ------------------------------------------------ 用例用：模拟写到一半断电
// 在写入流程的指定位置“断电”：直接返回失败，后面的步骤都不做，留下的文件保持当时的样子
enum class AtomicWriteFailPoint {
    None,              // 20261119 ZJH 不模拟
    AfterTempWritten,  // 20261119 ZJH 临时文件已写完刷盘，旧文件还没动
    AfterOldRenamed,   // 20261119 ZJH 旧文件已改名为 .bak，临时文件还没改成正式名
};
// 20261119 ZJH 设置下一次以及之后每次写入的断电位置（进程内全局，只给用例用）
void setAtomicWriteFailPointForTest(AtomicWriteFailPoint ePoint);
AtomicWriteFailPoint atomicWriteFailPoint();

}  // namespace gw
