// 20261129 ZJH 异常检测工具实现（docs/21）
#include "AnomalyTool.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

#include "AnomalyPost.h"
#include "DlModel.h"
#include "HalconGuard.h"
#include "HalconSupport.h"
#include "RegionSupport.h"
#include "gw/core/Region.h"

namespace gw {

using namespace HalconCpp;

namespace {

Q_LOGGING_CATEGORY(lcAnomaly, "gw.anomaly")

// 20261129 ZJH 模板文件的扩展名：和深度学习工具一样（manifest.json、权重原样）
const QString s_strManifestExt = QStringLiteral("dlmf");
const QString s_strWeightsExt = QStringLiteral("dlwt");
// 20261129 ZJH 好件底图（包里带了才有；docs/21 第 9 节）
const QString s_strNormalExt = QStringLiteral("dlnm");
// 20261129 ZJH 存框图的文件名前缀（每拍存的计数也只数这种文件）
const QString s_strCropPrefix = QStringLiteral("异常检测_");

// 20261129 ZJH 一个选项参数
ParamDecl choiceParam(const QString& strKey, const QString& strLabel, const QString& strTip, const QString& strDef,
                      const QStringList& listOptions, const QStringList& listLabels, bool bAdvanced = false) {
    ParamDecl decl;
    decl.strKey = strKey;
    decl.strLabel = strLabel;
    decl.strTip = strTip;
    decl.eKind = ParamKind::Choice;
    decl.def = JsonNode::string(strDef);
    decl.listOptions = listOptions;
    decl.listOptionLabels = listLabels;
    decl.bAdvanced = bAdvanced;
    return decl;
}

// 20261129 ZJH 一个数字参数
ParamDecl numberParam(const QString& strKey, const QString& strLabel, const QString& strTip, const QString& strUnit,
                      double dDef, double dMin, double dMax, bool bInteger, bool bAdvanced = false,
                      const QString& strShowWhen = QString()) {
    ParamDecl decl;
    decl.strKey = strKey;
    decl.strLabel = strLabel;
    decl.strTip = strTip;
    decl.strUnit = strUnit;
    decl.eKind = bInteger ? ParamKind::Integer : ParamKind::Number;
    decl.def = JsonNode::number(dDef);
    decl.dMin = dMin;
    decl.dMax = dMax;
    decl.bAdvanced = bAdvanced;
    decl.strShowWhen = strShowWhen;
    return decl;
}

// 20261129 ZJH 界面不出格子的参数（按钮写）
ParamDecl hiddenParam(const QString& strKey, const QString& strLabel, const QString& strTip) {
    ParamDecl decl;
    decl.strKey = strKey;
    decl.strLabel = strLabel;
    decl.strTip = strTip;
    decl.eKind = ParamKind::Geometry;
    decl.def = JsonNode::string(QString());
    return decl;
}

// 20261129 ZJH HALCON 异常的原文（报错句子里带上）
QString halconText(const HException& ex) {
    return QStringLiteral("HALCON #%1 %2").arg(ex.ErrorCode()).arg(QString::fromWCharArray(ex.ErrorMessage().TextW()));
}

// 20261129 ZJH 往 HALCON 传路径用宽字符（发布文件夹、存图目录名里有中文）
HString widePath(const QString& strPath) {
    return HString(reinterpret_cast<const wchar_t*>(strPath.utf16()));
}

// 20261129 ZJH 区域轮廓（图上画）：区域边界转成折线，最多 nMax 块
void appendOutlines(const HRegion& hoRegions, bool bOk, int nMax, QList<Graphic>& listGraphics) {
    const Hlong nCount = hoRegions.CountObj();
    for (Hlong i = 1; i <= std::min<Hlong>(nCount, nMax); ++i) {
        HTuple htR, htC;
        hoRegions.SelectObj(i).GenContourRegionXld("border").GetContourXld(&htR, &htC);
        Graphic outline;
        outline.eKind = Graphic::Kind::Polyline;
        outline.bOk = bOk;
        for (Hlong k = 0; k < htR.Length(); ++k) {
            outline.listPoints.append(QPointF(htC[k].D(), htR[k].D()));
        }
        if (!outline.listPoints.isEmpty()) {
            outline.listPoints.append(outline.listPoints.first());
            listGraphics.append(outline);
        }
    }
}

// 20261129 ZJH 读包：清单、权重都在、种类是异常检测、是 hdl；带好件底图时底图读得出（pNormal 给了时）
bool readPackage(const ParamSet& params, DlManifest& m, QJsonObject& objManifest, QByteArray& baWeights,
                 QString& strErr, AnomalyNormalMap* pNormal = nullptr) {
    const QByteArray baManifest = params.models().value(s_strManifestExt);
    baWeights = params.models().value(s_strWeightsExt);
    if (baManifest.isEmpty() || baWeights.isEmpty()) {
        strErr = QStringLiteral("还没导入模型包：按〔导入模型包〕选标注软件导出的异常检测包");
        return false;
    }
    if (!parseDlManifest(baManifest, m, strErr)) {
        return false;
    }
    if (m.strKind != QLatin1String("anomaly")) {
        strErr = QStringLiteral("这个模型包是%1的，异常检测只收异常检测的包（别的种类在「深度学习」工具里用）")
                     .arg(m.kindText());
        return false;
    }
    // 20261129 ZJH 异常检测的异常图要整张拿回来，只走 HALCON（标注软件的异常检测只导 hdl）
    if (m.strFormat != QLatin1String("hdl")) {
        strErr = QStringLiteral("异常检测的模型包要 hdl 格式（这个是 %1）：在标注软件里导出 hdl 包").arg(m.strFormat);
        return false;
    }
    objManifest = QJsonDocument::fromJson(baManifest).object();
    if (pNormal) {
        *pNormal = AnomalyNormalMap();
        if (m.bHasNormalMap) {
            const QByteArray baNormal = params.models().value(s_strNormalExt);
            if (baNormal.isEmpty()) {
                strErr = QStringLiteral("模型包说带好件底图，可品种里没有底图文件：按〔导入模型包〕重新导入");
                return false;
            }
            if (!AnomalyNormalMap::parse(objManifest.value(QStringLiteral("normal_map")).toObject(), baNormal, *pNormal,
                                         strErr)) {
                return false;
            }
        }
    }
    return true;
}

// 20261129 ZJH 区域按方向摆正的外接矩形（宽沿区域方向），和深度学习工具一样
void cropSize(const PlacedRegion& region, Hlong& nW, Hlong& nH) {
    const bool bRect = region.eKind == RegionKind::Rect;
    nW = std::max<Hlong>(1, std::lround(bRect ? region.dW : 2 * region.dROut));
    nH = std::max<Hlong>(1, std::lround(bRect ? region.dH : 2 * region.dROut));
}

// 20261129 ZJH 区域摆正裁出来；htToImage 回传裁剪图坐标 → 原图坐标
HImage cropRegion(const HImage& hoImage, const PlacedRegion& region, Hlong nCropW, Hlong nCropH, HTuple& htToImage) {
    HTuple htToCrop;
    VectorAngleToRigid(region.ptCenter.y(), region.ptCenter.x(), region.dAngleDeg * std::numbers::pi / 180.0,
                       (nCropH - 1) / 2.0, (nCropW - 1) / 2.0, 0, &htToCrop);
    HomMat2dInvert(htToCrop, &htToImage);
    HObject hoCrop;
    AffineTransImageSize(hoImage, &hoCrop, htToCrop, "constant", nCropW, nCropH);
    return HImage(hoCrop);
}

// 20261129 ZJH 存一张框图（PNG）到目录；失败一句中文
bool writeCrop(const HImage& hoCrop, const QString& strDir, QString& strErr) {
    if (!QDir().mkpath(strDir)) {
        strErr = QStringLiteral("存图给标注的目录“%1”建不了").arg(strDir);
        return false;
    }
    const QString strPath = QDir(strDir).filePath(
        s_strCropPrefix + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz")) +
        QStringLiteral(".png"));
    try {
        hoCrop.WriteImage(HString("png"), Hlong(0), widePath(strPath));
    } catch (const HException& ex) {
        strErr = QStringLiteral("框图写不进“%1”（%2）").arg(strDir, halconText(ex));
        return false;
    }
    return true;
}

}  // namespace

// ================================================================ 工具

// 20261129 ZJH 模型缓存 + 每拍存框图的计数 + 上次推理耗时
struct AnomalyTool::Impl : DlModelCache {
    QString strCollectDir;             // 20261129 ZJH 计数对应的目录（换了目录重数）
    int nCollected = -1;               // 20261129 ZJH 目录里已有几张框图；−1 = 还没数
    double dInferMs = 0;               // 20261129 ZJH 上一次推理耗时
    std::vector<float> vecLastMap;     // 20261129 ZJH 上一次的异常图（没扣底图）
    int nLastMapW = 0, nLastMapH = 0;  // 20261129 ZJH 它的尺寸
};

AnomalyTool::AnomalyTool() : m_pImpl(std::make_unique<Impl>()) {}
AnomalyTool::~AnomalyTool() = default;

QString AnomalyTool::deviceText() const {
    return m_pImpl->strDeviceText;
}

int AnomalyTool::loadCount() const {
    return m_pImpl->nLoads;
}

double AnomalyTool::lastInferMs() const {
    return m_pImpl->dInferMs;
}

const std::vector<float>& AnomalyTool::lastAnomalyMap(int& nW, int& nH) const {
    nW = m_pImpl->nLastMapW;
    nH = m_pImpl->nLastMapH;
    return m_pImpl->vecLastMap;
}

// 20261129 ZJH 参数声明
QList<ParamDecl> AnomalyTool::params() const {
    QList<ParamDecl> listDecls = regionParamDecls(320, 240, 160);
    ParamDecl labelDir;
    labelDir.strKey = QStringLiteral("labelDir");
    labelDir.strLabel = QStringLiteral("存图给标注的目录");
    labelDir.strTip = QStringLiteral(
        "〔存图给标注〕和「每拍存框图给标注」把摆正裁好的区域图存到这个目录，拿去标注软件里只用好件的图训练；"
        "空着按按钮时选");
    labelDir.eKind = ParamKind::Text;
    labelDir.def = JsonNode::string(QString());
    labelDir.bAdvanced = true;
    listDecls
        << choiceParam(QStringLiteral("device"), QStringLiteral("设备"),
                       QStringLiteral("用 GPU 还是 CPU 推理；自动：有 NVIDIA 显卡用 GPU，没有用 CPU"),
                       QStringLiteral("auto"), {QStringLiteral("auto"), QStringLiteral("gpu"), QStringLiteral("cpu")},
                       {QStringLiteral("自动"), QStringLiteral("GPU"), QStringLiteral("CPU")})
        << numberParam(
               QStringLiteral("scoreThreshold"), QStringLiteral("判异常的分数"),
               QStringLiteral("这张图的异常分数大于它判异常；0 = 用模型包里的（标注软件评估时定的那条线）。"
                              "分数的大小是模型自己的，换了模型要重新定；带好件底图的包，分数是比好件平时高出几个波动"),
               QString(), 0, 0, 1e6, false)
        << numberParam(QStringLiteral("segThreshold"), QStringLiteral("异常区域的分数"),
                       QStringLiteral("异常图上分数不小于它的地方算异常区域（画红框、算面积）；0 = 用模型包里的，"
                                      "包里没有就和「判异常的分数」一样"),
                       QString(), 0, 0, 1e6, false)
        << numberParam(QStringLiteral("segLowThreshold"), QStringLiteral("区域往外长到的分数"),
                       QStringLiteral("双阈值：先按「异常区域的分数」找出确定的异常点，再往外长到分数不小于它的地方，"
                                      "只连着异常点的才算（偏亮但没有异常点的一片不算）。缺陷轮廓更完整，面积下限更稳；"
                                      "要小于「异常区域的分数」。0 = 用模型包里的，包里没有就不往外长"),
                       QString(), 0, 0, 1e6, false, true)
        << numberParam(QStringLiteral("minArea"), QStringLiteral("每块面积下限"),
                       QStringLiteral("小于它的一块异常区域不算（当噪点丢掉），判异常时也不看它；0 = 用模型包里的"),
                       QStringLiteral("px²"), 0, 0, 1e9, false)
        << choiceParam(QStringLiteral("show"), QStringLiteral("图上画"),
                       QStringLiteral("热力图：异常分数高的地方从绿到红盖在图上，再画异常区域的红框；"
                                      "只画异常区域：只画红框"),
                       QStringLiteral("heat"), {QStringLiteral("heat"), QStringLiteral("outline")},
                       {QStringLiteral("热力图和异常区域"), QStringLiteral("只画异常区域")})
        << choiceParam(
               QStringLiteral("collect"), QStringLiteral("每拍存框图给标注"),
               QStringLiteral("攒训练图用：每跑一次把摆正裁好的区域图存到「存图给标注的目录」。都存：没导入"
                              "模型包也存（第一次训练前攒好件的图）；只存判好的：有了模型后补图。攒够了改回不存"),
               QStringLiteral("off"), {QStringLiteral("off"), QStringLiteral("all"), QStringLiteral("ok")},
               {QStringLiteral("不存"), QStringLiteral("都存"), QStringLiteral("只存判好的")}, true)
        << numberParam(QStringLiteral("collectMax"), QStringLiteral("最多存几张"),
                       QStringLiteral("目录里的框图到了这么多张就不再存（不报错），免得忘了关把盘写满"), QString(), 200,
                       1, 100000, true, true, QStringLiteral("collect=all|ok"))
        << labelDir << hiddenParam(QStringLiteral("kind"), QStringLiteral("种类"), QStringLiteral("模型包的种类"))
        << hiddenParam(QStringLiteral("package"), QStringLiteral("模型包"), QStringLiteral("导入的模型包名"))
        << hiddenParam(QStringLiteral("weightsHash"), QStringLiteral("权重哈希"),
                       QStringLiteral("导入时算的权重内容哈希（换了包才重载模型）"))
        << hiddenParam(QStringLiteral("packageDir"), QStringLiteral("模型包目录"),
                       QStringLiteral("〔导入模型包〕时选的目录"));
    return listDecls;
}

// 20261129 ZJH 输出项
QList<ItemDecl> AnomalyTool::items() const {
    return {{QStringLiteral("over"), QStringLiteral("是否异常"), QString()},
            {QStringLiteral("score"), QStringLiteral("异常分数"), QString()},
            {QStringLiteral("area"), QStringLiteral("异常区域面积"), QStringLiteral("px2")},
            {QStringLiteral("count"), QStringLiteral("异常块数"), QString()},
            {QStringLiteral("maxArea"), QStringLiteral("最大一块面积"), QStringLiteral("px2")}};
}

// 20261129 ZJH 跟随：区域中心和方向
FrameKeys AnomalyTool::frameKeys() const {
    return regionFrameKeys();
}

// 20261129 ZJH 按钮
QList<ToolAction> AnomalyTool::actions() const {
    return {{QStringLiteral("import"), QStringLiteral("导入模型包"),
             QStringLiteral("选标注软件导出的异常检测包目录（里面有 manifest.json 和 model.hdl），整包拷进这个品种；"
                            "种类不对的包不收，原来导入的照旧；可撤销")},
            {QStringLiteral("saveLabel"), QStringLiteral("存图给标注"),
             QStringLiteral("把钉住的这张图上摆正裁好的区域图存到「存图给标注的目录」，拿去标注软件里训练。"
                            "推理时喂给模型的就是这一块，区域定好了再攒图")}};
}

// 20261129 ZJH 按钮：导入模型包、存图给标注
ToolResult AnomalyTool::doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                                 const QList<QList<ToolRun>>&) {
    if (strKey == QStringLiteral("import")) {
        const QString strDir = params.text(QStringLiteral("packageDir"));
        if (strDir.isEmpty()) {
            return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("先选模型包的目录"));
        }
        QFile fileManifest(QDir(strDir).filePath(QStringLiteral("manifest.json")));
        if (!fileManifest.open(QIODevice::ReadOnly)) {
            return ToolResult::failure(tool_status::s_nCalcFailed,
                                       QStringLiteral("目录“%1”里没有 manifest.json，不是模型包").arg(strDir));
        }
        const QByteArray baManifest = fileManifest.readAll();
        DlManifest m;
        QString strErr;
        if (!parseDlManifest(baManifest, m, strErr)) {
            return ToolResult::failure(tool_status::s_nCalcFailed, strErr);
        }
        QFile fileWeights(QDir(strDir).filePath(m.strWeightFile));
        if (!fileWeights.open(QIODevice::ReadOnly)) {
            return ToolResult::failure(tool_status::s_nCalcFailed,
                                       QStringLiteral("模型包里没有权重文件“%1”").arg(m.strWeightFile));
        }
        // 20261129 ZJH 先在一份副本上查：种类、格式不对的包不留在品种里（原来导入的那个照旧能用）
        ParamSet trial = params;
        trial.setModel(s_strManifestExt, baManifest);
        trial.setModel(s_strWeightsExt, fileWeights.readAll());
        // 20261129 ZJH 好件底图：包里带了一起拷进来；没带时把原来那个包的底图清掉（空 = 删）
        QByteArray baNormal;
        if (m.bHasNormalMap) {
            QFile fileNormal(QDir(strDir).filePath(m.strNormalMapFile));
            if (!fileNormal.open(QIODevice::ReadOnly)) {
                return ToolResult::failure(tool_status::s_nCalcFailed,
                                           QStringLiteral("模型包里没有好件底图文件“%1”").arg(m.strNormalMapFile));
            }
            baNormal = fileNormal.readAll();
        }
        trial.setModel(s_strNormalExt, baNormal);
        DlManifest mCheck;
        QJsonObject objCheck;
        QByteArray baCheck;
        AnomalyNormalMap normalCheck;
        if (!readPackage(trial, mCheck, objCheck, baCheck, strErr, &normalCheck)) {
            return ToolResult::failure(tool_status::s_nCalcFailed, strErr);
        }
        trial.set(
            QStringLiteral("weightsHash"),
            JsonNode::string(QString::fromLatin1(QCryptographicHash::hash(baCheck, QCryptographicHash::Sha1).toHex())));
        trial.set(QStringLiteral("kind"), JsonNode::string(m.strKind));
        trial.set(QStringLiteral("package"),
                  JsonNode::string(m.strName.isEmpty() ? QFileInfo(strDir).fileName() : m.strName));
        trial.set(QStringLiteral("packageDir"), JsonNode::string(QString()));  // 20261129 ZJH 只这一次用，不记本机路径
        params = trial;
        return run(ctx, params);  // 20261129 ZJH 在钉图上跑一次给人看
    }
    if (strKey == QStringLiteral("saveLabel")) {
        return guardedHalcon([&]() -> ToolResult {
            HImage hoImage;
            int nWidth = 0, nHeight = 0;
            ToolResult result;
            if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
                return result;
            }
            const QString strDir = params.text(QStringLiteral("labelDir"));
            if (strDir.isEmpty()) {
                return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("先选「存图给标注的目录」"));
            }
            PlacedRegion region;
            HRegion hoRegion;
            if (!placeHalconRegion(ctx, params, nWidth, nHeight, region, hoRegion, result)) {
                return result;
            }
            Hlong nCropW = 0, nCropH = 0;
            cropSize(region, nCropW, nCropH);
            HTuple htToImage;
            const HImage hoCrop = cropRegion(hoImage, region, nCropW, nCropH, htToImage);
            QString strErr;
            if (!writeCrop(hoCrop, strDir, strErr)) {
                return ToolResult::failure(tool_status::s_nCalcFailed, strErr);
            }
            if (m_pImpl->nCollected >= 0 && m_pImpl->strCollectDir == strDir) {
                ++m_pImpl->nCollected;
            }
            result.listItems.append({QStringLiteral("saved"), 1, true, QStringLiteral("存了"), QString(), false});
            return result;
        });
    }
    return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("没有“%1”这个按钮").arg(strKey));
}

