// 20261129 ZJH 异常检测工具用例（docs/21）。开头在用例里拿合成的好件图现训一个 HALCON 普通异常检测模型
// （initial_dl_anomaly_medium.hdl，CPU 上训），照标注软件的格式写成模型包（manifest.json + model.hdl），再走：
// 没导入、种类不对的包不收、好件判好坏件判异常（区域落在缺陷上、热力图贴在区域上、转了的区域也对）、
// 包里后处理缺省时分数就是模型给的 anomaly_score（和标注软件一样）、没设区域分数时普通异常检测不出区域、
// 模型包里的后处理（最小面积）照做、参数改面积下限、掩模涂掉缺陷（推理前缩域，模型分数也只算区域里的）、
// 每拍存框图（没模型也存、到张数不存）、存图给标注存的是摆正的区域、预热、没变不重载、CPU 耗时、
// 双阈值往外长、好件底图（扣过底图后分数、区域，底图不对明确报）。
// 标注软件导出的全局上下文异常检测包（GW_DL_PACKAGES 或本机 QuartzDeepLearningTool 的 testdata/_deploy_out）在时
// 加跑：CPU 上出分数，GPU 和 CPU 一致。没有 HALCON 深度学习（授权、库）时整组跳过
#include <HalconCpp.h>
#include <QDir>
#include <QElapsedTimer>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QtTest>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

#include "../../06检测工具/tools/src/AnomalyPost.h"
#include "../../06检测工具/tools/src/AnomalyTool.h"
#include "../../06检测工具/tools/src/DlTool.h"
#include "../../06检测工具/tools/src/HalconSupport.h"
#include "gw/core/Region.h"
#include "gw/tools/Builtin.h"

using namespace gw;
using namespace HalconCpp;

namespace {

constexpr int s_nImageW = 640;       // 20261129 ZJH 合成图宽
constexpr int s_nImageH = 480;       // 20261129 ZJH 合成图高
constexpr int s_nModelSize = 160;    // 20261129 ZJH 模型输入边长（区域 320 × 320 缩一半喂进去）
const QPointF s_ptCenter(320, 240);  // 20261129 ZJH 区域中心
const QPointF s_ptDefect(360, 210);  // 20261129 ZJH 缺陷中心（在区域里，偏右上）

// 20261129 ZJH 一张好件图：细条纹 + 方格纹理 + 噪声（nSeed 不同噪声、整体挪一两个像素）；bDefect 时在 s_ptDefect 加一块
// 14 像素见方的暗斑
ShotImages partImage(quint32 nSeed, bool bDefect, const QPointF& ptDefect = s_ptDefect, int nHalf = 7) {
    QRandomGenerator rng(nSeed);
    const int nShiftX = static_cast<int>(nSeed % 3) - 1;
    const int nShiftY = static_cast<int>((nSeed / 3) % 3) - 1;
    Frame frame;
    frame.nCameraId = 1;
    frame.image = Image::create(s_nImageW, s_nImageH, PixelFormat::Mono8, [&](int, uchar* p, qsizetype nStride) {
        for (int y = 0; y < s_nImageH; ++y) {
            for (int x = 0; x < s_nImageW; ++x) {
                const int xx = x + nShiftX, yy = y + nShiftY;
                double dV = 120 + 25 * std::sin(xx * 0.35) + (((xx / 16) + (yy / 16)) % 2 ? 15 : -15);
                dV += rng.bounded(17) - 8;
                if (bDefect && std::abs(x - ptDefect.x()) < nHalf && std::abs(y - ptDefect.y()) < nHalf) {
                    dV = 25;
                }
                p[y * nStride + x] = static_cast<uchar>(std::clamp(dV, 0.0, 255.0));
            }
        }
    });
    return {frame};
}

// 20261129 ZJH 跑、按按钮
ToolResult runTool(ITool& tool, const ParamSet& params, const ShotImages& images) {
    const Deadline deadline(60000);
    const ToolContext ctx{images, nullptr, Calib{}, 1, deadline, {}, 100, 1, {}, 1};
    return tool.run(ctx, params);
}
ToolResult act(ITool& tool, const QString& strKey, ParamSet& params, const ShotImages& images) {
    const Deadline deadline(60000);
    const ToolContext ctx{images, nullptr, Calib{}, 1, deadline, {}, 100, 1};
    return tool.doAction(strKey, ctx, params, {});
}

// 20261129 ZJH 区域 320 × 320 在图中间
ParamSet baseParams(const AnomalyTool& tool) {
    ParamSet params(JsonNode::object(), tool.params());
    params.set(QStringLiteral("x"), JsonNode::number(s_ptCenter.x()));
    params.set(QStringLiteral("y"), JsonNode::number(s_ptCenter.y()));
    params.set(QStringLiteral("w"), JsonNode::number(320));
    params.set(QStringLiteral("h"), JsonNode::number(320));
    params.set(QStringLiteral("device"), JsonNode::string(QStringLiteral("cpu")));
    return params;
}

// 20261129 ZJH 取输出项；没有返回 NaN
double valueOf(const ToolResult& result, const QString& strKey) {
    for (const ItemValue& item : result.listItems) {
        if (item.strKey == strKey) {
            return item.dValue;
        }
    }
    return std::nan("");
}

// 20261129 ZJH 图上画的异常区域轮廓（红色折线）的点的平均位置；没有返回 (−1, −1)
QPointF outlineCenter(const ToolResult& result) {
    QPointF ptSum;
    int nCount = 0;
    for (const Graphic& g : result.listGraphics) {
        if (g.eKind == Graphic::Kind::Polyline && !g.bOk) {
            for (const QPointF& pt : g.listPoints) {
                ptSum += pt;
                ++nCount;
            }
        }
    }
    return nCount > 0 ? ptSum / nCount : QPointF(-1, -1);
}

// 20261129 ZJH 区域摆正裁出来、缩到模型输入、转 real 缩放到值域（和工具里一样），给训练和量分数用
HImage modelInput(const ShotImages& images, double dRangeMin, double dRangeMax) {
    HImage hoImage;
    toHImage(images[0].image, hoImage);
    HTuple htToCrop;
    VectorAngleToRigid(s_ptCenter.y(), s_ptCenter.x(), 0, (320 - 1) / 2.0, (320 - 1) / 2.0, 0, &htToCrop);
    HObject hoCrop, hoZoom, hoReal, hoScaled;
    AffineTransImageSize(hoImage, &hoCrop, htToCrop, "constant", 320, 320);
    ZoomImageSize(hoCrop, &hoZoom, s_nModelSize, s_nModelSize, "constant");
    ConvertImageType(hoZoom, &hoReal, "real");
    ScaleImage(hoReal, &hoScaled, (dRangeMax - dRangeMin) / 255.0, dRangeMin);
    return HImage(hoScaled);
}

// 20261129 ZJH 分块训练用的块：区域摆正裁出来按 dScale 缩放（缺省 1 = 原分辨率）、转 real 缩放到值域，照分块切法切成模型输入见方的块
// （和工具里一样；docs/21 第 4 节）
QList<HImage> tileInputs(const ShotImages& images, int nOverlap, double dScale = 1.0) {
    HImage hoImage;
    toHImage(images[0].image, hoImage);
    HTuple htToCrop;
    VectorAngleToRigid(s_ptCenter.y(), s_ptCenter.x(), 0, (320 - 1) / 2.0, (320 - 1) / 2.0, 0, &htToCrop);
    HObject hoCrop, hoReal, hoScaled;
    AffineTransImageSize(hoImage, &hoCrop, htToCrop, "constant", 320, 320);
    const int nLength = dlScaledLength(320, dScale);  // 20261129 ZJH 缩放（放大）后的边长
    HObject hoZoomed;
    ZoomImageSize(hoCrop, &hoZoomed, nLength, nLength, "constant");
    ConvertImageType(hoZoomed, &hoReal, "real");
    ScaleImage(hoReal, &hoScaled, 4.0 / 255.0, -2);
    const DlTileAxis axis = dlTileAxis(nLength, s_nModelSize, nOverlap);
    QList<HImage> listTiles;
    for (const int nRow : axis.listStart) {
        for (const int nCol : axis.listStart) {
            HObject hoTile;
            CropPart(hoScaled, &hoTile, nRow, nCol, s_nModelSize, s_nModelSize);
            listTiles << HImage(hoTile);
        }
    }
    return listTiles;
}

// 20261129 ZJH 写一个模型包目录：manifest.json（extra 里的键覆盖缺省的）+ 权重
bool writePackage(const QString& strDir, const QByteArray& baWeights, const QJsonObject& objExtra) {
    QDir().mkpath(strDir);
    QJsonObject obj{{QStringLiteral("qdl_version"), QStringLiteral("1")},
                    {QStringLiteral("name"), QStringLiteral("合成好件")},
                    {QStringLiteral("kind"), QStringLiteral("anomaly")},
                    {QStringLiteral("format"), QStringLiteral("hdl")},
                    {QStringLiteral("precision"), QStringLiteral("float32")},
                    {QStringLiteral("weight_file"), QStringLiteral("model.hdl")},
                    {QStringLiteral("preprocess"), QString()},
                    {QStringLiteral("class_names"), QJsonArray{QStringLiteral("缺陷")}},
                    {QStringLiteral("input_width"), s_nModelSize},
                    {QStringLiteral("input_height"), s_nModelSize},
                    {QStringLiteral("input_channels"), 1},
                    {QStringLiteral("range_min"), -2},
                    {QStringLiteral("range_max"), 2}};
    for (auto it = objExtra.begin(); it != objExtra.end(); ++it) {
        obj.insert(it.key(), it.value());
    }
    QFile fileManifest(QDir(strDir).filePath(QStringLiteral("manifest.json")));
    QFile fileWeights(QDir(strDir).filePath(obj.value(QStringLiteral("weight_file")).toString()));
    return fileManifest.open(QIODevice::WriteOnly) && fileManifest.write(QJsonDocument(obj).toJson()) > 0 &&
           fileWeights.open(QIODevice::WriteOnly) && fileWeights.write(baWeights) == baWeights.size();
}

// 20261129 ZJH 导入一个包
ParamSet imported(AnomalyTool& tool, const QString& strDir, ToolResult& resultOut,
                  const ShotImages& images = partImage(1, false)) {
    ParamSet params = baseParams(tool);
    params.set(QStringLiteral("packageDir"), JsonNode::string(strDir));
    resultOut = act(tool, QStringLiteral("import"), params, images);
    return params;
}

// 20261129 ZJH 标注软件导出的包所在目录（和 tst_dl_tool 一样）
QString packageOf(const QString& strPrefix) {
    QString strRoot = qEnvironmentVariable("GW_DL_PACKAGES");
    if (strRoot.isEmpty()) {
        strRoot = QStringLiteral("E:/DevelopmentTools/QuartzDeepLearningTool/testdata/_deploy_out");
    }
    QDir dir(strRoot);
    for (const QString& strName : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        if (strName.startsWith(strPrefix) &&
            QFileInfo::exists(dir.filePath(strName + QStringLiteral("/manifest.json")))) {
            return dir.filePath(strName);
        }
    }
    return QString();
}

}  // namespace

