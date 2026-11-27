// 20261127 ZJH AI 匹配实现
#include "AiMatchTool.h"

#include <QElapsedTimer>
#include <QLoggingCategory>
#include <algorithm>
#include <cmath>
#include <numbers>

#include "DlModel.h"
#include "HalconGuard.h"
#include "HalconSupport.h"
#include "gw/core/Follow.h"

namespace gw {

using namespace HalconCpp;

namespace {

Q_LOGGING_CATEGORY(lcAi, "gw.dl")

constexpr double s_dDegToRad = std::numbers::pi / 180.0;  // 20261127 ZJH 度转弧度
const QString s_strTemplateExt = QStringLiteral("aitp");  // 20261127 ZJH 模板文件：AI 的模板（训练框连四周一圈的图）
// 20261127 ZJH AI 的模板四周多带半个训练框的图（定义域还是训练框）：光裁训练框那一块，AI 算特征时框边上的像素没有
// 四周可看，和搜索图上的对不上（现场十字那组：不带四周 10 张里只认出 3 个，带半个框 5 张全认出）
constexpr double s_dContext = 0.5;
// 20261127 ZJH AI 的模板最小放到这么小：再小的档混进来别的档也认不出了（现场十字那组：0.5 倍起 10 张认出 17 个，
// 0.75 倍起认出 40 个）。件比它还小时靠特征本身的余量和轮廓那一步的缩放
constexpr double s_dMinAiScale = 0.75;
constexpr double s_dAiScaleStep = 0.25;  // 20261127 ZJH 大小每隔这么多备一档
// 20261127 ZJH AI 找的范围最多是训练框的这么多倍大：耗时差不多和倍数成正比（本机 CPU 每 300 倍约 100 ms），
// 再大内存和时间都收不住（5472 × 3648 的图上找 70 × 22 的小标记是 1.3 万倍，实测一次 45 秒）
constexpr double s_dMaxRatio = 8000;
constexpr double s_dCpuMsPerRatio = 0.45;  // 20261127 ZJH 还没量过时的估计：CPU 上每一倍多少毫秒
constexpr double s_dGpuMsPerRatio = 0.15;  // 20261127 ZJH GPU 上的
constexpr double s_dSingleAngle = 20;      // 20261127 ZJH 角度范围不超过它：AI 只用一个方向的模板（特征本身容得下）
constexpr double s_dAngleStep = 30;        // 20261127 ZJH 再大：每隔这么多度备一个转过的模板
constexpr int s_nTrainCheckMs = 10000;     // 20261127 ZJH 训练完在训练图上按运行时的找法跑一次，最多给这么久
constexpr int s_nExtraTries = 10;          // 20261127 ZJH 精定位最多比「找几个」多试这么多处（AI 认多了的）
// 20261127 ZJH 参数里记的：AI 的模板是按哪个训练框裁的（训练时写）
const QString s_strTemplateBoxKey = QStringLiteral("aiBox");

// 20261127 ZJH HALCON 异常的原文（报错句子里带上）
QString halconText(const HException& ex) {
    return QStringLiteral("HALCON #%1 %2").arg(ex.ErrorCode()).arg(QString::fromWCharArray(ex.ErrorMessage().TextW()));
}

// 20261127 ZJH 对象里的一个数；没有为 0
double numOf(const JsonNode* pNode, const char* pKey) {
    const JsonNode* pValue = pNode && pNode->isObject() ? pNode->find(QLatin1String(pKey)) : nullptr;
    return pValue && pValue->isNumber() ? pValue->toNumber() : 0.0;
}

// 20261127 ZJH 一个矩形（中心、宽高、角度）
struct Box {
    double dX = 0, dY = 0, dW = 0, dH = 0, dAngleDeg = 0;
    bool operator==(const Box&) const = default;
    // 20261127 ZJH 转了的框的外接正框的宽、高
    double boundsW() const {
        const double dRad = dAngleDeg * s_dDegToRad;
        return std::abs(dW * std::cos(dRad)) + std::abs(dH * std::sin(dRad));
    }
    double boundsH() const {
        const double dRad = dAngleDeg * s_dDegToRad;
        return std::abs(dW * std::sin(dRad)) + std::abs(dH * std::cos(dRad));
    }
};
Box boxOf(const ParamSet& params, const QString& strKey) {
    const JsonNode* pNode = params.value(strKey);
    return {numOf(pNode, "x"), numOf(pNode, "y"), numOf(pNode, "w"), numOf(pNode, "h"), numOf(pNode, "a")};
}

// 20261127 ZJH AI 备模板要的那几样（变了要重备）：角度从哪到哪、每隔多少、大小从多少到多少
struct Augment {
    double dAngleStart = 0;  // 20261127 ZJH 度
    double dAngleEnd = 0;
    double dScaleMin = 1;
    double dScaleMax = 1;
    double dScaleStep = 0.1;
    bool operator==(const Augment&) const = default;
};

// 20261127 ZJH 从轮廓匹配的参数（角度范围、角度中心、大小会变吗、缩放范围）定 AI 的模板要转哪些角度、放多大
Augment augmentOf(const ParamSet& params) {
    Augment aug;
    const double dRange = std::clamp(params.number(QStringLiteral("angleRange"), 15), 0.0, 180.0);
    const double dCenter = params.number(QStringLiteral("angleCenter"), 0);
    if (dRange <= s_dSingleAngle) {
        aug.dAngleStart = aug.dAngleEnd = dCenter;
    } else {
        aug.dAngleStart = dCenter - dRange;
        // 20261127 ZJH 整圈：头尾是同一个方向，少备一个
        aug.dAngleEnd = dRange >= 180 ? dCenter + 180 - s_dAngleStep : dCenter + dRange;
    }
    // 20261127 ZJH 同比缩放、横竖各自缩放：AI 的模板也按范围放大缩小；自动、不会：不放
    const QString strScale = params.text(QStringLiteral("scaleMode"), QStringLiteral("auto"));
    double dPct = 0;
    if (strScale == QStringLiteral("iso")) {
        dPct = params.number(QStringLiteral("scalePct"), 10);
    } else if (strScale == QStringLiteral("aniso")) {
        dPct = std::max(params.number(QStringLiteral("scaleRowPct"), 10),
                        params.number(QStringLiteral("scaleColPct"), 10));
    }
    if (dPct > 0) {
        aug.dScaleMin = std::max(s_dMinAiScale, 1 - dPct / 100);
        aug.dScaleMax = 1 + dPct / 100;
        aug.dScaleStep = s_dAiScaleStep;
    }
    return aug;
}

// 20261127 ZJH AI 认出来的一处
struct Candidate {
    double dX = 0, dY = 0;  // 20261127 ZJH 中心（原图坐标）
    double dScore = 0;      // 20261127 ZJH 相似度
    double dAngleDeg = 0;   // 20261127 ZJH 最像的那个模板转了多少度
    double dScale = 1;      // 20261127 ZJH 最像的那个模板放了多大
};

// 20261127 ZJH 采用的一件
struct Piece {
    Pose2D pose;          // 20261127 ZJH 定位点位姿
    double dAiScore = 0;  // 20261127 ZJH AI 相似度
    double dScore = 0;    // 20261127 ZJH 轮廓分数（没精定位时是 AI 相似度）
    bool bFine = false;   // 20261127 ZJH 轮廓精定位成了
    double dWidth = 0;    // 20261127 ZJH 件多宽、多高
    double dHeight = 0;
    QPointF ptCenter;  // 20261127 ZJH 件的中心（去重用）
    ToolResult shape;  // 20261127 ZJH 精定位成了时轮廓匹配的结果（图形、灰度相似度、几何结果）
};

// 20261127 ZJH 训练框写成对象 {x, y, w, h, a}
JsonNode boxNode(const Box& box) {
    return JsonNode::object({{QStringLiteral("x"), JsonNode::number(box.dX)},
                             {QStringLiteral("y"), JsonNode::number(box.dY)},
                             {QStringLiteral("w"), JsonNode::number(box.dW)},
                             {QStringLiteral("h"), JsonNode::number(box.dH)},
                             {QStringLiteral("a"), JsonNode::number(box.dAngleDeg)}});
}

// 20261127 ZJH 一个值写成对象 {x, y, w, h, a}
JsonNode rectNode(double dX, double dY, double dW, double dH) {
    return JsonNode::object({{QStringLiteral("x"), JsonNode::number(dX)},
                             {QStringLiteral("y"), JsonNode::number(dY)},
                             {QStringLiteral("w"), JsonNode::number(dW)},
                             {QStringLiteral("h"), JsonNode::number(dH)},
                             {QStringLiteral("a"), JsonNode::number(0)}});
}

// 20261127 ZJH 结果里某一项的值；没有或没算出来返回空
std::optional<double> itemOf(const ToolResult& result, const QString& strKey) {
    for (const ItemValue& item : result.listItems) {
        if (item.strKey == strKey && item.bValid) {
            return item.dValue;
        }
    }
    return std::nullopt;
}

}  // namespace

// ================================================================ AI 模型

struct AiMatchTool::Impl {
    HTuple htModel;          // 20261127 ZJH Deep Counting 模型句柄
    bool bCreated = false;   // 20261127 ZJH 句柄有效
    bool bPrepared = false;  // 20261127 ZJH 模板备好了
    QString strDevice;       // 20261127 ZJH 现在设的「设备」
    QString strDeviceText;   // 20261127 ZJH 实际用的设备
    bool bGpu = false;       // 20261127 ZJH 用的是 GPU
    QByteArray baTemplate;   // 20261127 ZJH 备着的模板字节（隐式共享，比一下就知道变没变）
    Augment augment;         // 20261127 ZJH 备着的角度、大小
    Hlong nTemplateW = 0;    // 20261127 ZJH 模板宽
    Hlong nTemplateH = 0;    // 20261127 ZJH 模板高
    int nPrepares = 0;       // 20261127 ZJH 备过几次
    // 20261127 ZJH 量出来的：范围每大一倍（训练框的面积）多少毫秒，取量到过的最小的；0 = 还没量过。
    // 评审改：原来取新旧各半，机器卡一下量大了、估出来超过整拍预算就不再去找，也就再没机会量回来，以后每拍都报超时
    double dMsPerRatio = 0;
    bool bWarm = false;     // 20261127 ZJH 备好模板后找过一次了（头一次带着建网络的时间，不拿来估）
    double dLastRatio = 0;  // 20261127 ZJH 上一次的范围是训练框的多少倍