// 20261129 ZJH 预热：载模型并拿输入尺寸的空图空跑一次（GPU 第一次推理要建上下文，也放在这里做掉）
bool AnomalyTool::warmUp(const ParamSet& params, QString& strErr) {
    DlManifest m;
    QJsonObject objManifest;
    QByteArray baWeights;
    AnomalyNormalMap normal;
    if (!readPackage(params, m, objManifest, baWeights, strErr, &normal)) {
        return false;
    }
    // 20261129 ZJH 不分块时异常图就是模型输入那么大，底图对不上现在就能说（分块的要看区域，运行时查）
    if (!normal.isEmpty() && !m.bTiled && (normal.nWidth != m.nWidth || normal.nHeight != m.nHeight)) {
        strErr = QStringLiteral("模型包的好件底图 %1 × %2 和模型输入 %3 × %4 不一样大：在标注软件里重新导出")
                     .arg(normal.nWidth)
                     .arg(normal.nHeight)
                     .arg(m.nWidth)
                     .arg(m.nHeight);
        return false;
    }
    const QString strDevice = params.text(QStringLiteral("device"), QStringLiteral("auto"));
    if (!dlDeviceKnown(strDevice)) {
        strErr = QStringLiteral("「设备」的值“%1”不认识").arg(strDevice);
        return false;
    }
    QString strHash = params.text(QStringLiteral("weightsHash"));
    if (strHash.isEmpty()) {
        strHash = QString::fromLatin1(QCryptographicHash::hash(baWeights, QCryptographicHash::Sha1).toHex());
    }
    if (!m_pImpl->ensure(m, baWeights, strHash, strDevice, strErr)) {
        return false;
    }
    try {
        HObject hoChannel, hoInput;
        GenImageConst(&hoChannel, "real", m.nWidth, m.nHeight);
        hoChannel = HImage(hoChannel).AddImage(HImage(hoChannel), 0.0, m.dRangeMin);
        hoInput = hoChannel;
        if (m.nChannels == 3) {
            Compose3(hoChannel, hoChannel, hoChannel, &hoInput);
        }
        HTuple htSample, htResults;
        CreateDict(&htSample);
        SetDictObject(hoInput, htSample, "image");
        ApplyDlModel(m_pImpl->htModel, htSample, HTuple(), &htResults);
    } catch (const HException& ex) {
        strErr = QStringLiteral("模型空跑失败（%1）").arg(halconText(ex));
        return false;
    }
    return true;
}

