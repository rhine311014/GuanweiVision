// 20261127 ZJH AI 找线用例（docs/19，都在自己画的已知内容的图上；要 HALCON 的深度学习授权和自带的边缘模型，没有就跳过）：
// 干净的斜边量得准（角度、位置），边点全是原图上取的；噪声重、边很淡的图上也找得到；
// 「AI 看多细」管喂给模型的尺寸，框没变不重载模型；跟随定位转了也对；
// 模型包：拿 HALCON 自带的边缘模型写成一个包导入，结果和自带的一样；没导入、种类不对的包都明确报；
// 存图给标注存的是摆正裁好的框图；框出图、选项不认识明确报；在 CPU 上的耗时记下来
#include <HalconCpp.h>
#include <QDir>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QtTest>
#include <cmath>
#include <random>

#include "../../06检测工具/tools/src/AiLineTool.h"
#include "../../06检测工具/tools/src/MeasureTools.h"
#include "gw/acq/ImageFile.h"
#include "gw/core/Follow.h"
#include "gw/tools/Builtin.h"

using namespace gw;

namespace {

// 20261127 ZJH 跑一个工具
ToolResult runTool(ITool& tool, const ParamSet& params, const ShotImages& images, std::optional<Pose2D> pose = {}) {
    const Deadline deadline(60000);
    const QList<ToolRun> listEarlier;
    const ToolContext ctx{images, pose ? &*pose : nullptr, Calib{}, 1, deadline, listEarlier, 100, 1, {}, 1};
    return tool.run(ctx, params);
}
// 20261127 ZJH 按按钮
ToolResult act(ITool& tool, const QString& strKey, ParamSet& params, const ShotImages& images) {
    const Deadline deadline(60000);
    const QList<ToolRun> listEarlier;
    const ToolContext ctx{images, nullptr, Calib{}, 1, deadline, listEarlier, 100, 1, {}, 1};
    return tool.doAction(strKey, ctx, params, {});
}

// 20261127 ZJH 参数：在缺省值上改几项
ParamSet paramsOf(const ITool& tool, std::vector<JsonMember> vecMembers = {}) {
    ParamSet params(JsonNode::object(), tool.params());
    for (const JsonMember& member : vecMembers) {
        params.set(member.first, member.second);
    }
    return params;
}

// 20261127 ZJH 取一项的值；没有或没算出来返回 NaN
double valueOf(const ToolResult& result, const char* pKey) {
    for (const ItemValue& item : result.listItems) {
        if (item.strKey == QLatin1String(pKey)) {
            return item.bValid ? item.dValue : std::nan("");
        }
    }
    return std::nan("");
}

// 20261127 ZJH 一条边的图：位姿（原点、角度）定一条过原点的线，线的一侧（件坐标 v > 0）亮、另一侧暗；
// 每个像素 4×4 超采样（边是亚像素的），再加均匀噪声 ±dNoise（固定种子）
// 参数: pose - 线过的点和线的方向; dDark、dBright - 两侧的灰度; dNoise - 噪声幅度
Frame edgeFrame(const Pose2D& pose, double dDark, double dBright, double dNoise = 0, int nWidth = 900,
                int nHeight = 580) {
    constexpr int s_nSub = 4;
    std::mt19937 rng(20261127);
    std::uniform_real_distribution<double> dist(-dNoise, dNoise);
    Frame frame;
    frame.nCameraId = 1;
    frame.image = Image::create(nWidth, nHeight, PixelFormat::Mono8, [&](int, uchar* p, qsizetype nStride) {
        for (int y = 0; y < nHeight; ++y) {
            for (int x = 0; x < nWidth; ++x) {
                double dSum = 0;
                for (int sy = 0; sy < s_nSub; ++sy) {
                    for (int sx = 0; sx < s_nSub; ++sx) {
                        const QPointF pt =
                            imageToPose(pose, QPointF(x - 0.5 + (sx + 0.5) / s_nSub, y - 0.5 + (sy + 0.5) / s_nSub));
                        dSum += pt.y() > 0 ? dBright : dDark;
                    }
                }
                const double dGray = dSum / (s_nSub * s_nSub) + (dNoise > 0 ? dist(rng) : 0.0);
                p[y * nStride + x] = static_cast<uchar>(std::clamp(std::lround(dGray), 0L, 255L));
            }
        }
    });
    return frame;
}

// 20261127 ZJH 拟合出来的线到一个点的垂直距离
double distanceTo(const ToolResult& result, const QPointF& pt) {
    if (!result.geo.optLine) {
        return std::nan("");
    }
    const QLineF line = *result.geo.optLine;
    const double dLen = line.length();
    return std::abs((pt.x() - line.x1()) * line.dy() - (pt.y() - line.y1()) * line.dx()) / dLen;
}

}  // namespace

