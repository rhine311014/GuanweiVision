// 20261126 ZJH 上位机接口实现（docs/13）：C 接口 → 内部一个 Host 对象
// 结构照 gw-cli run：ProjectStore 打开方案（只读结构），CameraImageSource 取图，每个工位一个 StationRunner；
// 触发只排队，做完由检测线程把结果（JSON + 图的引用）放进定长队列，上位机自己来取。
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <exception>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "HostUtil.h"
#include "ResultQueue.h"
#include "gw/acq/CameraImageSource.h"
#include "gw/core/BlueFilm.h"
#include "gw/core/Log.h"
#include "gw/core/ModelEdit.h"
#include "gw/core/Paths.h"
#include "gw/core/ProjectStore.h"
#include "gw/core/RecordWriter.h"
#include "gw/core/StationRunner.h"
#include "gw/core/ToolRegistry.h"
#include "gw/tools/Builtin.h"
#include "gw_host.h"

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace gw::host {

namespace {

constexpr int s_nMaxAlarms = 100;    // 20261126 ZJH 报警最多留几条（取走即清）
constexpr int s_nMaxQueue = 256;     // 20261126 ZJH 结果队列最长
constexpr int s_nDefaultQueue = 16;  // 20261126 ZJH 结果队列缺省长度

constexpr int s_nDestroyWaitMs = 10000;  // 20261129 ZJH 销毁时最多等别的线程里的调用回去多久
constexpr int s_nSyncPollMs = 500;       // 20261129 ZJH 后台多久看一次观微存没存过（R1b）
constexpr int s_nSyncBusyMs = 10000;     // 20261129 ZJH 保存日志一直不消失多久就停
constexpr int s_nWarmWaitMs = 60000;     // 20261129 ZJH 按新参数预热最多等多久（同观微）

// 20261126 ZJH QString -> UTF-8 std::string
std::string utf8(const QString& str) {
    const QByteArray ba = str.toUtf8();
    return std::string(ba.constData(), static_cast<std::size_t>(ba.size()));
}

// 20261126 ZJH JSON -> 紧凑 UTF-8
std::string compactJson(const QJsonObject& obj) {
    const QByteArray ba = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    return std::string(ba.constData(), static_cast<std::size_t>(ba.size()));
}

// 20261126 ZJH 数字写成最短能读回的 C 写法（小数点 .）；整数不用科学计数（1000000 不写成 1e+06）
QString numberText(double dValue) {
    if (std::isfinite(dValue) && dValue == std::trunc(dValue) && std::fabs(dValue) < 1e15) {
        return QString::number(static_cast<qlonglong>(dValue));
    }
    return QString::number(dValue, 'g', QLocale::FloatingPointShortest);
}

// 20261126 ZJH 参数值 -> 字符串（读参数用）
QString nodeText(const JsonNode& node) {
    switch (node.kind()) {
        case JsonNode::Kind::Number:
            return node.rawNumber().isEmpty() ? numberText(node.toNumber()) : node.rawNumber();
        case JsonNode::Kind::Bool:
            return node.toBool() ? QStringLiteral("true") : QStringLiteral("false");
        case JsonNode::Kind::String:
            return node.toString();
        case JsonNode::Kind::Null:
            return QStringLiteral("null");
        case JsonNode::Kind::Array:
        case JsonNode::Kind::Object: {
            const QJsonValue value = node.toQJson();
            const QJsonDocument doc =
                value.isArray() ? QJsonDocument(value.toArray()) : QJsonDocument(value.toObject());
            return QString::fromUtf8(doc.toJson(QJsonDocument::Compact));
        }
    }
    return {};
}

// 20261126 ZJH 参数种类的英文名（JSON 里给上位机看）
QString kindName(ParamKind eKind) {
    switch (eKind) {
        case ParamKind::Number:
            return QStringLiteral("number");
        case ParamKind::Integer:
            return QStringLiteral("integer");
        case ParamKind::Bool:
            return QStringLiteral("bool");
        case ParamKind::Choice:
            return QStringLiteral("choice");
        case ParamKind::Text:
            return QStringLiteral("text");
        case ParamKind::Geometry:
            return QStringLiteral("geometry");
        case ParamKind::ToolRef:
            return QStringLiteral("toolRef");
        case ParamKind::ItemRef:
            return QStringLiteral("itemRef");
    }
    return QStringLiteral("unknown");
}

// 20261126 ZJH 经接口能不能改：图上的框、选工具的、选输出项的要在调机画面里改
bool writable(const ParamDecl& decl) {
    return decl.eKind != ParamKind::Geometry && decl.eKind != ParamKind::ToolRef && decl.eKind != ParamKind::ItemRef;
}

// 20261126 ZJH 图形 -> JSON（上位机自己画结果用）
QJsonObject graphicJson(const Graphic& graphic) {
    QJsonObject obj;
    switch (graphic.eKind) {
        case Graphic::Kind::Cross:
            obj.insert(QStringLiteral("kind"), QStringLiteral("cross"));
            obj.insert(QStringLiteral("x"), graphic.pt1.x());
            obj.insert(QStringLiteral("y"), graphic.pt1.y());
            obj.insert(QStringLiteral("size"), graphic.dRadius);
            break;
        case Graphic::Kind::Line:
            obj.insert(QStringLiteral("kind"), QStringLiteral("line"));
            obj.insert(QStringLiteral("x1"), graphic.pt1.x());
            obj.insert(QStringLiteral("y1"), graphic.pt1.y());
            obj.insert(QStringLiteral("x2"), graphic.pt2.x());
            obj.insert(QStringLiteral("y2"), graphic.pt2.y());
            break;
        case Graphic::Kind::Circle:
            obj.insert(QStringLiteral("kind"), QStringLiteral("circle"));
            obj.insert(QStringLiteral("x"), graphic.pt1.x());
            obj.insert(QStringLiteral("y"), graphic.pt1.y());
            obj.insert(QStringLiteral("r"), graphic.dRadius);
            break;
        case Graphic::Kind::Polyline: {
            obj.insert(QStringLiteral("kind"), QStringLiteral("polyline"));
            QJsonArray arrPoints;
            for (const QPointF& pt : graphic.listPoints) {
                arrPoints.append(QJsonArray{pt.x(), pt.y()});
            }
            obj.insert(QStringLiteral("points"), arrPoints);
            break;
        }
        case Graphic::Kind::Text:
            obj.insert(QStringLiteral("kind"), QStringLiteral("text"));
            obj.insert(QStringLiteral("x"), graphic.pt1.x());
            obj.insert(QStringLiteral("y"), graphic.pt1.y());
            obj.insert(QStringLiteral("text"), graphic.strText);
            break;
        case Graphic::Kind::Heatmap: {
            // 20261129 ZJH 异常检测的热力图：宽高、三个角（左上、右上、左下，按像素边）、值（每像素一个字节，base64）
            obj.insert(QStringLiteral("kind"), QStringLiteral("heatmap"));
            obj.insert(QStringLiteral("width"), graphic.nHeatW);
            obj.insert(QStringLiteral("height"), graphic.nHeatH);
            QJsonArray arrCorners;
            for (const QPointF& pt : graphic.listPoints) {
                arrCorners.append(QJsonArray{pt.x(), pt.y()});
            }
            obj.insert(QStringLiteral("corners"), arrCorners);
            obj.insert(QStringLiteral("data"), QString::fromLatin1(graphic.baHeat.toBase64()));
            break;
        }
    }
    obj.insert(QStringLiteral("ok"), graphic.bOk);
    return obj;
}

// 20261126 ZJH 位姿 -> JSON
QJsonObject poseJson(const Pose2D& pose) {
    return QJsonObject{
        {QStringLiteral("x"), pose.dX}, {QStringLiteral("y"), pose.dY}, {QStringLiteral("angle"), pose.dAngleDeg}};
}

// 20261126 ZJH 一件 -> JSON：状态、原因、位姿、各项判定、各工具的数
QJsonObject pieceJson(const PieceResult& piece) {
    QJsonObject obj;
    obj.insert(QStringLiteral("index"), piece.nIndex);
    obj.insert(QStringLiteral("state"), static_cast<int>(piece.eState));  // 20261126 ZJH 0 空、1 OK、2 NG（同记录）
    obj.insert(QStringLiteral("reason"), piece.strReason);
    if (piece.pose) {
        obj.insert(QStringLiteral("pose"), poseJson(*piece.pose));
    }
    if (piece.poseMm) {
        obj.insert(QStringLiteral("poseMm"), poseJson(*piece.poseMm));
    }
    QJsonArray arrItems;  // 20261126 ZJH 判定工具给的逐项判定
    for (const JudgedItem& item : piece.listItems) {
        QJsonObject objItem{{QStringLiteral("tool"), item.nToolId},
                            {QStringLiteral("key"), item.strKey},
                            {QStringLiteral("label"), item.strLabel},
                            {QStringLiteral("unit"), item.strUnit},
                            {QStringLiteral("value"), item.bValid ? QJsonValue(item.dValue) : QJsonValue()},
                            {QStringLiteral("on"), item.bOn},
                            {QStringLiteral("pass"), item.bPass},
                            {QStringLiteral("reason"), item.strReason}};
        // 20261126 ZJH 没定上下限的不给上下限（给 0 会被当成真的限）
        if (item.bHasLimits) {
            objItem.insert(QStringLiteral("lo"), item.dLo);
            objItem.insert(QStringLiteral("hi"), item.dHi);
        }
        arrItems.append(objItem);
    }
    obj.insert(QStringLiteral("items"), arrItems);
    QJsonObject objValues;  // 20261126 ZJH 各工具的数：<工具id>.<项> -> 值（同记录；算不出来为 null）
    QJsonArray arrTools;    // 20261126 ZJH 各工具的状态
    for (const ToolRun& run : piece.listTools) {
        for (const ItemValue& item : run.result.listItems) {
            objValues.insert(QStringLiteral("%1.%2").arg(run.nToolId).arg(item.strKey),
                             item.bValid ? QJsonValue(item.dValue) : QJsonValue());
        }
        QJsonObject objTool{{QStringLiteral("id"), run.nToolId},
                            {QStringLiteral("type"), run.strType},
                            {QStringLiteral("name"), run.strName},
                            {QStringLiteral("status"), run.result.nStatus},
                            {QStringLiteral("reason"), run.result.strReason},
                            {QStringLiteral("ms"), run.result.dMs}};
        if (run.nCameraId > 0) {
            objTool.insert(QStringLiteral("camera"), run.nCameraId);
        }
        arrTools.append(objTool);
    }
    obj.insert(QStringLiteral("values"), objValues);
    obj.insert(QStringLiteral("tools"), arrTools);
    return obj;
}

// 20261126 ZJH 一拍的结果 -> JSON 对象（docs/13 第 5 节）
QJsonObject resultObject(const ShotResult& result, long long nTicket, int nStationNo, const QString& strStation,
                         const QString& strShot) {
    QJsonObject obj = result.toRecordJson();  // 20261126 ZJH 和生产记录同一套字段，再补上位机要的
    obj.insert(QStringLiteral("ticket"), nTicket);
    obj.insert(QStringLiteral("stationNo"), nStationNo);
    obj.insert(QStringLiteral("stationName"), strStation);
    obj.insert(QStringLiteral("shotName"), strShot);
    obj.insert(QStringLiteral("ok"), result.bOk);
    obj.insert(QStringLiteral("multi"), result.bMulti);
    QJsonArray arrPieces;
    for (const PieceResult& piece : result.listPieces) {
        arrPieces.append(pieceJson(piece));
    }
    obj.insert(QStringLiteral("pieces"), arrPieces);
    QJsonArray arrGraphics;
    for (const Graphic& graphic : resultGraphics(result)) {
        arrGraphics.append(graphicJson(graphic));
    }
    obj.insert(QStringLiteral("graphics"), arrGraphics);
    return obj;
}

// 20261126 ZJH 一拍的结果 -> JSON 串
std::string resultJson(const ShotResult& result, long long nTicket, int nStationNo, const QString& strStation,
                       const QString& strShot) {
    return compactJson(resultObject(result, nTicket, nStationNo, strStation, strShot));
}

// 20261126 ZJH 本 DLL 所在目录：Qt 读图插件（imageformats）跟着 DLL 放，不在上位机程序旁边
QString moduleDir() {
#ifdef Q_OS_WIN
    HMODULE hModule = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&gw_host_api_version), &hModule)) {
        return {};
    }
    wchar_t szPath[MAX_PATH * 4] = {};
    const DWORD nLen = GetModuleFileNameW(hModule, szPath, static_cast<DWORD>(std::size(szPath)));
    if (nLen == 0 || nLen >= std::size(szPath)) {
        return {};
    }
    return QFileInfo(QString::fromWCharArray(szPath, static_cast<qsizetype>(nLen))).absolutePath();
