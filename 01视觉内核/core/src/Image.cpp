// 20261119 ZJH Image 实现（多平面、行跨度）
#include "gw/core/Image.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <utility>

namespace gw {

namespace {
constexpr int s_nMaxPlanes = 3;       // 20261119 ZJH 本版格式最多 3 个平面
std::atomic<int> s_nLiveCount{0};     // 20261122 ZJH 还活着的图像缓冲张数
std::atomic<qint64> s_nLiveBytes{0};  // 20261122 ZJH 它们的像素字节数
}  // namespace

// 20261119 ZJH 平面个数
int planeCount(PixelFormat eFormat) {
    return eFormat == PixelFormat::Rgb8Planar ? 3 : 1;
}

// 20261119 ZJH 每平面每像素字节数
int bytesPerPixel(PixelFormat eFormat) {
    // 20261119 ZJH 按格式返回
    switch (eFormat) {
        case PixelFormat::Mono8:
            return 1;
        case PixelFormat::Mono16:
            return 2;
        case PixelFormat::Float32:
            return 4;
        case PixelFormat::Rgb8:
            return 3;
        case PixelFormat::Rgb8Planar:
            return 1;
    }
    return 1;  // 20261119 ZJH 不会到这里
}

// 20261119 ZJH 缓冲区：自己分配的用 unique_ptr 持有；外部包装的保存释放回调
struct Image::Buffer {
    int nWidth = 0;                                    // 20261119 ZJH 宽
    int nHeight = 0;                                   // 20261119 ZJH 高
    PixelFormat eFormat = PixelFormat::Mono8;          // 20261119 ZJH 像素格式
    int nPlanes = 0;                                   // 20261119 ZJH 平面个数
    std::array<ImagePlane, s_nMaxPlanes> arrPlanes{};  // 20261119 ZJH 各平面首地址和行跨度
    std::unique_ptr<uchar[]> pOwned;                   // 20261119 ZJH 自己分配时的所有权；外部包装时为空
    std::function<void()> fnRelease;                   // 20261119 ZJH 外部包装时的释放回调
    qint64 nBytes = 0;                                 // 20261122 ZJH 登记在活缓冲统计里的字节数

    Buffer() = default;
    Buffer(const Buffer&) = delete;             // 20261119 ZJH 缓冲区不可复制，只能共享
    Buffer& operator=(const Buffer&) = delete;  // 20261119 ZJH 同上

    // 20261119 ZJH 析构：外部缓冲区调用释放回调，自有缓冲区由 unique_ptr 自动释放
    ~Buffer() {
        if (fnRelease) {
            fnRelease();  // 20261119 ZJH 通知外部（相机 SDK / HALCON）归还缓冲区
        }
        // 20261122 ZJH 从活缓冲统计里减掉
        if (nBytes > 0) {
            s_nLiveCount.fetch_sub(1);
            s_nLiveBytes.fetch_sub(nBytes);
        }
    }

