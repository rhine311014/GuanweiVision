// 20261119 ZJH 数据根目录实现
#include "gw/core/Paths.h"

#include <QCoreApplication>
#include <QDir>
#include <QProcessEnvironment>

namespace gw {

// 20261126 ZJH 缺省数据根：程序目录（整个软件文件夹拷走，方案、记录、用户一起带走）
QString defaultDataRoot() {
    // 20261126 ZJH 有应用对象才取得到程序目录
    if (QCoreApplication::instance() != nullptr) {
        return QCoreApplication::applicationDirPath();  // 20261126 ZJH Qt 给的是正斜杠路径
    }
    return QDir::currentPath();
}

// 20261126 ZJH 老版本的缺省数据根 %ProgramData%/Guanwei
QString legacyDataRoot() {
    const QString strProgramData = QProcessEnvironment::systemEnvironment().value(QStringLiteral("ProgramData"));
    // 20261126 ZJH 没有 ProgramData：没有老数据可搬
    if (strProgramData.isEmpty()) {
        return QString();
    }
    return QDir(QDir::fromNativeSeparators(strProgramData)).filePath(QStringLiteral("Guanwei"));
}

// 20261119 ZJH <数据根>/projects
QString projectsDir(const QString& strDataRoot) {
    return QDir(strDataRoot).filePath(QStringLiteral("projects"));
}

// 20261119 ZJH <数据根>/logs
QString logsDir(const QString& strDataRoot) {
    return QDir(strDataRoot).filePath(QStringLiteral("logs"));
}

// 20261119 ZJH <数据根>/records
QString recordsDir(const QString& strDataRoot) {
    return QDir(strDataRoot).filePath(QStringLiteral("records"));
}

}  // namespace gw
