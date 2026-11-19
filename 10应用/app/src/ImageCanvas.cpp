// 20261119 ZJH 钉图画布实现
#include "ImageCanvas.h"

#include <QKeyEvent>
#include <QLineF>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <cmath>
#include <numbers>

namespace gw {

namespace {

constexpr double s_dDegToRad = std::numbers::pi / 180.0;
constexpr double s_dGrip = 8;  // 20261119 ZJH 手柄命中半径（窗口像素）

// 20261119 ZJH 画面配色（集中在一处，贴牌时换这里）
const QColor s_colorOk(64, 214, 140);       // 20261119 ZJH 合格的结果
const QColor s_colorNg(255, 92, 92);        // 20261119 ZJH 不合格的结果
const QColor s_colorEdit(255, 214, 64);     // 20261119 ZJH 正在编辑的框
const QColor s_colorText(141, 154, 173);    // 20261119 ZJH 提示文字
const QColor s_colorMask(255, 64, 64, 90);  // 20261120 ZJH 画笔涂掉的地方（半透明红）

// 20261119 ZJH 方向向量（y 向下时逆时针为正）
QPointF dirOf(double dDeg) {
    return {std::cos(dDeg * s_dDegToRad), -std::sin(dDeg * s_dDegToRad)};
}
QPointF normalOf(double dDeg) {
    return {std::sin(dDeg * s_dDegToRad), std::cos(dDeg * s_dDegToRad)};
}

}  // namespace

ImageCanvas::ImageCanvas(QWidget* pParent) : QWidget(pParent) {
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);  // 20261119 ZJH 收空格键
    setMinimumSize(320, 240);
    setToolTip(QStringLiteral("滚轮缩放，按住中键或空格拖动平移，双击复位；虚线框可拖动、拖手柄改大小"));
    QPalette pal = palette();
    pal.setColor(QPalette::Window, Qt::black);
    setAutoFillBackground(true);
    setPalette(pal);
}

// 20261119 ZJH 换图
void ImageCanvas::setImage(const Image& img) {
    const QSize sizeOld = m_qimage.size();
    if (img.isNull()) {
        m_qimage = QImage();
    } else if (img.format() == PixelFormat::Mono8) {
        // 20261119 ZJH 按行跨度包装再深拷一份（界面线程自己持有，不依赖内核缓冲区的生命周期）
        m_qimage = QImage(img.constData(), img.width(), img.height(), static_cast<int>(img.stride()),
                          QImage::Format_Grayscale8)
                       .copy();
    } else if (img.format() == PixelFormat::Rgb8) {
        m_qimage =
            QImage(img.constData(), img.width(), img.height(), static_cast<int>(img.stride()), QImage::Format_RGB888)
                .copy();
    }
    // 20261119 ZJH 尺寸变了才重新适配，换帧时保持缩放
    if (!m_bFitted || m_qimage.size() != sizeOld) {
        resetView();
    }
    update();
}

// 20261119 ZJH 整图适配
void ImageCanvas::resetView() {
    if (m_qimage.isNull() || width() < 10 || height() < 10) {
        m_bFitted = false;
        return;
    }
    m_dScale = std::min(double(width()) / m_qimage.width(), double(height()) / m_qimage.height());
    m_ptOffset = QPointF((width() - m_qimage.width() * m_dScale) / 2, (height() - m_qimage.height() * m_dScale) / 2);
    m_bFitted = true;
    update();
}

void ImageCanvas::resizeEvent(QResizeEvent*) {
    resetView();
}

// 20261119 ZJH 图像像素中心 (x, y) 在窗口里：像素 0 占 [-0.5, 0.5]
QPointF ImageCanvas::toWidget(const QPointF& ptImage) const {
    return (ptImage + QPointF(0.5, 0.5)) * m_dScale + m_ptOffset;
}

QPointF ImageCanvas::toImage(const QPointF& ptWidget) const {
    return (ptWidget - m_ptOffset) / m_dScale - QPointF(0.5, 0.5);
}

