// 20261119 ZJH 工具接口（docs/01 第 5 节）
// 每个工具：声明参数（界面据此自动生成数字框、下拉、开关）和可判定的输出项；run 在一件上算一次；
// 定位类工具给出位姿，后面的工具跟随它。工具内不许把异常抛到外面：HALCON 异常一律接住转成 −107。
// 工具实例按“方案里的一个工具”各建一个，可以缓存模板等；同一实例不会被并发调用。
#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
#include <memory>
#include <optional>

#include "gw/core/Frame.h"
#include "gw/core/Geometry.h"
#include "gw/core/OrderedJson.h"

namespace gw {

// 20261119 ZJH 工具状态码（界面和日志用；回给 PLC 的汇总码另算，见 ShotResult.h）
namespace tool_status {
constexpr int s_nOk = 1;             // 20261119 ZJH 成功
constexpr int s_nNotTrained = -101;  // 20261119 ZJH 还没训练
constexpr int s_nNoImage = -102;     // 20261119 ZJH 没有图
constexpr int s_nBadImage = -103;    // 20261119 ZJH 图不对（尺寸、通道和训练时不一致）
constexpr int s_nNoLocator = -104;   // 20261119 ZJH 定位没找到，框没法跟随
constexpr int s_nOutOfImage = -105;  // 20261119 ZJH 框跑到图外面了
constexpr int s_nNotFound = -106;    // 20261119 ZJH 没找到（边、圆、线）
constexpr int s_nCalcFailed = -107;  // 20261119 ZJH 计算失败（HALCON 异常，原文进日志）
constexpr int s_nTimeout = -4;       // 20261119 ZJH 超时
constexpr int s_nJudgeNg =
    -108;  // 20261119 ZJH 判定不合格（判定工具专用：有启用的项超限或没算出来，见 docs/待确认.md）
}  // namespace tool_status

// 20261119 ZJH 状态码的中文含义（界面徽标、日志）
QString toolStatusText(int nStatus);

// 20261119 ZJH 参数种类：前五种由界面自动生成控件；Geometry 是图上的框，由工具自己的图上交互改
// 20261122 ZJH ToolRef：选同一个拍照位里排在它前面的一个工具，存成 "tool:<id>"（空 = 没选）；listOptions 写可选的
// 工具类型（如 caliper），界面据此列出下拉。照抄拍照位时 id 跟着换成副本的
// 20261126 ZJH ItemRef：选排在它前面的某个工具的某一个输出项（变量计算用），存成 "item:<工具id>.<项键>"（空 = 没选）；
// 界面列出前面各工具声明的输出项。照抄拍照位时 id 跟着换成副本的
enum class ParamKind { Number, Integer, Bool, Choice, Text, Geometry, ToolRef, ItemRef };

// 20261126 ZJH ItemRef 参数存的值："item:<工具id>.<项键>"
struct ItemRef {
    int nToolId = 0;  // 20261126 ZJH 哪个工具；0 = 没选
    QString strKey;   // 20261126 ZJH 它的哪一项
    bool isValid() const { return nToolId > 0 && !strKey.isEmpty(); }
    QString toParam() const;                            // 20261126 ZJH 没选返回空
    static ItemRef fromParam(const QString& strParam);  // 20261126 ZJH 不认识的写法当没选
};

// 20261119 ZJH 参数声明
struct ParamDecl {
    QString strKey;    // 20261119 ZJH 存在品种里的键
    QString strLabel;  // 20261119 ZJH 界面上的名字（现场叫法）
    QString strTip;    // 20261119 ZJH 悬停说明（硬规则 12：每个控件都要有）
    QString strUnit;   // 20261119 ZJH 单位，例如 µs、px、mm、°
    ParamKind eKind = ParamKind::Number;
    JsonNode def;                  // 20261119 ZJH 缺省值（品种里没有这个键时用它）
    double dMin = 0;               // 20261119 ZJH 数字下限（Number / Integer）
    double dMax = 0;               // 20261119 ZJH 数字上限；dMax <= dMin 表示不限
    QStringList listOptions;       // 20261119 ZJH Choice 的可选值（存的就是这些字符串）
    QStringList listOptionLabels;  // 20261120 ZJH Choice 各选项在界面上的名字（现场叫法）；空表示直接显示存的值
    bool bAdvanced = false;        // 20261120 ZJH 放在右栏折起来的「更多参数」里（缺省自动、一般不用动的）
    // 20261120 ZJH 只在另一个参数是某几个值时才显示，写成 "键=值1|值2"；空表示一直显示
    // （比如缩放比例只在选了缩放时出现，免得一排用不着的格子）
    QString strShowWhen;
    // 20261120 ZJH Choice 里后面版本才做的选项（列在 listOptions 里，界面上显示但标灰、选不了；存了这种值明确报“还没做”）
    QStringList listOptionsLater;
    // 20261120 ZJH 只在另一个参数是某几个值时才能改（不满足时整行标灰），写法同 strShowWhen，布尔值写 true / false；
    // 空表示一直能改（比如勾着「自动调参」时，金字塔层数这些由软件自己定）
    QString strEnableWhen;
    // 20261130 ZJH Choice 里不再提供的选项值 → 现在按哪个值算（找圆「取哪条边」的“最强”拿掉以后，老方案里存着它的
    // 按“最成圆的”算）。ParamSet 取值时就换好了，工具、界面看到的都是新值；品种里存的不动，用户再选一次才改写
    QMap<QString, QString> mapRetired;
};

// 20261119 ZJH 输出项声明：这个工具能给出哪些可判定的数
struct ItemDecl {
    QString strKey;    // 20261119 ZJH 键，判定里写成 <工具id>.<键>
    QString strLabel;  // 20261119 ZJH 界面名，例如“直径”
    QString strUnit;   // 20261119 ZJH 像素单位；有标定时界面换成毫米
};

// 20261119 ZJH 一个工具在当前品种里的参数：品种里存的值 + 声明的缺省值；训练时还可写模板文件
class ParamSet {
public:
    ParamSet() = default;
    // 20261119 ZJH 参数: stored - 品种里存的参数对象（可以缺键）; listDecls - 声明; mapModels - 这个工具的模板文件（扩展名 -> 内容）
    ParamSet(JsonNode stored, const QList<ParamDecl>& listDecls, QMap<QString, QByteArray> mapModels = {});

