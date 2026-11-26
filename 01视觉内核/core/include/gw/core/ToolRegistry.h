// 20261119 ZJH 工具注册表：类型 -> 显示名、说明、能否使用、怎么造实例
// 工具库按注册顺序列出；本期没做的工具也登记，但标为不可用（界面标灰、不可点）
#pragma once

#include <QList>
#include <QString>
#include <functional>
#include <memory>

#include "gw/core/Tool.h"

namespace gw {

struct ToolTypeInfo {
    QString strType;                                   // 20261119 ZJH 类型，例如 shape
    QString strName;                                   // 20261119 ZJH 工具库里的名字，例如“轮廓匹配”
    QString strTip;                                    // 20261119 ZJH 工具库里的悬停说明
    bool bAvailable = true;                            // 20261119 ZJH 本版本能不能用
    bool bInLibrary = true;                            // 20261119 ZJH 是否出现在工具库里（测试用的假工具不出现）
    std::function<std::unique_ptr<ITool>()> fnCreate;  // 20261119 ZJH 造实例；不可用的工具为空
    QString strWhyOff;  // 20261124 ZJH 不可用的原因（例如本机 HALCON 许可不在）；空时说“本版本还不能用”
    // 20261126 ZJH 工具库里归在哪一类（例如“测量”）；工具库按分类分块，分类的先后照各类第一个工具的登记顺序；
    // 空的归到“其他”
    QString strCategory;
};

class ToolRegistry {
public:
    // 20261119 ZJH 登记；类型重复或可用工具没有造实例的函数时返回 false
    bool add(const ToolTypeInfo& info, QString& strErr);
    // 20261119 ZJH 按类型找；没有返回 nullptr
    const ToolTypeInfo* find(const QString& strType) const;
    // 20261119 ZJH 全部（注册顺序）
    const QList<ToolTypeInfo>& all() const { return m_listTypes; }
    // 20261119 ZJH 造实例；类型不认识或本版本不可用时返回空并填原因
    std::unique_ptr<ITool> create(const QString& strType, QString& strErr) const;

private:
    QList<ToolTypeInfo> m_listTypes;  // 20261119 ZJH 注册顺序
};

}  // namespace gw
