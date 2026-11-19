// 20261119 ZJH 内置结构块与控制单元工厂实现
#include "gw/core/BuiltinUnits.h"

#include "gw/core/FlowModel.h"

namespace gw {

namespace {

// 20261119 ZJH 内置单元实例：只是占位，真正的执行在引擎里
class BuiltinUnit : public IUnit {
public:
    Status prepare(const PinValues&, const Resources&) override { return Status::ok(); }
    // 20261119 ZJH 被当作普通单元调用说明引擎有错，返回错误而不是静默成功
    Status execute(const PinValues&, PinValues&, Graphics&, ExecContext& ctx) override {
        return Status::error(QStringLiteral("builtin.handledByEngine")).at(ctx.unitId());
    }
    void release() override {}
};

// 20261119 ZJH 通用内置工厂：类型名 + 固定引脚表
class BuiltinFactory : public IUnitFactory {
public:
    BuiltinFactory(QString strType, QList<PinDesc> listPins)
        : m_strType(std::move(strType)), m_listPins(std::move(listPins)) {}

    UnitTypeInfo info() const override {
        UnitTypeInfo info;
        info.type = m_strType;
        info.version = 1;
        info.category = QStringLiteral("logic");       // 20261119 ZJH 工具库“逻辑”分类
        info.licenseFeature = QStringLiteral("core");  // 20261119 ZJH 基础授权
        info.threading = ThreadModel::Reentrant;
        return info;
    }
    QList<PinDesc> pins(const PinValues&) const override { return m_listPins; }
    QJsonObject migrate(int, const QJsonObject& pins) const override { return pins; }  // 20261119 ZJH 只有版本 1
    std::unique_ptr<IUnit> create() const override { return std::make_unique<BuiltinUnit>(); }

private:
    QString m_strType;          // 20261119 ZJH 类型名
    QList<PinDesc> m_listPins;  // 20261119 ZJH 引脚表
};

// 20261119 ZJH 组装引脚描述
PinDesc makePin(const QString& strKey, ValueType eType, PinRole eRole) {
    PinDesc pin;
    pin.key = strKey;
    pin.labelKey = QStringLiteral("builtin.pin.") + strKey;  // 20261119 ZJH 显示名走翻译表
    pin.type = eType;
    pin.role = eRole;
    return pin;
}

}  // namespace

bool isBuiltinUnitType(const QString& strType) {
    return strType == unit_types::s_strLoop || strType == unit_types::s_strBranch ||
           strType == unit_types::s_strParallel || strType == unit_types::s_strContinue ||
           strType == unit_types::s_strStop || strType == unit_types::s_strSetResult;
}

Status registerBuiltinUnits(UnitRegistry& registry) {
    // 20261119 ZJH 循环：item 声明为 Record 只是占位，校验器把 loop.item 当作任意类型
    PinDesc pinItem = makePin(loop_pins::s_strItem, ValueType::Record, PinRole::Output);
    const QList<PinDesc> listLoop = {makePin(loop_pins::s_strItems, ValueType::List, PinRole::Input), pinItem,
                                     makePin(loop_pins::s_strIndex, ValueType::Number, PinRole::Output),
                                     makePin(loop_pins::s_strRecords, ValueType::List, PinRole::Output)};
    // 20261119 ZJH 分支
    const QList<PinDesc> listBranch = {makePin(QStringLiteral("cond"), ValueType::Bool, PinRole::Input)};
    // 20261119 ZJH 记判定
    PinDesc pinVerdict = makePin(QStringLiteral("verdict"), ValueType::Enum, PinRole::Param);
    pinVerdict.options = {QStringLiteral("ok"), QStringLiteral("ng"), QStringLiteral("skip")};
    pinVerdict.def = QStringLiteral("ng");
    PinDesc pinLabel = makePin(QStringLiteral("label"), ValueType::Text, PinRole::Param);
    pinLabel.def = QString();
    const QList<PinDesc> listSetResult = {pinVerdict, pinLabel};

    // 20261119 ZJH 逐个注册，任一失败即返回
    const std::pair<QString, QList<PinDesc>> arrDefs[] = {
        {unit_types::s_strLoop, listLoop}, {unit_types::s_strBranch, listBranch},
        {unit_types::s_strParallel, {}},   {unit_types::s_strContinue, {}},
        {unit_types::s_strStop, {}},       {unit_types::s_strSetResult, listSetResult},
    };
    for (const auto& def : arrDefs) {
        Status st = registry.registerFactory(std::make_shared<BuiltinFactory>(def.first, def.second));
        if (!st.isOk()) {
            return st;
        }
    }
    return Status::ok();
}

}  // namespace gw
