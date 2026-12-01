// 20261119 ZJH 钉图画布实现
#include "ImageCanvas.h"

#include <QKeyEvent>
#include <QLineF>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <cmath>
#include <numbers>

#include "gw/store/HeatmapPaint.h"

namespace gw {

namespace {

constexpr double s_dDegToRad = std::numbers::pi / 180.0;
constexpr double s_dGrip = 8;  // 20261119 ZJH 手柄命中半径（窗口像素）

// 20261119 ZJH 画面配色（集中在一处，贴牌时换这里）
const QColor s_colorOk(64, 214, 140);        // 20261119 ZJH 合格的结果
const QColor s_colorNg(255, 92, 92);         // 20261119 ZJH 不合格的结果
const QColor s_colorWarn(255, 214, 64);      // 20261126 ZJH 要人留意的结果（黄）
const QColor s_colorEdit(255, 214, 64);      // 20261119 ZJH 正在编辑的框
const QColor s_colorText(141, 154, 173);     // 20261119 ZJH 提示文字
const QColor s_colorMask(255, 64, 64, 90);   // 20261120 ZJH 画笔涂掉的地方（半透明红）
const QColor s_colorSearch(96, 196, 255);    // 20261120 ZJH 搜索区域
const QColor s_colorArcStart(64, 208, 224);  // 20261130 ZJH 卡尺扇形弧的起点圆点（青）
const QColor s_colorArcEnd(255, 92, 92);     // 20261130 ZJH 卡尺扇形弧的终点圆点（红）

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

// 20261125 ZJH 字块挪到不压着已写字块的地方：先往下、到底了往上，一次挪过压着的那块；挪不开就留在原处
void ImageCanvas::placeTextBlock(QRectF& rcText, QList<QRectF>& listPlaced, double dCanvasHeight) {
    const double dMaxTop = std::max(0.0, dCanvasHeight - rcText.height());
    const auto hit = [&](const QRectF& rc) -> const QRectF* {
        for (const QRectF& rcOld : listPlaced) {
            if (rcOld.intersects(rc)) {
                return &rcOld;
            }
        }
        return nullptr;
    };
    QRectF rcTry = rcText;
    bool bFree = false;
    for (int nDir : {1, -1}) {
        rcTry = rcText;
        for (int nStep = 0; nStep <= listPlaced.size(); ++nStep) {
            const QRectF* pHit = hit(rcTry);
            if (!pHit) {
                bFree = true;
                break;
            }
            rcTry.moveTop(nDir > 0 ? pHit->bottom() + 1 : pHit->top() - rcTry.height() - 1);
            if (rcTry.top() < 0 || rcTry.top() > dMaxTop) {
                break;
            }
        }
        if (bFree) {
            break;
        }
    }
    if (bFree) {
        rcText = rcTry;
    }
    listPlaced.append(rcText);
}

// 20261119 ZJH 画
void ImageCanvas::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    // 20261119 ZJH 没图：提示
    if (m_qimage.isNull()) {
        painter.setPen(s_colorText);
        // 20261126 ZJH 字长了折行（“没检成：原因”里常带一长串路径，原来一行居中、两头都被截掉）
        painter.drawText(rect().adjusted(8, 8, -8, -8), Qt::AlignCenter | Qt::TextWrapAnywhere, m_strPlaceholder);
        return;
    }
    painter.drawImage(QRectF(m_ptOffset, QSizeF(m_qimage.width() * m_dScale, m_qimage.height() * m_dScale)), m_qimage);
    // 20261119 ZJH 结果：实线
    QList<QRectF> listTextPlaced;  // 20261125 ZJH 已经写上去的字块，后写的避开（OK 标记和测距标注挤在左上角时叠在一起）
    for (const Graphic& graphic : m_listGraphics) {
        // 20261126 ZJH 不合格红、要提醒黄（字符识别置信度低、蓝膜角上贴边的那颗、标定板上差得多的点）、合格绿
        const QColor colorNow = !graphic.bOk ? s_colorNg : (graphic.bWarn ? s_colorWarn : s_colorOk);
        QPen pen(colorNow, 2);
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
                painter.setPen(QPen(colorNow, 1.5));
                painter.drawPolyline(poly);
                break;
            }
            case Graphic::Kind::Text: {
                // 20261125 ZJH 字底下垫一块半透明深色，图亮的地方也看得清；挪进画布里，不出边
                const QFontMetrics metrics(painter.font());
                QRectF rcText = metrics.boundingRect(graphic.strText).adjusted(-3, -1, 3, 1);
                rcText.moveTopLeft(toWidget(graphic.pt1) - QPointF(0, metrics.ascent()));
                rcText.moveLeft(std::clamp(rcText.left(), 0.0, std::max(0.0, width() - rcText.width())));
                rcText.moveTop(std::clamp(rcText.top(), 0.0, std::max(0.0, height() - rcText.height())));
                placeTextBlock(rcText, listTextPlaced, height());
                painter.fillRect(rcText, QColor(0, 0, 0, 170));
                painter.drawText(rcText, Qt::AlignCenter, graphic.strText);
                break;
            }
            case Graphic::Kind::Heatmap:
                // 20261129 ZJH 异常检测的热力图：图像坐标（像素左上边为 0）→ 画布
                paintHeatmap(painter, graphic,
                             QTransform::fromScale(m_dScale, m_dScale) *
                                 QTransform::fromTranslate(m_ptOffset.x(), m_ptOffset.y()));
                break;
        }
    }
    // 20261124 ZJH 一图多件选中的那一件：白色虚线框
    if (m_polyHighlight.size() > 1) {
        QPolygonF poly;
        for (const QPointF& pt : m_polyHighlight) {
            poly << toWidget(pt);
        }
        painter.save();
        painter.setPen(QPen(Qt::white, 1.5, Qt::DashLine));
        painter.setBrush(Qt::NoBrush);
        painter.drawPolygon(poly);
        painter.restore();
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
void ImageCanvas::drawMask(QPainter& painter, const QPainterPath& pathClip) const {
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
    painter.setClipPath(pathClip);
    painter.setPen(Qt::NoPen);
    painter.setBrush(s_colorMask);
    painter.drawPath(path);
    painter.restore();
}

// 20261120 ZJH 拖出新框：开、关（开的时候画笔关掉）
void ImageCanvas::setDrawMode(int nMode) {
    m_nDraw = nMode;
    m_bDrawing = false;
    m_listDrawPath.clear();  // 20261126 ZJH 换模式时没画完的胶路不要
    if (nMode != 0) {
        m_nBrush = 0;
    }
    setCursor(nMode != 0 ? Qt::CrossCursor : Qt::ArrowCursor);
    update();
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

// 20261120 ZJH 训练区域四个角：中心 ± 沿方向半宽 ± 垂直方向半高（左上、右上、右下、左下）
QList<QPointF> ImageCanvas::rectCorners(const EditShape& shape) const {
    const QPointF ptU = dirOf(shape.dAngleDeg) * (shape.dW / 2);
    const QPointF ptV = normalOf(shape.dAngleDeg) * (shape.dH / 2);
    return {shape.ptCenter - ptU - ptV, shape.ptCenter + ptU - ptV, shape.ptCenter + ptU + ptV,
            shape.ptCenter - ptU + ptV};
}

// 20261120 ZJH 转方向圆点：上边中点再往外 24 个窗口像素
QPointF ImageCanvas::rotateHandle(const EditShape& shape) const {
    return shape.ptCenter - normalOf(shape.dAngleDeg) * (shape.dH / 2 + 24 / m_dScale);
}

// 20261119 ZJH 画当前工具的框（虚线 + 手柄）
void ImageCanvas::drawShape(QPainter& painter) const {
    // 20261120 ZJH 正在拖新框：只画它
    if (m_bDrawing) {
        painter.setPen(QPen(m_nDraw == 2 ? s_colorSearch : s_colorEdit, 1.5, Qt::DashLine));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(QRectF(toWidget(m_rcDrawing.topLeft()), toWidget(m_rcDrawing.bottomRight())));
    }
    // 20261126 ZJH 正在画胶路：已点的点连起来，最后一个点连到鼠标
    if (m_nDraw == 3 && !m_listDrawPath.isEmpty()) {
        painter.save();
        painter.setPen(QPen(s_colorEdit, 1.5, Qt::DashLine));
        PlacedGluePath pathDrawing;
        pathDrawing.listNodes = m_listDrawPath;
        QPolygonF poly;
        for (const QPointF& pt :
             m_listDrawPath.size() > 1 ? pathDrawing.dense() : QList<QPointF>{m_listDrawPath[0].pt}) {
            poly << toWidget(pt);
        }
        if (m_bHover) {
            poly << toWidget(m_ptHover);
        }
        painter.drawPolyline(poly);
        for (const GlueNode& node : m_listDrawPath) {
            painter.drawEllipse(toWidget(node.pt), node.bArc ? 5 : 3, node.bArc ? 5 : 3);
        }
        painter.restore();
    }
    if (m_shape.eKind == EditShape::Kind::None) {
        return;
    }
    QPen pen(s_colorEdit, 1.5, Qt::DashLine);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    const auto handle = [&](const QPointF& ptWidget, const QColor& color) {
        painter.save();
        painter.setPen(QPen(color, 1));
        painter.setBrush(color);
        painter.drawRect(QRectF(ptWidget - QPointF(4, 4), QSizeF(8, 8)));
        painter.restore();
    };
    const QPointF ptC = toWidget(m_shape.ptCenter);
    if (m_shape.eKind == EditShape::Kind::Rect) {
        // 20261120 ZJH 搜索区域：蓝色虚线正矩形，四个角有手柄
        if (m_shape.optSearch) {
            painter.save();
            painter.setPen(QPen(s_colorSearch, 1.5, Qt::DashLine));
            const QRectF rcSearch(toWidget(m_shape.optSearch->topLeft()), toWidget(m_shape.optSearch->bottomRight()));
            painter.drawRect(rcSearch);
            painter.drawText(rcSearch.topLeft() + QPointF(4, -4), QStringLiteral("搜索区域"));
            for (const QPointF& pt :
                 {rcSearch.topLeft(), rcSearch.topRight(), rcSearch.bottomRight(), rcSearch.bottomLeft()}) {
                handle(pt, s_colorSearch);
            }
            painter.restore();
        }
        // 20261120 ZJH 训练区域：旋转矩形，先画掩模，框线压在上面；四个角手柄 + 转方向圆点
        QPolygonF poly;
        for (const QPointF& pt : rectCorners(m_shape)) {
            poly << toWidget(pt);
        }
        QPainterPath pathRect;
        pathRect.addPolygon(poly);
        pathRect.closeSubpath();
        drawMask(painter, pathRect);
        painter.drawPolygon(poly);
        for (const QPointF& pt : poly) {
            handle(pt, s_colorEdit);
        }
        const QPointF ptTopMid = (poly[0] + poly[1]) / 2;
        const QPointF ptRot = toWidget(rotateHandle(m_shape));
        painter.drawLine(ptTopMid, ptRot);
        painter.save();
        painter.setPen(QPen(s_colorEdit, 1.5));
        painter.setBrush(s_colorEdit);
        painter.drawEllipse(ptRot, 5, 5);
        painter.restore();
        // 20261119 ZJH 定位点：可拖的十字加小圆
        if (m_shape.optOrigin) {
            const QPointF pt = toWidget(*m_shape.optOrigin);
            painter.setPen(QPen(Qt::white, 1.5));
            painter.drawLine(pt - QPointF(12, 0), pt + QPointF(12, 0));
            painter.drawLine(pt - QPointF(0, 12), pt + QPointF(0, 12));
            painter.drawEllipse(pt, 12, 12);
            painter.drawText(pt + QPointF(14, -10), QStringLiteral("定位点（可拖）"));
        }
    } else if (m_shape.eKind == EditShape::Kind::Path) {
        // 20261126 ZJH 胶路：虚线连起来（圆弧按圆弧画），每个点一个手柄（圆弧经过点画圆的）
        PlacedGluePath path;
        path.listNodes = m_shape.listPath;
        path.bClosed = m_shape.bClosed;
        QPolygonF poly;
        for (const QPointF& pt : path.dense()) {
            poly << toWidget(pt);
        }
        painter.drawPolyline(poly);
        for (const GlueNode& node : m_shape.listPath) {
            if (node.bArc) {
                painter.save();
                painter.setPen(QPen(s_colorEdit, 1.5));
                painter.setBrush(s_colorEdit);
                painter.drawEllipse(toWidget(node.pt), 5, 5);
                painter.restore();
            } else {
                handle(toWidget(node.pt), s_colorEdit);
            }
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
        handle(ptTip, s_colorEdit);
        // 20261122 ZJH 长边中间的圆点：拖它改宽度（窄的时候挪到边外一点）
        handle(sideHandleWidget(), s_colorEdit);
    } else if (m_shape.eKind == EditShape::Kind::Annulus || m_shape.eKind == EditShape::Kind::Circle) {
        // 20261126 ZJH 区域类工具的圆、圆环：掩模画在形状里（圆环挖掉内圆）
        QPainterPath pathClip;
        pathClip.addEllipse(ptC, m_shape.dROut * m_dScale, m_shape.dROut * m_dScale);
        if (m_shape.eKind == EditShape::Kind::Annulus) {
            QPainterPath pathInner;
            pathInner.addEllipse(ptC, m_shape.dRIn * m_dScale, m_shape.dRIn * m_dScale);
            pathClip = pathClip.subtracted(pathInner);
        }
        drawMask(painter, pathClip);
        // 20261126 ZJH 圆：一个外圆、半径手柄和中心手柄
        if (m_shape.eKind == EditShape::Kind::Circle) {
            painter.drawEllipse(ptC, m_shape.dROut * m_dScale, m_shape.dROut * m_dScale);
            handle(ptC + QPointF(m_shape.dROut * m_dScale, 0), s_colorEdit);
            handle(ptC, s_colorEdit);
            return;
        }
        // 20261130 ZJH 卡尺扇形（找圆）：内外两条弧、两头的边、每把卡尺的框，弧的起点 / 终点圆点
        if (m_shape.nCalipers > 0) {
            const bool bFullCircle = m_shape.dArcSpanDeg >= 359.999;                        // 20261130 ZJH 整圈
            const double dRIn = m_shape.dRIn * m_dScale, dROut = m_shape.dROut * m_dScale;  // 20261130 ZJH 窗口上的半径
            if (bFullCircle) {
                painter.drawEllipse(ptC, dRIn, dRIn);
                painter.drawEllipse(ptC, dROut, dROut);
            } else {
                // 20261130 ZJH QPainter 的弧也是 0° 朝右、逆时针为正，单位 1/16 度
                const int nStart16 = qRound(m_shape.dArcStartDeg * 16), nSpan16 = qRound(m_shape.dArcSpanDeg * 16);
                painter.drawArc(QRectF(ptC.x() - dRIn, ptC.y() - dRIn, 2 * dRIn, 2 * dRIn), nStart16, nSpan16);
                painter.drawArc(QRectF(ptC.x() - dROut, ptC.y() - dROut, 2 * dROut, 2 * dROut), nStart16, nSpan16);
                for (const double dPhi : {m_shape.dArcStartDeg, m_shape.dArcStartDeg + m_shape.dArcSpanDeg}) {
                    painter.drawLine(ptC + dirOf(dPhi) * dRIn, ptC + dirOf(dPhi) * dROut);
                }
            }
            // 20261130 ZJH 每把卡尺一个框：位置和找圆运行时放卡尺的算法一样（整圈首尾不重复，一段弧首尾都放）
            painter.save();
            painter.setPen(QPen(s_colorEdit, 1));
            const double dMid = (m_shape.dRIn + m_shape.dROut) / 2, dHalfLen = (m_shape.dROut - m_shape.dRIn) / 2;
            for (int i = 0; i < m_shape.nCalipers; ++i) {
                const double dPhi =
                    m_shape.dArcStartDeg + (bFullCircle ? 360.0 * i / m_shape.nCalipers
                                                        : m_shape.dArcSpanDeg * i / std::max(1, m_shape.nCalipers - 1));
                const QPointF ptU = dirOf(dPhi), ptV = normalOf(dPhi);
                const QPointF ptCal = m_shape.ptCenter + ptU * dMid;
                const QPointF ptHalfU = ptU * dHalfLen, ptHalfV = ptV * (m_shape.dCaliperWidth / 2);
                painter.drawPolygon(QPolygonF{toWidget(ptCal - ptHalfU - ptHalfV), toWidget(ptCal + ptHalfU - ptHalfV),
                                              toWidget(ptCal + ptHalfU + ptHalfV),
                                              toWidget(ptCal - ptHalfU + ptHalfV)});
            }
            painter.restore();
            const QPointF ptDir = dirOf(annulusHandleAngle());
            handle(ptC + ptDir * dRIn, s_colorEdit);
            handle(ptC + ptDir * dROut, s_colorEdit);
            handle(ptC, s_colorEdit);
            // 20261130 ZJH 弧的起点（青）、终点（红）圆点
            painter.save();
            painter.setPen(QPen(Qt::white, 1));
            painter.setBrush(s_colorArcStart);
            painter.drawEllipse(arcHandleWidget(false), 7, 7);
            painter.setBrush(s_colorArcEnd);
            painter.drawEllipse(arcHandleWidget(true), 7, 7);
            painter.restore();
            return;
        }
        painter.drawEllipse(ptC, m_shape.dRIn * m_dScale, m_shape.dRIn * m_dScale);
        painter.drawEllipse(ptC, m_shape.dROut * m_dScale, m_shape.dROut * m_dScale);
        handle(ptC + QPointF(m_shape.dRIn * m_dScale, 0), s_colorEdit);
        handle(ptC + QPointF(m_shape.dROut * m_dScale, 0), s_colorEdit);
        handle(ptC, s_colorEdit);
    }
}

// 20261130 ZJH 圆环内外半径的圆点朝哪个方向
double ImageCanvas::annulusHandleAngle() const {
    // 20261130 ZJH 卡尺扇形只有一段弧：放在弧的正中（朝右那里可能没有弧）
    if (m_shape.nCalipers > 0 && m_shape.dArcSpanDeg < 359.999) {
        return m_shape.dArcStartDeg + m_shape.dArcSpanDeg / 2;
    }
    return 0;  // 20261130 ZJH 别的都朝右
}

// 20261130 ZJH 弧的起点 / 终点圆点的窗口位置
QPointF ImageCanvas::arcHandleWidget(bool bEnd) const {
    const double dROut = m_shape.dROut * m_dScale;  // 20261130 ZJH 窗口上的外半径
    double dPhi = m_shape.dArcStartDeg;
    if (bEnd) {
        // 20261130 ZJH 整圈时终点和起点重合：终点圆点往回错开 8°（圆小时至少错开 24 个窗口像素，最多 90°），两个都点得到
        const double dBack = std::clamp(24.0 / std::max(1.0, dROut) / s_dDegToRad, 8.0, 90.0);
        dPhi += m_shape.dArcSpanDeg >= 359.999 ? 360 - dBack : m_shape.dArcSpanDeg;
    }
    return toWidget(m_shape.ptCenter) + dirOf(dPhi) * dROut;
}

// 20261122 ZJH 宽度圆点的窗口位置
QPointF ImageCanvas::sideHandleWidget() const {
    const QPointF ptC = toWidget(m_shape.ptCenter);
    const QPointF ptSide = toWidget(m_shape.ptCenter + normalOf(m_shape.dAngleDeg) * m_shape.dHalfWidth);
    const double dDist = QLineF(ptC, ptSide).length();
    // 20261122 ZJH 屏幕上离中心不到 3 个圆点半径：顺着横向挪到 3 个半径处（方向按卡尺的法向）
    if (dDist < 3 * s_dGrip) {
        const QPointF ptN = toWidget(m_shape.ptCenter + normalOf(m_shape.dAngleDeg)) - ptC;
        const double dLen = std::hypot(ptN.x(), ptN.y());
        return dLen > 0 ? ptC + ptN / dLen * (3 * s_dGrip) : ptSide;
    }
    return ptSide;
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
            if (near(toWidget(rotateHandle(m_shape)))) {
                return Grip::Rotate;
            }
            const QList<QPointF> listCorners = rectCorners(m_shape);
            for (int i = 0; i < 4; ++i) {
                if (near(toWidget(listCorners[i]))) {
                    return static_cast<Grip>(static_cast<int>(Grip::Corner0) + i);
                }
            }
            // 20261120 ZJH 搜索区域的四个角
            if (m_shape.optSearch) {
                const QRectF& rc = *m_shape.optSearch;
                const QPointF arrPts[4] = {rc.topLeft(), rc.topRight(), rc.bottomRight(), rc.bottomLeft()};
                for (int i = 0; i < 4; ++i) {
                    if (near(toWidget(arrPts[i]))) {
                        return static_cast<Grip>(static_cast<int>(Grip::Search0) + i);
                    }
                }
            }
            // 20261120 ZJH 落在训练区域里（换到框自己的方向上看）
            const QPointF ptRel = ptImage - m_shape.ptCenter;
            if (std::abs(QPointF::dotProduct(ptRel, dirOf(m_shape.dAngleDeg))) <= m_shape.dW / 2 &&
                std::abs(QPointF::dotProduct(ptRel, normalOf(m_shape.dAngleDeg))) <= m_shape.dH / 2) {
                return Grip::Body;
            }
            // 20261120 ZJH 搜索区域的边上（里面整块都算的话框外点哪儿都在挪它）
            if (m_shape.optSearch) {
                const QRectF rcWidget(toWidget(m_shape.optSearch->topLeft()),
                                      toWidget(m_shape.optSearch->bottomRight()));
                if (rcWidget.adjusted(-s_dGrip, -s_dGrip, s_dGrip, s_dGrip).contains(ptWidget) &&
                    !rcWidget.adjusted(s_dGrip, s_dGrip, -s_dGrip, -s_dGrip).contains(ptWidget)) {
                    return Grip::SearchBody;
                }
            }
            break;
        }
        case EditShape::Kind::RotRect: {
            if (near(toWidget(m_shape.ptCenter + dirOf(m_shape.dAngleDeg) * m_shape.dHalfLen))) {
                return Grip::End;
            }
            // 20261122 ZJH 宽度圆点（窄的时候已经挪到离中心 3 个圆点半径外，不和挪整把抢）
            if (near(sideHandleWidget())) {
                return Grip::Side;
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
            // 20261130 ZJH 卡尺扇形：弧的起点、终点圆点
            // （命中范围比别的手柄大一圈：12 个窗口像素，两端的圆点常在图边、纹理上，要好点中）
            if (m_shape.nCalipers > 0) {
                if (QLineF(arcHandleWidget(false), ptWidget).length() <= 12) {
                    return Grip::ArcStart;
                }
                if (QLineF(arcHandleWidget(true), ptWidget).length() <= 12) {
                    return Grip::ArcEnd;
                }
            }
            const QPointF ptDir = dirOf(annulusHandleAngle());  // 20261130 ZJH 半径圆点朝哪边（一段弧时在弧正中）
            if (near(ptC + ptDir * (m_shape.dRIn * m_dScale))) {
                return Grip::Inner;
            }
            if (near(ptC + ptDir * (m_shape.dROut * m_dScale))) {
                return Grip::Outer;
            }
            if (QLineF(ptImage, m_shape.ptCenter).length() <= m_shape.dROut) {
                return Grip::Body;
            }
            break;
        }
        case EditShape::Kind::Path: {
            // 20261126 ZJH 胶路：点上是拖这个点，线上是挪整条
            for (int i = 0; i < m_shape.listPath.size(); ++i) {
                if (near(toWidget(m_shape.listPath[i].pt))) {
                    m_nVertex = i;
                    return Grip::Vertex;
                }
            }
            PlacedGluePath path;
            path.listNodes = m_shape.listPath;
            path.bClosed = m_shape.bClosed;
            const QList<QPointF> listDense = path.dense();
            for (int i = 1; i < listDense.size(); ++i) {
                const QPointF ptA = toWidget(listDense[i - 1]), ptB = toWidget(listDense[i]);
                const QPointF ptAB = ptB - ptA;
                const double dLen2 = QPointF::dotProduct(ptAB, ptAB);
                const double dT =
                    dLen2 > 0 ? std::clamp(QPointF::dotProduct(ptWidget - ptA, ptAB) / dLen2, 0.0, 1.0) : 0.0;
                if (QLineF(ptA + ptAB * dT, ptWidget).length() <= s_dGrip / 2) {
                    return Grip::Body;
                }
            }
            break;
        }
        case EditShape::Kind::Circle: {
            // 20261126 ZJH 圆：半径手柄、圆里面整块挪
            if (near(toWidget(m_shape.ptCenter) + QPointF(m_shape.dROut * m_dScale, 0))) {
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
    // 20261126 ZJH 画胶路：左键加一个点（按住 Ctrl 是圆弧经过点），右键结束
    if (m_nDraw == 3) {
        if (pEvent->button() == Qt::LeftButton) {
            m_listDrawPath.append({m_ptPressImage, (pEvent->modifiers() & Qt::ControlModifier) != 0});
            update();
        } else if (pEvent->button() == Qt::RightButton) {
            finishPath();
        }
        return;
    }
    // 20261120 ZJH 拖出新框：左键按下开始
    if (m_nDraw != 0 && pEvent->button() == Qt::LeftButton) {
        m_bDrawing = true;
        m_rcDrawing = QRectF(m_ptPressImage, m_ptPressImage);
        update();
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
    // 20261126 ZJH 画胶路：记下鼠标，最后一个点连过来（中键、空格拖着平移照样能挪画面；评审改）
    if (m_nDraw == 3 && m_eGrip != Grip::Pan) {
        m_ptHover = toImage(ptWidget);
        m_bHover = true;
        update();
        return;
    }
    // 20261120 ZJH 正在拖新框
    if (m_bDrawing) {
        m_rcDrawing = QRectF(m_ptPressImage, toImage(ptWidget)).normalized();
        update();
        return;
    }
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
        setCursor(m_nDraw != 0
                      ? Qt::CrossCursor
                      : (grip == Grip::None
                             ? Qt::ArrowCursor
                             : (grip == Grip::Body || grip == Grip::SearchBody ? Qt::SizeAllCursor : Qt::CrossCursor)));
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
            // 20261126 ZJH 胶路整条挪
            for (GlueNode& node : shape.listPath) {
                node.pt += ptDelta;
            }
            shape.ptCenter += ptDelta;
            if (shape.optOrigin) {
                *shape.optOrigin += ptDelta;
            }
            break;
        case Grip::Corner0:
        case Grip::Corner1:
        case Grip::Corner2:
        case Grip::Corner3: {
            // 20261120 ZJH 拖一个角：对角不动，按框自己的方向量宽高
            const int nIndex = static_cast<int>(m_eGrip) - static_cast<int>(Grip::Corner0);
            const QPointF ptFixed = rectCorners(m_shapeAtPress)[(nIndex + 2) % 4];
            const QPointF ptU = dirOf(shape.dAngleDeg), ptV = normalOf(shape.dAngleDeg);
            const QPointF ptD = ptImage - ptFixed;
            const double dU = QPointF::dotProduct(ptD, ptU), dV = QPointF::dotProduct(ptD, ptV);
            shape.dW = std::max(8.0, std::abs(dU));
            shape.dH = std::max(8.0, std::abs(dV));
            shape.ptCenter =
                ptFixed + ptU * (std::copysign(shape.dW, dU) / 2) + ptV * (std::copysign(shape.dH, dV) / 2);
            break;
        }
        case Grip::Rotate: {
            // 20261120 ZJH 转方向：圆点在框“上方”，鼠标相对中心的方向就是框的上方
            const QPointF ptRel = ptImage - shape.ptCenter;
            shape.dAngleDeg = std::atan2(-ptRel.y(), ptRel.x()) / s_dDegToRad - 90;
            shape.dAngleDeg -= 360 * std::round(shape.dAngleDeg / 360);
            break;
        }
        case Grip::SearchBody:
            if (shape.optSearch) {
                shape.optSearch->translate(ptDelta);
            }
            break;
        case Grip::Search0:
        case Grip::Search1:
        case Grip::Search2:
        case Grip::Search3: {
            // 20261120 ZJH 搜索区域拖一个角：对角不动
            const QRectF& rc = *m_shapeAtPress.optSearch;
            const QPointF arrPts[4] = {rc.topLeft(), rc.topRight(), rc.bottomRight(), rc.bottomLeft()};
            const QPointF ptFixed = arrPts[(static_cast<int>(m_eGrip) - static_cast<int>(Grip::Search0) + 2) % 4];
            QRectF rcNew = QRectF(ptFixed, ptImage).normalized();
            rcNew.setWidth(std::max(8.0, rcNew.width()));
            rcNew.setHeight(std::max(8.0, rcNew.height()));
            shape.optSearch = rcNew;
            break;
        }
        case Grip::Origin:
            shape.optOrigin = ptImage;
            break;
        case Grip::Vertex:
            // 20261126 ZJH 拖胶路的一个点
            if (m_nVertex >= 0 && m_nVertex < shape.listPath.size()) {
                shape.listPath[m_nVertex].pt = m_shapeAtPress.listPath[m_nVertex].pt + ptDelta;
            }
            break;
        case Grip::End: {
            // 20261119 ZJH 拖箭头：改方向和半长
            const QPointF ptRel = ptImage - shape.ptCenter;
            shape.dHalfLen = std::max(3.0, std::hypot(ptRel.x(), ptRel.y()));
            shape.dAngleDeg = std::atan2(-ptRel.y(), ptRel.x()) / s_dDegToRad;
            break;
        }
        case Grip::Side:
            // 20261122 ZJH 拖宽度圆点：半宽 = 鼠标到中线的距离（中心、方向、半长都不动），最窄 0.5
            shape.dHalfWidth =
                std::max(0.5, std::abs(QPointF::dotProduct(ptImage - shape.ptCenter, normalOf(shape.dAngleDeg))));
            break;
        case Grip::ArcStart:
        case Grip::ArcEnd: {
            const EditShape& at = m_shapeAtPress;  // 20261130 ZJH 按下时的扇形
            const QPointF ptRel = ptImage - at.ptCenter;
            const bool bWasFull = at.dArcSpanDeg >= 359.999;  // 20261130 ZJH 按下时是整圈
            // 20261130 ZJH 鼠标离按下时的外圈有多远（窗口像素）：顺着圆弧拖（6 像素以内）只改弧的长短；
            // 往里、往外拖开了，圆弧的大小、位置一起改（用户 2026-11-30：拖两端要能调圆弧大小）。整圈没有“两端”，只改长短
            const double dOff = std::abs(std::hypot(ptRel.x(), ptRel.y()) - at.dROut) * m_dScale;
            if (!bWasFull && dOff > 6) {
                // 20261130 ZJH 过三个点定圆：拖着的这一端跟着鼠标，另一端和弧正中那个点（都在外圈上）不动
                const QPointF ptOther =
                    at.ptCenter +
                    dirOf(at.dArcStartDeg + (m_eGrip == Grip::ArcStart ? at.dArcSpanDeg : 0.0)) * at.dROut;
                const QPointF ptMid = at.ptCenter + dirOf(at.dArcStartDeg + at.dArcSpanDeg / 2) * at.dROut;
                const QPointF& ptA = ptImage;
                const double dDet = 2 * (ptA.x() * (ptMid.y() - ptOther.y()) + ptMid.x() * (ptOther.y() - ptA.y()) +
                                         ptOther.x() * (ptA.y() - ptMid.y()));
                // 20261130 ZJH 三个点快排成一条直线：圆大得没边，这一下不动
                if (std::abs(dDet) < 1e-6) {
                    return;
                }
                const double dA2 = ptA.x() * ptA.x() + ptA.y() * ptA.y();
                const double dM2 = ptMid.x() * ptMid.x() + ptMid.y() * ptMid.y();
                const double dO2 = ptOther.x() * ptOther.x() + ptOther.y() * ptOther.y();
                const QPointF ptNewC(
                    (dA2 * (ptMid.y() - ptOther.y()) + dM2 * (ptOther.y() - ptA.y()) + dO2 * (ptA.y() - ptMid.y())) /
                        dDet,
                    (dA2 * (ptOther.x() - ptMid.x()) + dM2 * (ptA.x() - ptOther.x()) + dO2 * (ptMid.x() - ptA.x())) /
                        dDet);
                const double dNewR = QLineF(ptNewC, ptA).length();
                // 20261130 ZJH 一个点在新圆心的几度方向上
                const auto phiOf = [&](const QPointF& pt) {
                    return std::atan2(-(pt.y() - ptNewC.y()), pt.x() - ptNewC.x()) / s_dDegToRad;
                };
                // 20261130 ZJH 从 dFrom 逆时针转到 dTo 多少度，归到 [0, 360)
                const auto turnOf = [](double dFrom, double dTo) {
                    const double dTurn = std::fmod(dTo - dFrom, 360.0);
                    return dTurn < 0 ? dTurn + 360 : dTurn;
                };
                const double dNewStart = phiOf(m_eGrip == Grip::ArcStart ? ptA : ptOther);
                const double dNewEnd = phiOf(m_eGrip == Grip::ArcStart ? ptOther : ptA);
                const double dNewSpan = turnOf(dNewStart, dNewEnd);
                const double dBand = at.dROut - at.dRIn;  // 20261130 ZJH 卡尺长度（内外圈差多少）不变
                // 20261130 ZJH 这几种不认，这一下不动：弧翻到另一边去了（正中那个点不在起点到终点之间）、
                // 弧短于 10° 或快合成整圈、圆小得放不下卡尺、圆大得出了右栏的范围
                if (turnOf(dNewStart, phiOf(ptMid)) >= dNewSpan || dNewSpan < 10 || dNewSpan > 355 ||
                    dNewR - dBand < 1 || dNewR > 5000) {
                    return;
                }
                shape.ptCenter = ptNewC;
                shape.dROut = dNewR;
                shape.dRIn = dNewR - dBand;
                shape.dArcStartDeg = turnOf(0, dNewStart);
                shape.dArcSpanDeg = dNewSpan;
                break;
            }
            // 20261130 ZJH 只改弧的长短：鼠标在圆心的几度方向上（取到 0.1°）
            const double dPhi = std::round(std::atan2(-ptRel.y(), ptRel.x()) / s_dDegToRad * 10) / 10;
            // 20261130 ZJH 拖起点时终点不动（按下时的终点）；拖终点时起点不动
            const double dFrom = m_eGrip == Grip::ArcStart ? dPhi : at.dArcStartDeg;
            const double dTo = m_eGrip == Grip::ArcStart ? at.dArcStartDeg + at.dArcSpanDeg : dPhi;
            double dSpan = std::fmod(dTo - dFrom, 360.0);  // 20261130 ZJH 从起点逆时针到终点多少度，归到 (0, 360]
            if (dSpan <= 0) {
                dSpan += 360;
            }
            // 20261130 ZJH 差不到 5° 就合上，当整圈；最短 10°
            dSpan = dSpan > 355 ? 360.0 : std::max(10.0, dSpan);
            double dStart = std::fmod(m_eGrip == Grip::ArcStart ? dTo - dSpan : dFrom, 360.0);
            // 20261130 ZJH 起始角归到 [0, 360)
            if (dStart < 0) {
                dStart += 360;
            }
            shape.ptCenter = at.ptCenter;
            shape.dRIn = at.dRIn;
            shape.dROut = at.dROut;
            shape.dArcStartDeg = dStart;
            shape.dArcSpanDeg = dSpan;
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

void ImageCanvas::mouseReleaseEvent(QMouseEvent* pEvent) {
    // 20261120 ZJH 拖完新框：太小（窗口里不到 6 像素）当没拖；拖完回到普通状态
    if (m_bDrawing) {
        m_bDrawing = false;
        const int nMode = m_nDraw;
        m_nDraw = 0;
        setCursor(Qt::ArrowCursor);
        update();
        if (m_rcDrawing.width() * m_dScale >= 6 && m_rcDrawing.height() * m_dScale >= 6) {
            Q_EMIT rectDrawn(nMode, m_rcDrawing);
        }
        return;
    }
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
    const bool bClick = m_eGrip == Grip::None && pEvent->button() == Qt::LeftButton &&
                        QLineF(m_ptPressWidget, pEvent->position()).length() < 4;  // 20261124 ZJH 没按在框上、没拖
    m_eGrip = Grip::None;
    if (bWasEditing) {
        Q_EMIT shapeDropped();
    }
    // 20261124 ZJH 点了一下（一图多件时选件用）
    if (bClick && !m_qimage.isNull()) {
        Q_EMIT clicked(toImage(pEvent->position()));
    }
}

void ImageCanvas::mouseDoubleClickEvent(QMouseEvent*) {
    // 20261126 ZJH 画胶路时双击是结束（双击那一下的点已经在按下时加上了）
    if (m_nDraw == 3) {
        finishPath();
        return;
    }
    resetView();
}

// 20261126 ZJH 画胶路结束：够 2 个点交出去；回到普通状态
void ImageCanvas::finishPath() {
    const QList<GlueNode> listNodes = m_listDrawPath;
    setDrawMode(0);
    if (listNodes.size() >= 2) {
        Q_EMIT pathDrawn(listNodes);
    }
}

void ImageCanvas::keyPressEvent(QKeyEvent* pEvent) {
    // 20261126 ZJH 画胶路时 Esc：不要了
    if (pEvent->key() == Qt::Key_Escape && m_nDraw == 3) {
        setDrawMode(0);
        return;
    }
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
