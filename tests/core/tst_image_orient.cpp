// 20261127 ZJH 相机的图像方向（docs/18）：左右镜像、上下镜像、转 180° 各种像素格式逐像素对；点、角度怎么跟着换；
// 九点标定、对位标定换到新的图像坐标后同一个东西换出来的毫米不变（和在摆过的图上重新拟合的一样）；
// 改相机方向时标定跟着换、对位目标清掉；方案文件读写（没设的逐字节不变、不认识的明确报）。
#include <QtTest>

#include <QElapsedTimer>
#include <cmath>
#include <limits>

#include "gw/core/Align.h"
#include "gw/core/BlueFilm.h"
#include "gw/core/ImageOrient.h"
#include "gw/core/ModelJson.h"
#include "gw/core/OrderedJson.h"

using namespace gw;

namespace {

constexpr double s_dPi = 3.14159265358979323846;
const QList<ImageOrient> s_listAll{ImageOrient::None, ImageOrient::LeftRight, ImageOrient::UpDown, ImageOrient::Rot180};

// 20261127 ZJH 每个像素的值都不一样的图（行列都认得出来）：值 = 行 × 31 + 列 × 7 + 平面 × 101 + 字节序号 × 13
Image makeImage(int nWidth, int nHeight, PixelFormat eFormat) {
    const int nBpp = bytesPerPixel(eFormat);
    return Image::create(nWidth, nHeight, eFormat, [&](int nPlane, uchar* pPixels, qsizetype nStride) {
        for (int nRow = 0; nRow < nHeight; ++nRow) {
            for (int nCol = 0; nCol < nWidth; ++nCol) {
                for (int nByte = 0; nByte < nBpp; ++nByte) {
                    pPixels[nRow * nStride + nCol * nBpp + nByte] =
                        static_cast<uchar>(nRow * 31 + nCol * 7 + nPlane * 101 + nByte * 13);
                }
            }
        }
    });
}

// 20261127 ZJH 一台转了 dRotDeg 的相机的九点标定真值（同 tst_bluefilm 的真值相机）
CameraCalib makeCalib(int nWidth, int nHeight, double dScale, double dRotDeg) {
    const double dRad = dRotDeg * s_dPi / 180.0;
    CameraCalib calib;
    calib.dA = dScale * std::cos(dRad);
    calib.dB = dScale * std::sin(dRad);
    calib.dD = dScale * std::sin(dRad);
    calib.dE = -dScale * std::cos(dRad);
    calib.dC = -(calib.dA * (nWidth - 1) / 2.0 + calib.dB * (nHeight - 1) / 2.0);
    calib.dF = -(calib.dD * (nWidth - 1) / 2.0 + calib.dE * (nHeight - 1) / 2.0);
    calib.nImageWidth = nWidth;
    calib.nImageHeight = nHeight;
    calib.strTime = QStringLiteral("2026-11-27T09:00:00");
    return calib;
}

QPointF toMm(const CameraCalib& calib, const QPointF& ptPx) {
    return {calib.dA * ptPx.x() + calib.dB * ptPx.y() + calib.dC, calib.dD * ptPx.x() + calib.dE * ptPx.y() + calib.dF};
}

double dist(const QPointF& a, const QPointF& b) {
    return std::hypot(a.x() - b.x(), a.y() - b.y());
}

// 20261127 ZJH 解析一段 JSON（都是软件自己写出来的，解析不了就是用例写错了）
JsonNode parsed(const QByteArray& baText) {
    JsonNode node;
    JsonParseError err;
    if (!parseJson(baText, node, err)) {
        qWarning().noquote() << "JSON 解析不了：" << err.strMessage << err.nLine << err.nColumn;
    }
    return node;
}

// 20261127 ZJH 一台相机、一个对位拍照位的最小方案
Project makeProject() {
    Project project;
    project.strName = QStringLiteral("方向");
    project.nNextId = 20;
    Camera camera;
    camera.nId = 1;
    camera.strName = QStringLiteral("相机1");
    camera.strKind = QStringLiteral("sim");
    Camera camera2 = camera;
    camera2.nId = 7;
    camera2.strName = QStringLiteral("相机2");
    project.listCameras = {camera, camera2};
    Station station;
    station.nId = 2;
    station.strName = QStringLiteral("工位1");
    Shot shot;
    shot.nId = 3;
    shot.strName = QStringLiteral("拍照位1");
    shot.nNo = 1;
    shot.strPieces = QStringLiteral("align");
    shot.acquire.listCameraIds = {1};
    shot.listTools = {{4, QStringLiteral("source"), QStringLiteral("图像源")},
                      {5, QStringLiteral("shape"), QStringLiteral("Mark")}};
    Shot shot2 = shot;
    shot2.nId = 8;
    shot2.nNo = 2;
    shot2.strName = QStringLiteral("拍照位2");
    shot2.acquire.listCameraIds = {7};
    shot2.listTools = {{9, QStringLiteral("source"), QStringLiteral("图像源")},
                       {10, QStringLiteral("shape"), QStringLiteral("Mark")}};
    station.listShots = {shot, shot2};
    project.listStations = {station};
    return project;
}

}  // namespace

