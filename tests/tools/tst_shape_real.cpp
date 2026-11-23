// 20261119 ZJH 轮廓匹配真图精度基准：用现场图片测亚像素精度和速度（图片不进仓库）
// 环境变量 GW_REAL_BENCH 指向一个 JSON 配置（图片根目录、各组的目录和训练框），没设就跳过。
// 每组：①在第一张图上训练，在每张图里全图找一次（角度范围 locateAngle，缺省 ±180°，件在各张图里位置、转角都不同）；
// ②每张图以找到的位置为中心、按找到的角度转正裁一块，在这块上重新训练，再按已知的亚像素平移 + 转角变出 warps 张
//    （双三次插值），在变出的图上找，和已知的真值比，统计位置、角度误差（不加噪声、加高斯噪声各一遍）
// 配置里每组可写 maxRmsPx（干净图的位置均方根误差上限），写了就判；
// 可写 params（工具参数，覆盖缺省，比如贪婪度、亚像素，比速度用）；
// 训练时自动优化挑了快模板的组：每张图再只用原模板找一遍，两边结果差超过 0.05 像素、0.02° 或原模板找得到
// 快的那条路找不到，就判不过（快模板只能更快，不能变差）；
// 可写 angles（每张图人工核对过的真实角度，度），写了就判全图找到的角度差不超过 1°（查对称标记头尾认反）
#include <QtTest>
#include <cmath>
#include <random>

#include "../../06检测工具/tools/src/GrayRefine.h"
#include "../../06检测工具/tools/src/HalconSupport.h"
#include "../../06检测工具/tools/src/ShapeTool.h"
#include "gw/acq/ImageFile.h"

using namespace gw;
using namespace HalconCpp;

