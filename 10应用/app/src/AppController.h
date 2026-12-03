// 20261119 ZJH 界面控制器：界面的全部状态和动作都在这里，窗口只负责显示和转交点击（便于 Qt Test 驱动验收）
// 内核只经 Session（撤销、落盘）、ShotExecutor（钉图上重算、按钮）、ToolRegistry（工具库）、相机、StationRunner（生产）
//
// 调机：钉住一张图（每个拍照位一张），改任何参数立即在钉图上重算并刷新全部工具的状态（硬规则 4）。
// 框跟随：每次修改后，对当前品种按“跟随排在前面最近的已训练定位工具”重新挂框，并按钉图上的位姿换算，图上位置不动；
//         这一步和修改本身并成同一个撤销步（docs/01 第 6 节）。
#pragma once

#include <QDateTime>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QMap>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <thread>

#include "gw/acq/CameraImageSource.h"
#include "gw/acq/HikCamera.h"
#include "gw/comm/PlcAgent.h"
#include "gw/core/Align.h"
#include "gw/core/BlueFilm.h"
#include "gw/core/BoardCalib.h"
#include "gw/core/Cpk.h"
#include "gw/core/Executor.h"
#include "gw/core/ModelEdit.h"
#include "gw/core/PlcSettings.h"
#include "gw/core/Queues.h"
#include "gw/core/RecordWriter.h"
#include "gw/core/Robot.h"
#include "gw/core/Session.h"
#include "gw/core/StationRunner.h"
#include "gw/core/Uvw.h"
#include "gw/store/ImageSaver.h"
#include "gw/store/RecordDb.h"
#include "gw/store/UserStore.h"

namespace gw {

// 20261127 ZJH 按轮廓匹配那一套调的定位工具（训练框、定位点、搜索范围、掩模、〔训练〕、训练图）：轮廓匹配、AI 匹配。
// 界面上这些地方两个工具一样办；标定找 Mark、对位、蓝膜阵列只认轮廓匹配，不走这里
inline bool isMatchToolType(const QString& strType) {
    return strType == QStringLiteral("shape") || strType == QStringLiteral("aimatch");
}

class AppController : public QObject {
    Q_OBJECT

public:
    // 20261119 ZJH 右栏看什么
    // 20261126 ZJH Calib：标定页（用户定：标定单独一个界面，Mark 模板在里面做，不放在拍照位的工具列表里）
    enum class View { Tool, Shot, PlcList, HostApi, Calib };
    // 20261119 ZJH 窗口状态
    enum class Mode { Setup, Production };

    // 20261119 ZJH 步骤条的一步
    struct Step {
        QString strName;     // 20261119 ZJH 相机 / 定位 / 测量 / 判定 / 输出 / 运行
        bool bDone = false;  // 20261119 ZJH 做完（绿）
        bool bBad = false;   // 20261119 ZJH 有问题（红）
        QString strHint;     // 20261119 ZJH 旁边一句提示
    };

    // 20261119 ZJH 一条报警
    struct Alarm {
        QDateTime dtTime;     // 20261119 ZJH 时间
        QString strText;      // 20261119 ZJH 内容
        bool bAcked = false;  // 20261119 ZJH 已确认
    };

    // 20261119 ZJH 生产画面每个拍照位的统计
    struct ShotStat {
        int nOk = 0;              // 20261119 ZJH 合格数
        int nNg = 0;              // 20261119 ZJH 不合格数
        int nConsecNg = 0;        // 20261119 ZJH 连续 NG 数
        bool bNgAlarmed = false;  // 20261119 ZJH 这一串连续 NG 已报过警
    };

    // 20261119 ZJH bTestTools：把测试用的假工具也登记进来。只有用例这么建；正式程序不带假工具，
    //              方案里要是有它会明确报“不认识的工具”，不会当成功
    explicit AppController(const QString& strDataRoot, QObject* pParent = nullptr, bool bTestTools = false);
    ~AppController() override;

    // 20261119 ZJH ------------------------------------------------ 方案
    // 新建方案：建在 <方案根>/<方案名>，相机缺省用合成图（φ8 小件）；建好进调机、选中第一个拍照位的图像源
    bool newProject(const QString& strName, const QString& strRecipeName, const QList<NewStationSpec>& listStations,
                    QString& strErr);
    bool openProject(const QString& strDir, QString& strErr);
    // 20261119 ZJH 启动时打开上次的方案（记在 <数据根>/app-state.json）；没有或打不开返回 false
    // 20261126 ZJH 方案根下的方案记相对路径：软件文件夹整个拷走、换盘符照样打开
    bool openLastProject(QString& strErr);
    // 20261126 ZJH 开机搬老数据（老版本的数据根 %ProgramData%/Guanwei → 软件目录）：方案（方案根下没有同名的才拷）、
    // 用户文件（软件目录里还没有才拷）、records / calib / wafers（没有的文件才拷）；老的都不删，日志、存图不搬；
    // 上次的方案在老位置时改记成新位置。只搬一次；老位置就是现在的数据根时什么也不做
    // 参数: listCopied - 复制过来的东西（给人看）; listWarnings - 没复制成、没盖的原因（也进报警）
    void adoptOldData(const QString& strOldDataRoot, QStringList& listCopied, QStringList& listWarnings);
    QString currentProjectDir() const { return m_session.projectDir(); }
    // 20261125 ZJH 开着方案时换到另一个方案（顶栏方案下拉）：生产中拒绝，要管理员；选的就是当前方案时什么也不做；
    // 打不开留在当前方案。换方案不进撤销栈
    bool switchProject(const QString& strDir, QString& strErr);
    bool hasProject() const { return m_session.hasProject(); }
    // 20261125 ZJH 方案根下的方案目录（有 project.json 的，按目录名排）：没有方案时欢迎页列出来点开
    QStringList projectDirs() const;
    const Document* doc() const { return m_session.doc(); }
    Session& session() { return m_session; }
    const ToolRegistry& registry() const { return m_registry; }
    const QString& dataRoot() const { return m_strDataRoot; }
    const QString& projectsRoot() const { return m_strProjectsRoot; }  // 20261126 ZJH 方案根
    // 20261124 ZJH 开机自检：HALCON 用不了的原因（空 = 能用）；用不了时 HALCON 工具标灰、顶上红字（docs/08 第 2 节）
    const QString& halconProblem() const { return m_strHalconProblem; }
    // 20261124 ZJH 上次崩了、自动重开的：报一条没确认的警，开机自动开始生产就不开（数据可能有错，硬规则 9）
    void noteRestartedAfterCrash(const QString& strLogDir);

    // 20261119 ZJH ------------------------------------------------ 选中
    int currentShotId() const { return m_nShotId; }
    int currentToolId() const { return m_nToolId; }
    View view() const { return m_eView; }
    const Station* currentStation() const;
    const Shot* currentShot() const;
    const ToolEntry* currentTool() const;
    void selectShot(int nShotId);
    void selectTool(int nToolId);
    void setView(View eView);
    // 20261119 ZJH 步骤条点某一步：跳到这一类的第一个工具；没有就提示
    void gotoStep(const QString& strStep);

    // 20261119 ZJH ------------------------------------------------ 钉图和结果
    bool grab(QString& strErr);     // 20261119 ZJH 抓一帧换钉图
    bool grabBad(QString& strErr);  // 20261119 ZJH 来一件不良（只有合成图相机有）
    bool canGrabBad();
    QList<int> shotCameraIds(const Shot& shot);  // 20261119 ZJH 这个拍照位实际取图用的相机（图像源里指定了就只算那台）
    // 20261125 ZJH 按相机分段的图像源（docs/11 Q23）：指定了相机的图像源（相机号、参数），不到两个返回空
    QList<std::pair<int, ParamSet>> segmentSources(const Shot& shot);
    // 20261125 ZJH 工具 nToolId 那段的相机：按相机分段时是它所在段的图像源指定的相机（段前的工具算第一段、段后的算最后一段），
    // 不分段时是取图的第一台；没有为 0
    int toolCameraId(const Shot& shot, int nToolId);
    int currentCameraId();  // 20261125 ZJH 当前拍照位、当前工具那段的相机（图像源面板、画面、实时都按它）
    // 20261125 ZJH 钉图里画面该显示的那张：按相机分段时是当前工具那段相机的，否则第一张；没有为空
    const Frame* pinnedFrame();
    // 20261126 ZJH 调机画面该显示哪张图：当前工具看到的那张。前面有图像预处理就是处理后的图；选中的就是图像预处理时
    // 显示它处理后的效果（没处理成显示它拿到的图）；别的情况就是钉住的那张。没钉图返回空图
    Image viewImage();
    // 20261126 ZJH 某个工具看到的图（它前面有图像预处理、圆环展开时是处理后的那张）。shot：按这个拍照位里工具的先后算
    // （正在改、还没提交的方案里新插的工具也能问）；bOwnOutput：这个工具自己就是图像预处理时给它处理后的效果。
    // 没钉图返回空图
    Image imageSeenBy(const Shot& shot, int nToolId, bool bOwnOutput);
    // 20261126 ZJH 调机画面现在显示的图是哪个坐标（ToolRun::nSpaceId 的那个数）：只画同一个坐标里的工具找到的东西
    int viewSpaceId();
    const ShotImages* pinned() const;  // 20261119 ZJH 当前拍照位的钉图；没有为空
    // 20261124 ZJH 连拍调机（docs/07 第 6 节）：〔抓一帧〕在连拍拍照位上软触发连取一串钉住；钉图是选中的那一张
    int burstPinnedCount() const;       // 20261124 ZJH 钉住的一串有几张；不是连拍或没抓过为 0
    int burstFrameIndex() const;        // 20261124 ZJH 现在钉的是第几张（从 0 起）
    bool selectBurstFrame(int nIndex);  // 20261124 ZJH 换到第几张调（从 0 起）；换了返回 true
    // 20261124 ZJH 一图多件：调机时在哪一件上调（钉图结果里的下标，从 0 起；没有件时 −1）。记的是那件在图上的位置，
    // 重算、重新抓图后件号变了，取离原来位置最近的那件
    int currentPieceIndex() const;
    // 20261124 ZJH 点钉图上的一件：切到离点得最近的那件（离得最近的件也隔着超过两件间距的一半时不算点到）；切了返回 true
    bool selectPieceAt(const QPointF& ptImage);
    // 20261120 ZJH 获取训练图像：把当前工具（轮廓匹配）训练时存下的图钉回来，训练区域、搜索区域可以接着改
    bool showTrainImage(QString& strErr);
    // 20261120 ZJH 钉着的是不是某个工具的训练图（获取训练图像、刚训练完；抓一帧就不是了）
    int trainViewTool() const { return m_nTrainViewTool; }
    const ShotResult* result() const;           // 20261119 ZJH 当前拍照位钉图上的结果
    const ToolRun* toolRun(int nToolId) const;  // 20261119 ZJH 某工具在钉图上的结果
    QList<Step> steps() const;

