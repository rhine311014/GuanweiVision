// 20261126 ZJH 深度学习工具用例（docs/12 第 10 节，G9）：清单校验（版本、种类、预处理、尺寸）；用标注软件导出的模型包
// （环境变量 GW_DL_PACKAGES 指的目录，没设用本机 QuartzDeepLearningTool 的 testdata/_deploy_out，都没有就跳过）：
// 异常检测、分类 float32 在 CPU 上推理（工控机现在只有 CPU）、没变不重载；GPU 和 CPU 结果一致；TensorRT 包选 CPU
// 明确报、自动时走 GPU；分割（TensorRT 包，GPU）；ONNX 包；没导入、目标检测包、存图给标注
#include <HalconCpp.h>
#include <QDir>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineF>
#include <QTemporaryDir>
#include <QtTest>
#include <cmath>

#include "../../06检测工具/tools/src/DlTool.h"
#include "../../06检测工具/tools/src/HalconSupport.h"
#include "gw/tools/Builtin.h"

using namespace gw;

namespace {

// 20261126 ZJH 模型包所在目录
QString packagesDir() {
    const QString strEnv = qEnvironmentVariable("GW_DL_PACKAGES");
    if (!strEnv.isEmpty()) {
        return strEnv;
    }
    return QStringLiteral("E:/DevelopmentTools/QuartzDeepLearningTool/testdata/_deploy_out");
}

// 20261126 ZJH 某个包的目录（名字前缀匹配第一个有 manifest.json 的）；没有返回空
QString packageOf(const QString& strPrefix) {
    QDir dir(packagesDir());
    for (const QString& strName : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        if (strName.startsWith(strPrefix) &&
            QFileInfo::exists(dir.filePath(strName + QStringLiteral("/manifest.json")))) {
            return dir.filePath(strName);
        }
    }
    return QString();
}

// 20261126 ZJH 一张灰度图（中间一块亮方块，四周暗）
ShotImages testImage() {
    Frame frame;
    frame.nCameraId = 1;
    frame.image = Image::create(900, 580, PixelFormat::Mono8, [](int, uchar* p, qsizetype nStride) {
        for (int y = 0; y < 580; ++y) {
            for (int x = 0; x < 900; ++x) {
                p[y * nStride + x] = (std::abs(x - 450) < 60 && std::abs(y - 290) < 60) ? 200 : 60;
            }
        }
    });
    return {frame};
}

// 20261126 ZJH 跑、按按钮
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

// 20261126 ZJH 导入一个包（选设备）
ParamSet imported(DlTool& tool, const QString& strDir, const QString& strDevice, ToolResult& resultOut) {
    ParamSet params(JsonNode::object(), tool.params());
    params.set(QStringLiteral("device"), JsonNode::string(strDevice));
    params.set(QStringLiteral("packageDir"), JsonNode::string(strDir));
    resultOut = act(tool, QStringLiteral("import"), params, testImage());
    return params;
}

// 20261126 ZJH 取输出项；没有返回 NaN
double valueOf(const ToolResult& result, const QString& strKey) {
    for (const ItemValue& item : result.listItems) {
        if (item.strKey == strKey) {
            return item.dValue;
        }
    }
    return std::nan("");
}

// 20261126 ZJH 一份合法清单
QByteArray manifestJson(const QString& strVersion = QStringLiteral("1"),
                        const QString& strKind = QStringLiteral("anomaly"), const QString& strPreprocess = QString()) {
    return QStringLiteral(
               R"({"qdl_version":"%1","kind":"%2","format":"hdl","precision":"float32","weight_file":"model.hdl",)"
               R"("preprocess":"%3","class_names":["背景","缺陷"],"input_width":256,"input_height":256,)"
               R"("input_channels":3,"range_min":-127,"range_max":128,"anomaly_threshold":0.5})")
        .arg(strVersion, strKind, strPreprocess)
        .toUtf8();
}

}  // namespace

// 20261126 ZJH 深度学习测试类
class TstDlTool : public QObject {
    Q_OBJECT

private:
    bool m_bHalcon = false;  // 20261126 ZJH 本机 HALCON 能用

private Q_SLOTS:
    void initTestCase() {
        QString strWhy;
        m_bHalcon = toolsHaveHalcon() && halconRuntimeOk(strWhy);
    }

    // 20261126 ZJH 清单：合法的读得出；版本、种类、预处理、尺寸不对都拒收并说清
    void manifest() {
        DlManifest m;
        QString strErr;
        QVERIFY2(parseDlManifest(manifestJson(), m, strErr), qPrintable(strErr));
        QCOMPARE(m.strKind, QStringLiteral("anomaly"));
        QCOMPARE(m.nWidth, 256);
        QVERIFY(m.bHasThreshold && std::abs(m.dThreshold - 0.5) < 1e-12);
        QVERIFY(!m.needsGpu());
        QVERIFY(parseDlManifest(manifestJson(QStringLiteral("2")), m, strErr));
        QVERIFY(!parseDlManifest(manifestJson(QStringLiteral("3")), m, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("版本")), qPrintable(strErr));
        QVERIFY(!parseDlManifest(manifestJson(QStringLiteral("1"), QStringLiteral("ocr")), m, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("种类")), qPrintable(strErr));
        QVERIFY(!parseDlManifest(
            manifestJson(QStringLiteral("1"), QStringLiteral("anomaly"), QStringLiteral("letterbox")), m, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("预处理")), qPrintable(strErr));
        QVERIFY(!parseDlManifest(QByteArray("not json"), m, strErr));
        QByteArray baFp16 = manifestJson();
        baFp16.replace("float32", "float16");
        QVERIFY(parseDlManifest(baFp16, m, strErr) && m.needsGpu());
    }

