// 20261127 ZJH 发布文件夹里带的 HALCON 字库和预训练模型：把 HALCONROOT 指到程序旁边那一份
#include "HalconRoot.h"

#include <QDir>
#include <QFileInfo>

#include <iterator>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace gw {

QString pickBundledHalconRoot(const QString& strEnvRoot, const QString& strModuleDir) {
    // 20261127 ZJH 机器上装了 HALCON：用它自己的，不改
    if (!strEnvRoot.isEmpty()) {
        return QString();
    }
    // 20261127 ZJH 不知道程序在哪个文件夹：不猜
    if (strModuleDir.isEmpty()) {
        return QString();
    }
    const QFileInfo infoBundled(
        QDir(strModuleDir).absoluteFilePath(QStringLiteral("halcon")));  // 20261127 ZJH 带的那份
    // 20261127 ZJH 没带（或者那是个文件）：不设
    if (!infoBundled.isDir()) {
        return QString();
    }
    return QDir::toNativeSeparators(infoBundled.absoluteFilePath());  // 20261127 ZJH HALCON 要本机写法的路径
}

QString applyBundledHalconRoot() {
#ifdef _WIN32
    // 20261127 ZJH 这段代码所在的模块（guanwei.exe、gw-cli.exe 或上位机进程里的 gw_host.dll）在哪个文件夹：
    // 不能用“当前程序所在的文件夹”，接口库被上位机程序加载时那是上位机的文件夹
    HMODULE hSelf = nullptr;  // 20261127 ZJH 本模块的句柄
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&applyBundledHalconRoot), &hSelf)) {
        return QString();  // 20261127 ZJH 拿不到：不设
    }
    wchar_t szPath[32768];  // 20261127 ZJH 模块的完整路径（Windows 路径最长这么多）
    const DWORD nLen = GetModuleFileNameW(hSelf, szPath, static_cast<DWORD>(std::size(szPath)));
    // 20261127 ZJH 0 = 失败，等于缓冲区长度 = 被截断了：都不设
    if (nLen == 0 || nLen >= std::size(szPath)) {
        return QString();
    }
    const QString strModuleDir = QFileInfo(QString::fromWCharArray(szPath, static_cast<int>(nLen))).absolutePath();
    const QString strRoot = pickBundledHalconRoot(qEnvironmentVariable("HALCONROOT"), strModuleDir);
    // 20261127 ZJH 不该设（机器上有、或者没带）
    if (strRoot.isEmpty()) {
        return QString();
    }
    // 20261127 ZJH 两处都设：进程的环境块（halcon.dll 自己带运行库，加载时从这里读）和我们这边运行库的那一份
    if (!SetEnvironmentVariableW(L"HALCONROOT", reinterpret_cast<LPCWSTR>(strRoot.utf16()))) {
        return QString();  // 20261127 ZJH 没设成：当没带，字库读不到时自检会写出来
    }
    qputenv("HALCONROOT", strRoot.toLocal8Bit());
    return strRoot;
#else
    return QString();  // 20261127 ZJH 别的平台不这么发布
#endif
}

}  // namespace gw
