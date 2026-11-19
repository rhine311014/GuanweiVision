// 20261119 ZJH 原子写入加备份实现
#include "gw/core/AtomicFile.h"

#include <QFile>
#include <QFileInfo>
#include <atomic>

// 20261119 ZJH Windows 上用原生 API：刷盘（FlushFileBuffers）和覆盖式改名（MoveFileEx 带写穿）
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace gw {

namespace {

std::atomic<AtomicWriteFailPoint> s_eFailPoint{AtomicWriteFailPoint::None};  // 20261119 ZJH 用例注入的断电位置

#ifdef Q_OS_WIN
// 20261119 ZJH 系统错误码转一句话（英文系统消息也照用，主要给日志）
QString lastErrorText() {
    return QStringLiteral("系统错误 %1").arg(GetLastError());
}

// 20261119 ZJH 写临时文件并刷盘
bool writeAndFlush(const QString& strPath, const QByteArray& baData, QString& strErr) {
    // 20261119 ZJH 新建或覆盖临时文件
    HANDLE hFile = CreateFileW(reinterpret_cast<const wchar_t*>(strPath.utf16()), GENERIC_WRITE, 0, nullptr,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        strErr = QStringLiteral("建临时文件 %1 失败（%2）").arg(strPath, lastErrorText());
        return false;
    }
    DWORD nWritten = 0;  // 20261119 ZJH 实际写入字节数
    const BOOL bWrote = WriteFile(hFile, baData.constData(), static_cast<DWORD>(baData.size()), &nWritten, nullptr);
    const BOOL bFlushed = bWrote && FlushFileBuffers(hFile);  // 20261119 ZJH 刷到磁盘，断电也不丢
    CloseHandle(hFile);
    // 20261119 ZJH 写或刷盘失败、字节数不对（磁盘满）
    if (!bWrote || !bFlushed || nWritten != static_cast<DWORD>(baData.size())) {
        strErr = QStringLiteral("写临时文件 %1 失败（%2）").arg(strPath, lastErrorText());
        return false;
    }
    return true;
}

// 20261119 ZJH 覆盖式改名，改名本身也写穿到磁盘
bool moveReplace(const QString& strFrom, const QString& strTo, QString& strErr) {
    const BOOL bOk =
        MoveFileExW(reinterpret_cast<const wchar_t*>(strFrom.utf16()), reinterpret_cast<const wchar_t*>(strTo.utf16()),
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    // 20261119 ZJH 改名失败（文件被占用等）
    if (!bOk) {
        strErr = QStringLiteral("把 %1 改名为 %2 失败（%3）").arg(strFrom, strTo, lastErrorText());
        return false;
    }
    return true;
}
#else
// 20261119 ZJH 非 Windows：Qt 实现（本产品只发 Windows，这里保证能编译、行为一致）
bool writeAndFlush(const QString& strPath, const QByteArray& baData, QString& strErr) {
    QFile file(strPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(baData) != baData.size() ||
        !file.flush()) {
        strErr = QStringLiteral("写临时文件 %1 失败").arg(strPath);
        return false;
    }
    return true;
}
bool moveReplace(const QString& strFrom, const QString& strTo, QString& strErr) {
    QFile::remove(strTo);
    if (!QFile::rename(strFrom, strTo)) {
        strErr = QStringLiteral("把 %1 改名为 %2 失败").arg(strFrom, strTo);
        return false;
    }
    return true;
}
#endif

// 20261119 ZJH 读一个文件并校验；不存在、读不了、校验不过都返回 false 并填原因
bool readOne(const QString& strPath, const ContentCheck& fnCheck, QByteArray& baOut, QString& strWhy) {
    QFile file(strPath);
    // 20261119 ZJH 不存在
    if (!file.exists()) {
        strWhy = QStringLiteral("不存在");
        return false;
    }
    // 20261119 ZJH 打不开（被占用、无权限）
    if (!file.open(QIODevice::ReadOnly)) {
        strWhy = QStringLiteral("打不开（%1）").arg(file.errorString());
        return false;
    }
    baOut = file.readAll();  // 20261119 ZJH 整个读入，方案文件只有几十 KB
    // 20261119 ZJH 有校验就校验
    if (fnCheck && !fnCheck(baOut, strWhy)) {
        return false;
    }
    return true;
}

}  // namespace

// 20261119 ZJH 写临时文件并刷盘
bool writeTempFile(const QString& strTmpPath, const QByteArray& baData, QString& strErr) {
    // 20261119 ZJH 写失败：删掉写坏的临时文件，不留垃圾
    if (!writeAndFlush(strTmpPath, baData, strErr)) {
        QFile::remove(strTmpPath);
        return false;
    }
    return true;
}

// 20261119 ZJH 提交临时文件：旧文件改 .bak，<名>.tmp 改成正式名
bool commitTempFile(const QString& strPath, QString& strErr) {
    const QString strTmp = strPath + QStringLiteral(".tmp");  // 20261119 ZJH 已写好的临时文件
    const QString strBak = strPath + QStringLiteral(".bak");  // 20261119 ZJH 备份
    // 20261119 ZJH 旧文件改名为 .bak（第一次保存时没有旧文件）
    if (QFileInfo::exists(strPath) && !moveReplace(strPath, strBak, strErr)) {
        return false;
    }
    // 20261119 ZJH 用例：在这里断电
    if (s_eFailPoint.load() == AtomicWriteFailPoint::AfterOldRenamed) {
        strErr = QStringLiteral("模拟断电（改名阶段）");
        return false;
    }
    return moveReplace(strTmp, strPath, strErr);  // 20261119 ZJH 临时文件改成正式名
}

// 20261119 ZJH 覆盖式改名（对外）
bool replaceFile(const QString& strFrom, const QString& strTo, QString& strErr) {
    return moveReplace(strFrom, strTo, strErr);
}

// 20261119 ZJH 原子写入：写临时文件 → 提交
bool writeFileAtomic(const QString& strPath, const QByteArray& baData, QString& strErr) {
    // 20261119 ZJH 第 1 步：写临时文件并刷盘
    if (!writeTempFile(strPath + QStringLiteral(".tmp"), baData, strErr)) {
        return false;
    }
    // 20261119 ZJH 用例：在这里断电
    if (s_eFailPoint.load() == AtomicWriteFailPoint::AfterTempWritten) {
        strErr = QStringLiteral("模拟断电（临时文件阶段）");
        return false;
    }
    return commitTempFile(strPath, strErr);  // 20261119 ZJH 第 2、3 步：旧文件改 .bak，临时文件改正式名
}

// 20261119 ZJH 当前设置的断电位置
AtomicWriteFailPoint atomicWriteFailPoint() {
    return s_eFailPoint.load();
}

// 20261119 ZJH 带备份读取
BackupReadResult readFileWithBackup(const QString& strPath, const ContentCheck& fnCheck) {
    BackupReadResult result;  // 20261119 ZJH 返回值
    QString strWhyMain;       // 20261119 ZJH 正式文件为什么不行
    // 20261119 ZJH 先读正式文件
    if (readOne(strPath, fnCheck, result.baData, strWhyMain)) {
        result.bOk = true;
        return result;  // 20261119 ZJH 正式文件可用
    }
    QString strWhyBak;  // 20261119 ZJH 备份为什么不行
    // 20261119 ZJH 再读 .bak
    if (readOne(strPath + QStringLiteral(".bak"), fnCheck, result.baData, strWhyBak)) {
        result.bOk = true;
        result.bUsedBackup = true;   // 20261119 ZJH 告诉调用方要报警
        result.strErr = strWhyMain;  // 20261119 ZJH 正式文件的问题也带回去，报警时说清楚
        return result;
    }
    result.baData.clear();
    result.strErr = QStringLiteral("文件 %1 %2，备份 %3").arg(QFileInfo(strPath).fileName(), strWhyMain, strWhyBak);
    return result;  // 20261119 ZJH 两份都不行
}

// 20261119 ZJH 用例注入断电位置
void setAtomicWriteFailPointForTest(AtomicWriteFailPoint ePoint) {
    s_eFailPoint.store(ePoint);
}

}  // namespace gw
