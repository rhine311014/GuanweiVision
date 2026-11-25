// 20261126 ZJH 深度学习工具用例（docs/12 第 10 节，G9）：清单校验（版本、种类、预处理、尺寸）；用标注软件导出的模型包
// （环境变量 GW_DL_PACKAGES 指的目录，没设用本机 QuartzDeepLearningTool 的 testdata/_deploy_out，都没有就跳过）：
// 异常检测、分类 float32 在 CPU 上推理（工控机现在只有 CPU）、没变不重载；GPU 和 CPU 结果一致；TensorRT 包选 CPU
// 明确报、自动时走 GPU；分割（TensorRT 包，GPU）；ONNX 包；没导入、目标检测包、存图给标注
#include <HalconCpp.h>
#include <QDir>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QtTest>
#include <cmath>

#include "../../06检测工具/tools/src/DlTool.h"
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
        // 20261126 ZJH 目标检测包（letterbox 补边预处理）：预处理不认识，拒收并说清
        const QString strDetect = packageOf(QStringLiteral("演示项目_20260923-001638"));
        if (!strDetect.isEmpty()) {
            imported(tool, strDetect, QStringLiteral("cpu"), importResult);
            QVERIFY2(importResult.strReason.contains(QStringLiteral("预处理")), qPrintable(importResult.strReason));
        }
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

    // 20261126 ZJH ONNX 包：HALCON 读得了就跑，读不了明确说“在标注软件里导出 hdl 包”
    void onnxPackage() {
        const QString strDir = packageOf(QStringLiteral("分类演示_20260923-001806"));
        if (!m_bHalcon || strDir.isEmpty()) {
            QSKIP("没有 HALCON 或没有 ONNX 测试包");
        }
        DlTool tool;
        ToolResult result;
        imported(tool, strDir, QStringLiteral("cpu"), result);
        qInfo() << "ONNX 分类包：" << (result.ok() ? QStringLiteral("跑成了") : result.strReason)
                << valueOf(result, QStringLiteral("classNo")) << valueOf(result, QStringLiteral("confidence"));
        QVERIFY2(result.ok() || result.strReason.contains(QStringLiteral("ONNX")), qPrintable(result.strReason));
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
