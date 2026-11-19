// 20261119 ZJH 观微主程序入口（骨架）：只建应用对象和空主窗口，界面文字待任务 1.6 接入翻译表
#include <QApplication>
#include <QMainWindow>

// 20261119 ZJH 程序入口
// 参数: argc/argv - 命令行参数，交给 QApplication 解析
// 返回: Qt 事件循环退出码
int main(int argc, char* argv[]) {
    QApplication app(argc, argv);  // 20261119 ZJH Widgets 应用对象，必须先于任何窗口创建
    QMainWindow mainWindow;        // 20261119 ZJH 主窗口占位，任务 7.6 替换为正式框架
    mainWindow.resize(1280, 800);  // 20261119 ZJH 初始窗口尺寸
    mainWindow.show();             // 20261119 ZJH 显示主窗口
    return app.exec();             // 20261119 ZJH 进入事件循环，返回退出码
}
