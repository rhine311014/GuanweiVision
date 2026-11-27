// 20261127 ZJH 深度学习模型缓存（从 DlTool.cpp 搬出来，AI 找线、AI 匹配也用它）：按模型包、设备载模型，没变不重载。
// 两种来源：标注软件导出的模型包（hdl 走 HALCON，ONNX 走 ONNX Runtime）、HALCON 自带的模型文件（按名字在 HALCON 的
// dl 目录里找，比如边缘模型 pretrained_dl_edge_extractor.hdl）。只在 tools 内部用，HALCON 类型不出本模块
#pragma once

#include <halconcpp/HalconCpp.h>

#include <QByteArray>
#include <QList>
#include <QString>
#include <memory>

#include "DlTool.h"
#ifdef GW_HAVE_ORT
#include "OrtRunner.h"
#endif

namespace gw {

// 20261127 ZJH 一个工具实例的模型缓存。同一实例不并发用
struct DlModelCache {
    HalconCpp::HTuple htModel;                 // 20261126 ZJH 模型句柄
    bool bLoaded = false;                      // 20261126 ZJH 句柄有效
    QString strKey;                            // 20261126 ZJH 缓存键：权重内容的哈希（自带模型是文件名）+ 设备
    QString strDeviceText;                     // 20261126 ZJH 实际用的设备
    int nLoads = 0;                            // 20261126 ZJH 载入次数
    QList<Hlong> listClassIds;                 // 20261126 ZJH 模型的 class_ids（下标 = 清单类别名下标）
    double dRangeMin = -127, dRangeMax = 128;  // 20261127 ZJH 自带模型的输入值域（模型包的看清单）
#ifdef GW_HAVE_ORT
    std::unique_ptr<OrtModel> pOrt;  // 20261126 ZJH ONNX 包的模型
#endif

    // 20261126 ZJH 确保模型按这个包、这个设备载好。strHash：权重内容的哈希（导入时算好存在参数里；
    // 评审改：原来按字节的内存地址缓存哈希，换了同样大小的包可能分到同一个地址，还用旧模型）
    bool ensure(const DlManifest& m, const QByteArray& baWeights, const QString& strHash, const QString& strDevice,
                QString& strErr);
    // 20261127 ZJH 确保 HALCON 自带的模型按这个设备、这个输入尺寸载好（单通道）。只是输入尺寸变了不重读文件，改尺寸就行
    // 参数: strFile - 模型文件名（HALCON 在自己的 dl 目录里找）; strDevice - auto / gpu / cpu;
    //       nWidth、nHeight - 输入尺寸（边缘模型要 16 的倍数）; strErr - 失败原因
    bool ensureBuiltin(const QString& strFile, const QString& strDevice, int nWidth, int nHeight, QString& strErr);

    // 20261126 ZJH 类别号在清单里的位置（模型报了 class_ids 按它，没报就是号本身）
    int indexOf(Hlong nClassId) const {
        const qsizetype nIndex = listClassIds.indexOf(nClassId);
        return nIndex >= 0 ? static_cast<int>(nIndex) : static_cast<int>(nClassId);
    }
    // 20261126 ZJH 清单第 nIndex 个类别在模型里的号
    Hlong idAt(int nIndex) const { return nIndex < listClassIds.size() ? listClassIds[nIndex] : nIndex; }

private:
    int m_nBuiltinW = 0;  // 20261127 ZJH 自带模型现在的输入宽
    int m_nBuiltinH = 0;  // 20261127 ZJH 自带模型现在的输入高
};

// 20261127 ZJH 「设备」参数认得的值（auto / gpu / cpu）；不认识返回 false
bool dlDeviceKnown(const QString& strDevice);

// 20261127 ZJH 按「设备」挑 HALCON 的运行设备：auto = 有 GPU 用 GPU、没有用 CPU；gpu 没有 GPU 时失败；cpu 用 CPU
// 参数: strDevice - auto / gpu / cpu; htDeviceOut - 设备句柄; bGpuOut - 挑的是不是 GPU; strErr - 失败原因
// 注意: 查设备时 HALCON 可能抛异常，调用方在 try 里调
bool dlPickRuntimeDevice(const QString& strDevice, HalconCpp::HTuple& htDeviceOut, bool& bGpuOut, QString& strErr);

}  // namespace gw
