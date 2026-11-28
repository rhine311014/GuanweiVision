// 20261128 ZJH 镜头畸变：实现（docs/20 第 4 节）。全用 HALCON 现成的算子：
//   标定 create_calib_data → set_calib_data_cam_param（area_scan_division 起始值）→ set_calib_data_calib_object
//        → 每张图 find_calib_object → calibrate_cameras → get_calib_data('camera', 0, 'params')；
//   去畸变 change_radial_distortion_cam_par('adaptive', 畸变 0) → gen_radial_distortion_map('bilinear')，
//        每张图每个通道 map_image。
#include "gw/tools/LensCalib.h"

#include <QDateTime>
#include <QDir>
#include <cmath>
#include <cstring>
#include <vector>

#include "gw/core/Log.h"
#include "gw/tools/BoardFinder.h"
#include "gw/tools/Builtin.h"

#ifdef GW_HAVE_HALCON
#include <halconcpp/HalconCpp.h>

#include "HalconSupport.h"
#endif

namespace gw::lens {

#ifdef GW_HAVE_HALCON

using namespace HalconCpp;

namespace {

// 20261128 ZJH HALCON 的 calib 目录（标定板描述文件在这里）
QString calibDir() {
    HTuple htDir;
    GetSystem("halcon_dir", &htDir);
    return htDir.Length() > 0 ? QDir(QString::fromWCharArray(htDir[0].S().TextW())).filePath(QStringLiteral("calib"))
                              : QString();
}

// 20261128 ZJH 一个通道（连续的 w × h 个像素）去畸变，结果写进 pOut（同样大小、同样类型）
void mapPlane(const HImage& hoMap, const char* pszType, int nWidth, int nHeight, int nBytes, const uchar* pIn,
              uchar* pOut) {
    HImage hoPlane;
    hoPlane.GenImage1(pszType, nWidth, nHeight, const_cast<uchar*>(pIn));
    HImage hoMapped;
    MapImage(hoPlane, hoMap, &hoMapped);
    Hlong nW = 0, nH = 0;
    HString strType;
    const uchar* pData = static_cast<const uchar*>(hoMapped.GetImagePointer1(&strType, &nW, &nH));
    std::memcpy(pOut, pData, static_cast<size_t>(nWidth) * nHeight * nBytes);
}

QString halconWhy(const HException& ex) {
    return QStringLiteral("%1：%2").arg(QString::fromLatin1(ex.ProcName().TextA()),
                                        QString::fromWCharArray(ex.ErrorMessage().TextW()));
}

}  // namespace

bool calibrate(const QList<Image>& listImages, const QString& strPlateFile, double dFocusMm, double dPixelUm,
               LensCalib& lensOut, QList<int>& listSkipped, QString& strErr) {
    listSkipped.clear();
    QString strWhy;
    if (!halconRuntimeOk(strWhy)) {
        strErr = QStringLiteral("HALCON 用不了（%1），标不了镜头畸变").arg(strWhy);
        return false;
    }
    if (strPlateFile.isEmpty() || !halconPlateFiles().contains(strPlateFile)) {
        strErr = strPlateFile.isEmpty()
                     ? QStringLiteral("还没选标定板的描述文件")
                     : QStringLiteral("标定板的描述文件 %1 不在 HALCON 的 calib 目录里").arg(strPlateFile);
        return false;
    }
    if (!std::isfinite(dFocusMm) || !std::isfinite(dPixelUm) || dFocusMm <= 0 || dPixelUm <= 0) {
        strErr = QStringLiteral("镜头焦距、像元尺寸要大于 0（看镜头、相机的说明书）");
        return false;
    }
    if (listImages.size() < s_nMinImages) {
        strErr = QStringLiteral("标定板的图至少 %1 张（换位置、倾斜着拍），现在 %2 张")
                     .arg(s_nMinImages)
                     .arg(listImages.size());
        return false;
    }
    const int nWidth = listImages.first().width();
    const int nHeight = listImages.first().height();
    for (const Image& image : listImages) {
        if (image.isNull() || image.width() != nWidth || image.height() != nHeight) {
            strErr = QStringLiteral("标定板的图大小不一样（要同一台相机、同样的设置拍的），清掉重拍");
            return false;
        }
    }
    HTuple htCalib;
    bool bCreated = false;
    try {
        CreateCalibData("calibration_object", 1, 1, &htCalib);
        bCreated = true;
        // 20261128 ZJH 起始值：除法模型，畸变 0，主点在图中间
        HTuple htCam;
        htCam.Append("area_scan_division");
        htCam.Append(dFocusMm / 1000.0);
        htCam.Append(0.0);
        htCam.Append(dPixelUm * 1.0e-6);
        htCam.Append(dPixelUm * 1.0e-6);
        htCam.Append(nWidth / 2.0);
        htCam.Append(nHeight / 2.0);
        htCam.Append(static_cast<Hlong>(nWidth));
        htCam.Append(static_cast<Hlong>(nHeight));
        SetCalibDataCamParam(htCalib, 0, HTuple(), htCam);
        const QString strPath = QDir(calibDir()).filePath(strPlateFile);
        // 20261128 ZJH HALCON C++ 接口的字符串是 UTF-8，不是本机代码页：路径按宽字符转（发布文件夹叫“观微_…”，
        // 没装 HALCON 的现场机器上 HALCON 目录就在它下面，路径里有中文；按本机代码页转就找不到描述文件）
        SetCalibDataCalibObject(htCalib, 0, HTuple(HString(reinterpret_cast<const wchar_t*>(strPath.utf16()))));
        Hlong nPose = 0;  // 20261128 ZJH 认出板的张数（标定板位姿号从 0 连续）
        for (int i = 0; i < listImages.size(); ++i) {
            HImage hoImage;
            if (!toHImage(listImages[i], hoImage)) {
                listSkipped.append(i + 1);
                continue;
            }
            try {
                FindCalibObject(hoImage, htCalib, 0, 0, nPose, HTuple(), HTuple());
                ++nPose;
            } catch (const HException& ex) {
                // 20261128 ZJH 这张没认出板：不用它，说给人听
                qCInfo(lcCore).noquote() << "镜头畸变标定：第" << i + 1 << "张没认出标定板：" << halconWhy(ex);
                listSkipped.append(i + 1);
            }
        }
        if (nPose < s_nMinImages) {
            ClearCalibData(htCalib);
            strErr = QStringLiteral(
                         "认出标定板的图只有 %1 张，至少要 %2 张：板要整块在视野里、清楚、定位图案拍全，"
                         "描述文件要和手上的板对应")
                         .arg(nPose)
                         .arg(s_nMinImages);
            return false;
        }
        HTuple htError;
        CalibrateCameras(htCalib, &htError);
        HTuple htParam;
        GetCalibData(htCalib, "camera", 0, "params", &htParam);
        HTuple htType;
        GetCalibData(htCalib, "camera", 0, "type", &htType);
        ClearCalibData(htCalib);
        bCreated = false;
        // 20261128 ZJH 参数里可能带着类型名打头（看 HALCON 版本）：去掉，只留数
        HTuple htIsString;
        Hlong nFirst = 0;
        if (htParam.Length() > 0) {
            TupleIsString(htParam.TupleSelect(0), &htIsString);
            if (htIsString.Length() > 0 && htIsString[0].L() != 0) {
                nFirst = 1;
            }
        }
        LensCalib lens;
        lens.dFocusMm = dFocusMm;
        lens.dPixelUm = dPixelUm;
        lens.strPlate = strPlateFile;
        lens.strCamType = htType.Length() > 0 ? QString::fromLatin1(htType[0].S().TextA()) : QString();
        for (Hlong k = nFirst; k < htParam.Length(); ++k) {
            lens.listCamParam.append(htParam[k].D());
        }
        lens.nImageWidth = nWidth;
        lens.nImageHeight = nHeight;
        lens.nImages = static_cast<int>(nPose);
        lens.dErrorPx = htError.Length() > 0 ? htError[0].D() : 0.0;
        lens.strTime = QDateTime::currentDateTime().toString(Qt::ISODate);
        if (!lens.isValid()) {
            strErr = QStringLiteral("镜头畸变标定出来的相机参数不全，没法用");
            return false;
        }
        lensOut = lens;
    } catch (const HException& ex) {
        qCWarning(lcCore).noquote() << "镜头畸变标定时 HALCON 报错：" << halconWhy(ex);
        if (bCreated) {
            try {
                ClearCalibData(htCalib);
            } catch (const HException&) {
                // 20261128 ZJH 清不掉就算了，已经在报错的路上
            }
        }
        strErr = QStringLiteral("镜头畸变标定没算出来（%1）：多拍几张、板倾斜着拍，焦距、像元尺寸填对")
                     .arg(QString::fromLatin1(ex.ProcName().TextA()));
        return false;
    }
    return true;
}

struct Undistorter::Impl {
    HImage hoMap;  // 20261128 ZJH 映射（只读，几个线程一起用）
    int nWidth = 0;
    int nHeight = 0;
    bool bReady = false;
};

Undistorter::Undistorter() : m_pImpl(std::make_unique<Impl>()) {}
Undistorter::~Undistorter() = default;

bool Undistorter::prepare(const LensCalib& lens, QString& strErr) {
    m_pImpl->bReady = false;
    QString strWhy;
    if (!lens.isValid()) {
        strErr = QStringLiteral("还没标镜头畸变");
        return false;
    }
    if (!halconRuntimeOk(strWhy)) {
        strErr = QStringLiteral("HALCON 用不了（%1），去不了畸变").arg(strWhy);
        return false;
    }
    try {
        HTuple htCam(lens.strCamType.toLatin1().constData());
        // 20261128 ZJH 最后两个是图宽、图高（整数）
        for (qsizetype k = 0; k < lens.listCamParam.size(); ++k) {
            if (k >= lens.listCamParam.size() - 2) {
                htCam.Append(static_cast<Hlong>(std::lround(lens.listCamParam[k])));
            } else {
                htCam.Append(lens.listCamParam[k]);
            }
        }
        // 20261128 ZJH 去掉畸变以后的相机：adaptive = 焦距调一调，让去完畸变的图还是铺满整幅（不留黑边、不丢太多）
        HTuple htCamOut;
        const bool bPolynomial = lens.strCamType.contains(QStringLiteral("polynomial"));
        HTuple htCoeffs = bPolynomial ? HTuple(0.0).Append(0.0).Append(0.0).Append(0.0).Append(0.0) : HTuple(0.0);
        ChangeRadialDistortionCamPar("adaptive", htCam, htCoeffs, &htCamOut);
        GenRadialDistortionMap(&m_pImpl->hoMap, htCam, htCamOut, "bilinear");
    } catch (const HException& ex) {
        qCWarning(lcCore).noquote() << "生成去畸变映射时 HALCON 报错：" << halconWhy(ex);
        strErr = QStringLiteral("去畸变的映射生成不了（%1），重新标一次镜头畸变")
                     .arg(QString::fromLatin1(ex.ProcName().TextA()));
        return false;
    }
    m_pImpl->nWidth = lens.nImageWidth;
    m_pImpl->nHeight = lens.nImageHeight;
    m_pImpl->bReady = true;
    return true;
}

bool Undistorter::apply(const Image& imageIn, Image& imageOut, QString& strErr) const {
    if (!m_pImpl->bReady) {
        strErr = QStringLiteral("去畸变没准备好");
        return false;
    }
    const int nWidth = imageIn.width();
    const int nHeight = imageIn.height();
    if (imageIn.isNull() || nWidth != m_pImpl->nWidth || nHeight != m_pImpl->nHeight) {
        strErr = QStringLiteral("图的大小（%1 × %2）和标镜头畸变时（%3 × %4）不一样，要重新标")
                     .arg(nWidth)
                     .arg(nHeight)
                     .arg(m_pImpl->nWidth)
                     .arg(m_pImpl->nHeight);
        return false;
    }
    const PixelFormat eFormat = imageIn.format();
    const char* pszType = nullptr;  // 20261128 ZJH HALCON 的像素类型
    int nBytes = 1;                 // 20261128 ZJH 一个通道每像素几个字节
    int nChannels = 1;
    switch (eFormat) {
        case PixelFormat::Mono8:
            pszType = "byte";
            break;
        case PixelFormat::Mono16:
            pszType = "uint2";
            nBytes = 2;
            break;
        case PixelFormat::Float32:
            pszType = "real";
            nBytes = 4;
            break;
        case PixelFormat::Rgb8:
        case PixelFormat::Rgb8Planar:
            pszType = "byte";
            nChannels = 3;
            break;
    }
    if (!pszType) {
        strErr = QStringLiteral("这种图（像素格式）去不了畸变");
        return false;
    }
    const size_t nPlaneBytes = static_cast<size_t>(nWidth) * nHeight * nBytes;
    // 20261128 ZJH 每个通道拼成连续的一块（交错的 RGB 拆开）
    std::vector<std::vector<uchar>> vecIn(static_cast<size_t>(nChannels), std::vector<uchar>(nPlaneBytes));
    std::vector<std::vector<uchar>> vecOut(static_cast<size_t>(nChannels), std::vector<uchar>(nPlaneBytes));
    for (int nRow = 0; nRow < nHeight; ++nRow) {
        if (eFormat == PixelFormat::Rgb8) {
            const uchar* pLine = imageIn.constScanLine(nRow);
            for (int x = 0; x < nWidth; ++x) {
                for (int c = 0; c < 3; ++c) {
                    vecIn[static_cast<size_t>(c)][static_cast<size_t>(nRow) * nWidth + x] = pLine[x * 3 + c];
                }
            }
        } else {
            for (int c = 0; c < nChannels; ++c) {
                std::memcpy(vecIn[static_cast<size_t>(c)].data() + static_cast<size_t>(nRow) * nWidth * nBytes,
                            imageIn.constScanLine(nRow, c), static_cast<size_t>(nWidth) * nBytes);
            }
        }
    }
    try {
        for (int c = 0; c < nChannels; ++c) {
            mapPlane(m_pImpl->hoMap, pszType, nWidth, nHeight, nBytes, vecIn[static_cast<size_t>(c)].data(),
                     vecOut[static_cast<size_t>(c)].data());
        }
    } catch (const HException& ex) {
        qCWarning(lcCore).noquote() << "去畸变时 HALCON 报错：" << halconWhy(ex);
        strErr = QStringLiteral("去畸变没做成（%1）").arg(QString::fromLatin1(ex.ProcName().TextA()));
        return false;
    }
    imageOut = Image::create(nWidth, nHeight, eFormat, [&](int nPlane, uchar* pPixels, qsizetype nStride) {
        for (int nRow = 0; nRow < nHeight; ++nRow) {
            uchar* pLine = pPixels + nRow * nStride;
            if (eFormat == PixelFormat::Rgb8) {
                for (int x = 0; x < nWidth; ++x) {
                    for (int c = 0; c < 3; ++c) {
                        pLine[x * 3 + c] = vecOut[static_cast<size_t>(c)][static_cast<size_t>(nRow) * nWidth + x];
                    }
                }
            } else {
                std::memcpy(pLine,
                            vecOut[static_cast<size_t>(nPlane)].data() + static_cast<size_t>(nRow) * nWidth * nBytes,
                            static_cast<size_t>(nWidth) * nBytes);
            }
        }
    });
    if (imageOut.isNull()) {
        strErr = QStringLiteral("去畸变后的图分配不出来（内存不够）");
        return false;
    }
    return true;
}

#else

bool calibrate(const QList<Image>&, const QString&, double, double, LensCalib&, QList<int>& listSkipped,
               QString& strErr) {
    listSkipped.clear();
    strErr = QStringLiteral("这台电脑没有 HALCON，标不了镜头畸变");
    return false;
}

struct Undistorter::Impl {};

Undistorter::Undistorter() : m_pImpl(std::make_unique<Impl>()) {}
Undistorter::~Undistorter() = default;

bool Undistorter::prepare(const LensCalib&, QString& strErr) {
    strErr = QStringLiteral("这台电脑没有 HALCON，去不了畸变");
    return false;
}

bool Undistorter::apply(const Image&, Image&, QString& strErr) const {
    strErr = QStringLiteral("这台电脑没有 HALCON，去不了畸变");
    return false;
}

#endif

}  // namespace gw::lens
