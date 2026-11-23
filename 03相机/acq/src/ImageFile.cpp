// 20261119 ZJH 图片文件读写实现
#include "gw/acq/ImageFile.h"

#include <QBuffer>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <cstring>

namespace gw {

// 20261119 ZJH 认得的扩展名
const QStringList& imageFileSuffixes() {
    static const QStringList s_listSuffixes{QStringLiteral("png"),  QStringLiteral("bmp"), QStringLiteral("jpg"),
                                            QStringLiteral("jpeg"), QStringLiteral("tif"), QStringLiteral("tiff")};
    return s_listSuffixes;
}

// 20261119 ZJH 按扩展名判断
bool isImageFileName(const QString& strFileName) {
    return imageFileSuffixes().contains(QFileInfo(strFileName).suffix().toLower());
}

// 20261120 ZJH QImage 拷成 Image：灰度 Mono8，其余 Rgb8
static Image fromQImage(QImage qimg) {
    // 20261119 ZJH 灰度图：直接拷成 Mono8（工业相机图大多是灰度）
    if (qimg.isGrayscale()) {
        qimg = qimg.convertToFormat(QImage::Format_Grayscale8);
        const int nWidth = qimg.width();
        return Image::create(nWidth, qimg.height(), PixelFormat::Mono8, [&](int, uchar* pPixels, qsizetype nStride) {
            for (int nRow = 0; nRow < qimg.height(); ++nRow) {
                std::memcpy(pPixels + nRow * nStride, qimg.constScanLine(nRow), nWidth);
            }
        });
    }
    // 20261119 ZJH 彩色：转成 RGB888 交错存储
    qimg = qimg.convertToFormat(QImage::Format_RGB888);
    const int nWidth = qimg.width();
    return Image::create(nWidth, qimg.height(), PixelFormat::Rgb8, [&](int, uchar* pPixels, qsizetype nStride) {
        for (int nRow = 0; nRow < qimg.height(); ++nRow) {
            std::memcpy(pPixels + nRow * nStride, qimg.constScanLine(nRow), static_cast<size_t>(nWidth) * 3);
        }
    });
}

// 20261119 ZJH 读图
Image readImageFile(const QString& strPath, QString& strErr) {
    QImageReader reader(strPath);  // 20261119 ZJH 按内容识别格式，扩展名不对也能读
    QImage qimg = reader.read();
    // 20261119 ZJH 读不了：坏文件、不是图片
    if (qimg.isNull()) {
        strErr = QStringLiteral("读不了图片 %1（%2）").arg(QFileInfo(strPath).fileName(), reader.errorString());
        return Image();
    }
    return fromQImage(std::move(qimg));
}

// 20261120 ZJH Image 拷成 QImage；格式不支持返回空并填原因
QImage imageToQImage(const Image& img, QString& strErr) {
    QImage::Format eFormat = QImage::Format_Invalid;  // 20261119 ZJH 对应的 Qt 格式
    int nBytesPerRow = 0;                             // 20261119 ZJH 每行有效字节
    // 20261119 ZJH 只支持 Mono8 和 Rgb8
    if (img.format() == PixelFormat::Mono8) {
        eFormat = QImage::Format_Grayscale8;
        nBytesPerRow = img.width();
    } else if (img.format() == PixelFormat::Rgb8) {
        eFormat = QImage::Format_RGB888;
        nBytesPerRow = img.width() * 3;
    } else {
        strErr = QStringLiteral("只能保存 8 位灰度或 RGB 图");
        return QImage();
    }
    QImage qimg(img.width(), img.height(), eFormat);  // 20261119 ZJH 拷一份给 Qt 编码
    for (int nRow = 0; nRow < img.height(); ++nRow) {
        std::memcpy(qimg.scanLine(nRow), img.constScanLine(nRow), nBytesPerRow);
    }
    return qimg;
}

// 20261120 ZJH 编码成 PNG 字节
QByteArray encodeImagePng(const Image& img, QString& strErr) {
    const QImage qimg = imageToQImage(img, strErr);
    if (qimg.isNull()) {
        return {};
    }
    QByteArray baOut;
    QBuffer buffer(&baOut);
    buffer.open(QIODevice::WriteOnly);
    QImageWriter writer(&buffer, "png");
    if (!writer.write(qimg)) {
        strErr = QStringLiteral("图编码失败（%1）").arg(writer.errorString());
        return {};
    }
    return baOut;
}

// 20261120 ZJH 从字节解码
Image decodeImageBytes(const QByteArray& baData, QString& strErr) {
    QBuffer buffer;
    buffer.setData(baData);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    QImage qimg = reader.read();
    if (qimg.isNull()) {
        strErr = QStringLiteral("图解不开（%1）").arg(reader.errorString());
        return Image();
    }
    return fromQImage(std::move(qimg));
}

// 20261119 ZJH 写图
bool writeImageFile(const Image& img, const QString& strPath, QString& strErr) {
    const QImage qimg = imageToQImage(img, strErr);
    if (qimg.isNull()) {
        return false;
    }
    QImageWriter writer(strPath);
    // 20261119 ZJH 写失败：目录不存在、格式不支持、磁盘满
    if (!writer.write(qimg)) {
        strErr = QStringLiteral("写图片 %1 失败（%2）").arg(QFileInfo(strPath).fileName(), writer.errorString());
        return false;
    }
    return true;
}

}  // namespace gw
