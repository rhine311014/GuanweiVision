// 20261127 ZJH AI 找线实现
#include "AiLineTool.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

#include "DlModel.h"
#include "HalconGuard.h"
#include "HalconSupport.h"

namespace gw {

using namespace HalconCpp;

namespace {

constexpr double s_dDegToRad = std::numbers::pi / 180.0;  // 20261127 ZJH 度转弧度
constexpr int s_nMaxSamples = 400;                        // 20261127 ZJH 一把卡尺上最多在 AI 图上取这么多个点
constexpr int s_nMinInput = 64;                           // 20261127 ZJH 自带模型的输入每条边至少这么多像素
constexpr int s_nMaxMarks = 200;                          // 20261127 ZJH 边点不超过这么多时每个画一个小十字
// 20261127 ZJH 模板文件的扩展名和深度学习工具的一样（同一种模型包）
const QString s_strManifestExt = QStringLiteral("dlmf");  // 20261127 ZJH manifest.json
const QString s_strWeightsExt = QStringLiteral("dlwt");   // 20261127 ZJH 权重（hdl / onnx 原样）
// 20261127 ZJH HALCON 自带的边缘模型（在 HALCON 安装目录的 dl 里）
const QString s_strEdgeModel = QStringLiteral("pretrained_dl_edge_extractor.hdl");

// 20261127 ZJH 方向单位向量（y 向下时逆时针为正）
QPointF dirOf(double dAngleDeg) {
    return {std::cos(dAngleDeg * s_dDegToRad), -std::sin(dAngleDeg * s_dDegToRad)};
}
// 20261127 ZJH 方向的法向（向右转 90°）：沿线方向
QPointF normalOf(double dAngleDeg) {
    return {std::sin(dAngleDeg * s_dDegToRad), std::cos(dAngleDeg * s_dDegToRad)};
}

// 20261127 ZJH 一个数字参数声明
ParamDecl numberDecl(const QString& strKey, const QString& strLabel, const QString& strTip, const QString& strUnit,
                     double dDef, double dMin, double dMax, bool bInteger = false) {
    ParamDecl decl;
    decl.strKey = strKey;
    decl.strLabel = strLabel;
    decl.strTip = strTip;
    decl.strUnit = strUnit;
    decl.eKind = bInteger ? ParamKind::Integer : ParamKind::Number;
    decl.def = JsonNode::number(dDef);
    decl.dMin = dMin;
    decl.dMax = dMax;
    return decl;
}

// 20261127 ZJH 图上拖的几何参数（右栏不出格子）
ParamDecl geometryDecl(const QString& strKey, const QString& strLabel, const QString& strTip, double dDef) {
    ParamDecl decl = numberDecl(strKey, strLabel, strTip, QStringLiteral("px"), dDef, 0, 0);
    decl.eKind = ParamKind::Geometry;
    return decl;
}

// 20261127 ZJH 一个选项参数
ParamDecl choiceDecl(const QString& strKey, const QString& strLabel, const QString& strTip, const QString& strDef,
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
}

// 20261127 ZJH 界面不出格子的参数（按钮写）
ParamDecl hiddenDecl(const QString& strKey, const QString& strLabel, const QString& strTip) {
    ParamDecl decl;
    decl.strKey = strKey;
    decl.strLabel = strLabel;
    decl.strTip = strTip;
    decl.eKind = ParamKind::Geometry;
    decl.def = JsonNode::string(QString());
    return decl;
}

// 20261127 ZJH 放到「更多参数」里
ParamDecl advanced(ParamDecl decl) {
    decl.bAdvanced = true;
    return decl;
}

// 20261127 ZJH 只在另一个参数是某个值时显示
ParamDecl showWhen(ParamDecl decl, const QString& strWhen) {
    decl.strShowWhen = strWhen;
    return decl;
}

// 20261127 ZJH HALCON 异常的原文（报错句子里带上）
QString halconText(const HException& ex) {
    return QStringLiteral("HALCON #%1 %2").arg(ex.ErrorCode()).arg(QString::fromWCharArray(ex.ErrorMessage().TextW()));
}

// 20261127 ZJH 往上取到 16 的倍数（边缘模型的输入尺寸要能被 16 整除）
int roundUp16(double dValue) {
    return std::max(16, static_cast<int>(std::ceil(dValue / 16.0 - 1e-9)) * 16);
}

// 20261127 ZJH 「AI 看多细」折成喂给模型的像素数上限（推理耗时差不多和像素数成正比：本机 CPU 每万像素约 20 ms）
double pixelBudget(const QString& strSize) {
    if (strSize == QStringLiteral("fine")) {
        return 65536;
    }
    return strSize == QStringLiteral("normal") ? 32768 : 16384;
}

// 20261127 ZJH 框摆正裁出来的那一块：宽沿线方向、高沿卡尺方向（卡尺方向在裁出来的图里朝上）
struct BoxCrop {
    HImage hoCrop;      // 20261127 ZJH 裁出来的图（出图的部分补 0）
    HTuple htToCrop;    // 20261127 ZJH 原图坐标 → 裁剪图坐标
    Hlong nWidth = 0;   // 20261127 ZJH 裁剪图宽（= 线长）
    Hlong nHeight = 0;  // 20261127 ZJH 裁剪图高（= 两倍半长）
};

// 20261127 ZJH 把框摆正裁出来
// 参数: hoImage - 原图; pt - 框的中心和卡尺方向（图像坐标）; dHalfLen - 卡尺半长; dLength - 线长
BoxCrop cropBox(const HImage& hoImage, const PlacedPoint& pt, double dHalfLen, double dLength) {
    BoxCrop crop;
    crop.nWidth = std::max<Hlong>(16, std::lround(dLength));
    crop.nHeight = std::max<Hlong>(16, std::lround(2 * dHalfLen));
    // 20261127 ZJH 沿线方向 = 卡尺方向 − 90°；把它转成水平朝右，框中心挪到裁剪图中心
    VectorAngleToRigid(pt.dY, pt.dX, (pt.dAngleDeg - 90) * s_dDegToRad, (crop.nHeight - 1) / 2.0,
                       (crop.nWidth - 1) / 2.0, 0, &crop.htToCrop);
    // 20261127 ZJH 评审改：HALCON 变换图像时按“像素角点”的坐标算，实际做的是 平移(−0.5)·矩阵·平移(+0.5)，框转 90°、180° 时
    // 裁出来的图会比点的换算错开一个像素（模板比对里量出来过）。变换图像用的矩阵先反着补上，点的换算还用原来的
    HTuple htWarp;
    HomMat2dTranslateLocal(crop.htToCrop, -0.5, -0.5, &htWarp);
    HomMat2dTranslate(htWarp, 0.5, 0.5, &htWarp);
    HObject hoOut;
    AffineTransImageSize(hoImage, &hoOut, htWarp, "constant", crop.nWidth, crop.nHeight);
    crop.hoCrop = HImage(hoOut);
    return crop;
}

// 20261127 ZJH AI 出的边概率图（模型输出那么大的 real 图，每个像素 0 ~ 1）和原图坐标到它的变换
struct EdgeMap {
    HImage hoProb;           // 20261127 ZJH 边的概率
    HTuple htImageToModel;   // 20261127 ZJH 原图坐标 → 概率图坐标
    Hlong nWidth = 0;        // 20261127 ZJH 概率图宽
    Hlong nHeight = 0;       // 20261127 ZJH 概率图高
    double dPxPerModel = 1;  // 20261127 ZJH 概率图上一个像素合原图几个像素（沿卡尺方向）
};

// 20261127 ZJH 一把卡尺上 AI 认的一段边：概率连着高过门槛的一段
struct AiRun {
    double dFirst = 0;   // 20261127 ZJH 这一段从哪开始（沿卡尺从起点量，像素）
    double dLast = 0;    // 20261127 ZJH 到哪结束
    double dCenter = 0;  // 20261127 ZJH 重心（按超出门槛的概率加权）
    double dPeak = 0;    // 20261127 ZJH 这一段里最高的概率
};

// 20261127 ZJH 一把卡尺的概率曲线上连着高过门槛的各段
// 参数: vecProb - 概率（每隔 dStep 像素一个，从卡尺起点起）; dStep - 间隔; dMinConf - 门槛
QList<AiRun> runsOf(const std::vector<double>& vecProb, double dStep, double dMinConf) {
    QList<AiRun> listRuns;
    const int nCount = static_cast<int>(vecProb.size());
    for (int i = 0; i < nCount; ++i) {
        if (vecProb[i] < dMinConf) {
            continue;
        }
        AiRun run;
        run.dFirst = i * dStep;
        double dSumW = 0, dSumPos = 0;
        // 20261127 ZJH 往后走到掉下门槛为止
        for (; i < nCount && vecProb[i] >= dMinConf; ++i) {
            const double dW = vecProb[i] - dMinConf + 1e-6;  // 20261127 ZJH 权重：超出门槛多少（不让它是 0）
            dSumW += dW;
            dSumPos += dW * i * dStep;
            run.dLast = i * dStep;
            run.dPeak = std::max(run.dPeak, vecProb[i]);
        }
        run.dCenter = dSumPos / dSumW;
        listRuns.append(run);
    }
    return listRuns;
}

// 20261127 ZJH 读模型包（参数里存的清单和权重）；AI 找线只认“背景 + 边”两类的语义分割包、不分块
// 返回: 失败时填 strErr
bool readPackage(const ParamSet& params, DlManifest& m, QByteArray& baWeights, QString& strHash, QString& strErr) {
    const QByteArray baManifest = params.models().value(s_strManifestExt);
    baWeights = params.models().value(s_strWeightsExt);
    // 20261127 ZJH 还没导入
    if (baManifest.isEmpty() || baWeights.isEmpty()) {
        strErr = QStringLiteral(
            "「AI 模型」选的是模型包，可还没导入：按〔导入模型包〕选标注软件导出的目录，"
            "或者把「AI 模型」改回自带的");
        return false;
    }
    if (!parseDlManifest(baManifest, m, strErr)) {
        return false;
    }
    if (m.strKind != QLatin1String("segment") || m.listClasses.size() != 2 || m.bTiled) {
        strErr = QStringLiteral("AI 找线只认“背景 + 边”两类、不分块的语义分割包；这个包是%1、%2 类%3")
                     .arg(m.kindText())
                     .arg(m.listClasses.size())
                     .arg(m.bTiled ? QStringLiteral("、带大图分块") : QString());
        return false;
    }
    // 20261127 ZJH 权重哈希：导入时存的；没有就现算
    strHash = params.text(QStringLiteral("weightsHash"));
    if (strHash.isEmpty()) {
        strHash = QString::fromLatin1(QCryptographicHash::hash(baWeights, QCryptographicHash::Sha1).toHex());
    }
    return true;
}

}  // namespace

// ================================================================ 模型

struct AiLineTool::Impl : DlModelCache {
    int nLastW = 0;  // 20261127 ZJH 上一次喂给模型的宽
    int nLastH = 0;  // 20261127 ZJH 上一次喂给模型的高

