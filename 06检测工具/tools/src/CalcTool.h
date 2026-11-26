// 20261126 ZJH 变量计算（用户 2026-11-26 定的第一批补的工具）：把前面工具量到的几个数算成一个新的数，给判定用
// （两个宽度的差、几处的平均、间隙比……）。只做算式，不做条件和脚本（硬规则 7）。不依赖 HALCON。
// 取数：选前面某个工具的某一项（ParamKind::ItemRef，存 "item:<工具id>.<项键>"）；有标定时先换成毫米再算，
// 界面上看到什么数就拿什么数算
#pragma once

#include "gw/core/Tool.h"

namespace gw {

// 20261126 ZJH 变量计算
// 参数：op（算什么）、a / b / c / d（取哪几个数）、formula（自己写算式时：A B C D、+ − * / ( )、abs sqrt min max）
// 输出：结果（单位：加、减、差的绝对值、平均、最大、最小在几个数单位一样时沿用它；乘是面积或没单位；除、算式没单位）
class CalcTool : public ITool {
public:
    QString type() const override { return QStringLiteral("calc"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
};

// 20261126 ZJH 算一条算式（给用例直接测）：变量 A B C D（不分大小写）、数字、+ − * /、括号、abs( ) sqrt( )
// min( , ) max( , )。
// 参数: strFormula - 算式; arrValues - A、B、C、D 的值; arrHas - 各个有没有（没选的不能用）;
//       dOut - 结果; strErr - 看不懂时一句中文原因
// 返回: 算出来了返回 true
bool evalFormula(const QString& strFormula, const double arrValues[4], const bool arrHas[4], double& dOut,
                 QString& strErr);

}  // namespace gw
