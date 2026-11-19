// 20261119 ZJH 内置结构块与控制单元的工厂：loop、branch、parallel、continue、stop、setResult
// 它们的执行由引擎直接处理（任务包 4），这里提供引脚描述，供校验器、属性面板、关联选择器使用。
//
// 引脚约定（本版草案，规格未写明处已向用户说明）：
//   loop      输入 items(List)；输出 item（当前元素，类型由引擎按 items 推导，只能在循环体内关联）、
//             index(Number，只能在循环体内关联)、records(List，每次循环的判定和结果，只能在循环之后关联)
//   branch    输入 cond(Bool)
//   setResult 参数 verdict(Enum: ok/ng/skip)、label(Text，给人看的标签)
//   parallel / continue / stop 无引脚
#pragma once

#include <QString>

#include "gw/core/GwCoreExport.h"
#include "gw/core/UnitRegistry.h"

namespace gw {

// 20261119 ZJH 循环单元的输出名
namespace loop_pins {
inline const QString s_strItems = QStringLiteral("items");      // 20261119 ZJH 输入：要遍历的列表
inline const QString s_strItem = QStringLiteral("item");        // 20261119 ZJH 输出：当前元素
inline const QString s_strIndex = QStringLiteral("index");      // 20261119 ZJH 输出：当前序号
inline const QString s_strRecords = QStringLiteral("records");  // 20261119 ZJH 输出：全部循环的记录
}  // namespace loop_pins

// 20261119 ZJH 往注册表里注册全部内置单元（来源记为 "builtin"）
// 返回: 成功；类型名被占用时返回第一个错误
GW_CORE_EXPORT Status registerBuiltinUnits(UnitRegistry& registry);

// 20261119 ZJH 是否结构块或控制单元（引擎特殊处理的类型）
GW_CORE_EXPORT bool isBuiltinUnitType(const QString& strType);

}  // namespace gw
