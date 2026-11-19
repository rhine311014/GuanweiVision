// 20261119 ZJH visibleWhen 表达式（第 2.1 版）：决定属性面板里某个参数是否显示
// 语法只支持 ==、!=、&&、|| 和括号；比较的左边是引脚名，右边是字面量：
//   expr    := and ( "||" and )*
//   and     := primary ( "&&" primary )*
//   primary := "(" expr ")" | pin ( "==" | "!=" ) literal
//   literal := 数字 | true | false | "带引号的文字" | '带引号的文字' | 裸单词（如 blobArea，按文字处理）
// 例：method == blobArea && (mode != "fast" || threshold == 128)
// 空字符串表示总是显示。解析器在 gw_core，单元注册时就校验（UnitRegistry::registerFactory）。
#pragma once

#include <QString>
#include <QStringList>
#include <memory>

#include "gw/core/GwCoreExport.h"
#include "gw/core/Status.h"

namespace gw {

class PinValues;

class GW_CORE_EXPORT VisibleWhen {
public:
    VisibleWhen() = default;  // 20261119 ZJH 空表达式：总是显示

    // 20261119 ZJH 解析表达式
    // 返回: 成功；语法错误 reason=visibleWhen.syntax（参数 position 从 0 开始的字符位置、message 英文说明）
    static Status parse(const QString& strExpr, VisibleWhen& out);

    // 20261119 ZJH 按当前引脚值求值。比较规则：
    //   数字字面量与 Number 按数值比；true/false 与 Bool 比；文字与 Text / Enum / File 比；
    //   引脚没有值或类型不配时，== 为假、!= 为真
    bool evaluate(const PinValues& values) const;

    // 20261119 ZJH 表达式里出现的引脚名（注册时校验它们都存在）
    QStringList referencedPins() const;

    bool isEmpty() const { return !m_pRoot; }  // 20261119 ZJH 是否空表达式

    struct Node;  // 20261119 ZJH 语法树节点（实现细节）

private:
    std::shared_ptr<const Node> m_pRoot;  // 20261119 ZJH 语法树根，空表示总是显示
};

}  // namespace gw
