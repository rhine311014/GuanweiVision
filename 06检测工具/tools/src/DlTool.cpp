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
#include <QThread>
#include <cmath>
#include <numbers>

#include "HalconGuard.h"
#include "HalconSupport.h"
#include "RegionSupport.h"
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
    if (!m.strPreprocess.isEmpty() && !m.strPreprocess.startsWith(QStringLiteral("直接缩放"))) {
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
    // 20261126 ZJH 分割至少要背景加一类
    if (m.strKind == QLatin1String("segment") && m.listClasses.size() < 2) {
        strErr = QStringLiteral("缺陷分割包的类别名至少要两个（第 0 个是背景）");
        return false;
    }
    if (m.strKind == QLatin1String("classify") && m.listClasses.isEmpty()) {
        strErr = QStringLiteral("分类包没有类别名");
        return false;
    }
    out = m;
    return true;  // 20261126 ZJH 能用
}

// ================================================================ 模型缓存

struct DlTool::Impl {
    HTuple htModel;             // 20261126 ZJH 模型句柄
    bool bLoaded = false;       // 20261126 ZJH 句柄有效
    QString strKey;             // 20261126 ZJH 缓存键：权重内容的哈希 + 设备
    QString strDeviceText;      // 20261126 ZJH 实际用的设备
    int nLoads = 0;             // 20261126 ZJH 载入次数
    QList<Hlong> listClassIds;  // 20261126 ZJH 模型的 class_ids（下标 = 清单类别名下标）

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
            // 20261126 ZJH 权重落到本机临时目录（HALCON 从文件读；同一内容只写一次）再读
            const QString strDir = QDir::temp().filePath(QStringLiteral("guanwei_dl"));
            QDir().mkpath(strDir);
            const QString strPath = QStringLiteral("%1/%2.%3").arg(strDir, strHash, m.strFormat);
            if (!QFileInfo::exists(strPath) || QFileInfo(strPath).size() != baWeights.size()) {
                // 20261126 ZJH 临时名带进程号和线程号：几个工位同时载同一个包时各写各的
                const QString strPart = QStringLiteral("%1.%2.%3.part")
                                            .arg(strPath)
                                            .arg(QCoreApplication::applicationPid())
                                            .arg(reinterpret_cast<quintptr>(QThread::currentThreadId()));
                QFile file(strPart);
                if (!file.open(QIODevice::WriteOnly) || file.write(baWeights) != baWeights.size()) {
                    strErr = QStringLiteral("模型权重写不到临时目录 %1").arg(strDir);
                    return false;
                }
                file.close();
                // 20261126 ZJH 别的线程已经写好了同一个：用它的；否则换上自己的
                if (QFileInfo(strPath).size() == baWeights.size()) {
                    QFile::remove(strPart);
                } else {
                    QFile::remove(strPath);
                    if (!QFile::rename(strPart, strPath) && QFileInfo(strPath).size() != baWeights.size()) {
                        QFile::remove(strPart);
                        strErr = QStringLiteral("模型权重放不进临时目录 %1").arg(strDir);
                        return false;
                    }
                }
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
        // 20261126 ZJH 目标检测这一版还没接
        if (m.strKind == QLatin1String("detect")) {
            return ToolResult::failure(
                tool_status::s_nCalcFailed,
                QStringLiteral("目标检测模型包这一版还不能用（先接了分类、异常检测、缺陷分割）"));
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
    if (m.strKind == QLatin1String("detect")) {
        strErr = QStringLiteral("目标检测模型包这一版还不能用");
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
    if (m.strKind == QLatin1String("detect")) {
        return ToolResult::failure(tool_status::s_nCalcFailed,
                                   QStringLiteral("目标检测模型包这一版还不能用（先接了分类、异常检测、缺陷分割）"));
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
        // 20261126 ZJH 预处理：通道对齐 → 拉伸到输入尺寸 → 转 real → 缩放到值域
        HTuple htChannels;
        CountChannels(hoCrop, &htChannels);
        HObject hoAligned = hoCrop;
        if (m.nChannels == 3 && htChannels.I() == 1) {
            Compose3(hoCrop, hoCrop, hoCrop, &hoAligned);
        } else if (m.nChannels == 1 && htChannels.I() == 3) {
            Rgb1ToGray(hoCrop, &hoAligned);
        }
        HObject hoZoom, hoReal, hoInput;
        ZoomImageSize(hoAligned, &hoZoom, m.nWidth, m.nHeight, "constant");
        ConvertImageType(hoZoom, &hoReal, "real");
        ScaleImage(hoReal, &hoInput, (m.dRangeMax - m.dRangeMin) / 255.0, m.dRangeMin);
        if (ctx.deadline.expired()) {
            return ToolResult::failure(tool_status::s_nTimeout, QStringLiteral("整拍超时"));
        }
        // 20261126 ZJH 推理
        HTuple htSample, htResults;
        CreateDict(&htSample);
        SetDictObject(hoInput, htSample, "image");
        ApplyDlModel(m_pImpl->htModel, htSample, HTuple(), &htResults);
        if (htResults.Length() < 1) {
            return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("推理没有结果"));
        }
        const HTuple htResult = htResults[0];
        // 20261126 ZJH 模型输出（输入尺寸）上的区域 → 原图：按像素中心缩回裁剪图大小，再转回原图，限在区域里
        HTuple htBack;
        HomMat2dIdentity(&htBack);
        HomMat2dTranslate(htBack, 0.5, 0.5, &htBack);
        HomMat2dScale(htBack, static_cast<double>(nCropH) / m.nHeight, static_cast<double>(nCropW) / m.nWidth, 0, 0,
                      &htBack);
        HomMat2dTranslate(htBack, -0.5, -0.5, &htBack);
        HomMat2dCompose(htToImage, htBack, &htBack);
        const auto toImage = [&](const HRegion& hoModel) {
            HObject hoMapped;
            AffineTransRegion(hoModel, &hoMapped, htBack, "nearest_neighbor");
            return HRegion(hoMapped).Intersection(hoRegion);
        };
        const double dMinArea = params.number(QStringLiteral("minArea"), 0);
        // 20261126 ZJH 分类：认出的类、置信度、是不是好类
        if (m.strKind == QLatin1String("classify")) {
            HTuple htIds, htConf;
            GetDictTuple(htResult, "classification_class_ids", &htIds);
            GetDictTuple(htResult, "classification_confidences", &htConf);
            if (htIds.Length() == 0) {
                return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("分类没有结果"));
            }
            const int nIndex = m_pImpl->indexOf(htIds[0].L());  // 20261126 ZJH 置信度最高的那一类
            const double dConf = htConf[0].D();
            const bool bGood = nIndex + 1 == static_cast<int>(params.number(QStringLiteral("goodClass"), 1)) &&
                               dConf >= params.number(QStringLiteral("minConfidence"), 0.5);
            const QString strClass =
                nIndex >= 0 && nIndex < m.listClasses.size() ? m.listClasses[nIndex] : QString::number(htIds[0].L());
            result.listItems = {
                {QStringLiteral("good"), bGood ? 1.0 : 0.0, true, QStringLiteral("是不是好类"), QString()},
                {QStringLiteral("classNo"), static_cast<double>(nIndex + 1), true,
                 QStringLiteral("类别序号（%1）").arg(strClass), QString(), false},
                {QStringLiteral("confidence"), dConf, true, QStringLiteral("置信度"), QString(), false}};
            Graphic text;
            text.eKind = Graphic::Kind::Text;
            text.pt1 = region.ptCenter;
            text.strText = QStringLiteral("%1 %2").arg(strClass).arg(dConf, 0, 'f', 3);
            text.bOk = bGood;
            result.listGraphics.append(text);
            return result;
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
        // 20261126 ZJH 缺陷分割：每类（跳过背景）个数、总面积、最大面积
        HObject hoSegObj;
        GetDictObject(&hoSegObj, htResult, "segmentation_image");
        const HImage hoSeg(hoSegObj);
        for (int i = 1; i < m.listClasses.size(); ++i) {
            const double dId = static_cast<double>(m_pImpl->idAt(i));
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
            result.listItems.append({QStringLiteral("c%1Count").arg(i), static_cast<double>(nCount), true,
                                     QStringLiteral("%1 个数").arg(strName), QString()});
            result.listItems.append({QStringLiteral("c%1Max").arg(i), dMax, true,
                                     QStringLiteral("%1 最大面积").arg(strName), QStringLiteral("px2")});
            result.listItems.append({QStringLiteral("c%1Total").arg(i), totalArea(hoClass), true,
                                     QStringLiteral("%1 总面积").arg(strName), QStringLiteral("px2"), false});
            appendOutlines(hoClass, false, 100, result.listGraphics);
        }
        return result;  // 20261126 ZJH 成功（有没有缺陷由判定判）
    });
}

}  // namespace gw
