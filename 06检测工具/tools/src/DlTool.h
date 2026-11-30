// 20261126 ZJH 深度学习（docs/12 第 10 节）：读标注训练软件 QuartzDeepLearningTool 导出的模型包，推理、出项、判定。
// 训练不在观微里做。模型包导入时 manifest.json 和权重文件整包拷进品种的模板文件（随方案走）；
// 按 manifest 的公式预处理（通道对齐 → 拉伸到输入尺寸 → 转 real → 缩放到值域），结果映回原图
// 20261126 ZJH 大图分块的分割包（manifest 里有 tiling，包格式版本 2）：模型只见过「先缩放、再切块」的输入，
// 整个区域缩到一块的大小喂进去答案全变而不报错 —— 照包里的切法缩放、补边、切块、逐块推理、拼回（待确认 404b）
#pragma once

#include <QByteArray>
#include <QStringList>
#include <memory>

#include "gw/core/Tool.h"

namespace gw {

// 20261126 ZJH 模型包清单（manifest.json；qdl_version 1、2）
struct DlManifest {
    QString strName;                             // 20261126 ZJH 包名
    QString strKind;                             // 20261126 ZJH classify / anomaly / segment / detect
    QString strFormat;                           // 20261126 ZJH hdl / onnx
    QString strPrecision;                        // 20261126 ZJH float32 / float16 / int8
    QString strVersion;                          // 20261126 ZJH qdl_version
    QString strWeightFile;                       // 20261126 ZJH 权重文件名
    QString strPreprocess;                       // 20261126 ZJH 预处理说明：空 = 直接拉伸；别的本机不认
    QStringList listClasses;                     // 20261126 ZJH 类别名：顺序即输出通道；分割第 0 个是背景
    int nWidth = 0, nHeight = 0, nChannels = 0;  // 20261126 ZJH 输入尺寸、通道数
    double dRangeMin = 0, dRangeMax = 0;         // 20261126 ZJH 归一化值域
    bool bHasThreshold = false;                  // 20261126 ZJH 有异常阈值
    double dThreshold = 0;                       // 20261126 ZJH 异常阈值（分数大于它 = NG）
    QString strDeviceName;                       // 20261126 ZJH 包是在哪张卡上转的
    QString strTensorRt;                         // 20261126 ZJH TensorRT 版本（非空 = TensorRT 优化过）
    // 20261126 ZJH 大图分块（manifest 的 tiling；分割、异常检测包会带）：先把图缩放 × dTileScale，再切 nTileSize 见方的块
    // （块 = 模型输入），相邻块重叠 nTileOverlap；逐块推理后拼回
    bool bTiled = false;    // 20261126 ZJH 这个包要按分块推理
    double dTileScale = 1;  // 20261126 ZJH 先缩放的比例（0 < s ≤ 1；异常检测 ≤ 4）
    int nTileSize = 0;      // 20261126 ZJH 块边长（缩放后的图上，像素）
    int nTileOverlap = 0;   // 20261126 ZJH 相邻块重叠（像素）
    // 20261129 ZJH 好件底图（manifest 的 normal_map；只有异常检测包会带，docs/21 第 9 节）：包里另一个文件
    bool bHasNormalMap = false;  // 20261129 ZJH 这个包带好件底图（分数、线都是扣过底图的尺子）
    QString strNormalMapFile;    // 20261129 ZJH 底图文件名

    // 20261126 ZJH TensorRT 优化过的包（fp16、int8 也只经 TensorRT 出）只能在 GPU 上跑
    bool needsGpu() const {
        return !strTensorRt.isEmpty() || strPrecision == QLatin1String("float16") ||
               strPrecision == QLatin1String("int8");
    }
    // 20261126 ZJH 种类的现场叫法
    QString kindText() const;
};

// 20261126 ZJH 解析、校验清单；不认识的版本、种类、预处理，尺寸值域类别不合理都拒收并说清
bool parseDlManifest(const QByteArray& baJson, DlManifest& out, QString& strErr);

// 20261126 ZJH 大图分块：一条边（缩放后长 nLength）怎么切、每块拼回时取哪一段。和标注软件训练、评估时的切法逐条一样
// （它包里 README.txt 的「大图分块」一节就是规格）：起点 0, S, 2S…（S = 块 − 重叠），放不下时最后一块贴齐边；
// 相邻两块的分界取重叠段正中（(前一块起点 + 块 + 这一块起点) / 2，整数除），每块只取自己那一段；
// 比一块还短的边只有一块（右 / 下补边），只取真实内容
struct DlTileAxis {
    QList<int> listStart;      // 20261126 ZJH 每块的起点
    QList<int> listKeepFirst;  // 20261126 ZJH 每块拼回时取的第一个像素（整条边上的坐标）
    QList<int> listKeepLast;   // 20261126 ZJH 每块拼回时取的最后一个像素（含）
};
DlTileAxis dlTileAxis(int nLength, int nTile, int nOverlap);
// 20261126 ZJH 大图分块：边长缩放后是多少（四舍五入，至少 1）
int dlScaledLength(int nLength, double dScale);

// 20261126 ZJH 深度学习工具
class DlTool : public ITool {
public:
    DlTool();
    ~DlTool() override;
    QString type() const override { return QStringLiteral("dl"); }
    QList<ParamDecl> params() const override;
    QList<ItemDecl> items() const override;
    FrameKeys frameKeys() const override;
    QList<ToolAction> actions() const override;
    ToolResult doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                        const QList<QList<ToolRun>>& listHistory) override;
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override;
    // 20261126 ZJH 预热：读包、载模型、拿一张输入尺寸的空图空跑一次（待确认 320）；没导入、包坏、设备不行都报失败
    bool warmUp(const ParamSet& params, QString& strErr) override;

    // 20261126 ZJH 实际用的设备（“GPU：名字” / “GPU（TensorRT）：名字” / “CPU：名字”；用例和状态栏看）
    QString deviceText() const;
    // 20261126 ZJH 载入过几次模型（用例查“没变就不重载”）
    int loadCount() const;

private:
    struct Impl;  // 20261126 ZJH 模型缓存（HALCON 句柄，不出本模块）
    std::unique_ptr<Impl> m_pImpl;
};

}  // namespace gw
