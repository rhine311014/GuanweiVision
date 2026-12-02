// 20261126 ZJH 标定板上的点怎么找：实现
#include "gw/tools/BoardFinder.h"

#include <QDir>
#include <QHash>
#include <algorithm>
#include <climits>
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

namespace {

// 20261202 ZJH 棋盘格 / 圆点片：一张图上找点、排成格子，核对整块片都在视野里。
// listOut 的 nCol / nRow 从 0 起（列沿图像 X、行沿图像 Y），nColsOut / nRowsOut 是排出来几列几行
bool mapGridOf(const Image& image, const QString& strKind, const QString& strWho, QList<boardcalib::GridPoint>& listOut,
               int& nColsOut, int& nRowsOut, QString& strErr) {
    QList<QList<QPointF>> listCandidates;
    QString strWhy;
    BoardCalib calibIgnored;  // 20261202 ZJH 只要排好的格子，不要它算的毫米（间距随便给一个）
    if (!findBoardCandidates(image, strKind, listCandidates, strWhy) ||
        !boardcalib::solveBoard(listCandidates, 1.0, strKind, QStringLiteral("map"), calibIgnored, listOut, strWhy)) {
        strErr =
            QStringLiteral("%1的图上没认出%2：%3")
                .arg(strWho, strKind == QStringLiteral("chess") ? QStringLiteral("棋盘格") : QStringLiteral("圆点片"),
                     strWhy);
        return false;
    }
    int nMinCol = INT_MAX, nMinRow = INT_MAX, nMaxCol = INT_MIN, nMaxRow = INT_MIN;
    for (const boardcalib::GridPoint& point : std::as_const(listOut)) {
        nMinCol = std::min(nMinCol, point.nCol);
        nMaxCol = std::max(nMaxCol, point.nCol);
        nMinRow = std::min(nMinRow, point.nRow);
        nMaxRow = std::max(nMaxRow, point.nRow);
    }
    for (boardcalib::GridPoint& point : listOut) {
        point.nCol -= nMinCol;
        point.nRow -= nMinRow;
    }
    nColsOut = nMaxCol - nMinCol + 1;
    nRowsOut = nMaxRow - nMinRow + 1;
    // 20261202 ZJH 格子里有点没认出来（脏了、反光）：行列还对得上，但缺的点多了说明这张图不可靠
    if (listOut.size() != static_cast<qsizetype>(nColsOut) * nRowsOut) {
        strErr = QStringLiteral("%1的图上片上的点没认全（%2 列 × %3 行该有 %4 个，认出 %5 个）：擦干净、调好光再拍")
                     .arg(strWho)
                     .arg(nColsOut)
                     .arg(nRowsOut)
                     .arg(nColsOut * nRowsOut)
                     .arg(listOut.size());
        return false;
    }
    // 20261202 ZJH 一格在图里多大：横着相邻两点的距离取中间那个
    QHash<quint64, QPointF> mapAt;
    for (const boardcalib::GridPoint& point : std::as_const(listOut)) {
        mapAt.insert((static_cast<quint64>(point.nCol) << 32) | static_cast<quint32>(point.nRow), point.ptPx);
    }
    QList<double> listSteps;
    for (const boardcalib::GridPoint& point : std::as_const(listOut)) {
        const auto itNext =
            mapAt.constFind((static_cast<quint64>(point.nCol + 1) << 32) | static_cast<quint32>(point.nRow));
        if (itNext != mapAt.cend()) {
            listSteps.append(std::hypot(itNext->x() - point.ptPx.x(), itNext->y() - point.ptPx.y()));
        }
    }
    if (listSteps.isEmpty()) {
        strErr = QStringLiteral("%1的图上片只排出一列，算不了").arg(strWho);
        return false;
    }
    std::sort(listSteps.begin(), listSteps.end());
    const double dPitchPx = listSteps[listSteps.size() / 2];
    // 20261202 ZJH 整块片都在视野里才配得上：最外圈的点离图的四条边都要有一格多。不然视野外面可能还有一列（一行）没拍到，
    // 两台相机各缺一边时列数照样相等、可差着一格——残差看不出来（硬规则 8，不猜）
    double dLeft = 1e18, dTop = 1e18, dRight = 1e18, dBottom = 1e18;
    for (const boardcalib::GridPoint& point : std::as_const(listOut)) {
        dLeft = std::min(dLeft, point.ptPx.x());
        dTop = std::min(dTop, point.ptPx.y());
        dRight = std::min(dRight, image.width() - 1 - point.ptPx.x());
        dBottom = std::min(dBottom, image.height() - 1 - point.ptPx.y());
    }
    // 20261202 ZJH 一格半：外面要是还有一列，它该整个在图里、该被找到（评审改：原来 1.2 格，点大的片、
    // 图边发暗时贴边的那一列可能认不出来，余量放宽）
    const double dNeed = 1.5 * dPitchPx;
    const std::pair<double, const char16_t*> arrSides[] = {
        {dLeft, u"左"}, {dTop, u"上"}, {dRight, u"右"}, {dBottom, u"下"}};
    for (const auto& [dMargin, pszSide] : arrSides) {
        if (dMargin < dNeed) {
            strErr = QStringLiteral(
                         "%1的图上片没有整块在视野里：最外面的点离图的%2边只有 %3 像素，不到一格半（一格 %4 像素）。"
                         "棋盘格、圆点片要整块都拍到才配得上，把片挪到两台相机都看得全的地方")
                         .arg(strWho, QString::fromUtf16(pszSide))
                         .arg(dMargin, 0, 'f', 0)
                         .arg(dPitchPx, 0, 'f', 0);
            return false;
        }
    }
    return true;
}

// 20261202 ZJH 两张图上按编号配上的各对点（画给人核对：第 i 个是片上的同一个点）
void pairedPoints(const QList<boardcalib::GridPoint>& listSelf, const QList<boardcalib::GridPoint>& listFrom,
                  QList<QPointF>* pSelfPoints, QList<QPointF>* pFromPoints) {
    if (!pSelfPoints || !pFromPoints) {
        return;
    }
    pSelfPoints->clear();
    pFromPoints->clear();
    QHash<int, QPointF> mapFrom;
    for (const boardcalib::GridPoint& point : listFrom) {
        mapFrom.insert(point.nIndex, point.ptPx);
    }
    for (const boardcalib::GridPoint& point : listSelf) {
        const auto it = mapFrom.constFind(point.nIndex);
        if (point.nIndex >= 0 && it != mapFrom.cend()) {
            pSelfPoints->append(point.ptPx);
            pFromPoints->append(it.value());
        }
    }
    // 20261202 ZJH 第一对拿来给人核对：挑来源相机图上最靠左上的那个点（片的一个角，人认得出是片上的哪个点）
    qsizetype nCorner = 0;
    for (qsizetype i = 1; i < pFromPoints->size(); ++i) {
        if (pFromPoints->at(i).x() + pFromPoints->at(i).y() <
            pFromPoints->at(nCorner).x() + pFromPoints->at(nCorner).y()) {
            nCorner = i;
        }
    }
    if (nCorner > 0) {
        pSelfPoints->swapItemsAt(0, nCorner);
        pFromPoints->swapItemsAt(0, nCorner);
    }
}

}  // namespace

