// 20261126 ZJH 读码实现：二维码用 HALCON 的 2D 码读码器（QR、Data Matrix ECC 200），一维码用条码读码器
// （Code 128、Code 39、EAN-13、交叉 25）；没学过时各码种都用“增强识别、深浅都认”的通用设置，学过只用学到的模型
#include "CodeTool.h"

#include <halconcpp/HalconCpp.h>

#include <QElapsedTimer>
#include <algorithm>
#include <cmath>

#include "HalconGuard.h"
#include "HalconSupport.h"
#include "RegionSupport.h"
#include "gw/core/Region.h"

namespace gw {

using namespace HalconCpp;

namespace {

const QString s_strModelExt = QStringLiteral("code");  // 20261126 ZJH 学到的码模型的文件扩展名

// 20261126 ZJH 一种码：参数里存的键、界面名、HALCON 里的名字、是不是二维码
struct CodeKind {
    QString strKey;
    QString strLabel;
    const char* pszHalcon;
    bool b2d;
};
const QList<CodeKind>& codeKinds() {
    static const QList<CodeKind> s_listKinds{
        {QStringLiteral("qr"), QStringLiteral("QR 码"), "QR Code", true},
        {QStringLiteral("dm"), QStringLiteral("Data Matrix"), "Data Matrix ECC 200", true},
        {QStringLiteral("code128"), QStringLiteral("Code 128"), "Code 128", false},
        {QStringLiteral("code39"), QStringLiteral("Code 39"), "Code 39", false},
        {QStringLiteral("ean13"), QStringLiteral("EAN-13"), "EAN-13", false},
        {QStringLiteral("i25"), QStringLiteral("交叉 25"), "2/5 Interleaved", false},
    };
    return s_listKinds;
}
// 20261126 ZJH 按键找码种；不认识返回空
const CodeKind* kindOf(const QString& strKey) {
    for (const CodeKind& kind : codeKinds()) {
        if (kind.strKey == strKey) {
            return &kind;
        }
    }
    return nullptr;
}

// 20261126 ZJH 读到的一个码
struct FoundCode {
    QString strText;             // 20261126 ZJH 内容
    QList<QPointF> listOutline;  // 20261126 ZJH 外框（图像坐标，首尾相接）
    QPointF ptCenter;            // 20261126 ZJH 中心（排序用）
    QString strKind;             // 20261126 ZJH 码种键
};

// 20261126 ZJH HALCON 字符串转 QString（读到的内容可能有中文：按宽字符取）
QString textOf(const HTuple& htStrings, Hlong nIndex) {
    return QString::fromWCharArray(htStrings[nIndex].S().TextW());
}

// 20261126 ZJH 外框点的中心
QPointF centerOf(const QList<QPointF>& listPoints) {
    QPointF ptSum;
    for (const QPointF& pt : listPoints) {
        ptSum += pt;
    }
    return listPoints.isEmpty() ? QPointF() : ptSum / static_cast<double>(listPoints.size());
}

// 20261126 ZJH 读码器存成字节、从字节读回
QByteArray toBytes(const HSerializedItem& hoItem) {
    Hlong nSize = 0;
    const void* pData = hoItem.GetSerializedItemPtr(&nSize);
    return QByteArray(static_cast<const char*>(pData), static_cast<qsizetype>(nSize));
}

// 20261126 ZJH 学到的模型：一行头（码种键；一维码反色的后面加“|inv”）+ 模型字节（二维码 2D 读码器，一维码条码读码器）
QByteArray packModel(const QString& strKind, bool bInvert, const QByteArray& baModel) {
    return strKind.toLatin1() + (bInvert ? "|inv" : "") + '\n' + baModel;
}
bool unpackModel(const QByteArray& baPacked, QString& strKind, bool& bInvert, QByteArray& baModel) {
    const qsizetype nAt = baPacked.indexOf('\n');
    if (nAt <= 0) {
        return false;
    }
    const QString strHead = QString::fromLatin1(baPacked.left(nAt));
    strKind = strHead.section(QLatin1Char('|'), 0, 0);
    bInvert = strHead.section(QLatin1Char('|'), 1) == QStringLiteral("inv");
    baModel = baPacked.mid(nAt + 1);
    return kindOf(strKind) && !baModel.isEmpty();
}

// 20261126 ZJH 没学过的二维码读码器：增强识别、深色码浅色码都认
HDataCode2D generic2d(const CodeKind& kind) {
    HDataCode2D hoModel(kind.pszHalcon, "default_parameters", "enhanced_recognition");
    hoModel.SetDataCode2dParam("polarity", "any");
    return hoModel;
}

// 20261126 ZJH 用二维码读码器读：最多 nMax 个、最多 nTimeoutMs 毫秒（HALCON 到点自己停，不抛异常）
void read2d(const HDataCode2D& hoModel, const HImage& hoImage, const QString& strKind, int nMax, int nTimeoutMs,
            QList<FoundCode>& listOut) {
    // 20261126 ZJH 时限是读码器参数；读够几个就停是读码时给的参数
    hoModel.SetDataCode2dParam(HTuple("timeout"), HTuple(nTimeoutMs));
    HTuple htHandles, htStrings;
    const HXLDCont hoSymbols =
        hoModel.FindDataCode2d(hoImage, HTuple("stop_after_result_num"), HTuple(nMax), &htHandles, &htStrings);
    // 20261126 ZJH 每个码一条外框轮廓
    for (Hlong i = 0; i < htStrings.Length(); ++i) {
        HTuple htRows, htCols;
        hoSymbols.SelectObj(i + 1).GetContourXld(&htRows, &htCols);
        FoundCode code;
        code.strText = textOf(htStrings, i);
        for (Hlong k = 0; k < htRows.Length(); ++k) {
            code.listOutline.append(QPointF(htCols[k].D(), htRows[k].D()));
        }
        code.ptCenter = centerOf(code.listOutline);
        code.strKind = strKind;
        listOut.append(code);
    }
}

// 20261126 ZJH 用条码读码器读：htTypes 是一个或几个 HALCON 码种名。条码读码器只认深条浅底，反色的码要先把图反过来再读
void readBars(const HBarCode& hoModel, const HImage& hoImage, const HTuple& htTypes, int nMax, int nTimeoutMs,
              QList<FoundCode>& listOut) {
    hoModel.SetBarCodeParam(HTuple("stop_after_result_num").Append("timeout"), HTuple(nMax).Append(nTimeoutMs));
    HTuple htStrings;
    const HRegion hoSymbols = hoModel.FindBarCode(hoImage, htTypes, &htStrings);
    if (htStrings.Length() == 0) {
        return;
    }
    const HTuple htKinds = hoModel.GetBarCodeResult("all", "decoded_types");
    // 20261126 ZJH 每个码一块区域：外框取最小外接矩形
    for (Hlong i = 0; i < htStrings.Length(); ++i) {
        double dRow = 0, dCol = 0, dPhi = 0, dL1 = 0, dL2 = 0;
        hoSymbols.SelectObj(i + 1).SmallestRectangle2(&dRow, &dCol, &dPhi, &dL1, &dL2);
        const QPointF ptCenter(dCol, dRow);
        const QPointF ptU(std::cos(dPhi) * dL1, -std::sin(dPhi) * dL1);  // 20261126 ZJH 长边方向（phi 逆时针为正）
        const QPointF ptV(std::sin(dPhi) * dL2, std::cos(dPhi) * dL2);   // 20261126 ZJH 短边方向
        FoundCode code;
        code.strText = textOf(htStrings, i);
        code.listOutline = {ptCenter - ptU - ptV, ptCenter + ptU - ptV, ptCenter + ptU + ptV, ptCenter - ptU + ptV,
                            ptCenter - ptU - ptV};
        code.ptCenter = ptCenter;
        // 20261126 ZJH 读出来是哪一种：按 HALCON 名字找回键
        const QString strHalcon = i < htKinds.Length() ? QString::fromLatin1(htKinds[i].S().Text()) : QString();
        for (const CodeKind& kind : codeKinds()) {
            if (strHalcon == QLatin1String(kind.pszHalcon)) {
                code.strKind = kind.strKey;
            }
        }
        listOut.append(code);
    }
}

// 20261126 ZJH 参数检查：选项、读几个、读码时限、学到的种类；都对返回空
QString badParams(const ParamSet& params, const QList<ParamDecl>& listDecls) {
    const QString strChoice = badChoice(params, listDecls);
    if (!strChoice.isEmpty()) {
        return strChoice;
    }
    const double dCount = params.number(QStringLiteral("count"), 1);
    if (dCount < 1 || dCount > 10 || dCount != std::floor(dCount)) {
        return QStringLiteral("「读几个」要是 1 ~ 10 的整数（现在是 %1）").arg(dCount);
    }
    const double dLimit = params.number(QStringLiteral("timeLimit"), 200);
    if (dLimit < 10 || dLimit > 5000) {
        return QStringLiteral("「读码时限」要在 10 ~ 5000 ms（现在是 %1）").arg(dLimit);
    }
    const QString strLearned = params.text(QStringLiteral("learnedType"));
    if (!strLearned.isEmpty() && !kindOf(strLearned)) {
        return QStringLiteral("学到的码种“%1”不认识，重新〔按这张学〕").arg(strLearned);
    }
    return {};
}

// 20261126 ZJH 内容核对
bool contentMatches(const QString& strText, const QString& strExpect, const QString& strMode) {
    if (strMode == QStringLiteral("start")) {
        return strText.startsWith(strExpect);
    }
    if (strMode == QStringLiteral("contain")) {
        return strText.contains(strExpect);
    }
    return strText == strExpect;  // 20261126 ZJH 等于
}

}  // namespace

// 20261126 ZJH 读码器缓存：没学过的各码种通用读码器（建一次一直用）、学过的模型（模型字节变了才重建）
struct CodeTool::Readers {
    QMap<QString, HDataCode2D> map2d;  // 20261126 ZJH 码种键 -> 通用二维码读码器
    std::optional<HBarCode> optBars;   // 20261126 ZJH 通用条码读码器（几种一维码共用）
    QByteArray baLearned;              // 20261126 ZJH 学过的模型字节（含码种）
    QString strLearnedKind;            // 20261126 ZJH 学过的码种
    bool bLearnedInvert = false;       // 20261126 ZJH 学过的一维码是反色的（读之前先把图反过来）
    std::optional<HDataCode2D> optLearned2d;
    std::optional<HBarCode> optLearnedBars;

