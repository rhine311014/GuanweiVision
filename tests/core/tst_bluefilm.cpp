// 20261126 ZJH 蓝膜内核用例（docs/09 第 11 节）：标定换算、九点拟合、找角上那颗、三点定阵列和核对、取料顺序、
// 取料状态（隐式确认、取失败、取完了、阵列没定好）、断电续取的落盘文件、整片结果文件、方案和品种文件的读写
#include <QtTest>

#include <cmath>

#include "gw/core/BlueFilm.h"
#include "gw/core/BoardCalib.h"
#include "gw/core/ModelJson.h"
#include "gw/core/PlcMap.h"
#include "gw/core/PlcSettings.h"
#include "gw/core/ProjectStore.h"

using namespace gw;
using namespace gw::bluefilm;

namespace {

constexpr double s_dPi = 3.14159265358979323846;
constexpr int s_nW = 1000;         // 20261126 ZJH 图宽
constexpr int s_nH = 800;          // 20261126 ZJH 图高
constexpr double s_dScale = 0.01;  // 20261126 ZJH 每像素多少毫米

double dist(const QPointF& a, const QPointF& b) {
    return std::hypot(a.x() - b.x(), a.y() - b.y());
}

// 20261126 ZJH 真值相机：图像行向下、机台 Y 向上，相机相对机台转 dRotDeg（逆时针）
// 相对视野中心的 mm = 转(dRotDeg) · ((列 − cx) · s, −(行 − cy) · s)
struct TrueCamera {
    double dRotDeg = 0;
    QPointF toRel(const QPointF& ptPx) const {
        const double dRad = dRotDeg * s_dPi / 180.0;
        const double dX = (ptPx.x() - (s_nW - 1) / 2.0) * s_dScale;
        const double dY = -(ptPx.y() - (s_nH - 1) / 2.0) * s_dScale;
        return {std::cos(dRad) * dX - std::sin(dRad) * dY, std::sin(dRad) * dX + std::cos(dRad) * dY};
    }
    QPointF toPx(const QPointF& ptRel) const {
        const double dRad = dRotDeg * s_dPi / 180.0;
        const double dX = std::cos(dRad) * ptRel.x() + std::sin(dRad) * ptRel.y();
        const double dY = -std::sin(dRad) * ptRel.x() + std::cos(dRad) * ptRel.y();
        return {(s_nW - 1) / 2.0 + dX / s_dScale, (s_nH - 1) / 2.0 - dY / s_dScale};
    }
    // 20261126 ZJH 方案里的相机：标定直接照真值填
    Camera camera(double dNozzleX = 0, double dNozzleY = 0) const {
        const double dRad = dRotDeg * s_dPi / 180.0;
        Camera cam;
        cam.nId = 1;
        cam.strName = QStringLiteral("相机1");
        cam.calib.dA = s_dScale * std::cos(dRad);
        cam.calib.dB = s_dScale * std::sin(dRad);
        cam.calib.dD = s_dScale * std::sin(dRad);
        cam.calib.dE = -s_dScale * std::cos(dRad);
        cam.calib.dC = -(cam.calib.dA * (s_nW - 1) / 2.0 + cam.calib.dB * (s_nH - 1) / 2.0);
        cam.calib.dF = -(cam.calib.dD * (s_nW - 1) / 2.0 + cam.calib.dE * (s_nH - 1) / 2.0);
        cam.calib.nImageWidth = s_nW;
        cam.calib.nImageHeight = s_nH;
        cam.calib.strTime = QStringLiteral("2026-11-26T10:00:00");
        cam.dNozzleX = dNozzleX;
        cam.dNozzleY = dNozzleY;
        return cam;
    }
};

// 20261126 ZJH 走九点：Mark 固定在机台 ptMark，相机中心就在轴位上；返回每点的实到轴位和 Mark 在图里的位置
QList<CalibPoint> ninePoints(const TrueCamera& cam, const QPointF& ptStart, double dStep, const QPointF& ptMark) {
    QList<CalibPoint> listPoints;
    for (const QPointF& ptTarget : ninePointTargets(ptStart, dStep)) {
        const QPointF ptPx = cam.toPx(ptMark - ptTarget);
        listPoints.append({ptTarget.x(), ptTarget.y(), ptTarget.x(), ptTarget.y(), ptPx.x(), ptPx.y(), 0});
    }
    return listPoints;
}

// 20261126 ZJH 阵列第 1 行第 1 列在哪个角、一行沿哪个轴 → 列号增大、行号增大的方向（用例里单独写一张表，不用被测的函数）
struct Layout {
    const char* pOrigin;
    bool bAlongX;
    QPointF ptCol;
    QPointF ptRow;
};
const Layout s_arrLayouts[] = {
    {"ul", true, {1, 0}, {0, -1}}, {"ur", true, {-1, 0}, {0, -1}}, {"ll", true, {1, 0}, {0, 1}},
    {"lr", true, {-1, 0}, {0, 1}}, {"ul", false, {0, -1}, {1, 0}}, {"ur", false, {0, -1}, {-1, 0}},
    {"ll", false, {0, 1}, {1, 0}}, {"lr", false, {0, 1}, {-1, 0}},
};

QPointF rotated(const QPointF& pt, double dDeg) {
    const double dRad = dDeg * s_dPi / 180.0;
    return {std::cos(dRad) * pt.x() - std::sin(dRad) * pt.y(), std::sin(dRad) * pt.x() + std::cos(dRad) * pt.y()};
}

// 20261126 ZJH 一片真的阵列：第 r 行第 c 列的机台位置
struct TrueArray {
    int nRows = 4;
    int nCols = 5;
    double dPitchRow = 1.0;
    double dPitchCol = 1.2;
    QPointF ptFirst{30, 40};
    QPointF ptCol{1, 0};
    QPointF ptRow{0, -1};
    double dTiltDeg = 0;
    QPointF at(int nRow, int nCol) const {
        return ptFirst + rotated(ptCol, dTiltDeg) * ((nCol - 1) * dPitchCol) +
               rotated(ptRow, dTiltDeg) * ((nRow - 1) * dPitchRow);
    }
    ArrayRecipe recipe(const char* pOrigin = "ul", bool bAlongX = true) const {
        ArrayRecipe r;
        r.nRows = nRows;
        r.nCols = nCols;
        r.dPitchRow = dPitchRow;
        r.dPitchCol = dPitchCol;
        r.strOrigin = QString::fromLatin1(pOrigin);
        r.bRowsAlongX = bAlongX;
        return r;
    }
    // 20261126 ZJH 角 k 是第几行第几列
    std::pair<int, int> cornerCell(int nCorner) const {
        return {nCorner >= 3 ? nRows : 1, nCorner % 2 == 0 ? nCols : 1};
    }
    // 20261126 ZJH 相机在 ptAxis 时图里看得到的晶粒（图像坐标）；pIndexOut 给出角 nCorner 那颗是第几个
    QList<QPointF> visible(const TrueCamera& cam, const QPointF& ptAxis, int nCorner, int* pIndexOut) const {
        QList<QPointF> listPx;
        const auto [nCornerRow, nCornerCol] = cornerCell(nCorner);
        for (int r = 1; r <= nRows; ++r) {
            for (int c = 1; c <= nCols; ++c) {
                const QPointF ptPx = cam.toPx(at(r, c) - ptAxis);
                if (ptPx.x() < 20 || ptPx.y() < 20 || ptPx.x() > s_nW - 21 || ptPx.y() > s_nH - 21) {
                    continue;  // 20261126 ZJH 出了视野（靠边 20 像素的找不到）
                }
                if (r == nCornerRow && c == nCornerCol && pIndexOut) {
                    *pIndexOut = static_cast<int>(listPx.size());
                }
                listPx.append(ptPx);
            }
        }
        return listPx;
    }
};

// 20261126 ZJH 解析一段 JSON（用例里的都是软件自己写出来的，解析不了就是用例写错了）
JsonNode parsed(const QByteArray& baText) {
    JsonNode node;
    JsonParseError err;
    if (!parseJson(baText, node, err)) {
        qWarning().noquote() << "JSON 解析不了：" << err.strMessage << err.nLine << err.nColumn;
    }
    return node;
}

// 20261126 ZJH 四个角的真值（吸嘴偏移为 0 时的吸嘴轴位）
QMap<int, QPointF> trueCorners(const TrueArray& arr) {
    return {{1, arr.at(1, 1)}, {2, arr.at(1, arr.nCols)}, {3, arr.at(arr.nRows, 1)}, {4, arr.at(arr.nRows, arr.nCols)}};
}

// 20261126 ZJH 一片定好的阵列（2 行 3 列，6 颗）
Wafer readyWafer(const QString& strId = QStringLiteral("W001")) {
    TrueArray arr;
    arr.nRows = 2;
    arr.nCols = 3;
    Wafer wafer;
    wafer.begin(strId, QDateTime(QDate(2026, 11, 26), QTime(9, 0, 0)), 1, arr.recipe(), ArraySetting{});
    const QMap<int, QPointF> mapCorners = trueCorners(arr);
    for (auto it = mapCorners.cbegin(); it != mapCorners.cend(); ++it) {
        wafer.setCorner(it.key(), it.value());
    }
    return wafer;
}

}  // namespace

