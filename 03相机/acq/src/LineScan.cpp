// 20261124 ZJH 线扫拼图实现
#include "gw/acq/LineScan.h"

#include <cstring>

namespace gw {

namespace {

// 20261124 ZJH 能拼的格式：单平面
bool singlePlane(const Image& img, QString& strErr) {
    if (img.isNull() || img.planeCount() != 1) {
        strErr = QStringLiteral("线扫只认 8 位灰度、RGB 彩色的图（单平面）");
        return false;
    }
    return true;
}

}  // namespace

// 20261124 ZJH 上下接
Image joinRows(const QList<Image>& listBlocks, QString& strErr) {
    if (listBlocks.isEmpty()) {
        strErr = QStringLiteral("没有收到行");
        return Image();
    }
    const Image& first = listBlocks.front();
    if (!singlePlane(first, strErr)) {
        return Image();
    }
    int nRows = 0;  // 20261124 ZJH 一共几行
    for (const Image& block : listBlocks) {
        // 20261124 ZJH 宽、格式不一样不能接
        if (block.width() != first.width() || block.format() != first.format() || block.planeCount() != 1) {
            strErr = QStringLiteral("线扫块大小不一样：%1 宽，前面的是 %2 宽").arg(block.width()).arg(first.width());
            return Image();
        }
        nRows += block.height();
    }
    const qsizetype nBytes =
        static_cast<qsizetype>(first.width()) * bytesPerPixel(first.format());  // 20261124 ZJH 一行几个字节
    return Image::create(first.width(), nRows, first.format(), [&](int, uchar* pPixels, qsizetype nStride) {
        int nAt = 0;  // 20261124 ZJH 写到第几行
        for (const Image& block : listBlocks) {
            for (int y = 0; y < block.height(); ++y) {
                std::memcpy(pPixels + (nAt + y) * nStride, block.constScanLine(y), static_cast<size_t>(nBytes));
            }
            nAt += block.height();
        }
    });
}

// 20261124 ZJH 取一段行
Image cropRows(const Image& img, int nFrom, int nCount) {
    const qsizetype nBytes = static_cast<qsizetype>(img.width()) * bytesPerPixel(img.format());
    return Image::create(img.width(), nCount, img.format(), [&](int, uchar* pPixels, qsizetype nStride) {
        for (int y = 0; y < nCount; ++y) {
            std::memcpy(pPixels + y * nStride, img.constScanLine(nFrom + y), static_cast<size_t>(nBytes));
        }
    });
}

// 20261124 ZJH 几趟拼成一张
Image stitchPasses(const QList<Image>& listPasses, bool bRight, int nOverlap, QString& strErr) {
    if (listPasses.isEmpty()) {
        strErr = QStringLiteral("没有收到任何一趟");
        return Image();
    }
    const Image& first = listPasses.front();
    if (!singlePlane(first, strErr)) {
        return Image();
    }
    const int nPasses = static_cast<int>(listPasses.size());
    for (const Image& pass : listPasses) {
        // 20261124 ZJH 往右拼要一样高，往下拼要一样宽
        if (pass.format() != first.format() || pass.planeCount() != 1 ||
            (bRight ? pass.height() != first.height() : pass.width() != first.width())) {
            strErr = QStringLiteral("线扫各趟大小不一样，拼不起来");
            return Image();
        }
        // 20261124 ZJH 重叠不能比一趟还宽
        if (nOverlap < 0 || nOverlap >= (bRight ? pass.width() : pass.height())) {
            strErr = QStringLiteral("重叠 %1 像素不对：要小于一趟的%2").arg(nOverlap).arg(bRight ? "宽" : "高");
            return Image();
        }
    }
    // 20261124 ZJH 往下拼：去掉后面每趟上边的重叠行，接起来
    if (!bRight) {
        QList<Image> listParts{first};
        for (int i = 1; i < nPasses; ++i) {
            listParts.append(cropRows(listPasses[i], nOverlap, listPasses[i].height() - nOverlap));
        }
        return joinRows(listParts, strErr);
    }
    // 20261124 ZJH 往右拼：每一行把各趟（后面的去掉左边重叠列）接起来
    const int nBpp = bytesPerPixel(first.format());
    int nWidth = first.width();
    for (int i = 1; i < nPasses; ++i) {
        nWidth += listPasses[i].width() - nOverlap;
    }
    return Image::create(nWidth, first.height(), first.format(), [&](int, uchar* pPixels, qsizetype nStride) {
        for (int y = 0; y < first.height(); ++y) {
            uchar* pRow = pPixels + y * nStride;
            int nAt = 0;  // 20261124 ZJH 写到第几列
            for (int i = 0; i < nPasses; ++i) {
                const int nSkip = i == 0 ? 0 : nOverlap;  // 20261124 ZJH 这一趟去掉左边几列
                const int nCols = listPasses[i].width() - nSkip;
                std::memcpy(pRow + static_cast<qsizetype>(nAt) * nBpp, listPasses[i].constScanLine(y) + nSkip * nBpp,
                            static_cast<size_t>(nCols) * nBpp);
                nAt += nCols;
            }
        }
    });
}

}  // namespace gw
