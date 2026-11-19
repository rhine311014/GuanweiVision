// 20261119 ZJH 模板匹配实现
#include "ShapeTool.h"

#include <cmath>
#include <numbers>

#include "HalconGuard.h"
#include "HalconSupport.h"

namespace gw {

using namespace HalconCpp;

namespace {

const QString s_strModelExt = QStringLiteral("shm");  // 20261119 ZJH 模板文件扩展名
constexpr double s_dDegToRad = std::numbers::pi / 180.0;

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
    hoHom.VectorAngleToRigid(0, 0, 0, dRow, dCol, dAngleRad);  // 20261119 ZJH 模板坐标（以定位点为原点）-> 图像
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
         QStringLiteral("工件可能转动的最大角度（正负都算）"),
         QStringLiteral("°"),
         ParamKind::Number,
         JsonNode::number(15),
         0,
         180,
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
        const double dRange = params.number(QStringLiteral("angleRange"), 15) * s_dDegToRad;
        HShapeModel hoModel;
        // 20261119 ZJH 形状模板：层数、角度步长、对比度自动；不删模板点；区分极性
        hoModel.CreateShapeModel(hoImage.ReduceDomain(hoBox), "auto", -dRange, 2 * dRange, "auto", "none",
                                 "use_polarity", "auto", "auto");
        // 20261119 ZJH 不用 SetShapeModelOrigin：实测转角时它的偏移和真实转心差约半像素（误差随角度变大）。
        // 改为保留 HALCON 的参考点（训练区域重心），记下它，运行时自己把定位点换算过去
        Hlong nSize = 0;
        const HSerializedItem hoItem = hoModel.SerializeShapeModel();
        const void* pData = hoItem.GetSerializedItemPtr(&nSize);
        const QByteArray baModel(static_cast<const char*>(pData), static_cast<qsizetype>(nSize));
        params.setModel(s_strModelExt, baModel);
        params.set(QStringLiteral("origin"), pointNode(ptOrigin));
        // 20261119 ZJH 模板参考点：不信“训练区域重心”这个说法（实测和 HALCON 报告的位置差零点几像素），
        // 直接在训练图上找一次，以 HALCON 报告的位置为准
        HTuple htRow, htCol, htAngle, htScore;
        hoModel.FindShapeModel(hoImage, -dRange, 2 * dRange, 0.5, 1, 0.5, "least_squares_very_high", 0, 0.9, &htRow,
                               &htCol, &htAngle, &htScore);
        if (htScore.Length() < 1) {
            return ToolResult::failure(tool_status::s_nCalcFailed,
                                       QStringLiteral("模板在训练图上都找不到，换个训练框试试"));
        }
        params.set(QStringLiteral("ref"),
                   pointNode(QPointF(htCol[0].D(), htRow[0].D())));  // 20261119 ZJH 模板参考点（训练图上）
        params.set(QStringLiteral("trained"), JsonNode::boolean(true));
        params.set(QStringLiteral("imgW"), JsonNode::number(nWidth));  // 20261119 ZJH 记下训练图尺寸，运行时核对
        params.set(QStringLiteral("imgH"), JsonNode::number(nHeight));
        return run(ctx, params);  // 20261119 ZJH 训练完在同一张图上找一次，画出轮廓和定位点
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
        // 20261119 ZJH 设了搜索范围：只在范围里找；范围出图报 −105
        if (search.dW > 0 && search.dH > 0) {
            if (!insideImage(search.dX - search.dW / 2, search.dY - search.dH / 2, nWidth, nHeight) ||
                !insideImage(search.dX + search.dW / 2, search.dY + search.dH / 2, nWidth, nHeight)) {
                return ToolResult::failure(tool_status::s_nOutOfImage, QStringLiteral("搜索范围跑到图外面了"));
            }
            HRegion hoRect;
            hoRect.GenRectangle1(search.dY - search.dH / 2, search.dX - search.dW / 2, search.dY + search.dH / 2,
                                 search.dX + search.dW / 2);
            hoSearch = hoImage.ReduceDomain(hoRect);
        }
        HShapeModel* pModel = model(baModel);
        pModel->SetShapeModelParam("timeout", remainingMs(ctx));  // 20261119 ZJH 到整拍截止时间 HALCON 自己停
        const double dRange = params.number(QStringLiteral("angleRange"), 15) * s_dDegToRad;
        const double dMinScore = params.number(QStringLiteral("minScore"), 0.6);
        HTuple htRow, htCol, htAngle, htScore;
        try {
            // 20261119 ZJH 只要最好的一个；最小二乘亚像素取最高精度（规格要求位置 ≤ 0.1 px）
            pModel->FindShapeModel(hoSearch, -dRange, 2 * dRange, dMinScore, 1, 0.5, "least_squares_very_high", 0, 0.5,
                                   &htRow, &htCol, &htAngle, &htScore);
        } catch (const HException& ex) {
            // 20261119 ZJH HALCON 超时（9400）按 −4 报，其余照常交给守卫转 −107
            if (ex.ErrorCode() == H_ERR_TIMEOUT) {
                return ToolResult::failure(tool_status::s_nTimeout, QStringLiteral("找模板超时"));
            }
            throw;
        }
        // 20261119 ZJH 没找到
        if (htScore.Length() < 1) {
            return ToolResult::failure(tool_status::s_nNotFound,
                                       QStringLiteral("没找到工件（分数都低于 %1）").arg(dMinScore, 0, 'f', 2));
        }
        const double dAngleRad = htAngle[0].D();
        // 20261119 ZJH 修正 HALCON 的半像素转心偏差：实测 find_shape_model 报的参考点位置，相当于绕偏了 (0.5, 0.5) 像素的点转
        // （图像变换按像素角点、亚像素坐标按像素中心，两套约定差半像素），偏差 = −(R(θ) − I)·(0.5, 0.5)，
        // 8° 时约 0.1 像素、随角度线性变大；不修正时 ±10° 达不到规格的 0.1 像素。补回这一项（见 docs/待确认.md）
        const double dCosA = std::cos(dAngleRad);
        const double dSinA = std::sin(dAngleRad);
        const double dRow =
            htRow[0].D() + (-0.5 * dSinA + 0.5 * dCosA - 0.5);  // 20261119 ZJH 参考点找到的位置（已修正）
        const double dCol = htCol[0].D() + (0.5 * dCosA + 0.5 * dSinA - 0.5);
        // 20261119 ZJH 定位点：训练时相对参考点的位置，跟着找到的位姿转过去
        const QPointF ptRef = pointOf(params, QStringLiteral("ref"), QPointF(dCol, dRow));
        const QPointF ptOriginTrain = pointOf(params, QStringLiteral("origin"), ptRef);
        const Pose2D poseRef{dCol, dRow, dAngleRad / s_dDegToRad};
        const QPointF ptOrigin = poseToImage(poseRef, ptOriginTrain - ptRef);
        result.pose = Pose2D{ptOrigin.x(), ptOrigin.y(), poseRef.dAngleDeg};
        result.listItems.append({QStringLiteral("score"), htScore[0].D(), true, QStringLiteral("分数"), QString()});
        appendContours(*pModel, dRow, dCol, dAngleRad, result.listGraphics);
        Graphic cross;  // 20261119 ZJH 定位点十字
        cross.eKind = Graphic::Kind::Cross;
        cross.pt1 = ptOrigin;
        cross.dRadius = 12;
        result.listGraphics.append(cross);
        return result;
    });
}

}  // namespace gw
