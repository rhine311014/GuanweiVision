// 20261119 ZJH 合成图用例（docs/04 P0“合成图”）：同种子同输出；真值与图一致（亚像素）
#include <QtTest>
#include <cmath>
#include <numbers>

#include "gw/acq/Synth.h"

namespace {

// 20261119 ZJH 读像素
int px(const gw::Image& img, int nX, int nY) {
    return img.constScanLine(nY)[nX];
}

// 20261119 ZJH 在第 nY 行上从左往右找由灰度 nA 变到 nB 的台阶，按覆盖比例算亚像素位置
// 台阶位于像素 k 内时：该像素值 v = A·f + B·(1−f)，f 为左侧比例，位置 = k − 0.5 + f
double stepPosition(const gw::Image& img, int nY, int nFrom, int nA, int nB) {
    for (int nX = nFrom; nX < img.width() - 1; ++nX) {
        const int nV = px(img, nX, nY);
        // 20261119 ZJH 落在两种灰度之间的第一个像素就是台阶所在
        if ((nV - nA) * (nV - nB) < 0 || (nV == nB && px(img, nX - 1, nY) == nA)) {
            const double dF = double(nB - nV) / double(nB - nA);
            return nX - 0.5 + dF;
        }
    }
    return -1;  // 20261119 ZJH 没找到
}

}  // namespace

