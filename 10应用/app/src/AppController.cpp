// 20261119 ZJH 界面控制器实现
#include "AppController.h"

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopeGuard>
#include <QThread>
#include <cmath>
#include <limits>

#include "gw/core/AtomicFile.h"

#include <QElapsedTimer>
#include "gw/acq/ImageFile.h"
#include "gw/acq/SimCameras.h"
#include "gw/core/FakePlc.h"
#include "gw/core/Follow.h"
#include "gw/core/ImageOrient.h"
#include "gw/core/Log.h"
#include "gw/core/Paths.h"
#include "gw/core/PlcMap.h"
#include "gw/core/PlcPort.h"
#include "gw/tools/Builtin.h"
#include "gw/tools/LensCalib.h"

namespace gw {

namespace {

// 20261119 ZJH 工具类型 -> 步骤条上的类别
QString categoryOf(const QString& strType) {
    // 20261126 ZJH 图像预处理和图像源一样算“相机”这一步（都是备图的）
    if (strType == QStringLiteral("source") || strType == QStringLiteral("preprocess") ||
        strType == QStringLiteral("unwrap")) {  // 20261126 ZJH 圆环展开也是备图的
        return QStringLiteral("相机");
    }
    if (isMatchToolType(strType)) {
        return QStringLiteral("定位");
    }
    if (strType == QStringLiteral("circle") || strType == QStringLiteral("caliper") ||
        strType == QStringLiteral("line") || strType == QStringLiteral("distance") ||
        strType == QStringLiteral("blob") || strType == QStringLiteral("shading") ||
        strType == QStringLiteral("geometry") || strType == QStringLiteral("glue") || strType == QStringLiteral("dl") ||
        strType == QStringLiteral("code") || strType == QStringLiteral("ocr") ||  // 20261126 ZJH 读码、字符识别
        // 20261126 ZJH 找角点、找矩形、多边间距、变量计算（算出来的数也是给判定看的）
        strType == QStringLiteral("corner") || strType == QStringLiteral("rectangle") ||
        strType == QStringLiteral("pitch") || strType == QStringLiteral("calc") ||
        strType == QStringLiteral("color") ||  // 20261126 ZJH 颜色工具
        // 20261126 ZJH 第二批：边缘缺陷、模板比对、划痕、字符核对、多点拟合、清晰度
        strType == QStringLiteral("edgeflaw") || strType == QStringLiteral("compare") ||
        strType == QStringLiteral("scratch") || strType == QStringLiteral("printcheck") ||
        strType == QStringLiteral("fit") || strType == QStringLiteral("sharpness") ||
        // 20261127 ZJH 第三批：极值点、找椭圆
        strType == QStringLiteral("extreme") || strType == QStringLiteral("ellipse") ||
        strType == QStringLiteral("ailine") ||   // 20261127 ZJH AI 找线
        strType == QStringLiteral("anomaly")) {  // 20261129 ZJH 异常检测
        return QStringLiteral("测量");
    }
    if (strType == QStringLiteral("judge")) {
        return QStringLiteral("判定");
    }
    if (strType == QStringLiteral("send")) {
        return QStringLiteral("输出");
    }
    return QString();  // 20261119 ZJH 不进步骤条的工具
}

const QString s_strDefaultSynth = QStringLiteral("synth:φ8 小件");  // 20261119 ZJH 新方案的相机缺省出合成图
constexpr int s_nHistory = 20;                                      // 20261119 ZJH 按最近 20 件定
constexpr int s_nAutoPollMs = 5;  // 20261128 ZJH 模拟触发隔多久看一次工位空了没有（上一轮一做完就能接着触发）

// 20261119 ZJH 方案目录名：文件名非法字符换成下划线
QString safeDirName(const QString& strName) {
    QString str = strName.trimmed();
    for (QChar& ch : str) {
        if (QStringLiteral("<>:\"/\\|?*").contains(ch) || ch.unicode() < 0x20) {
            ch = QLatin1Char('_');
        }
    }
    return str;
}

}  // namespace

// 20261123 ZJH 把通讯线程里收到的指令排进界面线程做（方案、品种、生产状态都只在界面线程里改）
class AppController::PlcSink : public comm::ICommandSink {
public:
    explicit PlcSink(AppController* pOwner) : m_pOwner(pOwner) {}
    void onCommand(const comm::PlcCommand& command, ReplyFn fnReply) override {
        // 20261124 ZJH 检测、连拍开始 / 结束：就在通讯线程里派给运行器，界面线程卡住也照样回
        if (AppController::isProductionCommand(command.nCode)) {
            m_pOwner->dispatchProductionCommand(command, fnReply);
            return;
        }
        // 20261123 ZJH 本对象没了，排进去的就不做（通讯线程到点回 −4）
        QMetaObject::invokeMethod(
            m_pOwner, [pOwner = m_pOwner, command, fnReply] { pOwner->handlePlcCommand(command, fnReply); },
            Qt::QueuedConnection);
    }

private:
    AppController* m_pOwner;  // 20261123 ZJH 界面控制器
};

AppController::AppController(const QString& strDataRoot, QObject* pParent, bool bTestTools)
    : QObject(pParent),
      m_strDataRoot(strDataRoot),
      m_strProjectsRoot(projectsDir(strDataRoot)),
      m_pPlcSink(std::make_unique<PlcSink>(this)) {
    QString strErr;
    registerBuiltinTools(m_registry, strErr, bTestTools);  // 20261119 ZJH 内置工具（重复登记才会失败，这里不会）
    // 20261124 ZJH 开机自检 HALCON：用不了时进报警，说清原因（不崩、不假装能用）
    if (!toolsHaveHalcon()) {
        m_strHalconProblem = QStringLiteral("本版本没带 HALCON");
    } else if (QString strWhy; !halconRuntimeOk(strWhy)) {
        m_strHalconProblem = strWhy;
    }
    if (!m_strHalconProblem.isEmpty()) {
        m_listAlarms.append(
            {QDateTime::currentDateTime(),
             QStringLiteral("HALCON 用不了，轮廓匹配、卡尺、找线、找圆不能用：%1").arg(m_strHalconProblem), false});
    }
    m_pExec = std::make_unique<ShotExecutor>(m_registry);
    // 20261124 ZJH 用户：<数据根>/users.json
    loadUsers();
    m_timerIdle.setInterval(30000);  // 20261124 ZJH 半分钟看一次
    connect(&m_timerIdle, &QTimer::timeout, this, [this] { checkIdle(); });
    m_timerIdle.start();
    connect(&m_session, &Session::documentChanged, this, &AppController::onDocumentChanged);
    // 20261129 ZJH 和上位机接口同时开着一个方案：保存记录里记成“观微”；别人存了就看要不要换上
    m_session.setWriterName(QStringLiteral("观微"));
    connect(&m_session, &Session::externalSaved, this, &AppController::onExternalSaved);
    connect(&m_session, &Session::saveFailed, this,
            [this](const QString& strWhy) { raiseAlarm(QStringLiteral("方案保存失败：%1").arg(strWhy)); });
    connect(&m_timerTrigger, &QTimer::timeout, this, &AppController::productionTick);
    connect(&m_timerPoll, &QTimer::timeout, this, &AppController::pollProduction);
    connect(&m_timerLive, &QTimer::timeout, this, &AppController::liveTick);  // 20261123 ZJH 实时
    m_timerPoll.setInterval(30);                                              // 20261119 ZJH 显示刷新约 30 帧/秒
    // 20261126 ZJH 改了曝光、增益后再抓一帧：攒 100 毫秒，连着改几下只抓最后一次
    m_timerRegrab.setSingleShot(true);
    m_timerRegrab.setInterval(100);
    connect(&m_timerRegrab, &QTimer::timeout, this, [this] { regrabAfterExposure(m_nRegrabTool); });
}

AppController::~AppController() {
    QString strIgnored;
    setLive(false, strIgnored);  // 20261123 ZJH 关实时
    stopManualCommand();         // 20261123 ZJH 叫停手动指令线程并等它退出
    stop();                      // 20261119 ZJH 停生产线程
    plc_port::setProvider({});   // 20261123 ZJH 工具回到进程内假 PLC
    m_pPlc.reset();              // 20261123 ZJH 停通讯线程（写一次“退出”状态）
    m_pRecordDb.reset();         // 20261123 ZJH 写完记录库再走
}

// ================================================================ 方案

// 20261125 ZJH 新拍照位自带判定、发送结果（docs/11 Q1a）：加在工具列表最后，现场只在中间插定位、测量
static bool appendJudgeAndSend(Document& doc, int nShotId, QString& strErr) {
    const Shot* pShot = findShot(doc.project, nShotId);
    // 20261125 ZJH 拍照位不存在
    if (!pShot) {
        strErr = QStringLiteral("拍照位不存在");
        return false;
    }
    const int nLast = pShot->listTools.isEmpty() ? 0 : pShot->listTools.last().nId;  // 20261125 ZJH 接在最后一个后面
    const int nJudge = insertTool(doc, nShotId, nLast, QStringLiteral("judge"), QStringLiteral("判定"), strErr);
    return nJudge > 0 &&
           insertTool(doc, nShotId, nJudge, QStringLiteral("send"), QStringLiteral("发送结果"), strErr) > 0;
}

bool AppController::newProject(const QString& strName, const QString& strRecipeName,
                               const QList<NewStationSpec>& listStations, QString& strErr) {
    // 20261125 ZJH 生产中不换方案（原来会悄悄停掉生产）
    if (doc() && m_bRunning) {
        strErr = QStringLiteral("生产中，先停止再新建方案");
        return false;
    }
    // 20261124 ZJH 已经开着方案时新建、换方案：管理员
    if (doc() && !can(UserLevel::Admin, strErr)) {
        return false;
    }
    std::optional<Document> optDoc = createProject(strName, strRecipeName, listStations, strErr);
    // 20261119 ZJH 名字、工位不对
    if (!optDoc) {
        return false;
    }
    // 20261119 ZJH 相机缺省出合成图，没有现场相机也能调
    for (Camera& camera : optDoc->project.listCameras) {
        camera.strSource = s_strDefaultSynth;
    }
    // 20261125 ZJH 每个拍照位自带判定、发送结果
    QList<int> listShotIds;
    for (const Station& station : optDoc->project.listStations) {
        for (const Shot& shot : station.listShots) {
            listShotIds << shot.nId;
        }
    }
    for (int nShotId : listShotIds) {
        if (!appendJudgeAndSend(*optDoc, nShotId, strErr)) {
            return false;
        }
    }
    const QString strDir = QDir(m_strProjectsRoot).filePath(safeDirName(strName));
    stop();
    m_bInCommit = true;  // 20261119 ZJH 选中、相机都还没准备好，先不让文档变化触发重算
    const bool bOk = m_session.createProject(strDir, *optDoc, strErr);
    m_bInCommit = false;
    // 20261126 ZJH 没建成（同名目录里已经有方案）：还留在原方案，原方案的钉图、计数、最后一拍都不能动
    // （原来先清后建，建不成时原方案的东西已经清掉了；评审改）
    if (!bOk) {
        return false;
    }
    forgetPerProjectState();  // 20261126 ZJH 建成了：上一个方案的钉图、结果、计数都不作数
    QString strCamErr;
    // 20261119 ZJH 相机打不开不影响建方案，但要报警
    if (!reopenCameras(strCamErr)) {
        raiseAlarm(strCamErr);
    }
    rememberLastProject(strDir);
    m_nShotId = optDoc->project.listStations[0].listShots[0].nId;
    m_nToolId = optDoc->project.listStations[0].listShots[0].listTools[0].nId;  // 20261119 ZJH 选中图像源
    m_eView = View::Tool;
    m_eMode = Mode::Setup;
    // 20261129 ZJH 建好进调机：占调机中标记；占不上（别人在调这个目录）退到生产画面并报警
    if (QString strTuneErr; !syncTuning(strTuneErr)) {
        m_eMode = Mode::Production;
        raiseAlarm(QStringLiteral("进不了调机：%1").arg(strTuneErr));
    }
    refreshPlc();
    recompute();
    Q_EMIT changed();
    Q_EMIT toast(QStringLiteral("方案建好了。先在「图像源」里抓一帧。"));
    return true;
}

// 20261126 ZJH 换了方案（新建、打开）：按拍照位 id 记的东西都是上一个方案的，全清掉。
// 两个方案的拍照位 id 可能一样，不清的话钉图、连拍那一串、选中的件、生产计数、最后一拍的图会串到新方案里
// （生产画面会一直显示上一个方案最后一拍的图和 OK / NG，直到再启动）
void AppController::forgetPerProjectState() {
    m_mapPinned.clear();
    m_mapPinnedSig.clear();
    m_mapBurstPinned.clear();
    m_mapBurstFrame.clear();
    m_mapPiecePos.clear();
    m_mapResults.clear();
    m_mapHistory.clear();
    m_cpk.clear();  // 20261125 ZJH 换了方案：CPK 从头算（开始生产时再从记录补）
    m_setCpkSeeded.clear();
    m_mapStats.clear();
    m_mapLastOutput.clear();
    endAllWafers(QStringLiteral("换方案"));  // 20261126 ZJH 蓝膜：片是按拍照位 id 记的，换了方案不能留
    resetAlign();                            // 20261126 ZJH 对位：最近一次的结果、做到一半的对位标定同理
    resetCalibPage();                        // 20261126 ZJH 标定页上的图是上一个方案的相机拍的
}

bool AppController::openProject(const QString& strDir, QString& strErr) {
    // 20261125 ZJH 生产中不换方案（原来会悄悄停掉生产）
    if (doc() && m_bRunning) {
        strErr = QStringLiteral("生产中，先停止再换方案");
        return false;
    }
    // 20261124 ZJH 已经开着方案时换方案：管理员（开机打开上次的方案不算）
    if (doc() && !can(UserLevel::Admin, strErr)) {
        return false;
    }
    stop();
    QStringList listWarnings;
    m_bInCommit = true;
    const bool bOk = m_session.openProject(strDir, listWarnings, strErr);
    m_bInCommit = false;
    // 20261125 ZJH 打不开：留在原方案，原方案的解锁也照旧
    if (!bOk) {
        return false;
    }
    m_bProjectUnlocked = false;  // 20261124 ZJH 换了方案：方案口令要重输
    rememberLastProject(strDir);
    // 20261119 ZJH 用了备份等：报警
    for (const QString& strWarn : listWarnings) {
        raiseAlarm(strWarn);
    }
    forgetPerProjectState();  // 20261126 ZJH 换了方案：上一个方案的钉图、结果、计数都不作数
    QString strCamErr;
    // 20261119 ZJH 相机打不开不影响调机看方案，只报警
    if (!reopenCameras(strCamErr)) {
        raiseAlarm(strCamErr);
    }
    m_nShotId = 0;
    m_nToolId = 0;
    ensureSelection();
    // 20261129 ZJH 停在调机画面：占调机中标记；占不上（别人在调这个方案）退到生产画面并报警
    if (QString strTuneErr; !syncTuning(strTuneErr)) {
        m_eMode = Mode::Production;
        raiseAlarm(QStringLiteral("进不了调机：%1").arg(strTuneErr));
    }
    refreshPlc();
    recompute();
    Q_EMIT changed();
    return true;
}

// 20261125 ZJH 顶栏换方案
bool AppController::switchProject(const QString& strDir, QString& strErr) {
    // 20261125 ZJH 选的就是当前方案：不重开（重开会清钉图、结果）
    if (doc() && QFileInfo(strDir) == QFileInfo(m_session.projectDir())) {
        return true;
    }
    // 20261125 ZJH 生产中、级别不够：先拦下，原因直接说
    if (doc() && m_bRunning) {
        strErr = QStringLiteral("生产中，先停止再换方案");
        return false;
    }
    if (doc() && !can(UserLevel::Admin, strErr)) {
        strErr = QStringLiteral("换方案：%1").arg(strErr);
        return false;
    }
    QString strOpenErr;
    if (!QFileInfo::exists(QDir(strDir).filePath(QStringLiteral("project.json")))) {
        strOpenErr = QStringLiteral("%1 里没有方案文件").arg(QDir::toNativeSeparators(strDir));
    } else if (openProject(strDir, strOpenErr)) {
        logOp(QStringLiteral("换方案：%1").arg(doc()->project.strName));
        Q_EMIT toast(QStringLiteral("换到方案「%1」").arg(doc()->project.strName));
        return true;
    }
    strErr = doc() ? QStringLiteral("换方案没换成，还是原来的方案：%1").arg(strOpenErr) : strOpenErr;
    return false;
}

namespace {

// 20261126 ZJH 两个目录是不是同一个（Windows 不分大小写；都在的话按真实路径比）
bool sameDir(const QString& strA, const QString& strB) {
    const QFileInfo infoA(strA);
    const QFileInfo infoB(strB);
    // 20261126 ZJH 都在：真实路径（去掉 ..、链接）
    if (infoA.exists() && infoB.exists()) {
        return infoA.canonicalFilePath().compare(infoB.canonicalFilePath(), Qt::CaseInsensitive) == 0;
    }
    return QDir::cleanPath(infoA.absoluteFilePath())
               .compare(QDir::cleanPath(infoB.absoluteFilePath()), Qt::CaseInsensitive) == 0;
}

// 20261126 ZJH strPath 在 strRoot 下面时给相对路径，不在给空
QString pathUnder(const QString& strRoot, const QString& strPath) {
    const QString strRel = QDir(strRoot).relativeFilePath(strPath);  // 20261126 ZJH 不同盘符时回原样的绝对路径
    // 20261126 ZJH 绝对路径（别的盘）、往上走（不在下面）、就是根本身：都不算
    if (QDir::isAbsolutePath(strRel) || strRel.startsWith(QStringLiteral("..")) || strRel == QStringLiteral(".")) {
        return QString();
    }
    return strRel;  // 20261126 ZJH 在下面：相对路径
}

// 20261126 ZJH 整个目录复制（含子目录）；失败时 strErr 说清哪个文件
bool copyDirTree(const QString& strFrom, const QString& strTo, QString& strErr) {
    // 20261126 ZJH 先建目标目录
    if (!QDir().mkpath(strTo)) {
        strErr = QStringLiteral("建不了目录 %1").arg(QDir::toNativeSeparators(strTo));
        return false;
    }
    const QDir dirFrom(strFrom);
    // 20261126 ZJH 一项一项：子目录递归，文件直接拷
    for (const QFileInfo& info :
         dirFrom.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System)) {
        const QString strDst = QDir(strTo).filePath(info.fileName());  // 20261126 ZJH 目标里的同名项
        if (info.isDir()) {
            // 20261126 ZJH 子目录：递归
            if (!copyDirTree(info.filePath(), strDst, strErr)) {
                return false;
            }
        } else if (!QFile::copy(info.filePath(), strDst)) {
            strErr = QStringLiteral("复制不了 %1").arg(QDir::toNativeSeparators(info.filePath()));
            return false;
        }
    }
    return true;  // 20261126 ZJH 全部拷完
}

// 20261126 ZJH 把 strFrom 下的文件并进 strTo：strTo 里没有的才拷，有的记进 listSkipped（相对路径）
// 返回: 拷了几个文件；失败回 -1，strErr 说清哪个文件
int copyMissingFiles(const QString& strFrom, const QString& strTo, QStringList& listSkipped, QString& strErr,
                     const QString& strPrefix = QString()) {
    // 20261126 ZJH 先建目标目录
    if (!QDir().mkpath(strTo)) {
        strErr = QStringLiteral("建不了目录 %1").arg(QDir::toNativeSeparators(strTo));
        return -1;
    }
    int nCopied = 0;  // 20261126 ZJH 拷了几个
    // 20261126 ZJH 一项一项：子目录递归，文件不在才拷
    for (const QFileInfo& info :
         QDir(strFrom).entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System)) {
        const QString strDst = QDir(strTo).filePath(info.fileName());  // 20261126 ZJH 目标里的同名项
        const QString strRel = strPrefix + info.fileName();            // 20261126 ZJH 报给人看的相对路径
        if (info.isDir()) {
            const int nSub = copyMissingFiles(info.filePath(), strDst, listSkipped, strErr, strRel + QLatin1Char('/'));
            if (nSub < 0) {
                return -1;
            }
            nCopied += nSub;
        } else if (QFileInfo::exists(strDst)) {
            listSkipped << strRel;  // 20261126 ZJH 同名的不盖
        } else if (!QFile::copy(info.filePath(), strDst)) {
            strErr = QStringLiteral("复制不了 %1").arg(QDir::toNativeSeparators(info.filePath()));
            return -1;
        } else {
            ++nCopied;
        }
    }
    return nCopied;  // 20261126 ZJH 全部看完
}

}  // namespace

// 20261126 ZJH 软件状态文件：<数据根>/app-state.json
QString AppController::appStatePath() const {
    return QDir(m_strDataRoot).filePath(QStringLiteral("app-state.json"));
}

// 20261126 ZJH 读软件状态（没有、坏了回空对象）
QJsonObject AppController::readAppState(const QString& strPath) const {
    QFile file(strPath);
    // 20261126 ZJH 第一次用：没有文件
    if (!file.open(QIODevice::ReadOnly)) {
        return QJsonObject();
    }
    const QJsonObject objState = QJsonDocument::fromJson(file.readAll()).object();
    // 20261120 ZJH 读完就关：打开方案时要重写这个文件，开着的话改名被占用（系统错误 32），每次启动都记不下
    file.close();
    return objState;  // 20261126 ZJH 坏了 fromJson 回空对象
}

// 20261126 ZJH 写回软件状态（调用方先读再改，别的键不丢）
void AppController::writeAppState(const QJsonObject& objState) {
    QString strErr;
    const QString strPath = appStatePath();
    QDir().mkpath(QFileInfo(strPath).path());
    if (!writeFileAtomic(strPath, QJsonDocument(objState).toJson(), strErr)) {
        qCWarning(lcCore).noquote() << "记不下软件状态：" << strErr;
    }
}

// 20261124 ZJH 用户：<数据根>/users.json（开机读；搬来老的用户文件后重读）
void AppController::loadUsers() {
    m_pUsers = std::make_unique<UserStore>(QDir(m_strDataRoot).filePath(QStringLiteral("users.json")));
    m_bUsersBroken = false;
    QString strUserWarn, strUserErr;
    if (!m_pUsers->load(strUserWarn, strUserErr)) {
        m_bUsersBroken = true;  // 20261124 ZJH 两份都坏：只能当操作员，等管理员处理
        m_listAlarms.append({QDateTime::currentDateTime(),
                             QStringLiteral("%1：只能生产，调机要管理员重装时清掉用户文件").arg(strUserErr), false});
    } else if (!strUserWarn.isEmpty()) {
        m_listAlarms.append({QDateTime::currentDateTime(), strUserWarn, false});
    }
}

// 20261119 ZJH 记下这次打开的方案
void AppController::rememberLastProject(const QString& strDir) {
    QJsonObject objState = readAppState(appStatePath());
    const QString strRel = pathUnder(m_strProjectsRoot, strDir);  // 20261126 ZJH 方案根下的记相对路径
    objState.insert(QStringLiteral("lastProject"), strRel.isEmpty() ? QDir::fromNativeSeparators(strDir) : strRel);
    writeAppState(objState);
}

// 20261119 ZJH 打开上次的方案
bool AppController::openLastProject(QString& strErr) {
    QString strDir = readAppState(appStatePath()).value(QStringLiteral("lastProject")).toString();
    // 20261125 ZJH 没记上次的方案：第一次用，不算错
    if (strDir.isEmpty()) {
        return false;
    }
    // 20261126 ZJH 相对路径：在方案根下面
    if (QDir::isRelativePath(strDir)) {
        strDir = QDir(m_strProjectsRoot).filePath(strDir);
    }
    // 20261125 ZJH 记了但目录里没有 project.json（挪走了、删了）：要说清，不能悄悄停在欢迎页
    if (!QFileInfo::exists(QDir(strDir).filePath(QStringLiteral("project.json")))) {
        strErr =
            QStringLiteral("上次打开的方案找不到了：%1（没有 project.json）").arg(QDir::toNativeSeparators(strDir));
        return false;
    }
    if (!openProject(strDir, strErr)) {
        strErr = QStringLiteral("上次打开的方案 %1 打不开：%2").arg(QDir::toNativeSeparators(strDir), strErr);
        return false;
    }
    return true;
}

// 20261126 ZJH 开机搬老数据（老版本的数据根 → 现在的数据根、方案根）
void AppController::adoptOldData(const QString& strOldDataRoot, QStringList& listCopied, QStringList& listWarnings) {
    // 20261126 ZJH 没有老位置、老位置就是现在的数据根（用例、--data 指到老位置）：不用搬
    if (strOldDataRoot.isEmpty() || !QFileInfo(strOldDataRoot).isDir() || sameDir(strOldDataRoot, m_strDataRoot)) {
        return;
    }
    QJsonObject objState = readAppState(appStatePath());
    // 20261126 ZJH 只搬一次：搬过以后在软件目录里删掉的东西，不能下次开机又冒出来
    if (objState.value(QStringLiteral("oldDataAdopted")).toBool()) {
        return;
    }
    const QString strOld = projectsDir(strOldDataRoot);  // 20261126 ZJH 老方案目录
    const QDir dirOld(strOld);
    QStringList listOld;  // 20261126 ZJH 老位置里有 project.json 的方案目录名
    for (const QString& strName : dirOld.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        if (QFileInfo::exists(QDir(dirOld.filePath(strName)).filePath(QStringLiteral("project.json")))) {
            listOld << strName;
        }
    }
    // 20261126 ZJH 数据根建不起来（放在写不进的目录）：这次不搬，下次开机再试
    if (!QDir().mkpath(m_strDataRoot) || (!listOld.isEmpty() && !QDir().mkpath(m_strProjectsRoot))) {
        listWarnings << QStringLiteral("软件目录 %1 写不进去，老数据还在 %2，没复制过来")
                            .arg(QDir::toNativeSeparators(m_strDataRoot), QDir::toNativeSeparators(strOldDataRoot));
        raiseAlarm(listWarnings.last());
        return;
    }
    bool bAllDone = true;  // 20261126 ZJH 全部搬成（或同名已有）才记下搬过
    // 20261126 ZJH 1. 方案：一个方案一个目录整个复制
    for (const QString& strName : listOld) {
        const QString strDst = QDir(m_strProjectsRoot).filePath(strName);  // 20261126 ZJH 软件目录下的同名方案
        // 20261126 ZJH 软件目录下已经有同名的：不盖（那边的才是新的）
        if (QFileInfo::exists(strDst)) {
            continue;
        }
        // 20261126 ZJH 先拷到临时名，拷完再改名：拷到一半断电，留下的不算方案
        const QString strTmp = strDst + QStringLiteral(".copying");
        QDir(strTmp).removeRecursively();  // 20261126 ZJH 上次拷到一半留下的
        QString strErr;
        if (!copyDirTree(dirOld.filePath(strName), strTmp, strErr) || !QDir().rename(strTmp, strDst)) {
            QDir(strTmp).removeRecursively();
            listWarnings << QStringLiteral("老方案「%1」没复制过来（%2），还在 %3")
                                .arg(strName, strErr.isEmpty() ? QStringLiteral("改不了名") : strErr,
                                     QDir::toNativeSeparators(dirOld.filePath(strName)));
            raiseAlarm(listWarnings.last());
            bAllDone = false;
            continue;
        }
        listCopied << QStringLiteral("方案「%1」").arg(strName);
        qCInfo(lcCore).noquote() << "老方案复制到软件目录：" << QDir::toNativeSeparators(dirOld.filePath(strName))
                                 << "→" << QDir::toNativeSeparators(strDst);
    }
    // 20261126 ZJH 2. 用户：软件目录里还没有用户文件才拷（有了说明这边已经建过用户，不能被老的盖掉）
    const QDir dirOldRoot(strOldDataRoot);
    const QDir dirNewRoot(m_strDataRoot);
    const QStringList listUserFiles{QStringLiteral("users.json"), QStringLiteral("users.json.bak")};
    bool bNewHasUsers = false;  // 20261126 ZJH 软件目录里已经有用户文件
    bool bOldHasUsers = false;  // 20261126 ZJH 老位置有用户文件
    for (const QString& strFile : listUserFiles) {
        bNewHasUsers = bNewHasUsers || QFileInfo::exists(dirNewRoot.filePath(strFile));
        bOldHasUsers = bOldHasUsers || QFileInfo::exists(dirOldRoot.filePath(strFile));
    }
    if (bOldHasUsers && !bNewHasUsers) {
        bool bUsersOk = true;  // 20261126 ZJH 两份都拷成
        for (const QString& strFile : listUserFiles) {
            // 20261126 ZJH 老位置有哪份拷哪份
            if (QFileInfo::exists(dirOldRoot.filePath(strFile)) &&
                !QFile::copy(dirOldRoot.filePath(strFile), dirNewRoot.filePath(strFile))) {
                bUsersOk = false;
            }
        }
        if (bUsersOk) {
            listCopied << QStringLiteral("用户和口令");
            loadUsers();  // 20261126 ZJH 开机时读的是软件目录里还没有的那份：重读
        } else {
            for (const QString& strFile : listUserFiles) {
                QFile::remove(dirNewRoot.filePath(strFile));  // 20261126 ZJH 拷了半套不如不拷
            }
            listWarnings << QStringLiteral("老的用户文件没复制过来，还在 %1")
                                .arg(QDir::toNativeSeparators(dirOldRoot.filePath(listUserFiles.front())));
            raiseAlarm(listWarnings.last());
            bAllDone = false;
        }
    }
    // 20261126 ZJH 3. 生产记录、标定、蓝膜坐标：软件目录里没有的文件才拷，同名的不盖（日志、存图不搬：存图可能很大，老的留在原处）
    for (const QString& strSub : {QStringLiteral("records"), QStringLiteral("calib"), QStringLiteral("wafers")}) {
        const QString strFrom = dirOldRoot.filePath(strSub);
        // 20261126 ZJH 老位置没有这个目录：跳过
        if (!QFileInfo(strFrom).isDir()) {
            continue;
        }
        QStringList listSkipped;  // 20261126 ZJH 软件目录里已有、没拷的文件
        QString strErr;
        const int nCopied = copyMissingFiles(strFrom, dirNewRoot.filePath(strSub), listSkipped, strErr);
        if (nCopied < 0) {
            listWarnings << QStringLiteral("老的 %1 没复制全（%2），还在 %3")
                                .arg(strSub, strErr, QDir::toNativeSeparators(strFrom));
            raiseAlarm(listWarnings.last());
            bAllDone = false;
        } else if (nCopied > 0) {
            listCopied << QStringLiteral("%1 里 %2 个文件").arg(strSub).arg(nCopied);
        }
        // 20261126 ZJH 同名的没盖：说一声老的还在哪
        if (!listSkipped.isEmpty()) {
            listWarnings << QStringLiteral("软件目录 %1 里已经有 %2，老的没复制过来，还在 %3")
                                .arg(strSub, listSkipped.join(QStringLiteral("、")), QDir::toNativeSeparators(strFrom));
            raiseAlarm(listWarnings.last());
        }
    }
    // 20261126 ZJH 软件状态里还没记上次的方案：看老位置（<老数据根>/app-state.json）记的
    if (objState.value(QStringLiteral("lastProject")).toString().isEmpty()) {
        const QString strOldLast = readAppState(dirOldRoot.filePath(QStringLiteral("app-state.json")))
                                       .value(QStringLiteral("lastProject"))
                                       .toString();
        // 20261126 ZJH 老版本记绝对路径；相对路径是相对老方案目录的
        const QString strRel = QDir::isAbsolutePath(strOldLast) ? pathUnder(strOld, strOldLast) : strOldLast;
        // 20261126 ZJH 老的上次方案在老位置、已经复制过来了：记成软件目录下的那个
        if (!strRel.isEmpty() &&
            QFileInfo::exists(
                QDir(QDir(m_strProjectsRoot).filePath(strRel)).filePath(QStringLiteral("project.json")))) {
            objState.insert(QStringLiteral("lastProject"), strRel);
        }
    }
    // 20261126 ZJH 有没搬成的：不记搬过，下次开机再试
    if (bAllDone) {
        objState.insert(QStringLiteral("oldDataAdopted"), true);
    }
    writeAppState(objState);
}

