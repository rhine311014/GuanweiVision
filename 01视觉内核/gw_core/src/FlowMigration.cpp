// 20261119 ZJH 单元版本升级实现
#include "gw/core/FlowMigration.h"

#include <QJsonObject>
#include <initializer_list>

#include "gw/core/FlowIo.h"

namespace gw {

namespace {

// 20261119 ZJH 升级一个单元的引脚
Status migrateUnit(UnitNode& node, const IUnitFactory& factory, QStringList* pListMigrated) {
    const int nCurrent = factory.info().version;  // 20261119 ZJH 软件里该类型的当前版本
    // 20261119 ZJH 已是当前版本
    if (node.nVer == nCurrent) {
        return Status::ok();
    }
    // 20261119 ZJH 文件比软件新：不能降级
    if (node.nVer > nCurrent) {
        return Status::error(QStringLiteral("unit.versionTooNew"),
                             {{QStringLiteral("fileVer"), node.nVer}, {QStringLiteral("softwareVer"), nCurrent}})
            .at(node.strId);
    }
    // 20261119 ZJH 引脚转 QJsonObject 交给插件
    QJsonObject jsonPins;
    for (const PinEntry& entry : node.vecPins) {
        jsonPins.insert(entry.strKey, pinBindingToJson(entry.binding).toQJson());
    }
    const QJsonObject jsonNew = factory.migrate(node.nVer, jsonPins);  // 20261119 ZJH 插件负责跨多个版本
    // 20261119 ZJH 按“原位置优先、新键追加”重建引脚表
    std::vector<PinEntry> vecNewPins;
    QStringList listPlaced;  // 20261119 ZJH 已放置的键
    auto placePin = [&](const QString& strKey) -> Status {
        PinEntry entry;
        entry.strKey = strKey;
        QString strError;
        // 20261119 ZJH 插件给出的引脚格式不对
        if (!pinBindingFromJson(JsonNode::fromQJson(jsonNew.value(strKey)), entry.binding, strError)) {
            return Status::error(QStringLiteral("unit.migrateFailed"), {{QStringLiteral("message"), strError}})
                .at(node.strId, strKey);
        }
        // 20261119 ZJH 原来就有的引脚：保留原始写法（数字原文等），只在内容变了时才用新值
        if (const PinBinding* pOld = node.pin(strKey);
            pOld && pinBindingToJson(*pOld) == pinBindingToJson(entry.binding)) {
            entry.binding = *pOld;
        }
        vecNewPins.push_back(entry);
        listPlaced << strKey;
        return Status::ok();
    };
    // 20261119 ZJH 先按原顺序放仍然存在的引脚
    for (const PinEntry& entry : node.vecPins) {
        if (jsonNew.contains(entry.strKey)) {
            Status st = placePin(entry.strKey);
            if (!st.isOk()) {
                return st;
            }
        }
    }
    // 20261119 ZJH 再追加新引脚（QJsonObject 的键已按字母序）
    for (const QString& strKey : jsonNew.keys()) {
        if (!listPlaced.contains(strKey)) {
            Status st = placePin(strKey);
            if (!st.isOk()) {
                return st;
            }
        }
    }
    node.vecPins = std::move(vecNewPins);  // 20261119 ZJH 替换引脚
    node.bHasPins = node.bHasPins || !node.vecPins.empty();
    node.nVer = nCurrent;  // 20261119 ZJH 版本号更新为当前
    if (pListMigrated) {
        pListMigrated->append(node.strId);
    }
    return Status::ok();
}

// 20261119 ZJH 递归升级一组单元
Status migrateUnits(std::vector<UnitNode>& vecUnits, const UnitRegistry& registry, QStringList* pListMigrated) {
    for (UnitNode& node : vecUnits) {
        // 20261119 ZJH 已注册的类型才能升级
        if (std::shared_ptr<IUnitFactory> pFactory = registry.factory(node.strType)) {
            Status st = migrateUnit(node, *pFactory, pListMigrated);
            if (!st.isOk()) {
                return st;
            }
        }
        // 20261119 ZJH 子块
        for (std::vector<UnitNode>* pChildren : {&node.vecBody, &node.vecThen, &node.vecElse}) {
            Status st = migrateUnits(*pChildren, registry, pListMigrated);
            if (!st.isOk()) {
                return st;
            }
        }
        for (std::vector<UnitNode>& vecLane : node.vecLanes) {
            Status st = migrateUnits(vecLane, registry, pListMigrated);
            if (!st.isOk()) {
                return st;
            }
        }
    }
    return Status::ok();
}

}  // namespace

Status migrateAppDoc(AppDoc& doc, const UnitRegistry& registry, QStringList* pListMigrated) {
    for (Flow& flow : doc.vecFlows) {
        Status st = migrateUnits(flow.vecBody, registry, pListMigrated);
        if (!st.isOk()) {
            return st;
        }
    }
    return Status::ok();
}

}  // namespace gw