// 20261127 ZJH AI 找线测试类
class TstAiLine : public QObject {
    Q_OBJECT

private:
    bool m_bReady = false;  // 20261127 ZJH 本机 HALCON 能用、自带的边缘模型读得出来
    QString m_strWhy;       // 20261127 ZJH 不能用的原因

    // 20261127 ZJH 一条斜 1.5° 的边（过图中心，下面亮）和量它的参数（框中心就在线上，卡尺朝上量）
    static Pose2D tiltedPose() { return Pose2D{450, 290, -1.5}; }

private Q_SLOTS:
    void initTestCase() {
        m_bReady = toolsHaveHalcon() && halconRuntimeOk(m_strWhy);
        if (!m_bReady) {
            return;
        }
        // 20261127 ZJH 自带的边缘模型读不出来（没装全、没有深度学习授权）：后面要模型的用例都跳过
        try {
            HalconCpp::HTuple htModel;
            HalconCpp::ReadDlModel("pretrained_dl_edge_extractor.hdl", &htModel);
        } catch (const HalconCpp::HException& ex) {
            m_bReady = false;
            m_strWhy = QString::fromWCharArray(ex.ErrorMessage().TextW());
        }
    }

    // 20261127 ZJH 登记在工具库的“测量”里；每个参数都有悬停说明；按钮有说明
    void registered() {
        ToolRegistry registry;
        QString strErr;
        QVERIFY2(registerBuiltinTools(registry, strErr, false), qPrintable(strErr));
        const ToolTypeInfo* pInfo = registry.find(QStringLiteral("ailine"));
        QVERIFY(pInfo);
        QCOMPARE(pInfo->strName, QStringLiteral("AI 找线"));
        QCOMPARE(pInfo->strCategory, QStringLiteral("测量"));
        AiLineTool tool;
        for (const ParamDecl& decl : tool.params()) {
            QVERIFY2(!decl.strTip.isEmpty() && !decl.strLabel.isEmpty(), qPrintable(decl.strKey));
        }
        for (const ToolAction& action : tool.actions()) {
            QVERIFY2(!action.strTip.isEmpty(), qPrintable(action.strKey));
        }
        const FrameKeys keys = tool.frameKeys();
        QCOMPARE(keys.strX, QStringLiteral("x"));
        QCOMPARE(keys.strAngle, QStringLiteral("angle"));
    }