namespace {

// 20261119 ZJH 给图加高斯噪声（σ 灰度级，夹在 0~255）
Image withNoise(const Image& img, double dSigma, std::mt19937& rng) {
    std::normal_distribution<double> noise(0.0, dSigma);
    return Image::create(img.width(), img.height(), PixelFormat::Mono8, [&](int, uchar* p, qsizetype nStride) {
        for (int y = 0; y < img.height(); ++y) {
            const uchar* pSrc = img.constScanLine(y);
            for (int x = 0; x < img.width(); ++x) {
                p[y * nStride + x] = static_cast<uchar>(std::clamp(std::lround(pSrc[x] + noise(rng)), 0L, 255L));
            }
        }
    });
}

// 20261119 ZJH 一张图的帧
ShotImages framesOf(const Image& img) {
    Frame frame;
    frame.image = img;
    frame.nCameraId = 1;
    return {frame};
}

// 20261119 ZJH 跑工具、按按钮
ToolResult runShape(ShapeTool& tool, const ParamSet& params, const ShotImages& images) {
    const Deadline deadline(60000);
    const ToolContext ctx{images, nullptr, {}, 1, deadline, {}, 100, 1};
    return tool.run(ctx, params);
}
ToolResult trainShape(ShapeTool& tool, ParamSet& params, const ShotImages& images) {
    const Deadline deadline(60000);
    const ToolContext ctx{images, nullptr, {}, 1, deadline, {}, 100, 1};
    return tool.doAction(QStringLiteral("train"), ctx, params, {});
}

// 20261119 ZJH 灰度相似度：训练时存的灰度模板放在找到的位姿上，和图的相关系数（工具里低于“最低灰度相似度”就报没找到）
double grayCorr(const ParamSet& params, const Image& img, const ToolResult& result) {
    GrayTemplate tpl;
    if (!result.pose || !GrayTemplate::deserialize(params.models().value("grf"), tpl)) {
        return qQNaN();
    }
    return boxCorrelation(img, tpl, *result.pose);
}

// 20261119 ZJH 训练参数：框（中心 + 宽高）、定位点 = 框中心、角度范围
ParamSet shapeParams(const ShapeTool& tool, double dX, double dY, double dW, double dH, double dAngleRange = 15) {
    return ParamSet(
        JsonNode::object({{"box", JsonNode::object({{"x", JsonNode::number(dX)},
                                                    {"y", JsonNode::number(dY)},
                                                    {"w", JsonNode::number(dW)},
                                                    {"h", JsonNode::number(dH)}})},
                          {"origin", JsonNode::object({{"x", JsonNode::number(dX)}, {"y", JsonNode::number(dY)}})},
                          {"minScore", JsonNode::number(0.5)},
                          {"angleRange", JsonNode::number(dAngleRange)}}),
        tool.params());
}

// 20261120 ZJH 自动掩模（基准用，代替人用画笔涂）：框里离黑边、白底都远的纯纹理地方按网格放圆，
// 返回相对框中心的偏移 {dx, dy, r}；每张图的框中心不同，用偏移就能照搬
QList<std::array<double, 3>> autoMeshMask(const Image& img, double dCx, double dCy, double dW, double dH) {
    QList<std::array<double, 3>> listDots;
    constexpr double s_dR = 30, s_dStep = 40, s_dGuard = 55;  // 20261120 ZJH 圆半径、网格步长、离边至少多远
    const auto grayAt = [&](int x, int y) {
        x = std::clamp(x, 0, img.width() - 1);
        y = std::clamp(y, 0, img.height() - 1);
        return int(img.constScanLine(y)[x]);
    };
    for (double dy = -dH / 2 + s_dR; dy <= dH / 2 - s_dR; dy += s_dStep) {
        for (double dx = -dW / 2 + s_dR; dx <= dW / 2 - s_dR; dx += s_dStep) {
            bool bMesh = true;  // 20261120 ZJH 周围都是纹理（不暗也不白）
            for (int ky = -int(s_dGuard); ky <= int(s_dGuard) && bMesh; ky += 5) {
                for (int kx = -int(s_dGuard); kx <= int(s_dGuard) && bMesh; kx += 5) {
                    const int nG = grayAt(int(dCx + dx + kx), int(dCy + dy + ky));
                    bMesh = nG >= 60 && nG <= 235;
                }
            }
            if (bMesh) {
                listDots.append({dx, dy, s_dR});
            }
        }
    }
    return listDots;
}

// 20261120 ZJH 把掩模（相对框中心）写进参数
void setMask(ParamSet& params, const QList<std::array<double, 3>>& listDots, double dCx, double dCy) {
    std::vector<JsonNode> listItems;
    for (const auto& dot : listDots) {
        listItems.push_back(JsonNode::object({{"x", JsonNode::number(dCx + dot[0])},
                                              {"y", JsonNode::number(dCy + dot[1])},
                                              {"r", JsonNode::number(dot[2])},
                                              {"e", JsonNode::boolean(false)}}));
    }
    params.set("mask", JsonNode::array(std::move(listItems)));
}

// 20261119 ZJH 误差统计
struct ErrStats {
    int nCount = 0;        // 20261119 ZJH 找到的次数
    int nMissed = 0;       // 20261119 ZJH 没找到的次数
    double dSumSq = 0;     // 20261119 ZJH 位置误差平方和
    double dMax = 0;       // 20261119 ZJH 位置误差最大值
    double dSumDx = 0;     // 20261119 ZJH x 误差和（看有没有系统偏差）
    double dSumDy = 0;     // 20261119 ZJH y 误差和
    double dSumAngSq = 0;  // 20261119 ZJH 角度误差平方和
    double dMaxAng = 0;    // 20261119 ZJH 角度误差最大值
    double dSumMs = 0;     // 20261119 ZJH 查找耗时和
    double dMinCorr = 1;   // 20261119 ZJH 灰度相似度最小值（真的那个能低到多少，定“最低灰度相似度”用）
    void add(double dDx, double dDy, double dDa, double dMs, double dCorr = 1) {
        dMinCorr = std::min(dMinCorr, dCorr);
        ++nCount;
        const double dErr = std::hypot(dDx, dDy);
        dSumSq += dErr * dErr;
        dMax = std::max(dMax, dErr);
        dSumDx += dDx;
        dSumDy += dDy;
        dSumAngSq += dDa * dDa;
        dMaxAng = std::max(dMaxAng, std::abs(dDa));
        dSumMs += dMs;
    }
    double rms() const { return nCount ? std::sqrt(dSumSq / nCount) : qQNaN(); }
    QString text() const {
        return QStringLiteral(
                   "找到 %1，没找到 %2；位置 rms %3 px（1/%4）、最大 %5 px、平均偏差 (%6, %7)；"
                   "角度 rms %8°、最大 %9°；每次 %10 ms；灰度相似度最低 %11")
            .arg(nCount)
            .arg(nMissed)
            .arg(rms(), 0, 'f', 4)
            .arg(rms() > 0 ? 1.0 / rms() : 0, 0, 'f', 0)
            .arg(dMax, 0, 'f', 4)
            .arg(nCount ? dSumDx / nCount : 0, 0, 'f', 4)
            .arg(nCount ? dSumDy / nCount : 0, 0, 'f', 4)
            .arg(nCount ? std::sqrt(dSumAngSq / nCount) : 0, 0, 'f', 4)
            .arg(dMaxAng, 0, 'f', 4)
            .arg(nCount ? dSumMs / nCount : 0, 0, 'f', 1)
            .arg(dMinCorr, 0, 'f', 3);
    }
};

}  // namespace

