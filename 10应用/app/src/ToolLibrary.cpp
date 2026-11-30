// 20261126 ZJH 调机画面的工具库实现
#include "ToolLibrary.h"

#include <QEvent>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

#include "gw/core/ToolRegistry.h"

namespace gw {

namespace {

constexpr int s_nLibraryWidth = 188;   // 20261126 ZJH 展开时整栏的宽度
constexpr int s_nFoldedWidth = 30;     // 20261126 ZJH 收起时那条窄边的宽度
constexpr int s_nIconSize = 20;        // 20261126 ZJH 工具图标的边长（逻辑像素）
constexpr int s_nDescMinHeight = 84;   // 20261126 ZJH 栏底说明最矮这么高
constexpr int s_nDescMaxHeight = 170;  // 20261126 ZJH 最高这么高（再长的说明看悬停）
constexpr int s_nDescHeight = 96;      // 20261126 ZJH 栏底说明的高度（定高：换工具时上面的分类不跟着跳）

const QString s_strOtherCategory = QStringLiteral("其他");  // 20261126 ZJH 没标分类的工具归这一类
const QString s_strDescHint = QStringLiteral("鼠标停在哪个工具上，这里说它是干什么的");  // 20261126 ZJH 栏底的提示

// 20261126 ZJH 画一种工具的图形（20×20 的格子里）：color 画主体，colorHi 画点睛的那一笔（十字、箭头、对勾）
void paintToolGlyph(QPainter& painter, const QString& strType, const QColor& color, const QColor& colorHi) {
    const QPen pen(color, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);      // 20261126 ZJH 主体的线
    const QPen penHi(colorHi, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);  // 20261126 ZJH 点睛的线
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    if (strType == QStringLiteral("source")) {
        // 20261126 ZJH 图像源：相机（机身、取景器、镜头）
        painter.drawRoundedRect(QRectF(2.5, 6.5, 15, 10), 2, 2);
        painter.drawPolyline(QPolygonF{{6.5, 6.5}, {7.5, 4}, {12.5, 4}, {13.5, 6.5}});
        painter.setPen(penHi);
        painter.drawEllipse(QPointF(10, 11.5), 2.8, 2.8);
    } else if (strType == QStringLiteral("shape")) {
        // 20261126 ZJH 轮廓匹配：件的轮廓 + 定位点十字
        painter.drawPolygon(QPolygonF{{3, 4}, {11.5, 4}, {11.5, 9}, {17, 9}, {17, 16}, {3, 16}});
        painter.setPen(penHi);
        painter.drawLine(QPointF(5.5, 11.5), QPointF(11.5, 11.5));
        painter.drawLine(QPointF(8.5, 8.5), QPointF(8.5, 14.5));
    } else if (strType == QStringLiteral("aimatch")) {
        // 20261127 ZJH AI 匹配：件的轮廓 + 定位点十字，右上角一个四角星（AI）
        painter.drawPolygon(QPolygonF{{3, 7}, {9, 7}, {9, 11}, {14, 11}, {14, 17}, {3, 17}});
        painter.setPen(penHi);
        painter.drawLine(QPointF(5, 13.5), QPointF(10, 13.5));
        painter.drawLine(QPointF(7.5, 11), QPointF(7.5, 16));
        painter.setPen(Qt::NoPen);
        painter.setBrush(colorHi);
        painter.drawPolygon(
            QPolygonF{{15, 1.5}, {16, 4.5}, {19, 5.5}, {16, 6.5}, {15, 9.5}, {14, 6.5}, {11, 5.5}, {14, 4.5}});
    } else if (strType == QStringLiteral("caliper")) {
        // 20261126 ZJH 卡尺：两条边 + 中间量宽度的双向箭头
        painter.drawLine(QPointF(4.5, 3), QPointF(4.5, 17));
        painter.drawLine(QPointF(15.5, 3), QPointF(15.5, 17));
        painter.setPen(penHi);
        painter.drawLine(QPointF(7, 10), QPointF(13, 10));
        painter.drawPolyline(QPolygonF{{9, 8}, {7, 10}, {9, 12}});
        painter.drawPolyline(QPolygonF{{11, 8}, {13, 10}, {11, 12}});
    } else if (strType == QStringLiteral("line")) {
        // 20261126 ZJH 找线：一条斜线 + 线上取到的三个边点
        painter.drawLine(QPointF(3, 15.5), QPointF(17, 4.5));
        painter.setPen(Qt::NoPen);
        painter.setBrush(colorHi);
        for (const double dT : {0.2, 0.5, 0.8}) {
            painter.drawEllipse(QPointF(3 + 14 * dT, 15.5 - 11 * dT), 1.7, 1.7);
        }
    } else if (strType == QStringLiteral("ailine")) {
        // 20261127 ZJH AI 找线：一条斜线 + 线上的边点，右上角一个四角星（AI）
        painter.drawLine(QPointF(3, 16.5), QPointF(15, 7));
        painter.setPen(Qt::NoPen);
        painter.setBrush(colorHi);
        for (const double dT : {0.2, 0.6}) {
            painter.drawEllipse(QPointF(3 + 12 * dT, 16.5 - 9.5 * dT), 1.6, 1.6);
        }
        painter.drawPolygon(
            QPolygonF{{15, 1.5}, {16, 4.5}, {19, 5.5}, {16, 6.5}, {15, 9.5}, {14, 6.5}, {11, 5.5}, {14, 4.5}});
    } else if (strType == QStringLiteral("circle")) {
        // 20261126 ZJH 找圆：圆 + 圆心十字
        painter.drawEllipse(QPointF(10, 10), 6.8, 6.8);
        painter.setPen(penHi);
        painter.drawLine(QPointF(8, 10), QPointF(12, 10));
        painter.drawLine(QPointF(10, 8), QPointF(10, 12));
    } else if (strType == QStringLiteral("ellipse")) {
        // 20261127 ZJH 找椭圆：一个斜着的椭圆 + 中心十字
        painter.save();
        painter.translate(10, 10);
        painter.rotate(-25);
        painter.drawEllipse(QPointF(0, 0), 7.6, 4.6);
        painter.restore();
        painter.setPen(penHi);
        painter.drawLine(QPointF(8, 10), QPointF(12, 10));
        painter.drawLine(QPointF(10, 8), QPointF(10, 12));
    } else if (strType == QStringLiteral("extreme")) {
        // 20261127 ZJH 极值点：一排高低不一的竖条，最高那根的尖上一个点、一条横线
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        painter.drawRect(QRectF(2.5, 9, 2.4, 8));
        painter.drawRect(QRectF(8.8, 5, 2.4, 12));
        painter.drawRect(QRectF(15.1, 11, 2.4, 6));
        painter.setPen(penHi);
        painter.drawLine(QPointF(4, 3.6), QPointF(16, 3.6));
        painter.setPen(Qt::NoPen);
        painter.setBrush(colorHi);
        painter.drawEllipse(QPointF(10, 5), 1.8, 1.8);
    } else if (strType == QStringLiteral("distance")) {
        // 20261126 ZJH 测距：两个点之间一段，两头带挡线
        painter.drawLine(QPointF(4.5, 14.5), QPointF(15.5, 5.5));
        painter.drawLine(QPointF(2.6, 12.2), QPointF(6.4, 16.8));
        painter.drawLine(QPointF(13.6, 3.2), QPointF(17.4, 7.8));
        painter.setPen(Qt::NoPen);
        painter.setBrush(colorHi);
        painter.drawEllipse(QPointF(4.5, 14.5), 1.7, 1.7);
        painter.drawEllipse(QPointF(15.5, 5.5), 1.7, 1.7);
    } else if (strType == QStringLiteral("corner")) {
        // 20261126 ZJH 找角点：两条边交成一个角 + 角上的十字
        painter.drawPolyline(QPolygonF{{6, 3}, {6, 14}, {17, 14}});
        painter.setPen(penHi);
        painter.drawLine(QPointF(3, 14), QPointF(9, 14));
        painter.drawLine(QPointF(6, 11), QPointF(6, 17));
    } else if (strType == QStringLiteral("rectangle")) {
        // 20261126 ZJH 找矩形：一个矩形 + 四个角上的点
        painter.drawRect(QRectF(3.5, 5.5, 13, 9));
        painter.setPen(Qt::NoPen);
        painter.setBrush(colorHi);
        for (const QPointF& pt : {QPointF(3.5, 5.5), QPointF(16.5, 5.5), QPointF(16.5, 14.5), QPointF(3.5, 14.5)}) {
            painter.drawEllipse(pt, 1.7, 1.7);
        }
    } else if (strType == QStringLiteral("pitch")) {
        // 20261126 ZJH 多边间距：一排竖条 + 下面量间距的一段
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        for (const double dX : {3.0, 7.5, 12.0, 16.5}) {
            painter.drawRect(QRectF(dX - 1, 3, 2, 9));
        }
        painter.setPen(penHi);
        painter.drawLine(QPointF(7.5, 16), QPointF(12, 16));
        painter.drawLine(QPointF(7.5, 14.3), QPointF(7.5, 17.7));
        painter.drawLine(QPointF(12, 14.3), QPointF(12, 17.7));
    } else if (strType == QStringLiteral("calc")) {
        // 20261126 ZJH 变量计算：方框里一个加号、一个等号
        painter.drawRoundedRect(QRectF(2.5, 3.5, 15, 13), 2, 2);
        painter.setPen(penHi);
        painter.drawLine(QPointF(5, 10), QPointF(9, 10));
        painter.drawLine(QPointF(7, 8), QPointF(7, 12));
        painter.drawLine(QPointF(11.5, 8.7), QPointF(15, 8.7));
        painter.drawLine(QPointF(11.5, 11.3), QPointF(15, 11.3));
    } else if (strType == QStringLiteral("preprocess")) {
        // 20261126 ZJH 图像预处理：一张图 + 魔棒似的三道
        painter.drawRoundedRect(QRectF(2.5, 4.5, 15, 11), 1.5, 1.5);
        painter.setPen(penHi);
        painter.drawLine(QPointF(5.5, 12.5), QPointF(9, 8));
        painter.drawLine(QPointF(9, 12.5), QPointF(12.5, 8));
        painter.drawLine(QPointF(12.5, 12.5), QPointF(14.5, 10));
    } else if (strType == QStringLiteral("color")) {
        // 20261126 ZJH 颜色：三个叠着的圆（红、绿、蓝；标灰时都是灰的）
        const bool bOff = color == colorHi;  // 20261126 ZJH 标灰时两个颜色一样
        painter.setPen(Qt::NoPen);
        painter.setBrush(bOff ? color : QColor(0xff, 0x6b, 0x6b));
        painter.drawEllipse(QPointF(10, 7), 4.4, 4.4);
        painter.setBrush(bOff ? color : QColor(0x5c, 0xd6, 0x7a));
        painter.drawEllipse(QPointF(6.8, 12.5), 4.4, 4.4);
        painter.setBrush(bOff ? color : QColor(0x5a, 0xa9, 0xff));
        painter.drawEllipse(QPointF(13.2, 12.5), 4.4, 4.4);
    } else if (strType == QStringLiteral("edgeflaw")) {
        // 20261126 ZJH 边缘缺陷：一条边，中间一个缺口
        painter.drawPolyline(QPolygonF{{2.5, 8}, {7.5, 8}, {9.5, 12}, {11.5, 8}, {17.5, 8}});
        painter.setPen(penHi);
        painter.drawLine(QPointF(7, 15), QPointF(12, 15));
        painter.drawLine(QPointF(9.5, 13.2), QPointF(9.5, 16.8));
    } else if (strType == QStringLiteral("compare")) {
        // 20261126 ZJH 模板比对：两张叠着的图，后一张上多了一点
        painter.drawRect(QRectF(2.5, 3.5, 10, 9));
        painter.drawRect(QRectF(7.5, 7.5, 10, 9));
        painter.setPen(Qt::NoPen);
        painter.setBrush(colorHi);
        painter.drawEllipse(QPointF(14, 13), 1.8, 1.8);
    } else if (strType == QStringLiteral("anomaly")) {
        // 20261129 ZJH 异常检测：方框里一圈一圈的热点（热力图），右上角一个四角星（AI）
        painter.drawRoundedRect(QRectF(2.5, 4.5, 13, 12), 2, 2);
        painter.setPen(QPen(colorHi, 1.2));
        painter.drawEllipse(QPointF(8.5, 11), 3.4, 3.4);
        painter.setPen(Qt::NoPen);
        painter.setBrush(colorHi);
        painter.drawEllipse(QPointF(8.5, 11), 1.4, 1.4);
        painter.drawPolygon(
            QPolygonF{{15, 1.5}, {16, 4.5}, {19, 5.5}, {16, 6.5}, {15, 9.5}, {14, 6.5}, {11, 5.5}, {14, 4.5}});
    } else if (strType == QStringLiteral("scratch")) {
        // 20261126 ZJH 划痕：方框里一道斜的细线
        painter.drawRoundedRect(QRectF(2.5, 3.5, 15, 13), 2, 2);
        painter.setPen(QPen(colorHi, 1.2, Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(QPointF(5, 13.5), QPointF(9, 9.5));
        painter.drawLine(QPointF(9, 9.5), QPointF(15, 6));
    } else if (strType == QStringLiteral("printcheck")) {
        // 20261126 ZJH 字符核对：一个字加一个对勾
        QFont font = painter.font();
        font.setPixelSize(11);
        font.setBold(true);
        painter.setFont(font);
        painter.drawText(QRectF(1.5, 3, 10, 14), Qt::AlignCenter, QStringLiteral("A"));
        painter.setPen(QPen(colorHi, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPolyline(QPolygonF{{11, 11}, {13.3, 13.5}, {17.5, 7.5}});
    } else if (strType == QStringLiteral("fit")) {
        // 20261126 ZJH 多点拟合：几个散着的点和穿过它们的一条线
        painter.drawLine(QPointF(2.5, 15.5), QPointF(17.5, 5));
        painter.setPen(Qt::NoPen);
        painter.setBrush(colorHi);
        for (const QPointF& pt : {QPointF(4.5, 12.8), QPointF(8.5, 12.3), QPointF(11.5, 8), QPointF(15.5, 7.6)}) {
            painter.drawEllipse(pt, 1.6, 1.6);
        }
    } else if (strType == QStringLiteral("sharpness")) {
        // 20261126 ZJH 清晰度：对焦框四个角 + 中间一个点
        painter.drawPolyline(QPolygonF{{3, 7}, {3, 3.5}, {6.5, 3.5}});
        painter.drawPolyline(QPolygonF{{13.5, 3.5}, {17, 3.5}, {17, 7}});
        painter.drawPolyline(QPolygonF{{3, 13}, {3, 16.5}, {6.5, 16.5}});
        painter.drawPolyline(QPolygonF{{13.5, 16.5}, {17, 16.5}, {17, 13}});
        painter.setPen(penHi);
        painter.drawEllipse(QPointF(10, 10), 2.6, 2.6);
    } else if (strType == QStringLiteral("unwrap")) {
        // 20261126 ZJH 圆环展开：左边一个圆环，箭头，右边一条直的
        painter.drawEllipse(QPointF(6, 8), 3.6, 3.6);
        painter.drawRect(QRectF(3, 14.5, 14, 3));
        painter.setPen(penHi);
        painter.drawLine(QPointF(11.5, 8), QPointF(16.5, 8));
        painter.drawPolyline(QPolygonF{{14.3, 5.8}, {16.5, 8}, {14.3, 10.2}});
    } else if (strType == QStringLiteral("blob")) {
        // 20261126 ZJH 斑点：一大一小两块实心的
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        QPainterPath path;
        path.moveTo(4, 9);
        path.cubicTo(4, 3, 12, 2, 13.5, 7);
        path.cubicTo(15, 11, 10, 14.5, 6.5, 13);
        path.cubicTo(4.8, 12.3, 4, 11, 4, 9);
        painter.drawPath(path);
        painter.setBrush(colorHi);
        painter.drawEllipse(QPointF(15, 15), 2.2, 2.2);
    } else if (strType == QStringLiteral("shading")) {
        // 20261126 ZJH 浓淡检测：一块区域，左深右浅
        QColor colorLight = color;
        colorLight.setAlpha(70);
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        painter.drawRect(QRectF(3.5, 3.5, 6.5, 13));
        painter.setBrush(colorLight);
        painter.drawRect(QRectF(10, 3.5, 6.5, 13));
        painter.setPen(penHi);
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(QRectF(3.5, 3.5, 13, 13));
    } else if (strType == QStringLiteral("geometry")) {
        // 20261126 ZJH 几何运算：两条线 + 夹角的弧
        painter.drawLine(QPointF(3.5, 16), QPointF(17, 16));
        painter.drawLine(QPointF(3.5, 16), QPointF(13.5, 4.5));
        painter.setPen(penHi);
        painter.drawArc(QRectF(3.5 - 7.5, 16 - 7.5, 15, 15), 0, 49 * 16);
    } else if (strType == QStringLiteral("code")) {
        // 20261126 ZJH 读码：二维码的三个角 + 几个码点
        for (const QPointF& pt : {QPointF(3, 3), QPointF(12, 3), QPointF(3, 12)}) {
            painter.drawRect(QRectF(pt, QSizeF(5, 5)));
        }
        painter.setPen(Qt::NoPen);
        painter.setBrush(colorHi);
        for (const QPointF& pt : {QPointF(11.5, 11.5), QPointF(15, 15), QPointF(15, 11.5), QPointF(11.5, 15)}) {
            painter.drawRect(QRectF(pt, QSizeF(2.2, 2.2)));
        }
    } else if (strType == QStringLiteral("glue")) {
        // 20261126 ZJH 点胶检测：一条弯的胶路（粗线）+ 中间量胶宽的一道
        QPainterPath path;
        path.moveTo(3, 14.5);
        path.cubicTo(7, 3, 12, 18, 17, 5.5);
        painter.setPen(QPen(color, 3.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPath(path);
        painter.setPen(penHi);
        painter.drawLine(QPointF(8, 7.5), QPointF(11.5, 12.5));
    } else if (strType == QStringLiteral("ocr")) {
        // 20261126 ZJH 字符识别：四个框角 + 里面的字
        painter.drawPolyline(QPolygonF{{2.5, 6}, {2.5, 3}, {5.5, 3}});
        painter.drawPolyline(QPolygonF{{14.5, 3}, {17.5, 3}, {17.5, 6}});
        painter.drawPolyline(QPolygonF{{2.5, 14}, {2.5, 17}, {5.5, 17}});
        painter.drawPolyline(QPolygonF{{14.5, 17}, {17.5, 17}, {17.5, 14}});
        QFont font = painter.font();
        font.setPixelSize(10);
        font.setBold(true);
        painter.setFont(font);
        painter.setPen(penHi);
        painter.drawText(QRectF(2, 3, 16, 14), Qt::AlignCenter, QStringLiteral("A1"));
    } else if (strType == QStringLiteral("dl")) {
        // 20261126 ZJH 深度学习：三层连起来的点
        const QList<QPointF> listIn{{4, 6}, {4, 14}};                   // 20261126 ZJH 输入层
        const QList<QPointF> listMid{{10, 4.5}, {10, 10}, {10, 15.5}};  // 20261126 ZJH 中间层
        const QPointF ptOut(16, 10);                                    // 20261126 ZJH 输出
        painter.setPen(QPen(color, 1.0));
        for (const QPointF& ptMid : listMid) {
            for (const QPointF& ptIn : listIn) {
                painter.drawLine(ptIn, ptMid);
            }
            painter.drawLine(ptMid, ptOut);
        }
        painter.setPen(Qt::NoPen);
        painter.setBrush(colorHi);
        for (const QPointF& pt : listIn + listMid + QList<QPointF>{ptOut}) {
            painter.drawEllipse(pt, 1.7, 1.7);
        }
    } else if (strType == QStringLiteral("judge")) {
        // 20261126 ZJH 判定：圈里一个对勾
        painter.drawEllipse(QPointF(10, 10), 7, 7);
        painter.setPen(QPen(colorHi, 1.9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPolyline(QPolygonF{{6.3, 10.3}, {9, 13}, {13.8, 7.2}});
    } else if (strType == QStringLiteral("send")) {
        // 20261126 ZJH 发送结果：箭头送进右边的口
        painter.drawPolyline(QPolygonF{{11.5, 4}, {17, 4}, {17, 16}, {11.5, 16}});
        painter.setPen(penHi);
        painter.drawLine(QPointF(3, 10), QPointF(13, 10));
        painter.drawPolyline(QPolygonF{{10, 7}, {13, 10}, {10, 13}});
    } else {
        // 20261126 ZJH 不认识的类型：一个方块加中间一点
        painter.drawRoundedRect(QRectF(4, 4, 12, 12), 2, 2);
        painter.setPen(Qt::NoPen);
        painter.setBrush(colorHi);
        painter.drawEllipse(QPointF(10, 10), 1.8, 1.8);
    }
}

// 20261126 ZJH 把图形画成一张小图（按 2 倍像素画，高分屏上不糊）
QPixmap renderToolPixmap(const QString& strType, const QColor& color, const QColor& colorHi) {
    constexpr qreal dRatio = 2.0;  // 20261126 ZJH 设备像素比
    QPixmap pixmap(QSize(s_nIconSize, s_nIconSize) * dRatio);
    pixmap.setDevicePixelRatio(dRatio);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    paintToolGlyph(painter, strType, color, colorHi);
    return pixmap;
}

// 20261126 ZJH 分类标题前的小色块
QIcon categoryChip(const QColor& color) {
    constexpr qreal dRatio = 2.0;  // 20261126 ZJH 设备像素比
    QPixmap pixmap(QSize(10, 10) * dRatio);
    pixmap.setDevicePixelRatio(dRatio);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawRoundedRect(QRectF(1, 1, 8, 8), 2, 2);
    return QIcon(pixmap);
}

}  // namespace

QColor toolCategoryColor(const QString& strCategory) {
    // 20261126 ZJH 分类 -> 颜色（深色底上都看得清；红、绿留给 NG、OK，不用）
    static const QHash<QString, QColor> s_mapColors{
        {QStringLiteral("采集"), QColor(0x5a, 0xa9, 0xff)},
        {QStringLiteral("图像处理"), QColor(0x8f, 0xa8, 0xff)},
        {QStringLiteral("定位"), QColor(0xff, 0xb3, 0x47)},
        {QStringLiteral("测量"), QColor(0x4d, 0xd6, 0xd6)},
        {QStringLiteral("检测"), QColor(0xf0, 0x7a, 0xc8)},
        {QStringLiteral("识别"), QColor(0xc5, 0x9b, 0xff)},
        {QStringLiteral("深度学习"), QColor(0x9c, 0xd6, 0x5a)},
        {QStringLiteral("判定与输出"), QColor(0xe6, 0xd1, 0x5a)},
    };
    return s_mapColors.value(strCategory, QColor(0x8d, 0x9a, 0xad));
}

QIcon toolIcon(const QString& strType, const QColor& color) {
    const QColor colorOff(0x5d, 0x68, 0x78);  // 20261126 ZJH 标灰时的颜色（和样式里不可点的字一个色）
    QIcon icon;
    icon.addPixmap(renderToolPixmap(strType, color, QColor(0xee, 0xf2, 0xf7)), QIcon::Normal);
    icon.addPixmap(renderToolPixmap(strType, colorOff, colorOff), QIcon::Disabled);
    return icon;
}

ToolLibrary::ToolLibrary(const ToolRegistry& registry, QWidget* pParent) : QWidget(pParent) {
    setObjectName(QStringLiteral("toolLibrary"));
    setAttribute(Qt::WA_StyledBackground, true);  // 20261126 ZJH 自己的类要开这个，样式里的底色才画
    auto* pLayout = new QVBoxLayout(this);
    pLayout->setSpacing(4);
    // 20261126 ZJH 标题行：“工具库” + 收起整栏
    auto* pHead = new QHBoxLayout();
    pHead->setContentsMargins(0, 0, 0, 0);
    m_pTitle = new QLabel(QStringLiteral("工具库"), this);
    m_pTitle->setObjectName(QStringLiteral("libTitle"));
    pHead->addWidget(m_pTitle);
    pHead->addStretch(1);
    m_pFold = new QPushButton(this);
    m_pFold->setObjectName(QStringLiteral("libFold"));
    m_pFold->setProperty("role", QStringLiteral("fold"));
    m_pFold->setFixedSize(22, 22);
    connect(m_pFold, &QPushButton::clicked, this, [this] { setFolded(!m_bFolded); });
    pHead->addWidget(m_pFold);
    pLayout->addLayout(pHead);
    // 20261126 ZJH 收起时竖着写的“工具库”
    m_pFoldedLabel = new QLabel(QStringLiteral("工\n具\n库"), this);
    m_pFoldedLabel->setObjectName(QStringLiteral("libFoldedLabel"));
    m_pFoldedLabel->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    pLayout->addWidget(m_pFoldedLabel, 1);
    // 20261126 ZJH 展开时的内容
    m_pBody = new QWidget(this);
    auto* pBodyLayout = new QVBoxLayout(m_pBody);
    pBodyLayout->setContentsMargins(0, 0, 0, 0);
    pBodyLayout->setSpacing(4);
    auto* pHint = new QLabel(QStringLiteral("点一下，插到选中工具后面"), m_pBody);
    pHint->setObjectName(QStringLiteral("libHint"));
    pHint->setWordWrap(true);
    pBodyLayout->addWidget(pHint);
    // 20261126 ZJH 各分类放在能上下滚的一块里：工具多了、屏幕矮了也都点得到
    auto* pScroll = new QScrollArea(m_pBody);
    pScroll->setObjectName(QStringLiteral("libScroll"));
    pScroll->setFrameShape(QFrame::NoFrame);
    pScroll->setWidgetResizable(true);
    pScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* pContent = new QWidget(pScroll);
    pContent->setObjectName(QStringLiteral("libContent"));
    auto* pContentLayout = new QVBoxLayout(pContent);
    pContentLayout->setContentsMargins(0, 0, 0, 0);
    pContentLayout->setSpacing(2);
    for (const ToolTypeInfo& info : registry.all()) {
        // 20261126 ZJH 测试用的假工具不进工具库
        if (!info.bInLibrary) {
            continue;
        }
        const QString strCategory = info.strCategory.isEmpty() ? s_strOtherCategory : info.strCategory;
        // 20261126 ZJH 找这一类；头一回见就建标题和装工具的那一块
        qsizetype nAt = 0;
        while (nAt < m_listCategories.size() && m_listCategories[nAt].strName != strCategory) {
            ++nAt;
        }
        if (nAt == m_listCategories.size()) {
            Category category;
            category.strName = strCategory;
            category.pHeader = new QPushButton(pContent);
            category.pHeader->setObjectName(QStringLiteral("libcat_%1").arg(strCategory));
            category.pHeader->setProperty("role", QStringLiteral("cat"));
            category.pHeader->setIcon(categoryChip(toolCategoryColor(strCategory)));
            category.pHeader->setIconSize(QSize(10, 10));
            connect(category.pHeader, &QPushButton::clicked, this,
                    [this, strCategory] { setCategoryFolded(strCategory, !categoryFolded(strCategory)); });
            pContentLayout->addWidget(category.pHeader);
            category.pBox = new QWidget(pContent);
            auto* pBoxLayout = new QVBoxLayout(category.pBox);
            pBoxLayout->setContentsMargins(0, 0, 0, 4);
            pBoxLayout->setSpacing(1);
            pContentLayout->addWidget(category.pBox);
            m_listCategories << category;
        }
        Category& category = m_listCategories[nAt];
        ++category.nCount;
        m_mapNames.insert(info.strType, info.strName);
        m_mapTips.insert(info.strType, info.strTip);
        // 20261126 ZJH 一个工具一行：图标 + 名字；不可用的标灰不可点（原因在悬停说明和栏底说明里）
        auto* pButton =
            new QPushButton(toolIcon(info.strType, toolCategoryColor(strCategory)), info.strName, category.pBox);
        pButton->setObjectName(QStringLiteral("lib_%1").arg(info.strType));
        pButton->setToolTip(info.strTip);
        pButton->setProperty("role", QStringLiteral("tool"));
        pButton->setProperty("toolType", info.strType);
        pButton->setIconSize(QSize(s_nIconSize, s_nIconSize));
        pButton->setEnabled(info.bAvailable);
        pButton->installEventFilter(this);
        connect(pButton, &QPushButton::clicked, this, [this, strType = info.strType] { Q_EMIT toolClicked(strType); });
        category.pBox->layout()->addWidget(pButton);
    }
    pContentLayout->addStretch(1);
    pScroll->setWidget(pContent);
    pBodyLayout->addWidget(pScroll, 1);
    // 20261126 ZJH 栏底说明
    m_pDesc = new QLabel(m_pBody);
    m_pDesc->setObjectName(QStringLiteral("libDesc"));
    m_pDesc->setWordWrap(true);
    m_pDesc->setTextFormat(Qt::RichText);
    m_pDesc->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_pDesc->setFixedHeight(s_nDescHeight);
    pBodyLayout->addWidget(m_pDesc);
    pLayout->addWidget(m_pBody, 1);
    for (const Category& category : m_listCategories) {
        updateCategoryHeader(category);
    }
    // 20261126 ZJH 评审改：栏底说明的高度按最长的那条说明定（定高 96 时长说明的最后一行被裁掉；没有 HALCON 时
    // 说明后面还拼着原因，更长）。一行大约 13 个字、12 px 的字一行 17 px，加标题一行和上下留白
    QFont fontDesc = m_pDesc->font();
    fontDesc.setPixelSize(12);
    const QFontMetrics metrics(fontDesc);
    const int nTextWidth = s_nLibraryWidth - 12 - 14 - 2;  // 20261126 ZJH 栏宽减去栏的边距、说明框的留白和边线
    int nDescHeight = s_nDescMinHeight;
    for (const QString& strTip : std::as_const(m_mapTips)) {
        const int nTextHeight =
            metrics.boundingRect(QRect(0, 0, nTextWidth, 10000), Qt::TextWordWrap | Qt::TextWrapAnywhere, strTip)
                .height();
        nDescHeight = std::max(nDescHeight, nTextHeight + metrics.lineSpacing() + 16);
    }
    m_pDesc->setFixedHeight(std::min(nDescHeight, s_nDescMaxHeight));
    showDescription(QString());
    setFolded(false);
}

void ToolLibrary::setFolded(bool bFolded) {
    m_bFolded = bFolded;
    m_pTitle->setVisible(!bFolded);
    m_pBody->setVisible(!bFolded);
    m_pFoldedLabel->setVisible(bFolded);
    m_pFold->setText(bFolded ? QStringLiteral("»") : QStringLiteral("«"));
    m_pFold->setToolTip(bFolded ? QStringLiteral("展开工具库")
                                : QStringLiteral("把工具库收成一条窄边，给图让地方；再点一下展开"));
    // 20261126 ZJH 收起时边距收窄，那个按钮才放得下
    layout()->setContentsMargins(bFolded ? 4 : 6, 6, bFolded ? 4 : 6, 6);
    setFixedWidth(bFolded ? s_nFoldedWidth : s_nLibraryWidth);
}

bool ToolLibrary::categoryFolded(const QString& strCategory) const {
    for (const Category& category : m_listCategories) {
        if (category.strName == strCategory) {
            return category.bFolded;
        }
    }
    return false;  // 20261126 ZJH 没有这一类
}

void ToolLibrary::setCategoryFolded(const QString& strCategory, bool bFolded) {
    for (Category& category : m_listCategories) {
        if (category.strName == strCategory) {
            category.bFolded = bFolded;
            category.pBox->setVisible(!bFolded);
            updateCategoryHeader(category);
            return;
        }
    }
}

QStringList ToolLibrary::categories() const {
    QStringList listNames;
    for (const Category& category : m_listCategories) {
        listNames << category.strName;
    }
    return listNames;
}

bool ToolLibrary::eventFilter(QObject* pWatched, QEvent* pEvent) {
    // 20261126 ZJH 鼠标进了某个工具那一行：栏底说明换成它的；出去换回提示
    if (pEvent->type() == QEvent::Enter) {
        showDescription(pWatched->property("toolType").toString());
    } else if (pEvent->type() == QEvent::Leave) {
        showDescription(QString());
    }
    return QWidget::eventFilter(pWatched, pEvent);
}

void ToolLibrary::updateCategoryHeader(const Category& category) {
    category.pHeader->setText(QStringLiteral("%1  %2（%3）")
                                  .arg(category.bFolded ? QStringLiteral("▸") : QStringLiteral("▾"), category.strName)
                                  .arg(category.nCount));
    category.pHeader->setToolTip(QStringLiteral("「%1」类的工具，%2 个；点一下%3")
                                     .arg(category.strName)
                                     .arg(category.nCount)
                                     .arg(category.bFolded ? QStringLiteral("展开") : QStringLiteral("收起")));
}

void ToolLibrary::showDescription(const QString& strType) {
    if (strType.isEmpty() || !m_mapNames.contains(strType)) {
        m_pDesc->setText(s_strDescHint.toHtmlEscaped());
        return;
    }
    m_pDesc->setText(QStringLiteral("<b>%1</b><br>%2")
                         .arg(m_mapNames.value(strType).toHtmlEscaped(), m_mapTips.value(strType).toHtmlEscaped()));
}

}  // namespace gw