bool solveCameraMap(const Image& imageSelf, const Image& imageFrom, const QString& strBoard, const QString& strRelation,
                    double dMaxResPx, CameraMap& mapOut, QList<QPointF>* pSelfPoints, QList<QPointF>* pFromPoints,
                    QString& strErr) {
    if (imageSelf.isNull() || imageFrom.isNull()) {
        strErr = QStringLiteral("两台相机都要有图");
        return false;
    }
    bool bRelationKnown = false;
    const ImageOrient eRelation = orient::fromName(strRelation, &bRelationKnown);
    if (!bRelationKnown) {
        strErr = QStringLiteral("“两台相机的图怎么对应”只认一样、左右相反、上下相反、转了 180°");
        return false;
    }
    const bool bMirrored =
        eRelation == ImageOrient::LeftRight || eRelation == ImageOrient::UpDown;  // 20261202 ZJH 带镜像
    const QString strSelfWho = QStringLiteral("这台相机");
    const QString strFromWho = QStringLiteral("来源相机");
    CameraMap mapBest;
    QList<boardcalib::GridPoint> listBestSelf, listBestFrom;
    if (strBoard == QStringLiteral("chess") || strBoard == QStringLiteral("dots")) {
        // ---- 棋盘格、圆点片：整块片排成格子，按“两台相机的图怎么对应”把行列对上
        QList<boardcalib::GridPoint> listSelf, listFrom;
        int nColsSelf = 0, nRowsSelf = 0, nColsFrom = 0, nRowsFrom = 0;
        if (!mapGridOf(imageFrom, strBoard, strFromWho, listFrom, nColsFrom, nRowsFrom, strErr) ||
            !mapGridOf(imageSelf, strBoard, strSelfWho, listSelf, nColsSelf, nRowsSelf, strErr)) {
            return false;
        }
        if (nColsSelf != nColsFrom || nRowsSelf != nRowsFrom) {
            strErr =
                QStringLiteral(
                    "两台相机看到的格子不一样（这台 %1 列 × %2 行，来源相机 %3 列 × %4 行）：要整块片都在两台相机的"
                    "视野里；片也不能斜着放（片的边和图的边大致平行），两台相机摆的方向不能差到 45° 以上")
                    .arg(nColsSelf)
                    .arg(nRowsSelf)
                    .arg(nColsFrom)
                    .arg(nRowsFrom);
            return false;
        }
        // 20261202 ZJH 片上的同一个点：来源相机图里第 (c, r) 个，在这台相机图里列、行按对应关系反过来
        for (boardcalib::GridPoint& point : listFrom) {
            point.nIndex = point.nCol + point.nRow * nColsFrom;
        }
        for (boardcalib::GridPoint& point : listSelf) {
            const int nCol = orient::flipsCols(eRelation) ? nColsSelf - 1 - point.nCol : point.nCol;
            const int nRow = orient::flipsRows(eRelation) ? nRowsSelf - 1 - point.nRow : point.nRow;
            point.nIndex = nCol + nRow * nColsSelf;
        }
        if (!boardcalib::fitCameraMap(listSelf, listFrom, dMaxResPx, mapBest, strErr)) {
            return false;
        }
        // 20261202 ZJH 评审改：行列是每张图各自排的（更横的那个方向当列）。片斜着放到 45° 上下时，两张图可能一张拿片的
        // 这条边当列、另一张拿那条边当列——正方的片列行数照样相等、残差照样小，映射却错了 90°。
        // 把对应关系说的那一下翻转去掉以后，剩下的只该是两台相机之间的一点转角（说好不到 45°）；
        // 行列对调了的话这个角是真值 ± 90°，一定超过 45°，拦得住
        const double dFlipX = orient::flipsCols(eRelation) ? -1.0 : 1.0;
        const double dFlipY = orient::flipsRows(eRelation) ? -1.0 : 1.0;
        const double dTurnCols = std::atan2(mapBest.dD * dFlipX, mapBest.dA * dFlipX) * 180.0 / 3.14159265358979323846;
        const double dTurnRows = std::atan2(-mapBest.dB * dFlipY, mapBest.dE * dFlipY) * 180.0 / 3.14159265358979323846;
        if (std::abs(dTurnCols) >= 45.0 || std::abs(dTurnRows) >= 45.0) {
            strErr =
                QStringLiteral(
                    "两张图上片的行列对不上（照“两台相机的图”那一项配出来差了 %1°）：片斜着放了，或者两台相机摆的方向"
                    "差到 45° 以上，或者那一项选错了。把片摆正（片的边和图的边大致平行）再做")
                    .arg(dTurnCols, 0, 'f', 0);
            return false;
        }
        mapBest.strRelation = strRelation;  // 20261202 ZJH 这份映射是照它配的
        listBestSelf = listSelf;
        listBestFrom = listFrom;
    } else {
        // ---- HALCON 标定板：一张图按原样、左右镜像各找一遍；镜像着找到的点换回原图的位置
        struct Found {
            QList<boardcalib::GridPoint> listPoints;
            QString strWhy;
        };
        const auto findBoth = [&](const Image& image, Found arrOut[2]) {
            for (int k = 0; k < 2; ++k) {
                const ImageOrient eOrient = k == 0 ? ImageOrient::None : ImageOrient::LeftRight;
                if (!findHalconPlate(orient::apply(image, eOrient), strBoard, arrOut[k].listPoints, arrOut[k].strWhy)) {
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
        // 20261202 ZJH 四种组合各拟合一遍，按映射带不带镜像（行列式的正负）分成两堆，每堆留残差最小的。
        // 六角圆点板正着、镜像着只有一种认得出：只有一堆有东西，就是它。
        // 方阵板（沿过角上三角的对角线对称）镜像着在 HALCON 眼里是转了 90° 的正常板，两种都认得出、点的编号对调——
        // 两堆都有、残差一样小，挑哪堆等于掷硬币（评审发现）：照人选的“两台相机的图怎么对应”是不是镜像来挑
        // 20261202 ZJH 评审改：是不是这种分不出正反的板，看“同一张图原样、镜像都找得到”，不看最后剩几堆——
        // 残差贴着上限时照人选的那堆可能刚好超限被拒、只剩另一堆，那堆是错的，不能拿来用
        const bool bAmbiguous = (!arrSelf[0].listPoints.isEmpty() && !arrSelf[1].listPoints.isEmpty()) ||
                                (!arrFrom[0].listPoints.isEmpty() && !arrFrom[1].listPoints.isEmpty());
        bool arrAny[2] = {false, false};  // 20261202 ZJH [0] 不带镜像、[1] 带镜像
        CameraMap arrMap[2];
        int arrPick[2][2] = {};  // 20261202 ZJH 每堆里用的是哪种找法（这台、来源）
        QString strFirstWhy;     // 20261202 ZJH 都不行时说最先碰到的原因
        for (int i = 0; i < 2; ++i) {
            for (int k = 0; k < 2; ++k) {
                if (arrSelf[i].listPoints.isEmpty() || arrFrom[k].listPoints.isEmpty()) {
                    continue;
                }
                CameraMap mapTry;
                QString strWhy;
                if (!boardcalib::fitCameraMap(arrSelf[i].listPoints, arrFrom[k].listPoints, dMaxResPx, mapTry,
                                              strWhy)) {
                    if (strFirstWhy.isEmpty()) {
                        strFirstWhy = strWhy;
                    }
                    continue;
                }
                const int nPile = mapTry.dA * mapTry.dE - mapTry.dB * mapTry.dD < 0 ? 1 : 0;
                if (!arrAny[nPile] || mapTry.dRmsPx < arrMap[nPile].dRmsPx) {
                    arrAny[nPile] = true;
                    arrMap[nPile] = mapTry;
                    arrPick[nPile][0] = i;
                    arrPick[nPile][1] = k;
                }
            }
        }
        if (!arrAny[0] && !arrAny[1]) {
            strErr = strFirstWhy;
            return false;
        }
        int nUse = arrAny[1] ? 1 : 0;
        if (bAmbiguous) {
            nUse = bMirrored ? 1 : 0;  // 20261202 ZJH 分不出正反的板：照人选的，那种配法算不出就是不行
            if (!arrAny[nUse]) {
                strErr = QStringLiteral("照“两台相机的图”那一项（%1）配不出映射%2。看看那一项选对没有")
                             .arg(bMirrored ? QStringLiteral("两张图互为镜像") : QStringLiteral("两张图不是镜像"),
                                  strFirstWhy.isEmpty() ? QString() : QStringLiteral("：%1").arg(strFirstWhy));
                return false;
            }
        }
        mapBest = arrMap[nUse];
        mapBest.strRelation = bAmbiguous ? strRelation : QString();  // 20261202 ZJH 靠了对应关系才记
        listBestSelf = arrSelf[arrPick[nUse][0]].listPoints;
        listBestFrom = arrFrom[arrPick[nUse][1]].listPoints;
    }
    const CameraMap mapKeep = mapOut;  // 20261202 ZJH 调用的人填好的那几项留着
    mapOut = mapBest;
    mapOut.nFromCameraId = mapKeep.nFromCameraId;
    mapOut.strTime = mapKeep.strTime;
    mapOut.nImageWidth = imageSelf.width();
    mapOut.nImageHeight = imageSelf.height();
    mapOut.nFromWidth = imageFrom.width();
    mapOut.nFromHeight = imageFrom.height();
    mapOut.strPlate = strBoard;
    pairedPoints(listBestSelf, listBestFrom, pSelfPoints, pFromPoints);
    return true;
}

}  // namespace gw