    // 20261126 ZJH 没导入：−101 说怎么办；目录不是包、目标检测包：导入时说清
    void notImported() {
        if (!m_bHalcon) {
            QSKIP("本机没有 HALCON");
        }
        DlTool tool;
        const ToolResult result = runTool(tool, ParamSet(JsonNode::object(), tool.params()), testImage());
        QCOMPARE(result.nStatus, tool_status::s_nNotTrained);
        QVERIFY2(result.strReason.contains(QStringLiteral("导入模型包")), qPrintable(result.strReason));
        QTemporaryDir tmp;
        ToolResult importResult;
        imported(tool, tmp.path(), QStringLiteral("cpu"), importResult);
        QVERIFY2(importResult.strReason.contains(QStringLiteral("manifest.json")), qPrintable(importResult.strReason));
    }

    // 20261126 ZJH 异常检测 float32 包在 CPU 上：出异常分数、是否超阈值、异常区域面积；再跑一次不重载；换 GPU 分数一致
    void anomalyCpuGpu() {
        const QString strDir = packageOf(QStringLiteral("异常检测（含缺陷样本）_20260923-004148"));
        if (!m_bHalcon || strDir.isEmpty()) {
            QSKIP("没有 HALCON 或没有异常检测测试包");
        }
        DlTool tool;
        ToolResult result;
        ParamSet params = imported(tool, strDir, QStringLiteral("cpu"), result);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY2(tool.deviceText().startsWith(QStringLiteral("CPU")), qPrintable(tool.deviceText()));
        QCOMPARE(params.text(QStringLiteral("kind")), QStringLiteral("anomaly"));
        QVERIFY(params.text(QStringLiteral("packageDir")).isEmpty());  // 20261126 ZJH 不记本机路径
        QVERIFY(params.models().value(QStringLiteral("dlwt")).size() > 1000000);
        const double dScore = valueOf(result, QStringLiteral("score"));
        QVERIFY2(std::isfinite(dScore), qPrintable(QString::number(dScore)));
        QVERIFY(valueOf(result, QStringLiteral("over")) == 0 || valueOf(result, QStringLiteral("over")) == 1);
        QVERIFY(std::isfinite(valueOf(result, QStringLiteral("area"))));
        qInfo() << "异常分数（CPU）" << dScore << tool.deviceText();
        // 20261126 ZJH 再跑一次：同一个模型不重载，分数一样
        const ToolResult again = runTool(tool, params, testImage());
        QCOMPARE(tool.loadCount(), 1);
        QVERIFY(std::abs(valueOf(again, QStringLiteral("score")) - dScore) < 1e-9);
        // 20261126 ZJH 阈值填成 1e-6：一定超阈值、有异常区域
        ParamSet low = params;
        low.set(QStringLiteral("anomalyThreshold"), JsonNode::number(1e-6));
        QCOMPARE(valueOf(runTool(tool, low, testImage()), QStringLiteral("over")), 1.0);
        // 20261126 ZJH GPU：本机有 GPU 时分数和 CPU 差不到千分之一
        params.set(QStringLiteral("device"), JsonNode::string(QStringLiteral("gpu")));
        const ToolResult gpu = runTool(tool, params, testImage());
        if (!gpu.ok() && gpu.strReason.contains(QStringLiteral("没有可用的 GPU"))) {
            qInfo() << "本机没有 GPU，只测了 CPU";
            return;
        }
        QVERIFY2(gpu.ok(), qPrintable(gpu.strReason));
        QVERIFY2(tool.deviceText().startsWith(QStringLiteral("GPU")), qPrintable(tool.deviceText()));
        qInfo() << "异常分数（GPU）" << valueOf(gpu, QStringLiteral("score")) << tool.deviceText();
        QVERIFY2(std::abs(valueOf(gpu, QStringLiteral("score")) - dScore) < 1e-3 * std::max(1.0, std::abs(dScore)),
                 qPrintable(QString::number(valueOf(gpu, QStringLiteral("score")))));
    }

    // 20261126 ZJH 评审改：换了模型包一定重载（原来按内存地址认权重，可能拿着旧模型照样报成功）：同一个工具先导入
    // 异常检测包、再导入分类包、再换回异常检测，每次换都重载，分数回到原来的；导入时权重哈希存进参数。
    // 测试包里几个异常检测包的权重一模一样（同一次训练导出），导入另一个时哈希相同，不用重载
    void reloadOnNewPackage() {
        const QString strA = packageOf(QStringLiteral("异常检测（含缺陷样本）_20260923-004148"));
        const QString strSame = packageOf(QStringLiteral("异常检测（含缺陷样本）_20260923-004014"));
        const QString strB = packageOf(QStringLiteral("分类_fp32"));
        if (!m_bHalcon || strA.isEmpty() || strB.isEmpty()) {
            QSKIP("没有 HALCON 或没有测试包");
        }
        DlTool tool;
        ToolResult resultA, resultB;
        const ParamSet paramsA = imported(tool, strA, QStringLiteral("cpu"), resultA);
        QVERIFY2(resultA.ok(), qPrintable(resultA.strReason));
        QCOMPARE(tool.loadCount(), 1);
        const ParamSet paramsB = imported(tool, strB, QStringLiteral("cpu"), resultB);
        QVERIFY2(resultB.ok(), qPrintable(resultB.strReason));
        QCOMPARE(tool.loadCount(), 2);
        QVERIFY(!paramsA.text(QStringLiteral("weightsHash")).isEmpty());
        QVERIFY(paramsA.text(QStringLiteral("weightsHash")) != paramsB.text(QStringLiteral("weightsHash")));
        const ToolResult again = runTool(tool, paramsA, testImage());
        QCOMPARE(tool.loadCount(), 3);
        QVERIFY(std::abs(valueOf(again, QStringLiteral("score")) - valueOf(resultA, QStringLiteral("score"))) < 1e-9);
        if (!strSame.isEmpty()) {
            ToolResult resultSame;
            const ParamSet paramsSame = imported(tool, strSame, QStringLiteral("cpu"), resultSame);
            QVERIFY(resultSame.ok());
            QCOMPARE(paramsSame.text(QStringLiteral("weightsHash")), paramsA.text(QStringLiteral("weightsHash")));
            QCOMPARE(tool.loadCount(), 3);
        }
    }