    // 20261127 ZJH 估一次要多少毫秒
    double estimateMs(double dRatio) const {
        return dRatio * (dMsPerRatio > 0 ? dMsPerRatio : (bGpu ? s_dGpuMsPerRatio : s_dCpuMsPerRatio));
    }

    // 20261127 ZJH 确保模型建好、设备对、模板按现在的角度和大小备好；没变不重备
    // 参数: baTpl - 模板字节; aug - 角度、大小; strDeviceWant - auto / gpu / cpu; strErr - 失败原因
    bool ensure(const QByteArray& baTpl, const Augment& aug, const QString& strDeviceWant, QString& strErr) {
        try {
            if (!bCreated) {
                try {
                    CreateDeepCountingModel(HTuple(), HTuple(), &htModel);
                } catch (const HException& ex) {
                    // 20261127 ZJH 它要 HALCON 自带的 pretrained_dl_classifier_resnet50.hdl 和深度学习授权
                    strErr = QStringLiteral(
                                 "AI 模型建不了（%1）：本机 HALCON 的 dl 目录里要有 "
                                 "pretrained_dl_classifier_resnet50.hdl，还要有深度学习授权")
                                 .arg(halconText(ex));
                    return false;
                }
                bCreated = true;
                bPrepared = false;
                strDevice.clear();
            }
            if (strDeviceWant != strDevice) {
                HTuple htDevice, htName;
                bool bPicked = false;
                if (!dlPickRuntimeDevice(strDeviceWant, htDevice, bPicked, strErr)) {
                    return false;
                }
                SetDeepCountingModelParam(htModel, "device", htDevice);
                GetDlDeviceParam(htDevice, HTuple("name"), &htName);
                bGpu = bPicked;
                strDeviceText =
                    (bGpu ? QStringLiteral("GPU：") : QStringLiteral("CPU：")) + QString::fromUtf8(htName.S().Text());
                strDevice = strDeviceWant;
                bPrepared = false;  // 20261127 ZJH 换了设备要重备模板
                dMsPerRatio = 0;    // 20261127 ZJH 耗时也得重量
            }
            if (bPrepared && baTpl == baTemplate && aug == augment) {
                return true;
            }
            // 20261127 ZJH 模板：训练框连四周一圈的图，定义域是训练框那一块
            const HSerializedItem hoItem(const_cast<char*>(baTpl.constData()), baTpl.size(), "true");
            HObject hoStored;
            DeserializeObject(&hoStored, hoItem);
            const HImage hoTemplate(hoStored);
            Hlong nR1 = 0, nC1 = 0, nR2 = 0, nC2 = 0;
            hoTemplate.GetDomain().SmallestRectangle1(&nR1, &nC1, &nR2, &nC2);
            nTemplateW = nC2 - nC1 + 1;
            nTemplateH = nR2 - nR1 + 1;
            // 20261127 ZJH 先把起点放到最小（−360°）再设（HALCON 要求起点不大于终点：直接设新的起点可能比旧的终点大，
            // 先设新的终点又可能比旧的起点小）
            SetDeepCountingModelParam(htModel, "angle_start", -2 * std::numbers::pi);
            SetDeepCountingModelParam(htModel, "angle_end", aug.dAngleEnd * s_dDegToRad);
            SetDeepCountingModelParam(htModel, "angle_start", aug.dAngleStart * s_dDegToRad);
            SetDeepCountingModelParam(htModel, "angle_step", s_dAngleStep * s_dDegToRad);
            // 20261127 ZJH 大小同理：先把下限放到不大于旧上限的地方；大小不变时步长不设（HALCON 不收）
            SetDeepCountingModelParam(htModel, "scale_min", std::min(aug.dScaleMin, 0.4));
            SetDeepCountingModelParam(htModel, "scale_max", aug.dScaleMax);
            SetDeepCountingModelParam(htModel, "scale_min", aug.dScaleMin);
            if (aug.dScaleMax > aug.dScaleMin) {
                SetDeepCountingModelParam(htModel, "scale_step", aug.dScaleStep);
            }
            QElapsedTimer timer;
            timer.start();
            PrepareDeepCountingModel(hoTemplate, htModel);
            qCInfo(lcAi).noquote() << QStringLiteral(
                                          "AI 匹配：备模板 %1 × %2（角度 %3° ~ %4°，大小 %5 ~ %6 倍），%7，用了 %8 ms")
                                          .arg(nTemplateW)
                                          .arg(nTemplateH)
                                          .arg(aug.dAngleStart, 0, 'f', 0)
                                          .arg(aug.dAngleEnd, 0, 'f', 0)
                                          .arg(aug.dScaleMin, 0, 'f', 2)
                                          .arg(aug.dScaleMax, 0, 'f', 2)
                                          .arg(strDeviceText)
                                          .arg(timer.elapsed());
            baTemplate = baTpl;
            augment = aug;
            bPrepared = true;
            bWarm = false;    // 20261127 ZJH 模板换了，下一次找又是头一次
            dMsPerRatio = 0;  // 20261127 ZJH 模板的个数变了，每一倍的耗时也变了，重量
            ++nPrepares;
            return true;
        } catch (const HException& ex) {
            bPrepared = false;
            strErr = QStringLiteral("AI 模板备不了（%1）").arg(halconText(ex));
            return false;
        }
    }