    // 20261127 ZJH 干净的斜边：角度差不到 0.05°，线过图中心（差不到 0.15 像素），边点全是原图上取的
    void cleanEdge() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        AiLineTool tool;
        const ShotImages images{edgeFrame(tiltedPose(), 60, 200)};
        const ParamSet params = paramsOf(tool, {{QStringLiteral("length"), JsonNode::number(300)},
                                                {QStringLiteral("device"), JsonNode::string(QStringLiteral("cpu"))}});
        const ToolResult result = runTool(tool, params, images);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY2(std::abs(valueOf(result, "angle") - (-1.5)) < 0.05,
                 qPrintable(QString::number(valueOf(result, "angle"))));
        QVERIFY2(distanceTo(result, QPointF(450, 290)) < 0.15,
                 qPrintable(QString::number(distanceTo(result, QPointF(450, 290)))));
        QCOMPARE(valueOf(result, "points"), 20.0);
        QCOMPARE(valueOf(result, "aiPoints"), 0.0);
        QVERIFY(valueOf(result, "rms") < 0.1);
        QVERIFY(valueOf(result, "confidence") >= 0.7);
        QVERIFY(std::isnan(valueOf(result, "distance")));  // 20261127 ZJH 没跟随定位：没有“到定位点的距离”
        QVERIFY(tool.deviceText().startsWith(QStringLiteral("CPU")));
        // 20261127 ZJH 图上第一个是线，后面每个边点一个十字
        QCOMPARE(result.listGraphics.size(), 21);
        QCOMPARE(result.listGraphics.first().eKind, Graphic::Kind::Line);
        QVERIFY(result.geo.optLine && result.geo.optPoint);
    }

    // 20261127 ZJH 噪声重、边很淡（两侧只差 14 个灰度，噪声 ±12）：AI 找得到，线差不到 1 像素、0.5°
    void faintNoisyEdge() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        AiLineTool tool;
        const ShotImages images{edgeFrame(tiltedPose(), 100, 114, 12)};
        const ParamSet params = paramsOf(tool, {{QStringLiteral("length"), JsonNode::number(300)},
                                                {QStringLiteral("device"), JsonNode::string(QStringLiteral("cpu"))}});
        const ToolResult result = runTool(tool, params, images);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        qInfo("淡边：角度 %.3f，离真线 %.3f px，边点 %.0f 个（AI 补 %.0f 个），残差 %.3f", valueOf(result, "angle"),
              distanceTo(result, QPointF(450, 290)), valueOf(result, "points"), valueOf(result, "aiPoints"),
              valueOf(result, "rms"));
        QVERIFY(std::abs(valueOf(result, "angle") - (-1.5)) < 0.5);
        QVERIFY(distanceTo(result, QPointF(450, 290)) < 1.0);
        // 20261127 ZJH 「原图取不到边时」改成这把不要：补的点没了，AI 补的点数是 0
        ParamSet noFill = params;
        noFill.set(QStringLiteral("fill"), JsonNode::string(QStringLiteral("skip")));
        const ToolResult skipped = runTool(tool, noFill, images);
        if (skipped.ok()) {
            QCOMPARE(valueOf(skipped, "aiPoints"), 0.0);
        } else {
            QCOMPARE(skipped.nStatus, tool_status::s_nNotFound);
            QVERIFY2(skipped.strReason.contains(QStringLiteral("边强度")), qPrintable(skipped.strReason));
        }
    }

    // 20261127 ZJH 什么也没有的图（一片灰）：没找到，说清是 AI 没认出边
    void nothingThere() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        AiLineTool tool;
        const ShotImages images{edgeFrame(tiltedPose(), 120, 120)};
        const ToolResult result = runTool(tool, paramsOf(tool), images);
        QCOMPARE(result.nStatus, tool_status::s_nNotFound);
        QVERIFY2(result.strReason.contains(QStringLiteral("AI 只在")), qPrintable(result.strReason));
    }

    // 20261127 ZJH 「AI 看多细」管喂给模型的尺寸（16 的倍数、只缩不放）；框没变、只换精细度不重读模型文件
    void inputSize() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        AiLineTool tool;
        const ShotImages images{edgeFrame(tiltedPose(), 60, 200)};
        // 20261127 ZJH 框 400 × 80 = 3.2 万像素：快（1.6 万）缩到 0.7155 倍 → 288 × 64；中（3.3 万）不缩 → 400 × 80
        const auto params = [&](const char* pSize) {
            return paramsOf(tool, {{QStringLiteral("length"), JsonNode::number(400)},
                                   {QStringLiteral("aiSize"), JsonNode::string(QString::fromLatin1(pSize))},
                                   {QStringLiteral("device"), JsonNode::string(QStringLiteral("cpu"))}});
        };
        QVERIFY(runTool(tool, params("fast"), images).ok());
        QCOMPARE(tool.lastInputWidth(), 288);
        QCOMPARE(tool.lastInputHeight(), 64);
        const ToolResult normal = runTool(tool, params("normal"), images);
        QVERIFY2(normal.ok(), qPrintable(normal.strReason));
        QCOMPARE(tool.lastInputWidth(), 400);
        QCOMPARE(tool.lastInputHeight(), 80);
        QVERIFY(std::abs(valueOf(normal, "angle") - (-1.5)) < 0.05);
        QVERIFY(runTool(tool, params("fast"), images).ok());
        QCOMPARE(tool.loadCount(), 1);
        // 20261127 ZJH 小框（80 × 32）：每条边至少 64
        QVERIFY(runTool(tool,
                        paramsOf(tool, {{QStringLiteral("length"), JsonNode::number(80)},
                                        {QStringLiteral("halfLen"), JsonNode::number(16)},
                                        {QStringLiteral("calipers"), JsonNode::number(8)},
                                        {QStringLiteral("device"), JsonNode::string(QStringLiteral("cpu"))}}),
                        images)
                    .ok());
        QCOMPARE(tool.lastInputWidth(), 80);
        QCOMPARE(tool.lastInputHeight(), 64);
    }

    // 20261127 ZJH 跟随定位：框存在定位工具坐标系里，件转了 30° 也量得准；有“到定位点的距离”
    void followsLocator() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        AiLineTool tool;
        // 20261127 ZJH 件上的原点在 (430, 300)、转 30°；线在件坐标里是 v = 40（离原点 40 像素），下面亮
        const Pose2D piece{430, 300, 30};
        const QPointF ptOnLine = poseToImage(piece, QPointF(0, 40));
        const ShotImages images{edgeFrame(Pose2D{ptOnLine.x(), ptOnLine.y(), 30}, 60, 200)};
        const ParamSet params = paramsOf(tool, {{QStringLiteral("frame"), JsonNode::string(QStringLiteral("tool:1"))},
                                                {QStringLiteral("x"), JsonNode::number(0)},
                                                {QStringLiteral("y"), JsonNode::number(40)},
                                                {QStringLiteral("angle"), JsonNode::number(90)},
                                                {QStringLiteral("length"), JsonNode::number(240)},
                                                {QStringLiteral("device"), JsonNode::string(QStringLiteral("cpu"))}});
        const ToolResult result = runTool(tool, params, images, piece);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY2(std::abs(valueOf(result, "angle") - 30) < 0.05, qPrintable(QString::number(valueOf(result, "angle"))));
        QVERIFY2(std::abs(valueOf(result, "distance") - 40) < 0.15,
                 qPrintable(QString::number(valueOf(result, "distance"))));
    }

    // 20261127 ZJH 模型包：把 HALCON 自带的边缘模型写成一个包（256 × 64）导入，结果和真线对得上；「AI 模型」自动换成模型包；
    // 换回自带的也照样能跑
    void packageModel() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        HalconCpp::HTuple htModel;
        HalconCpp::ReadDlModel("pretrained_dl_edge_extractor.hdl", &htModel);
        HalconCpp::SetDlModelParam(htModel, "image_dimensions", HalconCpp::HTuple(256).Append(64).Append(1));
        HalconCpp::WriteDlModel(htModel, dir.filePath(QStringLiteral("model.hdl")).toUtf8().constData());
        QFile fileManifest(dir.filePath(QStringLiteral("manifest.json")));
        QVERIFY(fileManifest.open(QIODevice::WriteOnly));
        fileManifest.write(
            QStringLiteral(R"({"qdl_version":"1","name":"边","kind":"segment","format":"hdl","precision":"float32",)"
                           R"("weight_file":"model.hdl","preprocess":"","class_names":["背景","边"],"input_width":256,)"
                           R"("input_height":64,"input_channels":1,"range_min":-127,"range_max":128})")
                .toUtf8());
        fileManifest.close();
        AiLineTool tool;
        const ShotImages images{edgeFrame(tiltedPose(), 60, 200)};
        ParamSet params = paramsOf(tool, {{QStringLiteral("length"), JsonNode::number(300)},
                                          {QStringLiteral("device"), JsonNode::string(QStringLiteral("cpu"))},
                                          {QStringLiteral("packageDir"), JsonNode::string(dir.path())}});
        const ToolResult imported = act(tool, QStringLiteral("import"), params, images);
        QVERIFY2(imported.ok(), qPrintable(imported.strReason));
        QCOMPARE(params.text(QStringLiteral("model")), QStringLiteral("package"));
        QCOMPARE(params.text(QStringLiteral("package")), QStringLiteral("边"));
        QVERIFY(params.text(QStringLiteral("packageDir")).isEmpty());
        QCOMPARE(tool.lastInputWidth(), 256);
        QCOMPARE(tool.lastInputHeight(), 64);
        QVERIFY(std::abs(valueOf(imported, "angle") - (-1.5)) < 0.05);
        QVERIFY(distanceTo(imported, QPointF(450, 290)) < 0.15);
        // 20261127 ZJH 再跑一次不重载
        QVERIFY(runTool(tool, params, images).ok());
        QCOMPARE(tool.loadCount(), 1);
        // 20261127 ZJH 预热：模型包、自带的都行
        QString strErr;
        QVERIFY2(tool.warmUp(params, strErr), qPrintable(strErr));
        params.set(QStringLiteral("model"), JsonNode::string(QStringLiteral("builtin")));
        QVERIFY2(tool.warmUp(params, strErr), qPrintable(strErr));
        const ToolResult builtin = runTool(tool, params, images);
        QVERIFY2(builtin.ok(), qPrintable(builtin.strReason));
        QCOMPARE(tool.loadCount(), 2);
    }

    // 20261127 ZJH 模型包没导入、目录不是包、种类不对（三类的分割包）都明确报，品种里原来的不动
    void badPackage() {
        AiLineTool tool;
        const ShotImages images{edgeFrame(tiltedPose(), 60, 200)};
        // 20261127 ZJH 选了模型包却没导入：按“还没训练”报
        if (m_bReady) {
            const ToolResult none = runTool(
                tool, paramsOf(tool, {{QStringLiteral("model"), JsonNode::string(QStringLiteral("package"))}}), images);
            QCOMPARE(none.nStatus, tool_status::s_nNotTrained);
            QVERIFY2(none.strReason.contains(QStringLiteral("导入模型包")), qPrintable(none.strReason));
        }
        // 20261127 ZJH 没选目录、目录里没有清单
        ParamSet params = paramsOf(tool);
        QCOMPARE(act(tool, QStringLiteral("import"), params, images).nStatus, tool_status::s_nCalcFailed);
        QTemporaryDir dir;
        params.set(QStringLiteral("packageDir"), JsonNode::string(dir.path()));
        const ToolResult noManifest = act(tool, QStringLiteral("import"), params, images);
        QVERIFY2(noManifest.strReason.contains(QStringLiteral("manifest.json")), qPrintable(noManifest.strReason));
        // 20261127 ZJH 三类的分割包：拒收，说清只认“背景 + 边”两类
        QFile fileManifest(dir.filePath(QStringLiteral("manifest.json")));
        QVERIFY(fileManifest.open(QIODevice::WriteOnly));
        fileManifest.write(
            QStringLiteral(
                R"({"qdl_version":"1","name":"三类","kind":"segment","format":"hdl","precision":"float32",)"
                R"("weight_file":"model.hdl","preprocess":"","class_names":["背景","划痕","脏污"],"input_width":256,)"
                R"("input_height":64,"input_channels":1,"range_min":-127,"range_max":128})")
                .toUtf8());
        fileManifest.close();
        QFile fileWeights(dir.filePath(QStringLiteral("model.hdl")));
        QVERIFY(fileWeights.open(QIODevice::WriteOnly));
        fileWeights.write("x");
        fileWeights.close();
        const ToolResult threeClasses = act(tool, QStringLiteral("import"), params, images);
        QCOMPARE(threeClasses.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(threeClasses.strReason.contains(QStringLiteral("两类")), qPrintable(threeClasses.strReason));
        QCOMPARE(params.text(QStringLiteral("model")), QStringLiteral("builtin"));
        QVERIFY(params.models().isEmpty());
        // 20261127 ZJH 没有这个按钮
        QCOMPARE(act(tool, QStringLiteral("nope"), params, images).nStatus, tool_status::s_nCalcFailed);
    }

    // 20261127 ZJH 存图给标注：存的是摆正裁好的框图（宽 = 线长，高 = 两倍半长）；没选目录明确报
    void saveLabel() {
        if (!toolsHaveHalcon()) {
            QSKIP("没有 HALCON");
        }
        QString strWhy;
        if (!halconRuntimeOk(strWhy)) {
            QSKIP(qPrintable(strWhy));
        }
        AiLineTool tool;
        const ShotImages images{edgeFrame(tiltedPose(), 60, 200)};
        ParamSet params = paramsOf(tool, {{QStringLiteral("length"), JsonNode::number(300)},
                                          {QStringLiteral("halfLen"), JsonNode::number(40)}});
        QCOMPARE(act(tool, QStringLiteral("saveLabel"), params, images).nStatus, tool_status::s_nCalcFailed);
        QTemporaryDir dir;
        params.set(QStringLiteral("labelDir"), JsonNode::string(dir.path()));
        const ToolResult saved = act(tool, QStringLiteral("saveLabel"), params, images);
        QVERIFY2(saved.ok(), qPrintable(saved.strReason));
        const QStringList listFiles = QDir(dir.path()).entryList({QStringLiteral("*.png")}, QDir::Files);
        QCOMPARE(listFiles.size(), 1);
        HalconCpp::HImage hoSaved(dir.filePath(listFiles.first()).toUtf8().constData());
        Hlong nW = 0, nH = 0;
        hoSaved.GetImageSize(&nW, &nH);
        QCOMPARE(nW, 300);
        QCOMPARE(nH, 80);
        // 20261127 ZJH 卡尺朝上量、下面亮：裁出来的图里上半暗、下半亮（没转反）
        QVERIFY(hoSaved.GetGrayval(10, 150)[0].D() < 100);
        QVERIFY(hoSaved.GetGrayval(70, 150)[0].D() > 160);
    }

    // 20261127 ZJH 框跑到图外、选项不认识、平滑太大：明确报
    void badInput() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        AiLineTool tool;
        const ShotImages images{edgeFrame(tiltedPose(), 60, 200)};
        const ToolResult outside =
            runTool(tool, paramsOf(tool, {{QStringLiteral("x"), JsonNode::number(-50)}}), images);
        QCOMPARE(outside.nStatus, tool_status::s_nOutOfImage);
        const ToolResult badChoiceResult = runTool(
            tool, paramsOf(tool, {{QStringLiteral("aiSize"), JsonNode::string(QStringLiteral("huge"))}}), images);
        QCOMPARE(badChoiceResult.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(badChoiceResult.strReason.contains(QStringLiteral("AI 看多细")),
                 qPrintable(badChoiceResult.strReason));
        const ToolResult badSigmaResult =
            runTool(tool, paramsOf(tool, {{QStringLiteral("sigma"), JsonNode::number(24)}}), images);
        QCOMPARE(badSigmaResult.nStatus, tool_status::s_nCalcFailed);
        // 20261127 ZJH 没图
        QCOMPARE(runTool(tool, paramsOf(tool), ShotImages{}).nStatus, tool_status::s_nNoImage);
        // 20261127 ZJH 整拍已经超时：回超时，不出半个结果
        const Deadline expired(0);
        const QList<ToolRun> listEarlier;
        const ToolContext ctx{images, nullptr, Calib{}, 1, expired, listEarlier, 100, 1, {}, 1};
        QCOMPARE(tool.run(ctx, paramsOf(tool)).nStatus, tool_status::s_nTimeout);
    }

    // 20261127 ZJH 在 CPU 上的耗时：缺省的框（200 × 80，快）一次推理加取点；记下来，不超过 300 ms（本机约 30 ~ 40 ms）
    void cpuTime() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        AiLineTool tool;
        const ShotImages images{edgeFrame(tiltedPose(), 60, 200)};
        const ParamSet params = paramsOf(tool, {{QStringLiteral("device"), JsonNode::string(QStringLiteral("cpu"))}});
        QString strErr;
        QVERIFY2(tool.warmUp(params, strErr), qPrintable(strErr));
        QVERIFY(runTool(tool, params, images).ok());
        QElapsedTimer timer;
        timer.start();
        constexpr int s_nRuns = 5;
        for (int i = 0; i < s_nRuns; ++i) {
            QVERIFY(runTool(tool, params, images).ok());
        }
        const double dMs = timer.nsecsElapsed() / 1e6 / s_nRuns;
        qInfo("AI 找线（%d × %d，%s）：每次 %.1f ms", tool.lastInputWidth(), tool.lastInputHeight(),
              qPrintable(tool.deviceText()), dMs);
        QVERIFY(dMs < 300);
    }

    // 20261127 ZJH 现场图（图片不进仓库）：环境变量 GW_AI_LINE_REAL 给了才跑，写成
    // “目录|框中心 x,框中心 y,角度,半长,线长|设备|AI 看多细|边强度,平滑,极性”。逐张跑 AI 找线和同一个框的找线，
    // 每张一行：各自的角度、线中点、边点数、残差、用时
    void realImages() {
        const QStringList listSpec = qEnvironmentVariable("GW_AI_LINE_REAL").split(QLatin1Char('|'));
        if (listSpec.size() < 5) {
            QSKIP("没设 GW_AI_LINE_REAL");
        }
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        const QDir dir(listSpec[0]);
        const QStringList listBox = listSpec[1].split(QLatin1Char(','));
        const QStringList listEdge = listSpec[4].split(QLatin1Char(','));
        QVERIFY(listBox.size() == 5 && listEdge.size() == 3);
        const auto setup = [&](const ITool& tool) {
            return paramsOf(tool, {{QStringLiteral("x"), JsonNode::number(listBox[0].toDouble())},
                                   {QStringLiteral("y"), JsonNode::number(listBox[1].toDouble())},
                                   {QStringLiteral("angle"), JsonNode::number(listBox[2].toDouble())},
                                   {QStringLiteral("halfLen"), JsonNode::number(listBox[3].toDouble())},
                                   {QStringLiteral("length"), JsonNode::number(listBox[4].toDouble())},
                                   {QStringLiteral("calipers"), JsonNode::number(20)},
                                   {QStringLiteral("width"), JsonNode::number(20)},
                                   {QStringLiteral("threshold"), JsonNode::number(listEdge[0].toDouble())},
                                   {QStringLiteral("sigma"), JsonNode::number(listEdge[1].toDouble())},
                                   {QStringLiteral("polarity"), JsonNode::string(listEdge[2])}});
        };
        AiLineTool ai;
        LineTool classic;
        ParamSet paramsAi = setup(ai);
        paramsAi.set(QStringLiteral("device"), JsonNode::string(listSpec[2]));
        paramsAi.set(QStringLiteral("aiSize"), JsonNode::string(listSpec[3]));
        const ParamSet paramsClassic = setup(classic);
        const auto describe = [](const ToolResult& result) {
            if (!result.ok()) {
                return QStringLiteral("没找到（%1）").arg(result.strReason.left(50));
            }
            const QPointF ptMid = result.geo.optLine ? result.geo.optLine->center() : QPointF();
            return QStringLiteral("角度 %1°，中点 (%2, %3)，%4 点，残差 %5")
                .arg(valueOf(result, "angle"), 0, 'f', 3)
                .arg(ptMid.x(), 0, 'f', 2)
                .arg(ptMid.y(), 0, 'f', 2)
                .arg(valueOf(result, "points"), 0, 'f', 0)
                .arg(valueOf(result, "rms"), 0, 'f', 2);
        };
        int nShown = 0;
        for (const QString& strName : dir.entryList(QDir::Files, QDir::Name)) {
            if (!isImageFileName(strName) || nShown >= 12) {
                continue;
            }
            ++nShown;
            QString strErr;
            Frame frame;
            frame.nCameraId = 1;
            frame.image = readImageFile(dir.filePath(strName), strErr);
            const ShotImages images{frame};
            runTool(ai, paramsAi, images);  // 20261127 ZJH 头一次带着载模型的时间，不算
            QElapsedTimer timer;
            timer.start();
            const ToolResult byAi = runTool(ai, paramsAi, images);
            const double dAiMs = timer.nsecsElapsed() / 1e6;
            timer.restart();
            const ToolResult byClassic = runTool(classic, paramsClassic, images);
            const double dClassicMs = timer.nsecsElapsed() / 1e6;
            qInfo("%s：AI 找线 %s，AI 补 %.0f 点，喂 %d × %d，%.0f ms；找线 %s，%.0f ms", qPrintable(strName.right(22)),
                  qPrintable(describe(byAi)), valueOf(byAi, "aiPoints"), ai.lastInputWidth(), ai.lastInputHeight(),
                  dAiMs, qPrintable(describe(byClassic)), dClassicMs);
        }
    }
};

QTEST_GUILESS_MAIN(TstAiLine)
#include "tst_ai_line.moc"
