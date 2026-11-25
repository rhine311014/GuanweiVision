// 20261125 ZJH 两条边距离（找线两条边模式）现场图验证（docs/11 A 段）：图片不进仓库
// 环境变量 GW_GAP_BENCH 指向一个 JSON 配置，没设就跳过。配置：
//   {"root": 图片根目录, "sets": [{"name", "dir", "first": 训练用的文件名, "maxImages",
//     "shape": {"x","y","w","h","angleRange"},      // 轮廓匹配训练框（参考图上的图像坐标）
//     "lines": [{"name", "x","y","angle", 其余找线参数 ...}]}]}  // 找线框（参考图上的图像坐标，卡尺从外往里）
// 每组：在 first 上训练轮廓匹配，把找线框换算到定位坐标系里（跟随定位），逐张跑：找到没有、每条边的距离、用时；
// 每张一行（GW_GAP_VERBOSE 时），每组最后出均值、标准差、最小、最大、失败张数、最慢一张。
// 逐张的两条线端点写到 GW_GAP_LINES 给的文件（核对截图用）
#include <QtTest>
#include <cmath>

#include "../../06检测工具/tools/src/MeasureTools.h"
#include "../../06检测工具/tools/src/ShapeTool.h"
#include "gw/acq/ImageFile.h"
#include "gw/core/Follow.h"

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
};

QTEST_GUILESS_MAIN(TstGapReal)
#include "tst_gap_real.moc"
