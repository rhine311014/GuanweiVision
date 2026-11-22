// 20261119 ZJH Image 测试：只读、引用计数；工具间、线程间传递不复制像素
#include <QtTest>
#include <cstring>

#include "gw/core/Image.h"

// 20261119 ZJH 生成一张 w x h 的灰度渐变图，像素值 = (row + col) & 0xFF
static gw::Image makeGradient(int nWidth, int nHeight) {
    return gw::Image::create(nWidth, nHeight, gw::PixelFormat::Mono8, [&](int, uchar* pPixels, qsizetype nStride) {
        for (int nRow = 0; nRow < nHeight; ++nRow) {
            for (int nCol = 0; nCol < nWidth; ++nCol) {
                pPixels[nRow * nStride + nCol] = uchar((nRow + nCol) & 0xFF);
            }
        }
    });
}

// 20261119 ZJH 模拟一个工具：拿到输入图，原样返回（真实工具也只传引用）
static gw::Image passThroughTool(const gw::Image& imgIn) {
    return imgIn;
}

// 20261119 ZJH Image 测试类
class TstImage : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261119 ZJH 创建：尺寸、格式、行对齐、像素内容
    void createAndRead() {
        const gw::Image img = makeGradient(5, 3);
        QVERIFY(!img.isNull());
        QCOMPARE(img.width(), 5);
        QCOMPARE(img.height(), 3);
        QCOMPARE(img.format(), gw::PixelFormat::Mono8);
        QCOMPARE(img.stride(), qsizetype(8));  // 20261119 ZJH 5 字节按 4 对齐为 8
        QCOMPARE(img.constScanLine(2)[4], uchar(6));
        QVERIFY(img.constScanLine(3) == nullptr);
        QVERIFY(gw::Image::create(0, 10, gw::PixelFormat::Mono8, {}).isNull());
    }

    // 20261119 ZJH 经列表、多个“工具”传递后仍是同一块像素，引用计数随之增减
    void passingDoesNotCopyPixels() {
        const gw::Image img = makeGradient(4000, 3000);  // 20261119 ZJH 1200 万像素，复制会很明显
        const uchar* pOriginal = img.constData();
        QCOMPARE(img.useCount(), 1L);
        {
            const gw::Image imgOut1 = passThroughTool(img);
            const gw::Image imgOut2 = passThroughTool(imgOut1);
            const QList<gw::Image> listImages{imgOut1, imgOut2};
            const gw::Image imgAtEnd = listImages.at(1);
            QCOMPARE(imgAtEnd.constData(), pOriginal);  // 20261119 ZJH 同一地址：没有复制像素
            QVERIFY(imgAtEnd.sharesBufferWith(img));
            QVERIFY(img.useCount() >= 3);  // 20261119 ZJH 多处持有同一缓冲区
        }
        QCOMPARE(img.useCount(), 1L);  // 20261119 ZJH 引用全部释放后回到 1
    }

    // 20261119 ZJH 零拷贝包装外部缓冲区：最后一个引用释放时回调恰好一次
    // 20261122 ZJH 活缓冲统计：建一张多一张、字节数对；复制只是共享不多算；最后一个引用放掉就减回去；包装的也算
    void liveBufferCount() {
        const int nCountBefore = gw::Image::liveCount();
        const qint64 nBytesBefore = gw::Image::liveBytes();
        {
            const gw::Image img =
                gw::Image::create(10, 4, gw::PixelFormat::Mono8, nullptr);  // 20261122 ZJH 行跨度对齐到 12
            QCOMPARE(gw::Image::liveCount(), nCountBefore + 1);
            QCOMPARE(gw::Image::liveBytes(), nBytesBefore + 12 * 4);
            const gw::Image copy = img;  // 20261122 ZJH 共享同一块
            QCOMPARE(gw::Image::liveCount(), nCountBefore + 1);
            static uchar s_arrPixels[32] = {};
            const gw::Image wrapped = gw::Image::wrap(s_arrPixels, 8, 4, gw::PixelFormat::Mono8, 8, [] {});
            QCOMPARE(gw::Image::liveCount(), nCountBefore + 2);
        }
        QCOMPARE(gw::Image::liveCount(), nCountBefore);
        QCOMPARE(gw::Image::liveBytes(), nBytesBefore);
    }

    void wrapReleasesOnce() {
        static uchar s_arrPixels[16] = {};  // 20261119 ZJH 模拟相机 SDK 的缓冲区
        int nReleased = 0;
        {
            gw::Image img = gw::Image::wrap(s_arrPixels, 4, 4, gw::PixelFormat::Mono8, 4, [&] { ++nReleased; });
            QCOMPARE(img.constData(), static_cast<const uchar*>(s_arrPixels));
            gw::Image imgCopy = img;  // NOLINT 故意复制
            QCOMPARE(nReleased, 0);
        }
        QCOMPARE(nReleased, 1);
        // 20261119 ZJH 参数非法时也要释放外部缓冲区，避免泄漏
        int nReleasedBad = 0;
        QVERIFY(gw::Image::wrap(s_arrPixels, 4, 4, gw::PixelFormat::Mono16, 4, [&] { ++nReleasedBad; }).isNull());
        QCOMPARE(nReleasedBad, 1);
    }

    // 20261119 ZJH 第 2.1 版：平面彩图（HALCON 布局，行无填充）零拷贝包装；与自分配（行按 4 对齐）的同内容图像相等
    void planarAndStride() {
        const int nW = 5, nH = 2;                         // 20261119 ZJH 宽 5：自分配时行跨度 8，外部包装时行跨度 5
        static uchar s_arrR[10], s_arrG[10], s_arrB[10];  // 20261119 ZJH 模拟 HALCON 三个平面，行无填充
        for (int i = 0; i < 10; ++i) {
            s_arrR[i] = uchar(i);
            s_arrG[i] = uchar(100 + i);
            s_arrB[i] = uchar(200 + i);
        }
        int nReleased = 0;
        {
            const gw::Image imgWrapped = gw::Image::wrapPlanes({{s_arrR, nW}, {s_arrG, nW}, {s_arrB, nW}}, nW, nH,
                                                               gw::PixelFormat::Rgb8Planar, [&] { ++nReleased; });
            QVERIFY(!imgWrapped.isNull());
            QCOMPARE(imgWrapped.planeCount(), 3);
            QCOMPARE(imgWrapped.planeStride(1), qsizetype(5));
            QCOMPARE(imgWrapped.constPlane(2), static_cast<const uchar*>(s_arrB));  // 20261119 ZJH 零拷贝
            QCOMPARE(imgWrapped.constScanLine(1, 1)[4], uchar(109));                // 20261119 ZJH 按行跨度寻址
            // 20261119 ZJH 自分配同内容的平面彩图：行跨度不同但内容相等
            const gw::Image imgOwned =
                gw::Image::create(nW, nH, gw::PixelFormat::Rgb8Planar, [&](int nPlane, uchar* p, qsizetype nStride) {
                    const uchar* pSrc = nPlane == 0 ? s_arrR : (nPlane == 1 ? s_arrG : s_arrB);
                    QCOMPARE(nStride, qsizetype(8));
                    for (int r = 0; r < nH; ++r) {
                        std::memcpy(p + r * nStride, pSrc + r * nW, nW);
                    }
                });
            QCOMPARE(imgOwned, imgWrapped);
            // 20261119 ZJH 交错彩图和平面彩图是不同格式
            QVERIFY(gw::Image::create(nW, nH, gw::PixelFormat::Rgb8, {}) != imgOwned);
            QCOMPARE(gw::Image::create(nW, nH, gw::PixelFormat::Rgb8, {}).stride(),
                     qsizetype(16));  // 20261119 ZJH 15 字节对齐到 16
        }
        QCOMPARE(nReleased, 1);
        // 20261119 ZJH 平面个数不对：拒绝并释放
        int nBad = 0;
        QVERIFY(gw::Image::wrapPlanes({{s_arrR, nW}}, nW, nH, gw::PixelFormat::Rgb8Planar, [&] { ++nBad; }).isNull());
        QCOMPARE(nBad, 1);
    }

    // 20261119 ZJH 内容比较：不同缓冲区相同内容相等，忽略行尾填充
    void contentEquality() {
        QCOMPARE(makeGradient(5, 3), makeGradient(5, 3));
        QVERIFY(makeGradient(5, 3) != makeGradient(5, 4));
        const gw::Image imgOther =
            gw::Image::create(5, 3, gw::PixelFormat::Mono8, [](int, uchar* p, qsizetype) { p[0] = 9; });
        QVERIFY(makeGradient(5, 3) != imgOther);
        QCOMPARE(gw::Image(), gw::Image());
    }
};

QTEST_GUILESS_MAIN(TstImage)
#include "tst_image.moc"
