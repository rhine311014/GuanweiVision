// 20261119 ZJH 帧：一次采集得到的一张图加采集信息（docs/02 图像）
// 像素在 Image 里引用计数共享；Frame 本身可随意复制、跨线程传递，不拷像素
#pragma once

#include <QDateTime>
#include <QList>
#include <QString>

#include "gw/core/Image.h"

namespace gw {

struct Frame {
    Image image;             // 20261119 ZJH 像素（只读、共享）
    quint64 nSeq = 0;        // 20261119 ZJH 这台相机的帧序号，从 1 起
    QDateTime dtTime;        // 20261119 ZJH 采集时间
    int nCameraId = 0;       // 20261119 ZJH 方案里的相机 id
    double dExposureUs = 0;  // 20261119 ZJH 采集时的曝光（微秒）
    QString strSourceName;   // 20261119 ZJH 来源说明：回放时是文件名，合成图是“预设 #序号”，真相机为空

    // 20261126 ZJH 模拟相机出的帧带的记号：凭它能让那台相机把这一帧的内容再出一遍（合成图的序号和良 / 不良、图片的文件名）。
    // 真相机的帧、训练图为空。调机时改了曝光自动再抓一帧用：钉着的还是这一帧的内容，只是亮度按新曝光算
    QString strReplay;

    bool isNull() const { return image.isNull(); }
};

// 20261119 ZJH 一次拍照的全部图：多相机、同视野多种打光各一张。本期只有一张
using ShotImages = QList<Frame>;

}  // namespace gw