    // 20261126 ZJH 预热（待确认 320）：预热载模型、空跑一次，之后第一次推理不再载、很快；没导入、TensorRT 包选 CPU
    // 时预热明确失败
    void warmUp() {
        const QString strDir = packageOf(QStringLiteral("分类_fp32"));
        const QString strFp16 = packageOf(QStringLiteral("分类_fp16"));
        if (!m_bHalcon || strDir.isEmpty()) {
            QSKIP("没有 HALCON 或没有分类测试包");
        }
        DlTool importer;
        ToolResult imported_;
        const ParamSet params = imported(importer, strDir, QStringLiteral("cpu"), imported_);
        QVERIFY2(imported_.ok(), qPrintable(imported_.strReason));
        DlTool tool;  // 20261126 ZJH 新实例（生产工位的）
        QString strErr;
        QVERIFY2(tool.warmUp(params, strErr), qPrintable(strErr));
        QCOMPARE(tool.loadCount(), 1);
        QElapsedTimer timer;
        timer.start();
        const ToolResult first = runTool(tool, params, testImage());
        QVERIFY2(first.ok(), qPrintable(first.strReason));
        QCOMPARE(tool.loadCount(), 1);  // 20261126 ZJH 第一拍不再载
        qInfo() << "预热后第一拍" << timer.elapsed() << "ms";
        QVERIFY2(timer.elapsed() < 1000, qPrintable(QString::number(timer.elapsed())));
        // 20261126 ZJH 没导入
        DlTool empty;
        QVERIFY(!empty.warmUp(ParamSet(JsonNode::object(), empty.params()), strErr));
        QVERIFY2(strErr.contains(QStringLiteral("没导入")), qPrintable(strErr));
        // 20261126 ZJH TensorRT 包选 CPU
        if (!strFp16.isEmpty()) {
            ToolResult fp16Result;
            ParamSet fp16 = imported(importer, strFp16, QStringLiteral("auto"), fp16Result);
            fp16.set(QStringLiteral("device"), JsonNode::string(QStringLiteral("cpu")));
            DlTool fresh;
            QVERIFY(!fresh.warmUp(fp16, strErr));
            QVERIFY2(strErr.contains(QStringLiteral("只能在 GPU 上跑")), qPrintable(strErr));
        }
    }

    // 20261126 ZJH 分类 float32 包：CPU 上出类别序号、置信度、是不是好类；GPU 结果一致
    void classifyCpuGpu() {
        const QString strDir = packageOf(QStringLiteral("分类_fp32"));
        if (!m_bHalcon || strDir.isEmpty()) {
            QSKIP("没有 HALCON 或没有分类测试包");
        }
        DlTool tool;
        ToolResult result;
        ParamSet params = imported(tool, strDir, QStringLiteral("cpu"), result);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        const double dClass = valueOf(result, QStringLiteral("classNo"));
        const double dConf = valueOf(result, QStringLiteral("confidence"));
        QVERIFY(dClass == 1 || dClass == 2);
        QVERIFY(dConf >= 0 && dConf <= 1);
        QCOMPARE(valueOf(result, QStringLiteral("good")), (dClass == 1 && dConf >= 0.5) ? 1.0 : 0.0);
        qInfo() << "分类（CPU）" << dClass << dConf;
        // 20261126 ZJH 好类改成第 2 类：是不是好类跟着变
        params.set(QStringLiteral("goodClass"), JsonNode::number(2));
        QCOMPARE(valueOf(runTool(tool, params, testImage()), QStringLiteral("good")),
                 (dClass == 2 && dConf >= 0.5) ? 1.0 : 0.0);
        params.set(QStringLiteral("device"), JsonNode::string(QStringLiteral("gpu")));
        const ToolResult gpu = runTool(tool, params, testImage());
        if (!gpu.ok()) {
            QVERIFY2(gpu.strReason.contains(QStringLiteral("GPU")), qPrintable(gpu.strReason));
            return;
        }
        QCOMPARE(valueOf(gpu, QStringLiteral("classNo")), dClass);
        QVERIFY(std::abs(valueOf(gpu, QStringLiteral("confidence")) - dConf) < 1e-3);
    }

