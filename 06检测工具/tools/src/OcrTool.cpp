// 20261126 ZJH 字符识别实现：HALCON 自带字库和自己训的字库都走“找字”文本模型（自动分行、分字、认字），
// Deep OCR 走深度学习 OCR 模型（找词再认，缺省用它：不用训）。20261128 ZJH 圆环区域先展开成一条再读：
// 在一圈里最空的地方下刀（字串不被切开），按字头朝向展开成字头在上、从左往右读，字框按极坐标画回原图。自己训的样本存成 HALCON 训练文件（.trf），字库存成 MLP 分类器（.omc），
// 都放进品种的模板文件里，训练时才在临时目录里落一下盘
#include "OcrTool.h"

#include <halconcpp/HalconCpp.h>

#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

#include "HalconGuard.h"
#include "HalconSupport.h"
#include "RegionSupport.h"
#include "gw/core/Log.h"
#include "gw/core/Region.h"

namespace gw {

using namespace HalconCpp;

namespace {

const QString s_strSamplesExt = QStringLiteral("trf");  // 20261126 ZJH 自己训的样本（HALCON 训练文件）
const QString s_strFontExt = QStringLiteral("omc");     // 20261126 ZJH 自己训的字库（MLP 分类器）

// 20261126 ZJH 认字器：参数里存的键、界面名、HALCON 自带字库的前缀（Deep OCR、自己训的为空）
struct ReaderKind {
    QString strKey;
    QString strLabel;
    QString strFont;
};
const QList<ReaderKind>& readerKinds() {
    static const QList<ReaderKind> s_listKinds{
        {QStringLiteral("deep"), QStringLiteral("Deep OCR（深度学习，不用训）"), QString()},
        {QStringLiteral("industrial"), QStringLiteral("工业印字字库"), QStringLiteral("Industrial")},
        {QStringLiteral("dotprint"), QStringLiteral("点阵喷码字库"), QStringLiteral("DotPrint")},
        {QStringLiteral("document"), QStringLiteral("文档印刷字库"), QStringLiteral("Document")},
        {QStringLiteral("custom"), QStringLiteral("自己训的字库"), QString()},
    };
    return s_listKinds;
}

// 20261126 ZJH 字符集：参数里存的键、界面名、字库文件名里的那一段
const QList<std::pair<QString, QString>>& charsets() {
    static const QList<std::pair<QString, QString>> s_listSets{
        {QStringLiteral("0-9A-Z"), QStringLiteral("数字和大写字母")},
        {QStringLiteral("0-9"), QStringLiteral("只有数字")},
        {QStringLiteral("A-Z+"), QStringLiteral("大写字母和符号")},
        {QStringLiteral("all"), QStringLiteral("全部（含小写和符号）")},
    };
    return s_listSets;
}

// 20261126 ZJH HALCON 自带字库文件名，例如 Industrial_0-9A-Z_NoRej.omc（不带拒识类：每个字都给一个结果）
QString builtinFont(const QString& strFont, const QString& strCharset) {
    return strCharset == QStringLiteral("all") ? QStringLiteral("%1_NoRej.omc").arg(strFont)
                                               : QStringLiteral("%1_%2_NoRej.omc").arg(strFont, strCharset);
}

// 20261126 ZJH 认出的一个字
struct ReadChar {
    QString strText;             // 20261126 ZJH 认出的字（Deep OCR 是一个词）
    double dConfidence = 0;      // 20261126 ZJH 置信度 0 ~ 1（Deep OCR 的词取最没把握的那个字）
    double dConfSum = 0;         // 20261128 ZJH 各个字置信度加起来（挑字头朝向时算平均用）
    int nConfCount = 0;          // 20261128 ZJH 加了几个字
    QList<QPointF> listOutline;  // 20261126 ZJH 框（原图坐标，首尾相接）
    int nLine = 0;               // 20261126 ZJH 第几行（从 0 起）
    bool bMark = false;          // 20261128 ZJH 不算字（件上的标记被硬认成字）：画黄框给人看，不拼进读到的内容
};

// 20261128 ZJH 一组认出的字的平均置信度（按字数算）；一个都没有时 0
double meanConfidence(const QList<ReadChar>& listChars) {
    double dSum = 0;
    int nCount = 0;
    for (const ReadChar& ch : listChars) {
        dSum += ch.dConfSum;
        nCount += ch.nConfCount;
    }
    return nCount > 0 ? dSum / nCount : 0.0;
}

// 20261126 ZJH 工作图：区域按方向转正、裁好的小图（区域外、掩模涂掉的不在定义域里）和回原图的变换。
// 20261128 ZJH 圆环是展开成的一条（极坐标）：每一列一个角度、每一行一个半径
struct WorkImage {
    HImage hoImage;
    HHomMat2D hoBack;          // 20261126 ZJH 矩形、圆：工作图 -> 原图
    bool bPolar = false;       // 20261128 ZJH 圆环展开的
    double dCenterRow = 0;     // 20261128 ZJH 圆心
    double dCenterCol = 0;     // 20261128 ZJH 圆心
    double dAngle0 = 0;        // 20261128 ZJH 第 0 列的角度（弧度，逆时针为正）
    double dAnglePerCol = 0;   // 20261128 ZJH 往右一列角度变多少（字头朝外时为负：顺时针读）
    double dRadius0 = 0;       // 20261128 ZJH 第 0 行的半径
    double dRadiusPerRow = 0;  // 20261128 ZJH 往下一行半径变多少（字头朝外时为负：字头在上）
};

// 20261128 ZJH 区域的“带宽”：字一般占它的一半上下。矩形取短边，圆环取内外半径之差，圆取直径
double bandOf(const PlacedRegion& region) {
    return region.eKind == RegionKind::Rect   ? std::min(region.dW, region.dH)
           : region.eKind == RegionKind::Ring ? region.dROut - region.dRIn
                                              : 2 * region.dROut;
}

// 20261128 ZJH 矩形、圆：转正、裁成工作图。矩形按区域方向转正（宽 × 高）；圆不转，裁外接方框。
// 参数: dZoom - 放大倍数（字小时放大了再给 Deep OCR，1 = 原样）
WorkImage straightWork(const HImage& hoImage, const PlacedRegion& region, const HRegion& hoRegion, double dZoom) {
    const bool bRect = region.eKind == RegionKind::Rect;
    const double dPhi = bRect ? region.dAngleDeg * std::numbers::pi / 180.0 : 0.0;
    const double dW = (bRect ? region.dW : 2 * region.dROut) * dZoom;
    const double dH = (bRect ? region.dH : 2 * region.dROut) * dZoom;
    const Hlong nW = std::max<Hlong>(1, static_cast<Hlong>(std::ceil(dW)));
    const Hlong nH = std::max<Hlong>(1, static_cast<Hlong>(std::ceil(dH)));
    const double dRow = region.ptCenter.y(), dCol = region.ptCenter.x();
    // 20261126 ZJH 原图 -> 工作图：绕区域中心转回 0°，按倍数放大，再把中心挪到工作图中心
    HHomMat2D hoHom;
    hoHom.HomMat2dIdentity();
    hoHom = hoHom.HomMat2dRotate(-dPhi, dRow, dCol);
    hoHom = hoHom.HomMat2dScale(dZoom, dZoom, dRow, dCol);
    hoHom = hoHom.HomMat2dTranslate(nH / 2.0 - dRow, nW / 2.0 - dCol);
    WorkImage work;
    const HImage hoWork = hoImage.AffineTransImageSize(hoHom, "constant", nW, nH);
    work.hoImage = hoWork.ReduceDomain(hoRegion.AffineTransRegion(hoHom, "nearest_neighbor"));
    work.hoBack = hoHom.HomMat2dInvert();
    return work;  // 20261126 ZJH 工作图好了
}

// 20261128 ZJH 圆环从哪儿下刀展开：整圈先粗展开一条，按列量边缘强弱，在最空的那一段中间下刀，
// 字串就不会被切成两截（字串比圆环一圈短就行）。返回下刀处的角度（弧度，逆时针为正）
double ringCutAngle(const HImage& hoImage, const PlacedRegion& region) {
    const double dRow = region.ptCenter.y(), dCol = region.ptCenter.x();  // 20261128 ZJH 圆心
    const double dStart = region.dAngleDeg * std::numbers::pi / 180.0;    // 20261128 ZJH 从区域方向起转一圈
    const double dBand = region.dROut - region.dRIn;                      // 20261128 ZJH 带宽（内外半径差）
    // 20261128 ZJH 粗展开的列数按中间那圈周长（一列约一像素），行数按带宽
    const Hlong nW =
        std::max<Hlong>(64, static_cast<Hlong>(std::ceil(std::numbers::pi * (region.dRIn + region.dROut))));
    const Hlong nH = std::max<Hlong>(4, static_cast<Hlong>(std::ceil(dBand)));
    const HImage hoStrip = hoImage.PolarTransImageExt(dRow, dCol, dStart, dStart + 2 * std::numbers::pi, region.dRIn,
                                                      region.dROut, nW, nH, "bilinear");
    const HImage hoEdge = hoStrip.SobelAmp("sum_abs", 3);  // 20261128 ZJH 边缘强弱：有字的地方强，空的地方弱
    HTuple htCols;                                         // 20261128 ZJH 每一列的平均边缘强度
    const HTuple htRows = hoEdge.GetDomain().GrayProjections(hoEdge, "simple", &htCols);
    // 20261128 ZJH 按长度挑出按列的那一组（长度等于列数的那个）
    const HTuple& htProfile = htCols.Length() == nW ? htCols : htRows;
    const Hlong nCount = htProfile.Length();  // 20261128 ZJH 列数
    // 20261128 ZJH 量不出来（不该发生）：就从区域方向下刀
    if (nCount < 3) {
        return dStart;
    }
    // 20261128 ZJH 首尾相接地滑窗求和，窗口约 1.5 倍带宽（盖过字和字之间的小缝，只剩真正空的地方）
    const Hlong nWin = std::clamp<Hlong>(static_cast<Hlong>(dBand * 1.5), 3, nCount - 1);
    double dSum = 0;  // 20261128 ZJH 当前窗口里的边缘强度和
    // 20261128 ZJH 第一个窗口：第 0 ~ nWin−1 列
    for (Hlong k = 0; k < nWin; ++k) {
        dSum += htProfile[k].D();
    }
    double dBest = dSum;  // 20261128 ZJH 到目前最空的窗口的和
    Hlong nBest = 0;      // 20261128 ZJH 最空的窗口从第几列起
    // 20261128 ZJH 窗口往右挪一列：加进右边新的一列（过了末尾绕回开头），减掉左边出去的一列
    for (Hlong k = 1; k < nCount; ++k) {
        dSum += htProfile[(k + nWin - 1) % nCount].D() - htProfile[k - 1].D();
        // 20261128 ZJH 更空：记下来
        if (dSum < dBest) {
            dBest = dSum;
            nBest = k;
        }
    }
    // 20261128 ZJH 窗口中间下刀；一整圈首尾两列是同一个角度，所以按 nCount − 1 等分
    const double dMidCol = static_cast<double>(nBest) + (nWin - 1) / 2.0;
    return dStart + 2 * std::numbers::pi * dMidCol / static_cast<double>(nCount - 1);
}

// 20261128 ZJH 圆环展开成一条：从下刀处转一整圈。字头朝外的顺时针读、字头在上；朝里的逆时针读、字头也在上。
// 列数按圆环中间那一圈的周长、行数按带宽，再乘放大倍数（不压扁也不拉长字）
WorkImage ringWork(const HImage& hoImage, const PlacedRegion& region, const HRegion& hoRegion, double dCut,
                   double dZoom, bool bOutward) {
    const double dMid = (region.dRIn + region.dROut) / 2;  // 20261128 ZJH 中间那一圈的半径（字大约在这）
    const Hlong nW = std::max<Hlong>(8, static_cast<Hlong>(std::ceil(2 * std::numbers::pi * dMid * dZoom)));
    const Hlong nH = std::max<Hlong>(4, static_cast<Hlong>(std::ceil((region.dROut - region.dRIn) * dZoom)));
    const double dTurn = bOutward ? -2 * std::numbers::pi : 2 * std::numbers::pi;  // 20261128 ZJH 朝外顺时针转一圈
    const double dRadStart = bOutward ? region.dROut : region.dRIn;                // 20261128 ZJH 第 0 行：字头那一边
    const double dRadEnd = bOutward ? region.dRIn : region.dROut;                  // 20261128 ZJH 最后一行：字脚那一边
    // 20261128 ZJH 记下展开时的对应关系（第 0 列 / 行和每列 / 行的步长，首尾都取到，所以除以 N − 1），框画回原图用
    WorkImage work;
    work.bPolar = true;
    work.dCenterRow = region.ptCenter.y();
    work.dCenterCol = region.ptCenter.x();
    work.dAngle0 = dCut;
    work.dAnglePerCol = dTurn / static_cast<double>(nW - 1);
    work.dRadius0 = dRadStart;
    work.dRadiusPerRow = (dRadEnd - dRadStart) / static_cast<double>(nH - 1);
    work.hoImage = hoImage.PolarTransImageExt(work.dCenterRow, work.dCenterCol, dCut, dCut + dTurn, dRadStart, dRadEnd,
                                              nW, nH, "bilinear");
    // 20261128 ZJH 有掩模时涂掉的地方也展开，不看
    if (!region.listMask.isEmpty()) {
        work.hoImage = work.hoImage.ReduceDomain(hoRegion.PolarTransRegion(
            work.dCenterRow, work.dCenterCol, dCut, dCut + dTurn, dRadStart, dRadEnd, nW, nH, "nearest_neighbor"));
    }
    return work;  // 20261128 ZJH 展开好了
}

// 20261126 ZJH 工作图上的点回原图
QPointF backToImage(const WorkImage& work, double dRow, double dCol) {
    // 20261128 ZJH 圆环展开的：列是角度、行是半径
    if (work.bPolar) {
        const double dAngle = work.dAngle0 + dCol * work.dAnglePerCol;
        const double dRadius = work.dRadius0 + dRow * work.dRadiusPerRow;
        return {work.dCenterCol + dRadius * std::cos(dAngle), work.dCenterRow - dRadius * std::sin(dAngle)};
    }
    double dBackCol = 0;
    const double dBackRow = work.hoBack.AffineTransPoint2d(dRow, dCol, &dBackCol);
    return {dBackCol, dBackRow};
}

// 20261128 ZJH 工作图上的一圈角点（行、列，按顺序）回原图，首尾相接。圆环展开的每条边细分成几段，
// 回到原图是贴着圆弧的弯框
QList<QPointF> outlineToImage(const WorkImage& work, const QList<QPointF>& listCorners) {
    QList<QPointF> listOut;
    for (qsizetype k = 0; k < listCorners.size(); ++k) {
        const QPointF& ptA = listCorners[k];
        const QPointF& ptB = listCorners[(k + 1) % listCorners.size()];
        const int nSteps =
            work.bPolar ? std::max(1, static_cast<int>(std::hypot(ptB.x() - ptA.x(), ptB.y() - ptA.y()) / 6)) : 1;
        for (int s = 0; s < nSteps; ++s) {
            const double dT = static_cast<double>(s) / nSteps;
            listOut << backToImage(work, ptA.x() + (ptB.x() - ptA.x()) * dT, ptA.y() + (ptB.y() - ptA.y()) * dT);
        }
    }
    listOut << listOut.front();
    return listOut;
}

// 20261126 ZJH 工作图上一个横平竖直的框（行列上下界）回原图：四个角首尾相接
QList<QPointF> boxToImage(const WorkImage& work, double dRow1, double dCol1, double dRow2, double dCol2) {
    return outlineToImage(work,
                          {QPointF(dRow1, dCol1), QPointF(dRow1, dCol2), QPointF(dRow2, dCol2), QPointF(dRow2, dCol1)});
}

// 20261126 ZJH 文本模型的参数：深浅、点阵、字高（0 = 自动）
void setupTextModel(const HTextModel& hoModel, const ParamSet& params, bool bDots) {
    const QString strPolarity = params.text(QStringLiteral("polarity"), QStringLiteral("both"));
    const char* pszPolarity = strPolarity == QStringLiteral("dark")    ? "dark_on_light"
                              : strPolarity == QStringLiteral("light") ? "light_on_dark"
                                                                       : "both";
    hoModel.SetTextModelParam(HTuple("polarity"), HTuple(pszPolarity));
    hoModel.SetTextModelParam(HTuple("dot_print"), HTuple(bDots ? "true" : "false"));
    hoModel.SetTextModelParam(HTuple("num_classes"), HTuple(1));
    const double dHeight = params.number(QStringLiteral("charHeight"));
    // 20261126 ZJH 给了字高：上下各放 30%
    if (dHeight > 0) {
        hoModel.SetTextModelParam(HTuple("min_char_height").Append("max_char_height"),
                                  HTuple(std::max(1.0, dHeight * 0.7)).Append(dHeight * 1.3));
    }
}

// 20261126 ZJH 用文本模型找字：按行，每个字一个框（工作图坐标回原图）
// 参数: hoChars - 分出来的字（工作图坐标，训练加样本时用）
void findText(const HTextModel& hoModel, const WorkImage& work, QList<ReadChar>& listOut, HRegion* pChars = nullptr) {
    const HTextResult hoResult = work.hoImage.FindText(hoModel);
    const HTuple htClasses = hoResult.GetTextResult(HTuple("class"));
    const HTuple htConfidence = hoResult.GetTextResult(HTuple("confidence"));
    const Hlong nLines = hoResult.GetTextResult(HTuple("num_lines"))[0].L();
    const HRegion hoChars(hoResult.GetTextObject("all_lines"));
    if (pChars) {
        *pChars = hoChars;
    }
    // 20261126 ZJH 每行几个字：分好的字按行连着排
    QList<int> listLineOf;
    for (Hlong nLine = 0; nLine < nLines; ++nLine) {
        const Hlong nCount = hoResult.GetTextResult(HTuple("class_line").Append(nLine)).Length();
        for (Hlong k = 0; k < nCount; ++k) {
            listLineOf << static_cast<int>(nLine);
        }
    }
    const Hlong nChars = std::min<Hlong>(htClasses.Length(), hoChars.CountObj());
    for (Hlong k = 0; k < nChars; ++k) {
        HTuple htRow1, htCol1, htRow2, htCol2;
        hoChars.SelectObj(k + 1).SmallestRectangle1(&htRow1, &htCol1, &htRow2, &htCol2);
        ReadChar ch;
        ch.strText = QString::fromWCharArray(htClasses[k].S().TextW());
        ch.dConfidence = k < htConfidence.Length() ? htConfidence[k].D() : 0.0;
        ch.dConfSum = ch.dConfidence;
        ch.nConfCount = 1;
        ch.listOutline =
            boxToImage(work, htRow1[0].D() - 0.5, htCol1[0].D() - 0.5, htRow2[0].D() + 0.5, htCol2[0].D() + 0.5);
        ch.nLine = listLineOf.value(static_cast<int>(k));
        listOut << ch;
    }
}

// 20261126 ZJH 格式核对：9 数字、A 字母、? 任意，别的字照原样比；长度要一样
bool fitsFormat(const QString& strText, const QString& strFormat) {
    if (strText.size() != strFormat.size()) {
        return false;
    }
    for (qsizetype i = 0; i < strText.size(); ++i) {
        const QChar ch = strText[i];
        const QChar fmt = strFormat[i];
        const bool bOk = fmt == QLatin1Char('9')   ? ch.isDigit()
                         : fmt == QLatin1Char('A') ? ch.isLetter()
                         : fmt == QLatin1Char('?') ? true
                                                   : ch == fmt;
        if (!bOk) {
            return false;
        }
    }
    return true;
}

// 20261126 ZJH 某个位置的字对不对（标红用）：格式按这一位比；等于按这一位比；超出应有内容的长度算错
bool charFits(const QString& strChar, qsizetype nAt, const QString& strExpect, bool bFormat) {
    if (strChar.size() != 1 || nAt >= strExpect.size()) {
        return false;
    }
    return bFormat ? fitsFormat(strChar, strExpect.mid(nAt, 1)) : strChar.front() == strExpect[nAt];
}

const QString s_strDefaultReader = QStringLiteral("deep");  // 20261128 ZJH 缺省认字器：Deep OCR，加上就能读

// 20261128 ZJH Deep OCR 的放大倍数：填了字高时把字放到约 24 像素高；没填按区域带宽放到约 68 像素（字约占一半）；
// 只放大不缩小，最多 3 倍（填了字高）/ 2 倍（按带宽猜）。现场图上量的：字 10 像素高的那批放 1.5 倍全读对，
// 不放有 2 张认错一个字，放 2 倍反倒没把握（置信度掉到 0.5 上下）
double deepZoom(const ParamSet& params, const PlacedRegion& region) {
    const double dHeight = params.number(QStringLiteral("charHeight"));
    if (dHeight > 0) {
        return std::clamp(24.0 / dHeight, 1.0, 3.0);
    }
    return std::clamp(67.5 / std::max(1.0, bandOf(region)), 1.0, 2.0);
}

// 20261126 ZJH 参数检查：选项、字高、置信度下限；都对返回空
QString badParams(const ParamSet& params, const QList<ParamDecl>& listDecls) {
    const QString strChoice = badChoice(params, listDecls);
    if (!strChoice.isEmpty()) {
        return strChoice;
    }
    const double dHeight = params.number(QStringLiteral("charHeight"));
    if (dHeight < 0 || dHeight > 1000) {
        return QStringLiteral("「字高」要在 0 ~ 1000 像素（0 = 自动，现在是 %1）").arg(dHeight);
    }
    const double dLow = params.number(QStringLiteral("lowConf"), 0.5);
    if (dLow < 0 || dLow > 1) {
        return QStringLiteral("「置信度低于」要在 0 ~ 1（现在是 %1）").arg(dLow);
    }
    return {};
}

// 20261126 ZJH 文件路径给 HALCON（宽字符，路径里有中文也行）
HString halconPath(const QString& strPath) {
    return HString(reinterpret_cast<const wchar_t*>(strPath.utf16()));
}

// 20261126 ZJH 字节写成临时文件 / 读回
bool writeBytes(const QString& strPath, const QByteArray& baData) {
    QFile file(strPath);
    return file.open(QIODevice::WriteOnly) && file.write(baData) == baData.size();
}
QByteArray readBytes(const QString& strPath) {
    QFile file(strPath);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// 20261126 ZJH 是不是授权的问题（Deep OCR 要深度学习授权）：HALCON 授权类错误码 2000 ~ 2099
bool licenseError(const HException& ex) {
    return ex.ErrorCode() >= 2000 && ex.ErrorCode() < 2100;
}

// 20261128 ZJH 放好的区域（圆环还带下刀处），同一张图换字头朝向、换放大倍数再出工作图时不用重放
struct WorkPlan {
    PlacedRegion region;
    HRegion hoRegion;
    double dCut = 0;  // 20261128 ZJH 圆环下刀处的角度（弧度）
};

// 20261128 ZJH 放区域；圆环找好下刀处
bool planWork(const ToolContext& ctx, const ParamSet& params, const HImage& hoImage, int nWidth, int nHeight,
              WorkPlan& plan, ToolResult& failure) {
    if (!placeHalconRegion(ctx, params, nWidth, nHeight, plan.region, plan.hoRegion, failure)) {
        return false;
    }
    // 20261128 ZJH 圆环：在最空的地方下刀展开
    if (plan.region.eKind == RegionKind::Ring) {
        plan.dCut = ringCutAngle(hoImage, plan.region);
    }
    return true;  // 20261128 ZJH 区域放好了
}

// 20261128 ZJH 出工作图：圆环按字头朝向展开，矩形、圆转正裁好
WorkImage makeWork(const HImage& hoImage, const WorkPlan& plan, double dZoom, bool bOutward) {
    return plan.region.eKind == RegionKind::Ring
               ? ringWork(hoImage, plan.region, plan.hoRegion, plan.dCut, dZoom, bOutward)
               : straightWork(hoImage, plan.region, plan.hoRegion, dZoom);
}

// 20261128 ZJH Deep OCR 读一张工作图：找词再认，每个词一个框（转了 phi 的矩形，回原图；圆环展开的是弯框）
void readDeep(HDlModelOcr& hoDeep, const WorkImage& work, QList<ReadChar>& listOut) {
    const HDictArray hoResults = hoDeep.ApplyDeepOcr(work.hoImage, "auto");
    const HDict hoWords(hoResults.Tools()[0].GetDictTuple("words")[0].H());
    const HTuple htWords = hoWords.GetDictTuple("word");
    const HTuple htRow = hoWords.GetDictTuple("row"), htCol = hoWords.GetDictTuple("col");
    const HTuple htPhi = hoWords.GetDictTuple("phi");
    const HTuple htL1 = hoWords.GetDictTuple("length1"), htL2 = hoWords.GetDictTuple("length2");
    const HTuple htLine = hoWords.GetDictTuple("line_index");
    const HDict hoCandidates(hoWords.GetDictTuple("char_candidates")[0].H());
    for (Hlong k = 0; k < htWords.Length(); ++k) {
        ReadChar word;
        word.strText = QString::fromWCharArray(htWords[k].S().TextW());
        word.nLine = k < htLine.Length() ? static_cast<int>(htLine[k].L()) : 0;
        // 20261126 ZJH 词的置信度取它最没把握的那个字；20261128 ZJH 各字的也加起来（挑字头朝向用）
        word.dConfidence = 1.0;
        const HTuple htCharDicts = hoCandidates.GetDictTuple(HTuple(k));
        for (Hlong c = 0; c < htCharDicts.Length(); ++c) {
            const HTuple htConf = HDict(htCharDicts[c].H()).GetDictTuple("confidence");
            const double dConf = htConf.Length() > 0 ? htConf[0].D() : 0.0;
            word.dConfidence = std::min(word.dConfidence, dConf);
            word.dConfSum += dConf;
            ++word.nConfCount;
        }
        // 20261126 ZJH 词框（转了 phi 的矩形）的四个角
        const double dCos = std::cos(htPhi[k].D()), dSin = std::sin(htPhi[k].D());
        const double dL1 = htL1[k].D(), dL2 = htL2[k].D();
        QList<QPointF> listCorners;  // 20261128 ZJH 工作图上的（行、列）
        for (const auto& [dU, dV] :
             {std::pair{-1.0, -1.0}, std::pair{1.0, -1.0}, std::pair{1.0, 1.0}, std::pair{-1.0, 1.0}}) {
            listCorners << QPointF(htRow[k].D() - dU * dL1 * dSin + dV * dL2 * dCos,
                                   htCol[k].D() + dU * dL1 * dCos + dV * dL2 * dSin);
        }
        word.listOutline = outlineToImage(work, listCorners);
        // 20261128 ZJH 平均置信度不到 0.5 的“词”不算字：是件上的标记、图案被硬认成了字（现场图上环上的“H”标记
        // 认成 L，平均 0.27；真字平均 0.9 上下）。拼进内容的话“应有内容”按等于核对会把好件判坏；
        // 框照样画（黄），人看得到它认了什么
        word.bMark = word.nConfCount > 0 && word.dConfSum / word.nConfCount < 0.5;
        listOut << word;
    }
}

}  // namespace

// 20261126 ZJH 认字器缓存：自带字库按文件名、自己训的按字库字节、Deep OCR 建一次
struct OcrTool::Readers {
    QMap<QString, HTextModel> mapBuiltin;  // 20261126 ZJH 字库文件名 -> 文本模型
    QByteArray baCustom;                   // 20261126 ZJH 自己训的字库字节
    std::optional<HOCRMlp> optCustomMlp;   // 20261126 ZJH 自己训的分类器（文本模型引用它，要活着）
    std::optional<HTextModel> optCustom;   // 20261126 ZJH 自己训的文本模型
    std::optional<HDlModelOcr> optDeep;    // 20261126 ZJH Deep OCR 模型
    std::pair<Hlong, Hlong> pairDetSize;   // 20261128 ZJH Deep OCR 找词现在设的图尺寸（改一次要重新准备，慢，不变不设）
    bool bDetFlat = false;                 // 20261128 ZJH Deep OCR 现在是不是按“字是正的”找词（圆环展开的）