class TestBlueFilm : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261126 ZJH 九点目标：3 × 3、步长对、第 5 个就是起点、相邻两点只动一个轴
    void nineTargets() {
        const QList<QPointF> listTargets = ninePointTargets({10, 40}, 2.0);
        QCOMPARE(listTargets.size(), 9);
        QCOMPARE(listTargets[4], QPointF(10, 40));
        double dMinX = 1e9, dMaxX = -1e9, dMinY = 1e9, dMaxY = -1e9;
        for (int i = 0; i < 9; ++i) {
            dMinX = std::min(dMinX, listTargets[i].x());
            dMaxX = std::max(dMaxX, listTargets[i].x());
            dMinY = std::min(dMinY, listTargets[i].y());
            dMaxY = std::max(dMaxY, listTargets[i].y());
            if (i > 0) {
                QVERIFY(std::abs(dist(listTargets[i], listTargets[i - 1]) - 2.0) < 1e-12);
            }
            for (int k = 0; k < i; ++k) {
                QVERIFY(dist(listTargets[i], listTargets[k]) > 1.0);  // 20261126 ZJH 九个点互不相同
            }
        }
        QCOMPARE(dMinX, 8.0);
        QCOMPARE(dMaxX, 12.0);
        QCOMPARE(dMinY, 38.0);
        QCOMPARE(dMaxY, 42.0);
    }

    // 20261126 ZJH 已知仿射造点：拟合出来往返误差 < 1e-6 mm；视野中心换出来是 0；吸嘴偏移加对方向
    void calibRoundTrip_data() {
        QTest::addColumn<double>("rot");
        QTest::newRow("不转") << 0.0;
        QTest::newRow("转 7 度") << 7.0;
        QTest::newRow("转 -93 度") << -93.0;
    }
    void calibRoundTrip() {
        QFETCH(double, rot);
        const TrueCamera cam{rot};
        const QPointF ptMark(10.3, 39.8);
        CameraCalib calib;
        QString strErr;
        QVERIFY2(fitCalib(ninePoints(cam, {10, 40}, 2.0, ptMark), s_nW, s_nH, 0.5, calib, strErr), qPrintable(strErr));
        calib.strTime = QStringLiteral("now");
        QVERIFY(calib.isValid());
        QVERIFY(calib.dRmsPx < 1e-6);
        QCOMPARE(calib.listPoints.size(), 9);
        QCOMPARE(calib.nImageWidth, s_nW);
        // 20261126 ZJH 视野中心换出来是 (0, 0)
        QVERIFY(dist(pixelToCamera(calib, {(s_nW - 1) / 2.0, (s_nH - 1) / 2.0}), {0, 0}) < 1e-9);
        // 20261126 ZJH 图上随便几个点：和真值差 < 1e-6 mm
        for (const QPointF& ptPx : {QPointF(0, 0), QPointF(999, 799), QPointF(123.4, 567.8), QPointF(800.5, 10.25)}) {
            QVERIFY2(dist(pixelToCamera(calib, ptPx), cam.toRel(ptPx)) < 1e-6,
                     qPrintable(QStringLiteral("%1, %2").arg(ptPx.x()).arg(ptPx.y())));
        }
        // 20261126 ZJH 机台位移换回像素位移
        QVERIFY(dist(mmToPixelDelta(calib, cam.toRel({600, 300}) - cam.toRel({500, 400})), {100, -100}) < 1e-6);
        const auto [dScaleX, dScaleY] = calibScale(calib);
        QVERIFY(std::abs(dScaleX - s_dScale) < 1e-9 && std::abs(dScaleY - s_dScale) < 1e-9);
        // 20261126 ZJH 吸嘴轴位 = 轴位 + 相对视野中心 − 吸嘴偏移：吸嘴在相机右边 3 mm 时，同一颗的吸嘴轴位比相机对准它的轴位小 3
        Camera camera;
        camera.calib = calib;
        camera.dNozzleX = 3.0;
        camera.dNozzleY = -2.0;
        const QPointF ptAxis(50, 60);
        const QPointF ptPx(640, 250);
        const QPointF ptDie = ptAxis + cam.toRel(ptPx);  // 20261126 ZJH 这颗的机台位置（相机对准它时的轴位）
        QVERIFY(dist(pixelToNozzle(camera, ptPx, ptAxis), ptDie - QPointF(3.0, -2.0)) < 1e-6);
    }

    // 20261126 ZJH 有一个点的 Mark 找偏了：拟合不过，说出第几点、残差多少；点不够、点没动：算不出
    void calibRejects() {
        const TrueCamera cam{2.0};
        QList<CalibPoint> listPoints = ninePoints(cam, {10, 40}, 2.0, {10, 40});
        listPoints[3].dPxX += 3.0;  // 20261126 ZJH 第 4 点偏 3 像素
        CameraCalib calib;
        QString strErr;
        QVERIFY(!fitCalib(listPoints, s_nW, s_nH, 0.5, calib, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("第 4 点")) && strErr.contains(QStringLiteral("残差")),
                 qPrintable(strErr));
        QCOMPARE(calib.listPoints.size(), 9);  // 20261126 ZJH 每点残差照样给（标定页、文件要看）
        QVERIFY(calib.listPoints[3].dResidualPx > 1.5);
        QVERIFY(calib.listPoints[3].dResidualPx > calib.listPoints[0].dResidualPx);
        // 20261126 ZJH 残差上限放到 5 像素就过了
        QVERIFY(fitCalib(listPoints, s_nW, s_nH, 5.0, calib, strErr));
        // 20261126 ZJH 只有两个点
        QVERIFY(!fitCalib(listPoints.mid(0, 2), s_nW, s_nH, 0.5, calib, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("不够")), qPrintable(strErr));
        // 20261126 ZJH Mark 在图里没动（轴走了，图没变）
        for (CalibPoint& point : listPoints) {
            point.dPxX = 500;
            point.dPxY = 400;
        }
        QVERIFY(!fitCalib(listPoints, s_nW, s_nH, 0.5, calib, strErr));
        // 20261126 ZJH 轴没动（PLC 没更新当前轴位）
        listPoints = ninePoints(cam, {10, 40}, 2.0, {10, 40});
        for (CalibPoint& point : listPoints) {
            point.dAxisX = 10;
            point.dAxisY = 40;
        }
        QVERIFY(!fitCalib(listPoints, s_nW, s_nH, 0.5, calib, strErr));
    }

    // 20261126 ZJH 九点的结果盖过像素当量；没做九点用像素当量
    void calibOverridesMmPerPx() {
        Camera camera = TrueCamera{}.camera();
        camera.dMmPerPxX = 0.05;
        camera.dMmPerPxY = 0.06;
        auto [dX, dY] = cameraMmPerPx(camera);
        QVERIFY(std::abs(dX - s_dScale) < 1e-12 && std::abs(dY - s_dScale) < 1e-12);
        camera.calib = CameraCalib{};
        std::tie(dX, dY) = cameraMmPerPx(camera);
        QCOMPARE(dX, 0.05);
        QCOMPARE(dY, 0.06);
    }

    // 20261126 ZJH 标定过程：收点、核对到位、原始点文件
    void calibRun() {
        CalibRun run;
        QVERIFY(!run.bActive);
        run.begin(1, 2, 3, {10, 40}, 2.0);
        QVERIFY(run.bActive);
        QCOMPARE(run.nextIndex(), 0);
        QVERIFY(std::abs(run.offTarget({8.004, 38.0}) - 0.004) < 1e-9);  // 20261126 ZJH 第 1 个目标是 (8, 38)
        const TrueCamera cam;
        for (int i = 0; i < 9; ++i) {
            QVERIFY(!run.finished());
            const QPointF ptTarget = run.listTargets[i];
            run.addPoint(ptTarget, cam.toPx(QPointF(10, 40) - ptTarget));
        }
        QVERIFY(run.finished());
        CameraCalib calib;
        QString strErr;
        QVERIFY(fitCalib(run.listPoints, s_nW, s_nH, 0.5, calib, strErr));
        const QByteArray baCsv = calibCsv(run, calib, true, QString());
        QVERIFY(baCsv.startsWith("\xEF\xBB\xBF"));
        const QString strCsv = QString::fromUtf8(baCsv.mid(3));
        QVERIFY(strCsv.startsWith(QStringLiteral("点号,目标X,目标Y,实到X,实到Y,图上列,图上行,残差(像素)")));
        QCOMPARE(strCsv.count(QStringLiteral("\r\n")), 13);  // 20261126 ZJH 表头、9 点、结果、RMS、系数
        QVERIFY(strCsv.contains(QStringLiteral("结果,成功")));
        QVERIFY(calibCsv(run, CameraCalib{}, false, QStringLiteral("第 3 点没走到位")).contains("失败"));
        run.abort();
        QVERIFY(!run.bActive);
    }

    // 20261126 ZJH 找角：四个角方向 × 行沿 X / 沿 Y × 四个角，各选对那一颗；阵列歪 3° 照样对
    void cornerPick() {
        for (const Layout& layout : s_arrLayouts) {
            for (const double dTilt : {0.0, 3.0, -3.0}) {
                TrueArray arr;
                arr.ptCol = layout.ptCol;
                arr.ptRow = layout.ptRow;
                arr.dTiltDeg = dTilt;
                const TrueCamera cam{1.5};
                const Camera camera = cam.camera(0.5, -0.25);
                const ArrayRecipe recipe = arr.recipe(layout.pOrigin, layout.bAlongX);
                for (int nCorner = 1; nCorner <= 4; ++nCorner) {
                    const auto [nRow, nCol] = arr.cornerCell(nCorner);
                    // 20261126 ZJH 相机对着阵列里面一点的地方（角上那颗不在正中间）
                    const QPointF ptAxis =
                        arr.at(nRow, nCol) * 0.7 + arr.at((arr.nRows + 1) / 2, (arr.nCols + 1) / 2) * 0.3;
                    int nTruth = -1;
                    const QList<QPointF> listPx = arr.visible(cam, ptAxis, nCorner, &nTruth);
                    QVERIFY(nTruth >= 0 && listPx.size() > 4);
                    const CornerPick pick = pickCornerDie(listPx, s_nW, s_nH, camera, recipe, nCorner, ptAxis);
                    const QString strWhere = QStringLiteral("%1 沿%2 歪 %3° 角 %4：%5")
                                                 .arg(QLatin1String(layout.pOrigin),
                                                      layout.bAlongX ? QStringLiteral("X") : QStringLiteral("Y"))
                                                 .arg(dTilt)
                                                 .arg(nCorner)
                                                 .arg(pick.strWhy);
                    QVERIFY2(pick.eStatus == CornerStatus::Ok, qPrintable(strWhere));
                    QVERIFY2(pick.nIndex == nTruth, qPrintable(strWhere));
                    QVERIFY2(dist(pick.ptNozzle, arr.at(nRow, nCol) - QPointF(0.5, -0.25)) < 1e-6,
                             qPrintable(strWhere));
                    // 20261126 ZJH 图里量到的间距
                    QVERIFY2(std::abs(pick.ptLocalPitch.x() - arr.dPitchCol) < 1e-6 &&
                                 std::abs(pick.ptLocalPitch.y() - arr.dPitchRow) < 1e-6,
                             qPrintable(strWhere));
                }
            }
        }
    }

    // 20261126 ZJH 贴边回“看不出是不是真的角”；空图、没标定、图大小不对都明确说
    void cornerRejects() {
        const TrueArray arr;
        const TrueCamera cam;
        const Camera camera = cam.camera();
        const ArrayRecipe recipe = arr.recipe();
        // 20261126 ZJH 角 1（左上）那颗离图的左边只有 0.5 mm（不到一个列距 1.2）：外面可能还有一列没拍到
        const QPointF ptAxis = arr.at(1, 1) + QPointF(4.5, -1.0);
        int nTruth = -1;
        const QList<QPointF> listPx = arr.visible(cam, ptAxis, 1, &nTruth);
        QVERIFY(nTruth >= 0);
        CornerPick pick = pickCornerDie(listPx, s_nW, s_nH, camera, recipe, 1, ptAxis);
        QCOMPARE(pick.eStatus, CornerStatus::NearEdge);
        QCOMPARE(pick.nIndex, nTruth);  // 20261126 ZJH 挑的是它，只是不敢认（界面标黄）
        QVERIFY2(pick.strWhy.contains(QStringLiteral("贴着视野边")), qPrintable(pick.strWhy));
        // 20261126 ZJH 离边 1.5 mm（够一个列距 1.2，不够一个半 1.8）：外面那一颗要是有，外形会被图边切掉、找不到，不认
        const QPointF ptAxisHalf = arr.at(1, 1) + QPointF(3.5, -1.0);
        pick = pickCornerDie(arr.visible(cam, ptAxisHalf, 1, &nTruth), s_nW, s_nH, camera, recipe, 1, ptAxisHalf);
        QCOMPARE(pick.eStatus, CornerStatus::NearEdge);
        // 20261126 ZJH 评审说的那种：真的角上那颗中心离图边只有 0.1 mm，被切掉没找到；里面一颗（离边 1.3 mm）成了最靠外的，
        // 它朝外一个间距正好是被切那颗的中心（在图里）——只留一个间距的话会把它当成角
        const QPointF ptAxisCut = arr.at(1, 1) + QPointF(4.9, -1.0);
        nTruth = -1;
        const QList<QPointF> listCut = arr.visible(cam, ptAxisCut, 1, &nTruth);
        QCOMPARE(nTruth, -1);  // 20261126 ZJH 真的角上那颗不在找到的里面
        pick = pickCornerDie(listCut, s_nW, s_nH, camera, recipe, 1, ptAxisCut);
        QCOMPARE(pick.eStatus, CornerStatus::NearEdge);
        // 20261126 ZJH 往里挪到离边 2.0 mm：认
        const QPointF ptAxisOk = arr.at(1, 1) + QPointF(3.0, -1.0);
        pick = pickCornerDie(arr.visible(cam, ptAxisOk, 1, &nTruth), s_nW, s_nH, camera, recipe, 1, ptAxisOk);
        QCOMPARE(pick.eStatus, CornerStatus::Ok);
        // 20261126 ZJH 找到的到了「一张图最多找」的上限：可能没找全，不认
        const QList<QPointF> listAll = arr.visible(cam, ptAxisOk, 1, &nTruth);
        pick = pickCornerDie(listAll, s_nW, s_nH, camera, recipe, 1, ptAxisOk, static_cast<int>(listAll.size()));
        QCOMPARE(pick.eStatus, CornerStatus::TooMany);
        QVERIFY2(pick.strWhy.contains(QStringLiteral("上限")), qPrintable(pick.strWhy));
        QCOMPARE(pickCornerDie(listAll, s_nW, s_nH, camera, recipe, 1, ptAxisOk, static_cast<int>(listAll.size()) + 1)
                     .eStatus,
                 CornerStatus::Ok);
        // 20261126 ZJH 空图
        pick = pickCornerDie({}, s_nW, s_nH, camera, recipe, 2, ptAxis);
        QCOMPARE(pick.eStatus, CornerStatus::NoDie);
        QVERIFY(pick.strWhy.contains(QStringLiteral("角 2")));
        // 20261126 ZJH 图大小和标定时不一样
        pick = pickCornerDie(listPx, s_nW + 8, s_nH, camera, recipe, 1, ptAxis);
        QCOMPARE(pick.eStatus, CornerStatus::BadImage);
        QVERIFY(pick.strWhy.contains(QStringLiteral("重新标定")));
        // 20261126 ZJH 没做九点标定
        Camera cameraRaw;
        cameraRaw.strName = QStringLiteral("相机1");
        pick = pickCornerDie(listPx, s_nW, s_nH, cameraRaw, recipe, 1, ptAxis);
        QCOMPARE(pick.eStatus, CornerStatus::BadImage);
        QVERIFY(pick.strWhy.contains(QStringLiteral("九点标定")));
    }

    // 20261126 ZJH 要拍哪几个角
    void cornersNeededCases() {
        ArrayRecipe recipe;
        ArraySetting setting;
        recipe.nRows = 10;
        recipe.nCols = 20;
        QCOMPARE(cornersNeeded(recipe, setting), (QList<int>{1, 2, 3, 4}));
        setting.bCheckCorner4 = false;
        QCOMPARE(cornersNeeded(recipe, setting), (QList<int>{1, 2, 3}));
        setting.bCheckCorner4 = true;
        recipe.nRows = 1;
        QCOMPARE(cornersNeeded(recipe, setting), (QList<int>{1, 2}));
        recipe.nRows = 10;
        recipe.nCols = 1;
        QCOMPARE(cornersNeeded(recipe, setting), (QList<int>{1, 3}));
    }

    // 20261126 ZJH 三点定阵列：R × C、歪斜，每颗和真值差 < 1e-9；1 × C、R × 1
    void solveGrid() {
        for (const double dTilt : {0.0, 3.0}) {
            TrueArray arr;
            arr.nRows = 10;
            arr.nCols = 20;
            arr.dTiltDeg = dTilt;
            const ArraySolve solve = solveArray(arr.recipe(), ArraySetting{}, trueCorners(arr));
            QVERIFY2(solve.bOk, qPrintable(solve.strWhy));
            for (int r = 1; r <= 10; ++r) {
                for (int c = 1; c <= 20; ++c) {
                    QVERIFY(dist(solve.grid.at(r, c), arr.at(r, c)) < 1e-9);
                }
            }
            QVERIFY(std::abs(solve.dPitchCol - 1.2) < 1e-9 && std::abs(solve.dPitchRow - 1.0) < 1e-9);
            QVERIFY(std::abs(solve.dAngleDeg - 90.0) < 1e-6);
            QVERIFY(solve.dCorner4Diff >= 0 && solve.dCorner4Diff < 1e-9);
        }
        // 20261126 ZJH 只有 1 行：角 1、角 2
        TrueArray arrRow;
        arrRow.nRows = 1;
        arrRow.nCols = 7;
        ArraySolve solve = solveArray(arrRow.recipe(), ArraySetting{}, {{1, arrRow.at(1, 1)}, {2, arrRow.at(1, 7)}});
        QVERIFY2(solve.bOk, qPrintable(solve.strWhy));
        QVERIFY(dist(solve.grid.at(1, 4), arrRow.at(1, 4)) < 1e-9);
        QCOMPARE(solve.dCorner4Diff, -1.0);
        // 20261126 ZJH 只有 1 列：角 1、角 3
        TrueArray arrCol;
        arrCol.nRows = 6;
        arrCol.nCols = 1;
        solve = solveArray(arrCol.recipe(), ArraySetting{}, {{1, arrCol.at(1, 1)}, {3, arrCol.at(6, 1)}});
        QVERIFY2(solve.bOk, qPrintable(solve.strWhy));
        QVERIFY(dist(solve.grid.at(5, 1), arrCol.at(5, 1)) < 1e-9);
        // 20261126 ZJH 角没拍全
        solve = solveArray(arrCol.recipe(), ArraySetting{}, {{1, arrCol.at(1, 1)}});
        QVERIFY(!solve.bOk);
        QVERIFY(solve.strWhy.contains(QStringLiteral("角 3")));
    }

    // 20261126 ZJH 核对：间距超容差、夹角超限、朝向对不上、行列数填错（按图里量的间距数出来）、角 4 过 / 不过
    void solveChecks() {
        TrueArray arr;
        arr.nRows = 10;
        arr.nCols = 20;
        const QMap<int, QPointF> mapTruth = trueCorners(arr);
        // 20261126 ZJH 标称列距填成 1.4（实际 1.2，差 14% > 10%）
        ArrayRecipe recipe = arr.recipe();
        recipe.dPitchCol = 1.4;
        ArraySolve solve = solveArray(recipe, ArraySetting{}, mapTruth);
        QVERIFY(!solve.bOk);
        QVERIFY2(solve.strWhy.contains(QStringLiteral("列距")), qPrintable(solve.strWhy));
        // 20261126 ZJH 行数填成 9（实际 10 行）：行距变成 9 / 8 = 1.125，超 10%
        recipe = arr.recipe();
        recipe.nRows = 9;
        solve = solveArray(recipe, ArraySetting{}, mapTruth);
        QVERIFY(!solve.bOk);
        QVERIFY2(solve.strWhy.contains(QStringLiteral("行距")) && solve.strWhy.contains(QStringLiteral("行数")),
                 qPrintable(solve.strWhy));
        // 20261126 ZJH 列数填成 21（实际 20 列）：列距只差 5%，容差查不出来；按图里量的间距数得出来
        recipe = arr.recipe();
        recipe.nCols = 21;
        const QMap<int, QPointF> mapLocal{{1, {1.2, 1.0}}, {2, {1.2, 1.0}}, {3, {1.2, 1.0}}, {4, {1.2, 1.0}}};
        solve = solveArray(recipe, ArraySetting{}, mapTruth, mapLocal);
        QVERIFY(!solve.bOk);
        QVERIFY2(solve.strWhy.contains(QStringLiteral("20 列")) && solve.strWhy.contains(QStringLiteral("21 列")),
                 qPrintable(solve.strWhy));
        // 20261126 ZJH 两头量的间距差得多（扩膜不均）：不数，照容差查
        QMap<int, QPointF> mapUneven = mapLocal;
        mapUneven[2] = QPointF(1.3, 1.0);
        QVERIFY(solveArray(arr.recipe(), ArraySetting{}, mapTruth, mapUneven).bOk);
        QVERIFY(solveArray(arr.recipe(), ArraySetting{}, mapTruth, mapLocal).bOk);  // 20261126 ZJH 填对了照过
        // 20261126 ZJH 列多了不数：200 列、图里量的间距偏大 0.3%（两头量得一样），拿它去除会数成 199 列，
        // 好片不能因为这个被拦；只按容差查
        {
            TrueArray arrBig;
            arrBig.nRows = 10;
            arrBig.nCols = 200;
            const QMap<int, QPointF> mapBigLocal{
                {1, {1.2036, 1.0}}, {2, {1.2036, 1.0}}, {3, {1.2036, 1.0}}, {4, {1.2036, 1.0}}};
            solve = solveArray(arrBig.recipe(), ArraySetting{}, trueCorners(arrBig), mapBigLocal);
            QVERIFY2(solve.bOk, qPrintable(solve.strWhy));
            // 20261126 ZJH 20 列时同样的 0.3% 不碍事，照数、照过
            const QMap<int, QPointF> mapSmallLocal{
                {1, {1.2036, 1.0}}, {2, {1.2036, 1.0}}, {3, {1.2036, 1.0}}, {4, {1.2036, 1.0}}};
            QVERIFY(solveArray(arr.recipe(), ArraySetting{}, mapTruth, mapSmallLocal).bOk);
        }
        // 20261126 ZJH 角 3 找错了一列（往右偏一个列距）：夹角不是 90°
        QMap<int, QPointF> mapBad = mapTruth;
        mapBad[3] = arr.at(10, 2);
        solve = solveArray(arr.recipe(), ArraySetting{}, mapBad);
        QVERIFY(!solve.bOk);
        QVERIFY2(solve.strWhy.contains(QStringLiteral("夹角")), qPrintable(solve.strWhy));
        // 20261126 ZJH 品种里说第 1 行第 1 列在右上，实际在左上：朝向对不上
        solve = solveArray(arr.recipe("ur", true), ArraySetting{}, mapTruth);
        QVERIFY(!solve.bOk);
        QVERIFY2(solve.strWhy.contains(QStringLiteral("方向")), qPrintable(solve.strWhy));
        // 20261126 ZJH 角 4：缺省容差 = 行距、列距里小的那个的 1/4 = 0.25 mm
        QCOMPARE(corner4Tolerance(arr.recipe(), ArraySetting{}), 0.25);
        mapBad = mapTruth;
        mapBad[4] += QPointF(0.2, 0);
        solve = solveArray(arr.recipe(), ArraySetting{}, mapBad);
        QVERIFY2(solve.bOk, qPrintable(solve.strWhy));
        QVERIFY(std::abs(solve.dCorner4Diff - 0.2) < 1e-9);
        mapBad[4] = mapTruth[4] + QPointF(0.3, 0);
        solve = solveArray(arr.recipe(), ArraySetting{}, mapBad);
        QVERIFY(!solve.bOk);
        QVERIFY2(solve.strWhy.contains(QStringLiteral("角 4")) && solve.strWhy.contains(QStringLiteral("不给取")),
                 qPrintable(solve.strWhy));
        // 20261126 ZJH 容差自己填 0.5：过；关掉核对：不用角 4
        ArraySetting setting;
        setting.dCheckTolMm = 0.5;
        QVERIFY(solveArray(arr.recipe(), setting, mapBad).bOk);
        setting = ArraySetting{};
        setting.bCheckCorner4 = false;
        mapBad.remove(4);
        solve = solveArray(arr.recipe(), setting, mapBad);
        QVERIFY(solve.bOk);
        QCOMPARE(solve.dCorner4Diff, -1.0);
        // 20261126 ZJH 品种里没填
        QVERIFY(!solveArray(ArrayRecipe{}, ArraySetting{}, mapTruth).bOk);
    }

    // 20261126 ZJH 取料顺序：四个起点角 × 先行 / 先列，蛇形
    void order() {
        using Cells = QList<std::pair<int, int>>;
        // 20261126 ZJH 2 行 3 列
        QCOMPARE(pickOrder(2, 3, 1, true), (Cells{{1, 1}, {1, 2}, {1, 3}, {2, 3}, {2, 2}, {2, 1}}));
        QCOMPARE(pickOrder(2, 3, 2, true), (Cells{{1, 3}, {1, 2}, {1, 1}, {2, 1}, {2, 2}, {2, 3}}));
        QCOMPARE(pickOrder(2, 3, 3, true), (Cells{{2, 1}, {2, 2}, {2, 3}, {1, 3}, {1, 2}, {1, 1}}));
        QCOMPARE(pickOrder(2, 3, 4, true), (Cells{{2, 3}, {2, 2}, {2, 1}, {1, 1}, {1, 2}, {1, 3}}));
        QCOMPARE(pickOrder(2, 3, 1, false), (Cells{{1, 1}, {2, 1}, {2, 2}, {1, 2}, {1, 3}, {2, 3}}));
        QCOMPARE(pickOrder(2, 3, 2, false), (Cells{{1, 3}, {2, 3}, {2, 2}, {1, 2}, {1, 1}, {2, 1}}));
        QCOMPARE(pickOrder(2, 3, 3, false), (Cells{{2, 1}, {1, 1}, {1, 2}, {2, 2}, {2, 3}, {1, 3}}));
        QCOMPARE(pickOrder(2, 3, 4, false), (Cells{{2, 3}, {1, 3}, {1, 2}, {2, 2}, {2, 1}, {1, 1}}));
        // 20261126 ZJH 每颗恰好一次、相邻两颗挨着（蛇形）
        const Cells listBig = pickOrder(7, 9, 4, false);
        QCOMPARE(listBig.size(), 63);
        for (int i = 1; i < listBig.size(); ++i) {
            QCOMPARE(
                std::abs(listBig[i].first - listBig[i - 1].first) + std::abs(listBig[i].second - listBig[i - 1].second),
                1);
        }
        QVERIFY(pickOrder(0, 5, 1, true).isEmpty());
    }

    // 20261126 ZJH 取料：阵列没定好 −8；隐式确认；取失败只认最近给出的那颗；取完了 3
    void picking() {
        Wafer wafer;
        bluefilm::Die die;
        int nRemain = -1;
        QByteArray baJournal;
        const QDateTime dtNow(QDate(2026, 11, 26), QTime(10, 0, 0));
        QCOMPARE(wafer.next(dtNow, die, nRemain, baJournal), pick_code::s_nNotReady);  // 20261126 ZJH 还没有片
        QCOMPARE(wafer.fail(1, dtNow, baJournal), pick_code::s_nNotReady);
        wafer = readyWafer();
        QVERIFY(wafer.started() && wafer.cornersComplete() && !wafer.ready());
        QCOMPARE(wafer.next(dtNow, die, nRemain, baJournal), pick_code::s_nNotReady);  // 20261126 ZJH 角拍全了还没定
        QVERIFY(wafer.finalize().bOk);
        QVERIFY(wafer.ready());
        QCOMPARE(wafer.dice().size(), 6);
        QCOMPARE(wafer.remaining(), 6);
        // 20261126 ZJH 第 1 颗：第 1 行第 1 列
        QCOMPARE(wafer.next(dtNow, die, nRemain, baJournal), pick_code::s_nOk);
        QCOMPARE(die.nNo, 1);
        QCOMPARE(die.nRow, 1);
        QCOMPARE(die.nCol, 1);
        QCOMPARE(die.ptAxis, QPointF(30, 40));
        QCOMPARE(nRemain, 5);
        QVERIFY(baJournal.startsWith("G,1,") && baJournal.endsWith('\n'));
        QCOMPARE(wafer.dice()[0].eState, DieState::Given);
        // 20261126 ZJH 取失败的号不对（还没给过的、乱写的）
        QCOMPARE(wafer.fail(2, dtNow, baJournal), pick_code::s_nBadParam);
        QCOMPARE(wafer.fail(0, dtNow, baJournal), pick_code::s_nBadParam);
        QCOMPARE(wafer.fail(99, dtNow, baJournal), pick_code::s_nBadParam);
        QVERIFY(baJournal.isEmpty());
        // 20261126 ZJH 第 2 颗：第 1 颗就当取到了
        QCOMPARE(wafer.next(dtNow, die, nRemain, baJournal), pick_code::s_nOk);
        QCOMPARE(die.nNo, 2);
        QCOMPARE(nRemain, 4);
        QCOMPARE(wafer.dice()[0].eState, DieState::Picked);
        // 20261126 ZJH 第 1 颗已经确认了，再报失败不认
        QCOMPARE(wafer.fail(1, dtNow, baJournal), pick_code::s_nBadParam);
        // 20261126 ZJH 第 2 颗取失败；再报一次不认
        QCOMPARE(wafer.fail(2, dtNow, baJournal), pick_code::s_nOk);
        QVERIFY(baJournal.startsWith("F,2,"));
        QCOMPARE(wafer.dice()[1].eState, DieState::Failed);
        QCOMPARE(wafer.fail(2, dtNow, baJournal), pick_code::s_nBadParam);
        // 20261126 ZJH 接着取到完：第 4 颗是第 2 行第 3 列（蛇形）
        QList<int> listNos;
        while (wafer.next(dtNow, die, nRemain, baJournal) == pick_code::s_nOk) {
            listNos << die.nNo;
            if (die.nNo == 4) {
                QCOMPARE(die.nRow, 2);
                QCOMPARE(die.nCol, 3);
            }
        }
        QCOMPARE(listNos, (QList<int>{3, 4, 5, 6}));
        // 20261126 ZJH 取完了：最后一颗单独记一行确认
        QVERIFY(baJournal.startsWith("C,6,"));
        QCOMPARE(wafer.next(dtNow, die, nRemain, baJournal), pick_code::s_nDone);
        QVERIFY(baJournal.isEmpty());
        const Wafer::Counts counts = wafer.counts();
        QCOMPARE(counts.nTotal, 6);
        QCOMPARE(counts.nPicked, 5);
        QCOMPARE(counts.nFailed, 1);
        QCOMPARE(counts.nPending + counts.nGiven + counts.nUnsure, 0);
        // 20261126 ZJH 最后一颗取失败后再问：取完了
        Wafer waferB = readyWafer();
        QVERIFY(waferB.finalize().bOk);
        for (int i = 0; i < 6; ++i) {
            QCOMPARE(waferB.next(dtNow, die, nRemain, baJournal), pick_code::s_nOk);
        }
        QCOMPARE(nRemain, 0);
        QCOMPARE(waferB.fail(6, dtNow, baJournal), pick_code::s_nOk);
        QCOMPARE(waferB.next(dtNow, die, nRemain, baJournal), pick_code::s_nDone);
        QCOMPARE(waferB.counts().nFailed, 1);
    }

    // 20261126 ZJH 断电重开：照落盘文件接着取；最后给出没确认的那颗记“不确定”、不再给；再重开一次还是不确定
    void journalRestore() {
        Wafer wafer = readyWafer(QStringLiteral("片 A/1"));
        QVERIFY(wafer.finalize().bOk);
        QByteArray baFile = wafer.journalHeader();
        QCOMPARE(baFile.count('\n'), 1);
        bluefilm::Die die;
        int nRemain = 0;
        QByteArray baJournal;
        const QDateTime dtNow(QDate(2026, 11, 26), QTime(10, 0, 0));
        for (int i = 0; i < 3; ++i) {
            QCOMPARE(wafer.next(dtNow, die, nRemain, baJournal), pick_code::s_nOk);
            baFile += baJournal;
            if (i == 1) {
                QCOMPARE(wafer.fail(2, dtNow, baJournal), pick_code::s_nOk);  // 20261126 ZJH 第 2 颗取失败
                baFile += baJournal;
            }
        }
        // 20261126 ZJH 这时断电：第 1 颗已取、第 2 颗取失败、第 3 颗给出没确认
        Wafer restored;
        QList<int> nUnsure;    // 20261126 ZJH 这次新记成不确定的晶粒号
        QByteArray baRewrite;  // 20261126 ZJH 恢复后文件该重写成什么样（空 = 不用动）
        QString strErr;
        QVERIFY2(restored.restore(baFile, nUnsure, baRewrite, strErr), qPrintable(strErr));
        QCOMPARE(restored.id(), QStringLiteral("片 A/1"));
        QVERIFY(restored.ready());
        QCOMPARE(restored.recipeNo(), 1);
        QCOMPARE(restored.recipe(), wafer.recipe());
        QCOMPARE(restored.corners(), wafer.corners());
        QCOMPARE(nUnsure, QList<int>{3});
        QVERIFY(baRewrite.startsWith(baFile) && baRewrite.mid(baFile.size()).startsWith("U,3,"));
        QVERIFY(baRewrite.endsWith('\n'));
        QCOMPARE(restored.dice()[0].eState, DieState::Picked);
        QCOMPARE(restored.dice()[1].eState, DieState::Failed);
        QCOMPARE(restored.dice()[2].eState, DieState::Unsure);
        QCOMPARE(restored.dice()[2].ptAxis, wafer.dice()[2].ptAxis);
        // 20261126 ZJH 接着取：给第 4 颗，不确定的那颗不再给，也不能报它取失败
        QCOMPARE(restored.fail(3, dtNow, baJournal), pick_code::s_nBadParam);
        QCOMPARE(restored.next(dtNow, die, nRemain, baJournal), pick_code::s_nOk);
        QCOMPARE(die.nNo, 4);
        QCOMPARE(nRemain, 2);
        QCOMPARE(restored.dice()[2].eState, DieState::Unsure);
        // 20261126 ZJH 再断电重开：第 3 颗还是不确定，第 4 颗（又是给出没确认）也记不确定
        baFile = baRewrite + baJournal;
        Wafer again;
        QVERIFY2(again.restore(baFile, nUnsure, baRewrite, strErr), qPrintable(strErr));
        QCOMPARE(nUnsure, QList<int>{4});
        QCOMPARE(again.dice()[2].eState, DieState::Unsure);
        QCOMPARE(again.dice()[3].eState, DieState::Unsure);
        QCOMPARE(again.counts().nUnsure, 2);
        QCOMPARE(again.counts().nPending, 2);
        // 20261126 ZJH 没有给出没确认的（刚定好阵列就断电）：没有不确定
        Wafer fresh;
        QVERIFY(fresh.restore(wafer.journalHeader(), nUnsure, baRewrite, strErr));
        QVERIFY(nUnsure.isEmpty());
        QVERIFY(baRewrite.isEmpty());
        QCOMPARE(fresh.counts().nPending, 6);
        // 20261126 ZJH 最后一行写到一半断电：看不出那一行记的是什么，给出没确认的第 1 颗、下一颗没取的第 2 颗都记不确定
        Wafer torn;
        QVERIFY2(torn.restore(wafer.journalHeader() + QByteArray("G,1,2026-11-26T10:00:00.000\nG,2,2026-1"), nUnsure,
                              baRewrite, strErr),
                 qPrintable(strErr));
        QCOMPARE(nUnsure, (QList<int>{1, 2}));
        // 20261126 ZJH 重写的内容里残行没了，两颗不确定记下了
        QVERIFY(!baRewrite.contains("G,2,2026-1\n") && baRewrite.contains("\nU,1,") && baRewrite.contains("\nU,2,"));
        QCOMPARE(torn.dice()[0].eState, DieState::Unsure);
        QCOMPARE(torn.dice()[1].eState, DieState::Unsure);
        QCOMPARE(torn.counts().nPending, 4);
        // 20261126 ZJH 照重写后的文件接着取一颗，再重开：读得出来（评审发现：残行留在文件中间的话第二次重开整片接不上），
        // 前两颗还是不确定，新给出没确认的第 3 颗也记不确定
        QCOMPARE(torn.next(dtNow, die, nRemain, baJournal), pick_code::s_nOk);
        QCOMPARE(die.nNo, 3);
        QCOMPARE(nRemain, 3);
        Wafer tornAgain;
        QByteArray baRewrite2;
        QVERIFY2(tornAgain.restore(baRewrite + baJournal, nUnsure, baRewrite2, strErr), qPrintable(strErr));
        QCOMPARE(nUnsure, QList<int>{3});
        QCOMPARE(tornAgain.counts().nUnsure, 3);
        QCOMPARE(tornAgain.counts().nPending, 3);
        QCOMPARE(tornAgain.next(dtNow, die, nRemain, baJournal), pick_code::s_nOk);
        QCOMPARE(die.nNo, 4);
        QCOMPARE(nRemain, 2);  // 20261126 ZJH 剩几颗是照恢复出来的状态数的
        // 20261126 ZJH 中间有读不出来的行、头一行坏了：明确失败，不猜
        QVERIFY(!Wafer().restore(wafer.journalHeader() + QByteArray("X,1,abc\nG,2,2026-11-26T10:00:00.000\n"), nUnsure,
                                 baRewrite, strErr));
        QVERIFY(!Wafer().restore(QByteArray("{bad\n"), nUnsure, baRewrite, strErr));
        QVERIFY(!Wafer().restore(QByteArray(), nUnsure, baRewrite, strErr));
        // 20261126 ZJH 中间缺了行（磁盘一时写不进，丢了“给出第 2 颗”又接着写了第 3 颗）：不接，说缺行
        QVERIFY(!Wafer().restore(
            wafer.journalHeader() + QByteArray("G,1,2026-11-26T10:00:00.000\nG,3,2026-11-26T10:00:02.000\n"), nUnsure,
            baRewrite, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("缺了行")) && strErr.contains(QStringLiteral("第 2 颗")),
                 qPrintable(strErr));
        // 20261126 ZJH 同一颗给出两次：文件不对
        QVERIFY(!Wafer().restore(
            wafer.journalHeader() + QByteArray("G,1,2026-11-26T10:00:00.000\nG,1,2026-11-26T10:00:02.000\n"), nUnsure,
            baRewrite, strErr));
    }

    // 20261126 ZJH 片的指纹：标定、吸嘴偏移、阵列尺寸和取料顺序哪个变了都看得出来、说得出是哪个；跟着落盘
    void stamp() {
        const TrueCamera cam;
        const TrueArray arr;
        const Camera camera = cam.camera(0.5, -0.25);
        const QString strStamp = waferStamp(camera, arr.recipe(), ArraySetting{});
        QCOMPARE(waferStamp(cam.camera(0.5, -0.25), arr.recipe(), ArraySetting{}), strStamp);
        QVERIFY(stampDiffText(strStamp, strStamp).isEmpty());
        // 20261126 ZJH 吸嘴偏移改了
        QCOMPARE(stampDiffText(strStamp, waferStamp(cam.camera(0.6, -0.25), arr.recipe(), ArraySetting{})),
                 QStringLiteral("吸嘴偏移"));
        // 20261126 ZJH 重新标定过（时间不一样；系数差一点也算）
        Camera cameraNew = camera;
        cameraNew.calib.strTime = QStringLiteral("2026-11-26T11:00:00");
        QCOMPARE(stampDiffText(strStamp, waferStamp(cameraNew, arr.recipe(), ArraySetting{})),
                 QStringLiteral("九点标定"));
        cameraNew = camera;
        cameraNew.calib.dA *= 1.0001;
        QVERIFY(waferStamp(cameraNew, arr.recipe(), ArraySetting{}) != strStamp);
        // 20261126 ZJH 清掉了标定
        cameraNew.calib = CameraCalib{};
        QVERIFY(waferStamp(cameraNew, arr.recipe(), ArraySetting{}) != strStamp);
        // 20261126 ZJH 行数、起点角改了；两样一起改都说到
        ArrayRecipe recipe = arr.recipe();
        recipe.nRows += 1;
        ArraySetting setting;
        setting.nStartCorner = 2;
        QCOMPARE(stampDiffText(strStamp, waferStamp(camera, recipe, ArraySetting{})),
                 QStringLiteral("阵列尺寸或取料顺序"));
        QVERIFY(waferStamp(camera, arr.recipe(), setting) != strStamp);
        QCOMPARE(stampDiffText(strStamp, waferStamp(cam.camera(0.6, -0.25), recipe, ArraySetting{})),
                 QStringLiteral("吸嘴偏移、阵列尺寸或取料顺序"));
        // 20261126 ZJH 容差、角 4 核对、一张图最多找几颗只管定阵列时查什么，改了不算
        setting = ArraySetting{};
        setting.bCheckCorner4 = false;
        setting.dCheckTolMm = 0.4;
        setting.nMaxFind = 50;
        recipe = arr.recipe();
        recipe.dTolPct = 20;
        QCOMPARE(waferStamp(camera, recipe, setting), strStamp);
        // 20261126 ZJH 文件里没记（空）：说不出是哪一段，但看得出不一样
        QVERIFY(!stampDiffText(QString(), strStamp).isEmpty());
        // 20261126 ZJH 跟着落盘：恢复出来还是它
        Wafer wafer = readyWafer();
        wafer.setStamp(strStamp);
        QVERIFY(wafer.finalize().bOk);
        QCOMPARE(wafer.stamp(), strStamp);
        Wafer restored;
        QList<int> listUnsure;
        QByteArray baRewrite;
        QString strErr;
        QVERIFY2(restored.restore(wafer.journalHeader(), listUnsure, baRewrite, strErr), qPrintable(strErr));
        QCOMPARE(restored.stamp(), strStamp);
        // 20261126 ZJH 新的一片开始：指纹清掉
        wafer.begin(QStringLiteral("W002"), QDateTime::currentDateTime(), 1, arr.recipe(), ArraySetting{});
        QVERIFY(wafer.stamp().isEmpty());
    }

    // 20261126 ZJH 大阵列（500 × 500 = 25 万颗）：定阵列、取下一颗、出结果文件各要多久（只记下来，不卡时间）；
    // 界面拿着一份拷贝时取下一颗会整表拷一次，也量一下
    void bigArray() {
        TrueArray arr;
        arr.nRows = 500;
        arr.nCols = 500;
        Wafer wafer;
        wafer.begin(QStringLiteral("BIG"), QDateTime::currentDateTime(), 1, arr.recipe(), ArraySetting{});
        const QMap<int, QPointF> mapCorners = trueCorners(arr);
        for (auto it = mapCorners.cbegin(); it != mapCorners.cend(); ++it) {
            wafer.setCorner(it.key(), it.value());
        }
        QElapsedTimer timer;
        timer.start();
        QVERIFY(wafer.finalize().bOk);
        const qint64 nSolveMs = timer.restart();
        QCOMPARE(wafer.dice().size(), 250000);
        bluefilm::Die die;
        int nRemain = 0;
        QByteArray baJournal;
        const QDateTime dtNow = QDateTime::currentDateTime();
        for (int i = 0; i < 1000; ++i) {
            QCOMPARE(wafer.next(dtNow, die, nRemain, baJournal), pick_code::s_nOk);
        }
        const qint64 nNextUs = timer.nsecsElapsed() / 1000 / 1000;  // 20261126 ZJH 每颗几微秒
        QCOMPARE(nRemain, 250000 - 1000);
        qint64 nCopyMs = 0;
        {
            const Wafer waferHeld = wafer;  // 20261126 ZJH 界面拿着的那一份
            timer.restart();
            QCOMPARE(wafer.next(dtNow, die, nRemain, baJournal), pick_code::s_nOk);
            nCopyMs = timer.elapsed();
            QCOMPARE(waferHeld.dice()[1000].eState, DieState::Pending);  // 20261126 ZJH 拿着的那份没被改
        }
        timer.restart();
        const QByteArray baCsv = wafer.resultCsv();
        const qint64 nCsvMs = timer.elapsed();
        QVERIFY(baCsv.size() > 250000 * 40);
        qInfo().noquote() << QStringLiteral(
                                 "25 万颗：定阵列 %1 ms，取下一颗每颗 %2 微秒，界面拿着拷贝时取一颗 %3 ms，"
                                 "出结果文件 %4 ms（%5 MB）")
                                 .arg(nSolveMs)
                                 .arg(nNextUs)
                                 .arg(nCopyMs)
                                 .arg(nCsvMs)
                                 .arg(baCsv.size() / 1024 / 1024);
    }

    // 20261126 ZJH 落盘文件真的写到盘上：头一行整个重写，之后追加；文件不在了追加要报
    void journalFile() {
        QTemporaryDir tmp;
        const QString strPath = tmp.filePath(QStringLiteral("片.jrn"));
        QString strErr;
        QVERIFY(!appendJournal(strPath, "G,1,x\n", strErr));  // 20261126 ZJH 没有头一行的文件不新建
        QVERIFY2(strErr.contains(QStringLiteral("不在")), qPrintable(strErr));
        Wafer wafer = readyWafer();
        QVERIFY(wafer.finalize().bOk);
        QVERIFY2(writeJournalHeader(strPath, wafer.journalHeader(), strErr), qPrintable(strErr));
        bluefilm::Die die;
        int nRemain = 0;
        QByteArray baJournal;
        QCOMPARE(wafer.next(QDateTime::currentDateTime(), die, nRemain, baJournal), pick_code::s_nOk);
        QVERIFY2(appendJournal(strPath, baJournal, strErr), qPrintable(strErr));
        QVERIFY(appendJournal(strPath, QByteArray(), strErr));  // 20261126 ZJH 没有要记的
        QFile file(strPath);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray baOnDisk = file.readAll();
        file.close();  // 20261126 ZJH 开着的话下面重写头一行改不了名
        Wafer restored;
        QList<int> listUnsure;
        QByteArray baRewrite;
        QVERIFY2(restored.restore(baOnDisk, listUnsure, baRewrite, strErr), qPrintable(strErr));
        QCOMPARE(listUnsure, QList<int>{1});
        // 20261126 ZJH 恢复后把文件整个重写一遍，再读还是那样（第 1 颗不确定，不再新记）
        QVERIFY2(writeJournalHeader(strPath, baRewrite, strErr), qPrintable(strErr));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray baOnDisk2 = file.readAll();
        file.close();
        QCOMPARE(baOnDisk2, baRewrite);
        QVERIFY2(restored.restore(baOnDisk2, listUnsure, baRewrite, strErr), qPrintable(strErr));
        QVERIFY(listUnsure.isEmpty() && baRewrite.isEmpty());
        QCOMPARE(restored.dice()[0].eState, DieState::Unsure);
        // 20261126 ZJH 新的一片：头一行重写，上一片的行不在了
        QVERIFY2(writeJournalHeader(strPath, wafer.journalHeader(), strErr), qPrintable(strErr));
        QFile fileNew(strPath);
        QVERIFY(fileNew.open(QIODevice::ReadOnly));
        QCOMPARE(fileNew.readAll().count('\n'), 1);
    }

    // 20261126 ZJH 标定板标定的计算：散点排成格子（歪一点、混进杂点、缺一个点都行），拟合出 X、Y 像素当量和残差
    void boardGrid() {
        using boardcalib::GridPoint;
        // 20261126 ZJH 7 列 5 行，相邻两点 40 像素，整个歪 5°；顺序打乱；混进 3 个杂点
        QList<QPointF> listPx;
        for (int nRow = 0; nRow < 5; ++nRow) {
            for (int nCol = 0; nCol < 7; ++nCol) {
                listPx.append(QPointF(320, 240) + rotated(QPointF((nCol - 3) * 40.0, (nRow - 2) * 40.0), 5.0));
            }
        }
        std::reverse(listPx.begin(), listPx.end());
        listPx.swapItemsAt(3, 20);
        listPx << QPointF(20, 20) << QPointF(600, 30) << QPointF(333, 259);
        QList<GridPoint> listGrid;
        QString strErr;
        QVERIFY2(boardcalib::organizeGrid(listPx, listGrid, strErr), qPrintable(strErr));
        QCOMPARE(listGrid.size(), 35);
        // 20261126 ZJH 列号沿图像 X 增大、行号沿图像 Y 增大，从 0 起
        QCOMPARE(listGrid.first().nCol, 0);
        QCOMPARE(listGrid.first().nRow, 0);
        QCOMPARE(listGrid.last().nCol, 6);
        QCOMPARE(listGrid.last().nRow, 4);
        QVERIFY(listGrid.last().ptPx.x() > listGrid.first().ptPx.x() &&
                listGrid.last().ptPx.y() > listGrid.first().ptPx.y());
        BoardCalib calib;
        QVERIFY2(boardcalib::fitBoard(listGrid, 2.0, QStringLiteral("chess"), QStringLiteral("2026-11-26T18:00:00"),
                                      calib, strErr),
                 qPrintable(strErr));
        QVERIFY(calib.isValid());
        QCOMPARE(calib.nCols, 7);
        QCOMPARE(calib.nRows, 5);
        QCOMPARE(calib.nPoints, 35);
        QVERIFY(std::abs(calib.dMmPerPxX - 0.05) < 1e-9 && std::abs(calib.dMmPerPxY - 0.05) < 1e-9);
        QVERIFY(calib.dRmsPx < 1e-6 && calib.dMaxPx < 1e-6);
        // 20261126 ZJH 像素不是正方的（X 方向 40 像素一格、Y 方向 50 像素一格）：两个方向各出各的
        listPx.clear();
        for (int nRow = 0; nRow < 4; ++nRow) {
            for (int nCol = 0; nCol < 6; ++nCol) {
                listPx.append(QPointF(100 + nCol * 40.0, 80 + nRow * 50.0));
            }
        }
        QVERIFY(boardcalib::organizeGrid(listPx, listGrid, strErr));
        QVERIFY(boardcalib::fitBoard(listGrid, 2.0, QStringLiteral("dots"), QStringLiteral("t"), calib, strErr));
        QVERIFY(std::abs(calib.dMmPerPxX - 0.05) < 1e-9 && std::abs(calib.dMmPerPxY - 0.04) < 1e-9);
        // 20261126 ZJH 一个点量偏了 2 像素：残差里看得出是它
        listPx[9] += QPointF(2, 0);
        QVERIFY(boardcalib::organizeGrid(listPx, listGrid, strErr));
        QVERIFY(boardcalib::fitBoard(listGrid, 2.0, QStringLiteral("dots"), QStringLiteral("t"), calib, strErr));
        QVERIFY(calib.dMaxPx > 1.5 && calib.dMaxPx < 2.0 && calib.dRmsPx < 0.6);
        const auto itWorst =
            std::max_element(listGrid.cbegin(), listGrid.cend(),
                             [](const GridPoint& a, const GridPoint& b) { return a.dResPx < b.dResPx; });
        QCOMPARE(itWorst->nCol, 3);
        QCOMPARE(itWorst->nRow, 1);
        // 20261126 ZJH 板中间缺一个点（脏了没找到）：其余的照样排进去
        listPx[9] -= QPointF(2, 0);
        listPx.removeAt(14);
        QVERIFY(boardcalib::organizeGrid(listPx, listGrid, strErr));
        QCOMPARE(listGrid.size(), 23);
        // 20261126 ZJH 把关（评审：排错了不能报成功）。
        // 交错排的点（下一行错开半格，像六角排的圆点板）：排得进一个斜的格子，拟合残差是 0，但两个方向不垂直——不认
        {
            QList<QPointF> listHex;
            for (int nRow = 0; nRow < 7; ++nRow) {
                for (int nCol = 0; nCol < 8; ++nCol) {
                    listHex.append(QPointF(100 + nCol * 40.0 + (nRow % 2) * 20.0, 80 + nRow * 34.641));
                }
            }
            QList<GridPoint> listHexGrid;
            BoardCalib calibHex;
            const bool bHexOk =
                boardcalib::organizeGrid(listHex, listHexGrid, strErr) &&
                boardcalib::fitBoard(listHexGrid, 2.0, QStringLiteral("dots"), QStringLiteral("t"), calibHex, strErr);
            // 20261126 ZJH 拟合时就拦住（它等于一块斜 45° 的板、两个方向间距不一样）
            QVERIFY2(
                !bHexOk,
                qPrintable(
                    QStringLiteral("交错排的点标出了 X %1、Y %2").arg(calibHex.dMmPerPxX).arg(calibHex.dMmPerPxY)));
            QVERIFY2(strErr.contains(QStringLiteral("横平竖直")), qPrintable(strErr));
            QList<GridPoint> listSolved;
            QVERIFY(!boardcalib::solveBoard({listHex}, 2.0, QStringLiteral("dots"), QStringLiteral("t"), calibHex,
                                            listSolved, strErr));
            QVERIFY2(strErr.contains(QStringLiteral("横平竖直")), qPrintable(strErr));
        }
        // 20261126 ZJH 板斜着但两个方向比例一样（正常的板随便怎么转都行）、板摆正但像素不是正方的（线扫）：都认
        {
            QList<QPointF> listTilted, listAniso;
            for (int nRow = 0; nRow < 5; ++nRow) {
                for (int nCol = 0; nCol < 6; ++nCol) {
                    listTilted.append(QPointF(320, 240) +
                                      rotated(QPointF((nCol - 2.5) * 40.0, (nRow - 2) * 40.0), 30.0));
                    listAniso.append(QPointF(100 + nCol * 40.0, 80 + nRow * 52.0) + rotated(QPointF(nCol * 0.0, 0), 0));
                }
            }
            QList<GridPoint> listOk;
            BoardCalib calibOk;
            QVERIFY(boardcalib::organizeGrid(listTilted, listOk, strErr));
            QVERIFY2(boardcalib::fitBoard(listOk, 2.0, QStringLiteral("dots"), QStringLiteral("t"), calibOk, strErr),
                     qPrintable(strErr));
            QVERIFY(std::abs(calibOk.dMmPerPxX - 0.05) < 1e-9 && std::abs(calibOk.dMmPerPxY - 0.05) < 1e-9);
            QVERIFY(boardcalib::organizeGrid(listAniso, listOk, strErr));
            QVERIFY2(boardcalib::fitBoard(listOk, 2.0, QStringLiteral("dots"), QStringLiteral("t"), calibOk, strErr),
                     qPrintable(strErr));
            QVERIFY(std::abs(calibOk.dMmPerPxX - 0.05) < 1e-9 && std::abs(calibOk.dMmPerPxY - 2.0 / 52.0) < 1e-9);
        }
        // 20261126 ZJH 排好的格子里有一个点偏了半格（排串了）：残差离谱，不认
        {
            QList<QPointF> listOff;
            for (int nRow = 0; nRow < 4; ++nRow) {
                for (int nCol = 0; nCol < 6; ++nCol) {
                    listOff.append(QPointF(100 + nCol * 40.0, 80 + nRow * 40.0));
                }
            }
            QList<GridPoint> listOffGrid;
            QVERIFY(boardcalib::organizeGrid(listOff, listOffGrid, strErr));
            listOffGrid[8].ptPx += QPointF(20, 0);
            BoardCalib calibOff;
            QVERIFY(
                !boardcalib::fitBoard(listOffGrid, 2.0, QStringLiteral("dots"), QStringLiteral("t"), calibOff, strErr));
            QVERIFY2(strErr.contains(QStringLiteral("对不上")), qPrintable(strErr));
        }
        // 20261126 ZJH 几种找法里挑：一组杂点太多排不成、一组只有板的一角、一组是整块板——取整块板那一组
        {
            QList<QPointF> listFull, listPart;
            for (int nRow = 0; nRow < 5; ++nRow) {
                for (int nCol = 0; nCol < 7; ++nCol) {
                    listFull.append(QPointF(100 + nCol * 40.0, 80 + nRow * 40.0));
                    if (nRow < 3 && nCol < 3) {
                        listPart.append(listFull.last());
                    }
                }
            }
            const QList<QPointF> listJunk{QPointF(5, 5), QPointF(300, 9), QPointF(77, 190), QPointF(250, 260)};
            BoardCalib calibBest;
            QList<GridPoint> listSolved;
            QVERIFY2(boardcalib::solveBoard({listJunk, listPart, listFull}, 2.0, QStringLiteral("chess"),
                                            QStringLiteral("t"), calibBest, listSolved, strErr),
                     qPrintable(strErr));
            QCOMPARE(calibBest.nPoints, 35);
            QCOMPARE(listSolved.size(), 35);
            QVERIFY(std::abs(calibBest.dMmPerPxX - 0.05) < 1e-9);
            // 20261126 ZJH 都不行：说最接近的那一组的原因；一组都没有也明确说
            QVERIFY(!boardcalib::solveBoard({listJunk}, 2.0, QStringLiteral("chess"), QStringLiteral("t"), calibBest,
                                            listSolved, strErr));
            QVERIFY(!strErr.isEmpty());
            QVERIFY(!boardcalib::solveBoard({}, 2.0, QStringLiteral("chess"), QStringLiteral("t"), calibBest,
                                            listSolved, strErr));
            QVERIFY2(strErr.contains(QStringLiteral("没找到")), qPrintable(strErr));
        }
        // 20261126 ZJH 点太少、排成一条线、只有两行、间距没填：明确说
        QVERIFY(!boardcalib::organizeGrid({QPointF(0, 0), QPointF(40, 0), QPointF(80, 0)}, listGrid, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("至少要 9 个")), qPrintable(strErr));
        QList<QPointF> listLine;
        for (int i = 0; i < 12; ++i) {
            listLine.append(QPointF(50 + i * 40.0, 100));
        }
        QVERIFY(!boardcalib::organizeGrid(listLine, listGrid, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("排不成格子")), qPrintable(strErr));
        QList<QPointF> listTwoRows = listLine;
        for (int i = 0; i < 12; ++i) {
            listTwoRows.append(QPointF(50 + i * 40.0, 140));
        }
        QVERIFY(!boardcalib::organizeGrid(listTwoRows, listGrid, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("排不成格子")), qPrintable(strErr));
        QVERIFY(boardcalib::organizeGrid(listPx, listGrid, strErr));
        QVERIFY(!boardcalib::fitBoard(listGrid, 0, QStringLiteral("dots"), QStringLiteral("t"), calib, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("还没填")), qPrintable(strErr));
    }

    // 20261126 ZJH 各相机标定 Mark 的模板文件放在方案目录 calib/ 下，跟方案一起存、一起读；删了也跟着删
    void calibModelFiles() {
        QTemporaryDir tmp;
        Document doc;
        doc.project.strName = QStringLiteral("蓝膜线");
        Camera camera;
        camera.nId = 1;
        camera.strName = QStringLiteral("相机1");
        camera.strKind = QStringLiteral("sim");
        doc.project.listCameras = {camera};
        doc.project.nNextId = 2;
        Recipe recipe;
        recipe.nNo = 1;
        recipe.strName = QStringLiteral("品种1");
        doc.mapRecipes.insert(1, recipe);
        doc.project.nNextRecipeNo = 2;
        doc.mapCalibModels.insert(calibModelFileName(1, QStringLiteral("shm")), QByteArray("模板字节"));
        doc.mapCalibModels.insert(calibModelFileName(12, QStringLiteral("shm")), QByteArray("另一台"));
        QCOMPARE(calibModelsOf(doc, 1).keys(),
                 QStringList{QStringLiteral("shm")});  // 20261126 ZJH 相机 12 的不算相机 1 的
        QCOMPARE(calibModelsOf(doc, 1).value(QStringLiteral("shm")), QByteArray("模板字节"));
        QVERIFY(calibModelsOf(doc, 2).isEmpty());
        ProjectStore store(tmp.path());
        QString strErr;
        QVERIFY2(store.save(doc, strErr), qPrintable(strErr));
        QVERIFY(QFileInfo::exists(tmp.filePath(QStringLiteral("calib/camera1.shm"))));
        ProjectStore storeAgain(tmp.path());
        OpenResult opened = storeAgain.open();
        QVERIFY2(opened.bOk, qPrintable(opened.strErr));
        QCOMPARE(opened.doc.mapCalibModels, doc.mapCalibModels);
        // 20261126 ZJH 重新训练换了内容、另一台的删了：文件跟着变
        opened.doc.mapCalibModels.insert(calibModelFileName(1, QStringLiteral("shm")), QByteArray("新模板"));
        opened.doc.mapCalibModels.remove(calibModelFileName(12, QStringLiteral("shm")));
        QVERIFY2(storeAgain.save(opened.doc, strErr), qPrintable(strErr));
        QVERIFY(!QFileInfo::exists(tmp.filePath(QStringLiteral("calib/camera12.shm"))));
        QFile file(tmp.filePath(QStringLiteral("calib/camera1.shm")));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("新模板"));
    }

    // 20261126 ZJH 结果文件：BOM、列、四个角和核对差、每颗一行、汇总行；片号当文件名
    void resultFile() {
        Wafer wafer = readyWafer(QStringLiteral("LOT,7"));
        QVERIFY(wafer.finalize().bOk);
        bluefilm::Die die;
        int nRemain = 0;
        QByteArray baJournal;
        const QDateTime dtNow(QDate(2026, 11, 26), QTime(10, 0, 0));
        wafer.next(dtNow, die, nRemain, baJournal);
        wafer.next(dtNow, die, nRemain, baJournal);
        wafer.fail(2, dtNow, baJournal);
        wafer.next(dtNow, die, nRemain, baJournal);
        const QByteArray baCsv = wafer.resultCsv();
        QVERIFY(baCsv.startsWith("\xEF\xBB\xBF"));
        const QStringList listLines = QString::fromUtf8(baCsv.mid(3)).split(QStringLiteral("\r\n"), Qt::SkipEmptyParts);
        QCOMPARE(listLines.first(), QStringLiteral("# 片号,\"LOT,7\""));  // 20261126 ZJH 有逗号的片号加引号
        QVERIFY(listLines.contains(QStringLiteral("# 角1实测,30.0000,40.0000")));
        QVERIFY(listLines.contains(QStringLiteral("# 角4实测,32.4000,39.0000")));
        QVERIFY(listLines.contains(QStringLiteral("# 角4核对差(mm),0.0000")));
        const qsizetype nHeader = listLines.indexOf(QStringLiteral("片号,时间,晶粒号,行,列,X,Y,取料状态,取的时间"));
        QVERIFY(nHeader > 0);
        QCOMPARE(listLines.size(), nHeader + 1 + 6 + 1);  // 20261126 ZJH 表头、6 颗、汇总
        QVERIFY2(listLines[nHeader + 1].startsWith(
                     QStringLiteral("\"LOT,7\",2026-11-26T09:00:00.000,1,1,1,30.0000,40.0000,已取,")),
                 qPrintable(listLines[nHeader + 1]));
        QVERIFY(listLines[nHeader + 2].contains(QStringLiteral(",取失败,")));
        QVERIFY(listLines[nHeader + 3].contains(QStringLiteral(",已给出,")));
        QVERIFY(listLines[nHeader + 4].endsWith(QStringLiteral(",未取,")));
        QCOMPARE(listLines.last(), QStringLiteral("汇总,共 6 颗,已取 1,取失败 1,不确定 0,没取 4"));
        // 20261126 ZJH 片号没给：日期_时间；片号里文件名不许的字符换掉
        QCOMPARE(waferIdFromTime(QDateTime(QDate(2026, 11, 26), QTime(9, 5, 7))), QStringLiteral("20261126_090507"));
        QCOMPARE(waferFileStem(QStringLiteral("A/B:C*1 "), dtNow), QStringLiteral("A_B_C_1"));
        QCOMPARE(waferFileStem(QStringLiteral("  "), dtNow), QStringLiteral("20261126_100000"));
    }

    // 20261126 ZJH 方案、品种文件：蓝膜的字段写得出去、读得回来；没有蓝膜的文件逐字节不变；错的值明确拒绝
    void modelJson() {
        Project project;
        project.strName = QStringLiteral("蓝膜线");
        project.nNextId = 10;
        Camera camera = TrueCamera{3.0}.camera(1.25, -0.5);
        camera.strKind = QStringLiteral("sim");
        camera.calib.listPoints = ninePoints(TrueCamera{3.0}, {10, 40}, 2.0, {10, 40});
        camera.calib.dRmsPx = 0.123;
        camera.dCalibStepMm = 1.5;
        project.listCameras = {camera};
        Station station;
        station.nId = 2;
        station.strName = QStringLiteral("工位1");
        station.nPlcBase = 100;
        Shot shot;
        shot.nId = 3;
        shot.strName = QStringLiteral("拍照位1");
        shot.nNo = 1;
        shot.acquire.listCameraIds = {1};
        shot.listTools = {{4, QStringLiteral("source"), QStringLiteral("图像源")},
                          {5, QStringLiteral("shape"), QStringLiteral("轮廓匹配")}};
        station.listShots = {shot};
        project.listStations = {station};
        // 20261126 ZJH 还没用蓝膜（除了相机标定）：拍照位、工位写出来的和原来一样
        const QByteArray baPlain = projectToBytes(project);
        QVERIFY(!baPlain.contains("startCorner") && !baPlain.contains("\"axis\"") && baPlain.contains("\"calib\""));
        Project projectNoCalib = project;
        projectNoCalib.listCameras[0] = Camera{};
        projectNoCalib.listCameras[0].nId = 1;
        projectNoCalib.listCameras[0].strName = QStringLiteral("相机1");
        projectNoCalib.listCameras[0].strKind = QStringLiteral("sim");
        const QByteArray baNoCalib = projectToBytes(projectNoCalib);
        QVERIFY(!baNoCalib.contains("calib") && !baNoCalib.contains("nozzle"));
        // 20261126 ZJH 阵列拍照位
        Shot& shotEdit = project.listStations[0].listShots[0];
        shotEdit.strPieces = QStringLiteral("array");
        shotEdit.array.nStartCorner = 3;
        shotEdit.array.bRowFirst = false;
        shotEdit.array.bCheckCorner4 = false;
        shotEdit.array.dCheckTolMm = 0.2;
        shotEdit.array.nMaxFind = 60;
        // 20261126 ZJH 标定页的东西存在相机下面：Mark 模板的参数、标定方式、标定板的间距和结果
        Camera& cameraEdit = project.listCameras[0];
        cameraEdit.jsonCalibMark =
            JsonNode::object({{QStringLiteral("box"), JsonNode::object({{"x", JsonNode::number(499.5)},
                                                                        {"y", JsonNode::number(399.5)},
                                                                        {"w", JsonNode::number(220)},
                                                                        {"h", JsonNode::number(220)}})}});
        cameraEdit.strCalibMethod = QStringLiteral("dots");
        cameraEdit.dBoardPitchMm = 2.5;
        cameraEdit.board.strKind = QStringLiteral("dots");
        cameraEdit.board.dPitchMm = 2.5;
        cameraEdit.board.nCols = 9;
        cameraEdit.board.nRows = 7;
        cameraEdit.board.nPoints = 63;
        cameraEdit.board.dMmPerPxX = 0.0251;
        cameraEdit.board.dMmPerPxY = 0.0249;
        cameraEdit.board.dRmsPx = 0.08;
        cameraEdit.board.dMaxPx = 0.3;
        cameraEdit.board.strTime = QStringLiteral("2026-11-26T18:00:00");
        QVERIFY(!baNoCalib.contains("board") && !baNoCalib.contains("calibMethod"));
        QVERIFY(plc::placeAxisDefault(project.listStations[0].plcHandshake));
        QCOMPARE(project.listStations[0].plcHandshake.nAxis, 18);
        QVERIFY(!plc::placeAxisDefault(project.listStations[0].plcHandshake));  // 20261126 ZJH 设过了
        Project back;
        QString strErr;
        QVERIFY2(projectFromJson(parsed(projectToBytes(project)), back, strErr), qPrintable(strErr));
        QCOMPARE(back, project);
        QVERIFY(back.listCameras[0].calib.isValid());
        // 20261126 ZJH HALCON 标定板：方式 plate、描述文件名、结果里记用的哪个描述文件（不排行列，列数行数是 0）
        {
            Project projectPlate = project;
            Camera& cameraPlate = projectPlate.listCameras[0];
            cameraPlate.strCalibMethod = QStringLiteral("plate");
            cameraPlate.strPlateFile = QStringLiteral("calplate_40mm.cpd");
            cameraPlate.board.strKind = QStringLiteral("plate");
            cameraPlate.board.strPlate = QStringLiteral("calplate_40mm.cpd");
            cameraPlate.board.nCols = 0;
            cameraPlate.board.nRows = 0;
            Project backPlate;
            QVERIFY2(projectFromJson(parsed(projectToBytes(projectPlate)), backPlate, strErr), qPrintable(strErr));
            QCOMPARE(backPlate, projectPlate);
            QVERIFY(!baNoCalib.contains("plateFile"));
        }
        QVERIFY(hasArrayShot(back.listStations[0]));
        // 20261126 ZJH 错的值：起点角 5、标定系数不可逆、轴位和序列号重叠
        const auto reject = [&](const QByteArray& baFrom, const QByteArray& baTo, const QString& strPart) {
            QByteArray baBad = projectToBytes(project);
            QVERIFY2(baBad.contains(baFrom), baFrom.constData());
            baBad.replace(baFrom, baTo);
            QString strWhy;
            Project projectBad;
            QVERIFY2(!projectFromJson(parsed(baBad), projectBad, strWhy), baTo.constData());
            QVERIFY2(strWhy.contains(strPart), qPrintable(strWhy));
        };
        reject("\"startCorner\": 3", "\"startCorner\": 5", QStringLiteral("startCorner"));
        reject("\"axis\": 18", "\"axis\": 10", QStringLiteral("重叠"));
        reject("\"stepMm\": 1.5", "\"stepMm\": 0", QStringLiteral("步长"));
        // 20261126 ZJH 品种：阵列尺寸
        Recipe recipe;
        recipe.nNo = 1;
        recipe.strName = QStringLiteral("品种1");
        const QByteArray baRecipePlain = recipeToBytes(recipe);
        QVERIFY(!baRecipePlain.contains("arrays"));
        ArrayRecipe arr;
        arr.nRows = 10;
        arr.nCols = 20;
        arr.dPitchRow = 1.0;
        arr.dPitchCol = 1.2;
        arr.dTolPct = 8;
        arr.strOrigin = QStringLiteral("lr");
        arr.bRowsAlongX = false;
        recipe.mapArrays.insert(3, arr);
        Recipe recipeBack;
        QVERIFY2(recipeFromJson(parsed(recipeToBytes(recipe)), recipeBack, strErr), qPrintable(strErr));
        QCOMPARE(recipeBack, recipe);
        QVERIFY(recipeBack.mapArrays.value(3).isSet());
        QByteArray baBadRecipe = recipeToBytes(recipe);
        baBadRecipe.replace("\"lr\"", "\"middle\"");
        QVERIFY(!recipeFromJson(parsed(baBadRecipe), recipeBack, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("origin")), qPrintable(strErr));
        // 20261126 ZJH 填好没有：行列数、要用到的间距
        ArrayRecipe arrCheck;
        QVERIFY(!arrCheck.isSet());
        arrCheck.nRows = 1;
        arrCheck.nCols = 1;
        QVERIFY(!arrCheck.isSet());  // 20261126 ZJH 至少 2 颗
        arrCheck.nCols = 5;
        QVERIFY(!arrCheck.isSet());  // 20261126 ZJH 没填列距
        arrCheck.dPitchCol = 1.2;
        QVERIFY(arrCheck.isSet());  // 20261126 ZJH 只有 1 行不用行距
    }

    // 20261126 ZJH PLC：轴位缺省地址和撞区校验、回复数据占 4 个双字的校验、11 条指令码
    void plcMap() {
        PlcHandshake hs;
        QCOMPARE(hs.nAxis, -1);
        QCOMPARE(plc::plcReadSpan(hs),
                 (std::pair<int, int>{0, 18}));  // 20261126 ZJH 没用轴位的工位读的还是原来那 18 个字
        QString strErr;
        QVERIFY(!plc::checkArrayHandshake(hs, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("当前轴位")), qPrintable(strErr));
        QVERIFY(plc::placeAxisDefault(hs));
        QCOMPARE(hs.nAxis, plc::s_nAxis);
        QCOMPARE(plc::plcReadSpan(hs), (std::pair<int, int>{0, 22}));  // 20261126 ZJH +0 ~ +21 一次读完
        QVERIFY2(plc::checkHandshake(hs, strErr), qPrintable(strErr));
        QVERIFY2(plc::checkArrayHandshake(hs, strErr), qPrintable(strErr));
        // 20261126 ZJH 序列号占到 +18 以后：缺省地址被占，自动往后挪
        PlcHandshake hsLong;
        hsLong.nSerialWords = 14;  // 20261126 ZJH +8 ~ +21
        QVERIFY(plc::placeAxisDefault(hsLong));
        QCOMPARE(hsLong.nAxis, 22);
        // 20261126 ZJH 轴位挪到和序列号重叠：拦
        PlcHandshake hsBad = hs;
        QVERIFY(plc::setHandshakeOffset(hsBad, QStringLiteral("axis"), 16));
        QVERIFY(!plc::checkHandshake(hsBad, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("当前轴位")) && strErr.contains(QStringLiteral("重叠")),
                 qPrintable(strErr));
        // 20261126 ZJH 回复数据挪到 +44：+44 ~ +51 压到视觉状态（+48）
        hsBad = hs;
        hsBad.nReplyData = 44;
        QVERIFY2(plc::checkHandshake(hsBad, strErr),
                 qPrintable(strErr));  // 20261126 ZJH 单看握手区不重叠（回复数据算 2 个字）
        QVERIFY(!plc::checkArrayHandshake(hsBad, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("回复数据")) && strErr.contains(QStringLiteral("视觉状态")),
                 qPrintable(strErr));
        // 20261126 ZJH 寄存器表里有当前轴位那一行，回复数据说明写了占到哪
        bool bAxisRow = false;
        bool bReplyNote = false;
        for (const plc::RegisterRow& row : plc::registerPlan(100, {}, 3, false, hs)) {
            bAxisRow = bAxisRow || (row.nAddress == 118 && row.strField == QStringLiteral("axis") &&
                                    row.strMeaning.contains(QStringLiteral("当前轴位")));
            bReplyNote = bReplyNote || (row.strField == QStringLiteral("replyData") &&
                                        row.strMeaning.contains(QStringLiteral("+63")));
        }
        QVERIFY(bAxisRow && bReplyNote);
        // 20261126 ZJH 没用轴位的工位：寄存器表没有这一行
        for (const plc::RegisterRow& row : plc::registerPlan(100)) {
            QVERIFY(row.strField != QStringLiteral("axis"));
        }
        // 20261126 ZJH 指令码表 11 条（加上对位的三条共 14 条，见 tst_align_model）；缺省码互不相同；改码后认得出
        QCOMPARE(plc_cmd::all().size(), 16);  // 20261127 ZJH 加了一起拍；20261202 ZJH 加了对位（全拍）
        PlcSettings settings;
        QVERIFY2(plc_cmd::checkCodes(settings, strErr), qPrintable(strErr));
        QCOMPARE(plc_cmd::internalCode(settings, 22), plc::s_nCmdCorner);
        settings.mapCommandCodes.insert(plc::s_nCmdPickNext, 130);
        QCOMPARE(plc_cmd::internalCode(settings, 130), plc::s_nCmdPickNext);
        QCOMPARE(plc_cmd::internalCode(settings, 30), 0);
        settings.mapCommandCodes.insert(plc::s_nCmdPickFail, 130);
        QVERIFY(!plc_cmd::checkCodes(settings, strErr));  // 20261126 ZJH 重号
        QCOMPARE(plc::unscaledValue(-12345, 3), -12.345);
    }
};

QTEST_GUILESS_MAIN(TestBlueFilm)
#include "tst_bluefilm.moc"
