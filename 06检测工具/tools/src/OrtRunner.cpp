// 20261126 ZJH ONNX Runtime 推理实现
#define ORT_API_MANUAL_INIT  // 20261126 ZJH 不在静态初始化时调 onnxruntime.dll（延迟加载，没有它的机器程序照样能开）
#include "OrtRunner.h"

#include <onnxruntime_cxx_api.h>
#include <windows.h>

#include <QLoggingCategory>
#include <mutex>

namespace gw {

namespace {

Q_LOGGING_CATEGORY(lcOrt, "gw.ort")

// 20261126 ZJH 运行时自检结果（只查一次）
struct OrtState {
    bool bOk = false;
    QString strWhy;
};

const OrtState& ortState() {
    static const OrtState s_state = [] {
        OrtState state;
        // 20261126 ZJH 先用 LoadLibrary 试（找不到时延迟加载会直接崩）；程序目录最先找，System32 里的旧版排在后面
        HMODULE hModule = LoadLibraryW(L"onnxruntime.dll");
        if (!hModule) {
            state.strWhy = QStringLiteral("本机没有 ONNX Runtime（程序旁边没有 onnxruntime.dll）");
            return state;
        }
        using FnGetApiBase = const OrtApiBase*(ORT_API_CALL*)();
        auto fnGetApiBase = reinterpret_cast<FnGetApiBase>(GetProcAddress(hModule, "OrtGetApiBase"));
        const OrtApiBase* pBase = fnGetApiBase ? fnGetApiBase() : nullptr;
        const OrtApi* pApi = pBase ? pBase->GetApi(ORT_API_VERSION) : nullptr;
        // 20261126 ZJH 载到的不是编译时那一版（多半是 System32 里 Windows 自带的旧版）
        if (!pApi) {
            state.strWhy =
                QStringLiteral(
                    "ONNX Runtime 版本不对（载到的是 %1，要 %2 以上）：把观微带的 onnxruntime.dll 放回程序旁边")
                    .arg(pBase ? QString::fromLatin1(pBase->GetVersionString()) : QStringLiteral("不认识的"))
                    .arg(ORT_API_VERSION);
            return state;
        }
        Ort::InitApi(pApi);
        state.bOk = true;
        qCInfo(lcOrt).noquote() << "ONNX Runtime" << pBase->GetVersionString();
        return state;
    }();
    return s_state;
}

// 20261126 ZJH 全进程一个环境
Ort::Env& ortEnv() {
    static Ort::Env s_env(ORT_LOGGING_LEVEL_WARNING, "guanwei");
    return s_env;
}

}  // namespace

bool ortRuntimeOk(QString& strWhy) {
    const OrtState& state = ortState();
    strWhy = state.strWhy;
    return state.bOk;
}

struct OrtModel::Impl {
    std::unique_ptr<Ort::Session> pSession;   // 20261126 ZJH 会话
    QString strDeviceText;                    // 20261126 ZJH 实际用的设备
    std::string strInputName, strOutputName;  // 20261126 ZJH 第一个输入、输出的名字
};

OrtModel::OrtModel() : m_pImpl(std::make_unique<Impl>()) {}
OrtModel::~OrtModel() = default;

QString OrtModel::deviceText() const {
    return m_pImpl->strDeviceText;
}

// 20261126 ZJH 载模型
bool OrtModel::load(const QString& strPath, const QString& strDevice, QString& strErr) {
    if (!ortRuntimeOk(strErr)) {
        return false;
    }
    m_pImpl->pSession.reset();
    ortEnv();  // 20261126 ZJH 先建环境（CUDA 载不上时 ONNX Runtime 要往它的日志里写）
    const std::wstring strWide = strPath.toStdWString();
    // 20261126 ZJH 按设备建会话；CUDA 用不了（没显卡、没装 CUDA / cuDNN）时抛异常
    const auto create = [&](bool bCuda) {
        Ort::SessionOptions options;
        options.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
        if (bCuda) {
            OrtCUDAProviderOptions cuda;
            cuda.device_id = 0;
            options.AppendExecutionProvider_CUDA(cuda);
        }
        return std::make_unique<Ort::Session>(ortEnv(), strWide.c_str(), options);
    };
    QString strGpuWhy;  // 20261126 ZJH GPU 为什么用不了
    if (strDevice != QLatin1String("cpu")) {
        try {
            m_pImpl->pSession = create(true);
            m_pImpl->strDeviceText = QStringLiteral("GPU（CUDA）");
        } catch (const Ort::Exception& ex) {
            strGpuWhy = QString::fromLocal8Bit(ex.what()).left(200);
            qCWarning(lcOrt).noquote() << "CUDA 用不了：" << ex.what();
        }
        // 20261126 ZJH 指定了 GPU：不退 CPU，明确报
        if (!m_pImpl->pSession && strDevice == QLatin1String("gpu")) {
            strErr =
                QStringLiteral(
                    "「设备」选了 GPU，ONNX 模型在本机的 GPU 上跑不了（没有 NVIDIA 显卡，或没装 CUDA 12、cuDNN 9）："
                    "改成自动或 CPU。原因：%1")
                    .arg(strGpuWhy);
            return false;
        }
    }
    if (!m_pImpl->pSession) {
        try {
            m_pImpl->pSession = create(false);
            m_pImpl->strDeviceText =
                strGpuWhy.isEmpty() ? QStringLiteral("CPU") : QStringLiteral("CPU（GPU 用不了，自动退到 CPU）");
        } catch (const Ort::Exception& ex) {
            strErr = QStringLiteral("ONNX 模型读不了（%1）").arg(QString::fromLocal8Bit(ex.what()).left(300));
            return false;
        }
    }
    try {
        Ort::AllocatorWithDefaultOptions allocator;
        m_pImpl->strInputName = m_pImpl->pSession->GetInputNameAllocated(0, allocator).get();
        m_pImpl->strOutputName = m_pImpl->pSession->GetOutputNameAllocated(0, allocator).get();
    } catch (const Ort::Exception& ex) {
        strErr = QStringLiteral("ONNX 模型的输入输出读不出（%1）").arg(QString::fromLocal8Bit(ex.what()).left(300));
        m_pImpl->pSession.reset();
        return false;
    }
    return true;  // 20261126 ZJH 载好了
}

// 20261126 ZJH 推理
bool OrtModel::run(const std::vector<float>& vecInput, const std::array<int64_t, 4>& shape, std::vector<float>& vecOut,
                   std::vector<int64_t>& vecOutShape, QString& strErr) {
    if (!m_pImpl->pSession) {
        strErr = QStringLiteral("模型还没载入");
        return false;
    }
    try {
        const Ort::MemoryInfo memInfo = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        const Ort::Value tensorIn = Ort::Value::CreateTensor<float>(memInfo, const_cast<float*>(vecInput.data()),
                                                                    vecInput.size(), shape.data(), shape.size());
        const char* arrIn[] = {m_pImpl->strInputName.c_str()};
        const char* arrOut[] = {m_pImpl->strOutputName.c_str()};
        std::vector<Ort::Value> listOut =
            m_pImpl->pSession->Run(Ort::RunOptions{nullptr}, arrIn, &tensorIn, 1, arrOut, 1);
        if (listOut.empty() || !listOut[0].IsTensor()) {
            strErr = QStringLiteral("ONNX 推理没有结果");
            return false;
        }
        const Ort::TensorTypeAndShapeInfo info = listOut[0].GetTensorTypeAndShapeInfo();
        vecOutShape = info.GetShape();
        const float* pData = listOut[0].GetTensorData<float>();
        vecOut.assign(pData, pData + info.GetElementCount());
        return true;
    } catch (const Ort::Exception& ex) {
        strErr = QStringLiteral("ONNX 推理失败（%1）").arg(QString::fromLocal8Bit(ex.what()).left(300));
        return false;
    }
}

}  // namespace gw