// 20261125 ZJH 方案根下的方案目录
QStringList AppController::projectDirs() const {
    QStringList listDirs;
    const QDir dirProjects(m_strProjectsRoot);
    // 20261125 ZJH 只要有 project.json 的子目录（坏没坏点开时再说）
    for (const QString& strName : dirProjects.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        const QString strDir = dirProjects.filePath(strName);
        if (QFileInfo::exists(QDir(strDir).filePath(QStringLiteral("project.json")))) {
            listDirs << strDir;
        }
    }
    return listDirs;
}

// 20261126 ZJH 两份相机列表，和取图有关的设置一样不一样
bool AppController::grabSetupChanged(const QList<Camera>& listA, const QList<Camera>& listB) {
    if (listA.size() != listB.size()) {
        return true;
    }
    for (qsizetype i = 0; i < listA.size(); ++i) {
        const Camera& camA = listA[i];
        const Camera& camB = listB[i];
        if (camA.nId != camB.nId || camA.strKind != camB.strKind || camA.strSource != camB.strSource ||
            camA.strTrigger != camB.strTrigger || camA.strLine != camB.strLine || camA.strEdge != camB.strEdge ||
            camA.nGrabTimeoutMs != camB.nGrabTimeoutMs || camA.strOrient != camB.strOrient ||
            // 20261128 ZJH 去畸变开关、开着时的标定结果（docs/20 第 4 节）
            camA.lens.bEnabled != camB.lens.bEnabled || (camA.lens.bEnabled && !(camA.lens == camB.lens))) {
            return true;
        }
    }
    return false;
}

// 20261119 ZJH 按方案重开相机
bool AppController::reopenCameras(QString& strErr) {
    // 20261127 ZJH 哪几台相机的图像方向和上次打开时不一样了（改了、撤销了、重做了都走这里）：标定页上留着的图是
    // 旧方向的，走到一半的标定前几个点也是旧方向的，都不能接着用
    for (const Camera& camera : doc() ? doc()->project.listCameras : QList<Camera>()) {
        for (const Camera& cameraOld : std::as_const(m_listCamerasOpened)) {
            // 20261128 ZJH 去畸变开关、用的标定变了同理（图的几何变了）
            if (cameraOld.nId == camera.nId &&
                (cameraOld.strOrient != camera.strOrient || cameraOld.lens.bEnabled != camera.lens.bEnabled ||
                 (camera.lens.bEnabled && !(cameraOld.lens == camera.lens)))) {
                dropOrientStale(camera.nId);
            }
        }
    }
    m_listCamerasOpened = doc() ? doc()->project.listCameras : QList<Camera>();  // 20261126 ZJH 记下这次是照什么开的
    m_timerLive.stop();                                                          // 20261123 ZJH 相机要重开：实时停掉
    m_nLiveCamera = 0;
    m_pCameras.reset();  // 20261123 ZJH 先关旧的（真相机独占，不关新的打不开）
    m_pCameras = std::make_unique<CameraImageSource>();
    // 20261123 ZJH 丢帧、多了一帧、掉线、重连上：报警（相机自己的线程里来，排进界面线程）
    m_pCameras->setAlarmCallback([this](const QString& strAlarm) {
        QMetaObject::invokeMethod(this, [this, strAlarm] { raiseAlarm(strAlarm); }, Qt::QueuedConnection);
    });
    // 20261123 ZJH 生产中相机掉线 = 采集失败：停线，等人复位（重连是自动的，复位前不跑检测）
    m_pCameras->setDisconnectCallback([this](const QString& strWhy) {
        QMetaObject::invokeMethod(
            this,
            [this, strWhy] {
                if (m_bRunning) {
                    stopLine(QStringLiteral("相机掉线：%1").arg(strWhy));
                }
            },
            Qt::QueuedConnection);
    });
    // 20261119 ZJH 没方案
    if (!doc()) {
        return true;
    }
    // 20261128 ZJH 开着去畸变的相机：先生成映射，取到图摆正以后套用（docs/20 第 4 节）。生成不了就让这台相机每一帧都报
    // 取图失败，不能把没校正的图当校正过的给后面（硬规则 8）
    std::map<int, CameraImageSource::FrameFix> mapFixes;
    for (const Camera& camera : doc()->project.listCameras) {
        if (!camera.lens.bEnabled) {
            continue;
        }
        auto pUndistort = std::make_shared<lens::Undistorter>();
        QString strWhy;
        if (!pUndistort->prepare(camera.lens, strWhy)) {
            const QString strFail = QStringLiteral("去畸变用不了：%1").arg(strWhy);
            raiseAlarm(QStringLiteral("%1 %2").arg(camera.strName, strFail));
            mapFixes[camera.nId] = [strFail](const Image&, Image&, QString& strFixErr) {
                strFixErr = strFail;
                return false;
            };
            continue;
        }
        mapFixes[camera.nId] = [pUndistort](const Image& imageIn, Image& imageOut, QString& strFixErr) {
            return pUndistort->apply(imageIn, imageOut, strFixErr);
        };
    }
    m_pCameras->setFrameFixes(std::move(mapFixes));
    // 20261128 ZJH 有打不开的：原来整个相机都关掉，一台的图片文件夹不在（方案从别的电脑拷来），别的相机换了来源也抓不了
    // 图、报的还是那一台的错。现在只报打不开的那几台，并说去哪里重选；打得开的照常用
    if (!m_pCameras->open(doc()->project, strErr)) {
        strErr = QStringLiteral("%1。到用这台相机的拍照位的〔图像源〕里重新选来源").arg(strErr);
        return false;
    }
    return true;
}

// 20261128 ZJH 要用这几台相机前：没开或上次没打开的重开一次，还打不开就说原因
bool AppController::ensureCameras(const QList<int>& listIds, QString& strErr) {
    bool bReopen = !m_pCameras;  // 20261128 ZJH 要不要重开
    for (int nId : listIds) {
        bReopen = bReopen || !m_pCameras->openFailure(nId).isEmpty();
    }
    if (bReopen) {
        QString strIgnored;  // 20261128 ZJH 别的相机打不开不关这里的事，下面只看要用的这几台
        reopenCameras(strIgnored);
    }
    // 20261128 ZJH 没方案时没有相机
    if (!m_pCameras) {
        strErr = QStringLiteral("还没有方案");
        return false;
    }
    for (int nId : listIds) {
        const QString strFailure = m_pCameras->openFailure(nId);
        if (!strFailure.isEmpty()) {
            strErr = QStringLiteral("%1。到〔图像源〕里重新选来源").arg(strFailure);
            return false;
        }
    }
    return true;
}

// ================================================================ 选中

const Station* AppController::currentStation() const {
    if (!doc()) {
        return nullptr;
    }
    for (const Station& station : doc()->project.listStations) {
        for (const Shot& shot : station.listShots) {
            if (shot.nId == m_nShotId) {
                return &station;
            }
        }
    }
    return nullptr;
}

const Shot* AppController::currentShot() const {
    return doc() ? findShot(doc()->project, m_nShotId) : nullptr;
}

const ToolEntry* AppController::currentTool() const {
    const Shot* pShot = currentShot();
    if (!pShot) {
        return nullptr;
    }
    for (const ToolEntry& tool : pShot->listTools) {
        if (tool.nId == m_nToolId) {
            return &tool;
        }
    }
    return nullptr;
}

void AppController::selectShot(int nShotId) {
    m_nShotId = nShotId;
    m_nToolId = 0;
    m_eView = View::Shot;  // 20261119 ZJH 点拍照位名字：右栏变成拍照位设置
    ensureSelection();
    recompute();
    Q_EMIT changed();
}

void AppController::selectTool(int nToolId) {
    m_nToolId = nToolId;
    m_eView = View::Tool;
    Q_EMIT changed();
}

void AppController::setView(View eView) {
    m_eView = eView;
    Q_EMIT changed();
}

// 20261119 ZJH 选中的东西没了：退到第一个拍照位
void AppController::ensureSelection() {
    if (!doc()) {
        m_nShotId = 0;
        m_nToolId = 0;
        return;
    }
    if (!currentShot()) {
        m_nShotId = doc()->project.listStations.isEmpty() || doc()->project.listStations[0].listShots.isEmpty()
                        ? 0
                        : doc()->project.listStations[0].listShots[0].nId;
        m_nToolId = 0;
    }
    if (m_nToolId && !currentTool()) {
        m_nToolId = 0;
    }
}

// 20261119 ZJH 点步骤
void AppController::gotoStep(const QString& strStep) {
    const Shot* pShot = currentShot();
    if (!pShot) {
        return;
    }
    // 20261119 ZJH 运行：只提示
    if (strStep == QStringLiteral("运行")) {
        bool bAllDone = true;
        for (const Step& step : steps()) {
            if (step.strName != QStringLiteral("运行") && !step.bDone) {
                bAllDone = false;
            }
        }
        Q_EMIT toast(bAllDone ? QStringLiteral("都做完了：切到「生产」点「启动」")
                              : QStringLiteral("前面还有步骤没做完，看步骤条上的提示"));
        return;
    }
    for (const ToolEntry& tool : pShot->listTools) {
        if (categoryOf(tool.strType) == strStep) {
            selectTool(tool.nId);
            return;
        }
    }
    Q_EMIT toast(QStringLiteral("还没有「%1」类的工具：从工具库加").arg(strStep));
}

// ================================================================ 钉图和结果

const ShotImages* AppController::pinned() const {
    const auto it = m_mapPinned.constFind(m_nShotId);
    return it == m_mapPinned.cend() ? nullptr : &it.value();
}

const ShotResult* AppController::result() const {
    const auto it = m_mapResults.constFind(m_nShotId);
    return it == m_mapResults.cend() ? nullptr : &it.value();
}

// 20261124 ZJH 钉住的一串有几张
int AppController::burstPinnedCount() const {
    const Shot* pShot = currentShot();
    if (!pShot || pShot->acquire.strMode != QStringLiteral("burst")) {
        return 0;
    }
    return static_cast<int>(m_mapBurstPinned.value(pShot->nId).size());
}

int AppController::burstFrameIndex() const {
    return m_mapBurstFrame.value(m_nShotId, 0);
}

// 20261124 ZJH 换到第几张调
bool AppController::selectBurstFrame(int nIndex) {
    const QList<ShotImages> listBurst = m_mapBurstPinned.value(m_nShotId);
    if (nIndex < 0 || nIndex >= listBurst.size() || nIndex == burstFrameIndex() || m_bRunning) {
        return false;
    }
    m_mapBurstFrame[m_nShotId] = nIndex;
    m_mapPinned[m_nShotId] = listBurst[nIndex];
    recompute();
    Q_EMIT changed();
    return true;
}

// 20261124 ZJH 调机选中的那一件
int AppController::pieceIndexOf(int nShotId, const ShotResult& result) const {
    if (result.listPieces.isEmpty()) {
        return -1;  // 20261124 ZJH 没有件（空盘、没检成）
    }
    const auto itPos = m_mapPiecePos.constFind(nShotId);
    // 20261124 ZJH 没点过：第 1 件
    if (itPos == m_mapPiecePos.cend()) {
        return 0;
    }
    int nBest = 0;
    double dBest = std::numeric_limits<double>::max();
    for (int i = 0; i < result.listPieces.size(); ++i) {
        const std::optional<Pose2D>& pose = result.listPieces[i].pose;
        if (!pose) {
            continue;
        }
        const double dDist = std::hypot(pose->dX - itPos->x(), pose->dY - itPos->y());
        if (dDist < dBest) {
            dBest = dDist;
            nBest = i;
        }
    }
    return nBest;
}

int AppController::currentPieceIndex() const {
    const ShotResult* pResult = result();
    return pResult ? pieceIndexOf(m_nShotId, *pResult) : -1;
}

// 20261124 ZJH 点钉图上的一件
bool AppController::selectPieceAt(const QPointF& ptImage) {
    const ShotResult* pResult = result();
    if (!pResult || pResult->listPieces.size() < 2) {
        return false;  // 20261124 ZJH 单件、没有件：没得选
    }
    // 20261124 ZJH 最近的那件，和件之间最小的间距
    int nBest = -1;
    double dBest = std::numeric_limits<double>::max();
    double dSpacing = std::numeric_limits<double>::max();
    for (int i = 0; i < pResult->listPieces.size(); ++i) {
        const std::optional<Pose2D>& pose = pResult->listPieces[i].pose;
        if (!pose) {
            continue;
        }
        const double dDist = std::hypot(pose->dX - ptImage.x(), pose->dY - ptImage.y());
        if (dDist < dBest) {
            dBest = dDist;
            nBest = i;
        }
        for (int j = i + 1; j < pResult->listPieces.size(); ++j) {
            if (const std::optional<Pose2D>& other = pResult->listPieces[j].pose) {
                dSpacing = std::min(dSpacing, std::hypot(pose->dX - other->dX, pose->dY - other->dY));
            }
        }
    }
    // 20261124 ZJH 点在两件之间的空地上：不算点到
    if (nBest < 0 || dBest > dSpacing / 2 || nBest == currentPieceIndex()) {
        return false;
    }
    const Pose2D& pose = *pResult->listPieces[nBest].pose;
    m_mapPiecePos[m_nShotId] = QPointF(pose.dX, pose.dY);
    Q_EMIT changed();
    return true;
}

const ToolRun* AppController::toolRun(int nToolId) const {
    const ShotResult* pResult = result();
    const int nPiece = currentPieceIndex();  // 20261124 ZJH 一图多件时看选中的那一件
    if (!pResult || nPiece < 0) {
        return nullptr;
    }
    for (const ToolRun& run : pResult->listPieces[nPiece].listTools) {
        if (run.nToolId == nToolId) {
            return &run;
        }
    }
    return nullptr;
}

// 20261119 ZJH 抓一帧
bool AppController::grab(QString& strErr) {
    // 20261124 ZJH 抓图换钉图：工程师
    if (!can(UserLevel::Engineer, strErr)) {
        return false;
    }
    const Shot* pShot = currentShot();
    // 20261119 ZJH 没有拍照位
    if (!pShot) {
        strErr = QStringLiteral("还没有方案");
        return false;
    }
    // 20261119 ZJH 生产中相机归生产用
    if (m_bRunning) {
        strErr = QStringLiteral("生产中不能抓图，先停止");
        return false;
    }
    // 20261119 ZJH 相机没打开；20261128 ZJH 只看这个拍照位用的相机（别的相机打不开不拦这里抓图）
    if (!ensureCameras(shotCameraIds(*pShot), strErr)) {
        return false;
    }
    std::optional<ParamSet> optSource;  // 20261119 ZJH 图像源参数（曝光、增益、相机）
    for (const ToolEntry& tool : pShot->listTools) {
        if (tool.strType == QStringLiteral("source")) {
            optSource = paramsOf(tool);
            break;
        }
    }
    syncFilmSimAxis();  // 20261126 ZJH 阵列拍照位用模拟蓝膜相机时：按 PLC 现在的轴位出图
    syncAlignSimPoseOf(currentShot(), currentStation());  // 20261126 ZJH 对位模拟相机同理（轴位和角度）
    ShotImages images;
    const ParamSet* pSourceParams = optSource ? &*optSource : nullptr;
    // 20261124 ZJH 连拍：软触发连取一串钉住，先在第 1 张上调
    if (pShot->acquire.strMode == QStringLiteral("burst")) {
        QList<ShotImages> listBurst;
        if (!m_pCameras->beginBurst(*pShot, pSourceParams, pShot->acquire.nCount, strErr)) {
            return false;
        }
        for (int i = 0; i < pShot->acquire.nCount; ++i) {
            std::optional<Frame> frame = m_pCameras->nextBurstFrame(*pShot, pSourceParams, 2000, strErr);
            if (!frame) {
                m_pCameras->endBurst(*pShot);
                strErr = QStringLiteral("连拍第 %1 张取不到：%2").arg(i + 1).arg(strErr);
                return false;
            }
            listBurst.append(ShotImages{*frame});
        }
        m_pCameras->endBurst(*pShot);
        m_mapBurstPinned[pShot->nId] = listBurst;
        m_mapBurstFrame[pShot->nId] = 0;
        images = listBurst.first();
    } else if (const QList<std::pair<int, ParamSet>> listSegments = segmentSources(*pShot); !listSegments.isEmpty()) {
        // 20261125 ZJH 按相机分段：逐台按各自图像源的参数取
        QList<std::pair<int, const ParamSet*>> listCameras;
        for (const auto& [nCameraId, params] : listSegments) {
            listCameras.append({nCameraId, &params});
        }
        if (!m_pCameras->grabSegments(*pShot, listCameras, 2000, images, strErr)) {
            return false;
        }
        m_mapBurstPinned.remove(pShot->nId);
    } else if (!m_pCameras->grab(*pShot, pSourceParams, 2000, images, strErr)) {
        // 20261119 ZJH 取图失败或超时
        return false;
    } else {
        m_mapBurstPinned.remove(pShot->nId);  // 20261124 ZJH 不是连拍了：不留一串
    }
    m_mapPinned[pShot->nId] = images;
    pinGrabPose(pShot->nId);                               // 20261127 ZJH 对位：这张图是相机 / 平台在哪拍的
    m_mapPinnedSig[pShot->nId] = cameraSignature(*pShot);  // 20261119 ZJH 以后相机或来源换了，这张钉图就不作数
    m_nTrainViewTool = 0;                                  // 20261120 ZJH 换了图，钉着的不再是训练图
    recompute();
    rememberHistory(pShot->nId, m_mapResults.value(pShot->nId));
    Q_EMIT changed();
    return true;
}

// 20261120 ZJH 获取训练图像
bool AppController::showTrainImage(QString& strErr) {
    const Shot* pShot = currentShot();
    const ToolEntry* pTool = currentTool();
    if (!pShot || !pTool || !isMatchToolType(pTool->strType)) {
        strErr = QStringLiteral("先选中一个轮廓匹配");
        return false;
    }
    const QByteArray baPng = paramsOf(*pTool).models().value(QStringLiteral("tri"));
    // 20261120 ZJH 没存过（还没训练，或者是存训练图以前训练的）
    if (baPng.isEmpty()) {
        strErr = QStringLiteral("还没有训练图：在要用的图上训练一次就有了");
        return false;
    }
    QString strWhy;
    const Image img = decodeImageBytes(baPng, strWhy);
    if (img.isNull()) {
        strErr = QStringLiteral("训练图坏了（%1），重新训练一次").arg(strWhy);
        return false;
    }
    Frame frame;
    frame.image = img;
    frame.nCameraId = toolCameraId(*pShot, pTool->nId);
    frame.strSourceName = QStringLiteral("「%1」的训练图").arg(pTool->strName);
    m_mapPinned[pShot->nId] = ShotImages{frame};
    m_mapPinnedPose.remove(pShot->nId);  // 20261127 ZJH 训练图不是现在拍的：没有“拍的时候轴位在哪”
    m_mapPinnedSig[pShot->nId] = cameraSignature(*pShot);
    m_nTrainViewTool = pTool->nId;
    recompute();
    Q_EMIT changed();
    return true;
}

// 20261119 ZJH 当前拍照位实际取图的第一台相机是不是合成图
bool AppController::canGrabBad() {
    const Shot* pShot = currentShot();
    // 20261119 ZJH 没有拍照位
    if (!pShot || !doc()) {
        return false;
    }
    const int nCameraId = currentCameraId();  // 20261119 ZJH 实际取图用的相机；20261125 ZJH 分段时是当前这段的
    // 20261119 ZJH 一台都没设
    if (nCameraId <= 0) {
        return false;
    }
    for (const Camera& camera : doc()->project.listCameras) {
        if (camera.nId == nCameraId) {
            return camera.strKind == QStringLiteral("sim") && camera.strSource.startsWith(QStringLiteral("synth:"));
        }
    }
    return false;  // 20261119 ZJH 相机不存在
}

// 20261119 ZJH 来一件不良
bool AppController::grabBad(QString& strErr) {
    if (!canGrabBad() || !m_pCameras) {
        strErr = QStringLiteral("只有模拟相机能来一件不良");
        return false;
    }
    if (auto* pSynth = dynamic_cast<SynthCamera*>(m_pCameras->camera(currentCameraId()))) {
        pSynth->requestBadNext();
    }
    return grab(strErr);
}

// 20261119 ZJH 记最近 20 拍
void AppController::rememberHistory(int nShotId, const ShotResult& result) {
    const int nPiece = pieceIndexOf(nShotId, result);  // 20261124 ZJH 一图多件记选中的那一件
    if (nPiece < 0) {
        return;
    }
    QList<QList<ToolRun>>& listHistory = m_mapHistory[nShotId];
    // 20261126 ZJH 评审改：历史只给判定“按最近 20 件定”取数用，图像预处理处理后的整图不留（20 拍就是 20 张整图）
    QList<ToolRun> listRuns = result.listPieces[nPiece].listTools;
    for (ToolRun& run : listRuns) {
        run.result.optImage.reset();
    }
    listHistory.append(listRuns);
    while (listHistory.size() > s_nHistory) {
        listHistory.removeFirst();
    }
}

// 20261119 ZJH 拍照位实际取图用的相机：图像源里指定了相机就只算那台，否则算拍照位设置里的全部
QList<int> AppController::shotCameraIds(const Shot& shot) {
    QList<int> listIds = shot.acquire.listCameraIds;  // 20261119 ZJH 拍照位设置里的相机
    // 20261125 ZJH 按相机分段：各段的相机
    const QList<std::pair<int, ParamSet>> listSegments = segmentSources(shot);
    if (!listSegments.isEmpty()) {
        listIds.clear();
        for (const auto& [nCameraId, params] : listSegments) {
            listIds.append(nCameraId);
        }
        return listIds;
    }
    for (const ToolEntry& tool : shot.listTools) {
        // 20261119 ZJH 第一个图像源说了算（和取图方一致）
        if (tool.strType == QStringLiteral("source")) {
            const int nChosen = static_cast<int>(paramsOf(tool).number(QStringLiteral("camera")));
            if (nChosen > 0) {
                listIds = {nChosen};
            }
            break;
        }
    }
    return listIds;
}

// 20261125 ZJH 工具那段的相机
int AppController::toolCameraId(const Shot& shot, int nToolId) {
    const QList<std::pair<int, ParamSet>> listSegments = segmentSources(shot);
    // 20261125 ZJH 不分段：取图的第一台
    if (listSegments.isEmpty()) {
        return shotCameraIds(shot).value(0);
    }
    int nCameraId = listSegments.first().first;  // 20261125 ZJH 走到这里时所在段的相机；段前的工具算第一段
    for (const ToolEntry& tool : shot.listTools) {
        if (tool.strType == QStringLiteral("source")) {
            const int nChosen = static_cast<int>(paramsOf(tool).number(QStringLiteral("camera")));
            if (nChosen > 0) {
                nCameraId = nChosen;
            }
        }
        if (tool.nId == nToolId) {
            return nCameraId;
        }
    }
    return listSegments.first().first;  // 20261125 ZJH 没选工具：第一段
}

int AppController::currentCameraId() {
    const Shot* pShot = currentShot();
    const ToolEntry* pTool = currentTool();
    return pShot ? toolCameraId(*pShot, pTool ? pTool->nId : 0) : 0;
}

const Frame* AppController::pinnedFrame() {
    const ShotImages* pImages = pinned();
    // 20261125 ZJH 没钉图
    if (!pImages || pImages->isEmpty()) {
        return nullptr;
    }
    // 20261125 ZJH 按相机分段：当前工具那段相机的那张
    if (currentShot() && !segmentSources(*currentShot()).isEmpty()) {
        const int nCameraId = currentCameraId();
        for (const Frame& frame : *pImages) {
            if (frame.nCameraId == nCameraId) {
                return &frame;
            }
        }
        return nullptr;  // 20261125 ZJH 钉图里没有这台的图：不拿别的相机的图凑（框会摆错图）
    }
    return &pImages->first();
}

// 20261126 ZJH 调机画面显示的图：当前工具看到的那张（见头文件）
Image AppController::viewImage() {
    const Shot* pShot = currentShot();
    const ToolEntry* pTool = currentTool();
    // 20261126 ZJH 没选工具：就是钉住的那张
    if (!pShot || !pTool) {
        const Frame* pFrame = pinnedFrame();
        return pFrame ? pFrame->image : Image();
    }
    return imageSeenBy(*pShot, pTool->nId, true);
}

// 20261126 ZJH 某个工具看到的图（见头文件）
Image AppController::imageSeenBy(const Shot& shot, int nToolId, bool bOwnOutput) {
    const Frame* pFrame = pinnedFrame();
    if (!pFrame) {
        return Image();  // 20261126 ZJH 没钉图
    }
    const ToolEntry* pTool = nullptr;
    for (const ToolEntry& tool : shot.listTools) {
        pTool = tool.nId == nToolId ? &tool : pTool;
    }
    const ShotResult* pResult = result();
    // 20261126 ZJH 没有这个工具、钉图上还没跑过：就是钉住的那张；评审改：图像源总是看拍到的原图（和执行器一样）
    if (!pTool || !pResult || currentPieceIndex() < 0 || pTool->strType == QStringLiteral("source")) {
        return pFrame->image;
    }
    const QList<ToolRun>& listRuns = pResult->listPieces[currentPieceIndex()].listTools;
    const auto runOf = [&](int nId) -> const ToolRun* {
        for (const ToolRun& run : listRuns) {
            if (run.nToolId == nId) {
                return &run;
            }
        }
        return nullptr;
    };
    // 20261126 ZJH 选中的是图像预处理：看它处理后的效果。圆环展开不这样：选中它时要在展开前的图上摆圆环，
    // 展开后的样子选它后面的工具看
    if (const ToolRun* pOwn = bOwnOutput && pTool->strType == QStringLiteral("preprocess") ? runOf(nToolId) : nullptr;
        pOwn && pOwn->result.ok() && pOwn->result.optImage) {
        return *pOwn->result.optImage;
    }
    const int nSegCamera = !segmentSources(shot).isEmpty() ? toolCameraId(shot, nToolId) : 0;  // 20261126 ZJH 分段
    // 20261126 ZJH 钉图上排在这个工具前面的（按拍照位里的先后；分段时只看本段；还没跑过的新工具跳过）
    QList<ToolRun> listEarlier;
    for (const ToolEntry& tool : shot.listTools) {
        if (tool.nId == nToolId) {
            break;
        }
        const ToolRun* pRun = runOf(tool.nId);
        if (pRun && !(nSegCamera > 0 && pRun->nCameraId != nSegCamera)) {
            listEarlier.append(*pRun);
        }
    }
    const ShotImages imagesSeen = imagesAfter(ShotImages{*pFrame}, listEarlier);
    // 20261126 ZJH 前面的图像预处理没处理成（没有图给它）：画面上还是显示钉住的那张，原因在工具列表里
    return imagesSeen.isEmpty() ? pFrame->image : imagesSeen.first().image;
}

// 20261126 ZJH 调机画面现在显示的图是哪个坐标（见头文件）：当前工具在钉图上那一次是在哪张图里量的
int AppController::viewSpaceId() {
    const Shot* pShot = currentShot();
    const ToolEntry* pTool = currentTool();
    if (!pShot || !pTool) {
        return 0;
    }
    if (const ToolRun* pRun = toolRun(pTool->nId)) {
        return pRun->nSpaceId;
    }
    // 20261126 ZJH 评审改：刚插进来、还没跑过的工具：按排在它前面的工具算（不然图已经是展开后的，
    // 画的还是原图上的东西）
    QList<ToolRun> listEarlier;
    for (const ToolEntry& tool : pShot->listTools) {
        if (tool.nId == pTool->nId) {
            break;
        }
        if (const ToolRun* pRun = toolRun(tool.nId)) {
            listEarlier.append(*pRun);
        }
    }
    return pTool->strType == QStringLiteral("source") ? 0 : imageSpaceAfter(listEarlier);
}

// 20261125 ZJH 按相机分段的图像源：指定了相机的图像源（相机号、参数），不到两个返回空
QList<std::pair<int, ParamSet>> AppController::segmentSources(const Shot& shot) {
    QList<std::pair<int, ParamSet>> listSources;
    for (const ToolEntry& tool : shot.listTools) {
        if (tool.strType == QStringLiteral("source")) {
            const ParamSet params = paramsOf(tool);
            const int nCameraId = static_cast<int>(params.number(QStringLiteral("camera")));
            if (nCameraId > 0) {
                listSources.append({nCameraId, params});
            }
        }
    }
    // 20261125 ZJH 两个图像源用了同一台相机：不算分段（执行器会明确报参数错）
    for (qsizetype i = 0; i < listSources.size(); ++i) {
        for (qsizetype k = i + 1; k < listSources.size(); ++k) {
            if (listSources[i].first == listSources[k].first) {
                return {};
            }
        }
    }
    return listSources.size() >= 2 ? listSources : QList<std::pair<int, ParamSet>>{};
}

// 20261119 ZJH 拍照位取图用的相机和来源拼成一串，钉图靠它判断还作不作数
QString AppController::cameraSignature(const Shot& shot) {
    QString strSig;  // 20261119 ZJH 形如 "3=sim|synth:φ8 小件;"
    for (int nId : shotCameraIds(shot)) {
        QString strSource;  // 20261119 ZJH 这台相机的种类和来源；相机不存在时为空
        if (doc()) {
            for (const Camera& camera : doc()->project.listCameras) {
                if (camera.nId == nId) {
                    strSource = camera.strKind + QLatin1Char('|') + camera.strSource;
                    // 20261127 ZJH 图像方向改了，钉着的图是按原来的方向摆的，也不作数了（缺省方向不写，串和以前一样）
                    if (camera.strOrient != Camera{}.strOrient) {
                        strSource += QLatin1Char('|') + camera.strOrient;
                    }
                }
            }
        }
        strSig += QStringLiteral("%1=%2;").arg(nId).arg(strSource);
    }
    return strSig;
}

// 20261119 ZJH 钉图作废：拍照位没了，或者它的相机、来源和抓这张图时不一样了
void AppController::dropStalePinned() {
    QList<int> listShotIds = m_mapPinned.keys();  // 20261119 ZJH 手上有东西的拍照位
    listShotIds += m_mapResults.keys();
    listShotIds += m_mapHistory.keys();
    for (int nShotId : listShotIds) {
        const Shot* pShot = doc() ? findShot(doc()->project, nShotId) : nullptr;
        const bool bHasPinned = m_mapPinned.contains(nShotId);
        // 20261119 ZJH 拍照位还在，而且没钉图（没有可作废的）或者钉图来源没变：留着
        if (pShot && (!bHasPinned || m_mapPinnedSig.value(nShotId) == cameraSignature(*pShot))) {
            continue;
        }
        m_mapPinned.remove(nShotId);
        m_mapPinnedPose.remove(nShotId);  // 20261127 ZJH 钉图没了，配给它的轴位也不要了
        m_mapPinnedSig.remove(nShotId);
        // 20261127 ZJH 抓的那一串（连拍）也是按原来的相机、来源、图像方向抓的：一起不要，不然还能从里面挑一张钉回来（评审改）
        m_mapBurstPinned.remove(nShotId);
        m_mapBurstFrame.remove(nShotId);
        m_mapResults.remove(nShotId);
        m_mapHistory.remove(nShotId);
    }
}

// 20261119 ZJH 钉图上重算
void AppController::recompute() {
    const Shot* pShot = currentShot();
    if (!pShot || !doc()) {
        return;
    }
    const ShotImages images = m_mapPinned.value(pShot->nId);  // 20261119 ZJH 没钉图时空着跑：各工具报“没有图”
    m_mapResults[pShot->nId] =
        m_pExec->run(*doc(), currentRecipeNo(), pShot->nId, images, Deadline(5000), pinnedPoseOf(pShot->nId));
}

