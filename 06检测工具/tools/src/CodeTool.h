// 20261126 ZJH 读码（docs/12 第 6 节）：区域里读一维码、二维码；读到几个、内容对不对进判定，内容（文字）进检查项、
// 记录库“码”列、CSV、PLC 结果区“码内容”。区域跟随定位；〔按这张学〕把码种和码的模型学进品种，生产时只按学到的读
#pragma once

#include <QByteArray>
#include <QMap>
#include <memory>

#include "gw/core/Tool.h"

namespace gw {

class CodeTool : public ITool {
public:
    CodeTool();
    ~CodeTool() override;

    QString type() const override { return QStringLiteral("code"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    FrameKeys frameKeys() const override;
    QList<ToolAction> actions() const override;
    ToolResult doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                        const QList<QList<ToolRun>>& listHistory) override;
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;

    struct Readers;  // 20261126 ZJH HALCON 读码器缓存（实现里定义，HALCON 类型不出本模块）

private:
    std::unique_ptr<Readers> m_pReaders;  // 20261126 ZJH 各码种的读码器、学过的模型（同一实例不会被并发调用）
};

}  // namespace gw
