// 20261119 ZJH 模板匹配（定位工具，docs/03 第 2 节）：形状模板
// 参数：训练框 box、定位点 origin（训练时的图像坐标）、搜索范围 search（w 为 0 表示全图）、最低分数、角度范围
// 按钮：框住整件（把训练框套到钉图里最大的前景块上）、训练（训练后右栏显示模板缩略图）
// 输出：位姿（定位点、角度）、分数；图上画模板轮廓和定位点十字
#pragma once

#include <QByteArray>
#include <memory>

#include "gw/core/Tool.h"

namespace HalconCpp {
class HShapeModel;
}

namespace gw {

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

    QByteArray m_baCached;                             // 20261119 ZJH 缓存的模板字节（隐式共享，比地址就知道变没变）
    std::unique_ptr<HalconCpp::HShapeModel> m_pModel;  // 20261119 ZJH 缓存的模板
};

}  // namespace gw
