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

    // 20261126 ZJH 明确失败：空图、一张白图、种类不认识、点太少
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
