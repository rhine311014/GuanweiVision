// 20261127 ZJH AI 匹配用例（docs/19，都在自己画的已知内容的图上；要 HALCON 的深度学习授权和自带的 resnet50，没有就跳过）：
// 训练图上找得到，位姿就是定位点；件挪了、转了 73°、旁边有别的东西，位置差不到 0.3 像素、角度差不到 0.2°，
// 和轮廓匹配整图找的一样；一图三个件找得全；不做精定位时出 AI 的大概位置；精定位对不上时按选的办（不要 / 大概位置，
// 大概位置的「分数」没有值）；搜索范围管用、跟随定位；范围太大、时间不够明确报；没训练、改了要重新训练明确报；
// 模板没变不重备；耗时记下来
#include <HalconCpp.h>
#include <QDir>
#include <QElapsedTimer>
#include <QtTest>
#include <cmath>
#include <random>

#include "../../06检测工具/tools/src/AiMatchTool.h"
#include "gw/acq/ImageFile.h"
#include "gw/core/Follow.h"
#include "gw/tools/Builtin.h"

using namespace gw;

namespace {

// 20261127 ZJH 跑一个工具
ToolResult runTool(ITool& tool, const ParamSet& params, const ShotImages& images, std::optional<Pose2D> pose = {},
                   int nBudgetMs = 60000) {
    const Deadline deadline(nBudgetMs);
    const QList<ToolRun> listEarlier;
    const ToolContext ctx{images, pose ? &*pose : nullptr, Calib{}, 1, deadline, listEarlier, 100, 1, {}, 1};
    return tool.run(ctx, params);
}
// 20261127 ZJH 训练
ToolResult trainOn(ITool& tool, ParamSet& params, const ShotImages& images) {
    const Deadline deadline(120000);
    const QList<ToolRun> listEarlier;
    const ToolContext ctx{images, nullptr, Calib{}, 1, deadline, listEarlier, 100, 1, {}, 1};
    return tool.doAction(QStringLiteral("train"), ctx, params, {});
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

// 20261127 ZJH 一个件（件坐标，原点在件的中间）：一块 100 × 70 的亮板，左上角缺一块 40 × 30，板上一个暗圆孔
// （不对称，转了能分出方向）。在件里返回灰度，不在返回负数
double pieceGray(const QPointF& pt) {
    if (std::abs(pt.x()) > 50 || std::abs(pt.y()) > 35) {
        return -1;
    }
    if (pt.x() < -10 && pt.y() < -5) {
        return -1;  // 20261127 ZJH 缺的那一块
    }
    if (std::hypot(pt.x() - 22, pt.y() - 8) < 11) {
        return 70;  // 20261127 ZJH 暗圆孔
    }
    return 205;
}

// 20261127 ZJH 一张图：暗底（60）上放几个件（位姿 = 件的中间和角度），可加干扰（几个亮圆、亮条）和噪声；每像素 3×3 超采样
Frame scene(const QList<Pose2D>& listPieces, bool bClutter = false, double dNoise = 4, int nWidth = 900,
            int nHeight = 580) {
    constexpr int s_nSub = 3;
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
                        const QPointF pt(x - 0.5 + (sx + 0.5) / s_nSub, y - 0.5 + (sy + 0.5) / s_nSub);
                        double dGray = 60;
                        // 20261127 ZJH 干扰：两个亮圆、一条亮条（不像件）
                        if (bClutter && (std::hypot(pt.x() - 120, pt.y() - 470) < 38 ||
                                         std::hypot(pt.x() - 800, pt.y() - 90) < 30 ||
                                         (std::abs(pt.x() - 700) < 90 && std::abs(pt.y() - 500) < 9))) {
                            dGray = 190;
                        }
                        for (const Pose2D& pose : listPieces) {
                            const double dPiece = pieceGray(imageToPose(pose, pt));
                            if (dPiece >= 0) {
                                dGray = dPiece;
                            }
                        }
                        dSum += dGray;
                    }
                }
                const double dGray = dSum / (s_nSub * s_nSub) + (dNoise > 0 ? dist(rng) : 0.0);
                p[y * nStride + x] = static_cast<uchar>(std::clamp(std::lround(dGray), 0L, 255L));
            }
        }
    });
    return frame;
}

// 20261127 ZJH 训练时件在哪
Pose2D trainPose() {
    return Pose2D{300, 250, 0};
}

