// 20261119 ZJH 钉图画布（docs/03 第 1 节“图上交互”）
// 画钉住的图、运行结果（实线，只画找到的东西）、当前工具的框（虚线，可拖动、拖手柄改大小；轮廓匹配的定位点是可拖的十字）
// 20261120 ZJH 轮廓匹配的训练区域是旋转矩形（四个角都能拖、上边外面的圆点转方向），搜索区域是正矩形（四个角都能拖）；
// 还能在图上拖出一个新框（绘制训练区域 / 搜索区域）
// 滚轮缩放，按住中键或空格拖动平移，双击复位
#pragma once

#include <QImage>
#include <QList>
#include <QPolygonF>
#include <QWidget>
#include <optional>

#include "gw/core/Geometry.h"
#include "gw/core/GluePath.h"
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
    // 20261126 ZJH Circle：区域类工具的圆；Path：点胶的胶路（折线加圆弧，顶点能拖）
    enum class Kind { None, Rect, RotRect, Annulus, Circle, Path };
    Kind eKind = Kind::None;
    QPointF ptCenter;            // 20261119 ZJH 中心
    double dW = 0, dH = 0;       // 20261119 ZJH Rect：宽高
    double dAngleDeg = 0;        // 20261119 ZJH RotRect：方向；20261120 ZJH Rect 也用（训练区域可转，逆时针为正）
    double dHalfLen = 0;         // 20261119 ZJH RotRect：沿方向的一半长度
    double dHalfWidth = 0;       // 20261119 ZJH RotRect：横向一半宽度
    double dRIn = 0, dROut = 0;  // 20261119 ZJH Annulus：内外半径
    // 20261130 ZJH Annulus 画成卡尺扇形（找圆；用户 2026-11-30：别家的卡尺找圆图上看得见一把把卡尺、能拖出一段弧）：
    // nCalipers > 0 时每把卡尺画出框，弧的起点、终点各有一个圆点能拖；0 = 只画内外两个圈（圆环展开、找椭圆、区域）
    int nCalipers = 0;                 // 20261130 ZJH 一圈（或一段弧上）几把卡尺
    double dCaliperWidth = 0;          // 20261130 ZJH 每把卡尺的宽度（图像像素）
    double dArcStartDeg = 0;           // 20261130 ZJH 弧从几度起（0° 朝右，逆时针为正）
    double dArcSpanDeg = 360;          // 20261130 ZJH 弧有多少度；360 = 整圈
    std::optional<QPointF> optOrigin;  // 20261119 ZJH Rect 附带的定位点（可拖）
    QList<MaskDot> listMask;           // 20261120 ZJH Rect 附带的画笔掩模（按顺序叠，画在框里）
    std::optional<QRectF> optSearch;   // 20261120 ZJH Rect 附带的搜索区域（正矩形，图像坐标）；空 = 全图
    bool bRegion = false;              // 20261126 ZJH 区域类工具（斑点、浓淡）的区域：拖完存成区域参数；掩模画在形状里
    QList<GlueNode> listPath;          // 20261126 ZJH Path：胶路的点（图像坐标；bArc 的是圆弧经过点）
    bool bClosed = false;              // 20261126 ZJH Path：首尾相连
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
    // 20261124 ZJH 一图多件调机时选中的那一件：画一个白色虚线框（图像坐标；空表示不画）
    void setHighlight(const QPolygonF& polyImage) {
        m_polyHighlight = polyImage;
        update();
    }
    const QPolygonF& highlight() const { return m_polyHighlight; }
    void setPlaceholder(const QString& strText) {
        m_strPlaceholder = strText;
        update();
    }
    bool hasImage() const { return !m_qimage.isNull(); }             // 20261125 ZJH 现在有没有图
    QSize imageSize() const { return m_qimage.size(); }              // 20261128 ZJH 图多大（排图块用）
    const QString& placeholder() const { return m_strPlaceholder; }  // 20261125 ZJH 没图时的提示
    void resetView();                                                // 20261119 ZJH 整图适配窗口
    // 20261120 ZJH 画笔：nMode 0 不画、1 涂掉、2 擦回；dRadius 笔的半径（图像像素）。画笔开着时左键拖是画，不是挪框
    void setBrush(int nMode, double dRadius);
    int brushMode() const { return m_nBrush; }
    // 20261120 ZJH 拖出新框：1 训练区域、2 搜索区域；拖完自动回到 0（发 rectDrawn）
    // 20261126 ZJH 3 画胶路：点一下加一个点、按住 Ctrl 点加圆弧经过点、双击或右键结束（发 pathDrawn）、Esc 不要了；
    // 4 沿胶自动描的框（同 1、2，发 rectDrawn）
    void setDrawMode(int nMode);
    int drawMode() const { return m_nDraw; }
    const EditShape& editShape() const { return m_shape; }
    // 20261122 ZJH 斜矩形（卡尺、找线）宽度圆点在窗口上的位置：在长边中间；屏幕上太窄时往外挪开，不和挪整把抢
    QPointF sideHandleWidget() const;  // 20261122 ZJH 当前在编辑的框（用例看拖完的结果）
    // 20261130 ZJH 卡尺扇形（找圆）弧的起点 / 终点圆点在窗口上的位置：在外圈上；整圈时终点圆点画在起点旁边错开一点
    QPointF arcHandleWidget(bool bEnd) const;

    // 20261119 ZJH 坐标换算（用例也用）
    QPointF toWidget(const QPointF& ptImage) const;
    QPointF toImage(const QPointF& ptWidget) const;

