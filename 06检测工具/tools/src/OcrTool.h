// 20261126 ZJH 字符识别（docs/12 第 9 节）：区域里按行找字、逐个认，读印字、喷码、刻字的批号、日期，核对内容。
// 认字器：HALCON 自带字库（工业印字、点阵喷码、文档印刷）、Deep OCR 预训练模型（要深度学习授权）、自己训的字库
// （参数面板里一步步：填这张图上的字 →〔加进样本〕→ 几张以后〔训练字库〕，样本和字库存进品种）。
// 矩形区域先按区域方向转正再认，跟随定位转件照样读；字框画回原图。
// 20261128 ZJH 缺省认字器是 Deep OCR（不用训，加上就能读）；沿圆边排一圈的字用圆环区域，展开成一条再读，
// 字头朝外 / 朝圆心可选，缺省自动挑有把握的那边
#pragma once

#include <memory>

#include "gw/core/Tool.h"

namespace gw {

class OcrTool : public ITool {
public:
    OcrTool();
    ~OcrTool() override;

    QString type() const override { return QStringLiteral("ocr"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    FrameKeys frameKeys() const override;
    QList<ToolAction> actions() const override;
    ToolResult doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                        const QList<QList<ToolRun>>& listHistory) override;
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
    // 20261128 ZJH 预热：Deep OCR 载模型、按区域大小空读一遍，第一拍不因此超时
    bool warmUp(const ParamSet& params, QString& strErr) override;

    struct Readers;  // 20261126 ZJH HALCON 认字器缓存（实现里定义，HALCON 类型不出本模块）

private:
    std::unique_ptr<Readers> m_pReaders;  // 20261126 ZJH 字库、Deep OCR 模型（同一实例不会被并发调用）
};

}  // namespace gw
