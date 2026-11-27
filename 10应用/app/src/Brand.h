// 20261127 ZJH 品牌图标（集中在一处；贴牌时换 res/brand 下的文件和这里画标记的那一段）
#pragma once

#include <QIcon>
#include <QPixmap>

class QPainter;
class QRectF;

namespace gw {

// 20261127 ZJH 窗口图标（任务栏、切换窗口时看到的）：各尺寸从资源里读，16 到 256 都是原图
// 返回: 带 9 个尺寸的图标
QIcon brandIcon();

// 20261127 ZJH 资源里带了哪些尺寸的图标（像素边长，从小到大）
QList<int> brandIconSizes();

// 20261127 ZJH 画品牌标记（不带底板）：镜头圈写成 G，视线落在中间一个绿色的像素上。
// 启动画面按 dProgress 一笔一笔画出来：先画圈，再画横，最后点亮中间的像素
// 参数: painter - 画到哪；rect - 画在哪个方框里（图稿是 256×256，等比放进去）；
//       dProgress - 画到几成，0 ~ 1，1 是画完的样子（超出范围的按 0、1 算）
void paintBrandMark(QPainter& painter, const QRectF& rect, double dProgress = 1.0);

// 20261127 ZJH 画带底板的整个图标：和 res/brand/guanwei.svg 是同一张图稿（用例拿它和资源里的 PNG 对，防两边画得不一样）
// 参数: painter - 画到哪；rect - 画在哪个方框里
void paintBrandIcon(QPainter& painter, const QRectF& rect);

// 20261127 ZJH 标记画成一张透明底的图（欢迎页、关于框用）
// 参数: nSize - 边长（逻辑像素）；dDevicePixelRatio - 屏幕缩放（高分屏上照样清楚）
// 返回: 画好的图
QPixmap brandMarkPixmap(int nSize, double dDevicePixelRatio);

}  // namespace gw