    // 20261127 ZJH 在摆正裁好的框图上跑模型，出边的概率图
    // 参数: params - 工具参数; crop - 裁好的框图; mapOut - 概率图; strErr - 失败原因
    bool edgeMap(const ParamSet& params, const BoxCrop& crop, EdgeMap& mapOut, QString& strErr) {
        const QString strDevice = params.text(QStringLiteral("device"), QStringLiteral("auto"));
        const bool bPackage =
            params.text(QStringLiteral("model"), QStringLiteral("builtin")) == QStringLiteral("package");
        DlManifest m;
        Hlong nW = 0, nH = 0;
        int nChannels = 1;
        double dMin = 0, dMax = 0;
        if (bPackage) {
            QByteArray baWeights;
            QString strHash;
            if (!readPackage(params, m, baWeights, strHash, strErr) ||
                !ensure(m, baWeights, strHash, strDevice, strErr)) {
                return false;
            }
            // 20261127 ZJH 模型包：输入尺寸、通道、值域照清单（裁好的框图直接拉伸到输入尺寸，和训练时一样）
            nW = m.nWidth;
            nH = m.nHeight;
            nChannels = m.nChannels;
            dMin = m.dRangeMin;
            dMax = m.dRangeMax;
        } else {
            // 20261127 ZJH 自带模型：框图按「AI 看多细」缩小（不放大），每条边取到 16 的倍数
            const double dArea = static_cast<double>(crop.nWidth) * crop.nHeight;
            const double dScale = std::min(
                1.0, std::sqrt(pixelBudget(params.text(QStringLiteral("aiSize"), QStringLiteral("fast"))) / dArea));
            nW = roundUp16(std::max<double>(s_nMinInput, crop.nWidth * dScale));
            nH = roundUp16(std::max<double>(s_nMinInput, crop.nHeight * dScale));
            if (!ensureBuiltin(s_strEdgeModel, strDevice, static_cast<int>(nW), static_cast<int>(nH), strErr)) {
                return false;
            }
            dMin = dRangeMin;
            dMax = dRangeMax;
        }
        nLastW = static_cast<int>(nW);
        nLastH = static_cast<int>(nH);
        try {
            HObject hoSized = crop.hoCrop;
            if (nW != crop.nWidth || nH != crop.nHeight) {
                ZoomImageSize(crop.hoCrop, &hoSized, nW, nH, "constant");
            }
            const double dMul = (dMax - dMin) / 255.0;  // 20261127 ZJH 灰度 → 值域的倍数
            const size_t nPlane = static_cast<size_t>(nW) * nH;
            if (bPackage && m.strFormat == QLatin1String("onnx")) {
#ifdef GW_HAVE_ORT
                // 20261127 ZJH ONNX 包：摆成 NCHW float（灰度图复制到各通道），输出 [1, 2, 高, 宽] 的分数，两类做 softmax
                Hlong nPw = 0, nPh = 0;
                HString hsType;
                const uchar* pPix = static_cast<const uchar*>(HImage(hoSized).GetImagePointer1(&hsType, &nPw, &nPh));
                std::vector<float> vecInput(static_cast<size_t>(nChannels) * nPlane);
                for (int c = 0; c < nChannels; ++c) {
                    float* pDst = vecInput.data() + static_cast<size_t>(c) * nPlane;
                    for (Hlong y = 0; y < nH; ++y) {
                        for (Hlong x = 0; x < nW; ++x) {
                            pDst[y * nW + x] = static_cast<float>(pPix[y * nPw + x] * dMul + dMin);
                        }
                    }
                }
                std::vector<float> vecOut;
                std::vector<int64_t> vecShape;
                if (!pOrt || !pOrt->run(vecInput, {1, nChannels, nH, nW}, vecOut, vecShape, strErr)) {
                    strErr = strErr.isEmpty() ? QStringLiteral("ONNX 模型没载好") : strErr;
                    return false;
                }
                if (vecShape.size() != 4 || vecShape[1] != 2 || vecShape[2] != nH || vecShape[3] != nW) {
                    strErr = QStringLiteral("模型包的输出形状对不上清单（要 1 × 2 × %1 × %2）").arg(nH).arg(nW);
                    return false;
                }
                std::vector<float> vecProb(nPlane);
                for (size_t k = 0; k < nPlane; ++k) {
                    // 20261127 ZJH 两类的 softmax = 1 / (1 + e^(背景 − 边))
                    vecProb[k] = 1.0f / (1.0f + std::exp(vecOut[k] - vecOut[nPlane + k]));
                }
                mapOut.hoProb.GenImage1("real", nW, nH, vecProb.data());
#else
                strErr = QStringLiteral("这一版观微没带 ONNX Runtime，ONNX 模型包用不了：在标注软件里导出 hdl 包");
                return false;
#endif
            } else {
                // 20261127 ZJH HALCON 模型：转 real → 缩放到值域 → 推理
                HObject hoReal, hoInput;
                ConvertImageType(hoSized, &hoReal, "real");
                ScaleImage(hoReal, &hoInput, dMul, dMin);
                if (nChannels == 3) {
                    Compose3(hoInput, hoInput, hoInput, &hoInput);
                }
                HTuple htSample, htResults;
                CreateDict(&htSample);
                SetDictObject(hoInput, htSample, "image");
                ApplyDlModel(htModel, htSample, HTuple(), &htResults);
                if (htResults.Length() < 1) {
                    strErr = QStringLiteral("推理没有结果");
                    return false;
                }
                HObject hoSeg, hoConf;
                GetDictObject(&hoSeg, htResults[0], "segmentation_image");
                GetDictObject(&hoConf, htResults[0], "segmentation_confidence");
                // 20261127 ZJH 置信度是“赢的那一类”的：判成边的地方边的概率 = 置信度，判成背景的地方 = 1 − 置信度
                const double dEdgeId = static_cast<double>(idAt(1));
                const HRegion hoEdge = HImage(hoSeg).Threshold(dEdgeId, dEdgeId);
                const HImage hoNotEdge = HImage(hoConf).ScaleImage(-1.0, 1.0);
                mapOut.hoProb =
                    hoEdge.Area() > 0 ? HImage(hoConf).ReduceDomain(hoEdge).PaintGray(hoNotEdge) : hoNotEdge;
            }
        } catch (const HException& ex) {
            strErr = QStringLiteral("AI 推理失败（%1）").arg(halconText(ex));
            return false;
        }
        // 20261127 ZJH 原图 → 概率图：先到裁剪图，再按像素中心缩放到模型输出的大小
        HTuple htScale;
        HomMat2dIdentity(&htScale);
        HomMat2dTranslate(htScale, 0.5, 0.5, &htScale);
        HomMat2dScale(htScale, static_cast<double>(nH) / crop.nHeight, static_cast<double>(nW) / crop.nWidth, 0, 0,
                      &htScale);
        HomMat2dTranslate(htScale, -0.5, -0.5, &htScale);
        HomMat2dCompose(htScale, crop.htToCrop, &mapOut.htImageToModel);
        mapOut.nWidth = nW;
        mapOut.nHeight = nH;
        mapOut.dPxPerModel = static_cast<double>(crop.nHeight) / nH;
        return true;
    }
};

// ================================================================ 工具

AiLineTool::AiLineTool() : m_pImpl(std::make_unique<Impl>()) {}
AiLineTool::~AiLineTool() = default;

QString AiLineTool::deviceText() const {
    return m_pImpl->strDeviceText;
}
int AiLineTool::loadCount() const {
    return m_pImpl->nLoads;
}
int AiLineTool::lastInputWidth() const {
    return m_pImpl->nLastW;
}
int AiLineTool::lastInputHeight() const {
    return m_pImpl->nLastH;
}

// 20261127 ZJH 参数声明
QList<ParamDecl> AiLineTool::params() const {
    ParamDecl labelDir;
    labelDir.strKey = QStringLiteral("labelDir");
    labelDir.strLabel = QStringLiteral("存图给标注的目录");
    labelDir.strTip =
        QStringLiteral("〔存图给标注〕把摆正裁好的框图存到这个目录，拿去标注软件里标真边、再训练；空着按按钮时选");
    labelDir.eKind = ParamKind::Text;
    labelDir.def = JsonNode::string(QString());
    labelDir.bAdvanced = true;
    return {
        {QStringLiteral("frame"),
         QStringLiteral("跟随"),
         QStringLiteral("框跟着哪个定位工具走（自动定，不用改）"),
         QString(),
         ParamKind::Geometry,
         JsonNode::string(QStringLiteral("image")),
         0,
         0,
         {}},
        geometryDecl(QStringLiteral("x"), QStringLiteral("中心 X"), QStringLiteral("找线区域中心"), 450),
        geometryDecl(QStringLiteral("y"), QStringLiteral("中心 Y"), QStringLiteral("找线区域中心"), 290),
        numberDecl(QStringLiteral("angle"), QStringLiteral("角度"),
                   QStringLiteral("卡尺量的方向（与要找的线大致垂直）"), QStringLiteral("°"), 90, -180, 180),
        numberDecl(QStringLiteral("halfLen"), QStringLiteral("半长"),
                   QStringLiteral("每把卡尺沿量的方向的一半长度；也是 AI 看的那一块的半高。框越大 AI 越慢"),
                   QStringLiteral("px"), 40, 8, 5000),
        numberDecl(QStringLiteral("length"), QStringLiteral("线长"),
                   QStringLiteral("沿线方向排卡尺的总长；也是 AI 看的那一块的宽"), QStringLiteral("px"), 200, 16,
                   10000),
        choiceDecl(
            QStringLiteral("model"), QStringLiteral("AI 模型"),
            QStringLiteral("自带的：HALCON 自带的通用边缘模型，不用训练，认各种明暗的边，淡的边、噪声重的图也认；"
                           "模型包：标注软件里标过真边、训练出来的包，只认标过的那种边（旁边的划痕、纹理不认）。"
                           "按〔导入模型包〕后自动换成模型包"),
            QStringLiteral("builtin"), {QStringLiteral("builtin"), QStringLiteral("package")},
            {QStringLiteral("自带的"), QStringLiteral("模型包")}),
        choiceDecl(QStringLiteral("device"), QStringLiteral("设备"),
                   QStringLiteral("用 GPU 还是 CPU 推理；自动：有 NVIDIA 显卡用 GPU，没有用 CPU"),
                   QStringLiteral("auto"), {QStringLiteral("auto"), QStringLiteral("gpu"), QStringLiteral("cpu")},
                   {QStringLiteral("自动"), QStringLiteral("GPU"), QStringLiteral("CPU")}),
        showWhen(
            choiceDecl(
                QStringLiteral("aiSize"), QStringLiteral("AI 看多细"),
                QStringLiteral("框图缩到多大再给 AI 看（只缩小、不放大）：快 = 约 1.6 万像素，中 = 约 3.3 万，细 = 约 "
                               "6.6 万。越细越慢（没有显卡时耗时差不多跟着翻倍），边点的位置是在原图上取的，"
                               "不靠它定精度；框很长、边很细认不出来时再调细"),
                QStringLiteral("fast"), {QStringLiteral("fast"), QStringLiteral("normal"), QStringLiteral("fine")},
                {QStringLiteral("快"), QStringLiteral("中"), QStringLiteral("细")}),
            QStringLiteral("model=builtin")),
        numberDecl(QStringLiteral("minConf"), QStringLiteral("AI 置信度门槛"),
                   QStringLiteral(
                       "AI 认为是边的把握低于它的地方不算边（0.5 ~ 1）；认出了不该认的边就调高，该认的没认出来就调低"),
                   QString(), 0.7, 0.5, 0.999),
        numberDecl(QStringLiteral("aiTol"), QStringLiteral("离 AI 的边多远以内"),
                   QStringLiteral("原图上取到的边离 AI 认的边这么远以内才要；AI 图是缩小过的，位置有一两个像素的出入，"
                                  "别设太小"),
                   QStringLiteral("px"), 3, 0.5, 50),
        numberDecl(QStringLiteral("calipers"), QStringLiteral("卡尺数"), QStringLiteral("沿线放几把卡尺"), QString(),
                   20, 2, 200, true),
        numberDecl(QStringLiteral("width"), QStringLiteral("卡尺宽度"), QStringLiteral("每把卡尺的横向宽度"),
                   QStringLiteral("px"), 6, 1, 200),
        choiceDecl(QStringLiteral("polarity"), QStringLiteral("极性"),
                   QStringLiteral("沿卡尺方向边是由暗变亮还是由亮变暗；都行 = 不管"), QStringLiteral("any"),
                   {QStringLiteral("light"), QStringLiteral("dark"), QStringLiteral("any")},
                   {QStringLiteral("由暗变亮"), QStringLiteral("由亮变暗"), QStringLiteral("都行")}),
        numberDecl(QStringLiteral("threshold"), QStringLiteral("边强度"),
                   QStringLiteral("原图上灰度变化小于它的不算边；有 AI 把关，可以比找线设得低"), QString(), 10, 1, 255),
        numberDecl(QStringLiteral("sigma"), QStringLiteral("平滑"), QStringLiteral("找边前的平滑程度"),
                   QStringLiteral("px"), 1.0, 0.4, 25),
        choiceDecl(QStringLiteral("edgeSelect"), QStringLiteral("取哪条边"),
                   QStringLiteral("一把卡尺上 AI 认的边附近有好几条时取哪条：最强的、沿卡尺方向的第一条、最后一条"),
                   QStringLiteral("strongest"),
                   {QStringLiteral("strongest"), QStringLiteral("first"), QStringLiteral("last")},
                   {QStringLiteral("最强"), QStringLiteral("第一条"), QStringLiteral("最后一条")}),
        choiceDecl(
            QStringLiteral("fill"), QStringLiteral("原图取不到边时"),
            QStringLiteral("AI 认出了边、原图上那里却取不到够强的边（边太淡）时：用 AI 的位置 = 拿 AI 图上那条边的"
                           "中心当边点（位置比原图上取的粗，输出项「AI 补的点数」看补了几个）；这把不要 = "
                           "这把卡尺不出点"),
            QStringLiteral("ai"), {QStringLiteral("ai"), QStringLiteral("skip")},
            {QStringLiteral("用 AI 的位置"), QStringLiteral("这把不要")}),
        advanced(choiceDecl(
            QStringLiteral("fitMode"), QStringLiteral("剔除离群点"),
            QStringLiteral("拟合时怎么对待离得远的边点（毛刺、缺口）：稳健 = 剔除；较稳健 = 压低权重；不剔除 = 全算"),
            QStringLiteral("tukey"), {QStringLiteral("tukey"), QStringLiteral("huber"), QStringLiteral("none")},
            {QStringLiteral("稳健"), QStringLiteral("较稳健"), QStringLiteral("不剔除")})),
        advanced(numberDecl(QStringLiteral("minPoints"), QStringLiteral("最少边点"),
                            QStringLiteral("找到的边点少于它就算没找到；0 = 自动（卡尺数的一半，至少 2）"), QString(),
                            0, 0, 200, true)),
        labelDir,
        hiddenDecl(QStringLiteral("package"), QStringLiteral("模型包"), QStringLiteral("导入的模型包名")),
        hiddenDecl(QStringLiteral("kind"), QStringLiteral("种类"), QStringLiteral("模型包的种类")),
        hiddenDecl(QStringLiteral("weightsHash"), QStringLiteral("权重哈希"),
                   QStringLiteral("导入时算的权重内容哈希（换了包才重载模型）")),
        hiddenDecl(QStringLiteral("packageDir"), QStringLiteral("模型包目录"),
                   QStringLiteral("〔导入模型包〕时选的目录")),
    };
}

// 20261127 ZJH 输出项（前七项和找线的一样）
QList<ItemDecl> AiLineTool::items() const {
    return {{QStringLiteral("angle"), QStringLiteral("角度"), QStringLiteral("°")},
            {QStringLiteral("distance"), QStringLiteral("到定位点的距离"), QStringLiteral("px")},
            {QStringLiteral("straightness"), QStringLiteral("直线度"), QStringLiteral("px")},
            {QStringLiteral("rms"), QStringLiteral("拟合残差"), QStringLiteral("px")},
            {QStringLiteral("length"), QStringLiteral("长度"), QStringLiteral("px")},
            {QStringLiteral("points"), QStringLiteral("边点数"), QString()},
            {QStringLiteral("ratio"), QStringLiteral("取到点的比例"), QString()},
            {QStringLiteral("aiPoints"), QStringLiteral("AI 补的点数"), QString()},
            {QStringLiteral("confidence"), QStringLiteral("AI 置信度"), QString()}};
}

// 20261127 ZJH 按钮
QList<ToolAction> AiLineTool::actions() const {
    return {{QStringLiteral("import"), QStringLiteral("导入模型包"),
             QStringLiteral("选标注软件导出的模型包目录（“背景 + 边”两类的语义分割包），整包拷进这个品种；可撤销")},
            {QStringLiteral("saveLabel"), QStringLiteral("存图给标注"),
             QStringLiteral("把钉住的这张图上摆正裁好的框图存到「存图给标注的目录」，拿去标注软件里沿真边涂、再训练")}};
}

// 20261127 ZJH 按钮：导入模型包、存图给标注
ToolResult AiLineTool::doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                                const QList<QList<ToolRun>>&) {
    if (strKey == QStringLiteral("import")) {
        const QString strDir = params.text(QStringLiteral("packageDir"));
        // 20261127 ZJH 还没选目录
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
        const QByteArray baWeights = fileWeights.readAll();
        // 20261127 ZJH 先在一份副本上试：种类不对的包不留在品种里（原来导入的那个照旧能用）
        ParamSet trial = params;
        trial.setModel(s_strManifestExt, baManifest);
        trial.setModel(s_strWeightsExt, baWeights);
        trial.set(QStringLiteral("weightsHash"),
                  JsonNode::string(
                      QString::fromLatin1(QCryptographicHash::hash(baWeights, QCryptographicHash::Sha1).toHex())));
        QByteArray baCheck;
        QString strHash;
        if (!readPackage(trial, m, baCheck, strHash, strErr)) {
            return ToolResult::failure(tool_status::s_nCalcFailed, strErr);
        }
        trial.set(QStringLiteral("kind"), JsonNode::string(m.strKind));
        trial.set(QStringLiteral("package"),
                  JsonNode::string(m.strName.isEmpty() ? QFileInfo(strDir).fileName() : m.strName));
        trial.set(QStringLiteral("model"), JsonNode::string(QStringLiteral("package")));
        trial.set(QStringLiteral("packageDir"), JsonNode::string(QString()));  // 20261127 ZJH 只这一次用，不记本机路径
        params = trial;
        return run(ctx, params);  // 20261127 ZJH 在钉图上跑一次给人看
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
            // 20261127 ZJH 存的是摆正裁好的框图：训练时模型看到的和推理时喂给它的是同一块、同一个摆法
            const PlacedPoint pt = toImage(framePose(ctx, params), params.number(QStringLiteral("x")),
                                           params.number(QStringLiteral("y")), params.number(QStringLiteral("angle")));
            const BoxCrop crop = cropBox(hoImage, pt, params.number(QStringLiteral("halfLen"), 40),
                                         params.number(QStringLiteral("length"), 200));
            QDir().mkpath(strDir);
            const QString strPath = QDir(strDir).filePath(
                QStringLiteral("AI找线_%1.png")
                    .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz"))));
            crop.hoCrop.WriteImage("png", 0, strPath.toUtf8().constData());
            result.listItems.append({QStringLiteral("saved"), 1, true, QStringLiteral("存了"), QString(), false});
            return result;
        });
    }
    return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("没有“%1”这个按钮").arg(strKey));
}