#else
    return {};
#endif
}

// 20261126 ZJH 上位机程序里多半没有 Qt：第一次建实例时补一个无界面应用对象（不跑事件循环，进程结束前不删）。
// 返回: 应用对象是不是本库建的（是才装日志处理器；上位机自己用 Qt 时不抢它的日志处理器）
bool ensureQtApp() {
    static std::once_flag s_once;
    static bool s_bOwned = false;
    std::call_once(s_once, [] {
        const QString strDir = moduleDir();
        if (!strDir.isEmpty()) {
            QCoreApplication::addLibraryPath(strDir);
        }
        if (!QCoreApplication::instance()) {
            static int s_nArgc = 1;
            static char s_szName[] = "gw_host";
            static char* s_argv[] = {s_szName, nullptr};
            new QCoreApplication(s_nArgc, s_argv);  // 20261126 ZJH 故意不删：删了以后别的 Qt 对象还在用
            s_bOwned = true;
        }
    });
    return s_bOwned;
}

}  // namespace

// 20261126 ZJH 结果队列里的一项：JSON 加这一拍的图（像素共享，取图时才拷）
struct ResultEntry {
    long long nTicket = 0;
    std::string strJson;
    ShotImages images;
};

// 20261126 ZJH 一个接口实例
class Host {
public:
    explicit Host(QString strDataRoot) : m_strDataRoot(std::move(strDataRoot)), m_queue(s_nDefaultQueue) {
        // 20261129 ZJH 后台看观微存没存过（上位机程序里没有 Qt 事件循环，不能用 QFileSystemWatcher）
        m_threadSync = std::thread([this] { syncLoop(); });
    }
    ~Host() {
        stopSyncThread();
        m_queue.close();
        stop();
    }

    // 20261129 ZJH 一次接口调用进来：实例在销毁就不让进（返回 false，调用方不能再碰这个实例）
    bool enterCall() {
        std::lock_guard<std::mutex> lock(m_mutexCalls);
        if (m_bClosing) {
            return false;
        }
        ++m_nCalls;
        return true;
    }

    // 20261129 ZJH 正在做的接口调用个数（用例用来确认别的线程已经进到调用里了）
    int activeCalls() {
        std::lock_guard<std::mutex> lock(m_mutexCalls);
        return m_nCalls;
    }

    // 20261129 ZJH 一次接口调用回去
    void leaveCall() {
        {
            std::lock_guard<std::mutex> lock(m_mutexCalls);
            --m_nCalls;
        }
        m_cvCalls.notify_all();
    }

    // 20261129 ZJH 开始销毁：不再让新调用进来，叫醒等结果的，等正在做的调用都回去（最多 nWaitMs）
    // 返回: 都回去了 true（可以释放）；到时还有没回去的 false（不能释放，否则它们会用已释放的内存）
    bool beginDestroy(int nWaitMs) {
        {
            std::lock_guard<std::mutex> lock(m_mutexCalls);
            m_bClosing = true;
        }
        stopSyncThread();  // 20261129 ZJH 后台跟随先停（它正在换品种时等它换完）
        m_queue.close();
        std::unique_lock<std::mutex> lock(m_mutexCalls);
        return m_cvCalls.wait_for(lock, std::chrono::milliseconds(nWaitMs), [this] { return m_nCalls == 0; });
    }

    // 20261126 ZJH 登记工具（建实例时做一次）
    bool init(QString& strErr) { return registerBuiltinTools(m_registry, strErr); }

    // 20261126 ZJH 记失败原因并返回码
    int fail(int nCode, const QString& strWhy) {
        std::lock_guard<std::mutex> lock(m_mutexError);
        m_strLastError = utf8(strWhy);
        qCWarning(lcCore).noquote() << "上位机接口：" << strWhy;
        return nCode;
    }

    int lastError(char* pBuf, int nBufBytes, int* pNeeded) {
        std::string strCopy;
        {
            std::lock_guard<std::mutex> lock(m_mutexError);
            strCopy = m_strLastError;
        }
        return copyText(strCopy, pBuf, nBufBytes, pNeeded);
    }

    // 20261126 ZJH 报警：任何线程里都可能调
    void alarm(const QString& strText) {
        qCWarning(lcCore).noquote() << "上位机接口报警：" << strText;
        std::lock_guard<std::mutex> lock(m_mutexAlarms);
        m_dequeAlarms.push_back({QDateTime::currentDateTime(), strText});
        while (static_cast<int>(m_dequeAlarms.size()) > s_nMaxAlarms) {
            m_dequeAlarms.pop_front();
        }
    }

    int takeAlarms(char* pBuf, int nBufBytes, int* pNeeded) {
        std::lock_guard<std::mutex> lock(m_mutexAlarms);
        QJsonArray arr;
        for (const auto& [dtTime, strText] : m_dequeAlarms) {
            arr.append(QJsonObject{{QStringLiteral("time"), dtTime.toString(Qt::ISODateWithMs)},
                                   {QStringLiteral("text"), strText}});
        }
        const QByteArray ba = QJsonDocument(arr).toJson(QJsonDocument::Compact);
        const int nRet =
            copyText(std::string(ba.constData(), static_cast<std::size_t>(ba.size())), pBuf, nBufBytes, pNeeded);
        if (nRet == GW_HOST_OK) {
            m_dequeAlarms.clear();  // 20261126 ZJH 给出去了才清
        }
        return bufferResult(nRet, static_cast<std::size_t>(ba.size()) + 1, QStringLiteral("报警"));
    }

    // ------------------------------------------------------------ 方案、品种

