// 20261119 ZJH 流程模型数据结构（任务 3.1）——对应 docs/03-flow-file-format.md 第 2 版（冻结）
// 一个方案（AppDoc）含多条流程（Flow），流程体是嵌套的单元（UnitNode）。
// 结构块 loop / branch / parallel 也是单元：loop 带 body，branch 带 then / else，parallel 带 lanes；
// continue / stop / setResult 是没有子块的控制单元。
// 文件里出现但本版不认识的键原样保存在 vecExtra 里，写回时放在已知键之后，保证不丢信息。
#pragma once

#include <QString>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

#include "gw/core/GwCoreExport.h"
#include "gw/core/OrderedJson.h"

namespace gw {

// 20261119 ZJH 结构块与控制单元的类型名（文件里的 "type"）
namespace unit_types {
inline const QString s_strLoop = QStringLiteral("loop");            // 20261119 ZJH 循环
inline const QString s_strBranch = QStringLiteral("branch");        // 20261119 ZJH 分支
inline const QString s_strParallel = QStringLiteral("parallel");    // 20261119 ZJH 并行
inline const QString s_strContinue = QStringLiteral("continue");    // 20261119 ZJH 结束本次循环
inline const QString s_strStop = QStringLiteral("stop");            // 20261119 ZJH 结束整条流程
inline const QString s_strSetResult = QStringLiteral("setResult");  // 20261119 ZJH 记判定
}  // namespace unit_types

// 20261119 ZJH 引脚取值方式：三选一
enum class BindingKind {
    Const,  // 20261119 ZJH 常数
    Link,   // 20261119 ZJH 关联上游单元的输出
    File    // 20261119 ZJH 附属文件（流程文件旁边，只存文件名）
};

// 20261119 ZJH 一个引脚的取值
struct GW_CORE_EXPORT PinBinding {
    BindingKind eKind = BindingKind::Const;  // 20261119 ZJH 取值方式
    JsonNode nodeConst;                      // 20261119 ZJH Const：常数原样（保留原始写法），按 PinDesc 类型解释
    QString strLinkUnit;                     // 20261119 ZJH Link：上游单元 id
    QString strLinkOutput;                   // 20261119 ZJH Link：上游输出名
    QString strFile;                         // 20261119 ZJH File：附属文件名
    QString strSha256;     // 20261119 ZJH File：内容哈希（第 2.1 版，64 位小写十六进制；草稿可暂缺，发布时必填）
    bool bRecipe = false;  // 20261119 ZJH "recipe": true，值随配方变
    std::optional<std::pair<double, double>> optOperatorRange;  // 20261119 ZJH "operator": [下限, 上限]
    std::vector<JsonMember> vecExtra;                           // 20261119 ZJH 不认识的键

    // 20261119 ZJH 便捷构造
    static PinBinding constant(const JsonNode& nodeValue, bool bRecipe = false);
    static PinBinding link(const QString& strUnit, const QString& strOutput);
    static PinBinding file(const QString& strFileName, const QString& strSha256 = {}, bool bRecipe = false);

    bool operator==(const PinBinding& other) const;
};

// 20261119 ZJH 一个引脚条目：引脚名 + 取值（保持文件中的顺序）
struct PinEntry {
    QString strKey;      // 20261119 ZJH 引脚名
    PinBinding binding;  // 20261119 ZJH 取值
    bool operator==(const PinEntry& other) const = default;
};

// 20261119 ZJH 流程体里的一个单元（含结构块）
struct GW_CORE_EXPORT UnitNode {
    QString strId;                    // 20261119 ZJH 创建后不变、删除后不复用
    QString strType;                  // 20261119 ZJH 单元类型名
    int nVer = 1;                     // 20261119 ZJH 单元类型版本
    std::optional<QString> optName;   // 20261119 ZJH 自定义显示名
    std::optional<bool> optDisabled;  // 20261119 ZJH 停用
    std::optional<QString> optNote;   // 20261119 ZJH 备注
    bool bHasPins = false;            // 20261119 ZJH 文件里是否写了 "pins"（continue 等可以不写）
    std::vector<PinEntry> vecPins;    // 20261119 ZJH 引脚，按文件顺序

    bool bHasBody = false;                        // 20261119 ZJH loop：是否有 "body"
    std::vector<UnitNode> vecBody;                // 20261119 ZJH loop 循环体
    bool bHasThen = false;                        // 20261119 ZJH branch：是否有 "then"
    std::vector<UnitNode> vecThen;                // 20261119 ZJH branch 条件为真时
    bool bHasElse = false;                        // 20261119 ZJH branch：是否有 "else"
    std::vector<UnitNode> vecElse;                // 20261119 ZJH branch 条件为假时
    bool bHasLanes = false;                       // 20261119 ZJH parallel：是否有 "lanes"
    std::vector<std::vector<UnitNode>> vecLanes;  // 20261119 ZJH parallel 各支路

    std::vector<JsonMember> vecExtra;  // 20261119 ZJH 不认识的键

    // 20261119 ZJH 按引脚名找取值；没有返回 nullptr
    const PinBinding* pin(const QString& strKey) const;
    PinBinding* pin(const QString& strKey);
    // 20261119 ZJH 设置引脚：已有则替换（保持位置），没有则追加
    void setPin(const QString& strKey, const PinBinding& binding);
    // 20261119 ZJH 是否停用
    bool isDisabled() const { return optDisabled.value_or(false); }

    bool operator==(const UnitNode& other) const;
};

// 20261119 ZJH 一条流程：由一个指令触发
struct GW_CORE_EXPORT Flow {
    QString strId;                     // 20261119 ZJH 流程 id
    QString strName;                   // 20261119 ZJH 显示名
    JsonNode nodeTrigger;              // 20261119 ZJH 触发条件，例如 { "command": "T1" }（原样保存）
    std::vector<UnitNode> vecBody;     // 20261119 ZJH 流程体
    std::vector<JsonMember> vecExtra;  // 20261119 ZJH 不认识的键

    bool operator==(const Flow& other) const;
};

// 20261119 ZJH 一个方案文件
struct GW_CORE_EXPORT AppDoc {
    int nFormat = 2;                   // 20261119 ZJH 文件结构版本，本版为 2
    JsonNode nodeApp;                  // 20261119 ZJH 方案信息 { "name", "revision", "minSoftware" }（原样保存）
    std::vector<Flow> vecFlows;        // 20261119 ZJH 流程
    std::vector<JsonMember> vecExtra;  // 20261119 ZJH 不认识的键

    // 20261119 ZJH 按 id 找流程；没有返回 nullptr
    const Flow* flow(const QString& strId) const;
    Flow* flow(const QString& strId);

    bool operator==(const AppDoc& other) const;
};

// 20261119 ZJH 本版支持的文件结构版本
inline constexpr int s_nFlowFormatVersion = 2;

// 20261119 ZJH 在一组单元（及其所有子块）里按 id 递归查找；没有返回 nullptr
GW_CORE_EXPORT const UnitNode* findUnit(const std::vector<UnitNode>& vecUnits, const QString& strId);
GW_CORE_EXPORT UnitNode* findUnit(std::vector<UnitNode>& vecUnits, const QString& strId);

// 20261119 ZJH 按文档顺序（先序）遍历全部单元，含子块里的
GW_CORE_EXPORT void forEachUnit(const std::vector<UnitNode>& vecUnits,
                                const std::function<void(const UnitNode&)>& fnVisit);

}  // namespace gw
