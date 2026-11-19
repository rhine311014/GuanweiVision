// 20261119 ZJH 单元注册表和插件装载（任务 2.5）
// 内置单元直接 registerFactory；插件目录下的 DLL 由 loadPlugins 扫描装载，单元自动出现在注册表。
// 装载前先读插件元数据（不执行插件代码）：接口标识或 gwInterface 版本不符的拒绝装载并记日志。
// 插件装载后永不卸载（厂商 SDK 后台线程可能仍在运行，卸载会导致异步崩溃）。
// 线程约定：启动阶段填充，之后只读；只读访问可多线程并发。
#pragma once

#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
#include <memory>

#include "gw/core/GwCoreExport.h"
#include "gw/core/Status.h"
#include "gw/core/UnitInterface.h"

namespace gw {

// 20261119 ZJH 一个插件文件的装载结果
struct PluginLoadReport {
    QString strFile;        // 20261119 ZJH 插件文件绝对路径
    bool bLoaded = false;   // 20261119 ZJH 是否装载成功
    QString strReason;      // 20261119 ZJH 失败原因（英文，写日志用）；成功时为空
    QStringList listTypes;  // 20261119 ZJH 成功注册的单元类型
};

class GW_CORE_EXPORT UnitRegistry {
public:
    // 20261119 ZJH 注册一个工厂
    // 参数: pFactory - 工厂，不可为空; strSource - 来源（"builtin" 或插件文件名），诊断用
    // 返回: 成功；类型名为空或与已注册的重复时返回错误（先注册者保留）
    Status registerFactory(std::shared_ptr<IUnitFactory> pFactory,
                           const QString& strSource = QStringLiteral("builtin"));

    // 20261119 ZJH 按类型名取工厂；未注册返回空指针
    std::shared_ptr<IUnitFactory> factory(const QString& strType) const;
    bool contains(const QString& strType) const { return m_mapFactories.contains(strType); }
    QStringList types() const { return m_mapFactories.keys(); }  // 20261119 ZJH 全部类型名（有序）
    QString sourceOf(const QString& strType) const { return m_mapSources.value(strType); }  // 20261119 ZJH 来源

    // 20261119 ZJH 扫描目录下的插件（Windows 为 *.dll），逐个检查元数据后装载并注册其工厂
    // 返回: 每个候选文件一条报告；目录不存在时返回空列表并记警告
    QList<PluginLoadReport> loadPlugins(const QString& strDir);

    // 20261119 ZJH 检查插件元数据（QPluginLoader::metaData() 的完整对象）是否与本版接口兼容
    // 返回: 兼容返回 true；否则 false 并给出原因
    static bool checkPluginMetaData(const QJsonObject& jsonMeta, QString& strReason);

private:
    QMap<QString, std::shared_ptr<IUnitFactory>> m_mapFactories;  // 20261119 ZJH 类型名 -> 工厂
    QMap<QString, QString> m_mapSources;                          // 20261119 ZJH 类型名 -> 来源
};

}  // namespace gw