    // 20261126 ZJH TensorRT 包（分类 float16）：选 CPU 明确报“只能在 GPU 上跑”；自动时有 TensorRT 加速器就跑成、
    // 和 float32 包认出同一类；本机认不到时说清
    void tensorRtPackage() {
        const QString strDir = packageOf(QStringLiteral("分类_fp16"));
        if (!m_bHalcon || strDir.isEmpty()) {
            QSKIP("没有 HALCON 或没有 float16 测试包");
        }
        DlTool tool;
        ToolResult result;
        ParamSet params = imported(tool, strDir, QStringLiteral("cpu"), result);
        QVERIFY(!result.ok());
        QVERIFY2(result.strReason.contains(QStringLiteral("只能在 GPU 上跑")), qPrintable(result.strReason));
        params.set(QStringLiteral("device"), JsonNode::string(QStringLiteral("auto")));
        const ToolResult autoRun = runTool(tool, params, testImage());
        if (!autoRun.ok()) {
            QVERIFY2(autoRun.strReason.contains(QStringLiteral("TensorRT")), qPrintable(autoRun.strReason));
            qInfo() << "本机跑不了 TensorRT 包：" << autoRun.strReason;
            return;
        }
        QVERIFY2(tool.deviceText().contains(QStringLiteral("TensorRT")), qPrintable(tool.deviceText()));
        qInfo() << "分类（TensorRT）" << valueOf(autoRun, QStringLiteral("classNo"))
                << valueOf(autoRun, QStringLiteral("confidence"));
    }

    // 20261126 ZJH 缺陷分割（TensorRT 包，GPU）：每类（跳过背景）出个数、最大面积、总面积；CPU 时明确报
    void segmentGpu() {
        const QString strDir = packageOf(QStringLiteral("分割验证项目_20260923-022012"));
        if (!m_bHalcon || strDir.isEmpty()) {
            QSKIP("没有 HALCON 或没有分割测试包");
        }
        DlTool tool;
        ToolResult result;
        ParamSet params = imported(tool, strDir, QStringLiteral("auto"), result);
        if (!result.ok()) {
            QVERIFY2(result.strReason.contains(QStringLiteral("TensorRT")), qPrintable(result.strReason));
            qInfo() << "本机跑不了分割的 TensorRT 包：" << result.strReason;
            return;
        }
        // 20261126 ZJH 类别名：背景、缺陷、划伤、亮点 → 三类各三项
        int nItems = 0;
        for (const ItemValue& item : result.listItems) {
            nItems += item.strKey.startsWith(QLatin1Char('c')) ? 1 : 0;
            QVERIFY2(!item.strLabel.contains(QStringLiteral("背景")), qPrintable(item.strLabel));
        }
        QCOMPARE(nItems, 9);
        QVERIFY(std::isfinite(valueOf(result, QStringLiteral("c1Count"))));
        qInfo() << "分割" << tool.deviceText() << valueOf(result, QStringLiteral("c1Count"))
                << valueOf(result, QStringLiteral("c1Total"));
    }