    int openProject(const QString& strDir) {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_bRunning) {
            return fail(GW_HOST_ERR_STATE, QStringLiteral("生产中不能换方案，先停止"));
        }
        auto pStore = std::make_unique<ProjectStore>(strDir);
        // 20261129 ZJH 和观微同时开着（待确认 R1）：保存记录里记成“上位机接口”；观微调机时不存
        pStore->setWriterName(QStringLiteral("上位机接口"));
        pStore->setRefuseWhileTuning(true);
        // 20261129 ZJH 打开前先记下保存记录：打开的这一会儿观微存了，后面对得上摘要就能看出来
        const QByteArray baStamp = pStore->saveRecordStamp();
        OpenResult opened = pStore->open();
        if (!opened.bOk) {
            return fail(GW_HOST_ERR_FAIL, QStringLiteral("方案打不开：%1").arg(opened.strErr));
        }
        for (const QString& strWarn : opened.listWarnings) {
            alarm(strWarn);
        }
        // 20261126 ZJH 品种：state.json 记的，没有或已删了用最小号（同 gw-cli、界面）
        int nRecipeNo = pStore->readState().nCurrentRecipeNo;
        if (!opened.doc.mapRecipes.contains(nRecipeNo)) {
            nRecipeNo = opened.doc.mapRecipes.isEmpty() ? 0 : opened.doc.mapRecipes.firstKey();
        }
        m_pStore = std::move(pStore);
        m_pDoc = std::make_shared<const Document>(std::move(opened.doc));
        m_nRecipeNo = nRecipeNo;
        m_baSeenStamp = baStamp;
        m_strHalt.clear();  // 20261129 ZJH 重新打开 = 复位
        m_bBusySince = false;
        clearWafers();  // 20261126 ZJH 片是按拍照位 id 记的，换了方案不能留
        qCInfo(lcCore).noquote() << "上位机接口打开方案" << QDir::toNativeSeparators(m_pStore->dir()) << "品种"
                                 << m_nRecipeNo;
        return GW_HOST_OK;
    }

    int layout(char* pBuf, int nBufBytes, int* pNeeded) {
        std::string strJson;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (!m_pDoc) {
                return fail(GW_HOST_ERR_STATE, QStringLiteral("还没打开方案"));
            }
            syncLocked();  // 20261129 ZJH 先跟上观微的改动
            const Project& project = m_pDoc->project;
            QJsonArray arrCameras;
            for (const Camera& camera : project.listCameras) {
                arrCameras.append(QJsonObject{{QStringLiteral("id"), camera.nId},
                                              {QStringLiteral("name"), camera.strName},
                                              {QStringLiteral("kind"), camera.strKind}});
            }
            QJsonArray arrStations;
            for (qsizetype i = 0; i < project.listStations.size(); ++i) {
                const Station& station = project.listStations[i];
                QJsonArray arrShots;
                for (const Shot& shot : station.listShots) {
                    QJsonArray arrTools;
                    for (const ToolEntry& tool : shot.listTools) {
                        arrTools.append(QJsonObject{{QStringLiteral("id"), tool.nId},
                                                    {QStringLiteral("type"), tool.strType},
                                                    {QStringLiteral("name"), tool.strName}});
                    }
                    QJsonArray arrCameraIds;
                    for (int nCameraId : shot.acquire.listCameraIds) {
                        arrCameraIds.append(nCameraId);
                    }
                    arrShots.append(QJsonObject{{QStringLiteral("no"), shot.nNo},
                                                {QStringLiteral("name"), shot.strName},
                                                {QStringLiteral("acquire"), shot.acquire.strMode},
                                                {QStringLiteral("pieces"), shot.strPieces},
                                                {QStringLiteral("cameras"), arrCameraIds},
                                                {QStringLiteral("tools"), arrTools}});
                }
                arrStations.append(QJsonObject{{QStringLiteral("no"), static_cast<int>(i + 1)},
                                               {QStringLiteral("name"), station.strName},
                                               {QStringLiteral("shots"), arrShots}});
            }
            QJsonArray arrRecipes;
            for (const Recipe& recipe : m_pDoc->mapRecipes) {
                arrRecipes.append(
                    QJsonObject{{QStringLiteral("no"), recipe.nNo}, {QStringLiteral("name"), recipe.strName}});
            }
            strJson = compactJson(QJsonObject{{QStringLiteral("project"), project.strName},
                                              {QStringLiteral("dir"), QDir::toNativeSeparators(m_pStore->dir())},
                                              {QStringLiteral("cameras"), arrCameras},
                                              {QStringLiteral("stations"), arrStations},
                                              {QStringLiteral("recipes"), arrRecipes},
                                              {QStringLiteral("currentRecipe"), m_nRecipeNo},
                                              {QStringLiteral("running"), m_bRunning}});
        }
        return bufferResult(copyText(strJson, pBuf, nBufBytes, pNeeded), strJson.size() + 1,
                            QStringLiteral("方案结构"));
    }

    int setRecipe(int nRecipeNo) {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_pDoc) {
            return fail(GW_HOST_ERR_STATE, QStringLiteral("还没打开方案"));
        }
        if (const int nRet = syncAndCheckHalt(); nRet != GW_HOST_OK) {
            return nRet;
        }
        if (!m_pDoc->mapRecipes.contains(nRecipeNo)) {
            return fail(GW_HOST_ERR_PARAM, QStringLiteral("没有品种 %1").arg(nRecipeNo));
        }
        QString strErr;
        // 20261126 ZJH 记进 state.json；写不下不换（磁盘上和正在用的要对得上）
        if (!m_pStore->writeState(ProjectState{nRecipeNo}, strErr)) {
            return fail(GW_HOST_ERR_FAIL, QStringLiteral("换品种时写不了 state.json：%1").arg(strErr));
        }
        m_nRecipeNo = nRecipeNo;
        clearWafers();  // 20261126 ZJH 换品种：阵列尺寸变了，正在拍角的片不算了（docs/09 第 5 节）
        for (auto& [nStationId, pRunner] : m_mapRunners) {
            pRunner->setDocument(m_pDoc, m_nRecipeNo);  // 20261126 ZJH 下一拍起生效
        }
        qCInfo(lcCore).noquote() << "上位机接口换品种" << nRecipeNo;
        return GW_HOST_OK;
    }

    int currentRecipe(int* pRecipeNo) {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_pDoc) {
            return fail(GW_HOST_ERR_STATE, QStringLiteral("还没打开方案"));
        }
        syncLocked();  // 20261129 ZJH 观微换了品种这边跟着换（R1e）
        *pRecipeNo = m_nRecipeNo;
        return GW_HOST_OK;
    }

    // ------------------------------------------------------------ 生产

    int start() {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_pDoc) {
            return fail(GW_HOST_ERR_STATE, QStringLiteral("还没打开方案"));
        }
        if (const int nRet = syncAndCheckHalt(); nRet != GW_HOST_OK) {
            return nRet;
        }
        if (m_bRunning) {
            return GW_HOST_OK;
        }
        if (m_pDoc->mapRecipes.isEmpty()) {
            return fail(GW_HOST_ERR_FAIL, QStringLiteral("方案里没有品种，不能启动"));
        }
        // 20261126 ZJH 每个拍照位都要有判定（没有判定结果是“—”，不能生产；同界面）
        for (const Station& station : m_pDoc->project.listStations) {
            for (const Shot& shot : station.listShots) {
                // 20261126 ZJH 阵列（拍角）不判好坏、不要判定；要做过九点标定、品种里填好阵列（同界面）
                if (shot.strPieces == QStringLiteral("array")) {
                    const Camera* pCamera = shot.acquire.listCameraIds.size() == 1
                                                ? findCamera(m_pDoc->project, shot.acquire.listCameraIds.first())
                                                : nullptr;
                    if (!pCamera || !pCamera->calib.isValid()) {
                        return fail(GW_HOST_ERR_FAIL,
                                    QStringLiteral("%1 %2 是阵列（拍角），要用一台做过九点标定的相机，不能启动"
                                                   "（九点标定在观微界面里由 PLC 触发）")
                                        .arg(station.strName, shot.strName));
                    }
                    if (!m_pDoc->mapRecipes.value(m_nRecipeNo).mapArrays.value(shot.nId).isSet()) {
                        return fail(GW_HOST_ERR_FAIL,
                                    QStringLiteral("%1 %2 是阵列（拍角），品种里行数、列数、间距还没填好，不能启动")
                                        .arg(station.strName, shot.strName));
                    }
                    continue;
                }
                bool bJudge = false;
                for (const ToolEntry& tool : shot.listTools) {
                    bJudge = bJudge || tool.strType == QStringLiteral("judge");
                }
                if (!bJudge) {
                    return fail(GW_HOST_ERR_FAIL, QStringLiteral("%1 %2 没有「判定」，结果只能是“—”，不能启动")
                                                      .arg(station.strName, shot.strName));
                }
            }
        }
        QString strErr;
        auto pCameras = std::make_unique<CameraImageSource>();
        pCameras->setAlarmCallback([this](const QString& strAlarm) { alarm(strAlarm); });
        pCameras->setDisconnectCallback(
            [this](const QString& strWhy) { alarm(QStringLiteral("相机掉线：%1").arg(strWhy)); });
        if (!pCameras->open(m_pDoc->project, strErr)) {
            return fail(GW_HOST_ERR_FAIL, QStringLiteral("相机打不开，不能启动：%1").arg(strErr));
        }
        // 20261126 ZJH 硬触发的相机切到等 IO
        if (!pCameras->setProduction(true, strErr)) {
            QString strIgnored;
            pCameras->setProduction(false, strIgnored);
            return fail(GW_HOST_ERR_FAIL, QStringLiteral("相机切到生产失败，不能启动：%1").arg(strErr));
        }
        m_pCameras = std::move(pCameras);
        m_pRecords = std::make_unique<RecordWriter>(recordsDir(m_strDataRoot));
        m_pRecords->setAlarmCallback([this](const QString& strAlarm) { alarm(strAlarm); });
        RecordWriter* pRecords = m_pRecords.get();
        for (const Station& station : m_pDoc->project.listStations) {
            auto pRunner = std::make_unique<StationRunner>(m_registry, *m_pCameras, station.nId);
            pRunner->setDocument(m_pDoc, m_nRecipeNo);
            pRunner->setOutputCallback([pRecords](const ShotOutput& output) { pRecords->add(*output.pResult); });
            pRunner->setAlarmCallback([this](const QString& strAlarm) { alarm(strAlarm); });
            m_mapRunners[station.nId] = std::move(pRunner);
        }
        m_bRunning = true;
        qCInfo(lcCore).noquote() << "上位机接口开始生产";
        return GW_HOST_OK;
    }

    int stop() {
        std::lock_guard<std::mutex> lock(m_mutex);
        stopLocked();
        return GW_HOST_OK;
    }

    // 20261129 ZJH 停生产（拿着 m_mutex 调）
    void stopLocked() {
        // 20261126 ZJH 先拆运行器：排着没做的拍各回一个“停止时还没做”（运行器析构时给空结果）
        m_mapRunners.clear();
        if (m_pRecords) {
            m_pRecords->flush(3000);
            m_pRecords.reset();
        }
        if (m_pCameras) {
            QString strErr;
            if (!m_pCameras->setProduction(false, strErr)) {
                alarm(strErr);
            }
            m_pCameras.reset();  // 20261126 ZJH 关相机：停了以后界面可以用这台相机
        }
        if (m_bRunning) {
            qCInfo(lcCore).noquote() << "上位机接口停止生产";
        }
        m_bRunning = false;
    }

    int isRunning(int* pRunning) {
        std::lock_guard<std::mutex> lock(m_mutex);
        *pRunning = m_bRunning ? 1 : 0;
        return GW_HOST_OK;
    }

    int trigger(int nStationNo, int nShotNo, long long* pTicket) {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_pDoc) {
            return fail(GW_HOST_ERR_STATE, QStringLiteral("还没打开方案"));
        }
        if (const int nRet = syncAndCheckHalt(); nRet != GW_HOST_OK) {
            return nRet;  // 20261129 ZJH 观微改了、这边换不上停了：回失败，不拿旧参数做
        }
        if (!m_bRunning) {
            return fail(GW_HOST_ERR_STATE, QStringLiteral("还没开始生产，先调 gw_host_start"));
        }
        const Project& project = m_pDoc->project;
        if (nStationNo < 1 || nStationNo > static_cast<int>(project.listStations.size())) {
            return fail(GW_HOST_ERR_PARAM, QStringLiteral("没有第 %1 个工位（方案里有 %2 个，从 1 起）")
                                               .arg(nStationNo)
                                               .arg(static_cast<int>(project.listStations.size())));
        }
        const Station& station = project.listStations[nStationNo - 1];
        const Shot* pShot = findShotByNo(project, station.nId, nShotNo);
        if (nShotNo < 1 || !pShot) {
            return fail(GW_HOST_ERR_PARAM, QStringLiteral("%1 没有拍照号 %2").arg(station.strName).arg(nShotNo));
        }
        // 20261126 ZJH 连拍要连拍开始、连拍结束两条指令，这一版接口没做
        if (pShot->acquire.strMode == QStringLiteral("burst")) {
            return fail(
                GW_HOST_ERR_PARAM,
                QStringLiteral("%1 %2 是连拍，接口库这一版还不能触发连拍").arg(station.strName, pShot->strName));
        }
        const auto it = m_mapRunners.find(station.nId);
        if (it == m_mapRunners.end()) {
            return fail(GW_HOST_ERR_FAIL, QStringLiteral("%1 没有检测线程").arg(station.strName));
        }
        const long long nTicket = m_nTicket + 1;
        const QString strStation = station.strName;
        const QString strShot = pShot->strName;
        // 20261126 ZJH 做完（或停止时还没做）都放一个结果：不能不回
        auto fnDone = [this, nTicket, nStationNo, nShotNo, strStation, strShot](const ShotOutput* pOutput) {
            ResultEntry entry;
            entry.nTicket = nTicket;
            if (pOutput && pOutput->pResult) {
                entry.strJson = resultJson(*pOutput->pResult, nTicket, nStationNo, strStation, strShot);
                entry.images = pOutput->images;
            } else {
                entry.strJson =
                    compactJson(QJsonObject{{QStringLiteral("ticket"), nTicket},
                                            {QStringLiteral("stationNo"), nStationNo},
                                            {QStringLiteral("stationName"), strStation},
                                            {QStringLiteral("shotNo"), nShotNo},
                                            {QStringLiteral("shotName"), strShot},
                                            {QStringLiteral("result"), QStringLiteral("NG")},
                                            {QStringLiteral("ok"), false},
                                            {QStringLiteral("code"), shot_code::s_nGrabFailed},
                                            {QStringLiteral("reason"), QStringLiteral("停止时这一拍还没做")},
                                            {QStringLiteral("pieces"), QJsonArray()},
                                            {QStringLiteral("graphics"), QJsonArray()}});
            }
            if (m_queue.push(std::move(entry)) > 0 && !m_bDropAlarmed.exchange(true)) {
                alarm(QStringLiteral("上位机取结果太慢，结果队列满了，丢了最旧的结果（队列长 %1）")
                          .arg(m_queue.capacity()));
            }
        };
        QString strErr;
        if (!it->second->trigger(nShotNo, strErr, fnDone)) {
            return fail(GW_HOST_ERR_FAIL, strErr);
        }
        m_nTicket = nTicket;
        if (pTicket) {
            *pTicket = nTicket;
        }
        return GW_HOST_OK;
    }

    // ------------------------------------------------------------ 蓝膜：拍角、整片阵列表（docs/09）

    // 20261126 ZJH 查工位号、拍照号，要是阵列（拍角）拍照位；拿着 m_mutex 调。不对返回 false（原因已记）
    bool arrayShot(int nStationNo, int nShotNo, const Station*& pStationOut, const Shot*& pShotOut, int& nCodeOut) {
        if (!m_pDoc) {
            nCodeOut = fail(GW_HOST_ERR_STATE, QStringLiteral("还没打开方案"));
            return false;
        }
        const Project& project = m_pDoc->project;
        if (nStationNo < 1 || nStationNo > static_cast<int>(project.listStations.size())) {
            nCodeOut = fail(GW_HOST_ERR_PARAM, QStringLiteral("没有第 %1 个工位（方案里有 %2 个，从 1 起）")
                                                   .arg(nStationNo)
                                                   .arg(static_cast<int>(project.listStations.size())));
            return false;
        }
        pStationOut = &project.listStations[nStationNo - 1];
        pShotOut = nShotNo >= 1 ? findShotByNo(project, pStationOut->nId, nShotNo) : nullptr;
        if (!pShotOut) {
            nCodeOut =
                fail(GW_HOST_ERR_PARAM, QStringLiteral("%1 没有拍照号 %2").arg(pStationOut->strName).arg(nShotNo));
            return false;
        }
        if (pShotOut->strPieces != QStringLiteral("array")) {
            nCodeOut =
                fail(GW_HOST_ERR_PARAM,
                     QStringLiteral("%1 %2 不是阵列（拍角）拍照位").arg(pStationOut->strName, pShotOut->strName));
            return false;
        }
        return true;
    }

    void clearWafers() {
        std::lock_guard<std::mutex> lock(m_mutexWafers);
        m_mapWafers.clear();
        m_mapWaferGen.clear();  // 20261129 ZJH 在路上的角结果都对不上了（没有代号 = 0，和排队时记的不一样）
    }

    int arrayCorner(int nStationNo, int nShotNo, int nCorner, double dAxisX, double dAxisY, const QString& strWaferId,
                    long long* pTicket) {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_pDoc) {
            if (const int nRet = syncAndCheckHalt(); nRet != GW_HOST_OK) {
                return nRet;
            }
        }
        const Station* pStation = nullptr;
        const Shot* pShot = nullptr;
        int nCode = GW_HOST_OK;
        if (!arrayShot(nStationNo, nShotNo, pStation, pShot, nCode)) {
            return nCode;
        }
        if (!m_bRunning) {
            return fail(GW_HOST_ERR_STATE, QStringLiteral("还没开始生产，先调 gw_host_start"));
        }
        const ArrayRecipe recipe = m_pDoc->mapRecipes.value(m_nRecipeNo).mapArrays.value(pShot->nId);
        const Camera* pCamera = pShot->acquire.listCameraIds.isEmpty()
                                    ? nullptr
                                    : findCamera(m_pDoc->project, pShot->acquire.listCameraIds.first());
        // 20261126 ZJH 开始生产时查过，这里防一手（生产中换了品种）
        if (!recipe.isSet() || !pCamera || !pCamera->calib.isValid()) {
            return fail(
                GW_HOST_ERR_FAIL,
                QStringLiteral("%1 %2：品种里阵列没填好，或者相机没做九点标定").arg(pStation->strName, pShot->strName));
        }
        if (!std::isfinite(dAxisX) || !std::isfinite(dAxisY)) {
            return fail(GW_HOST_ERR_PARAM, QStringLiteral("轴位不是数"));
        }
        // 20261126 ZJH 角号 1 ~ 4，且是这个阵列要拍的角（只有 1 行不拍角 3、没开核对不拍角 4）
        if (!bluefilm::cornersNeeded(recipe, pShot->array).contains(nCorner)) {
            return fail(GW_HOST_ERR_PARAM,
                        QStringLiteral("%1 %2 的阵列不拍角 %3").arg(pStation->strName, pShot->strName).arg(nCorner));
        }
        const auto it = m_mapRunners.find(pStation->nId);
        if (it == m_mapRunners.end()) {
            return fail(GW_HOST_ERR_FAIL, QStringLiteral("%1 没有检测线程").arg(pStation->strName));
        }
        const QDateTime dtNow = QDateTime::currentDateTime();
        const int nShotId = pShot->nId;
        bluefilm::Wafer waferBefore;  // 20261126 ZJH 这次调用之前的那一片：没排进时放回去
        quint64 nGenBefore = 0;       // 20261129 ZJH 之前那一片的代号：没排进时放回去
        quint64 nGen = 0;             // 20261129 ZJH 这一角属于哪一片（代号），结果回来时核对
        QString strWaferOf;           // 20261129 ZJH 这一角属于的片号（对不上时报给上位机）
        {
            std::lock_guard<std::mutex> lockWafers(m_mutexWafers);
            bluefilm::Wafer& wafer = m_mapWafers[nShotId];
            waferBefore = wafer;
            nGenBefore = m_mapWaferGen[nShotId];
            if (nCorner == 1) {
                // 20261126 ZJH 角 1 = 新的一片；20261129 ZJH 换一个新代号，上一片还在路上的角结果回来时对不上就不算
                wafer.begin(strWaferId.trimmed().isEmpty() ? bluefilm::waferIdFromTime(dtNow) : strWaferId.trimmed(),
                            dtNow, m_nRecipeNo, recipe, pShot->array);
                m_mapWaferGen[nShotId] = ++m_nWaferGen;
            } else if (!wafer.started() || wafer.ready()) {
                return fail(GW_HOST_ERR_STATE, wafer.ready() ? QStringLiteral("这一片的阵列已经定好了，要重拍从角 1 起")
                                                             : QStringLiteral("要先拍角 1"));
            }
            nGen = m_mapWaferGen[nShotId];
            strWaferOf = wafer.id();
        }
        const long long nTicket = m_nTicket + 1;
        const QString strStation = pStation->strName;
        const QString strShot = pShot->strName;
        const Camera camera = *pCamera;
        const QPointF ptAxis(dAxisX, dAxisY);
        const int nMaxFind = pShot->array.nMaxFind;  // 20261126 ZJH 找到的到了这个上限就不认（可能没找全）
        // 20261126 ZJH 做完（或停止时还没做）都放一个结果；"array" 里说这个角找没找到、阵列定好没有
        auto fnDone = [this, nTicket, nStationNo, nShotNo, nShotId, nCorner, strStation, strShot, camera, ptAxis,
                       nMaxFind, nGen, strWaferOf](const ShotOutput* pOutput) {
            ResultEntry entry;
            entry.nTicket = nTicket;
            QJsonObject obj;
            QJsonObject objArray{{QStringLiteral("corner"), nCorner}, {QStringLiteral("ready"), false}};
            // 20261129 ZJH 排队时记的片代号和现在的对不上：拍的这一会儿已经从角 1 开始了新的一片（或片被清掉了），
            // 这一角是上一片的，不能记到新的一片上
            bool bSameWafer = false;
            {
                std::lock_guard<std::mutex> lockWafers(m_mutexWafers);
                const auto itGen = m_mapWaferGen.find(nShotId);
                bSameWafer = itGen != m_mapWaferGen.end() && itGen->second == nGen;
            }
            if (pOutput && pOutput->pResult && !bSameWafer) {
                const ShotResult& result = *pOutput->pResult;
                obj = resultObject(result, nTicket, nStationNo, strStation, strShot);
                entry.images = pOutput->images;
                objArray.insert(QStringLiteral("found"), static_cast<int>(result.listArrayDice.size()));
                objArray.insert(QStringLiteral("code"), shot_code::s_nBadParam);
                const QString strWhy =
                    QStringLiteral("这一角是片 %1 的，拍的这一会儿已经换了一片（重拍了角 1 或换了品种），不算");
                objArray.insert(QStringLiteral("reason"), strWhy.arg(strWaferOf));
            } else if (pOutput && pOutput->pResult) {
                const ShotResult& result = *pOutput->pResult;
                obj = resultObject(result, nTicket, nStationNo, strStation, strShot);
                entry.images = pOutput->images;
                objArray.insert(QStringLiteral("found"), static_cast<int>(result.listArrayDice.size()));
                if (result.nCode < 0 || !result.bArray) {
                    // 20261126 ZJH 没检成（没训练、超时、没图）：码照执行器的
                    objArray.insert(QStringLiteral("code"), result.nCode < 0 ? result.nCode : shot_code::s_nCalcFailed);
                    objArray.insert(QStringLiteral("reason"), result.strReason);
                } else {
                    std::lock_guard<std::mutex> lockWafers(m_mutexWafers);
                    bluefilm::Wafer& wafer = m_mapWafers[nShotId];
                    const auto itGen = m_mapWaferGen.find(nShotId);
                    // 20261129 ZJH 拿着锁再核一次代号
                    const bool bStillSame = itGen != m_mapWaferGen.end() && itGen->second == nGen;
                    const bluefilm::CornerPick pick =
                        bluefilm::pickCornerDie(result.listArrayDice, result.nImageWidth, result.nImageHeight, camera,
                                                wafer.recipe(), nCorner, ptAxis, nMaxFind);
                    if (!bStillSame || !wafer.started() || wafer.ready()) {
                        // 20261126 ZJH 拍的这一会儿片被清掉了（换品种、换方案）
                        objArray.insert(QStringLiteral("code"), shot_code::s_nBadParam);
                        objArray.insert(QStringLiteral("reason"), QStringLiteral("这一片已经不在了，从角 1 重拍"));
                    } else if (pick.eStatus != bluefilm::CornerStatus::Ok) {
                        objArray.insert(QStringLiteral("code"), pick.eStatus == bluefilm::CornerStatus::BadImage
                                                                    ? shot_code::s_nCalcFailed
                                                                    : shot_code::s_nLocateFailed);
                        objArray.insert(QStringLiteral("reason"), pick.strWhy);
                    } else {
                        wafer.setCorner(nCorner, pick.ptNozzle, pick.ptLocalPitch);
                        objArray.insert(QStringLiteral("x"), pick.ptNozzle.x());
                        objArray.insert(QStringLiteral("y"), pick.ptNozzle.y());
                        objArray.insert(QStringLiteral("code"), shot_code::s_nOk);
                        objArray.insert(QStringLiteral("reason"), QString());
                        // 20261126 ZJH 该拍的角拍全了：三点定阵列、核对
                        if (wafer.cornersComplete()) {
                            const bluefilm::ArraySolve solve = wafer.finalize();
                            objArray.insert(QStringLiteral("ready"), solve.bOk);
                            if (!solve.bOk) {
                                objArray.insert(QStringLiteral("code"), shot_code::s_nCalcFailed);
                                objArray.insert(QStringLiteral("reason"), solve.strWhy);
                                alarm(QStringLiteral("%1 %2 片 %3 的阵列核对没过：%4")
                                          .arg(strStation, strShot, wafer.id(), solve.strWhy));
                            }
                        }
                    }
                }
            } else {
                obj = QJsonObject{{QStringLiteral("ticket"), nTicket},
                                  {QStringLiteral("stationNo"), nStationNo},
                                  {QStringLiteral("stationName"), strStation},
                                  {QStringLiteral("shotNo"), nShotNo},
                                  {QStringLiteral("shotName"), strShot},
                                  {QStringLiteral("result"), QStringLiteral("NG")},
                                  {QStringLiteral("ok"), false},
                                  {QStringLiteral("code"), shot_code::s_nGrabFailed},
                                  {QStringLiteral("reason"), QStringLiteral("停止时这一拍还没做")},
                                  {QStringLiteral("pieces"), QJsonArray()},
                                  {QStringLiteral("graphics"), QJsonArray()}};
                objArray.insert(QStringLiteral("found"), 0);
                objArray.insert(QStringLiteral("code"), shot_code::s_nGrabFailed);
                objArray.insert(QStringLiteral("reason"), QStringLiteral("停止时这一拍还没做"));
            }
            obj.insert(QStringLiteral("array"), objArray);
            entry.strJson = compactJson(obj);
            if (m_queue.push(std::move(entry)) > 0 && !m_bDropAlarmed.exchange(true)) {
                alarm(QStringLiteral("上位机取结果太慢，结果队列满了，丢了最旧的结果（队列长 %1）")
                          .arg(m_queue.capacity()));
            }
        };
        QString strErr;
        if (!it->second->trigger(nShotNo, strErr, fnDone)) {
            // 20261126 ZJH 没排进（队列满）：这次调用等于没发生，角 1 清掉的那一片放回去（原来定好的阵列表还能取）
            std::lock_guard<std::mutex> lockWafers(m_mutexWafers);
            m_mapWafers[nShotId] = waferBefore;
            m_mapWaferGen[nShotId] = nGenBefore;  // 20261129 ZJH 代号也放回去：上一片在路上的角照样算
            return fail(GW_HOST_ERR_FAIL, strErr);
        }
        m_nTicket = nTicket;
        if (pTicket) {
            *pTicket = nTicket;
        }
        return GW_HOST_OK;
    }

    int arrayTable(int nStationNo, int nShotNo, char* pBuf, int nBufBytes, int* pNeeded) {
        std::string strJson;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            const Station* pStation = nullptr;
            const Shot* pShot = nullptr;
            int nCode = GW_HOST_OK;
            if (!arrayShot(nStationNo, nShotNo, pStation, pShot, nCode)) {
                return nCode;
            }
            std::lock_guard<std::mutex> lockWafers(m_mutexWafers);
            const auto it = m_mapWafers.find(pShot->nId);
            // 20261126 ZJH 阵列没定好：没有表可给（不给半截的）
            if (it == m_mapWafers.end() || !it->second.ready()) {
                const QString strWhy =
                    it == m_mapWafers.end() || !it->second.started()
                        ? QStringLiteral("还没拍角")
                        : (it->second.cornersComplete() ? it->second.solve().strWhy : QStringLiteral("角还没拍全"));
                return fail(GW_HOST_ERR_STATE,
                            QStringLiteral("%1 %2 的阵列还没定好：%3").arg(pStation->strName, pShot->strName, strWhy));
            }
            const bluefilm::Wafer& wafer = it->second;
            const bluefilm::ArraySolve& solve = wafer.solve();
            QJsonObject objCorners;
            for (auto itCorner = wafer.corners().cbegin(); itCorner != wafer.corners().cend(); ++itCorner) {
                objCorners.insert(QString::number(itCorner.key()),
                                  QJsonObject{{QStringLiteral("x"), itCorner.value().x()},
                                              {QStringLiteral("y"), itCorner.value().y()}});
            }
            QJsonArray arrDice;
            for (const bluefilm::Die& die : wafer.dice()) {
                arrDice.append(QJsonObject{{QStringLiteral("no"), die.nNo},
                                           {QStringLiteral("row"), die.nRow},
                                           {QStringLiteral("col"), die.nCol},
                                           {QStringLiteral("x"), die.ptAxis.x()},
                                           {QStringLiteral("y"), die.ptAxis.y()}});
            }
            QJsonObject obj{{QStringLiteral("wafer"), wafer.id()},
                            {QStringLiteral("time"), wafer.startTime().toString(Qt::ISODateWithMs)},
                            {QStringLiteral("recipe"), wafer.recipeNo()},
                            {QStringLiteral("rows"), wafer.recipe().nRows},
                            {QStringLiteral("cols"), wafer.recipe().nCols},
                            {QStringLiteral("pitchRow"), solve.dPitchRow},
                            {QStringLiteral("pitchCol"), solve.dPitchCol},
                            {QStringLiteral("angle"), solve.dAngleDeg},
                            {QStringLiteral("corners"), objCorners},
                            {QStringLiteral("dice"), arrDice}};
            // 20261126 ZJH 没核对角 4 就不给这个字段（给 −1 会被当成真的差）
            if (solve.dCorner4Diff >= 0) {
                obj.insert(QStringLiteral("corner4Diff"), solve.dCorner4Diff);
            }
            strJson = compactJson(obj);
        }
        return bufferResult(copyText(strJson, pBuf, nBufBytes, pNeeded), strJson.size() + 1,
                            QStringLiteral("整片阵列表"));
    }

    int takeResult(int nTimeoutMs, char* pBuf, int nBufBytes, int* pNeeded) {
        const int nWaitMs = clampWaitMs(nTimeoutMs);
        int nCopy = GW_HOST_OK;
        std::size_t nNeed = 0;
        std::optional<ResultEntry> optEntry;
        const auto eTake = m_queue.take(
            nWaitMs,
            [&](const ResultEntry& entry) {
                nNeed = entry.strJson.size() + 1;
                nCopy = copyText(entry.strJson, pBuf, nBufBytes, pNeeded);
                return nCopy == GW_HOST_OK;
            },
            optEntry);
        // 20261129 ZJH 实例在销毁：不再等
        if (eTake == ResultQueue<ResultEntry>::Take::Closed) {
            if (pNeeded) {
                *pNeeded = 0;
            }
            return fail(GW_HOST_ERR_STATE, QStringLiteral("实例正在销毁，不再等结果"));
        }
        if (eTake == ResultQueue<ResultEntry>::Take::Empty) {
            if (pNeeded) {
                *pNeeded = 0;
            }
            return fail(GW_HOST_ERR_EMPTY, QStringLiteral("等了 %1 毫秒没有结果").arg(nWaitMs));
        }
        if (eTake == ResultQueue<ResultEntry>::Take::Rejected) {
            return bufferResult(nCopy, nNeed, QStringLiteral("这个结果"));
        }
        m_bDropAlarmed = false;  // 20261126 ZJH 取上了：下次再满再报
        std::lock_guard<std::mutex> lock(m_mutexCurrent);
        m_currentImages = std::move(optEntry->images);
        return GW_HOST_OK;
    }

    int setQueueLength(int nLength) {
        if (nLength < 1 || nLength > s_nMaxQueue) {
            return fail(GW_HOST_ERR_PARAM, QStringLiteral("结果队列长度要在 1 ~ %1 之间").arg(s_nMaxQueue));
        }
        m_queue.setCapacity(static_cast<std::size_t>(nLength));
        return GW_HOST_OK;
    }

    int droppedCount(long long* pCount) {
        *pCount = static_cast<long long>(m_queue.droppedCount());
        return GW_HOST_OK;
    }

    // ------------------------------------------------------------ 图

    int imageCount(int* pCount) {
        std::lock_guard<std::mutex> lock(m_mutexCurrent);
        *pCount = static_cast<int>(m_currentImages.size());
        return GW_HOST_OK;
    }

    int getImage(int nIndex, GwHostImageInfo* pInfo, unsigned char* pBuf, long long nBufBytes, long long* pNeeded) {
        std::lock_guard<std::mutex> lock(m_mutexCurrent);
        if (nIndex < 1 || nIndex > static_cast<int>(m_currentImages.size())) {
            return fail(GW_HOST_ERR_PARAM,
                        QStringLiteral("当前结果没有第 %1 张图（有 %2 张，从 1 起；先用 gw_host_take_result 取结果）")
                            .arg(nIndex)
                            .arg(static_cast<int>(m_currentImages.size())));
        }
        const Frame& frame = m_currentImages[nIndex - 1];
        const Image& img = frame.image;
        if (img.isNull()) {
            return fail(GW_HOST_ERR_FAIL, QStringLiteral("第 %1 张图是空的").arg(nIndex));
        }
        int nFormat = GW_HOST_PIXEL_MONO8;
        int nBpp = 1;
        switch (img.format()) {
            case PixelFormat::Mono8:
                break;
            case PixelFormat::Mono16:
                nFormat = GW_HOST_PIXEL_MONO16;
                nBpp = 2;
                break;
            case PixelFormat::Float32:
                nFormat = GW_HOST_PIXEL_FLOAT32;
                nBpp = 4;
                break;
            case PixelFormat::Rgb8:
            case PixelFormat::Rgb8Planar:
                nFormat = GW_HOST_PIXEL_RGB8;
                nBpp = 3;
                break;
        }
        const long long nStride = static_cast<long long>(img.width()) * nBpp;
        const long long nBytes = nStride * img.height();
        *pInfo = GwHostImageInfo{img.width(), img.height(), nFormat,         nBpp,
                                 nStride,     nBytes,       frame.nCameraId, static_cast<long long>(frame.nSeq)};
        if (pNeeded) {
            *pNeeded = nBytes;
        }
        if (nBufBytes < 0 || (nBufBytes > 0 && !pBuf)) {
            return fail(GW_HOST_ERR_PARAM, QStringLiteral("缓冲区参数不对：给了大小却没给缓冲区，或大小为负"));
        }
        if (nBufBytes < nBytes) {
            return fail(GW_HOST_ERR_BUFFER, QStringLiteral("缓冲区不够：这张图要 %1 字节").arg(nBytes));
        }
        if (img.format() == PixelFormat::Rgb8Planar) {
            packPlanarRgb(img.constPlane(0), img.planeStride(0), img.constPlane(1), img.planeStride(1),
                          img.constPlane(2), img.planeStride(2), img.width(), img.height(), pBuf);
        } else {
            packRows(img.constPlane(0), img.planeStride(0), nStride, img.height(), pBuf);
        }
        return GW_HOST_OK;
    }

    // ------------------------------------------------------------ 参数

    int toolParams(int nRecipeNo, int nToolId, char* pBuf, int nBufBytes, int* pNeeded) {
        std::string strJson;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            syncLocked();  // 20261129 ZJH 给的是观微存过的最新值
            QList<ParamDecl> listDecls;
            ParamSet params;
            const int nRet = loadParams(nRecipeNo, nToolId, listDecls, params);
            if (nRet != GW_HOST_OK) {
                return nRet;
            }
            QJsonArray arr;
            for (const ParamDecl& decl : listDecls) {
                const JsonNode* pValue = params.value(decl.strKey);
                QJsonObject obj{{QStringLiteral("key"), decl.strKey},
                                {QStringLiteral("label"), decl.strLabel},
                                {QStringLiteral("tip"), decl.strTip},
                                {QStringLiteral("unit"), decl.strUnit},
                                {QStringLiteral("kind"), kindName(decl.eKind)},
                                {QStringLiteral("value"), pValue ? nodeText(*pValue) : QString()},
                                {QStringLiteral("writable"), writable(decl)}};
                if ((decl.eKind == ParamKind::Number || decl.eKind == ParamKind::Integer) && decl.dMax > decl.dMin) {
                    obj.insert(QStringLiteral("min"), decl.dMin);
                    obj.insert(QStringLiteral("max"), decl.dMax);
                }
                if (decl.eKind == ParamKind::Choice) {
                    QJsonArray arrOptions;
                    for (const QString& strOption : decl.listOptions) {
                        if (!decl.listOptionsLater.contains(strOption)) {
                            arrOptions.append(strOption);
                        }
                    }
                    obj.insert(QStringLiteral("options"), arrOptions);
                }
                arr.append(obj);
            }
            strJson = compactJson(QJsonObject{{QStringLiteral("recipe"), nRecipeNo},
                                              {QStringLiteral("tool"), nToolId},
                                              {QStringLiteral("params"), arr}});
        }
        return bufferResult(copyText(strJson, pBuf, nBufBytes, pNeeded), strJson.size() + 1, QStringLiteral("参数表"));
    }

    int getParam(int nRecipeNo, int nToolId, const QString& strKey, char* pBuf, int nBufBytes, int* pNeeded) {
        std::string strValue;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            syncLocked();  // 20261129 ZJH 给的是观微存过的最新值
            QList<ParamDecl> listDecls;
            ParamSet params;
            const int nRet = loadParams(nRecipeNo, nToolId, listDecls, params);
            if (nRet != GW_HOST_OK) {
                return nRet;
            }
            const ParamDecl* pDecl = findDecl(listDecls, strKey);
            const JsonNode* pValue = pDecl ? params.value(strKey) : nullptr;
            if (!pValue) {
                return fail(GW_HOST_ERR_PARAM, QStringLiteral("工具 %1 没有参数“%2”").arg(nToolId).arg(strKey));
            }
            strValue = utf8(nodeText(*pValue));
        }
        return bufferResult(copyText(strValue, pBuf, nBufBytes, pNeeded), strValue.size() + 1,
                            QStringLiteral("参数值"));
    }

    int setParam(int nRecipeNo, int nToolId, const QString& strKey, const QString& strValue) {
        std::lock_guard<std::mutex> lock(m_mutex);
        // 20261129 ZJH 先跟上观微存过的（R1b）：在最新的上面改，只有真同时改同一个品种才冲突
        if (m_pDoc) {
            if (const int nRet = syncAndCheckHalt(); nRet != GW_HOST_OK) {
                return nRet;
            }
        }
        QList<ParamDecl> listDecls;
        ParamSet params;
        const int nRet = loadParams(nRecipeNo, nToolId, listDecls, params);
        if (nRet != GW_HOST_OK) {
            return nRet;
        }
        const ParamDecl* pDecl = findDecl(listDecls, strKey);
        if (!pDecl) {
            return fail(GW_HOST_ERR_PARAM, QStringLiteral("工具 %1 没有参数“%2”").arg(nToolId).arg(strKey));
        }
        const QString strWho = QStringLiteral("工具 %1 的「%2」").arg(nToolId).arg(pDecl->strLabel);
        if (!writable(*pDecl)) {
            return fail(GW_HOST_ERR_PARAM, QStringLiteral("%1 是图上的框或选工具，要在调机画面里改").arg(strWho));
        }
        JsonNode node;
        QString strWhy;
        if (!parseValue(*pDecl, strValue, node, strWhy)) {
            return fail(GW_HOST_ERR_PARAM, QStringLiteral("%1：%2").arg(strWho, strWhy));
        }
        JsonNode stored = params.stored();
        if (!stored.isObject()) {
            stored = JsonNode::object();
        }
        stored.set(strKey, node);
        Document doc = *m_pDoc;  // 20261126 ZJH 改副本：写盘成功才换上
        QString strErr;
        if (!setToolParams(doc, nRecipeNo, nToolId, stored, strErr)) {
            return fail(GW_HOST_ERR_PARAM, strErr);
        }
        if (!m_pStore->save(doc, strErr)) {
            // 20261129 ZJH 观微在调机：现在不能做（用户 2026-11-29）
            if (m_pStore->lastSaveFail() == SaveFail::Tuning) {
                return fail(GW_HOST_ERR_STATE, QStringLiteral("%1 没改：%2").arg(strWho, strErr));
            }
            // 20261129 ZJH 这个品种在上位机打开之后被观微改过：后保存的失败，要重新打开方案拿到观微的改动再改
            if (m_pStore->lastSaveFail() == SaveFail::Conflict) {
                return fail(GW_HOST_ERR_FAIL,
                            QStringLiteral("%1 没改：%2（gw_host_open_project 重新打开）").arg(strWho, strErr));
            }
            return fail(GW_HOST_ERR_FAIL, QStringLiteral("%1 改了但写不了盘，没生效：%2").arg(strWho, strErr));
        }
        m_pDoc = std::make_shared<const Document>(std::move(doc));
        for (auto& [nStationId, pRunner] : m_mapRunners) {
            pRunner->setDocument(m_pDoc, m_nRecipeNo);  // 20261126 ZJH 下一拍起生效
        }
        qCInfo(lcCore).noquote() << "上位机接口改参数：品种" << nRecipeNo << strWho << "=" << strValue;
        return GW_HOST_OK;
    }

    // 20261129 ZJH 复位：观微改了、这边换不上停下来以后（R1b）。再看一次，换上了就好（再启动要调 gw_host_start），
    // 还是换不上回失败、原因同停下来时
    int reset() {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_strHalt.isEmpty()) {
            return GW_HOST_OK;
        }
        qCInfo(lcCore).noquote() << "上位机接口复位：" << m_strHalt;
        m_strHalt.clear();
        m_bBusySince = false;
        m_baSeenStamp.clear();  // 20261129 ZJH 不管保存记录变没变都再看一次
        return syncAndCheckHalt();
    }