class TstAnomalyTool : public QObject {
    Q_OBJECT

    bool m_bReady = false;    // 20261129 ZJH 训出了模型（本机 HALCON 深度学习能用）
    QString m_strWhy;         // 20261129 ZJH 训不出的原因
    QTemporaryDir m_tmp;      // 20261129 ZJH 模型包放这里
    QByteArray m_baWeights;   // 20261129 ZJH 训好的模型
    double m_dThreshold = 0;  // 20261129 ZJH 好件最高分和坏件最低分的中点
    double m_dOkMax = 0;      // 20261129 ZJH 好件最高分
    double m_dNgMin = 0;      // 20261129 ZJH 坏件最低分
    double m_dSegRef = 0;     // 20261129 ZJH 异常图像素分数：好件最亮像素和坏件最亮像素的中点（当异常区域的分数）
    HTuple m_htModel;         // 20261129 ZJH 训好的模型（量分数对账用）
    HTuple m_htCpu;           // 20261129 ZJH CPU 设备
    QByteArray m_baTiled;     // 20261129 ZJH 分块训的模型（区域图原分辨率切 160 见方的块，重叠 40）

    QString packageDir(const QString& strName) const { return m_tmp.filePath(strName); }

private Q_SLOTS:
    // 20261129 ZJH 现训一个普通异常检测模型：12 张好件图，CPU，最多 15 轮；量好件、坏件的分数定线
    void initTestCase() {
        QString strWhy;
        if (!toolsHaveHalcon() || !halconRuntimeOk(strWhy)) {
            m_strWhy = QStringLiteral("本机没有 HALCON：") + strWhy;
            return;
        }
        try {
            HTuple htModel, htCpus;
            ReadDlModel("initial_dl_anomaly_medium.hdl", &htModel);
            SetDlModelParam(htModel, "image_width", s_nModelSize);
            SetDlModelParam(htModel, "image_height", s_nModelSize);
            SetDlModelParam(htModel, "image_num_channels", 1);
            SetDlModelParam(htModel, "complexity", 15);
            QueryAvailableDlDevices(HTuple("runtime"), HTuple("cpu"), &htCpus);
            if (htCpus.Length() == 0) {
                m_strWhy = QStringLiteral("HALCON 深度学习认不到 CPU");
                return;
            }
            SetDlModelParam(htModel, "device", htCpus[0]);
            m_htModel = htModel;
            m_htCpu = htCpus[0];
        } catch (const HException& ex) {
            m_strWhy =
                QStringLiteral("HALCON 深度学习用不了（%1）").arg(QString::fromWCharArray(ex.ErrorMessage().TextW()));
            return;
        }
        // 20261129 ZJH 模型载得起来以后训不出、分不开就是用例失败，不能当“没有深度学习”跳过
        try {
            HTuple htModel = m_htModel;
            HTuple htMin, htMax;
            GetDlModelParam(htModel, "image_range_min", &htMin);
            GetDlModelParam(htModel, "image_range_max", &htMax);
            QCOMPARE(htMin.D(), -2.0);  // 20261129 ZJH 包里写的值域要和模型一样
            QCOMPARE(htMax.D(), 2.0);
            HTuple htSamples;
            for (quint32 i = 0; i < 12; ++i) {
                HTuple htSample;
                CreateDict(&htSample);
                SetDictObject(modelInput(partImage(100 + i, false), -2, 2), htSample, "image");
                htSamples.Append(htSample);
            }
            HTuple htParam, htResult;
            CreateDict(&htParam);
            SetDictTuple(htParam, "max_num_epochs", 15);
            SetDictTuple(htParam, "error_threshold", 0.001);
            SetDictTuple(htParam, "domain_ratio", 0.25);
            // 20261129 ZJH 12 张 160 × 160 时正则噪声 0.05 ~ 0.4 都报 #7882，0.5 起训得出，1.0 离失败边最远
            SetDictTuple(htParam, "regularization_noise", 1.0);
            QElapsedTimer timer;
            timer.start();
            TrainDlModelAnomalyDataset(htModel, htSamples, htParam, &htResult);
            qInfo() << "训练普通异常检测（CPU，12 张 160 × 160）" << timer.elapsed() << "ms";
            // 20261129 ZJH 好件（没见过的 6 张）、坏件（6 张）的分数
            // 20261129 ZJH 模型分数，和异常图上最亮的像素（两个不是一把尺子）
            const auto scoreOf = [&](const ShotImages& images, double& dPixMax) {
                HTuple htSample, htOut, htScore, htMin2, htMax2, htRange;
                CreateDict(&htSample);
                SetDictObject(modelInput(images, -2, 2), htSample, "image");
                ApplyDlModel(htModel, htSample, HTuple(), &htOut);
                GetDictTuple(htOut[0], "anomaly_score", &htScore);
                HObject hoMap;
                GetDictObject(&hoMap, htOut[0], "anomaly_image");
                MinMaxGray(hoMap, hoMap, 0, &htMin2, &htMax2, &htRange);
                dPixMax = htMax2.D();
                return htScore.D();
            };
            m_dOkMax = -1e30;
            m_dNgMin = 1e30;
            double dOkPixMax = -1e30, dNgPixMin = 1e30;
            for (quint32 i = 0; i < 6; ++i) {
                double dPix = 0;
                m_dOkMax = std::max(m_dOkMax, scoreOf(partImage(200 + i, false), dPix));
                dOkPixMax = std::max(dOkPixMax, dPix);
                m_dNgMin = std::min(m_dNgMin, scoreOf(partImage(300 + i, true), dPix));
                dNgPixMin = std::min(dNgPixMin, dPix);
            }
            qInfo() << "好件最高分" << m_dOkMax << "坏件最低分" << m_dNgMin << "；最亮像素：好件最高" << dOkPixMax
                    << "坏件最低" << dNgPixMin;
            QVERIFY2(m_dNgMin > m_dOkMax, "合成的坏件和好件分不开：训练没训出来");
            QVERIFY2(dNgPixMin > dOkPixMax, "异常图上坏件最亮的像素不比好件亮：区域切不出来");
            m_dThreshold = (m_dOkMax + m_dNgMin) / 2;
            m_dSegRef = (dOkPixMax + dNgPixMin) / 2;
            const QString strFile = m_tmp.filePath(QStringLiteral("trained.hdl"));
            WriteDlModel(htModel, HString(reinterpret_cast<const wchar_t*>(strFile.utf16())));
            QFile file(strFile);
            QVERIFY(file.open(QIODevice::ReadOnly));
            m_baWeights = file.readAll();
            // 20261129 ZJH 分块训一个：同样 12 张好件，每张切 9 块（320 = 0、120、160 起的三块），块按原分辨率
            HTuple htTiled;
            ReadDlModel("initial_dl_anomaly_medium.hdl", &htTiled);
            SetDlModelParam(htTiled, "image_width", s_nModelSize);
            SetDlModelParam(htTiled, "image_height", s_nModelSize);
            SetDlModelParam(htTiled, "image_num_channels", 1);
            SetDlModelParam(htTiled, "complexity", 15);
            SetDlModelParam(htTiled, "device", m_htCpu);
            HTuple htTileSamples;
            for (quint32 i = 0; i < 12; ++i) {
                for (const HImage& hoTile : tileInputs(partImage(100 + i, false), 40)) {
                    HTuple htSample;
                    CreateDict(&htSample);
                    SetDictObject(hoTile, htSample, "image");
                    htTileSamples.Append(htSample);
                }
            }
            timer.restart();
            HTuple htTileResult;
            TrainDlModelAnomalyDataset(htTiled, htTileSamples, htParam, &htTileResult);
            qInfo() << "分块训练普通异常检测（CPU，12 张 × 9 块 160 × 160）" << timer.elapsed() << "ms";
            const QString strTiledFile = m_tmp.filePath(QStringLiteral("tiled.hdl"));
            WriteDlModel(htTiled, HString(reinterpret_cast<const wchar_t*>(strTiledFile.utf16())));
            QFile fileTiled(strTiledFile);
            QVERIFY(fileTiled.open(QIODevice::ReadOnly));
            m_baTiled = fileTiled.readAll();
        } catch (const HException& ex) {
            QFAIL(qPrintable(
                QStringLiteral("训普通异常检测失败（%1）").arg(QString::fromWCharArray(ex.ErrorMessage().TextW()))));
        }
        QVERIFY(writePackage(packageDir(QStringLiteral("plain")), m_baWeights,
                             {{QStringLiteral("anomaly_threshold"), m_dThreshold}}));
        m_bReady = true;
    }

