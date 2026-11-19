// 20261119 ZJH 测试用“桩”单元类型：只有引脚描述，供流程校验、样例流程测试使用
// 对应样例流程里的 acquire、trayGrid、presence、shapeMatch、coordTransform、sideCheck、alignCompute、output。
// 真实实现在任务包 5（HALCON 单元）；这里的引脚是草案，真实单元出来后以真实的为准并同步样例。
#pragma once

#include "gw/core/BuiltinUnits.h"
#include "gw/core/UnitRegistry.h"

namespace stub {

// 20261119 ZJH 通用桩工厂：类型名、版本、固定引脚表；migrate 可注入
class StubFactory : public gw::IUnitFactory {
public:
    using MigrateFn = std::function<QJsonObject(int, const QJsonObject&)>;
    StubFactory(QString strType, int nVersion, QList<gw::PinDesc> listPins, MigrateFn fnMigrate = {})
        : m_strType(std::move(strType)),
          m_nVersion(nVersion),
          m_listPins(std::move(listPins)),
          m_fnMigrate(std::move(fnMigrate)) {}

    gw::UnitTypeInfo info() const override {
        gw::UnitTypeInfo info;
        info.type = m_strType;
        info.version = m_nVersion;
        info.category = QStringLiteral("stub");
        return info;
    }
    QList<gw::PinDesc> pins(const gw::PinValues&) const override { return m_listPins; }
    QJsonObject migrate(int nFrom, const QJsonObject& jsonPins) const override {
        return m_fnMigrate ? m_fnMigrate(nFrom, jsonPins) : jsonPins;
    }
    std::unique_ptr<gw::IUnit> create() const override { return nullptr; }  // 20261119 ZJH 桩不执行

private:
    QString m_strType;              // 20261119 ZJH 类型名
    int m_nVersion;                 // 20261119 ZJH 版本
    QList<gw::PinDesc> m_listPins;  // 20261119 ZJH 引脚
    MigrateFn m_fnMigrate;          // 20261119 ZJH 升级函数
};

// 20261119 ZJH 组装引脚描述的便捷函数
inline gw::PinDesc in(const QString& strKey, gw::ValueType eType, bool bOptional = false) {
    gw::PinDesc pin;
    pin.key = strKey;
    pin.labelKey = strKey;
    pin.type = eType;
    pin.role = gw::PinRole::Input;
    pin.optional = bOptional;
    return pin;
}
inline gw::PinDesc param(const QString& strKey, gw::ValueType eType, const QVariant& varDef = {},
                         const QStringList& listOptions = {}) {
    gw::PinDesc pin;
    pin.key = strKey;
    pin.labelKey = strKey;
    pin.type = eType;
    pin.role = gw::PinRole::Param;
    pin.def = varDef;
    pin.options = listOptions;
    return pin;
}
inline gw::PinDesc out(const QString& strKey, gw::ValueType eType) {
    gw::PinDesc pin;
    pin.key = strKey;
    pin.labelKey = strKey;
    pin.type = eType;
    pin.role = gw::PinRole::Output;
    return pin;
}

// 20261119 ZJH 注册内置单元 + 样例流程用到的全部桩类型
inline void registerAll(gw::UnitRegistry& registry) {
    using gw::ValueType;
    (void)gw::registerBuiltinUnits(registry);
    auto add = [&](const QString& strType, QList<gw::PinDesc> listPins) {
        (void)registry.registerFactory(std::make_shared<StubFactory>(strType, 1, std::move(listPins)), "stub");
    };
    add("acquire",
        {param("camera", ValueType::Text), param("exposureMs", ValueType::Number, 8), out("image", ValueType::Image)});
    add("trayGrid", {in("image", ValueType::Image), param("rows", ValueType::Number, 1),
                     param("cols", ValueType::Number, 1), out("pockets", ValueType::List)});
    add("presence", {in("image", ValueType::Image), in("roi", ValueType::Region),
                     param("method", ValueType::Enum, "blobArea", {"blobArea", "grayMean"}),
                     param("minArea", ValueType::Number, 1000), param("minGray", ValueType::Number, 128),
                     out("present", ValueType::Bool), out("area", ValueType::Number)});
    // 20261119 ZJH 形状匹配：九个参数与 HALCON 形状模型参数对应（角度用度）
    add("shapeMatch",
        {in("image", ValueType::Image), in("roi", ValueType::Region, true), param("model", ValueType::File),
         param("minScore", ValueType::Number, 0.7), param("angleStartDeg", ValueType::Number, -180),
         param("angleExtentDeg", ValueType::Number, 360), param("scaleMin", ValueType::Number, 1),
         param("scaleMax", ValueType::Number, 1), param("greediness", ValueType::Number, 0.9),
         param("numLevels", ValueType::Number, 0), param("minContrast", ValueType::Number, 0),
         param("subPixel", ValueType::Enum, "leastSquares",
               {"none", "interpolation", "leastSquares", "leastSquaresHigh", "leastSquaresVeryHigh"}),
         param("maxOverlap", ValueType::Number, 0.5), param("numMatches", ValueType::Number, 1),
         out("found", ValueType::Bool), out("pose", ValueType::Pose2D), out("score", ValueType::Number)});
    add("coordTransform",
        {in("pose", ValueType::Pose2D), param("calib", ValueType::File), out("robotPose", ValueType::Pose2D)});
    add("sideCheck",
        {in("image", ValueType::Image), in("refPose", ValueType::Pose2D), param("model", ValueType::File),
         param("minScore", ValueType::Number, 0.6), out("front", ValueType::Bool), out("score", ValueType::Number)});
    add("alignCompute",
        {in("poseA", ValueType::Pose2D), in("poseB", ValueType::Pose2D), in("foundA", ValueType::Bool),
         in("foundB", ValueType::Bool), param("tolMm", ValueType::Number, 0.05), out("ok", ValueType::Bool),
         out("offset", ValueType::Pose2D), out("residualMm", ValueType::Number)});
    add("output", {in("records", ValueType::List, true), in("offset", ValueType::Pose2D, true),
                   param("reverseAction", ValueType::Enum, "skip", {"skip", "pickAndNotify", "alarmStop"})});
}

}  // namespace stub
