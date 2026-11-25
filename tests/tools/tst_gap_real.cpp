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
#include <QtTest>
#include <cmath>

#include "../../06检测工具/tools/src/MeasureTools.h"
#include "../../06检测工具/tools/src/ShapeTool.h"
#include "gw/acq/CameraImageSource.h"
#include "gw/acq/ImageFile.h"
#include "gw/core/Cpk.h"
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
            applyJson(shapeParams, objShape, {"x", "y", "w", "h", "angleRange"});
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
};

QTEST_GUILESS_MAIN(TstGapReal)
#include "tst_gap_real.moc"
