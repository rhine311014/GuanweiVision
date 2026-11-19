// 20261119 ZJH 单元注册表实现
#include "gw/core/UnitRegistry.h"

#include <QDir>
#include <QFileInfo>
#include <QLibrary>
#include <QPluginLoader>

#include "gw/core/Log.h"
#include "gw/core/VisibleWhen.h"

namespace gw {

// 20261119 ZJH 注册工厂
Status UnitRegistry::registerFactory(std::shared_ptr<IUnitFactory> pFactory, const QString& strSource) {
    // 20261119 ZJH 空工厂
    if (!pFactory) {
        return Status::error(QStringLiteral("registry.nullFactory"));
    }
    const QString strType = pFactory->info().type;  // 20261119 ZJH 类型名，文件里的 "type" 字段
    // 20261119 ZJH 类型名为空
    if (strType.isEmpty()) {
        return Status::error(QStringLiteral("registry.emptyType"), {{QStringLiteral("source"), strSource}});
    }
    // 20261119 ZJH 第 2.1 版：注册时校验每个引脚的 visibleWhen（语法正确，引用的引脚都存在）
    const QList<PinDesc> listPins = pFactory->pins(PinValues());  // 20261119 ZJH 缺省参数下的引脚
    QStringList listKeys;                                         // 20261119 ZJH 全部引脚名
    for (const PinDesc& pin : listPins) {
        listKeys << pin.key;
    }
    for (const PinDesc& pin : listPins) {
        VisibleWhen expr;
        Status st = VisibleWhen::parse(pin.visibleWhen, expr);
        QVariantMap mapArgs{{QStringLiteral("type"), strType}, {QStringLiteral("pin"), pin.key}};
        // 20261119 ZJH 语法错误：带上位置和原因
        if (!st.isOk()) {
            mapArgs.insert(st.args());
            qCWarning(lcCore).noquote() << "unit type" << strType << "pin" << pin.key
                                        << "bad visibleWhen:" << st.toDebugString();
            return Status::error(QStringLiteral("registry.badVisibleWhen"), mapArgs);
        }
        // 20261119 ZJH 引用了不存在的引脚
        for (const QString& strRef : expr.referencedPins()) {
            if (!listKeys.contains(strRef)) {
                mapArgs.insert(QStringLiteral("message"), QStringLiteral("unknown pin '%1'").arg(strRef));
                qCWarning(lcCore).noquote()
                    << "unit type" << strType << "pin" << pin.key << "visibleWhen references unknown pin" << strRef;
                return Status::error(QStringLiteral("registry.badVisibleWhen"), mapArgs);
            }
        }
    }
    // 20261119 ZJH 重复注册：保留先注册的，报错并记日志
    if (m_mapFactories.contains(strType)) {
        qCWarning(lcCore).noquote() << "unit type" << strType << "from" << strSource << "already registered by"
                                    << m_mapSources.value(strType) << "- ignored";
        return Status::error(QStringLiteral("registry.duplicateType"),
                             {{QStringLiteral("type"), strType}, {QStringLiteral("source"), strSource}});
    }
    m_mapFactories.insert(strType, std::move(pFactory));  // 20261119 ZJH 登记工厂
    m_mapSources.insert(strType, strSource);              // 20261119 ZJH 登记来源
    return Status::ok();                                  // 20261119 ZJH 注册成功
}

// 20261119 ZJH 取工厂
std::shared_ptr<IUnitFactory> UnitRegistry::factory(const QString& strType) const {
    return m_mapFactories.value(strType);  // 20261119 ZJH 未注册时 QMap 返回默认构造的空指针
}

// 20261119 ZJH 元数据检查：IID 完全一致，且 MetaData.gwInterface == 本版接口号
bool UnitRegistry::checkPluginMetaData(const QJsonObject& jsonMeta, QString& strReason) {
    const QString strIid = jsonMeta.value(QStringLiteral("IID")).toString();  // 20261119 ZJH 插件声明的接口标识
    // 20261119 ZJH 不是观微单元插件，或接口标识版本不同
    if (strIid != QLatin1String(GW_UNIT_PLUGIN_IID)) {
        strReason = QStringLiteral("interface id mismatch: plugin '%1', expected '%2'")
                        .arg(strIid, QLatin1String(GW_UNIT_PLUGIN_IID));
        return false;
    }
    const QJsonObject jsonUser = jsonMeta.value(QStringLiteral("MetaData")).toObject();  // 20261119 ZJH 插件 JSON 内容
    const QJsonValue jsonVer = jsonUser.value(QStringLiteral("gwInterface"));  // 20261119 ZJH 声明的接口版本（字符串）
    // 20261119 ZJH 缺版本号、不是字符串或版本号不符
    if (!jsonVer.isString() || jsonVer.toString() != QLatin1String(s_pszUnitInterfaceVersion)) {
        const QString strFound = jsonVer.isString()      ? jsonVer.toString()
                                 : jsonVer.isUndefined() ? QStringLiteral("(missing)")
                                                         : QStringLiteral("(not a string)");
        strReason = QStringLiteral("interface version mismatch: plugin %1, expected %2")
                        .arg(strFound, QLatin1String(s_pszUnitInterfaceVersion));
        return false;
    }
    return true;  // 20261119 ZJH 兼容
}

// 20261119 ZJH 扫描并装载插件
QList<PluginLoadReport> UnitRegistry::loadPlugins(const QString& strDir) {
    QList<PluginLoadReport> listReports;  // 20261119 ZJH 每个候选文件一条报告
    const QDir dir(strDir);
    // 20261119 ZJH 目录不存在：记警告返回空
    if (!dir.exists()) {
        qCWarning(lcCore).noquote() << "plugin dir not found:" << strDir;
        return listReports;
    }
    // 20261119 ZJH 只看动态库文件，按文件名排序保证装载顺序稳定
    const QFileInfoList listFiles = dir.entryInfoList(QDir::Files, QDir::Name);
    for (const QFileInfo& fileInfo : listFiles) {
        // 20261119 ZJH 跳过非动态库（.pdb、.json 等）
        if (!QLibrary::isLibrary(fileInfo.fileName())) {
            continue;
        }
        PluginLoadReport report;  // 20261119 ZJH 本文件的报告
        report.strFile = fileInfo.absoluteFilePath();
        // 20261119 ZJH 装载成功的 loader 故意不 delete、不 unload：插件常驻进程
        auto* pLoader = new QPluginLoader(report.strFile);
        const QJsonObject jsonMeta = pLoader->metaData();  // 20261119 ZJH 只读元数据，不执行插件代码
        // 20261119 ZJH 没有元数据：不是 Qt 插件
        if (jsonMeta.isEmpty()) {
            report.strReason = QStringLiteral("not a Qt plugin");
        } else if (!checkPluginMetaData(jsonMeta, report.strReason)) {
            // 20261119 ZJH 版本不符：拒绝装载（strReason 已填好）
        } else {
            QObject* pInstance = pLoader->instance();  // 20261119 ZJH 真正装载 DLL 并创建插件对象
            auto* pPlugin = qobject_cast<IUnitPlugin*>(pInstance);
            // 20261119 ZJH 装载失败或没实现接口
            if (!pPlugin) {
                report.strReason =
                    pInstance ? QStringLiteral("does not implement IUnitPlugin") : pLoader->errorString();
            } else {
                report.bLoaded = true;  // 20261119 ZJH 插件本身装载成功
                // 20261119 ZJH 逐个注册工厂；重复类型只跳过该类型，不影响同插件其他类型
                for (const std::shared_ptr<IUnitFactory>& pFactory : pPlugin->factories()) {
                    if (registerFactory(pFactory, fileInfo.fileName()).isOk()) {
                        report.listTypes << pFactory->info().type;
                    }
                }
            }
        }
        // 20261119 ZJH 记日志：成功记 Info，失败记 Warning
        if (report.bLoaded) {
            // 20261119 ZJH 成功的 loader 保留（不 delete、不 unload），插件常驻进程
            qCInfo(lcCore).noquote() << "plugin loaded:" << fileInfo.fileName()
                                     << "types:" << report.listTypes.join(QStringLiteral(","));
        } else {
            qCWarning(lcCore).noquote() << "plugin rejected:" << fileInfo.fileName() << "-" << report.strReason;
            delete pLoader;  // 20261119 ZJH 被拒的插件释放 loader 对象（析构不会卸载 DLL）
        }
        listReports.append(report);
    }
    return listReports;  // 20261119 ZJH 返回全部报告
}

}  // namespace gw
