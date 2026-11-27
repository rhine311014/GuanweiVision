// 20261119 ZJH Image：只读、引用计数的图像缓冲区（从 v2.1 存档移植，帧对象 Frame 在它外面加采集信息）
// 工具之间、线程之间只传引用，不复制像素；像素一旦生成就不可改。
// 内存布局描述：宽、高、像素格式、平面数、每个平面的首地址和行跨度。
// 行跨度可大于有效字节（Qt 图像每行按 4 字节对齐），也可等于有效字节（HALCON 图像行没有填充），
// 访问像素一律按行跨度计算，不能假设各行连续。
// 外部缓冲区（相机 SDK、HALCON 图像）经 wrap / wrapPlanes 零拷贝包装，最后一个引用释放时回调释放函数。
#pragma once

#include <QList>
#include <QtGlobal>
#include <functional>
#include <memory>

namespace gw {

// 20261119 ZJH 像素格式
enum class PixelFormat {
    Mono8,      // 20261119 ZJH 8 位灰度，1 个平面
    Mono16,     // 20261119 ZJH 16 位灰度，1 个平面（高位深相机、3D 高度图）
    Float32,    // 20261119 ZJH 32 位浮点，1 个平面（深度图、中间结果）
    Rgb8,       // 20261119 ZJH 24 位 RGB 交错存储，1 个平面，每像素 3 字节
    Rgb8Planar  // 20261119 ZJH RGB 平面存储（HALCON 彩图的布局），3 个平面依次为 R、G、B，每像素每平面 1 字节
};

// 20261119 ZJH 平面个数：Rgb8Planar 为 3，其余为 1
int planeCount(PixelFormat eFormat);
// 20261119 ZJH 每个平面里每像素的字节数：Mono8=1，Mono16=2，Float32=4，Rgb8=3，Rgb8Planar=1
int bytesPerPixel(PixelFormat eFormat);

// 20261119 ZJH 一个平面的描述（外部包装时传入）
struct ImagePlane {
    const uchar* pData = nullptr;  // 20261119 ZJH 首行首地址
    qsizetype nStride = 0;         // 20261119 ZJH 行跨度（字节），>= 宽度 x 每像素字节
};

class Image {
public:
    Image() = default;  // 20261119 ZJH 空图像（isNull）

    // 20261119 ZJH 分配并填充一张新图像。填充回调对每个平面调用一次，之后像素只读
    // 参数: nWidth/nHeight - 尺寸（像素，须 > 0）; eFormat - 像素格式;
    //       fnFill - 填充回调（可为空，像素全 0），参数为平面序号、可写首地址、行跨度（按 4 字节对齐）
    // 返回: 新图像；尺寸非法时返回空图像
    static Image create(int nWidth, int nHeight, PixelFormat eFormat,
                        const std::function<void(int nPlane, uchar* pPixels, qsizetype nStride)>& fnFill);

    // 20261119 ZJH 零拷贝包装单平面外部缓冲区（Mono8 / Mono16 / Float32 / Rgb8）
    // 缓冲区在 fnRelease 被调用前必须保持有效且不被修改；fnRelease 可为空（外部自行管理生命周期）
    // 参数非法时立即调用 fnRelease 并返回空图像，避免外部缓冲区泄漏
    static Image wrap(const uchar* pPixels, int nWidth, int nHeight, PixelFormat eFormat, qsizetype nStride,
                      std::function<void()> fnRelease);
    // 20261119 ZJH 零拷贝包装多平面外部缓冲区；平面个数必须等于 planeCount(eFormat)，每个平面的行跨度可以不同
    static Image wrapPlanes(const QList<ImagePlane>& listPlanes, int nWidth, int nHeight, PixelFormat eFormat,
                            std::function<void()> fnRelease);

    bool isNull() const { return !m_pBuffer; }  // 20261119 ZJH 是否空图像
    // 20261122 ZJH 进程里还活着的图像缓冲：张数、像素字节数（自己分配的和外部包装的都算）。
    // P0 验收量“内存不涨”时扣掉在途的图像（整个进程才 8 MB，多一帧在路上就跳 7%），另查张数有没有越积越多
    static int liveCount();
    static qint64 liveBytes();
    int width() const;           // 20261119 ZJH 宽（像素），空图像为 0
    int height() const;          // 20261119 ZJH 高（像素），空图像为 0
    PixelFormat format() const;  // 20261119 ZJH 像素格式，空图像为 Mono8
    int planeCount() const;      // 20261119 ZJH 平面个数，空图像为 0

    // 20261119 ZJH 指定平面的首地址和行跨度；平面序号越界返回 nullptr / 0
    const uchar* constPlane(int nPlane) const;
    qsizetype planeStride(int nPlane) const;
    // 20261119 ZJH 指定平面第 nRow 行首地址；越界返回 nullptr
    const uchar* constScanLine(int nRow, int nPlane = 0) const;

    // 20261119 ZJH 单平面图像的便捷写法：第 0 平面的首地址和行跨度
    const uchar* constData() const { return constPlane(0); }
    qsizetype stride() const { return planeStride(0); }

    // 20261119 ZJH 当前引用这块缓冲区的 Image 个数（测试证明不复制用）
    long useCount() const { return m_pBuffer ? m_pBuffer.use_count() : 0; }
    // 20261128 ZJH 这块像素缓冲的凭证：缓冲还活着时 lock() 出来的地址相同就是同一块，缓冲放掉以后就过期；不延长缓冲的寿命。
    // 工具层凭它记住“这张图已经转成 HALCON 图了”，同一拍里几个工具不用各拷一遍（docs/11 第 12 节）
    std::weak_ptr<const void> bufferToken() const { return m_pBuffer; }
    // 20261119 ZJH 是否与另一张图共享同一块像素缓冲区
    bool sharesBufferWith(const Image& other) const { return m_pBuffer && m_pBuffer == other.m_pBuffer; }

    // 20261119 ZJH 内容相等：尺寸、格式、每个平面每行有效像素都相同（共享缓冲区时直接判真）；不比较行尾填充字节
    bool operator==(const Image& other) const;
    bool operator!=(const Image& other) const { return !(*this == other); }

private:
    struct Buffer;                            // 20261119 ZJH 缓冲区实现（尺寸、各平面、释放方式）
    std::shared_ptr<const Buffer> m_pBuffer;  // 20261119 ZJH 共享只读缓冲区，复制 Image 只增加引用计数
};

}  // namespace gw