    // 20261126 ZJH ONNX 包（待确认 317：ONNX Runtime 跑）：用标注软件导出时自己留的参考结果（export_out.json 的 conv，
    // ONNX Runtime 在它那边跑出来的）逐项核对——同一张现场图（area_01，5472 × 3648 灰度），分类：类别一样、置信度差
    // < 0.01；目标检测（YOLO，letterbox）：每类个数一样、最高置信度差 < 0.02；CPU、GPU 都跑，两边一致
    void onnxClassifyAndDetect() {
        const QString strCls = packageOf(QStringLiteral("分类演示_20260923-001806"));
        const QString strDet = packageOf(QStringLiteral("演示项目_20260923-001638"));
        const QString strImage = QDir(packagesDir()).filePath(QStringLiteral("../area_01_5472x3648.tif"));
        if (!m_bHalcon || strCls.isEmpty() || strDet.isEmpty() || !QFileInfo::exists(strImage)) {
            QSKIP("没有 HALCON 或没有 ONNX 测试包、现场图");
        }
        HalconCpp::HImage hoImage;
        hoImage.ReadImage(strImage.toUtf8().constData());
        Frame frame;
        frame.nCameraId = 1;
        frame.image = fromHImage(hoImage);
        const ShotImages images{frame};
        // 20261126 ZJH 区域盖满整张图（和参考一样整图送进模型）
        const auto wholeImage = [&](ParamSet& params) {
            params.set(QStringLiteral("x"), JsonNode::number((frame.image.width() - 1) / 2.0));
            params.set(QStringLiteral("y"), JsonNode::number((frame.image.height() - 1) / 2.0));
            params.set(QStringLiteral("w"), JsonNode::number(frame.image.width()));
            params.set(QStringLiteral("h"), JsonNode::number(frame.image.height()));
        };
        // 20261126 ZJH 参考结果
        const auto reference = [&](const QString& strDir) {
            QFile file(QDir(strDir).filePath(QStringLiteral("export_out.json")));
            file.open(QIODevice::ReadOnly);
            for (const QJsonValue& value : QJsonDocument::fromJson(file.readAll()).object().value("conv").toArray()) {
                if (value.toObject().value("path").toString().contains(QStringLiteral("area_01"))) {
                    return value.toObject();
                }
            }
            return QJsonObject();
        };
        const QJsonObject refCls = reference(strCls);
        const QJsonObject refDet = reference(strDet);
        QVERIFY(!refCls.isEmpty() && !refDet.isEmpty());
        for (const QString& strDevice : {QStringLiteral("cpu"), QStringLiteral("gpu")}) {
            // 20261126 ZJH 分类
            DlTool cls;
            ParamSet paramsCls(JsonNode::object(), cls.params());
            paramsCls.set(QStringLiteral("device"), JsonNode::string(strDevice));
            paramsCls.set(QStringLiteral("packageDir"), JsonNode::string(strCls));
            wholeImage(paramsCls);
            const Deadline deadline(60000);
            const ToolContext ctx{images, nullptr, Calib{}, 1, deadline, {}, 100, 1};
            const ToolResult resultCls = cls.doAction(QStringLiteral("import"), ctx, paramsCls, {});
            if (strDevice == QStringLiteral("gpu") && !resultCls.ok() &&
                resultCls.strReason.contains(QStringLiteral("GPU"))) {
                qInfo() << "本机 GPU 跑不了 ONNX：" << resultCls.strReason;
                break;
            }
            QVERIFY2(resultCls.ok(), qPrintable(resultCls.strReason));
            qInfo() << strDevice << cls.deviceText() << "分类" << valueOf(resultCls, QStringLiteral("classNo"))
                    << valueOf(resultCls, QStringLiteral("confidence")) << "参考" << refCls.value("cls").toInt()
                    << refCls.value("conf").toDouble();
            QVERIFY(cls.deviceText().startsWith(strDevice == QStringLiteral("gpu") ? QStringLiteral("GPU")
                                                                                   : QStringLiteral("CPU")));
            QCOMPARE(valueOf(resultCls, QStringLiteral("classNo")), refCls.value("cls").toInt() + 1.0);
            QVERIFY(std::abs(valueOf(resultCls, QStringLiteral("confidence")) - refCls.value("conf").toDouble()) <
                    0.01);
            // 20261126 ZJH 目标检测
            DlTool det;
            ParamSet paramsDet(JsonNode::object(), det.params());
            paramsDet.set(QStringLiteral("device"), JsonNode::string(strDevice));
            paramsDet.set(QStringLiteral("packageDir"), JsonNode::string(strDet));
            wholeImage(paramsDet);
            const ToolResult resultDet = det.doAction(QStringLiteral("import"), ctx, paramsDet, {});
            QVERIFY2(resultDet.ok(), qPrintable(resultDet.strReason));
            QCOMPARE(paramsDet.text(QStringLiteral("kind")), QStringLiteral("detect"));
            const QJsonArray arrBoxes = refDet.value("boxes").toArray();
            for (int c = 0; c < 2; ++c) {
                int nRef = 0;
                double dRefMax = 0;
                for (const QJsonValue& box : arrBoxes) {
                    if (box.toObject().value("cls").toInt() == c) {
                        ++nRef;
                        dRefMax = std::max(dRefMax, box.toObject().value("conf").toDouble());
                    }
                }
                const double dCount = valueOf(resultDet, QStringLiteral("d%1Count").arg(c + 1));
                const double dMax = valueOf(resultDet, QStringLiteral("d%1MaxConf").arg(c + 1));
                qInfo() << strDevice << "检测类" << c << dCount << dMax << "参考" << nRef << dRefMax;
                QCOMPARE(dCount, double(nRef));
                QVERIFY(std::abs(dMax - dRefMax) < 0.02);
            }
            int nBoxes = 0;
            const Graphic* pFirst = nullptr;  // 20261126 ZJH 置信度最高的那个框
            for (const Graphic& graphic : resultDet.listGraphics) {
                if (graphic.eKind == Graphic::Kind::Polyline) {
                    pFirst = pFirst ? pFirst : &graphic;
                    ++nBoxes;
                }
            }
            QCOMPARE(nBoxes, static_cast<int>(arrBoxes.size()));
            // 20261126 ZJH 框的位置：参考的框是 letterbox 后 640 × 640 上的（左上角），换回原图（除以缩放比、减去上边补的灰），
            // 和画在原图上的框左上角差不到 3 像素
            const double dRatio = 640.0 / frame.image.width();
            const double dPadTop = std::round((640 - std::lround(frame.image.height() * dRatio)) / 2.0 - 0.1);
            const QJsonObject refTop = arrBoxes.first().toObject();
            const QPointF ptRef(refTop.value("col1").toDouble() / dRatio - 0.5,
                                (refTop.value("row1").toDouble() - dPadTop) / dRatio - 0.5);
            QVERIFY(pFirst);
            QVERIFY2(QLineF(pFirst->listPoints.first(), ptRef).length() < 3,
                     qPrintable(QStringLiteral("%1,%2 vs %3,%4")
                                    .arg(pFirst->listPoints.first().x())
                                    .arg(pFirst->listPoints.first().y())
                                    .arg(ptRef.x())
                                    .arg(ptRef.y())));
            // 20261126 ZJH 预热：新实例载好、空跑一次
            DlTool warm;
            QString strErr;
            QVERIFY2(warm.warmUp(paramsDet, strErr), qPrintable(strErr));
            QCOMPARE(warm.loadCount(), 1);
        }
    }

    // 20261126 ZJH ONNX 分割包：每类（跳过背景）出个数、最大面积、总面积
    void onnxSegment() {
        const QString strDir = packageOf(QStringLiteral("分割验证项目_20260923-203119"));
        if (!m_bHalcon || strDir.isEmpty()) {
            QSKIP("没有 HALCON 或没有 ONNX 分割测试包");
        }
        DlTool tool;
        ToolResult result;
        imported(tool, strDir, QStringLiteral("cpu"), result);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY(std::isfinite(valueOf(result, QStringLiteral("c1Count"))));
        QVERIFY(std::isfinite(valueOf(result, QStringLiteral("c2Total"))));
    }

