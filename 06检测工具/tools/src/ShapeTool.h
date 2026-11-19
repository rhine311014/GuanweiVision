// 20261119 ZJH 轮廓匹配（定位工具，docs/03 第 2 节）：形状模板
// 参数：训练框 box、定位点 origin（训练时的图像坐标）、搜索范围 search（w 为 0 表示全图）、最低分数、角度范围
// 按钮：框住整件（把训练框套到钉图里最大的前景块上）、训练（训练后右栏显示模板缩略图）
// 输出：位姿（定位点、角度）、分数；图上画模板轮廓和定位点十字
// 训练时另存一份灰度模板（.grf），运行时在轮廓的结果上做灰度精修（见 GrayRefine.h）
#pragma once

#include <QByteArray>
#include <memory>

#include "gw/core/Tool.h"

namespace HalconCpp {
class HShapeModel;
}

namespace gw {

struct GrayTemplate;

class ShapeTool : public ITool {
public:
    ShapeTool();
    ~ShapeTool() override;

    QString type() const override { return QStringLiteral("shape"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    bool isLocator() const override { return true; }
    ToolResult train(const ToolContext& ctx, ParamSet& params) override;
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
    QList<ToolAction> actions() const override;
    ToolResult doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                        const QList<QList<ToolRun>>& listHistory) override;

private:
    // 20261119 ZJH 取（或从模板文件反序列化并缓存）形状模板；失败返回空
    HalconCpp::HShapeModel* model(const QByteArray& baModel);
    // 20261119 ZJH 取（或从灰度模板文件读出并缓存）灰度模板；没有或坏了返回空
    const GrayTemplate* grayTemplate(const QByteArray& baGray);

    QByteArray m_baCached;                             // 20261119 ZJH 缓存的模板字节（隐式共享，比地址就知道变没变）
    std::unique_ptr<HalconCpp::HShapeModel> m_pModel;  // 20261119 ZJH 缓存的模板
    QByteArray m_baGrayCached;                         // 20261119 ZJH 缓存的灰度模板字节
    std::unique_ptr<GrayTemplate> m_pGray;             // 20261119 ZJH 缓存的灰度模板
};

}  // namespace gw