class TstImageOrient : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261127 ZJH 各种像素格式：摆过以后每个像素都在该在的位置（宽不是 4 的倍数，行尾有填充）；不变时是同一块像素
    void pixelsLandWhereTheyShould() {
        for (PixelFormat eFormat : {PixelFormat::Mono8, PixelFormat::Mono16, PixelFormat::Float32, PixelFormat::Rgb8,
                                    PixelFormat::Rgb8Planar}) {
            const Image img = makeImage(7, 5, eFormat);
            const int nBpp = bytesPerPixel(eFormat);
            for (ImageOrient eOrient : s_listAll) {
                const Image imgOut = orient::apply(img, eOrient);
                QCOMPARE(imgOut.width(), 7);
                QCOMPARE(imgOut.height(), 5);
                QCOMPARE(imgOut.format(), eFormat);
                QCOMPARE(imgOut.sharesBufferWith(img), eOrient == ImageOrient::None);
                for (int nPlane = 0; nPlane < img.planeCount(); ++nPlane) {
                    for (int nRow = 0; nRow < 5; ++nRow) {
                        for (int nCol = 0; nCol < 7; ++nCol) {
                            const QPointF ptNew = orient::mapPoint(QPointF(nCol, nRow), eOrient, 7, 5);
                            const uchar* pSrc = img.constScanLine(nRow, nPlane) + nCol * nBpp;
                            const uchar* pDst = imgOut.constScanLine(static_cast<int>(ptNew.y()), nPlane) +
                                                static_cast<int>(ptNew.x()) * nBpp;
                            QVERIFY2(std::memcmp(pSrc, pDst, static_cast<size_t>(nBpp)) == 0,
                                     qPrintable(QStringLiteral("格式 %1 方向 %2 平面 %3 行 %4 列 %5")
                                                    .arg(static_cast<int>(eFormat))
                                                    .arg(orient::name(eOrient))
                                                    .arg(nPlane)
                                                    .arg(nRow)
                                                    .arg(nCol)));
                        }
                    }
                }
            }
        }
        // 20261127 ZJH 具体的一个像素：7 × 5 的图左上角 (0, 0) 左右镜像到 (6, 0)、上下镜像到 (0, 4)、转 180° 到 (6, 4)
        QCOMPARE(orient::mapPoint({0, 0}, ImageOrient::LeftRight, 7, 5), QPointF(6, 0));
        QCOMPARE(orient::mapPoint({0, 0}, ImageOrient::UpDown, 7, 5), QPointF(0, 4));
        QCOMPARE(orient::mapPoint({0, 0}, ImageOrient::Rot180, 7, 5), QPointF(6, 4));
        QVERIFY(orient::apply(Image(), ImageOrient::Rot180).isNull());  // 20261127 ZJH 空图还是空图
    }

    // 20261127 ZJH 花多少时间：500 万像素（2448 × 2048）的灰度图、彩色图各摆 10 次取最快的一次，写进输出；
    // 每张都要在 100 ms 以内（取图那一层每拍都过，不能拖节拍）
    void fastEnough() {
        for (PixelFormat eFormat : {PixelFormat::Mono8, PixelFormat::Rgb8}) {
            const Image img = makeImage(2448, 2048, eFormat);
            for (ImageOrient eOrient : {ImageOrient::LeftRight, ImageOrient::UpDown, ImageOrient::Rot180}) {
                qint64 nBestUs = std::numeric_limits<qint64>::max();
                for (int i = 0; i < 10; ++i) {
                    QElapsedTimer timer;
                    timer.start();
                    const Image imgOut = orient::apply(img, eOrient);
                    nBestUs = std::min(nBestUs, timer.nsecsElapsed() / 1000);
                    QVERIFY(!imgOut.isNull());
                }
                qInfo().noquote() << QStringLiteral("%1 %2：%3 ms")
                                         .arg(eFormat == PixelFormat::Mono8 ? QStringLiteral("灰度")
                                                                            : QStringLiteral("彩色"),
                                              orient::label(eOrient))
                                         .arg(nBestUs / 1000.0, 0, 'f', 2);
#ifdef QT_NO_DEBUG
                QVERIFY2(nBestUs < 100000,
                         qPrintable(QString::number(nBestUs)));  // 20261127 ZJH 调试版不卡时间（没优化）
#endif
            }
        }
    }

    // 20261127 ZJH 摆两次：左右再上下 = 转 180°；同一种摆两次回到原图；between 说的就是“还差哪一种”
    void composes() {
        const Image img = makeImage(9, 6, PixelFormat::Mono8);
        QVERIFY(orient::apply(orient::apply(img, ImageOrient::LeftRight), ImageOrient::UpDown) ==
                orient::apply(img, ImageOrient::Rot180));
        for (ImageOrient eFrom : s_listAll) {
            QVERIFY(orient::apply(orient::apply(img, eFrom), eFrom) == img);
            for (ImageOrient eTo : s_listAll) {
                const ImageOrient eDelta = orient::between(eFrom, eTo);
                QVERIFY2(orient::apply(orient::apply(img, eFrom), eDelta) == orient::apply(img, eTo),
                         qPrintable(orient::name(eFrom) + QStringLiteral(" -> ") + orient::name(eTo)));
            }
        }
        // 20261127 ZJH 名字：四种，来回对得上；不认识的说不认识
        QCOMPARE(orient::names().size(), 4);
        for (ImageOrient eOrient : s_listAll) {
            bool bKnown = false;
            QCOMPARE(orient::fromName(orient::name(eOrient), &bKnown), eOrient);
            QVERIFY(bKnown);
            QVERIFY(!orient::label(eOrient).isEmpty());
        }
        bool bKnown = true;
        QCOMPARE(orient::fromName(QStringLiteral("rot90"), &bKnown), ImageOrient::None);
        QVERIFY(!bKnown);
    }

    // 20261127 ZJH 角度：图里的方向在（列, 行）里是 (cos, −sin)，摆过以后的角度就是这个方向跟着点一起搬过去的角度
    void anglesFollow() {
        for (ImageOrient eOrient : s_listAll) {
            for (double dDeg : {0.0, 30.0, 90.0, 135.0, 180.0, -60.0, -179.0}) {
                const double dRad = dDeg * s_dPi / 180.0;
                const QPointF ptFrom(100, 80);
                const QPointF ptTo = ptFrom + QPointF(std::cos(dRad), -std::sin(dRad)) * 10.0;
                const QPointF ptFromNew = orient::mapPoint(ptFrom, eOrient, 400, 300);
                const QPointF ptToNew = orient::mapPoint(ptTo, eOrient, 400, 300);
                const double dWant =
                    std::atan2(-(ptToNew.y() - ptFromNew.y()), ptToNew.x() - ptFromNew.x()) * 180.0 / s_dPi;
                const double dGot = orient::mapAngle(dDeg, eOrient);
                QVERIFY2(dGot > -180.0 && dGot <= 180.0, qPrintable(QString::number(dGot)));
                double dDiff = std::fmod(std::abs(dGot - dWant), 360.0);
                dDiff = std::min(dDiff, 360.0 - dDiff);
                QVERIFY2(dDiff < 1e-9, qPrintable(QStringLiteral("%1 %2°：%3 应为 %4")
                                                      .arg(orient::name(eOrient))
                                                      .arg(dDeg)
                                                      .arg(dGot)
                                                      .arg(dWant)));
            }
        }
    }

    // 20261127 ZJH 九点标定换到摆过的图上：图上同一个东西（原来在 p，摆过以后在 p'）换出来的毫米一样；
    // 视野中心还是 (0, 0)；和拿摆过以后的九个点重新拟合出来的系数一样；标定页上的九个点跟着换；再摆回去回到原样
    void cameraCalibFollows() {
        const int nW = 1000;
        const int nH = 800;
        const CameraCalib calibTrue = makeCalib(nW, nH, 0.01, 17.0);
        // 20261127 ZJH 九个点：平台走 3 × 3，Mark 在图里的位置按真值反算（相机固定看平台：Mark 的毫米 = −轴位）
        QList<CalibPoint> listPoints;
        const double dDet = calibTrue.dA * calibTrue.dE - calibTrue.dB * calibTrue.dD;
        for (int i = 0; i < 9; ++i) {
            CalibPoint point;
            point.dTargetX = point.dAxisX = (i % 3 - 1) * 2.0;
            point.dTargetY = point.dAxisY = (i / 3 - 1) * 2.0;
            const QPointF ptMm(-point.dAxisX - calibTrue.dC, -point.dAxisY - calibTrue.dF);
            point.dPxX = (calibTrue.dE * ptMm.x() - calibTrue.dB * ptMm.y()) / dDet;
            point.dPxY = (-calibTrue.dD * ptMm.x() + calibTrue.dA * ptMm.y()) / dDet;
            listPoints.append(point);
        }
        CameraCalib calibFit;
        QString strErr;
        QVERIFY2(bluefilm::fitCalib(listPoints, nW, nH, 0.5, calibFit, strErr), qPrintable(strErr));
        calibFit.strTime =
            QStringLiteral("2026-11-27T09:00:00");  // 20261127 ZJH 时间由调用的人填（有时间才算做过标定）
        QCOMPARE(calibFit.listPoints.size(), 9);
        for (ImageOrient eOrient : s_listAll) {
            CameraCalib calibNew = calibFit;
            QVERIFY(orient::reorient(calibNew, eOrient));
            // 20261127 ZJH 同一个东西换出来的毫米一样
            for (const QPointF& ptPx : {QPointF(0, 0), QPointF(999, 799), QPointF(123.4, 567.8), QPointF(700, 20)}) {
                const double dErr = dist(toMm(calibFit, ptPx), toMm(calibNew, orient::mapPoint(ptPx, eOrient, nW, nH)));
                QVERIFY2(dErr < 1e-9, qPrintable(QStringLiteral("%1 差 %2 mm").arg(orient::name(eOrient)).arg(dErr)));
            }
            QVERIFY(dist(toMm(calibNew, QPointF((nW - 1) / 2.0, (nH - 1) / 2.0)), QPointF(0, 0)) < 1e-9);
            // 20261127 ZJH 镜像一次，换算的行列式变号（图的左右手换了）；转 180° 不变号
            const double dDetNew = calibNew.dA * calibNew.dE - calibNew.dB * calibNew.dD;
            const bool bMirror = eOrient == ImageOrient::LeftRight || eOrient == ImageOrient::UpDown;
            QCOMPARE(dDetNew * dDet < 0, bMirror);
            // 20261127 ZJH 九个点跟着换；拿它们重新拟合，系数和换出来的一样
            QCOMPARE(calibNew.listPoints.size(), 9);
            for (int i = 0; i < 9; ++i) {
                const QPointF ptWant =
                    orient::mapPoint({calibFit.listPoints[i].dPxX, calibFit.listPoints[i].dPxY}, eOrient, nW, nH);
                QVERIFY(dist({calibNew.listPoints[i].dPxX, calibNew.listPoints[i].dPxY}, ptWant) < 1e-9);
            }
            CameraCalib calibRefit;
            QVERIFY2(bluefilm::fitCalib(calibNew.listPoints, nW, nH, 0.5, calibRefit, strErr), qPrintable(strErr));
            QVERIFY(std::abs(calibRefit.dA - calibNew.dA) < 1e-9 && std::abs(calibRefit.dB - calibNew.dB) < 1e-9 &&
                    std::abs(calibRefit.dC - calibNew.dC) < 1e-7 && std::abs(calibRefit.dD - calibNew.dD) < 1e-9 &&
                    std::abs(calibRefit.dE - calibNew.dE) < 1e-9 && std::abs(calibRefit.dF - calibNew.dF) < 1e-7);
            // 20261127 ZJH 再摆一次回到原样
            QVERIFY(orient::reorient(calibNew, eOrient));
            QVERIFY(std::abs(calibNew.dA - calibFit.dA) < 1e-12 && std::abs(calibNew.dB - calibFit.dB) < 1e-12 &&
                    std::abs(calibNew.dC - calibFit.dC) < 1e-9 && std::abs(calibNew.dD - calibFit.dD) < 1e-12 &&
                    std::abs(calibNew.dE - calibFit.dE) < 1e-12 && std::abs(calibNew.dF - calibFit.dF) < 1e-9);
        }
        // 20261127 ZJH 标定时图多大没记：换不了（调用的人清掉）；没做过标定的不用换
        CameraCalib calibNoSize = calibFit;
        calibNoSize.nImageWidth = 0;
        QVERIFY(!orient::reorient(calibNoSize, ImageOrient::Rot180));
        QVERIFY(orient::reorient(calibNoSize, ImageOrient::None));
        CameraCalib calibEmpty;
        QVERIFY(orient::reorient(calibEmpty, ImageOrient::Rot180));
        QCOMPARE(calibEmpty, CameraCalib{});
    }

    // 20261127 ZJH 对位标定同理：位置、方向换到平台坐标都不变；θ 方向不动；各点的位置和 Mark 的角度跟着换
    void alignCalibFollows() {
        AlignCalib calib;
        calib.dA = 0.0099;
        calib.dB = 0.0003;
        calib.dC = -41.25;
        calib.dD = 0.0003;
        calib.dE = -0.0099;
        calib.dF = 37.5;
        calib.nThetaSign = -1;
        calib.nImageWidth = 1000;
        calib.nImageHeight = 800;
        calib.strTime = QStringLiteral("2026-11-27T09:00:00");
        AlignCalibPoint point;
        point.dPxX = 120.5;
        point.dPxY = 640.25;
        point.dPxAngle = 20.0;
        calib.listPoints = {point};
        for (ImageOrient eOrient : s_listAll) {
            AlignCalib calibNew = calib;
            QVERIFY(orient::reorient(calibNew, eOrient));
            QVERIFY(calibNew.isValid());
            QCOMPARE(calibNew.nThetaSign, -1);
            for (const QPointF& ptPx : {QPointF(0, 0), QPointF(999, 799), QPointF(321.5, 77.25)}) {
                const double dErr = dist(align::pixelToStage(calib, ptPx),
                                         align::pixelToStage(calibNew, orient::mapPoint(ptPx, eOrient, 1000, 800)));
                QVERIFY2(dErr < 1e-9, qPrintable(QStringLiteral("%1 差 %2 mm").arg(orient::name(eOrient)).arg(dErr)));
            }
            for (double dDeg : {0.0, 45.0, -100.0}) {
                double dDiff = std::abs(align::pixelAngleToStage(calib, dDeg) -
                                        align::pixelAngleToStage(calibNew, orient::mapAngle(dDeg, eOrient)));
                dDiff = std::min(dDiff, 360.0 - dDiff);
                QVERIFY2(dDiff < 1e-9,
                         qPrintable(QStringLiteral("%1 %2° 差 %3°").arg(orient::name(eOrient)).arg(dDeg).arg(dDiff)));
            }
            const QPointF ptWant = orient::mapPoint({120.5, 640.25}, eOrient, 1000, 800);
            QVERIFY(dist({calibNew.listPoints[0].dPxX, calibNew.listPoints[0].dPxY}, ptWant) < 1e-9);
            QCOMPARE(calibNew.listPoints[0].dPxAngle, orient::mapAngle(20.0, eOrient));
        }
        AlignCalib calibNoSize = calib;
        calibNoSize.nImageHeight = 0;
        QVERIFY(!orient::reorient(calibNoSize, ImageOrient::UpDown));
    }

    // 20261127 ZJH 改一台相机的方向：方向记下；它的两份标定换过去（换不了的清掉）；用到它的对位目标清掉，
    // 别的相机的标定、别的拍照位的目标不动；方向没变什么都不动；相机不存在、方向不认识明确报
    void changeCameraUpdatesDocument() {
        Document doc;
        doc.project = makeProject();
        doc.project.listCameras[0].calib = makeCalib(1000, 800, 0.01, 5.0);
        doc.project.listCameras[0].align.dA = 0.01;
        doc.project.listCameras[0].align.dE = -0.01;
        doc.project.listCameras[0].align.nImageWidth = 0;  // 20261127 ZJH 这份对位标定没记图多大：换不了
        doc.project.listCameras[0].align.strTime = QStringLiteral("2026-11-27T09:00:00");
        doc.project.listCameras[1].calib = makeCalib(1000, 800, 0.02, -3.0);
        // 20261127 ZJH 两台相机的标定 Mark 都训练过
        const JsonNode jsonTrained = JsonNode::object({{QStringLiteral("trained"), JsonNode::boolean(true)}});
        doc.project.listCameras[0].jsonCalibMark = jsonTrained;
        doc.project.listCameras[1].jsonCalibMark = jsonTrained;
        // 20261127 ZJH 第三个拍照位按相机分段：相机 1 一段（图像源 12、轮廓匹配 13），相机 2 一段（图像源 14、轮廓匹配 15），判定 16
        Shot shotSeg = doc.project.listStations[0].listShots[0];
        shotSeg.nId = 11;
        shotSeg.nNo = 3;
        shotSeg.strName = QStringLiteral("拍照位3");
        shotSeg.strPieces = QStringLiteral("single");
        shotSeg.acquire.listCameraIds = {1, 7};
        shotSeg.listTools = {{12, QStringLiteral("source"), QStringLiteral("图像源1")},
                             {13, QStringLiteral("shape"), QStringLiteral("件1")},
                             {14, QStringLiteral("source"), QStringLiteral("图像源2")},
                             {15, QStringLiteral("shape"), QStringLiteral("件2")},
                             {16, QStringLiteral("judge"), QStringLiteral("判定")}};
        doc.project.listStations[0].listShots.append(shotSeg);
        for (int nRecipeNo : {1, 2}) {
            Recipe recipe;
            recipe.nNo = nRecipeNo;
            recipe.strName = QStringLiteral("品种%1").arg(nRecipeNo);
            AlignTarget target;
            target.nToolId = 5;
            target.nCameraId = 1;
            target.dPxX = 100;
            target.dPxY = 200;
            recipe.mapAligns[3].listTargets = {target};
            recipe.mapAligns[3].strTaughtTime = QStringLiteral("2026-11-27T09:10:00");
            recipe.mapAligns[3].dTolX = 0.02;
            target.nToolId = 10;
            target.nCameraId = 7;
            recipe.mapAligns[8].listTargets = {target};
            recipe.mapAligns[8].strTaughtTime = QStringLiteral("2026-11-27T09:11:00");
            // 20261127 ZJH 训练过的模板：工具 5（相机 1，带一个多模板）、10（相机 2）、13（分段里相机 1 那段）、15（相机 2 那段）
            JsonNode jsonMulti = jsonTrained;
            jsonMulti.set(QStringLiteral("otherModels"), JsonNode::array({jsonTrained}));
            recipe.mapToolParams[5] = jsonMulti;
            recipe.mapToolParams[10] = jsonTrained;
            recipe.mapToolParams[12] = JsonNode::object({{QStringLiteral("camera"), JsonNode::number(1)}});
            recipe.mapToolParams[13] = jsonTrained;
            recipe.mapToolParams[14] = JsonNode::object({{QStringLiteral("camera"), JsonNode::number(7)}});
            recipe.mapToolParams[15] = jsonTrained;
            doc.mapRecipes.insert(nRecipeNo, recipe);
        }
        const Document docBefore = doc;
        orient::ChangeNotes notes;
        QString strWhy;
        // 20261127 ZJH 方向没变：什么都不动
        QVERIFY(orient::changeCamera(doc, 1, QStringLiteral("none"), notes, strWhy));
        QCOMPARE(doc, docBefore);
        QVERIFY(notes.text().isEmpty());
        // 20261127 ZJH 不认识的方向、不存在的相机
        QVERIFY(!orient::changeCamera(doc, 1, QStringLiteral("rot90"), notes, strWhy));
        QVERIFY2(strWhy.contains(QStringLiteral("不认识")), qPrintable(strWhy));
        QVERIFY(!orient::changeCamera(doc, 99, QStringLiteral("rot180"), notes, strWhy));
        QVERIFY2(strWhy.contains(QStringLiteral("相机不存在")), qPrintable(strWhy));
        QCOMPARE(doc, docBefore);
        // 20261127 ZJH 相机 1 改成左右镜像
        QVERIFY2(orient::changeCamera(doc, 1, QStringLiteral("leftright"), notes, strWhy), qPrintable(strWhy));
        const Camera& camera = doc.project.listCameras[0];
        QCOMPARE(camera.strOrient, QStringLiteral("leftright"));
        QVERIFY(notes.bCalibConverted && !notes.bCalibCleared && !notes.bAlignConverted && notes.bAlignCleared);
        QCOMPARE(notes.nUntaught, 2);  // 20261127 ZJH 两个品种各一处
        QVERIFY(camera.calib.isValid());
        QVERIFY(dist(toMm(docBefore.project.listCameras[0].calib, {10, 20}), toMm(camera.calib, {989, 20})) < 1e-9);
        QCOMPARE(camera.align, AlignCalib{});
        QCOMPARE(doc.project.listCameras[1], docBefore.project.listCameras[1]);  // 20261127 ZJH 相机 2 不动
        for (int nRecipeNo : {1, 2}) {
            const Recipe& recipe = doc.mapRecipes[nRecipeNo];
            QVERIFY(!recipe.mapAligns[3].isTaught());
            QVERIFY(recipe.mapAligns[3].strTaughtTime.isEmpty());
            QCOMPARE(recipe.mapAligns[3].dTolX, 0.02);  // 20261127 ZJH 容差是人填的，留着
            QCOMPARE(recipe.mapAligns[8], docBefore.mapRecipes[nRecipeNo].mapAligns[8]);
            // 20261127 ZJH 相机 1 的图上的模板标成没训练（多模板里的也标），相机 2 的（含分段里它那一段）不动
            const auto trained = [&](int nToolId) {
                return recipe.mapToolParams[nToolId].find(QStringLiteral("trained"))->toBool();
            };
            QVERIFY(!trained(5) && !trained(13));
            QVERIFY(!recipe.mapToolParams[5]
                         .find(QStringLiteral("otherModels"))
                         ->items()[0]
                         .find(QStringLiteral("trained"))
                         ->toBool());
            QVERIFY(trained(10) && trained(15));
            QCOMPARE(recipe.mapToolParams[12], docBefore.mapRecipes[nRecipeNo].mapToolParams[12]);
        }
        QCOMPARE(notes.nUntrained,
                 2 * 3 + 1);  // 20261127 ZJH 每个品种 3 个（工具 5 两个、工具 13 一个），加相机 1 的标定 Mark
        QVERIFY(!camera.jsonCalibMark.find(QStringLiteral("trained"))->toBool());
        QVERIFY(doc.project.listCameras[1].jsonCalibMark.find(QStringLiteral("trained"))->toBool());
        const QString strText = notes.text();
        QVERIFY2(strText.contains(QStringLiteral("九点标定已经换到新的图像坐标")) &&
                     strText.contains(QStringLiteral("对位标定换不过去")) &&
                     strText.contains(QStringLiteral("对位目标清掉了 2 处")) &&
                     strText.contains(QStringLiteral("7 个模板标成了没训练")),
                 qPrintable(strText));
        // 20261127 ZJH 再改成转 180°：从左右镜像到转 180° 只差上下一翻
        QVERIFY(orient::changeCamera(doc, 1, QStringLiteral("rot180"), notes, strWhy));
        QVERIFY(dist(toMm(docBefore.project.listCameras[0].calib, {10, 20}),
                     toMm(doc.project.listCameras[0].calib, {989, 779})) < 1e-9);
        QCOMPARE(notes.nUntaught, 0);   // 20261127 ZJH 已经没有示教过的了
        QCOMPARE(notes.nUntrained, 0);  // 20261127 ZJH 也没有训练过的了
    }

    // 20261127 ZJH 方案文件：没设方向的不写这一项（老方案逐字节不变）；设了的读写往返；写了不认识的方向读不进来
    void projectFileRoundTrip() {
        Project project = makeProject();
        const QByteArray baPlain = projectToBytes(project);
        QVERIFY(!baPlain.contains("orient"));
        project.listCameras[1].strOrient = QStringLiteral("rot180");
        const QByteArray baOrient = projectToBytes(project);
        QVERIFY(baOrient.contains("\"orient\": \"rot180\"") || baOrient.contains("\"orient\":\"rot180\""));
        Project projectBack;
        QString strErr;
        QVERIFY2(projectFromJson(parsed(baOrient), projectBack, strErr), qPrintable(strErr));
        QCOMPARE(projectBack.listCameras[0].strOrient, QStringLiteral("none"));
        QCOMPARE(projectBack.listCameras[1].strOrient, QStringLiteral("rot180"));
        QCOMPARE(projectToBytes(projectBack), baOrient);
        QByteArray baBad = baOrient;
        baBad.replace("rot180", "rot90");
        QVERIFY(!projectFromJson(parsed(baBad), projectBack, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("相机 2")), qPrintable(strErr));
    }
};

QTEST_GUILESS_MAIN(TstImageOrient)
#include "tst_image_orient.moc"