Q_SIGNALS:
    void shapeDragged(const gw::EditShape& shape);  // 20261119 ZJH 拖动中，每次移动发一次（同一次拖动由合并键并成一步）
    void shapeDropped();                            // 20261119 ZJH 松手
    void brushPainted(const QList<gw::MaskDot>& listDots);  // 20261120 ZJH 画笔松手：这一下画的点（一下算一步撤销）
    void rectDrawn(int nMode, const QRectF& rcImage);       // 20261120 ZJH 拖出了新框（nMode 同 setDrawMode）
    void pathDrawn(const QList<gw::GlueNode>& listNodes);   // 20261126 ZJH 画完一条胶路（图像坐标，至少 2 个点）
    void clicked(const QPointF& ptImage);  // 20261124 ZJH 左键点了一下（没按在编辑框上、没拖动）：点的图像坐标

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

public:
    // 20261125 ZJH 字块挪到不压着已写字块的地方（先往下、到底了往上），然后记进 listPlaced；画结果的字用，用例直接调
    static void placeTextBlock(QRectF& rcText, QList<QRectF>& listPlaced, double dCanvasHeight);

private:
    // 20261119 ZJH 拖的是哪一部分
    // 20261120 ZJH Corner0~3：训练区域四个角（按框自己的方向：左上、右上、右下、左下）；Rotate：转方向的圆点；
    // Search*：搜索区域的整体和四个角
    enum class Grip {
        None,
        Body,
        Corner0,
        Corner1,
        Corner2,
        Corner3,
        Rotate,
        Origin,
        End,
        Inner,
        Outer,
        Pan,
        SearchBody,
        Search0,
        Search1,
        Search2,
        Search3,
        Side,      // 20261122 ZJH 卡尺、找线长边中间的圆点：拖它改宽度
        Vertex,    // 20261126 ZJH 胶路的一个点（m_nVertex 是第几个）
        ArcStart,  // 20261130 ZJH 卡尺扇形弧的起点圆点：拖它改起始角（终点不动）
        ArcEnd     // 20261130 ZJH 卡尺扇形弧的终点圆点：拖它改弧长
    };
    QList<QPointF> rectCorners(const EditShape& shape) const;  // 20261120 ZJH 训练区域四个角（图像坐标）
    QPointF rotateHandle(const EditShape& shape) const;        // 20261120 ZJH 转方向圆点（图像坐标）
    // 20261130 ZJH 圆环内外半径的圆点放在几度方向上：卡尺扇形只有一段弧时放在弧的正中，别的都朝右（0°）
    double annulusHandleAngle() const;
    Grip hitTest(const QPointF& ptWidget) const;
    void drawShape(class QPainter& painter) const;
    // 20261120 ZJH 画掩模（已有的 + 正在画的，裁在框里）；20261126 ZJH 框可以是圆、圆环（带洞），传路径
    void drawMask(class QPainter& painter, const class QPainterPath& pathClip) const;

    QImage m_qimage;                 // 20261119 ZJH 显示用的图（灰度共享像素的拷贝）
    QList<Graphic> m_listGraphics;   // 20261119 ZJH 结果图形
    QPolygonF m_polyHighlight;       // 20261124 ZJH 选中的那一件的框（图像坐标）
    EditShape m_shape;               // 20261119 ZJH 当前工具的框
    QString m_strPlaceholder;        // 20261119 ZJH 没图时的提示
    double m_dScale = 1;             // 20261119 ZJH 缩放：窗口像素 / 图像像素
    QPointF m_ptOffset;              // 20261119 ZJH 图像原点在窗口里的位置
    bool m_bFitted = false;          // 20261119 ZJH 已按窗口适配过
    Grip m_eGrip = Grip::None;       // 20261119 ZJH 正在拖的部分
    QPointF m_ptPressImage;          // 20261119 ZJH 按下时的图像坐标
    QPointF m_ptPressWidget;         // 20261119 ZJH 按下时的窗口坐标
    EditShape m_shapeAtPress;        // 20261119 ZJH 按下时的框
    QPointF m_ptOffsetAtPress;       // 20261119 ZJH 按下时的平移
    bool m_bSpace = false;           // 20261119 ZJH 空格按着（平移）
    int m_nBrush = 0;                // 20261120 ZJH 画笔：0 不画、1 涂掉、2 擦回
    double m_dBrushR = 15;           // 20261120 ZJH 笔的半径（图像像素）
    bool m_bBrushing = false;        // 20261120 ZJH 正在画
    QList<MaskDot> m_listPending;    // 20261120 ZJH 这一下正在画的点
    QPointF m_ptHover;               // 20261120 ZJH 鼠标所在的图像坐标（画笔光圈）
    bool m_bHover = false;           // 20261120 ZJH 鼠标在画布上
    int m_nDraw = 0;                 // 20261120 ZJH 拖出新框：0 不拖、1 训练区域、2 搜索区域
    bool m_bDrawing = false;         // 20261120 ZJH 正在拖新框
    QRectF m_rcDrawing;              // 20261120 ZJH 正在拖的新框（图像坐标）
    QList<GlueNode> m_listDrawPath;  // 20261126 ZJH 正在画的胶路
    mutable int m_nVertex = -1;      // 20261126 ZJH 命中 / 正在拖的胶路点
    void finishPath();               // 20261126 ZJH 画胶路结束：够 2 个点就交出去
};

}  // namespace gw