// 20261119 ZJH 画
void ImageCanvas::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    // 20261119 ZJH 没图：提示
    if (m_qimage.isNull()) {
        painter.setPen(s_colorText);
        painter.drawText(rect(), Qt::AlignCenter, m_strPlaceholder);
        return;
    }
    painter.drawImage(QRectF(m_ptOffset, QSizeF(m_qimage.width() * m_dScale, m_qimage.height() * m_dScale)), m_qimage);
    // 20261119 ZJH 结果：实线
    for (const Graphic& graphic : m_listGraphics) {
        QPen pen(graphic.bOk ? s_colorOk : s_colorNg, 2);
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);
        switch (graphic.eKind) {
            case Graphic::Kind::Cross: {
                const QPointF pt = toWidget(graphic.pt1);
                const double dR = std::max(4.0, graphic.dRadius * m_dScale);
                painter.drawLine(pt - QPointF(dR, 0), pt + QPointF(dR, 0));
                painter.drawLine(pt - QPointF(0, dR), pt + QPointF(0, dR));
                break;
            }
            case Graphic::Kind::Line:
                painter.drawLine(toWidget(graphic.pt1), toWidget(graphic.pt2));
                break;
            case Graphic::Kind::Circle:
                painter.drawEllipse(toWidget(graphic.pt1), graphic.dRadius * m_dScale, graphic.dRadius * m_dScale);
                break;
            case Graphic::Kind::Polyline: {
                QPolygonF poly;
                for (const QPointF& pt : graphic.listPoints) {
                    poly << toWidget(pt);
                }
                painter.setPen(QPen(graphic.bOk ? s_colorOk : s_colorNg, 1.5));
                painter.drawPolyline(poly);
                break;
            }
            case Graphic::Kind::Text:
                painter.drawText(toWidget(graphic.pt1), graphic.strText);
                break;
        }
    }
    drawShape(painter);
    // 20261120 ZJH 画笔光圈：跟着鼠标，大小就是笔的大小
    if (m_nBrush != 0 && m_bHover) {
        painter.save();
        painter.setPen(QPen(m_nBrush == 2 ? Qt::white : QColor(255, 64, 64), 1.5));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(toWidget(m_ptHover), m_dBrushR * m_dScale, m_dBrushR * m_dScale);
        painter.restore();
    }
}

// 20261120 ZJH 画掩模：按顺序涂的并进来、擦的减出去，只画在训练框里
void ImageCanvas::drawMask(QPainter& painter, const QRectF& rcClip) const {
    if (m_shape.listMask.isEmpty() && m_listPending.isEmpty()) {
        return;
    }
    QPainterPath path;
    const auto add = [&](const MaskDot& dot) {
        QPainterPath circle;
        circle.addEllipse(toWidget(dot.pt), dot.dR * m_dScale, dot.dR * m_dScale);
        path = dot.bErase ? path.subtracted(circle) : path.united(circle);
    };
    for (const MaskDot& dot : m_shape.listMask) {
        add(dot);
    }
    for (const MaskDot& dot : m_listPending) {
        add(dot);
    }
    painter.save();
    painter.setClipRect(rcClip);
    painter.setPen(Qt::NoPen);
    painter.setBrush(s_colorMask);
    painter.drawPath(path);
    painter.restore();
}

// 20261120 ZJH 画笔开关、大小
void ImageCanvas::setBrush(int nMode, double dRadius) {
    m_nBrush = nMode;
    m_dBrushR = std::max(1.0, dRadius);
    m_bBrushing = false;
    m_listPending.clear();
    setCursor(nMode != 0 ? Qt::CrossCursor : Qt::ArrowCursor);
    update();
}

// 20261120 ZJH 鼠标离开：不画光圈
void ImageCanvas::leaveEvent(QEvent*) {
    m_bHover = false;
    update();
}