// 20261119 ZJH 文档变了（撤销、重做、切品种）
void AppController::onDocumentChanged() {
    if (m_bInCommit) {
        return;  // 20261119 ZJH 提交自己会重算
    }
    // 20261129 ZJH 撤销、重做“新建方案”时方案没了 / 回来了：调机中标记跟着放掉 / 再占上
    if (QString strTuneErr; !syncTuning(strTuneErr)) {
        raiseAlarm(QStringLiteral("调机中标记没占上，上位机接口这时能改参数：%1").arg(strTuneErr));
    }
    // 20261123 ZJH 生产中（PLC 换品种会走到这里）：相机、钉图都不能动，检测线程正用着相机；只刷新界面
    if (m_bRunning) {
        m_bChangedWhileRunning = true;  // 20261123 ZJH 停止后再按新品种重算钉图
        Q_EMIT changed();
        return;
    }
    if (!doc()) {
        m_mapPinned.clear();
        m_mapPinnedPose.clear();
        m_mapPinnedSig.clear();
        m_mapResults.clear();
        m_mapHistory.clear();
        m_nShotId = 0;
        m_nToolId = 0;
        refreshPlc();  // 20261123 ZJH 没方案了：断开 PLC
        Q_EMIT changed();
        return;
    }
    ensureSelection();
    refreshPlc();  // 20261123 ZJH 撤销可能改了 PLC 设置、工位基址
    QString strErr;
    // 20261119 ZJH 撤销可能改了相机设置；打不开要报警，不能悄悄没相机。
    // 20261126 ZJH 和取图有关的设置没变（撤销的是拖框、标定、改像素当量这些）就不重开
    if ((!m_pCameras || grabSetupChanged(doc()->project.listCameras, m_listCamerasOpened)) && !reopenCameras(strErr)) {
        raiseAlarm(strErr);
    }
    dropStalePinned();
    recompute();
    Q_EMIT changed();
}

// 20261119 ZJH 步骤条（判据照原型 steps()）
QList<AppController::Step> AppController::steps() const {
    QList<Step> listSteps;
    const Shot* pShot = currentShot();
    if (!pShot) {
        return listSteps;
    }
    const ShotResult* pResult = result();
    const auto runOf = [&](int nId) -> const ToolRun* { return toolRun(nId); };
    const auto toolsOf = [&](const QString& strCat) {
        QList<const ToolEntry*> list;
        for (const ToolEntry& tool : pShot->listTools) {
            if (categoryOf(tool.strType) == strCat) {
                list << &tool;
            }
        }
        return list;
    };
    // 20261119 ZJH 相机：有钉图
    const bool bHasImage = pinned() != nullptr;
    Step stepCamera{QStringLiteral("相机"), bHasImage, false, bHasImage ? QString() : QStringLiteral("抓一帧")};
    // 20261126 ZJH 评审改：图像预处理没处理成也算这一步有问题（不然“相机”是绿的，后面的工具报“没有图”看不出是谁的事）
    for (const ToolEntry& tool : pShot->listTools) {
        const ToolRun* pRun = toolProducesImage(tool.strType) ? runOf(tool.nId) : nullptr;
        if (bHasImage && pRun && !pRun->result.ok()) {
            stepCamera.bDone = false;
            stepCamera.bBad = true;
            stepCamera.strHint = QStringLiteral("%1：%2").arg(tool.strName, pRun->result.strReason);
            break;
        }
    }
    listSteps.append(stepCamera);
    // 20261119 ZJH 定位、测量：有这类工具且都成功；有失败的标红并说原因
    for (const auto& [strCat, strAdd] : {std::pair{QStringLiteral("定位"), QStringLiteral("加「轮廓匹配」")},
                                         std::pair{QStringLiteral("测量"), QStringLiteral("加「找圆」「卡尺」")}}) {
        Step step{strCat, false, false, strAdd};
        const QList<const ToolEntry*> listTools = toolsOf(strCat);
        if (!listTools.isEmpty()) {
            step.bDone = true;
            step.strHint.clear();
            for (const ToolEntry* pTool : listTools) {
                const ToolRun* pRun = runOf(pTool->nId);
                if (!pRun || !pRun->result.ok()) {
                    step.bDone = false;
                    step.bBad = true;
                    step.strHint =
                        pRun ? QStringLiteral("%1：%2").arg(pTool->strName, pRun->result.strReason) : QString();
                    break;
                }
            }
        }
        listSteps.append(step);
    }
    // 20261119 ZJH 判定：有判定工具、有项、每项都过
    {
        Step step{QStringLiteral("判定"), false, false, QStringLiteral("加「判定」")};
        const QList<const ToolEntry*> listJudge = toolsOf(QStringLiteral("判定"));
        if (!listJudge.isEmpty()) {
            const ToolRun* pRun = runOf(listJudge.first()->nId);
            const QList<JudgedItem> listItems = pRun ? pRun->result.listJudged : QList<JudgedItem>();
            int nNoLimit = 0, nFail = 0;
            for (const JudgedItem& item : listItems) {
                if (item.bOn && !item.bHasLimits) {
                    ++nNoLimit;
                } else if (!item.bPass) {
                    ++nFail;
                }
            }
            step.bDone = !listItems.isEmpty() && nNoLimit == 0 && nFail == 0;
            step.bBad = nFail > 0;
            step.strHint = nNoLimit
                               ? QStringLiteral("定上下限")
                               : (nFail ? QStringLiteral("有 %1 项没过").arg(nFail)
                                        : (listItems.isEmpty() ? QStringLiteral("前面还没有可判定的数") : QString()));
        }
        listSteps.append(step);
    }
    // 20261119 ZJH 输出：有发送结果且测过连通
    {
        Step step{QStringLiteral("输出"), false, false, QStringLiteral("加「发送结果」")};
        const QList<const ToolEntry*> listSend = toolsOf(QStringLiteral("输出"));
        if (!listSend.isEmpty()) {
            const bool bTested =
                const_cast<AppController*>(this)->paramsOf(*listSend.first()).boolean(QStringLiteral("tested"));
            step.bDone = bTested;
            step.strHint = bTested ? QString() : QStringLiteral("测试 PLC 连接");
        }
        listSteps.append(step);
    }
    // 20261119 ZJH 运行：前面都做完
    bool bAll = true;
    for (const Step& step : listSteps) {
        bAll = bAll && step.bDone;
    }
    listSteps.append({QStringLiteral("运行"), bAll, false,
                      bAll ? QStringLiteral("可以去生产启动") : QStringLiteral("前面还没做完")});
    Q_UNUSED(pResult);
    return listSteps;
}

// ================================================================ 工具

ITool* AppController::toolImpl(const ToolEntry& tool) {
    QString strErr;
    return m_pExec->instance(tool, strErr);
}

ParamSet AppController::paramsOf(const ToolEntry& tool) {
    ITool* pImpl = toolImpl(tool);
    if (!pImpl || !doc() || !doc()->mapRecipes.contains(currentRecipeNo())) {
        return ParamSet();
    }
    return ShotExecutor::paramsOf(doc()->mapRecipes.value(currentRecipeNo()), tool, *pImpl);
}

// 20261119 ZJH 已训练的定位工具
bool AppController::isTrainedLocator(const Document& doc, int nRecipeNo, const ToolEntry& tool) {
    ITool* pImpl = toolImpl(tool);
    if (!pImpl || !pImpl->isLocator()) {
        return false;
    }
    const JsonNode params = doc.mapRecipes.value(nRecipeNo).mapToolParams.value(tool.nId, JsonNode::object());
    return pImpl->isTrained(params);  // 20261123 ZJH 多模板时有一个模板训练过就算
}

// 20261119 ZJH 钉图上各定位工具找到的位姿
QMap<int, Pose2D> AppController::locatorPoses(const Document& doc, int nRecipeNo, int nShotId) {
    QMap<int, Pose2D> mapPoses;
    const auto itPinned = m_mapPinned.constFind(nShotId);
    if (itPinned == m_mapPinned.cend() || !findShot(doc.project, nShotId)) {
        return mapPoses;
    }
    const ShotResult result =
        m_pExec->run(doc, nRecipeNo, nShotId, itPinned.value(), Deadline(5000), pinnedPoseOf(nShotId));
    const int nPiece = pieceIndexOf(nShotId, result);  // 20261124 ZJH 一图多件看选中的那一件
    if (nPiece < 0) {
        return mapPoses;
    }
    for (const ToolRun& run : result.listPieces[nPiece].listTools) {
        if (run.result.ok() && run.result.pose) {
            mapPoses.insert(run.nToolId, *run.result.pose);
        }
    }
    return mapPoses;
}

// 20261119 ZJH 重挂跟随框：每个有框的工具跟随排在它前面最近的已训练定位工具，按钉图上的位姿换算，图上位置不动
void AppController::relinkFrames(Document& doc, int nRecipeNo, int nShotId, const QMap<int, Pose2D>& mapOldPoses) {
    const Shot* pShot = findShot(doc.project, nShotId);
    if (!pShot || !doc.mapRecipes.contains(nRecipeNo)) {
        return;
    }
    const QMap<int, Pose2D> mapNewPoses = locatorPoses(doc, nRecipeNo, nShotId);  // 20261119 ZJH 改完之后的位姿
    const ShotImages images = m_mapPinned.value(nShotId);
    const QList<ToolEntry> listTools = pShot->listTools;  // 20261119 ZJH 复制一份，下面要改 doc
    for (const ToolEntry& tool : listTools) {
        ITool* pImpl = toolImpl(tool);
        const FrameKeys keys = pImpl ? pImpl->frameKeys() : FrameKeys{};
        // 20261119 ZJH 没有框的工具不管
        if (keys.isEmpty()) {
            continue;
        }
        JsonNode params = doc.mapRecipes[nRecipeNo].mapToolParams.value(tool.nId, JsonNode::object());
        // 20261122 ZJH 框是可选的（轮廓匹配的搜索范围）且没画（全图找）：不跟随，按图像坐标
        if (!keys.strGroup.isEmpty() && !hasPlacedFrameBox(params, keys)) {
            const JsonNode* pOld = params.find(QStringLiteral("frame"));
            // 20261122 ZJH 原来跟着谁：改成图像坐标；没写过 frame 或已经是图像坐标就不动（不往老方案里平白加键）
            if (pOld && pOld->isString() && FrameRef::fromParam(pOld->toString()).nLocatorId) {
                params.set(QStringLiteral("frame"), JsonNode::string(QStringLiteral("image")));
                doc.mapRecipes[nRecipeNo].mapToolParams.insert(tool.nId, params);
            }
            continue;
        }
        const JsonNode* pFrame = params.find(QStringLiteral("frame"));
        const FrameRef frameNow = FrameRef::fromParam(pFrame && pFrame->isString() ? pFrame->toString() : QString());
        const FrameRef frameWant = expectedFrame(
            *findShot(doc.project, nShotId), tool.nId,
            [&](const ToolEntry& entry) { return isTrainedLocator(doc, nRecipeNo, entry); },
            [&](const ToolEntry& entry) { return static_cast<int>(paramsOf(entry).number(QStringLiteral("camera"))); });
        std::optional<Pose2D> optOld;  // 20261119 ZJH 框现在所在坐标系的位姿（图像坐标系为空）
        std::optional<Pose2D> optNew;  // 20261119 ZJH 框应在坐标系的位姿
        bool bCanConvert = true;       // 20261119 ZJH 两个位姿都知道才能换算
        // 20261119 ZJH 框还没摆过（新插的工具）：用图中心（图像坐标），再换到该跟随的坐标系
        if (!hasPlacedFrameBox(params, keys)) {
            // 20261126 ZJH 摆在这个工具看到的那张图的中心：排在圆环展开后面的是展开后的图（比原图矮得多，
            // 按原图的中心摆就摆到图外面去了）；不是当前拍照位、还没跑过时用钉住的图
            Image img = images.isEmpty() ? Image() : images.first().image;
            const Shot* pShotEdited = findShot(doc.project, nShotId);
            if (const Image imgSeen =
                    pShotEdited && nShotId == currentShotId() ? imageSeenBy(*pShotEdited, tool.nId, false) : Image();
                !imgSeen.isNull()) {
                img = imgSeen;
            }
            const QList<ParamDecl> listDecls = pImpl->params();
            double dX = 450, dY = 290;
            for (const ParamDecl& decl : listDecls) {
                if (decl.strKey == keys.strX && decl.def.isNumber()) {
                    dX = decl.def.toNumber();
                }
                if (decl.strKey == keys.strY && decl.def.isNumber()) {
                    dY = decl.def.toNumber();
                }
            }
            if (!img.isNull()) {
                dX = img.width() / 2.0;
                dY = img.height() / 2.0;
            }
            params.set(keys.strX, JsonNode::number(dX));
            params.set(keys.strY, JsonNode::number(dY));
            // 20261126 ZJH 评审改：圆环展开的「从哪开始」是跟随的角度：还没存过的话先把缺省值（180°）写上，
            // 下面换到定位坐标系时才是从 180° 换，不是从 0° 换。只对角度键不叫 angle 的工具这样做：
            // 卡尺、找线这些原来的行为不动（待确认 412）
            if (!keys.strAngle.isEmpty() && keys.strAngle != QStringLiteral("angle") && !params.find(keys.strAngle)) {
                for (const ParamDecl& decl : listDecls) {
                    if (decl.strKey == keys.strAngle && decl.def.isNumber()) {
                        params.set(keys.strAngle, decl.def);
                    }
                }
            }
            params.set(QStringLiteral("frame"), JsonNode::string(QStringLiteral("image")));
        } else if (frameNow.nLocatorId) {
            if (mapOldPoses.contains(frameNow.nLocatorId)) {
                optOld = mapOldPoses.value(frameNow.nLocatorId);
            } else {
                bCanConvert = false;
            }
        }
        if (frameWant.nLocatorId) {
            if (mapNewPoses.contains(frameWant.nLocatorId)) {
                optNew = mapNewPoses.value(frameWant.nLocatorId);
            } else {
                bCanConvert = false;
            }
        }
        // 20261119 ZJH 老参数里可能没有 frame：按图像坐标
        if (!params.find(QStringLiteral("frame")) || !params.find(QStringLiteral("frame"))->isString()) {
            params.set(QStringLiteral("frame"), JsonNode::string(QStringLiteral("image")));
        }
        const bool bFrameSame = FrameRef::fromParam(params.find(QStringLiteral("frame"))->toString()) == frameWant;
        // 20261119 ZJH 坐标系和位姿都没变：不动
        if (bFrameSame && optOld == optNew) {
            if (!(params == doc.mapRecipes[nRecipeNo].mapToolParams.value(tool.nId))) {
                doc.mapRecipes[nRecipeNo].mapToolParams.insert(tool.nId, params);
            }
            continue;
        }
        // 20261119 ZJH 位姿不全（定位在钉图上没找到，例如复制来的品种还没重新训练）：不动框，局部坐标留着，
        // 等定位重新找到时照样跟着走。只有原来跟随的定位工具已经被删掉了，才改挂到该跟的坐标系（不换算，框可能要重摆）
        if (!bCanConvert) {
            const bool bLocatorGone = frameNow.nLocatorId && !findTool(doc.project, frameNow.nLocatorId);
            if (!bFrameSame && bLocatorGone) {
                params.set(QStringLiteral("frame"), JsonNode::string(frameWant.toParam()));
            }
            doc.mapRecipes[nRecipeNo].mapToolParams.insert(tool.nId, params);
            continue;
        }
        // 20261123 ZJH 还跟着同一个定位工具、只是它在钉图上的位姿变了，而它是多模板的：框不换算（几个模板共用，
        // 按这张图上用上的模板换算，别的模板找到的件上框就偏了）。改的是哪个模板的定位点，就只影响那个模板
        if (bFrameSame && frameNow.nLocatorId) {
            if (const ToolEntry* pLocator = findTool(doc.project, frameNow.nLocatorId)) {
                ITool* pLocImpl = toolImpl(*pLocator);
                const JsonNode locParams =
                    doc.mapRecipes.value(nRecipeNo).mapToolParams.value(pLocator->nId, JsonNode::object());
                if (pLocImpl && !pLocImpl->rebaseFollowersOnPoseChange(locParams)) {
                    doc.mapRecipes[nRecipeNo].mapToolParams.insert(tool.nId, params);
                    continue;
                }
            }
        }
        doc.mapRecipes[nRecipeNo].mapToolParams.insert(tool.nId,
                                                       rebaseGeometry(params, keys, optOld, optNew, frameWant));
    }
}

// 20261119 ZJH 提交一次修改
bool AppController::commit(const QString& strName, const Session::EditFn& fnEdit, QString& strErr,
                           const QString& strMergeKey) {
    if (!doc()) {
        strErr = QStringLiteral("还没有方案");
        return false;
    }
    // 20261124 ZJH 调机改东西：工程师
    if (!can(UserLevel::Engineer, strErr)) {
        return false;
    }
    // 20261124 ZJH 方案锁了：改结构（project.json 里的东西）要先输方案口令；品种参数不管（管理员不受锁）
    const bool bLockGuard = projectLocked() && !m_bProjectUnlocked && level() < UserLevel::Admin;
    const Project projectBefore = doc()->project;
    if (m_bRunning) {
        strErr = QStringLiteral("生产中不能改，先停止");
        return false;
    }
    const int nRecipeNo = currentRecipeNo();
    const int nShotId = m_nShotId;
    QMap<int, Pose2D> mapOldPoses;  // 20261119 ZJH 改之前钉图上的定位位姿
    if (const ShotResult* pResult = result(); pResult && currentPieceIndex() >= 0) {
        for (const ToolRun& run : pResult->listPieces[currentPieceIndex()].listTools) {
            if (run.result.ok() && run.result.pose) {
                mapOldPoses.insert(run.nToolId, *run.result.pose);
            }
        }
    }
    const QList<Camera> listCamerasBefore = doc()->project.listCameras;
    m_bInCommit = true;
    const bool bOk = m_session.execute(
        strName,
        [&](Document& docEdit, QString& strWhy) {
            if (!fnEdit(docEdit, strWhy)) {
                return false;
            }
            relinkFrames(docEdit, nRecipeNo, nShotId, mapOldPoses);
            // 20261124 ZJH 方案锁着、动了结构：不让改
            if (bLockGuard && !(docEdit.project == projectBefore)) {
                strWhy = QStringLiteral("方案锁了：%1 要改方案结构，先点顶栏〔解锁方案〕输方案口令").arg(strName);
                return false;
            }
            return true;
        },
        strErr, strMergeKey);
    m_bInCommit = false;
    if (!bOk) {
        return false;
    }
    // 20261124 ZJH 操作记录。20261126 ZJH 按住拖动（合并键 "hold:" 开头）并进上一步的不再记：
    // 拖一次曝光拖动条每 120 毫秒下发一次，原来一次拖动记几十条一样的
    // （是不是并进了上一步问 Session，不拿步数前后比：撤销栈到内存上限时另起一步步数也不变；评审改）
    if (!(Session::isHoldKey(strMergeKey) && m_session.lastExecuteMerged())) {
        logOp(strName);
    }
    ensureSelection();
    m_mapHistory.remove(nShotId);  // 20261119 ZJH 参数变了，以前各拍的测量不再代表现在的设置（按最近 20 件定会重新取）
    // 20261119 ZJH 相机设置变了：重开。
    // 20261126 ZJH 只看和取图有关的（见 grabSetupChanged）：不然在标定页拖一下框就把所有相机关开一遍（评审发现）
    if (doc() && grabSetupChanged(doc()->project.listCameras, listCamerasBefore)) {
        QString strCamErr;
        if (!reopenCameras(strCamErr)) {
            raiseAlarm(strCamErr);
        }
    }
    refreshPlc();       // 20261123 ZJH PLC 设置、工位基址变了：重连
    dropStalePinned();  // 20261119 ZJH 换了相机或来源的拍照位，旧钉图作废；删掉的拍照位一起清
    recompute();
    Q_EMIT changed();
    return true;
}

// 20261119 ZJH 加工具
bool AppController::addTool(const QString& strType, QString& strErr) {
    const ToolTypeInfo* pInfo = m_registry.find(strType);
    // 20261119 ZJH 本期没做的工具不可点
    if (!pInfo || !pInfo->bAvailable) {
        strErr = QStringLiteral("这个工具本版本还不能用");
        return false;
    }
    const Shot* pShot = currentShot();
    if (!pShot) {
        strErr = QStringLiteral("还没有拍照位");
        return false;
    }
    int nAfter = currentTool() ? m_nToolId : (pShot->listTools.isEmpty() ? 0 : pShot->listTools.last().nId);
    // 20261125 ZJH 列表末尾连着的判定、发送结果：别的工具插到它们前面（插到后面判定看不到它）；判定、发送结果照点的位置插
    const bool bTailType = strType == QStringLiteral("judge") || strType == QStringLiteral("send");
    qsizetype nTail = pShot->listTools.size();  // 20261125 ZJH 末尾那一串判定、发送结果从第几个开始
    while (nTail > 0 && (pShot->listTools[nTail - 1].strType == QStringLiteral("judge") ||
                         pShot->listTools[nTail - 1].strType == QStringLiteral("send"))) {
        --nTail;
    }
    for (qsizetype i = nTail; !bTailType && i < pShot->listTools.size(); ++i) {
        if (pShot->listTools[i].nId == nAfter) {
            nAfter = nTail > 0 ? pShot->listTools[nTail - 1].nId : 0;
            break;
        }
    }
    const int nShotId = pShot->nId;
    int nNewId = 0;
    const bool bOk = commit(
        QStringLiteral("加工具「%1」").arg(pInfo->strName),
        [&](Document& docEdit, QString& strWhy) {
            nNewId = insertTool(docEdit, nShotId, nAfter, strType, pInfo->strName, strWhy);
            return nNewId > 0;
        },
        strErr);
    if (bOk) {
        selectTool(nNewId);
    }
    return bOk;
}

bool AppController::removeTool(QString& strErr) {
    const ToolEntry* pTool = currentTool();
    if (!pTool) {
        strErr = QStringLiteral("先选中一个工具");
        return false;
    }
    const int nId = pTool->nId;
    int nPrev = 0;  // 20261119 ZJH 删完选中前一个
    for (const ToolEntry& tool : currentShot()->listTools) {
        if (tool.nId == nId) {
            break;
        }
        nPrev = tool.nId;
    }
    const bool bOk = commit(
        QStringLiteral("删除「%1」").arg(pTool->strName),
        [&](Document& docEdit, QString& strWhy) { return gw::removeTool(docEdit, nId, strWhy); }, strErr);
    if (bOk) {
        m_nToolId = nPrev;
        Q_EMIT changed();
    }
    return bOk;
}

bool AppController::moveTool(int nDelta, QString& strErr) {
    const ToolEntry* pTool = currentTool();
    if (!pTool) {
        strErr = QStringLiteral("先选中一个工具");
        return false;
    }
    int nIndex = 0;
    const QList<ToolEntry>& listTools = currentShot()->listTools;
    while (nIndex < listTools.size() && listTools[nIndex].nId != pTool->nId) {
        ++nIndex;
    }
    const int nTarget = nIndex + nDelta;
    if (nTarget < 0 || nTarget >= listTools.size()) {
        strErr = QStringLiteral("已经到头了");
        return false;
    }
    const int nId = pTool->nId;
    return commit(
        QStringLiteral("移动「%1」").arg(pTool->strName),
        [&](Document& docEdit, QString& strWhy) { return gw::moveTool(docEdit, nId, nTarget, strWhy); }, strErr);
}

bool AppController::renameTool(const QString& strName, QString& strErr) {
    const ToolEntry* pTool = currentTool();
    if (!pTool) {
        strErr = QStringLiteral("先选中一个工具");
        return false;
    }
    const int nId = pTool->nId;
    return commit(
        QStringLiteral("改名"),
        [&](Document& docEdit, QString& strWhy) { return gw::renameTool(docEdit, nId, strName, strWhy); }, strErr);
}

// 20261119 ZJH 改一个参数
bool AppController::setParam(int nToolId, const QString& strKey, const JsonNode& value, QString& strErr,
                             const QString& strMergeKey) {
    if (!doc()) {
        strErr = QStringLiteral("还没有方案");
        return false;
    }
    const ToolEntry* pTool = findTool(doc()->project, nToolId);
    if (!pTool) {
        strErr = QStringLiteral("工具不存在");
        return false;
    }
    QString strLabel = strKey;  // 20261119 ZJH 撤销按钮上显示的参数名
    if (ITool* pImpl = toolImpl(*pTool)) {
        for (const ParamDecl& decl : pImpl->params()) {
            if (decl.strKey == strKey) {
                strLabel = decl.strLabel;
            }
        }
    }
    const int nRecipeNo = currentRecipeNo();
    // 20261126 ZJH 改的是不是图像源的曝光、增益（提交以后 pTool 指的文档可能换了，先记下）
    const bool bExposure = pTool->strType == QStringLiteral("source") &&
                           (strKey == QStringLiteral("exposureUs") || strKey == QStringLiteral("gain"));
    if (!commit(
            QStringLiteral("改「%1」的%2").arg(pTool->strName, strLabel),
            [&](Document& docEdit, QString& strWhy) {
                JsonNode params = docEdit.mapRecipes.value(nRecipeNo).mapToolParams.value(nToolId, JsonNode::object());
                params.set(strKey, value);
                return setToolParams(docEdit, nRecipeNo, nToolId, params, strWhy);
            },
            strErr, strMergeKey.isEmpty() ? QStringLiteral("param:%1:%2").arg(nToolId).arg(strKey) : strMergeKey)) {
        return false;
    }
    // 20261126 ZJH 改了曝光、增益：图跟着变亮变暗（原型拖曝光图马上变；用户 2026-11-26 授权后定：自动再抓一帧）。
    // 不在这里当场抓：排到定时器里，连着改几下（滚轮、长按、拖动条）只抓最后一次，界面不会一格一卡（评审改）
    if (bExposure) {
        m_nRegrabTool = nToolId;
        m_timerRegrab.start();
    }
    return true;
}

// 20261126 ZJH 当前拍照位各图像源的曝光、增益拼成一串：“拍照位 id|工具 id=曝光,增益;…”（没有拍照位为空）
QString AppController::exposureSignature() {
    const Shot* pShot = currentShot();
    // 20261126 ZJH 没有拍照位
    if (!pShot) {
        return QString();
    }
    QString strSig = QStringLiteral("%1|").arg(pShot->nId);  // 20261126 ZJH 开头是拍照位 id：换了拍照位的不拿来比
    for (const ToolEntry& tool : pShot->listTools) {
        // 20261126 ZJH 只看图像源
        if (tool.strType == QStringLiteral("source")) {
            const ParamSet params = paramsOf(tool);
            strSig += QStringLiteral("%1=%2,%3;")
                          .arg(tool.nId)
                          .arg(params.number(QStringLiteral("exposureUs")), 0, 'g', 17)
                          .arg(params.number(QStringLiteral("gain")), 0, 'g', 17);
        }
    }
    return strSig;
}

// 20261126 ZJH 调机时图像源的曝光、增益变了（改参数、撤销、重做）：自动再抓一帧，钉图换成新曝光下的图。
// 不抓的情况：生产中、开着〔实时〕（实时本来就一直在换图）、这个拍照位还没抓过图（不替人抓第一帧）、
// 连拍 / 线扫（要重取一整串、重扫一遍，太重）、改的不是当前拍照位的图像源。
// 真相机就是重拍一张（件不动时内容一样）。模拟相机（合成图、图片、图片文件夹）不能随手再出一帧——那会把钉着的图
// 换成另一件，违反硬规则 4——而是凭钉着的那一帧带的记号（Frame::strReplay）把同一帧的内容再出一遍，只重算亮度。
// 按内容认帧，所以相机重开过（改了相机设置）、共用相机的别的拍照位抓过、〔按最近 20 件定〕补拍过、生产跑过都不碍事。
// 钉着的帧没有记号（看的是训练图、线扫模拟相机出的帧）时不抓，提示去点〔抓一帧〕。
// 抓不到不算改参数失败：参数已经改了，提示一句，图还是原来那张
void AppController::regrabAfterExposure(int nToolId) {
    const Shot* pShot = currentShot();
    const ShotImages* pPinned = pinned();  // 20261126 ZJH 钉着的图（每台相机一帧）
    // 20261126 ZJH 没有拍照位、生产中、开着实时、还没抓过图、连拍或线扫：不抓
    if (!pShot || !doc() || m_bRunning || live() || !pPinned || !m_pCameras ||
        pShot->acquire.strMode != QStringLiteral("single")) {
        return;
    }
    bool bMine = false;  // 20261126 ZJH 改的图像源是不是当前拍照位的
    for (const ToolEntry& tool : pShot->listTools) {
        bMine = bMine || tool.nId == nToolId;
    }
    // 20261126 ZJH 改完以后人已经切到别的拍照位了：不抓
    if (!bMine) {
        return;
    }
    const QList<int> listCameraIds = shotCameraIds(*pShot);  // 20261126 ZJH 这个拍照位实际取图的相机
    QList<std::pair<int, QString>> listReplays;              // 20261126 ZJH 各台模拟相机（相机 id）要重出的那一帧的记号
    for (int nCameraId : listCameraIds) {
        // 20261126 ZJH 真相机：重拍一张就是，不用记号
        if (!dynamic_cast<SimCamera*>(m_pCameras->camera(nCameraId))) {
            continue;
        }
        QString strReplay;  // 20261126 ZJH 钉着的图里这台相机那一帧的记号
        for (const Frame& frame : *pPinned) {
            if (frame.nCameraId == nCameraId) {
                strReplay = frame.strReplay;
            }
        }
        // 20261126 ZJH 钉着的不是这台相机能重出的帧（训练图、线扫模拟相机的帧、这台相机还没有图）：不能硬抓
        if (strReplay.isEmpty()) {
            Q_EMIT toast(
                QStringLiteral("曝光、增益改了。钉着的图里没有相机 %1 能重出的那一帧"
                               "（看的是训练图，或者这台相机的图不在钉图里），没有自动再抓：点〔抓一帧〕看新曝光下的图")
                    .arg(nCameraId));
            return;
        }
        listReplays.append({nCameraId, strReplay});
    }
    // 20261126 ZJH 给各台模拟相机下（或取消）“下一帧重出哪一帧”的请求。每次都按相机 id 现找相机对象，不留指针：
    // 取图过程中相机万一重开过，旧对象已经没了
    const auto requestReplay = [&](bool bOn) {
        for (const auto& [nCameraId, strReplay] : listReplays) {
            if (auto* pSim = m_pCameras ? dynamic_cast<SimCamera*>(m_pCameras->camera(nCameraId)) : nullptr) {
                pSim->setReplayNext(bOn ? strReplay : QString());
            }
        }
    };
    requestReplay(true);
    QString strWhy;
    const bool bOk = grab(strWhy);
    requestReplay(false);  // 20261126 ZJH 抓完不管成没成都取消，免得留到下一次〔抓一帧〕
    // 20261126 ZJH 没抓到：说原因，图还是原来那张
    if (!bOk) {
        Q_EMIT toast(
            QStringLiteral("曝光、增益改了，再抓一帧没抓到：%1（图还是原来那张，可以点〔抓一帧〕再试）").arg(strWhy));
    }
}

// 20261119 ZJH 一次改几个参数
bool AppController::setParams(int nToolId, const QList<JsonMember>& listValues, const QString& strName, QString& strErr,
                              const QString& strMergeKey) {
    const int nRecipeNo = currentRecipeNo();
    return commit(
        strName,
        [&](Document& docEdit, QString& strWhy) {
            JsonNode params = docEdit.mapRecipes.value(nRecipeNo).mapToolParams.value(nToolId, JsonNode::object());
            for (const JsonMember& member : listValues) {
                params.set(member.first, member.second);
            }
            return setToolParams(docEdit, nRecipeNo, nToolId, params, strWhy);
        },
        strErr, strMergeKey);
}