    // 20261128 ZJH Deep OCR 按工作图准备：找词的图尺寸跟工作图一样（按 32 取整，不缩小字；面积超过 1024 × 1024 时
    // 等比缩到这么大，和 HALCON 缺省一样费时）；圆环展开的字只有正、倒两种，方向定成 0°（读反了的一律认成乱码，
    // 挑字头朝向分得开）
    void fitDeep(const WorkImage& work) {
        const double dW = static_cast<double>(work.hoImage.Width().L());
        const double dH = static_cast<double>(work.hoImage.Height().L());
        const double dScale = std::min(1.0, std::sqrt(1024.0 * 1024.0 / (dW * dH)));
        const auto roundUp = [](double dValue) {
            return std::max<Hlong>(64, (static_cast<Hlong>(std::ceil(dValue)) + 31) / 32 * 32);
        };
        const std::pair<Hlong, Hlong> pairSize{roundUp(dW * dScale), roundUp(dH * dScale)};
        try {
            // 20261128 ZJH 尺寸变了才设
            if (pairSize != pairDetSize) {
                optDeep->SetDeepOcrParam(HString("detection_image_size"),
                                         HTuple(pairSize.first).Append(pairSize.second));
                pairDetSize = pairSize;
            }
            // 20261128 ZJH 展开的和矩形的来回换时才设
            if (work.bPolar != bDetFlat) {
                optDeep->SetDeepOcrParam(HString("detection_orientation"), work.bPolar ? HTuple(0.0) : HTuple("auto"));
                bDetFlat = work.bPolar;
            }
        } catch (const HException&) {
            // 20261128 ZJH 设到一半出错：记的和模型里的可能对不上，扔掉整个模型，下次重建重设（评审改）
            optDeep.reset();
            pairDetSize = {};
            bDetFlat = false;
            throw;
        }
    }