    // 20261119 ZJH ------------------------------------------------ 工具
    ITool* toolImpl(const ToolEntry& tool);                 // 20261119 ZJH 工具实例（参数声明、按钮）
    ParamSet paramsOf(const ToolEntry& tool);               // 20261119 ZJH 当前品种里这个工具的参数
    bool addTool(const QString& strType, QString& strErr);  // 20261119 ZJH 插到选中工具后面并选中它
    bool removeTool(QString& strErr);
    bool moveTool(int nDelta, QString& strErr);
    bool renameTool(const QString& strName, QString& strErr);
    // 20261119 ZJH 改一个参数（自动生成的控件、图上拖动都走这里）；strMergeKey 相同的连续修改并成一步
    bool setParam(int nToolId, const QString& strKey, const JsonNode& value, QString& strErr,
                  const QString& strMergeKey = {});
    // 20261119 ZJH 一次改几个参数（图上拖框：中心、大小、角度一起变）；同一次拖动用同一个合并键
    bool setParams(int nToolId, const QList<JsonMember>& listValues, const QString& strName, QString& strErr,
                   const QString& strMergeKey);
    // 20261119 ZJH 按工具上的按钮
    bool runAction(int nToolId, const QString& strKey, QString& strErr, QString* pNote = nullptr);
    // 20261119 ZJH 图像源用的模拟相机来源（合成图预设或文件夹）
    bool setCameraSource(int nCameraId, const QString& strSource, QString& strErr);

    // 20261119 ZJH ------------------------------------------------ 工位、拍照位、品种
    // 20261119 ZJH 加工位：nCameraId = 0 新加一台模拟相机，否则用方案里已有的那台；建好选中它的图像源
    bool addStation(const QString& strName, int nCameraId, QString& strErr);
    // 20261119 ZJH 给当前工位加拍照位：照抄本工位最后一个拍照位的工具、参数、模板和钉图，建好选中它
    bool addShot(QString& strErr);
    // 20261119 ZJH 删当前拍照位（工位里至少留一个）；别的拍照位的拍照号不动（PLC 那边已经照着写了）
    bool removeShot(QString& strErr);
    // 20261122 ZJH 删当前工位（连它的拍照位、工具和品种里这些工具的参数；方案里至少留一个工位）；删完选剩下第一个工位的
    // 第一个拍照位。相机留着（别的工位可能也在用）
    bool removeStation(QString& strErr);
    // 20261119 ZJH 改工位的 PLC 基址（每个工位占 100 个字；和别的工位重叠由界面提示）
    bool setStationPlcBase(int nStationId, int nBase, QString& strErr);
    bool setShotCameras(const QList<int>& listCameraIds, QString& strErr);  // 20261119 ZJH 当前拍照位用哪几台相机
    // 20261119 ZJH 当前品种的标定比例（毫米/像素；0 = 没标定，判定按像素）
    bool setCalib(double dMmPerPxX, double dMmPerPxY, QString& strErr);
    // 20261126 ZJH 量已知尺寸算比例（docs/12 第 7 节）：钉图上量长度的工具（卡尺宽度、找圆直径、几何运算距离）
    struct KnownSizeSource {
        int nToolId = 0;   // 20261126 ZJH 工具
        QString strLabel;  // 20261126 ZJH 下拉里显示的：序号 名字 · 项 值
        double dPx = 0;    // 20261126 ZJH 量到的长度（像素）
    };
    QList<KnownSizeSource> knownSizeSources();
    // 20261126 ZJH 拿 nToolId 量到的长度和真实尺寸 dMm 算每像素多少毫米（横竖一样），填进当前品种的标定
    // （bCamera = false）或当前图像源相机的像素当量（bCamera = true）；能撤销。pScaleOut 输出算出的比例
    bool applyKnownSize(int nToolId, double dMm, bool bCamera, QString& strErr, double* pScaleOut = nullptr);
    bool renameShot(const QString& strName, QString& strErr);
    bool setShotNo(int nNo, QString& strErr);
    // 20261123 ZJH 当前拍照位的存图设置（进撤销）
    bool setShotSave(const ImageSaveSetting& setting, QString& strErr);
    // 20261128 ZJH 指定拍照位 nShotId 的存图设置（系统设置里按拍照位列着改；进撤销）
    bool setShotSave(int nShotId, const ImageSaveSetting& setting, QString& strErr);
    // 20261125 ZJH 当前拍照位“超限几项及以上判 NG”（docs/11 Q20）：1 ~ 999
    bool setShotNgItems(int nCount, QString& strErr);
    // 20261124 ZJH 当前拍照位「图怎么来」：单拍 / 连拍（张数、怎么回、张间超时）/ 线扫（每趟行数、趟数、拼法、重叠）
    // （进撤销；docs/07）。用哪几台相机不在这里改（setShotCameras）
    bool setShotAcquire(const AcquireSetting& setting, QString& strErr);
    // 20261124 ZJH 当前拍照位「一张图几件」：single 单件 | multi 一图多件（进撤销；docs/06）
    bool setShotPieces(const QString& strKind, QString& strErr);
    // 20261128 ZJH 指定拍照位 nShotId 的「一张图几件」（系统设置的平台类型页按拍照位列着改；进撤销）
    bool setShotPieces(int nShotId, const QString& strKind, QString& strErr);
    // 20261124 ZJH 当前拍照位的一图多件设置：最多几件、应有件数、发送顺序（进撤销）
    bool setShotMulti(const MultiSetting& setting, QString& strErr);
    // 20261124 ZJH 工位的多件结果区基址；负数表示工位基址 + 100（进撤销）
    bool setStationMultiBase(int nStationId, int nBase, QString& strErr);
    // 20261123 ZJH 存图根、磁盘下限、保留天数（进撤销）
    bool setStorage(const StorageSetting& setting, QString& strErr);
    // 20261124 ZJH 开机后自动开始生产（整个方案，进撤销）
    bool setAutoStart(bool bOn, QString& strErr);
    // 20261124 ZJH 软件启动、打开上次的方案后调：方案里勾了开机自动开始，且打开时没有报警（文件坏了用了备份、相机开不了
    // 等）就开始生产，返回 true；有报警、开始失败时不开，报警说清为什么没开（数据可能有错不能自己跑，硬规则 9）
    bool autoStartAfterLaunch();
    // 20261123 ZJH 存图根：方案里没设时是 <数据根>/images
    QString imageRoot() const;
    // 20261123 ZJH 记录库（记录页签查、导出用）；第一次用时打开；打不开时返回的对象 isOpen() 为 false
    RecordDb& recordDb();
    // 20261125 ZJH CPK 统计（docs/11 Q18）：生产每一拍进来；统计页签、发 PLC 都读它
    CpkTracker& cpk() { return m_cpk; }
    // 20261125 ZJH 当前拍照位的 CPK 设置：最近几件（30 ~ 1000）、按腔体号分开、每件发给 PLC
    bool setShotCpk(int nWindow, bool bByCavity, bool bToPlc, QString& strErr);
    // 20261125 ZJH 统计导出 CSV：每个拍照位（当前品种）每项一行；按腔体分开的拍照位每个腔体再各一段
    bool exportCpkCsv(const QString& strPath, QString& strErr);
    int currentRecipeNo() const { return m_session.currentRecipeNo(); }
    bool switchRecipe(int nRecipeNo, QString& strErr);                    // 20261119 ZJH 不进撤销
    bool newRecipe(const QString& strName, bool bCopy, QString& strErr);  // 20261119 ZJH 进撤销；建好切过去
    bool undo();
    bool redo();