    const HDataCode2D& generic(const CodeKind& kind) {
        if (!map2d.contains(kind.strKey)) {
            map2d.insert(kind.strKey, generic2d(kind));
        }
        return map2d[kind.strKey];
    }
    const HBarCode& bars() {
        if (!optBars) {
            optBars.emplace(HTuple(), HTuple());
        }
        return *optBars;
    }
    // 20261126 ZJH 学过的模型（字节没变就用缓存的）；字节坏了返回 false
    bool learned(const QByteArray& baPacked) {
        if (baPacked == baLearned && (optLearned2d || optLearnedBars)) {
            return true;
        }
        optLearned2d.reset();
        optLearnedBars.reset();
        baLearned.clear();
        QByteArray baModel;
        if (!unpackModel(baPacked, strLearnedKind, bLearnedInvert, baModel)) {
            return false;
        }
        const HSerializedItem hoItem(const_cast<char*>(baModel.constData()), baModel.size(), "true");
        if (kindOf(strLearnedKind)->b2d) {
            optLearned2d.emplace();
            optLearned2d->DeserializeDataCode2dModel(hoItem);
        } else {
            optLearnedBars.emplace();
            optLearnedBars->DeserializeBarCodeModel(hoItem);
        }
        baLearned = baPacked;
        return true;
    }
};

CodeTool::CodeTool() : m_pReaders(std::make_unique<Readers>()) {}
CodeTool::~CodeTool() = default;

// 20261126 ZJH 参数：区域在前，再是码的种类、读几个、应有内容、核对方式、读码时限；学到的种类不出格子
QList<ParamDecl> CodeTool::params() const {
    QList<ParamDecl> listDecls = regionParamDecls(300, 220, 120);
    ParamDecl kind;
    kind.strKey = QStringLiteral("codeType");
    kind.strLabel = QStringLiteral("码的种类");
    kind.strTip = QStringLiteral("读哪种码；自动是几种都试（慢一些）。〔按这张学〕以后自动只读学到的那种");
    kind.eKind = ParamKind::Choice;
    kind.def = JsonNode::string(QStringLiteral("auto"));
    kind.listOptions = {QStringLiteral("auto")};
    kind.listOptionLabels = {QStringLiteral("自动")};
    for (const CodeKind& code : codeKinds()) {
        kind.listOptions << code.strKey;
        kind.listOptionLabels << code.strLabel;
    }
    ParamDecl count;
    count.strKey = QStringLiteral("count");
    count.strLabel = QStringLiteral("读几个");
    count.strTip = QStringLiteral("区域里最多读几个码（从上到下、从左到右排）；读到的个数在判定里定上下限");
    count.eKind = ParamKind::Integer;
    count.def = JsonNode::number(1);
    count.dMin = 1;
    count.dMax = 10;
    ParamDecl expect;
    expect.strKey = QStringLiteral("expect");
    expect.strLabel = QStringLiteral("应有内容");
    expect.strTip = QStringLiteral("空着不核对；填了按核对方式比，对的“内容对不对”出 1，不对出 0（判定里定 1 ~ 1）");
    expect.eKind = ParamKind::Text;
    expect.def = JsonNode::string(QString());
    ParamDecl mode;
    mode.strKey = QStringLiteral("matchMode");
    mode.strLabel = QStringLiteral("核对方式");
    mode.strTip = QStringLiteral("读到的内容和应有内容怎么比；读几个码时每个都要对");
    mode.eKind = ParamKind::Choice;
    mode.def = JsonNode::string(QStringLiteral("equal"));
    mode.listOptions = {QStringLiteral("equal"), QStringLiteral("start"), QStringLiteral("contain")};
    mode.listOptionLabels = {QStringLiteral("等于"), QStringLiteral("开头是"), QStringLiteral("含有")};
    ParamDecl limit;
    limit.strKey = QStringLiteral("timeLimit");
    limit.strLabel = QStringLiteral("读码时限");
    limit.strTip = QStringLiteral("最多读这么久，超了算没读到（不拖整拍）");
    limit.strUnit = QStringLiteral("ms");
    limit.eKind = ParamKind::Integer;
    limit.def = JsonNode::number(200);
    limit.dMin = 10;
    limit.dMax = 5000;
    limit.bAdvanced = true;
    ParamDecl name;
    name.strKey = QStringLiteral("nameImage");
    name.strLabel = QStringLiteral("内容写进存图名");
    name.strTip = QStringLiteral("勾了存图的文件名前面带上读到的内容，方便按码找图");
    name.eKind = ParamKind::Bool;
    name.def = JsonNode::boolean(false);
    name.bAdvanced = true;
    ParamDecl learned;
    learned.strKey = QStringLiteral("learnedType");
    learned.strLabel = QStringLiteral("学到的码种");
    learned.strTip = QStringLiteral("〔按这张学〕记下的码种（软件自己写，不用改）");
    learned.eKind = ParamKind::Geometry;
    learned.def = JsonNode::string(QString());
    listDecls << kind << count << expect << mode << limit << name << learned;
    return listDecls;
}

// 20261126 ZJH 输出项：读到个数、内容对不对缺省判；字符数、耗时缺省不判
QList<ItemDecl> CodeTool::items() const {
    return {{QStringLiteral("count"), QStringLiteral("读到个数"), QString()},
            {QStringLiteral("match"), QStringLiteral("内容对不对"), QString()},
            {QStringLiteral("chars"), QStringLiteral("字符数"), QString()},
            {QStringLiteral("ms"), QStringLiteral("读码耗时"), QStringLiteral("ms")}};
}

FrameKeys CodeTool::frameKeys() const {
    return regionFrameKeys();
}

QList<ToolAction> CodeTool::actions() const {
    return {
        {QStringLiteral("learn"), QStringLiteral("按这张学"),
         QStringLiteral("在钉住的图上读一次，把码的种类、大小、深浅学进品种，生产时只按学到的读，快很多（能撤销）")}};
}

// 20261126 ZJH 按这张学
ToolResult CodeTool::doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                              const QList<QList<ToolRun>>& listHistory) {
    if (strKey != QStringLiteral("learn")) {
        return ITool::doAction(strKey, ctx, params, listHistory);
    }
    return guardedHalcon([&]() -> ToolResult {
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
        PlacedRegion region;
        HRegion hoRegion;
        if (!placeHalconRegion(ctx, params, nWidth, nHeight, region, hoRegion, result)) {
            return result;
        }
        const HImage hoReduced = hoImage.ReduceDomain(hoRegion);
        // 20261126 ZJH 先用通用读码器认出是哪一种：选了码种只试这一种，自动时几种都试
        const QString strChoice = params.text(QStringLiteral("codeType"), QStringLiteral("auto"));
        for (const CodeKind& kind : codeKinds()) {
            if (strChoice != QStringLiteral("auto") && strChoice != kind.strKey) {
                continue;
            }
            QList<FoundCode> listFound;
            bool bInvert = false;  // 20261126 ZJH 一维码是不是反色的（反过来才读到）
            HImage hoUse = hoReduced;
            if (kind.b2d) {
                read2d(m_pReaders->generic(kind), hoReduced, kind.strKey, 1, 2000, listFound);
            } else {
                readBars(m_pReaders->bars(), hoReduced, HTuple(kind.pszHalcon), 1, 2000, listFound);
                // 20261126 ZJH 深条浅底没读到：反过来再读
                if (listFound.isEmpty()) {
                    hoUse = hoReduced.InvertImage();
                    readBars(m_pReaders->bars(), hoUse, HTuple(kind.pszHalcon), 1, 2000, listFound);
                    bInvert = !listFound.isEmpty();
                }
            }
            if (listFound.isEmpty()) {
                continue;
            }
            // 20261126 ZJH 认出来了：用一个新的读码器在这张图上训练（大小、深浅、对比度等；一维码不学方向，跟随转件照样读）
            QByteArray baModel;
            HTuple htStrings;
            if (kind.b2d) {
                HDataCode2D hoModel = generic2d(kind);
                HTuple htHandles;
                hoModel.FindDataCode2d(hoReduced, "train", "all", &htHandles, &htStrings);
                baModel = toBytes(hoModel.SerializeDataCode2dModel());
            } else {
                const HBarCode hoModel{HTuple(), HTuple()};
                hoModel.SetBarCodeParam(HTuple("train").Append("train"), HTuple("all").Append("~orientation"));
                hoModel.FindBarCode(hoUse, HTuple(kind.pszHalcon), &htStrings);
                hoModel.SetBarCodeParam(HTuple("train"), HTuple("~all"));
                baModel = toBytes(hoModel.SerializeBarCodeModel());
            }
            // 20261126 ZJH 训练时没读出来（极少见）：不写半截的模型
            if (htStrings.Length() == 0) {
                continue;
            }
            params.set(QStringLiteral("learnedType"), JsonNode::string(kind.strKey));
            params.setModel(s_strModelExt, packModel(kind.strKey, bInvert, baModel));
            result.strReason = QStringLiteral("学到了：%1，内容“%2”").arg(kind.strLabel, listFound.front().strText);
            return result;  // 20261126 ZJH 学好了
        }
        return ToolResult::failure(tool_status::s_nNotFound,
                                   QStringLiteral("区域里没读到码，学不了：把区域挪到码上、码的种类选对再按"));
    });
}

