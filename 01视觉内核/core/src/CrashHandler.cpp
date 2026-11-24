// 20261119 ZJH 崩溃记录实现：SetUnhandledExceptionFilter + MiniDumpWriteDump
#include "gw/core/CrashHandler.h"

#include <QDateTime>
#include <QDir>
#include <QLoggingCategory>
#include <QStringList>
#include <algorithm>
#include <exception>

#include "gw/core/Log.h"

// 20261119 ZJH Windows 才有 minidump；其他平台编译成空实现
#ifdef Q_OS_WIN
#include <windows.h>
// 20261119 ZJH windows.h 之后才能包含 dbghelp.h
#include <dbghelp.h>
#endif

namespace gw {

namespace {

// 20261119 ZJH dump 目录的宽字符副本：崩溃时不能再安全地分配内存，安装时就准备好
wchar_t s_szDumpDir[1024] = {0};
// 20261124 ZJH 崩了重开的命令行（空表示不重开）和最短运行时间；同样安装时就准备好
wchar_t s_szRestartCmd[4096] = {0};
unsigned long long s_nRestartAfterTick = 0;  // 20261124 ZJH 开机滴答数超过它才重开
QString& dumpDirString() {
    static QString s_strDir;  // 20261119 ZJH 给 crashDumpDir() 返回用
    return s_strDir;
}

#ifdef Q_OS_WIN
// 20261119 ZJH 写一个 dump 文件；pExInfo 为空时（terminate 路径）只记当前线程状态
// 返回: 写成功 true
bool writeDump(EXCEPTION_POINTERS* pExInfo) {
    // 20261119 ZJH 没装目录就不写
    if (s_szDumpDir[0] == 0) {
        return false;
    }
    SYSTEMTIME st;  // 20261119 ZJH 当前本地时间，拼文件名
    GetLocalTime(&st);
    wchar_t szPath[1200];  // 20261119 ZJH 完整路径，栈上缓冲，不分配堆内存
    swprintf_s(szPath, L"%s\\crash_%04u%02u%02u_%02u%02u%02u_%lu.dmp", s_szDumpDir, st.wYear, st.wMonth, st.wDay,
               st.wHour, st.wMinute, st.wSecond, GetCurrentProcessId());
    // 20261119 ZJH 新建文件；失败（磁盘满、无权限）就放弃
    HANDLE hFile = CreateFileW(szPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        return false;
    }
    MINIDUMP_EXCEPTION_INFORMATION mei;  // 20261119 ZJH 异常上下文，有异常指针时才填
    mei.ThreadId = GetCurrentThreadId();
    mei.ExceptionPointers = pExInfo;
    mei.ClientPointers = FALSE;
    // 20261119 ZJH 带线程、模块和数据段信息，体积小又够定位崩溃点
    const MINIDUMP_TYPE eType = static_cast<MINIDUMP_TYPE>(MiniDumpWithThreadInfo | MiniDumpWithDataSegs);
    const BOOL bOk = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), hFile, eType,
                                       pExInfo ? &mei : nullptr, nullptr, nullptr);
    CloseHandle(hFile);  // 20261119 ZJH 关闭文件句柄
    return bOk == TRUE;  // 20261119 ZJH 返回是否写成
}

