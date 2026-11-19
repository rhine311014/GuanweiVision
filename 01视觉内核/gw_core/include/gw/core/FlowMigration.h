// 20261119 ZJH 单元版本升级框架（任务 3.5）
// 读到旧版本（ver 小于注册表里该类型的当前版本）的单元时，调用该插件工厂的 migrate(fromVersion, pins) 转成新版本。
// 引脚在接口上以 QJsonObject 传递（冻结签名），QJsonObject 会按字母排序键；
// 升级后原有引脚保持原来的先后位置，新出现的引脚按字母序追加在后面。
// 文件结构版本（format）的升级：本版只有 format 2，读到其他版本由 readAppDoc 报 flow.formatUnsupported；
// 以后每改一次 format，在这里加一个 N -> N+1 的升级函数。
#pragma once

#include <QStringList>

#include "gw/core/FlowModel.h"
#include "gw/core/GwCoreExport.h"
#include "gw/core/Status.h"
#include "gw/core/UnitRegistry.h"

namespace gw {

// 20261119 ZJH 升级方案里全部单元到注册表的当前版本
// 参数: pListMigrated - 可选，返回被升级的单元 id
// 返回: 成功；单元版本比软件支持的还新 reason=unit.versionTooNew，migrate 结果不合法 reason=unit.migrateFailed
//       （都带单元 id）。未注册类型的单元跳过，由校验器报告
GW_CORE_EXPORT Status migrateAppDoc(AppDoc& doc, const UnitRegistry& registry, QStringList* pListMigrated = nullptr);

}  // namespace gw