    const HTextModel& builtin(const QString& strFile) {
        if (!mapBuiltin.contains(strFile)) {
            mapBuiltin.insert(strFile, HTextModel("auto", HTuple(halconPath(strFile))));
        }
        return mapBuiltin[strFile];
    }
    const HTextModel& custom(const QByteArray& baFont) {
        if (baFont != baCustom || !optCustom) {
            const HSerializedItem hoItem(const_cast<char*>(baFont.constData()), baFont.size(), "true");
            optCustomMlp.emplace();
            optCustomMlp->DeserializeOcrClassMlp(hoItem);
            optCustom.emplace("auto", HTuple(*optCustomMlp));
            baCustom = baFont;
        }
        return *optCustom;
    }
};

OcrTool::OcrTool() : m_pReaders(std::make_unique<Readers>()) {}
OcrTool::~OcrTool() = default;

// 20261126 ZJH 参数：区域在前；认字器、字符集、深浅、字高；应有内容、核对方式；置信度低于多少标黄；训字库填的字
QList<ParamDecl> OcrTool::params() const {
    QList<ParamDecl> listDecls = regionParamDecls(360, 100, 120);
    ParamDecl reader;
    reader.strKey = QStringLiteral("reader");
    reader.strLabel = QStringLiteral("认字器");
    reader.strTip = QStringLiteral(
        "用什么认字：缺省 Deep OCR，不用训，字转了、字小也能读（要 HALCON 深度学习授权）；"
        "自带字库（工业印字、点阵喷码、文档印刷）也不用训，快，但 0 和 O 这类容易认混；"
        "都认不准时选“自己训的字库”，在下面填字、加样本、训练。"
        "沿圆边排一圈的字：「区域形状」选圆环，把字圈在内外半径之间");
    reader.eKind = ParamKind::Choice;
    reader.def = JsonNode::string(s_strDefaultReader);
    for (const ReaderKind& kind : readerKinds()) {
        reader.listOptions << kind.strKey;
        reader.listOptionLabels << kind.strLabel;
    }
    ParamDecl charset;
    charset.strKey = QStringLiteral("charset");
    charset.strLabel = QStringLiteral("字符集");
    charset.strTip = QStringLiteral("印的字里有哪些字；范围越小认得越准");
    charset.eKind = ParamKind::Choice;
    charset.def = JsonNode::string(QStringLiteral("0-9A-Z"));
    for (const auto& [strKey, strLabel] : charsets()) {
        charset.listOptions << strKey;
        charset.listOptionLabels << strLabel;
    }
    charset.strShowWhen = QStringLiteral("reader=industrial|dotprint|document");
    ParamDecl polarity;
    polarity.strKey = QStringLiteral("polarity");
    polarity.strLabel = QStringLiteral("深浅");
    polarity.strTip = QStringLiteral("字比底深还是浅；深浅都认慢一些");
    polarity.eKind = ParamKind::Choice;
    polarity.def = JsonNode::string(QStringLiteral("both"));
    polarity.listOptions = {QStringLiteral("both"), QStringLiteral("dark"), QStringLiteral("light")};
    polarity.listOptionLabels = {QStringLiteral("深浅都认"), QStringLiteral("深字浅底"), QStringLiteral("浅字深底")};
    polarity.strShowWhen = QStringLiteral("reader=industrial|dotprint|document|custom");
    ParamDecl height;
    height.strKey = QStringLiteral("charHeight");
    height.strLabel = QStringLiteral("字高");
    height.strTip = QStringLiteral(
        "字大约多高；0 = 自动。分字分错（两个字粘成一个、一个字拆成两个）时填上；"
        "Deep OCR 填了会按它把小字放大了再读");
    height.strUnit = QStringLiteral("px");
    height.eKind = ParamKind::Integer;
    height.def = JsonNode::number(0);
    height.dMin = 0;
    height.dMax = 1000;
    height.bAdvanced = true;
    ParamDecl dir;
    dir.strKey = QStringLiteral("textDir");
    dir.strLabel = QStringLiteral("字头朝向");
    dir.strTip = QStringLiteral(
        "圆环上的字头朝哪边：朝外的字顺时针读，朝圆心的逆时针读；自动是两边都试、取认得有把握的那边"
        "（自动要读两遍，朝向定了选定能省一半时间；圆环上训字库加样本时必须选定）");
    dir.eKind = ParamKind::Choice;
    dir.def = JsonNode::string(QStringLiteral("auto"));
    dir.listOptions = {QStringLiteral("auto"), QStringLiteral("out"), QStringLiteral("in")};
    dir.listOptionLabels = {QStringLiteral("自动"), QStringLiteral("朝外"), QStringLiteral("朝圆心")};
    dir.strShowWhen = QStringLiteral("region=ring");
    ParamDecl expect;
    expect.strKey = QStringLiteral("expect");
    expect.strLabel = QStringLiteral("应有内容");
    expect.strTip = QStringLiteral("空着只读不核对；填了按核对方式比，对的“内容对不对”出 1，不对出 0。几行字用“;”隔开");
    expect.eKind = ParamKind::Text;
    expect.def = JsonNode::string(QString());
    ParamDecl mode;
    mode.strKey = QStringLiteral("matchMode");
    mode.strLabel = QStringLiteral("核对方式");
    mode.strTip =
        QStringLiteral("等于：一个字一个字都一样；符合格式：9 代表数字、A 代表字母、? 代表任意字，别的字照原样比");
    mode.eKind = ParamKind::Choice;
    mode.def = JsonNode::string(QStringLiteral("equal"));
    mode.listOptions = {QStringLiteral("equal"), QStringLiteral("format")};
    mode.listOptionLabels = {QStringLiteral("等于"), QStringLiteral("符合格式")};
    ParamDecl low;
    low.strKey = QStringLiteral("lowConf");
    low.strLabel = QStringLiteral("置信度低于");
    low.strTip = QStringLiteral("认出来的字置信度低于它时在图上标黄（只是提醒，判不判看判定里的“最低置信度”）");
    low.eKind = ParamKind::Number;
    low.def = JsonNode::number(0.5);
    low.dMin = 0;
    low.dMax = 1;
    low.bAdvanced = true;
    ParamDecl name;
    name.strKey = QStringLiteral("nameImage");
    name.strLabel = QStringLiteral("内容写进存图名");
    name.strTip = QStringLiteral("勾了存图的文件名前面带上读到的字，方便按批号找图");
    name.eKind = ParamKind::Bool;
    name.def = JsonNode::boolean(false);
    name.bAdvanced = true;
    ParamDecl sample;
    sample.strKey = QStringLiteral("sampleText");
    sample.strLabel = QStringLiteral("这张图上的字");
    sample.strTip = QStringLiteral(
        "训字库第 1 步：区域框住一行字，在这里照图填上对的字（不填空格），再按〔加进样本〕；换几张图重复，"
        "最后按〔训练字库〕");
    sample.eKind = ParamKind::Text;
    sample.def = JsonNode::string(QString());
    sample.strShowWhen = QStringLiteral("reader=custom");
    ParamDecl count;
    count.strKey = QStringLiteral("sampleCount");
    count.strLabel = QStringLiteral("样本字数");
    count.strTip = QStringLiteral("已经加进样本的字数（软件自己写）");
    count.eKind = ParamKind::Geometry;
    count.def = JsonNode::number(0);
    listDecls << reader << charset << polarity << height << dir << expect << mode << low << name << sample << count;
    return listDecls;
}

// 20261126 ZJH 输出项：读到字数、内容对不对缺省判；最低置信度、耗时缺省不判
QList<ItemDecl> OcrTool::items() const {
    return {{QStringLiteral("chars"), QStringLiteral("读到字数"), QString()},
            {QStringLiteral("match"), QStringLiteral("内容对不对"), QString()},
            {QStringLiteral("minConf"), QStringLiteral("最低置信度"), QString()},
            {QStringLiteral("ms"), QStringLiteral("读字耗时"), QStringLiteral("ms")}};
}

FrameKeys OcrTool::frameKeys() const {
    return regionFrameKeys();
}

// 20261126 ZJH 训字库的三个按钮
QList<ToolAction> OcrTool::actions() const {
    return {{QStringLiteral("addSample"), QStringLiteral("加进样本"),
             QStringLiteral("训字库第 2 步：把钉住的图上区域里的字按填的字一个个记成样本（能撤销）")},
            {QStringLiteral("trainFont"), QStringLiteral("训练字库"),
             QStringLiteral("训字库第 3 步：用所有样本训一个字库存进品种（能撤销）；每种字最好有 3 个以上样本")},
            {QStringLiteral("clearSamples"), QStringLiteral("清空样本"),
             QStringLiteral("把样本和训好的字库都清掉，重新来（能撤销）")}};
}

// 20261126 ZJH 训字库
ToolResult OcrTool::doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                             const QList<QList<ToolRun>>& listHistory) {
    if (strKey != QStringLiteral("addSample") && strKey != QStringLiteral("trainFont") &&
        strKey != QStringLiteral("clearSamples")) {
        return ITool::doAction(strKey, ctx, params, listHistory);
    }
    // 20261126 ZJH 只有自己训的字库要训
    if (params.text(QStringLiteral("reader"), s_strDefaultReader) != QStringLiteral("custom")) {
        return ToolResult::failure(tool_status::s_nCalcFailed,
                                   QStringLiteral("「认字器」先选“自己训的字库”再加样本、训练"));
    }
    // 20261126 ZJH 清空：样本、字库、样本数
    if (strKey == QStringLiteral("clearSamples")) {
        params.setModel(s_strSamplesExt, QByteArray());
        params.setModel(s_strFontExt, QByteArray());
        params.set(QStringLiteral("sampleCount"), JsonNode::number(0));
        return ToolResult{};
    }
    return guardedHalcon([&]() -> ToolResult {
        QTemporaryDir tmp;
        if (!tmp.isValid()) {
            return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("临时目录建不了，训不了字库"));
        }
        const QString strTrf = tmp.filePath(QStringLiteral("samples.trf"));
        const QByteArray baSamples = params.models().value(s_strSamplesExt);
        // 20261126 ZJH 训练：所有样本训一个 MLP 字库
        if (strKey == QStringLiteral("trainFont")) {
            if (baSamples.isEmpty() || !writeBytes(strTrf, baSamples)) {
                return ToolResult::failure(tool_status::s_nNotTrained,
                                           QStringLiteral("还没有样本：先在几张图上填字、〔加进样本〕"));
            }
            HTuple htCounts;
            const HTuple htNames = HMisc::ReadOcrTrainfNames(HTuple(halconPath(strTrf)), &htCounts);
            const HOCRMlp hoMlp(8, 10, "constant", "default", htNames, 80, "none", 10, 42);
            HTuple htLog;
            const double dError = hoMlp.TrainfOcrClassMlp(halconPath(strTrf), 200, 1, 0.01, &htLog);
            Hlong nSize = 0;
            const HSerializedItem hoItem = hoMlp.SerializeOcrClassMlp();
            const void* pData = hoItem.GetSerializedItemPtr(&nSize);
            params.setModel(s_strFontExt, QByteArray(static_cast<const char*>(pData), static_cast<qsizetype>(nSize)));
            ToolResult result;
            result.strReason = QStringLiteral("训好了：%1 个样本、%2 种字（误差 %3）")
                                   .arg(params.number(QStringLiteral("sampleCount")))
                                   .arg(htNames.Length())
                                   .arg(dError, 0, 'g', 3);
            return result;  // 20261126 ZJH 字库存进品种
        }
        // 20261126 ZJH 加样本：按设置分字，个数要和填的字对上
        const QString strTruth = params.text(QStringLiteral("sampleText")).remove(QLatin1Char(' '));
        if (strTruth.isEmpty()) {
            return ToolResult::failure(tool_status::s_nCalcFailed,
                                       QStringLiteral("先在「这张图上的字」里照图填上对的字，再加进样本"));
        }
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult result;
        if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
            return result;
        }
        const QString strBad = badParams(params, this->params());
        if (!strBad.isEmpty()) {
            return ToolResult::failure(tool_status::s_nCalcFailed, strBad);
        }
        WorkPlan plan;
        if (!planWork(ctx, params, hoImage, nWidth, nHeight, plan, result)) {
            return result;
        }
        // 20261128 ZJH 圆环按选的字头朝向展开。不能自动：猜反了字是倒的、顺序是反的，个数却对得上，
        // 样本会悄悄全标错（评审改）
        const QString strDir = params.text(QStringLiteral("textDir"), QStringLiteral("auto"));
        if (plan.region.eKind == RegionKind::Ring && strDir == QStringLiteral("auto")) {
            return ToolResult::failure(tool_status::s_nCalcFailed,
                                       QStringLiteral("圆环上加样本要先在「字头朝向」里选朝外还是朝圆心，不能选自动"));
        }
        const WorkImage work = makeWork(hoImage, plan, 1.0, strDir != QStringLiteral("in"));
        // 20261126 ZJH 分字用自带的全字符字库（分字和认字是两回事，样本只要分出来的字形）
        const HTextModel& hoSplit =
            m_pReaders->builtin(builtinFont(QStringLiteral("Industrial"), QStringLiteral("all")));
        setupTextModel(hoSplit, params, false);
        QList<ReadChar> listChars;
        HRegion hoChars;
        findText(hoSplit, work, listChars, &hoChars);
        if (listChars.size() != strTruth.size()) {
            return ToolResult::failure(
                tool_status::s_nCalcFailed,
                QStringLiteral("区域里分出 %1 个字，填的是 %2 个，对不上：把区域框准一行字、调「字高」或「深浅」再加")
                    .arg(listChars.size())
                    .arg(strTruth.size()));
        }
        // 20261126 ZJH 接在已有样本后面：先写出已有的，再追加这几个字
        if (!baSamples.isEmpty() && !writeBytes(strTrf, baSamples)) {
            return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("临时文件写不了，加不了样本"));
        }
        HTuple htClasses;
        for (const QChar ch : strTruth) {
            htClasses.Append(HTuple(HString(reinterpret_cast<const wchar_t*>(QString(ch).utf16()))));
        }
        hoChars.AppendOcrTrainf(work.hoImage, htClasses, halconPath(strTrf));
        params.setModel(s_strSamplesExt, readBytes(strTrf));
        params.set(QStringLiteral("sampleCount"),
                   JsonNode::number(params.number(QStringLiteral("sampleCount")) + strTruth.size()));
        result.strReason = QStringLiteral("加了 %1 个字，样本一共 %2 个字")
                               .arg(strTruth.size())
                               .arg(params.number(QStringLiteral("sampleCount")));
        return result;  // 20261126 ZJH 样本加好了
    });
}

