// 20261119 ZJH 单元插件接口（任务 2.4）——与 docs/02-unit-interface.md、docs/06-v2.1-changes.md 第 2.1 版（2026-11-19 冻结）一致
// 注意：PinDesc、UnitTypeInfo 的字段名、IUnitFactory / IUnit 的函数签名照冻结规格原样书写，
// 不套用项目的匈牙利前缀规则；改动须先征得用户同意并升接口版本号。
#pragma once

#include <QDeadlineTimer>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QtPlugin>
#include <atomic>
#include <functional>
#include <initializer_list>
#include <memory>
#include <utility>

#include "gw/core/Graphics.h"
#include "gw/core/GwCoreExport.h"
#include "gw/core/Status.h"
#include "gw/core/Value.h"
#include "gw/core/ValueType.h"

namespace gw {

// 20261119 ZJH 单元接口版本号；插件元数据里的 gwInterface（字符串）必须等于它，否则拒绝装载
inline constexpr const char* s_pszUnitInterfaceVersion = "2.1";

// 20261119 ZJH 引脚角色：Input 只能关联；Param 填常数，也可关联；Output 由单元产出
enum class PinRole { Input, Param, Output };

// 20261119 ZJH 线程模型：并行块据此决定一个单元能否同时跑、要不要每条支路各建一个实例
enum class ThreadModel {
    Reentrant,          // 20261119 ZJH 同一实例可被多线程同时调用
    PerThreadInstance,  // 20261119 ZJH 每条并行支路各建一个实例
    Exclusive           // 20261119 ZJH 全进程同一时刻只能有一个在执行（例如独占硬件）
};

// 20261119 ZJH 引脚描述（冻结字段）
struct PinDesc {
    QString key;       // 文件里的名字，定了不改
    QString labelKey;  // 显示名走翻译表，贴牌和多语言都靠它
    ValueType type = ValueType::Number;
    PinRole role = PinRole::Param;
    QVariant def, min, max, step;  // 仅 Param
    QString unit;                  // "deg" "mm" "px" "ms"
    QStringList options;           // 仅 Enum
    QString visibleWhen;           // 例如 "method == blobArea"
    bool optional = false;         // 允许为空（上游没执行）
    bool recipeLevel = false;      // 默认是否随配方变
    bool measurement = false;      // 输出值进统计（CPK）
};

// 20261119 ZJH 单元类型信息（冻结字段）
struct UnitTypeInfo {
    QString type;
    int version = 1;
    QString category;
    QString licenseFeature;  // 属于哪个授权模块
    ThreadModel threading = ThreadModel::Reentrant;
    bool hasSideEffect = false;  // 有外部动作的单元：采图、发 PLC、写库
    QStringList commands;        // 支持的示教类操作，例如 "teachModel" "autoThreshold"
};

// 20261119 ZJH 引脚值表：引脚名 -> 值。缺失的引脚取到空值
class GW_CORE_EXPORT PinValues {
public:
    PinValues() = default;
    // 20261119 ZJH 便于测试和单元内部构造：PinValues{{"a", Value::number(1)}}
    PinValues(std::initializer_list<std::pair<QString, Value>> listInit);

    bool contains(const QString& strKey) const { return m_mapValues.contains(strKey); }     // 20261119 ZJH 是否有此引脚
    Value value(const QString& strKey) const { return m_mapValues.value(strKey); }          // 20261119 ZJH 缺失返回空值
    void set(const QString& strKey, const Value& val) { m_mapValues.insert(strKey, val); }  // 20261119 ZJH 设置或覆盖
    void remove(const QString& strKey) { m_mapValues.remove(strKey); }                      // 20261119 ZJH 删除
    QStringList keys() const { return m_mapValues.keys(); }  // 20261119 ZJH 全部引脚名（有序）
    int size() const { return int(m_mapValues.size()); }     // 20261119 ZJH 个数
    bool isEmpty() const { return m_mapValues.isEmpty(); }   // 20261119 ZJH 是否为空

