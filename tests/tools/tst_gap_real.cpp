// 20261125 ZJH 两条边距离（找线两条边模式）现场图验证（docs/11 A 段）：图片不进仓库
// 环境变量 GW_GAP_BENCH 指向一个 JSON 配置，没设就跳过。配置：
//   {"root": 图片根目录, "sets": [{"name", "dir", "first": 训练用的文件名, "maxImages",
//     "shape": {"x","y","w","h","angleRange"},      // 轮廓匹配训练框（参考图上的图像坐标）
//     "lines": [{"name", "x","y","angle", 其余找线参数 ...}]}]}  // 找线框（参考图上的图像坐标，卡尺从外往里）
// 每组：在 first 上训练轮廓匹配，把找线框换算到定位坐标系里（跟随定位），逐张跑：找到没有、每条边的距离、用时；
// 每张一行（GW_GAP_VERBOSE 时），每组最后出均值、标准差、最小、最大、失败张数、最慢一张。
// 逐张的两条线端点写到 GW_GAP_LINES 给的文件（核对截图用）
// 20261125 ZJH fourCameras（docs/11 B 段）：同一份配置搭一个方案——一个拍照位 4 台模拟相机（文件夹回放）、工具列表按相机
// 分 4 段（每段图像源 + 定位 + 两个找线）、最后判定；用工位运行器一拍拍跑 GW_GAP_SHOTS 拍（缺省 20），每拍从触发到出结果
// 的用时、8 个距离（mm，像素当量 0.004）；GW_GAP_PROJECT 给了就把方案存到那个目录（真软件里打开看），
// GW_GAP_AUTOSTART=1 时方案勾上开机自动开始生产
// 20261127 ZJH fourShots（docs/11 第 9 节，用户 2026-11-27 要的结构）：四个拍照位各用一台相机，工具都用工具库里的原名——
// 图像源 → 轮廓匹配 → 卡尺 1~4 → 测距 1、2 → 判定。配置每组多给 "shape4"（这一组的轮廓匹配框，没有就用 "shape"）、
// "calipers"（4 把卡尺：参考图坐标的 x、y、angle，其余照卡尺的参数名）、"distances"（[[1,2],[3,4]]：第几把到第几把）。
// 逐张把新的测距和原来两条边模式（"lines"）比一遍（GW_GAP_MAX 限张数、GW_GAP_SET 只跑点到名的组），
// GW_GAP_SHOTS 给了再用工位运行器按拍照号轮着触发这么多轮；GW_GAP_PROJECT、GW_GAP_AUTOSTART 同上
#include <QtTest>
#include <cmath>

#include "../../06检测工具/tools/src/MeasureTools.h"
#include "../../06检测工具/tools/src/ShapeTool.h"
#include "gw/acq/CameraImageSource.h"
#include "gw/acq/ImageFile.h"
#include "gw/core/Cpk.h"
#include "gw/core/Executor.h"
#include "gw/core/Follow.h"
#include "gw/core/ModelEdit.h"
#include "gw/core/ProjectStore.h"
#include "gw/core/StationRunner.h"
#include "gw/tools/Builtin.h"

using namespace gw;

namespace {

// 20261125 ZJH 一张图的帧
ShotImages framesOf(const Image& img) {
    Frame frame;
    frame.image = img;
    frame.nCameraId = 1;
    return {frame};
}

// 20261125 ZJH 跑一个工具；pPose 给了就跟随它
ToolResult runOne(ITool& tool, const ParamSet& params, const ShotImages& images, const Pose2D* pPose = nullptr) {
    const Deadline deadline(60000);
    const ToolContext ctx{images, pPose, {}, 1, deadline, {}, 100, 1};
    return tool.run(ctx, params);
}

// 20261125 ZJH JSON 值写进参数
void applyJson(ParamSet& params, const QJsonObject& obj, const QStringList& listSkip) {
    for (auto it = obj.begin(); it != obj.end(); ++it) {
        if (listSkip.contains(it.key())) {
            continue;
        }
        params.set(it.key(), it.value().isString() ? JsonNode::string(it.value().toString())
                             : it.value().isBool() ? JsonNode::boolean(it.value().toBool())
                                                   : JsonNode::number(it.value().toDouble()));
    }
}

// 20261125 ZJH 一条边的统计
struct Stat {
    QList<double> listValues;
    int nFailed = 0;
    QString strFirstFail;
    QString text() const {
        if (listValues.isEmpty()) {
            return QStringLiteral("全部失败（%1 张）：%2").arg(nFailed).arg(strFirstFail);
        }
        double dSum = 0, dLo = 1e18, dHi = -1e18;
        for (double d : listValues) {
            dSum += d;
            dLo = std::min(dLo, d);
            dHi = std::max(dHi, d);
        }
        const double dMean = dSum / listValues.size();
        double dVar = 0;
        for (double d : listValues) {
            dVar += (d - dMean) * (d - dMean);
        }
        return QStringLiteral("%1 张：均值 %2 px，标准差 %3，最小 %4，最大 %5；失败 %6 张%7")
            .arg(listValues.size())
            .arg(dMean, 0, 'f', 2)
            .arg(std::sqrt(dVar / std::max<qsizetype>(1, listValues.size() - 1)), 0, 'f', 2)
            .arg(dLo, 0, 'f', 2)
            .arg(dHi, 0, 'f', 2)
            .arg(nFailed)
            .arg(strFirstFail.isEmpty() ? QString() : QStringLiteral("（%1）").arg(strFirstFail));
    }
};

}  // namespace