// 20261126 ZJH 读字
ToolResult OcrTool::run(const ToolContext& ctx, const ParamSet& params) {
    return guardedHalcon([&]() -> ToolResult {
        QElapsedTimer timer;
        timer.start();
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult result;
        if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
            return result;
        }
        const QString strBad = badParams(params, this->params());
        if (!strBad.isEmpty()) {
            return ToolResult::failure(tool_status::s_nCalcFailed, strBad);
        }
        // 20261126 ZJH 整拍时间已经到了
        if (ctx.deadline.expired()) {
            return ToolResult::failure(tool_status::s_nTimeout, QStringLiteral("整拍超时，字符识别没做"));
        }
        const QString strReader = params.text(QStringLiteral("reader"), s_strDefaultReader);
        const QByteArray baFont = params.models().value(s_strFontExt);
        // 20261126 ZJH 自己训的还没训：明确说
        if (strReader == QStringLiteral("custom") && baFont.isEmpty()) {
            return ToolResult::failure(tool_status::s_nNotTrained,
                                       QStringLiteral("字库还没训：填字、〔加进样本〕几张以后按〔训练字库〕"));
        }
        WorkPlan plan;
        if (!planWork(ctx, params, hoImage, nWidth, nHeight, plan, result)) {
            return result;
        }
        const bool bDeep = strReader == QStringLiteral("deep");
        if (bDeep) {
            // 20261126 ZJH Deep OCR：没有深度学习授权时建模型就失败，说清
            try {
                if (!m_pReaders->optDeep) {
                    m_pReaders->optDeep.emplace(HTuple(), HTuple());
                    m_pReaders->pairDetSize = {};
                    m_pReaders->bDetFlat = false;
                    m_pReaders->optDeep->SetDeepOcrParam(HString("detection_sort_by_line"), HTuple("true"));
                    // 20261127 ZJH 在哪个设备上跑自己挑：认得到 GPU 用 GPU，认不到用 CPU。不挑的话，机器上有 NVIDIA 显卡、
                    // 却没有 HALCON 显卡用的库（发布文件夹里不带，4 GB）时，读的那一下直接报错 7717，而不是退到 CPU
                    HTuple htDevices;  // 20261127 ZJH 认到的设备
                    try {
                        QueryAvailableDlDevices(HTuple("runtime"), HTuple("gpu"), &htDevices);
                    } catch (const HException&) {
                        htDevices = HTuple();  // 20261127 ZJH 问不到：当没有 GPU
                    }
                    // 20261127 ZJH 没有 GPU：问 CPU（这一下问不到就让它抛出去，下面按授权 / 别的原因说清）
                    if (htDevices.Length() == 0) {
                        QueryAvailableDlDevices(HTuple("runtime"), HTuple("cpu"), &htDevices);
                    }
                    // 20261127 ZJH 一个设备都没认到时不设，让 HALCON 自己报
                    if (htDevices.Length() > 0) {
                        m_pReaders->optDeep->SetDeepOcrParam(HString("device"), HTuple(htDevices[0]));
                    }
                }
            } catch (const HException& ex) {
                m_pReaders->optDeep.reset();
                if (licenseError(ex)) {
                    return ToolResult::failure(
                        tool_status::s_nCalcFailed,
                        QStringLiteral("Deep OCR 要 HALCON 深度学习授权，这台机器没有：「认字器」改选自带字库"));
                }
                throw;
            }
        }
        // 20261128 ZJH 读一张工作图：Deep OCR 按工作图准备好再读；自带字库、自己训的用文本模型找字
        const HTextModel* pModel = nullptr;
        if (strReader == QStringLiteral("custom")) {
            pModel = &m_pReaders->custom(baFont);
            setupTextModel(*pModel, params, false);
        } else if (!bDeep) {
            QString strFont;
            for (const ReaderKind& kind : readerKinds()) {
                strFont = kind.strKey == strReader ? kind.strFont : strFont;
            }
            pModel = &m_pReaders->builtin(
                builtinFont(strFont, params.text(QStringLiteral("charset"), QStringLiteral("0-9A-Z"))));
            setupTextModel(*pModel, params, strReader == QStringLiteral("dotprint"));
        }
        const double dZoom = bDeep ? deepZoom(params, plan.region) : 1.0;
        const auto readOnce = [&](bool bOutward) {
            const WorkImage work = makeWork(hoImage, plan, dZoom, bOutward);
            QList<ReadChar> listRead;
            if (bDeep) {
                m_pReaders->fitDeep(work);
                readDeep(*m_pReaders->optDeep, work, listRead);
            } else {
                findText(*pModel, work, listRead);
            }
            return listRead;
        };
        // 20261128 ZJH 字头朝向：圆环才有。自动时朝外、朝圆心各读一遍，取平均置信度高的那边（现场图上读反了的
        // 平均在 0.81 以下，读对的 0.89 以上）。不按“头一遍够有把握就不读第二遍”省时间：0、1、8、S 这些字倒过来
        // 还是它们，6 和 9 倒过来互换，纯数字串读反了也可能很有把握（评审改）
        const QString strDir = params.text(QStringLiteral("textDir"), QStringLiteral("auto"));
        const bool bRing = plan.region.eKind == RegionKind::Ring;
        QList<ReadChar> listChars = readOnce(!bRing || strDir != QStringLiteral("in"));
        if (bRing && strDir == QStringLiteral("auto") && !ctx.deadline.expired()) {
            QList<ReadChar> listInward = readOnce(false);
            if (meanConfidence(listInward) > meanConfidence(listChars)) {
                listChars = std::move(listInward);
            }
        }
        // 20261126 ZJH 认字花的时间超过了整拍：不能当成功（硬规则 8）
        if (ctx.deadline.expired()) {
            return ToolResult::failure(tool_status::s_nTimeout, QStringLiteral("整拍超时，字符识别没做完"));
        }
        // 20261126 ZJH 拼成一串：同一行接着写（Deep OCR 的词之间空一格），换行用“;”
        QString strText;
        int nChars = 0;
        double dMinConf = 1.0;
        QList<qsizetype> listAt;          // 20261126 ZJH 每个框的第一个字在整串里的位置（标红用；不算字的 −1）
        const ReadChar* pPrev = nullptr;  // 20261128 ZJH 上一个拼进去的（不算字的跳过）
        for (qsizetype k = 0; k < listChars.size(); ++k) {
            // 20261128 ZJH 不算字的不拼进内容、不计字数和最低置信度
            if (listChars[k].bMark) {
                listAt << -1;
                continue;
            }
            if (pPrev) {
                strText += listChars[k].nLine != pPrev->nLine    ? QStringLiteral(";")
                           : strReader == QStringLiteral("deep") ? QStringLiteral(" ")
                                                                 : QString();
            }
            pPrev = &listChars[k];
            listAt << strText.size();
            strText += listChars[k].strText;
            nChars += static_cast<int>(listChars[k].strText.size());
            dMinConf = std::min(dMinConf, listChars[k].dConfidence);
        }
        const QString strExpect = params.text(QStringLiteral("expect"));
        const bool bFormat =
            params.text(QStringLiteral("matchMode"), QStringLiteral("equal")) == QStringLiteral("format");
        const bool bMatch = !strText.isEmpty() && (bFormat ? fitsFormat(strText, strExpect) : strText == strExpect);
        result.strText = strText;
        result.bTextInFileName = params.boolean(QStringLiteral("nameImage"));
        result.listItems.append({QStringLiteral("chars"), double(nChars), true, QStringLiteral("读到字数"), QString()});
        // 20261126 ZJH 没填应有内容不出这一项
        if (!strExpect.isEmpty()) {
            result.listItems.append(
                {QStringLiteral("match"), bMatch ? 1.0 : 0.0, true, QStringLiteral("内容对不对"), QString()});
        }
        result.listItems.append({QStringLiteral("minConf"), pPrev ? dMinConf : 0.0, pPrev != nullptr,
                                 QStringLiteral("最低置信度"), QString(), false});
        result.listItems.append({QStringLiteral("ms"), double(timer.elapsed()), true, QStringLiteral("读字耗时"),
                                 QStringLiteral("ms"), false});
        // 20261126 ZJH 每个字一个框和认出的字：错的标红，置信度低的标黄
        const double dLow = params.number(QStringLiteral("lowConf"), 0.5);
        for (qsizetype k = 0; k < listChars.size(); ++k) {
            const ReadChar& ch = listChars[k];
            bool bOk = true;
            // 20261128 ZJH 不算字的只标黄，不按应有内容比
            if (!strExpect.isEmpty() && !ch.bMark) {
                for (qsizetype i = 0; i < ch.strText.size(); ++i) {
                    bOk = bOk && charFits(ch.strText.mid(i, 1), listAt[k] + i, strExpect, bFormat);
                }
            }
            Graphic box;
            box.eKind = Graphic::Kind::Polyline;
            box.listPoints = ch.listOutline;
            box.bOk = bOk;
            box.bWarn = ch.bMark || ch.dConfidence < dLow;
            Graphic letter;
            letter.eKind = Graphic::Kind::Text;
            double dTop = ch.listOutline.front().y(), dLeft = ch.listOutline.front().x();
            for (const QPointF& pt : ch.listOutline) {
                dTop = std::min(dTop, pt.y());
                dLeft = std::min(dLeft, pt.x());
            }
            letter.pt1 = QPointF(dLeft, dTop - 4);
            letter.strText = ch.strText;
            letter.bOk = bOk;
            letter.bWarn = box.bWarn;
            result.listGraphics << box << letter;
        }
        return result;  // 20261126 ZJH 读不到也算成功，读到字数由判定判
    });
}

}  // namespace gw
