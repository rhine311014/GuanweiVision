// 20261126 ZJH 深度学习工具实现
#include "DlTool.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QRegularExpression>
#include <QThread>
#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>

#include "HalconGuard.h"
#include "HalconSupport.h"
#include "RegionSupport.h"
#ifdef GW_HAVE_ORT
#include "OrtRunner.h"
#endif
#include "gw/core/Region.h"

namespace gw {

using namespace HalconCpp;

namespace {

Q_LOGGING_CATEGORY(lcDl, "gw.dl")

const QString s_strManifestExt =
    QStringLiteral("dlmf");  // 20261126 ZJH 模板文件：manifest.json（扩展名最多 8 个字母数字）
const QString s_strWeightsExt = QStringLiteral("dlwt");  // 20261126 ZJH 模板文件：权重（hdl / onnx 原样）

// 20261126 ZJH 一个选项参数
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

// 20261126 ZJH 一个数字参数
ParamDecl numberDecl(const QString& strKey, const QString& strLabel, const QString& strTip, const QString& strUnit,
                     double dDef, double dMin, double dMax, bool bInteger, const QString& strShowWhen) {
    ParamDecl decl;
    decl.strKey = strKey;
    decl.strLabel = strLabel;
    decl.strTip = strTip;
    decl.strUnit = strUnit;
    decl.eKind = bInteger ? ParamKind::Integer : ParamKind::Number;
    decl.def = JsonNode::number(dDef);
    decl.dMin = dMin;
    decl.dMax = dMax;
    decl.strShowWhen = strShowWhen;
    return decl;
}

// 20261126 ZJH 界面不出格子的参数（按钮写）
ParamDecl hiddenDecl(const QString& strKey, const QString& strLabel, const QString& strTip) {
    ParamDecl decl;
    decl.strKey = strKey;
    decl.strLabel = strLabel;
    decl.strTip = strTip;
    decl.eKind = ParamKind::Geometry;
    decl.def = JsonNode::string(QString());
    return decl;
}

// 20261126 ZJH HALCON 异常的原文（报错句子里带上）
QString halconText(const HException& ex) {
    return QStringLiteral("HALCON #%1 %2").arg(ex.ErrorCode()).arg(QString::fromWCharArray(ex.ErrorMessage().TextW()));
}

// 20261126 ZJH 区域放到图上后，按区域方向摆正的外接矩形（宽沿区域方向）
void cropSize(const PlacedRegion& region, double& dW, double& dH) {
    const bool bRect = region.eKind == RegionKind::Rect;
    dW = bRect ? region.dW : 2 * region.dROut;
    dH = bRect ? region.dH : 2 * region.dROut;
}

// 20261126 ZJH 区域轮廓（图上画）：区域边界转成折线，最多 nMax 块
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

// 20261126 ZJH 区域面积和（像素）；空时 0
double totalArea(const HRegion& hoRegions) {
    if (hoRegions.CountObj() == 0) {
        return 0;
    }
    HTuple htR, htC;
    const HTuple htAreas = hoRegions.AreaCenter(&htR, &htC);
    double dSum = 0;
    for (Hlong i = 0; i < htAreas.Length(); ++i) {
        dSum += htAreas[i].D();
    }
    return dSum;
}

// 20261126 ZJH 线性插值缩放，逐位照 OpenCV 的 cv::resize(INTER_LINEAR) 对 8 位图的算法：源坐标 = (目标 + 0.5) × 比例 − 0.5
// （单精度），权重量化到 2048，先横向后纵向、定点取整。YOLO 训练时 letterbox 就是这么缩的；小模型对缩法很敏感，
// 差一个灰度级置信度就变（用标注软件留的参考结果核对过：用 HALCON 的缩法个数都对不上，用这个和参考一样）
HImage resizeLinearLikeTraining(const HImage& hoSrc, Hlong nDstW, Hlong nDstH) {
    // 20261126 ZJH 一个方向上每个目标像素取哪两个源像素、第一个的权重（满 2048）
    const auto coefs = [](Hlong nSrc, Hlong nDst, std::vector<Hlong>& vecIndex, std::vector<int>& vecWeight) {
        const double dScale = static_cast<double>(nSrc) / nDst;
        vecIndex.resize(nDst);
        vecWeight.resize(nDst);
        for (Hlong d = 0; d < nDst; ++d) {
            float fPos = static_cast<float>((d + 0.5) * dScale - 0.5);
            Hlong nS0 = static_cast<Hlong>(std::floor(fPos));
            fPos -= static_cast<float>(nS0);
            if (nS0 < 0) {
                fPos = 0;
                nS0 = 0;
            }
            if (nS0 >= nSrc - 1) {
                fPos = 0;
                nS0 = nSrc - 1;
            }
            vecIndex[d] = nS0;
            vecWeight[d] = static_cast<int>(std::lrint((1.0f - fPos) * 2048.0f));
        }
    };
    HTuple htChannels;
    CountChannels(hoSrc, &htChannels);
    HImage hoOut;
    for (Hlong c = 1; c <= htChannels.L(); ++c) {
        const HImage hoChannel = htChannels.L() == 1 ? hoSrc : hoSrc.AccessChannel(c);
        Hlong nSrcW = 0, nSrcH = 0;
        HString hsType;
        const uchar* pSrc = static_cast<const uchar*>(hoChannel.GetImagePointer1(&hsType, &nSrcW, &nSrcH));
        std::vector<Hlong> vecXi, vecYi;
        std::vector<int> vecXw, vecYw;
        coefs(nSrcW, nDstW, vecXi, vecXw);
        coefs(nSrcH, nDstH, vecYi, vecYw);
        // 20261126 ZJH 横向：每一行按目标列插值（整数，放大 2048 倍）
        const auto rowOf = [&](Hlong y, std::vector<int>& vecRow) {
            vecRow.resize(nDstW);
            const uchar* pRow = pSrc + y * nSrcW;
            for (Hlong x = 0; x < nDstW; ++x) {
                const Hlong x0 = vecXi[x], x1 = std::min(x0 + 1, nSrcW - 1);
                vecRow[x] = pRow[x0] * vecXw[x] + pRow[x1] * (2048 - vecXw[x]);
            }
        };
        std::vector<uchar> vecDst(static_cast<size_t>(nDstW) * nDstH);
        std::vector<int> vecRow0, vecRow1;
        for (Hlong y = 0; y < nDstH; ++y) {
            rowOf(vecYi[y], vecRow0);
            rowOf(std::min(vecYi[y] + 1, nSrcH - 1), vecRow1);
            const int nB0 = vecYw[y], nB1 = 2048 - vecYw[y];
            for (Hlong x = 0; x < nDstW; ++x) {
                // 20261126 ZJH 纵向：和 OpenCV 一样先右移 4 位再乘、各自右移 16 位，加 2 右移 2 位取整
                const int nV = (((nB0 * (vecRow0[x] >> 4)) >> 16) + ((nB1 * (vecRow1[x] >> 4)) >> 16) + 2) >> 2;
                vecDst[y * nDstW + x] = static_cast<uchar>(std::clamp(nV, 0, 255));
            }
        }
        HImage hoOne;
        hoOne.GenImage1("byte", nDstW, nDstH, vecDst.data());
        hoOut = c == 1 ? hoOne : hoOut.AppendChannel(hoOne);
    }
    return hoOut;  // 20261126 ZJH 缩好的图
}

// 20261126 ZJH 权重落到本机临时目录（HALCON、ONNX Runtime 都从文件读；同一内容只写一次）
// 参数: baWeights - 权重; strHash - 内容哈希（文件名）; strFormat - 扩展名; strPathOut - 落好的文件; strErr - 失败原因
bool writeWeightsFile(const QByteArray& baWeights, const QString& strHash, const QString& strFormat,
                      QString& strPathOut, QString& strErr) {
    // 20261126 ZJH 临时目录 guanwei_dl 下按内容哈希起名
    const QString strDir = QDir::temp().filePath(QStringLiteral("guanwei_dl"));
    QDir().mkpath(strDir);
    strPathOut = QStringLiteral("%1/%2.%3").arg(strDir, strHash, strFormat);
    if (!QFileInfo::exists(strPathOut) || QFileInfo(strPathOut).size() != baWeights.size()) {
        // 20261126 ZJH 临时名带进程号和线程号：几个工位同时载同一个包时各写各的
        const QString strPart = QStringLiteral("%1.%2.%3.part")
                                    .arg(strPathOut)
                                    .arg(QCoreApplication::applicationPid())
                                    .arg(reinterpret_cast<quintptr>(QThread::currentThreadId()));
        QFile file(strPart);
        if (!file.open(QIODevice::WriteOnly) || file.write(baWeights) != baWeights.size()) {
            strErr = QStringLiteral("模型权重写不到临时目录 %1").arg(strDir);
            return false;
        }
        file.close();
        // 20261126 ZJH 别的线程已经写好了同一个：用它的；否则换上自己的
        if (QFileInfo(strPathOut).size() == baWeights.size()) {
            QFile::remove(strPart);
        } else {
            QFile::remove(strPathOut);
            if (!QFile::rename(strPart, strPathOut) && QFileInfo(strPathOut).size() != baWeights.size()) {
                QFile::remove(strPart);
                strErr = QStringLiteral("模型权重放不进临时目录 %1").arg(strDir);
                return false;
            }
        }
    }
    return true;  // 20261126 ZJH 落好了
}

}  // namespace

// ================================================================ 清单

// 20261126 ZJH 种类的现场叫法
QString DlManifest::kindText() const {
    if (strKind == QLatin1String("classify")) {
        return QStringLiteral("分类");
    }
    if (strKind == QLatin1String("anomaly")) {
        return QStringLiteral("异常检测");
    }
    if (strKind == QLatin1String("segment")) {
        return QStringLiteral("缺陷分割");
    }
    if (strKind == QLatin1String("detect")) {
        return QStringLiteral("目标检测");
    }
    return strKind;
}

// 20261126 ZJH 解析、校验清单
bool parseDlManifest(const QByteArray& baJson, DlManifest& out, QString& strErr) {
    QJsonParseError parseErr;
    const QJsonDocument doc = QJsonDocument::fromJson(baJson, &parseErr);
    // 20261126 ZJH 不是 JSON 对象
    if (!doc.isObject()) {
        strErr = QStringLiteral("模型包的 manifest.json 读不了（%1）").arg(parseErr.errorString());
        return false;
    }
    const QJsonObject obj = doc.object();
    DlManifest m;
    m.strName = obj.value(QStringLiteral("name")).toString();
    m.strKind = obj.value(QStringLiteral("kind")).toString();
    m.strFormat = obj.value(QStringLiteral("format")).toString();
    m.strPrecision = obj.value(QStringLiteral("precision")).toString(QStringLiteral("float32"));
    m.strVersion = obj.value(QStringLiteral("qdl_version")).toVariant().toString();
    m.strWeightFile = obj.value(QStringLiteral("weight_file")).toString();
    m.strPreprocess = obj.value(QStringLiteral("preprocess")).toString();
    for (const QJsonValue& value : obj.value(QStringLiteral("class_names")).toArray()) {
        m.listClasses << value.toString();
    }
    m.nWidth = obj.value(QStringLiteral("input_width")).toInt();
    m.nHeight = obj.value(QStringLiteral("input_height")).toInt();
    m.nChannels = obj.value(QStringLiteral("input_channels")).toInt();
    m.dRangeMin = obj.value(QStringLiteral("range_min")).toDouble();
    m.dRangeMax = obj.value(QStringLiteral("range_max")).toDouble();
    m.bHasThreshold = obj.contains(QStringLiteral("anomaly_threshold"));
    m.dThreshold = obj.value(QStringLiteral("anomaly_threshold")).toDouble();
    // 20261126 ZJH 大图分块（待确认 404b）：tiling 是个非空对象 = 这个包要按分块推理（标注软件不分块时不写这个键）
    const QJsonObject tiling = obj.value(QStringLiteral("tiling")).toObject();
    m.bTiled = !tiling.isEmpty();
    if (m.bTiled) {
        m.dTileScale = tiling.value(QStringLiteral("scale")).toDouble();
        m.nTileSize = tiling.value(QStringLiteral("tile")).toInt();
        m.nTileOverlap = tiling.value(QStringLiteral("overlap")).toInt();
    }
    const QJsonObject env = obj.value(QStringLiteral("build_environment")).toObject();
    m.strDeviceName = env.value(QStringLiteral("device_name")).toString();
    m.strTensorRt = env.value(QStringLiteral("tensorrt_version")).toString();
    // 20261126 ZJH 版本：认 1、2，别的拒收
    if (m.strVersion != QLatin1String("1") && m.strVersion != QLatin1String("2")) {
        strErr = QStringLiteral("模型包的格式版本“%1”不认识（观微认 1、2），用新版观微或者重新导出").arg(m.strVersion);
        return false;
    }
    if (!QStringList{QStringLiteral("classify"), QStringLiteral("anomaly"), QStringLiteral("segment"),
                     QStringLiteral("detect")}
             .contains(m.strKind)) {
        strErr = QStringLiteral("模型包的种类“%1”不认识（认分类、异常检测、缺陷分割、目标检测）").arg(m.strKind);
        return false;
    }
    if (m.strFormat != QLatin1String("hdl") && m.strFormat != QLatin1String("onnx")) {
        strErr = QStringLiteral("模型包的格式“%1”不认识（认 hdl、onnx）").arg(m.strFormat);
        return false;
    }
    // 20261126 ZJH 预处理：空或“直接缩放至 W×H（与训练一致，不补边）”= 直接拉伸；别的写法（letterbox 补边等）
    // 本机不知道怎么做，不能猜
    // 20261126 ZJH ONNX 目标检测包的“letterbox（等比缩放后补边至方形，补边灰度 114）”也认（YOLO 训练时就这样喂）
    const bool bLetterbox = m.strPreprocess.startsWith(QStringLiteral("letterbox"));
    if (bLetterbox && (m.strFormat != QLatin1String("onnx") || m.strKind != QLatin1String("detect"))) {
        strErr = QStringLiteral("模型包要的预处理“%1”只认在 ONNX 目标检测包上").arg(m.strPreprocess);
        return false;
    }
    if (m.strKind == QLatin1String("detect") && m.strFormat != QLatin1String("onnx")) {
        strErr = QStringLiteral("目标检测只认 ONNX 包（标注软件导出的检测包都是 ONNX）");
        return false;
    }
    if (!m.strPreprocess.isEmpty() && !m.strPreprocess.startsWith(QStringLiteral("直接缩放")) && !bLetterbox) {
        strErr =
            QStringLiteral("模型包要的预处理“%1”观微不认识，结果对不上训练时的；在标注软件里导出不带特殊预处理的包")
                .arg(m.strPreprocess);
        return false;
    }
    if (m.nWidth <= 0 || m.nHeight <= 0 || (m.nChannels != 1 && m.nChannels != 3) || m.dRangeMax <= m.dRangeMin) {
        strErr = QStringLiteral("模型包的输入尺寸、通道数或值域不对（%1 × %2 × %3，%4 ~ %5）")
                     .arg(m.nWidth)
                     .arg(m.nHeight)
                     .arg(m.nChannels)
                     .arg(m.dRangeMin)
                     .arg(m.dRangeMax);
        return false;
    }
    if (m.strWeightFile.isEmpty() || m.strWeightFile.contains(QLatin1Char('/')) ||
        m.strWeightFile.contains(QLatin1Char('\\'))) {
        strErr = QStringLiteral("模型包的权重文件名“%1”不对").arg(m.strWeightFile);
        return false;
    }
    // 20261126 ZJH 大图分块：只给缺陷分割；块就是模型输入；缩放、重叠要合理。不对就拒收 —— 照错的切法推理，
    // 结果对不上训练时的而不报错（硬规则 8）
    if (m.bTiled) {
        if (m.strKind != QLatin1String("segment")) {
            strErr = QStringLiteral("模型包带了大图分块的参数，可它是%1包；分块只认在缺陷分割包上").arg(m.kindText());
            return false;
        }
        if (m.nTileSize != m.nWidth || m.nTileSize != m.nHeight) {
            strErr = QStringLiteral("模型包分块的块 %1 × %1 和模型输入 %2 × %3 对不上")
                         .arg(m.nTileSize)
                         .arg(m.nWidth)
                         .arg(m.nHeight);
            return false;
        }
        if (!std::isfinite(m.dTileScale) || m.dTileScale <= 0 || m.dTileScale > 1) {
            strErr = QStringLiteral("模型包分块的缩放 %1 不对（要大于 0、不超过 1）").arg(m.dTileScale);
            return false;
        }
        if (m.nTileOverlap < 0 || m.nTileOverlap > m.nTileSize / 2) {
            strErr = QStringLiteral("模型包分块的重叠 %1 不对（要在 0 到块的一半 %2 之间）")
                         .arg(m.nTileOverlap)
                         .arg(m.nTileSize / 2);
            return false;
        }
    }
    // 20261126 ZJH 分割至少要背景加一类
    if (m.strKind == QLatin1String("segment") && m.listClasses.size() < 2) {
        strErr = QStringLiteral("缺陷分割包的类别名至少要两个（第 0 个是背景）");
        return false;
    }
    if ((m.strKind == QLatin1String("classify") || m.strKind == QLatin1String("detect")) && m.listClasses.isEmpty()) {
        strErr = QStringLiteral("%1包没有类别名").arg(m.kindText());
        return false;
    }
    out = m;
    return true;  // 20261126 ZJH 能用
}

// 20261126 ZJH 大图分块：缩放后的边长（四舍五入，至少 1；和标注软件、HALCON 的 round 一样 .5 远离 0）
int dlScaledLength(int nLength, double dScale) {
    return std::max(1, static_cast<int>(std::lround(static_cast<double>(nLength) * dScale)));
}

// 20261126 ZJH 大图分块：一条边的切法（规则见头文件；和标注软件的 planTileAxis 逐条一样）
DlTileAxis dlTileAxis(int nLength, int nTile, int nOverlap) {
    DlTileAxis axis;
    nLength = std::max(1, nLength);
    nTile = std::max(1, nTile);
    const int nStep = std::clamp(nTile - nOverlap, 1, nTile);  // 20261126 ZJH 步长 = 块 − 重叠
    // 20261126 ZJH 比一块还短（或正好一块）：只有一块，只取真实内容（补的边不要）
    if (nLength <= nTile) {
        axis.listStart = {0};
        axis.listKeepFirst = {0};
        axis.listKeepLast = {nLength - 1};
        return axis;
    }
    // 20261126 ZJH 起点 0, S, 2S…，放得下的都要
    for (int nStart = 0; nStart <= nLength - nTile; nStart += nStep) {
        axis.listStart.append(nStart);
    }
    // 20261126 ZJH 最后一块没到边：再加一块贴齐边
    if (axis.listStart.last() + nTile < nLength) {
        axis.listStart.append(nLength - nTile);
    }
    const qsizetype nCount = axis.listStart.size();
    for (qsizetype i = 0; i < nCount; ++i) {
        axis.listKeepFirst.append(0);
        axis.listKeepLast.append(nLength - 1);
    }
    // 20261126 ZJH 相邻两块的分界取重叠段正中（整数除），前一块取到分界前一个像素、后一块从分界起
    for (qsizetype i = 1; i < nCount; ++i) {
        const int nBoundary = (axis.listStart[i - 1] + nTile + axis.listStart[i]) / 2;
        axis.listKeepFirst[i] = nBoundary;
        axis.listKeepLast[i - 1] = nBoundary - 1;
    }
    return axis;  // 20261126 ZJH 每个像素恰好归一块
}

// ================================================================ 模型缓存

struct DlTool::Impl {
    HTuple htModel;             // 20261126 ZJH 模型句柄
    bool bLoaded = false;       // 20261126 ZJH 句柄有效
    QString strKey;             // 20261126 ZJH 缓存键：权重内容的哈希 + 设备
    QString strDeviceText;      // 20261126 ZJH 实际用的设备
    int nLoads = 0;             // 20261126 ZJH 载入次数
    QList<Hlong> listClassIds;  // 20261126 ZJH 模型的 class_ids（下标 = 清单类别名下标）
#ifdef GW_HAVE_ORT
    std::unique_ptr<OrtModel> pOrt;  // 20261126 ZJH ONNX 包的模型
#endif

