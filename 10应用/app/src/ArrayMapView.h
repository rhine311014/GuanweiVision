// 20261126 ZJH 生产画面上阵列（拍角）拍照位的那一块（docs/09 第 6 节）：
//   阵列图：R × C 个格，按机台坐标画（X 向右、Y 向上）；未取 / 已给出 / 已取 / 取失败 / 不确定 各一色；点一格看那一颗；
//   旁边一行：片号、R × C、已取 m、取失败 f、剩 k；下面四个角最近一张图的小图（画着找到的晶粒和挑中的那颗）。
#pragma once

#include <QList>
#include <QWidget>

#include "AppController.h"

class QLabel;

namespace gw {

class ImageCanvas;

// 20261126 ZJH 阵列图本身：只管画和点
class ArrayMapWidget : public QWidget {
    Q_OBJECT

public:
    explicit ArrayMapWidget(QWidget* pParent = nullptr);
    // 20261126 ZJH 换一片的状态来画；strHint：阵列还没定好时写在中间的一句话
    void setWafer(const bluefilm::Wafer& wafer, const QString& strHint);
    const bluefilm::Wafer& wafer() const { return m_wafer; }
    // 20261126 ZJH 某一颗的格子中心在窗口上的位置（用例点格子用）；没有这一颗返回 (−1, −1)
    QPointF dieCenterWidget(int nDieNo) const;
    // 20261126 ZJH 各状态的颜色（图例、用例共用）
    static QColor stateColor(bluefilm::DieState eState);

Q_SIGNALS:
    void dieClicked(int nDieNo);  // 20261126 ZJH 点了一格：晶粒号

protected:
    void paintEvent(QPaintEvent* pEvent) override;
    void mousePressEvent(QMouseEvent* pEvent) override;

private:
    // 20261126 ZJH 机台坐标 → 窗口坐标的换算（按所有晶粒的范围铺满窗口，Y 向上）
    struct Mapping {
        double dScale = 1;  // 20261126 ZJH 每毫米多少像素
        QPointF ptOrigin;   // 20261126 ZJH 机台 (dMinX, dMaxY) 画在窗口的哪
        double dMinX = 0;
        double dMaxY = 0;
        double dCell = 4;  // 20261126 ZJH 一格画多大（像素）
        bool bValid = false;
    };
    Mapping mapping() const;
    QPointF toWidget(const Mapping& map, const QPointF& ptAxis) const;

    bluefilm::Wafer m_wafer;  // 20261126 ZJH 正在画的那一片
    QString m_strHint;        // 20261126 ZJH 没定好时的一句话
    int m_nSelected = 0;      // 20261126 ZJH 点中的晶粒号（画白框）
};

// 20261126 ZJH 阵列拍照位在生产画面上的一整块：一行汇总、阵列图、点中那颗的信息、图例、四个角的小图
class ArrayTile : public QWidget {
    Q_OBJECT

public:
    ArrayTile(int nShotId, QWidget* pParent = nullptr);
    // 20261126 ZJH 换上最新的状态；nVersion 没变就什么也不做
    void setState(const AppController::FilmState& state, quint64 nVersion, const QString& strArraySize);
    ArrayMapWidget* map() const { return m_pMap; }
    quint64 version() const { return m_nVersion; }  // 20261126 ZJH 现在画的是哪个版本（没变就不用去拷片的状态）

private:
    void showDie(int nDieNo);  // 20261126 ZJH 写点中那颗的晶粒号、行列、X、Y、状态

    int m_nShotId = 0;
    quint64 m_nVersion = ~0ull;         // 20261126 ZJH 上次画的是哪个版本
    QLabel* m_pInfo = nullptr;          // 20261126 ZJH 片号、R × C、已取、取失败、剩
    ArrayMapWidget* m_pMap = nullptr;   // 20261126 ZJH 阵列图
    QLabel* m_pDetail = nullptr;        // 20261126 ZJH 点中那颗
    QList<ImageCanvas*> m_listCorners;  // 20261126 ZJH 四个角的小图
    int m_nShownDie = 0;                // 20261126 ZJH 正在看的那颗
};

}  // namespace gw
