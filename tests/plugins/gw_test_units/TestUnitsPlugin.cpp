// 20261119 ZJH 测试用假单元插件（任务 2.6）：testAdd（加法）、testDelay（延时）、testFail（必失败）
// 供注册表、引擎（任务包 4）的测试使用，不随产品发布
#include <QObject>
#include <QThread>

#include "gw/core/UnitInterface.h"

namespace {

// 20261119 ZJH 三个假单元共用的工厂基类：版本 1，类别 test，无迁移
class TestFactoryBase : public gw::IUnitFactory {
public:
    // 20261119 ZJH 版本 1 没有更早的版本，原样返回
    QJsonObject migrate(int fromVersion, const QJsonObject& pins) const override {
        Q_UNUSED(fromVersion);
        return pins;
    }

protected:
    // 20261119 ZJH 组装类型信息
    static gw::UnitTypeInfo makeInfo(const QString& strType, gw::ThreadModel eThreading) {
        gw::UnitTypeInfo info;                         // 20261119 ZJH 结果
        info.type = strType;                           // 20261119 ZJH 类型名
        info.version = 1;                              // 20261119 ZJH 首个版本
        info.category = QStringLiteral("test");        // 20261119 ZJH 测试类别，工具库里不显示
        info.licenseFeature = QStringLiteral("core");  // 20261119 ZJH 基础授权
        info.threading = eThreading;                   // 20261119 ZJH 线程模型
        return info;
    }
    // 20261119 ZJH 组装一个数值参数引脚
    static gw::PinDesc numberParam(const QString& strKey, double dDefault) {
        gw::PinDesc pin;
        pin.key = strKey;
        pin.labelKey = QStringLiteral("test.") + strKey;
        pin.type = gw::ValueType::Number;
        pin.role = gw::PinRole::Param;
        pin.def = dDefault;
        return pin;
    }
    // 20261119 ZJH 组装一个输出引脚
    static gw::PinDesc output(const QString& strKey, gw::ValueType eType) {
        gw::PinDesc pin;
        pin.key = strKey;
        pin.labelKey = QStringLiteral("test.") + strKey;
        pin.type = eType;
        pin.role = gw::PinRole::Output;
        return pin;
    }
};

// ------------------------------------------------------------------ testAdd：sum = a + b

class AddUnit : public gw::IUnit {
public:
    gw::Status prepare(const gw::PinValues&, const gw::Resources&) override { return gw::Status::ok(); }
    // 20261119 ZJH 求和，结果画一段文字
    gw::Status execute(const gw::PinValues& in, gw::PinValues& out, gw::Graphics& gfx, gw::ExecContext&) override {
        const double dSum = in.number(QStringLiteral("a")) + in.number(QStringLiteral("b"));  // 20261119 ZJH 和
        out.set(QStringLiteral("sum"), gw::Value::number(dSum));                              // 20261119 ZJH 输出
        gfx.addText(0, 0, QString::number(dSum), gw::GraphicStatus::Info);                    // 20261119 ZJH 标注
        return gw::Status::ok();
    }
    void release() override {}
};

class AddFactory : public TestFactoryBase {
public:
    gw::UnitTypeInfo info() const override { return makeInfo(QStringLiteral("testAdd"), gw::ThreadModel::Reentrant); }
    QList<gw::PinDesc> pins(const gw::PinValues&) const override {
        return {numberParam(QStringLiteral("a"), 0), numberParam(QStringLiteral("b"), 0),
                output(QStringLiteral("sum"), gw::ValueType::Number)};
    }
    std::unique_ptr<gw::IUnit> create() const override { return std::make_unique<AddUnit>(); }
};

// ------------------------------------------------------------------ testDelay：等待 ms 毫秒，可取消

class DelayUnit : public gw::IUnit {
public:
    gw::Status prepare(const gw::PinValues&, const gw::Resources&) override { return gw::Status::ok(); }
    // 20261119 ZJH 每 1ms 检查一次取消和超时，模拟可中断的耗时算子
    gw::Status execute(const gw::PinValues& in, gw::PinValues& out, gw::Graphics&, gw::ExecContext& ctx) override {
        const int nMs = int(in.number(QStringLiteral("ms"), 10));  // 20261119 ZJH 等待时长
        // 20261119 ZJH 逐毫秒等待
        for (int i = 0; i < nMs; ++i) {
            // 20261119 ZJH 被取消或超时：提前返回出错
            if (ctx.shouldStop()) {
                out.set(QStringLiteral("done"), gw::Value::boolean(false));
                return gw::Status::error(QStringLiteral("test.delayInterrupted"), {{QStringLiteral("elapsedMs"), i}});
            }
            QThread::msleep(1);
        }
        out.set(QStringLiteral("done"), gw::Value::boolean(true));  // 20261119 ZJH 正常完成
        return gw::Status::ok();
    }
    void release() override {}
};

class DelayFactory : public TestFactoryBase {
public:
    gw::UnitTypeInfo info() const override {
        return makeInfo(QStringLiteral("testDelay"), gw::ThreadModel::PerThreadInstance);
    }
    QList<gw::PinDesc> pins(const gw::PinValues&) const override {
        gw::PinDesc pinMs = numberParam(QStringLiteral("ms"), 10);  // 20261119 ZJH 等待时长参数
        pinMs.unit = QStringLiteral("ms");
        pinMs.min = 0;
        return {pinMs, output(QStringLiteral("done"), gw::ValueType::Bool)};
    }
    std::unique_ptr<gw::IUnit> create() const override { return std::make_unique<DelayUnit>(); }
};

// ------------------------------------------------------------------ testFail：总是失败

class FailUnit : public gw::IUnit {
public:
    gw::Status prepare(const gw::PinValues&, const gw::Resources&) override { return gw::Status::ok(); }
    gw::Status execute(const gw::PinValues&, gw::PinValues&, gw::Graphics&, gw::ExecContext&) override {
        return gw::Status::error(QStringLiteral("test.alwaysFails"));  // 20261119 ZJH 必失败，带原因
    }
    void release() override {}
};

class FailFactory : public TestFactoryBase {
public:
    gw::UnitTypeInfo info() const override { return makeInfo(QStringLiteral("testFail"), gw::ThreadModel::Exclusive); }
    QList<gw::PinDesc> pins(const gw::PinValues&) const override {
        return {output(QStringLiteral("never"), gw::ValueType::Number)};
    }
    std::unique_ptr<gw::IUnit> create() const override { return std::make_unique<FailUnit>(); }
};

}  // namespace

// 20261119 ZJH 插件类：提供三个工厂
class TestUnitsPlugin : public QObject, public gw::IUnitPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID GW_UNIT_PLUGIN_IID FILE "test_units.json")
    Q_INTERFACES(gw::IUnitPlugin)

public:
    QList<std::shared_ptr<gw::IUnitFactory>> factories() const override {
        return {std::make_shared<AddFactory>(), std::make_shared<DelayFactory>(), std::make_shared<FailFactory>()};
    }
};

#include "TestUnitsPlugin.moc"
