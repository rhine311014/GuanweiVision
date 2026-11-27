// 20261119 ZJH HALCON 工具共用实现
#include "HalconSupport.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <mutex>
#include <numbers>
#include <vector>

namespace gw {

using namespace HalconCpp;

// 20261120 ZJH HImage -> gw::Image（Mono8，逐行拷贝）
Image fromHImage(const HImage& hoImage) {
    Hlong nWidth = 0, nHeight = 0;
    HString strType;
    const uchar* pData = static_cast<const uchar*>(hoImage.GetImagePointer1(&strType, &nWidth, &nHeight));
    return Image::create(static_cast<int>(nWidth), static_cast<int>(nHeight), PixelFormat::Mono8,
                         [&](int, uchar* p, qsizetype nStride) {
                             for (Hlong y = 0; y < nHeight; ++y) {
                                 std::memcpy(p + y * nStride, pData + y * nWidth, static_cast<size_t>(nWidth));
                             }
                         });
}

namespace {

// 20261119 ZJH gw::Image -> HImage：真去转一遍（拷像素）
bool convertToHImage(const Image& img, HImage& hoOut) {
    const int nWidth = img.width();
    const int nHeight = img.height();
    // 20261119 ZJH 灰度：行跨度等于宽度时直接给首地址（GenImage1 会拷贝），否则先拼成连续的
    if (img.format() == PixelFormat::Mono8) {
        if (img.stride() == nWidth) {
            hoOut.GenImage1("byte", nWidth, nHeight, const_cast<uchar*>(img.constData()));
        } else {
            std::vector<uchar> vecBuf(static_cast<size_t>(nWidth) * nHeight);
            for (int nRow = 0; nRow < nHeight; ++nRow) {
                std::memcpy(vecBuf.data() + static_cast<size_t>(nRow) * nWidth, img.constScanLine(nRow), nWidth);
            }
            hoOut.GenImage1("byte", nWidth, nHeight, vecBuf.data());
        }
        return true;
    }
    // 20261119 ZJH RGB 交错：转灰度（工具都在灰度上算）
    if (img.format() == PixelFormat::Rgb8) {
        std::vector<uchar> vecGray(static_cast<size_t>(nWidth) * nHeight);
        for (int nRow = 0; nRow < nHeight; ++nRow) {
            const uchar* pSrc = img.constScanLine(nRow);
            for (int nCol = 0; nCol < nWidth; ++nCol) {
                // 20261119 ZJH 常用亮度系数 0.299 R + 0.587 G + 0.114 B
                // 20261121 ZJH 用整数算（77、150、29，除以 256，加 128 四舍五入）：浮点加 lround 每像素一次，
                // 340 万像素的图转一次 35 ms，每次找都要转
                vecGray[static_cast<size_t>(nRow) * nWidth + nCol] = static_cast<uchar>(
                    (77 * pSrc[nCol * 3] + 150 * pSrc[nCol * 3 + 1] + 29 * pSrc[nCol * 3 + 2] + 128) >> 8);
            }
        }
        hoOut.GenImage1("byte", nWidth, nHeight, vecGray.data());
        return true;
    }
    return false;  // 20261119 ZJH 其他格式本期不支持
}

// 20261128 ZJH 一张图转一次（docs/11 第 12 节）：同一拍里轮廓匹配、几把卡尺……要的是同一张图，原来每个工具各拷一遍——
// 2000 万像素拷一遍四五毫秒，一个拍照位五个工具就是二十多毫秒，几个拍照位一起算时同时拷更慢。
// 记住最近转过的几张：凭图像缓冲的凭证认（缓冲还活着、地址相同才算同一张；缓冲放掉了的顺手清掉，
// 不会把地址碰巧一样的新图认成旧图）。记的是 HALCON 自己那份拷贝，不占着相机的缓冲不放
struct ConvertedImage {
    std::weak_ptr<const void> wpToken;  // 20261128 ZJH 原图缓冲的凭证
    const void* pBuffer = nullptr;      // 20261128 ZJH 原图缓冲的地址（凭证没过期时才作数）
    HImage hoImage;                     // 20261128 ZJH 转好的 HALCON 图（像素归 HALCON 管，工具只读不改）
    qint64 nBytes = 0;                  // 20261128 ZJH 这一份占多少字节（宽 × 高）
    quint64 nUsed = 0;                  // 20261128 ZJH 最近一次用到是第几次（满了丢最久没用的）
};
constexpr size_t s_nConvertedMax = 8;  // 20261128 ZJH 最多记几张（4 台相机一起拍留一倍余量）
// 20261128 ZJH 一共最多占这么多字节（评审改：只按张数封顶时，线扫拼出来的几亿像素大图 8 张就是几个 GB）；
// 一张就超过的不记（照旧每次转）
constexpr qint64 s_nConvertedMaxBytes = 256LL * 1024 * 1024;
std::mutex s_mtxConverted;                   // 20261128 ZJH 护住下面两项（几个拍照位、几个工位同时来）
std::vector<ConvertedImage> s_vecConverted;  // 20261128 ZJH 最近转过的图
quint64 s_nConvertedClock = 0;               // 20261128 ZJH 用到的次数

}  // namespace

// 20261119 ZJH gw::Image -> HImage
bool toHImage(const Image& img, HImage& hoOut) {
    // 20261119 ZJH 空图
    if (img.isNull()) {
        return false;
    }
    const std::weak_ptr<const void> wpToken = img.bufferToken();
    const std::shared_ptr<const void> pAlive = wpToken.lock();  // 20261128 ZJH 这张图的缓冲（img 拿着，一定活着）
    std::vector<ConvertedImage> vecDrop;  // 20261128 ZJH 要放掉的旧条目：挪到锁外面再析构（放一张大图要一点时间）
    {
        const std::lock_guard<std::mutex> lock(s_mtxConverted);
        // 20261128 ZJH 原图已经放掉的：挪出来（它那份 HALCON 拷贝出了锁跟着放）
        for (auto it = s_vecConverted.begin(); it != s_vecConverted.end();) {
            if (it->wpToken.expired()) {
                vecDrop.push_back(std::move(*it));
                it = s_vecConverted.erase(it);
            } else {
                ++it;
            }
        }
        for (ConvertedImage& entry : s_vecConverted) {
            // 20261128 ZJH 转过了：直接用那一份（HALCON 图的句柄是引用计数的，给出去不拷像素）
            if (entry.pBuffer == pAlive.get()) {
                entry.nUsed = ++s_nConvertedClock;
                hoOut = entry.hoImage;
                return true;  // 20261128 ZJH 用上了转过的那一份
            }
        }
    }
    // 20261128 ZJH 没转过：在锁外面转（要几毫秒，别让别的拍照位等着）；两个线程同时转同一张图只是多转一遍，不出错
    if (!convertToHImage(img, hoOut)) {
        return false;  // 20261128 ZJH 格式不支持
    }
    const qint64 nBytes = static_cast<qint64>(img.width()) * img.height();  // 20261128 ZJH 转出来的灰度图多大
    // 20261128 ZJH 一张就超过上限：不记
    if (nBytes > s_nConvertedMaxBytes) {
        return true;
    }
    const std::lock_guard<std::mutex> lock(s_mtxConverted);
    qint64 nTotal = nBytes;  // 20261128 ZJH 记上这一张以后一共多少字节
    for (const ConvertedImage& entry : s_vecConverted) {
        nTotal += entry.nBytes;
    }
    // 20261128 ZJH 张数或字节数超了：一张张丢最久没用的，直到放得下
    while (!s_vecConverted.empty() && (s_vecConverted.size() >= s_nConvertedMax || nTotal > s_nConvertedMaxBytes)) {
        const auto itOldest =
            std::min_element(s_vecConverted.begin(), s_vecConverted.end(),
                             [](const ConvertedImage& a, const ConvertedImage& b) { return a.nUsed < b.nUsed; });
        nTotal -= itOldest->nBytes;
        vecDrop.push_back(std::move(*itOldest));
        s_vecConverted.erase(itOldest);
    }
    s_vecConverted.push_back({wpToken, pAlive.get(), hoOut, nBytes, ++s_nConvertedClock});
    return true;  // 20261128 ZJH 转好了（vecDrop 在锁放开以后析构）
}

// 20261119 ZJH 第一张图
bool firstImage(const ToolContext& ctx, HImage& hoOut, int& nWidth, int& nHeight, ToolResult& resultOut) {
    // 20261119 ZJH 没图
    if (ctx.images.isEmpty() || ctx.images.first().isNull()) {
        resultOut = ToolResult::failure(tool_status::s_nNoImage, QStringLiteral("没有图"));
        return false;
    }
    const Image& img = ctx.images.first().image;
    // 20261119 ZJH 格式不支持
    if (!toHImage(img, hoOut)) {
        resultOut = ToolResult::failure(tool_status::s_nBadImage, QStringLiteral("图的格式不支持"));
        return false;
    }
    nWidth = img.width();
    nHeight = img.height();
    return true;
}

// 20261119 ZJH 点是否在图里
bool insideImage(double dX, double dY, int nWidth, int nHeight, double dMargin) {
    return dX >= -0.5 + dMargin && dY >= -0.5 + dMargin && dX <= nWidth - 0.5 - dMargin &&
           dY <= nHeight - 0.5 - dMargin;
}

// 20261119 ZJH 一把卡尺量边
bool scanCaliper(const HImage& hoImage, int nWidth, int nHeight, double dCx, double dCy, double dAngleDeg,
                 double dHalfLen, double dHalfWidth, double dSigma, double dThreshold, CaliperScan& scanOut) {
    scanOut = {};
    const double dRad = dAngleDeg * std::numbers::pi / 180.0;
    const double dUx = std::cos(dRad);  // 20261119 ZJH 卡尺方向（y 向下时逆时针为正）
    const double dUy = -std::sin(dRad);
    const double dVx = std::sin(dRad);  // 20261119 ZJH 垂直方向
    const double dVy = std::cos(dRad);
    // 20261119 ZJH 四个角都要在图里，否则算框出图
    for (int i : {-1, 1}) {
        for (int k : {-1, 1}) {
            const double dX = dCx + i * dHalfLen * dUx + k * dHalfWidth * dVx;
            const double dY = dCy + i * dHalfLen * dUy + k * dHalfWidth * dVy;
            if (!insideImage(dX, dY, nWidth, nHeight)) {
                return false;
            }
        }
    }
    HMeasure hoMeasure;
    // 20261119 ZJH HALCON 的测量矩形：行列中心、方向（弧度）、半长、半宽；双线性插值
    hoMeasure.GenMeasureRectangle2(dCy, dCx, dRad, dHalfLen, dHalfWidth, nWidth, nHeight, "bilinear");
    const HTuple htProfile = hoMeasure.MeasureProjection(hoImage);  // 20261119 ZJH 投影灰度，从起点到终点
    for (Hlong i = 0; i < htProfile.Length(); ++i) {
        scanOut.listProfile.append(htProfile[i].D());
    }
    HTuple htRows, htCols, htAmp, htDist;
    hoMeasure.MeasurePos(hoImage, dSigma, dThreshold, "all", "all", &htRows, &htCols, &htAmp, &htDist);
    const double dStartX = dCx - dHalfLen * dUx;  // 20261119 ZJH 起点
    const double dStartY = dCy - dHalfLen * dUy;
    for (Hlong i = 0; i < htRows.Length(); ++i) {
        EdgePoint edge;
        edge.dX = htCols[i].D();
        edge.dY = htRows[i].D();
        edge.dAmp = htAmp[i].D();
        edge.dPos = (edge.dX - dStartX) * dUx + (edge.dY - dStartY) * dUy;  // 20261119 ZJH 投到卡尺方向上
        scanOut.listEdges.append(edge);
    }
    return true;
}

// 20261119 ZJH 极性过滤
bool polarityAccepts(const QString& strPolarity, double dAmp) {
    if (strPolarity == QStringLiteral("light")) {
        return dAmp > 0;
    }
    if (strPolarity == QStringLiteral("dark")) {
        return dAmp < 0;
    }
    return true;  // 20261119 ZJH any
}

// 20261119 ZJH 框所在坐标系的位姿
std::optional<Pose2D> framePose(const ToolContext& ctx, const ParamSet& params) {
    const FrameRef frame = FrameRef::fromParam(params.text(QStringLiteral("frame")));
    // 20261119 ZJH 跟随定位：执行器已保证这个定位工具这一件上找到了，ctx.pPose 就是它的位姿
    if (frame.nLocatorId > 0 && ctx.pPose) {
        return *ctx.pPose;
    }
    return std::nullopt;
}

// 20261119 ZJH 剩余时间
int remainingMs(const ToolContext& ctx) {
    return static_cast<int>(std::max<qint64>(1, std::min<qint64>(ctx.deadline.remainingMs(), 1000000)));
}

// 20261120 ZJH 选项参数的值得是认得的；不认识的返回一句原因（不认识的输入要明确报，不能悄悄当成别的）
QString badChoice(const ParamSet& params, const QList<ParamDecl>& listDecls) {
    for (const ParamDecl& decl : listDecls) {
        if (decl.eKind != ParamKind::Choice) {
            continue;
        }
        const QString strValue = params.text(decl.strKey, decl.def.toString());
        if (!decl.listOptions.contains(strValue)) {
            return QStringLiteral("「%1」的值“%2”不认识").arg(decl.strLabel, strValue);
        }
        // 20261120 ZJH 后面版本才做的选项
        if (decl.listOptionsLater.contains(strValue)) {
            const qsizetype nIndex = decl.listOptions.indexOf(strValue);
            return QStringLiteral("「%1」的“%2”这一版还没做")
                .arg(decl.strLabel, nIndex < decl.listOptionLabels.size() ? decl.listOptionLabels[nIndex] : strValue);
        }
    }
    return QString();
}

// 20261120 ZJH 平滑和卡尺半长的关系
QString badSigma(double dSigma, double dHalfLen) {
    if (dSigma > 0.5 * dHalfLen) {
        return QStringLiteral("平滑 %1 太大，不能超过卡尺半长（%2）的一半").arg(dSigma).arg(dHalfLen);
    }
    return QString();
}

}  // namespace gw
