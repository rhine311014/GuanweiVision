// 20261126 ZJH 标定板手动标定（用户 2026-11-26 定：棋盘格、圆点；只出像素当量和残差）：
// 画一张已知比例的标定板，找点（HALCON）、排格子、拟合，像素当量和真值比；板歪一点、黑底白点、板外有杂物都要对；
// 空图、种类不认识明确说原因。本机没有 HALCON 时跳过。
#include <QtTest>

#include <QImage>
#include <QPainter>
#include <cmath>

#include "gw/core/Align.h"
#include "gw/core/BoardCalib.h"
#include "gw/core/ImageOrient.h"
#include "gw/tools/BoardFinder.h"
#include "gw/tools/Builtin.h"

#ifdef GW_HAVE_HALCON
#include <halconcpp/HalconCpp.h>
#endif

using namespace gw;

namespace {

// 20261126 ZJH QImage（灰度）→ 观微的图
Image toImage(const QImage& imgIn) {
    const QImage img = imgIn.convertToFormat(QImage::Format_Grayscale8);
    return Image::create(img.width(), img.height(), PixelFormat::Mono8, [&](int, uchar* pPixels, qsizetype nStride) {
        for (int nY = 0; nY < img.height(); ++nY) {
            memcpy(pPixels + nY * nStride, img.constScanLine(nY), static_cast<size_t>(img.width()));
        }
    });
}

// 20261126 ZJH 画一张棋盘格：nCols × nRows 格，一格 dCell 像素，整个绕图中心转 dRotDeg
QImage chessImage(int nCols, int nRows, double dCell, double dRotDeg, int nW = 800, int nH = 600) {
    QImage img(nW, nH, QImage::Format_Grayscale8);
    img.fill(235);
    QPainter painter(&img);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(nW / 2.0, nH / 2.0);
    painter.rotate(dRotDeg);
    painter.translate(-nCols * dCell / 2.0, -nRows * dCell / 2.0);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(25, 25, 25));
    for (int nRow = 0; nRow < nRows; ++nRow) {
        for (int nCol = 0; nCol < nCols; ++nCol) {
            if ((nRow + nCol) % 2 == 0) {
                painter.drawRect(QRectF(nCol * dCell, nRow * dCell, dCell, dCell));
            }
        }
    }
    return img;
}

// 20261126 ZJH 画一张圆点板：nCols × nRows 个点，圆心距 dPitch 像素；bLightDots = 黑底白点
QImage dotsImage(int nCols, int nRows, double dPitch, double dRotDeg, bool bLightDots, int nW = 800, int nH = 600) {
    QImage img(nW, nH, QImage::Format_Grayscale8);
    img.fill(bLightDots ? 30 : 230);
    QPainter painter(&img);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(nW / 2.0, nH / 2.0);
    painter.rotate(dRotDeg);
    painter.translate(-(nCols - 1) * dPitch / 2.0, -(nRows - 1) * dPitch / 2.0);
    painter.setPen(Qt::NoPen);
    painter.setBrush(bLightDots ? QColor(230, 230, 230) : QColor(30, 30, 30));
    for (int nRow = 0; nRow < nRows; ++nRow) {
        for (int nCol = 0; nCol < nCols; ++nCol) {
            painter.drawEllipse(QPointF(nCol * dPitch, nRow * dPitch), dPitch * 0.28, dPitch * 0.28);
        }
    }
    return img;
}

#ifdef GW_HAVE_HALCON
// 20261126 ZJH 用 HALCON 的 sim_caltab 造一张标定板的图：焦距 12 mm、像元 4.8 微米的相机（和找板时给的起始值不一样），
// 板在正前方 dDistM 米、绕光轴转 dRotDeg 度、再绕 X 轴歪 dTiltDeg 度；板在图里往右下偏 (dShiftXM, dShiftYM) 米。
// 每像素多少毫米的真值 = 距离 × 像元 / 焦距
Image simPlate(const char* pDescr, double dDistM, double dRotDeg, int nGrayPlate, int nGrayMarks, double dTiltDeg = 0,
               double dShiftXM = 0, double dShiftYM = 0) {
    using namespace HalconCpp;
    HTuple htCam;
    htCam.Append("area_scan_division");
    htCam.Append(0.012);
    htCam.Append(0.0);
    htCam.Append(4.8e-6);
    htCam.Append(4.8e-6);
    htCam.Append(800.0);
    htCam.Append(600.0);
    htCam.Append(1600);
    htCam.Append(1200);
    HTuple htPose;
    CreatePose(dShiftXM, dShiftYM, dDistM, dTiltDeg, 0, dRotDeg, "Rp+T", "gba", "point", &htPose);
    HObject hoSim;
    SimCaltab(&hoSim, pDescr, htCam, htPose, 128, nGrayPlate, nGrayMarks, 1.0);
    HTuple htPtr, htType, htW, htH;
    GetImagePointer1(hoSim, &htPtr, &htType, &htW, &htH);
    const uchar* pSrc = reinterpret_cast<const uchar*>(htPtr[0].L());
    const int nW = static_cast<int>(htW[0].L());
    const int nH = static_cast<int>(htH[0].L());
    return Image::create(nW, nH, PixelFormat::Mono8, [&](int, uchar* pPixels, qsizetype nStride) {
        for (int nY = 0; nY < nH; ++nY) {
            memcpy(pPixels + nY * nStride, pSrc + static_cast<size_t>(nY) * nW, static_cast<size_t>(nW));
        }
    });
}
#endif

}  // namespace

