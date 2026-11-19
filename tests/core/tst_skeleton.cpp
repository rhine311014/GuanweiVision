// 20261119 ZJH 骨架冒烟测试：确认各模块都能编译并被链接调用（任务 1.1 完成标准）
#include <QtTest>

#include "gw/comm/ModuleInfo.h"
#include "gw/core/ModuleInfo.h"
#include "gw/devices/ModuleInfo.h"
#include "gw/license/ModuleInfo.h"
#include "gw/store/ModuleInfo.h"
#include "gw/widgets/ModuleInfo.h"

// 20261119 ZJH 骨架测试类
class TstSkeleton : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261119 ZJH 每个模块返回自己的名字，证明链接正确
    void modulesLink() {
        QCOMPARE(QString(gw::core::moduleName()), QString("gw_core"));
        QCOMPARE(QString(gw::license::moduleName()), QString("gw_license"));
        QCOMPARE(QString(gw::store::moduleName()), QString("gw_store"));
        QCOMPARE(QString(gw::comm::moduleName()), QString("gw_comm"));
        QCOMPARE(QString(gw::devices::moduleName()), QString("gw_devices"));
        QCOMPARE(QString(gw::widgets::moduleName()), QString("gw_widgets"));
    }
};

QTEST_GUILESS_MAIN(TstSkeleton)
#include "tst_skeleton.moc"
