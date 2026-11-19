// 20261119 ZJH 接口版本不符的测试插件：IID 是旧版 /1，元数据 gwInterface=1，注册表必须拒绝装载
#include <QObject>
#include <QtPlugin>

// 20261119 ZJH 旧版接口声明（只为生成不同的 IID，不实现任何功能）
class IOldUnitPlugin {
public:
    virtual ~IOldUnitPlugin() = default;
};
Q_DECLARE_INTERFACE(IOldUnitPlugin, "com.guanwei.IUnitPlugin/1")

// 20261119 ZJH 旧版插件类
class BadVersionPlugin : public QObject, public IOldUnitPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "com.guanwei.IUnitPlugin/1" FILE "bad_version.json")
    Q_INTERFACES(IOldUnitPlugin)
};

#include "BadVersionPlugin.moc"
