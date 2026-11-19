# 单元插件接口（第 2.1 版，2026-11-19 冻结）

第 2.1 版相对第 2 版的改动和新增约定见 `06-v2.1-changes.md`，两份文档有出入时以 06 为准。

每种工具提供一个工厂（描述类型、创建实例）和一个实例类。两者都在 gw_core，只依赖 Qt Core。

```cpp
enum class PinRole { Input, Param, Output };   // Input 只能关联；Param 填常数，也可关联

struct PinDesc {
    QString   key;            // 文件里的名字，定了不改
    QString   labelKey;       // 显示名走翻译表，贴牌和多语言都靠它
    ValueType type;           // Image / Region / Pose2D / Number / Bool / Text / Enum / File / List / Record / PointCloud
    PinRole   role;
    QVariant  def, min, max, step;   // 仅 Param
    QString   unit;                  // "deg" "mm" "px" "ms"
    QStringList options;             // 仅 Enum
    QString   visibleWhen;           // 例如 "method == blobArea"
    bool optional       = false;     // 允许为空（上游没执行）
    bool recipeLevel    = false;     // 默认是否随配方变
    bool measurement    = false;     // 输出值进统计（CPK）
};

struct UnitTypeInfo {
    QString type;  int version;  QString category;
    QString licenseFeature;          // 属于哪个授权模块
    ThreadModel threading;           // Reentrant / PerThreadInstance / Exclusive
    bool hasSideEffect;              // 有外部动作的单元：采图、发 PLC、写库
    QStringList commands;            // 支持的示教类操作，例如 "teachModel" "autoThreshold"
};

class IUnitFactory {
public:
    virtual ~IUnitFactory() = default;
    virtual UnitTypeInfo   info() const = 0;
    virtual QList<PinDesc> pins(const PinValues& current) const = 0;   // 引脚可以随参数变化
    virtual QJsonObject    migrate(int fromVersion, const QJsonObject& pins) const = 0;
    virtual std::unique_ptr<IUnit> create() const = 0;
};

class IUnit {
public:
    virtual ~IUnit() = default;
    // 加载模板、模型等重资源。参数或文件变化时由引擎重新调用，不在 execute 里做。
    virtual Status prepare(const PinValues& params, const Resources& files) = 0;
    virtual Status execute(const PinValues& in, PinValues& out, Graphics& gfx, ExecContext& ctx) = 0;
    // 示教类操作：做模板、自动估阈值、标定。结果可以是新的参数值或新的附属文件。
    virtual Status command(const QString& name, const PinValues& args, PinValues& result, ExecContext& ctx);
    virtual void   release() = 0;
};
```

## 约定

- **输入校验是引擎的事。** 关联的单元没执行、类型不对、必填引脚为空，由引擎在调用 execute 之前拦下并报“输入无效”，同时指出是哪个单元。单元只处理自己的算法失败。
- **Status 带原因。** 状态码（成功、未找到、超差、出错）加原因的翻译键和参数，界面据此显示“分数 0.62 低于 0.70”这类文字。失败必须说明原因，不能只给 NG。
- **异常不出插件。** HALCON 的异常在插件内捕获并转成 Status。HObject、HTuple 不出现在接口上。
- **图形是数据。** `Graphics` 是一组图元（轮廓、矩形、十字、文字，各带状态色），和结果一起缓存和存档。编辑器、生产画面、历史回放用同一份。
- **图像不复制。** `Image` 是只读、引用计数的缓冲区，单元之间只传引用。和 HALCON 图像之间能否零拷贝，在任务 5.2 里验证。
- **ExecContext** 提供运行模式（Live 生产 / DryRun 试运行）、取消标志、截止时间、进度上报、日志、当前循环序号。耗时由引擎测，单元不自己计。HALCON 算子执行中能否被打断，在任务 5.8 里确认。
- **线程模型要声明。** 并行块据此决定一个单元能否同时跑、要不要每条支路各建一个实例。
- **参数面板自动生成。** 由 `pins()` 生成控件，`visibleWhen` 控制显隐，每个参数旁边有“关联”按钮。只有模板制作这类复杂交互才在 gw_widgets 里另写面板，通过 `command` 和单元交互。
- **形状匹配的引脚对应 HALCON 形状模型的参数：** 最低分数、角度起始与范围、缩放范围、贪婪度、金字塔层数、最小对比度、亚像素方式、最大重叠、匹配个数。角度在接口上用度，插件内部换算成弧度。
- **插件装载。** 自己的插件用 Qt 插件机制，接口标识里带版本号，版本不符的拒绝装载并记日志。对外开放的插件走另一层 C 接口的开发包：纯 C 函数表加不透明句柄，不暴露 Qt 和标准库类型。阶段 0 只定 C 接口头文件的形状（任务 2.7），开发包在阶段 2 交付。
