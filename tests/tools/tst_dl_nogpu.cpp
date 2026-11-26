// 20261126 ZJH ONNX 包在没有 CUDA 的机器上（工控机现在没显卡）：「设备」自动时退到 CPU 照样跑成、说清是 CPU；
// 选 GPU 时明确报跑不了，不报成功。用法：进程一开始把 PATH 里 CUDA、cuDNN 的目录去掉，再载模型（CUDA provider 找不到
// cudart 就载不上）。要本机的 ONNX 测试包，没有就跳过
#include <QDir>
#include <QtTest>

#include "../../06检测工具/tools/src/DlTool.h"
#include "gw/tools/Builtin.h"

using namespace gw;

class TstDlNoGpu : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void autoFallsBackToCpu() {
        QString strWhy;
        if (!toolsHaveHalcon() || !halconRuntimeOk(strWhy)) {
            QSKIP("本机没有 HALCON");
        }
        QString strRoot = qEnvironmentVariable("GW_DL_PACKAGES");
        if (strRoot.isEmpty()) {
            strRoot = QStringLiteral("E:/DevelopmentTools/QuartzDeepLearningTool/testdata/_deploy_out");
        }
        const QString strDir = strRoot + QStringLiteral("/分类演示_20260923-001806");
        if (!QFileInfo::exists(strDir + QStringLiteral("/manifest.json"))) {
            QSKIP("没有 ONNX 测试包");
        }
        // 20261126 ZJH PATH 里去掉 CUDA、cuDNN、TensorRT 的目录，装作没显卡的工控机
        QStringList listKeep;
        for (const QString& strPart : qEnvironmentVariable("PATH").split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
            if (!strPart.contains(QStringLiteral("cuda"), Qt::CaseInsensitive) &&
                !strPart.contains(QStringLiteral("cudnn"), Qt::CaseInsensitive) &&
                !strPart.contains(QStringLiteral("TensorRT"), Qt::CaseInsensitive)) {
                listKeep << strPart;
            }
        }
        qputenv("PATH", listKeep.join(QLatin1Char(';')).toLocal8Bit());
        Frame frame;
        frame.nCameraId = 1;
        frame.image = Image::create(900, 580, PixelFormat::Mono8, [](int, uchar* p, qsizetype nStride) {
            for (int y = 0; y < 580; ++y) {
                std::memset(p + y * nStride, 90, 900);
            }
        });
        const ShotImages images{frame};
        const Deadline deadline(60000);
        const ToolContext ctx{images, nullptr, Calib{}, 1, deadline, {}, 100, 1};
        // 20261126 ZJH 选 GPU：明确报
        DlTool gpu;
        ParamSet paramsGpu(JsonNode::object(), gpu.params());
        paramsGpu.set(QStringLiteral("device"), JsonNode::string(QStringLiteral("gpu")));
        paramsGpu.set(QStringLiteral("packageDir"), JsonNode::string(strDir));
        const ToolResult resultGpu = gpu.doAction(QStringLiteral("import"), ctx, paramsGpu, {});
        QVERIFY(!resultGpu.ok());
        QVERIFY2(resultGpu.strReason.contains(QStringLiteral("GPU")), qPrintable(resultGpu.strReason));
        // 20261126 ZJH 自动：退到 CPU 跑成
        DlTool tool;
        ParamSet params(JsonNode::object(), tool.params());
        params.set(QStringLiteral("device"), JsonNode::string(QStringLiteral("auto")));
        params.set(QStringLiteral("packageDir"), JsonNode::string(strDir));
        const ToolResult result = tool.doAction(QStringLiteral("import"), ctx, params, {});
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY2(tool.deviceText().startsWith(QStringLiteral("CPU")), qPrintable(tool.deviceText()));
        qInfo() << "没有 CUDA 时：" << tool.deviceText();
    }
};

QTEST_GUILESS_MAIN(TstDlNoGpu)
#include "tst_dl_nogpu.moc"