    // 20261126 ZJH 大图分块的清单（待确认 404b）：读得出切法；只给分割、异常、块 = 模型输入、缩放和重叠合理，否则拒收并说清
    void tiledManifest() {
        // 20261126 ZJH 一份分割清单，tiling 那一段由参数给
        const auto json = [](const QString& strKind, const QString& strTiling) {
            return QStringLiteral(
                       R"({"qdl_version":"2","kind":"%1","format":"hdl","precision":"float32","weight_file":"model.hdl",)"
                       R"("preprocess":"","class_names":["背景","缺陷"],"input_width":512,"input_height":512,)"
                       R"("input_channels":3,"range_min":-127,"range_max":128,"anomaly_threshold":0.5,"tiling":%2})")
                .arg(strKind, strTiling)
                .toUtf8();
        };
        DlManifest m;
        QString strErr;
        QVERIFY2(parseDlManifest(json(QStringLiteral("segment"),
                                      QStringLiteral(R"({"scale":0.5,"tile":512,"overlap":64,"keep_background":1})")),
                                 m, strErr),
                 qPrintable(strErr));
        QVERIFY(m.bTiled);
        QVERIFY(std::abs(m.dTileScale - 0.5) < 1e-12);
        QCOMPARE(m.nTileSize, 512);
        QCOMPARE(m.nTileOverlap, 64);
        // 20261126 ZJH 没有 tiling 的包：不分块
        QVERIFY(parseDlManifest(manifestJson(), m, strErr) && !m.bTiled);
        // 20261129 ZJH 分块给分割和异常检测（异常检测的分块包只在「异常检测」工具里用，docs/21）；分类不行
        QVERIFY2(
            parseDlManifest(json(QStringLiteral("anomaly"), QStringLiteral(R"({"scale":0.5,"tile":512,"overlap":64})")),
                            m, strErr),
            qPrintable(strErr));
        QVERIFY(m.bTiled);
        // 20261129 ZJH 异常检测可以放大，最多 4 倍
        QVERIFY2(parseDlManifest(
                     json(QStringLiteral("anomaly"), QStringLiteral(R"({"scale":2,"tile":512,"overlap":64})")), m,
                     strErr),
                 qPrintable(strErr));
        QVERIFY(!parseDlManifest(
            json(QStringLiteral("anomaly"), QStringLiteral(R"({"scale":5,"tile":512,"overlap":64})")), m, strErr));
        QVERIFY(!parseDlManifest(
            json(QStringLiteral("classify"), QStringLiteral(R"({"scale":0.5,"tile":512,"overlap":64})")), m, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("分块")), qPrintable(strErr));
        // 20261126 ZJH 块和模型输入对不上
        QVERIFY(!parseDlManifest(
            json(QStringLiteral("segment"), QStringLiteral(R"({"scale":0.5,"tile":256,"overlap":64})")), m, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("模型输入")), qPrintable(strErr));
        // 20261126 ZJH 缩放、重叠不合理
        QVERIFY(!parseDlManifest(
            json(QStringLiteral("segment"), QStringLiteral(R"({"scale":0,"tile":512,"overlap":64})")), m, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("缩放")), qPrintable(strErr));
        QVERIFY(!parseDlManifest(
            json(QStringLiteral("segment"), QStringLiteral(R"({"scale":1.5,"tile":512,"overlap":64})")), m, strErr));
        QVERIFY(!parseDlManifest(
            json(QStringLiteral("segment"), QStringLiteral(R"({"scale":1,"tile":512,"overlap":300})")), m, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("重叠")), qPrintable(strErr));
    }

    // 20261126 ZJH 一条边的切法（和标注软件的切法逐条一样，数是按它 README 里的规则手算的）
    void tileAxis() {
        // 20261126 ZJH 比一块短：一块，只取真实内容
        DlTileAxis a = dlTileAxis(300, 512, 64);
        QCOMPARE(a.listStart, QList<int>({0}));
        QCOMPARE(a.listKeepFirst, QList<int>({0}));
        QCOMPARE(a.listKeepLast, QList<int>({299}));
        // 20261126 ZJH 正好一块
        a = dlTileAxis(512, 512, 64);
        QCOMPARE(a.listStart, QList<int>({0}));
        QCOMPARE(a.listKeepLast, QList<int>({511}));
        // 20261126 ZJH 1000 长、块 512、重叠 64（步长 448）：0、448 放得下，最后一块贴齐边 488；
        // 分界 (0 + 512 + 448) / 2 = 480、(448 + 512 + 488) / 2 = 724
        a = dlTileAxis(1000, 512, 64);
        QCOMPARE(a.listStart, QList<int>({0, 448, 488}));
        QCOMPARE(a.listKeepFirst, QList<int>({0, 480, 724}));
        QCOMPARE(a.listKeepLast, QList<int>({479, 723, 999}));
        // 20261126 ZJH 960 长正好两块（0、448），不多出一块
        a = dlTileAxis(960, 512, 64);
        QCOMPARE(a.listStart, QList<int>({0, 448}));
        QCOMPARE(a.listKeepFirst, QList<int>({0, 480}));
        QCOMPARE(a.listKeepLast, QList<int>({479, 959}));
        // 20261126 ZJH 不重叠：分界就在块边上
        a = dlTileAxis(1024, 512, 0);
        QCOMPARE(a.listStart, QList<int>({0, 512}));
        QCOMPARE(a.listKeepFirst, QList<int>({0, 512}));
        // 20261126 ZJH 每个像素恰好归一块（首尾相接、盖满整条边）
        a = dlTileAxis(2736, 512, 64);
        for (qsizetype i = 0; i < a.listStart.size(); ++i) {
            QCOMPARE(a.listKeepFirst[i], i == 0 ? 0 : a.listKeepLast[i - 1] + 1);
            QVERIFY(a.listKeepFirst[i] >= a.listStart[i] && a.listKeepLast[i] < a.listStart[i] + 512);
        }
        QCOMPARE(a.listKeepLast.last(), 2735);
        // 20261126 ZJH 缩放后的边长：四舍五入，至少 1
        QCOMPARE(dlScaledLength(5472, 0.5), 2736);
        QCOMPARE(dlScaledLength(901, 0.5), 451);
        QCOMPARE(dlScaledLength(3, 0.1), 1);
    }