    // 20261124 ZJH ------------------------------------------------ 权限（docs/08 第 3~5 节）
    // 20261124 ZJH 还没建任何账号时权限不生效（谁都能改，顶栏红字让管理员先建）；建了以后按级别
    bool permissionsOn() const;
    UserLevel level() const;                        // 20261124 ZJH 现在的级别；权限不生效时算管理员
    QString userName() const { return m_strUser; }  // 20261124 ZJH 登录的用户；没登录为空（操作员）
    QString userText() const;  // 20261124 ZJH 顶栏一句话：“工程师 张三” / “操作员” / “还没建管理员……”
    bool can(UserLevel eNeed, QString& strErr) const;  // 20261124 ZJH 够不够级别，不够说要谁登录
    bool createFirstAdmin(const QString& strName, const QString& strPassword, QString& strErr);
    bool login(const QString& strName, const QString& strPassword, QString& strErr);
    void logout();
    void noteActivity();  // 20261124 ZJH 有人动了鼠标键盘（多久不动退回操作员按它算）
    QList<UserStore::User> users() const;
    bool addUser(const QString& strName, UserLevel eLevel, const QString& strPassword, QString& strErr);
    bool setUserPassword(const QString& strName, const QString& strPassword, QString& strErr);
    bool setUserLevel(const QString& strName, UserLevel eLevel, QString& strErr);
    bool removeUser(const QString& strName, QString& strErr);
    int idleMinutes() const;
    bool setIdleMinutes(int nMinutes, QString& strErr);
    bool checkIdle(
        const QDateTime& dtNow = QDateTime::currentDateTime());  // 20261124 ZJH 不动太久就退回操作员；退了返回 true
    // 20261124 ZJH 方案口令锁：管理员设（空口令 = 解除）；工程师改结构前输一次，本次登录内有效
    bool projectLocked() const;
    bool projectUnlocked() const { return m_bProjectUnlocked; }
    bool setProjectLock(const QString& strPassword, QString& strErr);
    bool unlockProject(const QString& strPassword, QString& strErr);
    // 20261124 ZJH 记一条操作（谁、做了什么）；写不进只记日志
    void logOp(const QString& strAction);

    // 20261119 ZJH ------------------------------------------------ 生产
    Mode mode() const { return m_eMode; }
    bool setMode(Mode eMode, QString& strErr);  // 20261119 ZJH 生产中切调机被拦
    bool running() const { return m_bRunning; }
    bool canStart(QString& strWhy) const;  // 20261119 ZJH 没有判定工具、停线未复位、还没方案都不能启动
    bool start(QString& strErr);
    void stop();
    bool lineStopped() const { return !m_strStopReason.isEmpty(); }  // 20261119 ZJH 停线等复位
    const QString& stopReason() const { return m_strStopReason; }
    void resetLine();  // 20261119 ZJH 人工复位
    const QList<Alarm>& alarms() const { return m_listAlarms; }
    int unackedAlarms() const;
    void ackAllAlarms();
    const ShotStat stat(int nShotId) const { return m_mapStats.value(nShotId); }
    std::shared_ptr<const ShotOutput> lastOutput(int nShotId) const { return m_mapLastOutput.value(nShotId); }
    void setProductionIntervalMs(int nMs) { m_nIntervalMs = std::max(20, nMs); }
    // 20261126 ZJH 预热最多等多久（待确认 320；用例调小）
    void setWarmTimeoutMs(int nMs) { m_nWarmTimeoutMs = std::max(100, nMs); }

    // 20261123 ZJH ------------------------------------------------ PLC（docs/05 第 2~4 节）
    // 20261123 ZJH 没设 PLC 时生产照 P1 由模拟触发；设了 PLC（含进程内假 PLC）时只由 PLC 的检测指令触发
    enum class PlcState { None, Connected, Disconnected };
    PlcState plcState() const;
    QString plcStatusText() const;  // 20261123 ZJH 一句话：“已连接 三菱 MC …” / “断开：原因” / “没设 PLC”
    PlcSettings plcSettings() const;
    // 20261123 ZJH 改 PLC 设置：进撤销，改了立即断开旧连接按新设置连
    bool setPlcSettings(const PlcSettings& settings, QString& strErr);
    // 20261125 ZJH 改一条指令的现场码（docs/11 Q5c）：不能重号、不能为 0；改回内部码就当没改
    bool setPlcCommandCode(int nInternal, int nSiteCode, QString& strErr);
    bool resetPlcCommandCodes(QString& strErr);  // 20261125 ZJH 指令码全部恢复默认
    // 20261125 ZJH 改工位的握手区布局（docs/11 Q5b / Q5d）：各项不重叠、PLC 写的几项在 64 个字内、和别的工位的区不重叠
    bool setStationHandshake(int nStationId, const PlcHandshake& hs, QString& strErr);
    // 20261125 ZJH 当前拍照位的结果区逐行定（docs/11 Q5a）：每行基本检查要过；行和行、行和握手区重叠允许先存（界面标红，开始生产时拦）
    // 20261125 ZJH strMergeKey：表格里连着改同一张表合成一步撤销（按住微调箭头不会一格一步）
    bool setShotPlcRows(bool bCustom, const QList<PlcValueRow>& listRows, QString& strErr,
                        const QString& strMergeKey = QString());
    // 20261123 ZJH 通讯线程（界面手动读写寄存器用）；没设 PLC 或设置不全时为空
    comm::PlcAgent* plcAgent() const { return m_pPlc.get(); }
    // 20261123 ZJH 读写 PLC 寄存器（指令清单页用）：设了 PLC 经通讯线程，没设读写进程内的表；生产中不能写，不进撤销
    bool readPlcWords(int nAddress, int nCount, QList<quint16>& listOut, QString& strErr) const;
    bool writePlcWords(int nAddress, const QList<quint16>& listWords, QString& strErr);
    // 20261123 ZJH 手动发指令：视觉扮演 PLC 走一遍握手；后台做，做完在界面线程里调 fnDone（回显、结果码、用时）
    bool sendPlcCommandAsPlc(int nStationId, int nCode, qint32 nParam1,
                             std::function<void(bool bOk, const QString& strText)> fnDone, QString& strErr);

    // 20261123 ZJH ------------------------------------------------ 相机（P2）
    // 20261123 ZJH 改一台相机的种类、来源（模拟相机的图、海康的序列号）、触发（进撤销）
    bool setCameraConfig(int nCameraId, const Camera& cfg, QString& strErr);
    // 20261123 ZJH 枚举海康相机：第一次枚举后记下（GigE 枚举要花时间），bRescan 时重新找
    QList<HikDeviceInfo> hikDevices(QString& strErr, bool bRescan = false);
    // 20261123 ZJH 实时：当前拍照位的相机连续采集，钉图跟着换；切走拍照位、开始生产自动关
    bool setLive(bool bOn, QString& strErr);
    bool live() const { return m_nLiveCamera != 0; }
    // 20261123 ZJH 某台相机现在连着没有（生产画面图块标题用）
    bool cameraOnline(int nCameraId) const;

    // 20261126 ZJH ------------------------------------------------ 蓝膜（docs/09）
    // 20261126 ZJH 当前拍照位的阵列（拍角）设置：取料从哪个角起、先行先列、角 4 核对和容差、一张图最多找几颗、
    // 标定 Mark 用哪个工具（进撤销）
    bool setShotArray(const ArraySetting& setting, QString& strErr);
    // 20261126 ZJH 当前品种里某个阵列拍照位的阵列尺寸（没填过给缺省：行列数 0）
    ArrayRecipe arrayRecipe(int nShotId) const;
    // 20261126 ZJH 改当前拍照位、当前品种的阵列尺寸：行数、列数、标称行距 / 列距、间距容差、阵列方向（进撤销）
    bool setArrayRecipe(const ArrayRecipe& recipe, QString& strErr);
    // 20261126 ZJH 改一台相机的吸嘴偏移和标定走位设置（步长、到位容差、残差上限；进撤销）
    bool setCameraFilm(int nCameraId, double dNozzleX, double dNozzleY, double dStepMm, double dTolMm, double dMaxResPx,
                       QString& strErr);
    // 20261126 ZJH 清掉一台相机的九点标定（回到按像素当量；进撤销）
    bool clearCameraCalib(int nCameraId, QString& strErr);
    // 20261126 ZJH 钉图选角：调机时钉的这张图是角几（1 ~ 4；只记在界面上，不存盘）
    int pinCorner() const { return m_nPinCorner; }
    void setPinCorner(int nCorner);
    // 20261126 ZJH 一个角上一张图的结果：图里找到的所有晶粒、挑出来的角上那颗（或者为什么挑不出来）
    // 20261126 ZJH ---- 标定页（实现在 AppControllerCalib.cpp）：按相机做。PLC 九点标定的 Mark 模板、标定板手动标定
    int calibCameraId() const;  // 20261126 ZJH 标定页上选的哪台相机（没选过、选的没了 = 第一台；没有相机 0）
    void setCalibCamera(int nCameraId);
    // 20261126 ZJH 标定页上一台相机现在的图：最近抓的 / PLC 触发标定时拍的那张，图上画的（找到的 Mark、标定板的点），一句话
    struct CalibView {
        Frame frame;
        QList<Graphic> listGraphics;
        QString strNote;
        QString strBoardTime;  // 20261126 ZJH 图上画的是哪一次标定板标定的点（那次的时间）；空 = 不是标定板的点
    };
    CalibView calibView(int nCameraId) const;
    bool calibGrab(QString& strErr);  // 20261126 ZJH 标定页〔抓一帧〕：选中的相机拍一张（生产中不行）
    // 20261202 ZJH 做相机映射用哪种标定片（chess 棋盘格 | dots 圆点片 | HALCON 标定板的描述文件名；空 = 还没选）、
    // 这台相机的图和来源相机的图怎么对应（none 一样 | leftright 左右相反 | updown 上下相反 | rot180 转了 180°）（进撤销）
    bool setCameraMapSetup(int nCameraId, const QString& strBoard, const QString& strRelation, QString& strErr);
    // 20261202 ZJH 相机映射（docs/17 第 2.5 节）：标定页上选中的相机做不了对位标定时，和来源相机（做过对位标定的）
    // 各拍一张同一块标定片（用选中相机下面选的那种片、那种对应关系），算出映射存进方案（进撤销）。
    // 两台相机当场各抓一帧；生产中不行。strErr 说清是哪台相机的图上没找到板、点太少、残差超限
    bool mapCameraFrom(int nFromCameraId, QString& strErr);
    bool clearCameraMap(int nCameraId, QString& strErr);  // 20261202 ZJH 清掉相机映射（可撤销）
    // 20261126 ZJH 标定 Mark 的训练框（图像坐标）；bSet = 方案里存过（没存过给一个放在图中间的缺省框）
    struct MarkBox {
        QPointF ptCenter;
        double dW = 0;
        double dH = 0;
        double dAngleDeg = 0;
        QPointF ptOrigin;
        bool bSet = false;
    };
    MarkBox calibMarkBox(int nCameraId) const;
    bool setCalibMarkBox(int nCameraId, const MarkBox& box,
                         QString& strErr);  // 20261126 ZJH 拖框（可撤销，一次拖动并成一步）
    // 20261126 ZJH 在标定页现在这张图上按框训练 Mark 模板，存进方案。
    // 20261203 ZJH 训练完把定位点自动放到 Mark 上（模板轮廓外接框的正中）；人单独拖过定位点的不动
    bool trainCalibMark(QString& strErr);
    // 20261126 ZJH 这台相机标定 Mark 模板的状态：只看方案里存的（关软件重开、撤销以后都对）。
    // None 还没训练；Trained 训练过、能用；Stale 训练过，但训练框之后动过——轮廓匹配会拒用这个模板，要重新训练
    enum class MarkState { None, Trained, Stale };
    MarkState calibMarkState(int nCameraId) const;
    static MarkState markStateOf(const Document& docNow, int nCameraId);
    // 20261203 ZJH 模板轮廓（训练图坐标）外接框的正中；没有轮廓返回空。训练标定 Mark 后拿它放定位点
    static std::optional<QPointF> contourCenterOf(const QMap<QString, QByteArray>& mapModels);
    bool calibMarkTrained(int nCameraId) const { return calibMarkState(nCameraId) == MarkState::Trained; }
    // 20261126 ZJH 标定方式：nine PLC 九点 | chess 棋盘格 | dots 圆点；标定板相邻两点隔多少毫米
    bool setCameraCalibMethod(int nCameraId, const QString& strMethod, QString& strErr);
    bool setCameraBoardPitch(int nCameraId, double dPitchMm, QString& strErr);
    // 20261126 ZJH HALCON 标定板（用户：“按照 halcon 支持的去做”）：用哪个描述文件（HALCON 的 calib 目录下的文件名）；
    // plateFiles 列出能选的
    bool setCameraPlateFile(int nCameraId, const QString& strPlateFile, QString& strErr);
    QStringList plateFiles() const;
    // 20261126 ZJH 标定板标定：在标定页现在这张图上找点、排格子、算像素当量和残差，存进方案（相机的像素当量跟着改；可撤销）
    bool runBoardCalib(QString& strErr);
    bool clearBoardCalib(int nCameraId, QString& strErr);  // 20261126 ZJH 清掉标定板标定（像素当量一起清 0；可撤销）
    // 20261126 ZJH 上一次标定板标定用到的各点；它不是方案里现在那一次的（撤销了、清掉了、重开了）就给空
    QList<boardcalib::GridPoint> boardPoints(int nCameraId) const;