// 20261119 ZJH 画当前工具的框（虚线 + 手柄）
void ImageCanvas::drawShape(QPainter& painter) const {
    if (m_shape.eKind == EditShape::Kind::None) {
        return;
    }
    QPen pen(s_colorEdit, 1.5, Qt::DashLine);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    const auto handle = [&](const QPointF& ptWidget) {
        painter.save();
        painter.setPen(QPen(s_colorEdit, 1));
        painter.setBrush(s_colorEdit);
        painter.drawRect(QRectF(ptWidget - QPointF(4, 4), QSizeF(8, 8)));
        painter.restore();
    };
    const QPointF ptC = toWidget(m_shape.ptCenter);
    if (m_shape.eKind == EditShape::Kind::Rect) {
        const QRectF rc(toWidget(m_shape.ptCenter - QPointF(m_shape.dW / 2, m_shape.dH / 2)),
                        QSizeF(m_shape.dW * m_dScale, m_shape.dH * m_dScale));
        drawMask(painter, rc);  // 20261120 ZJH 先画掩模，框线压在上面
        painter.drawRect(rc);
        handle(rc.bottomRight());
        // 20261119 ZJH 定位点：可拖的十字加小圆
        if (m_shape.optOrigin) {
            const QPointF pt = toWidget(*m_shape.optOrigin);
            painter.setPen(QPen(Qt::white, 1.5));
            painter.drawLine(pt - QPointF(12, 0), pt + QPointF(12, 0));
            painter.drawLine(pt - QPointF(0, 12), pt + QPointF(0, 12));
            painter.drawEllipse(pt, 12, 12);
            painter.drawText(pt + QPointF(14, -10), QStringLiteral("定位点（可拖）"));
        }
    } else if (m_shape.eKind == EditShape::Kind::RotRect) {
        const QPointF ptU = dirOf(m_shape.dAngleDeg);
        const QPointF ptV = normalOf(m_shape.dAngleDeg);
        const QPointF a = m_shape.ptCenter - ptU * m_shape.dHalfLen - ptV * m_shape.dHalfWidth;
        const QPointF b = m_shape.ptCenter + ptU * m_shape.dHalfLen - ptV * m_shape.dHalfWidth;
        const QPointF c = m_shape.ptCenter + ptU * m_shape.dHalfLen + ptV * m_shape.dHalfWidth;
        const QPointF d = m_shape.ptCenter - ptU * m_shape.dHalfLen + ptV * m_shape.dHalfWidth;
        painter.drawPolygon(QPolygonF{toWidget(a), toWidget(b), toWidget(c), toWidget(d)});
        // 20261119 ZJH 方向箭头
        const QPointF ptTip = toWidget(m_shape.ptCenter + ptU * m_shape.dHalfLen);
        painter.drawLine(ptC, ptTip);
        handle(ptTip);
    } else if (m_shape.eKind == EditShape::Kind::Annulus) {
        painter.drawEllipse(ptC, m_shape.dRIn * m_dScale, m_shape.dRIn * m_dScale);
        painter.drawEllipse(ptC, m_shape.dROut * m_dScale, m_shape.dROut * m_dScale);
        handle(ptC + QPointF(m_shape.dRIn * m_dScale, 0));
        handle(ptC + QPointF(m_shape.dROut * m_dScale, 0));
        handle(ptC);
    }
}