    // 20261126 ZJH 确保模型按这个包、这个设备载好。strHash：权重内容的哈希（导入时算好存在参数里；
    // 评审改：原来按字节的内存地址缓存哈希，换了同样大小的包可能分到同一个地址，还用旧模型）
    bool ensure(const DlManifest& m, const QByteArray& baWeights, const QString& strHash, const QString& strDevice,
                QString& strErr) {
        const QString strKey = strHash + QLatin1Char('|') + strDevice;
        // 20261126 ZJH 没变：不重载（大模型读一次要几百毫秒到几秒）
        if (bLoaded && strKey == this->strKey) {
            return true;
        }
        bLoaded = false;
        // 20261126 ZJH ONNX 包：ONNX Runtime 跑（HALCON 读不了标注软件导出的 ONNX，待确认 317）
        if (m.strFormat == QLatin1String("onnx")) {
#ifdef GW_HAVE_ORT
            QString strPath;
            if (!writeWeightsFile(baWeights, strHash, m.strFormat, strPath, strErr)) {
                return false;
            }
            auto pModel = std::make_unique<OrtModel>();
            if (!pModel->load(strPath, strDevice, strErr)) {
                return false;
            }
            pOrt = std::move(pModel);
            strDeviceText = pOrt->deviceText();
            listClassIds.clear();
            this->strKey = strKey;
            bLoaded = true;
            ++nLoads;
            qCInfo(lcDl).noquote() << QStringLiteral("载入 ONNX 模型「%1」：%2").arg(m.strName, strDeviceText);
            return true;
#else
            strErr = QStringLiteral("这一版观微没带 ONNX Runtime，ONNX 模型包用不了：在标注软件里导出 hdl 包");
            return false;
#endif
        }
        try {
            // 20261126 ZJH 先定设备，注定跑不了的包别白读
            HTuple htDevice;
            bool bGpu = false;
            if (m.needsGpu()) {
                // 20261126 ZJH TensorRT 优化过的包只能用 TensorRT 加速器跑
                if (strDevice == QLatin1String("cpu")) {
                    strErr = QStringLiteral(
                                 "这个模型包是 TensorRT 优化过的（精度 %1），只能在 GPU 上跑：「设备」改成自动或 "
                                 "GPU；工控机没有显卡时在标注软件里导出 float32 包")
                                 .arg(m.strPrecision);
                    return false;
                }
                HTuple htTrt;
                try {
                    QueryAvailableDlDevices(HTuple("ai_accelerator_interface"), HTuple("tensorrt"), &htTrt);
                } catch (const HException&) {
                    htTrt = HTuple();  // 20261126 ZJH 没装 TensorRT 插件：当认不到
                }
                if (htTrt.Length() == 0) {
                    strErr = QStringLiteral(
                                 "这个模型包是 TensorRT 优化过的（精度 %1），本机认不到 TensorRT 加速器（没有 "
                                 "NVIDIA 显卡，或 HALCON 的 TensorRT 插件没装）：在标注软件里导出 float32 包")
                                 .arg(m.strPrecision);
                    return false;
                }
                htDevice = htTrt[0];
                bGpu = true;
            } else {
                HTuple htGpus;
                QueryAvailableDlDevices(HTuple("runtime"), HTuple("gpu"), &htGpus);
                // 20261126 ZJH 指定了 GPU 却没有
                if (strDevice == QLatin1String("gpu") && htGpus.Length() == 0) {
                    strErr = QStringLiteral(
                        "「设备」选了 GPU，本机没有可用的 GPU（没有 NVIDIA 显卡或驱动不对）："
                        "改成自动或 CPU");
                    return false;
                }
                bGpu = strDevice == QLatin1String("gpu") || (strDevice == QLatin1String("auto") && htGpus.Length() > 0);
                if (bGpu) {
                    htDevice = htGpus[0];
                } else {
                    HTuple htCpus;
                    QueryAvailableDlDevices(HTuple("runtime"), HTuple("cpu"), &htCpus);
                    if (htCpus.Length() == 0) {
                        strErr = QStringLiteral(
                            "本机的 HALCON 深度学习认不到 CPU 设备（深度学习库没装全，或没有深度学习授权）");
                        return false;
                    }
                    htDevice = htCpus[0];
                }
            }
            QString strPath;
            if (!writeWeightsFile(baWeights, strHash, m.strFormat, strPath, strErr)) {
                return false;
            }
            HTuple htModel;
            try {
                ReadDlModel(HTuple(strPath.toUtf8().constData()), &htModel);
            } catch (const HException& ex) {
                strErr = m.strFormat == QLatin1String("onnx")
                             ? QStringLiteral("这个 ONNX 模型包本机的 HALCON 读不了（%1）：在标注软件里导出 hdl 包")
                                   .arg(halconText(ex))
                             : QStringLiteral("模型读不了（%1）").arg(halconText(ex));
                qCWarning(lcDl).noquote() << "读模型失败" << m.strName << halconText(ex);
                return false;
            }
            SetDlModelParam(htModel, HTuple("device"), htDevice);
            // 20261126 ZJH TensorRT 包不能设 batch_size；其余一张一张推
            if (!m.needsGpu()) {
                SetDlModelParam(htModel, HTuple("batch_size"), HTuple(1));
            }
            HTuple htName;
            GetDlDeviceParam(htDevice, HTuple("name"), &htName);
            const QString strName = QString::fromUtf8(htName.S().Text());
            strDeviceText = (m.needsGpu() ? QStringLiteral("GPU（TensorRT）：")
                             : bGpu       ? QStringLiteral("GPU：")
                                          : QStringLiteral("CPU：")) +
                            strName;
            // 20261126 ZJH 包是在别的卡上转的：记一句，照试（TensorRT 包换卡可能跑不了，跑不了会报）
            if (bGpu && !m.strDeviceName.isEmpty() && m.strDeviceName != strName) {
                qCWarning(lcDl).noquote() << QStringLiteral("模型包「%1」是在「%2」上转的，本机是「%3」，照试")
                                                 .arg(m.strName, m.strDeviceName, strName);
            }
            listClassIds.clear();
            try {
                HTuple htIds;
                GetDlModelParam(htModel, HTuple("class_ids"), &htIds);
                for (Hlong i = 0; i < htIds.Length(); ++i) {
                    listClassIds << htIds[i].L();
                }
            } catch (const HException&) {
                // 20261126 ZJH 异常检测模型没有 class_ids
            }
            qCInfo(lcDl).noquote()
                << QStringLiteral("载入模型「%1」：%2，精度 %3").arg(m.strName, strDeviceText, m.strPrecision);
            this->htModel = htModel;
            this->strKey = strKey;
            bLoaded = true;
            ++nLoads;
            return true;
        } catch (const HException& ex) {
            strErr = QStringLiteral("模型载入失败（%1）").arg(halconText(ex));
            return false;
        }
    }

