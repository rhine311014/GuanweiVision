// 20261119 ZJH 轮廓匹配实现
// 第二轮优化（借鉴 Quartz 形状匹配的思路，代码自写）：
// ① 训练后看顶层点数和在训练图上找一次的耗时，太慢就多建一层金字塔、试着抬高最低对比度，复核同一处找回、分数不掉才采用
// ② 灰度精修（GrayRefine）：在 HALCON 的结果上按边缘带灰度细调位置和角度，发散就保留 HALCON 的结果
// ③ 分数相近的几个候选按整个训练框的灰度相关系数再比一次（细长标记和别处的直边轮廓几乎一样，框里其余内容才分得开）
// ④ 训练时测旋转对称（工字、短横这类转 180° 一样的标记），输出角度规整到同一个周期
// ⑤ 训练时测图里最像它的干扰物分数，最低分数不比它高时提醒；搜索范围出图时裁到图内，完全不相交才报错
#include "ShapeTool.h"

#include <QElapsedTimer>
#include <cmath>
#include <numbers>

#include "GrayRefine.h"
#include "HalconGuard.h"
#include "HalconSupport.h"
#include "gw/core/Log.h"

namespace gw {

using namespace HalconCpp;

namespace {

const QString s_strModelExt = QStringLiteral("shm");  // 20261119 ZJH 模板文件扩展名
const QString s_strGrayExt = QStringLiteral("grf");   // 20261119 ZJH 灰度模板文件扩展名
constexpr double s_dDegToRad = std::numbers::pi / 180.0;
constexpr double s_dSlowFindMs = 120;     // 20261119 ZJH 训练图上找一次超过这个毫秒数就试着提速
constexpr int s_nMaxTopPoints = 2000;     // 20261119 ZJH 顶层模板点数超过这个、层数又少时多建几层
constexpr double s_dGraySigma = 1.0;      // 20261119 ZJH 灰度精修的平滑 σ
constexpr int s_nMaxGraySamples = 12000;  // 20261119 ZJH 灰度模板最多取多少个点
constexpr double s_dTieScore = 0.1;       // 20261119 ZJH 分数离最好的不到这么多的候选要再比一次

// 20261119 ZJH 读矩形参数 {x, y, w, h}（中心 + 宽高，图像坐标）
struct RectParam {
    double dX = 0, dY = 0, dW = 0, dH = 0;
};
RectParam rectOf(const ParamSet& params, const QString& strKey) {
    RectParam rect;
    const JsonNode* pNode = params.value(strKey);
    // 20261119 ZJH 缺字段按 0
    if (pNode && pNode->isObject()) {
        const auto num = [&](const char* pKey) {
            const JsonNode* p = pNode->find(QLatin1String(pKey));
            return p && p->isNumber() ? p->toNumber() : 0.0;
        };
        rect = {num("x"), num("y"), num("w"), num("h")};
    }
    return rect;
}
JsonNode rectNode(const RectParam& rect) {
    return JsonNode::object({{"x", JsonNode::number(rect.dX)},
                             {"y", JsonNode::number(rect.dY)},
                             {"w", JsonNode::number(rect.dW)},
                             {"h", JsonNode::number(rect.dH)}});
}

// 20261119 ZJH 读点参数 {x, y}
QPointF pointOf(const ParamSet& params, const QString& strKey, const QPointF& ptFallback) {
    const JsonNode* pNode = params.value(strKey);
    // 20261119 ZJH 没有或不完整：用后备值
    if (!pNode || !pNode->isObject() || !pNode->find("x") || !pNode->find("y")) {
        return ptFallback;
    }
    return {pNode->find("x")->toNumber(), pNode->find("y")->toNumber()};
}
JsonNode pointNode(const QPointF& pt) {
    return JsonNode::object({{"x", JsonNode::number(pt.x())}, {"y", JsonNode::number(pt.y())}});
}

// 20261119 ZJH 模板轮廓变到找到的位置，转成结果图形
void appendContours(HShapeModel& model, double dRow, double dCol, double dAngleRad, QList<Graphic>& listGraphics) {
    HHomMat2D hoHom;
    hoHom.VectorAngleToRigid(0, 0, 0, dRow, dCol, dAngleRad);  // 20261119 ZJH 模板坐标（以参考点为原点）-> 图像
    const HXLDCont hoContours = model.GetShapeModelContours(1).AffineTransContourXld(hoHom);
    // 20261119 ZJH 逐条轮廓
    for (Hlong i = 1; i <= hoContours.CountObj(); ++i) {
        HTuple htRows, htCols;
        hoContours.SelectObj(i).GetContourXld(&htRows, &htCols);
        Graphic graphic;
        graphic.eKind = Graphic::Kind::Polyline;
        for (Hlong k = 0; k < htRows.Length(); ++k) {
            graphic.listPoints.append(QPointF(htCols[k].D(), htRows[k].D()));
        }
        listGraphics.append(graphic);
    }
}

// 20261119 ZJH 修正 HALCON 的半像素转心偏差：find_shape_model 报的参考点位置，相当于绕偏了 (0.5, 0.5) 像素的点转
// （图像变换按像素角点、亚像素坐标按像素中心，两套约定差半像素），偏差 = −(R(θ) − I)·(0.5, 0.5)，补回这一项（见待确认 23）
QPointF correctedRef(double dRow, double dCol, double dAngleRad) {
    const double dCosA = std::cos(dAngleRad);
    const double dSinA = std::sin(dAngleRad);
    return {dCol + (0.5 * dCosA + 0.5 * dSinA - 0.5), dRow + (-0.5 * dSinA + 0.5 * dCosA - 0.5)};
}

// 20261119 ZJH 模板顶层的轮廓点数（金字塔顶层点太多时，大角度范围找起来很慢）
Hlong topLevelPoints(HShapeModel& model, Hlong nLevels) {
    const HXLDCont hoTop = model.GetShapeModelContours(nLevels);
    Hlong nPoints = 0;
    for (Hlong i = 1; i <= hoTop.CountObj(); ++i) {
        HTuple htRows, htCols;
        hoTop.SelectObj(i).GetContourXld(&htRows, &htCols);
        nPoints += htRows.Length();
    }
    return nPoints;
}

// 20261119 ZJH 模板的金字塔层数；pMinContrast 非空时顺带给出最低对比度
Hlong modelLevels(HShapeModel& model, Hlong* pMinContrast = nullptr) {
    double dAngleStart = 0, dAngleExtent = 0, dAngleStep = 0, dScaleMin = 0, dScaleMax = 0, dScaleStep = 0;
    HString strMetric;
    Hlong nMinContrast = 0;
    const Hlong nLevels = model.GetShapeModelParams(&dAngleStart, &dAngleExtent, &dAngleStep, &dScaleMin, &dScaleMax,
                                                    &dScaleStep, &strMetric, &nMinContrast);
    if (pMinContrast) {
        *pMinContrast = nMinContrast;
    }
    return nLevels;
}

// 20261119 ZJH 训练图上找一次的结果
struct TrialFind {
    bool bFound = false;
    double dRow = 0, dCol = 0, dAngle = 0, dScore = 0;
    double dMs = 0;
};
TrialFind trialFind(HShapeModel& model, const HImage& hoImage, double dRange) {
    TrialFind trial;
    QElapsedTimer timer;
    timer.start();
    HTuple htRow, htCol, htAngle, htScore;
    model.FindShapeModel(hoImage, -dRange, 2 * dRange, 0.5, 1, 0.5, "least_squares_very_high", 0, 0.9, &htRow, &htCol,
                         &htAngle, &htScore);
    trial.dMs = timer.nsecsElapsed() / 1e6;
    if (htScore.Length() >= 1) {
        trial = {true, htRow[0].D(), htCol[0].D(), htAngle[0].D(), htScore[0].D(), trial.dMs};
    }
    return trial;
}

// 20261119 ZJH 错位副本复核：把训练图挪半个顶层格子（2^(层数-1)/2 像素）再找，还能在挪过去的地方找到才算稳。
// 层数多了顶层格子粗，原图上找得回、挪一点就丢的模板，在生产图上会时找时丢
bool survivesMisaligned(HShapeModel& model, const HImage& hoImage, double dRange, Hlong nLevels, const TrialFind& ref) {
    const double dShift = std::ldexp(1.0, static_cast<int>(nLevels) - 1) / 2;  // 20261119 ZJH 半个顶层格子
    HHomMat2D hoHom;
    hoHom = hoHom.HomMat2dTranslate(dShift, dShift);
    const HImage hoShifted = hoImage.AffineTransImage(hoHom, "bilinear", "false");
    const TrialFind moved = trialFind(model, hoShifted, dRange);
    return moved.bFound && std::hypot(moved.dRow - ref.dRow - dShift, moved.dCol - ref.dCol - dShift) <= 1.0 &&
           moved.dScore >= 0.85 * ref.dScore;
}

// 20261119 ZJH 模板存成字节
QByteArray serializeModel(HShapeModel& model) {
    Hlong nSize = 0;
    const HSerializedItem hoItem = model.SerializeShapeModel();
    const void* pData = hoItem.GetSerializedItemPtr(&nSize);
    return QByteArray(static_cast<const char*>(pData), static_cast<qsizetype>(nSize));
}

// 20261119 ZJH 角度规整到对称周期里离 0 最近的那个（周期 0 表示不对称）
double normalizeSymmetric(double dAngleDeg, double dPeriodDeg) {
    if (dPeriodDeg <= 0) {
        return dAngleDeg;
    }
    return dAngleDeg - dPeriodDeg * std::round(dAngleDeg / dPeriodDeg);
}

}  // namespace

ShapeTool::ShapeTool() = default;
ShapeTool::~ShapeTool() = default;

// 20261119 ZJH 参数声明
QList<ParamDecl> ShapeTool::params() const {
    return {
        {QStringLiteral("box"),
         QStringLiteral("训练框"),
         QStringLiteral("框住要学的工件；点〔框住整件〕可自动套上"),
         QStringLiteral("px"),
         ParamKind::Geometry,
         rectNode({450, 290, 320, 220}),
         0,
         0,
         {}},
        {QStringLiteral("origin"),
         QStringLiteral("定位点"),
         QStringLiteral("后面的工具以这个点为原点跟着工件走；可在图上拖动，改了要重新训练"),
         QStringLiteral("px"),
         ParamKind::Geometry,
         JsonNode(),
         0,
         0,
         {}},
        {QStringLiteral("search"),
         QStringLiteral("搜索范围"),
         QStringLiteral("只在这个范围里找工件；宽为 0 表示全图"),
         QStringLiteral("px"),
         ParamKind::Geometry,
         rectNode({0, 0, 0, 0}),
         0,
         0,
         {}},
        {QStringLiteral("minScore"),
         QStringLiteral("最低分数"),
         QStringLiteral("匹配分数低于这个值就算没找到；0.5~0.8 之间常用"),
         QString(),
         ParamKind::Number,
         JsonNode::number(0.6),
         0.1,
         1.0,
         {}},
        {QStringLiteral("angleRange"),
         QStringLiteral("角度范围"),
         QStringLiteral("工件可能转动的最大角度（正负都算）；件在图里会转一大圈的要设 180，"
                        "不然真的那个转出范围找不到，可能认到形状相近的别处"),
         QStringLiteral("°"),
         ParamKind::Number,
         JsonNode::number(15),
         0,
         180,
         {}},
        {QStringLiteral("minCorr"),
         QStringLiteral("最低灰度相似度"),
         QStringLiteral("轮廓找到后再看框里的灰度像不像训练图（1 = 一模一样）；低于它算没找到，"
                        "防止认到形状相近的别处（比如短亮线认到圆环亮边上）；0 表示不查"),
         QString(),
         ParamKind::Number,
         JsonNode::number(0.8),
         0,
         1.0,
         {}},
        {QStringLiteral("refine"),
         QStringLiteral("灰度精修"),
         QStringLiteral("在轮廓找到的位置上再按灰度细调位置和角度，亚像素精度更高；图很糊、很脏时可以关掉试试"),
         QString(),
         ParamKind::Bool,
         JsonNode::boolean(true),
         0,
         0,
         {}},
        {QStringLiteral("trained"),
         QStringLiteral("已训练"),
         QStringLiteral("训练后自动置上；换了训练框、定位点或品种后要重新训练"),
         QString(),
         ParamKind::Bool,
         JsonNode::boolean(false),
         0,
         0,
         {}},
    };
}

// 20261119 ZJH 输出项
QList<ItemDecl> ShapeTool::items() const {
    // 20261119 ZJH 灰度相似度不做输出项：判定对没设过的项缺省要判，加一项会让已有方案的判定全变“还没定上下限”
    return {{QStringLiteral("score"), QStringLiteral("分数"), QString()}};
}

// 20261119 ZJH 按钮
QList<ToolAction> ShapeTool::actions() const {
    return {{QStringLiteral("fitbox"), QStringLiteral("框住整件"),
             QStringLiteral("把训练框自动套到钉住的图里最大的工件上")},
            {QStringLiteral("train"), QStringLiteral("训练"), QStringLiteral("用钉住的图学模板")}};
}

// 20261119 ZJH 取缓存的模板
HShapeModel* ShapeTool::model(const QByteArray& baModel) {
    // 20261119 ZJH 同一份字节（共享的同一块或内容相同）：直接用缓存
    if (m_pModel && (baModel.constData() == m_baCached.constData() || baModel == m_baCached)) {
        return m_pModel.get();
    }
    auto pModel = std::make_unique<HShapeModel>();
    // 20261119 ZJH 从字节反序列化（拷贝一份给 HALCON）
    const HSerializedItem hoItem(const_cast<char*>(baModel.constData()), baModel.size(), "true");
    pModel->DeserializeShapeModel(hoItem);
    m_pModel = std::move(pModel);
    m_baCached = baModel;
    return m_pModel.get();
}

// 20261119 ZJH 取缓存的灰度模板；没有或坏了返回空
const GrayTemplate* ShapeTool::grayTemplate(const QByteArray& baGray) {
    if (baGray.isEmpty()) {
        return nullptr;
    }
    // 20261119 ZJH 同一份字节：直接用缓存
    if (m_pGray && (baGray.constData() == m_baGrayCached.constData() || baGray == m_baGrayCached)) {
        return m_pGray.get();
    }
    auto pGray = std::make_unique<GrayTemplate>();
    // 20261119 ZJH 坏了：不精修（照常用轮廓匹配的结果），日志里记一笔
    if (!GrayTemplate::deserialize(baGray, *pGray)) {
        qCWarning(lcCore) << "轮廓匹配：灰度模板文件坏了，这次不精修";
        return nullptr;
    }
    m_pGray = std::move(pGray);
    m_baGrayCached = baGray;
    return m_pGray.get();
}

// 20261119 ZJH 动作
ToolResult ShapeTool::doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                               const QList<QList<ToolRun>>&) {
    // 20261119 ZJH 训练
    if (strKey == QStringLiteral("train")) {
        return train(ctx, params);
    }
    // 20261119 ZJH 不认识的按钮
    if (strKey != QStringLiteral("fitbox")) {
        return ToolResult::failure(tool_status::s_nCalcFailed, QStringLiteral("没有“%1”这个按钮").arg(strKey));
    }
    return guardedHalcon([&]() -> ToolResult {
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult result;
        // 20261119 ZJH 没图
        if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
            return result;
        }
        Hlong nUsed = 0;
        // 20261119 ZJH 自动阈值分出亮的前景，取最大的一块
        const HRegion hoRegion =
            hoImage.BinaryThreshold("max_separability", "light", &nUsed).Connection().SelectShapeStd("max_area", 70);
        // 20261119 ZJH 一块也没有
        if (hoRegion.CountObj() < 1 || hoRegion.Area().D() < 100) {
            return ToolResult::failure(tool_status::s_nNotFound, QStringLiteral("图里没找到明显的工件"));
        }
        Hlong nR1 = 0, nC1 = 0, nR2 = 0, nC2 = 0;
        hoRegion.SmallestRectangle1(&nR1, &nC1, &nR2, &nC2);
        const double dMargin = 6;  // 20261119 ZJH 框外留一点边，轮廓不贴边
        const RectParam rect{(nC1 + nC2) / 2.0, (nR1 + nR2) / 2.0, (nC2 - nC1) + 1 + 2 * dMargin,
                             (nR2 - nR1) + 1 + 2 * dMargin};
        params.set(QStringLiteral("box"), rectNode(rect));
        params.set(QStringLiteral("origin"), pointNode(QPointF(rect.dX, rect.dY)));  // 20261119 ZJH 定位点放框中心
        params.set(QStringLiteral("trained"), JsonNode::boolean(false));             // 20261119 ZJH 框变了要重新训练
        return ToolResult{};
    });
}