// 20261119 ZJH 命中检测
ImageCanvas::Grip ImageCanvas::hitTest(const QPointF& ptWidget) const {
    const auto near = [&](const QPointF& pt) { return QLineF(pt, ptWidget).length() <= s_dGrip; };
    const QPointF ptImage = toImage(ptWidget);
    switch (m_shape.eKind) {
        case EditShape::Kind::Rect: {
            if (m_shape.optOrigin && near(toWidget(*m_shape.optOrigin))) {
                return Grip::Origin;
            }
            const QPointF ptCorner = m_shape.ptCenter + QPointF(m_shape.dW / 2, m_shape.dH / 2);
            if (near(toWidget(ptCorner))) {
                return Grip::Corner;
            }
            if (std::abs(ptImage.x() - m_shape.ptCenter.x()) <= m_shape.dW / 2 &&
                std::abs(ptImage.y() - m_shape.ptCenter.y()) <= m_shape.dH / 2) {
                return Grip::Body;
            }
            break;
        }
        case EditShape::Kind::RotRect: {
            if (near(toWidget(m_shape.ptCenter + dirOf(m_shape.dAngleDeg) * m_shape.dHalfLen))) {
                return Grip::End;
            }
            const QPointF ptRel = ptImage - m_shape.ptCenter;
            const double dU = QPointF::dotProduct(ptRel, dirOf(m_shape.dAngleDeg));
            const double dV = QPointF::dotProduct(ptRel, normalOf(m_shape.dAngleDeg));
            if (std::abs(dU) <= m_shape.dHalfLen && std::abs(dV) <= std::max(m_shape.dHalfWidth, 4 / m_dScale)) {
                return Grip::Body;
            }
            break;
        }
        case EditShape::Kind::Annulus: {
            const QPointF ptC = toWidget(m_shape.ptCenter);
            if (near(ptC + QPointF(m_shape.dRIn * m_dScale, 0))) {
                return Grip::Inner;
            }
            if (near(ptC + QPointF(m_shape.dROut * m_dScale, 0))) {
                return Grip::Outer;
            }
            if (QLineF(ptImage, m_shape.ptCenter).length() <= m_shape.dROut) {
                return Grip::Body;
            }
            break;
        }
        case EditShape::Kind::None:
            break;
    }
    return Grip::None;
}

void ImageCanvas::wheelEvent(QWheelEvent* pEvent) {
    if (m_qimage.isNull()) {
        return;
    }
    const QPointF ptMouse = pEvent->position();
    const QPointF ptImage = toImage(ptMouse);  // 20261119 ZJH 以光标为中心缩放
    const double dFactor = pEvent->angleDelta().y() > 0 ? 1.25 : 0.8;
    m_dScale = std::clamp(m_dScale * dFactor, 0.05, 40.0);
    m_ptOffset = ptMouse - (ptImage + QPointF(0.5, 0.5)) * m_dScale;
    update();
}

void ImageCanvas::mousePressEvent(QMouseEvent* pEvent) {
    m_ptPressWidget = pEvent->position();
    m_ptPressImage = toImage(m_ptPressWidget);
    m_shapeAtPress = m_shape;
    m_ptOffsetAtPress = m_ptOffset;
    // 20261119 ZJH 中键或空格 + 左键：平移
    if (pEvent->button() == Qt::MiddleButton || (pEvent->button() == Qt::LeftButton && m_bSpace)) {
        m_eGrip = Grip::Pan;
        return;
    }
    // 20261120 ZJH 画笔开着：左键按下开始画
    if (m_nBrush != 0 && pEvent->button() == Qt::LeftButton) {
        m_bBrushing = true;
        m_listPending = {MaskDot{m_ptPressImage, m_dBrushR, m_nBrush == 2}};
        update();
        return;
    }
    m_eGrip = pEvent->button() == Qt::LeftButton ? hitTest(m_ptPressWidget) : Grip::None;
}