// 20261127 ZJH 预热：按现在的框大小载模型、拿一张空图空跑一次
bool AiLineTool::warmUp(const ParamSet& params, QString& strErr) {
    if (!dlDeviceKnown(params.text(QStringLiteral("device"), QStringLiteral("auto")))) {
        strErr = QStringLiteral("「设备」的值“%1”不认识").arg(params.text(QStringLiteral("device")));
        return false;
    }
    try {
        // 20261127 ZJH 框那么大的一张空图（预热只为把模型载好、把第一次推理要建的东西建掉）
        BoxCrop crop;
        crop.nWidth = std::max<Hlong>(16, std::lround(params.number(QStringLiteral("length"), 200)));
        crop.nHeight = std::max<Hlong>(16, std::lround(2 * params.number(QStringLiteral("halfLen"), 40)));
        HObject hoBlank;
        GenImageConst(&hoBlank, "byte", crop.nWidth, crop.nHeight);
        crop.hoCrop = HImage(hoBlank);
        HomMat2dIdentity(&crop.htToCrop);
        EdgeMap map;
        return m_pImpl->edgeMap(params, crop, map, strErr);
    } catch (const HException& ex) {
        strErr = QStringLiteral("AI 找线预热失败（%1）").arg(halconText(ex));
        return false;
    }
}