    // 20261127 ZJH 在一块图上找：出各处的中心（这块图里的坐标）、相似度、模板的角度和大小，按相似度从高到低
    // 参数: hoSearch - 要找的那一块图; dMinScore - 相似度门槛; listOut - 认出来的; strErr - 失败原因
    bool find(const HImage& hoSearch, double dMinScore, QList<Candidate>& listOut, QString& strErr) {
        try {
            SetDeepCountingModelParam(htModel, "min_score", std::clamp(dMinScore, 0.01, 1.0));
            Hlong nW = 0, nH = 0;
            hoSearch.GetImageSize(&nW, &nH);
            const double dRatio = static_cast<double>(nW) * nH / std::max<double>(1, nTemplateW * nTemplateH);
            QElapsedTimer timer;
            timer.start();
            HTuple htCount, htResult;
            ApplyDeepCountingModel(hoSearch, htModel, &htCount, &htResult);
            const double dMs = timer.nsecsElapsed() / 1e6;
            // 20261127 ZJH 记下每一倍多少毫秒（下一次拿它估时间）：头一次带着建网络的时间不记，往后只往小里记
            if (bWarm) {
                dMsPerRatio = dMsPerRatio > 0 ? std::min(dMsPerRatio, dMs / dRatio) : dMs / dRatio;
            }
            bWarm = true;
            dLastRatio = dRatio;
            HTuple htRows, htCols, htScores, htAngles, htScales;
            GetDictTuple(htResult[0], "row", &htRows);
            GetDictTuple(htResult[0], "column", &htCols);
            GetDictTuple(htResult[0], "score", &htScores);
            GetDictTuple(htResult[0], "angle", &htAngles);
            GetDictTuple(htResult[0], "scale", &htScales);
            listOut.clear();
            for (Hlong i = 0; i < htRows.Length(); ++i) {
                listOut.append({htCols[i].D(), htRows[i].D(), htScores[i].D(), htAngles[i].D() / s_dDegToRad,
                                htScales.Length() > i ? htScales[i].D() : 1.0});
            }
            std::sort(listOut.begin(), listOut.end(),
                      [](const Candidate& a, const Candidate& b) { return a.dScore > b.dScore; });
            return true;
        } catch (const HException& ex) {
            strErr = QStringLiteral("AI 找件失败（%1）").arg(halconText(ex));
            return false;
        }
    }
};

// ================================================================ 工具

AiMatchTool::AiMatchTool() : m_pImpl(std::make_unique<Impl>()) {}
AiMatchTool::~AiMatchTool() = default;

QString AiMatchTool::deviceText() const {
    return m_pImpl->strDeviceText;
}
int AiMatchTool::prepareCount() const {
    return m_pImpl->nPrepares;
}
double AiMatchTool::lastRatio() const {
    return m_pImpl->dLastRatio;
}

// 20261127 ZJH 参数声明：轮廓匹配的全部（去掉多模板），前面加 AI 的四项
QList<ParamDecl> AiMatchTool::params() const {
    QList<ParamDecl> listDecls = ShapeTool::params();
    // 20261127 ZJH 不支持多模板：这一项不出（没有它就按“一个”走）
    listDecls.removeIf([](const ParamDecl& decl) { return decl.strKey == QStringLiteral("modelCount"); });
    const auto choice = [](const QString& strKey, const QString& strLabel, const QString& strTip, const QString& strDef,
                           const QStringList& listOptions, const QStringList& listLabels) {
        ParamDecl decl;
        decl.strKey = strKey;
        decl.strLabel = strLabel;
        decl.strTip = strTip;
        decl.eKind = ParamKind::Choice;
        decl.def = JsonNode::string(strDef);
        decl.listOptions = listOptions;
        decl.listOptionLabels = listLabels;
        return decl;
    };
    ParamDecl aiScore;
    aiScore.strKey = QStringLiteral("aiScore");
    aiScore.strLabel = QStringLiteral("AI 相似度门槛");
    aiScore.strTip = QStringLiteral(
        "AI 觉得像训练框里那个件的程度（0 ~ 1）低于它的不要；漏了件就调低，认了不该认的就调高。"
        "AI 只管认出大概在哪，位置和角度由下面的精定位定：做精定位时认多了不要紧（轮廓对不上的会被筛掉，"
        "只是多花几毫秒），不做精定位时要调高到 0.4 以上");
    aiScore.eKind = ParamKind::Number;
    aiScore.def = JsonNode::number(0.3);
    aiScore.dMin = 0.1;
    aiScore.dMax = 1.0;
    const QList<ParamDecl> listAi{
        aiScore,
        choice(
            QStringLiteral("aiFine"), QStringLiteral("精定位"),
            QStringLiteral("按轮廓（缺省）：在 AI 认出来的地方按轮廓匹配的找法精定位，位置、角度和轮廓匹配一样准；"
                           "不做：只用 AI 的大概位置（会差出十来个像素，角度按 30° 一档），件的样子变化大、轮廓对不上、"
                           "只要知道大概在哪或有几个时用"),
            QStringLiteral("shape"), {QStringLiteral("shape"), QStringLiteral("none")},
            {QStringLiteral("按轮廓"), QStringLiteral("不做")}),
        choice(QStringLiteral("aiOnFail"), QStringLiteral("精定位对不上时"),
               QStringLiteral("AI 认出来了、轮廓却对不上（件变形、反光、缺了一块）的那一件：这件不要（缺省）= 不报它；"
                              "用 AI 的大概位置 = 一件都没对上时照样报，位置只是大概的（图上画成要留意的颜色，"
                              "「分数」这一项没有值，判定里启用着就判不过）。只要有一件对上了，就只报对上的"),
               QStringLiteral("drop"), {QStringLiteral("drop"), QStringLiteral("coarse")},
               {QStringLiteral("这件不要"), QStringLiteral("用 AI 的大概位置")}),
        choice(
            QStringLiteral("device"), QStringLiteral("设备"),
            QStringLiteral("AI 用 GPU 还是 CPU 算；自动：有 NVIDIA 显卡用 GPU，没有用 CPU。没有显卡时 AI 这一步的耗时"
                           "差不多跟着搜索范围的大小走（范围是训练框的 300 倍大约 100 ms），画个搜索范围会快很多"),
            QStringLiteral("auto"), {QStringLiteral("auto"), QStringLiteral("gpu"), QStringLiteral("cpu")},
            {QStringLiteral("自动"), QStringLiteral("GPU"), QStringLiteral("CPU")})};
    // 20261127 ZJH 排在「靠什么认」前面（训练框、定位点、搜索范围、掩模后面）
    qsizetype nAt = 0;
    while (nAt < listDecls.size() && listDecls[nAt].strKey != QStringLiteral("method")) {
        ++nAt;
    }
    for (qsizetype i = 0; i < listAi.size(); ++i) {
        listDecls.insert(nAt + i, listAi[i]);
    }
    return listDecls;
}

// 20261127 ZJH 输出项：轮廓匹配的分数、灰度相似度、找到几个，加 AI 相似度、精定位成了几个（没有模板号）
QList<ItemDecl> AiMatchTool::items() const {
    return {{QStringLiteral("score"), QStringLiteral("分数"), QString()},
            {QStringLiteral("corr"), QStringLiteral("灰度相似度"), QString()},
            {QStringLiteral("count"), QStringLiteral("找到几个"), QString()},
            {QStringLiteral("aiScore"), QStringLiteral("AI 相似度"), QString()},
            {QStringLiteral("fineCount"), QStringLiteral("精定位成了几个"), QString()}};
}

// 20261127 ZJH 按钮：轮廓匹配的去掉多模板那几个
QList<ToolAction> AiMatchTool::actions() const {
    QList<ToolAction> listActions = ShapeTool::actions();
    listActions.removeIf([](const ToolAction& action) { return action.strKey.startsWith(QStringLiteral("model")); });
    return listActions;
}

// 20261127 ZJH 训练：轮廓匹配照常训练（精定位用），再把训练框里那一块存成 AI 的模板，最后在训练图上按运行时的找法跑一次
ToolResult AiMatchTool::train(const ToolContext& ctx, ParamSet& params) {
    // 20261127 ZJH 训练前的轮廓模板（看这一次有没有真的换成新的）
    const QByteArray baShapeBefore = params.models().value(QStringLiteral("shm"));
    const QByteArray baNccBefore = params.models().value(QStringLiteral("ncm"));
    ToolResult trained = ShapeTool::train(ctx, params);
    // 20261127 ZJH 轮廓没训练成：原样报
    if (!params.boolean(QStringLiteral("trained"))) {
        return trained;
    }
    // 20261127 ZJH 评审改：这一次没训练成、轮廓模板还是上一次的（换了张图、框里没有边）：AI 的模板也留着上一次的，
    // 不拿这张图上的换掉——换了就成了轮廓是旧件、AI 是新图，原来能用的工具反而坏了
    if (!trained.ok() && baShapeBefore == params.models().value(QStringLiteral("shm")) &&
        baNccBefore == params.models().value(QStringLiteral("ncm")) &&
        !params.models().value(s_strTemplateExt).isEmpty()) {
        return trained;
    }
    const ToolResult stored = guardedHalcon([&]() -> ToolResult {
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult result;
        if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
            return result;
        }
        // 20261127 ZJH 训练框（转了的取外接正框）夹在图里：AI 的模板；连四周各半个框的图一起裁出来存，定义域是框那一块
        const Box box = boxOf(params, QStringLiteral("box"));
        const Hlong nL = std::clamp<Hlong>(std::lround(box.dX - box.boundsW() / 2), 0, nWidth - 1);
        const Hlong nT = std::clamp<Hlong>(std::lround(box.dY - box.boundsH() / 2), 0, nHeight - 1);
        const Hlong nR = std::clamp<Hlong>(std::lround(box.dX + box.boundsW() / 2), nL, nWidth - 1);
        const Hlong nB = std::clamp<Hlong>(std::lround(box.dY + box.boundsH() / 2), nT, nHeight - 1);
        const Hlong nMarginX = std::lround(s_dContext * (nR - nL + 1));
        const Hlong nMarginY = std::lround(s_dContext * (nB - nT + 1));
        const Hlong nCropL = std::max<Hlong>(0, nL - nMarginX), nCropT = std::max<Hlong>(0, nT - nMarginY);
        const Hlong nCropR = std::min<Hlong>(nWidth - 1, nR + nMarginX);
        const Hlong nCropB = std::min<Hlong>(nHeight - 1, nB + nMarginY);
        HRegion hoBoxRegion;
        hoBoxRegion.GenRectangle1(static_cast<double>(nT - nCropT), static_cast<double>(nL - nCropL),
                                  static_cast<double>(nB - nCropT), static_cast<double>(nR - nCropL));
        const HImage hoTemplate = hoImage.CropRectangle1(nCropT, nCropL, nCropB, nCropR).ReduceDomain(hoBoxRegion);
        Hlong nSize = 0;
        const HSerializedItem hoItem = hoTemplate.SerializeObject();
        const void* pData = hoItem.GetSerializedItemPtr(&nSize);
        params.setModel(s_strTemplateExt, QByteArray(static_cast<const char*>(pData), static_cast<qsizetype>(nSize)));
        // 20261127 ZJH 记下模板是按哪个训练框裁的：以后框挪了没重新训练，运行时认得出来
        params.set(s_strTemplateBoxKey, boxNode(box));
        return result;
    });
    if (!stored.ok()) {
        params.set(QStringLiteral("trained"), JsonNode::boolean(false));
        return stored;
    }
    // 20261127 ZJH 模板建好了、训练图上按轮廓却找不回自己（比如最低分数设得太高）：模板留着，原因照轮廓匹配的报
    if (!trained.ok()) {
        return trained;
    }
    // 20261127 ZJH 训练图上按运行时的找法跑一次：AI 认不出来、范围太大太慢，训练完就说，不等到生产。
    // 评审改：用自己的时限（训练本身可能已经花了好几秒，拿训练的时限会平白报整拍超时）
    const Deadline deadlineCheck(s_nTrainCheckMs);
    const ToolContext ctxCheck{ctx.images,    ctx.pPose,       ctx.calib,    ctx.nPieceIndex,
                               deadlineCheck, ctx.listEarlier, ctx.nPlcBase, ctx.nShotNo};
    ToolResult check = run(ctxCheck, params);
    if (!check.ok()) {
        trained.strReason =
            QStringLiteral("注意：模板训练好了，可在训练图上按 AI 的找法没找到——%1%2")
                .arg(check.strReason,
                     trained.strReason.isEmpty() ? QString() : QStringLiteral("；") + trained.strReason);
        return trained;
    }
    check.strReason = trained.strReason;  // 20261127 ZJH 轮廓训练的提示照样带着
    return check;
}

