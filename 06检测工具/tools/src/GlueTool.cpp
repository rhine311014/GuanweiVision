// 20261126 ZJH 点胶检测实现
#include "GlueTool.h"

#include <QLineF>
#include <algorithm>
#include <cmath>
#include <numbers>

#include "HalconGuard.h"
#include "HalconSupport.h"
#include "gw/core/GluePath.h"

namespace gw {

using namespace HalconCpp;

namespace {

constexpr double s_dRadToDeg = 180.0 / std::numbers::pi;  // 20261126 ZJH 弧度转度

// 20261126 ZJH 一个数字参数
ParamDecl numberDecl(const QString& strKey, const QString& strLabel, const QString& strTip, const QString& strUnit,
                     double dDef, double dMin, double dMax, bool bInteger = false, bool bAdvanced = false) {
    ParamDecl decl;
    decl.strKey = strKey;
    decl.strLabel = strLabel;
    decl.strTip = strTip;
    decl.strUnit = strUnit;
    decl.eKind = bInteger ? ParamKind::Integer : ParamKind::Number;
    decl.def = JsonNode::number(dDef);
    decl.dMin = dMin;
    decl.dMax = dMax;
    decl.bAdvanced = bAdvanced;
    return decl;
}

// 20261126 ZJH 一把卡尺上取的胶的两条边
struct GlueEdges {
    bool bOk = false;   // 20261126 ZJH 量到了
    double dPosA = 0;   // 20261126 ZJH 前一条边（从卡尺起点量）
    double dPosB = 0;   // 20261126 ZJH 后一条边
    QPointF ptA, ptB;   // 20261126 ZJH 两条边的图上位置
    double dScore = 0;  // 20261126 ZJH 两条边里弱的那条的强度
};

// 20261126 ZJH 在一把卡尺的边里取胶：亮胶 = 先由暗变亮、紧接着的下一条由亮变暗；暗胶反过来。
// 每条起始边配它后面第一条反向的边，取两条里弱的那条最强的一对；一样强取中点离卡尺中心近的
GlueEdges pickGlue(const CaliperScan& scan, bool bLight, double dHalfLen) {
    GlueEdges best;
    for (int i = 0; i < scan.listEdges.size(); ++i) {
        const EdgePoint& edgeA = scan.listEdges[i];
        // 20261126 ZJH 起始边方向要对
        if ((edgeA.dAmp > 0) != bLight) {
            continue;
        }
        for (int j = i + 1; j < scan.listEdges.size(); ++j) {
            const EdgePoint& edgeB = scan.listEdges[j];
            if ((edgeB.dAmp > 0) == bLight) {
                continue;  // 20261126 ZJH 同向的边（胶上的花纹）跳过
            }
            const double dScore = std::min(std::abs(edgeA.dAmp), std::abs(edgeB.dAmp));
            const double dCenter = std::abs((edgeA.dPos + edgeB.dPos) / 2 - dHalfLen);
            const double dBestCenter = std::abs((best.dPosA + best.dPosB) / 2 - dHalfLen);
            if (!best.bOk || dScore > best.dScore + 1e-6 ||
                (std::abs(dScore - best.dScore) <= 1e-6 && dCenter < dBestCenter)) {
                best = {true, edgeA.dPos, edgeB.dPos, QPointF(edgeA.dX, edgeA.dY), QPointF(edgeB.dX, edgeB.dY), dScore};
            }
            break;  // 20261126 ZJH 只配后面第一条反向的边
        }
    }
    return best;  // 20261126 ZJH 没配上时 bOk 为假
}

// 20261126 ZJH 一个红叉（断胶处）
void addRedCross(QList<Graphic>& listGraphics, const QPointF& pt, double dArm) {
    for (const QPointF& ptDir : {QPointF(1, 1), QPointF(1, -1)}) {
        Graphic line;
        line.eKind = Graphic::Kind::Line;
        line.pt1 = pt - ptDir * dArm;
        line.pt2 = pt + ptDir * dArm;
        line.bOk = false;
        listGraphics.append(line);
    }
}

}  // namespace

// 20261126 ZJH 参数声明
QList<ParamDecl> GlueTool::params() const {
    QList<ParamDecl> listDecls = gluePathParamDecls();
    ParamDecl polarity;
    polarity.strKey = QStringLiteral("polarity");
    polarity.strLabel = QStringLiteral("胶比底亮还是暗");
    polarity.strTip = QStringLiteral("胶比底色亮还是暗；自动：每把卡尺上亮胶、暗胶都试，取边强的那种");
    polarity.eKind = ParamKind::Choice;
    polarity.def = JsonNode::string(QStringLiteral("auto"));
    polarity.listOptions = {QStringLiteral("auto"), QStringLiteral("light"), QStringLiteral("dark")};
    polarity.listOptionLabels = {QStringLiteral("自动"), QStringLiteral("亮"), QStringLiteral("暗")};
    ParamDecl box;  // 20261126 ZJH 沿胶自动描的框（图像坐标，〔沿胶自动描〕时在图上拖）
    box.strKey = QStringLiteral("traceBox");
    box.strLabel = QStringLiteral("自动描的框");
    box.strTip = QStringLiteral("〔沿胶自动描〕时在图上框的那一块");
    box.eKind = ParamKind::Geometry;
    box.def = JsonNode::object();
    listDecls << polarity
              << numberDecl(QStringLiteral("glueWidth"), QStringLiteral("胶宽大约"),
                            QStringLiteral("胶大约多宽；卡尺长度按它的 3 倍（自动描时按描到的胶填）"),
                            QStringLiteral("px"), 20, 1, 2000)
              << numberDecl(QStringLiteral("spacing"), QStringLiteral("卡尺间距"),
                            QStringLiteral("沿胶路每隔多远放一把卡尺"), QStringLiteral("px"), 20, 2, 2000)
              << numberDecl(QStringLiteral("gapCount"), QStringLiteral("连续几把没量到算断胶"),
                            QStringLiteral("连着这么多把卡尺都没量到胶，算一处断胶"), QString(), 1, 1, 100, true)
              << numberDecl(QStringLiteral("widthLo"), QStringLiteral("胶宽下限"),
                            QStringLiteral("每把卡尺量的胶宽比它窄，那一段画红、算一处超限；0 = 不管"),
                            QStringLiteral("px"), 0, 0, 2000)
              << numberDecl(QStringLiteral("widthHi"), QStringLiteral("胶宽上限"),
                            QStringLiteral("每把卡尺量的胶宽比它宽（溢胶），那一段画红、算一处超限；0 = 不管"),
                            QStringLiteral("px"), 0, 0, 2000)
              << numberDecl(QStringLiteral("caliperLen"), QStringLiteral("卡尺长度"),
                            QStringLiteral("横着胶的量程；0 = 胶宽大约的 3 倍"), QStringLiteral("px"), 0, 0, 5000,
                            false, true)
              << numberDecl(QStringLiteral("caliperWidth"), QStringLiteral("卡尺宽度"),
                            QStringLiteral("每把卡尺顺着胶有多宽，越宽越抗噪"), QStringLiteral("px"), 6, 1, 200, false,
                            true)
              << numberDecl(QStringLiteral("threshold"), QStringLiteral("边强度"),
                            QStringLiteral("灰度变化小于它的不算胶的边"), QString(), 20, 1, 255, false, true)
              << numberDecl(QStringLiteral("sigma"), QStringLiteral("平滑"),
                            QStringLiteral("找边前的平滑程度，噪声大时加大"), QStringLiteral("px"), 1, 0.4, 25, false,
                            true)
              << box;
    return listDecls;
}

// 20261126 ZJH 输出项
QList<ItemDecl> GlueTool::items() const {
    return {{QStringLiteral("minWidth"), QStringLiteral("最小胶宽"), QStringLiteral("px")},
            {QStringLiteral("maxWidth"), QStringLiteral("最大胶宽"), QStringLiteral("px")},
            {QStringLiteral("breakCount"), QStringLiteral("断胶处数"), QString()},
            {QStringLiteral("maxOffset"), QStringLiteral("最大偏位"), QStringLiteral("px")},
            {QStringLiteral("meanWidth"), QStringLiteral("平均胶宽"), QStringLiteral("px")},
            {QStringLiteral("maxBreak"), QStringLiteral("最长断胶长度"), QStringLiteral("px")},
            {QStringLiteral("overCount"), QStringLiteral("胶宽超限处数"), QString()},
            {QStringLiteral("measured"), QStringLiteral("量到的卡尺数"), QString()}};
}

// 20261126 ZJH 跟随：胶路锚点
FrameKeys GlueTool::frameKeys() const {
    return gluePathFrameKeys();
}

// 20261126 ZJH 按钮
QList<ToolAction> GlueTool::actions() const {
    return {{QStringLiteral("autotrace"), QStringLiteral("沿胶自动描"),
             QStringLiteral("在钉住的好件图上框住整条胶（按下后在图上拖框），按灰度分出胶、取中线当胶路，"
                            "胶宽也按描到的填；可撤销")}};
}

// 20261126 ZJH 沿胶自动描：框里按灰度分出胶（亮胶、暗胶取面积小的那一类，胶是细长条），取中线
ToolResult GlueTool::doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                              const QList<QList<ToolRun>>&) {
    // 20261126 ZJH 不认识的按钮
    if (strKey != QStringLiteral("autotrace")) {
        return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("没有“%1”这个按钮").arg(strKey));
    }
    return guardedHalcon([&]() -> ToolResult {
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult result;
        if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
            return result;
        }
        const JsonNode* pBox = params.value(QStringLiteral("traceBox"));
        const auto num = [&](const char* pKey) {
            const JsonNode* pNode = pBox ? pBox->find(QLatin1String(pKey)) : nullptr;
            return pNode ? pNode->toNumber() : 0.0;
        };
        const double dX = num("x"), dY = num("y"), dW = num("w"), dH = num("h");  // 20261126 ZJH 框（中心、宽高）
        // 20261126 ZJH 还没框
        if (dW < 8 || dH < 8) {
            return ToolResult::failure(tool_status::s_nCalcFailed,
                                       QStringLiteral("先按〔沿胶自动描〕在图上框住整条胶"));
        }
        HRegion hoBox;
        hoBox.GenRectangle1(std::max(0.0, dY - dH / 2), std::max(0.0, dX - dW / 2),
                            std::min(nHeight - 1.0, dY + dH / 2), std::min(nWidth - 1.0, dX + dW / 2));
        const HImage hoReduced = hoImage.ReduceDomain(hoBox);
        const QString strPolarity = params.text(QStringLiteral("polarity"), QStringLiteral("auto"));
        // 20261126 ZJH 按亮或暗分出一类，取最大的一块
        const auto split = [&](bool bLight, double& dAreaOut) {
            Hlong nThreshold = 0;
            HRegion hoGlue = hoReduced.BinaryThreshold("max_separability", bLight ? "light" : "dark", &nThreshold)
                                 .Connection()
                                 .SelectShapeStd("max_area", 70);
            HTuple htR, htC;
            const HTuple htArea = hoGlue.AreaCenter(&htR, &htC);
            dAreaOut = htArea.Length() > 0 ? htArea[0].D() : 0.0;
            return hoGlue;
        };
        double dAreaLight = 0, dAreaDark = 0;
        HRegion hoGlue;
        if (strPolarity == QStringLiteral("light")) {
            hoGlue = split(true, dAreaLight);
        } else if (strPolarity == QStringLiteral("dark")) {
            hoGlue = split(false, dAreaDark);
        } else {
            // 20261126 ZJH 自动：胶是框里细长的那一条，取两类里面积小的
            const HRegion hoLight = split(true, dAreaLight);
            const HRegion hoDark = split(false, dAreaDark);
            hoGlue = (dAreaLight > 0 && (dAreaDark <= 0 || dAreaLight <= dAreaDark)) ? hoLight : hoDark;
        }
        HTuple htR, htC;
        const HTuple htGlueArea = hoGlue.AreaCenter(&htR, &htC);
        // 20261126 ZJH 没分出胶
        if (htGlueArea.Length() == 0 || htGlueArea[0].D() < 20) {
            return ToolResult::failure(tool_status::s_nNotFound, QStringLiteral("框里没分出胶，框住整条胶再试"));
        }
        // 20261126 ZJH 中线：骨架转轮廓，取最长的一条
        const HXLDCont hoSkeleton = hoGlue.Skeleton().GenContoursSkeletonXld(5, "filter");
        const HTuple htLengths = hoSkeleton.LengthXld();
        if (htLengths.Length() == 0) {
            return ToolResult::failure(tool_status::s_nNotFound, QStringLiteral("胶太短，取不出中线"));
        }
        Hlong nLongest = 0;
        for (Hlong i = 1; i < htLengths.Length(); ++i) {
            nLongest = htLengths[i].D() > htLengths[nLongest].D() ? i : nLongest;
        }
        const HXLDCont hoLine = hoSkeleton.SelectObj(nLongest + 1);
        const double dLength = htLengths[nLongest].D();
        // 20261126 ZJH 中线化简成折线（偏离不到 1 像素的点去掉）
        HTuple htRows, htCols, htLen, htPhi;
        hoLine.GenPolygonsXld("ramer", 1.0).GetPolygonXld(&htRows, &htCols, &htLen, &htPhi);
        QList<GlueNode> listNodes;
        for (Hlong i = 0; i < htRows.Length(); ++i) {
            listNodes.append({QPointF(htCols[i].D(), htRows[i].D()), false});
        }
        // 20261126 ZJH 胶宽大约 = 面积 / 中线长
        const double dGlueWidth = std::max(1.0, htGlueArea[0].D() / std::max(1.0, dLength));
        // 20261126 ZJH 首尾离得近（不到 2 个胶宽）：是一圈
        const bool bClosed = listNodes.size() > 3 && QLineF(listNodes.first().pt, listNodes.last().pt).length() <
                                                         2 * dGlueWidth + params.number(QStringLiteral("spacing"), 20);
        if (bClosed && QLineF(listNodes.first().pt, listNodes.last().pt).length() < 1) {
            listNodes.removeLast();  // 20261126 ZJH 首尾重合的点只留一个
        }
        if (listNodes.size() < 2) {
            return ToolResult::failure(tool_status::s_nNotFound, QStringLiteral("胶太短，取不出中线"));
        }
        for (const JsonMember& member : gluePathParams(listNodes, framePose(ctx, params))) {
            params.set(member.first, member.second);
        }
        params.set(QStringLiteral("closed"), JsonNode::boolean(bClosed));
        params.set(QStringLiteral("glueWidth"), JsonNode::number(std::round(dGlueWidth * 10) / 10));
        return run(ctx, params);  // 20261126 ZJH 按描出来的胶路量一次给人看
    });
}

