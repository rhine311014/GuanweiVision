// 20261126 ZJH 模板比对、字符核对（用户 2026-11-26 同意做的第二批补的工具）。两个都是“和记下的好件比”：
// 把区域（矩形，可转、跟随定位、带掩模）摆正裁出来，和〔记下好件〕时裁的那一块比。
// 模板比对：逐像素比，差得多的地方连成块算缺陷（漏印、多印、脏污、缺件）。
// 字符核对：看印字印得像不像好件（相似度）、偏了多少、墨量多了少了（缺笔、糊、偏位）；读内容用字符识别。
// 好件那一块存成这个工具的模板文件（扩展名 tpl：四字节标记、宽、高、像素，压缩过），跟着品种走
#pragma once

#include <QByteArray>

#include "gw/core/Tool.h"

namespace gw {

// 20261126 ZJH 模板比对
// 参数：区域那一套（只有矩形）、diff（灰度差多少算不一样）、shift（允许错位几个像素）、minArea（最小缺陷面积）、
//       equalize（比之前先把整体亮度对齐）
// 输出：缺陷个数、缺陷总面积；最大缺陷面积（缺省不判）
// 图上：每块缺陷的轮廓（红）
class CompareTool : public ITool {
public:
    QString type() const override { return QStringLiteral("compare"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    FrameKeys frameKeys() const override;
    QList<ToolAction> actions() const override;
    ToolResult doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                        const QList<QList<ToolRun>>& listHistory) override;
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
};

// 20261126 ZJH 字符核对
// 参数：区域那一套（只有矩形）、ink（暗字 / 亮字）、shift（最多找多远的偏位）
// 输出：相似度、墨量比；偏位 X、偏位 Y（缺省不判）
// 图上：区域中心写相似度
class PrintCheckTool : public ITool {
public:
    QString type() const override { return QStringLiteral("printcheck"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    FrameKeys frameKeys() const override;
    QList<ToolAction> actions() const override;
    ToolResult doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                        const QList<QList<ToolRun>>& listHistory) override;
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
};

// 20261126 ZJH 好件那一块打包成模板文件的内容 / 拆回来（给用例直接测）。
// 参数: nWidth / nHeight - 宽高; pPixels - 灰度像素，一行紧挨一行
QByteArray packTemplate(int nWidth, int nHeight, const uchar* pPixels);
// 返回: 拆成了返回 true；内容不对（不是这种文件、尺寸和长度对不上）返回 false
bool unpackTemplate(const QByteArray& baPacked, int& nWidth, int& nHeight, QByteArray& baPixels);

}  // namespace gw