    struct CornerView {
        int nCorner = 0;            // 20261126 ZJH 角几
        QList<QPointF> listDice;    // 20261126 ZJH 找到的所有晶粒（图像坐标）
        bluefilm::CornerPick pick;  // 20261126 ZJH 角上那颗
        Frame frame;                // 20261126 ZJH 那张图（生产画面下面的小图用；钉图上为空）
    };
    // 20261126 ZJH 当前拍照位是阵列、钉图上有结果时：按“这是角几”挑出来的；不是阵列拍照位为空
    std::optional<CornerView> pinCornerView() const;
    // 20261126 ZJH 一个角上一张图要画的东西：所有晶粒画圈、角上那颗画十字写“角 k”，贴边的标黄并写原因
    static QList<Graphic> cornerGraphics(const CornerView& view);
    // 20261126 ZJH 生产：一个阵列拍照位上正在取的那一片、四个角最近一张图（拷一份给界面）
    struct FilmState {
        bluefilm::Wafer wafer;             // 20261126 ZJH 这一片（没开始时 started() 为 false）
        QMap<int, CornerView> mapCorners;  // 20261126 ZJH 角号 -> 最近一次拍的
    };
    FilmState filmState(int nShotId) const;
    // 20261126 ZJH 每次片的状态变了加 1（生产画面看它变没变再重画阵列图）
    quint64 filmVersion() const { return m_nFilmVersion.load(); }
    // 20261126 ZJH 标定页的一句话：标定中走到第几点 / 上一次 PLC 触发标定的结果；没有为空
    QString calibNote(int nCameraId) const;

    // 20261126 ZJH ------------------------------------------------ 对位（docs/17；实现在 AppControllerAlign.cpp）
    // 20261202 ZJH 对位按工位配（用户 2026-12-02 定）：对位方式、算法、目标、机构、平台在工位上，
    // 拍照位只管抓点（「一张图几件」= 对位抓点）；容差、偏置、示教的目标在品种里按工位存
    // 20261126 ZJH 当前品种里某个工位的对位参数（没设过给缺省）
    AlignRecipe alignRecipe(int nStationId) const;
    // 20261126 ZJH 改当前拍照位所在的工位、当前品种的到位容差、最大补偿量、补偿偏置、形状容差（进撤销；示教的目标不动）
    bool setAlignRecipe(const AlignRecipe& recipe, QString& strErr);
    // 20261202 ZJH 同上，指定工位
    bool setAlignRecipe(int nStationId, const AlignRecipe& recipe, QString& strErr);
    // 20261126 ZJH 示教：把钉图上各对位点现在的位置记成目标，存进当前品种（进撤销）。钉图上有对位点没找到时不记。
    // 20261202 ZJH 一个拍照位一个拍照位记：只换当前拍照位的目标，工位里别的拍照位的留着；当前拍照位要是抓对象的
    bool teachAlignTarget(QString& strErr);
    // 20261202 ZJH 工位的对位设置：对位方式（2V2 ~ 5V5）、算法、目标示教还是现拍、机构、平台、UVW 的三根轴（进撤销）
    bool setStationAlign(int nStationId, const StationAlign& setting, QString& strErr);
    // 20261202 ZJH 抓点的拍照位抓的是对象（object）还是目标（target）（进撤销）
    bool setShotAlignRole(int nShotId, const QString& strRole, QString& strErr);
    // 20261126 ZJH 改一台相机对位标定的旋转步距（度）、角度到位容差（度）（进撤销）
    bool setCameraAlign(int nCameraId, double dRotDeg, double dTolDeg, QString& strErr);
    // 20261126 ZJH 清掉一台相机的对位标定（进撤销）
    bool clearAlignCalib(int nCameraId, QString& strErr);
    // 20261126 ZJH 调机：按钉图上现在这张图算一遍对位（界面写“按这张图：ΔX、ΔY、Δθ”）
    struct AlignPreview {
        bool bAlign = false;             // 20261126 ZJH 当前拍照位是对位抓点的拍照位、钉图上有结果
        QList<align::Point> listPoints;  // 20261126 ZJH 当前拍照位找到的各对位点（没找全时为空）
        QString strPointsWhy;            // 20261126 ZJH 对位点没找全的原因
        bool bSolved = false;            // 20261126 ZJH 算过了（solution 有内容）
        align::Solution solution;        // 20261126 ZJH 算出来的（没示教、没标定时 bOk 为 false、strWhy 说原因）
        // 20261202 ZJH 工位里别的抓点拍照位还没有图、或者它钉着的图上点没找全：凑不齐，算不了（bSolved 为 false），
        // strNeeds 说清差哪个拍照位
        bool bNeedsMore = false;
        QString strNeeds;
        bool bAxisFromPlc = false;  // 20261126 ZJH 轴位是从 PLC 读到的；false = 读不到，按标定时平台停的位置算
        align::StagePose pose;      // 20261126 ZJH 算的时候用的轴位（最后一个抓对象的拍照位的）
    };
    AlignPreview alignPreview();
    // 20261126 ZJH 生产：一个工位最近一次对位的结果（拷一份给界面）
    struct AlignState {
        bool bHas = false;         // 20261126 ZJH 对过没有
        QDateTime dtTime;          // 20261126 ZJH 什么时候
        align::Solution solution;  // 20261126 ZJH 算出来的（没成时 strWhy 说原因）
        quint64 nCount = 0;        // 20261126 ZJH 开始生产以来对了几次
    };
    AlignState alignState(int nStationId) const;
    // 20261126 ZJH 标定页的一句话：对位标定走到第几点 / 上一次对位标定的结果；没有为空
    QString alignCalibNote(int nCameraId) const;

    // 20261128 ZJH ------------------------------------------------ 机器人取料（docs/20 第 3 节；实现在 AppControllerRobot.cpp）
    // 20261128 ZJH 当前品种里某个机器人取料拍照位的示教和参数（没设过给缺省）
    RobotRecipe robotRecipe(int nShotId) const;
    // 20261128 ZJH 当前拍照位是不是机器人取料：空 = 不是 | fixed 相机固定 | onRobot 相机在机器人上（进撤销）
    bool setShotRobot(const QString& strRobot, QString& strErr);
    // 20261128 ZJH 指定拍照位 nShotId 是不是机器人取料（系统设置的平台类型页按拍照位列着改；进撤销）
    bool setShotRobot(int nShotId, const QString& strRobot, QString& strErr);
    // 20261128 ZJH 改当前拍照位、当前品种的对称、偏置、最大移动量（示教的东西不从这里改；进撤销）
    bool setRobotRecipe(const RobotRecipe& recipe, QString& strErr);
    // 20261128 ZJH 示教第一步：把钉图上当前件的位置、角度记下来（相机在机器人上还记抓图那一刻 PLC 写的机器人位姿）
    bool teachRobotPiece(QString& strErr);
    // 20261128 ZJH 示教第二步：抓起那一件时机器人的位姿记成抓取位（从 PLC 读到的或手填的；进撤销）
    bool teachRobotGrip(const align::StagePose& pose, QString& strErr);
    // 20261128 ZJH 从 PLC 读当前拍照位所在工位现在的机器人位姿（当前轴位、当前角度）；读不到返回 false
    bool readRobotPose(align::StagePose& poseOut) const;
    // 20261128 ZJH 标定页的一句话：手眼标定的结果；没有为空
    QString handEyeNote(int nCameraId) const;
    // 20261128 ZJH 清掉一台相机的手眼标定（进撤销）
    bool clearHandEye(int nCameraId, QString& strErr);