// 20261119 ZJH 按钮
bool AppController::runAction(int nToolId, const QString& strKey, QString& strErr, QString* pNote) {
    if (!doc() || !currentShot()) {
        strErr = QStringLiteral("还没有方案");
        return false;
    }
    // 20261124 ZJH 训练、自动摆放：工程师
    if (!can(UserLevel::Engineer, strErr)) {
        return false;
    }
    const ToolEntry* pTool = findTool(doc()->project, nToolId);
    ITool* pImpl = pTool ? toolImpl(*pTool) : nullptr;
    if (!pImpl) {
        strErr = QStringLiteral("工具不存在");
        return false;
    }
    QString strLabel = strKey;  // 20261119 ZJH 按钮文字，进撤销栈的名字
    for (const ToolAction& action : pImpl->actions()) {
        if (action.strKey == strKey) {
            strLabel = action.strLabel;
        }
    }
    const int nShotId = m_nShotId;
    // 20261119 ZJH 按最近 20 件定：不够 20 拍就从相机再取几件（不换钉图）
    if (strKey == QStringLiteral("autolimits") && m_pCameras) {
        const ShotImages pinnedKeep = m_mapPinned.value(nShotId);
        QString strGrabErr;
        // 20261119 ZJH 钉着的这一帧也是最近的件：改过参数历史清空以后，先把它按现在的参数算进去
        if (const ShotResult* pPinned = result(); pPinned && m_mapHistory.value(nShotId).isEmpty()) {
            rememberHistory(nShotId, *pPinned);
        }
        // 20261125 ZJH 按相机分段：补拍时各台按各自图像源一起取（只取第一台，别的段全是“没出图”）
        const QList<std::pair<int, ParamSet>> listSegments = segmentSources(*currentShot());
        QList<std::pair<int, const ParamSet*>> listSegmentCameras;
        for (const auto& [nCameraId, params] : listSegments) {
            listSegmentCameras.append({nCameraId, &params});
        }
        while (m_mapHistory.value(nShotId).size() < s_nHistory) {
            ShotImages images;
            std::optional<ParamSet> optSource;
            for (const ToolEntry& tool : currentShot()->listTools) {
                if (tool.strType == QStringLiteral("source")) {
                    optSource = paramsOf(tool);
                    break;
                }
            }
            const bool bGrabbed =
                listSegmentCameras.isEmpty()
                    ? m_pCameras->grab(*currentShot(), optSource ? &*optSource : nullptr, 2000, images, strGrabErr)
                    : m_pCameras->grabSegments(*currentShot(), listSegmentCameras, 2000, images, strGrabErr);
            if (!bGrabbed) {
                break;  // 20261119 ZJH 取不到就用现有的
            }
            rememberHistory(nShotId, m_pExec->run(*doc(), currentRecipeNo(), nShotId, images, Deadline(5000)));
        }
        m_mapPinned[nShotId] = pinnedKeep;
    }
    // 20261125 ZJH 按相机分段：这个工具那段的相机（钉图结果里记着）；0 = 不分段或段外的工具
    const ToolRun* pSelfRun = toolRun(nToolId);
    const int nSegCamera = pSelfRun ? pSelfRun->nCameraId : 0;
    ShotImages images = m_mapPinned.value(nShotId);
    // 20261125 ZJH 分段：只给这台相机的图（工具都用第一张图，不能拿别的相机的图训练）
    if (nSegCamera > 0) {
        ShotImages imagesSeg;
        for (const Frame& frame : images) {
            if (frame.nCameraId == nSegCamera) {
                imagesSeg.append(frame);
            }
        }
        // 20261125 ZJH 钉图里没有这台的图：明确说，不拿别的相机的图凑
        if (imagesSeg.isEmpty()) {
            const Camera* pCamera = findCamera(doc()->project, nSegCamera);
            strErr = QStringLiteral("钉图里没有%1的图，先〔抓一帧〕")
                         .arg(pCamera ? pCamera->strName : QStringLiteral("相机 %1").arg(nSegCamera));
            return false;
        }
        images = imagesSeg;
    }
    QList<ToolRun> listEarlier;  // 20261119 ZJH 钉图上它前面的工具结果
    std::optional<Pose2D> optPose;
    if (const ShotResult* pResult = result(); pResult && currentPieceIndex() >= 0) {
        for (const ToolRun& run : pResult->listPieces[currentPieceIndex()].listTools) {
            if (run.nToolId == nToolId) {
                break;
            }
            // 20261125 ZJH 分段：只看本段的工具（和执行器一致，别段的定位、卡尺不算“前面”）
            if (nSegCamera > 0 && run.nCameraId != nSegCamera) {
                continue;
            }
            listEarlier.append(run);
            ITool* pRunImpl = toolImpl(*findTool(doc()->project, run.nToolId));
            // 20261119 ZJH 最近一个成功的定位位姿（不跟随的工具参考用）
            if (pRunImpl && pRunImpl->isLocator() && run.result.ok() && run.result.pose) {
                optPose = run.result.pose;
            }
        }
    }
    ParamSet params = paramsOf(*pTool);
    // 20261119 ZJH 跟随的工具：用它 frame 指的那个定位工具的位姿（和执行器一致）
    if (const int nFrame = FrameRef::fromParam(params.text(QStringLiteral("frame"))).nLocatorId; nFrame > 0) {
        optPose.reset();
        for (const ToolRun& run : listEarlier) {
            if (run.nToolId == nFrame && run.result.ok() && run.result.pose) {
                optPose = run.result.pose;
            }
        }
        // 20261126 ZJH 跟随的定位这张图上没找到：按钮不能按（不然把局部坐标当图像坐标量，存下错的值还报成功；评审改）
        if (!optPose) {
            const ToolEntry* pLocator = findTool(doc()->project, nFrame);
            strErr = QStringLiteral("跟随的「%1」在钉住的图上没找到，先让它找到再按")
                         .arg(pLocator ? pLocator->strName : QStringLiteral("定位工具"));
            return false;
        }
    }
    const JsonNode storedBefore = params.stored();
    const QMap<QString, QByteArray> modelsBefore = params.models();
    const Recipe& recipe = doc()->mapRecipes.value(currentRecipeNo());
    // 20261126 ZJH 只用一台相机的拍照位：这台相机标定过（九点、标定板、手填的像素当量）就按相机的，没有才按品种里填的（和执行器一致）
    const auto [dShotMmX, dShotMmY] = currentShot() ? bluefilm::shotMmPerPx(doc()->project, recipe, *currentShot())
                                                    : std::pair{recipe.dMmPerPxX, recipe.dMmPerPxY};
    Calib calib{dShotMmX, dShotMmY};
    // 20261125 ZJH 分段：这台相机填了像素当量就按它（和执行器一致）
    // 20261126 ZJH 做过九点标定的相机用标定的比例（docs/09 第 2 节）
    if (const Camera* pSegCamera = nSegCamera > 0 ? findCamera(doc()->project, nSegCamera) : nullptr) {
        const auto [dCamMmX, dCamMmY] = bluefilm::cameraMmPerPx(*pSegCamera);
        if (dCamMmX > 0 && dCamMmY > 0) {
            calib = Calib{dCamMmX, dCamMmY};
        }
    }
    const Deadline deadline(10000);
    const int nPlcBase = currentStation() ? currentStation()->nPlcBase : 0;
    // 20261126 ZJH 前面有图像预处理：按钮（训练、自动摆放、记下好件……）也在处理后的图上做，和运行时看的是同一张
    const ShotImages imagesOriginal = images;
    if (pTool->strType != QStringLiteral("source")) {
        images = imagesAfter(imagesOriginal, listEarlier);
        if (images.isEmpty()) {
            strErr = QStringLiteral("前面的图像预处理在钉住的图上没处理成，没有图可用；先让它处理成再按");
            return false;
        }
    }
    const ToolContext ctx{images,
                          optPose ? &*optPose : nullptr,
                          calib,
                          1,
                          deadline,
                          listEarlier,
                          nPlcBase,
                          currentShot()->nNo,
                          {},
                          1,
                          &imagesOriginal};
    ToolResult result;
    const QList<QList<ToolRun>> listHistory = m_mapHistory.value(nShotId);
    // 20261120 ZJH 训练可能要几秒到几十秒：放到后台线程做，这里转着事件循环等它（界面照常刷新，进度框上的秒数在走），
    // 期间不收鼠标键盘，免得改到一半的方案被动。生产跑着时不这么做（定时器会进来用同一个工具），照旧同步算
    if (strKey == QStringLiteral("train") && !m_bRunning && !m_bBusy) {
        m_bBusy = true;
        Q_EMIT busyStarted(QStringLiteral("正在%1").arg(strLabel));
        ToolContext ctxBusy = ctx;
        ctxBusy.fnProgress = [this](const QString& strStage) {
            // 20261120 ZJH 后台线程里报的：排到界面线程再发信号
            QMetaObject::invokeMethod(this, [this, strStage] { Q_EMIT busyStage(strStage); }, Qt::QueuedConnection);
        };
        QEventLoop loop;
        QThread* pWorker = QThread::create([&] {
            try {
                result = pImpl->doAction(strKey, ctxBusy, params, listHistory);
            } catch (...) {
                result = ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("计算失败"));
            }
        });
        connect(pWorker, &QThread::finished, &loop, &QEventLoop::quit);
        pWorker->start();
        loop.exec(QEventLoop::ExcludeUserInputEvents);
        pWorker->wait();
        delete pWorker;
        // 20261120 ZJH 排着队的“做到哪一步”先发完，再收进度框
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        m_bBusy = false;
        Q_EMIT busyFinished();
    } else {
        try {
            result = pImpl->doAction(strKey, ctx, params, listHistory);
        } catch (...) {
            result = ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("计算失败"));
        }
    }
    // 20261120 ZJH 轮廓匹配训练成功：把训练用的这张图存进方案（PNG，和训练结果同一步撤销），
    // 以后点〔获取训练图像〕钉回来接着改训练区域、搜索区域；模板特征小图也从它截
    if (strKey == QStringLiteral("train") && result.ok() && isMatchToolType(pTool->strType) && !images.isEmpty()) {
        QString strPngErr;
        // 20261126 ZJH 评审改：存拍到的原图，不存图像预处理处理后的那张——〔获取训练图像〕把它当原图钉回来，
        // 流程会自己再处理一遍；存处理后的就成了处理两遍，在上面再训练的模板和生产时对不上
        const QByteArray baPng = encodeImagePng(imagesOriginal.first().image, strPngErr);
        if (baPng.isEmpty()) {
            qCWarning(lcCore).noquote() << "存训练图失败：" << strPngErr;
        }
        params.setModel(QStringLiteral("tri"), baPng);
        m_nTrainViewTool = nToolId;  // 20261120 ZJH 刚训练完：钉着的就是训练图
    }
    // 20261119 ZJH 参数或模板变了才提交（失败时也可能改了，例如测试连通失败会清掉“已测连通”）
    if (!(params.stored() == storedBefore) || params.models() != modelsBefore) {
        const int nRecipeNo = currentRecipeNo();
        QString strCommitErr;
        commit(
            strLabel,
            [&](Document& docEdit, QString& strWhy) {
                if (!setToolParams(docEdit, nRecipeNo, nToolId, params.stored(), strWhy)) {
                    return false;
                }
                for (auto it = params.models().cbegin(); it != params.models().cend(); ++it) {
                    if (!setToolModel(docEdit, nRecipeNo, nToolId, it.key(), it.value(), strWhy)) {
                        return false;
                    }
                }
                return true;
            },
            strCommitErr);
    }
    if (!result.ok()) {
        strErr = result.strReason.isEmpty() ? toolStatusText(result.nStatus) : result.strReason;
        return false;
    }
    if (pNote) {
        *pNote = result.strReason;  // 20261119 ZJH 成功时的提示（如“只有 5 拍”）
        // 20261124 ZJH 一图多件：「找几个」由「最多几件」管（标灰），训练提示里“把「找几个」调大”那句换成按最多几件说
        if (const Shot* pShot = currentShot(); pShot && pShot->strPieces == QStringLiteral("multi")) {
            QStringList listNotes = pNote->split(QStringLiteral("；"), Qt::SkipEmptyParts);
            for (QString& strNote : listNotes) {
                if (strNote.contains(QStringLiteral("「找几个」调大"))) {
                    strNote = QStringLiteral("一图多件按拍照位设置里的「最多几件」把每一件都找出来");
                }
            }
            *pNote = listNotes.join(QStringLiteral("；"));
        }
    }
    return true;
}

bool AppController::setCameraSource(int nCameraId, const QString& strSource, QString& strErr) {
    static const QString s_strSynthPrefix = QStringLiteral("synth:");  // 20261119 ZJH 合成图来源前缀
    // 20261119 ZJH 合成图：预设得认识
    if (strSource.startsWith(s_strSynthPrefix)) {
        if (!synthPreset(strSource.mid(s_strSynthPrefix.size()))) {
            strErr = QStringLiteral("没有合成图预设“%1”").arg(strSource.mid(s_strSynthPrefix.size()));
            return false;
        }
    } else {
        const QFileInfo info(strSource);  // 20261119 ZJH 本地图片或文件夹
        // 20261119 ZJH 路径不在：不改，说清楚（不能改成一个打不开的来源再报警）
        if (strSource.trimmed().isEmpty() || !info.exists()) {
            strErr = QStringLiteral("%1 不存在").arg(QDir::toNativeSeparators(strSource));
            return false;
        }
        // 20261119 ZJH 文件但不是图片
        if (info.isFile() && !isImageFileName(strSource)) {
            strErr = QStringLiteral("%1 不是认得的图片（只认 %2）")
                         .arg(info.fileName(), imageFileSuffixes().join(QStringLiteral("、")));
            return false;
        }
    }
    return commit(
        QStringLiteral("换相机来源"),
        [&](Document& docEdit, QString& strWhy) {
            for (Camera& camera : docEdit.project.listCameras) {
                if (camera.nId == nCameraId) {
                    camera.strKind = QStringLiteral("sim");  // 20261123 ZJH 选了图或文件夹：换回模拟相机
                    camera.strSource = strSource;
                    return true;
                }
            }
            strWhy = QStringLiteral("相机不存在");
            return false;
        },
        strErr);
}

// ================================================================ 工位、拍照位、品种

// 20261119 ZJH 加工位
bool AppController::addStation(const QString& strName, int nCameraId, QString& strErr) {
    int nNewStation = 0;  // 20261119 ZJH 新工位 id
    const bool bOk = commit(
        QStringLiteral("加工位「%1」").arg(strName.trimmed()),
        [&](Document& docEdit, QString& strWhy) {
            // 20261119 ZJH 用已有的相机（两个工位共用一台）
            if (nCameraId > 0) {
                nNewStation = addStationWithCameras(docEdit, strName, {nCameraId}, strWhy);
                const Station* pNew = nNewStation > 0 ? findStation(docEdit.project, nNewStation) : nullptr;
                // 20261125 ZJH 新工位的拍照位自带判定、发送结果
                return pNew && !pNew->listShots.isEmpty() &&
                       appendJudgeAndSend(docEdit, pNew->listShots.first().nId, strWhy);
            }
            const qsizetype nBefore = docEdit.project.listCameras.size();  // 20261119 ZJH 加之前有几台相机
            nNewStation = gw::addStation(docEdit, strName, 1, strWhy);
            // 20261119 ZJH 新加的相机缺省出合成图，没有现场相机也能调
            for (qsizetype i = nBefore; i < docEdit.project.listCameras.size(); ++i) {
                docEdit.project.listCameras[i].strSource = s_strDefaultSynth;
            }
            // 20261125 ZJH 新工位的拍照位自带判定、发送结果
            const Station* pNew = nNewStation > 0 ? findStation(docEdit.project, nNewStation) : nullptr;
            return pNew && !pNew->listShots.isEmpty() &&
                   appendJudgeAndSend(docEdit, pNew->listShots.first().nId, strWhy);
        },
        strErr);
    if (!bOk) {
        return false;
    }
    const Station* pStation = findStation(doc()->project, nNewStation);
    // 20261119 ZJH 选中新工位的图像源，接着就能抓一帧
    if (pStation && !pStation->listShots.isEmpty()) {
        const Shot& shot = pStation->listShots.first();
        m_nShotId = shot.nId;
        m_nToolId = shot.listTools.isEmpty() ? 0 : shot.listTools.first().nId;
        m_eView = View::Tool;
        recompute();
        Q_EMIT changed();
    }
    return true;
}

// 20261119 ZJH 加拍照位：照抄本工位最后一个
bool AppController::addShot(QString& strErr) {
    const Station* pStation = currentStation();
    // 20261119 ZJH 还没选中任何拍照位
    if (!pStation || pStation->listShots.isEmpty()) {
        strErr = QStringLiteral("先在左边点一个拍照位，新拍照位加到它所在的工位");
        return false;
    }
    const int nStationId = pStation->nId;
    const int nFromShot = pStation->listShots.last().nId;  // 20261119 ZJH 照抄本工位最后一个拍照位
    QString strName;                                       // 20261119 ZJH 拍照位N，找一个本工位没用过的
    for (int n = static_cast<int>(pStation->listShots.size()) + 1;; ++n) {
        strName = QStringLiteral("拍照位%1").arg(n);
        bool bUsed = false;
        for (const Shot& shot : pStation->listShots) {
            bUsed = bUsed || shot.strName == strName;
        }
        if (!bUsed) {
            break;
        }
    }
    int nNewShot = 0;  // 20261119 ZJH 新拍照位 id
    const bool bOk = commit(
        QStringLiteral("加拍照位"),
        [&](Document& docEdit, QString& strWhy) {
            nNewShot = gw::addShot(docEdit, nStationId, strName, strWhy, nFromShot);
            return nNewShot > 0;
        },
        strErr);
    if (!bOk) {
        return false;
    }
    // 20261119 ZJH 钉图也带过来：同一台相机、同样的工具，接着改不一样的地方，不用先抓一帧
    if (m_mapPinned.contains(nFromShot)) {
        m_mapPinned[nNewShot] = m_mapPinned.value(nFromShot);
        m_mapPinnedSig[nNewShot] = m_mapPinnedSig.value(nFromShot);
    }
    m_nShotId = nNewShot;
    m_nToolId = 0;
    m_eView = View::Shot;
    recompute();
    Q_EMIT changed();
    Q_EMIT toast(QStringLiteral("新拍照位照抄了上一个的工具和参数，再改不一样的地方。"));
    return true;
}

// 20261119 ZJH 删当前拍照位
bool AppController::removeShot(QString& strErr) {
    const Station* pStation = currentStation();
    const int nStationId = pStation ? pStation->nId : 0;
    const int nId = m_nShotId;
    const bool bOk = commit(
        QStringLiteral("删除拍照位"),
        [&](Document& docEdit, QString& strWhy) { return gw::removeShot(docEdit, nId, strWhy); }, strErr);
    if (!bOk) {
        return false;
    }
    const Station* pAfter = findStation(doc()->project, nStationId);
    // 20261119 ZJH 退到同一个工位的第一个拍照位
    if (pAfter && !pAfter->listShots.isEmpty()) {
        m_nShotId = pAfter->listShots.first().nId;
    }
    m_nToolId = 0;
    m_eView = View::Shot;
    recompute();
    Q_EMIT changed();
    return true;
}

// 20261122 ZJH 删当前工位
bool AppController::removeStation(QString& strErr) {
    const Station* pStation = currentStation();
    // 20261122 ZJH 没选中拍照位就不知道删哪个工位
    if (!pStation) {
        strErr = QStringLiteral("先在左边点要删的工位");
        return false;
    }
    const int nId = pStation->nId;
    const QString strName = pStation->strName;  // 20261122 ZJH 撤销按钮上显示
    const bool bOk = commit(
        QStringLiteral("删除工位「%1」").arg(strName),
        [&](Document& docEdit, QString& strWhy) { return gw::removeStation(docEdit, nId, strWhy); }, strErr);
    if (!bOk) {
        return false;
    }
    // 20261122 ZJH 退到剩下第一个工位的第一个拍照位
    const Project& project = doc()->project;
    if (!project.listStations.isEmpty() && !project.listStations.first().listShots.isEmpty()) {
        m_nShotId = project.listStations.first().listShots.first().nId;
    }
    m_nToolId = 0;
    m_eView = View::Shot;
    recompute();
    Q_EMIT changed();
    return true;
}

// 20261119 ZJH 改基址
bool AppController::setStationPlcBase(int nStationId, int nBase, QString& strErr) {
    return commit(
        QStringLiteral("改基址"),
        [&](Document& docEdit, QString& strWhy) { return gw::setStationPlcBase(docEdit, nStationId, nBase, strWhy); },
        strErr, QStringLiteral("base:%1").arg(nStationId));
}

// 20261119 ZJH 当前拍照位用哪几台相机
bool AppController::setShotCameras(const QList<int>& listCameraIds, QString& strErr) {
    const int nId = m_nShotId;
    return commit(
        QStringLiteral("换相机"),
        [&](Document& docEdit, QString& strWhy) { return gw::setShotCameras(docEdit, nId, listCameraIds, strWhy); },
        strErr);
}

// 20261119 ZJH 当前品种的标定比例
bool AppController::setCalib(double dMmPerPxX, double dMmPerPxY, QString& strErr) {
    const int nRecipeNo = currentRecipeNo();
    return commit(
        QStringLiteral("改标定"),
        [&](Document& docEdit, QString& strWhy) {
            return setRecipeCalib(docEdit, nRecipeNo, dMmPerPxX, dMmPerPxY, strWhy);
        },
        strErr, QStringLiteral("calib:%1").arg(nRecipeNo));
}

// 20261126 ZJH 钉图上量长度的工具：卡尺（边对的宽度）、找圆（直径）、几何运算（距离）；没量成的不列
QList<AppController::KnownSizeSource> AppController::knownSizeSources() {
    QList<KnownSizeSource> listSources;
    const Shot* pShot = currentShot();
    if (!pShot) {
        return listSources;
    }
    // 20261126 ZJH 按相机的像素当量换成毫米过的项，换回像素（标定要的是像素数）；用这个工具所在那一段的相机，
    // 那台没填当量时执行器按品种比例换的（评审改：原来一律按当前相机）
    const Recipe& recipe = doc()->mapRecipes.value(currentRecipeNo());
    const auto mmPerPxOf = [&](int nCameraId) {
        const Camera* pCamera = nCameraId > 0 ? findCamera(doc()->project, nCameraId) : nullptr;
        // 20261126 ZJH 做过九点标定的相机用标定的比例
        const auto [dCamMmX, dCamMmY] = pCamera ? bluefilm::cameraMmPerPx(*pCamera) : std::pair{0.0, 0.0};
        if (dCamMmX > 0 && dCamMmY > 0) {
            return (dCamMmX + dCamMmY) / 2.0;
        }
        // 20261126 ZJH 不分段：只用一台相机的拍照位按那台相机的，没有才按品种的（和执行器一致）
        const auto [dShotMmX, dShotMmY] = bluefilm::shotMmPerPx(doc()->project, recipe, *pShot);
        return (dShotMmX + dShotMmY) / 2.0;
    };
    for (int i = 0; i < pShot->listTools.size(); ++i) {
        const ToolEntry& tool = pShot->listTools[i];
        const QString strKey = tool.strType == QStringLiteral("caliper")    ? QStringLiteral("width")
                               : tool.strType == QStringLiteral("circle")   ? QStringLiteral("diameter")
                               : tool.strType == QStringLiteral("geometry") ? QStringLiteral("distance")
                                                                            : QString();
        const ToolRun* pRun = strKey.isEmpty() ? nullptr : toolRun(tool.nId);
        // 20261126 ZJH 不量长度的工具、钉图上没跑成的不列
        if (!pRun || !pRun->result.ok()) {
            continue;
        }
        for (const ItemValue& item : pRun->result.listItems) {
            if (item.strKey != strKey || !item.bValid || item.dValue <= 0) {
                continue;
            }
            double dPx = item.dValue;
            // 20261126 ZJH 已经按相机像素当量换成了毫米：换回像素
            if (item.strUnit == QStringLiteral("mm")) {
                const double dAvg = mmPerPxOf(pRun->nCameraId);
                if (dAvg <= 0) {
                    continue;
                }
                dPx /= dAvg;
            }
            listSources.append({tool.nId,
                                QStringLiteral("%1 %2 · %3 %4 px")
                                    .arg(i + 1)
                                    .arg(tool.strName, item.strLabel)
                                    .arg(QString::number(dPx, 'f', 3)),
                                dPx});
        }
    }
    return listSources;  // 20261126 ZJH 按工具列表的顺序
}

// 20261126 ZJH 量已知尺寸算比例
bool AppController::applyKnownSize(int nToolId, double dMm, bool bCamera, QString& strErr, double* pScaleOut) {
    // 20261126 ZJH 真实尺寸要大于 0
    if (!(dMm > 0) || !std::isfinite(dMm)) {
        strErr = QStringLiteral("真实尺寸要大于 0（毫米）");
        return false;
    }
    const KnownSizeSource* pSource = nullptr;
    const QList<KnownSizeSource> listSources = knownSizeSources();
    for (const KnownSizeSource& source : listSources) {
        pSource = source.nToolId == nToolId ? &source : pSource;
    }
    // 20261126 ZJH 选的工具钉图上没量到长度
    if (!pSource) {
        strErr = QStringLiteral("选的工具在钉住的图上没量到长度（卡尺要边对模式、找圆、几何运算的距离都要先跑成）");
        return false;
    }
    const double dScale = dMm / pSource->dPx;  // 20261126 ZJH 每像素多少毫米
    if (pScaleOut) {
        *pScaleOut = dScale;
    }
    // 20261126 ZJH 填进当前品种的标定
    if (!bCamera) {
        return setCalib(dScale, dScale, strErr);
    }
    // 20261126 ZJH 填进当前图像源相机的像素当量
    for (const Camera& camera : doc()->project.listCameras) {
        if (camera.nId == currentCameraId()) {
            Camera cfg = camera;
            cfg.dMmPerPxX = dScale;
            cfg.dMmPerPxY = dScale;
            return setCameraConfig(cfg.nId, cfg, strErr);
        }
    }
    strErr = QStringLiteral("这个拍照位没有设相机");
    return false;
}

bool AppController::renameShot(const QString& strName, QString& strErr) {
    const int nId = m_nShotId;
    return commit(
        QStringLiteral("改拍照位名"),
        [&](Document& docEdit, QString& strWhy) { return gw::renameShot(docEdit, nId, strName, strWhy); }, strErr);
}

bool AppController::setShotNo(int nNo, QString& strErr) {
    const int nId = m_nShotId;
    return commit(
        QStringLiteral("改拍照号"),
        [&](Document& docEdit, QString& strWhy) { return gw::setShotNo(docEdit, nId, nNo, strWhy); }, strErr);
}

// 20261125 ZJH 当前拍照位的 CPK 设置
bool AppController::setShotCpk(int nWindow, bool bByCavity, bool bToPlc, QString& strErr) {
    const int nId = m_nShotId;
    // 20261125 ZJH 最近几件：30 ~ 1000
    if (nWindow < s_nCpkMinSamples || nWindow > s_nCpkMaxWindow) {
        strErr = QStringLiteral("CPK 按最近几件算：要在 %1 ~ %2 之间").arg(s_nCpkMinSamples).arg(s_nCpkMaxWindow);
        return false;
    }
    return commit(
        QStringLiteral("改 CPK 设置"),
        [&](Document& docEdit, QString& strWhy) {
            Shot* pShot = findShot(docEdit.project, nId);
            // 20261125 ZJH 拍照位没了
            if (!pShot) {
                strWhy = QStringLiteral("没选中拍照位");
                return false;
            }
            pShot->nCpkWindow = nWindow;
            pShot->bCpkByCavity = bByCavity;
            pShot->bCpkToPlc = bToPlc;
            return true;
        },
        strErr);
}

// 20261125 ZJH 从记录库补 CPK 窗口
void AppController::seedCpkFromRecords() {
    // 20261125 ZJH 每个单件、单拍的拍照位，每个品种（评审发现：只补当前品种时，生产中换过品种，下次开始会把已经在内存里的件再补一遍）
    for (auto itRecipe = doc()->mapRecipes.cbegin(); itRecipe != doc()->mapRecipes.cend(); ++itRecipe) {
        const int nRecipeNo = itRecipe.key();
        for (const Station& station : doc()->project.listStations) {
            for (const Shot& shot : station.listShots) {
                // 20261125 ZJH 一图多件、连拍不算；补过了、内存里已经有件了不再补（不然同一件算两遍）
                if (shot.strPieces == QStringLiteral("multi") || shot.acquire.strMode != QStringLiteral("single") ||
                    m_setCpkSeeded.count({shot.nId, nRecipeNo}) || m_cpk.hasWindow(shot.nId, nRecipeNo)) {
                    continue;
                }
                RecordFilter filter;
                filter.nStationId = station.nId;
                filter.nShotNo = shot.nNo;
                filter.nRecipeNo = nRecipeNo;
                filter.strProject = doc()->project.strName;  // 20261125 ZJH 只要这个方案的（记录库按数据根共用）
                filter.nLimit = s_nCpkMaxWindow;
                QString strErr;
                const QList<RecordRow> listRows = recordDb().query(filter, strErr);
                // 20261125 ZJH 查不了：报警，不记“补过”，下次开始再试（不能悄悄从 0 算）
                if (!strErr.isEmpty()) {
                    raiseAlarm(QStringLiteral("CPK 没能从记录库接上（%1 品种 %2）：%3；先从这一件起算")
                                   .arg(shot.strName)
                                   .arg(nRecipeNo)
                                   .arg(strErr));
                    continue;
                }
                m_setCpkSeeded.insert({shot.nId, nRecipeNo});
                seedCpkRows(shot.nId, nRecipeNo, listRows);
            }
        }
    }
}

// 20261125 ZJH 一个拍照位、品种的记录补进窗口
void AppController::seedCpkRows(int nShotId, int nRecipeNo, const QList<RecordRow>& listRows) {
    // 20261125 ZJH 从旧到新加（查出来新的在前）
    for (auto it = listRows.crbegin(); it != listRows.crend(); ++it) {
        QList<JudgedItem> listItems;
        for (const QJsonValue& value : QJsonDocument::fromJson(it->strItems.toUtf8()).array()) {
            const QJsonObject obj = value.toObject();
            const QStringList listKey = obj.value(QStringLiteral("key")).toString().split(QLatin1Char('.'));
            // 20261125 ZJH 老记录没有 key：补不了，跳过
            if (listKey.size() != 2) {
                continue;
            }
            JudgedItem item;
            item.nToolId = listKey[0].toInt();
            item.strKey = listKey[1];
            item.strLabel = obj.value(QStringLiteral("label")).toString();
            item.dValue = obj.value(QStringLiteral("value")).toDouble();
            item.bValid = !obj.value(QStringLiteral("value")).isNull();
            item.dLo = obj.value(QStringLiteral("lo")).toDouble();
            item.dHi = obj.value(QStringLiteral("hi")).toDouble();
            item.bHasLimits = obj.value(QStringLiteral("limits")).toBool();
            item.strUnit = obj.value(QStringLiteral("unit")).toString();  // 20261125 ZJH 单位
            listItems.append(item);
        }
        m_cpk.add(nShotId, nRecipeNo, it->nCavity, listItems);
    }
}

// 20261125 ZJH 统计导出
bool AppController::exportCpkCsv(const QString& strPath, QString& strErr) {
    QStringList listLines{QStringLiteral("工位,拍照位,品种,腔体,项,单位,件数,均值,标准差,下限,上限,CPK")};
    const int nRecipeNo = currentRecipeNo();
    const QString strRecipe = doc() ? doc()->mapRecipes.value(nRecipeNo).strName : QString();
    // 20261125 ZJH 一格：有逗号、引号的加引号
    const auto cell = [](const QString& strText) {
        return strText.contains(QLatin1Char(',')) || strText.contains(QLatin1Char('"'))
                   ? QStringLiteral("\"%1\"").arg(QString(strText).replace(QLatin1Char('"'), QStringLiteral("\"\"")))
                   : strText;
    };
    for (const Station& station : doc() ? doc()->project.listStations : QList<Station>()) {
        for (const Shot& shot : station.listShots) {
            QList<int> listCavities{0};  // 20261125 ZJH 0 = 不分腔体
            if (shot.bCpkByCavity) {
                listCavities.append(m_cpk.cavities(shot.nId, nRecipeNo));
            }
            for (int nCavity : listCavities) {
                for (const CpkRow& row : m_cpk.rows(shot.nId, nRecipeNo, nCavity, shot.nCpkWindow)) {
                    listLines << QStringList{cell(station.strName),
                                             cell(shot.strName),
                                             cell(strRecipe),
                                             nCavity > 0 ? QString::number(nCavity) : QStringLiteral("全部"),
                                             cell(row.strLabel),
                                             row.strUnit,
                                             QString::number(row.nCount),
                                             QString::number(row.dMean, 'f', 5),
                                             QString::number(row.dStd, 'f', 5),
                                             QString::number(row.dLo),
                                             QString::number(row.dHi),
                                             row.optCpk ? QString::number(*row.optCpk, 'f', 3) : QString()}
                                     .join(QLatin1Char(','));
                }
            }
        }
    }
    // 20261125 ZJH 带 BOM，Excel 认 UTF-8
    return writeFileAtomic(
        strPath, QByteArray("\xEF\xBB\xBF") + listLines.join(QStringLiteral("\r\n")).toUtf8() + "\r\n", strErr);
}