    // 20261126 ZJH 类别号在清单里的位置（模型报了 class_ids 按它，没报就是号本身）
    int indexOf(Hlong nClassId) const {
        const qsizetype nIndex = listClassIds.indexOf(nClassId);
        return nIndex >= 0 ? static_cast<int>(nIndex) : static_cast<int>(nClassId);
    }
    // 20261126 ZJH 清单第 nIndex 个类别在模型里的号
    Hlong idAt(int nIndex) const { return nIndex < listClassIds.size() ? listClassIds[nIndex] : nIndex; }
};

// ================================================================ 工具

DlTool::DlTool() : m_pImpl(std::make_unique<Impl>()) {}
DlTool::~DlTool() = default;

QString DlTool::deviceText() const {
    return m_pImpl->strDeviceText;
}

int DlTool::loadCount() const {
    return m_pImpl->nLoads;
}

// 20261126 ZJH 参数声明
QList<ParamDecl> DlTool::params() const {
    QList<ParamDecl> listDecls = regionParamDecls(240, 240, 120);
    ParamDecl labelDir;
    labelDir.strKey = QStringLiteral("labelDir");
    labelDir.strLabel = QStringLiteral("存图给标注的目录");
    labelDir.strTip =
        QStringLiteral("〔存图给标注〕把钉住的图存到这个目录，拿去标注软件里标注、再训练；空着按按钮时选");
    labelDir.eKind = ParamKind::Text;
    labelDir.def = JsonNode::string(QString());
    labelDir.bAdvanced = true;
    listDecls << choiceDecl(
                     QStringLiteral("device"), QStringLiteral("设备"),
                     QStringLiteral("用 GPU 还是 CPU 推理；自动：有 NVIDIA 显卡用 GPU，没有用 CPU。TensorRT 优化过的包"
                                    "（float16、int8）只能 GPU"),
                     QStringLiteral("auto"), {QStringLiteral("auto"), QStringLiteral("gpu"), QStringLiteral("cpu")},
                     {QStringLiteral("自动"), QStringLiteral("GPU"), QStringLiteral("CPU")})
              << numberDecl(QStringLiteral("goodClass"), QStringLiteral("第几类是好的"),
                            QStringLiteral("分类时：认出来是第几类（按模型包里类别名的顺序，从 1 数）算好件"),
                            QString(), 1, 1, 1000, true, QStringLiteral("kind=classify"))
              << numberDecl(QStringLiteral("minConfidence"), QStringLiteral("置信度门槛"),
                            QStringLiteral("分类时：认出的类置信度低于它，不算好件"), QString(), 0.5, 0, 1, false,
                            QStringLiteral("kind=classify"))
              << numberDecl(QStringLiteral("detConfidence"), QStringLiteral("置信度门槛"),
                            QStringLiteral("目标检测时：置信度低于它的框不要"), QString(), 0.25, 0, 1, false,
                            QStringLiteral("kind=detect"))
              << numberDecl(QStringLiteral("nmsIou"), QStringLiteral("重叠多少算一个"),
                            QStringLiteral("目标检测时：同一类的两个框重叠（交并比）超过它，只留置信度高的那个"),
                            QString(), 0.7, 0.05, 1, false, QStringLiteral("kind=detect"))
              << numberDecl(QStringLiteral("anomalyThreshold"), QStringLiteral("异常阈值"),
                            QStringLiteral("异常检测时：异常分数大于它算超阈值，异常图上大于它的地方算异常区域；"
                                           "0 = 用模型包里的阈值"),
                            QString(), 0, 0, 1e6, false, QStringLiteral("kind=anomaly"))
              << numberDecl(QStringLiteral("minArea"), QStringLiteral("每块面积下限"),
                            QStringLiteral("分割、异常检测时：小于它的一块不算（当噪点丢掉）"), QStringLiteral("px²"),
                            0, 0, 1e9, false, QStringLiteral("kind=segment|anomaly"))
              << labelDir << hiddenDecl(QStringLiteral("kind"), QStringLiteral("种类"), QStringLiteral("模型包的种类"))
              << hiddenDecl(QStringLiteral("package"), QStringLiteral("模型包"), QStringLiteral("导入的模型包名"))
              << hiddenDecl(QStringLiteral("weightsHash"), QStringLiteral("权重哈希"),
                            QStringLiteral("导入时算的权重内容哈希（换了包才重载模型）"))
              << hiddenDecl(QStringLiteral("packageDir"), QStringLiteral("模型包目录"),
                            QStringLiteral("〔导入模型包〕时选的目录"));
    return listDecls;
}

// 20261126 ZJH 输出项（按模型包的种类出其中几项；分割每类各出个数、总面积、最大面积）
QList<ItemDecl> DlTool::items() const {
    return {{QStringLiteral("good"), QStringLiteral("是不是好类"), QString()},
            {QStringLiteral("classNo"), QStringLiteral("类别序号"), QString()},
            {QStringLiteral("confidence"), QStringLiteral("置信度"), QString()},
            {QStringLiteral("score"), QStringLiteral("异常分数"), QString()},
            {QStringLiteral("over"), QStringLiteral("是否超阈值"), QString()},
            {QStringLiteral("area"), QStringLiteral("异常区域面积"), QStringLiteral("px2")}};
}

// 20261126 ZJH 跟随：区域中心和方向
FrameKeys DlTool::frameKeys() const {
    return regionFrameKeys();
}

// 20261126 ZJH 按钮
QList<ToolAction> DlTool::actions() const {
    return {
        {QStringLiteral("import"), QStringLiteral("导入模型包"),
         QStringLiteral("选标注软件导出的模型包目录（里面有 manifest.json 和 model.hdl），整包拷进这个品种；可撤销")},
        {QStringLiteral("saveLabel"), QStringLiteral("存图给标注"),
         QStringLiteral("把钉住的这张图存到「存图给标注的目录」，拿去标注软件里标注、再训练")}};
}

// 20261126 ZJH 按钮：导入模型包、存图给标注
ToolResult DlTool::doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                            const QList<QList<ToolRun>>&) {
    if (strKey == QStringLiteral("import")) {
        const QString strDir = params.text(QStringLiteral("packageDir"));
        // 20261126 ZJH 还没选目录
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
        params.setModel(s_strManifestExt, baManifest);
        params.setModel(s_strWeightsExt, baWeights);
        params.set(QStringLiteral("weightsHash"),
                   JsonNode::string(
                       QString::fromLatin1(QCryptographicHash::hash(baWeights, QCryptographicHash::Sha1).toHex())));
        params.set(QStringLiteral("kind"), JsonNode::string(m.strKind));
        params.set(QStringLiteral("package"),
                   JsonNode::string(m.strName.isEmpty() ? QFileInfo(strDir).fileName() : m.strName));
        params.set(QStringLiteral("packageDir"),
                   JsonNode::string(QString()));  // 20261126 ZJH 只是这一次用，不记本机路径
        return run(ctx, params);                  // 20261126 ZJH 在钉图上跑一次给人看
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
            QDir().mkpath(strDir);
            const QString strPath = QDir(strDir).filePath(
                QStringLiteral("%1_%2.png")
                    .arg(params.text(QStringLiteral("package"), QStringLiteral("观微")))
                    .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz"))));
            hoImage.WriteImage("png", 0, strPath.toUtf8().constData());
            result.listItems.append({QStringLiteral("saved"), 1, true, QStringLiteral("存了"), QString(), false});
            return result;
        });
    }
    return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("没有“%1”这个按钮").arg(strKey));
}

