// 20261119 ZJH HALCON 工具共用实现
#include "HalconSupport.h"

#include <cmath>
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

// 20261119 ZJH gw::Image -> HImage
bool toHImage(const Image& img, HImage& hoOut) {
    // 20261119 ZJH 空图
    if (img.isNull()) {
        return false;
    }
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
