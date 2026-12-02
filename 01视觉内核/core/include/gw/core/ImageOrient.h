// 20261127 ZJH 相机的图像方向（docs/18）：相机装反了、隔着反射镜拍时，取到图就先摆正——左右镜像、上下镜像、转 180°。
// 摆正放在取图那一层（CameraImageSource），后面的工具、标定、对位、存图、生产画面看到的都是摆正以后的图，
// 所以它不是图像预处理里的一步（预处理后面的工具量出来的位置是直接画回原图上的，镜像以后就对不上了；待确认 427）。
// 三种都是像素原样搬位置，不插值、不丢边：列 → 宽 − 1 − 列，行 → 高 − 1 − 行（像素中心在整数坐标上，和 HALCON 一样；
// 用例里和 HALCON 的 mirror_image、rotate_image 逐像素对过）。
// 改方向 = 换了图像坐标：九点标定、对位标定按同一个换法换过去（不用重新标定），用到这台相机的对位目标清掉（要重新示教），
// 这台相机上训练过的模板标成没训练（要重新训练；不标的话对称的模板在镜像的图上照样找得到，跟着它的框却摆到另一边去了），
// 各工具的框是人摆的，要人重新摆。
#pragma once

#include <QPointF>
#include <QString>
#include <QStringList>

#include "gw/core/Image.h"
#include "gw/core/Model.h"

namespace gw {

// 20261127 ZJH 图像方向
enum class ImageOrient {
    None,       // 20261127 ZJH 不变（相机出什么就是什么）
    LeftRight,  // 20261127 ZJH 左右镜像：列反过来（HALCON mirror_image 的 'column'）
    UpDown,     // 20261127 ZJH 上下镜像：行反过来（HALCON mirror_image 的 'row'）
    Rot180,     // 20261127 ZJH 转 180°：行列都反过来（HALCON rotate_image 180）
};

namespace orient {

// 20261127 ZJH 方案文件里的写法：none | leftright | updown | rot180
QStringList names();
QString name(ImageOrient eOrient);
// 20261127 ZJH 文件里的写法 → 方向；不认识的返回 None，pKnown 给了就填认不认识
ImageOrient fromName(const QString& strName, bool* pKnown = nullptr);
// 20261127 ZJH 界面上的叫法：不变 / 左右镜像 / 上下镜像 / 转 180°
QString label(ImageOrient eOrient);

bool flipsCols(ImageOrient eOrient);  // 20261127 ZJH 列反不反（左右镜像、转 180°）
bool flipsRows(ImageOrient eOrient);  // 20261127 ZJH 行反不反（上下镜像、转 180°）
// 20261127 ZJH 从 eFrom 方向的图到 eTo 方向的图差哪一种（两种方向都是对相机原图说的）
ImageOrient between(ImageOrient eFrom, ImageOrient eTo);

// 20261127 ZJH 把图摆成这个方向：新分配一张（None 时原样返回同一块像素，不复制）；各种像素格式都认
Image apply(const Image& img, ImageOrient eOrient);
// 20261127 ZJH 原图上的一点摆过以后在哪（nWidth、nHeight 是图的宽高）
QPointF mapPoint(const QPointF& ptPx, ImageOrient eOrient, int nWidth, int nHeight);
// 20261127 ZJH 原图上的一个方向（度，屏幕上逆时针为正）摆过以后朝哪；结果在 (−180, 180]
double mapAngle(double dAngleDeg, ImageOrient eOrient);

// 20261127 ZJH 图又摆了一次（eDelta），把标定换成新图像坐标下的：同一个东西换出来的毫米和原来一样。
// 标定时的图宽高没记（老数据）换不了，返回 false（调用的人把这份标定清掉，要重新标定）；没做过标定的原样返回 true
bool reorient(CameraCalib& calib, ImageOrient eDelta);
bool reorient(AlignCalib& calib, ImageOrient eDelta);

// 20261127 ZJH 改一台相机的图像方向时，文档里跟着动了什么（界面上说给人听）
struct ChangeNotes {
    bool bCalibConverted = false;  // 20261127 ZJH 九点标定换过去了
    bool bCalibCleared = false;    // 20261127 ZJH 九点标定换不了、清掉了
    bool bAlignConverted = false;  // 20261127 ZJH 对位标定换过去了
    bool bAlignCleared = false;    // 20261127 ZJH 对位标定换不了、清掉了
    int nMapsCleared = 0;          // 20261202 ZJH 清掉了几份相机映射（这台相机的、别的相机从它映射过来的）
    int nUntaught = 0;             // 20261127 ZJH 清掉了几处示教的对位目标（品种 × 拍照位）
    int nUntrained = 0;            // 20261127 ZJH 几个训练过的模板标成了没训练（各品种的工具、标定 Mark 的模板）

    // 20261127 ZJH 一句话说清（什么都没动返回空）
    QString text() const;
};

// 20261127 ZJH 改一台相机的图像方向：方向记进方案；这台相机的九点标定、对位标定换到新图像坐标（换不了的清掉）；
// 各品种里用到这台相机的对位目标清掉（示教存的是像素，图像坐标换了就不作数）；各品种里用这台相机的图的工具
// （按相机分段的拍照位只算这台相机那一段）和标定 Mark，训练过的模板标成没训练——没训练的工具明确报，跟着它的也明确报，
// 不会带着旧模板在摆过的图上悄悄找。相机不存在、方向不认识返回 false 并填原因；方向没变什么都不动
bool changeCamera(Document& doc, int nCameraId, const QString& strOrient, ChangeNotes& notesOut, QString& strWhy);

}  // namespace orient

}  // namespace gw