    // 20261119 ZJH 取值：品种里有就用品种的，没有用声明的缺省值；都没有返回 nullptr
    const JsonNode* value(const QString& strKey) const&;
    // 20261120 ZJH 临时对象上取指针会悬空（ParamSet 一销毁指针就失效），这里禁掉，编译时就拦下
    const JsonNode* value(const QString& strKey) const&& = delete;
    double number(const QString& strKey, double dFallback = 0) const;
    bool boolean(const QString& strKey, bool bFallback = false) const;
    QString text(const QString& strKey, const QString& strFallback = {}) const;

    // 20261119 ZJH 写值（训练、自动摆放时）；写到品种存的对象里
    void set(const QString& strKey, const JsonNode& node);
    // 20261119 ZJH 品种里存的参数对象（写回品种用）
    const JsonNode& stored() const { return m_stored; }

    // 20261119 ZJH 模板文件：扩展名 -> 内容
    const QMap<QString, QByteArray>& models() const { return m_mapModels; }
    void setModel(const QString& strExt, const QByteArray& baData) { m_mapModels.insert(strExt, baData); }

private:
    JsonNode m_stored = JsonNode::object();  // 20261119 ZJH 品种里存的
    QMap<QString, JsonNode> m_mapDefaults;   // 20261119 ZJH 声明的缺省值
    // 20261130 ZJH 不再提供的选项值：参数键 → 存的旧值 → 现在按它算的值
    QMap<QString, QMap<QString, JsonNode>> m_mapRetired;
    QMap<QString, QByteArray> m_mapModels;  // 20261119 ZJH 模板文件
};

// 20261119 ZJH 标定：手填比例（X、Y 分开），0 表示未标定
struct Calib {
    double dMmPerPxX = 0;
    double dMmPerPxY = 0;
    bool isValid() const { return dMmPerPxX > 0 && dMmPerPxY > 0; }
};

// 20261119 ZJH 截止时间：整拍总超时，工具要定期看，到点返回 −4
class Deadline {
public:
    Deadline() { m_timer.start(); }
    explicit Deadline(int nBudgetMs) : m_nBudgetMs(nBudgetMs) { m_timer.start(); }
    bool expired() const { return m_timer.elapsed() >= m_nBudgetMs; }  // 20261119 ZJH 到点了
    qint64 remainingMs() const {
        return std::max<qint64>(0, m_nBudgetMs - m_timer.elapsed());
    }  // 20261119 ZJH 还剩多少
    qint64 elapsedMs() const { return m_timer.elapsed(); }

private:
    QElapsedTimer m_timer;           // 20261119 ZJH 从整拍开始计时
    qint64 m_nBudgetMs = 1LL << 40;  // 20261119 ZJH 总预算；缺省近似无限
};

// 20261119 ZJH 一个输出项的值
struct ItemValue {
    QString strKey;       // 20261119 ZJH 输出项键
    double dValue = 0;    // 20261119 ZJH 像素单位的值（换算毫米、补偿在判定里做）
    bool bValid = false;  // 20261119 ZJH 是否算出来了
    QString strLabel;     // 20261119 ZJH 界面名，例如“直径”（判定工具列项时用）
    QString
        strUnit;  // 20261119 ZJH 单位：px 长度、px.x / px.y 坐标、px2 面积、° 角度、% 占比、空 无单位（有标定时 px 换成 mm）
    // 20261120 ZJH 判定工具里没设过这一项时判不判：后来加的辅助项（点数、残差、灰度相似度等）缺省不判，
    // 免得已有方案的判定因为工具多了一项而全变“还没定上下限”；用户在判定表里打勾就判
    bool bJudgeByDefault = true;
    // 20261128 ZJH 判定工具里没定过上下限时用的缺省上下限（只有对 / 不对两个值的项，比如读码、字符识别的“内容对不对”
    // 缺省 1 ~ 1：填了应有内容就按它判，不用再到判定里定）；空 = 没有缺省，要人定
    std::optional<double> optDefaultLo;
    std::optional<double> optDefaultHi;
    QString strNote;  // 20261128 ZJH 判不过时补在原因后面的一句（例如读到的和应有的是什么）；空 = 不补

