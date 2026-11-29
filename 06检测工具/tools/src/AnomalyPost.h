// 20261129 ZJH 异常检测后处理（docs/21）：拿模型吐的异常图（逐像素分数，模型输入那么大）算出这张图的分数、判不判异常、
// 异常区域。照标注软件 QuartzDeepLearningTool 的 10评估/AnomalyPostprocess（它照 HALCON DLT 的
// postprocess_dl_anomaly_results 移植）逐条一样，标注软件评估时判的和观微现场判的才对得上：
//   ① 限定域：只看域里的像素（模型包 anomaly_post.domain 的多边形，0 ~ 1 的归一化坐标；再和区域的掩模取交）
//   ② 图分数 = 域内分数从大到小去掉最大的 floor(容忍度 × 像素数) 个后剩下最大的那个
//   ③ 有分割阈值时：域内分数 ≥ 分割阈值的像素是异常区域（8 连通拆块）
//   ④ 有最小面积、且图分数 > 分割阈值时：面积不够的块扔掉；一块都不剩 → 图分数压到 min(分割阈值, 分类阈值 − 1e−7)、
//      区域清空；还剩 → 图分数 = min(图分数, 留下的块里的最大分数)
//   ⑤ 图分数 > 分类阈值 → 异常（等于算好）
// 包里的后处理参数都是缺省（老包、标注软件里没设）时，标注软件评估用的是模型自己给的 anomaly_score，不重算：
// 这时 bModelScore = true，图分数就是 dModelScore，②不做；③照样出区域；④扔小块，一块不剩才压到线下（分数不和
// 像素分数混比：普通异常检测的 anomaly_score 是“均值 + 3σ”，和异常图上的像素分数不是一个尺子）
// 纯计算，不碰 HALCON、不碰界面：无 HALCON 的机器上也能用例验到数
#pragma once

#include <QJsonObject>
#include <QList>
#include <QPointF>
#include <QString>
#include <vector>

namespace gw {

// 20261129 ZJH 后处理参数（除了分类阈值都可以不设）
struct AnomalyPostParams {
    double dClsThreshold = 0;          // 20261129 ZJH 分类阈值：图分数大于它判异常
    bool bHasSegThreshold = false;     // 20261129 ZJH 有没有分割阈值（没有就不出区域，最小面积也不能用）
    double dSegThreshold = 0;          // 20261129 ZJH 分割阈值：分数 ≥ 它的像素是异常区域
    double dTolerance = 0;             // 20261129 ZJH 容忍度 0 ~ 0.5：去掉域内最亮的这一份像素再取最大
    int nMinArea = 0;                  // 20261129 ZJH 最小一块面积（异常图上的像素）；大于 0 时要有分割阈值
    QList<QList<QPointF>> listDomain;  // 20261129 ZJH 限定域：归一化坐标的多边形，取并集；空 = 整张
    bool bModelScore = false;          // 20261129 ZJH 图分数用模型给的（不从异常图重算）；这时容忍度、限定域不能设
    double dModelScore = 0;            // 20261129 ZJH 模型给的图分数（bModelScore 时用）

    // 20261129 ZJH 读模型包的 anomaly_post 一节（和标注软件 AnomalyPostParams::fromJson 一样：少于 3 个点的多边形丢掉）
    static AnomalyPostParams fromJson(const QJsonObject& obj, double dClsThreshold);
    // 20261129 ZJH 包里的后处理是不是缺省（容忍度 0、没有分割阈值、没有最小面积、没有限定域）：
    // 缺省时标注软件用模型的 anomaly_score 判，观微也要这样才对得上
    bool isDefault() const;
    // 20261129 ZJH 参数自查：不对时一句中文（空 = 没问题）
    QString validate() const;
    // 20261129 ZJH 设了的几项写成人话（“容忍度 2%、分割阈值 0.4、最小面积 12 像素、限定域 1 块”；都没设为空）
    QString summary() const;
};

// 20261129 ZJH 一张图的后处理结果
struct AnomalyPostResult {
    double dScore = 0;                     // 20261129 ZJH 后处理后的图分数
    bool bNok = false;                     // 20261129 ZJH 判异常
    std::vector<unsigned char> vecRegion;  // 20261129 ZJH 异常区域（和异常图一样大，1 = 异常）；没有分割阈值时空
    int nRegions = 0;                      // 20261129 ZJH 区域里的块数（8 连通）
};

// 20261129 ZJH 归一化多边形栅格化到 nW × nH：像素中心 (x + 0.5, y + 0.5) 落在任一多边形里（奇偶规则）算域内。
// 返回每个像素一个字节（1 = 域内）；域空返回空（= 整张）
std::vector<unsigned char> rasterizeAnomalyDomain(const QList<QList<QPointF>>& listDomain, int nW, int nH);

// 20261129 ZJH 后处理一张异常图
// 参数: pScores - 异常图（行优先，nW × nH 个 float）; vecMask - 另加的域（区域的掩模，1 = 要看；空 = 都看）;
//       params - 参数; out - 结果; strErr - 失败原因
// 返回: 参数不对、图无效、域里一个像素都没有时 false
bool postprocessAnomaly(const float* pScores, int nW, int nH, const std::vector<unsigned char>& vecMask,
                        const AnomalyPostParams& params, AnomalyPostResult& out, QString& strErr);

}  // namespace gw