// 20261124 ZJH 设了崩了重开、且不是一开就崩：再起一个本程序（命令行安装时就拼好，这里不分配内存）
void restartIfWanted() {
    if (s_szRestartCmd[0] == 0 || GetTickCount64() < s_nRestartAfterTick) {
        return;
    }
    STARTUPINFOW si{};  // 20261124 ZJH 新进程用缺省窗口设置
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    wchar_t szCmd[4096];  // 20261124 ZJH CreateProcessW 会改命令行缓冲，用副本
    wcsncpy_s(szCmd, s_szRestartCmd, _TRUNCATE);
    if (CreateProcessW(nullptr, szCmd, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

// 20261119 ZJH 未处理异常过滤器：写 dump，记日志，然后让系统结束进程
LONG WINAPI unhandledFilter(EXCEPTION_POINTERS* pExInfo) {
    const bool bWritten = writeDump(pExInfo);  // 20261119 ZJH 先写 dump，日志可能因堆损坏而失败
    restartIfWanted();  // 20261124 ZJH 崩了自己重开：在记日志之前（堆坏了、日志锁被占着时记日志可能卡死）
    qCCritical(lcCore) << "程序崩溃，异常码" << Qt::hex << pExInfo->ExceptionRecord->ExceptionCode
                       << (bWritten ? "，已写崩溃记录" : "，崩溃记录写入失败");
    return EXCEPTION_EXECUTE_HANDLER;  // 20261119 ZJH 结束进程，不弹系统错误框
}

// 20261119 ZJH std::terminate 处理：未捕获的 C++ 异常等
[[noreturn]] void terminateHandler() {
    writeDump(nullptr);  // 20261119 ZJH 没有异常指针，只记线程状态
    restartIfWanted();   // 20261124 ZJH 崩了自己重开
    qCCritical(lcCore) << "程序因未处理的 C++ 异常终止，已写崩溃记录";
    // 20261124 ZJH 直接结束（abort 会进系统错误报告、可能弹框，旧进程一直占着相机、PLC 连接，新开的打不开）
    TerminateProcess(GetCurrentProcess(), 3);
    std::abort();  // 20261119 ZJH 走不到这里；按标准要求终止
}
#endif

}  // namespace

// 20261119 ZJH 安装崩溃处理器
void installCrashHandler(const QString& strDumpDir) {
    QDir().mkpath(strDumpDir);  // 20261119 ZJH 目录不存在则创建
    const QString strNative = QDir::toNativeSeparators(QDir(strDumpDir).absolutePath());  // 20261119 ZJH 绝对路径
    dumpDirString() = strNative;                                                          // 20261119 ZJH 记下给查询用
#ifdef Q_OS_WIN
    // 20261119 ZJH 拷进固定缓冲区（超长截断，保证以 0 结尾）
    const std::wstring wstrDir = strNative.toStdWString();
    wcsncpy_s(s_szDumpDir, wstrDir.c_str(), _TRUNCATE);
    SetUnhandledExceptionFilter(unhandledFilter);  // 20261119 ZJH 接管结构化异常（访问违例等）
    std::set_terminate(terminateHandler);          // 20261119 ZJH 接管未捕获的 C++ 异常
#endif
}

// 20261119 ZJH 当前 dump 目录
QString crashDumpDir() {
    return dumpDirString();  // 20261119 ZJH 未安装时为空串
}

// 20261124 ZJH 崩了自己重开：拼好命令行（程序路径加参数，各自加引号）
void setRestartOnCrash(const QStringList& listArgs, int nMinUptimeSec) {
#ifdef Q_OS_WIN
    wchar_t szExe[2048] = {0};  // 20261124 ZJH 本程序路径
    GetModuleFileNameW(nullptr, szExe, 2048);
    // 20261124 ZJH 按 Windows 命令行规则加引号：引号前的反斜杠加倍、引号转义（D:\data\ 这样结尾的反斜杠不能吃掉后面的引号）
    const auto quote = [](const QString& strArg) {
        QString strOut = QStringLiteral("\"");
        int nSlashes = 0;  // 20261124 ZJH 连着几个反斜杠
        for (const QChar ch : strArg) {
            if (ch == QLatin1Char('\\')) {
                ++nSlashes;
                continue;
            }
            if (ch == QLatin1Char('"')) {
                strOut += QString(nSlashes * 2 + 1, QLatin1Char('\\')) + QLatin1Char('"');
            } else {
                strOut += QString(nSlashes, QLatin1Char('\\')) + ch;
            }
            nSlashes = 0;
        }
        strOut += QString(nSlashes * 2, QLatin1Char('\\')) + QLatin1Char('"');
        return strOut;
    };
    QStringList listParts{quote(QString::fromWCharArray(szExe))};
    for (const QString& strArg : listArgs) {
        listParts << quote(strArg);
    }
    wcsncpy_s(s_szRestartCmd, listParts.join(QLatin1Char(' ')).toStdWString().c_str(), _TRUNCATE);
    s_nRestartAfterTick = GetTickCount64() + static_cast<unsigned long long>(std::max(0, nMinUptimeSec)) * 1000ULL;
#else
    Q_UNUSED(listArgs);
    Q_UNUSED(nMinUptimeSec);
#endif
}

}  // namespace gw