    // 20261126 ZJH 分块推理（待确认 404b）：拿现成的 ONNX 分割包，清单里加上 tiling（块 = 模型输入）另存一份当分块包，
    // 在现场图上找一处模型认得出东西的地方（左右相邻的两块 A、B）核对：
    // ① 区域 = A（正好一块，缩放 1）：只有一块、不缩不补，结果必须和不分块的包逐项一样；
    // ② 区域 = A + B、重叠 0：切成的两块正好是 A、B，各类总面积 = 不分块的包在 A、在 B 上的总面积之和
    //    （切块的位置、每块留哪一段、拼回放在哪，错一个像素这个和都对不上）；
    // ③ 区域 = A + B、重叠 64：分界挪到重叠段正中，跑得通，总面积不超过区域面积；
    // ④ 缩放 0.5、区域 = A：缩完比一块小，要补边，跑得通
    void tiledSegment() {
        const QString strDir = packageOf(QStringLiteral("分割验证项目_20260923-203119"));
        const QString strImage = QDir(packagesDir()).filePath(QStringLiteral("../area_01_5472x3648.tif"));
        if (!m_bHalcon || strDir.isEmpty() || !QFileInfo::exists(strImage)) {
            QSKIP("没有 HALCON 或没有 ONNX 分割测试包、现场图");
        }
        QFile fileManifest(QDir(strDir).filePath(QStringLiteral("manifest.json")));
        QVERIFY(fileManifest.open(QIODevice::ReadOnly));
        const QJsonObject objManifest = QJsonDocument::fromJson(fileManifest.readAll()).object();
        const int nInput = objManifest.value(QStringLiteral("input_width")).toInt();
        QVERIFY(nInput > 0 && nInput == objManifest.value(QStringLiteral("input_height")).toInt());
        const QString strWeights = objManifest.value(QStringLiteral("weight_file")).toString();
        // 20261126 ZJH 另存一份带 tiling 的包（缩放 dScale、重叠 nOverlap）
        QTemporaryDir tmp;
        const auto tiledPackage = [&](const QString& strName, double dScale, int nOverlap) {
            const QString strOut = tmp.filePath(strName);
            QDir().mkpath(strOut);
            QJsonObject obj = objManifest;
            obj.insert(QStringLiteral("qdl_version"), QStringLiteral("2"));
            obj.insert(QStringLiteral("tiling"), QJsonObject{{QStringLiteral("scale"), dScale},
                                                             {QStringLiteral("tile"), nInput},
                                                             {QStringLiteral("overlap"), nOverlap},
                                                             {QStringLiteral("keep_background"), 1.0}});
            QFile fileOut(QDir(strOut).filePath(QStringLiteral("manifest.json")));
            if (!fileOut.open(QIODevice::WriteOnly) || fileOut.write(QJsonDocument(obj).toJson()) <= 0) {
                return QString();
            }
            fileOut.close();
            if (!QFile::copy(QDir(strDir).filePath(strWeights), QDir(strOut).filePath(strWeights))) {
                return QString();
            }
            return strOut;
        };
        const QString strTiled64 = tiledPackage(QStringLiteral("tiled64"), 1.0, 64);
        const QString strTiled0 = tiledPackage(QStringLiteral("tiled0"), 1.0, 0);
        const QString strTiledHalf = tiledPackage(QStringLiteral("tiledHalf"), 0.5, 64);
        QVERIFY(!strTiled64.isEmpty() && !strTiled0.isEmpty() && !strTiledHalf.isEmpty());
        HalconCpp::HImage hoImage;
        hoImage.ReadImage(strImage.toUtf8().constData());
        Frame frame;
        frame.nCameraId = 1;
        frame.image = fromHImage(hoImage);
        const ShotImages images{frame};
        // 20261126 ZJH 导入一个包（CPU），之后只改区域再跑（模型不重载）
        const auto importPackage = [&](DlTool& tool, const QString& strPackage, ToolResult& resultOut) {
            ParamSet params(JsonNode::object(), tool.params());
            params.set(QStringLiteral("device"), JsonNode::string(QStringLiteral("cpu")));
            params.set(QStringLiteral("packageDir"), JsonNode::string(strPackage));
            resultOut = act(tool, QStringLiteral("import"), params, images);
            return params;
        };
        // 20261126 ZJH 区域左上角在 (nLeft, nTop)、宽高 nW × nH，跑一次
        const auto runAt = [&](DlTool& tool, ParamSet& params, int nLeft, int nTop, int nW, int nH) {
            params.set(QStringLiteral("x"), JsonNode::number(nLeft + (nW - 1) / 2.0));
            params.set(QStringLiteral("y"), JsonNode::number(nTop + (nH - 1) / 2.0));
            params.set(QStringLiteral("w"), JsonNode::number(nW));
            params.set(QStringLiteral("h"), JsonNode::number(nH));
            return runTool(tool, params, images);
        };
        // 20261126 ZJH 各类总面积之和
        const auto totalOf = [&](const ToolResult& result) {
            double dSum = 0;
            for (const ItemValue& item : result.listItems) {
                dSum += item.strKey.endsWith(QStringLiteral("Total")) ? item.dValue : 0;
            }
            return dSum;
        };
        DlTool toolPlain, toolTiled64, toolTiled0, toolHalf;
        ToolResult imp;
        ParamSet paramsPlain = importPackage(toolPlain, strDir, imp);
        QVERIFY2(imp.ok(), qPrintable(imp.strReason));
        ParamSet paramsTiled64 = importPackage(toolTiled64, strTiled64, imp);
        QVERIFY2(imp.ok(), qPrintable(imp.strReason));
        ParamSet paramsTiled0 = importPackage(toolTiled0, strTiled0, imp);
        QVERIFY2(imp.ok(), qPrintable(imp.strReason));
        ParamSet paramsHalf = importPackage(toolHalf, strTiledHalf, imp);
        QVERIFY2(imp.ok(), qPrintable(imp.strReason));
        // 20261126 ZJH 在图上找左右相邻的两块 A、B，两块上模型都认出了东西（找不到就用认出最多的那一处）
        int nBestLeft = nInput, nBestTop = nInput;
        double dBestSum = -1;
        bool bBothFound = false;
        for (int nTop = nInput; nTop + nInput <= frame.image.height() && !bBothFound; nTop += 2 * nInput) {
            for (int nLeft = 0; nLeft + 2 * nInput <= frame.image.width() && !bBothFound; nLeft += 2 * nInput) {
                const double dA = totalOf(runAt(toolPlain, paramsPlain, nLeft, nTop, nInput, nInput));
                const double dB = totalOf(runAt(toolPlain, paramsPlain, nLeft + nInput, nTop, nInput, nInput));
                if (dA + dB > dBestSum) {
                    dBestSum = dA + dB;
                    nBestLeft = nLeft;
                    nBestTop = nTop;
                }
                bBothFound = dA > 0 && dB > 0;
            }
        }
        if (dBestSum <= 0) {
            qWarning() << "现场图上这个模型一处东西都没认出来：下面的比对只比到了全 0";
        }
        const ToolResult plainA = runAt(toolPlain, paramsPlain, nBestLeft, nBestTop, nInput, nInput);
        const ToolResult plainB = runAt(toolPlain, paramsPlain, nBestLeft + nInput, nBestTop, nInput, nInput);
        QVERIFY2(plainA.ok() && plainB.ok(), qPrintable(plainA.strReason + plainB.strReason));
        // ① 区域 = A：分块包和原包逐项一样
        const ToolResult tiledA = runAt(toolTiled64, paramsTiled64, nBestLeft, nBestTop, nInput, nInput);
        QVERIFY2(tiledA.ok(), qPrintable(tiledA.strReason));
        QCOMPARE(tiledA.listItems.size(), plainA.listItems.size());
        for (qsizetype i = 0; i < plainA.listItems.size(); ++i) {
            QCOMPARE(tiledA.listItems[i].strKey, plainA.listItems[i].strKey);
            QVERIFY2(std::abs(tiledA.listItems[i].dValue - plainA.listItems[i].dValue) < 1e-6,
                     qPrintable(QStringLiteral("%1：分块 %2，不分块 %3")
                                    .arg(plainA.listItems[i].strKey)
                                    .arg(tiledA.listItems[i].dValue)
                                    .arg(plainA.listItems[i].dValue)));
        }
        // ② 区域 = A + B、重叠 0：各类总面积 = A 上的 + B 上的
        const ToolResult tiledAB = runAt(toolTiled0, paramsTiled0, nBestLeft, nBestTop, 2 * nInput, nInput);
        QVERIFY2(tiledAB.ok(), qPrintable(tiledAB.strReason));
        for (const ItemValue& item : tiledAB.listItems) {
            if (!item.strKey.endsWith(QStringLiteral("Total"))) {
                continue;
            }
            const double dExpect = valueOf(plainA, item.strKey) + valueOf(plainB, item.strKey);
            QVERIFY2(
                std::abs(item.dValue - dExpect) < 1e-6,
                qPrintable(
                    QStringLiteral("%1：两块拼回 %2，分开跑的和 %3").arg(item.strKey).arg(item.dValue).arg(dExpect)));
        }
        // ③ 区域 = A + B、重叠 64（三块，分界在重叠段正中）
        const ToolResult tiledOverlap = runAt(toolTiled64, paramsTiled64, nBestLeft, nBestTop, 2 * nInput, nInput);
        QVERIFY2(tiledOverlap.ok(), qPrintable(tiledOverlap.strReason));
        QVERIFY(totalOf(tiledOverlap) <= 2.0 * nInput * nInput + 1);
        // ④ 缩放 0.5、区域 = A：缩完比一块小（要补边）
        const ToolResult half = runAt(toolHalf, paramsHalf, nBestLeft, nBestTop, nInput, nInput);
        QVERIFY2(half.ok(), qPrintable(half.strReason));
        QVERIFY(totalOf(half) <= 1.0 * nInput * nInput + 1);
        qInfo() << "分块分割：位置" << nBestLeft << nBestTop << "A" << totalOf(plainA) << "B" << totalOf(plainB)
                << "A+B 重叠 0" << totalOf(tiledAB) << "重叠 64" << totalOf(tiledOverlap) << "缩一半" << totalOf(half);
    }

    // 20261126 ZJH 存图给标注：目录空时说清；填了存一张 png
    void saveForLabel() {
        if (!m_bHalcon) {
            QSKIP("本机没有 HALCON");
        }
        DlTool tool;
        ParamSet params(JsonNode::object(), tool.params());
        const ToolResult noDir = act(tool, QStringLiteral("saveLabel"), params, testImage());
        QVERIFY2(noDir.strReason.contains(QStringLiteral("目录")), qPrintable(noDir.strReason));
        QTemporaryDir tmp;
        params.set(QStringLiteral("labelDir"), JsonNode::string(tmp.filePath(QStringLiteral("标注"))));
        const ToolResult saved = act(tool, QStringLiteral("saveLabel"), params, testImage());
        QVERIFY2(saved.ok(), qPrintable(saved.strReason));
        QCOMPARE(QDir(tmp.filePath(QStringLiteral("标注"))).entryList({QStringLiteral("*.png")}).size(), 1);
    }
};

QTEST_GUILESS_MAIN(TstDlTool)
#include "tst_dl_tool.moc"
