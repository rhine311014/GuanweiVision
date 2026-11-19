// 20261119 ZJH 引脚取值和配方覆盖（任务 3.3）
// 把流程文件里一个单元的引脚取值（const / link / file）按引脚描述换算成 PinValues 和 Resources；
// 标了 "recipe": true 的引脚优先取配方里的覆盖值（配方按 "单元 id.引脚" 存覆盖值）。
// 关联上游输出的取值经回调向引擎的结果缓存查询（引擎在任务包 4 实现）。
// “必填为空、上游未执行、类型不符时报输入无效”是引擎的输入校验（任务 4.4），这里只换算，取不到的留空。
#pragma once

#include <QMap>
#include <QString>
#include <functional>
#include <optional>

#include "gw/core/FlowModel.h"
#include "gw/core/GwCoreExport.h"
#include "gw/core/OrderedJson.h"
#include "gw/core/Status.h"
#include "gw/core/UnitInterface.h"
#include "gw/core/Value.h"

namespace gw {

class AttachmentStore;

// 20261119 ZJH 配方：序号固定为主键，删除后不顺延；只保存覆盖值，不保存设备参数
// 配方文件格式（本版草案，未冻结）：{ "id": 1, "name": "A 型", "partNo": "P-001", "verified": true,
//                                   "overrides": { "u4.minArea": 3500,
//                                                  "u8.model": { "file": "productB.shm", "sha256": "…" } } }
// file 引脚的覆盖值写文件名加哈希（第 2.1 版）
struct GW_CORE_EXPORT Recipe {
    int nId = 0;                           // 20261119 ZJH 配方序号（主键）
    QString strName;                       // 20261119 ZJH 名称
    QString strPartNo;                     // 20261119 ZJH 料号
    bool bVerified = false;                // 20261119 ZJH 是否已验证（未验证的不能被远程切换）
    QMap<QString, JsonNode> mapOverrides;  // 20261119 ZJH "单元 id.引脚" -> 覆盖值（常数；file 引脚为文件名字符串）

    // 20261119 ZJH 取覆盖值；没有返回空
    std::optional<JsonNode> overrideFor(const QString& strUnitId, const QString& strPinKey) const;
    // 20261119 ZJH 设置覆盖值
    void setOverride(const QString& strUnitId, const QString& strPinKey, const JsonNode& nodeValue);

    JsonNode toJson() const;                                          // 20261119 ZJH 转保序 JSON
    static Status fromJson(const JsonNode& node, Recipe& recipeOut);  // 20261119 ZJH 格式不对返回 recipe.badStructure
};

// 20261119 ZJH 关联取值回调：给上游单元 id 和输出名，返回值；上游未执行或没有该输出时返回空
using LinkLookup = std::function<std::optional<Value>(const QString& strUnitId, const QString& strOutput)>;

// 20261119 ZJH 换算结果
struct ResolvedPins {
    PinValues values;  // 20261119 ZJH 输入和参数的值（取不到的不放，即为空值）
    Resources files;   // 20261119 ZJH 附属文件的绝对路径
};

// 20261119 ZJH 换算一个单元的全部输入和参数引脚
// 参数: unit - 流程里的单元; listPins - 该单元类型的引脚描述（工厂 pins() 的结果）;
//       pRecipe - 当前配方，可为空; pStore - 附属文件仓库，可为空;
//       strFlowDir - 流程文件所在目录（file 引脚没有哈希或没有仓库时，附属文件相对它）;
//       fnLookup - 关联取值回调，可为空（视为上游都未执行）
// 返回: 成功；常数与引脚类型不符、枚举值不在选项内、Input 引脚写了常数时返回 InvalidInput（带单元和引脚）
GW_CORE_EXPORT Status resolvePins(const UnitNode& unit, const QList<PinDesc>& listPins, const Recipe* pRecipe,
                                  const AttachmentStore* pStore, const QString& strFlowDir, const LinkLookup& fnLookup,
                                  ResolvedPins& out);

// 20261119 ZJH 按引脚描述把常数 JSON 换成值；不符返回空（Enum 还检查选项）
GW_CORE_EXPORT std::optional<Value> valueFromConst(const PinDesc& desc, const JsonNode& nodeConst);
// 20261119 ZJH 按引脚描述把缺省值（QVariant）换成值；无缺省值或类型不支持返回空
GW_CORE_EXPORT std::optional<Value> valueFromDefault(const PinDesc& desc);

}  // namespace gw