class TstShapeReal : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void realImages() {
        const QString strConfig = qEnvironmentVariable("GW_REAL_BENCH");
        // 20261119 ZJH 没配真图：跳过（图片是现场的，不进仓库）
        if (strConfig.isEmpty()) {
            QSKIP("GW_REAL_BENCH 没设，跳过真图基准");
        }
        QFile file(strConfig);
        QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(strConfig));
        const QJsonObject cfg = QJsonDocument::fromJson(file.readAll()).object();
        const QDir dirRoot(cfg["root"].toString());
        const int nWarps = cfg["warps"].toInt(20);
        const double dMaxShift = cfg["maxShift"].toDouble(3.0);
        const double dMaxAngle = cfg["maxAngle"].toDouble(5.0);
        const double dNoise = cfg["noise"].toDouble(2.0);
        // 20261119 ZJH 只跑某几组（逗号隔开，调试用）
        const QStringList listOnly = qEnvironmentVariable("GW_REAL_SET").split(QLatin1Char(','), Qt::SkipEmptyParts);
        const bool bVerbose = qEnvironmentVariableIsSet("GW_REAL_VERBOSE");  // 20261119 ZJH 逐张、逐次打印（查问题用）
        bool bAllPass = true;
        // 20261119 ZJH 逐组
        for (const QJsonValue& setValue : cfg["sets"].toArray()) {
            const QJsonObject set = setValue.toObject();
            const QString strName = set["name"].toString();
            if (!listOnly.isEmpty() && !listOnly.contains(strName)) {
                continue;
            }
            const QJsonObject box = set["box"].toObject();
            const double dBoxW = box["w"].toDouble();
            const double dBoxH = box["h"].toDouble();
            const int nCrop = set["crop"].toInt(300);
            QStringList listFiles;
            const QDir dirSet(dirRoot.filePath(set["dir"].toString()));
            for (const QString& strFile : dirSet.entryList(QDir::Files, QDir::Name)) {
                if (isImageFileName(strFile)) {
                    listFiles << dirSet.filePath(strFile);
                }
            }
            // 20261120 ZJH 配置里写了 "first"（文件名）：拿这张训练，挪到最前面
            if (const QString strFirst = set["first"].toString(); !strFirst.isEmpty()) {
                const qsizetype nAt = listFiles.indexOf(dirSet.filePath(strFirst));
                QVERIFY2(nAt >= 0, qPrintable(strFirst));
                listFiles.move(nAt, 0);
            }
            listFiles = listFiles.mid(0, set["maxImages"].toInt(5));
            QVERIFY2(!listFiles.isEmpty(), qPrintable(dirSet.path()));
            // 20261120 ZJH 配置里写了 "trainEach"：每张图各训练一次（同一个框、同样的参数），报训练用时、提示，再在自己
            // 和后面两张图上各找一次。查“换一张图训练就慢 / 就不准”用（用户的大框：67 张里有的图训练 55 秒）
            if (set["trainEach"].toBool()) {
                const QJsonObject objEach = set["params"].toObject();
                qint64 nWorstMs = 0;
                for (qsizetype i = 0; i < listFiles.size(); ++i) {
                    ShapeTool tool;
                    QString strErrEach;
                    const Image img = readImageFile(listFiles[i], strErrEach);
                    QVERIFY2(!img.isNull(), qPrintable(strErrEach));
                    ParamSet params = shapeParams(tool, box["x"].toDouble(), box["y"].toDouble(), dBoxW, dBoxH,
                                                  set["locateAngle"].toDouble(180));
                    for (auto it = objEach.begin(); it != objEach.end(); ++it) {
                        params.set(it.key(), it.value().isString() ? JsonNode::string(it.value().toString())
                                             : it.value().isBool() ? JsonNode::boolean(it.value().toBool())
                                                                   : JsonNode::number(it.value().toDouble()));
                    }
                    QElapsedTimer timerEach;
                    timerEach.start();
                    const ToolResult trainedEach = trainShape(tool, params, framesOf(img));
                    const qint64 nMs = timerEach.elapsed();
                    nWorstMs = std::max(nWorstMs, nMs);
                    QString strLine = QStringLiteral("[%1] %2 训练 %3 ms %4")
                                          .arg(strName, QFileInfo(listFiles[i]).fileName())
                                          .arg(nMs)
                                          .arg(trainedEach.ok() ? QStringLiteral("成") : trainedEach.strReason);
                    for (qsizetype k = 0; trainedEach.ok() && k < 3 && k < listFiles.size(); ++k) {
                        const Image imgOther = readImageFile(listFiles[(i + k) % listFiles.size()], strErrEach);
                        timerEach.restart();
                        const ToolResult found = runShape(tool, params, framesOf(imgOther));
                        strLine +=
                            found.ok() && found.pose
                                ? QStringLiteral("；(%1, %2) %3° 分 %4 %5 ms")
                                      .arg(found.pose->dX, 0, 'f', 1)
                                      .arg(found.pose->dY, 0, 'f', 1)
                                      .arg(found.pose->dAngleDeg, 0, 'f', 2)
                                      .arg(found.listItems.value(0).dValue, 0, 'f', 3)
                                      .arg(timerEach.elapsed())
                                : QStringLiteral("；没找到（%1）%2 ms").arg(found.strReason).arg(timerEach.elapsed());
                    }
                    qInfo().noquote() << strLine;
                }
                qInfo().noquote() << QStringLiteral("[%1] 逐张训练 %2 张，最慢 %3 ms")
                                         .arg(strName)
                                         .arg(listFiles.size())
                                         .arg(nWorstMs);
                continue;
            }
            // 20261119 ZJH ① 第一张图训练，每张图全图找
            ShapeTool toolFirst;
            QString strErr;
            const Image imgFirst = readImageFile(listFiles.first(), strErr);
            QVERIFY2(!imgFirst.isNull(), qPrintable(strErr));
            ParamSet paramsFirst = shapeParams(toolFirst, box["x"].toDouble(), box["y"].toDouble(), dBoxW, dBoxH,
                                               set["locateAngle"].toDouble(180));
            // 20261120 ZJH 配置里写的工具参数（数字、字符串）覆盖缺省
            const QJsonObject objParams = set["params"].toObject();
            for (auto it = objParams.begin(); it != objParams.end(); ++it) {
                paramsFirst.set(it.key(), it.value().isString() ? JsonNode::string(it.value().toString())
                                          : it.value().isBool() ? JsonNode::boolean(it.value().toBool())
                                                                : JsonNode::number(it.value().toDouble()));
            }
            // 20261120 ZJH 自动掩模：按第一张图算一次，后面每张图照搬（相对框中心）
            QList<std::array<double, 3>> listMask;
            if (set["autoMaskMesh"].toBool()) {
                listMask = autoMeshMask(imgFirst, box["x"].toDouble(), box["y"].toDouble(), dBoxW, dBoxH);
                setMask(paramsFirst, listMask, box["x"].toDouble(), box["y"].toDouble());
                qInfo().noquote() << QStringLiteral("[%1] 自动掩模 %2 个圆").arg(strName).arg(listMask.size());
            }
            QElapsedTimer timer;
            timer.start();
            const ToolResult trained = trainShape(toolFirst, paramsFirst, framesOf(imgFirst));
            const qint64 nTrainMs = timer.elapsed();
            QVERIFY2(trained.ok(), qPrintable(strName + QStringLiteral("：") + trained.strReason));
            // 20261120 ZJH 训练提示（低分、会滑、自动优化）一起打出来
            qInfo().noquote() << QStringLiteral("[%1] 训练 %2 ms %3").arg(strName).arg(nTrainMs).arg(trained.strReason);
            // 20261123 ZJH 配置里写了 "models"（[{file, box{x,y,w,h}}]）：多模板，依次加一个模板、在那张图那个框上训练
            const QJsonArray arrModels = set["models"].toArray();
            for (const QJsonValue& valueModel : arrModels) {
                const QJsonObject objModel = valueModel.toObject();
                const QJsonObject objBox = objModel["box"].toObject();
                const Deadline deadlineAdd(1000);
                const ToolContext ctxAdd{framesOf(imgFirst), nullptr, {}, 1, deadlineAdd, {}, 100, 1};
                paramsFirst.set(QStringLiteral("modelCount"), JsonNode::string(QStringLiteral("multi")));
                QVERIFY(toolFirst.doAction(QStringLiteral("modelAdd"), ctxAdd, paramsFirst, {}).ok());
                paramsFirst.set(QStringLiteral("box"),
                                JsonNode::object({{QStringLiteral("x"), JsonNode::number(objBox["x"].toDouble())},
                                                  {QStringLiteral("y"), JsonNode::number(objBox["y"].toDouble())},
                                                  {QStringLiteral("w"), JsonNode::number(objBox["w"].toDouble())},
                                                  {QStringLiteral("h"), JsonNode::number(objBox["h"].toDouble())}}));
                paramsFirst.set(QStringLiteral("origin"),
                                JsonNode::object({{QStringLiteral("x"), JsonNode::number(objBox["x"].toDouble())},
                                                  {QStringLiteral("y"), JsonNode::number(objBox["y"].toDouble())}}));
                const Image imgModel = readImageFile(dirSet.filePath(objModel["file"].toString()), strErr);
                QVERIFY2(!imgModel.isNull(), qPrintable(strErr));
                timer.restart();
                const ToolResult trainedModel = trainShape(toolFirst, paramsFirst, framesOf(imgModel));
                QVERIFY2(trainedModel.ok(), qPrintable(strName + QStringLiteral("：") + trainedModel.strReason));
                qInfo().noquote() << QStringLiteral("[%1] 模板 %2 用 %3 训练 %4 ms %5")
                                         .arg(strName)
                                         .arg(paramsFirst.number(QStringLiteral("modelEdit")))
                                         .arg(objModel["file"].toString())
                                         .arg(timer.elapsed())
                                         .arg(trainedModel.strReason);
            }
            ErrStats clean, noisy;        // 20261119 ZJH 干净 / 加噪声的误差
            ErrStats cleanRaw, noisyRaw;  // 20261119 ZJH 同样的图、关掉灰度精修（只靠轮廓）的误差，对比用
            double dWholeMs = 0;          // 20261119 ZJH 全图找的耗时和
            int nWholeFound = 0;          // 20261119 ZJH 全图找到的张数
            std::mt19937 rng(12345);      // 20261119 ZJH 固定种子，每次结果一样
            std::uniform_real_distribution<double> shift(-dMaxShift, dMaxShift);
            std::uniform_real_distribution<double> angle(-dMaxAngle, dMaxAngle);
            const QJsonArray arrAngles = set["angles"].toArray();  // 20261120 ZJH 每张图的真实角度（没写就不判）
            // 20261120 ZJH 自动优化挑了快模板：留一份只用原模板的参数，逐张对照
            const bool bTuned = !paramsFirst.models().value("shf").isEmpty();
            ParamSet paramsPlain = paramsFirst;
            paramsPlain.setModel("shf", QByteArray());
            ShapeTool toolPlain;
            double dPlainMs = 0;  // 20261120 ZJH 只用原模板全图找的耗时和
            qInfo().noquote() << QStringLiteral("[%1] 自动优化：%2")
                                     .arg(strName, bTuned ? QStringLiteral("有快模板（缩小 %1 倍）")
                                                                .arg(paramsFirst.number("fastZoom", 1))
                                                          : QStringLiteral("没挑快模板"));
            int nImage = 0;  // 20261120 ZJH 第几张（从 0 数，对 angles）
            // 20261120 ZJH 核对用的裁图（环境变量 GW_REAL_DUMP 给目录）：每张图把找到的位置转正裁一小块，一组拼成一张图，
            // 人眼看有没有抓错地方；没找到的放一块黑的，顺序和图一一对应
            const QString strDumpDir = qEnvironmentVariable("GW_REAL_DUMP");
            constexpr int s_nTile = 120;  // 20261120 ZJH 每块的边长（像素）
            HImage hoTiles;
            hoTiles.GenEmptyObj();
            const auto addTile = [&](const Image& imgTile, const ToolResult& resultTile) {
                if (strDumpDir.isEmpty()) {
                    return;
                }
                HImage hoTile;
                if (resultTile.ok() && resultTile.pose) {
                    HImage hoSrc;
                    if (!toHImage(imgTile, hoSrc)) {
                        return;
                    }
                    const double dZoom = 0.6 * s_nTile / std::max(dBoxW, dBoxH);  // 20261120 ZJH 训练框占块的六成
                    HHomMat2D hoHom;
                    hoHom.VectorAngleToRigid(resultTile.pose->dY, resultTile.pose->dX,
                                             resultTile.pose->dAngleDeg * M_PI / 180.0, s_nTile / 2.0, s_nTile / 2.0,
                                             0.0);
                    hoHom = hoHom.HomMat2dScale(dZoom, dZoom, s_nTile / 2.0, s_nTile / 2.0);
                    hoTile = hoSrc.AffineTransImageSize(hoHom, "bilinear", s_nTile, s_nTile);
                } else {
                    hoTile.GenImageConst("byte", s_nTile, s_nTile);
                }
                hoTiles = hoTiles.ConcatObj(hoTile);
            };
            const bool bWholeOnly =
                set["wholeOnly"].toBool();  // 20261120 ZJH 只做全图找，不做裁块重训的精度统计（图多时省时间）
            // 20261120 ZJH 配置里写了 "expect"（每张图该找到几个，顺序同图）：逐张核对个数。只数“找到了没有”的张数会骗人——
            // crosses 那组每张 5 个十字只认出一两个，也算“10/10 张找到”，我就是这样把没修好的报成了修好
            const QJsonArray arrExpect = set["expect"].toArray();
            qint64 nSlowestMs = 0;     // 20261121 ZJH 最慢的一张用了多少毫秒
            QString strSlowest;        // 20261121 ZJH 是哪一张
            int nCountRight = 0;       // 20261120 ZJH 个数对的张数
            QStringList listCountBad;  // 20261120 ZJH 个数不对的（第几张：找到 / 该有）
            for (const QString& strFile : listFiles) {
                const int nThis = nImage++;
                const Image img = readImageFile(strFile, strErr);
                QVERIFY2(!img.isNull(), qPrintable(strErr));
                timer.restart();
                const ToolResult found = runShape(toolFirst, paramsFirst, framesOf(img));
                dWholeMs += timer.elapsed();
                // 20261121 ZJH 每张图找一次的用时都记下（用户 2026-11-21 定：所有图找一次不超过 100 ms），看最慢的一张
                if (timer.elapsed() > nSlowestMs) {
                    nSlowestMs = timer.elapsed();
                    strSlowest = QFileInfo(strFile).fileName();
                }
                if (nThis < arrExpect.size()) {
                    int nGot = 0;  // 20261120 ZJH 这张找到几个（没找到算 0）
                    if (found.ok()) {
                        const auto itGot = std::find_if(found.listItems.begin(), found.listItems.end(),
                                                        [](const ItemValue& item) { return item.strKey == "count"; });
                        nGot = itGot != found.listItems.end() ? static_cast<int>(itGot->dValue) : 1;
                    }
                    if (nGot == arrExpect[nThis].toInt()) {
                        ++nCountRight;
                    } else {
                        listCountBad
                            << QStringLiteral("第 %1 张 %2/%3").arg(nThis + 1).arg(nGot).arg(arrExpect[nThis].toInt());
                    }
                }
                if (bTuned) {
                    timer.restart();
                    const ToolResult plain = runShape(toolPlain, paramsPlain, framesOf(img));
                    dPlainMs += timer.elapsed();
                    const bool bSame =
                        found.ok() == plain.ok() &&
                        (!found.ok() ||
                         (std::hypot(found.pose->dX - plain.pose->dX, found.pose->dY - plain.pose->dY) <= 0.05 &&
                          std::abs(std::remainder(found.pose->dAngleDeg - plain.pose->dAngleDeg, 360.0)) <= 0.02));
                    if (!bSame && !(found.ok() && !plain.ok())) {
                        qWarning().noquote() << QStringLiteral("[%1] %2 快模板和原模板不一样：快 %3，原 %4")
                                                    .arg(strName, QFileInfo(strFile).fileName())
                                                    .arg(found.ok() ? QStringLiteral("(%1, %2) %3°")
                                                                          .arg(found.pose->dX, 0, 'f', 3)
                                                                          .arg(found.pose->dY, 0, 'f', 3)
                                                                          .arg(found.pose->dAngleDeg, 0, 'f', 3)
                                                                    : found.strReason)
                                                    .arg(plain.ok() ? QStringLiteral("(%1, %2) %3°")
                                                                          .arg(plain.pose->dX, 0, 'f', 3)
                                                                          .arg(plain.pose->dY, 0, 'f', 3)
                                                                          .arg(plain.pose->dAngleDeg, 0, 'f', 3)
                                                                    : plain.strReason);
                        bAllPass = false;
                    }
                }
                addTile(img, found);
                // 20261120 ZJH 配置里写了 "instances"：找几个 > 1 时把每个找到的件的位置、角度都打出来（和图上标的角度对）。
                // 工具只报分数最高那个的位姿，这里围着每个十字限定一小块搜索区域各再找一次
                if (set["instances"].toBool() && found.ok()) {
                    QList<Pose2D> listPoses;
                    QHash<int, QString> mapNote;  // 20261120 ZJH 每个件的分数、灰度相似度（按 x 取整当键）
                    for (const Graphic& graphic : found.listGraphics) {
                        if (graphic.eKind != Graphic::Kind::Cross) {
                            continue;
                        }
                        ParamSet paramsOne = paramsFirst;
                        const double dSide = std::min(dBoxW, dBoxH) / 2;  // 20261120 ZJH 搜索区域边长
                        paramsOne.set("search", JsonNode::object({{"x", JsonNode::number(graphic.pt1.x())},
                                                                  {"y", JsonNode::number(graphic.pt1.y())},
                                                                  {"w", JsonNode::number(dSide)},
                                                                  {"h", JsonNode::number(dSide)}}));
                        // 20261120 ZJH 仍按“找几个”的门槛（个数 2：小区域里只会有这一个；填 1 会套上只找一个时自动抬高的门槛）
                        paramsOne.set("count", JsonNode::number(2));
                        const ToolResult one = runShape(toolFirst, paramsOne, framesOf(img));
                        if (one.ok() && one.pose) {
                            listPoses.append(*one.pose);
                            mapNote.insert(static_cast<int>(one.pose->dX * 10),
                                           QStringLiteral("分数 %1 灰度相似度 %2")
                                               .arg(one.listItems.value(0).dValue, 0, 'f', 3)
                                               .arg(one.listItems.value(1).dValue, 0, 'f', 3));
                        }
                    }
                    std::sort(listPoses.begin(), listPoses.end(),
                              [](const Pose2D& a, const Pose2D& b) { return a.dX < b.dX; });
                    for (const Pose2D& pose : listPoses) {
                        qInfo().noquote() << QStringLiteral("[%1] 件 (%2, %3) %4° %5")
                                                 .arg(strName)
                                                 .arg(pose.dX, 0, 'f', 1)
                                                 .arg(pose.dY, 0, 'f', 1)
                                                 .arg(pose.dAngleDeg, 0, 'f', 1)
                                                 .arg(mapNote.value(static_cast<int>(pose.dX * 10)));
                    }
                }
                // 20261120 ZJH 配置里写了 "overlay"、又给了 GW_REAL_DUMP：把找到的轮廓画在原图上存一张（组名_第几张.png），
                // 人眼看轮廓套得准不准（个数对不等于位置、大小对）
                if (set["overlay"].toBool() && !strDumpDir.isEmpty() && found.ok()) {
                    HImage hoOver;
                    if (toHImage(img, hoOver)) {
                        HRegion hoLines;
                        hoLines.GenEmptyRegion();
                        for (const Graphic& graphic : found.listGraphics) {
                            if (graphic.eKind != Graphic::Kind::Polyline || graphic.listPoints.size() < 2) {
                                continue;
                            }
                            HTuple htRows, htCols;
                            for (const QPointF& pt : graphic.listPoints) {
                                htRows.Append(pt.y());
                                htCols.Append(pt.x());
                            }
                            HRegion hoLine;
                            hoLine.GenRegionPolygon(htRows, htCols);
                            hoLines = hoLines.Union2(hoLine);
                        }
                        const QString strOver =
                            QDir(strDumpDir)
                                .filePath(
                                    QStringLiteral("%1_%2.png").arg(strName).arg(nThis + 1, 2, 10, QLatin1Char('0')));
                        hoOver.PaintRegion(hoLines, HTuple(255.0), HString("fill"))
                            .WriteImage("png", 0, strOver.toLocal8Bit().constData());
                    }
                }
                // 20261119 ZJH 这张图里没找到：记下，下一张
                if (!found.ok() || !found.pose) {
                    qInfo().noquote() << QStringLiteral("[%1] %2 全图没找到：%3")
                                             .arg(strName, QFileInfo(strFile).fileName(), found.strReason);
                    clean.nMissed += nWarps;
                    noisy.nMissed += nWarps;
                    continue;
                }
                ++nWholeFound;
                // 20261120 ZJH 角度和人工核对的差太多：多半是对称的标记头尾认反了
                if (nThis < arrAngles.size() &&
                    std::abs(std::remainder(found.pose->dAngleDeg - arrAngles[nThis].toDouble(), 360.0)) > 1.0) {
                    qWarning().noquote() << QStringLiteral("[%1] %2 角度 %3°，应为 %4°")
                                                .arg(strName, QFileInfo(strFile).fileName())
                                                .arg(found.pose->dAngleDeg, 0, 'f', 2)
                                                .arg(arrAngles[nThis].toDouble(), 0, 'f', 2);
                    bAllPass = false;
                }
                if (bVerbose) {
                    // 20261120 ZJH 找几个 > 1 时打出找到几个
                    const auto itCount = std::find_if(found.listItems.begin(), found.listItems.end(),
                                                      [](const ItemValue& item) { return item.strKey == "count"; });
                    qInfo().noquote() << QStringLiteral("[%1] %2 全图找到 (%3, %4) %5° 分数 %6 灰度相似度 %7 共 %8 个")
                                                 .arg(strName, QFileInfo(strFile).fileName())
                                                 .arg(found.pose->dX, 0, 'f', 2)
                                                 .arg(found.pose->dY, 0, 'f', 2)
                                                 .arg(found.pose->dAngleDeg, 0, 'f', 3)
                                                 .arg(found.listItems.value(0).dValue, 0, 'f', 3)
                                                 .arg(grayCorr(paramsFirst, img, found), 0, 'f', 3)
                                                 .arg(itCount != found.listItems.end() ? itCount->dValue : 1)
                                             // 20261123 ZJH 多模板时打出用的是第几个模板
                                             + (arrModels.isEmpty()
                                                    ? QString()
                                                    : QStringLiteral(" 模板 %1")
                                                          .arg(std::find_if(found.listItems.begin(),
                                                                            found.listItems.end(),
                                                                            [](const ItemValue& item) {
                                                                                return item.strKey == "model";
                                                                            })
                                                                   ->dValue));
                }
                if (bWholeOnly) {
                    continue;
                }
                // 20261119 ZJH ② 以找到的位置为中心、按找到的角度转正裁一块（标记摆正，训练框才框得住），在这块上重新训练
                HImage hoFull;
                QVERIFY(toHImage(img, hoFull));
                HHomMat2D hoUpright;
                hoUpright =
                    hoUpright.HomMat2dRotate(-found.pose->dAngleDeg * M_PI / 180.0, found.pose->dY, found.pose->dX)
                        .HomMat2dTranslate(nCrop - found.pose->dY, nCrop - found.pose->dX);
                const HImage hoCrop = hoFull.AffineTransImageSize(hoUpright, "bicubic", 2 * nCrop, 2 * nCrop);
                const Image imgCrop = fromHImage(hoCrop);
                double dCy = 0, dCx = 0;  // 20261119 ZJH 裁块里的标记中心（与 AffineTransImage 同一套像素约定）
                hoUpright.AffineTransPixel(found.pose->dY, found.pose->dX, &dCy, &dCx);
                ShapeTool tool;
                ParamSet params = shapeParams(tool, dCx, dCy, dBoxW, dBoxH);
                if (!listMask.isEmpty()) {
                    setMask(params, listMask, dCx, dCy);
                }
                const ToolResult retrained = trainShape(tool, params, framesOf(imgCrop));
                if (!retrained.ok() || !retrained.pose) {
                    qInfo().noquote() << QStringLiteral("[%1] %2 裁块上训练失败：%3")
                                             .arg(strName, QFileInfo(strFile).fileName(), retrained.strReason);
                    clean.nMissed += nWarps;
                    noisy.nMissed += nWarps;
                    continue;
                }
                const Pose2D poseBase = *retrained.pose;  // 20261119 ZJH 原图上找到的定位点（变换前）
                // 20261119 ZJH 按已知变换变出 warps 张
                for (int k = 0; k < nWarps; ++k) {
                    const double dDx = shift(rng);
                    const double dDy = shift(rng);
                    const double dDa = angle(rng);
                    HHomMat2D hoHom;
                    // 20261119 ZJH 绕定位点转 dDa，再平移；HALCON 的 (行, 列)
                    hoHom =
                        hoHom.HomMat2dRotate(dDa * M_PI / 180.0, poseBase.dY, poseBase.dX).HomMat2dTranslate(dDy, dDx);
                    const HImage hoWarped = hoCrop.AffineTransImage(hoHom, "bicubic", "false");
                    // 20261119 ZJH 真值：和 AffineTransImage 同一套像素约定
                    double dTrueRow = 0, dTrueCol = 0;
                    hoHom.AffineTransPixel(poseBase.dY, poseBase.dX, &dTrueRow, &dTrueCol);
                    const double dTrueAngle = poseBase.dAngleDeg + dDa;
                    const Image imgWarped = fromHImage(hoWarped);
                    const Image imgNoisy = withNoise(imgWarped, dNoise, rng);
                    ParamSet paramsRaw = params;  // 20261119 ZJH 关掉灰度精修
                    paramsRaw.set("refine", JsonNode::boolean(false));
                    for (int nPass = 0; nPass < 2; ++nPass) {
                        const Image& imgUse = nPass == 0 ? imgWarped : imgNoisy;
                        ErrStats& stats = nPass == 0 ? clean : noisy;
                        // 20261119 ZJH 只靠轮廓的那一遍
                        const ToolResult raw = runShape(tool, paramsRaw, framesOf(imgUse));
                        ErrStats& statsRaw = nPass == 0 ? cleanRaw : noisyRaw;
                        if (raw.ok() && raw.pose) {
                            statsRaw.add(raw.pose->dX - dTrueCol, raw.pose->dY - dTrueRow,
                                         raw.pose->dAngleDeg - dTrueAngle, 0);
                        } else {
                            ++statsRaw.nMissed;
                        }
                        timer.restart();
                        const ToolResult result = runShape(tool, params, framesOf(imgUse));
                        const double dMs = timer.nsecsElapsed() / 1e6;
                        if (!result.ok() || !result.pose) {
                            ++stats.nMissed;
                            continue;
                        }
                        stats.add(result.pose->dX - dTrueCol, result.pose->dY - dTrueRow,
                                  result.pose->dAngleDeg - dTrueAngle, dMs, grayCorr(params, imgUse, result));
                        // 20261119 ZJH 误差大的单独打出来
                        if (bVerbose && std::hypot(result.pose->dX - dTrueCol, result.pose->dY - dTrueRow) > 0.5) {
                            qInfo().noquote()
                                << QStringLiteral("[%1] %2 第 %3 次%4：真值 (%5, %6) %7°，找到 (%8, %9) %10° 分数 %11")
                                       .arg(strName, QFileInfo(strFile).fileName())
                                       .arg(k + 1)
                                       .arg(nPass == 0 ? QString() : QStringLiteral("（噪声）"))
                                       .arg(dTrueCol, 0, 'f', 2)
                                       .arg(dTrueRow, 0, 'f', 2)
                                       .arg(dTrueAngle, 0, 'f', 2)
                                       .arg(result.pose->dX, 0, 'f', 2)
                                       .arg(result.pose->dY, 0, 'f', 2)
                                       .arg(result.pose->dAngleDeg, 0, 'f', 2)
                                       .arg(result.listItems.value(0).dValue, 0, 'f', 3);
                        }
                    }
                }
            }
            if (bTuned) {
                qInfo().noquote() << QStringLiteral("[%1] 只用原模板每张 %2 ms")
                                         .arg(strName)
                                         .arg(dPlainMs / listFiles.size(), 0, 'f', 0);
            }
            // 20261120 ZJH 这一组的核对裁图拼成一张（文件名用组的序号，免得中文路径编码出问题）
            if (!strDumpDir.isEmpty() && hoTiles.CountObj() > 0) {
                static int s_nDumpNo = 0;
                const QString strOut =
                    QDir(strDumpDir).filePath(QStringLiteral("set%1.png").arg(++s_nDumpNo, 2, 10, QLatin1Char('0')));
                hoTiles.TileImages(std::min<Hlong>(12, hoTiles.CountObj()), "horizontal")
                    .WriteImage("png", 0, strOut.toLocal8Bit().constData());
                qInfo().noquote() << QStringLiteral("[%1] 核对裁图 %2").arg(strName, strOut);
            }
            qInfo().noquote() << QStringLiteral("[%1] 全图找到 %2/%3 张，每张 %4 ms")
                                     .arg(strName)
                                     .arg(nWholeFound)
                                     .arg(listFiles.size())
                                     .arg(listFiles.isEmpty() ? 0 : dWholeMs / listFiles.size(), 0, 'f', 0);
            // 20261121 ZJH 配置最外层写了 "maxMs"：哪一组最慢的一张超了就算不过
            const double dMaxMs = cfg["maxMs"].toDouble(0);
            qInfo().noquote() << QStringLiteral("[%1] 最慢一张 %2 ms（%3）%4")
                                     .arg(strName)
                                     .arg(nSlowestMs)
                                     .arg(strSlowest, dMaxMs > 0 && nSlowestMs > dMaxMs
                                                          ? QStringLiteral("，超过 %1 ms").arg(dMaxMs)
                                                          : QString());
            bAllPass = bAllPass && !(dMaxMs > 0 && nSlowestMs > dMaxMs);
            if (!arrExpect.isEmpty()) {
                qInfo().noquote() << QStringLiteral("[%1] 个数全对 %2/%3 张%4")
                                         .arg(strName)
                                         .arg(nCountRight)
                                         .arg(arrExpect.size())
                                         .arg(listCountBad.isEmpty() ? QString()
                                                                     : QStringLiteral("；不对的：") +
                                                                           listCountBad.join(QStringLiteral("、")));
                bAllPass = bAllPass && listCountBad.isEmpty();
            }
            qInfo().noquote() << QStringLiteral("[%1] 干净：%2").arg(strName, clean.text());
            qInfo().noquote() << QStringLiteral("[%1] 噪声 σ=%2：%3").arg(strName).arg(dNoise).arg(noisy.text());
            qInfo().noquote() << QStringLiteral("[%1] 对比（关掉灰度精修）干净：%2").arg(strName, cleanRaw.text());
            qInfo().noquote() << QStringLiteral("[%1] 对比（关掉灰度精修）噪声 σ=%2：%3")
                                     .arg(strName)
                                     .arg(dNoise)
                                     .arg(noisyRaw.text());
            // 20261119 ZJH 配了上限就判
            if (set.contains("maxRmsPx") && !(clean.rms() <= set["maxRmsPx"].toDouble())) {
                bAllPass = false;
                qWarning().noquote() << QStringLiteral("[%1] 干净图位置 rms %2 超过上限 %3")
                                            .arg(strName)
                                            .arg(clean.rms())
                                            .arg(set["maxRmsPx"].toDouble());
            }
            // 20261119 ZJH 缺省要求每次都找到；配置里 requireAllFound 为 false 的组只报不判（比如图里有个别异常件）
            bAllPass = bAllPass && (clean.nMissed == 0 || !set["requireAllFound"].toBool(true));
        }
        QVERIFY(bAllPass);
    }
};

QTEST_GUILESS_MAIN(TstShapeReal)
#include "tst_shape_real.moc"
