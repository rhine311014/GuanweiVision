// 20261119 ZJH 数据根目录实现
#include "gw/core/Paths.h"

#include <QCoreApplication>
#include <QDir>
#include <QProcessEnvironment>

namespace gw {

// 20261119 ZJH 缺省数据根
QString defaultDataRoot() {
    const QString strProgramData = QProcessEnvironment::systemEnvironment().value(QStringLiteral("ProgramData"));
    // 20261119 ZJH 正常 Windows 都有 ProgramData；没有时退到当前目录，保证不写死盘符
    if (strProgramData.isEmpty()) {
        return QDir::current().filePath(QStringLiteral("GuanweiData"));
    }
    return QDir(QDir::fromNativeSeparators(strProgramData))
        .filePath(QStringLiteral("Guanwei"));  // 20261119 ZJH 正斜杠路径
}

// 20261126 ZJH 缺省方案根：<程序目录>/projects
QString defaultProjectsRoot() {
    // 20261126 ZJH 有应用对象才取得到程序目录
    if (QCoreApplication::instance() != nullptr) {
        return QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("projects"));
    }
    return QDir::current().filePath(QStringLiteral("projects"));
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