// 20261119 ZJH 训练
ToolResult ShapeTool::train(const ToolContext& ctx, ParamSet& params) {
    return guardedHalcon([&]() -> ToolResult {
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult result;
        // 20261119 ZJH 没图
        if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
            return result;
        }
        const RectParam box = rectOf(params, QStringLiteral("box"));
        // 20261119 ZJH 训练框太小或出图
        if (box.dW < 8 || box.dH < 8 || !insideImage(box.dX - box.dW / 2, box.dY - box.dH / 2, nWidth, nHeight) ||
            !insideImage(box.dX + box.dW / 2, box.dY + box.dH / 2, nWidth, nHeight)) {
            return ToolResult::failure(tool_status::s_nOutOfImage, QStringLiteral("训练框太小或跑到图外面了"));
        }
        const QPointF ptOrigin = pointOf(params, QStringLiteral("origin"), QPointF(box.dX, box.dY));
        HRegion hoBox;
        hoBox.GenRectangle1(box.dY - box.dH / 2, box.dX - box.dW / 2, box.dY + box.dH / 2, box.dX + box.dW / 2);
        const HImage hoTrain = hoImage.ReduceDomain(hoBox);
        const double dRange = params.number(QStringLiteral("angleRange"), 15) * s_dDegToRad;
        QElapsedTimer timerBudget;  // 20261119 ZJH 训练里额外提速步骤的总时限
        timerBudget.start();
        // 20261119 ZJH 形状模板：层数、角度步长、对比度先自动；不删模板点；区分极性
        auto pModel = std::make_unique<HShapeModel>();
        pModel->CreateShapeModel(hoTrain, "auto", -dRange, 2 * dRange, "auto", "none", "use_polarity", "auto", "auto");
        // 20261119 ZJH 不用 SetShapeModelOrigin：实测转角时它的偏移和真实转心差约半像素（误差随角度变大）。
        // 改为保留 HALCON 的参考点（训练区域重心），记下它，运行时自己把定位点换算过去
        Hlong nLevels = modelLevels(*pModel);
        TrialFind trial;  // 20261119 ZJH 训练图上找一次的结果（位置、分数、耗时）
        // 20261119 ZJH ① 层数少、顶层点又多：自动选的层数在边很密的大图上会让角度搜索慢到几十秒（实测 9 秒一次），
        // 依次试 6、5、4 层，哪个先在训练图上把自己找回来、错位副本上也找得到就用哪个；都不行退回自动的
        if (nLevels < 4 && topLevelPoints(*pModel, nLevels) > s_nMaxTopPoints) {
            for (const Hlong nTry : {6, 5, 4}) {
                auto pDeeper = std::make_unique<HShapeModel>();
                try {
                    pDeeper->CreateShapeModel(hoTrain, nTry, -dRange, 2 * dRange, "auto", "none", "use_polarity",
                                              "auto", "auto");
                    pDeeper->SetShapeModelParam("timeout", 3000);  // 20261119 ZJH 试找最多等 3 秒
                    const TrialFind trialDeeper = trialFind(*pDeeper, hoImage, dRange);
                    const bool bStable =
                        trialDeeper.bFound && survivesMisaligned(*pDeeper, hoImage, dRange, nTry, trialDeeper);
                    qCInfo(lcCore) << "轮廓匹配：顶层点太多，试" << nTry << "层："
                                   << (trialDeeper.bFound ? "找回" : "找不回") << "，分数" << trialDeeper.dScore << "，"
                                   << trialDeeper.dMs << "ms，错位副本" << (bStable ? "稳" : "不稳");
                    if (bStable) {
                        pDeeper->SetShapeModelParam("timeout", -1);  // 20261119 ZJH 运行时再按整拍截止时间设
                        pModel = std::move(pDeeper);
                        nLevels = nTry;
                        trial = trialDeeper;
                        break;
                    }
                } catch (const HException& ex) {
                    // 20261119 ZJH 模板太小建不了这么多层、或试找超时：试下一个
                    qCInfo(lcCore) << "轮廓匹配：试" << nTry << "层不行，HALCON 错误码" << ex.ErrorCode();
                }
            }
        }
        if (!trial.bFound) {
            trial = trialFind(*pModel, hoImage, dRange);
        }
        // 20261119 ZJH 自动选的模板在训练图上找不回自己（纹理多、对比度低时会这样）：再试 4、3 层
        for (const Hlong nTry : {4, 3}) {
            if (trial.bFound) {
                break;
            }
            auto pOther = std::make_unique<HShapeModel>();
            try {
                pOther->CreateShapeModel(hoTrain, nTry, -dRange, 2 * dRange, "auto", "none", "use_polarity", "auto",
                                         "auto");
                const TrialFind trialOther = trialFind(*pOther, hoImage, dRange);
                qCInfo(lcCore) << "轮廓匹配：自动模板找不回自己，试" << nTry << "层："
                               << (trialOther.bFound ? "找回" : "找不回");
                if (trialOther.bFound) {
                    pModel = std::move(pOther);
                    nLevels = nTry;
                    trial = trialOther;
                }
            } catch (const HException& ex) {
                qCInfo(lcCore) << "轮廓匹配：试" << nTry << "层不行，HALCON 错误码" << ex.ErrorCode();
            }
        }
        // 20261119 ZJH 模板在训练图上都找不到
        if (!trial.bFound) {
            return ToolResult::failure(tool_status::s_nCalcFailed,
                                       QStringLiteral("模板在训练图上都找不到，换个训练框试试"));
        }
        // 20261119 ZJH ① 训练图上找一次太慢：多建一层（最多两次）、再试着抬高最低对比度；
        // 复核：还是同一处（0.5 像素内）、分数不低于原来的 85%、确实快了 30% 以上才采用
        const auto sameSpot = [&](const TrialFind& other) {
            return other.bFound && std::hypot(other.dRow - trial.dRow, other.dCol - trial.dCol) <= 0.5 &&
                   other.dScore >= 0.85 * trial.dScore && other.dMs < 0.7 * trial.dMs;
        };
        for (int nMore = 1; nMore <= 2 && trial.dMs > s_dSlowFindMs && timerBudget.elapsed() < 4000; ++nMore) {
            auto pDeeper = std::make_unique<HShapeModel>();
            try {
                pDeeper->CreateShapeModel(hoTrain, nLevels + 1, -dRange, 2 * dRange, "auto", "none", "use_polarity",
                                          "auto", "auto");
            } catch (const HException&) {
                break;  // 20261119 ZJH 模板太小建不了更多层：保留现在的
            }
            const TrialFind trialDeeper = trialFind(*pDeeper, hoImage, dRange);
            // 20261119 ZJH 没变好，或者错位副本上就丢：不加这一层
            if (!sameSpot(trialDeeper) || !survivesMisaligned(*pDeeper, hoImage, dRange, nLevels + 1, trialDeeper)) {
                break;
            }
            qCInfo(lcCore) << "轮廓匹配：多建一层" << nLevels + 1 << "，训练图上找一次" << trial.dMs << "->"
                           << trialDeeper.dMs << "ms";
            pModel = std::move(pDeeper);
            ++nLevels;
            trial = trialDeeper;
        }
        if (trial.dMs > s_dSlowFindMs && timerBudget.elapsed() < 4000) {
            Hlong nAutoContrast = 0;  // 20261119 ZJH 自动定的最低对比度
            modelLevels(*pModel, &nAutoContrast);
            const double dMinContrast = static_cast<double>(nAutoContrast);
            for (const double dTry : {10.0, 15.0, 20.0}) {
                if (dTry <= dMinContrast || timerBudget.elapsed() >= 4000) {
                    continue;
                }
                pModel->SetShapeModelParam("min_contrast", dTry);
                const TrialFind trialContrast = trialFind(*pModel, hoImage, dRange);
                // 20261119 ZJH 没变好：退回上一个值，不再往上抬
                if (!sameSpot(trialContrast)) {
                    pModel->SetShapeModelParam("min_contrast", dTry == 10.0 ? dMinContrast : dTry - 5.0);
                    break;
                }
                qCInfo(lcCore) << "轮廓匹配：最低对比度抬到" << dTry << "，训练图上找一次" << trial.dMs << "->"
                               << trialContrast.dMs << "ms";
                trial = trialContrast;
            }
        }
        params.setModel(s_strModelExt, serializeModel(*pModel));
        params.set(QStringLiteral("origin"), pointNode(ptOrigin));
        // 20261119 ZJH 模板参考点：不信“训练区域重心”这个说法（实测和 HALCON 报告的位置差零点几像素），
        // 直接在训练图上找一次，以 HALCON 报告的位置为准
        params.set(QStringLiteral("ref"),
                   pointNode(QPointF(trial.dCol, trial.dRow)));  // 20261119 ZJH 模板参考点（训练图上）
        params.set(QStringLiteral("trained"), JsonNode::boolean(true));
        params.set(QStringLiteral("imgW"), JsonNode::number(nWidth));  // 20261119 ZJH 记下训练图尺寸，运行时核对
        params.set(QStringLiteral("imgH"), JsonNode::number(nHeight));
        QStringList listNotes;  // 20261119 ZJH 训练成功时给人看的提醒
        // 20261119 ZJH ② 灰度模板：定位点、角度 0 时的局部坐标
        GrayTemplate tpl;
        QString strGrayErr;
        if (buildGrayTemplate(ctx.images.first().image, box.dX, box.dY, box.dW, box.dH, ptOrigin, s_dGraySigma,
                              s_nMaxGraySamples, tpl, strGrayErr)) {
            params.setModel(s_strGrayExt, tpl.serialize());
        } else {
            params.setModel(s_strGrayExt, QByteArray());
            listNotes << QStringLiteral("灰度精修用不了（%1），只按轮廓定位").arg(strGrayErr);
        }
        // 20261119 ZJH ④ 旋转对称：只在训练框附近找一圈，同一处、转过一个角度还能高分找到的，就是对称
        double dPeriodDeg = 0;
        {
            // 20261119 ZJH 参考点附近：至少一个顶层格子那么大（太小的话金字塔上层没有可搜的位置，一个也找不到）；
            // 训练时的角度范围比一个对称周期的一半还小时，HALCON 本来就不会转出另一个周期，测出来就是不对称
            HRegion hoNear;
            const double dHalf = std::ldexp(1.0, static_cast<int>(nLevels)) + 2;  // 20261119 ZJH 半边长
            hoNear.GenRectangle1(trial.dRow - dHalf, trial.dCol - dHalf, trial.dRow + dHalf, trial.dCol + dHalf);
            HTuple htRow, htCol, htAngle, htScore;
            pModel->FindShapeModel(hoImage.ReduceDomain(hoNear), -std::numbers::pi, 2 * std::numbers::pi,
                                   0.8 * trial.dScore, 8, 1.0, "least_squares", 0, 0.9, &htRow, &htCol, &htAngle,
                                   &htScore);
            for (Hlong i = 0; i < htScore.Length(); ++i) {
                // 20261119 ZJH 只看和自己在同一处（2 像素内）的
                if (std::hypot(htRow[i].D() - trial.dRow, htCol[i].D() - trial.dCol) > 2) {
                    continue;
                }
                const double dDeg =
                    std::abs(htAngle[i].D() - trial.dAngle) / s_dDegToRad;  // 20261119 ZJH 和自己差的角度
                const double dWrapped = std::min(dDeg, 360.0 - dDeg);
                // 20261119 ZJH 转了一个明显的角度还找得到：按 360/n 取最近的周期
                if (dWrapped > 10) {
                    for (const int n : {2, 3, 4, 6, 8}) {
                        if (std::abs(dWrapped - 360.0 / n) < 3 && (dPeriodDeg == 0 || 360.0 / n < dPeriodDeg)) {
                            dPeriodDeg = 360.0 / n;
                        }
                    }
                }
            }
        }
        params.set(QStringLiteral("symDeg"), JsonNode::number(dPeriodDeg));
        // 20261119 ZJH ⑤ 干扰物：图里除自己以外最像它的东西的分数
        {
            HTuple htRow, htCol, htAngle, htScore;
            pModel->SetShapeModelParam("timeout", 2000);  // 20261119 ZJH 只是提醒，不值得等太久
            try {
                pModel->FindShapeModel(hoImage, -dRange, 2 * dRange, 0.3, 4, 0.5, "none", 0, 0.9, &htRow, &htCol,
                                       &htAngle, &htScore);
            } catch (const HException&) {
                // 20261119 ZJH 超时就不测了
            }
            double dDistractor = 0;  // 20261119 ZJH 最像的干扰物分数
            for (Hlong i = 0; i < htScore.Length(); ++i) {
                if (std::hypot(htRow[i].D() - trial.dRow, htCol[i].D() - trial.dCol) > std::min(box.dW, box.dH) / 2) {
                    dDistractor = std::max(dDistractor, htScore[i].D());
                }
            }
            const double dMinScore = params.number(QStringLiteral("minScore"), 0.6);
            if (dDistractor > 0 && dMinScore <= dDistractor + 0.05) {
                listNotes << QStringLiteral("图里有个像它的东西，分数 %1；最低分数（现在 %2）要比它高，不然可能认错")
                                 .arg(dDistractor, 0, 'f', 2)
                                 .arg(dMinScore, 0, 'f', 2);
            }
        }
        ToolResult resultRun = run(ctx, params);  // 20261119 ZJH 训练完在同一张图上找一次，画出轮廓和定位点
        // 20261119 ZJH 成功时提醒放在原因里，界面当一句提示显示
        if (resultRun.ok() && !listNotes.isEmpty()) {
            resultRun.strReason = listNotes.join(QStringLiteral("；"));
        }
        return resultRun;
    });
}