    // 20261128 ZJH ------------------------------------------------ 镜头畸变（docs/20 第 4 节；实现在 AppControllerLens.cpp）
    // 20261128 ZJH 标定页当前相机攒了几张标定板的图
    int lensImageCount(int nCameraId) const;
    // 20261128 ZJH 把标定页上现在这张图加进来（要认得出 HALCON 标定板、和前面的一样大、去畸变关着）
    bool addLensImage(QString& strErr);
    void clearLensImages(int nCameraId);
    // 20261128 ZJH 改焦距、像元尺寸的起始值（进撤销）
    bool setLensStart(int nCameraId, double dFocusMm, double dPixelUm, QString& strErr);
    // 20261128 ZJH 用攒的图标镜头畸变，存进方案（进撤销）；strNote 是一句结果（哪几张没认出板）
    bool calibrateLens(QString& strNote, QString& strErr);
    // 20261128 ZJH 开 / 关去畸变（进撤销）：图的几何变了，这台相机的九点、对位、手眼、标定板标定一起清掉
    bool setLensEnabled(int nCameraId, bool bOn, QString& strErr);
    // 20261128 ZJH 清掉镜头畸变的标定（开着的一起关掉，同上清其他标定；进撤销）
    bool clearLens(int nCameraId, QString& strErr);

Q_SIGNALS:
    void changed();                      // 20261119 ZJH 方案、选中、结果变了：界面整体刷新
    void productionUpdated();            // 20261119 ZJH 生产画面有新结果
    void toast(const QString& strText);  // 20261119 ZJH 一句提示（几秒后消失）
    // 20261120 ZJH 耗时的动作（训练）开始、做到哪一步、结束：界面显示进度框，免得以为软件卡死
    void busyStarted(const QString& strTitle);
    void busyStage(const QString& strStage);
    void busyFinished();
    void alarmRaised(const QString& strText);

private:
    // 20261119 ZJH 提交一次修改：改 → 钉图上重算定位位姿 → 重挂并换算跟随框 → 进撤销栈（一步）
    bool commit(const QString& strName, const Session::EditFn& fnEdit, QString& strErr,
                const QString& strMergeKey = {});
    void relinkFrames(Document& doc, int nRecipeNo, int nShotId, const QMap<int, Pose2D>& mapOldPoses);
    QMap<int, Pose2D> locatorPoses(const Document& doc, int nRecipeNo, int nShotId);
    bool isTrainedLocator(const Document& doc, int nRecipeNo, const ToolEntry& tool);
    void recompute();  // 20261119 ZJH 当前拍照位钉图上重算
    // 20261126 ZJH 调机时改了图像源 nToolId 的曝光、增益：自动再抓一帧（什么时候不抓见实现处）
    void regrabAfterExposure(int nToolId);
    void forgetPerProjectState();  // 20261126 ZJH 换了方案：按拍照位 id 记的东西（钉图、结果、计数…）全清掉
    // 20261126 ZJH 当前拍照位各图像源的曝光、增益拼成一串（撤销、重做前后比一下，变了就再抓一帧）
    QString exposureSignature();
    // 20261126 ZJH 撤销、重做以后曝光、增益和 strBefore（之前的 exposureSignature）不一样了：排一次自动再抓一帧
    void queueRegrabIfExposureChanged(const QString& strBefore);
    void onDocumentChanged();  // 20261119 ZJH 文档变了（执行、撤销、重做）
    // 20261129 ZJH 和上位机接口同时开着（待确认 R1）：调机中标记跟着窗口状态走（有方案且在调机时占着）
    bool syncTuning(QString& strErr);
    // 20261129 ZJH 方案目录的保存记录变了：生产画面下把别人改的品种换上（生产中两拍之间换），换不了停线
    void onExternalSaved();
    void applyExternalReload(const Session::ExternalReload& reload);
    // 20261128 ZJH 按方案重开相机；有打不开的返回 false 并列出来，打得开的照常能用（不再一台坏全都关）
    bool reopenCameras(QString& strErr);
    // 20261128 ZJH 要用 listIds 这几台相机取图前调：相机还没开、或这几台里有上次没打开的（文件夹后来放回去了等），
    // 重开一次；这几台还有打不开的，strErr 是它打不开的原因，返回 false
    bool ensureCameras(const QList<int>& listIds, QString& strErr);
    // 20261126 ZJH 上次开相机时方案里的相机是什么样的：之后只有和取图有关的设置（种类、来源、触发、输入线、沿、取图超时）
    // 变了才重开——像素当量、标定、标定 Mark 的框和怎么取图没关系，改它们、撤销它们都不重开相机
    QList<Camera> m_listCamerasOpened;
    static bool grabSetupChanged(const QList<Camera>& listA, const QList<Camera>& listB);
    void ensureSelection();  // 20261119 ZJH 选中的东西被删了就退到合理的位置
    void raiseAlarm(const QString& strText);
    void productionTick();     // 20261119 ZJH 模拟相机按间隔来图：触发各工位
    void liveTick();           // 20261123 ZJH 实时：取最新一帧换钉图
    void stopManualCommand();  // 20261123 ZJH 叫停手动指令线程并等它退出
    void pollProduction();     // 20261119 ZJH 取各工位最新结果更新统计
    void stopLine(const QString& strReason);
    bool drainOutputs(QString& strStopReason);  // 20261119 ZJH 取完界面队列，返回是否取到
    void rememberHistory(int nShotId, const ShotResult& result);
    // 20261124 ZJH 某拍照位的结果里，调机选中的那一件（离记下的位置最近）；没有件时 −1
    int pieceIndexOf(int nShotId, const ShotResult& result) const;
    void rememberLastProject(const QString& strDir);  // 20261119 ZJH 记下这次打开的方案
    void loadUsers();                                 // 20261124 ZJH 读 <数据根>/users.json，坏了进报警
    // 20261126 ZJH 软件状态文件 <数据根>/app-state.json
    QString appStatePath() const;
    QJsonObject readAppState(const QString& strPath) const;  // 20261126 ZJH 读软件状态（没有、坏了回空对象）
    void writeAppState(const QJsonObject& objState);         // 20261126 ZJH 写回软件状态（整份替换）
    QString cameraSignature(const Shot& shot);               // 20261119 ZJH 拍照位取图用的相机和来源拼成一串
    void dropStalePinned();  // 20261119 ZJH 拍照位没了、相机或来源换了：钉图、结果、历史一起作废
    class PlcSink;      // 20261123 ZJH 把 PLC 指令交给本对象（20261124 ZJH 生产指令通讯线程里直接派，别的排进界面线程）
    void refreshPlc();  // 20261123 ZJH 方案的 PLC 设置或工位基址变了：重建通讯线程
    // 20261123 ZJH 做一条 PLC 指令（界面线程里）；做完调 fnReply（检测在工作线程里做完时调）
    void handlePlcCommand(const comm::PlcCommand& command, const comm::ICommandSink::ReplyFn& fnReply);
    // 20261124 ZJH 检测、连拍开始 / 结束：在通讯线程里直接派给运行器（不碰界面线程的东西，只用派活表）
    void dispatchProductionCommand(const comm::PlcCommand& command, const comm::ICommandSink::ReplyFn& fnReply);
    static bool isProductionCommand(int nCode);
    // 20261126 ZJH ---- 蓝膜（实现在 AppControllerFilm.cpp）
    static bool isFilmCommand(int nCode);  // 20261126 ZJH 标定开始、走位完成、拍角、取下一颗、取失败
    // 20261126 ZJH 一条蓝膜指令要用到的东西：派活时从方案快照里拷好，之后在工作线程里不碰方案
    struct FilmJob {
        comm::PlcCommand command;                 // 20261126 ZJH 指令
        comm::ICommandSink::ReplyFn fnReply;      // 20261126 ZJH 回复
        QString strProject;                       // 20261126 ZJH 方案名（落盘文件、标定文件名用）
        QString strStation;                       // 20261126 ZJH 工位名（日志、报警用）
        Shot shot;                                // 20261126 ZJH 拍照位
        Camera camera;                            // 20261126 ZJH 这个拍照位的相机（九点标定、吸嘴偏移、走位设置）
        ArrayRecipe recipe;                       // 20261126 ZJH 当前品种里的阵列尺寸
        int nRecipeNo = 0;                        // 20261126 ZJH 当前品种号
        int nDecimals = 3;                        // 20261126 ZJH 数值 ×10 的几次方
        QPointF ptAxis;                           // 20261126 ZJH 指令带来的当前轴位（mm）
        JsonNode jsonMark;                        // 20261126 ZJH 这台相机标定 Mark 的模板参数（轮廓匹配的参数）
        QMap<QString, QByteArray> mapMarkModels;  // 20261126 ZJH 模板文件（扩展名 -> 内容）；空 = 还没训练
        MarkState eMark = MarkState::None;        // 20261126 ZJH 模板能不能用（没训练、过期的收到标定开始回 −8）
        QString strProjectDir;                    // 20261126 ZJH 方案目录（落盘文件名里带它的摘要：同名的两个方案不串）
        qint64 nArrivedMs = 0;                    // 20261126 ZJH 指令什么时候到的（存标定前看 PLC 等没等超时）
        // 20261126 ZJH 对位（docs/17）：指令带来的当前角度、当前品种的对位参数、拍照位各台相机的对位标定
        double dAxisT = 0;                     // 20261126 ZJH 当前角度 θ（度）
        AlignRecipe alignRecipe;               // 20261126 ZJH 示教的目标、容差、偏置
        QMap<int, AlignCalib> mapAlignCalibs;  // 20261126 ZJH 相机 id -> 对位标定
        QMap<int, QString> mapToolStamps;      // 20261127 ZJH 对位点工具 id -> 现在的指纹（和示教时的比）
        // 20261202 ZJH 对位按工位算：这个工位的对位设置、工位里抓点的各拍照位（按拍照号排好）、各相机的九点标定
        StationAlign stationAlign;
        QList<Shot> listAlignShots;
        QMap<int, CameraCalib> mapNineCalibs;
        QMap<int, QString> mapAlignCalibWhy;  // 20261202 ZJH 相机 id -> 它的对位标定为什么用不了（报警里说清）
        // 20261128 ZJH UVW 平台（docs/20 第 2 节）：PLC 写的是当前 U、V、W，ptAxis / dAxisT 是换出来的位姿；
        // 换不成时 strUvwWhy 说原因（这条指令回 −7）
        bool bUvw = false;
        uvw::Values uvwNow;
        QString strUvwWhy;
    };
    // 20261126 ZJH 拍一张、跑一遍这个拍照位的工具，做完调 fnDone（生产中排给工位运行器、在工作线程里回；调机时当场抓当场回）。
    // pResult 为空表示没做成（停了）
    using FilmDone = std::function<void(const ShotResult* pResult, const ShotImages& images)>;
    // 20261126 ZJH 返回 0 = 排上了（做完会调 fnDone）；否则是要回给 PLC 的结果码（排不进 −4、抓不了图 −3），strErr 说原因
    using FilmCapture = std::function<int(const FilmJob& job, FilmDone fnDone, QString& strErr)>;
    // 20261126 ZJH 从方案快照备好一条蓝膜指令；拍照号不存在返回 false
    static bool makeFilmJob(const Document& docNow, int nRecipeNo, int nDecimals, const comm::PlcCommand& command,
                            const comm::ICommandSink::ReplyFn& fnReply, FilmJob& jobOut);
    void dispatchFilm(const FilmJob& job, const FilmCapture& fnCapture);
    void filmCalibStart(const FilmJob& job, const FilmCapture& fnCapture);
    void filmCalibStep(const FilmJob& job, const FilmCapture& fnCapture);
    void filmCorner(const FilmJob& job, const FilmCapture& fnCapture);
    void filmPickNext(const FilmJob& job);
    void filmPickFail(const FilmJob& job);
    // 20261126 ZJH 没在生产时收到标定开始 / 走位完成：界面线程里当场抓图做（docs/待确认：没标定不让开始生产，
    // 所以标定在调机状态也要能做）
    void handleFilmSetup(const comm::PlcCommand& command, const comm::ICommandSink::ReplyFn& fnReply,
                         qint64 nArrivedMs);
    // 20261126 ZJH 回一条蓝膜指令：结果码、回复数据（几个双字）
    static void replyFilm(const FilmJob& job, int nResult, const QList<qint32>& listData = {});
    // 20261126 ZJH 标定结果存进方案（界面线程里做：落盘、进撤销、记操作），做完调 fnDone（成功没有、原因）
    void storeCalibByPlc(int nCameraId, const CameraCalib& calib, std::function<void(bool, const QString&)> fnDone);
    // 20261126 ZJH 一次标定的原始点存成 CSV（成功失败都存）；存不下只记日志
    void saveCalibCsv(const bluefilm::CalibRun& run, const QString& strProject, const CameraCalib& calib, bool bOk,
                      const QString& strWhy);
    // 20261126 ZJH 一个阵列拍照位上的一片
    struct FilmRun {
        bluefilm::Wafer wafer;             // 20261126 ZJH 这一片
        QMap<int, CornerView> mapCorners;  // 20261126 ZJH 四个角最近一张图和找到的晶粒
        QString strJournal;                // 20261126 ZJH 断电续取的落盘文件
        QString strProject;                // 20261126 ZJH 方案名
        QString strStation;                // 20261126 ZJH 工位名
        QString strShot;                   // 20261126 ZJH 拍照位名
        int nCameraId = 0;                 // 20261126 ZJH 用的哪台相机（这台相机重新标定时这片作废）
        bool bCsvWritten = false;          // 20261126 ZJH 这一片的结果文件写过了
        bool bJournalAlarmed = false;      // 20261126 ZJH 落盘文件写不进已报过警
    };
    // 20261126 ZJH 一片结束（新的一片开始、取完了、换品种、标定）：写结果文件、删落盘文件、日志写剩几颗；拿着 m_mutexFilm 调
    void endWaferLocked(FilmRun& run, const QString& strWhy);
    void writeWaferCsvLocked(FilmRun& run);    // 20261126 ZJH 写这一片的结果文件（只写一次）；拿着 m_mutexFilm 调
    void endAllWafers(const QString& strWhy);  // 20261126 ZJH 所有拍照位上的片都结束（换品种、换方案）
    // 20261126 ZJH 追加落盘；写不进：报一次警，这片的落盘文件作废（见 voidFilmJournalLocked）
    void appendFilmJournalLocked(FilmRun& run, const QByteArray& baLines);
    // 20261126 ZJH 落盘文件写不进了：报一次警、把文件删掉（删不掉改名）、之后不再写。中间缺了行的文件不能留着——
    // 重开后照它接着取，丢的那一行要是“给出”，那一颗会再给一次。这片照常取完，只是断电重开要重新拍角
    void voidFilmJournalLocked(FilmRun& run, const QString& strErr);
    QString filmJournalPath(const QString& strProject, const QString& strProjectDir, int nStationId, int nShotId) const;
    void syncFilmSimAxis();  // 20261126 ZJH 调机抓图前把 PLC 的当前轴位告诉模拟蓝膜相机（真相机不受影响）
    void syncFilmSimAxisOf(const Shot* pShot, const Station* pStation);  // 20261126 ZJH 同上，指定哪个阵列拍照位
    // 20261126 ZJH 在一张图上找标定 Mark：拿相机下面存的模板（轮廓匹配）跑一遍。找到返回 true 和位置；
    // pGraphics 不空时带回图上要画的。任何线程都能调（每次新造一个工具实例）
    // 20261126 ZJH pAngleDeg 不空时带回 Mark 在图里的角度（对位标定看平台 θ 往哪边转用）
    bool findCalibMark(const JsonNode& jsonMark, const QMap<QString, QByteArray>& mapModels, const ShotImages& images,
                       QPointF& ptOut, QString& strWhy, QList<Graphic>* pGraphics, int* pStatus,
                       double* pAngleDeg = nullptr) const;
    // 20261126 ZJH PLC 触发标定时的一拍：没拍成、没图、Mark 没找到都说原因并给出要回的码；顺手把图放到标定页上
    bool filmMark(const FilmJob& job, const ShotResult* pResult, const ShotImages& images, QPointF& ptOut,
                  QString& strWhy, int& nCodeOut);
    void setCalibView(int nCameraId, const Frame& frame, const QList<Graphic>& listGraphics, const QString& strNote,
                      const QString& strBoardTime = {});
    // 20261202 ZJH 标定页抓一帧的那一步：指定的相机拍一张（借第一个用它的拍照位的图像源参数）。界面线程，没在生产时用
    bool grabCalibFrame(int nCameraId, Frame& frameOut, QString& strErr);
    const Shot* shotOfCamera(int nCameraId,
                             const Station** ppStation = nullptr) const;  // 20261126 ZJH 第一个用这台相机的拍照位
    void showCalibMark(int nCameraId);  // 20261126 ZJH 标定页的图上重新找一遍 Mark、画出来（界面线程）
    void resetCalibPage();              // 20261126 ZJH 换了方案：标定页上的图、标定板的点都不作数了
    // 20261127 ZJH 这台相机的图像方向变了（docs/18）：标定页上留着的图、标定板的点是旧方向的，不要了；
    // PLC 触发的九点标定、对位标定走到一半的作废（前几个点是旧方向的图上找的，不能和后面的混着拟合）
    void dropOrientStale(int nCameraId);
    void restoreWafers();                         // 20261126 ZJH 开始生产时：阵列拍照位上次没取完的片从落盘文件接上
    bool arrayShotsReady(QString& strWhy) const;  // 20261126 ZJH 开始生产前查阵列拍照位（canStart 调）
    void postAlarm(const QString& strText);       // 20261126 ZJH 报警排进界面线程（工作线程、通讯线程里用）
    void filmChanged();                           // 20261126 ZJH 片的状态变了：版本加 1，叫界面刷新
    mutable std::mutex m_mutexFilm;               // 20261126 ZJH 保护下面四项（通讯线程、工作线程、界面线程都用）
    std::map<int, FilmRun> m_mapFilm;             // 20261126 ZJH 阵列拍照位 id -> 正在取的那一片
    QMap<int, CalibView> m_mapCalibView;          // 20261126 ZJH 相机 id -> 标定页上的图（m_mutexFilm 保护）
    int m_nCalibCameraId = 0;                     // 20261126 ZJH 标定页上选的相机（界面线程）
    // 20261126 ZJH 相机 id -> 上一次标定板标定（那次的时间、各点）；界面线程
    QMap<int, std::pair<QString, QList<boardcalib::GridPoint>>> m_mapBoardPoints;
    bluefilm::CalibRun m_calibRun;           // 20261126 ZJH 正在做的九点标定
    QMap<int, QString> m_mapCalibNote;       // 20261126 ZJH 相机 id -> 上一次 PLC 触发标定的结果（一句话）
    std::atomic<quint64> m_nFilmVersion{0};  // 20261126 ZJH 片的状态版本
    int m_nPinCorner = 1;                    // 20261126 ZJH 调机时钉的图是角几
    // 20261126 ZJH ---- 对位（实现在 AppControllerAlign.cpp）
    // 20261126 ZJH 备好一条对位指令：在 makeFilmJob 备好的基础上补上对位参数、各相机的对位标定；
    // 对位标定的两条指令把 job 里的相机（和它的标定 Mark 模板）换成要标的那一台。相机号不对返回 false（回 −2）
    bool prepareAlignJob(const Document& docNow, FilmJob& job);
    void dispatchAlign(const FilmJob& job, const FilmCapture& fnCapture);  // 20261126 ZJH 一条对位指令
    void alignCalibStart(const FilmJob& job, const FilmCapture& fnCapture);
    void alignCalibStep(const FilmJob& job, const FilmCapture& fnCapture);
    void alignRun(const FilmJob& job, const FilmCapture& fnCapture);  // 20261126 ZJH 「对位」：拍、取对位点、算补偿、回
    // 20261202 ZJH 拍工位里第 nIndex 个（0 起）抓点的拍照位、记下它的点；没拍全回 102（bAll 时接着拍下一个），拍全了算、回
    void alignStep(const FilmJob& job, const FilmCapture& fnCapture, int nIndex, bool bAll);
    // 20261202 ZJH 工位里抓点的拍照位都拍到了：算补偿、记录、回 PLC（listCaptures 按拍照号排好）
    void alignFinish(const FilmJob& job, const QList<align::Capture>& listCaptures, int nIndex);
    // 20261126 ZJH 对位标定时的一拍：在要标的那台相机的图上找 Mark（位置和角度）；没拍成、没图、没找到说原因并给出要回的码
    bool alignMark(const FilmJob& job, const ShotResult* pResult, const ShotImages& images, QPointF& ptOut,
                   double& dAngleOut, int& nWidthOut, int& nHeightOut, QString& strWhy, int& nCodeOut);
    // 20261126 ZJH 对位标定的结果存进方案（界面线程里做：落盘、进撤销、记操作），做完调 fnDone（成功没有、原因）
    // 20261128 ZJH bHandEye：存成相机在机器人上的手眼标定（handEye），不是对位标定（align）
    void storeAlignCalibByPlc(int nCameraId, const AlignCalib& calib, std::function<void(bool, const QString&)> fnDone,
                              bool bHandEye = false);
    void saveAlignCalibCsv(const align::CalibRun& run, const QString& strProject, const AlignCalib& calib, bool bOk,
                           const QString& strWhy);
    // 20261126 ZJH 一次对位追加一行记录（<数据根>/align/<日期>/<方案名>_<工位名>.csv）；写不进只记日志
    void appendAlignRecord(const FilmJob& job, const align::Solution& solution);
    bool alignShotsReady(QString& strWhy) const;  // 20261126 ZJH 开始生产前查各工位的对位（canStart 调）
    // 20261128 ZJH 对位的位姿写成回复数据的三个双字：XYθ 平台照写 X、Y、θ，UVW 平台换成 U、V、W（绝对值）
    QList<qint32> alignPoseReply(const FilmJob& job, double dX, double dY, double dT) const;
    // 20261128 ZJH ---- 机器人取料（实现在 AppControllerRobot.cpp）
    bool robotShotsReady(QString& strWhy) const;  // 20261128 ZJH 开始生产前查机器人取料拍照位（canStart 调）
    // 20261128 ZJH 一拍机器人取料的结果交给逐件取（「取下一颗」从第 1 件起给；工作线程里调）
    void noteRobotPicks(const ShotResult& result);
    void robotPickNext(const FilmJob& job);  // 20261128 ZJH 「取下一颗」30：件号、X、Y、θ
    void robotPickFail(const FilmJob& job);  // 20261128 ZJH 「取失败」31：记一笔
    // 20261128 ZJH 一件可取的：件号、OK / NG、抓取位
    struct RobotPick {
        int nIndex = 0;
        bool bOk = false;
        double dX = 0, dY = 0, dT = 0;
        bool bFailed = false;  // 20261128 ZJH PLC 报过取失败
    };
    struct RobotPicks {
        quint64 nSeq = 0;  // 20261128 ZJH 哪一拍的
        QList<RobotPick> listPicks;
        int nNext = 0;  // 20261128 ZJH 下一次给第几个（从 0 起）
    };
    std::map<int, RobotPicks> m_mapRobotPicks;  // 20261128 ZJH 拍照位 id -> 最近一拍的件（m_mutexFilm 保护）
    // 20261128 ZJH 调机重算时这个拍照位抓图那一刻的机器人位姿（相机在机器人上的取料拍照位用；没读到为空）
    std::optional<align::StagePose> pinnedPoseOf(int nShotId) const;
    void resetAlign();  // 20261126 ZJH 换方案、换品种：对位标定做到一半的不算了，最近一次的结果清掉
    // 20261126 ZJH 调机抓图前把 PLC 的当前轴位、当前角度告诉对位模拟相机（真相机不受影响）
    void syncAlignSimPoseOf(const Shot* pShot, const Station* pStation);
    // 20261126 ZJH 从 PLC 读这个工位现在的轴位、角度；没设 PLC、没设地址、读不到返回 false
    bool readStagePose(const Station& station, align::StagePose& poseOut) const;
    align::CalibRun m_alignRun;            // 20261126 ZJH 正在做的对位标定（m_mutexFilm 保护）
    QMap<int, QString> m_mapAlignNote;     // 20261126 ZJH 相机 id -> 上一次对位标定的结果（一句话；m_mutexFilm 保护）
    std::map<int, AlignState> m_mapAlign;  // 20261126 ZJH 工位 id -> 最近一次对位（m_mutexFilm 保护）
    // 20261202 ZJH 工位 id -> 这一件已经拍到的各抓点拍照位（按拍照号的顺序，第一个拍照位开始新的一件；m_mutexFilm 保护）
    std::map<int, QList<align::Capture>> m_mapAlignCaps;
    // 20261127 ZJH 调机：拍照位 id -> 抓钉图那一刻 PLC 写的轴位（示教、“按这张图算”用；读不到的不在里面）。界面线程
    QMap<int, align::StagePose> m_mapPinnedPose;
    QMap<int, QList<Image>> m_mapLensImages;  // 20261128 ZJH 相机 id -> 攒的镜头畸变标定板图（界面线程）
    // 20261127 ZJH 最近一次抓图前从 PLC 读到的轴位（读不到为空）：图真的钉上了才抄进 m_mapPinnedPose，
    // 抓图失败、标定页抓图、实时、看训练图都不会让“图”和“轴位”对不上（评审发现）
    std::optional<align::StagePose> m_optGrabPose;
    void pinGrabPose(int nShotId);  // 20261127 ZJH 钉图换成刚抓的这张了：把抓图前读到的轴位配给它（没读到就删掉）
    // 20261127 ZJH 开始、停止生产：拍到一半的位置作废、“对了几次”归零（上一轮的点不能拼到下一件上）
    void clearAlignRuntime();
    // 20261127 ZJH 只取拍照位里某一台相机的图（用它那一段图像源的曝光、增益；按相机分段的拍照位标定第二台相机用）。界面线程
    bool grabCameraOfShot(const Shot& shot, int nCameraId, ShotImages& imagesOut, QString& strErr);
    std::mutex m_mutexAlignRecord;  // 20261127 ZJH 对位记录文件的追加（两个工位的工作线程可能同时写）
    bool switchRecipeByPlc(int nRecipeNo, QString& strErr);  // 20261123 ZJH PLC 换品种：生产中也能换，下一拍生效

