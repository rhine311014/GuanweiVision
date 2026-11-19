// 20261119 ZJH 流程校验（任务 3.4）：保存和运行前都调用
// 作用域四条规则（docs/03-flow-file-format.md）：
//   1. 只能关联排在自己前面的单元（结构块的 item / index 例外：循环体内可关联所在循环的当前元素和序号）
//   2. 循环体内可以关联循环外的单元；循环外关联循环体内的输出得到列表（每次循环一个值）；
//      循环的 item / index 只能在该循环体内关联，records 只能在循环之后关联
//   3. 分支外关联分支内的输出时值可能不存在，接收引脚必须声明“允许为空”；同一分支的 then 与 else 之间不能互相关联
//   4. 并行块的支路之间不能互相关联，只能在并行块之后取各支路的结果
// 另外检查：单元 id 在整个方案内唯一（配方覆盖键“单元 id.引脚”依赖它）、单元类型已注册、
// 结构块带对的子块、continue 在循环里、引脚存在、Input 只能关联、常数类型、关联输出存在且类型匹配。
// 每个问题一条 Status（InvalidInput），都带出错单元 id 和引脚名。
#pragma once

#include <QList>

#include "gw/core/FlowModel.h"
#include "gw/core/GwCoreExport.h"
#include "gw/core/Status.h"
#include "gw/core/UnitRegistry.h"

namespace gw {

// 20261119 ZJH 校验一条流程；没有问题返回空列表
GW_CORE_EXPORT QList<Status> validateFlow(const Flow& flow, const UnitRegistry& registry);

// 20261119 ZJH 校验整个方案：各流程逐条校验 + 跨流程的 id 唯一性
GW_CORE_EXPORT QList<Status> validateAppDoc(const AppDoc& doc, const UnitRegistry& registry);

}  // namespace gw