// 20261126 ZJH 读码
ToolResult CodeTool::run(const ToolContext& ctx, const ParamSet& params) {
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
            return ToolResult::failure(tool_status::s_nTimeout, QStringLiteral("整拍超时，读码没做"));
        }
        PlacedRegion region;
        HRegion hoRegion;
        if (!placeHalconRegion(ctx, params, nWidth, nHeight, region, hoRegion, result)) {
            return result;
        }
        const HImage hoReduced = hoImage.ReduceDomain(hoRegion);
        const int nMax = static_cast<int>(params.number(QStringLiteral("count"), 1));
        // 20261126 ZJH 读码时限和整拍剩下的时间取小的
        const qint64 nBudget =
            std::min<qint64>(static_cast<qint64>(params.number(QStringLiteral("timeLimit"), 200)), remainingMs(ctx));
        const auto msLeft = [&] { return static_cast<int>(nBudget - timer.elapsed()); };
        const QString strChoice = params.text(QStringLiteral("codeType"), QStringLiteral("auto"));
        const QString strLearned = params.text(QStringLiteral("learnedType"));
        const QByteArray baModel = params.models().value(s_strModelExt);
        QList<FoundCode> listFound;
        // 20261126 ZJH 学过、码的种类是自动或就是学到的那种：只用学到的模型读
        if (!strLearned.isEmpty() && !baModel.isEmpty() &&
            (strChoice == QStringLiteral("auto") || strChoice == strLearned)) {
            if (!m_pReaders->learned(baModel) || m_pReaders->strLearnedKind != strLearned) {
                return ToolResult::failure(tool_status::s_nCalcFailed,
                                           QStringLiteral("学到的码模型坏了，重新〔按这张学〕"));
            }
            const CodeKind& kind = *kindOf(strLearned);
            if (kind.b2d) {
                read2d(*m_pReaders->optLearned2d, hoReduced, kind.strKey, nMax, std::max(1, msLeft()), listFound);
            } else {
                readBars(*m_pReaders->optLearnedBars, m_pReaders->bLearnedInvert ? hoReduced.InvertImage() : hoReduced,
                         HTuple(kind.pszHalcon), nMax, std::max(1, msLeft()), listFound);
            }
        } else {
            // 20261126 ZJH 没学过：二维码各种挨个读，一维码几种一次读；够数或到点就停
            HTuple htBarTypes;
            for (const CodeKind& kind : codeKinds()) {
                if (strChoice != QStringLiteral("auto") && strChoice != kind.strKey) {
                    continue;
                }
                if (!kind.b2d) {
                    htBarTypes.Append(kind.pszHalcon);
                    continue;
                }
                if (listFound.size() >= nMax || msLeft() < 1) {
                    break;
                }
                read2d(m_pReaders->generic(kind), hoReduced, kind.strKey, nMax - static_cast<int>(listFound.size()),
                       msLeft(), listFound);
            }
            if (htBarTypes.Length() > 0 && listFound.size() < nMax && msLeft() >= 1) {
                readBars(m_pReaders->bars(), hoReduced, htBarTypes, nMax - static_cast<int>(listFound.size()), msLeft(),
                         listFound);
            }
            // 20261126 ZJH 条码读码器只认深条浅底：还不够数就把图反过来再读一遍（反色的一维码）
            if (htBarTypes.Length() > 0 && listFound.size() < nMax && msLeft() >= 1) {
                readBars(m_pReaders->bars(), hoReduced.InvertImage(), htBarTypes,
                         nMax - static_cast<int>(listFound.size()), msLeft(), listFound);
            }
        }
        // 20261126 ZJH 从上到下、从左到右排，多的去掉
        std::sort(listFound.begin(), listFound.end(), [](const FoundCode& a, const FoundCode& b) {
            return std::abs(a.ptCenter.y() - b.ptCenter.y()) > 1e-6 ? a.ptCenter.y() < b.ptCenter.y()
                                                                    : a.ptCenter.x() < b.ptCenter.x();
        });
        listFound = listFound.mid(0, nMax);
        QStringList listTexts;
        int nChars = 0;
        for (const FoundCode& code : listFound) {
            listTexts << code.strText;
            nChars += static_cast<int>(code.strText.size());
        }
        const QString strExpect = params.text(QStringLiteral("expect"));
        const QString strMode = params.text(QStringLiteral("matchMode"), QStringLiteral("equal"));
        bool bMatch = !listFound.isEmpty();  // 20261126 ZJH 读不到算不对
        for (const QString& strText : listTexts) {
            bMatch = bMatch && contentMatches(strText, strExpect, strMode);
        }
        result.strText = listTexts.join(QLatin1Char(';'));
        result.bTextInFileName = params.boolean(QStringLiteral("nameImage"));
        result.listItems.append(
            {QStringLiteral("count"), double(listFound.size()), true, QStringLiteral("读到个数"), QString()});
        // 20261126 ZJH 没填应有内容不出这一项
        if (!strExpect.isEmpty()) {
            ItemValue match{QStringLiteral("match"), bMatch ? 1.0 : 0.0, true, QStringLiteral("内容对不对"), QString()};
            // 20261128 ZJH 填了应有内容就按它判（缺省 1 ~ 1），不用再到判定里定上下限；判不过时说清读到的和应有的
            match.optDefaultLo = 1.0;
            match.optDefaultHi = 1.0;
            match.strNote = QStringLiteral("读到“%1”，应有“%2”").arg(result.strText, strExpect);
            result.listItems.append(match);
        }
        result.listItems.append(
            {QStringLiteral("chars"), double(nChars), true, QStringLiteral("字符数"), QString(), false});
        result.listItems.append({QStringLiteral("ms"), double(timer.elapsed()), true, QStringLiteral("读码耗时"),
                                 QStringLiteral("ms"), false});
        // 20261126 ZJH 画码的外框和内容（核对不对的标红）
        for (const FoundCode& code : listFound) {
            const bool bOk = strExpect.isEmpty() || contentMatches(code.strText, strExpect, strMode);
            Graphic outline;
            outline.eKind = Graphic::Kind::Polyline;
            outline.listPoints = code.listOutline;
            if (!outline.listPoints.isEmpty() && outline.listPoints.front() != outline.listPoints.back()) {
                outline.listPoints.append(outline.listPoints.front());
            }
            outline.bOk = bOk;
            Graphic text;
            text.eKind = Graphic::Kind::Text;
            double dTop = code.ptCenter.y(), dLeft = code.ptCenter.x();
            for (const QPointF& pt : code.listOutline) {
                dTop = std::min(dTop, pt.y());
                dLeft = std::min(dLeft, pt.x());
            }
            text.pt1 = QPointF(dLeft, dTop - 6);
            text.strText = code.strText;
            text.bOk = bOk;
            result.listGraphics << outline << text;
        }
        return result;  // 20261126 ZJH 读到几个都算成功，读不到由判定判 NG
    });
}

}  // namespace gw
