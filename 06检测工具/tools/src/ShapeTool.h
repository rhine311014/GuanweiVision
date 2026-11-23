// 20261119 ZJH 轮廓匹配（定位工具，docs/03 第 2 节）：形状模板
// 参数：训练框 box、定位点 origin（训练时的图像坐标）、搜索范围 search（w 为 0 表示全图）、画笔掩模 mask、
//       匹配方式（形状 / 灰度）、最低分数、角度范围、最低灰度相似度、灰度精修；
//       更多参数（缺省自动）：角度中心、极性、缩放、金字塔层数、对比度、最低对比度、贪婪度、亚像素
// 按钮：框住整件（把训练框套到钉图里最大的前景块上）、训练（训练后右栏显示模板缩略图）
// 输出：位姿（定位点、角度）、分数；图上画模板轮廓（灰度匹配画找到的框）和定位点十字
// 训练时另存一份灰度模板（.grf），运行时在轮廓的结果上做灰度精修（见 GrayRefine.h）
// 20261123 ZJH 多模板（「模板几个」= 多个依次试，最多 4 个）：最外层放的是正在改的那个模板（modelEdit 号）的训练框、
// 定位点、掩模和训练结果，别的模板的存在 otherModels 里（{slot, params}），模板文件前面加 m<号>；搜索范围、
// 角度范围这些设置大家共用。运行时按号依次试，哪个先过关用哪个，输出项「模板号」
#pragma once

#include <QByteArray>
#include <memory>
#include <vector>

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
    bool isTrained(const JsonNode& stored) const override;  // 20261123 ZJH 多模板时有一个训练过就算
    // 20261123 ZJH 多模板（选了多个依次试、两个以上）时位姿变了不换算后面的框
    bool rebaseFollowersOnPoseChange(const JsonNode& stored) const override;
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
    // 20261123 ZJH 一件找到的东西：定位点位姿、分数、它的图形在结果 listGraphics 里的范围 [nFrom, nTo)
    struct Instance {
        Pose2D pose;
        double dScore = 0;
        qsizetype nFrom = 0;
        qsizetype nTo = 0;
    };
    // 20261123 ZJH 用一个模板找（原来的整套找法）；pInstances 非空时输出最后一遍画上的各件
    ToolResult runSingle(const ToolContext& ctx, const ParamSet& params, QList<Instance>* pInstances = nullptr);
    // 20261123 ZJH 多模板：依次试 / 都找再合并
    ToolResult runMulti(const ToolContext& ctx, const ParamSet& params);
    // 20261123 ZJH 多模板的加一个、换到第几个、删掉这个
    ToolResult modelAction(const QString& strKey, ParamSet& params) const;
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
    // 20261123 ZJH 多模板时不在改的那几个模板各用一个（各自缓存模板）；下标 = 模板号 − 1
    std::vector<std::unique_ptr<ShapeTool>> m_vecSlots;
};

}  // namespace gw