    QString m_strDataRoot;                          // 20261119 ZJH 数据根
    QString m_strProjectsRoot;                      // 20261126 ZJH 方案根 <数据根>/projects
    Session m_session;                              // 20261119 ZJH 编辑会话
    ToolRegistry m_registry;                        // 20261119 ZJH 工具注册表
    std::unique_ptr<ShotExecutor> m_pExec;          // 20261119 ZJH 调机重算用的执行器
    std::unique_ptr<CameraImageSource> m_pCameras;  // 20261119 ZJH 相机
    int m_nShotId = 0;                              // 20261119 ZJH 选中的拍照位
    int m_nToolId = 0;                              // 20261119 ZJH 选中的工具
    View m_eView = View::Tool;                      // 20261119 ZJH 右栏看什么
    Mode m_eMode = Mode::Production;     // 20261119 ZJH 窗口状态；20261129 ZJH 开机进生产画面（用户 2026-11-29，R1c）
    QMap<int, ShotImages> m_mapPinned;   // 20261119 ZJH 拍照位 -> 钉图
    QMap<int, QString> m_mapPinnedSig;   // 20261119 ZJH 拍照位 -> 钉图是哪台相机、什么来源拍的
    int m_nTrainViewTool = 0;            // 20261120 ZJH 钉着的是这个工具的训练图（0 = 不是）
    QMap<int, ShotResult> m_mapResults;  // 20261119 ZJH 拍照位 -> 钉图上的结果
    QMap<int, QPointF> m_mapPiecePos;    // 20261124 ZJH 拍照位 -> 调机时选中的那一件在图上的位置
    QMap<int, QList<ShotImages>> m_mapBurstPinned;  // 20261124 ZJH 拍照位 -> 钉住的一串（连拍）
    QMap<int, int> m_mapBurstFrame;                 // 20261124 ZJH 拍照位 -> 钉的是这一串的第几张
    QMap<int, QList<QList<ToolRun>>> m_mapHistory;  // 20261119 ZJH 拍照位 -> 最近 20 拍各工具结果（按最近 20 件定用）
    bool m_bInCommit = false;                       // 20261119 ZJH 提交中：文档变化由提交自己重算

