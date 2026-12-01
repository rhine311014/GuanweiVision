// 20261119 ZJH gw-cli run：无界面跑一个拍照位 N 拍（docs/02 命令行）
// 打开方案 → 按方案的相机取图 → 跑工具列表 → 每拍一行记录；最后打印汇总（合格数、内存首尾）
#include <QCommandLineParser>
#include <QDir>
#include <atomic>
#include <chrono>
#include <future>

#include "CliCommon.h"
#include "gw/acq/CameraImageSource.h"
#include "gw/core/Image.h"
#include "gw/core/Log.h"
#include "gw/core/Paths.h"
#include "gw/core/ProcessStats.h"
#include "gw/core/ProjectStore.h"
#include "gw/core/RecordWriter.h"
#include "gw/core/StationRunner.h"
#include "gw/tools/Builtin.h"

namespace gw::cli {

namespace {

// 20261119 ZJH 按“位置（从 1 起）或名字”找工位
const Station* pickStation(const Project& project, const QString& strSel) {
    bool bIsNumber = false;
    const int nPos = strSel.toInt(&bIsNumber);
    // 20261119 ZJH 数字：第几个工位
    if (bIsNumber) {
        return nPos >= 1 && nPos <= project.listStations.size() ? &project.listStations[nPos - 1] : nullptr;
    }
    // 20261119 ZJH 名字
    for (const Station& station : project.listStations) {
        if (station.strName == strSel) {
            return &station;
        }
    }
    return nullptr;
}

}  // namespace

// 20261119 ZJH run 子命令
int runRun(const QStringList& listArgs) {
    QCommandLineParser parser;
    parser.addOptions({
        {QStringLiteral("project"), QStringLiteral("方案目录（project.json 所在目录）"), QStringLiteral("目录")},
        {QStringLiteral("shot"), QStringLiteral("<工位>/<拍照号>；工位写第几个（从 1 起）或名字"),
         QStringLiteral("工位/拍照号")},
        {QStringLiteral("count"), QStringLiteral("拍数，缺省 1"), QStringLiteral("n"), QStringLiteral("1")},
        {QStringLiteral("recipe"), QStringLiteral("品种号，缺省用方案当前品种"), QStringLiteral("n")},
        {QStringLiteral("data"), QStringLiteral("数据根目录（日志、记录），缺省程序所在目录"), QStringLiteral("目录")},
        {QStringLiteral("timeout"), QStringLiteral("整拍检测超时（毫秒），缺省 2000"), QStringLiteral("ms"),
         QStringLiteral("2000")},
        {QStringLiteral("grab-timeout"), QStringLiteral("取图超时（毫秒），缺省按方案里各相机设的"),
         QStringLiteral("ms")},
    });
    // 20261119 ZJH 解析失败
    if (!parser.parse(QStringList{QStringLiteral("gw-cli run")} + listArgs)) {
        printErr(parser.errorText());
        return s_nExitUsage;
    }
    // 20261119 ZJH 必填项
    if (!parser.isSet(QStringLiteral("project")) || !parser.isSet(QStringLiteral("shot"))) {
        printErr(QStringLiteral("run 需要 --project 和 --shot"));
        printOut(parser.helpText());
        return s_nExitUsage;
    }
    bool bOk1 = false, bOk2 = false, bOk3 = false;
    const int nCount = parser.value(QStringLiteral("count")).toInt(&bOk1);
    const int nTimeoutMs = parser.value(QStringLiteral("timeout")).toInt(&bOk2);
    // 20261123 ZJH 没给 --grab-timeout：0 = 按方案里相机设的
    const bool bGrabSet = parser.isSet(QStringLiteral("grab-timeout"));
    const int nGrabTimeoutMs = bGrabSet ? parser.value(QStringLiteral("grab-timeout")).toInt(&bOk3) : 0;
    bOk3 = bOk3 || !bGrabSet;
    // 20261119 ZJH 数字参数都要是正整数
    if (!bOk1 || !bOk2 || !bOk3 || nCount < 1 || nTimeoutMs < 1 || (bGrabSet && nGrabTimeoutMs < 1)) {
        printErr(QStringLiteral("--count、--timeout、--grab-timeout 应为正整数"));
        return s_nExitUsage;
    }
    const QStringList listShot = parser.value(QStringLiteral("shot")).split(QLatin1Char('/'));
    bool bShotNoOk = false;
    const int nShotNo = listShot.size() == 2 ? listShot[1].toInt(&bShotNoOk) : 0;
    // 20261119 ZJH --shot 格式不对
    if (!bShotNoOk || nShotNo < 1) {
        printErr(QStringLiteral("--shot 应写成 <工位>/<拍照号>，拍照号从 1 起"));
        return s_nExitUsage;
    }

    // 20261119 ZJH 日志写到 <数据根>/logs/gw-cli_YYYYMMDD.log
    const QString strDataRoot =
        parser.isSet(QStringLiteral("data")) ? parser.value(QStringLiteral("data")) : defaultDataRoot();
    LogConfig cfgLog;
    cfgLog.strDir = logsDir(strDataRoot);
    cfgLog.strFilePrefix = QStringLiteral("gw-cli");
    cfgLog.bConsole = false;
    cfgLog.eMinLevel = QtInfoMsg;
    installLogHandler(cfgLog);

    // 20261119 ZJH 打开方案（只读，不改文件）
    // 20261129 ZJH 真按只读打开：不占锁、不补完保存日志、不删临时文件，观微正开着同一个方案时也不碰它的文件
    ProjectStore store(parser.value(QStringLiteral("project")), StoreMode::ReadOnly);
    const OpenResult opened = store.open();
    if (!opened.bOk) {
        printErr(opened.strErr);
        return s_nExitFail;
    }
    for (const QString& strWarn : opened.listWarnings) {
        printErr(QStringLiteral("报警：") + strWarn);
    }
    const Document& doc = opened.doc;
    const Station* pStation = pickStation(doc.project, listShot[0]);
    // 20261119 ZJH 工位不存在
    if (!pStation) {
        printErr(QStringLiteral("没有工位 %1").arg(listShot[0]));
        return s_nExitUsage;
    }
    // 20261119 ZJH 拍照号不存在
    if (!findShotByNo(doc.project, pStation->nId, nShotNo)) {
        printErr(QStringLiteral("%1 没有拍照号 %2").arg(pStation->strName).arg(nShotNo));
        return s_nExitUsage;
    }
    // 20261119 ZJH 品种：命令行指定的，否则方案当前的，再否则最小号
    int nRecipeNo = store.readState().nCurrentRecipeNo;
    if (parser.isSet(QStringLiteral("recipe"))) {
        nRecipeNo = parser.value(QStringLiteral("recipe")).toInt();
    }
    if (!doc.mapRecipes.contains(nRecipeNo)) {
        // 20261119 ZJH 命令行指定了不存在的品种：报错
        if (parser.isSet(QStringLiteral("recipe"))) {
            printErr(QStringLiteral("没有品种 %1").arg(nRecipeNo));
            return s_nExitUsage;
        }
        nRecipeNo = doc.mapRecipes.isEmpty() ? 0 : doc.mapRecipes.firstKey();
    }

    // 20261119 ZJH 工具、相机、记录、运行器
    ToolRegistry registry;
    QString strErr;
    if (!registerBuiltinTools(registry, strErr)) {
        printErr(strErr);
        return s_nExitFail;
    }
    CameraImageSource source;
    if (!source.open(doc.project, strErr)) {
        printErr(strErr);
        return s_nExitFail;
    }
    RecordWriter writer(recordsDir(strDataRoot));
    std::atomic<int> nAlarms{0};  // 20261119 ZJH 报警条数
    writer.setAlarmCallback([&](const QString& strAlarm) {
        ++nAlarms;
        printErr(QStringLiteral("报警：") + strAlarm);
    });
    RunnerOptions options;
    options.nShotTimeoutMs = nTimeoutMs;
    options.nGrabTimeoutMs = nGrabTimeoutMs;
    StationRunner runner(registry, source, pStation->nId, options);
    // 20261128 ZJH 和真软件开始生产一样先预热（深度学习载模型、空跑一次），第一拍不因此超时；预热失败就不跑
    {
        auto pPromise = std::make_shared<std::promise<QString>>();  // 20261128 ZJH 预热结果：空 = 成功，否则原因
        std::future<QString> futWarm = pPromise->get_future();
        if (!runner.warmUp(
                std::make_shared<const Document>(doc), nRecipeNo,
                [pPromise](bool bOk, const QString& strWhy) {
                    pPromise->set_value(bOk ? QString() : (strWhy.isEmpty() ? QStringLiteral("预热失败") : strWhy));
                },
                strErr)) {
            printErr(strErr);
            return s_nExitFail;
        }
        // 20261128 ZJH 预热最多等 120 秒（CPU 上载几个深度学习模型也就几秒）
        if (futWarm.wait_for(std::chrono::seconds(120)) != std::future_status::ready) {
            printErr(QStringLiteral("预热 120 秒没做完"));
            return s_nExitFail;
        }
        const QString strWarmErr = futWarm.get();
        if (!strWarmErr.isEmpty()) {
            printErr(strWarmErr);
            return s_nExitFail;
        }
    }
    runner.setDocument(std::make_shared<const Document>(doc), nRecipeNo);
    std::atomic<int> nOk{0}, nNg{0}, nNone{0},
        nFailed{0};  // 20261119 ZJH 合格、不合格、“—”、没能检（采集失败、超时、参数错）
    runner.setOutputCallback([&](const ShotOutput& output) {
        writer.add(*output.pResult);
        const int nCode = output.pResult->nCode;
        // 20261119 ZJH 分类计数
        if (nCode == shot_code::s_nGrabFailed || nCode == shot_code::s_nTimeout || nCode == shot_code::s_nBadParam) {
            ++nFailed;
        } else if (output.pResult->eVerdict == Verdict::Ok) {
            ++nOk;
        } else if (output.pResult->eVerdict == Verdict::None) {
            ++nNone;
        } else {
            ++nNg;
        }
    });
    runner.setAlarmCallback([&](const QString& strAlarm) {
        ++nAlarms;
        printErr(QStringLiteral("报警：") + strAlarm);
    });

    qCInfo(lcCore).noquote() << "gw-cli run 开始：方案" << QDir::toNativeSeparators(store.dir()) << "工位"
                             << pStation->strName << "拍照号" << nShotNo << "品种" << nRecipeNo << "共" << nCount
                             << "拍";
    // 20261119 ZJH 一拍一拍跑：触发，等它做完（总等待有上限）
    const int nWaitMs =
        nTimeoutMs + (bGrabSet ? nGrabTimeoutMs : maxGrabTimeoutMs(doc.project)) + 5000;  // 20261119 ZJH 单拍最长等待
    // 20261119 ZJH 前 100 拍是热身：堆分配、图片解码缓冲要几百拍才稳定（实测 3 万拍只涨 0.6 MB，不随拍数线性增长），热身后再记首个内存值
    // 20261120 ZJH 首尾各取 100 拍里的最低值：整个进程才 8 MB 左右，一帧图约 0.5 MB，机器忙时取样那一刻正好多一帧在路上，
    // 单点取样会跳 7%（实测）；漏的话最低值也会一起涨，所以比最低值照样查得出泄漏
    const int nWarmup = std::min(nCount, 100);
    const int nWindow = std::max(1, std::min(100, (nCount - nWarmup) / 2));  // 20261120 ZJH 取最低值的窗口拍数
    qint64 nMemFirst = 0;                                                    // 20261120 ZJH 热身后 nWindow 拍里的最低值
    qint64 nMemLast = 0;                                                     // 20261120 ZJH 最后 nWindow 拍里的最低值
    for (int i = 1; i <= nCount; ++i) {
        if (!runner.trigger(nShotNo, strErr)) {
            printErr(strErr);
            return s_nExitFail;
        }
        // 20261119 ZJH 等不到：检测卡死，明确报失败
        if (!runner.waitIdle(nWaitMs)) {
            printErr(QStringLiteral("第 %1 拍 %2 毫秒内没做完").arg(i).arg(nWaitMs));
            return s_nExitFail;
        }
        // 20261120 ZJH 热身后的一段、最后一段：各记最低值
        // 20261122 ZJH 量的是堆上还在用的、除了在途图像以外的字节（见 processHeapInUseBytes）：多一帧在路上、
        // 堆留着一段空的都不算涨；图像本身有没有越积越多另看张数
        if (i >= nWarmup && i < nWarmup + nWindow) {
            const qint64 nNow = processHeapInUseBytes() - Image::liveBytes();
            nMemFirst = nMemFirst == 0 ? nNow : std::min(nMemFirst, nNow);
        }
        if (i > nCount - nWindow) {
            const qint64 nNow = processHeapInUseBytes() - Image::liveBytes();
            nMemLast = nMemLast == 0 ? nNow : std::min(nMemLast, nNow);
        }
    }
    // 20261119 ZJH 记录写完
    if (!writer.flush(10000)) {
        printErr(QStringLiteral("记录 10 秒内没写完"));
    }
    qCInfo(lcCore).noquote() << "gw-cli run 结束：OK" << int(nOk) << "NG" << int(nNg) << "—" << int(nNone) << "没能检"
                             << int(nFailed);
    const double dGrowth = nMemFirst > 0 ? 100.0 * double(nMemLast - nMemFirst) / double(nMemFirst) : 0.0;
    printOut(QStringLiteral("共 %1 拍：OK %2，NG %3，— %4，没能检 %5；报警 %6 条")
                 .arg(nCount)
                 .arg(int(nOk))
                 .arg(int(nNg))
                 .arg(int(nNone))
                 .arg(int(nFailed))
                 .arg(int(nAlarms)));
    printOut(QStringLiteral("记录：写入 %1 行，丢弃 %2 行，失败 %3 行；目录 %4")
                 .arg(writer.written())
                 .arg(writer.dropped())
                 .arg(writer.failed())
                 .arg(QDir::toNativeSeparators(recordsDir(strDataRoot))));
    printOut(QStringLiteral(
                 "堆上在用内存（不算在途图像）：第 %1 拍后（取 %5 拍最低）%2 MB，结束前（取 %5 拍最低）%3 MB，变化 %4%")
                 .arg(nWarmup)
                 .arg(nMemFirst / 1048576.0, 0, 'f', 1)
                 .arg(nMemLast / 1048576.0, 0, 'f', 1)
                 .arg(dGrowth, 0, 'f', 2)
                 .arg(nWindow));
    // 20261122 ZJH 结束时还活着的图像张数：队列、显示槽里的有限几张；越积越多就是图像漏了
    printOut(QStringLiteral("结束时在途图像 %1 张").arg(Image::liveCount()));
    return s_nExitOk;
}

}  // namespace gw::cli
