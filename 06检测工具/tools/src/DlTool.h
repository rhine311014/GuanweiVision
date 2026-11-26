// 20261126 ZJH 深度学习（docs/12 第 10 节）：读标注训练软件 QuartzDeepLearningTool 导出的模型包，推理、出项、判定。
// 训练不在观微里做。模型包导入时 manifest.json 和权重文件整包拷进品种的模板文件（随方案走）；
// 按 manifest 的公式预处理（通道对齐 → 拉伸到输入尺寸 → 转 real → 缩放到值域），结果映回原图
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