// 20261127 ZJH 运行：框摆正裁出来 → AI 出边的概率图 → 每把卡尺在原图上取边，只留 AI 认的边附近的 → 拟合
ToolResult AiLineTool::run(const ToolContext& ctx, const ParamSet& params) {
    return guardedHalcon([&]() -> ToolResult {
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult result;
        // 20261127 ZJH 没图
        if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
            return result;
        }
        const double dHalfLen = params.number(QStringLiteral("halfLen"), 40);
        const double dLength = params.number(QStringLiteral("length"), 200);
        const double dSigma = params.number(QStringLiteral("sigma"), 1.0);
        // 20261127 ZJH 选项值不认识、平滑比卡尺半长的一半还大：明确说
        for (const QString& strBad : {badChoice(params, this->params()), badSigma(dSigma, dHalfLen)}) {
            if (!strBad.isEmpty()) {
                return ToolResult::failure(tool_status::s_nCalcFailed, strBad);
            }
        }
        const std::optional<Pose2D> pose = framePose(ctx, params);
        const PlacedPoint pt = toImage(pose, params.number(QStringLiteral("x")), params.number(QStringLiteral("y")),
                                       params.number(QStringLiteral("angle")));
        const QPointF ptCenter(pt.dX, pt.dY);
        const QPointF ptDir = dirOf(pt.dAngleDeg);       // 20261127 ZJH 卡尺方向
        const QPointF ptAlong = normalOf(pt.dAngleDeg);  // 20261127 ZJH 沿线方向
        // 20261127 ZJH 框的中心都不在图里：整个报出图（AI 看的那一块大半是补的黑边，认出来的不可信）
        if (!insideImage(pt.dX, pt.dY, nWidth, nHeight)) {
            return ToolResult::failure(tool_status::s_nOutOfImage, QStringLiteral("找线区域跑到图外面了"));
        }
        const int nCalipers = std::max(2, static_cast<int>(params.number(QStringLiteral("calipers"), 20)));
        const double dHalfWidth = params.number(QStringLiteral("width"), 6) / 2;
        const double dThreshold = params.number(QStringLiteral("threshold"), 10);
        const double dMinConf = std::clamp(params.number(QStringLiteral("minConf"), 0.7), 0.5, 0.999);
        const double dTol = params.number(QStringLiteral("aiTol"), 3);
        const QString strPolarity = params.text(QStringLiteral("polarity"), QStringLiteral("any"));
        const QString strSelect = params.text(QStringLiteral("edgeSelect"), QStringLiteral("strongest"));
        const bool bFill = params.text(QStringLiteral("fill"), QStringLiteral("ai")) == QStringLiteral("ai");
        const int nMinPoints = static_cast<int>(params.number(QStringLiteral("minPoints")));
        const Hlong nNeed = nMinPoints > 0 ? std::max(2, nMinPoints) : std::max<Hlong>(2, nCalipers / 2);
        // 20261127 ZJH ① AI 出边的概率图
        if (ctx.deadline.expired()) {
            return ToolResult::failure(tool_status::s_nTimeout, QStringLiteral("整拍超时"));
        }
        const BoxCrop crop = cropBox(hoImage, pt, dHalfLen, dLength);
        EdgeMap map;
        QString strErr;
        if (!m_pImpl->edgeMap(params, crop, map, strErr)) {
            // 20261127 ZJH 还没导入模型包按“还没训练”报，别的是计算失败
            const bool bNoPackage =
                params.text(QStringLiteral("model")) == QStringLiteral("package") &&
                (params.models().value(s_strManifestExt).isEmpty() || params.models().value(s_strWeightsExt).isEmpty());
            return ToolResult::failure(bNoPackage ? tool_status::s_nNotTrained : tool_status::s_nCalcFailed, strErr);
        }
        if (ctx.deadline.expired()) {
            return ToolResult::failure(tool_status::s_nTimeout, QStringLiteral("整拍超时（AI 推理用完了时间）"));
        }
        // 20261127 ZJH ② 每把卡尺的中线上取 AI 的概率：一次把所有卡尺的点都换到概率图坐标、插值取出来
        const double dSpan = 2 * dHalfLen;
        const int nSamples = std::clamp(static_cast<int>(std::floor(dSpan)) + 1, 2, s_nMaxSamples);
        const double dStep = dSpan / (nSamples - 1);  // 20261127 ZJH 相邻两个取样点隔多远（原图像素）
        HTuple htRows, htCols;
        for (int k = 0; k < nCalipers; ++k) {
            const QPointF ptStart =
                ptCenter + ptAlong * (-dLength / 2 + dLength * (k + 0.5) / nCalipers) - ptDir * dHalfLen;
            for (int j = 0; j < nSamples; ++j) {
                const QPointF ptAt = ptStart + ptDir * (j * dStep);
                htRows.Append(ptAt.y());
                htCols.Append(ptAt.x());
            }
        }
        HTuple htMapRows, htMapCols, htProb;
        AffineTransPoint2d(map.htImageToModel, htRows, htCols, &htMapRows, &htMapCols);
        // 20261127 ZJH 压回概率图里（框边上的点换算后会差出去小半个像素）
        htMapRows = htMapRows.TupleMax2(0.0).TupleMin2(static_cast<double>(map.nHeight - 1));
        htMapCols = htMapCols.TupleMax2(0.0).TupleMin2(static_cast<double>(map.nWidth - 1));
        GetGrayvalInterpolated(map.hoProb, htMapRows, htMapCols, "bilinear", &htProb);
        // 20261127 ZJH ③ 逐把卡尺：原图上取边，留 AI 认的边附近的；取不到时按「原图取不到边时」办
        // 概率图比原图粗：容差至少放到概率图的一个像素
        const double dTolUse = std::max(dTol, map.dPxPerModel);
        HTuple htPtRows, htPtCols;  // 20261127 ZJH 采用的边点
        QList<bool> listFromAi;     // 20261127 ZJH 和边点一一对应：是不是 AI 补的
        double dConfSum = 0;        // 20261127 ZJH 采用的点上 AI 概率的和
        int nOutside = 0;           // 20261127 ZJH 出图的卡尺
        int nAiSaw = 0;             // 20261127 ZJH AI 认出了边的卡尺
        int nGraySaw = 0;           // 20261127 ZJH 原图上取到过边（不管 AI 认不认）的卡尺
        std::vector<double> vecProb(static_cast<size_t>(nSamples));
        for (int k = 0; k < nCalipers; ++k) {
            for (int j = 0; j < nSamples; ++j) {
                vecProb[static_cast<size_t>(j)] = htProb[static_cast<Hlong>(k) * nSamples + j].D();
            }
            const QList<AiRun> listRuns = runsOf(vecProb, dStep, dMinConf);
            nAiSaw += listRuns.isEmpty() ? 0 : 1;
            const QPointF ptCal = ptCenter + ptAlong * (-dLength / 2 + dLength * (k + 0.5) / nCalipers);
            CaliperScan scan;
            // 20261127 ZJH 这一把出图：跳过，接着量别的
            if (!scanCaliper(hoImage, nWidth, nHeight, ptCal.x(), ptCal.y(), pt.dAngleDeg, dHalfLen, dHalfWidth, dSigma,
                             dThreshold, scan)) {
                ++nOutside;
                continue;
            }
            nGraySaw += scan.listEdges.isEmpty() ? 0 : 1;
            if (listRuns.isEmpty()) {
                continue;  // 20261127 ZJH AI 在这把卡尺上没认出边：不出点
            }
            // 20261127 ZJH 原图上的边里挑：合乎极性、离 AI 认的某一段边不超过容差的
            int nPick = -1;
            double dPickConf = 0;
            for (int i = 0; i < scan.listEdges.size(); ++i) {
                const EdgePoint& edge = scan.listEdges[i];
                if (!polarityAccepts(strPolarity, edge.dAmp)) {
                    continue;
                }
                double dConf = 0;  // 20261127 ZJH 它挨着的那一段 AI 边的概率；0 = 不挨着
                for (const AiRun& run : listRuns) {
                    if (edge.dPos >= run.dFirst - dTolUse && edge.dPos <= run.dLast + dTolUse) {
                        dConf = std::max(dConf, run.dPeak);
                    }
                }
                if (dConf <= 0) {
                    continue;
                }
                // 20261127 ZJH 边按位置从小到大排好了：第一条取头一个就停，最后一条一直换，最强的比幅度
                const bool bTake = nPick < 0 || strSelect == QStringLiteral("last") ||
                                   (strSelect == QStringLiteral("strongest") &&
                                    std::abs(edge.dAmp) > std::abs(scan.listEdges[nPick].dAmp));
                if (bTake) {
                    nPick = i;
                    dPickConf = dConf;
                }
                if (strSelect == QStringLiteral("first")) {
                    break;
                }
            }
            if (nPick >= 0) {
                htPtRows.Append(scan.listEdges[nPick].dY);
                htPtCols.Append(scan.listEdges[nPick].dX);
                listFromAi.append(false);
                dConfSum += dPickConf;
                continue;
            }
            if (!bFill) {
                continue;
            }
            // 20261127 ZJH 原图上取不到：拿 AI 那一段边的重心当边点（好几段时按「取哪条边」挑）
            const AiRun* pRun = &listRuns.first();
            for (const AiRun& run : listRuns) {
                if (strSelect == QStringLiteral("last") ||
                    (strSelect == QStringLiteral("strongest") && run.dPeak > pRun->dPeak)) {
                    pRun = &run;
                }
            }
            // 20261127 ZJH 评审改：设了极性时，AI 那段边两侧的明暗（投影灰度曲线上前后各 3 个像素）不合的不补
            if (strPolarity != QStringLiteral("any") && !scan.listProfile.isEmpty()) {
                const qsizetype nLast = scan.listProfile.size() - 1;
                const qsizetype nAt = std::clamp<qsizetype>(std::lround(pRun->dCenter), 0, nLast);
                const double dAmp = scan.listProfile[std::min<qsizetype>(nLast, nAt + 3)] -
                                    scan.listProfile[std::max<qsizetype>(0, nAt - 3)];
                if (!polarityAccepts(strPolarity, dAmp)) {
                    continue;
                }
            }
            const QPointF ptAi = ptCal + ptDir * (pRun->dCenter - dHalfLen);
            htPtRows.Append(ptAi.y());
            htPtCols.Append(ptAi.x());
            listFromAi.append(true);
            dConfSum += pRun->dPeak;
        }
        // 20261127 ZJH 所有卡尺都出图
        if (nOutside == nCalipers) {
            return ToolResult::failure(tool_status::s_nOutOfImage, QStringLiteral("找线区域跑到图外面了"));
        }
        const Hlong nPoints = htPtRows.Length();
        if (nPoints < nNeed) {
            // 20261127 ZJH 说清卡在哪一步：AI 没认出来，还是 AI 认出来了、原图上取不到
            const QString strWhy =
                nAiSaw < nNeed
                    ? QStringLiteral(
                          "AI 只在 %1 把卡尺上认出了边：把「AI 置信度门槛」（现在 %2）调低，或者把框对准要找的边%3")
                          .arg(nAiSaw)
                          .arg(dMinConf, 0, 'f', 2)
                          .arg(params.text(QStringLiteral("model")) == QStringLiteral("package")
                                   ? QStringLiteral("；模型包没学过这种边的话要补图再训练")
                                   : QStringLiteral("、把「AI 看多细」调细"))
                    : QStringLiteral(
                          "AI 在 %1 把卡尺上认出了边，原图上只有 %2 把取到边：把「边强度」（现在 %3）调低、"
                          "「离 AI 的边多远以内」调大，或者把「原图取不到边时」改成用 AI 的位置")
                          .arg(nAiSaw)
                          .arg(nGraySaw)
                          .arg(dThreshold, 0, 'f', 0);
            return ToolResult::failure(
                tool_status::s_nNotFound,
                QStringLiteral("取到的边点太少（%1/%2，要 %3 个%4），不够拟合直线：%5")
                    .arg(nPoints)
                    .arg(nCalipers)
                    .arg(nNeed)
                    .arg(nOutside > 0 ? QStringLiteral("；%1 把卡尺在图外").arg(nOutside) : QString())
                    .arg(strWhy));
        }
        // 20261127 ZJH ④ 拟合直线：稳健（Tukey）/ 较稳健（Huber）/ 不剔除
        const QString strFit = params.text(QStringLiteral("fitMode"), QStringLiteral("tukey"));
        HXLDCont hoContour;
        hoContour.GenContourPolygonXld(htPtRows, htPtCols);
        double dRb = 0, dCb = 0, dRe = 0, dCe = 0, dNr = 0, dNc = 0, dDist = 0;
        const char* pAlgo =
            strFit == QStringLiteral("huber") ? "huber" : (strFit == QStringLiteral("none") ? "regression" : "tukey");
        hoContour.FitLineContourXld(pAlgo, -1, 0, 5, 2, &dRb, &dCb, &dRe, &dCe, &dNr, &dNc, &dDist);
        // 20261127 ZJH 线方向角（逆时针为正），归到“框的线方向 ± 90°”里（和找线一样，近竖直的线不来回跳）
        double dAngle = std::atan2(-(dRe - dRb), dCe - dCb) / s_dDegToRad;
        const double dNominal = pt.dAngleDeg - 90;
        while (dAngle > dNominal + 90) {
            dAngle -= 180;
        }
        while (dAngle <= dNominal - 90) {
            dAngle += 180;
        }
        // 20261127 ZJH 直线度（边点到线的有向距离最大 − 最小）、残差
        double dLo = 1e18, dHi = -1e18, dSumSq = 0;
        for (Hlong i = 0; i < nPoints; ++i) {
            const double dD = dNr * htPtRows[i].D() + dNc * htPtCols[i].D() - dDist;
            dLo = std::min(dLo, dD);
            dHi = std::max(dHi, dD);
            dSumSq += dD * dD;
        }
        const int nFromAi = static_cast<int>(listFromAi.count(true));
        result.listItems = {
            {QStringLiteral("angle"), dAngle, true, QStringLiteral("角度"), QStringLiteral("°")},
            // 20261127 ZJH 到定位点的距离：跟随定位时才有
            {QStringLiteral("distance"), pose ? std::abs(dNr * pose->dY + dNc * pose->dX - dDist) : 0.0,
             pose.has_value(), QStringLiteral("到定位点的距离"), QStringLiteral("px")},
            // 20261127 ZJH 以下缺省不判（判定表里打勾才判）
            {QStringLiteral("straightness"), dHi - dLo, true, QStringLiteral("直线度"), QStringLiteral("px"), false},
            {QStringLiteral("rms"), std::sqrt(dSumSq / nPoints), true, QStringLiteral("拟合残差"), QStringLiteral("px"),
             false},
            {QStringLiteral("length"), std::hypot(dRe - dRb, dCe - dCb), true, QStringLiteral("长度"),
             QStringLiteral("px"), false},
            {QStringLiteral("points"), static_cast<double>(nPoints), true, QStringLiteral("边点数"), QString(), false},
            {QStringLiteral("ratio"), static_cast<double>(nPoints) / nCalipers, true, QStringLiteral("取到点的比例"),
             QString(), false},
            {QStringLiteral("aiPoints"), static_cast<double>(nFromAi), true, QStringLiteral("AI 补的点数"), QString(),
             false},
            {QStringLiteral("confidence"), dConfSum / nPoints, true, QStringLiteral("AI 置信度"), QString(), false},
        };
        Graphic line;
        line.eKind = Graphic::Kind::Line;
        line.pt1 = QPointF(dCb, dRb);
        line.pt2 = QPointF(dCe, dRe);
        result.listGraphics.append(line);
        // 20261127 ZJH 采用的边点画小十字（AI 补的画成要留意的颜色），看得出线是凭哪些点定的；线照旧排第一个
        for (Hlong i = 0; i < nPoints && nPoints <= s_nMaxMarks; ++i) {
            Graphic cross;
            cross.eKind = Graphic::Kind::Cross;
            cross.pt1 = QPointF(htPtCols[i].D(), htPtRows[i].D());
            cross.dRadius = 2;
            cross.bWarn = listFromAi[static_cast<qsizetype>(i)];
            result.listGraphics.append(cross);
        }
        // 20261127 ZJH 几何结果：拟合的线、线段中点
        result.geo.optLine = QLineF(line.pt1, line.pt2);
        result.geo.optPoint = result.geo.optLine->center();
        return result;  // 20261127 ZJH 成功
    });
}

}  // namespace gw