    // 20261119 ZJH 生产
    bool m_bRunning = false;     // 20261119 ZJH 正在生产
    QString m_strStopReason;     // 20261119 ZJH 停线原因；空表示没停线
    bool m_bInExternal = false;  // 20261129 ZJH 正在换别人改的品种（预热时会转事件循环，别再进来）
    int m_nExternalBusy = 0;     // 20261129 ZJH 连续几次碰上别人正在提交（一直这样就停线）
    std::map<int, std::unique_ptr<StationRunner>> m_mapRunners;  // 20261119 ZJH 工位 id -> 运行器
    std::unique_ptr<RecordWriter> m_pRecords;                    // 20261119 ZJH 生产记录
    std::unique_ptr<ImageSaver> m_pSaver;                        // 20261123 ZJH 存图（生产时才有）
    CpkTracker m_cpk;                                            // 20261125 ZJH CPK 统计（内部有锁，工作线程直接加）
    // 20261125 ZJH 从记录库补 CPK 窗口（开始生产时；同一个拍照位、品种只补一次）
    void seedCpkFromRecords();
    void seedCpkRows(int nShotId, int nRecipeNo, const QList<RecordRow>& listRows);  // 20261125 ZJH 一组记录补进窗口
    std::set<std::pair<int, int>> m_setCpkSeeded;  // 20261125 ZJH 补过的（拍照位 id, 品种号）
    std::unique_ptr<RecordDb> m_pRecordDb;         // 20261123 ZJH 记录库（第一次用时打开）
    int m_nRecordKeepDays = 0;                     // 20261123 ZJH 打开记录库时的保留天数
    bool m_bBusy = false;                          // 20261120 ZJH 后台正在训练（防重入）
    bool m_bStarting = false;  // 20261126 ZJH 正在开始生产（预热时界面还在转）：这一会儿不接 PLC 触发的标定
    std::atomic<int> m_nPlcReplyTimeoutMs{10000};  // 20261126 ZJH PLC 通讯等一条指令回复的上限（refreshPlc 里定）
    QTimer m_timerTrigger;      // 20261119 ZJH 模拟触发；20261128 ZJH 隔一小会儿看一次，到间隔、工位空了才触发
    QTimer m_timerPoll;         // 20261119 ZJH 取结果
    int m_nIntervalMs = 400;    // 20261119 ZJH 模拟触发间隔（两次触发之间至少隔这么久）
    QElapsedTimer m_clockAuto;  // 20261128 ZJH 模拟触发的钟（开始生产时起）
    std::map<int, qint64> m_mapAutoLastMs;  // 20261128 ZJH 各工位上一次模拟触发在钟上的毫秒（工位 id -> 毫秒）
    bool m_bAutoSlowNoted = false;          // 20261128 ZJH 这一轮生产已在日志里记过“检测比间隔慢、等上一轮做完”
    int m_nWarmTimeoutMs = 60000;           // 20261126 ZJH 预热（载深度学习模型）最多等多久
    // 20261126 ZJH 各工位按这个快照、品种预热（在各自工作线程里做），转着事件循环等，界面照常刷新；
    // 失败、超时返回 false 并说清（待确认 320）
    bool warmRunners(std::shared_ptr<const Document> pDoc, int nRecipeNo, QString& strErr);
    QList<Alarm> m_listAlarms;                                     // 20261119 ZJH 报警列表
    QMap<int, ShotStat> m_mapStats;                                // 20261119 ZJH 拍照位 -> 统计
    QMap<int, std::shared_ptr<const ShotOutput>> m_mapLastOutput;  // 20261119 ZJH 拍照位 -> 最新一拍
    BoundedQueue<ShotOutput> m_queueOutputs{4000};  // 20261119 ZJH 每一拍都进这里（统计、连续 NG、停线用），界面定时取
    quint64 m_nOutputsDroppedSeen = 0;              // 20261119 ZJH 已报过警的丢拍数
    // 20261123 ZJH PLC
    std::unique_ptr<PlcSink> m_pPlcSink;       // 20261123 ZJH 指令执行方（比通讯线程活得长）
    std::shared_ptr<comm::PlcAgent> m_pPlc;    // 20261123 ZJH 通讯线程；工具问连没连上时持弱引用
    QString m_strPlcSig;                       // 20261123 ZJH 建通讯线程时的设置和工位基址（变了才重建）
    QString m_strPlcSetupError;                // 20261123 ZJH PLC 设置不全（没填 IP 等），建不了连接的原因
    std::unique_ptr<UserStore> m_pUsers;       // 20261124 ZJH 用户
    QString m_strHalconProblem;                // 20261124 ZJH HALCON 用不了的原因
    bool m_bUsersBroken = false;               // 20261124 ZJH 用户文件两份都坏了：只当操作员（不能当成没建账号）
    QString m_strUser;                         // 20261124 ZJH 登录的用户；空为操作员
    UserLevel m_eLevel = UserLevel::Operator;  // 20261124 ZJH 登录的级别
    // 20261124 ZJH 撤销、重做也是改：照修改一样查级别和方案锁（不然工程师能撤掉管理员设的方案口令）
    bool undoRedoAllowed(const std::optional<Document>& optTarget, QString& strErr) const;
    int m_nUnlockFails = 0;                                 // 20261124 ZJH 方案口令连错几次
    QDateTime m_dtUnlockLockedUntil;                        // 20261124 ZJH 方案口令连错 5 次锁到什么时候
    bool m_bProjectUnlocked = false;                        // 20261124 ZJH 这次登录输过方案口令
    QDateTime m_dtActivity = QDateTime::currentDateTime();  // 20261124 ZJH 最后一次有人动
    QTimer m_timerIdle;                                     // 20261124 ZJH 定时看要不要退回操作员
    std::atomic<bool> m_bNotRunningAlarmed{
        false};  // 20261123 ZJH 没在生产时收到检测已报过警（20261124 ZJH 通讯线程也读写）
    // 20261124 ZJH 生产派活表（用户 2026-11-24 定）：检测、连拍开始 / 结束由通讯线程直接交给各工位的运行器，不经界面线程
    // （界面卡住时 PLC 照样有回复）。开始生产时建，停止时先在锁里撤掉再拆运行器；派活时拿着锁，拆不了正在用的运行器
    struct PlcRoute {
        std::shared_ptr<const Document> pDoc;      // 20261124 ZJH 方案快照（生产中结构不变；PLC 换品种时换成新快照）
        std::map<int, StationRunner*> mapRunners;  // 20261124 ZJH 工位 id -> 运行器（归 m_mapRunners 管）
        int nDecimals = 3;                         // 20261124 ZJH 数值 ×10 的几次方
        int nRecipeNo = 0;                         // 20261126 ZJH 当前品种号（蓝膜取阵列尺寸用；PLC 换品种时跟着换）
        QString strProjectDir;                     // 20261126 ZJH 方案目录（蓝膜落盘文件名用）
        std::weak_ptr<comm::PlcAgent> pPlc;        // 20261124 ZJH 连拍逐张回写结果区用
    };
    std::mutex m_mutexRoute;             // 20261124 ZJH 保护 m_pRoute；派活全程拿着
    std::unique_ptr<PlcRoute> m_pRoute;  // 20261124 ZJH 生产中才有
    // 20261124 ZJH 连拍开始、结束（拿着 m_mutexRoute 时调，拍照号已查过存在）
    static void dispatchBurst(const PlcRoute& route, StationRunner& runner, const comm::PlcCommand& command,
                              const comm::ICommandSink::ReplyFn& fnReply);
    // 20261127 ZJH 一起拍（docs/11 第 11 节）：参数 1 按位选的拍照位一起拍，结果合起来回一次
    void dispatchDetectGroup(const PlcRoute& route, StationRunner& runner, const comm::PlcCommand& command,
                             const comm::ICommandSink::ReplyFn& fnReply);
    bool m_bChangedWhileRunning = false;            // 20261123 ZJH 生产中文档变过（PLC 换品种），停止后要重算
    std::unique_ptr<std::thread> m_pManualCommand;  // 20261123 ZJH 手动发指令的后台线程
    std::atomic<bool> m_bManualDone{true};          // 20261123 ZJH 手动指令做完了
    std::atomic<bool> m_bManualCancel{false};       // 20261123 ZJH 叫停手动指令线程
    // 20261123 ZJH 实时
    QTimer m_timerLive;              // 20261123 ZJH 取帧
    QTimer m_timerRegrab;            // 20261126 ZJH 改了曝光、增益后隔一小会儿再抓一帧（连着改只抓最后一次）
    int m_nRegrabTool = 0;           // 20261126 ZJH 要为它再抓一帧的那个图像源
    int m_nLiveCamera = 0;           // 20261123 ZJH 实时中的相机；0 表示没开
    int m_nLiveShot = 0;             // 20261123 ZJH 开实时时的拍照位
    bool m_bHikScanned = false;      // 20261123 ZJH 枚举过海康相机
    QList<HikDeviceInfo> m_listHik;  // 20261123 ZJH 上次枚举到的
    QString m_strHikErr;             // 20261123 ZJH 上次枚举不到的原因
};

}  // namespace gw