private:
    // 20261129 ZJH ------------------------------------------------ 跟着观微（R1b、R1e，用户 2026-11-29）
    // 后台线程：每半秒看一次
    void syncLoop() {
        std::unique_lock<std::mutex> lockSync(m_mutexSync);
        while (!m_bSyncStop) {
            m_cvSync.wait_for(lockSync, std::chrono::milliseconds(s_nSyncPollMs), [this] { return m_bSyncStop; });
            if (m_bSyncStop) {
                break;
            }
            lockSync.unlock();
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                syncLocked();
            }
            lockSync.lock();
        }
    }

    void stopSyncThread() {
        {
            std::lock_guard<std::mutex> lockSync(m_mutexSync);
            m_bSyncStop = true;
        }
        m_cvSync.notify_all();
        if (m_threadSync.joinable() && m_threadSync.get_id() != std::this_thread::get_id()) {
            m_threadSync.join();
        }
    }

    // 20261129 ZJH 停下来：在生产就停（排着没做的拍各回“停止时还没做”，不报成功），记下原因、报警，等复位或重新打开
    void haltLocked(const QString& strWhy) {
        m_strHalt = strWhy;
        m_bBusySince = false;
        if (m_bRunning) {
            stopLocked();
        }
        alarm(QStringLiteral("上位机接口停了：%1（排除后 gw_host_reset 复位，或 gw_host_open_project 重新打开）")
                  .arg(strWhy));
    }

    // 20261129 ZJH 先跟上，再看停着没有：停着回 GW_HOST_ERR_STATE 并说清（拿着 m_mutex 调）
    int syncAndCheckHalt() {
        syncLocked();
        if (!m_strHalt.isEmpty()) {
            return fail(GW_HOST_ERR_STATE,
                        QStringLiteral("上位机接口停着：%1；排除后 gw_host_reset 复位或 gw_host_open_project 重新打开")
                            .arg(m_strHalt));
        }
        return GW_HOST_OK;
    }

    // 20261129 ZJH 观微存过就读回换上（拿着 m_mutex 调）。和观微生产画面一样：只换被改的品种、跟着换当前品种；
    // 在生产时当前品种先按新参数预热，好了才交给各工位，下一拍起用；换不上停下来。
    // 没在生产时方案结构变了就整份重读（没有正在做的拍，等于重新打开）
    void syncLocked() {
        if (!m_pStore || !m_pDoc || !m_strHalt.isEmpty()) {
            return;
        }
        const QByteArray baStamp = m_pStore->saveRecordStamp();
        if (baStamp == m_baSeenStamp) {
            return;
        }
        const ExternalReload reload = m_pStore->prepareReload(*m_pDoc);
        const QString strWhat = reload.listWhat.join(QStringLiteral("；"));
        switch (reload.eKind) {
            case ExternalReload::Kind::None:
                m_baSeenStamp = baStamp;
                m_bBusySince = false;
                return;
            case ExternalReload::Kind::Busy:
                // 20261129 ZJH 观微正在提交：下次再看；一直这样（那边提交到一半停了？）就停下来
                if (!m_bBusySince) {
                    m_bBusySince = true;
                    m_timerBusy.start();
                } else if (m_timerBusy.elapsed() > s_nSyncBusyMs) {
                    haltLocked(
                        QStringLiteral("方案目录里的保存日志十秒还没消失（观微保存到一半停了？），"
                                       "不知道品种参数是不是最新的"));
                }
                return;
            case ExternalReload::Kind::Failed:
                if (reload.bStructure && !m_bRunning) {
                    reloadAllLocked(baStamp, strWhat);
                    return;
                }
                haltLocked(reload.strErr);
                return;
            case ExternalReload::Kind::Ready:
                break;
        }
        m_bBusySince = false;
        const int nRecipeNo = reload.nStateRecipe > 0 ? reload.nStateRecipe : m_nRecipeNo;
        if (m_bRunning) {
            if (!reload.pDocNew->mapRecipes.contains(nRecipeNo)) {
                haltLocked(QStringLiteral("%1，正在生产的品种没了").arg(strWhat));
                return;
            }
            QString strErr;
            if ((nRecipeNo != m_nRecipeNo || reload.listRecipeNos.contains(nRecipeNo)) &&
                !warmLocked(reload.pDocNew, nRecipeNo, strErr)) {
                haltLocked(QStringLiteral("%1，按新参数准备失败：%2").arg(strWhat, strErr));
                return;
            }
        }
        if (reload.pDocDisk) {
            m_pStore->adoptRecipes(*reload.pDocDisk, reload.listRecipeNos);
        }
        if (reload.nStateRecipe > 0) {
            m_pStore->adoptState(reload.baState);  // 20261129 ZJH 跟着换不写盘，观微不会再当成变化
        }
        m_pDoc = reload.pDocNew;
        if (nRecipeNo != m_nRecipeNo) {
            m_nRecipeNo = nRecipeNo;
            clearWafers();  // 20261129 ZJH 换品种：正在拍角的片不算了（同 gw_host_set_recipe）
        }
        for (auto& [nStationId, pRunner] : m_mapRunners) {
            pRunner->setDocument(m_pDoc, m_nRecipeNo);  // 20261129 ZJH 正在做的那一拍用旧快照做完，下一拍起用新的
        }
        m_baSeenStamp = baStamp;
        alarm(QStringLiteral("%1，上位机接口已重新加载").arg(strWhat));
    }

    // 20261129 ZJH 没在生产、方案结构变了：整份重读
    void reloadAllLocked(const QByteArray& baStamp, const QString& strWhat) {
        Document docDisk;
        QString strErr;
        if (!m_pStore->readFromDisk(docDisk, strErr)) {
            haltLocked(QStringLiteral("%1，重新读方案失败：%2").arg(strWhat, strErr));
            return;
        }
        m_pStore->adoptAll(docDisk);
        int nRecipeNo = m_pStore->readState().nCurrentRecipeNo;
        if (!docDisk.mapRecipes.contains(nRecipeNo)) {
            nRecipeNo = docDisk.mapRecipes.contains(m_nRecipeNo)
                            ? m_nRecipeNo
                            : (docDisk.mapRecipes.isEmpty() ? 0 : docDisk.mapRecipes.firstKey());
        }
        m_pDoc = std::make_shared<const Document>(std::move(docDisk));
        m_nRecipeNo = nRecipeNo;
        clearWafers();
        m_baSeenStamp = baStamp;
        m_bBusySince = false;
        alarm(QStringLiteral("%1，上位机接口没在生产，已整份重新读方案").arg(strWhat));
    }

    // 20261129 ZJH 各工位按这份文档、这个品种预热，最多等 s_nWarmWaitMs（拿着 m_mutex 调；预热回调不拿它）
    bool warmLocked(const std::shared_ptr<const Document>& pDoc, int nRecipeNo, QString& strErr) {
        struct WarmState {
            std::mutex mutex;
            std::condition_variable cv;
            int nLeft = 0;
            QString strErr;
        };
        auto pState = std::make_shared<WarmState>();
        pState->nLeft = static_cast<int>(m_mapRunners.size());
        for (auto& [nStationId, pRunner] : m_mapRunners) {
            QString strPushErr;
            const bool bQueued = pRunner->warmUp(
                pDoc, nRecipeNo,
                [pState](bool bOk, const QString& strWhy) {
                    std::lock_guard<std::mutex> lock(pState->mutex);
                    --pState->nLeft;
                    if (!bOk && pState->strErr.isEmpty()) {
                        pState->strErr = strWhy;
                    }
                    pState->cv.notify_all();
                },
                strPushErr);
            if (!bQueued) {
                std::lock_guard<std::mutex> lock(pState->mutex);
                --pState->nLeft;
                pState->strErr = pState->strErr.isEmpty() ? strPushErr : pState->strErr;
            }
        }
        std::unique_lock<std::mutex> lock(pState->mutex);
        if (!pState->cv.wait_for(lock, std::chrono::milliseconds(s_nWarmWaitMs), [&] { return pState->nLeft <= 0; })) {
            strErr = QStringLiteral("预热超时（等了 %1 秒还没好）").arg(s_nWarmWaitMs / 1000);
            return false;
        }
        strErr = pState->strErr;
        return strErr.isEmpty();
    }

    // 20261126 ZJH 写缓冲区的统一收尾：不够时记原因
    int bufferResult(int nRet, std::size_t nNeed, const QString& strWhat) {
        if (nRet == GW_HOST_ERR_BUFFER) {
            return fail(nRet, QStringLiteral("缓冲区不够：%1要 %2 字节").arg(strWhat).arg(static_cast<qint64>(nNeed)));
        }
        if (nRet == GW_HOST_ERR_PARAM) {
            return fail(nRet, QStringLiteral("缓冲区参数不对：给了大小却没给缓冲区，或大小为负"));
        }
        return nRet;
    }

    static const ParamDecl* findDecl(const QList<ParamDecl>& listDecls, const QString& strKey) {
        for (const ParamDecl& decl : listDecls) {
            if (decl.strKey == strKey) {
                return &decl;
            }
        }
        return nullptr;
    }

    // 20261126 ZJH 某品种里某工具的参数声明和当前值；要在拿着 m_mutex 时调
    int loadParams(int nRecipeNo, int nToolId, QList<ParamDecl>& listDecls, ParamSet& params) {
        if (!m_pDoc) {
            return fail(GW_HOST_ERR_STATE, QStringLiteral("还没打开方案"));
        }
        const auto itRecipe = m_pDoc->mapRecipes.constFind(nRecipeNo);
        if (itRecipe == m_pDoc->mapRecipes.constEnd()) {
            return fail(GW_HOST_ERR_PARAM, QStringLiteral("没有品种 %1").arg(nRecipeNo));
        }
        const ToolEntry* pTool = findTool(m_pDoc->project, nToolId);
        if (!pTool) {
            return fail(GW_HOST_ERR_PARAM,
                        QStringLiteral("方案里没有工具 %1（工具 id 见 gw_host_layout）").arg(nToolId));
        }
        QString strErr;
        const std::unique_ptr<ITool> pImpl = m_registry.create(pTool->strType, strErr);
        if (!pImpl) {
            return fail(GW_HOST_ERR_FAIL,
                        QStringLiteral("工具 %1（%2）用不了：%3").arg(nToolId).arg(pTool->strName, strErr));
        }
        listDecls = pImpl->params();
        const JsonNode stored = itRecipe->mapToolParams.value(nToolId, JsonNode::object());
        params = ParamSet(stored, listDecls);
        return GW_HOST_OK;
    }

    // 20261126 ZJH 按参数规格把字符串变成值；不合规格返回 false 并说清
    static bool parseValue(const ParamDecl& decl, const QString& strText, JsonNode& node, QString& strWhy) {
        const QString strTrim = strText.trimmed();
        const bool bLimited = decl.dMax > decl.dMin;
        const QString strRange = QStringLiteral("要在 %1 ~ %2 之间").arg(numberText(decl.dMin), numberText(decl.dMax)) +
                                 (decl.strUnit.isEmpty() ? QString() : QStringLiteral("（%1）").arg(decl.strUnit));
        switch (decl.eKind) {
            case ParamKind::Number: {
                bool bOk = false;
                const double dValue = strTrim.toDouble(&bOk);  // 20261126 ZJH QString::toDouble 只认 C 写法（小数点 .）
                if (!bOk || !std::isfinite(dValue)) {
                    strWhy = QStringLiteral("“%1”不是数（小数点用 .）").arg(strText);
                    return false;
                }
                if (bLimited && (dValue < decl.dMin || dValue > decl.dMax)) {
                    strWhy = strRange;
                    return false;
                }
                node = JsonNode::number(dValue);
                return true;
            }
            case ParamKind::Integer: {
                bool bOk = false;
                const qlonglong nValue = strTrim.toLongLong(&bOk);
                if (!bOk) {
                    strWhy = QStringLiteral("“%1”不是整数").arg(strText);
                    return false;
                }
                if (bLimited && (nValue < decl.dMin || nValue > decl.dMax)) {
                    strWhy = strRange;
                    return false;
                }
                node = JsonNode::number(static_cast<double>(nValue));
                return true;
            }
            case ParamKind::Bool:
                if (strTrim == QStringLiteral("true") || strTrim == QStringLiteral("false")) {
                    node = JsonNode::boolean(strTrim == QStringLiteral("true"));
                    return true;
                }
                strWhy = QStringLiteral("只能是 true 或 false");
                return false;
            case ParamKind::Choice:
                if (decl.listOptionsLater.contains(strTrim)) {
                    strWhy = QStringLiteral("“%1”这一版还没做").arg(strTrim);
                    return false;
                }
                if (!decl.listOptions.contains(strTrim)) {
                    strWhy = QStringLiteral("只能是 %1 中的一个").arg(decl.listOptions.join(QStringLiteral("、")));
                    return false;
                }
                node = JsonNode::string(strTrim);
                return true;
            case ParamKind::Text:
                node = JsonNode::string(strText);  // 20261126 ZJH 文字原样存，不去空格
                return true;
            case ParamKind::Geometry:
            case ParamKind::ToolRef:
            case ParamKind::ItemRef:
                break;
        }
        strWhy = QStringLiteral("不能经接口改");
        return false;
    }

    const QString m_strDataRoot;  // 20261126 ZJH 数据根
    ToolRegistry m_registry;      // 20261126 ZJH 工具注册表

    std::mutex m_mutex;                      // 20261126 ZJH 保护方案、品种、运行器、相机（取结果不拿它）
    std::unique_ptr<ProjectStore> m_pStore;  // 20261126 ZJH 方案目录（改参数落盘用）
    std::shared_ptr<const Document> m_pDoc;  // 20261126 ZJH 方案快照
    int m_nRecipeNo = 0;                     // 20261126 ZJH 当前品种
    bool m_bRunning = false;                 // 20261126 ZJH 生产中
    long long m_nTicket = 0;                 // 20261126 ZJH 最后发出的票号

    // 20261126 ZJH 结果队列放在运行器前面：运行器先析构（析构时还会往队列放“没做”的结果）
    ResultQueue<ResultEntry> m_queue;
    std::atomic<bool> m_bDropAlarmed{false};                     // 20261126 ZJH 队列满已报过警（取上了再清）
    std::unique_ptr<CameraImageSource> m_pCameras;               // 20261126 ZJH 相机（运行器引用它，比运行器后拆）
    std::unique_ptr<RecordWriter> m_pRecords;                    // 20261126 ZJH 生产记录
    std::map<int, std::unique_ptr<StationRunner>> m_mapRunners;  // 20261126 ZJH 工位 id -> 运行器

    std::mutex m_mutexWafers;                    // 20261126 ZJH 保护阵列拍照位上的片（检测线程也用）
    std::map<int, bluefilm::Wafer> m_mapWafers;  // 20261126 ZJH 阵列拍照位 id -> 正在拍角 / 已定好的那一片
    std::map<int, quint64> m_mapWaferGen;        // 20261129 ZJH 阵列拍照位 id -> 那一片的代号（每拍一次角 1 换一个）
    quint64 m_nWaferGen = 0;                     // 20261129 ZJH 发过的最大片代号

    std::mutex m_mutexCurrent;   // 20261126 ZJH 保护当前结果的图
    ShotImages m_currentImages;  // 20261126 ZJH 最近取走的那个结果的图

    std::mutex m_mutexError;     // 20261126 ZJH 保护出错原因
    std::string m_strLastError;  // 20261126 ZJH 上一次失败的原因（UTF-8）

    std::mutex m_mutexAlarms;                                 // 20261126 ZJH 保护报警
    std::deque<std::pair<QDateTime, QString>> m_dequeAlarms;  // 20261126 ZJH 还没取走的报警

    std::mutex m_mutexCalls;            // 20261129 ZJH 保护下面两项
    std::condition_variable m_cvCalls;  // 20261129 ZJH 有调用回去了
    int m_nCalls = 0;                   // 20261129 ZJH 正在做的接口调用个数
    bool m_bClosing = false;            // 20261129 ZJH 在销毁：不再让新调用进来

    // 20261129 ZJH 跟着观微（R1b、R1e）；下面四项拿着 m_mutex 用
    QByteArray m_baSeenStamp;          // 20261129 ZJH 上次看过时保存记录（加 state.json）的样子
    QString m_strHalt;                 // 20261129 ZJH 停着的原因；空 = 没停
    bool m_bBusySince = false;         // 20261129 ZJH 正在等观微提交完
    QElapsedTimer m_timerBusy;         // 20261129 ZJH 等了多久
    std::mutex m_mutexSync;            // 20261129 ZJH 保护 m_bSyncStop
    std::condition_variable m_cvSync;  // 20261129 ZJH 叫醒后台线程
    bool m_bSyncStop = false;          // 20261129 ZJH 后台线程该停了
    std::thread m_threadSync;          // 20261129 ZJH 后台看观微存没存过（放最后：最先建好别的成员、最后才起）
};

