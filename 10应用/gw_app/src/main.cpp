// 20261119 ZJH 观微主程序入口（骨架）：加载翻译表和品牌包，空主窗口标题走翻译表
#include <QApplication>
#include <QDir>
#include <QMainWindow>

#include "gw/core/Branding.h"
#include "gw/core/Log.h"
#include "gw/widgets/BrandTheme.h"

// 20261119 ZJH 程序入口
// 参数: argc/argv - 命令行参数，交给 QApplication 解析
// 返回: Qt 事件循环退出码
int main(int argc, char* argv[]) {
    QApplication app(argc, argv);                               // 20261119 ZJH Widgets 应用对象，必须先于任何窗口创建
    const QDir dirApp(QCoreApplication::applicationDirPath());  // 20261119 ZJH 资源放在程序旁边

    gw::LogConfig logCfg;  // 20261119 ZJH 统一日志：写 logs/ 目录
    logCfg.strDir = dirApp.filePath("logs");
    gw::installLogHandler(logCfg);

    gw::Translator translator;  // 20261119 ZJH 界面文字全部经它取
    const gw::Status stI18n = translator.loadFile(dirApp.filePath("i18n/zh_CN.json"));
    if (!stI18n.isOk()) {
        qCWarning(lcCore).noquote() << "i18n:" << stI18n.toDebugString();  // 20261119 ZJH 缺翻译表时界面显示键名
    }
    gw::BrandPack brand;  // 20261119 ZJH 品牌包：名称、主色、标志
    const gw::Status stBrand = gw::BrandPack::load(dirApp.filePath("brand"), brand);
    if (stBrand.isOk()) {
        translator.applyBrand(brand);
        gw::widgets::applyBrand(app, brand);
    } else {
        qCCritical(lcCore).noquote() << "brand:" << stBrand.toDebugString();
    }

    QMainWindow mainWindow;  // 20261119 ZJH 主窗口占位，任务 7.6 替换为正式框架
    mainWindow.setWindowTitle(translator.text("app.mainWindowTitle"));  // 20261119 ZJH 标题来自翻译表 + 品牌名
    mainWindow.resize(1280, 800);                                       // 20261119 ZJH 初始窗口尺寸
    mainWindow.show();                                                  // 20261119 ZJH 显示主窗口
    return app.exec();                                                  // 20261119 ZJH 进入事件循环，返回退出码
}
