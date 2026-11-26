// 20261126 ZJH ONNX Runtime 推理（docs/12 待确认 317：深度学习收 ONNX 包）。只在 tools 内部用，ONNX Runtime 的类型不出本文件；
// onnxruntime.dll 延迟加载，先 ortRuntimeOk 查过（DLL 在、版本对）再用
#pragma once

#include <QString>
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace gw {

// 20261126 ZJH 本机 ONNX Runtime 能不能用：程序旁边的 onnxruntime.dll 能载、版本是编译时的那个（只查一次）；不能用时填原因
bool ortRuntimeOk(QString& strWhy);

// 20261126 ZJH 一个 ONNX 模型（一个推理会话）。同一实例不并发用
class OrtModel {
public:
    OrtModel();
    ~OrtModel();
    // 20261126 ZJH 载模型。strDevice：auto（有 CUDA 用 GPU，没有退 CPU）/ gpu（没有 CUDA 报错）/ cpu
    bool load(const QString& strPath, const QString& strDevice, QString& strErr);
    // 20261126 ZJH 实际用的设备（“GPU（CUDA）” / “CPU” / “CPU（GPU 用不了：原因）”）
    QString deviceText() const;
    // 20261126 ZJH 推理：输入 NCHW float（形状 shape），取第一个输出（数据、形状）
    bool run(const std::vector<float>& vecInput, const std::array<int64_t, 4>& shape, std::vector<float>& vecOut,
             std::vector<int64_t>& vecOutShape, QString& strErr);

private:
    struct Impl;
    std::unique_ptr<Impl> m_pImpl;
};

}  // namespace gw