// 20261126 ZJH 预热：载模型并空跑一次（GPU 第一次推理要建上下文，也放在这里做掉）
bool DlTool::warmUp(const ParamSet& params, QString& strErr) {
    const QByteArray baManifest = params.models().value(s_strManifestExt);
    const QByteArray baWeights = params.models().value(s_strWeightsExt);
    // 20261126 ZJH 还没导入：生产每拍都会失败，开始前就拦
    if (baManifest.isEmpty() || baWeights.isEmpty()) {
        strErr = QStringLiteral("还没导入模型包");
        return false;
    }
    DlManifest m;
    if (!parseDlManifest(baManifest, m, strErr)) {
        return false;
    }
    QString strHash = params.text(QStringLiteral("weightsHash"));
    if (strHash.isEmpty()) {
        strHash = QString::fromLatin1(QCryptographicHash::hash(baWeights, QCryptographicHash::Sha1).toHex());
    }
    if (!m_pImpl->ensure(m, baWeights, strHash, params.text(QStringLiteral("device"), QStringLiteral("auto")),
                         strErr)) {
        return false;
    }
    // 20261126 ZJH ONNX 包：输入尺寸的全零张量空跑一次
    if (m.strFormat == QLatin1String("onnx")) {
#ifdef GW_HAVE_ORT
        const std::vector<float> vecZero(static_cast<size_t>(m.nChannels) * m.nWidth * m.nHeight, 0.0f);
        std::vector<float> vecOut;
        std::vector<int64_t> vecShape;
        return m_pImpl->pOrt &&
               m_pImpl->pOrt->run(vecZero, {1, m.nChannels, m.nHeight, m.nWidth}, vecOut, vecShape, strErr);
#else
        strErr = QStringLiteral("这一版观微没带 ONNX Runtime");
        return false;
#endif
    }
    try {
        // 20261126 ZJH 输入尺寸的空图（值域下限）空跑一次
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
    return true;  // 20261126 ZJH 准备好了
}

// 20261126 ZJH 运行：读包、载模型、区域摆正裁出来、预处理、推理、按种类出项、结果映回原图
ToolResult DlTool::run(const ToolContext& ctx, const ParamSet& params) {
    const QByteArray baManifest = params.models().value(s_strManifestExt);
    const QByteArray baWeights = params.models().value(s_strWeightsExt);
    // 20261126 ZJH 还没导入模型包
    if (baManifest.isEmpty() || baWeights.isEmpty()) {
        return ToolResult::failure(tool_status::s_nNotTrained,
                                   QStringLiteral("还没导入模型包：按〔导入模型包〕选标注软件导出的目录"));
    }
    DlManifest m;
    QString strErr;
    if (!parseDlManifest(baManifest, m, strErr)) {
        return ToolResult::failure(tool_status::s_nCalcFailed, strErr);
    }
    const QString strDevice = params.text(QStringLiteral("device"), QStringLiteral("auto"));
    if (!QStringList{QStringLiteral("auto"), QStringLiteral("gpu"), QStringLiteral("cpu")}.contains(strDevice)) {
        return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("「设备」的值“%1”不认识").arg(strDevice));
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
        // 20261126 ZJH 区域不对（出图、全涂掉、参数错）
        if (!placeHalconRegion(ctx, params, nWidth, nHeight, region, hoRegion, result)) {
            return result;
        }
        QString strLoadErr;
        // 20261126 ZJH 权重哈希：导入时存的；老参数里没有就现算（慢一些，但不会认错模型）
        QString strHash = params.text(QStringLiteral("weightsHash"));
        if (strHash.isEmpty()) {
            strHash = QString::fromLatin1(QCryptographicHash::hash(baWeights, QCryptographicHash::Sha1).toHex());
        }
        if (!m_pImpl->ensure(m, baWeights, strHash, strDevice, strLoadErr)) {
            return ToolResult::failure(tool_status::s_nCalcFailed, strLoadErr);
        }
        // 20261126 ZJH 区域按方向摆正裁出来（外接矩形，出图的部分补 0）
        double dCropW = 0, dCropH = 0;
        cropSize(region, dCropW, dCropH);
        const Hlong nCropW = std::max<Hlong>(1, std::lround(dCropW));
        const Hlong nCropH = std::max<Hlong>(1, std::lround(dCropH));
        HTuple htToCrop, htToImage;
        VectorAngleToRigid(region.ptCenter.y(), region.ptCenter.x(), region.dAngleDeg * std::numbers::pi / 180.0,
                           (nCropH - 1) / 2.0, (nCropW - 1) / 2.0, 0, &htToCrop);
        HomMat2dInvert(htToCrop, &htToImage);
        HObject hoCrop;
        AffineTransImageSize(hoImage, &hoCrop, htToCrop, "constant", nCropW, nCropH);
        // 20261126 ZJH 通道对齐（彩色相机图前面已转灰度；模型要三通道时复制三份）
        HTuple htChannels;
        CountChannels(hoCrop, &htChannels);
        HObject hoAligned = hoCrop;
        if (m.nChannels == 3 && htChannels.I() == 1) {
            Compose3(hoCrop, hoCrop, hoCrop, &hoAligned);
        } else if (m.nChannels == 1 && htChannels.I() == 3) {
            Rgb1ToGray(hoCrop, &hoAligned);
        }
        // 20261126 ZJH 模型输出图的尺寸：不分块 = 输入尺寸；大图分块 = 裁剪图缩放后的尺寸（逐块推理后拼回成这么大）
        Hlong nMapW = m.nWidth, nMapH = m.nHeight;
        if (m.bTiled) {
            nMapW = dlScaledLength(static_cast<int>(nCropW), m.dTileScale);
            nMapH = dlScaledLength(static_cast<int>(nCropH), m.dTileScale);
        }
        // 20261126 ZJH 模型输出（输入尺寸）上的区域 → 原图：按像素中心缩回裁剪图大小，再转回原图，限在区域里
        HTuple htBack;
        HomMat2dIdentity(&htBack);
        HomMat2dTranslate(htBack, 0.5, 0.5, &htBack);
        HomMat2dScale(htBack, static_cast<double>(nCropH) / nMapH, static_cast<double>(nCropW) / nMapW, 0, 0, &htBack);
        HomMat2dTranslate(htBack, -0.5, -0.5, &htBack);
        HomMat2dCompose(htToImage, htBack, &htBack);
        const auto toImage = [&](const HRegion& hoModel) {
            HObject hoMapped;
            AffineTransRegion(hoModel, &hoMapped, htBack, "nearest_neighbor");
            return HRegion(hoMapped).Intersection(hoRegion);
        };
        const double dMinArea = params.number(QStringLiteral("minArea"), 0);
        // 20261126 ZJH 分类结果（HALCON、ONNX 两条路共用）：认出的类（清单下标）、置信度
        const auto classifyResult = [&](int nIndex, double dConf) {
            const bool bGood = nIndex + 1 == static_cast<int>(params.number(QStringLiteral("goodClass"), 1)) &&
                               dConf >= params.number(QStringLiteral("minConfidence"), 0.5);
            const QString strClass =
                nIndex >= 0 && nIndex < m.listClasses.size() ? m.listClasses[nIndex] : QString::number(nIndex);
            ToolResult out;
            out.listItems = {{QStringLiteral("good"), bGood ? 1.0 : 0.0, true, QStringLiteral("是不是好类"), QString()},
                             {QStringLiteral("classNo"), static_cast<double>(nIndex + 1), true,
                              QStringLiteral("类别序号（%1）").arg(strClass), QString(), false},
                             {QStringLiteral("confidence"), dConf, true, QStringLiteral("置信度"), QString(), false}};
            Graphic text;
            text.eKind = Graphic::Kind::Text;
            text.pt1 = region.ptCenter;
            text.strText = QStringLiteral("%1 %2").arg(strClass).arg(dConf, 0, 'f', 3);
            text.bOk = bGood;
            out.listGraphics.append(text);
            return out;
        };
        // 20261126 ZJH 分割结果（两条路共用）：hoSeg 每个像素是类别号，fnIdOf(i) 是清单第 i 类的号；每类（跳过背景）
        // 个数、总面积、最大面积
        const auto segmentResult = [&](const HImage& hoSeg, const std::function<double(int)>& fnIdOf) {
            ToolResult out;
            for (int i = 1; i < m.listClasses.size(); ++i) {
                const double dId = fnIdOf(i);
                HRegion hoClass = toImage(hoSeg.Threshold(dId, dId)).Connection();
                if (dMinArea > 0) {
                    hoClass = hoClass.SelectShape("area", "and", dMinArea, 1e12);
                }
                const Hlong nCount = hoClass.CountObj();
                double dMax = 0;
                if (nCount > 0) {
                    HTuple htR, htC;
                    const HTuple htAreas = hoClass.AreaCenter(&htR, &htC);
                    for (Hlong k = 0; k < htAreas.Length(); ++k) {
                        dMax = std::max(dMax, htAreas[k].D());
                    }
                }
                const QString& strName = m.listClasses[i];
                out.listItems.append({QStringLiteral("c%1Count").arg(i), static_cast<double>(nCount), true,
                                      QStringLiteral("%1 个数").arg(strName), QString()});
                out.listItems.append({QStringLiteral("c%1Max").arg(i), dMax, true,
                                      QStringLiteral("%1 最大面积").arg(strName), QStringLiteral("px2")});
                out.listItems.append({QStringLiteral("c%1Total").arg(i), totalArea(hoClass), true,
                                      QStringLiteral("%1 总面积").arg(strName), QStringLiteral("px2"), false});
                appendOutlines(hoClass, false, 100, out.listGraphics);
            }
            return out;  // 20261126 ZJH 有没有缺陷由判定判
        };
        // 20261126 ZJH 大图分块的分割包（待确认 404b）：缩放 → 比一块小的边在右 / 下补 0 → 切块 → 逐块推理 → 每块只取自己
        // 那一段拼回。切法和标注软件训练、评估时逐条一样（它包里的 README.txt 就是规格）
        if (m.bTiled) {
            const bool bOnnx = m.strFormat == QLatin1String("onnx");
#ifndef GW_HAVE_ORT
            // 20261126 ZJH 这一版没带 ONNX Runtime
            if (bOnnx) {
                return ToolResult::failure(
                    tool_status::s_nCalcFailed,
                    QStringLiteral("这一版观微没带 ONNX Runtime，ONNX 模型包用不了：在标注软件里导出 hdl 包"));
            }
#endif
            const Hlong nTile = m.nTileSize;
            // 20261126 ZJH 缩放（和标注软件一样按邻域平均）
            HObject hoScaled;
            ZoomImageSize(hoAligned, &hoScaled, nMapW, nMapH, "constant");
            // 20261126 ZJH 补边：缩完比一块小的边补到一块（补 0，在右 / 下）；补的那片推理后不要
            const Hlong nPadW = std::max(nMapW, nTile), nPadH = std::max(nMapH, nTile);
            HObject hoPadded = hoScaled;
            if (nPadW != nMapW || nPadH != nMapH) {
                ChangeFormat(hoScaled, &hoPadded, nPadW, nPadH);
            }
            const DlTileAxis rows = dlTileAxis(static_cast<int>(nMapH), static_cast<int>(nTile), m.nTileOverlap);
            const DlTileAxis cols = dlTileAxis(static_cast<int>(nMapW), static_cast<int>(nTile), m.nTileOverlap);
            const int nClasses = static_cast<int>(m.listClasses.size());
            const double dMul = (m.dRangeMax - m.dRangeMin) / 255.0;  // 20261126 ZJH 灰度 → 值域的倍数
            HObject hoParts;                                          // 20261126 ZJH 每块留下的那一段（类别图）
            GenEmptyObj(&hoParts);
            HTuple htOffRows, htOffCols;  // 20261126 ZJH 每段在拼回图上的左上角
            for (qsizetype r = 0; r < rows.listStart.size(); ++r) {
                for (qsizetype c = 0; c < cols.listStart.size(); ++c) {
                    // 20261126 ZJH 块多时一拍可能跑不完：超时明确报，不出半张结果
                    if (ctx.deadline.expired()) {
                        return ToolResult::failure(
                            tool_status::s_nTimeout,
                            QStringLiteral(
                                "整拍超时（大图分块要推理 %1 块，才跑到第 %2 块）：把区域画小，或把整拍超时调大")
                                .arg(rows.listStart.size() * cols.listStart.size())
                                .arg(r * cols.listStart.size() + c + 1));
                    }
                    HObject hoTile;  // 20261126 ZJH 这一块（块 = 模型输入，不用再缩）
                    CropPart(hoPadded, &hoTile, rows.listStart[r], cols.listStart[c], nTile, nTile);
                    HObject hoLabel;  // 20261126 ZJH 这一块每个像素的类别号
                    if (bOnnx) {
#ifdef GW_HAVE_ORT
                        // 20261126 ZJH 摆成 NCHW float：灰度 × (上限 − 下限) / 255 + 下限
                        const int nC = m.nChannels;
                        const size_t nPlane = static_cast<size_t>(nTile) * nTile;
                        std::vector<float> vecInput(static_cast<size_t>(nC) * nPlane);
                        for (int ch = 0; ch < nC; ++ch) {
                            const HImage hoChannel = nC == 1 ? HImage(hoTile) : HImage(hoTile).AccessChannel(ch + 1);
                            Hlong nPw = 0, nPh = 0;
                            HString hsType;
                            const uchar* pPix =
                                static_cast<const uchar*>(hoChannel.GetImagePointer1(&hsType, &nPw, &nPh));
                            float* pDst = vecInput.data() + static_cast<size_t>(ch) * nPlane;
                            for (Hlong y = 0; y < nTile; ++y) {
                                for (Hlong x = 0; x < nTile; ++x) {
                                    pDst[y * nTile + x] = static_cast<float>(pPix[y * nPw + x] * dMul + m.dRangeMin);
                                }
                            }
                        }
                        std::vector<float> vecOut;
                        std::vector<int64_t> vecShape;
                        QString strRunErr;
                        if (!m_pImpl->pOrt ||
                            !m_pImpl->pOrt->run(vecInput, {1, nC, nTile, nTile}, vecOut, vecShape, strRunErr)) {
                            return ToolResult::failure(
                                tool_status::s_nCalcFailed,
                                strRunErr.isEmpty() ? QStringLiteral("ONNX 模型没载好") : strRunErr);
                        }
                        // 20261126 ZJH 输出 [1, 类数, 块, 块]，每个像素取最大的那一类
                        if (vecShape.size() != 4 || vecShape[1] != nClasses || vecShape[2] != nTile ||
                            vecShape[3] != nTile) {
                            return ToolResult::failure(tool_status::s_nCalcFailed,
                                                       QStringLiteral("分割模型的输出形状对不上清单"));
                        }
                        std::vector<uchar> vecLabel(nPlane, 0);
                        for (size_t k = 0; k < nPlane; ++k) {
                            int nBest = 0;
                            for (int cls = 1; cls < nClasses; ++cls) {
                                nBest = vecOut[cls * nPlane + k] > vecOut[nBest * nPlane + k] ? cls : nBest;
                            }
                            vecLabel[k] = static_cast<uchar>(nBest);
                        }
                        HImage hoByte;
                        hoByte.GenImage1("byte", nTile, nTile, vecLabel.data());
                        hoLabel = hoByte;
#endif
                    } else {
                        // 20261126 ZJH hdl 包：转 real → 缩放到值域 → 推理，取每像素的类别号
                        HObject hoReal, hoInput;
                        ConvertImageType(hoTile, &hoReal, "real");
                        ScaleImage(hoReal, &hoInput, dMul, m.dRangeMin);
                        HTuple htSample, htResults;
                        CreateDict(&htSample);
                        SetDictObject(hoInput, htSample, "image");
                        ApplyDlModel(m_pImpl->htModel, htSample, HTuple(), &htResults);
                        if (htResults.Length() < 1) {
                            return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("推理没有结果"));
                        }
                        GetDictObject(&hoLabel, htResults[0], "segmentation_image");
                    }
                    // 20261126 ZJH 只留这一块自己的那一段（重叠的另一半归邻块；补的边不在任何一段里）
                    HObject hoKeep;
                    CropPart(hoLabel, &hoKeep, rows.listKeepFirst[r] - rows.listStart[r],
                             cols.listKeepFirst[c] - cols.listStart[c],
                             cols.listKeepLast[c] - cols.listKeepFirst[c] + 1,
                             rows.listKeepLast[r] - rows.listKeepFirst[r] + 1);
                    ConcatObj(hoParts, hoKeep, &hoParts);
                    htOffRows.Append(rows.listKeepFirst[r]);
                    htOffCols.Append(cols.listKeepFirst[c]);
                }
            }
            // 20261126 ZJH 拼回成缩放后那么大的一张类别图（各段首尾相接，正好盖满）
            HObject hoStitched;
            const HTuple htWhole = HTuple::TupleGenConst(htOffRows.Length(), -1);
            TileImagesOffset(hoParts, &hoStitched, htOffRows, htOffCols, htWhole, htWhole, htWhole, htWhole, nMapW,
                             nMapH);
            // 20261126 ZJH ONNX 的类别号就是清单下标；hdl 的按模型的 class_ids 对清单
            if (bOnnx) {
                return segmentResult(HImage(hoStitched), [](int i) { return static_cast<double>(i); });
            }
            return segmentResult(HImage(hoStitched), [&](int i) { return static_cast<double>(m_pImpl->idAt(i)); });
        }
        // 20261126 ZJH ONNX 包：ONNX Runtime 推理（待确认 317）
        if (m.strFormat == QLatin1String("onnx")) {
#ifdef GW_HAVE_ORT
            const Hlong nW = m.nWidth, nH = m.nHeight;
            const bool bLetterbox = m.strPreprocess.startsWith(QStringLiteral("letterbox"));
            double dRatio = 1, dPadL = 0, dPadT = 0;  // 20261126 ZJH letterbox：缩放比、左边、上边补了多少
            HObject hoSized;
            if (bLetterbox) {
                // 20261126 ZJH 等比缩放到放得进输入尺寸，居中，四周补灰（和 YOLO 训练时一样）
                dRatio = std::min(static_cast<double>(nW) / nCropW, static_cast<double>(nH) / nCropH);
                const Hlong nNewW = std::max<Hlong>(1, std::lround(nCropW * dRatio));
                const Hlong nNewH = std::max<Hlong>(1, std::lround(nCropH * dRatio));
                // 20261126 ZJH 缩放照 YOLO 训练时的 OpenCV 线性插值（不做抗混叠，按目标像素中心取 2 × 2 加权）：模型对缩法很敏感，
                // 用 HALCON 的缩法和标注软件留的参考结果对不上（个数都不一样），这里自己按同一个公式缩
                hoSized = resizeLinearLikeTraining(HImage(hoAligned), nNewW, nNewH);
                dPadL = std::round((nW - nNewW) / 2.0 - 0.1);
                dPadT = std::round((nH - nNewH) / 2.0 - 0.1);
            } else {
                // 20261126 ZJH 直接拉伸：缩小时按邻域平均（constant），和标注软件训练时一样（用它留的参考结果核对过）
                ZoomImageSize(hoAligned, &hoSized, nW, nH, "constant");
            }
            // 20261126 ZJH 补边的灰度：清单里写的“补边灰度 N”，没写按 114
            double dPadGray = 114;
            if (const qsizetype nAt = m.strPreprocess.indexOf(QStringLiteral("灰度")); nAt >= 0) {
                bool bNum = false;
                const double dNum = m.strPreprocess.mid(nAt + 2)
                                        .trimmed()
                                        .section(QRegularExpression(QStringLiteral("[^0-9.]")), 0, 0)
                                        .toDouble(&bNum);
                dPadGray = bNum ? dNum : dPadGray;
            }
            // 20261126 ZJH 摆成 NCHW float：灰度 × (上限 − 下限) / 255 + 下限
            const double dMul = (m.dRangeMax - m.dRangeMin) / 255.0;
            const int nC = m.nChannels;
            std::vector<float> vecInput(static_cast<size_t>(nC) * nW * nH,
                                        static_cast<float>(dPadGray * dMul + m.dRangeMin));
            HTuple htSizedW, htSizedH;
            GetImageSize(hoSized, &htSizedW, &htSizedH);
            const Hlong nSizedW = htSizedW.L(), nSizedH = htSizedH.L();
            for (int c = 0; c < nC; ++c) {
                HImage hoChannel = nC == 1 ? HImage(hoSized) : HImage(hoSized).AccessChannel(c + 1);
                Hlong nPw = 0, nPh = 0;
                HString hsType;
                const uchar* pPix = static_cast<const uchar*>(hoChannel.GetImagePointer1(&hsType, &nPw, &nPh));
                float* pDst = vecInput.data() + static_cast<size_t>(c) * nW * nH;
                for (Hlong y = 0; y < nSizedH; ++y) {
                    const Hlong yy = y + static_cast<Hlong>(dPadT);
                    if (yy < 0 || yy >= nH) {
                        continue;
                    }
                    for (Hlong x = 0; x < nSizedW; ++x) {
                        const Hlong xx = x + static_cast<Hlong>(dPadL);
                        if (xx >= 0 && xx < nW) {
                            pDst[yy * nW + xx] = static_cast<float>(pPix[y * nPw + x] * dMul + m.dRangeMin);
                        }
                    }
                }
            }
            if (ctx.deadline.expired()) {
                return ToolResult::failure(tool_status::s_nTimeout, QStringLiteral("整拍超时"));
            }
            std::vector<float> vecOut;
            std::vector<int64_t> vecShape;
            QString strRunErr;
            if (!m_pImpl->pOrt || !m_pImpl->pOrt->run(vecInput, {1, nC, nH, nW}, vecOut, vecShape, strRunErr)) {
                return ToolResult::failure(tool_status::s_nCalcFailed,
                                           strRunErr.isEmpty() ? QStringLiteral("ONNX 模型没载好") : strRunErr);
            }
            const int nClasses = static_cast<int>(m.listClasses.size());
            // 20261126 ZJH 分类：输出 [1, 类数]；是 logits 就做 softmax，取最大的
            if (m.strKind == QLatin1String("classify")) {
                if (static_cast<int>(vecOut.size()) < nClasses) {
                    return ToolResult::failure(
                        tool_status::s_nCalcFailed,
                        QStringLiteral("模型输出 %1 个数，清单有 %2 类，对不上").arg(vecOut.size()).arg(nClasses));
                }
                std::vector<double> vecProb(vecOut.begin(), vecOut.begin() + nClasses);
                double dSum = 0;
                bool bProb = true;
                for (const double d : vecProb) {
                    dSum += d;
                    bProb = bProb && d >= 0 && d <= 1;
                }
                if (!bProb || std::abs(dSum - 1) > 1e-3) {
                    const double dMax = *std::max_element(vecProb.begin(), vecProb.end());
                    dSum = 0;
                    for (double& d : vecProb) {
                        d = std::exp(d - dMax);
                        dSum += d;
                    }
                    for (double& d : vecProb) {
                        d /= dSum;
                    }
                }
                const int nBest = static_cast<int>(std::max_element(vecProb.begin(), vecProb.end()) - vecProb.begin());
                return classifyResult(nBest, vecProb[nBest]);
            }
            // 20261126 ZJH 分割：输出 [1, 类数, H, W]，每个像素取最大的那一类
            if (m.strKind == QLatin1String("segment")) {
                if (vecShape.size() != 4 || vecShape[1] != nClasses || vecShape[2] != nH || vecShape[3] != nW) {
                    return ToolResult::failure(tool_status::s_nCalcFailed,
                                               QStringLiteral("分割模型的输出形状对不上清单"));
                }
                std::vector<uchar> vecLabel(static_cast<size_t>(nW) * nH, 0);
                const size_t nPlane = static_cast<size_t>(nW) * nH;
                for (size_t k = 0; k < nPlane; ++k) {
                    int nBest = 0;
                    for (int c = 1; c < nClasses; ++c) {
                        nBest = vecOut[c * nPlane + k] > vecOut[nBest * nPlane + k] ? c : nBest;
                    }
                    vecLabel[k] = static_cast<uchar>(nBest);
                }
                HImage hoSeg;
                hoSeg.GenImage1("byte", nW, nH, vecLabel.data());
                return segmentResult(hoSeg, [](int i) { return static_cast<double>(i); });
            }
            // 20261126 ZJH 目标检测（YOLO）：输出 [1, 4 + 类数, N]（或 [1, N, 4 + 类数]）：中心、宽高、各类分数
            if (vecShape.size() != 3 || (vecShape[1] != 4 + nClasses && vecShape[2] != 4 + nClasses)) {
                return ToolResult::failure(
                    tool_status::s_nCalcFailed,
                    QStringLiteral("检测模型的输出形状对不上清单（要 4 + %1 个通道）").arg(nClasses));
            }
            const bool bChannelsFirst = vecShape[1] == 4 + nClasses;
            const int64_t nAnchors = bChannelsFirst ? vecShape[2] : vecShape[1];
            const auto at = [&](int64_t nAnchor, int nField) {
                return bChannelsFirst ? vecOut[nField * nAnchors + nAnchor] : vecOut[nAnchor * (4 + nClasses) + nField];
            };
            const double dConfMin = params.number(QStringLiteral("detConfidence"), 0.25);
            const double dIouMax = params.number(QStringLiteral("nmsIou"), 0.7);
            // 20261126 ZJH 一个框（裁剪图像素坐标，像素中心为整数）
            struct Box {
                int nClass = 0;
                double dConf = 0, dX1 = 0, dY1 = 0, dX2 = 0, dY2 = 0;
            };
            QList<Box> listBoxes;
            for (int64_t a = 0; a < nAnchors; ++a) {
                int nBest = 0;
                for (int c = 1; c < nClasses; ++c) {
                    nBest = at(a, 4 + c) > at(a, 4 + nBest) ? c : nBest;
                }
                const double dConf = at(a, 4 + nBest);
                if (dConf < dConfMin) {
                    continue;
                }
                // 20261126 ZJH 去掉补边、除以缩放比，回到裁剪图（再挪半个像素换成像素中心坐标）
                const double dCx = (at(a, 0) - dPadL) / dRatio - 0.5, dCy = (at(a, 1) - dPadT) / dRatio - 0.5;
                const double dBw = at(a, 2) / dRatio, dBh = at(a, 3) / dRatio;
                listBoxes.append({nBest, dConf, dCx - dBw / 2, dCy - dBh / 2, dCx + dBw / 2, dCy + dBh / 2});
            }
            // 20261126 ZJH 每类分开做 NMS：按置信度从高到低，和已留下的同类框重叠超过门槛的丢掉
            std::sort(listBoxes.begin(), listBoxes.end(), [](const Box& a, const Box& b) { return a.dConf > b.dConf; });
            QList<Box> listKept;
            for (const Box& box : listBoxes) {
                bool bDrop = false;
                for (const Box& kept : listKept) {
                    if (kept.nClass != box.nClass) {
                        continue;
                    }
                    const double dIw = std::max(0.0, std::min(box.dX2, kept.dX2) - std::max(box.dX1, kept.dX1));
                    const double dIh = std::max(0.0, std::min(box.dY2, kept.dY2) - std::max(box.dY1, kept.dY1));
                    const double dInter = dIw * dIh;
                    const double dUnion = (box.dX2 - box.dX1) * (box.dY2 - box.dY1) +
                                          (kept.dX2 - kept.dX1) * (kept.dY2 - kept.dY1) - dInter;
                    if (dUnion > 0 && dInter / dUnion > dIouMax) {
                        bDrop = true;
                        break;
                    }
                }
                if (!bDrop) {
                    listKept.append(box);
                }
            }
            // 20261126 ZJH 每类出个数、最高置信度；框画到原图上（区域转了时框也跟着转）
            for (int c = 0; c < nClasses; ++c) {
                int nCount = 0;
                double dMaxConf = 0;
                for (const Box& box : listKept) {
                    if (box.nClass == c) {
                        ++nCount;
                        dMaxConf = std::max(dMaxConf, box.dConf);
                    }
                }
                result.listItems.append({QStringLiteral("d%1Count").arg(c + 1), static_cast<double>(nCount), true,
                                         QStringLiteral("%1 个数").arg(m.listClasses[c]), QString()});
                result.listItems.append({QStringLiteral("d%1MaxConf").arg(c + 1), dMaxConf, true,
                                         QStringLiteral("%1 最高置信度").arg(m.listClasses[c]), QString(), false});
            }
            for (const Box& box : listKept.mid(0, 200)) {
                HTuple htRows, htCols;
                AffineTransPoint2d(htToImage, HTuple(box.dY1).Append(box.dY1).Append(box.dY2).Append(box.dY2),
                                   HTuple(box.dX1).Append(box.dX2).Append(box.dX2).Append(box.dX1), &htRows, &htCols);
                Graphic outline;
                outline.eKind = Graphic::Kind::Polyline;
                outline.bOk = false;
                for (Hlong k = 0; k < 4; ++k) {
                    outline.listPoints.append(QPointF(htCols[k].D(), htRows[k].D()));
                }
                outline.listPoints.append(outline.listPoints.first());
                result.listGraphics.append(outline);
                Graphic text;
                text.eKind = Graphic::Kind::Text;
                text.pt1 = outline.listPoints.first() - QPointF(0, 4);
                text.strText = QStringLiteral("%1 %2").arg(m.listClasses[box.nClass]).arg(box.dConf, 0, 'f', 2);
                text.bOk = false;
                result.listGraphics.append(text);
            }
            return result;  // 20261126 ZJH 成功（有没有、几个由判定判）
#else
            return ToolResult::failure(
                tool_status::s_nCalcFailed,
                QStringLiteral("这一版观微没带 ONNX Runtime，ONNX 模型包用不了：在标注软件里导出 hdl 包"));
#endif
        }
        // 20261126 ZJH hdl 包：HALCON 推理。预处理：拉伸到输入尺寸 → 转 real → 缩放到值域
        HObject hoZoom, hoReal, hoInput;
        ZoomImageSize(hoAligned, &hoZoom, m.nWidth, m.nHeight, "constant");
        ConvertImageType(hoZoom, &hoReal, "real");
        ScaleImage(hoReal, &hoInput, (m.dRangeMax - m.dRangeMin) / 255.0, m.dRangeMin);
        if (ctx.deadline.expired()) {
            return ToolResult::failure(tool_status::s_nTimeout, QStringLiteral("整拍超时"));
        }
        HTuple htSample, htResults;
        CreateDict(&htSample);
        SetDictObject(hoInput, htSample, "image");
        ApplyDlModel(m_pImpl->htModel, htSample, HTuple(), &htResults);
        if (htResults.Length() < 1) {
            return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("推理没有结果"));
        }
        const HTuple htResult = htResults[0];
        // 20261126 ZJH 分类：置信度最高的那一类
        if (m.strKind == QLatin1String("classify")) {
            HTuple htIds, htConf;
            GetDictTuple(htResult, "classification_class_ids", &htIds);
            GetDictTuple(htResult, "classification_confidences", &htConf);
            if (htIds.Length() == 0) {
                return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("分类没有结果"));
            }
            return classifyResult(m_pImpl->indexOf(htIds[0].L()), htConf[0].D());
        }
        // 20261126 ZJH 异常检测：异常分数、是否超阈值、异常区域面积
        if (m.strKind == QLatin1String("anomaly")) {
            HTuple htScore;
            GetDictTuple(htResult, "anomaly_score", &htScore);
            double dThreshold = params.number(QStringLiteral("anomalyThreshold"), 0);
            if (dThreshold <= 0) {
                // 20261126 ZJH 包里没阈值、也没填：说清
                if (!m.bHasThreshold) {
                    return ToolResult::failure(tool_status::s_nCalcFailed,
                                               QStringLiteral("模型包里没有异常阈值，在「异常阈值」里填一个"));
                }
                dThreshold = m.dThreshold;
            }
            // 20261126 ZJH 结果里没有异常分数：不能当 0 分算合格
            if (htScore.Length() == 0) {
                return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("推理结果里没有异常分数"));
            }
            const double dScore = htScore[0].D();
            HObject hoAnomalyImage;
            GetDictObject(&hoAnomalyImage, htResult, "anomaly_image");
            HRegion hoOver = toImage(HImage(hoAnomalyImage).Threshold(dThreshold, 1e30)).Connection();
            if (dMinArea > 0) {
                hoOver = hoOver.SelectShape("area", "and", dMinArea, 1e12);
            }
            const bool bOver = dScore > dThreshold;
            result.listItems = {
                {QStringLiteral("score"), dScore, true, QStringLiteral("异常分数"), QString()},
                {QStringLiteral("over"), bOver ? 1.0 : 0.0, true, QStringLiteral("是否超阈值"), QString(), false},
                {QStringLiteral("area"), totalArea(hoOver), true, QStringLiteral("异常区域面积"), QStringLiteral("px2"),
                 false}};
            appendOutlines(hoOver, false, 100, result.listGraphics);
            Graphic text;
            text.eKind = Graphic::Kind::Text;
            text.pt1 = region.ptCenter;
            text.strText = QStringLiteral("异常分数 %1（阈值 %2）").arg(dScore, 0, 'f', 4).arg(dThreshold, 0, 'f', 4);
            text.bOk = !bOver;
            result.listGraphics.append(text);
            return result;
        }
        // 20261126 ZJH 缺陷分割：每像素的类别号按模型的 class_ids 对清单
        HObject hoSegObj;
        GetDictObject(&hoSegObj, htResult, "segmentation_image");
        return segmentResult(HImage(hoSegObj), [&](int i) { return static_cast<double>(m_pImpl->idAt(i)); });
    });
}

}  // namespace gw