// 20261125 ZJH 当前拍照位超限几项及以上判 NG
bool AppController::setShotNgItems(int nCount, QString& strErr) {
    const int nId = m_nShotId;
    // 20261125 ZJH 超出 1 ~ 999
    if (nCount < 1 || nCount > 999) {
        strErr = QStringLiteral("超限几项判 NG 要在 1 ~ 999 之间");
        return false;
    }
    return commit(
        QStringLiteral("改超限几项判 NG"),
        [&](Document& docEdit, QString& strWhy) {
            Shot* pShot = findShot(docEdit.project, nId);
            // 20261125 ZJH 拍照位没了
            if (!pShot) {
                strWhy = QStringLiteral("没选中拍照位");
                return false;
            }
            pShot->nNgItems = nCount;
            return true;
        },
        strErr);
}

// 20261123 ZJH 当前拍照位的存图设置
bool AppController::setShotSave(const ImageSaveSetting& setting, QString& strErr) {
    return setShotSave(m_nShotId, setting, strErr);  // 20261128 ZJH 和指定拍照位走同一条路
}

// 20261128 ZJH 指定拍照位的存图设置（系统设置里按拍照位列着改）
bool AppController::setShotSave(int nShotId, const ImageSaveSetting& setting, QString& strErr) {
    const int nId = nShotId;
    // 20261123 ZJH 不认识的方式、抽样间隔不对
    if (!QStringList{"none", "all", "ok", "ng", "sample"}.contains(setting.strMode) || setting.nEvery < 1 ||
        setting.nEvery > 100000) {
        strErr = QStringLiteral("存图设置不对：方式只能是不存、全部、只存 OK、只存 NG、抽样，抽样间隔 1~100000");
        return false;
    }
    return commit(
        QStringLiteral("改存图设置"),
        [&](Document& docEdit, QString& strWhy) {
            Shot* pShot = findShot(docEdit.project, nId);
            // 20261123 ZJH 拍照位没了
            if (!pShot) {
                strWhy = QStringLiteral("没选中拍照位");
                return false;
            }
            pShot->save = setting;
            return true;
        },
        strErr);
}

// ================================================================ 权限（docs/08 第 3~5 节）

bool AppController::permissionsOn() const {
    return m_bUsersBroken || (m_pUsers && m_pUsers->hasUsers());
}

UserLevel AppController::level() const {
    return permissionsOn() ? m_eLevel : UserLevel::Admin;
}

QString AppController::userText() const {
    if (!permissionsOn()) {
        return QStringLiteral("还没建管理员：谁都能改方案");
    }
    return m_strUser.isEmpty() ? QStringLiteral("操作员")
                               : QStringLiteral("%1 %2").arg(userLevelText(m_eLevel), m_strUser);
}

bool AppController::can(UserLevel eNeed, QString& strErr) const {
    if (level() >= eNeed) {
        return true;
    }
    strErr = QStringLiteral("要%1登录才能做（现在是%2）").arg(userLevelText(eNeed), userLevelText(level()));
    return false;
}

// 20261124 ZJH 第一个管理员：只在一个账号都没有时能建
bool AppController::createFirstAdmin(const QString& strName, const QString& strPassword, QString& strErr) {
    if (permissionsOn()) {
        strErr =
            m_bUsersBroken ? QStringLiteral("用户文件坏了，要重装时清掉用户文件") : QStringLiteral("已经有管理员了");
        return false;
    }
    if (!m_pUsers->addUser(strName, UserLevel::Admin, strPassword, strErr)) {
        return false;
    }
    m_strUser = strName.trimmed();
    m_eLevel = UserLevel::Admin;
    m_dtActivity = QDateTime::currentDateTime();
    logOp(QStringLiteral("建第一个管理员"));
    Q_EMIT changed();
    return true;
}

bool AppController::login(const QString& strName, const QString& strPassword, QString& strErr) {
    if (m_bUsersBroken) {
        strErr = QStringLiteral("用户文件坏了，登录不了");
        return false;
    }
    UserLevel eLevel = UserLevel::Operator;
    if (!m_pUsers->verify(strName, strPassword, eLevel, strErr)) {
        logOp(QStringLiteral("登录失败：%1").arg(strName));
        return false;
    }
    m_strUser = strName;
    m_eLevel = eLevel;
    m_bProjectUnlocked = false;
    m_dtActivity = QDateTime::currentDateTime();
    logOp(QStringLiteral("登录"));
    Q_EMIT changed();
    return true;
}

void AppController::logout() {
    if (m_strUser.isEmpty()) {
        return;
    }
    logOp(QStringLiteral("退出登录"));
    m_strUser.clear();
    m_eLevel = UserLevel::Operator;
    m_bProjectUnlocked = false;
    // 20261124 ZJH 在调机：退回生产画面（操作员不能调机）
    if (m_eMode == Mode::Setup && permissionsOn()) {
        m_eMode = Mode::Production;
        QString strIgnored;
        m_session.setTuning(false, strIgnored);  // 20261129 ZJH 放掉调机中标记
        m_session.recheckExternal();
    }
    Q_EMIT changed();
}

void AppController::noteActivity() {
    m_dtActivity = QDateTime::currentDateTime();
}

// 20261124 ZJH 不动太久退回操作员；生产中不退（问题 5）
bool AppController::checkIdle(const QDateTime& dtNow) {
    if (m_strUser.isEmpty() || m_bRunning || !permissionsOn()) {
        return false;
    }
    if (m_dtActivity.secsTo(dtNow) < static_cast<qint64>(m_pUsers->idleMinutes()) * 60) {
        return false;
    }
    logout();
    Q_EMIT toast(QStringLiteral("%1 分钟没人动，退回操作员").arg(m_pUsers->idleMinutes()));
    return true;
}

QList<UserStore::User> AppController::users() const {
    return m_pUsers ? m_pUsers->users() : QList<UserStore::User>();
}

bool AppController::addUser(const QString& strName, UserLevel eLevel, const QString& strPassword, QString& strErr) {
    if (!can(UserLevel::Admin, strErr) || !m_pUsers->addUser(strName, eLevel, strPassword, strErr)) {
        return false;
    }
    logOp(QStringLiteral("加用户 %1（%2）").arg(strName.trimmed(), userLevelText(eLevel)));
    Q_EMIT changed();
    return true;
}

bool AppController::setUserPassword(const QString& strName, const QString& strPassword, QString& strErr) {
    // 20261124 ZJH 管理员改谁都行；自己改自己的也行
    if (strName != m_strUser && !can(UserLevel::Admin, strErr)) {
        return false;
    }
    if (!m_pUsers->setPassword(strName, strPassword, strErr)) {
        return false;
    }
    logOp(QStringLiteral("改口令：%1").arg(strName));
    return true;
}

bool AppController::setUserLevel(const QString& strName, UserLevel eLevel, QString& strErr) {
    if (!can(UserLevel::Admin, strErr) || !m_pUsers->setLevel(strName, eLevel, strErr)) {
        return false;
    }
    logOp(QStringLiteral("改级别：%1 → %2").arg(strName, userLevelText(eLevel)));
    if (strName == m_strUser) {
        m_eLevel = eLevel;
    }
    Q_EMIT changed();
    return true;
}

bool AppController::removeUser(const QString& strName, QString& strErr) {
    if (!can(UserLevel::Admin, strErr) || !m_pUsers->removeUser(strName, strErr)) {
        return false;
    }
    logOp(QStringLiteral("删用户 %1").arg(strName));
    if (strName == m_strUser) {
        logout();
    }
    Q_EMIT changed();
    return true;
}

int AppController::idleMinutes() const {
    return m_pUsers ? m_pUsers->idleMinutes() : 10;
}

bool AppController::setIdleMinutes(int nMinutes, QString& strErr) {
    if (!can(UserLevel::Admin, strErr) || !m_pUsers->setIdleMinutes(nMinutes, strErr)) {
        return false;
    }
    logOp(QStringLiteral("不动 %1 分钟退回操作员").arg(nMinutes));
    return true;
}

bool AppController::projectLocked() const {
    return doc() && !doc()->project.strLockHash.isEmpty();
}

// 20261124 ZJH 设、解方案口令（管理员；进撤销，和方案一起存）
bool AppController::setProjectLock(const QString& strPassword, QString& strErr) {
    if (!can(UserLevel::Admin, strErr)) {
        return false;
    }
    if (!strPassword.isEmpty() && strPassword.size() < 4) {
        strErr = QStringLiteral("方案口令至少 4 位");
        return false;
    }
    const QByteArray baSalt = randomSalt();
    const QString strSalt = strPassword.isEmpty() ? QString() : QString::fromLatin1(baSalt.toBase64());
    const QString strHash =
        strPassword.isEmpty() ? QString() : QString::fromLatin1(hashPassword(strPassword, baSalt, 60000).toBase64());
    return commit(
        strPassword.isEmpty() ? QStringLiteral("解除方案口令") : QStringLiteral("设方案口令"),
        [&](Document& docEdit, QString&) {
            docEdit.project.strLockSalt = strSalt;
            docEdit.project.strLockHash = strHash;
            return true;
        },
        strErr);
}

bool AppController::unlockProject(const QString& strPassword, QString& strErr) {
    if (!projectLocked()) {
        m_bProjectUnlocked = true;
        return true;
    }
    const QDateTime dtNow = QDateTime::currentDateTime();
    // 20261124 ZJH 连错锁着
    if (m_dtUnlockLockedUntil.isValid() && dtNow < m_dtUnlockLockedUntil) {
        strErr = QStringLiteral("方案口令连错 5 次，锁到 %1")
                     .arg(m_dtUnlockLockedUntil.toString(QStringLiteral("HH:mm:ss")));
        return false;
    }
    const QByteArray baSalt = QByteArray::fromBase64(doc()->project.strLockSalt.toLatin1());
    const QByteArray baHash = QByteArray::fromBase64(doc()->project.strLockHash.toLatin1());
    const QByteArray baTry = hashPassword(strPassword, baSalt, 60000);
    int nDiff = baTry.size() == baHash.size() ? 0 : 1;  // 20261124 ZJH 等长比较，不提前退出
    for (qsizetype i = 0; i < std::min(baTry.size(), baHash.size()); ++i) {
        nDiff |= baTry[i] ^ baHash[i];
    }
    if (nDiff != 0) {
        logOp(QStringLiteral("解锁方案失败"));
        if (++m_nUnlockFails >= 5) {
            m_nUnlockFails = 0;
            m_dtUnlockLockedUntil = dtNow.addSecs(300);
            strErr = QStringLiteral("方案口令不对，连错 5 次，锁 5 分钟");
        } else {
            strErr = QStringLiteral("方案口令不对（再错 %1 次锁 5 分钟）").arg(5 - m_nUnlockFails);
        }
        return false;
    }
    m_nUnlockFails = 0;
    m_bProjectUnlocked = true;
    logOp(QStringLiteral("解锁方案"));
    Q_EMIT changed();
    return true;
}

// 20261124 ZJH 记一条操作
void AppController::logOp(const QString& strAction) {
    const QString strUser = m_strUser.isEmpty() ? QStringLiteral("未登录") : m_strUser;
    const QString strLevel = userLevelText(level());
    const QString strProject = doc() ? doc()->project.strName : QString();
    const QString strRecipe = doc() && doc()->mapRecipes.contains(currentRecipeNo())
                                  ? doc()->mapRecipes.value(currentRecipeNo()).strName
                                  : QString();
    qCInfo(lcCore).noquote() << "操作：" << strUser << strLevel << strAction << strProject << strRecipe;
    QString strErr;
    if (!recordDb().addOp(OpRow{QDateTime::currentDateTime(), strUser, strLevel, strAction, strProject, strRecipe},
                          strErr)) {
        qCWarning(lcCore).noquote() << "操作记录写不进：" << strErr;
    }
}

void AppController::noteRestartedAfterCrash(const QString& strLogDir) {
    raiseAlarm(QStringLiteral("上次异常退出，自动重开了；没有自动开始生产，查过后点〔开始〕（崩溃记录在 %1）")
                   .arg(QDir::toNativeSeparators(strLogDir)));
}

// 20261124 ZJH 开机自动进生产
bool AppController::setAutoStart(bool bOn, QString& strErr) {
    // 20261124 ZJH 整个方案的运行设置：管理员
    if (!can(UserLevel::Admin, strErr)) {
        return false;
    }
    return commit(
        bOn ? QStringLiteral("开机自动开始生产") : QStringLiteral("开机不自动开始生产"),
        [&](Document& docEdit, QString&) {
            docEdit.project.bAutoStart = bOn;
            return true;
        },
        strErr);
}

// 20261124 ZJH 启动后自动开始
bool AppController::autoStartAfterLaunch() {
    if (!doc() || !doc()->project.bAutoStart) {
        return false;  // 20261124 ZJH 没方案、没勾
    }
    // 20261124 ZJH 打开时就有报警（方案或品种文件坏了用了备份等）：数据可能有错，等人看过再开
    if (unackedAlarms() > 0) {
        raiseAlarm(QStringLiteral("开机没有自动开始生产：打开方案时有报警（%1），看过后点〔开始〕")
                       .arg(m_listAlarms.isEmpty() ? QString() : m_listAlarms.front().strText));
        return false;
    }
    QString strErr;
    // 20261124 ZJH 开不了（相机打不开、没有判定、寄存器区重叠……）：说清原因，等人处理
    if (!start(strErr)) {
        raiseAlarm(QStringLiteral("开机没有自动开始生产：%1").arg(strErr));
        return false;
    }
    qCInfo(lcCore).noquote() << "开机自动开始生产：" << doc()->project.strName;
    Q_EMIT toast(QStringLiteral("开机自动开始生产"));
    return true;
}

// 20261124 ZJH 图怎么来
bool AppController::setShotAcquire(const AcquireSetting& setting, QString& strErr) {
    const int nId = m_nShotId;
    const QStringList listModes{QStringLiteral("single"), QStringLiteral("burst"), QStringLiteral("linescan")};
    // 20261124 ZJH 超范围、不认识
    if (!listModes.contains(setting.strMode) || setting.nCount < 1 || setting.nCount > 100 ||
        (setting.strReply != QStringLiteral("each") && setting.strReply != QStringLiteral("merge")) ||
        setting.nGapMs < 100 || setting.nGapMs > 60000 || setting.nLines < 1 || setting.nLines > 100000 ||
        setting.nPasses < 1 || setting.nPasses > 20 ||
        (setting.strStitch != QStringLiteral("right") && setting.strStitch != QStringLiteral("down")) ||
        setting.nOverlap < 0 || setting.nOverlap > 10000) {
        strErr = QStringLiteral(
            "「图怎么来」设置不对：张数 1~100，张间超时 100~60000 ms，每趟行数 1~100000，趟数 1~20，"
            "重叠 0~10000");
        return false;
    }
    // 20261124 ZJH 换单拍 / 连拍 / 线扫自己一步撤销；同一种方式下连着改张数、超时等合成一步
    const bool bModeChanged = currentShot() && currentShot()->acquire.strMode != setting.strMode;
    return commit(
        QStringLiteral("改图怎么来"),
        [&](Document& docEdit, QString& strWhy) {
            Shot* pShot = findShot(docEdit.project, nId);
            if (!pShot) {
                strWhy = QStringLiteral("没选中拍照位");
                return false;
            }
            const QList<int> listCameras = pShot->acquire.listCameraIds;  // 20261124 ZJH 相机不在这里改
            pShot->acquire = setting;
            pShot->acquire.listCameraIds = listCameras;
            return true;
        },
        strErr, bModeChanged ? QString() : QStringLiteral("acquire:%1").arg(nId));
}

// 20261124 ZJH 一张图几件
bool AppController::setShotPieces(const QString& strKind, QString& strErr) {
    return setShotPieces(m_nShotId, strKind, strErr);  // 20261128 ZJH 和指定拍照位走同一条路
}

// 20261128 ZJH 指定拍照位的「一张图几件」（系统设置的平台类型页）
bool AppController::setShotPieces(int nShotId, const QString& strKind, QString& strErr) {
    const int nId = nShotId;
    // 20261124 ZJH 本版本只有单件、一图多件；20261126 ZJH 加阵列（拍角）
    // 20261126 ZJH 加对位（docs/17）
    if (strKind != QStringLiteral("single") && strKind != QStringLiteral("multi") &&
        strKind != QStringLiteral("array") && strKind != QStringLiteral("align")) {
        strErr = QStringLiteral("「一张图几件」本版本只有单件、一图多件、阵列（拍角）、对位");
        return false;
    }
    return commit(
        QStringLiteral("改一张图几件"),
        [&](Document& docEdit, QString& strWhy) {
            Shot* pShot = findShot(docEdit.project, nId);
            if (!pShot) {
                strWhy = QStringLiteral("没选中拍照位");
                return false;
            }
            pShot->strPieces = strKind;
            // 20261126 ZJH 改成阵列（拍角）：所在工位配上「当前轴位」的缺省地址（+18，被占了往后找）；
            // 这个工位的回复数据要是已经挪到连着 4 个双字会压着别的握手项的地方，当场报，先去 PLC 指令清单页改地址
            if (strKind == QStringLiteral("array")) {
                for (Station& station : docEdit.project.listStations) {
                    if (!hasArrayShot(station)) {
                        continue;
                    }
                    plc::placeAxisDefault(station.plcHandshake);
                    if (!plc::checkArrayHandshake(station.plcHandshake, strWhy)) {
                        strWhy = QStringLiteral("%1 的寄存器地址和阵列（拍角）对不上：%2").arg(station.strName, strWhy);
                        return false;
                    }
                }
            }
            // 20261126 ZJH 改成对位（docs/17 第 4.1 节）：所在工位配上「当前轴位」「当前角度」的缺省地址（+18、+22，被占了往后找）；
            // 回复数据连着 4 个双字会压着别的握手项的，当场报
            if (strKind == QStringLiteral("align")) {
                for (Station& station : docEdit.project.listStations) {
                    if (!hasAlignShot(station) && !hasRobotShot(station)) {
                        continue;
                    }
                    plc::placeAxisDefault(station.plcHandshake);
                    plc::placeAxisThetaDefault(station.plcHandshake);
                    if (!plc::checkAlignHandshake(station.plcHandshake, strWhy)) {
                        strWhy = QStringLiteral("%1 的寄存器地址和对位对不上：%2").arg(station.strName, strWhy);
                        return false;
                    }
                }
            }
            return true;
        },
        strErr);
}

// 20261124 ZJH 一图多件设置
bool AppController::setShotMulti(const MultiSetting& setting, QString& strErr) {
    const int nId = m_nShotId;
    // 20261124 ZJH 超范围
    if (setting.nMaxCount < 1 || setting.nMaxCount > 100 || setting.nExpectCount < 0 ||
        setting.nExpectCount > setting.nMaxCount ||
        (setting.strFirstAxis != QStringLiteral("x") && setting.strFirstAxis != QStringLiteral("y"))) {
        strErr = QStringLiteral("一图多件设置不对：最多几件 1~100，应有件数 0（不限）~ 最多几件");
        return false;
    }
    return commit(
        QStringLiteral("改一图多件设置"),
        [&](Document& docEdit, QString& strWhy) {
            Shot* pShot = findShot(docEdit.project, nId);
            if (!pShot) {
                strWhy = QStringLiteral("没选中拍照位");
                return false;
            }
            const QString strRobot = pShot->multi.strRobot;  // 20261128 ZJH 机器人取料由 setShotRobot 管，这里不动
            pShot->multi = setting;
            pShot->multi.strRobot = strRobot;
            return true;
        },
        strErr, QStringLiteral("multi:%1").arg(nId));
}

// 20261124 ZJH 多件结果区基址
bool AppController::setStationMultiBase(int nStationId, int nBase, QString& strErr) {
    return commit(
        QStringLiteral("改多件结果区基址"),
        [&](Document& docEdit, QString& strWhy) {
            Station* pStation = findStation(docEdit.project, nStationId);
            if (!pStation) {
                strWhy = QStringLiteral("工位 %1 不存在").arg(nStationId);
                return false;
            }
            pStation->nPlcMultiBase = nBase < 0 ? -1 : nBase;
            return true;
        },
        strErr, QStringLiteral("multibase:%1").arg(nStationId));
}

// 20261123 ZJH 存图根、磁盘下限、保留天数
bool AppController::setStorage(const StorageSetting& setting, QString& strErr) {
    // 20261124 ZJH 存图根、保留：管理员
    if (!can(UserLevel::Admin, strErr)) {
        return false;
    }
    // 20261123 ZJH 超范围
    if (setting.nMinFreeGb < 0 || setting.nMinFreeGb > 100000 || setting.nKeepDays < 1 || setting.nKeepDays > 3650 ||
        setting.nRecordKeepDays < 1 || setting.nRecordKeepDays > 3650) {
        strErr = QStringLiteral("存储设置不对：磁盘下限 0~100000 GB，图、记录保留 1~3650 天");
        return false;
    }
    return commit(
        QStringLiteral("改存储设置"),
        [&](Document& docEdit, QString&) {
            docEdit.project.storage = setting;
            return true;
        },
        strErr);
}

// 20261123 ZJH 存图根
QString AppController::imageRoot() const {
    const QString strRoot = doc() ? doc()->project.storage.strImageRoot.trimmed() : QString();
    return strRoot.isEmpty() ? QDir(m_strDataRoot).filePath(QStringLiteral("images")) : strRoot;
}

// 20261123 ZJH 记录库：第一次用时打开；保留天数改了重开
RecordDb& AppController::recordDb() {
    const int nKeepDays = doc() ? doc()->project.storage.nRecordKeepDays : StorageSetting{}.nRecordKeepDays;
    // 20261123 ZJH 还没开、或保留天数变了（生产中不换，正在写）
    if (!m_pRecordDb || (nKeepDays != m_nRecordKeepDays && !m_bRunning)) {
        m_pRecordDb.reset();
        m_pRecordDb = std::make_unique<RecordDb>(QDir(recordsDir(m_strDataRoot)).filePath(QStringLiteral("records.db")),
                                                 nKeepDays);
        m_nRecordKeepDays = nKeepDays;
        m_pRecordDb->setAlarmCallback([this](const QString& strAlarm) {
            QMetaObject::invokeMethod(this, [this, strAlarm] { raiseAlarm(strAlarm); }, Qt::QueuedConnection);
        });
        // 20261123 ZJH 库坏了另起新库等：报警
        if (!m_pRecordDb->openWarning().isEmpty()) {
            raiseAlarm(m_pRecordDb->openWarning());
        }
    }
    return *m_pRecordDb;
}

bool AppController::switchRecipe(int nRecipeNo, QString& strErr) {
    if (m_bRunning) {
        strErr = QStringLiteral("生产中不能换品种，先停止");
        return false;
    }
    if (!m_session.setCurrentRecipe(nRecipeNo, strErr)) {
        return false;
    }
    m_mapHistory.clear();                    // 20261119 ZJH 换了品种，历史不再代表这个品种
    endAllWafers(QStringLiteral("换品种"));  // 20261126 ZJH 蓝膜：清掉当前这一片（日志写剩几颗）
    resetAlign();                            // 20261126 ZJH 对位：最近一次的结果是上一个品种的
    recompute();
    logOp(QStringLiteral("换品种：%1").arg(doc()->mapRecipes.value(nRecipeNo).strName));
    Q_EMIT changed();
    Q_EMIT toast(QStringLiteral("已换到「%1」").arg(doc()->mapRecipes.value(nRecipeNo).strName));
    return true;
}

bool AppController::newRecipe(const QString& strName, bool bCopy, QString& strErr) {
    const int nFrom = currentRecipeNo();
    int nNewNo = 0;
    const bool bOk = commit(
        QStringLiteral("新建品种「%1」").arg(strName),
        [&](Document& docEdit, QString& strWhy) {
            nNewNo = addRecipe(docEdit, strName, bCopy ? std::optional<int>(nFrom) : std::nullopt, strWhy);
            return nNewNo > 0;
        },
        strErr);
    return bOk && switchRecipe(nNewNo, strErr);
}

// 20261124 ZJH 撤销、重做能不能做：工程师；动到整个方案的设置（存储、开机自动开始、方案口令）要管理员；
// 方案锁着、没解锁时不能动方案结构；撤到“没有方案”等于关方案，要管理员
bool AppController::undoRedoAllowed(const std::optional<Document>& optTarget, QString& strErr) const {
    if (!can(UserLevel::Engineer, strErr)) {
        return false;
    }
    if (!doc() || !optTarget) {
        return can(UserLevel::Admin, strErr);
    }
    const Project& projectNow = doc()->project;
    const Project& projectTarget = optTarget->project;
    if (projectNow.storage != projectTarget.storage || projectNow.bAutoStart != projectTarget.bAutoStart ||
        projectNow.strLockSalt != projectTarget.strLockSalt || projectNow.strLockHash != projectTarget.strLockHash) {
        if (!can(UserLevel::Admin, strErr)) {
            strErr = QStringLiteral("这一步动的是整个方案的设置（存储、开机自动开始、方案口令），%1").arg(strErr);
            return false;
        }
    }
    if (projectLocked() && !m_bProjectUnlocked && level() < UserLevel::Admin && !(projectNow == projectTarget)) {
        strErr = QStringLiteral("方案锁了：这一步要改方案结构，先点顶栏〔解锁方案〕输方案口令");
        return false;
    }
    return true;
}

bool AppController::undo() {
    QString strErr;
    if (m_bRunning || !m_session.canUndo()) {
        return false;
    }
    // 20261124 ZJH 撤销也是改：照修改一样查
    if (!undoRedoAllowed(*m_session.undoTarget().second, strErr)) {
        Q_EMIT toast(strErr);
        return false;
    }
    const QString strName = m_session.undoName();
    const QString strExposureBefore = exposureSignature();  // 20261126 ZJH 撤销前的曝光、增益
    m_session.undo();
    // 20261126 ZJH 参数变回去了：这个拍照位以前各拍的测量不代表现在的设置（和改参数时一样清掉，
    // 不然撤销后自动再抓的那一帧会把同一件重复记进“最近 20 件”；评审改）
    m_mapHistory.remove(m_nShotId);
    logOp(QStringLiteral("撤销：%1").arg(strName));
    Q_EMIT toast(QStringLiteral("已撤销：%1").arg(strName));
    queueRegrabIfExposureChanged(strExposureBefore);
    return true;
}

// 20261126 ZJH 撤销、重做以后：还在同一个拍照位、它的曝光或增益和之前不一样了，就排一次自动再抓一帧（图跟着曝光走）
void AppController::queueRegrabIfExposureChanged(const QString& strBefore) {
    const QString strAfter = exposureSignature();
    const Shot* pShot = currentShot();
    // 20261126 ZJH 没有拍照位、曝光增益没变、换了拍照位（开头的拍照位 id 不一样）：不抓
    if (!pShot || strBefore.isEmpty() || strAfter == strBefore ||
        strAfter.section(QLatin1Char('|'), 0, 0) != strBefore.section(QLatin1Char('|'), 0, 0)) {
        return;
    }
    for (const ToolEntry& tool : pShot->listTools) {
        // 20261126 ZJH 记在这个拍照位的第一个图像源名下（再抓是整个拍照位一起抓，只用它认“还在不在这个拍照位”）
        if (tool.strType == QStringLiteral("source")) {
            m_nRegrabTool = tool.nId;
            m_timerRegrab.start();
            return;
        }
    }
}

bool AppController::redo() {
    QString strErr;
    if (m_bRunning || !m_session.canRedo()) {
        return false;
    }
    if (!undoRedoAllowed(*m_session.redoTarget().second, strErr)) {
        Q_EMIT toast(strErr);
        return false;
    }
    const QString strName = m_session.redoName();
    const QString strExposureBefore = exposureSignature();  // 20261126 ZJH 重做前的曝光、增益
    m_session.redo();
    m_mapHistory.remove(m_nShotId);  // 20261126 ZJH 同撤销：参数变了，“最近 20 件”清掉
    logOp(QStringLiteral("重做：%1").arg(strName));
    Q_EMIT toast(QStringLiteral("已重做：%1").arg(strName));
    queueRegrabIfExposureChanged(strExposureBefore);
    return true;
}

// ================================================================ 生产

bool AppController::setMode(Mode eMode, QString& strErr) {
    // 20261119 ZJH 生产中切调机被拦
    if (eMode == Mode::Setup && m_bRunning) {
        strErr = QStringLiteral("生产中不能调机，先停止");
        return false;
    }
    // 20261124 ZJH 调机：工程师
    if (eMode == Mode::Setup && m_eMode != Mode::Setup && !can(UserLevel::Engineer, strErr)) {
        return false;
    }
    // 20261129 ZJH 进调机：先占调机中标记（之后上位机接口改不了参数）；占上以前上位机刚存下的改动先换上再进
    if (eMode == Mode::Setup && m_eMode != Mode::Setup && hasProject()) {
        QString strTuneErr;
        if (!m_session.setTuning(true, strTuneErr)) {
            strErr = QStringLiteral("进不了调机：%1").arg(strTuneErr);
            return false;
        }
        m_session.recheckExternal();  // 20261129 ZJH 这时还是生产画面，照生产的规矩换
    }
    m_eMode = eMode;
    // 20261129 ZJH 回到生产：放掉调机中标记，调机这一会儿别人存的改动（不该有，以防万一）换上
    if (eMode == Mode::Production) {
        m_session.setTuning(false, strErr);
        m_session.recheckExternal();
    }
    Q_EMIT changed();
    return true;
}

