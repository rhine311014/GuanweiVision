// 20261119 ZJH 方案 / 流程文件读写（任务 3.2）
// 读：严格 JSON → 结构检查 → AppDoc；写：AppDoc → 规范写法 JSON。
// 按规范写法保存的文件，读入再写出逐字节一致。
// 写出时各对象的键顺序固定：
//   方案   format, app, flows, <未知键>
//   流程   id, name, trigger, body, <未知键>
//   单元   id, type, ver, name, disabled, note, pins, body, then, else, lanes, <未知键>
//   引脚   const | link | file, sha256, recipe, operator, <未知键>
// 读入时不检查作用域、类型等语义（那是校验器 FlowValidator 的事），只检查文件结构。
#pragma once

#include <QByteArray>
#include <QString>

#include "gw/core/FlowModel.h"
#include "gw/core/GwCoreExport.h"
#include "gw/core/Status.h"

namespace gw {

// 20261119 ZJH 解析方案文本
// 返回: 成功；语法错误 reason=flow.jsonSyntax（参数 line/column/message），
//       结构错误 reason=flow.badStructure（参数 path/message，出错单元已知时 unitId 有值），
//       format 不是 2 时 reason=flow.formatUnsupported（参数 format）
GW_CORE_EXPORT Status readAppDoc(const QByteArray& baText, AppDoc& docOut);

// 20261119 ZJH 方案转保序 JSON 树 / 规范写法文本
GW_CORE_EXPORT JsonNode appDocToJson(const AppDoc& doc);
GW_CORE_EXPORT QByteArray writeAppDoc(const AppDoc& doc);

// 20261119 ZJH 文件版本：读不到文件 reason=flow.fileRead；写用 QSaveFile 原子替换，失败 reason=flow.fileWrite
GW_CORE_EXPORT Status readAppDocFile(const QString& strPath, AppDoc& docOut);
GW_CORE_EXPORT Status writeAppDocFile(const QString& strPath, const AppDoc& doc);

// 20261119 ZJH 单元与引脚级别的互转，供升级框架和编辑器复用
GW_CORE_EXPORT JsonNode pinBindingToJson(const PinBinding& binding);
// 20261119 ZJH 从 JSON 读一个引脚取值；格式不对返回 false 并给出英文原因
GW_CORE_EXPORT bool pinBindingFromJson(const JsonNode& node, PinBinding& bindingOut, QString& strError);
GW_CORE_EXPORT JsonNode unitNodeToJson(const UnitNode& node);

}  // namespace gw