// 20261119 ZJH 运行
ToolResult ShapeTool::run(const ToolContext& ctx, const ParamSet& params) {
    return guardedHalcon([&]() -> ToolResult {
        const QByteArray baModel = params.models().value(s_strModelExt);
        // 20261119 ZJH 没训练：模板是从别的品种复制来的要说清楚
        if (!params.boolean(QStringLiteral("trained"))) {
            return ToolResult::failure(tool_status::s_nNotTrained,
                                       baModel.isEmpty()
                                           ? QStringLiteral("还没训练")
                                           : QStringLiteral("模板是别的品种训的，要在这个品种上重新训练"));
        }
        // 20261119 ZJH 标着训练过但模板文件没了
        if (baModel.isEmpty()) {
            return ToolResult::failure(tool_status::s_nNotTrained, QStringLiteral("模板文件丢了，要重新训练"));
        }
        HImage hoImage;
        int nWidth = 0, nHeight = 0;
        ToolResult result;
        // 20261119 ZJH 没图
        if (!firstImage(ctx, hoImage, nWidth, nHeight, result)) {
            return result;
        }
        // 20261119 ZJH 图尺寸和训练时不一样
        const int nTrainW = static_cast<int>(params.number(QStringLiteral("imgW")));
        const int nTrainH = static_cast<int>(params.number(QStringLiteral("imgH")));
        if (nTrainW > 0 && (nTrainW != nWidth || nTrainH != nHeight)) {
            return ToolResult::failure(
                tool_status::s_nBadImage,
                QStringLiteral("图是 %1×%2，训练时是 %3×%4").arg(nWidth).arg(nHeight).arg(nTrainW).arg(nTrainH));
        }
        HImage hoSearch = hoImage;
        const RectParam search = rectOf(params, QStringLiteral("search"));
        // 20261119 ZJH ⑤ 设了搜索范围：裁到图内再找；和图完全不相交才报 −105
        if (search.dW > 0 && search.dH > 0) {
            const double dL = std::max(0.0, search.dX - search.dW / 2);
            const double dT = std::max(0.0, search.dY - search.dH / 2);
            const double dR = std::min(nWidth - 1.0, search.dX + search.dW / 2);
            const double dB = std::min(nHeight - 1.0, search.dY + search.dH / 2);
            if (dR <= dL || dB <= dT) {
                return ToolResult::failure(tool_status::s_nOutOfImage, QStringLiteral("搜索范围整个在图外面"));
            }
            HRegion hoRect;
            hoRect.GenRectangle1(dT, dL, dB, dR);
            hoSearch = hoImage.ReduceDomain(hoRect);
        }
        HShapeModel* pModel = model(baModel);
        pModel->SetShapeModelParam("timeout", remainingMs(ctx));  // 20261119 ZJH 到整拍截止时间 HALCON 自己停
        const double dRange = params.number(QStringLiteral("angleRange"), 15) * s_dDegToRad;
        const double dMinScore = params.number(QStringLiteral("minScore"), 0.6);
        HTuple htRow, htCol, htAngle, htScore;
        try {
            // 20261119 ZJH ③ 多要几个候选，分数相近的再按灰度比；最小二乘亚像素取最高精度
            pModel->FindShapeModel(hoSearch, -dRange, 2 * dRange, dMinScore, 8, 0.5, "least_squares_very_high", 0, 0.5,
                                   &htRow, &htCol, &htAngle, &htScore);
        } catch (const HException& ex) {
            // 20261119 ZJH HALCON 超时（9400）按 −4 报，说清楚怎么改；其余照常交给守卫转 −107
            if (ex.ErrorCode() == H_ERR_TIMEOUT) {
                return ToolResult::failure(
                    tool_status::s_nTimeout,
                    QStringLiteral("找模板超时：把搜索范围缩小、角度范围改小，或者把最低分数调高"));
            }
            throw;
        }
        // 20261119 ZJH 没找到
        if (htScore.Length() < 1) {
            return ToolResult::failure(tool_status::s_nNotFound,
                                       QStringLiteral("没找到工件（分数都低于 %1）").arg(dMinScore, 0, 'f', 2));
        }
        const QPointF ptRefTrain = pointOf(params, QStringLiteral("ref"), QPointF());
        const QPointF ptOriginTrain = pointOf(params, QStringLiteral("origin"), ptRefTrain);
        // 20261119 ZJH 灰度模板：候选认人和精修都要（关了精修也用它认人）
        const GrayTemplate* pGray = grayTemplate(params.models().value(s_strGrayExt));
        const Image& img = ctx.images.first().image;
        // 20261119 ZJH 每个候选：轮廓给的定位点位姿和分数
        struct Candidate {
            Pose2D pose;
            double dScore = 0;
        };
        QList<Candidate> listCands;
        for (Hlong i = 0; i < htScore.Length(); ++i) {
            // 20261119 ZJH 只比分数和最好的差不多的
            if (htScore[i].D() < htScore[0].D() - s_dTieScore) {
                continue;
            }
            const double dAngleRad = htAngle[i].D();
            const QPointF ptRef = correctedRef(htRow[i].D(), htCol[i].D(), dAngleRad);  // 20261119 ZJH 参考点（已修正）
            const Pose2D poseRef{ptRef.x(), ptRef.y(), dAngleRad / s_dDegToRad};
            // 20261119 ZJH 定位点：训练时相对参考点的位置，跟着找到的位姿转过去
            const QPointF ptOrigin = poseToImage(poseRef, ptOriginTrain - ptRefTrain);
            listCands.append({Pose2D{ptOrigin.x(), ptOrigin.y(), poseRef.dAngleDeg}, htScore[i].D()});
        }
        // 20261119 ZJH ③ 只有一个就是它；几个分数相近的：挑整框灰度最像的
        int nBest = 0;
        if (listCands.size() > 1 && pGray && !pGray->vecBoxU.empty()) {
            double dBestCorr = -2;
            for (int i = 0; i < listCands.size(); ++i) {
                const double dCorr = boxCorrelation(img, *pGray, listCands[i].pose);
                if (dCorr > dBestCorr) {
                    dBestCorr = dCorr;
                    nBest = i;
                }
            }
        }
        Candidate best = listCands[nBest];
        // 20261119 ZJH ② 灰度精修：没收敛、发散就保留轮廓的结果
        if (pGray && params.boolean(QStringLiteral("refine"), true)) {
            const RefineResult refined = refineGrayPose(img, *pGray, best.pose);
            if (refined.bOk) {
                best.pose = refined.pose;
            }
        }
        // 20261119 ZJH ④ 对称的标记：角度规整到离 0 最近的那一个周期
        best.pose.dAngleDeg = normalizeSymmetric(best.pose.dAngleDeg, params.number(QStringLiteral("symDeg")));
        // 20261119 ZJH ⑥ 灰度相似度：整个训练框的灰度和训练图的相关系数。轮廓像、灰度不像的多半认错了地方，
        // 报没找到（失败不能报成成功）；旧方案没有灰度模板时这一项无效、不查
        const double dCorr = pGray && !pGray->vecBoxU.empty() ? boxCorrelation(img, *pGray, best.pose) : qQNaN();
        const double dMinCorr = params.number(QStringLiteral("minCorr"), 0.8);
        if (!std::isnan(dCorr) && dMinCorr > 0 && dCorr < dMinCorr) {
            ToolResult failed = ToolResult::failure(
                tool_status::s_nNotFound,
                QStringLiteral(
                    "轮廓像但框里的灰度不像（相似度 %1，低于 %2），多半认到了别处；件转得多的话把角度范围设大")
                    .arg(dCorr, 0, 'f', 2)
                    .arg(dMinCorr, 0, 'f', 2));
            return failed;
        }
        result.pose = best.pose;
        result.listItems.append({QStringLiteral("score"), best.dScore, true, QStringLiteral("分数"), QString()});
        // 20261119 ZJH 轮廓画在最终位姿上：参考点按定位点换算回去
        const QPointF ptRefNow = poseToImage(best.pose, ptRefTrain - ptOriginTrain);
        appendContours(*pModel, ptRefNow.y(), ptRefNow.x(), best.pose.dAngleDeg * s_dDegToRad, result.listGraphics);
        Graphic cross;  // 20261119 ZJH 定位点十字
        cross.eKind = Graphic::Kind::Cross;
        cross.pt1 = QPointF(best.pose.dX, best.pose.dY);
        cross.dRadius = 12;
        result.listGraphics.append(cross);
        return result;
    });
}

}  // namespace gw