bool AppController::canStart(QString& strWhy) const {
    if (!doc()) {
        strWhy = QStringLiteral("还没有方案");
        return false;
    }
    // 20261124 ZJH 设了 PLC：各工位的寄存器区、多件结果区不能重叠（写结果会互相盖掉）
    if (plcSettings().isEnabled() && !plc::checkPlcAreas(doc()->project, strWhy)) {
        strWhy = QStringLiteral("寄存器区重叠，不能启动：%1").arg(strWhy);
        return false;
    }
    if (lineStopped()) {
        strWhy = QStringLiteral("停线了：%1。先复位").arg(m_strStopReason);
        return false;
    }
    // 20261119 ZJH 每个拍照位都要有判定工具（没有判定结果是“—”，不能生产）
    for (const Station& station : doc()->project.listStations) {
        for (const Shot& shot : station.listShots) {
            // 20261126 ZJH 阵列（拍角）不判好坏，不要判定工具（另外在 arrayShotsReady 里查）
            // 20261126 ZJH 对位（docs/17）只出补偿量，同样不要判定工具（另外在 alignShotsReady 里查）
            bool bJudge = shot.strPieces == QStringLiteral("array") || shot.strPieces == QStringLiteral("align");
            for (const ToolEntry& tool : shot.listTools) {
                bJudge = bJudge || tool.strType == QStringLiteral("judge");
            }
            if (!bJudge) {
                strWhy = QStringLiteral("%1 没有「判定」，结果只能是“—”，不能启动").arg(shot.strName);
                return false;
            }
            // 20261125 ZJH 结果区逐行定（docs/11 Q5a）：行冲突、数据项指的工具没了，都不让开始（编辑时允许先存，标红）
            if (plcSettings().isEnabled() && shot.bPlcRowsCustom && shot.strPieces != QStringLiteral("multi")) {
                const QStringList listWhy = plc::rowConflicts(shot.listPlcRows, station.plcHandshake);
                for (qsizetype k = 0; k < listWhy.size(); ++k) {
                    if (!listWhy[k].isEmpty()) {
                        strWhy = QStringLiteral("%1 的结果区第 %2 行%3，不能启动：到 PLC 指令清单页改地址")
                                     .arg(shot.strName)
                                     .arg(k + 1)
                                     .arg(listWhy[k]);
                        return false;
                    }
                }
                for (qsizetype k = 0; k < shot.listPlcRows.size(); ++k) {
                    const QString& strSource = shot.listPlcRows[k].strSource;
                    const int nToolId = strSource.section(QLatin1Char(':'), 1).section(QLatin1Char('.'), 0, 0).toInt();
                    bool bHave = nToolId == 0;  // 20261125 ZJH cpkReady、cavity 不指工具
                    for (const ToolEntry& tool : shot.listTools) {
                        bHave = bHave || tool.nId == nToolId;
                    }
                    if (!bHave) {
                        strWhy =
                            QStringLiteral(
                                "%1 的结果区第 %2 行要写的项，它的工具已经删了，不能启动：换一个数据项或删掉这一行")
                                .arg(shot.strName)
                                .arg(k + 1);
                        return false;
                    }
                }
            }
            // 20261123 ZJH 设了 PLC：判定项超过 20 项寄存器放不下（+60 ~ +99），按钉图上的结果数
            // （20261124 ZJH 一图多件不发判定项，不查；20261125 ZJH 逐行定的不占这 20 格，不查）
            const auto itResult = m_mapResults.constFind(shot.nId);
            // 20261125 ZJH 结果区逐行定：按钉图上的判定核对每行要写的项——判定里没启用的写不出值、没定上下限的算不出 CPK，
            // 一直写 0 又没人知道（评审发现）
            if (plcSettings().isEnabled() && shot.bPlcRowsCustom && shot.strPieces != QStringLiteral("multi") &&
                itResult != m_mapResults.constEnd() && !itResult->listPieces.isEmpty()) {
                const QList<JudgedItem>& listItems = itResult->listPieces.front().listItems;
                for (qsizetype k = 0; k < shot.listPlcRows.size(); ++k) {
                    const QString& strSource = shot.listPlcRows[k].strSource;
                    const bool bCpkRow = strSource.startsWith(QStringLiteral("cpk:"));
                    if (!bCpkRow && !strSource.startsWith(QStringLiteral("item:"))) {
                        continue;  // 20261125 ZJH 已就绪、腔体号不看判定
                    }
                    const QString strKey = strSource.section(QLatin1Char(':'), 1);
                    const JudgedItem* pItem = nullptr;
                    for (const JudgedItem& item : listItems) {
                        pItem = QStringLiteral("%1.%2").arg(item.nToolId).arg(item.strKey) == strKey ? &item : pItem;
                    }
                    if (!pItem || !pItem->bOn) {
                        strWhy = QStringLiteral("%1 的结果区第 %2 行要写的项在判定里没启用，写不出值，不能启动")
                                     .arg(shot.strName)
                                     .arg(k + 1);
                        return false;
                    }
                    if (bCpkRow && !pItem->bHasLimits) {
                        strWhy =
                            QStringLiteral("%1 的结果区第 %2 行要写「%3」的 CPK，可它没定上下限，算不出 CPK，不能启动")
                                .arg(shot.strName)
                                .arg(k + 1)
                                .arg(pItem->strLabel);
                        return false;
                    }
                }
            }
            if (plcSettings().isEnabled() && shot.strPieces != QStringLiteral("multi") &&
                shot.strPieces != QStringLiteral("array") && !shot.bPlcRowsCustom &&
                itResult != m_mapResults.constEnd() && !itResult->listPieces.isEmpty()) {
                int nOn = 0;
                for (const JudgedItem& item : itResult->listPieces.front().listItems) {
                    nOn += item.bOn ? 1 : 0;
                }
                // 20261125 ZJH 超限几项设得比定了上下限的项还多：永远判不了 NG（评审发现）
                const int nLimited = static_cast<int>(plc::cpkItemsOf(itResult->listPieces.front().listItems).size());
                if (shot.nNgItems > 1 && shot.nNgItems > nLimited) {
                    strWhy = QStringLiteral(
                                 "%1 设的是超限 %2 项及以上判 NG，可判定里定了上下限的只有 %3 项，"
                                 "永远判不了 NG：改小再启动")
                                 .arg(shot.strName)
                                 .arg(shot.nNgItems)
                                 .arg(nLimited);
                    return false;
                }
                // 20261125 ZJH 开了 CPK 发 PLC：每项 CPK 一格、已就绪一格也占位置
                const int nCpk =
                    shot.bCpkToPlc
                        ? static_cast<int>(plc::cpkItemsOf(itResult->listPieces.front().listItems).size()) + 1
                        : 0;
                if (nOn + nCpk > plc::s_nMaxValues) {
                    strWhy = QStringLiteral(
                                 "%1 的「判定」启用了 %2 项%4，发给 PLC 最多 %3 项（D+60 ~ D+99）：关掉几项再启动")
                                 .arg(shot.strName)
                                 .arg(nOn)
                                 .arg(plc::s_nMaxValues)
                                 .arg(nCpk > 0 ? QStringLiteral("、CPK %1 项（含已就绪）").arg(nCpk) : QString());
                    return false;
                }
            }
        }
    }
    // 20261126 ZJH 阵列（拍角）拍照位：一台相机、有定位工具、品种里阵列填好、做过九点标定、寄存器对
    return arrayShotsReady(strWhy) && alignShotsReady(strWhy) && robotShotsReady(strWhy);
}

bool AppController::start(QString& strErr) {
    if (m_bRunning) {
        return true;
    }
    // 20261126 ZJH 开始生产的这一会儿（预热时界面还在转）不接 PLC 触发的标定：不然标定存进方案时快照已经取过，
    // 这一轮生产用的还是旧标定
    m_bStarting = true;
    const auto guardStarting = qScopeGuard([this] { m_bStarting = false; });
    stopManualCommand();  // 20261123 ZJH 手动指令别在生产中还写 PLC
    // 20261123 ZJH 开始生产时关实时
    if (m_nLiveCamera) {
        QString strIgnored;
        setLive(false, strIgnored);
    }
    if (!canStart(strErr)) {
        return false;
    }
    // 20261128 ZJH 各拍照位用到的相机都要打开了才能开生产（相机打不开时部分相机能用只是给调机用的，生产不能带病开）
    {
        QList<int> listUsed;
        for (const Station& station : doc()->project.listStations) {
            for (const Shot& shot : station.listShots) {
                for (int nId : shotCameraIds(shot)) {
                    if (!listUsed.contains(nId)) {
                        listUsed << nId;
                    }
                }
            }
        }
        QString strWhy;
        if (!ensureCameras(listUsed, strWhy)) {
            strErr = QStringLiteral("相机打不开，不能启动：%1").arg(strWhy);
            return false;
        }
    }
    QString strFlushErr;
    // 20261119 ZJH 开生产前把方案落盘；存不下不能开（磁盘上的方案和正在用的对不上）
    if (!m_session.flush(strFlushErr)) {
        strErr = QStringLiteral("方案保存失败，不能启动：%1").arg(strFlushErr);
        raiseAlarm(strErr);
        return false;
    }
    // 20261123 ZJH 硬触发的相机切到等 IO
    if (!m_pCameras->setProduction(true, strErr)) {
        strErr = QStringLiteral("相机切到生产失败，不能启动：%1").arg(strErr);
        m_pCameras->setProduction(false, strFlushErr);
        return false;
    }
    m_pRecords = std::make_unique<RecordWriter>(recordsDir(m_strDataRoot));
    m_pRecords->setAlarmCallback([this](const QString& strAlarm) {  // 20261119 ZJH 记录队列满、写盘失败都报警
        QMetaObject::invokeMethod(this, [this, strAlarm] { raiseAlarm(strAlarm); }, Qt::QueuedConnection);
    });
    const auto pSnapshot = m_session.snapshot();
    // 20261123 ZJH 存图：按方案的存储设置；报警排进界面线程
    ImageSaver::Options saveOptions;
    saveOptions.strRoot = imageRoot();
    saveOptions.nMinFreeBytes = static_cast<qint64>(doc()->project.storage.nMinFreeGb) << 30;
    saveOptions.nKeepDays = doc()->project.storage.nKeepDays;
    m_pSaver = std::make_unique<ImageSaver>(saveOptions);
    m_pSaver->setAlarmCallback([this](const QString& strAlarm) {
        QMetaObject::invokeMethod(this, [this, strAlarm] { raiseAlarm(strAlarm); }, Qt::QueuedConnection);
    });
    RecordDb* pDb = &recordDb();  // 20261123 ZJH 记录库
    seedCpkFromRecords();         // 20261125 ZJH 重开软件后 CPK 接着上次的件算
    for (const Station& station : doc()->project.listStations) {
        auto pRunner = std::make_unique<StationRunner>(m_registry, *m_pCameras, station.nId);
        pRunner->setDocument(pSnapshot, currentRecipeNo());
        RecordWriter* pRecords = m_pRecords.get();
        ImageSaver* pSaver = m_pSaver.get();
        // 20261119 ZJH 每一拍都进记录和界面队列（统计、连续 NG、停线要看每一拍，不能用会丢帧的显示槽）
        BoundedQueue<ShotOutput>* pQueue = &m_queueOutputs;
        CpkTracker* pCpk = &m_cpk;  // 20261125 ZJH CPK 统计
        pRunner->setOutputCallback([pRecords, pQueue, pSaver, pDb, pSnapshot, pCpk](const ShotOutput& output) {
            const ShotResult& result = *output.pResult;
            pRecords->add(result);
            // 20261125 ZJH 单件的拍进 CPK（一图多件、连拍不算；没算出来的项 CpkTracker 自己不收）
            // 20261126 ZJH 阵列（拍角）的拍不判好坏，不进 CPK
            if (!result.bMulti && !result.bBurst && !result.bArray && !result.bAlign && !result.listPieces.isEmpty()) {
                pCpk->add(result.nShotId, result.nRecipeNo, result.nCavity, result.listPieces.front().listItems);
            }
            // 20261123 ZJH 名字、存图设置按开始生产时的方案（生产中方案结构不会变）
            const Shot* pShot = findShot(pSnapshot->project, result.nShotId);
            const Station* pStation = findStation(pSnapshot->project, result.nStationId);
            const QString strStation = pStation ? pStation->strName : QString();
            const QString strShot = pShot ? pShot->strName : QStringLiteral("拍照号 %1").arg(result.nShotNo);
            QStringList listImages;
            // 20261124 ZJH 连拍：每一张都存，文件名加“_张k”（漏的那张没有图）；多出来的帧也存下来备查
            if (pShot && result.bBurst) {
                ShotImages imagesAll;
                QStringList listSuffixes;
                for (int k = 0; k < output.listBurstImages.size(); ++k) {
                    for (const Frame& frame : output.listBurstImages[k]) {
                        imagesAll.append(frame);
                        listSuffixes.append(QStringLiteral("张%1").arg(k + 1));
                    }
                }
                for (int k = 0; k < output.listExtraFrames.size(); ++k) {
                    imagesAll.append(output.listExtraFrames[k]);
                    listSuffixes.append(QStringLiteral("多%1").arg(k + 1));
                }
                listImages = pSaver->add(result, imagesAll, pShot->save, strStation, strShot, listSuffixes);
            } else if (pShot) {
                listImages = pSaver->add(result, output.images, pShot->save, strStation, strShot);
            }
            RecordRow row = RecordRow::fromResult(result, strStation, strShot,
                                                  pSnapshot->mapRecipes.value(result.nRecipeNo).strName, listImages);
            row.strProject =
                pSnapshot->project.strName;  // 20261125 ZJH 方案名（记录库按数据根共用，补 CPK 要按方案分）
            pDb->add(row);
            pQueue->push(output);
        });
        pRunner->setAlarmCallback([this](const QString& strAlarm) {
            QMetaObject::invokeMethod(this, [this, strAlarm] { raiseAlarm(strAlarm); }, Qt::QueuedConnection);
        });
        m_mapRunners[station.nId] = std::move(pRunner);
    }
    // 20261126 ZJH 预热（待确认 320）：深度学习模型先载好、空跑一次，第一拍不因载模型超时；没准备好不开
    if (!warmRunners(pSnapshot, currentRecipeNo(), strErr)) {
        strErr = QStringLiteral("不能启动：%1").arg(strErr);
        m_mapRunners.clear();
        m_pSaver.reset();
        m_pRecords.reset();
        QString strIgnored;
        m_pCameras->setProduction(false, strIgnored);
        raiseAlarm(strErr);
        return false;
    }
    m_mapStats.clear();
    m_mapLastOutput.clear();
    QString strStale;
    drainOutputs(strStale);  // 20261119 ZJH 清掉上一轮剩的
    m_mapStats.clear();
    m_mapLastOutput.clear();
    m_nOutputsDroppedSeen = m_queueOutputs.droppedCount();
    // 20261124 ZJH 生产派活表：之后的 PLC 检测、连拍由通讯线程直接派
    {
        auto pRoute = std::make_unique<PlcRoute>();
        pRoute->pDoc = pSnapshot;
        for (auto& [nStationId, pRunner] : m_mapRunners) {
            pRoute->mapRunners[nStationId] = pRunner.get();
        }
        pRoute->nDecimals = plcSettings().nDecimals;
        pRoute->nRecipeNo = currentRecipeNo();           // 20261126 ZJH 蓝膜取阵列尺寸用
        pRoute->strProjectDir = m_session.projectDir();  // 20261126 ZJH 蓝膜落盘文件名用
        pRoute->pPlc = m_pPlc;
        std::lock_guard<std::mutex> lockRoute(m_mutexRoute);
        m_pRoute = std::move(pRoute);
    }
    restoreWafers();      // 20261126 ZJH 阵列拍照位上次没取完的片接着取（docs/09 第 5 节）
    clearAlignRuntime();  // 20261127 ZJH 对位：上一轮拍到一半的位置不能拼到这一轮的件上
    m_bRunning = true;
    m_eMode = Mode::Production;
    m_session.setTuning(false, strErr);  // 20261129 ZJH 生产中不占调机中标记，上位机接口能改参数
    m_bNotRunningAlarmed = false;
    // 20261123 ZJH 没设 PLC：照 P1 按间隔模拟触发；设了 PLC：只由 PLC 的检测指令触发
    // 20261128 ZJH 像 PLC 那样等上一轮的结果再发下一次：隔一小会儿看一次，到了间隔、工位空了才触发（见 productionTick）
    if (!plcSettings().isEnabled()) {
        m_mapAutoLastMs.clear();  // 20261128 ZJH 第一次触发照旧在开始后一个间隔
        m_bAutoSlowNoted = false;
        m_clockAuto.start();
        m_timerTrigger.start(s_nAutoPollMs);
    }
    // 20261123 ZJH 告诉 PLC 视觉在运行
    if (m_pPlc) {
        m_pPlc->setVisionState(plc::s_nStateRunning);
    }
    m_timerPoll.start();
    logOp(QStringLiteral("开始生产"));  // 20261124 ZJH 开成了才记
    Q_EMIT changed();
    m_session.recheckExternal();  // 20261129 ZJH 从调机直接开始的：调机这一会儿别人存的改动换上
    return true;
}

void AppController::stop() {
    if (m_bRunning) {
        logOp(QStringLiteral("停止生产"));
    }
    // 20261124 ZJH 先撤掉派活表（正在派的那一条派完才拿得到锁），之后通讯线程收到检测直接回 −3，再拆运行器
    {
        std::lock_guard<std::mutex> lockRoute(m_mutexRoute);
        m_pRoute.reset();
    }
    clearAlignRuntime();  // 20261127 ZJH 对位：拍到一半的位置作废（停下来这一会儿可能换了件）
    m_timerTrigger.stop();
    m_timerPoll.stop();
    m_mapRunners.clear();  // 20261119 ZJH 析构时等工作线程结束
    QString strLateStop;   // 20261119 ZJH 停止时还没取的拍也计入统计（停止后不再停线）
    drainOutputs(strLateStop);
    if (m_pRecords) {
        m_pRecords->flush(3000);
        m_pRecords.reset();
    }
    m_pSaver.reset();  // 20261123 ZJH 写完剩下的图（最多等 5 秒）
    // 20261123 ZJH 硬触发的相机切回软触发（调机〔抓一帧〕要能拍）
    if (m_pCameras) {
        QString strCamErr;
        if (!m_pCameras->setProduction(false, strCamErr) && m_bRunning) {
            raiseAlarm(strCamErr);
        }
    }
    // 20261123 ZJH 记录库留着（记录页签要查），等写空
    if (m_pRecordDb) {
        m_pRecordDb->flush(3000);
    }
    // 20261123 ZJH 告诉 PLC 视觉停了
    if (m_pPlc) {
        m_pPlc->setVisionState(plc::s_nStateStopped);
    }
    if (m_bRunning) {
        m_bRunning = false;
        // 20261123 ZJH 生产中 PLC 换过品种：钉图上按现在的品种重算
        if (m_bChangedWhileRunning && doc()) {
            ensureSelection();
            recompute();
        }
        m_bChangedWhileRunning = false;
        Q_EMIT changed();
    }
}

// 20261119 ZJH 模拟触发：每个工位按拍照号依次触发
// 20261127 ZJH 工位里有两个以上拍照位、而且都能一起拍（单拍、单件、各用一台不同的相机）：照现场 PLC「一起拍」的样子
// 一次触发全部（docs/11 第 11 节）；有一个不能一起拍的就照原来一个一个触发
// 20261128 ZJH 像现场 PLC 那样等结果再发下一次：离上一次触发够一个间隔、而且这个工位上一轮都做完了才触发。
// 原来按固定间隔一直往队里塞，一轮检测比间隔慢（工控机四个拍照位一起拍一轮约 440 ms、间隔 400 ms）就越积越多，
// 十分钟排满 64 拍报“触发太快”，排满时画面上的结果落后半分钟
void AppController::productionTick() {
    if (!doc()) {
        return;
    }
    const qint64 nNowMs = m_clockAuto.elapsed();  // 20261128 ZJH 开始生产到现在
    for (const Station& station : doc()->project.listStations) {
        const auto it = m_mapRunners.find(station.nId);
        if (it == m_mapRunners.end()) {
            continue;
        }
        const qint64 nLastMs = m_mapAutoLastMs.count(station.nId) ? m_mapAutoLastMs[station.nId] : 0;
        // 20261128 ZJH 离上一次还不到一个间隔：不触发
        if (nNowMs - nLastMs < m_nIntervalMs) {
            continue;
        }
        // 20261128 ZJH 到了间隔、上一轮还没做完：等它做完再触发（日志里记一次，现场看得出节拍是检测定的）
        if (!it->second->idle()) {
            if (!m_bAutoSlowNoted) {
                m_bAutoSlowNoted = true;
                qCInfo(lcCore).noquote() << QStringLiteral(
                                                "自动触发：%1 一轮检测比触发间隔 %2 ms 慢，等上一轮做完再触发下一次")
                                                .arg(station.strName)
                                                .arg(m_nIntervalMs);
            }
            continue;
        }
        m_mapAutoLastMs[station.nId] = nNowMs;
        QList<int> listAllNos;  // 20261127 ZJH 这个工位全部拍照号
        for (const Shot& shot : station.listShots) {
            listAllNos.append(shot.nNo);
        }
        QString strWhy;
        if (listAllNos.size() >= 2 && shotsCanGroup(doc()->project, station.nId, listAllNos, strWhy)) {
            it->second->triggerGroup(listAllNos, strWhy);  // 20261127 ZJH 排满会自己报警
            continue;
        }
        for (const Shot& shot : station.listShots) {
            QString strErr;
            // 20261124 ZJH 连拍：模拟 PLC 发连拍开始、马上发连拍结束（软触发连取一串，收齐就回）；上一串没完不重开
            if (shot.acquire.strMode == QStringLiteral("burst")) {
                if (!it->second->burstActive() && it->second->startBurst(shot.nNo, 0, strErr)) {
                    it->second->endBurst(shot.nNo, strErr);
                }
                continue;
            }
            it->second->trigger(shot.nNo, strErr);  // 20261119 ZJH 排满会自己报警
        }
    }
}

// 20261119 ZJH 取各工位最新结果
void AppController::pollProduction() {
    // 20261119 ZJH 界面队列满过（界面卡太久）：统计不全了，报警一次
    if (m_queueOutputs.droppedCount() > m_nOutputsDroppedSeen) {
        m_nOutputsDroppedSeen = m_queueOutputs.droppedCount();
        raiseAlarm(QStringLiteral("界面跟不上，有 %1 拍没计入统计").arg(m_nOutputsDroppedSeen));
    }
    QString strStopReason;  // 20261119 ZJH 这一轮里第一个要停线的原因
    const bool bAny = drainOutputs(strStopReason);
    // 20261119 ZJH 采集失败、超时：数据可能有错，停线等人工复位
    if (!strStopReason.isEmpty()) {
        stopLine(strStopReason);
        return;
    }
    if (bAny) {
        Q_EMIT productionUpdated();
    }
}

// 20261119 ZJH 取完队列里的每一拍，更新统计、连续 NG 报警；遇到采集失败或超时记下停线原因
bool AppController::drainOutputs(QString& strStopReason) {
    bool bAny = false;
    while (std::optional<ShotOutput> optOut = m_queueOutputs.pop(0)) {
        bAny = true;
        const ShotResult& result = *optOut->pResult;
        m_mapLastOutput[result.nShotId] =
            std::make_shared<const ShotOutput>(*optOut);  // 20261119 ZJH 显示每个拍照位最新的一拍
        ShotStat& stat = m_mapStats[result.nShotId];
        // 20261119 ZJH 采集失败、超时：不计 OK/NG，要停线
        if (result.nCode == shot_code::s_nGrabFailed || result.nCode == shot_code::s_nTimeout) {
            if (strStopReason.isEmpty()) {
                strStopReason = result.strReason;
            }
            continue;
        }
        // 20261126 ZJH 阵列（拍角）的拍不判好坏，不进 OK / NG 统计、不算连续 NG
        // 20261126 ZJH 对位的拍同样不判好坏（只出补偿量）
        if (result.bArray || result.bAlign) {
            continue;
        }
        if (result.bOk) {
            ++stat.nOk;
            stat.nConsecNg = 0;
            stat.bNgAlarmed = false;
        } else {
            ++stat.nNg;
            ++stat.nConsecNg;
            // 20261119 ZJH 连续 N 拍 NG 报一次，不是每拍都报
            if (doc() && stat.nConsecNg >= doc()->project.nConsecutiveNg && !stat.bNgAlarmed) {
                stat.bNgAlarmed = true;
                const Shot* pShot = findShot(doc()->project, result.nShotId);
                raiseAlarm(QStringLiteral("%1 连续 %2 拍 NG：%3")
                               .arg(pShot ? pShot->strName : QString())
                               .arg(stat.nConsecNg)
                               .arg(result.strReason));
            }
        }
    }
    return bAny;
}

void AppController::stopLine(const QString& strReason) {
    stop();
    m_strStopReason = strReason;
    raiseAlarm(QStringLiteral("停线：%1（排除后点复位）").arg(strReason));
    Q_EMIT changed();
}

void AppController::resetLine() {
    if (!m_strStopReason.isEmpty()) {
        logOp(QStringLiteral("复位（%1）").arg(m_strStopReason));
    }
    m_strStopReason.clear();
    m_nExternalBusy = 0;
    m_session.recheckExternal();  // 20261129 ZJH 因为别人改的品种换不上停的：复位时再看一次，还换不上再停
    Q_EMIT changed();
}

void AppController::raiseAlarm(const QString& strText) {
    m_listAlarms.append({QDateTime::currentDateTime(), strText, false});
    qCWarning(lcCore).noquote() << "报警：" << strText;
    Q_EMIT alarmRaised(strText);
    Q_EMIT changed();
}

int AppController::unackedAlarms() const {
    int n = 0;
    for (const Alarm& alarm : m_listAlarms) {
        n += alarm.bAcked ? 0 : 1;
    }
    return n;
}

void AppController::ackAllAlarms() {
    for (Alarm& alarm : m_listAlarms) {
        alarm.bAcked = true;
    }
    Q_EMIT changed();
}

// ================================================================ PLC

// 20261123 ZJH 方案里的 PLC 设置；没方案或读不了时当没设
PlcSettings AppController::plcSettings() const {
    PlcSettings settings;
    QString strErr;
    // 20261123 ZJH 方案打开时已校验过，这里读不了只会是没方案
    if (doc()) {
        plcSettingsFromJson(doc()->project.plc, settings, strErr);
    }
    return settings;
}

AppController::PlcState AppController::plcState() const {
    // 20261123 ZJH 没设 PLC
    if (!plcSettings().isEnabled()) {
        return PlcState::None;
    }
    return m_pPlc && m_pPlc->isConnected() ? PlcState::Connected : PlcState::Disconnected;
}

QString AppController::plcStatusText() const {
    const PlcSettings settings = plcSettings();
    // 20261123 ZJH 没设 PLC
    if (!settings.isEnabled()) {
        return QStringLiteral("没设 PLC");
    }
    // 20261123 ZJH 设置不全，建不了连接
    if (!m_pPlc) {
        return QStringLiteral("PLC 没连：%1").arg(m_strPlcSetupError);
    }
    // 20261123 ZJH 连着
    if (m_pPlc->isConnected()) {
        return QStringLiteral("PLC 已连接：%1").arg(m_pPlc->describe());
    }
    const QString strWhy = m_pPlc->lastError();  // 20261123 ZJH 断开的原因
    return strWhy.isEmpty() ? QStringLiteral("PLC 正在连：%1").arg(m_pPlc->describe())
                            : QStringLiteral("PLC 断开：%1").arg(strWhy);
}

// 20261123 ZJH 改 PLC 设置：进撤销（它是方案的一部分）
bool AppController::setPlcSettings(const PlcSettings& settings, QString& strErr) {
    const JsonNode node = plcSettingsToJson(settings);
    PlcSettings settingsCheck;
    // 20261123 ZJH 先按读文件的规矩校验一遍（数超范围等）
    if (!plcSettingsFromJson(node, settingsCheck, strErr)) {
        return false;
    }
    return commit(
        QStringLiteral("改 PLC 设置"),
        [&node](Document& docEdit, QString&) {
            docEdit.project.plc = node;
            return true;
        },
        strErr);  // 20261123 ZJH 不合并：界面上改完一项才提交一次，每次都能单独撤销
}

// 20261125 ZJH 改一条指令的现场码
bool AppController::setPlcCommandCode(int nInternal, int nSiteCode, QString& strErr) {
    PlcSettings settings = plcSettings();
    // 20261125 ZJH 改回内部码：从改过的里去掉
    if (nSiteCode == nInternal) {
        settings.mapCommandCodes.remove(nInternal);
    } else {
        settings.mapCommandCodes.insert(nInternal, nSiteCode);
    }
    // 20261125 ZJH 重号、为 0：不改，说清是哪两条
    if (!plc_cmd::checkCodes(settings, strErr)) {
        return false;
    }
    return setPlcSettings(settings, strErr);
}

// 20261125 ZJH 改工位的握手区布局
bool AppController::setStationHandshake(int nStationId, const PlcHandshake& hs, QString& strErr) {
    // 20261125 ZJH 一套布局自己不对：说是哪两项
    if (!plc::checkHandshake(hs, strErr)) {
        return false;
    }
    return commit(
        QStringLiteral("改 PLC 寄存器地址"),
        [&](Document& docEdit, QString& strWhy) {
            Station* pStation = nullptr;
            for (Station& station : docEdit.project.listStations) {
                pStation = station.nId == nStationId ? &station : pStation;
            }
            // 20261125 ZJH 工位没了
            if (!pStation) {
                strWhy = QStringLiteral("工位不存在");
                return false;
            }
            pStation->plcHandshake = hs;
            // 20261126 ZJH 有阵列（拍角）拍照位的工位：当前轴位不能没有（〔地址恢复默认〕会把它清掉，这里配回缺省地址）；
            // 回复数据在阵列拍照位上连着占 4 个双字，挪到会压着别的握手项的地方当场报（docs/09 第 7.1 节）
            if (hasArrayShot(*pStation)) {
                plc::placeAxisDefault(pStation->plcHandshake);
                if (!plc::checkArrayHandshake(pStation->plcHandshake, strWhy)) {
                    return false;
                }
            }
            // 20261126 ZJH 有对位拍照位的工位同理：当前轴位、当前角度不能没有，回复数据的 4 个双字不能压着别的握手项
            // 20261128 ZJH 机器人取料拍照位一样（docs/20 第 3 节）
            if (hasAlignShot(*pStation) || hasRobotShot(*pStation)) {
                plc::placeAxisDefault(pStation->plcHandshake);
                plc::placeAxisThetaDefault(pStation->plcHandshake);
                if (!plc::checkAlignHandshake(pStation->plcHandshake, strWhy)) {
                    return false;
                }
            }
            // 20261125 ZJH 挪远了和别的工位、多件结果区撞上：不改
            return plc::checkPlcAreas(docEdit.project, strWhy);
        },
        strErr);
}

// 20261125 ZJH 当前拍照位的结果区逐行定
bool AppController::setShotPlcRows(bool bCustom, const QList<PlcValueRow>& listRows, QString& strErr,
                                   const QString& strMergeKey) {
    const int nId = m_nShotId;
    // 20261125 ZJH 每行基本检查：说是第几行
    for (qsizetype k = 0; k < listRows.size(); ++k) {
        QString strWhy;
        if (!plc::checkRow(listRows[k], strWhy)) {
            strErr = QStringLiteral("结果区第 %1 行：%2").arg(k + 1).arg(strWhy);
            return false;
        }
    }
    return commit(
        QStringLiteral("改结果区"),
        [&](Document& docEdit, QString& strWhy) {
            Shot* pShot = findShot(docEdit.project, nId);
            // 20261125 ZJH 拍照位没了
            if (!pShot) {
                strWhy = QStringLiteral("没选中拍照位");
                return false;
            }
            pShot->bPlcRowsCustom = bCustom;
            pShot->listPlcRows = listRows;
            return true;
        },
        strErr, strMergeKey);
}

// 20261125 ZJH 指令码全部恢复默认
bool AppController::resetPlcCommandCodes(QString& strErr) {
    PlcSettings settings = plcSettings();
    // 20261125 ZJH 本来就是默认：不进撤销栈
    if (settings.mapCommandCodes.isEmpty()) {
        return true;
    }
    settings.mapCommandCodes.clear();
    return setPlcSettings(settings, strErr);
}