    bool operator==(const ItemValue&) const = default;
};

// 20261125 ZJH 输出项按标定换成毫米：长度（px）用 X、Y 平均，坐标（px.x / px.y）按各自方向，面积（px2）X、Y 相乘；没标定不动。
// 判定工具的换算是同一套规则；按相机分段时在段里先换（各相机比例不同），判定看到 mm 就不再换
inline void itemsToMm(QList<ItemValue>& listItems, const Calib& calib) {
    if (!calib.isValid()) {
        return;
    }
    for (ItemValue& item : listItems) {
        if (item.strUnit == QStringLiteral("px")) {
            item.dValue *= (calib.dMmPerPxX + calib.dMmPerPxY) / 2.0;
            item.strUnit = QStringLiteral("mm");
        } else if (item.strUnit == QStringLiteral("px.x")) {
            item.dValue *= calib.dMmPerPxX;
            item.strUnit = QStringLiteral("mm");
        } else if (item.strUnit == QStringLiteral("px.y")) {
            item.dValue *= calib.dMmPerPxY;
            item.strUnit = QStringLiteral("mm");
        } else if (item.strUnit == QStringLiteral("px2")) {
            item.dValue *= calib.dMmPerPxX * calib.dMmPerPxY;  // 20261126 ZJH 面积按 X、Y 比例相乘（docs/12 第 2 节）
            item.strUnit = QStringLiteral("mm²");
        }
    }
}

// 20261119 ZJH 判定工具对一项的判定（docs/03 判定：每项有启用开关、上下限、固定的中文原因）
struct JudgedItem {
    int nToolId = 0;         // 20261119 ZJH 产出这一项的工具
    QString strKey;          // 20261119 ZJH 输出项键
    QString strLabel;        // 20261119 ZJH 界面名，例如“找圆 · 直径”
    QString strUnit;         // 20261119 ZJH 单位（换算后）
    double dValue = 0;       // 20261119 ZJH 值（换算、补偿后）
    bool bValid = false;     // 20261119 ZJH 值是否算出来了
    bool bOn = true;         // 20261119 ZJH 是否启用
    double dLo = 0;          // 20261119 ZJH 下限
    double dHi = 0;          // 20261119 ZJH 上限
    bool bPass = true;       // 20261119 ZJH 是否通过（未启用的项恒为通过）
    bool bHasLimits = true;  // 20261119 ZJH 上下限都定了（步骤条“定上下限”提示看它）
    QString strReason;       // 20261119 ZJH 不通过时一句中文
    // 20261128 ZJH 用的是工具给的缺省上下限（读码、字符识别“内容对不对”这种只有对 / 不对的项）：不过就判 NG、
    // 不算进“超限几项”，不进 CPK（只有 0、1 两个值，算不出来）。放最后：别处按顺序花括号初始化
    bool bDefaultLimits = false;

