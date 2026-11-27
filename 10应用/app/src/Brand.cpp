// 20261127 ZJH 品牌图标实现。图稿是 256×256：圈心 (128,128)、半径 72、线宽 27，开口在右上 44°，
// 横从圈的外沿画到 x = 164，中间的像素是 32×32 的圆角方块。改这里的数要同时改 res/brand 下的 SVG 并重出 PNG、ico
#include "Brand.h"

#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

namespace gw {

namespace {

constexpr double s_dArtSize = 256.0;         // 20261127 ZJH 图稿边长
constexpr double s_dRingRadius = 72.0;       // 20261127 ZJH 圈的半径（线的中心）
constexpr double s_dStroke = 27.0;           // 20261127 ZJH 圈和横的线宽
constexpr double s_dGapDeg = 44.0;           // 20261127 ZJH 开口：从正右往上 44° 这一段不画
constexpr double s_dBarInnerX = 164.0;       // 20261127 ZJH 横往里画到哪
constexpr double s_dPixelHalf = 16.0;        // 20261127 ZJH 中间像素的半边长
constexpr double s_dPixelRadiusRatio = 0.3;  // 20261127 ZJH 像素的圆角 = 半边长 × 0.3

// 20261127 ZJH 整段进度里取一小段，换算成这一小段自己的 0 ~ 1
// 参数: dT - 整段进度；dFrom、dTo - 这一小段在整段里的起止
double segment(double dT, double dFrom, double dTo) {
    return std::clamp((dT - dFrom) / (dTo - dFrom), 0.0, 1.0);
}

// 20261127 ZJH 先快后慢
double easeOut(double dT) {
    const double dInv = 1.0 - dT;
    return 1.0 - dInv * dInv * dInv;
}

// 20261127 ZJH 先快后慢、略冲过头再回来（像素“点亮”的那一下）
double easeOutBack(double dT) {
    constexpr double dC1 = 1.70158;
    constexpr double dC3 = dC1 + 1.0;
    const double dInv = dT - 1.0;
    return 1.0 + dC3 * dInv * dInv * dInv + dC1 * dInv * dInv;
}

}  // namespace

QList<int> brandIconSizes() {
    return {16, 20, 24, 32, 40, 48, 64, 128, 256};
}

QIcon brandIcon() {
    QIcon icon;
    // 20261127 ZJH 一个尺寸一张原图：小尺寸（24 及以下）用的是加粗的那一版图稿，缩小了还认得出
    for (const int nSize : brandIconSizes()) {
        icon.addFile(QStringLiteral(":/brand/guanwei_%1.png").arg(nSize), QSize(nSize, nSize));
    }
    return icon;
}

void paintBrandMark(QPainter& painter, const QRectF& rect, double dProgress) {
    const double dT = std::clamp(dProgress, 0.0, 1.0);  // 20261127 ZJH 超出范围的按 0、1 算
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    // 20261127 ZJH 下面都按图稿的 256×256 坐标画
    painter.translate(rect.topLeft());
    painter.scale(rect.width() / s_dArtSize, rect.height() / s_dArtSize);

    QLinearGradient gradBlue(56, 56, 200, 200);  // 20261127 ZJH 左上亮、右下深的蓝
    gradBlue.setColorAt(0, QColor(0x63, 0xa2, 0xff));
    gradBlue.setColorAt(1, QColor(0x2f, 0x6f, 0xd6));
    painter.setPen(QPen(QBrush(gradBlue), s_dStroke, Qt::SolidLine, Qt::FlatCap));
    painter.setBrush(Qt::NoBrush);

    const double dCenter = s_dArtSize / 2;
    // 20261127 ZJH 圈：从开口的上沿起，逆时针绕一圈，停在正右（前六成）
    const double dRing = easeOut(segment(dT, 0.0, 0.6));
    if (dRing > 0) {
        const QRectF rectRing(dCenter - s_dRingRadius, dCenter - s_dRingRadius, 2 * s_dRingRadius, 2 * s_dRingRadius);
        QPainterPath path;
        path.arcMoveTo(rectRing, s_dGapDeg);
        path.arcTo(rectRing, s_dGapDeg, (360.0 - s_dGapDeg) * dRing);
        painter.drawPath(path);
    }
    // 20261127 ZJH 横：从圈的外沿往里画（圈画完接着画）
    const double dBar = easeOut(segment(dT, 0.6, 0.78));
    if (dBar > 0) {
        const double dOuterX = dCenter + s_dRingRadius + s_dStroke / 2;
        painter.drawLine(QPointF(dOuterX, dCenter), QPointF(dOuterX - (dOuterX - s_dBarInnerX) * dBar, dCenter));
    }
    // 20261127 ZJH 中间的像素：最后点亮，略冲过头再回到原大
    const double dPixel = segment(dT, 0.74, 1.0);
    if (dPixel > 0) {
        const double dHalf = s_dPixelHalf * easeOutBack(dPixel);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(0x40, 0xd6, 0x8c));  // 20261127 ZJH 和界面上“合格”是同一个绿
        painter.drawRoundedRect(QRectF(dCenter - dHalf, dCenter - dHalf, 2 * dHalf, 2 * dHalf),
                                dHalf * s_dPixelRadiusRatio, dHalf * s_dPixelRadiusRatio);
    }
    painter.restore();
}

void paintBrandIcon(QPainter& painter, const QRectF& rect) {
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.translate(rect.topLeft());
    painter.scale(rect.width() / s_dArtSize, rect.height() / s_dArtSize);
    // 20261127 ZJH 底板：深色圆角方块，上亮下深，外面一圈细边
    QLinearGradient gradBg(0, 8, 0, 248);
    gradBg.setColorAt(0, QColor(0x26, 0x34, 0x4a));
    gradBg.setColorAt(1, QColor(0x0f, 0x14, 0x1b));
    painter.setPen(Qt::NoPen);
    painter.setBrush(gradBg);
    painter.drawRoundedRect(QRectF(8, 8, 240, 240), 54, 54);
    painter.setPen(QPen(QColor(0x3b, 0x4c, 0x66), 3));
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(QRectF(9.5, 9.5, 237, 237), 52.5, 52.5);
    painter.restore();
    paintBrandMark(painter, rect, 1.0);  // 20261127 ZJH 底板上画标记
}

QPixmap brandMarkPixmap(int nSize, double dDevicePixelRatio) {
    const double dRatio = dDevicePixelRatio > 0 ? dDevicePixelRatio : 1.0;  // 20261127 ZJH 不认识的缩放按 1 算
    const int nPixels = std::max(1, static_cast<int>(std::lround(nSize * dRatio)));
    QPixmap pixmap(nPixels, nPixels);
    pixmap.fill(Qt::transparent);
    {
        QPainter painter(&pixmap);
        paintBrandMark(painter, QRectF(0, 0, nPixels, nPixels), 1.0);
    }
    pixmap.setDevicePixelRatio(dRatio);
    return pixmap;
}

}  // namespace gw