// 20261123 ZJH 设置或工位基址变了才重建通讯线程
void AppController::refreshPlc() {
    PlcSettings settings;
    QString strErr;
    const bool bHave = doc() && plcSettingsFromJson(doc()->project.plc, settings, strErr) && settings.isEnabled();
    QString strSig;  // 20261123 ZJH 设置加各工位（id、基址、名字）拼成一串；没设 PLC 为空
    // 20261123 ZJH 设了 PLC 才有
    if (bHave) {
        strSig = QString::fromUtf8(
            QJsonDocument(plcSettingsToJson(settings).toQJson().toObject()).toJson(QJsonDocument::Compact));
        for (const Station& station : doc()->project.listStations) {
            strSig += QStringLiteral("|%1:%2:%3").arg(station.nId).arg(station.nPlcBase).arg(station.strName);
            // 20261124 ZJH 多件结果区（基址、大小）变了也要重建
            strSig += QStringLiteral(":%1:%2").arg(plc::multiAreaBase(station)).arg(plc::multiAreaWords(station));
            // 20261125 ZJH 握手区布局变了也要重建
            for (const plc::HandshakeField& field : plc::handshakeFields(station.plcHandshake)) {
                strSig += QStringLiteral(":%1+%2x%3").arg(field.strKey).arg(field.nOffset).arg(field.nWords);
            }
            strSig += station.plcHandshake.bHighWordFirst ? QStringLiteral(":high") : QStringLiteral(":low");
            // 20261125 ZJH 逐行定的行（位置、占几个字）变了也要重建（没检成时要清的块跟着变）
            for (const Shot& shot : station.listShots) {
                if (shot.bPlcRowsCustom) {
                    strSig += QStringLiteral(":rows%1").arg(shot.nNo);
                    for (const PlcValueRow& row : shot.listPlcRows) {
                        strSig += QStringLiteral(",%1x%2").arg(row.nOffset).arg(plc::rowWords(row));
                    }
                }
            }
        }
        // 20261123 ZJH 相机取图超时也算进去（等检测回复的上限跟着变）
        strSig += QStringLiteral("|grab:%1").arg(maxGrabTimeoutMs(doc()->project));
    }
    // 20261123 ZJH 没变：不动（不断开）
    if (strSig == m_strPlcSig) {
        return;
    }
    m_strPlcSig = strSig;
    m_strPlcSetupError.clear();
    stopManualCommand();        // 20261123 ZJH 手动指令手里拿着旧的通讯线程：先叫停
    plc_port::setProvider({});  // 20261123 ZJH 先让工具回到缺省，再停旧线程
    m_pPlc.reset();
    // 20261123 ZJH 没设 PLC：工具照 P1 写进程内的表
    if (!bHave) {
        return;
    }
    std::unique_ptr<comm::IPlcLink> pLink = comm::makePlcLink(settings, strErr);
    // 20261123 ZJH 设置不全（没填 IP 等）：不连，工具报没连上，生产时收不到指令
    if (!pLink) {
        m_strPlcSetupError = strErr;
        plc_port::Provider provider;
        provider.fnOnline = [] { return false; };
        provider.fnTest = [strErr](QString& strWhy) {
            strWhy = strErr;
            return false;
        };
        provider.bHandshakeWrites = true;
        plc_port::setProvider(provider);
        return;
    }
    QList<comm::PlcStation> listStations;  // 20261123 ZJH 各工位的基址
    for (const Station& station : doc()->project.listStations) {
        // 20261124 ZJH 带上多件结果区（没有一图多件的拍照位时大小为 0）
        comm::PlcStation plcStation{station.nId,
                                    station.nPlcBase,
                                    station.strName,
                                    plc::multiAreaBase(station),
                                    plc::multiAreaWords(station),
                                    station.plcHandshake};  // 20261125 ZJH 带握手区布局
        // 20261125 ZJH 逐行定的拍照位：没检成时写的全 0 块
        for (const Shot& shot : station.listShots) {
            if (shot.bPlcRowsCustom && shot.strPieces != QStringLiteral("multi")) {
                plcStation.mapZeroRows.insert(
                    shot.nNo, plc::packRows(shot.listPlcRows, settings.nDecimals, station.plcHandshake.bHighWordFirst,
                                            [](const QString&) { return std::optional<double>(); }));
            }
        }
        listStations.append(plcStation);
    }
    // 20261123 ZJH 等检测回复的上限：取图（按最慢的相机）+ 整拍检测都超时还多留 2 秒
    const RunnerOptions options;
    // 20261126 ZJH 等一条指令回复的上限；记下来，PLC 触发的标定存进方案前要看过没过这个时限
    const int nReplyTimeoutMs = maxGrabTimeoutMs(doc()->project) + options.nShotTimeoutMs + 2000;
    m_nPlcReplyTimeoutMs = nReplyTimeoutMs;
    m_pPlc = std::make_shared<comm::PlcAgent>(std::move(pLink), settings, listStations, *m_pPlcSink, nReplyTimeoutMs);
    m_pPlc->setAlarmCallback([this](const QString& strText) {
        QMetaObject::invokeMethod(this, [this, strText] { raiseAlarm(strText); }, Qt::QueuedConnection);
    });
    m_pPlc->setStateCallback(
        [this](bool) { QMetaObject::invokeMethod(this, [this] { Q_EMIT changed(); }, Qt::QueuedConnection); });
    m_pPlc->setVisionState(m_bRunning ? plc::s_nStateRunning : plc::s_nStateStopped);
    m_pPlc->start();
    // 20261123 ZJH 工具问 PLC：持弱引用，通讯线程换掉后不会碰到已删的对象
    std::weak_ptr<comm::PlcAgent> pWeak = m_pPlc;
    QList<std::pair<int, int>> listBases;  // 20261123 ZJH 测试连通时读一遍各工位的 PLC 写区：起始地址、几个字
    for (const comm::PlcStation& station : listStations) {
        const auto [nFrom, nSpan] = plc::plcReadSpan(station.hs);  // 20261125 ZJH 按工位的布局
        listBases.append({station.nBase + nFrom, nSpan});
    }
    plc_port::Provider provider;
    provider.fnOnline = [pWeak] {
        const std::shared_ptr<comm::PlcAgent> pAgent = pWeak.lock();
        return pAgent && pAgent->isConnected();
    };
    provider.fnTest = [pWeak, listBases](QString& strWhy) {
        const std::shared_ptr<comm::PlcAgent> pAgent = pWeak.lock();
        // 20261123 ZJH 通讯线程已换掉
        if (!pAgent) {
            strWhy = QStringLiteral("PLC 设置刚改过，再点一次");
            return false;
        }
        // 20261123 ZJH 没连上：说原因
        if (!pAgent->isConnected()) {
            strWhy = QStringLiteral("PLC 连不上：%1").arg(pAgent->lastError());
            return false;
        }
        // 20261123 ZJH 连上了：每个工位的 +0 ~ +7 读一遍（地址、软元件不对会在这里报出来）
        for (const auto& [nBase, nSpan] : listBases) {
            QList<quint16> listWords;
            QString strErr;
            if (!pAgent->readWords(nBase, nSpan, listWords, strErr)) {
                strWhy = QStringLiteral("读 PLC 地址 %1 起 %2 个字失败：%3").arg(nBase).arg(nSpan).arg(strErr);
                return false;
            }
        }
        return true;
    };
    provider.bHandshakeWrites = true;
    provider.strName = m_pPlc->describe();
    plc_port::setProvider(provider);
}

// 20261123 ZJH 做一条 PLC 指令
void AppController::handlePlcCommand(const comm::PlcCommand& command, const comm::ICommandSink::ReplyFn& fnReply) {
    comm::PlcReply reply;
    reply.nResult = shot_code::s_nOk;
    // 20261123 ZJH 复位：等于界面上点〔复位〕（报警不确认）
    if (command.nCode == plc::s_nCmdReset) {
        resetLine();
        fnReply(reply);
        return;
    }
    // 20261123 ZJH 查当前品种
    if (command.nCode == plc::s_nCmdQueryRecipe) {
        reply.optData = currentRecipeNo();
        fnReply(reply);
        return;
    }
    // 20261123 ZJH 换品种：品种号 0 或不存在回 −2
    if (command.nCode == plc::s_nCmdSwitchRecipe) {
        QString strErr;
        // 20261123 ZJH 换不了
        if (!switchRecipeByPlc(command.nParam1, strErr)) {
            qCWarning(lcCore).noquote() << "PLC 换品种" << command.nParam1 << "失败：" << strErr;
            reply.nResult = shot_code::s_nBadParam;
        }
        fnReply(reply);
        return;
    }
    // 20261124 ZJH 检测、连拍开始 / 结束本该在通讯线程里直接派（PlcSink），走到这里也照样派
    dispatchProductionCommand(command, fnReply);
}

// 20261127 ZJH 一起拍（docs/11 第 11 节）：参数 1 按位选的拍照位一起取图、同时算，结果合起来回一次。
// 结果码合起来（有没检成的回第一个失败码，否则有 NG 回 2，全 OK 回 1）；数值从结果区起一个接一个排：
// 先按拍照号从小到大排各拍照位启用的判定项，再排开了「CPK 发给 PLC」的拍照位各项的 CPK，最后一格 CPK 已就绪。
// 不能一起拍的（见 shotsCanGroup）、腔体号不对、有拍照位的结果区是逐行定的：回 −2，原因进日志
void AppController::dispatchDetectGroup(const PlcRoute& route, StationRunner& runner, const comm::PlcCommand& command,
                                        const comm::ICommandSink::ReplyFn& fnReply) {
    comm::PlcReply reply;
    reply.optData = command.nParam1;  // 20261127 ZJH 不管成败都回选的那几位（+56 不留上一条的）
    const QList<int> listShotNos = plc::groupShotNos(command.nParam1);
    // 20261127 ZJH 回 −2 并把原因记进日志（PLC 那头只看得到码）
    const auto reject = [&](const QString& strWhy) {
        qCWarning(lcCore).noquote() << "PLC 一起拍（参数 1 =" << command.nParam1 << "）回 −2：" << strWhy;
        reply.nResult = shot_code::s_nBadParam;
        fnReply(reply);
    };
    // 20261127 ZJH 一个都没选、选到第 16 位以上
    if (listShotNos.isEmpty()) {
        reject(QStringLiteral("参数 1 要按位选拍照号（第 1 位 = 拍照号 1，最多到第 %1 位），至少选一个")
                   .arg(plc::s_nGroupMaxShots));
        return;
    }
    QString strErr;
    // 20261127 ZJH 选的拍照位不能一起拍（不存在、不是单拍单件、相机重了）
    if (!shotsCanGroup(route.pDoc->project, command.nStationId, listShotNos, strErr)) {
        reject(strErr);
        return;
    }
    // 20261127 ZJH 腔体号（参数 2）不在 0 ~ 999：不认识（和检测一样）
    if (command.nParam2 < 0 || command.nParam2 > 999) {
        reject(QStringLiteral("腔体号（参数 2）是 %1，要 0 ~ 999").arg(command.nParam2));
        return;
    }
    // 20261127 ZJH 每个拍照位怎么发 CPK：在这里取好，工作线程里不碰方案
    struct GroupShot {
        bool bCpk = false;          // 20261127 ZJH 这个拍照位开了「CPK 发给 PLC」
        bool bCpkByCavity = false;  // 20261127 ZJH CPK 按腔体号分开算
        int nCpkWindow = 0;         // 20261127 ZJH CPK 按最近几件
    };
    QList<GroupShot> listShots;
    for (int nShotNo : listShotNos) {
        const Shot* pShot = findShotByNo(route.pDoc->project, command.nStationId, nShotNo);
        // 20261127 ZJH 结果区逐行定的拍照位：这一版一起拍只按缺省的排法回，不悄悄换成别的地址
        if (pShot->bPlcRowsCustom) {
            reject(QStringLiteral("拍照号 %1（%2）的结果区是逐行定的，一起拍只按缺省排法回；"
                                  "在 PLC 指令清单里把它的结果区〔恢复默认〕")
                       .arg(nShotNo)
                       .arg(pShot->strName));
            return;
        }
        listShots.append({pShot->bCpkToPlc, pShot->bCpkByCavity, pShot->nCpkWindow});
    }
    const int nMask = command.nParam1;
    const int nDecimals = route.nDecimals;
    CpkTracker* pCpk = &m_cpk;
    const bool bQueued = runner.triggerGroup(
        listShotNos, strErr,
        [this, fnReply, nMask, listShots, nDecimals, pCpk](const QList<ShotOutput>* pOutputs) {
            comm::PlcReply replyDone;
            replyDone.optData = nMask;
            // 20261127 ZJH 没做就停了（停止生产）：回 −3
            if (!pOutputs || pOutputs->size() != listShots.size()) {
                replyDone.nResult = shot_code::s_nGrabFailed;
                fnReply(replyDone);
                return;
            }
            QList<int> listCodes;  // 20261127 ZJH 各拍照位的结果码
            // 20261127 ZJH 评审改：有拍照位这一拍有工具没量出来——判定只列量出来的项，它占的格数会比平时少，后面拍照位的数
            // 就挪到了它的地址上，PLC 按固定地址读到的是错位的数。这种时候数值区整个写 0，结果码照常回（NG 或失败码）
            bool bShort = false;
            QList<double> listCpkCells;  // 20261127 ZJH 排在判定项后面的 CPK
            bool bAnyCpk = false;        // 20261127 ZJH 有拍照位要发 CPK
            bool bCpkReady = true;       // 20261127 ZJH 要发的 CPK 每一项都算出来了
            // 20261127 ZJH 写进 PLC 以后要补回写用时的那几拍
            QList<std::tuple<int, quint64, QDateTime>> listRecords;
            for (qsizetype i = 0; i < pOutputs->size(); ++i) {
                const ShotResult& result = *(*pOutputs)[i].pResult;
                listCodes.append(result.nCode);
                listRecords.append({result.nStationId, result.nSeq, result.dtTime});
                const QList<JudgedItem> listItems =
                    result.listPieces.isEmpty() ? QList<JudgedItem>() : result.listPieces.front().listItems;
                bShort = bShort || result.nCode < 0 || result.listPieces.isEmpty();
                for (const ToolRun& run :
                     result.listPieces.isEmpty() ? QList<ToolRun>() : result.listPieces.front().listTools) {
                    bShort = bShort || (!run.result.ok() && run.strType != QStringLiteral("judge") &&
                                        run.strType != QStringLiteral("send"));
                }
                // 20261127 ZJH 判定项按启用的顺序，无效的发 0（和检测一样）
                for (const JudgedItem& item : listItems) {
                    if (item.bOn) {
                        replyDone.listValues.append(item.bValid ? item.dValue : std::nan(""));
                    }
                }
                // 20261127 ZJH 这个拍照位要发 CPK：每项一格，样本不够写 0
                if (listShots[i].bCpk) {
                    bAnyCpk = true;
                    const QList<CpkRow> listCpkRows =
                        pCpk->rows(result.nShotId, result.nRecipeNo, listShots[i].bCpkByCavity ? result.nCavity : 0,
                                   listShots[i].nCpkWindow);
                    const QList<JudgedItem> listCpkItems = plc::cpkItemsOf(listItems);
                    bCpkReady = bCpkReady && !listCpkItems.isEmpty();
                    for (const JudgedItem& item : listCpkItems) {
                        const QString strKey = QStringLiteral("%1.%2").arg(item.nToolId).arg(item.strKey);
                        std::optional<double> optCpk;
                        for (const CpkRow& row : listCpkRows) {
                            optCpk = row.strKey == strKey ? row.optCpk : optCpk;
                        }
                        bCpkReady = bCpkReady && optCpk.has_value();
                        listCpkCells.append(optCpk ? *optCpk : 0.0);
                    }
                }
            }
            replyDone.nResult = plc::mergedGroupCode(listCodes);
            // 20261127 ZJH CPK 接在所有判定项后面，最后一格已就绪（写进去正好是 1 或 0）
            if (bAnyCpk) {
                replyDone.listValues.append(listCpkCells);
                replyDone.listValues.append(bCpkReady ? 1.0 / std::pow(10.0, nDecimals) : 0.0);
            }
            if (bShort) {
                qCWarning(lcCore).noquote()
                    << "PLC 一起拍：有拍照位这一拍有工具没量出来，各项的地址对不齐，数值区全写 0，结果码"
                    << replyDone.nResult;
                replyDone.listValues.clear();
            }
            // 20261127 ZJH 超过 20 项寄存器放不下：不能只发前 20 项当成功，回 −7
            if (replyDone.listValues.size() > plc::s_nMaxValues) {
                qCWarning(lcCore).noquote() << "PLC 一起拍：要回" << replyDone.listValues.size() << "项，结果区只放得下"
                                            << plc::s_nMaxValues << "项，回 −7";
                replyDone.nResult = shot_code::s_nCalcFailed;
                replyDone.listValues.clear();
            }
            // 20261127 ZJH 写进 PLC 以后把回写用时补进这几拍的记录（排进界面线程，记录库在那边管）
            replyDone.fnWritten = [this, listRecords](double dMsTotal, double dMsWrite) {
                QMetaObject::invokeMethod(
                    this,
                    [this, listRecords, dMsTotal, dMsWrite] {
                        for (const auto& [nStationId, nSeq, dtTime] : listRecords) {
                            recordDb().setReplyTimes(nStationId, nSeq, dtTime, dMsTotal, dMsWrite);
                        }
                    },
                    Qt::QueuedConnection);
            };
            fnReply(replyDone);
        },
        ShotTag{command.nParam2, command.strSerial});  // 20261127 ZJH 腔体号、序列号几个拍照位共用
    // 20261127 ZJH 排不进（能不能一起拍上面已经查过）：排满了，检测跟不上，回 −4
    if (!bQueued) {
        qCWarning(lcCore).noquote() << "PLC 一起拍排不进：" << strErr;
        reply.nResult = shot_code::s_nTimeout;
        fnReply(reply);
    }
}

// 20261124 ZJH 哪些是生产指令
bool AppController::isProductionCommand(int nCode) {
    // 20261126 ZJH 蓝膜的标定、拍角、取下一颗、取失败也在通讯线程里派
    // 20261126 ZJH 对位的三条指令（docs/17）同样在通讯线程里派
    // 20261127 ZJH 一起拍（docs/11 第 11 节）也是
    return nCode == plc::s_nCmdDetect || nCode == plc::s_nCmdBurstStart || nCode == plc::s_nCmdBurstEnd ||
           nCode == plc::s_nCmdDetectGroup || isFilmCommand(nCode) || plc::isAlignCommand(nCode);
}

// 20261124 ZJH 生产指令：通讯线程里直接派
void AppController::dispatchProductionCommand(const comm::PlcCommand& commandIn,
                                              const comm::ICommandSink::ReplyFn& fnReply) {
    std::lock_guard<std::mutex> lock(m_mutexRoute);  // 20261124 ZJH 拿着锁派：停止生产要等派完才拆运行器
    comm::PlcCommand command = commandIn;            // 20261202 ZJH 对位（全拍）要把拍照号补上，拷一份
    comm::PlcReply reply;
    reply.optData = command.nParam1;  // 20261123 ZJH 检测不管成败都回拍照号（+56 不留上一条的）
    // 20261126 ZJH 没在生产时的标定开始、走位完成：排进界面线程当场抓图做（没标定不让开始生产，标定得在调机状态也能做）
    // 20261126 ZJH 对位标定的两条指令同理（docs/17 第 4.2 节）
    if (!m_pRoute && (command.nCode == plc::s_nCmdCalibStart || command.nCode == plc::s_nCmdCalibStep ||
                      command.nCode == plc::s_nCmdAlignCalibStart || command.nCode == plc::s_nCmdAlignCalibStep)) {
        const qint64 nArrivedMs = QDateTime::currentMSecsSinceEpoch();  // 20261126 ZJH 排过去要多久不一定，记下到的时间
        QMetaObject::invokeMethod(
            this, [this, command, fnReply, nArrivedMs] { handleFilmSetup(command, fnReply, nArrivedMs); },
            Qt::QueuedConnection);
        return;
    }
    // 20261123 ZJH 没在生产（调机中、停线中）：回 −3，报一次警（PLC 一直发也只报一次）
    if (!m_pRoute) {
        reply.nResult = shot_code::s_nGrabFailed;
        if (!m_bNotRunningAlarmed.exchange(true)) {
            QMetaObject::invokeMethod(
                this,
                [this] {
                    raiseAlarm(lineStopped() ? QStringLiteral("PLC 发来检测，视觉停线中（回 −3）：先排除再复位")
                                             : QStringLiteral("PLC 发来检测，视觉没在生产（回 −3）：点〔开始〕"));
                },
                Qt::QueuedConnection);
        }
        fnReply(reply);
        return;
    }
    const PlcRoute& route = *m_pRoute;
    const auto it = route.mapRunners.find(command.nStationId);
    // 20261127 ZJH 一起拍：参数 1 不是拍照号，是按位选的拍照位，单独派
    if (command.nCode == plc::s_nCmdDetectGroup) {
        // 20261127 ZJH 工位没有运行器：参数错
        if (it == route.mapRunners.end()) {
            reply.nResult = shot_code::s_nBadParam;
            fnReply(reply);
            return;
        }
        dispatchDetectGroup(route, *it->second, command, fnReply);
        return;
    }
    // 20261202 ZJH 对位（全拍）：参数不看，从这个工位里拍照号最小的那个抓点拍照位拍起（工位里没有抓点的拍照位：参数错）
    if (command.nCode == plc::s_nCmdAlignAll) {
        const Station* pStationAll = findStation(route.pDoc->project, command.nStationId);
        const QList<const Shot*> listAlignShots = pStationAll ? align::alignShots(*pStationAll) : QList<const Shot*>{};
        command.nParam1 = listAlignShots.isEmpty() ? 0 : listAlignShots.first()->nNo;
    }
    const Shot* pShot =
        command.nParam1 > 0 ? findShotByNo(route.pDoc->project, command.nStationId, command.nParam1) : nullptr;
    // 20261123 ZJH 拍照号为 0 或负数、这个工位没有这个拍照号、工位没有运行器：参数错
    if (!pShot || it == route.mapRunners.end()) {
        reply.nResult = shot_code::s_nBadParam;
        fnReply(reply);
        return;
    }
    StationRunner& runner = *it->second;
    // 20261126 ZJH 蓝膜（docs/09 第 7 节）：标定、拍角要拍图的排给运行器，做完在工作线程里回；取下一颗、取失败当场回
    // 20261126 ZJH 对位（docs/17 第 4 节）：三条指令都要拍图，同样排给运行器，做完在工作线程里回
    if (isFilmCommand(command.nCode) || plc::isAlignCommand(command.nCode)) {
        FilmJob job;
        if (!makeFilmJob(*route.pDoc, route.nRecipeNo, route.nDecimals, command, fnReply, job)) {
            reply.nResult = shot_code::s_nBadParam;
            fnReply(reply);
            return;
        }
        job.strProjectDir = route.strProjectDir;
        job.nArrivedMs = QDateTime::currentMSecsSinceEpoch();
        StationRunner* pRunner = &runner;
        const FilmCapture fnCapture = [pRunner](const FilmJob& jobNow, FilmDone fnDone, QString& strWhy) {
            const bool bQueued = pRunner->trigger(
                jobNow.shot.nNo, strWhy,
                [fnDone](const ShotOutput* pOutput) {
                    fnDone(pOutput && pOutput->pResult ? pOutput->pResult.get() : nullptr,
                           pOutput ? pOutput->images : ShotImages{});
                },
                // 20261127 ZJH 对位拍照位上做标定（对位标定 40 / 41，相机移动机构的九点 20 / 21）：只取图不跑工具——
                // 图里是标定 Mark，产品的工具必然找不到，跑了只留一串 NG 记录和 NG 图，跑到超时还会停线
                // 20261128 ZJH 机器人取料拍照位上做对位 / 手眼标定（40 / 41）同理（docs/20 第 3.1 节）
                ShotTag{0, jobNow.command.strSerial,
                        (jobNow.shot.strPieces == QStringLiteral("align") && jobNow.command.nCode != plc::s_nCmdAlign &&
                         jobNow.command.nCode != plc::s_nCmdAlignAll) ||
                            (jobNow.shot.strPieces == QStringLiteral("multi") && jobNow.shot.multi.isRobot() &&
                             plc::isAlignCommand(jobNow.command.nCode))});
            return bQueued ? 0 : shot_code::s_nTimeout;  // 20261126 ZJH 排满了：和检测一样回 −4
        };
        // 20261126 ZJH 对位：补上对位参数、各相机的对位标定再派
        if (plc::isAlignCommand(command.nCode)) {
            if (!prepareAlignJob(*route.pDoc, job)) {
                reply.nResult = shot_code::s_nBadParam;  // 20261126 ZJH 相机号不对
                fnReply(reply);
                return;
            }
            dispatchAlign(job, fnCapture);
            return;
        }
        dispatchFilm(job, fnCapture);
        return;
    }
    // 20261124 ZJH 连拍开始、结束（docs/07 第 3 节）
    if (command.nCode == plc::s_nCmdBurstStart || command.nCode == plc::s_nCmdBurstEnd) {
        dispatchBurst(route, runner, command, fnReply);
        return;
    }
    // 20261124 ZJH 连拍的拍照号不能发「检测」：要用连拍开始 / 结束
    if (pShot->acquire.strMode == QStringLiteral("burst")) {
        qCWarning(lcCore).noquote() << "PLC 对连拍拍照号" << command.nParam1
                                    << "发了检测，回 −2（要用连拍开始 / 结束）";
        reply.nResult = shot_code::s_nBadParam;
        fnReply(reply);
        return;
    }
    // 20261125 ZJH 腔体号（参数 2）不在 0 ~ 999：不认识，回参数错（0 = 没给；评审发现：太大的垃圾值会每个开一个统计窗口）
    if (command.nParam2 < 0 || command.nParam2 > 999) {
        qCWarning(lcCore).noquote() << "PLC 检测的腔体号（参数 2）是" << command.nParam2 << "，要 0 ~ 999，回 −2";
        reply.nResult = shot_code::s_nBadParam;
        fnReply(reply);
        return;
    }
    QString strErr;
    const int nShotNo = command.nParam1;  // 20261123 ZJH 拍照号
    // 20261124 ZJH 一图多件：回多件结果区（判定项不发，每件一串放不下）；在这里取好，工作线程里不碰方案
    const bool bMulti = pShot->strPieces == QStringLiteral("multi");
    const Station* pStationCmd = findStation(route.pDoc->project, command.nStationId);
    const int nMultiWords = pStationCmd ? plc::multiAreaWords(*pStationCmd) : 0;
    const bool bHighFirst = pStationCmd && pStationCmd->plcHandshake.bHighWordFirst;  // 20261125 ZJH 字序
    const int nDecimals = route.nDecimals;
    // 20261125 ZJH CPK 发给 PLC（docs/11 Q22）：拍照位开了才发，一图多件不发
    const bool bCpk = pShot->bCpkToPlc && !bMulti;
    const bool bCpkByCavity = pShot->bCpkByCavity;
    const int nCpkWindow = pShot->nCpkWindow;
    CpkTracker* pCpk = &m_cpk;
    // 20261125 ZJH 结果区逐行定（docs/11 Q5a）：在这里拷一份行，工作线程里不碰方案
    const bool bCustomRows = pShot->bPlcRowsCustom && !bMulti;
    const QList<PlcValueRow> listRows = pShot->listPlcRows;
    // 20261128 ZJH 机器人取料（docs/20 第 3 节）：结果交给「取下一颗」；相机在机器人上时这一拍带上 PLC 写的机器人位姿
    const bool bRobot = bMulti && pShot->multi.isRobot();
    ShotTag tagDetect{command.nParam2, command.strSerial};  // 20261125 ZJH 腔体号、序列号（docs/11 Q19）
    if (bRobot && pShot->multi.robotOnHand() && command.bHasAxis && command.bHasTheta) {
        tagDetect.optRobotPose = align::StagePose{plc::unscaledValue(command.nAxisX, nDecimals),
                                                  plc::unscaledValue(command.nAxisY, nDecimals),
                                                  plc::unscaledValue(command.nAxisT, nDecimals)};
    }
    // 20261123 ZJH 做完在工作线程里回：结果码、拍照号、判定项
    const bool bQueued = runner.trigger(
        nShotNo, strErr,
        [this, fnReply, nShotNo, bMulti, nMultiWords, nDecimals, bCpk, bCpkByCavity, nCpkWindow, pCpk, bHighFirst,
         bCustomRows, listRows, bRobot](const ShotOutput* pOutput) {
            comm::PlcReply replyDone;
            replyDone.optData = nShotNo;
            // 20261123 ZJH 没做就停了（停止生产）：回 −3
            if (!pOutput || !pOutput->pResult) {
                replyDone.nResult = shot_code::s_nGrabFailed;
                fnReply(replyDone);
                return;
            }
            const ShotResult& result = *pOutput->pResult;
            replyDone.nResult = result.nCode;
            // 20261123 ZJH 写进 PLC 以后把回写、受理到写回的用时补进这一拍的记录（排进界面线程，记录库在那边管）
            replyDone.fnWritten = [this, nStationId = result.nStationId, nSeq = result.nSeq, dtTime = result.dtTime](
                                      double dMsTotal, double dMsWrite) {
                QMetaObject::invokeMethod(
                    this,
                    [this, nStationId, nSeq, dtTime, dMsTotal, dMsWrite] {
                        recordDb().setReplyTimes(nStationId, nSeq, dtTime, dMsTotal, dMsWrite);
                    },
                    Qt::QueuedConnection);
            };
            // 20261128 ZJH 机器人取料：这一拍的件交给「取下一颗」（没检成的也交：上一拍的件不能接着给）
            if (bRobot) {
                noteRobotPicks(result);
            }
            // 20261124 ZJH 一图多件：件数、每件状态和毫米坐标（结果码是负数时全 0）
            if (bMulti) {
                replyDone.listMultiWords = plc::packMultiArea(&result, nMultiWords, nDecimals, bHighFirst);
                fnReply(replyDone);
                return;
            }
            // 20261125 ZJH 结果区逐行定：每行按数据项取值（没算出来、没检成、样本不够的写 0），按块写
            if (bCustomRows) {
                const QList<JudgedItem> listItems =
                    result.listPieces.isEmpty() ? QList<JudgedItem>() : result.listPieces.front().listItems;
                const QList<CpkRow> listCpk =
                    pCpk->rows(result.nShotId, result.nRecipeNo, bCpkByCavity ? result.nCavity : 0, nCpkWindow);
                // 20261125 ZJH 某个 “item:/cpk:工具id.项” 的值
                const auto valueOf = [&](const QString& strSource) -> std::optional<double> {
                    const QString strKey = strSource.section(QLatin1Char(':'), 1);
                    if (strSource.startsWith(QStringLiteral("item:"))) {
                        for (const JudgedItem& item : listItems) {
                            if (QStringLiteral("%1.%2").arg(item.nToolId).arg(item.strKey) == strKey && item.bValid) {
                                return item.dValue;
                            }
                        }
                        return std::nullopt;
                    }
                    if (strSource.startsWith(QStringLiteral("cpk:"))) {
                        for (const CpkRow& row : listCpk) {
                            if (row.strKey == strKey) {
                                return row.optCpk;
                            }
                        }
                        return std::nullopt;
                    }
                    if (strSource == QStringLiteral("cavity")) {
                        return result.nCavity;
                    }
                    return std::nullopt;
                };
                // 20261125 ZJH 已就绪：表里有 CPK 行、每一行都算出来了才是 1
                bool bReady = false;
                for (const PlcValueRow& row : listRows) {
                    if (row.strSource.startsWith(QStringLiteral("cpk:"))) {
                        bReady = valueOf(row.strSource).has_value();
                        if (!bReady) {
                            break;
                        }
                    }
                }
                // 20261126 ZJH 码内容：“code:工具id” 这个工具这一拍读到的文字
                const auto textOf = [&](const QString& strSource) -> QString {
                    const int nToolId = strSource.section(QLatin1Char(':'), 1).toInt();
                    for (const ToolRun& run :
                         result.listPieces.isEmpty() ? QList<ToolRun>() : result.listPieces.front().listTools) {
                        if (run.nToolId == nToolId) {
                            return run.result.strText;
                        }
                    }
                    return {};
                };
                replyDone.listBlocks = plc::packRows(
                    listRows, nDecimals, bHighFirst,
                    [&](const QString& strSource) -> std::optional<double> {
                        return strSource == QStringLiteral("cpkReady") ? std::optional<double>(bReady ? 1.0 : 0.0)
                                                                       : valueOf(strSource);
                    },
                    textOf);
                replyDone.bCustomRows = true;
                fnReply(replyDone);
                return;
            }
            // 20261123 ZJH 判定项按启用的顺序，无效的发 0
            if (!result.listPieces.isEmpty()) {
                for (const JudgedItem& item : result.listPieces.front().listItems) {
                    if (item.bOn) {
                        replyDone.listValues.append(item.bValid ? item.dValue : std::nan(""));
                    }
                }
            }
            // 20261125 ZJH CPK：每项一格（这一件已经进了窗口；样本不够写 0），最后一格已就绪（每项都有 CPK 才是 1）
            if (bCpk && !result.listPieces.isEmpty()) {
                const QList<CpkRow> listRows =
                    pCpk->rows(result.nShotId, result.nRecipeNo, bCpkByCavity ? result.nCavity : 0, nCpkWindow);
                const QList<JudgedItem> listCpkItems = plc::cpkItemsOf(result.listPieces.front().listItems);
                bool bReady = !listCpkItems.isEmpty();  // 20261125 ZJH 一项能算 CPK 的都没有：不算就绪（评审发现）
                for (const JudgedItem& item : listCpkItems) {
                    const QString strKey = QStringLiteral("%1.%2").arg(item.nToolId).arg(item.strKey);
                    std::optional<double> optCpk;
                    for (const CpkRow& row : listRows) {
                        optCpk = row.strKey == strKey ? row.optCpk : optCpk;
                    }
                    bReady = bReady && optCpk.has_value();
                    replyDone.listValues.append(optCpk ? *optCpk : 0.0);
                }
                // 20261125 ZJH 已就绪写 1 或 0（数值统一乘倍率，这里先除回去，写进去正好是 1）
                replyDone.listValues.append(bReady ? 1.0 / std::pow(10.0, nDecimals) : 0.0);
            }
            // 20261123 ZJH 超过 20 项寄存器放不下：不能只发前 20 项当成功，回 −7（调机时开始生产就拦了，这里防一手）
            if (replyDone.listValues.size() > plc::s_nMaxValues) {
                replyDone.nResult = shot_code::s_nCalcFailed;
                replyDone.listValues.clear();
            }
            fnReply(replyDone);
        },
        tagDetect);
    // 20261123 ZJH 排不进（拍照号上面已经查过）：排满了，检测跟不上，回 −4
    if (!bQueued) {
        reply.nResult = shot_code::s_nTimeout;
        fnReply(reply);
    }
}

