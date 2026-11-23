// 20261119 ZJH 图片文件读写：回放读图、gw-cli gen 写图（经 Qt 的 QImage，不依赖界面）
#pragma once

#include <QImage>
#include <QString>
#include <QStringList>

#include "gw/core/Image.h"

namespace gw {

// 20261119 ZJH 认得的图片扩展名（小写，不带点）：png bmp jpg jpeg tif tiff
const QStringList& imageFileSuffixes();
// 20261119 ZJH 文件名是不是图片（只看扩展名）
bool isImageFileName(const QString& strFileName);

// 20261119 ZJH 读图：灰度图读成 Mono8，其余读成 Rgb8。失败返回空图并填中文原因
Image readImageFile(const QString& strPath, QString& strErr);
// 20261119 ZJH 写图（按扩展名定格式，建议 png 无损）。支持 Mono8 和 Rgb8
bool writeImageFile(const Image& img, const QString& strPath, QString& strErr);

// 20261123 ZJH Image 拷成 QImage（Mono8 → 灰度、Rgb8 → RGB888）；别的格式返回空并填原因（存画了结果的图用）
QImage imageToQImage(const Image& img, QString& strErr);

// 20261120 ZJH 图编码成 PNG 字节（无损；存进方案的训练图用）。支持 Mono8 和 Rgb8；失败返回空并填中文原因
QByteArray encodeImagePng(const Image& img, QString& strErr);
// 20261120 ZJH 从字节解码图（PNG、BMP 等，按内容识别）。灰度读成 Mono8，其余读成 Rgb8；失败返回空图并填原因
Image decodeImageBytes(const QByteArray& baData, QString& strErr);

}  // namespace gw