void ImageCanvas::mouseMoveEvent(QMouseEvent* pEvent) {
    const QPointF ptWidget = pEvent->position();
    // 20261120 ZJH 画笔：记下光圈位置；正在画就每挪三分之一笔宽加一点
    if (m_nBrush != 0) {
        m_ptHover = toImage(ptWidget);
        m_bHover = true;
        if (m_bBrushing) {
            const QPointF ptImage = toImage(ptWidget);
            if (m_listPending.isEmpty() || QLineF(m_listPending.last().pt, ptImage).length() >= m_dBrushR / 3) {
                m_listPending.append(MaskDot{ptImage, m_dBrushR, m_nBrush == 2});
            }
        }
        if (m_eGrip != Grip::Pan) {
            update();
            return;
        }
    }
    // 20261119 ZJH 没在拖：按命中改光标
    if (m_eGrip == Grip::None) {
        const Grip grip = hitTest(ptWidget);
        setCursor(grip == Grip::None ? Qt::ArrowCursor : (grip == Grip::Body ? Qt::SizeAllCursor : Qt::CrossCursor));
        return;
    }
    if (m_eGrip == Grip::Pan) {
        m_ptOffset = m_ptOffsetAtPress + (ptWidget - m_ptPressWidget);
        update();
        return;
    }
    const QPointF ptImage = toImage(ptWidget);
    const QPointF ptDelta = ptImage - m_ptPressImage;
    EditShape shape = m_shapeAtPress;
    switch (m_eGrip) {
        case Grip::Body:
            shape.ptCenter += ptDelta;
            if (shape.optOrigin) {
                *shape.optOrigin += ptDelta;
            }
            break;
        case Grip::Corner: {
            // 20261119 ZJH 右下角：左上角不动
            const QPointF ptTopLeft = m_shapeAtPress.ptCenter - QPointF(m_shapeAtPress.dW / 2, m_shapeAtPress.dH / 2);
            shape.dW = std::max(8.0, ptImage.x() - ptTopLeft.x());
            shape.dH = std::max(8.0, ptImage.y() - ptTopLeft.y());
            shape.ptCenter = ptTopLeft + QPointF(shape.dW / 2, shape.dH / 2);
            break;
        }
        case Grip::Origin:
            shape.optOrigin = ptImage;
            break;
        case Grip::End: {
            // 20261119 ZJH 拖箭头：改方向和半长
            const QPointF ptRel = ptImage - shape.ptCenter;
            shape.dHalfLen = std::max(3.0, std::hypot(ptRel.x(), ptRel.y()));
            shape.dAngleDeg = std::atan2(-ptRel.y(), ptRel.x()) / s_dDegToRad;
            break;
        }
        case Grip::Inner:
            shape.dRIn = std::clamp(QLineF(ptImage, shape.ptCenter).length(), 1.0, shape.dROut - 2);
            break;
        case Grip::Outer:
            shape.dROut = std::max(shape.dRIn + 2, QLineF(ptImage, shape.ptCenter).length());
            break;
        default:
            break;
    }
    m_shape = shape;
    update();
    Q_EMIT shapeDragged(shape);
}

void ImageCanvas::mouseReleaseEvent(QMouseEvent*) {
    // 20261120 ZJH 画笔松手：把这一下交出去
    if (m_bBrushing) {
        m_bBrushing = false;
        const QList<MaskDot> listDots = m_listPending;
        m_listPending.clear();
        Q_EMIT brushPainted(listDots);
        update();
        return;
    }
    const bool bWasEditing = m_eGrip != Grip::None && m_eGrip != Grip::Pan;
    m_eGrip = Grip::None;
    if (bWasEditing) {
        Q_EMIT shapeDropped();
    }
}

void ImageCanvas::mouseDoubleClickEvent(QMouseEvent*) {
    resetView();
}

void ImageCanvas::keyPressEvent(QKeyEvent* pEvent) {
    if (pEvent->key() == Qt::Key_Space && !pEvent->isAutoRepeat()) {
        m_bSpace = true;
        setCursor(Qt::OpenHandCursor);
    }
    QWidget::keyPressEvent(pEvent);
}

void ImageCanvas::keyReleaseEvent(QKeyEvent* pEvent) {
    if (pEvent->key() == Qt::Key_Space && !pEvent->isAutoRepeat()) {
        m_bSpace = false;
        setCursor(Qt::ArrowCursor);
    }
    QWidget::keyReleaseEvent(pEvent);
}

}  // namespace gw