    bool operator==(const JudgedItem&) const = default;
};

// 20261119 ZJH 一个工具在一件上的结果
// 20261124 ZJH 定位工具找到的一件（「找几个」大于 1 时每件一个；一图多件靠它逐件跑）
struct FoundPiece {
    Pose2D pose;          // 20261124 ZJH 位姿（图像坐标、度）
    double dScore = 0;    // 20261124 ZJH 分数
    double dWidth = 0;    // 20261124 ZJH 件多宽（训练框按找到的缩放算，像素；发送顺序判同一行用）
    double dHeight = 0;   // 20261124 ZJH 件多高
    qsizetype nFrom = 0;  // 20261124 ZJH 这件的图形在 listGraphics 里的范围 [nFrom, nTo)
    qsizetype nTo = 0;
};

struct ToolResult {
    int nStatus = tool_status::s_nOk;  // 20261119 ZJH 1 成功；<= 0 失败
    QString strReason;                 // 20261119 ZJH 失败时一句中文
    std::optional<Pose2D> pose;        // 20261119 ZJH 定位类工具给出的位姿
    // 20261122 ZJH 测量类工具量到的点和方向（图像坐标、度）：卡尺 = 采用的边点（边对取两条边的中点）和卡尺方向。
    // 测距用；不是定位，后面的工具不跟随它
    std::optional<Pose2D> measured;
    ToolGeometry geo;  // 20261126 ZJH 给几何运算用的点、线、圆（docs/12 第 5 节）；失败时为空
    // 20261126 ZJH 读到的文字（读码、字符识别，docs/12 第 6、9 节）：读到几个码时按顺序用“;”连起来；空 = 没读到。
    // 不是数，不进判定；进检查项的“值”、记录库“码”列、CSV、PLC 结果区“码内容”
    QString strText;
    bool bTextInFileName = false;  // 20261126 ZJH 存图文件名前面带上读到的文字（工具参数勾了才带）
    // 20261126 ZJH 处理后的图（图像预处理才填）：排在它后面的工具改用这张图，直到下一个图像源（见 Executor.h 的
    // imagesAfter）。只给后面的工具和调机画面看；存图、生产画面还是拍到的原图
    std::optional<Image> optImage;
    QList<ItemValue> listItems;        // 20261119 ZJH 输出项
    QList<Graphic> listGraphics;       // 20261119 ZJH 只含找到的东西
    QList<FoundPiece> listFound;       // 20261124 ZJH 定位工具：找到的每一件（按分数从高到低，头一个就是 pose）
    QList<JudgedItem> listJudged;      // 20261119 ZJH 只有判定工具填：逐项判定结果
    QList<double> listProfile;         // 20261119 ZJH 卡尺类：沿卡尺方向的投影灰度曲线（从起点起每像素一个值）
    QList<double> listEdgeCandidates;  // 20261119 ZJH 卡尺类：候选边在曲线上的位置（像素，从起点量）
    QList<double> listEdgeChosen;      // 20261119 ZJH 卡尺类：采用的边在曲线上的位置
    double dMs = 0;                    // 20261119 ZJH 耗时

