// 20261126 ZJH 标定板上的点怎么找：实现
#include "gw/tools/BoardFinder.h"

#include <QDir>
#include <algorithm>
#include <cmath>
#include <vector>

#include "gw/core/ImageOrient.h"
#include "gw/core/Log.h"
#include "gw/tools/Builtin.h"

#ifdef GW_HAVE_HALCON
#include <halconcpp/HalconCpp.h>

#include "HalconSupport.h"
#endif

namespace gw {

#ifdef GW_HAVE_HALCON

namespace {

using namespace HalconCpp;

constexpr int s_nMaxPoints = 5000;  // 20261126 ZJH 找到的点比这还多：多半是噪声，不拿来排格子（排格子是平方量级的）

// 20261126 ZJH 棋盘格：鞍点（黑白格相接的角）亚像素位置。几档阈值各找一遍：低了纹理、噪声也出鞍点，高了对比弱的角找不到，
// 哪一档合适要排了格子才知道
void findChess(const HImage& hoImage, QList<QList<QPointF>>& listCandidatesOut) {
    for (const double dThreshold : {5.0, 10.0, 20.0, 40.0}) {
        HTuple htRow, htCol;
        hoImage.SaddlePointsSubPix("facet", 1.5, dThreshold, &htRow, &htCol);
        if (htRow.Length() < 1 || htRow.Length() > s_nMaxPoints) {
            continue;
        }
        QList<QPointF> listPxOut;
        // 20261126 ZJH 同一个角有时找出挨着的两三个点（边很锐、正着放时）：离得不到 3 个像素的并成一个，取平均
        const Hlong nFound = htRow.Length();
        std::vector<char> vecMerged(static_cast<size_t>(nFound), 0);
        for (Hlong i = 0; i < nFound; ++i) {
            if (vecMerged[static_cast<size_t>(i)]) {
                continue;
            }
            double dSumX = htCol[i].D(), dSumY = htRow[i].D();
            int nSame = 1;
            for (Hlong k = i + 1; k < nFound; ++k) {
                if (!vecMerged[static_cast<size_t>(k)] && std::abs(htCol[k].D() - htCol[i].D()) < 3.0 &&
                    std::abs(htRow[k].D() - htRow[i].D()) < 3.0) {
                    dSumX += htCol[k].D();
                    dSumY += htRow[k].D();
                    ++nSame;
                    vecMerged[static_cast<size_t>(k)] = 1;
                }
            }
            listPxOut.append(QPointF(dSumX / nSame, dSumY / nSame));
        }
        // 20261126 ZJH 和上一档找出来的一样多：多半就是同一组点，不重复给
        if (listCandidatesOut.isEmpty() || listCandidatesOut.last().size() != listPxOut.size()) {
            listCandidatesOut.append(listPxOut);
        }
    }
}

// 20261126 ZJH 圆点：一种极性（暗点或亮点）下圆的、大小差不多的斑点的中心
QList<QPointF> findDotsOf(const HImage& hoImage, const char* pLightDark) {
    QList<QPointF> listPx;
    HTuple htUsed;
    const HRegion hoRegion = hoImage.BinaryThreshold("max_separability", pLightDark, &htUsed);
    HRegion hoBlobs = hoRegion.Connection();
    // 20261126 ZJH 够圆、不太小的才是圆点（圆度 0.8：方块约 0.64，棋盘格的黑格糊一点也到不了，不会被当成圆点）
    hoBlobs = hoBlobs.SelectShape(HTuple("circularity").Append("area"), "and", HTuple(0.8).Append(12.0),
                                  HTuple(1.0).Append(1.0e8));
    const Hlong nCount = hoBlobs.CountObj();
    if (nCount < 1 || nCount > s_nMaxPoints) {
        return listPx;
    }
    HTuple htRow, htCol;
    const HTuple htArea = hoBlobs.AreaCenter(&htRow, &htCol);
    // 20261126 ZJH 大小和中间那个差得多的（板外的杂物、反光）不要：面积在中位数的 0.4 ~ 2.5 倍之间
    std::vector<double> vecArea;
    vecArea.reserve(static_cast<size_t>(nCount));
    for (Hlong i = 0; i < htArea.Length(); ++i) {
        vecArea.push_back(htArea[i].D());
    }
    std::vector<double> vecSorted = vecArea;
    std::nth_element(vecSorted.begin(), vecSorted.begin() + vecSorted.size() / 2, vecSorted.end());
    const double dMedian = vecSorted[vecSorted.size() / 2];
    for (Hlong i = 0; i < htArea.Length(); ++i) {
        if (vecArea[static_cast<size_t>(i)] >= 0.4 * dMedian && vecArea[static_cast<size_t>(i)] <= 2.5 * dMedian) {
            listPx.append(QPointF(htCol[i].D(), htRow[i].D()));
        }
    }
    return listPx;
}

}  // namespace

bool findBoardCandidates(const Image& image, const QString& strKind, QList<QList<QPointF>>& listCandidatesOut,
                         QString& strErr) {
    listCandidatesOut.clear();
    if (strKind != QStringLiteral("chess") && strKind != QStringLiteral("dots")) {
        strErr = QStringLiteral("标定板的种类“%1”不认识（只认棋盘格、圆点）").arg(strKind);
        return false;
    }
    // 20261126 ZJH HALCON 自检没过（没装、没许可）：不碰它
    QString strWhy;
    if (!halconRuntimeOk(strWhy)) {
        strErr = QStringLiteral("HALCON 用不了（%1），做不了标定板标定").arg(strWhy);
        return false;
    }
    try {
        HImage hoImage;
        if (!toHImage(image, hoImage)) {
            strErr = QStringLiteral("没有图：先〔抓一帧〕拍到标定板");
            return false;
        }
        if (strKind == QStringLiteral("chess")) {
            findChess(hoImage, listCandidatesOut);
        } else {
            // 20261126 ZJH 白底黑点、黑底白点都认：两种都找，哪种对排了格子才知道
            for (const char* pLightDark : {"dark", "light"}) {
                const QList<QPointF> listPx = findDotsOf(hoImage, pLightDark);
                if (!listPx.isEmpty()) {
                    listCandidatesOut.append(listPx);
                }
            }
        }
    } catch (const HException& ex) {
        // 20261126 ZJH HALCON 报错：原文进日志，给人一句中文
        qCWarning(lcCore).noquote() << "找标定板的点时 HALCON 报错：" << ex.ProcName().TextA()
                                    << QString::fromWCharArray(ex.ErrorMessage().TextW());
        strErr =
            QStringLiteral("找标定板的点时出错（%1），细节在日志里").arg(QString::fromLatin1(ex.ProcName().TextA()));
        listCandidatesOut.clear();
        return false;
    }
    if (listCandidatesOut.isEmpty()) {
        strErr = strKind == QStringLiteral("chess")
                     ? QStringLiteral("图里没找到棋盘格的角点：看看板在不在视野里、清不清楚、亮度够不够")
                     : QStringLiteral("图里没找到圆点：看看板在不在视野里、清不清楚，圆点和底色对比够不够");
        return false;
    }
    return true;
}

namespace {

// 20261126 ZJH HALCON 安装目录下的 calib 目录（标定板描述文件都在这）；问不到返回空
QString halconCalibDir() {
    try {
        HTuple htDir;
        GetSystem("halcon_dir", &htDir);
        return htDir.Length() > 0
                   ? QDir(QString::fromWCharArray(htDir[0].S().TextW())).filePath(QStringLiteral("calib"))
                   : QString();
    } catch (const HException&) {
        return {};
    }
}

}  // namespace

QStringList halconPlateFiles() {
    QString strWhy;
    if (!halconRuntimeOk(strWhy)) {
        return {};
    }
    const QString strDir = halconCalibDir();
    return strDir.isEmpty()
               ? QStringList()
               : QDir(strDir).entryList({QStringLiteral("*.cpd"), QStringLiteral("*.descr")}, QDir::Files, QDir::Name);
}

bool findHalconPlate(const Image& image, const QString& strPlateFile, QList<boardcalib::GridPoint>& listOut,
                     QString& strErr) {
    listOut.clear();
    QString strWhy;
    if (!halconRuntimeOk(strWhy)) {
        strErr = QStringLiteral("HALCON 用不了（%1），做不了标定板标定").arg(strWhy);
        return false;
    }
    // 20261126 ZJH 只认 calib 目录下的描述文件（不收任意路径）
    if (strPlateFile.isEmpty() || !halconPlateFiles().contains(strPlateFile)) {
        strErr = strPlateFile.isEmpty()
                     ? QStringLiteral("还没选标定板的描述文件")
                     : QStringLiteral("标定板的描述文件 %1 不在 HALCON 的 calib 目录里").arg(strPlateFile);
        return false;
    }
    const QString strPath = QDir(halconCalibDir()).filePath(strPlateFile);
    HTuple htCalib;  // 20261126 ZJH 标定数据句柄（用完要清）
    bool bCreated = false;
    try {
        HImage hoImage;
        if (!toHImage(image, hoImage)) {
            strErr = QStringLiteral("没有图：先〔抓一帧〕拍到标定板");
            return false;
        }
        CreateCalibData("calibration_object", 1, 1, &htCalib);
        bCreated = true;
        // 20261126 ZJH 相机参数的起始值：只是让 HALCON 认板用的（认点不靠它准不准），焦距 25 mm、像元 5 微米、主点在图中间。
        // 我们只取认出来的点在图里的位置，像素当量自己拟合，不用 HALCON 算出来的相机参数
        HTuple htCam;
        htCam.Append("area_scan_division");
        htCam.Append(0.025);
        htCam.Append(0.0);
        htCam.Append(5.0e-6);
        htCam.Append(5.0e-6);
        htCam.Append(image.width() / 2.0);
        htCam.Append(image.height() / 2.0);
        htCam.Append(static_cast<Hlong>(image.width()));
        htCam.Append(static_cast<Hlong>(image.height()));
        SetCalibDataCamParam(htCalib, 0, HTuple(), htCam);
        // 20261128 ZJH HALCON C++ 接口的字符串是 UTF-8，不是本机代码页：路径按宽字符转（发布文件夹叫“观微_…”，
        // 没装 HALCON 的现场机器上 HALCON 目录就在它下面，路径里有中文；按本机代码页转就找不到描述文件）
        SetCalibDataCalibObject(htCalib, 0, HTuple(HString(reinterpret_cast<const wchar_t*>(strPath.utf16()))));
        // 20261126 ZJH 板上每个点的位置（米）
        HTuple htX, htY;
        GetCalibData(htCalib, "calib_obj", 0, "x", &htX);
        GetCalibData(htCalib, "calib_obj", 0, "y", &htY);
        try {
            FindCalibObject(hoImage, htCalib, 0, 0, 0, HTuple(), HTuple());
        } catch (const HException& ex) {
            // 20261126 ZJH 没找到板：HALCON 是抛异常告诉的，不算出错
            qCInfo(lcCore).noquote() << "没找到 HALCON 标定板：" << QString::fromWCharArray(ex.ErrorMessage().TextW());
            ClearCalibData(htCalib);
            strErr = QStringLiteral(
                         "图里没找到标定板 %1：看看板在不在视野里、清不清楚、亮度够不够，"
                         "定位图案（六角板中间那几个带黑点的圆 / 方阵板的外框和三角）有没有拍到；"
                         "描述文件要和手上的板是同一种")
                         .arg(strPlateFile);
            return false;
        }
        HTuple htRow, htCol, htIndex, htPose;
        GetCalibDataObservPoints(htCalib, 0, 0, 0, &htRow, &htCol, &htIndex, &htPose);
        ClearCalibData(htCalib);
        bCreated = false;
        for (Hlong i = 0; i < htIndex.Length(); ++i) {
            const Hlong nMark = htIndex[i].L();
            if (nMark < 0 || nMark >= htX.Length() || nMark >= htY.Length()) {
                continue;
            }
            boardcalib::GridPoint point;
            point.ptPx = QPointF(htCol[i].D(), htRow[i].D());
            point.ptMm = QPointF(htX[nMark].D() * 1000.0, htY[nMark].D() * 1000.0);
            point.nIndex = static_cast<int>(nMark);
            listOut.append(point);
        }
    } catch (const HException& ex) {
        qCWarning(lcCore).noquote() << "找 HALCON 标定板时 HALCON 报错：" << ex.ProcName().TextA()
                                    << QString::fromWCharArray(ex.ErrorMessage().TextW());
        if (bCreated) {
            try {
                ClearCalibData(htCalib);
            } catch (const HException&) {
                // 20261126 ZJH 清不掉就算了，已经在报错的路上
            }
        }
        strErr = QStringLiteral("找标定板时出错（%1），细节在日志里").arg(QString::fromLatin1(ex.ProcName().TextA()));
        listOut.clear();
        return false;
    }
    if (listOut.isEmpty()) {
        strErr = QStringLiteral("图里没认出标定板 %1 上的点").arg(strPlateFile);
        return false;
    }
    return true;
}

#else

QStringList halconPlateFiles() {
    return {};
}

bool findHalconPlate(const Image&, const QString&, QList<boardcalib::GridPoint>& listOut, QString& strErr) {
    listOut.clear();
    strErr = QStringLiteral("这台电脑没有 HALCON，做不了标定板标定");
    return false;
}

bool findBoardCandidates(const Image&, const QString&, QList<QList<QPointF>>& listCandidatesOut, QString& strErr) {
    listCandidatesOut.clear();
    strErr = QStringLiteral("这台电脑没有 HALCON，做不了标定板标定");
    return false;
}

#endif

bool solveCameraMap(const Image& imageSelf, const Image& imageFrom, const QString& strPlateFile, double dMaxResPx,
                    CameraMap& mapOut, QList<QPointF>* pSelfPoints, QList<QPointF>* pFromPoints, QString& strErr) {
    if (imageSelf.isNull() || imageFrom.isNull()) {
        strErr = QStringLiteral("两台相机都要有图");
        return false;
    }
    // 20261202 ZJH 一张图按原样、左右镜像各找一遍标定板；镜像着找到的点换回原图的位置
    struct Found {
        QList<boardcalib::GridPoint> listPoints;
        QString strWhy;
    };
    const auto findBoth = [&](const Image& image, Found arrOut[2]) {
        for (int k = 0; k < 2; ++k) {
            const ImageOrient eOrient = k == 0 ? ImageOrient::None : ImageOrient::LeftRight;
            if (!findHalconPlate(orient::apply(image, eOrient), strPlateFile, arrOut[k].listPoints, arrOut[k].strWhy)) {
                arrOut[k].listPoints.clear();
                continue;
            }
            for (boardcalib::GridPoint& point : arrOut[k].listPoints) {
                point.ptPx = orient::mapPoint(point.ptPx, eOrient, image.width(), image.height());
            }
        }
    };
    // 20261202 ZJH 一张图上两种找法都没找到就不再找另一张（板选错了时找一遍要好几秒，少等一半）
    Found arrSelf[2], arrFrom[2];
    findBoth(imageFrom, arrFrom);
    if (arrFrom[0].listPoints.isEmpty() && arrFrom[1].listPoints.isEmpty()) {
        strErr = QStringLiteral("来源相机的图上没找到标定板：%1").arg(arrFrom[0].strWhy);
        return false;
    }
    findBoth(imageSelf, arrSelf);
    if (arrSelf[0].listPoints.isEmpty() && arrSelf[1].listPoints.isEmpty()) {
        strErr = QStringLiteral("这台相机的图上没找到标定板：%1").arg(arrSelf[0].strWhy);
        return false;
    }
    // 20261202 ZJH 评审改：有的板（带框的方阵圆点板 caltab_*.descr，沿过角上三角的对角线对称）镜像着在 HALCON 眼里就是
    // 转了 90° 的正常板，原样、镜像两种找法都找得到，只是点的编号对调——两种配法残差一样小，挑哪种等于掷硬币，
    // 挑错了整份映射是错的还不报（硬规则 8）。同一张图两种找法都找到就不认，让人换六角圆点板
    for (const Found* pFound : {arrSelf, arrFrom}) {
        if (!pFound[0].listPoints.isEmpty() && !pFound[1].listPoints.isEmpty()) {
            strErr = QStringLiteral(
                         "%1的图上这块标定板正着、镜像着都认得出，分不出它是不是从背面看的：相机映射要用带定位图案的"
                         "六角圆点板（calplate_*.cpd），方阵板（caltab_*.descr）不行")
                         .arg(pFound == arrSelf ? QStringLiteral("这台相机") : QStringLiteral("来源相机"));
            return false;
        }
    }
    bool bAny = false;  // 20261202 ZJH 有一种组合算出来了
    CameraMap mapBest;
    int nBestSelf = 0, nBestFrom = 0;
    QString strFirstWhy;  // 20261202 ZJH 都不行时说最先碰到的原因
    for (int i = 0; i < 2; ++i) {
        for (int k = 0; k < 2; ++k) {
            if (arrSelf[i].listPoints.isEmpty() || arrFrom[k].listPoints.isEmpty()) {
                continue;
            }
            CameraMap mapTry;
            QString strWhy;
            if (!boardcalib::fitCameraMap(arrSelf[i].listPoints, arrFrom[k].listPoints, dMaxResPx, mapTry, strWhy)) {
                if (strFirstWhy.isEmpty()) {
                    strFirstWhy = strWhy;
                }
                continue;
            }
            if (!bAny || mapTry.dRmsPx < mapBest.dRmsPx) {
                bAny = true;
                mapBest = mapTry;
                nBestSelf = i;
                nBestFrom = k;
            }
        }
    }
    if (!bAny) {
        strErr = strFirstWhy;
        return false;
    }
    const CameraMap mapKeep = mapOut;  // 20261202 ZJH 调用的人填好的那几项留着
    mapOut = mapBest;
    mapOut.nFromCameraId = mapKeep.nFromCameraId;
    mapOut.strTime = mapKeep.strTime;
    mapOut.nImageWidth = imageSelf.width();
    mapOut.nImageHeight = imageSelf.height();
    mapOut.nFromWidth = imageFrom.width();
    mapOut.nFromHeight = imageFrom.height();
    mapOut.strPlate = strPlateFile;
    // 20261202 ZJH 画给人看的点
    const auto collect = [](const QList<boardcalib::GridPoint>& listPoints, QList<QPointF>* pOut) {
        if (pOut) {
            pOut->clear();
            for (const boardcalib::GridPoint& point : listPoints) {
                pOut->append(point.ptPx);
            }
        }
    };
    collect(arrSelf[nBestSelf].listPoints, pSelfPoints);
    collect(arrFrom[nBestFrom].listPoints, pFromPoints);
    return true;
}

}  // namespace gw
