// 20261119 ZJH 方案、品种与 JSON 互转（project.json、recipe.json，docs/01 第 3、4 节）
// 写出用保序 JSON 的规范写法：内容相同则字节相同，撤销重做的逐字节验收依赖这一点。
// 读入做完整校验，任何一处不对都拒绝并给一句中文原因（带出错位置），不做“尽量读”。
#pragma once

#include <QString>

#include "gw/core/Model.h"
#include "gw/core/OrderedJson.h"

namespace gw {

// 20261119 ZJH 方案 -> JSON（键顺序固定：format name nextId nextRecipeNo cameras stations plc alarm）
JsonNode projectToJson(const Project& project);
// 20261119 ZJH JSON -> 方案；失败返回 false，strErr 为中文原因
// 校验：format 不大于本软件版本；id 全方案唯一且小于 nextId；拍照号工位内唯一且从 1 起；
//      图怎么来、一张图几件只认已知取值；拍照位引用的相机必须存在
bool projectFromJson(const JsonNode& node, Project& projectOut, QString& strErr);

// 20261119 ZJH 品种 -> JSON（不含 models/ 的二进制文件）
JsonNode recipeToJson(const Recipe& recipe);
// 20261119 ZJH JSON -> 品种（mapModels 不填）；失败返回 false
// 20261202 ZJH pProject：这个品种所属的方案。老品种文件里对位按拍照位 id 存（aligns），要靠它找到拍照位在哪个工位、
// 搬到工位上；不给就不读老的那一份
bool recipeFromJson(const JsonNode& node, Recipe& recipeOut, QString& strErr, const Project* pProject = nullptr);

// 20261119 ZJH 便捷：直接得到文件字节
QByteArray projectToBytes(const Project& project);
QByteArray recipeToBytes(const Recipe& recipe);

}  // namespace gw