// 20261127 ZJH 预热：建模型、备模板、按搜索范围那么大拿空图空跑一次
bool AiMatchTool::warmUp(const ParamSet& params, QString& strErr) {
    const QByteArray baTemplate = params.models().value(s_strTemplateExt);
    // 20261127 ZJH 还没训练：生产每拍都会失败，开始前就拦
    if (!params.boolean(QStringLiteral("trained")) || baTemplate.isEmpty()) {
        strErr = QStringLiteral("还没训练");
        return false;
    }
    const QString strDevice = params.text(QStringLiteral("device"), QStringLiteral("auto"));
    if (!dlDeviceKnown(strDevice)) {
        strErr = QStringLiteral("「设备」的值“%1”不认识").arg(strDevice);
        return false;
    }
    if (!m_pImpl->ensure(baTemplate, augmentOf(params), strDevice, strErr)) {
        return false;
    }
    try {
        // 20261127 ZJH 搜索范围那么大（全图找时是训练图那么大）的空图；太大的不空跑（运行时会明确报范围太大）
        const Box search = boxOf(params, QStringLiteral("search"));
        const bool bLimited = search.dW > 0 && search.dH > 0;
        const Hlong nW = std::max<Hlong>(m_pImpl->nTemplateW,
                                         std::lround(bLimited ? search.dW : params.number(QStringLiteral("imgW"))));
        const Hlong nH = std::max<Hlong>(m_pImpl->nTemplateH,
                                         std::lround(bLimited ? search.dH : params.number(QStringLiteral("imgH"))));
        const double dRatio =
            static_cast<double>(nW) * nH / std::max<double>(1, m_pImpl->nTemplateW * m_pImpl->nTemplateH);
        if (dRatio > s_dMaxRatio) {
            return true;
        }
        HObject hoBlank;
        GenImageConst(&hoBlank, "byte", nW, nH);
        QList<Candidate> listNone;
        return m_pImpl->find(HImage(hoBlank), 0.99, listNone, strErr);
    } catch (const HException& ex) {
        strErr = QStringLiteral("AI 匹配预热失败（%1）").arg(halconText(ex));
        return false;
    }
}