    // 20261122 ZJH 登记进活缓冲统计（各平面登记完后调一次）
    void track(qint64 nPixelBytes) {
        nBytes = std::max<qint64>(1, nPixelBytes);
        s_nLiveCount.fetch_add(1);
        s_nLiveBytes.fetch_add(nBytes);
    }
};

// 20261119 ZJH 分配并填充：各平面放在同一块内存里，依次排列
Image Image::create(int nWidth, int nHeight, PixelFormat eFormat,
                    const std::function<void(int nPlane, uchar* pPixels, qsizetype nStride)>& fnFill) {
    // 20261119 ZJH 尺寸非法返回空图像
    if (nWidth <= 0 || nHeight <= 0) {
        return {};
    }
    auto pBuffer = std::make_shared<Buffer>();  // 20261119 ZJH 新缓冲区
    pBuffer->nWidth = nWidth;
    pBuffer->nHeight = nHeight;
    pBuffer->eFormat = eFormat;
    pBuffer->nPlanes = gw::planeCount(eFormat);
    // 20261119 ZJH 行跨度按 4 字节对齐，便于 SIMD 和与 Qt 图像互通
    const qsizetype nRowBytes = qsizetype(nWidth) * bytesPerPixel(eFormat);
    const qsizetype nStride = (nRowBytes + 3) / 4 * 4;
    const qsizetype nPlaneBytes = nStride * nHeight;                                      // 20261119 ZJH 每平面字节数
    pBuffer->pOwned = std::make_unique<uchar[]>(size_t(nPlaneBytes * pBuffer->nPlanes));  // 20261119 ZJH 值初始化为 0
    // 20261119 ZJH 登记各平面，并交给调用方填充（唯一一次可写机会）
    for (int nPlane = 0; nPlane < pBuffer->nPlanes; ++nPlane) {
        uchar* pPlane = pBuffer->pOwned.get() + nPlaneBytes * nPlane;
        pBuffer->arrPlanes[size_t(nPlane)] = ImagePlane{pPlane, nStride};
        if (fnFill) {
            fnFill(nPlane, pPlane, nStride);
        }
    }
    pBuffer->track(nPlaneBytes * pBuffer->nPlanes);  // 20261122 ZJH 登记活缓冲
    Image img;                                       // 20261119 ZJH 结果
    img.m_pBuffer = std::move(pBuffer);              // 20261119 ZJH 转成只读共享
    return img;
}

// 20261119 ZJH 单平面包装：转给多平面包装
Image Image::wrap(const uchar* pPixels, int nWidth, int nHeight, PixelFormat eFormat, qsizetype nStride,
                  std::function<void()> fnRelease) {
    return wrapPlanes({ImagePlane{pPixels, nStride}}, nWidth, nHeight, eFormat, std::move(fnRelease));
}

// 20261119 ZJH 多平面包装
Image Image::wrapPlanes(const QList<ImagePlane>& listPlanes, int nWidth, int nHeight, PixelFormat eFormat,
                        std::function<void()> fnRelease) {
    // 20261119 ZJH 检查参数：尺寸、平面个数、每个平面的首地址和行跨度
    bool bValid = nWidth > 0 && nHeight > 0 && listPlanes.size() == gw::planeCount(eFormat);
    const qsizetype nRowBytes = qsizetype(nWidth) * bytesPerPixel(eFormat);  // 20261119 ZJH 每行有效字节
    for (const ImagePlane& plane : listPlanes) {
        bValid = bValid && plane.pData && plane.nStride >= nRowBytes;
    }
    // 20261119 ZJH 参数非法：仍然调用释放回调，避免外部缓冲区泄漏
    if (!bValid) {
        if (fnRelease) {
            fnRelease();
        }
        return {};
    }
    auto pBuffer = std::make_shared<Buffer>();
    pBuffer->nWidth = nWidth;
    pBuffer->nHeight = nHeight;
    pBuffer->eFormat = eFormat;
    pBuffer->nPlanes = int(listPlanes.size());
    // 20261119 ZJH 直接引用外部各平面，不复制
    for (int i = 0; i < pBuffer->nPlanes; ++i) {
        pBuffer->arrPlanes[size_t(i)] = listPlanes[i];
    }
    pBuffer->fnRelease = std::move(fnRelease);  // 20261119 ZJH 最后一个引用释放时调用
    qint64 nWrapped = 0;                        // 20261122 ZJH 外部各平面的字节数（行跨度 × 高）
    for (const ImagePlane& plane : listPlanes) {
        nWrapped += plane.nStride * nHeight;
    }
    pBuffer->track(nWrapped);  // 20261122 ZJH 登记活缓冲
    Image img;
    img.m_pBuffer = std::move(pBuffer);
    return img;
}

// 20261119 ZJH 以下取属性：空图像返回零值
int Image::width() const {
    return m_pBuffer ? m_pBuffer->nWidth : 0;
}
int Image::height() const {
    return m_pBuffer ? m_pBuffer->nHeight : 0;
}
PixelFormat Image::format() const {
    return m_pBuffer ? m_pBuffer->eFormat : PixelFormat::Mono8;
}
int Image::planeCount() const {
    return m_pBuffer ? m_pBuffer->nPlanes : 0;
}

const uchar* Image::constPlane(int nPlane) const {
    // 20261119 ZJH 空图像或平面序号越界
    if (!m_pBuffer || nPlane < 0 || nPlane >= m_pBuffer->nPlanes) {
        return nullptr;
    }
    return m_pBuffer->arrPlanes[size_t(nPlane)].pData;
}

qsizetype Image::planeStride(int nPlane) const {
    if (!m_pBuffer || nPlane < 0 || nPlane >= m_pBuffer->nPlanes) {
        return 0;
    }
    return m_pBuffer->arrPlanes[size_t(nPlane)].nStride;
}

// 20261119 ZJH 行首地址 = 平面首地址 + 行号 x 该平面行跨度
const uchar* Image::constScanLine(int nRow, int nPlane) const {
    const uchar* pPlane = constPlane(nPlane);
    // 20261119 ZJH 平面不存在或行号越界
    if (!pPlane || nRow < 0 || nRow >= m_pBuffer->nHeight) {
        return nullptr;
    }
    return pPlane + planeStride(nPlane) * nRow;
}

// 20261119 ZJH 内容比较
bool Image::operator==(const Image& other) const {
    // 20261119 ZJH 同一块缓冲区（含都为空）直接相等
    if (m_pBuffer == other.m_pBuffer) {
        return true;
    }
    // 20261119 ZJH 一个为空一个不为空
    if (!m_pBuffer || !other.m_pBuffer) {
        return false;
    }
    // 20261119 ZJH 几何或格式不同（交错与平面彩图视为不同）
    if (width() != other.width() || height() != other.height() || format() != other.format()) {
        return false;
    }
    const size_t nRowBytes = size_t(width()) * size_t(bytesPerPixel(format()));  // 20261119 ZJH 每行有效字节
    // 20261119 ZJH 逐平面逐行比较有效像素，跳过行尾填充；两边行跨度可以不同
    for (int nPlane = 0; nPlane < planeCount(); ++nPlane) {
        for (int nRow = 0; nRow < height(); ++nRow) {
            if (std::memcmp(constScanLine(nRow, nPlane), other.constScanLine(nRow, nPlane), nRowBytes) != 0) {
                return false;  // 20261119 ZJH 有一行不同
            }
        }
    }
    return true;  // 20261119 ZJH 全部相同
}

// 20261122 ZJH 活缓冲统计
int Image::liveCount() {
    return s_nLiveCount.load();
}
qint64 Image::liveBytes() {
    return s_nLiveBytes.load();
}

}  // namespace gw