class TstBoardCalib : public QObject {
    Q_OBJECT

private:
    // 20261126 ZJH 找点、排格子、拟合一条龙
    bool calibrate(const QImage& img, const QString& strKind, double dPitchMm, BoardCalib& calibOut, QString& strErr) {
        QList<QList<QPointF>> listCandidates;
        QList<boardcalib::GridPoint> listGrid;
        return findBoardCandidates(toImage(img), strKind, listCandidates, strErr) &&
               boardcalib::solveBoard(listCandidates, dPitchMm, strKind, QStringLiteral("2026-11-26T18:00:00"),
                                      calibOut, listGrid, strErr);
    }

private Q_SLOTS:
    void initTestCase() {
        QString strWhy;
        if (!halconRuntimeOk(strWhy)) {
            QSKIP("本机没有 HALCON");
        }
    }

    // 20261126 ZJH 棋盘格：10 × 8 格、一格 50 像素、歪 3°，一格 2 mm → 每像素 0.04 mm；里面的角点 9 × 7 = 63 个
    void chess() {
        BoardCalib calib;
        QString strErr;
        QVERIFY2(calibrate(chessImage(10, 8, 50.0, 3.0), QStringLiteral("chess"), 2.0, calib, strErr),
                 qPrintable(strErr));
        qInfo().noquote() << QStringLiteral(
                                 "棋盘格：%1 个点（%2 列 × %3 行），X %4、Y %5 mm/像素，RMS %6、最大 %7 像素")
                                 .arg(calib.nPoints)
                                 .arg(calib.nCols)
                                 .arg(calib.nRows)
                                 .arg(calib.dMmPerPxX, 0, 'f', 6)
                                 .arg(calib.dMmPerPxY, 0, 'f', 6)
                                 .arg(calib.dRmsPx, 0, 'f', 3)
                                 .arg(calib.dMaxPx, 0, 'f', 3);
        QCOMPARE(calib.nCols, 9);
        QCOMPARE(calib.nRows, 7);
        QCOMPARE(calib.nPoints, 63);
        QVERIFY(std::abs(calib.dMmPerPxX - 0.04) < 0.04 * 0.002);  // 20261126 ZJH 差不到千分之二
        QVERIFY(std::abs(calib.dMmPerPxY - 0.04) < 0.04 * 0.002);
        QVERIFY2(calib.dRmsPx < 0.2 && calib.dMaxPx < 0.5, qPrintable(QString::number(calib.dMaxPx)));
        QCOMPARE(calib.strKind, QStringLiteral("chess"));
        // 20261126 ZJH 正着放、格子小一些（30 像素）也行
        QVERIFY2(calibrate(chessImage(16, 12, 30.0, 0.0), QStringLiteral("chess"), 1.5, calib, strErr),
                 qPrintable(strErr));
        QCOMPARE(calib.nPoints, 15 * 11);
        QVERIFY(std::abs(calib.dMmPerPxX - 0.05) < 0.05 * 0.002 && std::abs(calib.dMmPerPxY - 0.05) < 0.05 * 0.002);
    }

    // 20261126 ZJH 圆点：9 × 7 个点、圆心距 60 像素、歪 −4°，圆心距 3 mm → 每像素 0.05 mm；白底黑点、黑底白点都认
    void dots() {
        for (const bool bLight : {false, true}) {
            BoardCalib calib;
            QString strErr;
            QVERIFY2(calibrate(dotsImage(9, 7, 60.0, -4.0, bLight), QStringLiteral("dots"), 3.0, calib, strErr),
                     qPrintable(strErr));
            qInfo().noquote() << QStringLiteral("圆点（%1）：%2 个点，X %3、Y %4 mm/像素，RMS %5、最大 %6 像素")
                                     .arg(bLight ? QStringLiteral("黑底白点") : QStringLiteral("白底黑点"))
                                     .arg(calib.nPoints)
                                     .arg(calib.dMmPerPxX, 0, 'f', 6)
                                     .arg(calib.dMmPerPxY, 0, 'f', 6)
                                     .arg(calib.dRmsPx, 0, 'f', 3)
                                     .arg(calib.dMaxPx, 0, 'f', 3);
            QCOMPARE(calib.nCols, 9);
            QCOMPARE(calib.nRows, 7);
            QCOMPARE(calib.nPoints, 63);
            QVERIFY(std::abs(calib.dMmPerPxX - 0.05) < 0.05 * 0.002);
            QVERIFY(std::abs(calib.dMmPerPxY - 0.05) < 0.05 * 0.002);
            QVERIFY2(calib.dRmsPx < 0.2 && calib.dMaxPx < 0.5, qPrintable(QString::number(calib.dMaxPx)));
        }
    }