    // 20261129 ZJH 工具库里有，在「检测」那一类
    void registered() {
        ToolRegistry registry;
        QString strErr;
        QVERIFY2(registerBuiltinTools(registry, strErr), qPrintable(strErr));
        const ToolTypeInfo* pInfo = registry.find(QStringLiteral("anomaly"));
        QVERIFY(pInfo);
        QCOMPARE(pInfo->strName, QStringLiteral("异常检测"));
        QCOMPARE(pInfo->strCategory, QStringLiteral("检测"));
        QVERIFY(!pInfo->strTip.isEmpty());
    }

    // 20261129 ZJH 没导入：报“还没训练”说清怎么办；没模型也照样不能报成成功
    void notImported() {
        if (!toolsHaveHalcon()) {
            QSKIP("本机没有 HALCON");
        }
        AnomalyTool tool;
        const ToolResult result = runTool(tool, baseParams(tool), partImage(1, false));
        QCOMPARE(result.nStatus, tool_status::s_nNotTrained);
        QVERIFY2(result.strReason.contains(QStringLiteral("导入模型包")), qPrintable(result.strReason));
        QString strErr;
        QVERIFY(!tool.warmUp(baseParams(tool), strErr));
        QVERIFY2(strErr.contains(QStringLiteral("导入模型包")), qPrintable(strErr));
    }