class TstGapReal : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void realImages() {
        const QString strConfig = qEnvironmentVariable("GW_GAP_BENCH");
        // 20261125 ZJH 没配真图：跳过（图片是现场的，不进仓库）
        if (strConfig.isEmpty()) {
            QSKIP("GW_GAP_BENCH 没设，跳过两条边真图验证");
        }
        QFile file(strConfig);
        QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(strConfig));
        const QJsonObject cfg = QJsonDocument::fromJson(file.readAll()).object();
        const QDir dirRoot(cfg["root"].toString());
        const QStringList listOnly = qEnvironmentVariable("GW_GAP_SET").split(QLatin1Char(','), Qt::SkipEmptyParts);
        const bool bVerbose = qEnvironmentVariableIsSet("GW_GAP_VERBOSE");
        QFile fileLines(qEnvironmentVariable("GW_GAP_LINES"));
        QTextStream outLines(&fileLines);
        if (!fileLines.fileName().isEmpty()) {
            QVERIFY(fileLines.open(QIODevice::WriteOnly | QIODevice::Truncate));
        }
        for (const QJsonValue& setValue : cfg["sets"].toArray()) {
            const QJsonObject set = setValue.toObject();
            const QString strName = set["name"].toString();
            if (!listOnly.isEmpty() && !listOnly.contains(strName)) {
                continue;
            }
            const QDir dirSet(dirRoot.filePath(set["dir"].toString()));
            QStringList listFiles;
            for (const QString& strFile : dirSet.entryList(QDir::Files, QDir::Name)) {
                if (isImageFileName(strFile)) {
                    listFiles << dirSet.filePath(strFile);
                }
            }
            if (const QString strFirst = set["first"].toString(); !strFirst.isEmpty()) {
                const qsizetype nAt = listFiles.indexOf(dirSet.filePath(strFirst));
                QVERIFY2(nAt >= 0, qPrintable(strFirst));
                listFiles.move(nAt, 0);
            }
            listFiles = listFiles.mid(0, set["maxImages"].toInt(1000));
            QVERIFY2(!listFiles.isEmpty(), qPrintable(dirSet.path()));
            // 20261125 ZJH 训练轮廓匹配（配置里没写 shape：这一组不定位，找线框就是图像坐标）
            QString strErr;
            const Image imgFirst = readImageFile(listFiles.first(), strErr);
            QVERIFY2(!imgFirst.isNull(), qPrintable(strErr));
            const bool bLocate = set.contains("shape");
            ShapeTool shape;
            const QJsonObject objShape = set["shape"].toObject();
            ParamSet shapeParams(
                JsonNode::object({{"box", JsonNode::object({{"x", JsonNode::number(objShape["x"].toDouble())},
                                                            {"y", JsonNode::number(objShape["y"].toDouble())},
                                                            {"w", JsonNode::number(objShape["w"].toDouble())},
                                                            {"h", JsonNode::number(objShape["h"].toDouble())}})},
                                  {"origin", JsonNode::object({{"x", JsonNode::number(objShape["x"].toDouble())},
                                                               {"y", JsonNode::number(objShape["y"].toDouble())}})},
                                  {"angleRange", JsonNode::number(objShape["angleRange"].toDouble(10))}}),
                shape.params());
            applyJson(shapeParams, objShape, {"x", "y", "w", "h", "angleRange", "search"});
            QElapsedTimer timer;
            timer.start();
            if (bLocate) {
                const Deadline deadline(120000);
                const ShotImages images = framesOf(imgFirst);
                const ToolContext ctx{images, nullptr, {}, 1, deadline, {}, 100, 1};
                const ToolResult trained = shape.doAction(QStringLiteral("train"), ctx, shapeParams, {});
                QVERIFY2(trained.ok(), qPrintable(QStringLiteral("[%1] 训练：%2").arg(strName, trained.strReason)));
            }
            const qint64 nTrainMs = timer.elapsed();
            const ToolResult refFound = bLocate ? runOne(shape, shapeParams, framesOf(imgFirst)) : ToolResult{};
            QVERIFY2(!bLocate || (refFound.ok() && refFound.pose),
                     qPrintable(QStringLiteral("[%1] 训练图上找不回：%2").arg(strName, refFound.strReason)));
            // 20261125 ZJH 找线框：参考图坐标 → 定位坐标系
            QList<std::pair<QString, ParamSet>> listLines;
            for (const QJsonValue& lineValue : set["lines"].toArray()) {
                const QJsonObject objLine = lineValue.toObject();
                LineTool lineTool;
                const PlacedPoint local = fromImage(refFound.pose, objLine["x"].toDouble(), objLine["y"].toDouble(),
                                                    objLine["angle"].toDouble());
                ParamSet params(JsonNode::object({{"measure", JsonNode::string("gap")},
                                                  {"frame", JsonNode::string(bLocate ? "tool:1" : "image")},
                                                  {"x", JsonNode::number(local.dX)},
                                                  {"y", JsonNode::number(local.dY)},
                                                  {"angle", JsonNode::number(local.dAngleDeg)}}),
                                lineTool.params());
                applyJson(params, objLine, {"name", "x", "y", "angle"});
                listLines.append({objLine["name"].toString(), params});
            }
            QList<Stat> listStats(listLines.size());
            int nShapeFailed = 0;
            qint64 nWorstMs = 0;
            for (const QString& strFile : listFiles) {
                const Image img = readImageFile(strFile, strErr);
                QVERIFY2(!img.isNull(), qPrintable(strErr));
                const ShotImages images = framesOf(img);
                timer.restart();
                QString strLine = QStringLiteral("[%1] %2").arg(strName, QFileInfo(strFile).fileName().simplified());
                std::optional<Pose2D> optPose;
                if (bLocate) {
                    const ToolResult found = runOne(shape, shapeParams, images);
                    if (!found.ok() || !found.pose) {
                        ++nShapeFailed;
                        qInfo().noquote() << strLine << QStringLiteral("定位没找到：") << found.strReason;
                        continue;
                    }
                    optPose = found.pose;
                    strLine += QStringLiteral(" 定位(%1, %2) %3° 分 %4")
                                   .arg(optPose->dX, 0, 'f', 1)
                                   .arg(optPose->dY, 0, 'f', 1)
                                   .arg(optPose->dAngleDeg, 0, 'f', 2)
                                   .arg(found.listItems.value(0).dValue, 0, 'f', 2);
                }
                for (qsizetype i = 0; i < listLines.size(); ++i) {
                    LineTool lineTool;
                    const ToolResult result =
                        runOne(lineTool, listLines[i].second, images, optPose ? &*optPose : nullptr);
                    if (!result.ok()) {
                        ++listStats[i].nFailed;
                        if (listStats[i].strFirstFail.isEmpty()) {
                            listStats[i].strFirstFail = result.strReason;
                        }
                        strLine += QStringLiteral(" | %1 失败：%2").arg(listLines[i].first, result.strReason);
                        continue;
                    }
                    double dGap = 0;
                    for (const ItemValue& item : result.listItems) {
                        if (item.strKey == QStringLiteral("gap")) {
                            dGap = item.dValue;
                        }
                    }
                    listStats[i].listValues.append(dGap);
                    strLine += QStringLiteral(" | %1 %2").arg(listLines[i].first).arg(dGap, 0, 'f', 2);
                    if (fileLines.isOpen()) {
                        outLines << strName << '\t' << QFileInfo(strFile).fileName() << '\t' << listLines[i].first;
                        for (const Graphic& g : result.listGraphics) {
                            outLines << '\t' << g.pt1.x() << '\t' << g.pt1.y() << '\t' << g.pt2.x() << '\t'
                                     << g.pt2.y();
                        }
                        outLines << '\t' << dGap << '\n';
                    }
                }
                const qint64 nMs = timer.elapsed();
                nWorstMs = std::max(nWorstMs, nMs);
                if (bVerbose) {
                    qInfo().noquote() << strLine << QStringLiteral("（%1 ms）").arg(nMs);
                }
            }
            qInfo().noquote() << QStringLiteral("[%1] %2 张，训练 %3 ms，定位失败 %4 张，最慢一张 %5 ms")
                                     .arg(strName)
                                     .arg(listFiles.size())
                                     .arg(nTrainMs)
                                     .arg(nShapeFailed)
                                     .arg(nWorstMs);
            for (qsizetype i = 0; i < listLines.size(); ++i) {
                qInfo().noquote()
                    << QStringLiteral("[%1] %2：%3").arg(strName, listLines[i].first, listStats[i].text());
            }
        }
    }

    // 20261125 ZJH 四台相机一个拍照位按相机分段，触发到出结果的用时（docs/11 Q25：500 ms 以内）
    void fourCameras() {
        const QString strConfig = qEnvironmentVariable("GW_GAP_BENCH");
        if (strConfig.isEmpty()) {
            QSKIP("GW_GAP_BENCH 没设，跳过四相机分段验证");
        }
        QFile file(strConfig);
        QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(strConfig));
        const QJsonObject cfg = QJsonDocument::fromJson(file.readAll()).object();
        const QDir dirRoot(cfg["root"].toString());
        const QJsonArray arrSets = cfg["sets"].toArray();
        QString strErr;
        std::optional<Document> optDoc =
            createProject(QStringLiteral("四相机AA边距"), QStringLiteral("品种1"),
                          {{QStringLiteral("工位1"), static_cast<int>(arrSets.size())}}, strErr);
        QVERIFY2(optDoc, qPrintable(strErr));
        Document& doc = *optDoc;
        Shot& shot = doc.project.listStations[0].listShots[0];
        const int nShotId = shot.nId;
        const int nRecipeNo = doc.mapRecipes.firstKey();
        QList<int> listCameraIds;
        for (const Camera& camera : doc.project.listCameras) {
            listCameraIds << camera.nId;
        }
        QVERIFY(setShotCameras(doc, nShotId, listCameraIds, strErr));
        int nAfter = shot.listTools.first().nId;  // 20261125 ZJH 第一段的图像源就是拍照位自带的那个
        QList<int> listLineIds;                   // 20261125 ZJH 8 个找线
        for (qsizetype k = 0; k < arrSets.size(); ++k) {
            const QJsonObject set = arrSets[k].toObject();
            Camera& camera = doc.project.listCameras[k];
            camera.strName = QStringLiteral("相机%1").arg(k + 1);
            camera.strKind = QStringLiteral("sim");
            camera.strSource = QDir::fromNativeSeparators(dirRoot.filePath(set["dir"].toString()));
            camera.dMmPerPxX = 0.004;
            camera.dMmPerPxY = 0.004;
            // 20261125 ZJH 这一段的图像源（第一段用自带的）
            const int nSource = k == 0 ? nAfter
                                       : insertTool(doc, nShotId, nAfter, QStringLiteral("source"),
                                                    QStringLiteral("图像源%1").arg(k + 1), strErr);
            QVERIFY2(nSource > 0, qPrintable(strErr));
            QVERIFY(setToolParams(doc, nRecipeNo, nSource, JsonNode::object({{"camera", JsonNode::number(camera.nId)}}),
                                  strErr));
            nAfter = nSource;
            // 20261125 ZJH 定位：在参考图上训练
            const Image imgRef = readImageFile(QDir(camera.strSource).filePath(set["first"].toString()), strErr);
            QVERIFY2(!imgRef.isNull(), qPrintable(strErr));
            std::optional<Pose2D> optRef;
            int nShape = 0;
            if (set.contains("shape")) {
                nShape = insertTool(doc, nShotId, nAfter, QStringLiteral("shape"),
                                    QStringLiteral("位置%1定位").arg(k + 1), strErr);
                QVERIFY2(nShape > 0, qPrintable(strErr));
                nAfter = nShape;
                ShapeTool shapeTool;
                const QJsonObject objShape = set["shape"].toObject();
                ParamSet params(
                    JsonNode::object({{"box", JsonNode::object({{"x", JsonNode::number(objShape["x"].toDouble())},
                                                                {"y", JsonNode::number(objShape["y"].toDouble())},
                                                                {"w", JsonNode::number(objShape["w"].toDouble())},
                                                                {"h", JsonNode::number(objShape["h"].toDouble())}})},
                                      {"origin", JsonNode::object({{"x", JsonNode::number(objShape["x"].toDouble())},
                                                                   {"y", JsonNode::number(objShape["y"].toDouble())}})},
                                      {"angleRange", JsonNode::number(objShape["angleRange"].toDouble(10))}}),
                    shapeTool.params());
                applyJson(params, objShape, {"x", "y", "w", "h", "angleRange"});
                const Deadline deadline(120000);
                const ShotImages images = framesOf(imgRef);
                const ToolContext ctx{images, nullptr, {}, 1, deadline, {}, 100, 1};
                const ToolResult trained = shapeTool.doAction(QStringLiteral("train"), ctx, params, {});
                QVERIFY2(trained.ok(), qPrintable(trained.strReason));
                const ToolResult found = runOne(shapeTool, params, images);
                QVERIFY2(found.ok() && found.pose, qPrintable(found.strReason));
                optRef = found.pose;
                QVERIFY(setToolParams(doc, nRecipeNo, nShape, params.stored(), strErr));
                for (auto it = params.models().cbegin(); it != params.models().cend(); ++it) {
                    QVERIFY(setToolModel(doc, nRecipeNo, nShape, it.key(), it.value(), strErr));
                }
            }
            // 20261125 ZJH 两个找线（两条边模式），框换到定位坐标系
            for (const QJsonValue& lineValue : set["lines"].toArray()) {
                const QJsonObject objLine = lineValue.toObject();
                const int nLine =
                    insertTool(doc, nShotId, nAfter, QStringLiteral("line"),
                               QStringLiteral("位置%1%2").arg(k + 1).arg(objLine["name"].toString()), strErr);
                QVERIFY2(nLine > 0, qPrintable(strErr));
                nAfter = nLine;
                listLineIds << nLine;
                LineTool lineTool;
                const PlacedPoint local =
                    fromImage(optRef, objLine["x"].toDouble(), objLine["y"].toDouble(), objLine["angle"].toDouble());
                ParamSet params(
                    JsonNode::object({{"measure", JsonNode::string("gap")},
                                      {"frame", JsonNode::string(nShape ? QStringLiteral("tool:%1").arg(nShape)
                                                                        : QStringLiteral("image"))},
                                      {"x", JsonNode::number(local.dX)},
                                      {"y", JsonNode::number(local.dY)},
                                      {"angle", JsonNode::number(local.dAngleDeg)}}),
                    lineTool.params());
                applyJson(params, objLine, {"name", "x", "y", "angle"});
                QVERIFY(setToolParams(doc, nRecipeNo, nLine, params.stored(), strErr));
            }
        }
        const int nJudge = insertTool(doc, nShotId, nAfter, QStringLiteral("judge"), QStringLiteral("判定"), strErr);
        QVERIFY(nJudge > 0);
        // 20261125 ZJH E 段：8 个距离定上下限 0.02 ~ 0.16 mm（定位分数等其余项关掉），用来核对 CPK
        {
            JsonNode limits = JsonNode::object();
            for (int nLineId : listLineIds) {
                limits.set(QStringLiteral("%1.gap").arg(nLineId),
                           JsonNode::object({{"lo", JsonNode::number(0.02)}, {"hi", JsonNode::number(0.16)}}));
            }
            for (const ToolEntry& tool : findShot(doc.project, nShotId)->listTools) {
                if (tool.strType == QStringLiteral("shape")) {
                    limits.set(QStringLiteral("%1.score").arg(tool.nId),
                               JsonNode::object({{"on", JsonNode::boolean(false)}}));
                }
            }
            QVERIFY(setToolParams(doc, nRecipeNo, nJudge, JsonNode::object({{"limits", limits}}), strErr));
        }
        // 20261125 ZJH 存方案（真软件里打开看）
        // 20261125 ZJH GW_GAP_AUTOSTART=1：方案勾上“开机自动开始生产”（真软件打开就跑）
        doc.project.bAutoStart = qEnvironmentVariableIntValue("GW_GAP_AUTOSTART") == 1;
        if (const QString strOut = qEnvironmentVariable("GW_GAP_PROJECT"); !strOut.isEmpty()) {
            ProjectStore store(strOut);
            QVERIFY2(store.save(doc, strErr), qPrintable(strErr));
            qInfo().noquote() << QStringLiteral("方案存到 %1").arg(strOut);
        }
        // 20261125 ZJH 工位运行器 + 文件夹回放的模拟相机
        ToolRegistry registry;
        QVERIFY2(registerBuiltinTools(registry, strErr), qPrintable(strErr));
        CameraImageSource source;
        QVERIFY2(source.open(doc.project, strErr), qPrintable(strErr));
        RunnerOptions options;
        options.nShotTimeoutMs = 5000;
        StationRunner runner(registry, source, doc.project.listStations[0].nId, options);
        runner.setDocument(std::make_shared<const Document>(doc), nRecipeNo);
        std::mutex mutexOut;
        QList<std::shared_ptr<const ShotResult>> listResults;
        CpkTracker cpk;  // 20261125 ZJH E 段：每拍进 CPK，最后和独立算的对
        runner.setOutputCallback([&](const ShotOutput& output) {
            std::lock_guard<std::mutex> lock(mutexOut);
            listResults.append(output.pResult);
            if (!output.pResult->listPieces.isEmpty()) {
                cpk.add(output.pResult->nShotId, nRecipeNo, 0, output.pResult->listPieces.front().listItems);
            }
        });
        const int nShots =
            qEnvironmentVariableIntValue("GW_GAP_SHOTS") > 0 ? qEnvironmentVariableIntValue("GW_GAP_SHOTS") : 20;
        QList<qint64> listMs;
        QElapsedTimer timer;
        for (int i = 0; i < nShots; ++i) {
            timer.restart();
            QVERIFY2(runner.trigger(shot.nNo, strErr), qPrintable(strErr));
            QVERIFY(runner.waitIdle(30000));
            listMs << timer.elapsed();
        }
        QCOMPARE(listResults.size(), nShots);
        int nBad = 0;
        for (int i = 0; i < nShots; ++i) {
            const ShotResult& result = *listResults[i];
            QStringList listText;
            for (int nLineId : listLineIds) {
                for (const ToolRun& run : result.listPieces.value(0).listTools) {
                    if (run.nToolId != nLineId) {
                        continue;
                    }
                    double dGap = -1;
                    QString strUnit;
                    for (const ItemValue& item : run.result.listItems) {
                        if (item.strKey == QStringLiteral("gap")) {
                            dGap = item.dValue;
                            strUnit = item.strUnit;
                        }
                    }
                    if (!run.result.ok()) {
                        ++nBad;
                        listText << QStringLiteral("%1 失败：%2").arg(run.strName, run.result.strReason);
                    } else {
                        QCOMPARE(strUnit, QStringLiteral("mm"));
                        listText << QStringLiteral("%1 mm").arg(dGap, 0, 'f', 4);
                    }
                }
            }
            qInfo().noquote() << QStringLiteral("第 %1 拍 %2 ms 码 %3：%4")
                                     .arg(i + 1)
                                     .arg(listMs[i])
                                     .arg(result.nCode)
                                     .arg(listText.join(QStringLiteral("  ")));
        }
        qint64 nSum = 0;
        qint64 nMax = 0;
        for (qint64 nMs : listMs) {
            nSum += nMs;
            nMax = std::max(nMax, nMs);
        }
        qInfo().noquote() << QStringLiteral("%1 拍：平均 %2 ms，最慢 %3 ms；找线失败 %4 处")
                                 .arg(nShots)
                                 .arg(double(nSum) / nShots, 0, 'f', 1)
                                 .arg(nMax)
                                 .arg(nBad);
        // 20261125 ZJH CPK（窗口取全部拍）；GW_GAP_VALUES 给了就把每项的值写出去，用别的办法独立算一遍对
        QFile fileValues(qEnvironmentVariable("GW_GAP_VALUES"));
        QTextStream outValues(&fileValues);
        if (!fileValues.fileName().isEmpty()) {
            QVERIFY(fileValues.open(QIODevice::WriteOnly | QIODevice::Truncate));
            for (const auto& pResult : listResults) {
                for (const JudgedItem& item : pResult->listPieces.value(0).listItems) {
                    if (item.bOn && item.bValid && item.bHasLimits) {
                        outValues << item.strLabel << '\t' << QString::number(item.dValue, 'g', 17) << '\n';
                    }
                }
            }
        }
        for (const CpkRow& row : cpk.rows(shot.nId, nRecipeNo, 0, s_nCpkMaxWindow)) {
            qInfo().noquote() << QStringLiteral("CPK %1：%2 件，均值 %3，标准差 %4，CPK %5")
                                     .arg(row.strLabel)
                                     .arg(row.nCount)
                                     .arg(row.dMean, 0, 'f', 6)
                                     .arg(row.dStd, 0, 'f', 6)
                                     .arg(row.optCpk ? QString::number(*row.optCpk, 'f', 6) : QStringLiteral("—"));
        }
    }

    // 20261127 ZJH 四个拍照位（docs/11 第 9 节，用户 2026-11-27 要的结构）：每个拍照位一台相机，工具都用工具库里的原名，
    // 图像源 → 轮廓匹配 → 卡尺 1~4 → 测距 1、2 → 判定。先逐张对：执行器直接跑这个拍照位，新的测距和原来两条边模式
    // （配置里的 "lines"）在同一张图上各量多少、差多少；再用工位运行器按拍照号轮着触发 GW_GAP_SHOTS 轮，量每轮用时
    void fourShots() {
        const QString strConfig = qEnvironmentVariable("GW_GAP_BENCH");
        if (strConfig.isEmpty()) {
            QSKIP("GW_GAP_BENCH 没设，跳过四个拍照位验证");
        }
        QFile file(strConfig);
        QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(strConfig));
        const QJsonObject cfg = QJsonDocument::fromJson(file.readAll()).object();
        const QDir dirRoot(cfg["root"].toString());
        const QJsonArray arrSets = cfg["sets"].toArray();
        const bool bVerbose = qEnvironmentVariableIsSet("GW_GAP_VERBOSE");
        QString strErr;
        std::optional<Document> optDoc =
            createProject(QStringLiteral("四相机AA边距"), QStringLiteral("品种1"),
                          {{QStringLiteral("工位1"), static_cast<int>(arrSets.size())}}, strErr);
        QVERIFY2(optDoc, qPrintable(strErr));
        Document& doc = *optDoc;
        const int nStationId = doc.project.listStations[0].nId;
        const int nRecipeNo = doc.mapRecipes.firstKey();
        // 20261127 ZJH 一组的东西：拍照位、相机、轮廓匹配、两个测距、原来两条边模式的找线参数（对比用）
        struct SetInfo {
            QString strName;
            int nShotId = 0;
            int nShotNo = 0;
            int nCameraId = 0;
            int nShape = 0;
            QStringList listFiles;
            QList<int> listDistanceIds;
            QList<std::pair<int, int>> listPairs;  // 20261127 ZJH 每个测距量的是哪两把卡尺（外边那把、内边那把）
            QList<std::pair<QString, ParamSet>> listOldLines;
            bool bOldLocate = false;  // 20261127 ZJH 原来两条边模式那时这一组有没有定位（没有的话找线框是图像坐标）
        };
        QList<SetInfo> listSets;
        for (qsizetype k = 0; k < arrSets.size(); ++k) {
            const QJsonObject set = arrSets[k].toObject();
            SetInfo info;
            info.strName = set["name"].toString();
            // 20261127 ZJH 第一个拍照位是工位自带的，后面的现加；每个拍照位只用自己那台相机
            info.nShotId = k == 0 ? doc.project.listStations[0].listShots[0].nId
                                  : addShot(doc, nStationId, QStringLiteral("拍照位%1").arg(k + 1), strErr);
            QVERIFY2(info.nShotId > 0, qPrintable(strErr));
            Camera& camera = doc.project.listCameras[k];
            camera.strName = QStringLiteral("相机%1").arg(k + 1);
            camera.strKind = QStringLiteral("sim");
            camera.strSource = QDir::fromNativeSeparators(dirRoot.filePath(set["dir"].toString()));
            camera.dMmPerPxX = 0.004;
            camera.dMmPerPxY = 0.004;
            info.nCameraId = camera.nId;
            QVERIFY2(setShotCameras(doc, info.nShotId, {camera.nId}, strErr), qPrintable(strErr));
            info.nShotNo = findShot(doc.project, info.nShotId)->nNo;
            int nAfter = findShot(doc.project, info.nShotId)->listTools.first().nId;  // 20261127 ZJH 自带的图像源
            // 20261127 ZJH 这一组的图（参考图排第一张）
            const QDir dirSet(camera.strSource);
            for (const QString& strFile : dirSet.entryList(QDir::Files, QDir::Name)) {
                if (isImageFileName(strFile)) {
                    info.listFiles << dirSet.filePath(strFile);
                }
            }
            const qsizetype nFirst = info.listFiles.indexOf(dirSet.filePath(set["first"].toString()));
            QVERIFY2(nFirst >= 0, qPrintable(set["first"].toString()));
            info.listFiles.move(nFirst, 0);
            const Image imgRef = readImageFile(info.listFiles.first(), strErr);
            QVERIFY2(!imgRef.isNull(), qPrintable(strErr));
            // 20261127 ZJH 轮廓匹配：每个拍照位都有（配置里 "shape4" 优先，没有用原来的 "shape"），在参考图上训练
            const QJsonObject objShape = set.contains("shape4") ? set["shape4"].toObject() : set["shape"].toObject();
            QVERIFY2(!objShape.isEmpty(), qPrintable(QStringLiteral("[%1] 配置里没有轮廓匹配的框").arg(info.strName)));
            info.nShape =
                insertTool(doc, info.nShotId, nAfter, QStringLiteral("shape"), QStringLiteral("轮廓匹配"), strErr);
            QVERIFY2(info.nShape > 0, qPrintable(strErr));
            nAfter = info.nShape;
            ShapeTool shapeTool;
            ParamSet shapeParams(
                JsonNode::object({{"box", JsonNode::object({{"x", JsonNode::number(objShape["x"].toDouble())},
                                                            {"y", JsonNode::number(objShape["y"].toDouble())},
                                                            {"w", JsonNode::number(objShape["w"].toDouble())},
                                                            {"h", JsonNode::number(objShape["h"].toDouble())}})},
                                  {"origin", JsonNode::object({{"x", JsonNode::number(objShape["x"].toDouble())},
                                                               {"y", JsonNode::number(objShape["y"].toDouble())}})},
                                  {"angleRange", JsonNode::number(objShape["angleRange"].toDouble(10))}}),
                shapeTool.params());
            applyJson(shapeParams, objShape, {"x", "y", "w", "h", "angleRange", "search"});
            // 20261128 ZJH 配置里给了搜索范围（参考图坐标：中心 x、y 和宽 w、高 h）：定位点只在这一块里找，不用整张图找
            if (objShape.contains("search")) {
                const QJsonObject objSearch = objShape["search"].toObject();
                shapeParams.set("search", JsonNode::object({{"x", JsonNode::number(objSearch["x"].toDouble())},
                                                            {"y", JsonNode::number(objSearch["y"].toDouble())},
                                                            {"w", JsonNode::number(objSearch["w"].toDouble())},
                                                            {"h", JsonNode::number(objSearch["h"].toDouble())}}));
            }
            QElapsedTimer timerTrain;
            timerTrain.start();
            {
                const Deadline deadline(120000);
                const ShotImages images = framesOf(imgRef);
                const ToolContext ctx{images, nullptr, {}, 1, deadline, {}, 100, 1};
                const ToolResult trained = shapeTool.doAction(QStringLiteral("train"), ctx, shapeParams, {});
                QVERIFY2(trained.ok(),
                         qPrintable(QStringLiteral("[%1] 训练：%2").arg(info.strName, trained.strReason)));
            }
            const qint64 nTrainMs = timerTrain.elapsed();
            const ToolResult refFound = runOne(shapeTool, shapeParams, framesOf(imgRef));
            QVERIFY2(refFound.ok() && refFound.pose,
                     qPrintable(QStringLiteral("[%1] 训练图上找不回：%2").arg(info.strName, refFound.strReason)));
            qInfo().noquote() << QStringLiteral("[%1] 轮廓匹配训练 %2 ms，训练图上分数 %3，找到的位置 (%4, %5) %6°")
                                     .arg(info.strName)
                                     .arg(nTrainMs)
                                     .arg(refFound.listItems.value(0).dValue, 0, 'f', 3)
                                     .arg(refFound.pose->dX, 0, 'f', 1)
                                     .arg(refFound.pose->dY, 0, 'f', 1)
                                     .arg(refFound.pose->dAngleDeg, 0, 'f', 2);
            QVERIFY(setToolParams(doc, nRecipeNo, info.nShape, shapeParams.stored(), strErr));
            for (auto it = shapeParams.models().cbegin(); it != shapeParams.models().cend(); ++it) {
                QVERIFY(setToolModel(doc, nRecipeNo, info.nShape, it.key(), it.value(), strErr));
            }
            // 20261127 ZJH 卡尺 1~4（单边），框从参考图坐标换到定位坐标系
            QList<int> listCaliperIds;
            for (const QJsonValue& caliperValue : set["calipers"].toArray()) {
                const QJsonObject objCaliper = caliperValue.toObject();
                const int nCaliper = insertTool(doc, info.nShotId, nAfter, QStringLiteral("caliper"),
                                                QStringLiteral("卡尺%1").arg(listCaliperIds.size() + 1), strErr);
                QVERIFY2(nCaliper > 0, qPrintable(strErr));
                nAfter = nCaliper;
                listCaliperIds << nCaliper;
                CaliperTool caliperTool;
                const PlacedPoint local = fromImage(refFound.pose, objCaliper["x"].toDouble(),
                                                    objCaliper["y"].toDouble(), objCaliper["angle"].toDouble());
                ParamSet params(
                    JsonNode::object({{"frame", JsonNode::string(QStringLiteral("tool:%1").arg(info.nShape))},
                                      {"x", JsonNode::number(local.dX)},
                                      {"y", JsonNode::number(local.dY)},
                                      {"angle", JsonNode::number(local.dAngleDeg)},
                                      {"mode", JsonNode::string("single")}}),
                    caliperTool.params());
                applyJson(params, objCaliper, {"name", "x", "y", "angle"});
                QVERIFY(setToolParams(doc, nRecipeNo, nCaliper, params.stored(), strErr));
            }
            // 20261127 ZJH 测距：配置里 [[1,2],[3,4]] 是第几把卡尺到第几把
            for (const QJsonValue& pairValue : set["distances"].toArray()) {
                const QJsonArray arrPair = pairValue.toArray();
                const int nA = listCaliperIds.value(arrPair[0].toInt() - 1);
                const int nB = listCaliperIds.value(arrPair[1].toInt() - 1);
                QVERIFY2(nA > 0 && nB > 0, qPrintable(QStringLiteral("[%1] 测距选的卡尺不存在").arg(info.strName)));
                const int nDistance = insertTool(doc, info.nShotId, nAfter, QStringLiteral("distance"),
                                                 QStringLiteral("测距%1").arg(info.listDistanceIds.size() + 1), strErr);
                QVERIFY2(nDistance > 0, qPrintable(strErr));
                nAfter = nDistance;
                info.listDistanceIds << nDistance;
                info.listPairs.append({nA, nB});
                QVERIFY(
                    setToolParams(doc, nRecipeNo, nDistance,
                                  JsonNode::object({{"caliperA", JsonNode::string(QStringLiteral("tool:%1").arg(nA))},
                                                    {"caliperB", JsonNode::string(QStringLiteral("tool:%1").arg(nB))}}),
                                  strErr));
            }
            // 20261127 ZJH 判定：只判测距（0.02 ~ 0.16 mm，和原来方案一样）；定位分数、卡尺位置不判
            const int nJudge =
                insertTool(doc, info.nShotId, nAfter, QStringLiteral("judge"), QStringLiteral("判定"), strErr);
            QVERIFY2(nJudge > 0, qPrintable(strErr));
            JsonNode limits = JsonNode::object();
            limits.set(QStringLiteral("%1.score").arg(info.nShape),
                       JsonNode::object({{"on", JsonNode::boolean(false)}}));
            for (int nCaliper : listCaliperIds) {
                limits.set(QStringLiteral("%1.position").arg(nCaliper),
                           JsonNode::object({{"on", JsonNode::boolean(false)}}));
            }
            for (int nDistance : info.listDistanceIds) {
                limits.set(QStringLiteral("%1.distance").arg(nDistance),
                           JsonNode::object({{"lo", JsonNode::number(0.02)}, {"hi", JsonNode::number(0.16)}}));
            }
            QVERIFY(setToolParams(doc, nRecipeNo, nJudge, JsonNode::object({{"limits", limits}}), strErr));
            // 20261127 ZJH 原来两条边模式的找线（对比用，不进方案）：原来有定位的组，框换到这次训练出的定位坐标系
            info.bOldLocate = set.contains("shape");
            for (const QJsonValue& lineValue : set["lines"].toArray()) {
                const QJsonObject objLine = lineValue.toObject();
                LineTool lineTool;
                const PlacedPoint local =
                    fromImage(info.bOldLocate ? refFound.pose : std::optional<Pose2D>(), objLine["x"].toDouble(),
                              objLine["y"].toDouble(), objLine["angle"].toDouble());
                ParamSet params(JsonNode::object({{"measure", JsonNode::string("gap")},
                                                  {"frame", JsonNode::string(info.bOldLocate ? "tool:1" : "image")},
                                                  {"x", JsonNode::number(local.dX)},
                                                  {"y", JsonNode::number(local.dY)},
                                                  {"angle", JsonNode::number(local.dAngleDeg)}}),
                                lineTool.params());
                applyJson(params, objLine, {"name", "x", "y", "angle"});
                info.listOldLines.append({objLine["name"].toString(), params});
            }
            listSets << info;
        }
        doc.project.bAutoStart = qEnvironmentVariableIntValue("GW_GAP_AUTOSTART") == 1;
        if (const QString strOut = qEnvironmentVariable("GW_GAP_PROJECT"); !strOut.isEmpty()) {
            ProjectStore store(strOut);
            QVERIFY2(store.save(doc, strErr), qPrintable(strErr));
            qInfo().noquote() << QStringLiteral("方案存到 %1").arg(strOut);
        }
        ToolRegistry registry;
        QVERIFY2(registerBuiltinTools(registry, strErr), qPrintable(strErr));
        // 20261127 ZJH 逐张对：GW_GAP_MAX 张（缺省全部）；GW_GAP_SET 只跑点到名的组
        const QStringList listOnly = qEnvironmentVariable("GW_GAP_SET").split(QLatin1Char(','), Qt::SkipEmptyParts);
        const int nMax =
            qEnvironmentVariableIntValue("GW_GAP_MAX") > 0 ? qEnvironmentVariableIntValue("GW_GAP_MAX") : 100000;
        ShotExecutor executor(registry);
        for (const SetInfo& info : listSets) {
            if (!listOnly.isEmpty() && !listOnly.contains(info.strName)) {
                continue;
            }
            const qsizetype nItems = info.listDistanceIds.size();
            QList<Stat> listNew(nItems), listOld(nItems), listDiff(nItems);
            QList<Stat> listOuterDiff(nItems), listInnerDiff(nItems);  // 20261127 ZJH 卡尺量到的点离原来那两条线多远
            Stat statScore;
            double dWorstShapeMs = 0;  // 20261127 ZJH 轮廓匹配找一次最慢多久
            int nShapeFailed = 0;
            qint64 nWorstMs = 0;
            QString strWorst;
            QElapsedTimer timer;
            for (const QString& strFile : info.listFiles.mid(0, nMax)) {
                const Image img = readImageFile(strFile, strErr);
                QVERIFY2(!img.isNull(), qPrintable(strErr));
                Frame frame;
                frame.image = img;
                frame.nCameraId = info.nCameraId;
                const ShotImages images{frame};
                const Deadline deadline(60000);
                timer.restart();
                const ShotResult result = executor.run(doc, nRecipeNo, info.nShotId, images, deadline);
                const qint64 nMs = timer.elapsed();
                const QString strShort = QFileInfo(strFile).fileName().simplified();
                if (nMs > nWorstMs) {
                    nWorstMs = nMs;
                    strWorst = strShort;
                }
                QString strLine = QStringLiteral("[%1] %2 码 %3").arg(info.strName, strShort).arg(result.nCode);
                std::optional<Pose2D> optPose;
                QList<std::optional<double>> listNewPx(nItems);
                QMap<int, Pose2D> mapMeasured;  // 20261127 ZJH 卡尺 id -> 量到的边点和卡尺方向
                for (const ToolRun& run : result.listPieces.value(0).listTools) {
                    if (run.result.ok() && run.result.measured) {
                        mapMeasured.insert(run.nToolId, *run.result.measured);
                    }
                    if (run.nToolId == info.nShape) {
                        dWorstShapeMs = std::max(dWorstShapeMs, run.result.dMs);
                        if (run.result.ok() && run.result.pose) {
                            optPose = run.result.pose;
                            statScore.listValues << run.result.listItems.value(0).dValue;
                            strLine += QStringLiteral(" 定位(%1, %2) %3° 分 %4")
                                           .arg(optPose->dX, 0, 'f', 1)
                                           .arg(optPose->dY, 0, 'f', 1)
                                           .arg(optPose->dAngleDeg, 0, 'f', 2)
                                           .arg(run.result.listItems.value(0).dValue, 0, 'f', 2);
                        } else {
                            ++nShapeFailed;
                            strLine += QStringLiteral(" 定位没找到：") + run.result.strReason;
                        }
                    }
                    const qsizetype nAt = info.listDistanceIds.indexOf(run.nToolId);
                    if (nAt < 0) {
                        continue;
                    }
                    if (!run.result.ok()) {
                        ++listNew[nAt].nFailed;
                        if (listNew[nAt].strFirstFail.isEmpty()) {
                            listNew[nAt].strFirstFail = strShort + QStringLiteral("：") + run.result.strReason;
                        }
                        continue;
                    }
                    listNewPx[nAt] = run.result.listItems.value(0).dValue;
                    listNew[nAt].listValues << *listNewPx[nAt];
                }
                // 20261127 ZJH 原来两条边模式在这张图上量的（有定位的组跟这次找到的位姿，定位没找到就不比）
                for (qsizetype i = 0; i < std::min(nItems, info.listOldLines.size()); ++i) {
                    std::optional<double> optOld;
                    ToolResult
                        old;  // 20261127 ZJH 原来两条边模式这张图上的结果（图形里头一条是外边线、第二条是内边线）
                    if (!info.bOldLocate || optPose) {
                        LineTool lineTool;
                        old = runOne(lineTool, info.listOldLines[i].second, framesOf(img),
                                     info.bOldLocate ? &*optPose : nullptr);
                        if (old.ok()) {
                            for (const ItemValue& item : old.listItems) {
                                if (item.strKey == QStringLiteral("gap")) {
                                    optOld = item.dValue;
                                }
                            }
                        } else {
                            ++listOld[i].nFailed;
                        }
                    }
                    if (optOld) {
                        listOld[i].listValues << *optOld;
                        // 20261127 ZJH 两把卡尺量到的点，各自离原来的外边线、内边线多远（沿外边那把卡尺的方向，往里为正）
                        const auto offsetOf = [&](int nCaliper, const Graphic& line) -> std::optional<double> {
                            const auto itPoint = mapMeasured.constFind(nCaliper);
                            const auto itOuter = mapMeasured.constFind(info.listPairs[i].first);
                            if (itPoint == mapMeasured.cend() || itOuter == mapMeasured.cend()) {
                                return std::nullopt;
                            }
                            const double dRad = itOuter->dAngleDeg * M_PI / 180.0;
                            const QPointF ptU(std::cos(dRad), -std::sin(dRad));
                            const QPointF ptAlong = line.pt2 - line.pt1;
                            QPointF ptN(-ptAlong.y(), ptAlong.x());
                            ptN /= std::hypot(ptN.x(), ptN.y());
                            if (QPointF::dotProduct(ptN, ptU) < 0) {
                                ptN = -ptN;
                            }
                            return QPointF::dotProduct(QPointF(itPoint->dX, itPoint->dY) - line.pt1, ptN);
                        };
                        if (old.listGraphics.size() >= 2) {
                            if (const auto optOuter = offsetOf(info.listPairs[i].first, old.listGraphics[0])) {
                                listOuterDiff[i].listValues << *optOuter;
                            }
                            if (const auto optInner = offsetOf(info.listPairs[i].second, old.listGraphics[1])) {
                                listInnerDiff[i].listValues << *optInner;
                            }
                        }
                    }
                    if (optOld && listNewPx[i]) {
                        listDiff[i].listValues << *listNewPx[i] - *optOld;
                    }
                    strLine += QStringLiteral(" | %1 新 %2 原 %3")
                                   .arg(info.listOldLines[i].first)
                                   .arg(listNewPx[i] ? QString::number(*listNewPx[i], 'f', 2) : QStringLiteral("失败"))
                                   .arg(optOld ? QString::number(*optOld, 'f', 2) : QStringLiteral("失败"));
                }
                if (bVerbose) {
                    qInfo().noquote() << strLine << QStringLiteral("（%1 ms）").arg(nMs);
                }
            }
            qInfo().noquote() << QStringLiteral(
                                     "[%1] %2 张，定位没找到 %3 张，整拍最慢一张 %4 ms（%5），"
                                     "其中轮廓匹配最慢 %6 ms；定位分数 %7")
                                     .arg(info.strName)
                                     .arg(std::min<qsizetype>(nMax, info.listFiles.size()))
                                     .arg(nShapeFailed)
                                     .arg(nWorstMs)
                                     .arg(strWorst)
                                     .arg(dWorstShapeMs, 0, 'f', 1)
                                     .arg(statScore.text());
            for (qsizetype i = 0; i < nItems; ++i) {
                const QString strEdge = info.listOldLines.value(i).first;
                qInfo().noquote() << QStringLiteral("[%1] 测距%2（%3）新：%4")
                                         .arg(info.strName)
                                         .arg(i + 1)
                                         .arg(strEdge, listNew[i].text());
                qInfo().noquote() << QStringLiteral("[%1] 测距%2（%3）原：%4")
                                         .arg(info.strName)
                                         .arg(i + 1)
                                         .arg(strEdge, listOld[i].text());
                qInfo().noquote() << QStringLiteral("[%1] 测距%2（%3）新 − 原：%4")
                                         .arg(info.strName)
                                         .arg(i + 1)
                                         .arg(strEdge, listDiff[i].text());
                qInfo().noquote() << QStringLiteral("[%1] 测距%2（%3）外边那把卡尺离原来的外边线：%4")
                                         .arg(info.strName)
                                         .arg(i + 1)
                                         .arg(strEdge, listOuterDiff[i].text());
                qInfo().noquote() << QStringLiteral("[%1] 测距%2（%3）内边那把卡尺离原来的内边线：%4")
                                         .arg(info.strName)
                                         .arg(i + 1)
                                         .arg(strEdge, listInnerDiff[i].text());
            }
        }
        // 20261127 ZJH 工位运行器 + 文件夹回放的模拟相机：一轮 = 4 个拍照号各触发一次
        const int nRounds = qEnvironmentVariableIntValue("GW_GAP_SHOTS");
        if (nRounds <= 0) {
            return;
        }
        CameraImageSource source;
        QVERIFY2(source.open(doc.project, strErr), qPrintable(strErr));
        RunnerOptions options;
        options.nShotTimeoutMs = 5000;
        StationRunner runner(registry, source, nStationId, options);
        runner.setDocument(std::make_shared<const Document>(doc), nRecipeNo);
        std::mutex mutexOut;
        QList<std::shared_ptr<const ShotResult>> listResults;
        runner.setOutputCallback([&](const ShotOutput& output) {
            std::lock_guard<std::mutex> lock(mutexOut);
            listResults.append(output.pResult);
        });
        QList<qint64> listMs;
        QElapsedTimer timer;
        for (int i = 0; i < nRounds; ++i) {
            timer.restart();
            for (const SetInfo& info : listSets) {
                QVERIFY2(runner.trigger(info.nShotNo, strErr), qPrintable(strErr));
            }
            QVERIFY(runner.waitIdle(30000));
            listMs << timer.elapsed();
        }
        QCOMPARE(listResults.size(), nRounds * listSets.size());
        // 20261128 ZJH 每个工具一次用多久：“拍照号 工具名”-> (总用时, 次数)，逐个触发和一起拍各记一份，看同时算时慢在哪个工具上
        using ToolTimes = QMap<QString, std::pair<double, int>>;
        const auto addToolTimes = [](ToolTimes& mapTimes, const ShotResult& result) {
            for (const ToolRun& run : result.listPieces.value(0).listTools) {
                auto& entry = mapTimes[QStringLiteral("%1 %2").arg(result.nShotNo).arg(run.strName)];
                entry.first += run.result.dMs;
                ++entry.second;
            }
        };
        ToolTimes mapSeqTimes, mapGroupTimes;
        QMap<int, int> mapCodes;  // 20261127 ZJH 汇总码 -> 拍数
        double dWorstInspect = 0;
        for (const auto& pResult : listResults) {
            ++mapCodes[pResult->nCode];
            addToolTimes(mapSeqTimes, *pResult);
            dWorstInspect = std::max(dWorstInspect, pResult->dMsInspect);
        }
        QStringList listCodes;
        for (auto it = mapCodes.cbegin(); it != mapCodes.cend(); ++it) {
            listCodes << QStringLiteral("码 %1：%2 拍").arg(it.key()).arg(it.value());
        }
        qint64 nSum = 0;
        qint64 nMaxMs = 0;
        for (qint64 nMs : listMs) {
            nSum += nMs;
            nMaxMs = std::max(nMaxMs, nMs);
        }
        qInfo().noquote() << QStringLiteral("%1 轮（每轮 %2 拍）：每轮平均 %3 ms，最慢 %4 ms；单拍检测最慢 %5 ms；%6")
                                 .arg(nRounds)
                                 .arg(listSets.size())
                                 .arg(double(nSum) / nRounds, 0, 'f', 1)
                                 .arg(nMaxMs)
                                 .arg(dWorstInspect, 0, 'f', 1)
                                 .arg(listCodes.join(QStringLiteral("，")));
        // 20261127 ZJH 一起拍（docs/11 第 11 节）：同样多轮，每轮一次触发 4 个拍照位（相机一起取图、4 个拍照位同时算），
        // 量每轮从触发到 4 个结果都出来的用时；每轮都得交回 4 个结果
        QList<int> listAllNos;
        for (const SetInfo& info : listSets) {
            listAllNos << info.nShotNo;
        }
        QMap<int, int> mapGroupCodes;  // 20261127 ZJH 汇总码 -> 拍数
        std::atomic<int> nGroupDone{0};
        QString strRoundDetail;  // 20261128 ZJH 这一轮各拍照位的用时（回调在运行器的工作线程里写，等空闲了才读）
        double dGroupGrabSum = 0, dGroupInspectSum = 0,
               dGroupInspectMax = 0;  // 20261127 ZJH 取图、单个拍照位检测的用时
        QList<qint64> listGroupMs;
        for (int i = 0; i < nRounds; ++i) {
            timer.restart();
            QVERIFY2(
                runner.triggerGroup(listAllNos, strErr,
                                    [&](const QList<ShotOutput>* pOutputs) {
                                        for (const ShotOutput& output : pOutputs ? *pOutputs : QList<ShotOutput>{}) {
                                            ++mapGroupCodes[output.pResult->nCode];
                                            addToolTimes(mapGroupTimes, *output.pResult);
                                            strRoundDetail += QStringLiteral(" [%1 号 取图 %2 检测 %3]")
                                                                  .arg(output.pResult->nShotNo)
                                                                  .arg(output.pResult->dMsGrab, 0, 'f', 0)
                                                                  .arg(output.pResult->dMsInspect, 0, 'f', 0);
                                            ++nGroupDone;
                                            dGroupGrabSum += output.pResult->dMsGrab;
                                            dGroupInspectSum += output.pResult->dMsInspect;
                                            dGroupInspectMax = std::max(dGroupInspectMax, output.pResult->dMsInspect);
                                        }
                                    }),
                qPrintable(strErr));
            QVERIFY(runner.waitIdle(30000));
            listGroupMs << timer.elapsed();
            // 20261128 ZJH 慢的那几轮：各拍照位取图、检测各用多久
            if (listGroupMs.last() > 250) {
                qInfo().noquote() << QStringLiteral("一起拍第 %1 轮 %2 ms：%3")
                                         .arg(i + 1)
                                         .arg(listGroupMs.last())
                                         .arg(strRoundDetail);
            }
            strRoundDetail.clear();
        }
        QCOMPARE(nGroupDone.load(), nRounds * static_cast<int>(listSets.size()));
        QStringList listGroupCodes;
        for (auto it = mapGroupCodes.cbegin(); it != mapGroupCodes.cend(); ++it) {
            listGroupCodes << QStringLiteral("码 %1：%2 拍").arg(it.key()).arg(it.value());
        }
        qint64 nGroupSum = 0;
        qint64 nGroupMax = 0;
        for (qint64 nMs : listGroupMs) {
            nGroupSum += nMs;
            nGroupMax = std::max(nGroupMax, nMs);
        }
        // 20261128 ZJH 头几轮（头一回一起算时各线程要现备 HALCON 的东西，比后面慢）和中位数
        {
            QStringList listFirst;
            for (qint64 nMs : listGroupMs.mid(0, 6)) {
                listFirst << QString::number(nMs);
            }
            QList<qint64> listSorted = listGroupMs;
            std::sort(listSorted.begin(), listSorted.end());
            qInfo().noquote() << QStringLiteral("一起拍头 6 轮各 %1 ms；%2 轮的中位数 %3 ms")
                                     .arg(listFirst.join(QStringLiteral("、")))
                                     .arg(nRounds)
                                     .arg(listSorted.value(listSorted.size() / 2));
        }
        qInfo().noquote() << QStringLiteral(
                                 "一起拍 %1 轮（每轮一次触发 %2 个拍照位）：每轮平均 %3 ms，最慢 %4 ms"
                                 "（其中一起取图平均 %6 ms，单个拍照位检测平均 %7 ms、最慢 %8 ms）；%5")
                                 .arg(nRounds)
                                 .arg(listSets.size())
                                 .arg(double(nGroupSum) / nRounds, 0, 'f', 1)
                                 .arg(nGroupMax)
                                 .arg(listGroupCodes.join(QStringLiteral("，")))
                                 .arg(dGroupGrabSum / std::max(1, nGroupDone.load()), 0, 'f', 1)
                                 .arg(dGroupInspectSum / std::max(1, nGroupDone.load()), 0, 'f', 1)
                                 .arg(dGroupInspectMax, 0, 'f', 1);
        // 20261128 ZJH 每个工具一次平均用多久：逐个触发 / 一起拍（只列用时超过 1 ms 的）
        for (auto it = mapSeqTimes.cbegin(); it != mapSeqTimes.cend(); ++it) {
            const double dSeq = it.value().first / std::max(1, it.value().second);
            const auto group = mapGroupTimes.value(it.key());
            const double dGroup = group.first / std::max(1, group.second);
            if (dSeq >= 1 || dGroup >= 1) {
                qInfo().noquote() << QStringLiteral("工具用时 %1：逐个触发 %2 ms，一起拍 %3 ms")
                                         .arg(it.key())
                                         .arg(dSeq, 0, 'f', 1)
                                         .arg(dGroup, 0, 'f', 1);
            }
        }
    }
};

QTEST_GUILESS_MAIN(TstGapReal)
#include "tst_gap_real.moc"