// 20261119 ZJH 合成图测试类
class TstSynth : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261119 ZJH 同参数同种子：逐字节相同；换噪声种子：不同
    void deterministic() {
        gw::SynthSeries series;
        series.part = *gw::synthPreset(QStringLiteral("φ8 小件"));
        series.dNoiseSigma = 3;
        const gw::Image img1 = gw::renderSynth(gw::synthSeriesParams(series, 7));
        const gw::Image img2 = gw::renderSynth(gw::synthSeriesParams(series, 7));
        QVERIFY(img1 == img2);
        series.nSeed = 2;
        QVERIFY(gw::renderSynth(gw::synthSeriesParams(series, 7)) != img1);
        // 20261119 ZJH 第 n 张只由 (种子, n) 决定，与先生成哪张无关
        gw::SynthSeries series2 = series;
        const gw::SynthParams p5 = gw::synthSeriesParams(series2, 5);
        QCOMPARE(gw::synthSeriesParams(series2, 5).dCenterX, p5.dCenterX);
    }

    // 20261119 ZJH 无噪声、不转：亮边两条台阶的位置和真值差 < 0.02 像素
    void edgeSubpixel() {
        gw::SynthParams params;
        params.part = *gw::synthPreset(QStringLiteral("φ8 小件"));
        params.dCenterX = 450.37;  // 20261119 ZJH 故意放在非整数位置
        params.dCenterY = 290;
        params.dEdgeWidthDelta = 0.23;
        gw::SynthTruth truth;
        const gw::Image img = gw::renderSynth(params, &truth);
        const int nRow = 290 - 60;  // 20261119 ZJH 避开孔
        const double dLeft = stepPosition(img, nRow, 1, 40, 214);
        const double dRight = stepPosition(img, nRow, int(dLeft) + 2, 214, 126);
        const double dLeftTruth = truth.dCenterX - params.part.dWidth / 2;
        QVERIFY2(std::abs(dLeft - dLeftTruth) < 0.02, qPrintable(QString::number(dLeft - dLeftTruth)));
        QVERIFY2(std::abs((dRight - dLeft) - truth.dEdgeWidth) < 0.02,
                 qPrintable(QString::number(dRight - dLeft - truth.dEdgeWidth)));
        QCOMPARE(truth.dEdgeWidth, 26.23);
    }

    // 20261119 ZJH 转了角：按覆盖比例算孔的面积和重心，孔径和孔心与真值差 < 0.02 像素
    void holeSubpixel_data() {
        QTest::addColumn<QString>("strPreset");
        QTest::addColumn<double>("dAngle");
        QTest::newRow("φ8 不转") << "φ8 小件" << 0.0;
        QTest::newRow("φ8 转 3.7°") << "φ8 小件" << 3.7;
        QTest::newRow("φ12 转 -2.2°") << "φ12 大件" << -2.2;
    }
    void holeSubpixel() {
        QFETCH(QString, strPreset);
        QFETCH(double, dAngle);
        gw::SynthParams params;
        params.part = *gw::synthPreset(strPreset);
        params.dCenterX = 447.6;
        params.dCenterY = 293.2;
        params.dAngleDeg = dAngle;
        params.dHoleRDelta = 0.31;
        gw::SynthTruth truth;
        const gw::Image img = gw::renderSynth(params, &truth);
        const double dR = truth.dHoleDiameter / 2;
        double dArea = 0, dSumX = 0, dSumY = 0;  // 20261119 ZJH 孔的覆盖面积和一阶矩
        // 20261119 ZJH 孔周围一圈都在件本体上：覆盖比例 = (件灰度 − 值) / (件灰度 − 孔灰度)
        for (int nY = int(truth.dHoleY - dR - 3); nY <= int(truth.dHoleY + dR + 3); ++nY) {
            for (int nX = int(truth.dHoleX - dR - 3); nX <= int(truth.dHoleX + dR + 3); ++nX) {
                const double dCover = (126.0 - px(img, nX, nY)) / (126.0 - 18.0);
                dArea += dCover;
                dSumX += dCover * nX;
                dSumY += dCover * nY;
            }
        }
        const double dREst = std::sqrt(dArea / std::numbers::pi);
        QVERIFY2(std::abs(dREst - dR) < 0.02, qPrintable(QString::number(dREst - dR)));
        QVERIFY2(std::abs(dSumX / dArea - truth.dHoleX) < 0.02,
                 qPrintable(QString::number(dSumX / dArea - truth.dHoleX)));
        QVERIFY2(std::abs(dSumY / dArea - truth.dHoleY) < 0.02,
                 qPrintable(QString::number(dSumY / dArea - truth.dHoleY)));
    }

    // 20261124 ZJH 一图多件（docs/06）：一件时和单件画法逐字节相同；几件不重叠、各自的孔都在真值位置；反面孔在另一边；
    // 没有件时只有背景；预设名带件数
    void multiPieces() {
        gw::SynthParams params;
        params.part = *gw::synthPreset(QStringLiteral("φ8 小件"));
        params.dAngleDeg = 3;
        QVERIFY(gw::renderSynthMulti(params, {params}) == gw::renderSynth(params));
        gw::SynthSeries series;
        series.part = params.part;
        series.nPieces = 6;
        series.dFlipRatio = 0.5;
        const QList<gw::SynthParams> listPieces = gw::synthSeriesMulti(series, 3, 2);
        QCOMPARE(listPieces.size(), 6);
        QVERIFY(listPieces[1].bBad);  // 20261124 ZJH 强制第 2 件不良
        QList<gw::SynthTruth> listTruths;
        const gw::Image img = gw::renderSynthMulti(listPieces.front(), listPieces, &listTruths);
        QCOMPARE(img.width(), 1350);  // 20261124 ZJH 3 列 × 450
        QCOMPARE(img.height(), 684);  // 20261124 ZJH 2 行 × 342
        QCOMPARE(listTruths.size(), 6);
        int nFlipped = 0;
        for (int k = 0; k < 6; ++k) {
            const gw::SynthTruth& truth = listTruths[k];
            QCOMPARE(px(img, qRound(truth.dHoleX), qRound(truth.dHoleY)), 18);  // 20261124 ZJH 孔心是孔的灰度
            QCOMPARE(truth.bFlipped, listPieces[k].bFlipped);
            // 20261124 ZJH 反面：孔在件中心的左边（正面在右边，孔心 u = +60）
            QCOMPARE(truth.dHoleX < truth.dCenterX, truth.bFlipped);
            nFlipped += truth.bFlipped ? 1 : 0;
            for (int j = 0; j < k; ++j) {
                QVERIFY(std::hypot(truth.dCenterX - listTruths[j].dCenterX, truth.dCenterY - listTruths[j].dCenterY) >
                        300);  // 20261124 ZJH 不重叠
            }
        }
        QVERIFY(nFlipped > 0 && nFlipped < 6);
        QVERIFY(gw::synthSeriesMulti(series, 3, 2).front().dCenterX ==
                listPieces.front().dCenterX);  // 20261124 ZJH 可复现
        const gw::Image imgEmpty = gw::renderSynthMulti(params, {});
        QCOMPARE(px(imgEmpty, 450, 290), 40);
        QCOMPARE(gw::synthPresetPieces(QStringLiteral("φ8 小件 × 8")), 8);
        QCOMPARE(gw::synthPresetPieces(QStringLiteral("φ8 小件")), 1);
        QCOMPARE(gw::synthPresetPieces(QStringLiteral("φ8 小件 × 7")), 0);
        QCOMPARE(gw::synthPreset(QStringLiteral("φ8 小件 × 6"))->dWidth,
                 gw::synthPreset(QStringLiteral("φ8 小件"))->dWidth);
    }

    // 20261119 ZJH 曝光倍率：灰度按倍率变
    void exposure() {
        gw::SynthParams params;
        params.part = *gw::synthPreset(QStringLiteral("φ8 小件"));
        params.dExposure = 1.5;
        const gw::Image img = gw::renderSynth(params);
        QCOMPARE(px(img, 450 + 20, 290 - 60), 189);   // 20261119 ZJH 126 × 1.5
        QCOMPARE(px(img, 10, 10), 60);                // 20261119 ZJH 背景 40 × 1.5
        QCOMPARE(px(img, 450 - 140, 290 - 60), 255);  // 20261119 ZJH 亮边 214 × 1.5 截到 255
    }

    // 20261119 ZJH 不良件：偏差为设定量；良品偏差在小范围内；真值带不良标记
    void badParts() {
        gw::SynthSeries series;
        series.part = *gw::synthPreset(QStringLiteral("φ12 大件"));
        series.dBadRatio = 1.0;
        for (quint64 i = 1; i <= 20; ++i) {
            gw::SynthTruth truth;
            gw::renderSynth(gw::synthSeriesParams(series, i), &truth);
            QVERIFY(truth.bBad);
            const double dHoleDev = std::abs(truth.dHoleDiameter / 2 - 60);
            const double dEdgeDev = std::abs(truth.dEdgeWidth - 34);
            QVERIFY(std::abs(dHoleDev - 6) < 1e-9 || std::abs(dEdgeDev - 6) < 1e-9);  // 20261119 ZJH 坏在孔或边
        }
        series.dBadRatio = 0;
        for (quint64 i = 1; i <= 20; ++i) {
            const gw::SynthParams params = gw::synthSeriesParams(series, i);
            QVERIFY(!params.bBad);
            QVERIFY(std::abs(params.dHoleRDelta) <= 0.3 && std::abs(params.dEdgeWidthDelta) <= 0.3);
            QVERIFY(std::abs(params.dCenterX - 450) <= 25 && std::abs(params.dAngleDeg) <= 4);
        }
        QVERIFY(gw::synthSeriesParams(series, 3, true).bBad);  // 20261119 ZJH 强制不良
    }

    // 20261119 ZJH 真值 JSON 往返；预设
    void truthJsonAndPresets() {
        gw::SynthTruth truth;
        truth.dHoleDiameter = 80.5;
        truth.bBad = true;
        const auto back = gw::SynthTruth::fromJson(truth.toJson());
        QVERIFY(back);
        QCOMPARE(back->dHoleDiameter, 80.5);
        QVERIFY(back->bBad);
        QVERIFY(!gw::SynthTruth::fromJson(QJsonObject{}));
        QCOMPARE(gw::synthPresetNames().size(),
                 6);  // 20261124 ZJH 两个单件、两个一图多件、一个线扫；20261126 ZJH 一个蓝膜模拟
        QVERIFY(!gw::synthPreset(QStringLiteral("φ99")));
    }
};

QTEST_GUILESS_MAIN(TstSynth)
#include "tst_synth.moc"
