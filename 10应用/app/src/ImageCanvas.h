// 20261119 ZJH 钉图画布（docs/03 第 1 节“图上交互”）
// 画钉住的图、运行结果（实线，只画找到的东西）、当前工具的框（虚线，可拖动、拖手柄改大小；轮廓匹配的定位点是可拖的十字）
// 滚轮缩放，按住中键或空格拖动平移，双击复位
#pragma once

#include <QImage>
#include <QList>
#include <QWidget>
#include <optional>

#include "gw/core/Geometry.h"
#include "gw/core/Image.h"

namespace gw {

// 20261120 ZJH 画笔掩模的一点：圆心、半径（图像坐标），涂掉还是擦回
struct MaskDot {
    QPointF pt;
    double dR = 0;
    bool bErase = false;
};

// 20261119 ZJH 当前工具的框（图像坐标）
struct EditShape {
    enum class Kind { None, Rect, RotRect, Annulus };
    Kind eKind = Kind::None;
    QPointF ptCenter;                  // 20261119 ZJH 中心
    double dW = 0, dH = 0;             // 20261119 ZJH Rect：宽高
    double dAngleDeg = 0;              // 20261119 ZJH RotRect：方向（逆时针为正）
    double dHalfLen = 0;               // 20261119 ZJH RotRect：沿方向的一半长度
    double dHalfWidth = 0;             // 20261119 ZJH RotRect：横向一半宽度
    double dRIn = 0, dROut = 0;        // 20261119 ZJH Annulus：内外半径
    std::optional<QPointF> optOrigin;  // 20261119 ZJH Rect 附带的定位点（可拖）
    QList<MaskDot> listMask;           // 20261120 ZJH Rect 附带的画笔掩模（按顺序叠，画在框里）
};

class ImageCanvas : public QWidget {
    Q_OBJECT

public:
    explicit ImageCanvas(QWidget* pParent = nullptr);

    void setImage(const Image& img);  // 20261119 ZJH 空图显示提示
    void setGraphics(const QList<Graphic>& listGraphics) {
        m_listGraphics = listGraphics;
        update();
    }
    void setEditShape(const EditShape& shape) {
        m_shape = shape;
        update();
    }
    void setPlaceholder(const QString& strText) {
        m_strPlaceholder = strText;
        update();
    }
    void resetView();  // 20261119 ZJH 整图适配窗口
    // 20261120 ZJH 画笔：nMode 0 不画、1 涂掉、2 擦回；dRadius 笔的半径（图像像素）。画笔开着时左键拖是画，不是挪框
    void setBrush(int nMode, double dRadius);
    int brushMode() const { return m_nBrush; }

    // 20261119 ZJH 坐标换算（用例也用）
    QPointF toWidget(const QPointF& ptImage) const;
    QPointF toImage(const QPointF& ptWidget) const;

Q_SIGNALS:
    void shapeDragged(const gw::EditShape& shape);  // 20261119 ZJH 拖动中，每次移动发一次（同一次拖动由合并键并成一步）
    void shapeDropped();                            // 20261119 ZJH 松手
    void brushPainted(const QList<gw::MaskDot>& listDots);  // 20261120 ZJH 画笔松手：这一下画的点（一下算一步撤销）

protected:
    void paintEvent(QPaintEvent* pEvent) override;
    void wheelEvent(QWheelEvent* pEvent) override;
    void mousePressEvent(QMouseEvent* pEvent) override;
    void mouseMoveEvent(QMouseEvent* pEvent) override;
    void mouseReleaseEvent(QMouseEvent* pEvent) override;
    void mouseDoubleClickEvent(QMouseEvent* pEvent) override;
    void keyPressEvent(QKeyEvent* pEvent) override;
    void keyReleaseEvent(QKeyEvent* pEvent) override;
    void resizeEvent(QResizeEvent* pEvent) override;
    void leaveEvent(QEvent* pEvent) override;

private:
    // 20261119 ZJH 拖的是哪一部分
    enum class Grip { None, Body, Corner, Origin, End, Inner, Outer, Pan };
    Grip hitTest(const QPointF& ptWidget) const;
    void drawShape(class QPainter& painter) const;
    void drawMask(class QPainter& painter, const QRectF& rcClip) const;  // 20261120 ZJH 画掩模（已有的 + 正在画的）

    QImage m_qimage;                // 20261119 ZJH 显示用的图（灰度共享像素的拷贝）
    QList<Graphic> m_listGraphics;  // 20261119 ZJH 结果图形
    EditShape m_shape;              // 20261119 ZJH 当前工具的框
    QString m_strPlaceholder;       // 20261119 ZJH 没图时的提示
    double m_dScale = 1;            // 20261119 ZJH 缩放：窗口像素 / 图像像素
    QPointF m_ptOffset;             // 20261119 ZJH 图像原点在窗口里的位置
    bool m_bFitted = false;         // 20261119 ZJH 已按窗口适配过
    Grip m_eGrip = Grip::None;      // 20261119 ZJH 正在拖的部分
    QPointF m_ptPressImage;         // 20261119 ZJH 按下时的图像坐标
    QPointF m_ptPressWidget;        // 20261119 ZJH 按下时的窗口坐标
    EditShape m_shapeAtPress;       // 20261119 ZJH 按下时的框
    QPointF m_ptOffsetAtPress;      // 20261119 ZJH 按下时的平移
    bool m_bSpace = false;          // 20261119 ZJH 空格按着（平移）
    int m_nBrush = 0;               // 20261120 ZJH 画笔：0 不画、1 涂掉、2 擦回
    double m_dBrushR = 15;          // 20261120 ZJH 笔的半径（图像像素）
    bool m_bBrushing = false;       // 20261120 ZJH 正在画
    QList<MaskDot> m_listPending;   // 20261120 ZJH 这一下正在画的点
    QPointF m_ptHover;              // 20261120 ZJH 鼠标所在的图像坐标（画笔光圈）
    bool m_bHover = false;          // 20261120 ZJH 鼠标在画布上
};

}  // namespace gw
