// 20261129 ZJH 异常检测后处理用例（docs/21）：和标注软件 AnomalyPostprocess 逐条一样——容忍度去掉最亮的一份、
// 分割阈值出区域（等于阈值算区域）、最小面积扔小块（一块不剩压到线下）、限定域、区域的掩模、等于分类阈值算好、
// 参数不对和图坏了明确报；包里后处理缺省时用模型给的分数；双阈值往外长（没种子的一片不算）；好件底图读写、
// 从好件算、换成 z、尺寸不对和文件坏了明确报。纯计算，不要 HALCON
#include <QJsonArray>
#include <QJsonObject>
#include <QtTest>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

#include "../../06检测工具/tools/src/AnomalyPost.h"

using namespace gw;

namespace {

// 20261129 ZJH 一张 nW × nH 的异常图，全是 fBase
std::vector<float> flat(int nW, int nH, float fBase) {
    return std::vector<float>(static_cast<size_t>(nW) * nH, fBase);
}

// 20261129 ZJH 在 (x0, y0) 起涂一块 w × h 的 fValue
void paint(std::vector<float>& vec, int nW, int x0, int y0, int w, int h, float fValue) {
    for (int y = y0; y < y0 + h; ++y) {
        for (int x = x0; x < x0 + w; ++x) {
            vec[static_cast<size_t>(y) * nW + x] = fValue;
        }
    }
}

}  // namespace