// 20261127 ZJH 参数：训练框 130 × 100 套在训练图的件上，定位点在圆孔中心（偏离框中心），整圈找
ParamSet matchParams(const ITool& tool, std::vector<JsonMember> vecMore = {}) {
    ParamSet params(JsonNode::object(), tool.params());
    params.set(QStringLiteral("box"), JsonNode::object({{QStringLiteral("x"), JsonNode::number(300)},
                                                        {QStringLiteral("y"), JsonNode::number(250)},
                                                        {QStringLiteral("w"), JsonNode::number(130)},
                                                        {QStringLiteral("h"), JsonNode::number(100)}}));
    params.set(QStringLiteral("origin"), JsonNode::object({{QStringLiteral("x"), JsonNode::number(322)},
                                                           {QStringLiteral("y"), JsonNode::number(258)}}));
    params.set(QStringLiteral("angleRange"), JsonNode::number(180));
    params.set(QStringLiteral("device"), JsonNode::string(QStringLiteral("cpu")));
    for (const JsonMember& member : vecMore) {
        params.set(member.first, member.second);
    }
    return params;
}

// 20261127 ZJH 件在 pose 时定位点（圆孔中心）在图上哪
QPointF originAt(const Pose2D& pose) {
    return poseToImage(pose, QPointF(22, 8));
}

// 20261127 ZJH 两个角度差多少（度，0 ~ 180）
double angleDiff(double dA, double dB) {
    double dD = std::fmod(std::abs(dA - dB), 360.0);
    return dD > 180 ? 360 - dD : dD;
}

}  // namespace

// 20261127 ZJH AI 匹配测试类
class TstAiMatch : public QObject {
    Q_OBJECT

private:
    bool m_bReady = false;  // 20261127 ZJH 本机 HALCON 能用、AI 模型建得出来
    QString m_strWhy;       // 20261127 ZJH 不能用的原因

private Q_SLOTS:
    void initTestCase() {
        m_bReady = toolsHaveHalcon() && halconRuntimeOk(m_strWhy);
        if (!m_bReady) {
            return;
        }
        // 20261127 ZJH AI 模型建不出来（没装全、没有深度学习授权）：后面要它的用例都跳过
        try {
            HalconCpp::HTuple htModel;
            HalconCpp::CreateDeepCountingModel(HalconCpp::HTuple(), HalconCpp::HTuple(), &htModel);
        } catch (const HalconCpp::HException& ex) {
            m_bReady = false;
            m_strWhy = QString::fromWCharArray(ex.ErrorMessage().TextW());
        }
    }

    // 20261127 ZJH 登记在工具库的“定位”里，是定位工具；参数都有悬停说明；没有多模板那一项和它的按钮
    void registered() {
        ToolRegistry registry;
        QString strErr;
        QVERIFY2(registerBuiltinTools(registry, strErr, false), qPrintable(strErr));
        const ToolTypeInfo* pInfo = registry.find(QStringLiteral("aimatch"));
        QVERIFY(pInfo);
        QCOMPARE(pInfo->strName, QStringLiteral("AI 匹配"));
        QCOMPARE(pInfo->strCategory, QStringLiteral("定位"));
        AiMatchTool tool;
        QVERIFY(tool.isLocator());
        QStringList listKeys;
        for (const ParamDecl& decl : tool.params()) {
            QVERIFY2(!decl.strTip.isEmpty() && !decl.strLabel.isEmpty(), qPrintable(decl.strKey));
            listKeys << decl.strKey;
        }
        for (const char* pKey : {"aiScore", "aiFine", "aiOnFail", "device", "box", "origin", "search", "angleRange"}) {
            QVERIFY2(listKeys.contains(QLatin1String(pKey)), pKey);
        }
        QVERIFY(!listKeys.contains(QStringLiteral("modelCount")));
        // 20261127 ZJH AI 的几项排在「靠什么认」前面
        QVERIFY(listKeys.indexOf(QStringLiteral("aiScore")) < listKeys.indexOf(QStringLiteral("method")));
        QStringList listActions;
        for (const ToolAction& action : tool.actions()) {
            listActions << action.strKey;
        }
        QCOMPARE(listActions, QStringList({QStringLiteral("fitbox"), QStringLiteral("train")}));
        const FrameKeys keys = tool.frameKeys();
        QCOMPARE(keys.strGroup, QStringLiteral("search"));
    }