    // 20261119 ZJH 便捷取值：缺失或类型不符时返回缺省值
    double number(const QString& strKey, double dDefault = 0.0) const;
    bool boolean(const QString& strKey, bool bDefault = false) const;
    QString text(const QString& strKey, const QString& strDefault = {}) const;  // 20261119 ZJH Text/Enum/File 都可取

    const QMap<QString, Value>& map() const { return m_mapValues; }  // 20261119 ZJH 底层表（遍历用）
    bool operator==(const PinValues& other) const { return m_mapValues == other.m_mapValues; }

private:
    QMap<QString, Value> m_mapValues;  // 20261119 ZJH 引脚名 -> 值
};

// 20261119 ZJH 附属文件：引脚名 -> 绝对路径和内容哈希（模板、模型、标定结果）。引擎解析好后只读交给 prepare
class GW_CORE_EXPORT Resources {
public:
    // 20261119 ZJH 登记一个附属文件：绝对路径，加上内容哈希（第 2.1 版，引擎按哈希缓存重资源；可空）
    void setFile(const QString& strPinKey, const QString& strAbsPath, const QString& strSha256 = {}) {
        m_mapFiles.insert(strPinKey, strAbsPath);
        m_mapHashes.insert(strPinKey, strSha256);
    }
    QString filePath(const QString& strPinKey) const { return m_mapFiles.value(strPinKey); }  // 20261119 ZJH 缺失返回空
    QString fileHash(const QString& strPinKey) const {
        return m_mapHashes.value(strPinKey);
    }  // 20261119 ZJH 缺失返回空
    bool contains(const QString& strPinKey) const { return m_mapFiles.contains(strPinKey); }
    QStringList keys() const { return m_mapFiles.keys(); }
    bool operator==(const Resources& other) const {
        return m_mapFiles == other.m_mapFiles && m_mapHashes == other.m_mapHashes;
    }

private:
    QMap<QString, QString> m_mapFiles;   // 20261119 ZJH 引脚名 -> 绝对路径
    QMap<QString, QString> m_mapHashes;  // 20261119 ZJH 引脚名 -> 内容哈希
};

// 20261119 ZJH 运行模式（第 2.1 版）：编辑器里的一切运行都是试运行，只有生产画面和联机测试是生产模式
enum class RunMode {
    Live,   // 20261119 ZJH 生产：有副作用的单元做真实动作
    DryRun  // 20261119 ZJH 试运行：hasSideEffect 为真的单元不做真实动作（输出只生成内容不发送，采图用缓存的图）
};

// 20261119 ZJH 进度回调：比例 0~1 和一句说明（翻译键或文字），由引擎转给界面
using ProgressFn = std::function<void(double dFraction, const QString& strMessage)>;

// 20261119 ZJH 执行上下文：运行模式、取消标志、截止时间、进度上报、日志、当前循环序号。耗时由引擎测，单元不自己计
class GW_CORE_EXPORT ExecContext {
public:
    // 20261119 ZJH 缺省：试运行（最安全）、无取消标志、永不超时、不在循环里、不上报进度（单元测试直接调用时用）
    ExecContext() = default;
    // 20261119 ZJH 引擎构造：pCancel 由引擎持有，生命周期覆盖本次调用
    ExecContext(RunMode eMode, const std::atomic_bool* pCancel, QDeadlineTimer deadline, QString strUnitId,
                int nLoopIndex, ProgressFn fnProgress = {});

    RunMode mode() const { return m_eMode; }                      // 20261119 ZJH 运行模式
    bool isDryRun() const { return m_eMode == RunMode::DryRun; }  // 20261119 ZJH 是否试运行
    // 20261119 ZJH 上报进度（耗时的建模板、标定用）；比例自动夹到 0~1，没有回调时什么也不做
    void reportProgress(double dFraction, const QString& strMessage = {}) const;