class TstAnomalyPost : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261129 ZJH 只有分类阈值：图分数 = 最大分数；大于阈值判异常、等于算好；没有分割阈值不出区域
    void maxOnly() {
        std::vector<float> vec = flat(20, 10, 0.1f);
        paint(vec, 20, 5, 5, 1, 1, 0.7f);
        AnomalyPostParams p;
        p.dClsThreshold = 0.5;
        AnomalyPostResult out;
        QString strErr;
        QVERIFY2(postprocessAnomaly(vec.data(), 20, 10, {}, p, out, strErr), qPrintable(strErr));
        QCOMPARE(out.dScore, static_cast<double>(0.7f));
        QVERIFY(out.bNok);
        QVERIFY(out.vecRegion.empty());
        p.dClsThreshold = static_cast<double>(0.7f);
        QVERIFY(postprocessAnomaly(vec.data(), 20, 10, {}, p, out, strErr));
        QVERIFY(!out.bNok);  // 20261129 ZJH 等于阈值算好（标注软件、交付包说明同一口径）
    }

    // 20261129 ZJH 容忍度：200 个像素去掉最大的 floor(0.02 × 200) = 4 个，剩下最大的是第 5 大
    void tolerance() {
        std::vector<float> vec = flat(20, 10, 0.0f);
        for (int i = 0; i < 10; ++i) {
            vec[static_cast<size_t>(i)] = 1.0f - 0.05f * i;  // 20261129 ZJH 1.0、0.95、0.9 ……
        }
        AnomalyPostParams p;
        p.dClsThreshold = 0.5;
        p.dTolerance = 0.02;
        AnomalyPostResult out;
        QString strErr;
        QVERIFY(postprocessAnomaly(vec.data(), 20, 10, {}, p, out, strErr));
        QCOMPARE(out.dScore, static_cast<double>(1.0f - 0.05f * 4));
        // 20261129 ZJH 容忍度最多 50%，超了明确报
        p.dTolerance = 0.6;
        QVERIFY(!postprocessAnomaly(vec.data(), 20, 10, {}, p, out, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("容忍度")), qPrintable(strErr));
    }

    // 20261129 ZJH 分割阈值：≥ 它的像素是区域，8 连通拆块（对角相连算一块）
    void segRegions() {
        std::vector<float> vec = flat(20, 10, 0.1f);
        paint(vec, 20, 2, 2, 2, 2, 0.8f);   // 20261129 ZJH 一块 4 像素
        paint(vec, 20, 10, 5, 1, 1, 0.6f);  // 20261129 ZJH 一个像素，正好等于分割阈值
        paint(vec, 20, 11, 6, 1, 1, 0.9f);  // 20261129 ZJH 和上一个对角相连
        AnomalyPostParams p;
        p.dClsThreshold = 0.5;
        p.bHasSegThreshold = true;
        p.dSegThreshold = 0.6;
        AnomalyPostResult out;
        QString strErr;
        QVERIFY(postprocessAnomaly(vec.data(), 20, 10, {}, p, out, strErr));
        QCOMPARE(out.nRegions, 2);
        QCOMPARE(static_cast<int>(out.vecRegion.size()), 200);
        QCOMPARE(out.vecRegion[5 * 20 + 10], static_cast<unsigned char>(1));  // 20261129 ZJH 等于阈值算区域
        int nOn = 0;
        for (const unsigned char c : out.vecRegion) {
            nOn += c;
        }
        QCOMPARE(nOn, 6);
        QCOMPARE(out.dScore, static_cast<double>(0.9f));
    }

    // 20261129 ZJH 最小面积：扔掉小块后图分数取留下的块里的最大；一块不剩压到线下、区域清空
    void minArea() {
        std::vector<float> vec = flat(20, 10, 0.1f);
        paint(vec, 20, 2, 2, 3, 3, 0.7f);    // 20261129 ZJH 9 像素的一块
        paint(vec, 20, 15, 1, 1, 1, 0.95f);  // 20261129 ZJH 一个亮点
        AnomalyPostParams p;
        p.dClsThreshold = 0.8;
        p.bHasSegThreshold = true;
        p.dSegThreshold = 0.5;
        p.nMinArea = 4;
        AnomalyPostResult out;
        QString strErr;
        QVERIFY(postprocessAnomaly(vec.data(), 20, 10, {}, p, out, strErr));
        QCOMPARE(out.nRegions, 1);
        QCOMPARE(out.dScore, static_cast<double>(0.7f));  // 20261129 ZJH 亮点被扔，分数降到大块的 0.7
        QVERIFY(!out.bNok);
        QCOMPARE(out.vecRegion[1 * 20 + 15], static_cast<unsigned char>(0));
        // 20261129 ZJH 下限 10：一块都不剩 → 分数 = min(分割阈值, 分类阈值 − 1e−7)，区域清空
        p.nMinArea = 10;
        QVERIFY(postprocessAnomaly(vec.data(), 20, 10, {}, p, out, strErr));
        QCOMPARE(out.nRegions, 0);
        QCOMPARE(out.dScore, 0.5);
        QVERIFY(!out.bNok);
        for (const unsigned char c : out.vecRegion) {
            QCOMPARE(c, static_cast<unsigned char>(0));
        }
        // 20261129 ZJH 图分数没过分割阈值时不做最小面积（区域里的小块原样留着）
        std::vector<float> low = flat(20, 10, 0.1f);
        paint(low, 20, 3, 3, 1, 1, 0.45f);
        p.dSegThreshold = 0.4;
        p.nMinArea = 10;
        p.dTolerance = 0.01;  // 20261129 ZJH 去掉最大的 2 个，图分数 0.1 < 分割阈值
        QVERIFY(postprocessAnomaly(low.data(), 20, 10, {}, p, out, strErr));
        QCOMPARE(out.dScore, static_cast<double>(0.1f));
        QCOMPARE(out.nRegions, 1);
        // 20261129 ZJH 有最小面积没有分割阈值：明确报
        p.bHasSegThreshold = false;
        QVERIFY(!postprocessAnomaly(low.data(), 20, 10, {}, p, out, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("面积")), qPrintable(strErr));
    }

    // 20261129 ZJH 限定域（归一化多边形）和区域的掩模：域外的高分不算；两者取交；不相交明确报
    void domainAndMask() {
        std::vector<float> vec = flat(20, 10, 0.1f);
        paint(vec, 20, 18, 8, 1, 1, 0.99f);  // 20261129 ZJH 右下角一个亮点
        AnomalyPostParams p;
        p.dClsThreshold = 0.5;
        p.listDomain = {{QPointF(0, 0), QPointF(0.5, 0), QPointF(0.5, 1), QPointF(0, 1)}};  // 20261129 ZJH 左半边
        AnomalyPostResult out;
        QString strErr;
        QVERIFY(postprocessAnomaly(vec.data(), 20, 10, {}, p, out, strErr));
        QCOMPARE(out.dScore, static_cast<double>(0.1f));
        QVERIFY(!out.bNok);
        // 20261129 ZJH 栅格化：像素中心落在多边形里才算（左半边正好 10 列）
        const std::vector<unsigned char> vecDom = rasterizeAnomalyDomain(p.listDomain, 20, 10);
        int nIn = 0;
        for (const unsigned char c : vecDom) {
            nIn += c;
        }
        QCOMPARE(nIn, 100);
        // 20261129 ZJH 掩模：只看右边 5 列 → 和左半边不相交，明确报
        std::vector<unsigned char> vecMask(200, 0);
        for (int y = 0; y < 10; ++y) {
            for (int x = 15; x < 20; ++x) {
                vecMask[static_cast<size_t>(y) * 20 + x] = 1;
            }
        }
        QVERIFY(!postprocessAnomaly(vec.data(), 20, 10, vecMask, p, out, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("一个像素都没有")), qPrintable(strErr));
        // 20261129 ZJH 没有限定域只有掩模：亮点在掩模里，判异常
        p.listDomain.clear();
        QVERIFY(postprocessAnomaly(vec.data(), 20, 10, vecMask, p, out, strErr));
        QVERIFY(out.bNok);
        // 20261129 ZJH 掩模大小不对
        QVERIFY(!postprocessAnomaly(vec.data(), 20, 10, std::vector<unsigned char>(5, 1), p, out, strErr));
    }

    // 20261129 ZJH 读模型包的 anomaly_post：照标注软件写的键；少于 3 个点的多边形丢掉；老包没有这一节 = 缺省
    void fromJson() {
        const QJsonObject obj{
            {QStringLiteral("tolerance"), 0.02},
            {QStringLiteral("seg_threshold"), 0.4},
            {QStringLiteral("min_area"), 12},
            {QStringLiteral("domain"), QJsonArray{QJsonArray{QJsonArray{0, 0}, QJsonArray{1, 0}, QJsonArray{1, 1}},
                                                  QJsonArray{QJsonArray{0, 0}, QJsonArray{1, 1}}}}};
        const AnomalyPostParams p = AnomalyPostParams::fromJson(obj, 0.48);
        QCOMPARE(p.dClsThreshold, 0.48);
        QCOMPARE(p.dTolerance, 0.02);
        QVERIFY(p.bHasSegThreshold);
        QCOMPARE(p.dSegThreshold, 0.4);
        QCOMPARE(p.nMinArea, 12);
        QCOMPARE(p.listDomain.size(), 1);
        QVERIFY(p.validate().isEmpty());
        QVERIFY(p.summary().contains(QStringLiteral("容忍度 2%")));
        const AnomalyPostParams old = AnomalyPostParams::fromJson(QJsonObject(), 0.48);
        QVERIFY(!old.bHasSegThreshold && old.dTolerance == 0 && old.nMinArea == 0 && old.listDomain.isEmpty());
        QVERIFY(old.summary().isEmpty());
    }

    // 20261129 ZJH 包里的后处理是缺省时用模型给的分数（和标注软件一样）：不从异常图重算；区域照出；
    // 扔小块一块不剩才压到线下，留下了不和像素分数混比；设了容忍度、限定域不能用模型分数；模型分数坏了明确报
    void modelScore() {
        AnomalyPostParams p;
        p.dClsThreshold = 0.25;
        QVERIFY(p.isDefault());
        std::vector<float> vec = flat(20, 10, 0.1f);
        paint(vec, 20, 2, 2, 3, 3, 0.9f);  // 20261129 ZJH 9 像素的一块，像素分数比模型分数高得多
        p.bModelScore = true;
        p.dModelScore = 0.3;
        AnomalyPostResult out;
        QString strErr;
        QVERIFY2(postprocessAnomaly(vec.data(), 20, 10, {}, p, out, strErr), qPrintable(strErr));
        QCOMPARE(out.dScore, 0.3);
        QVERIFY(out.bNok);
        QVERIFY(out.vecRegion.empty());
        // 20261129 ZJH 有分割阈值：出区域，分数不变
        p.bHasSegThreshold = true;
        p.dSegThreshold = 0.5;
        QVERIFY(!p.isDefault());
        QVERIFY(postprocessAnomaly(vec.data(), 20, 10, {}, p, out, strErr));
        QCOMPARE(out.nRegions, 1);
        QCOMPARE(out.dScore, 0.3);
        // 20261129 ZJH 面积下限 4：块留下，分数照旧是模型的 0.3（不取块里的像素最大 0.9）
        p.nMinArea = 4;
        QVERIFY(postprocessAnomaly(vec.data(), 20, 10, {}, p, out, strErr));
        QCOMPARE(out.nRegions, 1);
        QCOMPARE(out.dScore, 0.3);
        QVERIFY(out.bNok);
        // 20261129 ZJH 面积下限 10：一块不剩，压到判异常的分数下面，判好
        p.nMinArea = 10;
        QVERIFY(postprocessAnomaly(vec.data(), 20, 10, {}, p, out, strErr));
        QCOMPARE(out.nRegions, 0);
        QVERIFY(out.dScore < 0.25);
        QVERIFY(!out.bNok);
        // 20261129 ZJH 模型分数本来就在线下：一块不剩也不往上抬
        p.dModelScore = 0.1;
        QVERIFY(postprocessAnomaly(vec.data(), 20, 10, {}, p, out, strErr));
        QCOMPARE(out.dScore, 0.1);
        // 20261129 ZJH 设了容忍度、限定域：不能用模型分数
        p.dTolerance = 0.01;
        QVERIFY(!postprocessAnomaly(vec.data(), 20, 10, {}, p, out, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("重算")), qPrintable(strErr));
        p.dTolerance = 0;
        p.listDomain = {{QPointF(0, 0), QPointF(1, 0), QPointF(1, 1)}};
        QVERIFY(!postprocessAnomaly(vec.data(), 20, 10, {}, p, out, strErr));
        p.listDomain.clear();
        p.dModelScore = std::nan("");
        QVERIFY(!postprocessAnomaly(vec.data(), 20, 10, {}, p, out, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("不是一个数")), qPrintable(strErr));
    }

    // 20261129 ZJH 图坏了：不是数的分数、空图明确报，不当 0 分算合格
    void badMap() {
        std::vector<float> vec = flat(4, 4, 0.1f);
        vec[3] = std::numeric_limits<float>::quiet_NaN();
        AnomalyPostParams p;
        p.dClsThreshold = 0.5;
        AnomalyPostResult out;
        QString strErr;
        QVERIFY(!postprocessAnomaly(vec.data(), 4, 4, {}, p, out, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("不是数")), qPrintable(strErr));
        QVERIFY(!postprocessAnomaly(nullptr, 4, 4, {}, p, out, strErr));
        QVERIFY(!postprocessAnomaly(vec.data(), 0, 4, {}, p, out, strErr));
        p.dClsThreshold = std::nan("");
        QVERIFY(!postprocessAnomaly(flat(4, 4, 0).data(), 4, 4, {}, p, out, strErr));
    }
    // 20261129 ZJH 双阈值：≥ 0.5 的种子往外长到 ≥ 0.3 的地方；只有 0.3 ~ 0.5 没有种子的一片不算；最小面积按长出来的块算
    void hysteresis() {
        std::vector<float> vec = flat(30, 10, 0.1f);
        paint(vec, 30, 2, 2, 5, 5, 0.35f);  // 20261129 ZJH 25 像素偏亮
        paint(vec, 30, 4, 4, 1, 1, 0.8f);   // 20261129 ZJH 中间一个种子
        paint(vec, 30, 20, 2, 4, 4, 0.4f);  // 20261129 ZJH 16 像素偏亮，没有种子
        AnomalyPostParams p;
        p.dClsThreshold = 0.5;
        p.bHasSegThreshold = true;
        p.dSegThreshold = 0.5;
        AnomalyPostResult out;
        QString strErr;
        QVERIFY2(postprocessAnomaly(vec.data(), 30, 10, {}, p, out, strErr), qPrintable(strErr));
        QCOMPARE(out.nRegions, 1);
        QCOMPARE(std::count(out.vecRegion.begin(), out.vecRegion.end(), 1), 1);  // 20261129 ZJH 单阈值只有种子
        p.bHasSegLow = true;
        p.dSegLow = 0.3;
        QVERIFY2(postprocessAnomaly(vec.data(), 30, 10, {}, p, out, strErr), qPrintable(strErr));
        QCOMPARE(out.nRegions, 1);
        QCOMPARE(std::count(out.vecRegion.begin(), out.vecRegion.end(), 1), 25);  // 20261129 ZJH 长满那 25 个
        QVERIFY(!out.vecRegion[static_cast<size_t>(3) * 30 + 21]);                // 20261129 ZJH 没种子的那片不算
        QCOMPARE(out.dScore, static_cast<double>(0.8f));
        QVERIFY(out.bNok);
        // 20261129 ZJH 最小面积 10：单阈值时种子 1 个像素被扔、判好；双阈值长成 25 个留下、判异常
        p.nMinArea = 10;
        QVERIFY(postprocessAnomaly(vec.data(), 30, 10, {}, p, out, strErr));
        QCOMPARE(out.nRegions, 1);
        QVERIFY(out.bNok);
        p.bHasSegLow = false;
        QVERIFY(postprocessAnomaly(vec.data(), 30, 10, {}, p, out, strErr));
        QCOMPARE(out.nRegions, 0);
        QVERIFY(!out.bNok);
        // 20261129 ZJH 读包：seg_low_threshold
        const AnomalyPostParams pj = AnomalyPostParams::fromJson(
            QJsonObject{{QStringLiteral("seg_threshold"), 0.5}, {QStringLiteral("seg_low_threshold"), 0.3}}, 0.5);
        QVERIFY(pj.bHasSegLow);
        QCOMPARE(pj.dSegLow, 0.3);
        QVERIFY(!pj.isDefault());
        QVERIFY(pj.summary().contains(QStringLiteral("往外长到 0.3")));
        // 20261129 ZJH 不对的：没有分割阈值、不小于分割阈值、不是数
        AnomalyPostParams bad = p;
        bad.bHasSegLow = true;
        bad.dSegLow = 0.5;
        QVERIFY(!postprocessAnomaly(vec.data(), 30, 10, {}, bad, out, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("要小于")), qPrintable(strErr));
        bad.dSegLow = std::nan("");
        QVERIFY(!postprocessAnomaly(vec.data(), 30, 10, {}, bad, out, strErr));
        bad.dSegLow = 0.3;
        bad.bHasSegThreshold = false;
        bad.nMinArea = 0;
        QVERIFY(!postprocessAnomaly(vec.data(), 30, 10, {}, bad, out, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("要有异常区域的分数")), qPrintable(strErr));
    }

    // 20261129 ZJH 好件底图：从 3 张好件算（均值、样本标准差、下限 = 0.5 × 中位数）；写成文件再读回一样；
    // 换成 z：平时就亮的地方压下去，平时暗的地方一点异常就显出来
    void normalMap() {
        constexpr int nW = 4, nH = 2;
        std::vector<std::vector<float>> vecMaps(3, flat(nW, nH, 0.0f));
        for (int k = 0; k < 3; ++k) {
            for (int i = 0; i < nW * nH; ++i) {
                vecMaps[static_cast<size_t>(k)][static_cast<size_t>(i)] =
                    0.1f + 0.01f * (k - 1);  // 20261129 ZJH 波动 0.01
            }
            vecMaps[static_cast<size_t>(k)][0] =
                0.8f + 0.1f * (k - 1);  // 20261129 ZJH 第 0 个像素平时就亮（边缘）、波动 0.1
        }
        AnomalyNormalMap map;
        QString strErr;
        QVERIFY2(AnomalyNormalMap::fromSamples(vecMaps, nW, nH, {}, map, strErr), qPrintable(strErr));
        QCOMPARE(map.nImages, 3);
        QVERIFY(std::abs(map.vecMean[0] - 0.8f) < 1e-6f);
        QVERIFY(std::abs(map.vecStd[0] - 0.1f) < 1e-6f);
        QVERIFY(std::abs(map.vecStd[1] - 0.01f) < 1e-6f);
        QVERIFY(std::abs(map.dStdFloor - 0.005) < 1e-6);  // 20261129 ZJH 中位数 0.01 的一半
        // 20261129 ZJH 写成文件读回
        const QByteArray ba = map.toBytes();
        QCOMPARE(ba.size(), 16 + nW * nH * 8);
        const QJsonObject objSec{{QStringLiteral("file"), QStringLiteral("normal_map.bin")},
                                 {QStringLiteral("std_floor"), map.dStdFloor},
                                 {QStringLiteral("images"), 3}};
        AnomalyNormalMap back;
        QVERIFY2(AnomalyNormalMap::parse(objSec, ba, back, strErr), qPrintable(strErr));
        QCOMPARE(back.nWidth, nW);
        QCOMPARE(back.nHeight, nH);
        QVERIFY(back.vecMean == map.vecMean);
        QVERIFY(back.vecStd == map.vecStd);
        QCOMPARE(back.nImages, 3);
        // 20261129 ZJH 换成 z：边缘 0.9（平时 0.8）→ 1；暗处 0.15（平时 0.1）→ 5
        std::vector<float> vecLive = flat(nW, nH, 0.1f);
        vecLive[0] = 0.9f;
        vecLive[5] = 0.15f;
        std::vector<float> vecZ;
        QVERIFY2(applyAnomalyNormalMap(vecLive.data(), nW, nH, back, vecZ, strErr), qPrintable(strErr));
        QVERIFY(std::abs(vecZ[0] - 1.0f) < 1e-4f);
        QVERIFY(std::abs(vecZ[5] - 5.0f) < 1e-3f);
        QVERIFY(std::abs(vecZ[1]) < 1e-4f);
        // 20261129 ZJH 波动是 0 的地方按下限除
        back.vecStd[2] = 0.0f;
        QVERIFY(applyAnomalyNormalMap(vecLive.data(), nW, nH, back, vecZ, strErr));
        QVERIFY(std::abs(vecZ[2]) < 1e-4f);
        vecLive[2] = 0.11f;
        QVERIFY(applyAnomalyNormalMap(vecLive.data(), nW, nH, back, vecZ, strErr));
        QVERIFY(std::abs(vecZ[2] - 2.0f) < 1e-3f);  // 20261129 ZJH 0.01 / 0.005
        // 20261129 ZJH 尺寸不对
        QVERIFY(!applyAnomalyNormalMap(vecLive.data(), nW, nH + 1, back, vecZ, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("不一样大")), qPrintable(strErr));
        // 20261129 ZJH 限定要算的地方：中位数只拿 1 的像素（只留第 0 个，中位数 0.1）
        std::vector<unsigned char> vecValid(static_cast<size_t>(nW * nH), 0);
        vecValid[0] = 1;
        QVERIFY(AnomalyNormalMap::fromSamples(vecMaps, nW, nH, vecValid, map, strErr));
        QVERIFY(std::abs(map.dStdFloor - 0.05) < 1e-6);
    }

    // 20261129 ZJH 好件底图坏了、不够：明确报
    void normalMapBad() {
        AnomalyNormalMap map;
        QString strErr;
        QVERIFY(!AnomalyNormalMap::fromSamples({flat(2, 2, 0.1f)}, 2, 2, {}, map, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("至少要 2 张")), qPrintable(strErr));
        QVERIFY(!AnomalyNormalMap::fromSamples({flat(2, 2, 0.1f), flat(2, 3, 0.1f)}, 2, 2, {}, map, strErr));
        std::vector<float> vecNan = flat(2, 2, 0.1f);
        vecNan[1] = std::numeric_limits<float>::quiet_NaN();
        QVERIFY(!AnomalyNormalMap::fromSamples({flat(2, 2, 0.1f), vecNan}, 2, 2, {}, map, strErr));
        QVERIFY(AnomalyNormalMap::fromSamples({flat(2, 2, 0.1f), flat(2, 2, 0.2f)}, 2, 2, {}, map, strErr));
        const QByteArray ba = map.toBytes();
        const QJsonObject objSec{{QStringLiteral("std_floor"), 0.01}};
        AnomalyNormalMap back;
        // 20261129 ZJH 没有下限、下限 0
        QVERIFY(!AnomalyNormalMap::parse(QJsonObject(), ba, back, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("波动下限")), qPrintable(strErr));
        QVERIFY(!AnomalyNormalMap::parse(QJsonObject{{QStringLiteral("std_floor"), 0}}, ba, back, strErr));
        // 20261129 ZJH 文件头不对、长度不对、里面有 NaN
        QByteArray baBad = ba;
        baBad[0] = 'X';
        QVERIFY(!AnomalyNormalMap::parse(objSec, baBad, back, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("文件头")), qPrintable(strErr));
        QVERIFY(!AnomalyNormalMap::parse(objSec, ba.left(ba.size() - 4), back, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("长度不对")), qPrintable(strErr));
        QVERIFY(!AnomalyNormalMap::parse(objSec, QByteArray(), back, strErr));
        baBad = ba;
        const float fNan = std::numeric_limits<float>::quiet_NaN();
        std::memcpy(baBad.data() + 16, &fNan, 4);
        QVERIFY(!AnomalyNormalMap::parse(objSec, baBad, back, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("不是数")), qPrintable(strErr));
        QVERIFY(back.isEmpty());
        QVERIFY(AnomalyNormalMap::parse(objSec, ba, back, strErr));
    }
};

QTEST_GUILESS_MAIN(TstAnomalyPost)
#include "tst_anomaly_post.moc"
