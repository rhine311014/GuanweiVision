// 20261119 ZJH 轮廓匹配（定位工具，docs/03 第 2 节）：形状模板
// 参数：训练框 box、定位点 origin（训练时的图像坐标）、搜索范围 search（w 为 0 表示全图）、画笔掩模 mask、
//       匹配方式（形状 / 灰度）、最低分数、角度范围、最低灰度相似度、灰度精修；
//       更多参数（缺省自动）：角度中心、极性、缩放、金字塔层数、对比度、最低对比度、贪婪度、亚像素
// 按钮：框住整件（把训练框套到钉图里最大的前景块上）、训练（训练后右栏显示模板缩略图）
// 输出：位姿（定位点、角度）、分数；图上画模板轮廓（灰度匹配画找到的框）和定位点十字
// 训练时另存一份灰度模板（.grf），运行时在轮廓的结果上做灰度精修（见 GrayRefine.h）
#pragma once

#include <QByteArray>
#include <memory>

#include "gw/core/Tool.h"
#include "gw/tools/ModelContours.h"

namespace gw {

struct GrayTemplate;
class ShapeMatcher;

class ShapeTool : public ITool {
public:
    ShapeTool();
    ~ShapeTool() override;

    QString type() const override { return QStringLiteral("shape"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    bool isLocator() const override { return true; }
    // 20261122 ZJH 跟随前面定位工具的是搜索范围（search 里的 x、y、a）；训练框只在钉图上用，不跟随。全图找时不跟随
    FrameKeys frameKeys() const override {
        return {QStringLiteral("x"), QStringLiteral("y"), QStringLiteral("a"), QStringLiteral("search")};
    }
    ToolResult train(const ToolContext& ctx, ParamSet& params) override;
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
    QList<ToolAction> actions() const override;
    ToolResult doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                        const QList<QList<ToolRun>>& listHistory) override;

private:
    // 20261120 ZJH 取（或从模板文件反序列化并缓存）模板；坏了返回空
    ShapeMatcher* matcher(const ParamSet& params);
    ShapeMatcher* fastMatcher(const ParamSet& params);   // 20261120 ZJH 自动优化的快模板；没有返回空
    ShapeMatcher* scaleMatcher(const ParamSet& params);  // 20261120 ZJH 自动量大小用的带缩放模板；没有返回空
    // 20261119 ZJH 取（或从灰度模板文件读出并缓存）灰度模板；没有或坏了返回空
    const GrayTemplate* grayTemplate(const QByteArray& baGray);

    QByteArray m_baCached;                          // 20261119 ZJH 缓存的模板字节（隐式共享，比地址就知道变没变）
    QString m_strKindCached;                        // 20261120 ZJH 缓存的模板种类（形状 / 灰度）
    std::unique_ptr<ShapeMatcher> m_pMatcher;       // 20261120 ZJH 缓存的模板
    std::unique_ptr<ShapeMatcher> m_pFastMatcher;   // 20261120 ZJH 缓存的快模板（自动优化挑的）
    QByteArray m_baFastCached;                      // 20261120 ZJH 快模板缓存对应的字节
    std::unique_ptr<ShapeMatcher> m_pScaleMatcher;  // 20261120 ZJH 缓存的量大小模板
    QByteArray m_baScaleCached;                     // 20261120 ZJH 量大小模板缓存对应的字节
    QByteArray m_baGrayCached;                      // 20261119 ZJH 缓存的灰度模板字节
    std::unique_ptr<GrayTemplate> m_pGray;          // 20261119 ZJH 缓存的灰度模板
};

}  // namespace gw