// 20261127 ZJH 运行：AI 在搜索范围里认出几处 → 每一处按轮廓匹配的找法在原地精定位 → 报位姿
ToolResult AiMatchTool::run(const ToolContext& ctx, const ParamSet& params) {
    // 20261127 ZJH 还没训练：轮廓匹配会说清原因（没训练、别的品种训的）
    if (!params.boolean(QStringLiteral("trained"))) {
        return ShapeTool::run(ctx, params);
    }
    const QByteArray baTemplate = params.models().value(s_strTemplateExt);
    if (baTemplate.isEmpty()) {
        return ToolResult::failure(tool_status::s_nNotTrained, QStringLiteral("AI 的模板没有了，要重新训练"));
    }
    // 20261127 ZJH 评审改：训练后训练框挪了、改了大小却没重新训练：AI 的模板还是旧框的，定位点偏移、件的大小却按新框算，
    // 位姿就错了（不做精定位时没有轮廓那一步替它查）。明确要求重新训练
    if (params.value(s_strTemplateBoxKey) &&
        !(boxOf(params, s_strTemplateBoxKey) == boxOf(params, QStringLiteral("box")))) {
        return ToolResult::failure(tool_status::s_nNotTrained, QStringLiteral("改了「训练框」，要重新训练"));
    }
    const QString strDevice = params.text(QStringLiteral("device"), QStringLiteral("auto"));
    // 20261127 ZJH AI 自己的三个选项值不认识：明确报（别的选项轮廓匹配那一步会查）
    for (const QString& strKey : {QStringLiteral("device"), QStringLiteral("aiFine"), QStringLiteral("aiOnFail")}) {
        for (const ParamDecl& decl : this->params()) {
            if (decl.strKey == strKey && !decl.listOptions.contains(params.text(strKey, decl.def.toString()))) {
                return ToolResult::failure(
                    tool_status::s_nCalcFailed,
                    QStringLiteral("「%1」的值“%2”不认识").arg(decl.strLabel, params.text(strKey)));
            }
        }
    }
    const bool bFineOn = params.text(QStringLiteral("aiFine"), QStringLiteral("shape")) == QStringLiteral("shape");
    const bool bCoarseOnFail =
        params.text(QStringLiteral("aiOnFail"), QStringLiteral("drop")) == QStringLiteral("coarse");
    const int nCount = std::clamp(static_cast<int>(params.number(QStringLiteral("count"), 1)), 1, 100);
    const double dAiScore = params.number(QStringLiteral("aiScore"), 0.3);
    QList<Candidate> listCandidates;
    Box box;                 // 20261127 ZJH 训练框
    QPointF ptOriginOffset;  // 20261127 ZJH 定位点相对训练框中心（训练图上）
    double dLocalHalf = 16;  // 20261127 ZJH 精定位时在 AI 那一处周围找多大一块（半边长）
    QRectF rcSearch;         // 20261127 ZJH 搜索范围（图像坐标）；空 = 全图
    // 20261127 ZJH ① AI 找
    const ToolResult coarse = guardedHalcon([&]() -> ToolResult {
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult result;
        // 20261127 ZJH 没图
        if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
            return result;
        }
        // 20261127 ZJH 图尺寸和训练时不一样
        const int nTrainW = static_cast<int>(params.number(QStringLiteral("imgW")));
        const int nTrainH = static_cast<int>(params.number(QStringLiteral("imgH")));
        if (nTrainW > 0 && (nTrainW != nWidth || nTrainH != nHeight)) {
            return ToolResult::failure(
                tool_status::s_nBadImage,
                QStringLiteral("图是 %1×%2，训练时是 %3×%4").arg(nWidth).arg(nHeight).arg(nTrainW).arg(nTrainH));
        }
        box = boxOf(params, QStringLiteral("box"));
        const JsonNode* pOrigin = params.value(QStringLiteral("origin"));
        const bool bHasOrigin = pOrigin && pOrigin->isObject() && pOrigin->find(QStringLiteral("x"));
        ptOriginOffset = bHasOrigin ? QPointF(numOf(pOrigin, "x") - box.dX, numOf(pOrigin, "y") - box.dY) : QPointF();
        QString strErr;
        if (!dlDeviceKnown(strDevice)) {
            return ToolResult::failure(tool_status::s_nCalcFailed,
                                       QStringLiteral("「设备」的值“%1”不认识").arg(strDevice));
        }
        if (ctx.fnProgress && !m_pImpl->bPrepared) {
            ctx.fnProgress(QStringLiteral("正在准备 AI 模板"));
        }
        if (!m_pImpl->ensure(baTemplate, augmentOf(params), strDevice, strErr)) {
            return ToolResult::failure(tool_status::s_nCalcFailed, strErr);
        }
        const Hlong nTplW = m_pImpl->nTemplateW, nTplH = m_pImpl->nTemplateH;
        dLocalHalf = std::max(16.0, 0.3 * std::max(nTplW, nTplH) * m_pImpl->augment.dScaleMax);
        // 20261127 ZJH 搜索范围：和轮廓匹配一样（跟随定位时按这一件的位姿放回图上，斜了取外接正框），夹在图里；没设 = 全图
        Hlong nL = 0, nT = 0, nR = nWidth - 1, nB = nHeight - 1;
        const Box search = boxOf(params, QStringLiteral("search"));
        if (search.dW > 0 && search.dH > 0) {
            const FrameRef frame = FrameRef::fromParam(params.text(QStringLiteral("frame")));
            if (frame.nLocatorId > 0 && !ctx.pPose) {
                return ToolResult::failure(tool_status::s_nNoLocator,
                                           QStringLiteral("前面的定位工具没找到，搜索范围没法跟随"));
            }
            const QRectF rcPlaced =
                followedRect(framePose(ctx, params), search.dX, search.dY, search.dW, search.dH, search.dAngleDeg);
            if (rcPlaced.right() <= 0 || rcPlaced.bottom() <= 0 || rcPlaced.left() >= nWidth - 1 ||
                rcPlaced.top() >= nHeight - 1) {
                return ToolResult::failure(tool_status::s_nOutOfImage, QStringLiteral("搜索范围整个在图外面"));
            }
            rcSearch = rcPlaced;
            // 20261127 ZJH 件的中心在搜索范围里才算（和轮廓匹配一样）：AI 要看到整个件，所以给它看的图四周各放出半个训练框，
            // 认出来的再按中心在不在范围里筛
            nL = std::clamp<Hlong>(std::lround(rcPlaced.left() - nTplW / 2.0), 0, nWidth - 1);
            nT = std::clamp<Hlong>(std::lround(rcPlaced.top() - nTplH / 2.0), 0, nHeight - 1);
            nR = std::clamp<Hlong>(std::lround(rcPlaced.right() + nTplW / 2.0), nL, nWidth - 1);
            nB = std::clamp<Hlong>(std::lround(rcPlaced.bottom() + nTplH / 2.0), nT, nHeight - 1);
        }
        // 20261127 ZJH 范围是训练框的多少倍大：太大明确报，不闷头算几十秒
        const double dRatio = static_cast<double>(nR - nL + 1) * (nB - nT + 1) / std::max<double>(1, nTplW * nTplH);
        const double dEstimateMs = m_pImpl->estimateMs(dRatio);
        const QString strAdvice = QStringLiteral(
            "画个搜索范围（〔绘制搜索区域〕）把范围缩小，或者把训练框框大一些；"
            "件很小、图很大时用轮廓匹配更合适");
        if (dRatio > s_dMaxRatio) {
            return ToolResult::failure(
                tool_status::s_nCalcFailed,
                QStringLiteral("AI 要找的范围是训练框的 %1 倍大，太大了（最多 %2 倍，估计要 %3 秒）：%4")
                    .arg(dRatio, 0, 'f', 0)
                    .arg(s_dMaxRatio, 0, 'f', 0)
                    .arg(dEstimateMs / 1000, 0, 'f', 1)
                    .arg(strAdvice));
        }
        // 20261127 ZJH 估下来这一拍剩的时间不够：先报超时（AI 那一步中途停不下来）
        if (ctx.deadline.expired() || dEstimateMs > static_cast<double>(ctx.deadline.remainingMs())) {
            return ToolResult::failure(
                tool_status::s_nTimeout,
                QStringLiteral("整拍超时：AI 要找的范围是训练框的 %1 倍大，估计要 %2 ms，这一拍只剩 %3 ms：%4")
                    .arg(dRatio, 0, 'f', 0)
                    .arg(dEstimateMs, 0, 'f', 0)
                    .arg(ctx.deadline.remainingMs())
                    .arg(strAdvice));
        }
        QElapsedTimer timer;
        timer.start();
        if (!m_pImpl->find(hoImage.CropRectangle1(nT, nL, nB, nR), dAiScore, listCandidates, strErr)) {
            return ToolResult::failure(tool_status::s_nCalcFailed, strErr);
        }
        qCDebug(lcAi) << "AI 匹配：范围是训练框的" << dRatio << "倍，AI 找了" << timer.elapsed() << "ms，认出"
                      << listCandidates.size() << "处";
        for (Candidate& candidate : listCandidates) {
            candidate.dX += static_cast<double>(nL);
            candidate.dY += static_cast<double>(nT);
        }
        // 20261127 ZJH 评审改：中心落在搜索范围外面（只在多给 AI 看的那一圈里）的不要
        if (!rcSearch.isNull()) {
            listCandidates.removeIf([&](const Candidate& candidate) {
                return !rcSearch.adjusted(-1, -1, 1, 1).contains(QPointF(candidate.dX, candidate.dY));
            });
        }
        if (listCandidates.isEmpty()) {
            return ToolResult::failure(
                tool_status::s_nNotFound,
                QStringLiteral("AI 没认出像训练框里那样的件（相似度门槛 %1）：把「AI 相似度门槛」调低；件会转的看看"
                               "「角度范围」（现在 ±%2°）、大小会变的把「大小会变吗」设成同比缩放；看看搜索范围")
                    .arg(dAiScore, 0, 'f', 2)
                    .arg(params.number(QStringLiteral("angleRange"), 15), 0, 'f', 0));
        }
        return result;
    });
    if (!coarse.ok()) {
        return coarse;
    }
    // 20261127 ZJH ② 每一处：按轮廓匹配的找法只在那一小块里找（搜索范围换成 AI 那一处周围）。
    // 精定位成了的、只有大概位置的分开放：有一件精定位成了，就只报精定位成了的（见下面）
    QList<Piece> listPieces;                              // 20261127 ZJH 精定位成了的（不做精定位时是全部）
    QList<Piece> listCoarse;                              // 20261127 ZJH 精定位没对上、只有 AI 大概位置的
    double dBestFailScore = 0;                            // 20261127 ZJH 精定位没成的里面 AI 相似度最高的（报错时说）
    int nFineFailed = 0;                                  // 20261127 ZJH 精定位没成的有几处
    int nTried = 0;                                       // 20261127 ZJH 试过精定位的有几处
    QString strFineReason;                                // 20261127 ZJH 头一处没成的原因
    const double dNear = 0.5 * std::min(box.dW, box.dH);  // 20261127 ZJH 隔不到半个训练框的算同一个件
    const auto nearAny = [&](const QList<Piece>& listOthers, const QPointF& pt) {
        return std::any_of(listOthers.begin(), listOthers.end(),
                           [&](const Piece& other) { return QLineF(other.ptCenter, pt).length() < dNear; });
    };
    for (const Candidate& candidate : listCandidates) {
        // 20261127 ZJH 够数了；或者 AI 认多了、轮廓老对不上：最多比「找几个」多试 s_nExtraTries 处
        if (listPieces.size() >= nCount || nTried >= nCount + s_nExtraTries) {
            break;
        }
        const QPointF ptCandidate(candidate.dX, candidate.dY);
        // 20261127 ZJH 和已经采用的挨得太近：是同一个件
        if (nearAny(listPieces, ptCandidate) || nearAny(listCoarse, ptCandidate)) {
            continue;
        }
        Piece piece;
        piece.dAiScore = candidate.dScore;
        piece.ptCenter = ptCandidate;
        piece.dWidth = box.dW * candidate.dScale;
        piece.dHeight = box.dH * candidate.dScale;
        // 20261127 ZJH AI 的大概位姿：定位点 = 中心 + 转过、放大过的偏移
        const Pose2D poseCenter{candidate.dX, candidate.dY, candidate.dAngleDeg};
        const QPointF ptCoarse = poseToImage(poseCenter, ptOriginOffset * candidate.dScale);
        piece.pose = Pose2D{ptCoarse.x(), ptCoarse.y(), candidate.dAngleDeg};
        piece.dScore = candidate.dScore;
        if (!bFineOn) {
            listPieces.append(std::move(piece));
            continue;
        }
        if (ctx.deadline.expired()) {
            return ToolResult::failure(tool_status::s_nTimeout, QStringLiteral("整拍超时"));
        }
        ++nTried;
        ParamSet local = params;
        local.set(QStringLiteral("frame"), JsonNode::string(QStringLiteral("image")));
        local.set(QStringLiteral("search"), rectNode(candidate.dX, candidate.dY, 2 * dLocalHalf, 2 * dLocalHalf));
        // 20261127 ZJH 评审改：「找几个」大于 1（一图多件也是）时，小块里也按“找多个”的门槛找（要 2 个、取头一个）：
        // 轮廓匹配“只找一个”时用的是另一套自动门槛（抬到训练图里别的同种件上面），拿它一处一处找，料盘上会漏件
        local.set(QStringLiteral("count"), JsonNode::number(nCount > 1 ? 2 : 1));
        ToolResult fine = ShapeTool::run(ctx, local);
        if (fine.ok() && fine.pose) {
            // 20261127 ZJH 评审改：两处 AI 候选可能精定位到同一个件上（长条的件、放大了的件），按定出来的位置再去一次重
            const Pose2D poseFine = *fine.pose;
            const QPointF ptFine(poseFine.dX, poseFine.dY);
            if (std::any_of(listPieces.begin(), listPieces.end(), [&](const Piece& other) {
                    return QLineF(QPointF(other.pose.dX, other.pose.dY), ptFine).length() < dNear;
                })) {
                continue;
            }
            piece.pose = poseFine;
            piece.bFine = true;
            piece.dScore = itemOf(fine, QStringLiteral("score")).value_or(0);
            // 20261127 ZJH 要了 2 个时只留头一个的图形和大小
            if (!fine.listFound.isEmpty()) {
                const FoundPiece found = fine.listFound.first();
                piece.dWidth = found.dWidth;
                piece.dHeight = found.dHeight;
                if (fine.listFound.size() > 1) {
                    fine.listGraphics = fine.listGraphics.mid(found.nFrom, found.nTo - found.nFrom);
                }
            }
            piece.shape = std::move(fine);
            listPieces.append(std::move(piece));
            continue;
        }
        // 20261127 ZJH 不是“没找到”（要重新训练、超时、算错了）：整个工具照它报，不当成这一处对不上
        if (fine.nStatus != tool_status::s_nNotFound && fine.nStatus != tool_status::s_nOutOfImage) {
            return fine;
        }
        ++nFineFailed;
        dBestFailScore = std::max(dBestFailScore, candidate.dScore);
        if (strFineReason.isEmpty()) {
            strFineReason = fine.strReason;
        }
        if (bCoarseOnFail && listCoarse.size() < nCount) {
            listCoarse.append(std::move(piece));
        }
    }
    // 20261127 ZJH 评审改：有一件精定位成了，就只报精定位成了的；一件都没对上、又选了用 AI 的大概位置，才报大概位置的。
    // 两种掺在一起报的话，一图多件逐件跑时每一件的「分数」有没有值是照头一件的算的（见 Executor），
    // 大概位置的件会被当成有分数的，失了“没有值、判不过”这道保护
    if (listPieces.isEmpty()) {
        listPieces = listCoarse;
    }
    if (listPieces.isEmpty()) {
        return ToolResult::failure(
            tool_status::s_nNotFound,
            QStringLiteral("AI 认出了 %1 处（最像的 %2），按轮廓精定位都没对上（%3）：件变形、反光时把「最低分数」调低"
                           "（要先去掉「自动调参」的勾），或者把「精定位对不上时」改成用 AI 的大概位置")
                .arg(nFineFailed)
                .arg(dBestFailScore, 0, 'f', 2)
                .arg(strFineReason));
    }
    // 20261127 ZJH ③ 出结果：精定位成了的排前面（按轮廓分数），只有大概位置的排后面（按 AI 相似度）
    std::stable_sort(listPieces.begin(), listPieces.end(),
                     [](const Piece& a, const Piece& b) { return a.bFine != b.bFine ? a.bFine : a.dScore > b.dScore; });
    ToolResult result;
    int nFine = 0;
    for (const Piece& piece : listPieces) {
        const qsizetype nFrom = result.listGraphics.size();
        if (piece.bFine) {
            ++nFine;
            result.listGraphics.append(piece.shape.listGraphics);
        } else {
            // 20261127 ZJH 只有大概位置：画件大概占的框和定位点十字，都是要留意的颜色（没精定位时是正常颜色）
            const double dRad = (box.dAngleDeg + piece.pose.dAngleDeg) * s_dDegToRad;
            const QPointF ptU(std::cos(dRad) * piece.dWidth / 2, -std::sin(dRad) * piece.dWidth / 2);
            const QPointF ptV(std::sin(dRad) * piece.dHeight / 2, std::cos(dRad) * piece.dHeight / 2);
            Graphic outline;
            outline.eKind = Graphic::Kind::Polyline;
            outline.bWarn = bFineOn;
            outline.listPoints = {piece.ptCenter - ptU - ptV, piece.ptCenter + ptU - ptV, piece.ptCenter + ptU + ptV,
                                  piece.ptCenter - ptU + ptV, piece.ptCenter - ptU - ptV};
            result.listGraphics.append(outline);
            Graphic cross;
            cross.eKind = Graphic::Kind::Cross;
            cross.pt1 = QPointF(piece.pose.dX, piece.pose.dY);
            cross.dRadius = 10;
            cross.bWarn = bFineOn;
            result.listGraphics.append(cross);
        }
        result.listFound.append(
            {piece.pose, piece.dScore, piece.dWidth, piece.dHeight, nFrom, result.listGraphics.size()});
    }
    const Piece& first = listPieces.first();
    result.pose = first.pose;
    result.geo = first.bFine ? first.shape.geo : ToolGeometry{};
    if (!result.geo.optPoint) {
        result.geo.optPoint = QPointF(first.pose.dX, first.pose.dY);
    }
    // 20261127 ZJH 分数：精定位成了 = 轮廓分数；没做精定位 = AI 相似度；该做却没对上、退回大概位置的那一件没有值
    // （判定里启用着就判不过，不让大概的位置悄悄当成准的用）
    const bool bScoreValid = first.bFine || !bFineOn;
    const std::optional<double> optCorr =
        first.bFine ? itemOf(first.shape, QStringLiteral("corr")) : std::optional<double>();
    result.listItems = {
        {QStringLiteral("score"), bScoreValid ? first.dScore : 0.0, bScoreValid, QStringLiteral("分数"), QString()},
        // 20261127 ZJH 以下缺省不判（判定表里打勾才判）
        {QStringLiteral("corr"), optCorr.value_or(0), optCorr.has_value(), QStringLiteral("灰度相似度"), QString(),
         false},
        {QStringLiteral("count"), static_cast<double>(listPieces.size()), true, QStringLiteral("找到几个"), QString(),
         false},
        {QStringLiteral("aiScore"), first.dAiScore, true, QStringLiteral("AI 相似度"), QString(), false},
        {QStringLiteral("fineCount"), static_cast<double>(nFine), true, QStringLiteral("精定位成了几个"), QString(),
         false},
    };
    return result;
}

}  // namespace gw