// 20261126 ZJH 运行
ToolResult GlueTool::run(const ToolContext& ctx, const ParamSet& params) {
    return guardedHalcon([&]() -> ToolResult {
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult result;
        if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
            return result;
        }
        if (const QString strBad = badChoice(params, this->params()); !strBad.isEmpty()) {
            return ToolResult::failure(tool_status::s_nCalcFailed, strBad);
        }
        PlacedGluePath path;
        QString strErr;
        // 20261126 ZJH 胶路还没示教
        if (!placeGluePath(params, framePose(ctx, params), path, strErr)) {
            return ToolResult::failure(tool_status::s_nNotTrained, strErr);
        }
        const double dSpacing = params.number(QStringLiteral("spacing"), 20);
        const double dGlueWidth = params.number(QStringLiteral("glueWidth"), 20);
        const double dCaliperLen = params.number(QStringLiteral("caliperLen"), 0) > 0
                                       ? params.number(QStringLiteral("caliperLen"))
                                       : 3 * dGlueWidth;
        const double dHalfLen = dCaliperLen / 2;
        const double dHalfWidth = params.number(QStringLiteral("caliperWidth"), 6) / 2;
        const double dSigma = params.number(QStringLiteral("sigma"), 1);
        const double dThreshold = params.number(QStringLiteral("threshold"), 20);
        if (const QString strSigma = badSigma(dSigma, dHalfLen); !strSigma.isEmpty()) {
            return ToolResult::failure(tool_status::s_nCalcFailed, strSigma);
        }
        const QString strPolarity = params.text(QStringLiteral("polarity"), QStringLiteral("auto"));
        const double dWidthLo = params.number(QStringLiteral("widthLo"), 0);
        const double dWidthHi = params.number(QStringLiteral("widthHi"), 0);
        const QList<PathSample> listSamples = samplePath(path.dense(), dSpacing, path.bClosed);
        if (listSamples.isEmpty()) {
            return ToolResult::failure(tool_status::s_nCalcFailed,
                                       QStringLiteral("胶路比卡尺间距还短，放不下卡尺：把间距调小"));
        }
        // 20261126 ZJH 每把卡尺量到的
        struct Measured {
            bool bOk = false;
            bool bOutside = false;
            double dWidth = 0;
            double dOffset = 0;  // 20261126 ZJH 胶中心离胶路（带正负）
            QPointF ptA, ptB;
            bool bInLimits = true;
        };
        QList<Measured> listMeasured;
        int nOutside = 0;
        for (const PathSample& sample : listSamples) {
            // 20261126 ZJH 整拍到点了
            if (ctx.deadline.expired()) {
                return ToolResult::failure(tool_status::s_nTimeout, QStringLiteral("整拍超时"));
            }
            // 20261126 ZJH 卡尺横着胶：方向是切线转 90°（法向）
            const QPointF ptN(-sample.ptTangent.y(), sample.ptTangent.x());
            const double dAngle = std::atan2(-ptN.y(), ptN.x()) * s_dRadToDeg;
            CaliperScan scan;
            Measured one;
            if (!scanCaliper(hoImage, nWidth, nHeight, sample.pt.x(), sample.pt.y(), dAngle, dHalfLen, dHalfWidth,
                             dSigma, dThreshold, scan)) {
                one.bOutside = true;
                ++nOutside;
                listMeasured.append(one);
                continue;
            }
            GlueEdges edges;
            if (strPolarity == QStringLiteral("light") || strPolarity == QStringLiteral("dark")) {
                edges = pickGlue(scan, strPolarity == QStringLiteral("light"), dHalfLen);
            } else {
                // 20261126 ZJH 自动：亮胶、暗胶都试，取边强的
                const GlueEdges light = pickGlue(scan, true, dHalfLen);
                const GlueEdges dark = pickGlue(scan, false, dHalfLen);
                edges = (light.bOk && (!dark.bOk || light.dScore >= dark.dScore)) ? light : dark;
            }
            if (edges.bOk) {
                one.bOk = true;
                one.dWidth = edges.dPosB - edges.dPosA;
                one.dOffset = (edges.dPosA + edges.dPosB) / 2 - dHalfLen;
                one.ptA = edges.ptA;
                one.ptB = edges.ptB;
                one.bInLimits = !(dWidthLo > 0 && one.dWidth < dWidthLo) && !(dWidthHi > 0 && one.dWidth > dWidthHi);
            }
            listMeasured.append(one);
        }
        // 20261126 ZJH 整条胶路都在图外
        if (nOutside == listSamples.size()) {
            return ToolResult::failure(tool_status::s_nOutOfImage, QStringLiteral("胶路跑到图外面了"));
        }
        // 20261126 ZJH 胶宽、偏位
        double dMin = 1e18, dMax = -1e18, dSum = 0, dMaxOffset = 0;
        int nMeasured = 0, nOver = 0;
        for (const Measured& one : listMeasured) {
            if (!one.bOk) {
                continue;
            }
            ++nMeasured;
            dMin = std::min(dMin, one.dWidth);
            dMax = std::max(dMax, one.dWidth);
            dSum += one.dWidth;
            dMaxOffset = std::max(dMaxOffset, std::abs(one.dOffset));
            nOver += one.bInLimits ? 0 : 1;
        }
        // 20261126 ZJH 断胶：连着 gapCount 把以上没量到算一处（出图的那几把不算断胶，也不算量到）；
        // 闭合时首尾两段连起来算
        const int nGap = std::max(1, static_cast<int>(params.number(QStringLiteral("gapCount"), 1)));
        QList<QPair<int, int>> listRuns;  // 20261126 ZJH 没量到的一段：起点序号、几把
        const int nTotal = static_cast<int>(listMeasured.size());
        for (int i = 0; i < nTotal;) {
            if (listMeasured[i].bOk || listMeasured[i].bOutside) {
                ++i;
                continue;
            }
            int j = i;
            while (j < nTotal && !listMeasured[j].bOk && !listMeasured[j].bOutside) {
                ++j;
            }
            listRuns.append({i, j - i});
            i = j;
        }
        if (path.bClosed && listRuns.size() > 1 && listRuns.first().first == 0 &&
            listRuns.last().first + listRuns.last().second == nTotal) {
            listRuns.first().second += listRuns.last().second;  // 20261126 ZJH 闭合：首尾两段是同一处
            listRuns.first().first = listRuns.last().first;
            listRuns.removeLast();
        }
        int nBreaks = 0;
        double dMaxBreak = 0;
        // 20261126 ZJH 实际间距：闭合时整圈均分，不一定等于「卡尺间距」（评审改）
        const double dStep = listSamples.size() > 1 ? listSamples[1].dS - listSamples[0].dS : dSpacing;
        for (const auto& run : listRuns) {
            if (run.second >= nGap) {
                ++nBreaks;
                dMaxBreak = std::max(dMaxBreak, run.second * dStep);
                // 20261126 ZJH 断胶处每把卡尺的位置画红叉
                for (int k = 0; k < run.second; ++k) {
                    addRedCross(result.listGraphics, listSamples[(run.first + k) % nTotal].pt, 6);
                }
            }
        }
        const bool bAny = nMeasured > 0;
        result.listItems = {
            {QStringLiteral("minWidth"), bAny ? dMin : 0.0, bAny, QStringLiteral("最小胶宽"), QStringLiteral("px")},
            {QStringLiteral("maxWidth"), bAny ? dMax : 0.0, bAny, QStringLiteral("最大胶宽"), QStringLiteral("px")},
            {QStringLiteral("breakCount"), static_cast<double>(nBreaks), true, QStringLiteral("断胶处数"), QString()},
            {QStringLiteral("maxOffset"), dMaxOffset, bAny, QStringLiteral("最大偏位"), QStringLiteral("px")},
            {QStringLiteral("meanWidth"), bAny ? dSum / nMeasured : 0.0, bAny, QStringLiteral("平均胶宽"),
             QStringLiteral("px"), false},
            {QStringLiteral("maxBreak"), dMaxBreak, true, QStringLiteral("最长断胶长度"), QStringLiteral("px"), false},
            {QStringLiteral("overCount"), static_cast<double>(nOver), true, QStringLiteral("胶宽超限处数"), QString(),
             false},
            {QStringLiteral("measured"), static_cast<double>(nMeasured), true, QStringLiteral("量到的卡尺数"),
             QString(), false},
        };
        // 20261126 ZJH 图上：胶两边的边点连线，相邻两把都量到时连；有一把超限这一段画红
        for (int i = 0; i < nTotal; ++i) {
            const int nNext = i + 1 < nTotal ? i + 1 : (path.bClosed ? 0 : -1);
            if (nNext < 0 || nNext == i || !listMeasured[i].bOk || !listMeasured[nNext].bOk) {
                continue;
            }
            const bool bOk = listMeasured[i].bInLimits && listMeasured[nNext].bInLimits;
            for (const auto& [ptFrom, ptTo] : {std::pair{listMeasured[i].ptA, listMeasured[nNext].ptA},
                                               std::pair{listMeasured[i].ptB, listMeasured[nNext].ptB}}) {
                Graphic line;
                line.eKind = Graphic::Kind::Line;
                line.pt1 = ptFrom;
                line.pt2 = ptTo;
                line.bOk = bOk;
                result.listGraphics.append(line);
            }
        }
        // 20261126 ZJH 只有一把量到、连不成线：画它两个边点
        for (int i = 0; i < nTotal && nMeasured == 1; ++i) {
            if (listMeasured[i].bOk) {
                for (const QPointF& pt : {listMeasured[i].ptA, listMeasured[i].ptB}) {
                    Graphic mark;
                    mark.eKind = Graphic::Kind::Cross;
                    mark.pt1 = pt;
                    mark.dRadius = 3;
                    mark.bOk = listMeasured[i].bInLimits;
                    result.listGraphics.append(mark);
                }
            }
        }
        return result;  // 20261126 ZJH 成功（断胶、超限由判定判）
    });
}

}  // namespace gw
