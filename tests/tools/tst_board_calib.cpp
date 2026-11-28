// 20261126 ZJH 标定板手动标定（用户 2026-11-26 定：棋盘格、圆点；只出像素当量和残差）：
// 画一张已知比例的标定板，找点（HALCON）、排格子、拟合，像素当量和真值比；板歪一点、黑底白点、板外有杂物都要对；
// 空图、种类不认识明确说原因。本机没有 HALCON 时跳过。
#include <QtTest>

#include <QImage>
#include <QPainter>
#include <cmath>

#include "gw/core/BoardCalib.h"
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
