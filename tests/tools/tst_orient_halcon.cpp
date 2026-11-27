// 20261127 ZJH 相机的图像方向和 HALCON 现成算子对一遍（docs/18）：
// 左右镜像 = mirror_image 'column'，上下镜像 = mirror_image 'row'，转 180° = rotate_image 180，逐像素一样（灰度、彩色）；
// 图上一块东西的重心（HALCON 的亚像素坐标）摆过以后就在 mapPoint 说的地方——后面的 HALCON 工具量出来的位置靠这个对得上。
#include <HalconCpp.h>
#include <QtTest>
#include <cmath>
#include <vector>

#include "gw/core/ImageOrient.h"
#include "gw/tools/Builtin.h"

using namespace gw;
using namespace HalconCpp;

namespace {

constexpr int s_nW = 331;  // 20261127 ZJH 宽、高都是奇数、宽不是 4 的倍数（行尾有填充）
constexpr int s_nH = 207;

// 20261127 ZJH 一张不对称的灰度图：斜着的渐变上压一块偏在左上的亮矩形、一个偏在右下的暗圆
uchar grayAt(int nCol, int nRow, int nPlane) {
    if (nCol >= 40 && nCol < 95 && nRow >= 25 && nRow < 60) {
        return static_cast<uchar>(230 - nPlane * 20);
    }
    if (std::hypot(nCol - 250.0, nRow - 150.0) < 22.0) {
        return static_cast<uchar>(15 + nPlane * 10);
    }
    return static_cast<uchar>(60 + (nCol * 3 + nRow * 5 + nPlane * 37) % 90);
}

Image makeImage(PixelFormat eFormat) {
    const int nBpp = bytesPerPixel(eFormat);
    return Image::create(s_nW, s_nH, eFormat, [&](int nPlane, uchar* pPixels, qsizetype nStride) {
        for (int nRow = 0; nRow < s_nH; ++nRow) {
            for (int nCol = 0; nCol < s_nW; ++nCol) {
                for (int nByte = 0; nByte < nBpp; ++nByte) {
                    pPixels[nRow * nStride + nCol * nBpp + nByte] = grayAt(nCol, nRow, nPlane + nByte);
                }
            }
        }
    });
}

// 20261127 ZJH 一个平面（或交错彩图的一个通道）抽成连续的一块给 HALCON
std::vector<uchar> channelOf(const Image& img, int nChannel) {
    const bool bPlanar = img.planeCount() > 1;
    const int nBpp = bytesPerPixel(img.format());
    std::vector<uchar> vecOut(static_cast<size_t>(img.width()) * img.height());
    for (int nRow = 0; nRow < img.height(); ++nRow) {
        const uchar* pRow = img.constScanLine(nRow, bPlanar ? nChannel : 0);
        for (int nCol = 0; nCol < img.width(); ++nCol) {
            vecOut[static_cast<size_t>(nRow) * img.width() + nCol] =
                bPlanar ? pRow[nCol] : pRow[nCol * nBpp + nChannel];
        }
    }
    return vecOut;
}

// 20261127 ZJH HALCON 照这个方向摆一张单通道图
HImage halconOrient(const HImage& hoImage, ImageOrient eOrient) {
    switch (eOrient) {
        case ImageOrient::LeftRight:
            return hoImage.MirrorImage("column");
        case ImageOrient::UpDown:
            return hoImage.MirrorImage("row");
        case ImageOrient::Rot180:
            return hoImage.RotateImage(180.0, "constant");
        case ImageOrient::None:
            break;
    }
    return hoImage;
}

}  // namespace

class TstOrientHalcon : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void initTestCase() {
        QString strWhy;
        if (!halconRuntimeOk(strWhy)) {
            QSKIP(qPrintable(QStringLiteral("本机 HALCON 用不了：") + strWhy));
        }
    }

    // 20261127 ZJH 灰度、交错彩色、分平面彩色：每个通道摆过以后和 HALCON 算子出来的逐像素一样
    void samePixelsAsHalcon() {
        for (PixelFormat eFormat : {PixelFormat::Mono8, PixelFormat::Rgb8, PixelFormat::Rgb8Planar}) {
            const Image img = makeImage(eFormat);
            const int nChannels = eFormat == PixelFormat::Mono8 ? 1 : 3;
            for (ImageOrient eOrient : {ImageOrient::LeftRight, ImageOrient::UpDown, ImageOrient::Rot180}) {
                const Image imgOurs = orient::apply(img, eOrient);
                for (int nChannel = 0; nChannel < nChannels; ++nChannel) {
                    std::vector<uchar> vecSrc = channelOf(img, nChannel);
                    HImage hoSrc;
                    hoSrc.GenImage1("byte", s_nW, s_nH, vecSrc.data());
                    const HImage hoWant = halconOrient(hoSrc, eOrient);
                    Hlong nWidth = 0, nHeight = 0;
                    HString strType;
                    const uchar* pWant =
                        static_cast<const uchar*>(hoWant.GetImagePointer1(&strType, &nWidth, &nHeight));
                    QCOMPARE(static_cast<int>(nWidth), s_nW);
                    QCOMPARE(static_cast<int>(nHeight), s_nH);
                    const std::vector<uchar> vecOurs = channelOf(imgOurs, nChannel);
                    QVERIFY2(std::memcmp(vecOurs.data(), pWant, vecOurs.size()) == 0,
                             qPrintable(QStringLiteral("格式 %1 方向 %2 通道 %3 和 HALCON 不一样")
                                            .arg(static_cast<int>(eFormat))
                                            .arg(orient::name(eOrient))
                                            .arg(nChannel)));
                }
            }
        }
    }

    // 20261127 ZJH 坐标：亮矩形、暗圆在摆过的图上的重心（HALCON 的 area_center）就是原图上的重心过一遍 mapPoint
    void centersMapLikeMapPoint() {
        const Image img = makeImage(PixelFormat::Mono8);
        const auto centerOf = [](const Image& imgIn, int nMinGray, int nMaxGray) {
            std::vector<uchar> vecSrc = channelOf(imgIn, 0);
            HImage hoImage;
            hoImage.GenImage1("byte", imgIn.width(), imgIn.height(), vecSrc.data());
            const HRegion hoRegion = hoImage.Threshold(nMinGray, nMaxGray);
            double dRow = 0, dCol = 0;
            hoRegion.AreaCenter(&dRow, &dCol);
            return QPointF(dCol, dRow);
        };
        for (const auto& [nMinGray, nMaxGray] : {std::pair{200, 255}, std::pair{0, 40}}) {
            const QPointF ptBefore = centerOf(img, nMinGray, nMaxGray);
            for (ImageOrient eOrient : {ImageOrient::LeftRight, ImageOrient::UpDown, ImageOrient::Rot180}) {
                const QPointF ptAfter = centerOf(orient::apply(img, eOrient), nMinGray, nMaxGray);
                const QPointF ptWant = orient::mapPoint(ptBefore, eOrient, s_nW, s_nH);
                QVERIFY2(std::hypot(ptAfter.x() - ptWant.x(), ptAfter.y() - ptWant.y()) < 1e-6,
                         qPrintable(QStringLiteral("%1：(%2, %3) 应为 (%4, %5)")
                                        .arg(orient::name(eOrient))
                                        .arg(ptAfter.x())
                                        .arg(ptAfter.y())
                                        .arg(ptWant.x())
                                        .arg(ptWant.y())));
            }
        }
    }
};

QTEST_GUILESS_MAIN(TstOrientHalcon)
#include "tst_orient_halcon.moc"