    // 20261126 ZJH 板外有杂物（一个大黑块、几个小黑点）：不影响；板上脏了一个点没找到：其余的照标
    void clutter() {
        QImage img = dotsImage(9, 7, 60.0, 2.0, false);
        {
            QPainter painter(&img);
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(30, 30, 30));
            painter.drawRect(QRectF(10, 10, 70, 40));      // 20261126 ZJH 大黑块（不圆）
            painter.drawEllipse(QPointF(770, 580), 5, 5);  // 20261126 ZJH 小黑点（比圆点小得多）
            painter.setBrush(QColor(230, 230, 230));
            painter.drawRect(QRectF(385, 285, 30, 30));  // 20261126 ZJH 正中间那个圆点被盖住了
        }
        BoardCalib calib;
        QString strErr;
        QVERIFY2(calibrate(img, QStringLiteral("dots"), 3.0, calib, strErr), qPrintable(strErr));
        QCOMPARE(calib.nPoints, 62);
        QVERIFY(std::abs(calib.dMmPerPxX - 0.05) < 0.05 * 0.002 && std::abs(calib.dMmPerPxY - 0.05) < 0.05 * 0.002);
    }

    // 20261126 ZJH HALCON 标定板（用户：“按照 halcon 支持的去做”）：HALCON 的 calib 目录下的描述文件都列得出来；
    // 六角排的圆点板（calplate_40mm.cpd）、带框的方阵圆点板（caltab_30mm.descr）各造一张图，认出板上的点、算出像素当量，
    // 和真值（距离 × 像元 / 焦距）差不到千分之三；板转了、只拍到一部分也行；图里没有板、描述文件不对明确说
    void halconPlate() {
#ifndef GW_HAVE_HALCON
        QSKIP("本机没有 HALCON");
#else
        const QStringList listFiles = halconPlateFiles();
        QVERIFY2(listFiles.contains(QStringLiteral("calplate_40mm.cpd")) &&
                     listFiles.contains(QStringLiteral("caltab_30mm.descr")),
                 qPrintable(listFiles.join(QLatin1Char(' '))));
        struct Case {
            const char* pDescr;
            double dDistM;    // 20261126 ZJH 板离相机多远
            double dRotDeg;   // 20261126 ZJH 绕光轴转多少
            int nGrayPlate;   // 20261126 ZJH 板的底色
            int nGrayMarks;   // 20261126 ZJH 圆点的颜色
            double dShiftXM;  // 20261126 ZJH 板往右偏多少（偏出视野一部分）
            int nMinPoints;   // 20261126 ZJH 至少该认出几个点
        };
        // 20261126 ZJH 六角板的圆点小（直径 0.65 mm 上下），HALCON 要每个点在图里至少 20 个像素宽，所以拍近一些
        const Case arrCases[] = {
            {"calplate_40mm.cpd", 0.075, 12.0, 60, 230, 0.0, 200},     // 20261126 ZJH 六角板，暗底亮点，整块在视野里
            {"calplate_40mm.cpd", 0.0625, -25.0, 60, 230, 0.012, 60},  // 20261126 ZJH 六角板，近一些、往右偏出去一块
            {"caltab_30mm.descr", 0.25, 8.0, 230, 30, 0.0, 49},        // 20261126 ZJH 方阵板，亮底暗点，7 × 7 = 49 个
        };
        for (const Case& one : arrCases) {
            const Image img =
                simPlate(one.pDescr, one.dDistM, one.dRotDeg, one.nGrayPlate, one.nGrayMarks, 0.0, one.dShiftXM);
            QList<boardcalib::GridPoint> listPoints;
            QString strErr;
            QVERIFY2(findHalconPlate(img, QString::fromLatin1(one.pDescr), listPoints, strErr),
                     qPrintable(QStringLiteral("%1：%2").arg(QString::fromLatin1(one.pDescr), strErr)));
            BoardCalib calib;
            QVERIFY2(boardcalib::fitPlate(listPoints, QString::fromLatin1(one.pDescr),
                                          QStringLiteral("2026-11-26T20:30:00"), calib, strErr),
                     qPrintable(strErr));
            const double dTruth = one.dDistM * 4.8e-6 / 0.012 * 1000.0;  // 20261126 ZJH 每像素多少毫米的真值
            qInfo().noquote() << QStringLiteral(
                                     "%1（距离 %2 m、转 %3°）：认出 %4 个点，X %5、Y %6 mm/像素（真值 %7），"
                                     "RMS %8、最大 %9 像素")
                                     .arg(QString::fromLatin1(one.pDescr))
                                     .arg(one.dDistM)
                                     .arg(one.dRotDeg)
                                     .arg(calib.nPoints)
                                     .arg(calib.dMmPerPxX, 0, 'f', 6)
                                     .arg(calib.dMmPerPxY, 0, 'f', 6)
                                     .arg(dTruth, 0, 'f', 6)
                                     .arg(calib.dRmsPx, 0, 'f', 3)
                                     .arg(calib.dMaxPx, 0, 'f', 3);
            QVERIFY2(calib.nPoints >= one.nMinPoints, qPrintable(QString::number(calib.nPoints)));
            QVERIFY(std::abs(calib.dMmPerPxX - dTruth) < dTruth * 0.003);
            QVERIFY(std::abs(calib.dMmPerPxY - dTruth) < dTruth * 0.003);
            QVERIFY2(calib.dRmsPx < 0.3, qPrintable(QString::number(calib.dRmsPx)));
            QCOMPARE(calib.strKind, QStringLiteral("plate"));
            QCOMPARE(calib.strPlate, QString::fromLatin1(one.pDescr));
            QCOMPARE(calib.nCols, 0);
            // 20261126 ZJH 每个点记着是板上第几个
            QVERIFY(listPoints.first().nIndex >= 0);
        }
        // 20261126 ZJH 板歪得厉害（绕 X 轴歪 40°）：图像两个方向在板上的比例差一大截——仿射对不上，不能给一个数了事
        {
            const Image img = simPlate("calplate_40mm.cpd", 0.075, 30.0, 60, 230, 40.0);
            QList<boardcalib::GridPoint> listPoints;
            QString strErr;
            BoardCalib calib;
            if (findHalconPlate(img, QStringLiteral("calplate_40mm.cpd"), listPoints, strErr)) {
                QVERIFY2(!boardcalib::fitPlate(listPoints, QStringLiteral("calplate_40mm.cpd"), QStringLiteral("t"),
                                               calib, strErr),
                         qPrintable(
                             QStringLiteral("歪 40° 的板标出了 X %1、Y %2").arg(calib.dMmPerPxX).arg(calib.dMmPerPxY)));
                QVERIFY2(strErr.contains(QStringLiteral("放平")) || strErr.contains(QStringLiteral("对不上")),
                         qPrintable(strErr));
            }
        }
        // 20261126 ZJH 图里没有板、描述文件选的不是这块板、描述文件不在、没选：明确说
        QList<boardcalib::GridPoint> listPoints;
        QString strErr;
        QImage imgBlank(1600, 1200, QImage::Format_Grayscale8);
        imgBlank.fill(128);
        QVERIFY(!findHalconPlate(toImage(imgBlank), QStringLiteral("calplate_40mm.cpd"), listPoints, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("没找到标定板")), qPrintable(strErr));
        QVERIFY(!findHalconPlate(simPlate("caltab_30mm.descr", 0.25, 8.0, 230, 30), QStringLiteral("calplate_40mm.cpd"),
                                 listPoints, strErr));
        QVERIFY(!findHalconPlate(toImage(imgBlank), QStringLiteral("../x.cpd"), listPoints, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("不在 HALCON 的 calib 目录里")), qPrintable(strErr));
        QVERIFY(!findHalconPlate(toImage(imgBlank), QString(), listPoints, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("还没选")), qPrintable(strErr));
        // 20261126 ZJH 认出来的点不到 9 个：不标
        listPoints.clear();
        for (int i = 0; i < 5; ++i) {
            boardcalib::GridPoint point;
            point.ptPx = QPointF(100 + i * 30.0, 100 + (i % 2) * 30.0);
            point.ptMm = QPointF(i * 2.0, (i % 2) * 2.0);
            point.nIndex = i;
            listPoints.append(point);
        }
        BoardCalib calib;
        QVERIFY(
            !boardcalib::fitPlate(listPoints, QStringLiteral("calplate_40mm.cpd"), QStringLiteral("t"), calib, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("至少要 9 个")), qPrintable(strErr));
#endif
    }

    // 20261126 ZJH 明确失败：空图、一张白图、种类不认识、点太少
    // 20261128 ZJH HALCON 装在（或发布文件夹放在）带中文的路径下：标定板描述文件要照样列得出、认得出板。
    // 发布文件夹叫“观微_…”，没装 HALCON 的现场机器上 HALCON 的目录就是 <发布文件夹>/halcon，路径里一定有中文；
    // HALCON 的 C++ 接口字符串是 UTF-8，按本机代码页转会认不出（以前就是这样，现场标定板、镜头畸变都会用不了）
    // 20261202 ZJH 相机映射（docs/17 第 2.5 节）：两台相机上下对拍同一块标定板——从背面看的那台图里的板是镜像的；
    // 两台各拍一张，算出“这台相机的像素 → 来源相机的像素”，板上的点照它换过去和来源相机图上认出来的位置对得上
    void cameraMap() {
#ifndef GW_HAVE_HALCON
        QSKIP("本机没有 HALCON");
#else
        const QString strPlate = QStringLiteral("calplate_40mm.cpd");
        const QString strFacing = QStringLiteral("leftright");  // 20261202 ZJH 两台相机的图左右相反（上下对拍）
        // 20261202 ZJH 来源相机（拍对象的，从正面看）：板转 10°；这台相机（拍目标的，从背面看）：远一点、转 −25°、偏一点，
        // 再左右镜像（从背面看到的样子）
        const Image imageFrom = simPlate("calplate_40mm.cpd", 0.075, 10.0, 60, 230);
        const Image imageFront = simPlate("calplate_40mm.cpd", 0.085, -25.0, 60, 230, 0.0, 0.003, -0.002);
        const Image imageSelf = orient::apply(imageFront, ImageOrient::LeftRight);
        // 20261202 ZJH 镜像的图直接找认不出这块板（要是认得出，下面“自动试镜像”就没被测到）
        QList<boardcalib::GridPoint> listDirect;
        QString strErr;
        QVERIFY(!findHalconPlate(imageSelf, strPlate, listDirect, strErr));
        CameraMap map;
        map.nFromCameraId = 3;
        map.strTime = QStringLiteral("2026-12-02T14:40:00");
        QList<QPointF> listSelfPx, listFromPx;
        QVERIFY2(solveCameraMap(imageSelf, imageFrom, strPlate, strFacing, 0.5, map, &listSelfPx, &listFromPx, strErr),
                 qPrintable(strErr));
        QVERIFY(map.isValid());
        QCOMPARE(map.nFromCameraId, 3);
        QCOMPARE(map.strPlate, strPlate);
        QCOMPARE(map.nImageWidth, imageSelf.width());
        QCOMPARE(map.nFromHeight, imageFrom.height());
        QVERIFY2(map.nPoints >= 20 && map.dRmsPx < 0.2 && map.dMaxPx < 0.6,
                 qPrintable(QStringLiteral("%1 点，RMS %2，最大 %3").arg(map.nPoints).arg(map.dRmsPx).arg(map.dMaxPx)));
        QVERIFY(map.dA * map.dE - map.dB * map.dD < 0);  // 20261202 ZJH 带镜像：行列式是负的
        // 20261202 ZJH 配上的各对点一一对应：第 i 对是板上的同一个点
        QVERIFY(listSelfPx.size() == listFromPx.size() && listSelfPx.size() == map.nPoints);
        for (qsizetype i = 0; i < listSelfPx.size(); i += 37) {
            const QPointF ptMapped = align::mapToSource(map, listSelfPx[i]);
            QVERIFY(std::hypot(ptMapped.x() - listFromPx[i].x(), ptMapped.y() - listFromPx[i].y()) < 0.6);
        }
        // 20261202 ZJH 独立核对：两张图各自找出来的点按板上的编号配对，这台相机的点照映射换过去，离来源相机图上那个点 < 0.5 像素
        QList<boardcalib::GridPoint> listFront, listFromPoints;
        QVERIFY2(findHalconPlate(imageFront, strPlate, listFront, strErr), qPrintable(strErr));
        QVERIFY2(findHalconPlate(imageFrom, strPlate, listFromPoints, strErr), qPrintable(strErr));
        int nChecked = 0;
        for (const boardcalib::GridPoint& pointSelf : std::as_const(listFront)) {
            // 20261202 ZJH 没镜像的图上的点 → 镜像以后（这台相机实际拍到的图）在哪
            const QPointF ptSelf =
                orient::mapPoint(pointSelf.ptPx, ImageOrient::LeftRight, imageSelf.width(), imageSelf.height());
            for (const boardcalib::GridPoint& pointFrom : std::as_const(listFromPoints)) {
                if (pointFrom.nIndex != pointSelf.nIndex) {
                    continue;
                }
                const QPointF ptMapped = align::mapToSource(map, ptSelf);
                QVERIFY2(std::hypot(ptMapped.x() - pointFrom.ptPx.x(), ptMapped.y() - pointFrom.ptPx.y()) < 0.5,
                         qPrintable(QStringLiteral("板上第 %1 个点").arg(pointSelf.nIndex)));
                ++nChecked;
            }
        }
        QVERIFY(nChecked >= 20);
        // 20261202 ZJH 两台都从正面看（不镜像）也行：行列式是正的。六角圆点板自己认得出正反，
        // “两台相机的图怎么对应”选错了（这里还写着左右相反）也照样对
        CameraMap mapSame;
        QVERIFY2(solveCameraMap(imageFront, imageFrom, strPlate, strFacing, 0.5, mapSame, nullptr, nullptr, strErr),
                 qPrintable(strErr));
        QVERIFY(mapSame.dA * mapSame.dE - mapSame.dB * mapSame.dD > 0);
        // 20261202 ZJH 有一台的图上没有标定板：说清是哪台
        const Image imageBlank = toImage(QImage(800, 600, QImage::Format_Grayscale8));
        CameraMap mapBad;
        QVERIFY(!solveCameraMap(imageBlank, imageFrom, strPlate, strFacing, 0.5, mapBad, nullptr, nullptr, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("这台相机")), qPrintable(strErr));
        QVERIFY(!solveCameraMap(imageSelf, imageBlank, strPlate, strFacing, 0.5, mapBad, nullptr, nullptr, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("来源相机")), qPrintable(strErr));
        QVERIFY(!mapBad.isValid());
        // 20261202 ZJH 直接给两组点：共同的点太少、残差超上限都不认
        QList<boardcalib::GridPoint> listA, listB;
        for (int i = 0; i < 12; ++i) {
            boardcalib::GridPoint point;
            point.nIndex = i;
            point.ptPx = QPointF(100 + 50 * (i % 4), 80 + 60 * (i / 4));
            listA.append(point);
            point.ptPx = QPointF(900 - 1.1 * point.ptPx.x(), 40 + 1.1 * point.ptPx.y());
            listB.append(point);
        }
        CameraMap mapPoints;
        QVERIFY2(boardcalib::fitCameraMap(listA, listB, 0.1, mapPoints, strErr), qPrintable(strErr));
        QVERIFY(std::abs(mapPoints.dA + 1.1) < 1e-9 && std::abs(mapPoints.dC - 900) < 1e-6 && mapPoints.dRmsPx < 1e-6);
        QVERIFY(!boardcalib::fitCameraMap(listA.mid(0, 5), listB, 0.1, mapPoints, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("至少要 6 个")), qPrintable(strErr));
        listB[3].ptPx += QPointF(8, -6);  // 20261202 ZJH 有一个点认错了
        QVERIFY(!boardcalib::fitCameraMap(listA, listB, 0.5, mapPoints, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("超过上限")), qPrintable(strErr));
        // 20261202 ZJH 共同的点排成一条线
        QVERIFY(!boardcalib::fitCameraMap(listA.mid(0, 4) + listA.mid(0, 4), listB.mid(0, 4) + listB.mid(0, 4), 0.5,
                                          mapPoints, strErr));
        // 20261202 ZJH 评审改：几乎排成一条线（两台相机的视野只重叠了窄窄一条：20 个点排成一排，上下只抖零点几个像素）——
        // 不是严格共线，残差也小，但垂直方向的系数是噪声定的，不认
        QList<boardcalib::GridPoint> listRowA, listRowB;
        for (int i = 0; i < 20; ++i) {
            boardcalib::GridPoint point;
            point.nIndex = i;
            point.ptPx = QPointF(100 + 40 * i, 300 + ((i * 7) % 5 - 2) * 0.15);
            listRowA.append(point);
            point.ptPx = QPointF(1500 - point.ptPx.x(), point.ptPx.y() + 12);
            listRowB.append(point);
        }
        QVERIFY(!boardcalib::fitCameraMap(listRowA, listRowB, 0.5, mapPoints, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("几乎排成了一条线")), qPrintable(strErr));
        // 20261202 ZJH 带框的方阵圆点板（caltab_*.descr）镜像着 HALCON 也认得出（当成转了 90° 的板，点的编号对调），
        // 自己分不出正反——照“两台相机的图怎么对应”挑：选左右相反（对拍）得到带镜像的那份、而且点配得对；
        // 选一样（同侧）得到不带镜像的那份
        {
            const QString strSquare = QStringLiteral("caltab_30mm.descr");
            const Image imageSqFrom = simPlate("caltab_30mm.descr", 0.25, 8.0, 230, 30);
            const Image imageSqFront = simPlate("caltab_30mm.descr", 0.27, -15.0, 230, 30, 0.0, 0.004, -0.003);
            const Image imageSqSelf = orient::apply(imageSqFront, ImageOrient::LeftRight);
            CameraMap mapSquare;
            QVERIFY2(solveCameraMap(imageSqSelf, imageSqFrom, strSquare, QStringLiteral("leftright"), 0.5, mapSquare,
                                    nullptr, nullptr, strErr),
                     qPrintable(strErr));
            QVERIFY(mapSquare.dA * mapSquare.dE - mapSquare.dB * mapSquare.dD < 0);
            QList<boardcalib::GridPoint> listSqFront, listSqFrom;
            QVERIFY2(findHalconPlate(imageSqFront, strSquare, listSqFront, strErr), qPrintable(strErr));
            QVERIFY2(findHalconPlate(imageSqFrom, strSquare, listSqFrom, strErr), qPrintable(strErr));
            int nSqChecked = 0;
            for (const boardcalib::GridPoint& pointSelf : std::as_const(listSqFront)) {
                const QPointF ptSelf =
                    orient::mapPoint(pointSelf.ptPx, ImageOrient::LeftRight, imageSqSelf.width(), imageSqSelf.height());
                for (const boardcalib::GridPoint& pointFrom : std::as_const(listSqFrom)) {
                    if (pointFrom.nIndex == pointSelf.nIndex) {
                        const QPointF ptMapped = align::mapToSource(mapSquare, ptSelf);
                        QVERIFY2(std::hypot(ptMapped.x() - pointFrom.ptPx.x(), ptMapped.y() - pointFrom.ptPx.y()) < 0.5,
                                 "方阵板算出来的映射是错的（点配反了）");
                        ++nSqChecked;
                    }
                }
            }
            QVERIFY(nSqChecked >= 40);
            // 20261202 ZJH 上下相反也是镜像：挑的是同一份
            CameraMap mapSquareUp;
            QVERIFY2(solveCameraMap(imageSqSelf, imageSqFrom, strSquare, QStringLiteral("updown"), 0.5, mapSquareUp,
                                    nullptr, nullptr, strErr),
                     qPrintable(strErr));
            QVERIFY(std::abs(mapSquareUp.dA - mapSquare.dA) < 1e-9 && std::abs(mapSquareUp.dF - mapSquare.dF) < 1e-9);
            // 20261202 ZJH 说成同侧（一样）：给的是不带镜像的那份——人选错了软件看不出来，所以界面上要把一对点标出来给人核对
            CameraMap mapSquareSame;
            QVERIFY2(solveCameraMap(imageSqSelf, imageSqFrom, strSquare, QStringLiteral("none"), 0.5, mapSquareSame,
                                    nullptr, nullptr, strErr),
                     qPrintable(strErr));
            QVERIFY(mapSquareSame.dA * mapSquareSame.dE - mapSquareSame.dB * mapSquareSame.dD > 0);
            QVERIFY(!solveCameraMap(imageSqSelf, imageSqFrom, strSquare, QStringLiteral("sideways"), 0.5, mapSquareSame,
                                    nullptr, nullptr, strErr));
        }
        // ---- 棋盘格、圆点片（用户 2026-12-02：“要扩展全部支持”；整块片都在两台相机的视野里，按行列自动配）
        // 20261202 ZJH 片上一点（格子坐标 u、v，单位：格）在“绕图中心转 dRot 度”的图里在哪
        const auto boardPx = [](double dU, double dV, double dCell, double dRotDeg, bool bMirror) {
            const double dRad = dRotDeg * 3.14159265358979323846 / 180.0;
            const QPointF ptRel(dU * dCell, dV * dCell);
            QPointF pt(400.0 + std::cos(dRad) * ptRel.x() - std::sin(dRad) * ptRel.y(),
                       300.0 + std::sin(dRad) * ptRel.x() + std::cos(dRad) * ptRel.y());
            if (bMirror) {
                pt.setX(799.0 - pt.x());  // 20261202 ZJH 左右镜像：列 → 宽 − 1 − 列
            }
            return pt;
        };
        struct GridCase {
            const char* pKind;
            bool bDots;
        };
        for (const GridCase& one : {GridCase{"chess", false}, GridCase{"dots", true}}) {
            const QString strKind = QString::fromLatin1(one.pKind);
            // 20261202 ZJH 来源相机：片转 6°；这台相机：片小一点（远一点）、转 −9°，从背面看（左右镜像）
            const double dCellFrom = 44.0, dCellSelf = 40.0;
            const QImage imgFrom =
                one.bDots ? dotsImage(9, 7, dCellFrom, 6.0, false) : chessImage(9, 7, dCellFrom, 6.0);
            const QImage imgFront =
                one.bDots ? dotsImage(9, 7, dCellSelf, -9.0, false) : chessImage(9, 7, dCellSelf, -9.0);
            const Image imageGridFrom = toImage(imgFrom);
            const Image imageGridSelf = orient::apply(toImage(imgFront), ImageOrient::LeftRight);
            CameraMap mapGrid;
            QList<QPointF> listGridSelf, listGridFrom;
            QVERIFY2(solveCameraMap(imageGridSelf, imageGridFrom, strKind, QStringLiteral("leftright"), 0.5, mapGrid,
                                    &listGridSelf, &listGridFrom, strErr),
                     qPrintable(strErr));
            QVERIFY2(
                mapGrid.nPoints >= 40 && mapGrid.dRmsPx < 0.3,
                qPrintable(QStringLiteral("%1：%2 点，RMS %3").arg(strKind).arg(mapGrid.nPoints).arg(mapGrid.dRmsPx)));
            QVERIFY(mapGrid.dA * mapGrid.dE - mapGrid.dB * mapGrid.dD < 0);
            QCOMPARE(mapGrid.strPlate, strKind);
            // 20261202 ZJH 交出来的各对点一一对应（第 i 个是片上的同一个点），第一对是来源相机图上最靠左上的（给人核对用）
            QCOMPARE(listGridSelf.size(), mapGrid.nPoints);
            QCOMPARE(listGridFrom.size(), mapGrid.nPoints);
            for (qsizetype i = 0; i < listGridSelf.size(); ++i) {
                const QPointF ptOver = align::mapToSource(mapGrid, listGridSelf[i]);
                QVERIFY(std::hypot(ptOver.x() - listGridFrom[i].x(), ptOver.y() - listGridFrom[i].y()) < 1.0);
                QVERIFY(listGridFrom[i].x() + listGridFrom[i].y() >= listGridFrom[0].x() + listGridFrom[0].y());
            }
            // 20261202 ZJH 真值：片上同一个点（格子坐标 u、v）在两张图里的位置，这台相机的照映射换过去要落在来源相机的那个位置上
            // （片上随便取几个点，不只是格点）
            for (const QPointF& ptUv : {QPointF(0, 0), QPointF(-3.5, 2.25), QPointF(3, -2), QPointF(1.75, 3)}) {
                const QPointF ptInSelf = boardPx(ptUv.x(), ptUv.y(), dCellSelf, -9.0, true);
                const QPointF ptInFrom = boardPx(ptUv.x(), ptUv.y(), dCellFrom, 6.0, false);
                const QPointF ptMapped = align::mapToSource(mapGrid, ptInSelf);
                QVERIFY2(std::hypot(ptMapped.x() - ptInFrom.x(), ptMapped.y() - ptInFrom.y()) < 1.0,
                         qPrintable(QStringLiteral("%1：片上 (%2, %3) 映射过去差 (%4, %5) 像素")
                                        .arg(strKind)
                                        .arg(ptUv.x())
                                        .arg(ptUv.y())
                                        .arg(ptMapped.x() - ptInFrom.x())
                                        .arg(ptMapped.y() - ptInFrom.y())));
            }
            // 20261202 ZJH 两台都从正面看、选“一样”：不带镜像
            CameraMap mapGridSame;
            QVERIFY2(solveCameraMap(toImage(imgFront), imageGridFrom, strKind, QStringLiteral("none"), 0.5, mapGridSame,
                                    nullptr, nullptr, strErr),
                     qPrintable(strErr));
            QVERIFY(mapGridSame.dA * mapGridSame.dE - mapGridSame.dB * mapGridSame.dD > 0);
            // 20261202 ZJH 片没有整块在视野里（这台相机里片比视野大，最外面认出来的点贴着图边）：不认，说清是哪台
            const QImage imgBig = one.bDots ? dotsImage(9, 7, 110.0, 0.0, false) : chessImage(9, 7, 110.0, 0.0);
            CameraMap mapGridBad;
            QVERIFY(!solveCameraMap(toImage(imgBig), imageGridFrom, strKind, QStringLiteral("leftright"), 0.5,
                                    mapGridBad, nullptr, nullptr, strErr));
            QVERIFY2(strErr.contains(QStringLiteral("这台相机")) && strErr.contains(QStringLiteral("没有整块在视野里")),
                     qPrintable(strErr));
            // 20261202 ZJH 两台相机看到的格子数不一样（来源相机拍的是另一块 7 列的片）：不认
            const QImage imgOther = one.bDots ? dotsImage(7, 7, 44.0, 0.0, false) : chessImage(7, 7, 44.0, 0.0);
            QVERIFY(!solveCameraMap(imageGridSelf, toImage(imgOther), strKind, QStringLiteral("leftright"), 0.5,
                                    mapGridBad, nullptr, nullptr, strErr));
            QVERIFY2(strErr.contains(QStringLiteral("格子不一样")), qPrintable(strErr));
            QVERIFY(!mapGridBad.isValid());
            QCOMPARE(mapGrid.strRelation, QStringLiteral("leftright"));  // 20261202 ZJH 这份映射是照它配的，记下
            // 20261202 ZJH 上下相反、转了 180°：这台相机的图是正面那张上下翻 / 转 180°，同样拿片上任取的点核对真值
            for (const ImageOrient eHow : {ImageOrient::UpDown, ImageOrient::Rot180}) {
                CameraMap mapHow;
                QVERIFY2(solveCameraMap(orient::apply(toImage(imgFront), eHow), imageGridFrom, strKind,
                                        orient::name(eHow), 0.5, mapHow, nullptr, nullptr, strErr),
                         qPrintable(strErr));
                QCOMPARE(mapHow.dA * mapHow.dE - mapHow.dB * mapHow.dD < 0, eHow == ImageOrient::UpDown);
                for (const QPointF& ptUv : {QPointF(0, 0), QPointF(-3.5, 2.25), QPointF(3, -2), QPointF(1.75, 3)}) {
                    const QPointF ptInSelf =
                        orient::mapPoint(boardPx(ptUv.x(), ptUv.y(), dCellSelf, -9.0, false), eHow, 800, 600);
                    const QPointF ptInFrom = boardPx(ptUv.x(), ptUv.y(), dCellFrom, 6.0, false);
                    const QPointF ptMapped = align::mapToSource(mapHow, ptInSelf);
                    QVERIFY2(std::hypot(ptMapped.x() - ptInFrom.x(), ptMapped.y() - ptInFrom.y()) < 1.0,
                             qPrintable(QStringLiteral("%1 %2：片上 (%3, %4) 映射过去差 (%5, %6) 像素")
                                            .arg(strKind, orient::name(eHow))
                                            .arg(ptUv.x())
                                            .arg(ptUv.y())
                                            .arg(ptMapped.x() - ptInFrom.x())
                                            .arg(ptMapped.y() - ptInFrom.y())));
                }
            }
            // 20261202 ZJH 评审改：正方的片斜着放（来源相机里转 40°、这台相机里转 50°，两台相机只差 10°）：
            // 两张图各拿片的一条边当列，列行数照样相等、残差照样小，映射却错了 90°——要明确失败，说片斜了
            const QImage imgTilt40 = one.bDots ? dotsImage(7, 7, 44.0, 40.0, false) : chessImage(7, 7, 44.0, 40.0);
            const QImage imgTilt50 = one.bDots ? dotsImage(7, 7, 44.0, 50.0, false) : chessImage(7, 7, 44.0, 50.0);
            CameraMap mapTilt;
            QVERIFY2(!solveCameraMap(toImage(imgTilt50), toImage(imgTilt40), strKind, QStringLiteral("none"), 0.5,
                                     mapTilt, nullptr, nullptr, strErr),
                     qPrintable(QStringLiteral("%1：斜放的正方片不该配得上").arg(strKind)));
            QVERIFY2(strErr.contains(QStringLiteral("行列对不上")) && strErr.contains(QStringLiteral("摆正")),
                     qPrintable(strErr));
            QVERIFY(!mapTilt.isValid());
            // 20261202 ZJH 同一块正方片摆正了（3° 和 13°）就配得上
            const QImage imgFlat3 = one.bDots ? dotsImage(7, 7, 44.0, 3.0, false) : chessImage(7, 7, 44.0, 3.0);
            const QImage imgFlat13 = one.bDots ? dotsImage(7, 7, 44.0, 13.0, false) : chessImage(7, 7, 44.0, 13.0);
            QVERIFY2(solveCameraMap(toImage(imgFlat13), toImage(imgFlat3), strKind, QStringLiteral("none"), 0.5,
                                    mapTilt, nullptr, nullptr, strErr),
                     qPrintable(strErr));
        }
#endif
    }

    void halconPlateUnderChinesePath() {
#ifdef GW_HAVE_HALCON
        if (QString strWhy; !halconRuntimeOk(strWhy)) {
            QSKIP(qPrintable(strWhy));
        }
        using namespace HalconCpp;
        HTuple htOld;
        GetSystem("halcon_dir", &htOld);
        const QString strOld = QString::fromWCharArray(htOld[0].S().TextW());
        QTemporaryDir tmp;
        const QString strRoot = QDir(tmp.path()).filePath(QStringLiteral("观微_标定"));
        QVERIFY(QDir().mkpath(strRoot + QStringLiteral("/calib")));
        QVERIFY(QFile::copy(QDir(strOld).filePath(QStringLiteral("calib/calplate_40mm.cpd")),
                            strRoot + QStringLiteral("/calib/calplate_40mm.cpd")));
        SetSystem("halcon_dir", HTuple(HString(reinterpret_cast<const wchar_t*>(strRoot.utf16()))));
        // 20261128 ZJH 用完改回原来的（后面的用例还要用本机 HALCON 的 calib）
        const auto restore = qScopeGuard(
            [&] { SetSystem("halcon_dir", HTuple(HString(reinterpret_cast<const wchar_t*>(strOld.utf16())))); });
        QCOMPARE(halconPlateFiles(), QStringList{QStringLiteral("calplate_40mm.cpd")});
        QList<boardcalib::GridPoint> listPoints;
        QString strErr;
        QVERIFY2(findHalconPlate(simPlate("calplate_40mm.cpd", 0.075, 12.0, 60, 230),
                                 QStringLiteral("calplate_40mm.cpd"), listPoints, strErr),
                 qPrintable(strErr));
        QVERIFY(listPoints.size() > 100);
#else
        QSKIP("本次构建没带 HALCON");
#endif
    }

    void rejects() {
        QList<QList<QPointF>> listCandidates;
        QString strErr;
        QVERIFY(!findBoardCandidates(Image(), QStringLiteral("chess"), listCandidates, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("没有图")), qPrintable(strErr));
        QImage imgBlank(640, 480, QImage::Format_Grayscale8);
        imgBlank.fill(200);
        QVERIFY(!findBoardCandidates(toImage(imgBlank), QStringLiteral("chess"), listCandidates, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("没找到棋盘格")), qPrintable(strErr));
        QVERIFY(!findBoardCandidates(toImage(imgBlank), QStringLiteral("dots"), listCandidates, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("没找到圆点")), qPrintable(strErr));
        QVERIFY(!findBoardCandidates(toImage(imgBlank), QStringLiteral("qr"), listCandidates, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("不认识")), qPrintable(strErr));
        // 20261126 ZJH 只有 2 × 2 个圆点：找得到点，但排不成 3 列 3 行
        BoardCalib calib;
        QVERIFY(!calibrate(dotsImage(2, 2, 60.0, 0.0, false), QStringLiteral("dots"), 3.0, calib, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("至少要 9 个")), qPrintable(strErr));
        // 20261126 ZJH 方式选错：棋盘格当圆点标、圆点板当棋盘格标，都不能出结果
        // （棋盘格的黑格是方的，圆度不够，不当圆点；要是当了，黑格中心是斜 45° 的格子，间距会错成 √2 倍）
        QVERIFY2(!calibrate(chessImage(10, 8, 50.0, 3.0), QStringLiteral("dots"), 2.0, calib, strErr),
                 qPrintable(QStringLiteral("棋盘格被当成圆点标出了 %1 mm/像素").arg(calib.dMmPerPxX)));
        QVERIFY(!calibrate(dotsImage(9, 7, 60.0, -4.0, false), QStringLiteral("chess"), 3.0, calib, strErr));
    }

    // 20261126 ZJH 交错排的圆点板（下一行错开半个间距）：认不出横平竖直的格子，不能给一个错的像素当量还说标好了（评审发现）
    void staggeredDots() {
        QImage img(800, 600, QImage::Format_Grayscale8);
        img.fill(230);
        {
            QPainter painter(&img);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(30, 30, 30));
            for (int nRow = 0; nRow < 9; ++nRow) {
                for (int nCol = 0; nCol < 10; ++nCol) {
                    painter.drawEllipse(QPointF(110 + nCol * 60.0 + (nRow % 2) * 30.0, 90 + nRow * 51.96), 15, 15);
                }
            }
        }
        BoardCalib calib;
        QString strErr;
        QVERIFY2(!calibrate(img, QStringLiteral("dots"), 3.0, calib, strErr),
                 qPrintable(
                     QStringLiteral("交错排的板标出了 X %1、Y %2 mm/像素").arg(calib.dMmPerPxX).arg(calib.dMmPerPxY)));
        QVERIFY2(strErr.contains(QStringLiteral("横平竖直")), qPrintable(strErr));
    }
};

QTEST_MAIN(TstBoardCalib)
#include "tst_board_calib.moc"