namespace {

// 20261126 ZJH C 接口外面不许漏异常：接住转成 GW_HOST_ERR_FAIL
template <typename Fn>
int guarded(GwHost* h, Fn&& fn) {
    if (!h) {
        return GW_HOST_ERR_PARAM;
    }
    Host* pHost = reinterpret_cast<Host*>(h);
    // 20261129 ZJH 实例在销毁：不让进，也不碰它（连出错原因都不记，销毁那边可能马上就释放了）
    if (!pHost->enterCall()) {
        return GW_HOST_ERR_STATE;
    }
    // 20261129 ZJH 出去时登记回去了（异常也走这里）
    struct Leave {
        Host* pHost;
        ~Leave() { pHost->leaveCall(); }
    } leave{pHost};
    try {
        return fn(*pHost);
    } catch (const std::exception& e) {
        return pHost->fail(GW_HOST_ERR_FAIL, QStringLiteral("内部错误：%1").arg(QString::fromLocal8Bit(e.what())));
    } catch (...) {
        return pHost->fail(GW_HOST_ERR_FAIL, QStringLiteral("内部错误"));
    }
}

}  // namespace

// 20261129 ZJH 只给用例：正在做的接口调用个数（声明在内部头 HostUtil.h，不在公开头里）
GW_HOST_API int activeCallsForTest(GwHost* h) {
    return h ? reinterpret_cast<Host*>(h)->activeCalls() : 0;
}

}  // namespace gw::host