// 20261129 ZJH 运行：区域摆正裁出来 →（每拍存框图）→ 预处理 → 推理 → 照标注软件的后处理判 → 区域、热力图映回原图
ToolResult AnomalyTool::run(const ToolContext& ctx, const ParamSet& params) {
    const QString strDevice = params.text(QStringLiteral("device"), QStringLiteral("auto"));
    if (!dlDeviceKnown(strDevice)) {
        return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("「设备」的值“%1”不认识").arg(strDevice));
    }
    const QString strCollect = params.text(QStringLiteral("collect"), QStringLiteral("off"));
    if (!QStringList{QStringLiteral("off"), QStringLiteral("all"), QStringLiteral("ok")}.contains(strCollect)) {
        return ToolResult::failure(tool_status::s_nCalcFailed,
                                   QStringLiteral("「每拍存框图给标注」的值“%1”不认识").arg(strCollect));
    }
    const QString strShow = params.text(QStringLiteral("show"), QStringLiteral("heat"));
    if (strShow != QLatin1String("heat") && strShow != QLatin1String("outline")) {
        return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("「图上画」的值“%1”不认识").arg(strShow));
    }
    const QString strLabelDir = params.text(QStringLiteral("labelDir"));
    if (strCollect != QLatin1String("off") && strLabelDir.isEmpty()) {
        return ToolResult::failure(tool_status::s_nCalcFailed,
                                   QStringLiteral("「每拍存框图给标注」开着：先选「存图给标注的目录」，或改回不存"));
    }
    return guardedHalcon([&]() -> ToolResult {
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult result;
        if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
            return result;
        }
        PlacedRegion region;
        HRegion hoRegion;
        if (!placeHalconRegion(ctx, params, nWidth, nHeight, region, hoRegion, result)) {
            return result;
        }
        Hlong nCropW = 0, nCropH = 0;
        cropSize(region, nCropW, nCropH);
        HTuple htToImage;
        const HImage hoCrop = cropRegion(hoImage, region, nCropW, nCropH, htToImage);
        // 20261129 ZJH 每拍存一张框图（只存判好的要等判完）；到了张数就不存
        const auto collect = [&](QString& strErr) {
            if (m_pImpl->strCollectDir != strLabelDir || m_pImpl->nCollected < 0) {
                m_pImpl->strCollectDir = strLabelDir;
                m_pImpl->nCollected = static_cast<int>(
                    QDir(strLabelDir).entryList({s_strCropPrefix + QStringLiteral("*.png")}, QDir::Files).size());
            }
            if (m_pImpl->nCollected >= static_cast<int>(params.number(QStringLiteral("collectMax"), 200))) {
                return true;
            }
            if (!writeCrop(hoCrop, strLabelDir, strErr)) {
                return false;
            }
            ++m_pImpl->nCollected;
            return true;
        };
        QString strErr;
        if (strCollect == QLatin1String("all") && !collect(strErr)) {
            return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("每拍存框图给标注：") + strErr);
        }
        DlManifest m;
        QJsonObject objManifest;
        QByteArray baWeights;
        AnomalyNormalMap normal;  // 20261129 ZJH 好件底图（包里没带时空）
        if (!readPackage(params, m, objManifest, baWeights, strErr, &normal)) {
            const bool bNotImported = params.models().value(s_strManifestExt).isEmpty();
            return ToolResult::failure(bNotImported ? tool_status::s_nNotTrained : tool_status::s_nCalcFailed, strErr);
        }
        // 20261129 ZJH 判异常的分数：填了用填的，没填用包里的；都没有说清（不能当 0 判）
        double dClsThreshold = params.number(QStringLiteral("scoreThreshold"), 0);
        if (dClsThreshold <= 0) {
            if (!m.bHasThreshold) {
                return ToolResult::failure(
                    tool_status::s_nCalcFailed,
                    QStringLiteral(
                        "模型包里没有判异常的分数（标注软件里没评估、没定线就导出了）：在「判异常的分数」里填一个"));
            }
            dClsThreshold = m.dThreshold;
        }
        AnomalyPostParams post =
            AnomalyPostParams::fromJson(objManifest.value(QStringLiteral("anomaly_post")).toObject(), dClsThreshold);
        // 20261129 ZJH 包里的后处理是缺省时，标注软件判的是模型给的 anomaly_score（不从异常图重算），观微同样。
        // 带好件底图时分数从扣过底图的异常图算（模型给的分数没扣过）
        const bool bModelScore = post.isDefault() && normal.isEmpty();
        QString strHash = params.text(QStringLiteral("weightsHash"));
        if (strHash.isEmpty()) {
            strHash = QString::fromLatin1(QCryptographicHash::hash(baWeights, QCryptographicHash::Sha1).toHex());
        }
        if (!m_pImpl->ensure(m, baWeights, strHash, strDevice, strErr)) {
            return ToolResult::failure(tool_status::s_nCalcFailed, strErr);
        }
        // 20261129 ZJH 模型种类：普通异常检测的分数是“均值 + 3σ”，和异常图像素不是一个尺子；GC-AD 的分数就是像素最大
        HTuple htType;
        GetDlModelParam(m_pImpl->htModel, "type", &htType);
        const bool bGcad = QString::fromUtf8(htType.S().Text()) == QLatin1String("gc_anomaly_detection");
        // 20261129 ZJH 异常区域的分数：填了用填的；包里有用包里的；都没有时 GC-AD 用判异常的分数（同一把尺子），
        // 普通异常检测不出区域（拿判异常的分数去切像素会把好件也切出一片）
        const double dSegParam = params.number(QStringLiteral("segThreshold"), 0);
        if (dSegParam > 0) {
            post.bHasSegThreshold = true;
            post.dSegThreshold = dSegParam;
        } else if (!post.bHasSegThreshold && (bGcad || !bModelScore)) {
            post.bHasSegThreshold = true;
            post.dSegThreshold = dClsThreshold;
        }
        // 20261129 ZJH 区域往外长到的分数（双阈值）：填了用填的，没填用包里的，都没有不往外长
        const double dSegLowParam = params.number(QStringLiteral("segLowThreshold"), 0);
        if (dSegLowParam > 0) {
            post.bHasSegLow = true;
            post.dSegLow = dSegLowParam;
        }
        // 20261129 ZJH 异常图多大：不分块 = 模型输入；分块（docs/21 第 4 节）= 区域图按包里的比例缩放后那么大
        const Hlong nMapW = m.bTiled ? dlScaledLength(static_cast<int>(nCropW), m.dTileScale) : m.nWidth;
        const Hlong nMapH = m.bTiled ? dlScaledLength(static_cast<int>(nCropH), m.dTileScale) : m.nHeight;
        const size_t nPix = static_cast<size_t>(nMapW) * nMapH;
        // 20261129 ZJH 异常图坐标 → 原图：按像素中心缩回裁剪图大小，再转回原图
        HTuple htBack;
        HomMat2dIdentity(&htBack);
        HomMat2dTranslate(htBack, 0.5, 0.5, &htBack);
        HomMat2dScale(htBack, static_cast<double>(nCropH) / nMapH, static_cast<double>(nCropW) / nMapW, 0, 0, &htBack);
        HomMat2dTranslate(htBack, -0.5, -0.5, &htBack);
        HomMat2dCompose(htToImage, htBack, &htBack);
        // 20261129 ZJH 区域不是整个矩形（圆、圆环，或涂了掩模）时：只看区域里的那些（映到异常图上）。
        // 推理前就把输入的域缩到这里，HALCON 给的 anomaly_score 也只算区域里的
        std::vector<unsigned char> vecMask;
        HRegion hoMapDomain;  // 20261129 ZJH 异常图上要看的地方；空对象 = 整张
        bool bMasked = false;
        if (region.eKind != RegionKind::Rect || !regionMaskOf(params).isEmpty()) {
            HTuple htToMap;
            HomMat2dInvert(htBack, &htToMap);
            HObject hoMapRegion, hoClipped;
            AffineTransRegion(hoRegion, &hoMapRegion, htToMap, "nearest_neighbor");
            ClipRegion(hoMapRegion, &hoClipped, 0, 0, nMapH - 1, nMapW - 1);
            hoMapDomain = HRegion(hoClipped);
            HTuple htRows, htBegins, htEnds;
            GetRegionRuns(hoClipped, &htRows, &htBegins, &htEnds);
            if (htRows.Length() == 0) {
                return ToolResult::failure(tool_status::s_nCalcFailed,
                                           QStringLiteral("区域涂掉的太多：模型要看的地方一个像素都不剩"));
            }
            bMasked = true;
            vecMask.assign(nPix, 0);
            for (Hlong k = 0; k < htRows.Length(); ++k) {
                const Hlong nRow = htRows[k].L();
                for (Hlong c = htBegins[k].L(); c <= htEnds[k].L(); ++c) {
                    vecMask[static_cast<size_t>(nRow) * nMapW + c] = 1;
                }
            }
        }
        // 20261129 ZJH 预处理（和深度学习工具、标注软件训练时一样）：通道对齐 → 拉伸到输入尺寸（分块时缩放到异常图
        // 那么大；缩小按邻域平均）→ 转 real → 缩放到值域
        HTuple htChannels;
        CountChannels(hoCrop, &htChannels);
        HObject hoAligned = hoCrop;
        if (m.nChannels == 3 && htChannels.I() == 1) {
            Compose3(hoCrop, hoCrop, hoCrop, &hoAligned);
        } else if (m.nChannels == 1 && htChannels.I() == 3) {
            Rgb1ToGray(hoCrop, &hoAligned);
        }
        HObject hoZoom, hoReal, hoInput;
        ZoomImageSize(hoAligned, &hoZoom, nMapW, nMapH, "constant");
        // 20261129 ZJH 分块时比一块短的边在右 / 下补 0（灰度，和分割包一样，转值域前补）；补的那片不算分
        const Hlong nTile = m.bTiled ? m.nTileSize : 0;
        const Hlong nPadW = std::max(nMapW, nTile), nPadH = std::max(nMapH, nTile);
        if (nPadW != nMapW || nPadH != nMapH) {
            HObject hoPad;
            ChangeFormat(hoZoom, &hoPad, nPadW, nPadH);
            hoZoom = HImage(hoPad).FullDomain();
        }
        ConvertImageType(hoZoom, &hoReal, "real");
        ScaleImage(hoReal, &hoInput, (m.dRangeMax - m.dRangeMin) / 255.0, m.dRangeMin);
        // 20261129 ZJH 推理一次（整张或一块）：输入的域缩到 hoDomain（给了的话）；出异常图（real、整张取得到指针）和
        // 模型给的分数
        const auto infer = [&](const HObject& hoIn, const HRegion* pDomain, HImage& hoMapOut, double& dScoreOut,
                               QString& strInferErr) -> bool {
            HObject hoFed = hoIn;
            if (pDomain) {
                ReduceDomain(hoIn, *pDomain, &hoFed);
            }
            HTuple htSample, htResults;
            CreateDict(&htSample);
            SetDictObject(hoFed, htSample, "image");
            ApplyDlModel(m_pImpl->htModel, htSample, HTuple(), &htResults);
            if (htResults.Length() < 1) {
                strInferErr = QStringLiteral("推理没有结果");
                return false;
            }
            const HTuple htResult = htResults[0];
            HTuple htKeys;
            GetDictParam(htResult, "keys", HTuple(), &htKeys);
            bool bHasImage = false, bHasScore = false;
            for (Hlong i = 0; i < htKeys.Length(); ++i) {
                const QString strKeyName = QString::fromUtf8(htKeys[i].S().Text());
                bHasImage = bHasImage || strKeyName == QLatin1String("anomaly_image");
                bHasScore = bHasScore || strKeyName == QLatin1String("anomaly_score");
            }
            if (!bHasImage || !bHasScore) {
                strInferErr = QStringLiteral("推理结果里没有异常图或异常分数（这个包不是异常检测模型？）");
                return false;
            }
            HTuple htScore;
            GetDictTuple(htResult, "anomaly_score", &htScore);
            if (htScore.Length() < 1) {
                strInferErr = QStringLiteral("推理结果里的异常分数是空的");
                return false;
            }
            dScoreOut = htScore[0].D();
            HObject hoAnomalyObj;
            GetDictObject(&hoAnomalyObj, htResult, "anomaly_image");
            hoMapOut = HImage(hoAnomalyObj);
            HTuple htTypeName;
            GetImageType(hoMapOut, &htTypeName);
            if (QString::fromUtf8(htTypeName.S().Text()) != QLatin1String("real")) {
                hoMapOut = hoMapOut.ConvertImageType("real");
            }
            hoMapOut = hoMapOut.FullDomain();  // 20261129 ZJH 域外的像素不用（vecMask 管），取指针要整张
            Hlong nW = 0, nH = 0;
            hoMapOut.GetImageSize(&nW, &nH);
            if (nW != m.nWidth || nH != m.nHeight) {
                strInferErr = QStringLiteral("异常图 %1 × %2 和模型包写的输入 %3 × %4 不一样大")
                                  .arg(nW)
                                  .arg(nH)
                                  .arg(m.nWidth)
                                  .arg(m.nHeight);
                return false;
            }
            return true;
        };
        HImage hoMap;            // 20261129 ZJH 整张异常图（nMapW × nMapH）
        double dModelScore = 0;  // 20261129 ZJH 模型给的分数；分块时取各块最大
        QElapsedTimer timer;
        timer.start();
        if (!m.bTiled) {
            if (ctx.deadline.expired()) {
                return ToolResult::failure(tool_status::s_nTimeout, QStringLiteral("整拍超时（异常检测还没推理）"));
            }
            if (!infer(hoInput, bMasked ? &hoMapDomain : nullptr, hoMap, dModelScore, strErr)) {
                return ToolResult::failure(tool_status::s_nCalcFailed, strErr);
            }
        } else {
            // 20261129 ZJH 分块（切法和分割包一样：起点 0、S、2S…，放不下时最后一块贴齐边，比一块短的边补 0；每块只取
            // 自己那一段拼回）。每块的域 = 真实内容（补的边不算）∩ 要看的地方；一个像素都没有的块不推理。
            // 图分数取各块的模型分数里最大的（取平均会把一小块的高分稀释掉）
            const HObject& hoPadded = hoInput;
            HRegion hoContent;  // 20261129 ZJH 真实内容（补边之外）里要看的地方
            hoContent.GenRectangle1(0, 0, nMapH - 1, nMapW - 1);
            if (bMasked) {
                hoContent = hoContent.Intersection(hoMapDomain);
            }
            const DlTileAxis rows = dlTileAxis(static_cast<int>(nMapH), static_cast<int>(nTile), m.nTileOverlap);
            const DlTileAxis cols = dlTileAxis(static_cast<int>(nMapW), static_cast<int>(nTile), m.nTileOverlap);
            const qsizetype nTiles = rows.listStart.size() * cols.listStart.size();
            HObject hoParts;
            GenEmptyObj(&hoParts);
            HTuple htOffRows, htOffCols;
            bool bAnyTile = false;
            dModelScore = -std::numeric_limits<double>::infinity();
            for (qsizetype r = 0; r < rows.listStart.size(); ++r) {
                for (qsizetype c = 0; c < cols.listStart.size(); ++c) {
                    if (ctx.deadline.expired()) {
                        return ToolResult::failure(
                            tool_status::s_nTimeout,
                            QStringLiteral(
                                "整拍超时（异常检测分块要推理 %1 块，才跑到第 %2 块）：把区域画小，或把整拍超时调大")
                                .arg(nTiles)
                                .arg(r * cols.listStart.size() + c + 1));
                    }
                    const Hlong nR0 = rows.listStart[r], nC0 = cols.listStart[c];
                    const Hlong nKeepW = cols.listKeepLast[c] - cols.listKeepFirst[c] + 1;
                    const Hlong nKeepH = rows.listKeepLast[r] - rows.listKeepFirst[r] + 1;
                    // 20261129 ZJH 这一块的域（块坐标）
                    HRegion hoTileDomain = hoContent.ClipRegion(nR0, nC0, nR0 + nTile - 1, nC0 + nTile - 1);
                    hoTileDomain = hoTileDomain.MoveRegion(-nR0, -nC0);
                    const Hlong nArea = HTuple(hoTileDomain.Area()).L();
                    HImage hoPart;
                    if (nArea <= 0) {
                        // 20261129 ZJH 整块不看：分数 0（vecMask 也是 0）
                        hoPart.GenImageConst("real", nKeepW, nKeepH);
                    } else {
                        HObject hoTile;
                        CropPart(hoPadded, &hoTile, nR0, nC0, nTile, nTile);
                        const bool bWholeTile = nArea == nTile * nTile;
                        HImage hoTileMap;
                        double dTileScore = 0;
                        if (!infer(hoTile, bWholeTile ? nullptr : &hoTileDomain, hoTileMap, dTileScore, strErr)) {
                            return ToolResult::failure(tool_status::s_nCalcFailed, strErr);
                        }
                        if (!std::isfinite(dTileScore)) {
                            return ToolResult::failure(tool_status::s_nCalcFailed,
                                                       QStringLiteral("第 %1 块的异常分数不是数（模型输出坏了）")
                                                           .arg(r * cols.listStart.size() + c + 1));
                        }
                        dModelScore = std::max(dModelScore, dTileScore);
                        bAnyTile = true;
                        hoPart = hoTileMap.CropPart(rows.listKeepFirst[r] - nR0, cols.listKeepFirst[c] - nC0, nKeepW,
                                                    nKeepH);
                    }
                    ConcatObj(hoParts, hoPart, &hoParts);
                    htOffRows.Append(rows.listKeepFirst[r]);
                    htOffCols.Append(cols.listKeepFirst[c]);
                }
            }
            if (!bAnyTile) {
                return ToolResult::failure(tool_status::s_nCalcFailed,
                                           QStringLiteral("区域涂掉的太多：模型要看的地方一个像素都不剩"));
            }
            HObject hoStitched;
            const HTuple htWhole = HTuple::TupleGenConst(htOffRows.Length(), -1);
            TileImagesOffset(hoParts, &hoStitched, htOffRows, htOffCols, htWhole, htWhole, htWhole, htWhole, nMapW,
                             nMapH);
            hoMap = HImage(hoStitched);
        }
        m_pImpl->dInferMs = timer.nsecsElapsed() / 1e6;
        Hlong nGotW = 0, nGotH = 0;
        HString hsType;
        const float* pScores = static_cast<const float*>(hoMap.GetImagePointer1(&hsType, &nGotW, &nGotH));
        if (nGotW != nMapW || nGotH != nMapH) {
            return ToolResult::failure(tool_status::s_nCalcFailed,
                                       QStringLiteral("拼回的异常图 %1 × %2 和应有的 %3 × %4 不一样大")
                                           .arg(nGotW)
                                           .arg(nGotH)
                                           .arg(nMapW)
                                           .arg(nMapH));
        }
        // 20261129 ZJH 原样的异常图留一份（用例、以后观微自己学底图用）；带好件底图时换成 z 再后处理
        m_pImpl->vecLastMap.assign(pScores, pScores + nPix);
        m_pImpl->nLastMapW = static_cast<int>(nMapW);
        m_pImpl->nLastMapH = static_cast<int>(nMapH);
        std::vector<float> vecZ;
        if (!normal.isEmpty()) {
            if (!applyAnomalyNormalMap(pScores, static_cast<int>(nMapW), static_cast<int>(nMapH), normal, vecZ,
                                       strErr)) {
                return ToolResult::failure(tool_status::s_nCalcFailed, strErr);
            }
            pScores = vecZ.data();
        }
        post.bModelScore = bModelScore;
        post.dModelScore = dModelScore;
        // 20261129 ZJH 每块面积下限：填的是原图像素，换成异常图上的像素（异常图缩过）；没填用包里的
        const double dMinAreaParam = params.number(QStringLiteral("minArea"), 0);
        const double dPxPerMap = (static_cast<double>(nCropW) / nMapW) * (static_cast<double>(nCropH) / nMapH);
        if (dMinAreaParam > 0) {
            if (!post.bHasSegThreshold) {
                return ToolResult::failure(tool_status::s_nCalcFailed,
                                           QStringLiteral("填了「每块面积下限」也要填「异常区域的分数」（普通异常检测的"
                                                          "包里没有，不知道按哪条线切区域）"));
            }
            post.nMinArea = std::max(1, static_cast<int>(std::ceil(dMinAreaParam / dPxPerMap - 1e-9)));
        }
        AnomalyPostResult out;
        if (!postprocessAnomaly(pScores, static_cast<int>(nMapW), static_cast<int>(nMapH), vecMask, post, out,
                                strErr)) {
            return ToolResult::failure(tool_status::s_nCalcFailed, strErr);
        }
        // 20261129 ZJH 异常区域映回原图（限在区域里）
        HRegion hoAbnormal;
        hoAbnormal.GenEmptyRegion();
        if (!out.vecRegion.empty()) {
            std::vector<unsigned char> vecByte(nPix);
            for (size_t i = 0; i < nPix; ++i) {
                vecByte[i] = out.vecRegion[i] ? 255 : 0;
            }
            HImage hoRegionImage;
            hoRegionImage.GenImage1("byte", nMapW, nMapH, vecByte.data());
            HObject hoMapped;
            AffineTransRegion(hoRegionImage.Threshold(128, 255), &hoMapped, htBack, "nearest_neighbor");
            hoAbnormal = HRegion(hoMapped).Intersection(hoRegion).Connection();
        }
        // 20261129 ZJH 空区域也算一个对象（GenEmptyRegion、Connection 一块不剩都给一个空的）：只留有面积的块
        hoAbnormal = hoAbnormal.SelectShape("area", "and", 1, 1e30);
        double dTotal = 0, dMax = 0;
        const Hlong nBlocks = hoAbnormal.CountObj();
        if (nBlocks > 0) {
            HTuple htR, htC;
            const HTuple htAreas = hoAbnormal.AreaCenter(&htR, &htC);
            for (Hlong k = 0; k < htAreas.Length(); ++k) {
                dTotal += htAreas[k].D();
                dMax = std::max(dMax, htAreas[k].D());
            }
        }
        // 20261129 ZJH 是否异常缺省判 0 ~ 0：导入了包就能判，不用先到判定里定上下限
        result.listItems = {
            {QStringLiteral("over"), out.bNok ? 1.0 : 0.0, true, QStringLiteral("是否异常"), QString(), true, 0.0, 0.0,
             QStringLiteral("异常分数 %1，判异常的分数 %2").arg(out.dScore, 0, 'g', 5).arg(dClsThreshold, 0, 'g', 5)},
            {QStringLiteral("score"), out.dScore, true, QStringLiteral("异常分数"), QString(), false},
            {QStringLiteral("area"), dTotal, true, QStringLiteral("异常区域面积"), QStringLiteral("px2"), false},
            {QStringLiteral("count"), static_cast<double>(nBlocks), true, QStringLiteral("异常块数"), QString(), false},
            {QStringLiteral("maxArea"), dMax, true, QStringLiteral("最大一块面积"), QStringLiteral("px2"), false}};
        // 20261129 ZJH 热力图：区域分数 = 128，两倍及以上 = 255；不看的地方 0（透明）
        if (strShow == QLatin1String("heat")) {
            // 20261129 ZJH 参照线：有异常区域的分数用它；没有（普通异常检测、包里没设）用两倍判异常的分数
            // （这种模型好件的像素分数常比判异常的分数高，按 1 倍画好件也一片黄）
            double dRef = post.bHasSegThreshold ? post.dSegThreshold : 2.0 * dClsThreshold;
            if (!(dRef > 0)) {
                dRef = 1.0;
            }
            Graphic heat;
            heat.eKind = Graphic::Kind::Heatmap;
            heat.bOk = !out.bNok;
            heat.nHeatW = static_cast<int>(nMapW);
            heat.nHeatH = static_cast<int>(nMapH);
            heat.baHeat.resize(static_cast<qsizetype>(nPix));
            for (size_t i = 0; i < nPix; ++i) {
                const bool bIn = vecMask.empty() || vecMask[i];
                const double dV = bIn ? std::clamp(128.0 * pScores[i] / dRef, 0.0, 255.0) : 0.0;
                heat.baHeat[static_cast<qsizetype>(i)] = static_cast<char>(static_cast<unsigned char>(std::lround(dV)));
            }
            HTuple htRows, htCols;
            AffineTransPoint2d(htBack, HTuple(-0.5).Append(-0.5).Append(nMapH - 0.5),
                               HTuple(-0.5).Append(nMapW - 0.5).Append(-0.5), &htRows, &htCols);
            for (Hlong k = 0; k < 3; ++k) {
                heat.listPoints.append(QPointF(htCols[k].D(), htRows[k].D()));
            }
            result.listGraphics.append(heat);
        }
        appendOutlines(hoAbnormal, false, 100, result.listGraphics);
        Graphic text;
        text.eKind = Graphic::Kind::Text;
        text.pt1 = region.ptCenter;
        text.strText =
            QStringLiteral("异常分数 %1（大于 %2 判异常）").arg(out.dScore, 0, 'g', 4).arg(dClsThreshold, 0, 'g', 4);
        text.bOk = !out.bNok;
        result.listGraphics.append(text);
        // 20261129 ZJH 只存判好的：判完再存
        if (strCollect == QLatin1String("ok") && !out.bNok && !collect(strErr)) {
            return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("每拍存框图给标注：") + strErr);
        }
        qCDebug(lcAnomaly).noquote() << QStringLiteral("异常分数 %1，推理 %2 ms，%3")
                                            .arg(out.dScore)
                                            .arg(m_pImpl->dInferMs, 0, 'f', 1)
                                            .arg(m_pImpl->strDeviceText);
        return result;  // 20261129 ZJH 判不判异常由判定判（是否异常缺省判 0 ~ 0）
    });
}

}  // namespace gw