    // 20261119 ZJH 是否被要求取消（用户点了停止）；耗时长的单元应在循环中检查
    bool isCancelled() const { return m_pCancel && m_pCancel->load(std::memory_order_relaxed); }
    // 20261119 ZJH 截止时间；deadline().hasExpired() 表示已超时
    QDeadlineTimer deadline() const { return m_deadline; }
    // 20261119 ZJH 已取消或已超时，单元应尽快返回
    bool shouldStop() const { return isCancelled() || m_deadline.hasExpired(); }
    // 20261119 ZJH 当前循环序号（从 0 开始）；不在循环里为 -1
    int loopIndex() const { return m_nLoopIndex; }
    // 20261119 ZJH 当前单元 id（日志、诊断用）
    const QString& unitId() const { return m_strUnitId; }
    // 20261119 ZJH 写日志：分类 "gw.unit"，正文前自动加单元 id 和循环序号
    void log(QtMsgType eType, const QString& strMessage) const;

private:
    RunMode m_eMode = RunMode::DryRun;                   // 20261119 ZJH 运行模式，缺省试运行
    ProgressFn m_fnProgress;                             // 20261119 ZJH 进度回调，可空
    const std::atomic_bool* m_pCancel = nullptr;         // 20261119 ZJH 取消标志，可为空
    QDeadlineTimer m_deadline{QDeadlineTimer::Forever};  // 20261119 ZJH 截止时间，缺省永不超时
    QString m_strUnitId;                                 // 20261119 ZJH 单元 id
    int m_nLoopIndex = -1;                               // 20261119 ZJH 循环序号
};

class IUnit;

// 20261119 ZJH 单元工厂：描述类型、创建实例（冻结签名）
class IUnitFactory {
public:
    virtual ~IUnitFactory() = default;
    virtual UnitTypeInfo info() const = 0;
    virtual QList<PinDesc> pins(const PinValues& current) const = 0;  // 引脚可以随参数变化
    virtual QJsonObject migrate(int fromVersion, const QJsonObject& pins) const = 0;
    virtual std::unique_ptr<IUnit> create() const = 0;
};

// 20261119 ZJH 单元实例（冻结签名）
class IUnit {
public:
    virtual ~IUnit() = default;
    // 加载模板、模型等重资源。参数或文件变化时由引擎重新调用，不在 execute 里做。
    virtual Status prepare(const PinValues& params, const Resources& files) = 0;
    virtual Status execute(const PinValues& in, PinValues& out, Graphics& gfx, ExecContext& ctx) = 0;
    // 示教类操作：做模板、自动估阈值、标定。结果可以是新的参数值或新的附属文件。
    virtual Status command(const QString& name, const PinValues& args, PinValues& result, ExecContext& ctx);
    virtual void release() = 0;
};

// 20261119 ZJH command 缺省实现：不支持任何示教操作
inline Status IUnit::command(const QString& name, const PinValues& args, PinValues& result, ExecContext& ctx) {
    Q_UNUSED(args);    // 20261119 ZJH 缺省实现不使用参数
    Q_UNUSED(result);  // 20261119 ZJH 也不产生结果
    Q_UNUSED(ctx);     // 20261119 ZJH 也不需要上下文
    return Status::error(QStringLiteral("unit.commandUnsupported"), {{QStringLiteral("command"), name}});
}

// 20261119 ZJH 单元插件：一个插件 DLL 提供一组工厂。
// 插件类须写 Q_PLUGIN_METADATA(IID GW_UNIT_PLUGIN_IID FILE "xxx.json")，JSON 里写 {"gwInterface": "2.1", "name": "..."}
class IUnitPlugin {
public:
    virtual ~IUnitPlugin() = default;
    // 20261119 ZJH 本插件提供的全部单元工厂；工厂对象在进程生命周期内有效（插件装载后永不卸载）
    virtual QList<std::shared_ptr<IUnitFactory>> factories() const = 0;
};

}  // namespace gw

// 20261119 ZJH 接口标识带版本号；版本不同的插件 qobject_cast 会失败，注册表还会先检查元数据
#define GW_UNIT_PLUGIN_IID "com.guanwei.IUnitPlugin/2.1"
Q_DECLARE_INTERFACE(gw::IUnitPlugin, GW_UNIT_PLUGIN_IID)
