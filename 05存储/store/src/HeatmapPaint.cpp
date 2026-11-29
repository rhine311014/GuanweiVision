// 20261129 ZJH 热力图上色、贴图
#include "gw/store/HeatmapPaint.h"

#include <QVector>
#include <algorithm>
#include <cstring>

namespace gw {

namespace {

// 20261129 ZJH 两种颜色之间按 t（0 ~ 1）插
QRgb mix(QRgb a, QRgb b, double t) {
    const auto ch = [t](int x, int y) { return static_cast<int>(x + (y - x) * t + 0.5); };
    return qRgb(ch(qRed(a), qRed(b)), ch(qGreen(a), qGreen(b)), ch(qBlue(a), qBlue(b)));
}

// 20261129 ZJH 256 级的色表：0 ~ 63 透明（分数不到区域分数的一半）；64 ~ 128 从蓝经绿到黄、渐渐不透明；
// 128（正好到区域分数）以上从黄到红。不透明度最高 200（底下的图还看得见）
const QVector<QRgb>& heatTable() {
    static const QVector<QRgb> s_table = [] {
        QVector<QRgb> table(256);
        const QRgb rgbBlue = qRgb(40, 110, 255);
        const QRgb rgbGreen = qRgb(40, 220, 120);
        const QRgb rgbYellow = qRgb(255, 225, 40);
        const QRgb rgbRed = qRgb(255, 40, 40);
        for (int v = 0; v < 256; ++v) {
            QRgb rgb = rgbRed;
            int nAlpha = 0;
            if (v < 64) {
                nAlpha = 0;
                rgb = rgbBlue;
            } else if (v < 96) {
                rgb = mix(rgbBlue, rgbGreen, (v - 64) / 32.0);
                nAlpha = 40 + (v - 64) * 2;
            } else if (v < 128) {
                rgb = mix(rgbGreen, rgbYellow, (v - 96) / 32.0);
                nAlpha = 104 + (v - 96) * 2;
            } else {
                rgb = mix(rgbYellow, rgbRed, (v - 128) / 127.0);
                nAlpha = std::min(200, 168 + (v - 128) / 4);
            }
            table[v] = qRgba(qRed(rgb), qGreen(rgb), qBlue(rgb), nAlpha);
        }
        return table;
    }();
    return s_table;
}

}  // namespace

// 20261129 ZJH 热力图 → 8 位索引图 + 色表
QImage heatmapImage(const Graphic& graphic) {
    const int nW = graphic.nHeatW;
    const int nH = graphic.nHeatH;
    if (graphic.eKind != Graphic::Kind::Heatmap || nW <= 0 || nH <= 0 ||
        graphic.baHeat.size() != static_cast<qsizetype>(nW) * nH) {
        return QImage();
    }
    QImage img(nW, nH, QImage::Format_Indexed8);
    img.setColorTable(heatTable());
    // 20261129 ZJH 一行一行拷（QImage 每行按 4 字节对齐）
    for (int y = 0; y < nH; ++y) {
        std::memcpy(img.scanLine(y), graphic.baHeat.constData() + static_cast<qsizetype>(y) * nW,
                    static_cast<size_t>(nW));
    }
    return img;
}

// 20261129 ZJH 按三个角贴上去（转了的区域，热力图也跟着转）
void paintHeatmap(QPainter& painter, const Graphic& graphic, const QTransform& imageToTarget) {
    if (graphic.listPoints.size() < 3) {
        return;
    }
    const QImage img = heatmapImage(graphic);
    if (img.isNull()) {
        return;
    }
    // 20261129 ZJH 角是像素中心为整数的坐标，挪半个像素换成像素左上边为 0 的坐标
    const QPointF pt0 = graphic.listPoints[0] + QPointF(0.5, 0.5);
    const QPointF pt1 = graphic.listPoints[1] + QPointF(0.5, 0.5);
    const QPointF pt2 = graphic.listPoints[2] + QPointF(0.5, 0.5);
    const double dW = img.width();
    const double dH = img.height();
    // 20261129 ZJH 热力图像素坐标 → 图像坐标：(0, 0) 到左上角，(宽, 0) 到右上角，(0, 高) 到左下角
    const QTransform heatToImage((pt1.x() - pt0.x()) / dW, (pt1.y() - pt0.y()) / dW, (pt2.x() - pt0.x()) / dH,
                                 (pt2.y() - pt0.y()) / dH, pt0.x(), pt0.y());
    painter.save();
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.setWorldTransform(heatToImage * imageToTarget, true);
    painter.drawImage(QPointF(0, 0), img);
    painter.restore();
}

}  // namespace gw