// 20261124 ZJH 连拍开始、结束
void AppController::dispatchBurst(const PlcRoute& route, StationRunner& runner, const comm::PlcCommand& command,
                                  const comm::ICommandSink::ReplyFn& fnReply) {
    comm::PlcReply reply;
    reply.optData = command.nParam1;  // 20261124 ZJH 回拍照号
    const Station* pStation = findStation(route.pDoc->project, command.nStationId);
    const int nWords = pStation ? plc::multiAreaWords(*pStation) : 0;  // 20261124 ZJH 逐张结果区多大
    const int nBase = pStation ? plc::multiAreaBase(*pStation) : 0;    // 20261124 ZJH 逐张结果区基址
    const int nDecimals = route.nDecimals;
    const bool bHighFirst = pStation && pStation->plcHandshake.bHighWordFirst;  // 20261125 ZJH 字序
    const Shot* pShot = findShotByNo(route.pDoc->project, command.nStationId, command.nParam1);
    QString strErr;
    // 20261124 ZJH 连拍开始：逐张回时每张检完写结果区第 k 格，再把“已写张数”改成 k
    if (command.nCode == plc::s_nCmdBurstStart) {
        const bool bEach = pShot->acquire.strReply == QStringLiteral("each");
        const std::weak_ptr<comm::PlcAgent> pWeak = route.pPlc;
        // 20261124 ZJH 先把结果区清 0（上一串的不能留着）
        if (const std::shared_ptr<comm::PlcAgent> pAgent = pWeak.lock(); pAgent && nWords > 0) {
            pAgent->postWords(nBase, QList<quint16>(nWords, 0));
        }
        StationRunner::BurstFrameCallback fnFrame;
        if (bEach && nWords > 0) {
            fnFrame = [pWeak, nBase, nWords, nDecimals, bHighFirst](const BurstFrame& frame) {
                const std::shared_ptr<comm::PlcAgent> pAgent = pWeak.lock();
                const int nAt = plc::s_nMultiPieces + plc::s_nWordsPerPiece * (frame.nNo - 1);
                if (!pAgent || nAt + plc::s_nWordsPerPiece > nWords) {
                    return;
                }
                pAgent->postWords(nBase + nAt, plc::packBurstFrame(frame, nDecimals, bHighFirst));
                pAgent->postWords(nBase + plc::s_nMultiCount, {static_cast<quint16>(frame.nNo)});
            };
        }
        reply.nResult = runner.startBurst(command.nParam1, command.nParam2, strErr, std::move(fnFrame))
                            ? shot_code::s_nOk
                            : shot_code::s_nBadParam;
        if (reply.nResult != shot_code::s_nOk) {
            qCWarning(lcCore).noquote() << "PLC 连拍开始失败：" << strErr;
        }
        fnReply(reply);
        return;
    }
    // 20261124 ZJH 连拍结束：整串收完回汇总码、收到张数，结果区写满
    const int nShotNo = command.nParam1;
    const bool bQueued =
        runner.endBurst(nShotNo, strErr, [fnReply, nShotNo, nWords, nDecimals, bHighFirst](const ShotOutput* pOutput) {
            comm::PlcReply replyDone;
            replyDone.optData = nShotNo;
            if (!pOutput || !pOutput->pResult) {
                replyDone.nResult = shot_code::s_nGrabFailed;
                fnReply(replyDone);
                return;
            }
            const ShotResult& series = *pOutput->pResult;
            replyDone.nResult = series.nCode;
            replyDone.optData = series.nBurstReceived;  // 20261124 ZJH +56 收到几张
            replyDone.listMultiWords = plc::packBurstArea(&series, nWords, nDecimals, bHighFirst);
            fnReply(replyDone);
        });
    // 20261124 ZJH 没有在收的一串
    if (!bQueued) {
        qCWarning(lcCore).noquote() << "PLC 连拍结束：" << strErr;
        reply.nResult = shot_code::s_nBadParam;
        fnReply(reply);
    }
}

// 20261126 ZJH 预热各工位
bool AppController::warmRunners(std::shared_ptr<const Document> pDoc, int nRecipeNo, QString& strErr) {
    if (m_mapRunners.empty() || !pDoc) {
        return true;
    }
    // 20261126 ZJH 各工位做完来报：还剩几个、第一个失败的原因（回调在工作线程里，状态共享出去，等超时走了也不悬空）
    struct WarmState {
        std::mutex mutex;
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
            },
            strPushErr);
        if (!bQueued) {
            std::lock_guard<std::mutex> lock(pState->mutex);
            --pState->nLeft;
            pState->strErr = pState->strErr.isEmpty() ? strPushErr : pState->strErr;
        }
    }
    // 20261126 ZJH 有深度学习工具才转圈（载模型要几百毫秒到几秒）；别的工具预热是空的，一下就完
    bool bSlow = false;
    for (const Station& station : pDoc->project.listStations) {
        for (const Shot& shot : station.listShots) {
            for (const ToolEntry& tool : shot.listTools) {
                // 20261127 ZJH AI 找线、AI 匹配也要载模型；20261128 ZJH 字符识别（缺省 Deep OCR）也要
                bSlow = bSlow || tool.strType == QStringLiteral("dl") || tool.strType == QStringLiteral("ailine") ||
                        tool.strType == QStringLiteral("aimatch") || tool.strType == QStringLiteral("ocr") ||
                        tool.strType == QStringLiteral("anomaly");  // 20261129 ZJH 异常检测也要载模型
            }
        }
    }
    if (bSlow) {
        Q_EMIT busyStarted(QStringLiteral("正在准备深度学习模型"));
    }
    QElapsedTimer timer;
    timer.start();
    bool bDone = false;
    while (timer.elapsed() < m_nWarmTimeoutMs) {
        {
            std::lock_guard<std::mutex> lock(pState->mutex);
            bDone = pState->nLeft <= 0;
        }
        if (bDone) {
            break;
        }
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);  // 20261126 ZJH 界面照常刷新，不收鼠标键盘
        QThread::msleep(5);
    }
    if (bSlow) {
        Q_EMIT busyFinished();
    }
    std::lock_guard<std::mutex> lock(pState->mutex);
    // 20261126 ZJH 超时：不算准备好
    if (!bDone) {
        strErr = QStringLiteral("准备深度学习模型超时（等了 %1 秒还没好）").arg(m_nWarmTimeoutMs / 1000.0, 0, 'f', 1);
        return false;
    }
    if (!pState->strErr.isEmpty()) {
        strErr = pState->strErr;
        return false;
    }
    return true;  // 20261126 ZJH 各工位都准备好了
}

// 20261129 ZJH 调机中标记：有方案、在调机画面时占着；别人占着时失败
bool AppController::syncTuning(QString& strErr) {
    const bool bWant = m_session.hasProject() && m_eMode == Mode::Setup;
    if (bWant == m_session.tuning()) {
        return true;
    }
    return m_session.setTuning(bWant, strErr);
}

// 20261129 ZJH 别人（上位机接口）存了方案（用户 2026-11-29）
void AppController::onExternalSaved() {
    // 20261129 ZJH 调机时不换（人正在调，撤销栈里是他的步）：回到生产时再看（setMode 里 recheckExternal）。
    // 调机时上位机接口存不了；别的程序要是存了，观微这边再存同一个品种会失败并说清是谁改的
    if (!doc() || m_eMode == Mode::Setup || m_bInExternal) {
        return;
    }
    m_bInExternal = true;
    const auto guard = qScopeGuard([this] { m_bInExternal = false; });
    const Session::ExternalReload reload = m_session.prepareExternal();
    switch (reload.eKind) {
        case Session::ExternalReload::Kind::None:
            m_nExternalBusy = 0;
            return;
        case Session::ExternalReload::Kind::Busy:
            // 20261129 ZJH 别人正在提交：过 200 毫秒再看；一直这样（十秒，可能是那边提交到一半崩了）就停线等人看
            if (++m_nExternalBusy > 50) {
                m_nExternalBusy = 0;
                stopLine(
                    QStringLiteral("方案目录里的保存日志十秒还没消失（别的程序保存到一半停了？），"
                                   "观微不知道品种参数是不是最新的；重新打开方案补完"));
                return;
            }
            QTimer::singleShot(200, this, [this] { m_session.recheckExternal(); });
            return;
        case Session::ExternalReload::Kind::Failed:
            m_nExternalBusy = 0;
            stopLine(QStringLiteral("方案被别的程序改了，观微没换上：%1").arg(reload.strErr));
            return;
        case Session::ExternalReload::Kind::Ready:
            m_nExternalBusy = 0;
            applyExternalReload(reload);
            return;
    }
}

// 20261129 ZJH 换上别人改的品种、跟着别人换当前品种（R1e）。生产中：照 PLC 换品种，被改的是当前品种或换了品种就先按
// 新参数预热，好了才换，各工位下一拍起用新的（正在做的那一拍用旧快照做完，不会一拍做到一半换参数）；预热不成停线
void AppController::applyExternalReload(const Session::ExternalReload& reload) {
    const QString strWhat = reload.listWhat.join(QStringLiteral("；"));
    const int nOld = currentRecipeNo();
    const int nRecipeNo = reload.nStateRecipe > 0 ? reload.nStateRecipe : nOld;
    const bool bSwitch = nRecipeNo != nOld;
    const bool bCurrent = bSwitch || reload.listRecipeNos.contains(nRecipeNo);
    if (m_bRunning) {
        // 20261129 ZJH 正在生产的品种被删了：不能悄悄换到别的品种
        if (!reload.pDocNew->mapRecipes.contains(nRecipeNo)) {
            stopLine(QStringLiteral("%1，正在生产的品种没了").arg(strWhat));
            return;
        }
        QString strErr;
        if (bCurrent && !warmRunners(reload.pDocNew, nRecipeNo, strErr)) {
            stopLine(QStringLiteral("%1，按新参数准备失败：%2").arg(strWhat, strErr));
            return;
        }
    }
    m_session.adoptExternal(reload);  // 20261129 ZJH 跟着换品种不写 state.json（不来回触发）
    if (m_bRunning) {
        const auto pSnapshot = m_session.snapshot();
        for (auto& [nStationId, pRunner] : m_mapRunners) {
            pRunner->setDocument(pSnapshot, nRecipeNo);
        }
        // 20261129 ZJH 派活表也换成新快照
        std::lock_guard<std::mutex> lockRoute(m_mutexRoute);
        if (m_pRoute) {
            m_pRoute->pDoc = pSnapshot;
            m_pRoute->nRecipeNo = nRecipeNo;
        }
    }
    if (bCurrent) {
        m_mapHistory.clear();  // 20261129 ZJH 参数、品种变了：“最近 20 件”不代表现在的设置
    }
    if (bSwitch) {
        endAllWafers(QStringLiteral("别的程序换品种"));  // 20261129 ZJH 同 PLC 换品种
        resetAlign();
        if (!m_bRunning) {
            recompute();
        }
    }
    logOp(QStringLiteral("跟着别的程序：%1").arg(strWhat));
    Q_EMIT toast(QStringLiteral("%1，已跟着换上").arg(strWhat));
    Q_EMIT changed();
}

// 20261123 ZJH PLC 换品种：生产中也能换（换型只换品种），正在做的那一拍用旧品种做完，下一拍生效
bool AppController::switchRecipeByPlc(int nRecipeNo, QString& strErr) {
    // 20261123 ZJH 品种号非法或不存在
    if (nRecipeNo <= 0 || !doc() || !doc()->mapRecipes.contains(nRecipeNo)) {
        strErr = QStringLiteral("没有品种号 %1").arg(nRecipeNo);
        return false;
    }
    // 20261123 ZJH 没在生产：和界面上换一样
    if (!m_bRunning) {
        return switchRecipe(nRecipeNo, strErr);
    }
    // 20261126 ZJH 生产中：先按新品种预热（载深度学习模型），好了再换；没好不换、回失败、报警（待确认 320）
    const auto pSnapshotWarm = m_session.snapshot();
    if (!warmRunners(pSnapshotWarm, nRecipeNo, strErr)) {
        strErr = QStringLiteral("换品种「%1」没换成：%2").arg(doc()->mapRecipes.value(nRecipeNo).strName, strErr);
        raiseAlarm(strErr);
        return false;
    }
    // 20261123 ZJH 生产中：记下当前品种，各工位下一拍换
    if (!m_session.setCurrentRecipe(nRecipeNo, strErr)) {
        return false;
    }
    const auto pSnapshot = m_session.snapshot();
    for (auto& [nStationId, pRunner] : m_mapRunners) {
        pRunner->setDocument(pSnapshot, nRecipeNo);
    }
    // 20261124 ZJH 派活表也换成新快照
    {
        std::lock_guard<std::mutex> lockRoute(m_mutexRoute);
        if (m_pRoute) {
            m_pRoute->pDoc = pSnapshot;
            m_pRoute->nRecipeNo = nRecipeNo;  // 20261126 ZJH 蓝膜的阵列尺寸跟着换
        }
    }
    m_mapHistory.clear();
    endAllWafers(QStringLiteral("PLC 换品种"));  // 20261126 ZJH 蓝膜：清掉当前这一片（日志写剩几颗）
    resetAlign();                                // 20261126 ZJH 对位：最近一次的结果是上一个品种的
    logOp(QStringLiteral("PLC 换品种：%1").arg(doc()->mapRecipes.value(nRecipeNo).strName));
    Q_EMIT changed();
    Q_EMIT toast(QStringLiteral("PLC 换到品种「%1」").arg(doc()->mapRecipes.value(nRecipeNo).strName));
    return true;
}

// ================================================================ P2 界面用的动作

// 20261123 ZJH 改一台相机：种类、来源（模拟相机的图或文件夹、海康的序列号）、触发；20261125 ZJH 像素当量
bool AppController::setCameraConfig(int nCameraId, const Camera& cfg, QString& strErr) {
    // 20261123 ZJH 种类只认模拟相机、海康
    if (cfg.strKind != QStringLiteral("sim") && cfg.strKind != QStringLiteral("hik")) {
        strErr = QStringLiteral("相机种类 %1 不认识（只认模拟相机、海康）").arg(cfg.strKind);
        return false;
    }
    // 20261123 ZJH 海康要有序列号
    if (cfg.strKind == QStringLiteral("hik") && cfg.strSource.trimmed().isEmpty()) {
        strErr = QStringLiteral("海康相机要选是哪一台（序列号）");
        return false;
    }
    // 20261123 ZJH 触发设置
    if (!QStringList{"software", "hardware"}.contains(cfg.strTrigger) ||
        !QStringList{"Line0", "Line1", "Line2", "Line3"}.contains(cfg.strLine) ||
        !QStringList{"rising", "falling"}.contains(cfg.strEdge)) {
        strErr = QStringLiteral("触发设置不对：软触发 / 硬触发，输入线 Line0~Line3，上升沿 / 下降沿");
        return false;
    }
    // 20261123 ZJH 取图超时 1 ~ 60000 ms
    if (cfg.nGrabTimeoutMs < 1 || cfg.nGrabTimeoutMs > 60000) {
        strErr = QStringLiteral("取图超时要在 1 ~ 60000 毫秒之间");
        return false;
    }
    // 20261125 ZJH 像素当量：0（没填）或正数；两个方向要么都填要么都不填
    if (!std::isfinite(cfg.dMmPerPxX) || !std::isfinite(cfg.dMmPerPxY) || cfg.dMmPerPxX < 0 || cfg.dMmPerPxY < 0) {
        strErr = QStringLiteral("像素当量不能为负");
        return false;
    }
    if ((cfg.dMmPerPxX > 0) != (cfg.dMmPerPxY > 0)) {
        strErr = QStringLiteral("像素当量 X、Y 要都填（不分方向就填一样的），或者都填 0");
        return false;
    }
    // 20261127 ZJH 图像方向：只认那四种
    bool bOrientKnown = false;
    orient::fromName(cfg.strOrient, &bOrientKnown);
    if (!bOrientKnown) {
        strErr = QStringLiteral("图像方向 %1 不认识（只认不变、左右镜像、上下镜像、转 180°）").arg(cfg.strOrient);
        return false;
    }
    const Camera* pBefore = doc() ? findCamera(doc()->project, nCameraId) : nullptr;
    const bool bOrientChanged = pBefore && pBefore->strOrient != cfg.strOrient;  // 20261127 ZJH 这次改了图像方向
    orient::ChangeNotes notes;  // 20261127 ZJH 改图像方向时标定、对位目标跟着动了什么
    const bool bOk = commit(
        bOrientChanged ? QStringLiteral("改相机的图像方向") : QStringLiteral("改相机设置"),
        [&](Document& docEdit, QString& strWhy) {
            for (Camera& camera : docEdit.project.listCameras) {
                if (camera.nId == nCameraId) {
                    camera.strKind = cfg.strKind;
                    camera.strSource = cfg.strSource.trimmed();
                    camera.strTrigger = cfg.strTrigger;
                    camera.strLine = cfg.strLine;
                    camera.strEdge = cfg.strEdge;
                    camera.nGrabTimeoutMs = cfg.nGrabTimeoutMs;
                    camera.dMmPerPxX = cfg.dMmPerPxX;
                    camera.dMmPerPxY = cfg.dMmPerPxY;
                    // 20261127 ZJH 图像方向：标定换到新的图像坐标、用到这台相机的对位目标清掉，和方向一起是一步（一起撤销）
                    return orient::changeCamera(docEdit, nCameraId, cfg.strOrient, notes, strWhy);
                }
            }
            strWhy = QStringLiteral("相机不存在");
            return false;
        },
        strErr);
    // 20261127 ZJH 图像方向改成了：说清图换了坐标以后哪些跟着换了、哪些要人重做（钉着的图已经作废，要重新抓一帧）
    if (bOk && bOrientChanged) {
        const QString strNotes = notes.text();
        const QString strText = QStringLiteral("图像方向改成「%1」：重新抓一帧；这台相机上各工具的框要重新摆%2")
                                    .arg(orient::label(orient::fromName(cfg.strOrient)),
                                         strNotes.isEmpty() ? QString() : QStringLiteral("；") + strNotes);
        logOp(strText);
        Q_EMIT toast(strText);
    }
    return bOk;
}

// 20261123 ZJH 枚举海康相机（记下结果，要求时才重新找）
QList<HikDeviceInfo> AppController::hikDevices(QString& strErr, bool bRescan) {
    // 20261123 ZJH 没找过或要求重新找
    if (!m_bHikScanned || bRescan) {
        m_strHikErr.clear();
        m_listHik = hik::enumerate(m_strHikErr);
        m_bHikScanned = true;
    }
    strErr = m_strHikErr;
    return m_listHik;
}

// 20261123 ZJH 读 PLC 寄存器（界面用）：设了 PLC 经通讯线程，没设读进程内的表
bool AppController::readPlcWords(int nAddress, int nCount, QList<quint16>& listOut, QString& strErr) const {
    // 20261123 ZJH 设了 PLC
    if (plcSettings().isEnabled()) {
        // 20261123 ZJH 设置不全
        if (!m_pPlc) {
            strErr = m_strPlcSetupError;
            return false;
        }
        return m_pPlc->readWords(nAddress, nCount, listOut, strErr);
    }
    listOut.clear();
    for (int i = 0; i < nCount; ++i) {
        listOut.append(static_cast<quint16>(FakePlc::instance().read(nAddress + i)));
    }
    return true;
}

// 20261123 ZJH 写 PLC 寄存器（界面用）：生产中不能写；不进撤销（不是方案的修改）
bool AppController::writePlcWords(int nAddress, const QList<quint16>& listWords, QString& strErr) {
    // 20261124 ZJH 手动写 PLC 寄存器：工程师
    if (!can(UserLevel::Engineer, strErr)) {
        return false;
    }
    // 20261123 ZJH 生产中 PLC 归机台
    if (m_bRunning) {
        strErr = QStringLiteral("生产中不能手动写 PLC 寄存器，先停止");
        return false;
    }
    // 20261123 ZJH 设了 PLC
    if (plcSettings().isEnabled()) {
        if (!m_pPlc) {
            strErr = m_strPlcSetupError;
            return false;
        }
        return m_pPlc->writeWords(nAddress, listWords, strErr);
    }
    for (int i = 0; i < listWords.size(); ++i) {
        FakePlc::instance().write(nAddress + i, static_cast<qint16>(listWords[i]));
    }
    return true;
}

// 20261123 ZJH 手动发指令：视觉扮演 PLC 走一遍握手（写参数、指令码、置触发，等视觉触发，读回显和结果码，清视觉触发）
// 在后台线程里做（指令要排进界面线程执行，界面线程不能等着）；做完把结果排回界面线程交给 fnDone
bool AppController::sendPlcCommandAsPlc(int nStationId, int nCode, qint32 nParam1,
                                        std::function<void(bool bOk, const QString& strText)> fnDone, QString& strErr) {
    // 20261124 ZJH 手动发指令：工程师
    if (!can(UserLevel::Engineer, strErr)) {
        return false;
    }
    // 20261123 ZJH 生产中 PLC 归机台
    if (m_bRunning) {
        strErr = QStringLiteral("生产中不能手动发指令，先停止");
        return false;
    }
    // 20261123 ZJH 没设 PLC：没有握手
    if (!plcSettings().isEnabled()) {
        strErr = QStringLiteral("还没设 PLC：先在上面选协议（没有 PLC 时选“进程内假 PLC”）");
        return false;
    }
    // 20261123 ZJH 连不上
    if (!m_pPlc || !m_pPlc->isConnected()) {
        strErr = plcStatusText();
        return false;
    }
    // 20261123 ZJH 上一次还没做完
    if (m_pManualCommand && m_pManualCommand->joinable()) {
        if (!m_bManualDone) {
            strErr = QStringLiteral("上一条手动指令还没做完");
            return false;
        }
        m_pManualCommand->join();
    }
    const Station* pStation = doc() ? findStation(doc()->project, nStationId) : nullptr;
    // 20261123 ZJH 工位不存在
    if (!pStation) {
        strErr = QStringLiteral("没选工位");
        return false;
    }
    const int nBase = pStation->nPlcBase;
    const PlcHandshake hs = pStation->plcHandshake;  // 20261125 ZJH 按工位的布局写、读
    // 20261125 ZJH 界面给的是内部码：按现场改过的码写（评审发现：原来写内部码，改过码后发错指令还显示成功）
    const int nSiteCode = plc_cmd::siteCode(plcSettings(), nCode);
    const int nWaitMs = plcSettings().nAckTimeoutMs + maxGrabTimeoutMs(doc()->project) + RunnerOptions{}.nShotTimeoutMs;
    std::weak_ptr<comm::PlcAgent> pWeak = m_pPlc;
    m_bManualDone = false;
    m_bManualCancel = false;
    m_pManualCommand = std::make_unique<std::thread>([this, pWeak, nBase, hs, nSiteCode, nParam1, nWaitMs, fnDone] {
        const int nCode = nSiteCode;  // 20261125 ZJH 下面写的、比回显的都是现场码
        bool bOk = false;
        QString strText;
        QElapsedTimer timer;
        timer.start();
        const std::shared_ptr<comm::PlcAgent> pAgent = pWeak.lock();
        QString strErr;
        // 20261123 ZJH 写参数、指令码，清视觉触发，最后置 PLC 触发
        const bool bSent =
            pAgent && pAgent->writeWords(nBase + hs.nParam1, plc::splitDword(nParam1, hs.bHighWordFirst), strErr) &&
            // 20261125 ZJH 参数 2（腔体号）、序列号清 0：不带上一次 PLC 留的
            pAgent->writeWords(nBase + hs.nParam2, {0, 0}, strErr) &&
            pAgent->writeWords(nBase + hs.nSerial, QList<quint16>(hs.nSerialWords, 0), strErr) &&
            pAgent->writeWords(nBase + hs.nCommand, {static_cast<quint16>(nCode)}, strErr) &&
            pAgent->writeWords(nBase + hs.nVisionTrigger, {0}, strErr) &&
            pAgent->writeWords(nBase + hs.nTrigger, {1}, strErr);
        if (!bSent) {
            strText = QStringLiteral("发不出去：%1").arg(pAgent ? strErr : QStringLiteral("PLC 设置刚改过"));
        } else {
            QList<quint16> listWords;
            // 20261123 ZJH 等视觉触发
            while (timer.elapsed() < nWaitMs && !m_bManualCancel) {
                if (!pAgent->readWords(nBase + hs.nVisionTrigger, 1, listWords, strErr)) {
                    break;
                }
                if (listWords.value(0) == 1) {
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            // 20261123 ZJH 回了：读回显、结果码、回复数据，清视觉触发（替 PLC 取走）
            if (listWords.value(0) == 1) {
                // 20261125 ZJH 按工位的布局分别读回显、结果码、回复数据（读不到的当 0）
                QList<quint16> listEcho;
                QList<quint16> listResult;
                QList<quint16> listData;
                pAgent->readWords(nBase + hs.nEcho, 1, listEcho, strErr);
                pAgent->readWords(nBase + hs.nResult, 1, listResult, strErr);
                pAgent->readWords(nBase + hs.nReplyData, 2, listData, strErr);
                const int nEcho = static_cast<qint16>(listEcho.value(0));
                const int nResult = static_cast<qint16>(listResult.value(0));
                const qint32 nData = plc::joinDword(listData.value(0), listData.value(1), hs.bHighWordFirst);
                pAgent->writeWords(nBase + hs.nVisionTrigger, {0}, strErr);
                bOk = nEcho == nCode;
                strText = QStringLiteral("回显 %1，结果码 %2，回复数据 %3，用时 %4 ms%5")
                              .arg(nEcho)
                              .arg(nResult)
                              .arg(nData)
                              .arg(timer.elapsed())
                              .arg(bOk ? QString() : QStringLiteral("（回显和发的指令码对不上）"));
            } else {
                strText = strErr.isEmpty() ? QStringLiteral("等了 %1 ms 视觉触发还没置 1").arg(nWaitMs)
                                           : QStringLiteral("读不了 PLC：%1").arg(strErr);
            }
        }
        m_bManualDone = true;
        // 20261123 ZJH 结果排回界面线程
        QMetaObject::invokeMethod(this, [fnDone, bOk, strText] { fnDone(bOk, strText); }, Qt::QueuedConnection);
    });
    return true;
}

// 20261123 ZJH 某台相机现在连着没有
bool AppController::cameraOnline(int nCameraId) const {
    ICamera* pCamera = m_pCameras ? m_pCameras->camera(nCameraId) : nullptr;
    return pCamera && pCamera->isOpen();
}

// 20261123 ZJH 叫停手动指令线程并等它退出（它每 5 ms 看一次叫停，最多再等一次读写超时）
void AppController::stopManualCommand() {
    m_bManualCancel = true;
    // 20261123 ZJH 有线程
    if (m_pManualCommand && m_pManualCommand->joinable()) {
        m_pManualCommand->join();
    }
    m_pManualCommand.reset();
    m_bManualDone = true;
}

// 20261123 ZJH 实时：当前拍照位的相机连续采集，钉图跟着换（调焦、调曝光用）
bool AppController::setLive(bool bOn, QString& strErr) {
    // 20261124 ZJH 开实时：工程师（关总能关）
    if (bOn && !can(UserLevel::Engineer, strErr)) {
        return false;
    }
    // 20261123 ZJH 关
    if (!bOn) {
        m_timerLive.stop();
        // 20261123 ZJH 开着才关：相机回软触发
        if (m_nLiveCamera && m_pCameras) {
            m_pCameras->stopLive(m_nLiveCamera);
        }
        m_nLiveCamera = 0;
        Q_EMIT changed();
        return true;
    }
    // 20261123 ZJH 生产中不行
    if (m_bRunning) {
        strErr = QStringLiteral("生产中不能开实时");
        return false;
    }
    const Shot* pShot = currentShot();
    // 20261125 ZJH 分段时开当前工具那段的相机
    const QList<int> listIds = pShot && currentCameraId() > 0 ? QList<int>{currentCameraId()} : QList<int>();
    // 20261123 ZJH 没相机
    if (listIds.isEmpty()) {
        strErr = QStringLiteral("这个拍照位没有能用的相机");
        return false;
    }
    // 20261128 ZJH 这台相机没打开：说原因（图片文件夹不在等）
    if (!ensureCameras(listIds, strErr)) {
        return false;
    }
    if (!m_pCameras->camera(listIds.first())) {
        strErr = QStringLiteral("这个拍照位没有能用的相机");
        return false;
    }
    // 20261123 ZJH 切连续采集、开始（20261127 ZJH 最新一帧留在取图那一层，liveTick 去取，取的时候照图像方向摆正）
    if (!m_pCameras->startLive(listIds.first(), strErr)) {
        return false;
    }
    m_nLiveCamera = listIds.first();
    m_nLiveShot = pShot->nId;
    m_timerLive.start(100);  // 20261123 ZJH 每 100 ms 取最新一帧（最多 10 帧/秒，钉图上的工具跟着重算）
    Q_EMIT changed();
    return true;
}

// 20261123 ZJH 实时：取最新一帧换钉图、重算；切走拍照位就关
void AppController::liveTick() {
    // 20261123 ZJH 切走了、开始生产了：关
    if (m_nShotId != m_nLiveShot || m_bRunning || m_eMode != Mode::Setup) {
        QString strIgnored;
        setLive(false, strIgnored);
        return;
    }
    std::optional<Frame> optFrame = m_pCameras ? m_pCameras->takeLiveFrame(m_nLiveCamera) : std::nullopt;
    // 20261123 ZJH 没新帧
    if (!optFrame) {
        return;
    }
    // 20261125 ZJH 按相机分段：只换这台相机那张，别的段的图留着
    ShotImages& images = m_mapPinned[m_nShotId];
    m_mapPinnedPose.remove(m_nShotId);  // 20261127 ZJH 实时的帧没有配轴位（示教要〔抓一帧〕）
    bool bReplaced = false;
    if (currentShot() && !segmentSources(*currentShot()).isEmpty()) {
        for (Frame& frame : images) {
            if (frame.nCameraId == optFrame->nCameraId) {
                frame = *optFrame;
                bReplaced = true;
            }
        }
    }
    if (!bReplaced && currentShot() && !segmentSources(*currentShot()).isEmpty()) {
        images.append(*optFrame);  // 20261125 ZJH 分段：钉图里还没有这台的图，加进去
    } else if (!bReplaced) {
        images = ShotImages{*optFrame};
    }
    m_nTrainViewTool = 0;
    recompute();
    Q_EMIT changed();
}

}  // namespace gw