using gw::host::
    guarded;  // 20261126 ZJH guarded 在 gw::host 的匿名命名空间里，C 接口在全局，GwHost 是全局类型不会按实参找到它
using gw::host::Host;

// ================================================================ C 接口

extern "C" {

GW_HOST_API int gw_host_api_version(void) {
    return GW_HOST_API_VERSION;
}

GW_HOST_API GwHost* gw_host_create(const char* pDataRoot) {
    try {
        const bool bOwnApp = gw::host::ensureQtApp();
        // 20261126 ZJH 缺省数据根：本 DLL 所在目录（跟着软件文件夹走；上位机程序的目录不算）
        const QString strModuleDir = gw::host::moduleDir();
        const QString strRoot = pDataRoot && *pDataRoot  ? QDir::fromNativeSeparators(QString::fromUtf8(pDataRoot))
                                : strModuleDir.isEmpty() ? gw::defaultDataRoot()
                                                         : strModuleDir;
        // 20261126 ZJH 日志写到 <数据根>/logs/gw-host_YYYYMMDD.log（只写文件，不写控制台）；
        // 上位机自己是 Qt 程序时不装（日志处理器全进程只有一个，不抢上位机的），日志走上位机自己的处理器
        if (bOwnApp) {
            gw::LogConfig cfgLog;
            cfgLog.strDir = gw::logsDir(strRoot);
            cfgLog.strFilePrefix = QStringLiteral("gw-host");
            cfgLog.bConsole = false;
            cfgLog.eMinLevel = QtInfoMsg;
            gw::installLogHandler(cfgLog);
        }
        auto pHost = std::make_unique<Host>(strRoot);
        QString strErr;
        if (!pHost->init(strErr)) {
            qCWarning(lcCore).noquote() << "上位机接口建实例失败：" << strErr;
            return nullptr;
        }
        qCInfo(lcCore).noquote() << "上位机接口建实例，接口版本" << GW_HOST_API_VERSION << "数据根"
                                 << QDir::toNativeSeparators(strRoot);
        return reinterpret_cast<GwHost*>(pHost.release());
    } catch (...) {
        return nullptr;
    }
}

GW_HOST_API void gw_host_destroy(GwHost* h) {
    if (!h) {
        return;
    }
    Host* pHost = reinterpret_cast<Host*>(h);
    try {
        // 20261129 ZJH 先等别的线程里正在做的调用都回去（等结果的马上回），再释放
        if (pHost->beginDestroy(gw::host::s_nDestroyWaitMs)) {
            delete pHost;
            return;
        }
        // 20261129 ZJH 到时还有调用没回去：不释放（释放了它们回来就用已释放的内存），只停生产、关相机；
        // 这块内存故意不还，进程退出时回收
        qCCritical(lcCore).noquote() << "上位机接口销毁时还有调用" << gw::host::s_nDestroyWaitMs
                                     << "毫秒没回来，实例不释放，只停生产";
        pHost->stop();
    } catch (...) {
    }
}

GW_HOST_API int gw_host_last_error(GwHost* h, char* pBuf, int nBufBytes, int* pNeeded) {
    return guarded(h, [&](Host& host) { return host.lastError(pBuf, nBufBytes, pNeeded); });
}

GW_HOST_API int gw_host_open_project(GwHost* h, const char* pProjectDir) {
    return guarded(h, [&](Host& host) {
        if (!pProjectDir || !*pProjectDir) {
            return host.fail(GW_HOST_ERR_PARAM, QStringLiteral("没给方案目录"));
        }
        return host.openProject(QDir::fromNativeSeparators(QString::fromUtf8(pProjectDir)));
    });
}

GW_HOST_API int gw_host_layout(GwHost* h, char* pBuf, int nBufBytes, int* pNeeded) {
    return guarded(h, [&](Host& host) { return host.layout(pBuf, nBufBytes, pNeeded); });
}

GW_HOST_API int gw_host_set_recipe(GwHost* h, int nRecipeNo) {
    return guarded(h, [&](Host& host) { return host.setRecipe(nRecipeNo); });
}

GW_HOST_API int gw_host_current_recipe(GwHost* h, int* pRecipeNo) {
    return guarded(h, [&](Host& host) {
        if (!pRecipeNo) {
            return host.fail(GW_HOST_ERR_PARAM, QStringLiteral("没给放品种号的地方"));
        }
        return host.currentRecipe(pRecipeNo);
    });
}

GW_HOST_API int gw_host_start(GwHost* h) {
    return guarded(h, [&](Host& host) { return host.start(); });
}

GW_HOST_API int gw_host_stop(GwHost* h) {
    return guarded(h, [&](Host& host) { return host.stop(); });
}

GW_HOST_API int gw_host_reset(GwHost* h) {
    return guarded(h, [&](Host& host) { return host.reset(); });
}

GW_HOST_API int gw_host_is_running(GwHost* h, int* pRunning) {
    return guarded(h, [&](Host& host) {
        if (!pRunning) {
            return host.fail(GW_HOST_ERR_PARAM, QStringLiteral("没给放结果的地方"));
        }
        return host.isRunning(pRunning);
    });
}

GW_HOST_API int gw_host_trigger(GwHost* h, int nStationNo, int nShotNo, long long* pTicket) {
    return guarded(h, [&](Host& host) { return host.trigger(nStationNo, nShotNo, pTicket); });
}

GW_HOST_API int gw_host_array_corner(GwHost* h, int nStationNo, int nShotNo, int nCorner, double dAxisX, double dAxisY,
                                     const char* pWaferId, long long* pTicket) {
    return guarded(h, [&](Host& host) {
        return host.arrayCorner(nStationNo, nShotNo, nCorner, dAxisX, dAxisY,
                                pWaferId ? QString::fromUtf8(pWaferId) : QString(), pTicket);
    });
}

GW_HOST_API int gw_host_array_table(GwHost* h, int nStationNo, int nShotNo, char* pBuf, int nBufBytes, int* pNeeded) {
    return guarded(h, [&](Host& host) { return host.arrayTable(nStationNo, nShotNo, pBuf, nBufBytes, pNeeded); });
}

GW_HOST_API int gw_host_take_result(GwHost* h, int nTimeoutMs, char* pBuf, int nBufBytes, int* pNeeded) {
    return guarded(h, [&](Host& host) { return host.takeResult(nTimeoutMs, pBuf, nBufBytes, pNeeded); });
}

GW_HOST_API int gw_host_set_queue_length(GwHost* h, int nLength) {
    return guarded(h, [&](Host& host) { return host.setQueueLength(nLength); });
}

GW_HOST_API int gw_host_dropped_count(GwHost* h, long long* pCount) {
    return guarded(h, [&](Host& host) {
        if (!pCount) {
            return host.fail(GW_HOST_ERR_PARAM, QStringLiteral("没给放个数的地方"));
        }
        return host.droppedCount(pCount);
    });
}

GW_HOST_API int gw_host_take_alarms(GwHost* h, char* pBuf, int nBufBytes, int* pNeeded) {
    return guarded(h, [&](Host& host) { return host.takeAlarms(pBuf, nBufBytes, pNeeded); });
}

GW_HOST_API int gw_host_image_count(GwHost* h, int* pCount) {
    return guarded(h, [&](Host& host) {
        if (!pCount) {
            return host.fail(GW_HOST_ERR_PARAM, QStringLiteral("没给放张数的地方"));
        }
        return host.imageCount(pCount);
    });
}

GW_HOST_API int gw_host_get_image(GwHost* h, int nIndex, GwHostImageInfo* pInfo, unsigned char* pBuf,
                                  long long nBufBytes, long long* pNeeded) {
    return guarded(h, [&](Host& host) {
        if (!pInfo) {
            return host.fail(GW_HOST_ERR_PARAM, QStringLiteral("没给放图信息的地方（pInfo）"));
        }
        return host.getImage(nIndex, pInfo, pBuf, nBufBytes, pNeeded);
    });
}

GW_HOST_API int gw_host_tool_params(GwHost* h, int nRecipeNo, int nToolId, char* pBuf, int nBufBytes, int* pNeeded) {
    return guarded(h, [&](Host& host) { return host.toolParams(nRecipeNo, nToolId, pBuf, nBufBytes, pNeeded); });
}

GW_HOST_API int gw_host_get_param(GwHost* h, int nRecipeNo, int nToolId, const char* pKey, char* pBuf, int nBufBytes,
                                  int* pNeeded) {
    return guarded(h, [&](Host& host) {
        if (!pKey || !*pKey) {
            return host.fail(GW_HOST_ERR_PARAM, QStringLiteral("没给参数键"));
        }
        return host.getParam(nRecipeNo, nToolId, QString::fromUtf8(pKey), pBuf, nBufBytes, pNeeded);
    });
}

GW_HOST_API int gw_host_set_param(GwHost* h, int nRecipeNo, int nToolId, const char* pKey, const char* pValue) {
    return guarded(h, [&](Host& host) {
        if (!pKey || !*pKey || !pValue) {
            return host.fail(GW_HOST_ERR_PARAM, QStringLiteral("没给参数键或值"));
        }
        return host.setParam(nRecipeNo, nToolId, QString::fromUtf8(pKey), QString::fromUtf8(pValue));
    });
}

}  // extern "C"
