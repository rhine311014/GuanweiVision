// 20261119 ZJH 生产画面（docs/03 第 1 节“生产”）
// 每个拍照位一块图（1 个占满，2–4 个两列，更多三列），标题有工位、拍照位名、相机、OK/NG 计数、本次结果；
// 右栏：全线判定大字（OK / NG / 等件 / 未启动）、检查项表（悬停看原因）、报警页签（带未确认数）。生产中不能改任何参数
#pragma once

#include <QMap>
#include <QWidget>

class QLabel;
class QGridLayout;
class QTableWidget;
class QListWidget;
class QTabWidget;
class QPushButton;

namespace gw {

class AppController;
class ImageCanvas;

class ProductionView : public QWidget {
    Q_OBJECT

public:
    explicit ProductionView(AppController& controller, QWidget* pParent = nullptr);
    void refresh();         // 20261119 ZJH 方案、状态变了
    void refreshResults();  // 20261119 ZJH 来了新结果

private:
    void rebuildTiles();

    AppController& m_ctrl;
    QGridLayout* m_pTileGrid = nullptr;
    QMap<int, ImageCanvas*> m_mapCanvas;  // 20261119 ZJH 拍照位 -> 图块
    QMap<int, QLabel*> m_mapTitle;        // 20261119 ZJH 拍照位 -> 标题
    QString m_strTileSignature;           // 20261119 ZJH 图块对应的拍照位列表（变了才重建）
    QLabel* m_pVerdict = nullptr;
    QTableWidget* m_pItems = nullptr;
    QTabWidget* m_pTabs = nullptr;
    QListWidget* m_pAlarms = nullptr;
    QLabel* m_pStopLabel = nullptr;
    QPushButton* m_pReset = nullptr;
};

}  // namespace gw