    bool ok() const { return nStatus == tool_status::s_nOk; }
    // 20261119 ZJH 便捷构造失败结果
    static ToolResult failure(int nStatus, const QString& strReason);
};

// 20261119 ZJH 已经跑过的工具：id + 结果（判定工具要看它前面所有工具的输出）
struct ToolRun {
    int nToolId = 0;
    QString strType;
    QString strName;
    ToolResult result;
    int nCameraId = 0;  // 20261125 ZJH 按相机分段时这个工具用的相机（docs/11 Q23）；0 = 没分段
    // 20261126 ZJH 这个工具是在哪张图的坐标里量的：0 = 拍到的图（图像预处理不改尺寸，也算）；
    // 不是 0 = 前面那个改了图的形状的工具（圆环展开）的 id——它找到的东西画不到原图上（生产画面、存图不画），
    // 调机画面只在显示那张图时画
    int nSpaceId = 0;
};

// 20261119 ZJH 工具运行时看到的上下文
struct ToolContext {
    const ShotImages& images;       // 20261119 ZJH 这次拍照的全部图
    const Pose2D* pPose = nullptr;  // 20261119 ZJH 前面最近一个定位工具在“这一件”上找到的位姿；没有则空
    // 跟随它的工具，框存成这个定位工具坐标系里的局部坐标，图像坐标 = poseToImage(*pPose, 局部)
    const Calib& calib;                 // 20261119 ZJH 标定
    int nPieceIndex = 1;                // 20261119 ZJH 第几件，从 1 起
    const Deadline& deadline;           // 20261119 ZJH 到点必须返回 −4
    const QList<ToolRun>& listEarlier;  // 20261119 ZJH 这一件上前面已经跑过的工具
    int nPlcBase = 0;                   // 20261119 ZJH 本工位 PLC 寄存器基址（发送结果用）
    int nShotNo = 0;                    // 20261119 ZJH 本拍照位的拍照号
    // 20261120 ZJH 耗时的动作（训练）做到哪一步了，给人看的一句话；可能在后台线程里调，空表示没人要听
    std::function<void(const QString&)> fnProgress;
    int nNgItems = 1;  // 20261125 ZJH 拍照位设的“超限几项及以上判 NG”（docs/11 Q20），判定工具用
    // 20261126 ZJH 拍到的原图（images 可能已经被前面的图像预处理换过）；空 = images 就是原图。
    // 图像预处理选“对拍到的原图处理”时用它
    const ShotImages* pOriginalImages = nullptr;
};

// 20261119 ZJH 工具上的按钮（框住整件、训练、套到孔上、自动找最强边对、按最近 20 件定、测试连通…）
struct ToolAction {
    QString strKey;    // 20261119 ZJH 动作键
    QString strLabel;  // 20261119 ZJH 按钮文字
    QString strTip;    // 20261119 ZJH 悬停说明
};

// 20261119 ZJH 框跟随定位时要换算的几何参数键：一个点（x、y）和一个可选的角度
struct FrameKeys {
    QString strX;      // 20261119 ZJH 点 x 的参数键；为空表示这个工具没有图上的框
    QString strY;      // 20261119 ZJH 点 y 的参数键
    QString strAngle;  // 20261119 ZJH 角度的参数键（度）；为空表示没有角度
    // 20261122 ZJH 点和角度放在哪个子对象里（轮廓匹配的搜索范围 search{x,y,w,h,a}）；为空表示放在参数最外层。
    // 放在子对象里的框是可选的：子对象没有或宽高不大于 0（全图找）时这个工具不跟随
    QString strGroup;
    bool isEmpty() const { return strX.isEmpty(); }
};

class ITool {
public:
    virtual ~ITool() = default;
    virtual QString type() const = 0;                 // 20261119 ZJH 类型，与 project.json 的 type 一致
    virtual QList<ParamDecl> params() const = 0;      // 20261119 ZJH 参数声明
    virtual QList<ItemDecl> items() const = 0;        // 20261119 ZJH 输出项声明
    virtual bool isLocator() const { return false; }  // 20261119 ZJH 是否定位类（后面的工具跟随它）
    // 20261123 ZJH 品种里存的参数算不算训练过（定位工具：后面的工具跟不跟它）。缺省看 trained；
    // 多模板的轮廓匹配只要有一个模板训练过就算（正在改的新模板还没训练时，后面的框不该改挂到图像坐标）
    virtual bool isTrained(const JsonNode& stored) const;
    // 20261123 ZJH 钉图上找到的位姿变了（挪了定位点、重新训练）时，后面跟随它的框要不要换算成“图上位置不动”。
    // 缺省要；多模板的轮廓匹配（两个以上模板）不要：后面的框是几个模板共用的，按这一张图上用上的那个模板换算，
    // 别的模板找到的件上框就偏了
    virtual bool rebaseFollowersOnPoseChange(const JsonNode& stored) const;
    // 20261119 ZJH 训练（轮廓匹配等）；可改参数、写模板文件。缺省什么也不做
    virtual ToolResult train(const ToolContext& ctx, ParamSet& params);
    // 20261119 ZJH 图上的框的几何键（跟随定位时换算用）；没有框的工具返回空
    virtual FrameKeys frameKeys() const { return {}; }
    // 20261119 ZJH 工具上的按钮；按下时调 doAction，可改参数、写模板文件
    // listHistory：最近若干拍里这一件前面各工具的结果（判定“按最近 20 件定”用），从旧到新
    virtual QList<ToolAction> actions() const { return {}; }
    virtual ToolResult doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                                const QList<QList<ToolRun>>& listHistory);
    // 20261119 ZJH 在一件上运行
    virtual ToolResult run(const ToolContext& ctx, const ParamSet& params) = 0;
    // 20261126 ZJH 预热（待确认 320）：开始生产、生产中换品种前在工位工作线程里调一次，把要花时间的准备做掉
    // （深度学习载模型、空跑一次），第一拍不因此超时。缺省什么也不做。失败返回 false 并填一句中文原因
    virtual bool warmUp(const ParamSet& params, QString& strErr) {
        (void)params;
        (void)strErr;
        return true;
    }
};

}  // namespace gw