    // 20261129 ZJH 种类、格式不对的包不收，原来导入的照旧
    void rejectsOtherPackages() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        AnomalyTool tool;
        ToolResult result;
        ParamSet params = imported(tool, packageDir(QStringLiteral("plain")), result);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        const QString strHash = params.text(QStringLiteral("weightsHash"));
        QVERIFY(!strHash.isEmpty());
        QVERIFY(
            writePackage(packageDir(QStringLiteral("classify")), QByteArray(64, 'x'),
                         {{QStringLiteral("kind"), QStringLiteral("classify")},
                          {QStringLiteral("class_names"), QJsonArray{QStringLiteral("好"), QStringLiteral("坏")}}}));
        params.set(QStringLiteral("packageDir"), JsonNode::string(packageDir(QStringLiteral("classify"))));
        result = act(tool, QStringLiteral("import"), params, partImage(1, false));
        QVERIFY(!result.ok());
        QVERIFY2(result.strReason.contains(QStringLiteral("只收异常检测")), qPrintable(result.strReason));
        QCOMPARE(params.text(QStringLiteral("weightsHash")), strHash);
        QVERIFY(writePackage(packageDir(QStringLiteral("onnx")), QByteArray(64, 'x'),
                             {{QStringLiteral("format"), QStringLiteral("onnx")},
                              {QStringLiteral("weight_file"), QStringLiteral("model.onnx")},
                              {QStringLiteral("anomaly_threshold"), 1.0}}));
        params.set(QStringLiteral("packageDir"), JsonNode::string(packageDir(QStringLiteral("onnx"))));
        result = act(tool, QStringLiteral("import"), params, partImage(1, false));
        QVERIFY2(result.strReason.contains(QStringLiteral("hdl")), qPrintable(result.strReason));
        QCOMPARE(params.text(QStringLiteral("weightsHash")), strHash);
        // 20261129 ZJH 原来那个照旧能跑
        QVERIFY(runTool(tool, params, partImage(2, false)).ok());
    }

    // 20261129 ZJH 好件判好、坏件判异常；区域落在缺陷上；热力图贴在区域上；不重载；CPU 耗时；预热
    void okAndDefect() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        AnomalyTool tool;
        ToolResult result;
        ParamSet params = imported(tool, packageDir(QStringLiteral("plain")), result);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY2(tool.deviceText().startsWith(QStringLiteral("CPU")), qPrintable(tool.deviceText()));
        QCOMPARE(params.text(QStringLiteral("kind")), QStringLiteral("anomaly"));
        QVERIFY(params.text(QStringLiteral("packageDir")).isEmpty());  // 20261129 ZJH 不记本机路径
        // 20261129 ZJH 包里没设区域分数：普通异常检测不出区域（判异常的分数和像素不是一把尺子），照样判得出
        const ToolResult bare = runTool(tool, params, partImage(500, true));
        QVERIFY2(bare.ok(), qPrintable(bare.strReason));
        QCOMPARE(valueOf(bare, QStringLiteral("over")), 1.0);
        QCOMPARE(valueOf(bare, QStringLiteral("count")), 0.0);
        QVERIFY(std::any_of(bare.listGraphics.begin(), bare.listGraphics.end(),
                            [](const Graphic& g) { return g.eKind == Graphic::Kind::Heatmap; }));
        // 20261129 ZJH 填了面积下限没有区域分数：明确报
        ParamSet noSeg = params;
        noSeg.set(QStringLiteral("minArea"), JsonNode::number(10));
        const ToolResult noSegResult = runTool(tool, noSeg, partImage(500, true));
        QVERIFY(!noSegResult.ok());
        QVERIFY2(noSegResult.strReason.contains(QStringLiteral("异常区域的分数")), qPrintable(noSegResult.strReason));
        params.set(QStringLiteral("segThreshold"), JsonNode::number(m_dSegRef));
        for (quint32 i = 0; i < 4; ++i) {
            const ToolResult ok = runTool(tool, params, partImage(400 + i, false));
            QVERIFY2(ok.ok(), qPrintable(ok.strReason));
            QCOMPARE(valueOf(ok, QStringLiteral("over")), 0.0);
            QVERIFY(valueOf(ok, QStringLiteral("score")) <= m_dThreshold);
            const ToolResult ng = runTool(tool, params, partImage(500 + i, true));
            QVERIFY2(ng.ok(), qPrintable(ng.strReason));
            QCOMPARE(valueOf(ng, QStringLiteral("over")), 1.0);
            QVERIFY(valueOf(ng, QStringLiteral("area")) > 0);
            QVERIFY(valueOf(ng, QStringLiteral("count")) >= 1);
            const QPointF ptAt = outlineCenter(ng);
            QVERIFY2(QLineF(ptAt, s_ptDefect).length() < 20,
                     qPrintable(QStringLiteral("异常区域在 (%1, %2)").arg(ptAt.x()).arg(ptAt.y())));
        }
        QCOMPARE(tool.loadCount(), 1);
        // 20261129 ZJH 包里后处理缺省：分数就是模型给的 anomaly_score（和标注软件评估的一样），不从异常图重算
        const std::pair<quint32, bool> arrCases[] = {{450, false}, {550, true}};
        for (const auto& [nSeed, bDefect] : arrCases) {
            const ShotImages images = partImage(nSeed, bDefect);
            HTuple htSample, htOut, htScore;
            CreateDict(&htSample);
            SetDictObject(modelInput(images, -2, 2), htSample, "image");
            ApplyDlModel(m_htModel, htSample, HTuple(), &htOut);
            GetDictTuple(htOut[0], "anomaly_score", &htScore);
            const double dTool = valueOf(runTool(tool, params, images), QStringLiteral("score"));
            QVERIFY2(std::abs(dTool - htScore.D()) < 1e-6,
                     qPrintable(QStringLiteral("工具 %1，模型 %2").arg(dTool).arg(htScore.D())));
        }
        // 20261129 ZJH 是否异常缺省判 0 ~ 0，导入了包就能判
        const ToolResult ng = runTool(tool, params, partImage(600, true));
        const auto itOver = std::find_if(ng.listItems.begin(), ng.listItems.end(),
                                         [](const ItemValue& v) { return v.strKey == QStringLiteral("over"); });
        QVERIFY(itOver != ng.listItems.end() && itOver->bJudgeByDefault && itOver->optDefaultLo == 0.0 &&
                itOver->optDefaultHi == 0.0);
        // 20261129 ZJH 热力图：异常图那么大（160 × 160），三个角是区域的左上、右上、左下（按像素边）
        const auto itHeat = std::find_if(ng.listGraphics.begin(), ng.listGraphics.end(),
                                         [](const Graphic& g) { return g.eKind == Graphic::Kind::Heatmap; });
        QVERIFY(itHeat != ng.listGraphics.end());
        QCOMPARE(itHeat->nHeatW, s_nModelSize);
        QCOMPARE(itHeat->nHeatH, s_nModelSize);
        QCOMPARE(itHeat->baHeat.size(), static_cast<qsizetype>(s_nModelSize) * s_nModelSize);
        QCOMPARE(itHeat->listPoints.size(), 3);
        // 20261129 ZJH 区域中心 (320, 240)、320 宽：裁剪图第一个像素中心在 (160.5, 80.5)，左上边在 (160, 80)
        QVERIFY(QLineF(itHeat->listPoints[0], QPointF(160, 80)).length() < 1e-6);
        QVERIFY(QLineF(itHeat->listPoints[1], QPointF(480, 80)).length() < 1e-6);
        QVERIFY(QLineF(itHeat->listPoints[2], QPointF(160, 400)).length() < 1e-6);
        // 20261129 ZJH 缺陷那一处热力图到了区域分数（≥ 128），角上的好地方没到
        const int nDx = static_cast<int>((s_ptDefect.x() - 160) / 2), nDy = static_cast<int>((s_ptDefect.y() - 80) / 2);
        int nPeak = 0;  // 20261129 ZJH 缺陷周围 5 × 5 里最热的
        for (int dy = -2; dy <= 2; ++dy) {
            for (int dx = -2; dx <= 2; ++dx) {
                nPeak = std::max(
                    nPeak,
                    static_cast<int>(static_cast<unsigned char>(itHeat->baHeat[(nDy + dy) * s_nModelSize + nDx + dx])));
            }
        }
        QVERIFY2(nPeak >= 128, qPrintable(QStringLiteral("缺陷处热力图 %1").arg(nPeak)));
        QVERIFY(static_cast<unsigned char>(itHeat->baHeat[10 * s_nModelSize + 10]) < 128);
        // 20261129 ZJH 只画异常区域：没有热力图
        ParamSet outline = params;
        outline.set(QStringLiteral("show"), JsonNode::string(QStringLiteral("outline")));
        const ToolResult noHeat = runTool(tool, outline, partImage(600, true));
        QVERIFY(std::none_of(noHeat.listGraphics.begin(), noHeat.listGraphics.end(),
                             [](const Graphic& g) { return g.eKind == Graphic::Kind::Heatmap; }));
        // 20261129 ZJH 耗时（CPU，取图到画图的整个工具）
        QElapsedTimer timer;
        timer.start();
        for (int i = 0; i < 10; ++i) {
            runTool(tool, params, partImage(700, true));
        }
        qInfo() << "异常检测（CPU，160 × 160）每次" << timer.elapsed() / 10.0 << "ms，其中推理" << tool.lastInferMs()
                << "ms";
        // 20261129 ZJH 预热：载好了照样过；换一个新工具预热要载一次
        QString strErr;
        AnomalyTool fresh;
        QVERIFY2(fresh.warmUp(params, strErr), qPrintable(strErr));
        QCOMPARE(fresh.loadCount(), 1);
    }

    // 20261129 ZJH 件转了 30°（整张图绕区域中心转）、区域也转 30°：摆正后和训练时一样，照样认出、位置对
    void rotatedRegion() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        AnomalyTool tool;
        ToolResult result;
        ParamSet params = imported(tool, packageDir(QStringLiteral("plain")), result);
        params.set(QStringLiteral("angle"), JsonNode::number(30));
        params.set(QStringLiteral("segThreshold"), JsonNode::number(m_dSegRef));
        // 20261129 ZJH 转图：和工具摆正时同一个约定（HALCON 的角度，逆时针为正）
        const auto rotated = [](const ShotImages& images, QPointF& ptDefectOut) {
            HImage hoImage;
            toHImage(images[0].image, hoImage);
            HTuple htHom, htRow, htCol;
            HomMat2dIdentity(&htHom);
            HomMat2dRotate(htHom, 30 * std::numbers::pi / 180.0, s_ptCenter.y(), s_ptCenter.x(), &htHom);
            HObject hoRot;
            AffineTransImage(hoImage, &hoRot, htHom, "constant", "false");
            AffineTransPoint2d(htHom, s_ptDefect.y(), s_ptDefect.x(), &htRow, &htCol);
            ptDefectOut = QPointF(htCol.D(), htRow.D());
            Frame frame;
            frame.nCameraId = 1;
            frame.image = fromHImage(HImage(hoRot));
            return ShotImages{frame};
        };
        QPointF ptDefect;
        const ToolResult ng = runTool(tool, params, rotated(partImage(800, true), ptDefect));
        QVERIFY2(ng.ok(), qPrintable(ng.strReason));
        QCOMPARE(valueOf(ng, QStringLiteral("over")), 1.0);
        const QPointF ptAt = outlineCenter(ng);
        QVERIFY2(QLineF(ptAt, ptDefect).length() < 20, qPrintable(QStringLiteral("异常区域在 (%1, %2)，缺陷在 (%3, %4)")
                                                                      .arg(ptAt.x())
                                                                      .arg(ptAt.y())
                                                                      .arg(ptDefect.x())
                                                                      .arg(ptDefect.y())));
        // 20261129 ZJH 转过的好件（转图插值把噪声抹平了一点）：分数记下来看，不判
        QPointF ptUnused;
        const ToolResult ok = runTool(tool, params, rotated(partImage(801, false), ptUnused));
        qInfo() << "转了 30° 的好件分数" << valueOf(ok, QStringLiteral("score")) << "线" << m_dThreshold;
    }

    // 20261129 ZJH 模型包里的后处理照做（设了就从异常图重算，线在像素分数上）：最小面积大过缺陷时判好；
    // 参数里的面积下限（原图像素）也管用；包里没有判异常的分数又没填：明确报
    void postFromPackage() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        QVERIFY(writePackage(packageDir(QStringLiteral("post")), m_baWeights,
                             {{QStringLiteral("anomaly_threshold"), m_dSegRef},
                              {QStringLiteral("anomaly_post"), QJsonObject{{QStringLiteral("seg_threshold"), m_dSegRef},
                                                                           {QStringLiteral("min_area"), 5000},
                                                                           {QStringLiteral("tolerance"), 0.0}}}}));
        AnomalyTool tool;
        ToolResult result;
        ParamSet params = imported(tool, packageDir(QStringLiteral("post")), result);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        const ToolResult ng = runTool(tool, params, partImage(900, true));
        QVERIFY2(ng.ok(), qPrintable(ng.strReason));
        QCOMPARE(valueOf(ng, QStringLiteral("over")), 0.0);
        QCOMPARE(valueOf(ng, QStringLiteral("count")), 0.0);
        // 20261129 ZJH 参数里填面积下限 1 像素：盖过包里的 5000，又判异常
        params.set(QStringLiteral("minArea"), JsonNode::number(1));
        QCOMPARE(valueOf(runTool(tool, params, partImage(900, true)), QStringLiteral("over")), 1.0);
        // 20261129 ZJH 包里设了后处理：分数是重算的像素分数，和模型给的不一样
        QVERIFY(valueOf(runTool(tool, params, partImage(900, true)), QStringLiteral("score")) > m_dSegRef);
        // 20261129 ZJH 缺省的包、填区域分数和 40000 原图像素（= 异常图上 10000 像素）：一块不剩，判好
        AnomalyTool tool2;
        ParamSet plain = imported(tool2, packageDir(QStringLiteral("plain")), result);
        QCOMPARE(valueOf(runTool(tool2, plain, partImage(900, true)), QStringLiteral("over")), 1.0);
        plain.set(QStringLiteral("segThreshold"), JsonNode::number(m_dSegRef));
        plain.set(QStringLiteral("minArea"), JsonNode::number(40000));
        QCOMPARE(valueOf(runTool(tool2, plain, partImage(900, true)), QStringLiteral("over")), 0.0);
        // 20261129 ZJH 包里没有线、也没填：不能当 0 判
        QVERIFY(writePackage(packageDir(QStringLiteral("nothreshold")), m_baWeights, {}));
        AnomalyTool tool3;
        ParamSet none = imported(tool3, packageDir(QStringLiteral("nothreshold")), result);
        QVERIFY(!result.ok());
        QVERIFY2(result.strReason.contains(QStringLiteral("判异常的分数")), qPrintable(result.strReason));
        none.set(QStringLiteral("scoreThreshold"), JsonNode::number(m_dThreshold));
        QCOMPARE(valueOf(runTool(tool3, none, partImage(900, true)), QStringLiteral("over")), 1.0);
    }

    // 20261129 ZJH 掩模涂掉缺陷：判好（推理前缩了域，模型给的分数也只算区域里的，比没涂时低）
    void maskExcludes() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        AnomalyTool tool;
        ToolResult result;
        ParamSet params = imported(tool, packageDir(QStringLiteral("plain")), result);
        const ToolResult whole = runTool(tool, params, partImage(901, true));
        QCOMPARE(valueOf(whole, QStringLiteral("over")), 1.0);
        const QPointF ptLocal = s_ptDefect - s_ptCenter;
        // 20261129 ZJH 涂的要比缺陷大出一圈：缩域只管分数算哪里，涂掉的像素照样喂进网络，缺陷附近的分数还是高
        // （电脑上量：14 像素的缺陷，涂半径 15 分数不变，30 降一点，45 起才到线下，60 离线最远）
        params.set(QStringLiteral("mask"), regionMaskParam({{ptLocal, 60, false}}));
        const ToolResult masked = runTool(tool, params, partImage(901, true));
        QVERIFY2(masked.ok(), qPrintable(masked.strReason));
        QCOMPARE(valueOf(masked, QStringLiteral("over")), 0.0);
        QVERIFY(valueOf(masked, QStringLiteral("score")) < valueOf(whole, QStringLiteral("score")));
        // 20261129 ZJH 热力图涂掉的地方透明
        const auto itHeat = std::find_if(masked.listGraphics.begin(), masked.listGraphics.end(),
                                         [](const Graphic& g) { return g.eKind == Graphic::Kind::Heatmap; });
        QVERIFY(itHeat != masked.listGraphics.end());
        const int nDx = static_cast<int>((s_ptDefect.x() - 160) / 2), nDy = static_cast<int>((s_ptDefect.y() - 80) / 2);
        QCOMPARE(static_cast<unsigned char>(itHeat->baHeat[nDy * s_nModelSize + nDx]), static_cast<unsigned char>(0));
    }

    // 20261129 ZJH 每拍存框图：没导入也存（结果照样报还没训练）；存的是区域那么大；到了张数不存；没选目录明确报
    void collect() {
        if (!toolsHaveHalcon()) {
            QSKIP("本机没有 HALCON");
        }
        QTemporaryDir dir;
        AnomalyTool tool;
        ParamSet params = baseParams(tool);
        params.set(QStringLiteral("collect"), JsonNode::string(QStringLiteral("all")));
        const ToolResult noDir = runTool(tool, params, partImage(1, false));
        QVERIFY(!noDir.ok());
        QVERIFY2(noDir.strReason.contains(QStringLiteral("存图给标注的目录")), qPrintable(noDir.strReason));
        params.set(QStringLiteral("labelDir"), JsonNode::string(dir.filePath(QStringLiteral("攒图"))));
        params.set(QStringLiteral("collectMax"), JsonNode::number(2));
        for (quint32 i = 0; i < 4; ++i) {
            const ToolResult result = runTool(tool, params, partImage(i, false));
            QCOMPARE(result.nStatus, tool_status::s_nNotTrained);
        }
        const QStringList listFiles =
            QDir(dir.filePath(QStringLiteral("攒图"))).entryList({QStringLiteral("*.png")}, QDir::Files);
        QCOMPARE(listFiles.size(), 2);
        const QImage img(QDir(dir.filePath(QStringLiteral("攒图"))).filePath(listFiles.first()));
        QCOMPARE(img.size(), QSize(320, 320));
        // 20261129 ZJH 〔存图给标注〕：转了的区域存摆正的那一块
        params.set(QStringLiteral("w"), JsonNode::number(200));
        params.set(QStringLiteral("h"), JsonNode::number(120));
        params.set(QStringLiteral("angle"), JsonNode::number(20));
        params.set(QStringLiteral("labelDir"), JsonNode::string(dir.filePath(QStringLiteral("按钮"))));
        const ToolResult saved = act(tool, QStringLiteral("saveLabel"), params, partImage(1, false));
        QVERIFY2(saved.ok(), qPrintable(saved.strReason));
        const QStringList listSaved =
            QDir(dir.filePath(QStringLiteral("按钮"))).entryList({QStringLiteral("*.png")}, QDir::Files);
        QCOMPARE(listSaved.size(), 1);
        QCOMPARE(QImage(QDir(dir.filePath(QStringLiteral("按钮"))).filePath(listSaved.first())).size(),
                 QSize(200, 120));
    }

    // 20261129 ZJH 只存判好的：坏件不存
    void collectOkOnly() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        QTemporaryDir dir;
        AnomalyTool tool;
        ToolResult result;
        ParamSet params = imported(tool, packageDir(QStringLiteral("plain")), result);
        params.set(QStringLiteral("collect"), JsonNode::string(QStringLiteral("ok")));
        params.set(QStringLiteral("labelDir"), JsonNode::string(dir.path()));
        runTool(tool, params, partImage(1000, false));
        runTool(tool, params, partImage(1001, true));
        runTool(tool, params, partImage(1002, false));
        QCOMPARE(QDir(dir.path()).entryList({QStringLiteral("*.png")}, QDir::Files).size(), 2);
    }

    // 20261129 ZJH 分块的包（docs/21 第 4 节）：区域图按原分辨率切块逐块推理，异常图拼回区域那么大，分数取各块最大；
    // 好件坏件分得开；热力图盖住整个区域；比一块小的区域补边能跑；掩模涂掉缺陷判好；深度学习工具不收；
    // 小缺陷（5 像素）整图缩放和分块的分数记下来对比
    void tiledPackage() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        const QJsonObject objTiling{
            {QStringLiteral("scale"), 1.0}, {QStringLiteral("tile"), s_nModelSize}, {QStringLiteral("overlap"), 40}};
        QVERIFY(writePackage(packageDir(QStringLiteral("tiled")), m_baTiled,
                             {{QStringLiteral("qdl_version"), QStringLiteral("2")},
                              {QStringLiteral("anomaly_threshold"), 1e6},
                              {QStringLiteral("tiling"), objTiling}}));
        AnomalyTool tool;
        ToolResult result;
        ParamSet params = imported(tool, packageDir(QStringLiteral("tiled")), result);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        // 20261129 ZJH 分数：好件、坏件各 6 张
        const auto scoreOf = [&](const ParamSet& p, const ShotImages& images) {
            const ToolResult r = runTool(tool, p, images);
            return r.ok() ? valueOf(r, QStringLiteral("score")) : std::nan("");
        };
        double dOkMax = -1e30, dNgMin = 1e30;
        for (quint32 i = 0; i < 6; ++i) {
            dOkMax = std::max(dOkMax, scoreOf(params, partImage(1100 + i, false)));
            dNgMin = std::min(dNgMin, scoreOf(params, partImage(1200 + i, true)));
        }
        qInfo() << "分块：好件最高分" << dOkMax << "坏件最低分" << dNgMin << "推理（9 块）" << tool.lastInferMs()
                << "ms";
        QVERIFY2(dNgMin > dOkMax, "分块的包好件坏件分不开");
        const double dLine = (dOkMax + dNgMin) / 2;
        params.set(QStringLiteral("scoreThreshold"), JsonNode::number(dLine));
        const ToolResult ng = runTool(tool, params, partImage(1300, true));
        QVERIFY2(ng.ok(), qPrintable(ng.strReason));
        QCOMPARE(valueOf(ng, QStringLiteral("over")), 1.0);
        QCOMPARE(valueOf(runTool(tool, params, partImage(1301, false)), QStringLiteral("over")), 0.0);
        // 20261129 ZJH 热力图：拼回的异常图和区域一样大（缩放 1），角还是区域的三个角
        const auto itHeat = std::find_if(ng.listGraphics.begin(), ng.listGraphics.end(),
                                         [](const Graphic& g) { return g.eKind == Graphic::Kind::Heatmap; });
        QVERIFY(itHeat != ng.listGraphics.end());
        QCOMPARE(itHeat->nHeatW, 320);
        QCOMPARE(itHeat->nHeatH, 320);
        QVERIFY(QLineF(itHeat->listPoints[0], QPointF(160, 80)).length() < 1e-6);
        QVERIFY(QLineF(itHeat->listPoints[2], QPointF(160, 400)).length() < 1e-6);
        // 20261129 ZJH 掩模涂掉缺陷（涂大一圈）：判好
        ParamSet masked = params;
        masked.set(QStringLiteral("mask"), regionMaskParam({{s_ptDefect - s_ptCenter, 60, false}}));
        const ToolResult maskedResult = runTool(tool, masked, partImage(1300, true));
        QVERIFY2(maskedResult.ok(), qPrintable(maskedResult.strReason));
        QCOMPARE(valueOf(maskedResult, QStringLiteral("over")), 0.0);
        // 20261129 ZJH 区域 200 × 120：高比一块小，下边补 0，补的那片不算分、能跑出结果。分数只记下来不判：这个模型是拿
        // 320 × 320 的区域训的，没见过补边（电脑上量：补边的好件 0.246，线 0.12），现场区域定了再攒图，补边的块训练时
        // 也有，模型才认得（docs/21 第 4 节）
        ParamSet small = params;
        small.set(QStringLiteral("w"), JsonNode::number(200));
        small.set(QStringLiteral("h"), JsonNode::number(120));
        const ToolResult smallResult = runTool(tool, small, partImage(1400, false));
        QVERIFY2(smallResult.ok(), qPrintable(smallResult.strReason));
        qInfo() << "补边的好件（没拿这个大小训）分数" << valueOf(smallResult, QStringLiteral("score")) << "线" << dLine;
        // 20261129 ZJH 深度学习工具不收分块的异常检测包
        DlTool dl;
        ParamSet dlParams(JsonNode::object(), dl.params());
        dlParams.set(QStringLiteral("packageDir"), JsonNode::string(packageDir(QStringLiteral("tiled"))));
        const ToolResult dlResult = act(dl, QStringLiteral("import"), dlParams, partImage(1, false));
        QVERIFY(!dlResult.ok());
        QVERIFY2(dlResult.strReason.contains(QStringLiteral("「异常检测」工具")), qPrintable(dlResult.strReason));
        // 20261129 ZJH 小缺陷（5 像素见方）：整图缩放的包和分块的包各自离线多远（分数 / 线），记下来看
        AnomalyTool whole;
        const ParamSet wholeParams = imported(whole, packageDir(QStringLiteral("plain")), result);
        for (quint32 i = 0; i < 4; ++i) {
            const ShotImages tiny = partImage(1500 + i, true, s_ptDefect, 3);
            const double dWhole = valueOf(runTool(whole, wholeParams, tiny), QStringLiteral("score")) / m_dThreshold;
            const double dTiled = scoreOf(params, tiny) / dLine;
            qInfo() << "5 像素缺陷 分数 / 线：整图缩放" << dWhole << "分块" << dTiled;
        }
    }

    // 20261129 ZJH 3 像素的缺陷（用户要抓的最小）：整图缩放、分块原分辨率、分块放大 2 倍各离线多远（分数 / 线，> 1 才抓得到）。
    // 放大 2 倍要另训一个（每张 640 × 640 切 25 块）。只记数不判：合成图和现场图差得远，拿来定块大小和缩放
    void tinyDefects() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        QByteArray baZoom;
        try {
            HTuple htZoom, htParam, htResult;
            ReadDlModel("initial_dl_anomaly_medium.hdl", &htZoom);
            SetDlModelParam(htZoom, "image_width", s_nModelSize);
            SetDlModelParam(htZoom, "image_height", s_nModelSize);
            SetDlModelParam(htZoom, "image_num_channels", 1);
            SetDlModelParam(htZoom, "complexity", 15);
            SetDlModelParam(htZoom, "device", m_htCpu);
            HTuple htSamples;
            for (quint32 i = 0; i < 12; ++i) {
                for (const HImage& hoTile : tileInputs(partImage(100 + i, false), 40, 2.0)) {
                    HTuple htSample;
                    CreateDict(&htSample);
                    SetDictObject(hoTile, htSample, "image");
                    htSamples.Append(htSample);
                }
            }
            CreateDict(&htParam);
            SetDictTuple(htParam, "max_num_epochs", 15);
            SetDictTuple(htParam, "error_threshold", 0.001);
            SetDictTuple(htParam, "domain_ratio", 0.25);
            SetDictTuple(htParam, "regularization_noise", 1.0);
            QElapsedTimer timer;
            timer.start();
            TrainDlModelAnomalyDataset(htZoom, htSamples, htParam, &htResult);
            qInfo() << "放大 2 倍分块训练（12 张 × 25 块）" << timer.elapsed() << "ms";
            const QString strFile = m_tmp.filePath(QStringLiteral("zoom2.hdl"));
            WriteDlModel(htZoom, HString(reinterpret_cast<const wchar_t*>(strFile.utf16())));
            QFile file(strFile);
            QVERIFY(file.open(QIODevice::ReadOnly));
            baZoom = file.readAll();
        } catch (const HException& ex) {
            QFAIL(qPrintable(
                QStringLiteral("放大 2 倍分块训练失败（%1）").arg(QString::fromWCharArray(ex.ErrorMessage().TextW()))));
        }
        // 20261129 ZJH 三个包：整图缩放（plain）、分块原分辨率、分块放大 2 倍；后两个的线按好件 / 14 像素坏件中缝现定
        const auto tiledDir = [&](const QString& strName, const QByteArray& baWeights, double dScale) {
            const QString strDir = packageDir(strName);
            writePackage(strDir, baWeights,
                         {{QStringLiteral("qdl_version"), QStringLiteral("2")},
                          {QStringLiteral("anomaly_threshold"), 1e6},
                          {QStringLiteral("tiling"), QJsonObject{{QStringLiteral("scale"), dScale},
                                                                 {QStringLiteral("tile"), s_nModelSize},
                                                                 {QStringLiteral("overlap"), 40}}}});
            return strDir;
        };
        struct Case {
            QString strName;
            QString strDir;
            double dLine = 0;
        };
        QList<Case> listCases{{QStringLiteral("整图缩放"), packageDir(QStringLiteral("plain")), m_dThreshold},
                              {QStringLiteral("分块原分辨率"), tiledDir(QStringLiteral("tiny1"), m_baTiled, 1.0), 0},
                              {QStringLiteral("分块放大 2 倍"), tiledDir(QStringLiteral("tiny2"), baZoom, 2.0), 0}};
        for (Case& c : listCases) {
            AnomalyTool tool;
            ToolResult result;
            const ParamSet params = imported(tool, c.strDir, result);
            QVERIFY2(result.ok(), qPrintable(c.strName + QStringLiteral("：") + result.strReason));
            const auto scoreOf = [&](const ShotImages& images) {
                const ToolResult r = runTool(tool, params, images);
                return r.ok() ? valueOf(r, QStringLiteral("score")) : std::nan("");
            };
            if (c.dLine <= 0) {
                double dOkMax = -1e30, dNgMin = 1e30;
                for (quint32 i = 0; i < 6; ++i) {
                    dOkMax = std::max(dOkMax, scoreOf(partImage(1100 + i, false)));
                    dNgMin = std::min(dNgMin, scoreOf(partImage(1200 + i, true)));
                }
                c.dLine = (dOkMax + dNgMin) / 2;
            }
            double dOkMax = -1e30;
            for (quint32 i = 0; i < 4; ++i) {
                dOkMax = std::max(dOkMax, scoreOf(partImage(1600 + i, false)));
            }
            QStringList listRatios;
            for (quint32 i = 0; i < 4; ++i) {
                listRatios << QString::number(scoreOf(partImage(1700 + i, true, s_ptDefect, 2)) / c.dLine, 'f', 3);
            }
            qInfo().noquote() << QStringLiteral("3 像素缺陷 分数 / 线（%1）：%2；好件最高 %3；推理 %4 ms")
                                     .arg(c.strName, listRatios.join(QStringLiteral("、")))
                                     .arg(dOkMax / c.dLine, 0, 'f', 3)
                                     .arg(tool.lastInferMs(), 0, 'f', 1);
        }
    }

    // 20261129 ZJH 双阈值（docs/21 第 9 节）：区域往外长到较低的分数，异常区域面积不比单阈值小、块数不多；
    // 不小于区域分数时明确报
    void growRegion() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        AnomalyTool tool;
        ToolResult result;
        ParamSet params = imported(tool, packageDir(QStringLiteral("plain")), result);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        params.set(QStringLiteral("segThreshold"), JsonNode::number(m_dSegRef));
        const ToolResult one = runTool(tool, params, partImage(910, true));
        QVERIFY2(one.ok(), qPrintable(one.strReason));
        params.set(QStringLiteral("segLowThreshold"), JsonNode::number(0.8 * m_dSegRef));
        const ToolResult grown = runTool(tool, params, partImage(910, true));
        QVERIFY2(grown.ok(), qPrintable(grown.strReason));
        qInfo() << "双阈值：单阈值面积" << valueOf(one, QStringLiteral("area")) << "块"
                << valueOf(one, QStringLiteral("count")) << "；往外长到 0.8 倍后面积"
                << valueOf(grown, QStringLiteral("area")) << "块" << valueOf(grown, QStringLiteral("count"));
        QVERIFY(valueOf(grown, QStringLiteral("area")) >= valueOf(one, QStringLiteral("area")));
        QVERIFY(valueOf(grown, QStringLiteral("count")) >= 1);
        QVERIFY(valueOf(grown, QStringLiteral("count")) <= valueOf(one, QStringLiteral("count")));
        QVERIFY(QLineF(outlineCenter(grown), s_ptDefect).length() < 20);
        QCOMPARE(valueOf(grown, QStringLiteral("score")),
                 valueOf(one, QStringLiteral("score")));  // 20261129 ZJH 分数不变
        params.set(QStringLiteral("segLowThreshold"), JsonNode::number(2 * m_dSegRef));
        const ToolResult bad = runTool(tool, params, partImage(910, true));
        QVERIFY(!bad.ok());
        QVERIFY2(bad.strReason.contains(QStringLiteral("要小于")), qPrintable(bad.strReason));
    }

    // 20261129 ZJH 好件底图（docs/21 第 9 节）：拿 12 张好件跑出异常图算底图写进包，分数换成“比平时高出几个波动”。
    // 整图缩放、分块原分辨率两个包都做：14 像素坏件要分得开、区域落在缺陷上；3 像素缺陷扣底图前后各离线多远记下来。
    // 包说带底图却没有文件、底图尺寸对不上现场区域、深度学习工具收这种包都要明确报
    void normalMap() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        const QJsonObject objTiling{
            {QStringLiteral("scale"), 1.0}, {QStringLiteral("tile"), s_nModelSize}, {QStringLiteral("overlap"), 40}};
        struct Case {
            QString strName;
            QByteArray baWeights;
            QJsonObject objExtra;  // 20261129 ZJH 包里另加的（分块）
        };
        const QList<Case> listCases{
            {QStringLiteral("整图缩放"), m_baWeights, {}},
            {QStringLiteral("分块原分辨率"),
             m_baTiled,
             {{QStringLiteral("qdl_version"), QStringLiteral("2")}, {QStringLiteral("tiling"), objTiling}}}};
        for (const Case& c : listCases) {
            // 20261129 ZJH 先导一个不带底图的，跑 12 张好件拿异常图
            const QString strRaw = packageDir(QStringLiteral("nm_raw_") + c.strName);
            QJsonObject objRaw = c.objExtra;
            objRaw.insert(QStringLiteral("anomaly_threshold"), 1e6);
            objRaw.insert(QStringLiteral("anomaly_post"),
                          QJsonObject{{QStringLiteral("tolerance"), 0.0}, {QStringLiteral("seg_threshold"), 1e6}});
            QVERIFY(writePackage(strRaw, c.baWeights, objRaw));
            AnomalyTool rawTool;
            ToolResult result;
            const ParamSet rawParams = imported(rawTool, strRaw, result);
            QVERIFY2(result.ok(), qPrintable(c.strName + QStringLiteral("：") + result.strReason));
            std::vector<std::vector<float>> vecMaps;
            int nMapW = 0, nMapH = 0;
            for (quint32 i = 0; i < 12; ++i) {
                const ToolResult r = runTool(rawTool, rawParams, partImage(2000 + i, false));
                QVERIFY2(r.ok(), qPrintable(r.strReason));
                vecMaps.push_back(rawTool.lastAnomalyMap(nMapW, nMapH));
            }
            AnomalyNormalMap normal;
            QString strErr;
            QVERIFY2(AnomalyNormalMap::fromSamples(vecMaps, nMapW, nMapH, {}, normal, strErr), qPrintable(strErr));
            // 20261129 ZJH 带底图的包：线先放 1e6，按好件 / 14 像素坏件中缝现定
            const QString strNm = packageDir(QStringLiteral("nm_") + c.strName);
            QJsonObject objNm = c.objExtra;
            objNm.insert(QStringLiteral("anomaly_threshold"), 1e6);
            objNm.insert(QStringLiteral("normal_map"),
                         QJsonObject{{QStringLiteral("file"), QStringLiteral("normal_map.bin")},
                                     {QStringLiteral("std_floor"), normal.dStdFloor},
                                     {QStringLiteral("images"), normal.nImages}});
            QVERIFY(writePackage(strNm, c.baWeights, objNm));
            {
                QFile file(QDir(strNm).filePath(QStringLiteral("normal_map.bin")));
                QVERIFY(file.open(QIODevice::WriteOnly));
                QVERIFY(file.write(normal.toBytes()) > 0);
            }
            AnomalyTool nmTool;
            ParamSet nmParams = imported(nmTool, strNm, result);
            QVERIFY2(result.ok(), qPrintable(c.strName + QStringLiteral("：") + result.strReason));
            QVERIFY(!nmParams.models().value(QStringLiteral("dlnm")).isEmpty());
            QString strWarm;
            QVERIFY2(nmTool.warmUp(nmParams, strWarm), qPrintable(strWarm));
            // 20261129 ZJH 两边各定线：不扣底图（区域分数切到 1e6 不出区域，分数 = 异常图最大）、扣底图
            const auto lineOf = [&](AnomalyTool& tool, const ParamSet& params, double& dOkMax, double& dNgMin) {
                dOkMax = -1e30;
                dNgMin = 1e30;
                for (quint32 i = 0; i < 6; ++i) {
                    dOkMax = std::max(
                        dOkMax, valueOf(runTool(tool, params, partImage(2100 + i, false)), QStringLiteral("score")));
                    dNgMin = std::min(
                        dNgMin, valueOf(runTool(tool, params, partImage(2200 + i, true)), QStringLiteral("score")));
                }
                return (dOkMax + dNgMin) / 2;
            };
            double dRawOk = 0, dRawNg = 0, dNmOk = 0, dNmNg = 0;
            const double dRawLine = lineOf(rawTool, rawParams, dRawOk, dRawNg);
            const double dNmLine = lineOf(nmTool, nmParams, dNmOk, dNmNg);
            qInfo().noquote() << QStringLiteral("%1：不扣底图 好件最高 %2 坏件最低 %3；扣底图 好件最高 %4 坏件最低 %5")
                                     .arg(c.strName)
                                     .arg(dRawOk, 0, 'g', 4)
                                     .arg(dRawNg, 0, 'g', 4)
                                     .arg(dNmOk, 0, 'g', 4)
                                     .arg(dNmNg, 0, 'g', 4);
            QVERIFY2(dNmNg > dNmOk, qPrintable(c.strName + QStringLiteral("：扣底图后 14 像素坏件和好件分不开")));
            nmParams.set(QStringLiteral("scoreThreshold"), JsonNode::number(dNmLine));
            const ToolResult ng = runTool(nmTool, nmParams, partImage(2300, true));
            QVERIFY2(ng.ok(), qPrintable(ng.strReason));
            QCOMPARE(valueOf(ng, QStringLiteral("over")), 1.0);
            QVERIFY(valueOf(ng, QStringLiteral("count")) >= 1);  // 20261129 ZJH 没设区域分数：按判异常的分数切
            QVERIFY(QLineF(outlineCenter(ng), s_ptDefect).length() < 20);
            QCOMPARE(valueOf(runTool(nmTool, nmParams, partImage(2301, false)), QStringLiteral("over")), 0.0);
            // 20261129 ZJH 3 像素缺陷：分数 / 线
            QStringList listRaw, listNm;
            double dRawOkTiny = -1e30, dNmOkTiny = -1e30;
            for (quint32 i = 0; i < 4; ++i) {
                const ShotImages tiny = partImage(2400 + i, true, s_ptDefect, 2);
                listRaw << QString::number(
                    valueOf(runTool(rawTool, rawParams, tiny), QStringLiteral("score")) / dRawLine, 'f', 3);
                listNm << QString::number(valueOf(runTool(nmTool, nmParams, tiny), QStringLiteral("score")) / dNmLine,
                                          'f', 3);
                dRawOkTiny = std::max(dRawOkTiny, valueOf(runTool(rawTool, rawParams, partImage(2500 + i, false)),
                                                          QStringLiteral("score")) /
                                                      dRawLine);
                dNmOkTiny = std::max(
                    dNmOkTiny,
                    valueOf(runTool(nmTool, nmParams, partImage(2500 + i, false)), QStringLiteral("score")) / dNmLine);
            }
            qInfo().noquote() << QStringLiteral(
                                     "%1 3 像素缺陷 分数 / 线：不扣底图 %2（好件最高 %3）；扣底图 %4（好件最高 %5）")
                                     .arg(c.strName, listRaw.join(QStringLiteral("、")))
                                     .arg(dRawOkTiny, 0, 'f', 3)
                                     .arg(listNm.join(QStringLiteral("、")))
                                     .arg(dNmOkTiny, 0, 'f', 3);
        }
        // 20261129 ZJH 包说带底图却没有文件：导入不收，原来的照旧
        const QString strNoFile = packageDir(QStringLiteral("nm_nofile"));
        QVERIFY(writePackage(
            strNoFile, m_baWeights,
            {{QStringLiteral("anomaly_threshold"), m_dThreshold},
             {QStringLiteral("normal_map"), QJsonObject{{QStringLiteral("file"), QStringLiteral("normal_map.bin")},
                                                        {QStringLiteral("std_floor"), 0.01}}}}));
        AnomalyTool tool;
        ToolResult result;
        imported(tool, strNoFile, result);
        QVERIFY(!result.ok());
        QVERIFY2(result.strReason.contains(QStringLiteral("好件底图")), qPrintable(result.strReason));
        // 20261129 ZJH 分块包的底图是 320 × 320 区域算的：区域改成 200 × 120 时明确报不一样大
        AnomalyTool tiledTool;
        ParamSet tiledParams = imported(tiledTool, packageDir(QStringLiteral("nm_分块原分辨率")), result);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        tiledParams.set(QStringLiteral("w"), JsonNode::number(200));
        tiledParams.set(QStringLiteral("h"), JsonNode::number(120));
        const ToolResult small = runTool(tiledTool, tiledParams, partImage(1, false));
        QVERIFY(!small.ok());
        QVERIFY2(small.strReason.contains(QStringLiteral("不一样大")), qPrintable(small.strReason));
        // 20261129 ZJH 重新导入不带底图的包：品种里的底图清掉（不然换了包还拿旧底图扣）
        tiledParams.set(QStringLiteral("packageDir"), JsonNode::string(packageDir(QStringLiteral("plain"))));
        QVERIFY(act(tiledTool, QStringLiteral("import"), tiledParams, partImage(1, false)).ok());
        QVERIFY(tiledParams.models().value(QStringLiteral("dlnm")).isEmpty());
        // 20261129 ZJH 深度学习工具不收带底图的包
        DlTool dl;
        ParamSet dlParams(JsonNode::object(), dl.params());
        dlParams.set(QStringLiteral("packageDir"), JsonNode::string(packageDir(QStringLiteral("nm_整图缩放"))));
        const ToolResult dlResult = act(dl, QStringLiteral("import"), dlParams, partImage(1, false));
        QVERIFY(!dlResult.ok());
        QVERIFY2(dlResult.strReason.contains(QStringLiteral("好件底图")), qPrintable(dlResult.strReason));
    }

    // 20261129 ZJH 标注软件导出的全局上下文异常检测包：CPU 出分数；GPU 和 CPU 差不到千分之一
    void gcadPackage() {
        const QString strDir = packageOf(QStringLiteral("异常检测（含缺陷样本）_20260923-004148"));
        if (!toolsHaveHalcon() || strDir.isEmpty()) {
            QSKIP("没有 HALCON 或没有标注软件的异常检测测试包");
        }
        AnomalyTool tool;
        ToolResult result;
        ParamSet params = imported(tool, strDir, result);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        const double dScore = valueOf(result, QStringLiteral("score"));
        QVERIFY(std::isfinite(dScore));
        QElapsedTimer timer;
        timer.start();
        for (int i = 0; i < 5; ++i) {
            runTool(tool, params, partImage(1, false));
        }
        qInfo() << "全局上下文异常检测（CPU，256 × 256）每次" << timer.elapsed() / 5.0 << "ms，推理"
                << tool.lastInferMs() << "ms";
        params.set(QStringLiteral("device"), JsonNode::string(QStringLiteral("gpu")));
        const ToolResult gpu = runTool(tool, params, partImage(1, false));
        if (!gpu.ok() && gpu.strReason.contains(QStringLiteral("没有可用的 GPU"))) {
            qInfo() << "本机没有 GPU，只测了 CPU";
            return;
        }
        QVERIFY2(gpu.ok(), qPrintable(gpu.strReason));
        const double dGpu = valueOf(gpu, QStringLiteral("score"));
        QVERIFY2(std::abs(dGpu - dScore) < 1e-3 * std::max(1.0, std::abs(dScore)),
                 qPrintable(QStringLiteral("CPU %1，GPU %2").arg(dScore).arg(dGpu)));
        timer.restart();
        for (int i = 0; i < 5; ++i) {
            runTool(tool, params, partImage(1, false));
        }
        qInfo() << "全局上下文异常检测（GPU）每次" << timer.elapsed() / 5.0 << "ms，推理" << tool.lastInferMs() << "ms";
    }
};

QTEST_MAIN(TstAnomalyTool)
#include "tst_anomaly_tool.moc"