    // 20261127 ZJH 没训练：明确报；训练后训练图上找得到，位姿就是定位点、角度 0
    void trainAndFind() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        AiMatchTool tool;
        const ShotImages images{scene({trainPose()})};
        ParamSet params = matchParams(tool);
        QCOMPARE(runTool(tool, params, images).nStatus, tool_status::s_nNotTrained);
        QString strErr;
        QVERIFY(!tool.warmUp(params, strErr));
        const ToolResult trained = trainOn(tool, params, images);
        QVERIFY2(trained.ok(), qPrintable(trained.strReason));
        QVERIFY(params.boolean(QStringLiteral("trained")));
        QVERIFY(!params.models().value(QStringLiteral("aitp")).isEmpty());
        QVERIFY(trained.pose);
        QVERIFY2(std::hypot(trained.pose->dX - 322, trained.pose->dY - 258) < 0.2,
                 qPrintable(QStringLiteral("%1, %2").arg(trained.pose->dX).arg(trained.pose->dY)));
        QVERIFY(angleDiff(trained.pose->dAngleDeg, 0) < 0.1);
        QCOMPARE(valueOf(trained, "count"), 1.0);
        QCOMPARE(valueOf(trained, "fineCount"), 1.0);
        QVERIFY(valueOf(trained, "score") > 0.9);
        QVERIFY(valueOf(trained, "aiScore") >= 0.5);
        QCOMPARE(trained.listFound.size(), 1);
        QVERIFY(tool.deviceText().startsWith(QStringLiteral("CPU")));
        QVERIFY2(tool.warmUp(params, strErr), qPrintable(strErr));
        // 20261127 ZJH AI 的模板丢了：要重新训练
        ParamSet lost = params;
        lost.setModel(QStringLiteral("aitp"), QByteArray());
        QCOMPARE(runTool(tool, lost, images).nStatus, tool_status::s_nNotTrained);
    }

    // 20261127 ZJH 件挪了、转了 73°，旁边有别的东西：位置差不到 0.3 像素、角度差不到 0.2°，和轮廓匹配整图找的一样；
    // 再跑不重备模板
    void movedAndRotated() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        AiMatchTool tool;
        ParamSet params = matchParams(tool);
        QVERIFY(trainOn(tool, params, {scene({trainPose()})}).ok());
        const Pose2D moved{560.3, 310.6, 73};
        const ShotImages images{scene({moved}, true)};
        const ToolResult result = runTool(tool, params, images);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        const QPointF ptTruth = originAt(moved);
        qInfo("挪了转了：差 %.3f px、%.3f°，轮廓分数 %.3f，AI 相似度 %.3f，范围是训练框的 %.0f 倍",
              std::hypot(result.pose->dX - ptTruth.x(), result.pose->dY - ptTruth.y()),
              angleDiff(result.pose->dAngleDeg, 73), valueOf(result, "score"), valueOf(result, "aiScore"),
              tool.lastRatio());
        QVERIFY(std::hypot(result.pose->dX - ptTruth.x(), result.pose->dY - ptTruth.y()) < 0.3);
        QVERIFY(angleDiff(result.pose->dAngleDeg, 73) < 0.2);
        QCOMPARE(valueOf(result, "fineCount"), 1.0);
        // 20261127 ZJH 轮廓匹配同样的参数整图找：同一个地方
        ShapeTool shape;
        ParamSet paramsShape(params.stored(), shape.params(), params.models());
        const ToolResult byShape = runTool(shape, paramsShape, images);
        QVERIFY2(byShape.ok(), qPrintable(byShape.strReason));
        QVERIFY(std::hypot(result.pose->dX - byShape.pose->dX, result.pose->dY - byShape.pose->dY) < 0.05);
        QVERIFY(angleDiff(result.pose->dAngleDeg, byShape.pose->dAngleDeg) < 0.05);
        QVERIFY(runTool(tool, params, images).ok());
        QCOMPARE(tool.prepareCount(), 1);
    }

    // 20261127 ZJH 一图三个件（各转各的）：找几个 = 3 找得全，每件都精定位成了；找几个 = 1 只报一个
    void threePieces() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        AiMatchTool tool;
        ParamSet params = matchParams(tool, {{QStringLiteral("count"), JsonNode::number(3)}});
        QVERIFY(trainOn(tool, params, {scene({trainPose()})}).ok());
        const QList<Pose2D> listPoses{{200, 150, 20}, {620, 180, -140}, {430, 430, 95}};
        const ShotImages images{scene(listPoses, true)};
        const ToolResult result = runTool(tool, params, images);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QCOMPARE(valueOf(result, "count"), 3.0);
        QCOMPARE(valueOf(result, "fineCount"), 3.0);
        QCOMPARE(result.listFound.size(), 3);
        for (const Pose2D& pose : listPoses) {
            const QPointF ptTruth = originAt(pose);
            const bool bHit = std::any_of(result.listFound.begin(), result.listFound.end(), [&](const FoundPiece& f) {
                return std::hypot(f.pose.dX - ptTruth.x(), f.pose.dY - ptTruth.y()) < 0.3 &&
                       angleDiff(f.pose.dAngleDeg, pose.dAngleDeg) < 0.2;
            });
            QVERIFY2(bHit, qPrintable(QStringLiteral("%1, %2").arg(pose.dX).arg(pose.dY)));
        }
        // 20261127 ZJH 每件的图形范围首尾相接、盖满
        qsizetype nAt = 0;
        for (const FoundPiece& found : result.listFound) {
            QCOMPARE(found.nFrom, nAt);
            QVERIFY(found.nTo > found.nFrom);
            nAt = found.nTo;
        }
        QCOMPARE(nAt, result.listGraphics.size());
        ParamSet one = params;
        one.set(QStringLiteral("count"), JsonNode::number(1));
        const ToolResult single = runTool(tool, one, images);
        QVERIFY(single.ok());
        QCOMPARE(single.listFound.size(), 1);
        // 20261127 ZJH 图里只有一个件、找几个 = 3：只报一个（AI 在同一个件上认出好几处也不重复报）
        const ToolResult onlyOne = runTool(tool, params, {scene({Pose2D{430, 300, 50}}, true)});
        QVERIFY2(onlyOne.ok(), qPrintable(onlyOne.strReason));
        QCOMPARE(onlyOne.listFound.size(), 1);
        QCOMPARE(valueOf(onlyOne, "count"), 1.0);
    }

    // 20261127 ZJH 训练后挪了训练框没重新训练：不做精定位时也明确报（那时没有轮廓那一步替它查）
    void staleBoxCoarseOnly() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        AiMatchTool tool;
        ParamSet params = matchParams(tool, {{QStringLiteral("aiFine"), JsonNode::string(QStringLiteral("none"))}});
        const ShotImages images{scene({trainPose()})};
        QVERIFY(trainOn(tool, params, images).ok());
        QVERIFY(runTool(tool, params, images).ok());
        params.set(QStringLiteral("box"), JsonNode::object({{QStringLiteral("x"), JsonNode::number(320)},
                                                            {QStringLiteral("y"), JsonNode::number(250)},
                                                            {QStringLiteral("w"), JsonNode::number(130)},
                                                            {QStringLiteral("h"), JsonNode::number(100)}}));
        const ToolResult stale = runTool(tool, params, images);
        QCOMPARE(stale.nStatus, tool_status::s_nNotTrained);
        QVERIFY2(stale.strReason.contains(QStringLiteral("训练框")), qPrintable(stale.strReason));
    }

    // 20261127 ZJH 同一个工具先按“角度中心 −90、范围 ±30”训练，再改成中心 0 重新训练：模板照样备得出来
    // （AI 的角度起点、终点要按顺序设，新起点比旧终点大时直接设会被 HALCON 拒）
    void retrainOtherAngles() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        AiMatchTool tool;
        ParamSet params = matchParams(tool, {{QStringLiteral("angleRange"), JsonNode::number(30)},
                                             {QStringLiteral("angleCenter"), JsonNode::number(-90)}});
        const ShotImages turned{scene({Pose2D{300, 250, -90}})};
        // 20261127 ZJH 训练图上件就是转了 −90° 放的；训练框要套住它转过以后的样子
        params.set(QStringLiteral("box"), JsonNode::object({{QStringLiteral("x"), JsonNode::number(300)},
                                                            {QStringLiteral("y"), JsonNode::number(250)},
                                                            {QStringLiteral("w"), JsonNode::number(100)},
                                                            {QStringLiteral("h"), JsonNode::number(130)}}));
        params.set(QStringLiteral("origin"), JsonNode::object({{QStringLiteral("x"), JsonNode::number(300)},
                                                               {QStringLiteral("y"), JsonNode::number(250)}}));
        const ToolResult first = trainOn(tool, params, turned);
        QVERIFY2(first.ok(), qPrintable(first.strReason));
        params.set(QStringLiteral("angleCenter"), JsonNode::number(0));
        const ToolResult second = trainOn(tool, params, turned);
        QVERIFY2(second.ok(), qPrintable(second.strReason));
        QVERIFY(!second.strReason.contains(QStringLiteral("备不了")));
        QCOMPARE(tool.prepareCount(), 2);
        // 20261127 ZJH 再改成整圈
        params.set(QStringLiteral("angleRange"), JsonNode::number(180));
        const ToolResult third = trainOn(tool, params, turned);
        QVERIFY2(third.ok() && !third.strReason.contains(QStringLiteral("备不了")), qPrintable(third.strReason));
    }

    // 20261127 ZJH 一图三个件、精定位都对不上（最低分数 1）、选了用大概位置：三个都报、都没有分数、都是要留意的颜色；
    // 选“这件不要”时没找到
    void threeCoarse() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        AiMatchTool tool;
        ParamSet params = matchParams(tool, {{QStringLiteral("autoTune"), JsonNode::boolean(false)},
                                             {QStringLiteral("minScore"), JsonNode::number(1.0)},
                                             {QStringLiteral("count"), JsonNode::number(3)},
                                             {QStringLiteral("aiOnFail"), JsonNode::string(QStringLiteral("coarse"))}});
        trainOn(tool, params, {scene({trainPose()}, false, 0)});
        QVERIFY(params.boolean(QStringLiteral("trained")));
        const ShotImages images{scene({{200, 150, 20}, {620, 180, -140}, {430, 430, 95}}, false, 12)};
        const ToolResult result = runTool(tool, params, images);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QCOMPARE(result.listFound.size(), 3);
        QCOMPARE(valueOf(result, "fineCount"), 0.0);
        QVERIFY(std::isnan(valueOf(result, "score")));
        for (const Graphic& graphic : result.listGraphics) {
            QVERIFY(graphic.bWarn);
        }
        params.set(QStringLiteral("aiOnFail"), JsonNode::string(QStringLiteral("drop")));
        QCOMPARE(runTool(tool, params, images).nStatus, tool_status::s_nNotFound);
    }

    // 20261127 ZJH 不做精定位：出 AI 的大概位置（差不到半个训练框，角度按 30° 一档差不到 16°），「分数」是 AI 相似度
    void coarseOnly() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        AiMatchTool tool;
        ParamSet params = matchParams(tool, {{QStringLiteral("aiFine"), JsonNode::string(QStringLiteral("none"))},
                                             {QStringLiteral("aiScore"), JsonNode::number(0.4)}});
        QVERIFY(trainOn(tool, params, {scene({trainPose()})}).ok());
        const Pose2D moved{560.3, 310.6, 60};
        const ToolResult result = runTool(tool, params, {scene({moved}, true)});
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        const QPointF ptTruth = originAt(moved);
        qInfo("只用 AI：差 %.1f px、%.1f°", std::hypot(result.pose->dX - ptTruth.x(), result.pose->dY - ptTruth.y()),
              angleDiff(result.pose->dAngleDeg, 60));
        // 20261127 ZJH 定位点离框中心 23 像素：偏移没按角度转过去的话会差出 20 多像素
        QVERIFY(std::hypot(result.pose->dX - ptTruth.x(), result.pose->dY - ptTruth.y()) < 16);
        QVERIFY(angleDiff(result.pose->dAngleDeg, 60) < 16);
        QCOMPARE(valueOf(result, "fineCount"), 0.0);
        QCOMPARE(valueOf(result, "score"), valueOf(result, "aiScore"));
        // 20261127 ZJH 没做精定位：画的是正常颜色
        for (const Graphic& graphic : result.listGraphics) {
            QVERIFY(!graphic.bWarn);
        }
    }

    // 20261127 ZJH 精定位对不上（最低分数手动设成 1，有噪声的图上到不了）：这件不要 → 没找到，说清 AI 认出了、轮廓没对上；
    // 用 AI 的大概位置 → 找到，「分数」没有值，图形是要留意的颜色
    void fineFails() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        AiMatchTool tool;
        ParamSet params = matchParams(tool, {{QStringLiteral("autoTune"), JsonNode::boolean(false)},
                                             {QStringLiteral("minScore"), JsonNode::number(1.0)}});
        const ToolResult trained = trainOn(tool, params, {scene({trainPose()}, false, 0)});
        QVERIFY2(params.boolean(QStringLiteral("trained")), qPrintable(trained.strReason));
        const Pose2D moved{560.3, 310.6, 73};
        const ShotImages images{scene({moved}, true, 12)};
        const ToolResult dropped = runTool(tool, params, images);
        QVERIFY2(dropped.nStatus == tool_status::s_nNotFound, qPrintable(dropped.strReason));
        QVERIFY2(dropped.strReason.contains(QStringLiteral("AI 认出了")) &&
                     dropped.strReason.contains(QStringLiteral("精定位")),
                 qPrintable(dropped.strReason));
        ParamSet coarse = params;
        coarse.set(QStringLiteral("aiOnFail"), JsonNode::string(QStringLiteral("coarse")));
        const ToolResult result = runTool(tool, coarse, images);
        QVERIFY2(result.ok(), qPrintable(result.strReason));
        QVERIFY(result.pose);
        const QPointF ptTruth = originAt(moved);
        qInfo("精定位没对上、用大概位置：差 %.1f px、%.1f°",
              std::hypot(result.pose->dX - ptTruth.x(), result.pose->dY - ptTruth.y()),
              angleDiff(result.pose->dAngleDeg, 73));
        QVERIFY(std::hypot(result.pose->dX - ptTruth.x(), result.pose->dY - ptTruth.y()) < 25);
        QVERIFY(std::isnan(valueOf(result, "score")));
        QCOMPARE(valueOf(result, "fineCount"), 0.0);
        QCOMPARE(valueOf(result, "count"), 1.0);
        QVERIFY(!result.listGraphics.isEmpty());
        for (const Graphic& graphic : result.listGraphics) {
            QVERIFY(graphic.bWarn);
        }
    }

    // 20261127 ZJH 搜索范围：件在范围外没找到，在范围里找得到；跟随定位时范围跟着走
    void searchRange() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        AiMatchTool tool;
        ParamSet params = matchParams(tool);
        QVERIFY(trainOn(tool, params, {scene({trainPose()})}).ok());
        const Pose2D moved{600, 300, 40};
        const ShotImages images{scene({moved})};
        const auto search = [](double dX, double dY, double dW, double dH) {
            return JsonNode::object({{QStringLiteral("x"), JsonNode::number(dX)},
                                     {QStringLiteral("y"), JsonNode::number(dY)},
                                     {QStringLiteral("w"), JsonNode::number(dW)},
                                     {QStringLiteral("h"), JsonNode::number(dH)}});
        };
        ParamSet outside = params;
        outside.set(QStringLiteral("search"), search(200, 200, 200, 200));
        QCOMPARE(runTool(tool, outside, images).nStatus, tool_status::s_nNotFound);
        ParamSet inside = params;
        inside.set(QStringLiteral("search"), search(600, 300, 240, 200));
        const ToolResult found = runTool(tool, inside, images);
        QVERIFY2(found.ok(), qPrintable(found.strReason));
        const QPointF ptTruth = originAt(moved);
        QVERIFY(std::hypot(found.pose->dX - ptTruth.x(), found.pose->dY - ptTruth.y()) < 0.3);
        // 20261127 ZJH 范围小了：AI 找的那一块是训练框的十来倍，不是整张图的四十倍
        QVERIFY2(tool.lastRatio() < 12, qPrintable(QString::number(tool.lastRatio())));
        // 20261127 ZJH 跟随定位：范围存在定位工具坐标系里（原点在 (500, 250)、转 30°），放回图上还是套着件
        const Pose2D locator{500, 250, 30};
        const PlacedPoint ptLocal = fromImage(locator, 600, 300, 0);
        ParamSet follow = params;
        follow.set(QStringLiteral("frame"), JsonNode::string(QStringLiteral("tool:1")));
        follow.set(QStringLiteral("search"), JsonNode::object({{QStringLiteral("x"), JsonNode::number(ptLocal.dX)},
                                                               {QStringLiteral("y"), JsonNode::number(ptLocal.dY)},
                                                               {QStringLiteral("w"), JsonNode::number(240)},
                                                               {QStringLiteral("h"), JsonNode::number(200)},
                                                               {QStringLiteral("a"), JsonNode::number(0)}}));
        const ToolResult followed = runTool(tool, follow, images, locator);
        QVERIFY2(followed.ok(), qPrintable(followed.strReason));
        QVERIFY(std::hypot(followed.pose->dX - ptTruth.x(), followed.pose->dY - ptTruth.y()) < 0.3);
        // 20261127 ZJH 跟随着、定位却没找到：明确报
        QCOMPARE(runTool(tool, follow, images).nStatus, tool_status::s_nNoLocator);
    }

    // 20261127 ZJH 范围太大（3200 × 3200 的图上全图找 30 × 30 的框，一万多倍）：明确报，不闷头算；
    // 这一拍剩的时间不够也先报超时
    void tooLargeOrNoTime() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        AiMatchTool tool;
        // 20261127 ZJH 大图上一个小方块
        Frame big;
        big.nCameraId = 1;
        big.image = Image::create(3200, 3200, PixelFormat::Mono8, [](int, uchar* p, qsizetype nStride) {
            for (int y = 0; y < 3200; ++y) {
                for (int x = 0; x < 3200; ++x) {
                    p[y * nStride + x] = (std::abs(x - 1600) < 9 && std::abs(y - 1600) < 9) ? 210 : 60;
                }
            }
        });
        ParamSet params(JsonNode::object(), tool.params());
        params.set(QStringLiteral("box"), JsonNode::object({{QStringLiteral("x"), JsonNode::number(1600)},
                                                            {QStringLiteral("y"), JsonNode::number(1600)},
                                                            {QStringLiteral("w"), JsonNode::number(30)},
                                                            {QStringLiteral("h"), JsonNode::number(30)}}));
        params.set(QStringLiteral("device"), JsonNode::string(QStringLiteral("cpu")));
        const ToolResult trained = trainOn(tool, params, {big});
        // 20261127 ZJH 模板训练好了，训练完就提醒范围太大
        QVERIFY2(trained.ok() && params.boolean(QStringLiteral("trained")), qPrintable(trained.strReason));
        QVERIFY2(trained.strReason.contains(QStringLiteral("倍大")), qPrintable(trained.strReason));
        const ToolResult tooLarge = runTool(tool, params, {big});
        QCOMPARE(tooLarge.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(tooLarge.strReason.contains(QStringLiteral("搜索范围")), qPrintable(tooLarge.strReason));
        // 20261127 ZJH 画了搜索范围就能找
        ParamSet limited = params;
        limited.set(QStringLiteral("search"), JsonNode::object({{QStringLiteral("x"), JsonNode::number(1620)},
                                                                {QStringLiteral("y"), JsonNode::number(1590)},
                                                                {QStringLiteral("w"), JsonNode::number(300)},
                                                                {QStringLiteral("h"), JsonNode::number(300)}}));
        const ToolResult found = runTool(tool, limited, {big});
        QVERIFY2(found.ok(), qPrintable(found.strReason));
        QVERIFY(std::hypot(found.pose->dX - 1600, found.pose->dY - 1600) < 0.3);
        // 20261127 ZJH 这一拍只剩 1 ms：先报超时
        const ToolResult noTime = runTool(tool, limited, {big}, {}, 1);
        QCOMPARE(noTime.nStatus, tool_status::s_nTimeout);
    }

    // 20261127 ZJH 改了要重新训练的参数（角度范围）：明确报要重新训练；选项不认识明确报；图尺寸变了明确报
    void staleAndBad() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        AiMatchTool tool;
        ParamSet params = matchParams(tool);
        const ShotImages images{scene({trainPose()})};
        QVERIFY(trainOn(tool, params, images).ok());
        ParamSet changed = params;
        changed.set(QStringLiteral("angleRange"), JsonNode::number(30));
        const ToolResult stale = runTool(tool, changed, images);
        QCOMPARE(stale.nStatus, tool_status::s_nNotTrained);
        QVERIFY2(stale.strReason.contains(QStringLiteral("角度范围")), qPrintable(stale.strReason));
        ParamSet badChoice = params;
        badChoice.set(QStringLiteral("aiOnFail"), JsonNode::string(QStringLiteral("whatever")));
        QCOMPARE(runTool(tool, badChoice, images).nStatus, tool_status::s_nCalcFailed);
        QCOMPARE(runTool(tool, params, {scene({trainPose()}, false, 4, 800, 580)}).nStatus, tool_status::s_nBadImage);
        QCOMPARE(runTool(tool, params, ShotImages{}).nStatus, tool_status::s_nNoImage);
        // 20261127 ZJH 图里没有件：没找到，说的是 AI 没认出来
        const ToolResult empty = runTool(tool, params, {scene({})});
        QCOMPARE(empty.nStatus, tool_status::s_nNotFound);
        QVERIFY2(empty.strReason.contains(QStringLiteral("AI")), qPrintable(empty.strReason));
    }

    // 20261127 ZJH 在 CPU 上的耗时（900 × 580 的图全图找 130 × 100 的框，整圈）：记下来，不超过 600 ms
    void cpuTime() {
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        AiMatchTool tool;
        ParamSet params = matchParams(tool);
        QVERIFY(trainOn(tool, params, {scene({trainPose()})}).ok());
        const ShotImages images{scene({Pose2D{560.3, 310.6, 73}}, true)};
        QVERIFY(runTool(tool, params, images).ok());
        QElapsedTimer timer;
        timer.start();
        constexpr int s_nRuns = 5;
        for (int i = 0; i < s_nRuns; ++i) {
            QVERIFY(runTool(tool, params, images).ok());
        }
        const double dMs = timer.nsecsElapsed() / 1e6 / s_nRuns;
        qInfo("AI 匹配（范围是训练框的 %.0f 倍，%s）：每次 %.1f ms", tool.lastRatio(), qPrintable(tool.deviceText()),
              dMs);
        QVERIFY(dMs < 600);
    }

    // 20261127 ZJH 现场图（图片不进仓库）：环境变量 GW_AI_REAL 给了才跑，写成
    // “目录|框中心 x,框中心 y,框宽,框高|找几个|角度范围|缩放方式,缩放范围|设备[|搜索 x,y,w,h]”。
    // 在目录里第一张图上训练，逐张跑 AI 匹配和同样参数的轮廓匹配，每张一行：各找到几个、分数、用时
    void realImages() {
        const QStringList listSpec = qEnvironmentVariable("GW_AI_REAL").split(QLatin1Char('|'));
        if (listSpec.size() < 6) {
            QSKIP("没设 GW_AI_REAL");
        }
        if (!m_bReady) {
            QSKIP(qPrintable(m_strWhy));
        }
        const QDir dir(listSpec[0]);
        QStringList listFiles;
        for (const QString& strName : dir.entryList(QDir::Files, QDir::Name)) {
            if (isImageFileName(strName)) {
                listFiles << dir.filePath(strName);
            }
        }
        QVERIFY2(!listFiles.isEmpty(), qPrintable(listSpec[0]));
        const auto numbers = [](const QString& strText) {
            QList<double> listValues;
            for (const QString& strOne : strText.split(QLatin1Char(','))) {
                listValues << strOne.toDouble();
            }
            return listValues;
        };
        const QList<double> listBox = numbers(listSpec[1]);
        const QStringList listScale = listSpec[4].split(QLatin1Char(','));
        const auto setup = [&](const ITool& tool) {
            ParamSet params(JsonNode::object(), tool.params());
            params.set(QStringLiteral("box"),
                       JsonNode::object({{QStringLiteral("x"), JsonNode::number(listBox.value(0))},
                                         {QStringLiteral("y"), JsonNode::number(listBox.value(1))},
                                         {QStringLiteral("w"), JsonNode::number(listBox.value(2))},
                                         {QStringLiteral("h"), JsonNode::number(listBox.value(3))}}));
            params.set(QStringLiteral("count"), JsonNode::number(listSpec[2].toInt()));
            params.set(QStringLiteral("angleRange"), JsonNode::number(listSpec[3].toDouble()));
            params.set(QStringLiteral("scaleMode"), JsonNode::string(listScale.value(0)));
            if (listScale.size() > 1) {
                params.set(QStringLiteral("scalePct"), JsonNode::number(listScale[1].toDouble()));
            }
            if (listSpec.size() > 6) {
                const QList<double> listSearch = numbers(listSpec[6]);
                params.set(QStringLiteral("search"),
                           JsonNode::object({{QStringLiteral("x"), JsonNode::number(listSearch.value(0))},
                                             {QStringLiteral("y"), JsonNode::number(listSearch.value(1))},
                                             {QStringLiteral("w"), JsonNode::number(listSearch.value(2))},
                                             {QStringLiteral("h"), JsonNode::number(listSearch.value(3))}}));
            }
            return params;
        };
        const auto frameOf = [](const QString& strPath) {
            QString strErr;
            Frame frame;
            frame.nCameraId = 1;
            frame.image = readImageFile(strPath, strErr);
            return frame;
        };
        AiMatchTool ai;
        ShapeTool shape;
        ParamSet paramsAi = setup(ai);
        paramsAi.set(QStringLiteral("device"), JsonNode::string(listSpec[5]));
        // 20261127 ZJH 环境变量 GW_AI_REAL_SCORE：AI 相似度门槛（不设用缺省的）
        if (qEnvironmentVariableIsSet("GW_AI_REAL_SCORE")) {
            paramsAi.set(QStringLiteral("aiScore"),
                         JsonNode::number(qEnvironmentVariable("GW_AI_REAL_SCORE").toDouble()));
        }
        ParamSet paramsShape = setup(shape);
        const ShotImages first{frameOf(listFiles.first())};
        QVERIFY(!first.first().isNull());
        QElapsedTimer timer;
        timer.start();
        const ToolResult trainedAi = trainOn(ai, paramsAi, first);
        const qint64 nTrainAiMs = timer.restart();
        const ToolResult trainedShape = trainOn(shape, paramsShape, first);
        qInfo("训练：AI 匹配 %lld ms（%s）%s；轮廓匹配 %lld ms（%s）", nTrainAiMs, trainedAi.ok() ? "成" : "没成",
              qPrintable(trainedAi.strReason), timer.elapsed(), trainedShape.ok() ? "成" : "没成");
        for (const QString& strPath : listFiles) {
            const ShotImages images{frameOf(strPath)};
            runTool(ai, paramsAi, images);  // 20261127 ZJH 头一次带着建网络的时间，不算
            timer.restart();
            const ToolResult byAi = runTool(ai, paramsAi, images);
            const double dAiMs = timer.nsecsElapsed() / 1e6;
            timer.restart();
            const ToolResult byShape = runTool(shape, paramsShape, images);
            const double dShapeMs = timer.nsecsElapsed() / 1e6;
            QString strPoses;
            for (const FoundPiece& found : byAi.listFound) {
                strPoses += QStringLiteral(" (%1,%2,%3°)")
                                .arg(found.pose.dX, 0, 'f', 1)
                                .arg(found.pose.dY, 0, 'f', 1)
                                .arg(found.pose.dAngleDeg, 0, 'f', 1);
            }
            qInfo("%s：AI 匹配 %lld 个（精定位成 %.0f 个，范围 %.0f 倍，%.0f ms）%s；轮廓匹配 %lld 个（%.0f ms）%s%s",
                  qPrintable(QFileInfo(strPath).fileName()), byAi.listFound.size(), valueOf(byAi, "fineCount"),
                  ai.lastRatio(), dAiMs, qPrintable(byAi.ok() ? QString() : byAi.strReason.left(60)),
                  byShape.listFound.size(), dShapeMs, qPrintable(byShape.ok() ? QString() : byShape.strReason.left(40)),
                  qPrintable(strPoses));
        }
    }
};

QTEST_GUILESS_MAIN(TstAiMatch)
#include "tst_ai_match.moc"
