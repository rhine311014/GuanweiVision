// 20261127 ZJH 深度学习模型缓存实现（ensure 是从 DlTool.cpp 原样搬来的）
#include "DlModel.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QThread>

namespace gw {

using namespace HalconCpp;

namespace {

Q_LOGGING_CATEGORY(lcDl, "gw.dl")

// 20261126 ZJH HALCON 异常的原文（报错句子里带上）
QString halconText(const HException& ex) {
    return QStringLiteral("HALCON #%1 %2").arg(ex.ErrorCode()).arg(QString::fromWCharArray(ex.ErrorMessage().TextW()));
}

// 20261126 ZJH 权重落到本机临时目录（HALCON、ONNX Runtime 都从文件读；同一内容只写一次）
// 参数: baWeights - 权重; strHash - 内容哈希（文件名）; strFormat - 扩展名; strPathOut - 落好的文件; strErr - 失败原因
bool writeWeightsFile(const QByteArray& baWeights, const QString& strHash, const QString& strFormat,
                      QString& strPathOut, QString& strErr) {
    // 20261126 ZJH 临时目录 guanwei_dl 下按内容哈希起名
    const QString strDir = QDir::temp().filePath(QStringLiteral("guanwei_dl"));
    QDir().mkpath(strDir);
    strPathOut = QStringLiteral("%1/%2.%3").arg(strDir, strHash, strFormat);
    if (!QFileInfo::exists(strPathOut) || QFileInfo(strPathOut).size() != baWeights.size()) {
        // 20261126 ZJH 临时名带进程号和线程号：几个工位同时载同一个包时各写各的
        const QString strPart = QStringLiteral("%1.%2.%3.part")
                                    .arg(strPathOut)
                                    .arg(QCoreApplication::applicationPid())
                                    .arg(reinterpret_cast<quintptr>(QThread::currentThreadId()));
        QFile file(strPart);
        if (!file.open(QIODevice::WriteOnly) || file.write(baWeights) != baWeights.size()) {
            strErr = QStringLiteral("模型权重写不到临时目录 %1").arg(strDir);
            return false;
        }
        file.close();
        // 20261126 ZJH 别的线程已经写好了同一个：用它的；否则换上自己的
        if (QFileInfo(strPathOut).size() == baWeights.size()) {
            QFile::remove(strPart);
        } else {
            QFile::remove(strPathOut);
            if (!QFile::rename(strPart, strPathOut) && QFileInfo(strPathOut).size() != baWeights.size()) {
                QFile::remove(strPart);
                strErr = QStringLiteral("模型权重放不进临时目录 %1").arg(strDir);
                return false;
            }
        }
    }
    return true;  // 20261126 ZJH 落好了
}

}  // namespace

// 20261127 ZJH 「设备」参数认得的值
bool dlDeviceKnown(const QString& strDevice) {
    return strDevice == QLatin1String("auto") || strDevice == QLatin1String("gpu") || strDevice == QLatin1String("cpu");
}

// 20261127 ZJH 按「设备」挑 HALCON 的运行设备
bool dlPickRuntimeDevice(const QString& strDevice, HTuple& htDeviceOut, bool& bGpuOut, QString& strErr) {
    HTuple htGpus;
    QueryAvailableDlDevices(HTuple("runtime"), HTuple("gpu"), &htGpus);
    // 20261127 ZJH 指定了 GPU 却没有
    if (strDevice == QLatin1String("gpu") && htGpus.Length() == 0) {
        strErr = QStringLiteral("「设备」选了 GPU，本机没有可用的 GPU（没有 NVIDIA 显卡或驱动不对）：改成自动或 CPU");
        return false;
    }
    bGpuOut = strDevice == QLatin1String("gpu") || (strDevice == QLatin1String("auto") && htGpus.Length() > 0);
    if (bGpuOut) {
        htDeviceOut = htGpus[0];
        return true;
    }
    HTuple htCpus;
    QueryAvailableDlDevices(HTuple("runtime"), HTuple("cpu"), &htCpus);
    if (htCpus.Length() == 0) {
        strErr = QStringLiteral("本机的 HALCON 深度学习认不到 CPU 设备（深度学习库没装全，或没有深度学习授权）");
        return false;
    }
    htDeviceOut = htCpus[0];
    return true;
}

// 20261126 ZJH 确保模型按这个包、这个设备载好
bool DlModelCache::ensure(const DlManifest& m, const QByteArray& baWeights, const QString& strHash,
                          const QString& strDevice, QString& strErr) {
    const QString strKeyNow = strHash + QLatin1Char('|') + strDevice;
    // 20261126 ZJH 没变：不重载（大模型读一次要几百毫秒到几秒）
    if (bLoaded && strKeyNow == strKey) {
        return true;
    }
    bLoaded = false;
    // 20261126 ZJH ONNX 包：ONNX Runtime 跑（HALCON 读不了标注软件导出的 ONNX，待确认 317）
    if (m.strFormat == QLatin1String("onnx")) {
#ifdef GW_HAVE_ORT
        QString strPath;
        if (!writeWeightsFile(baWeights, strHash, m.strFormat, strPath, strErr)) {
            return false;
        }
        auto pModel = std::make_unique<OrtModel>();
        if (!pModel->load(strPath, strDevice, strErr)) {
            return false;
        }
        pOrt = std::move(pModel);
        strDeviceText = pOrt->deviceText();
        listClassIds.clear();
        strKey = strKeyNow;
        bLoaded = true;
        ++nLoads;
        qCInfo(lcDl).noquote() << QStringLiteral("载入 ONNX 模型「%1」：%2").arg(m.strName, strDeviceText);
        return true;
#else
        strErr = QStringLiteral("这一版观微没带 ONNX Runtime，ONNX 模型包用不了：在标注软件里导出 hdl 包");
        return false;
#endif
    }
    try {
        // 20261126 ZJH 先定设备，注定跑不了的包别白读
        HTuple htDevice;
        bool bGpu = false;
        if (m.needsGpu()) {
            // 20261126 ZJH TensorRT 优化过的包只能用 TensorRT 加速器跑
            if (strDevice == QLatin1String("cpu")) {
                strErr = QStringLiteral(
                             "这个模型包是 TensorRT 优化过的（精度 %1），只能在 GPU 上跑：「设备」改成自动或 "
                             "GPU；工控机没有显卡时在标注软件里导出 float32 包")
                             .arg(m.strPrecision);
                return false;
            }
            HTuple htTrt;
            try {
                QueryAvailableDlDevices(HTuple("ai_accelerator_interface"), HTuple("tensorrt"), &htTrt);
            } catch (const HException&) {
                htTrt = HTuple();  // 20261126 ZJH 没装 TensorRT 插件：当认不到
            }
            if (htTrt.Length() == 0) {
                strErr = QStringLiteral(
                             "这个模型包是 TensorRT 优化过的（精度 %1），本机认不到 TensorRT 加速器（没有 "
                             "NVIDIA 显卡，或 HALCON 的 TensorRT 插件没装）：在标注软件里导出 float32 包")
                             .arg(m.strPrecision);
                return false;
            }
            htDevice = htTrt[0];
            bGpu = true;
        } else {
            HTuple htGpus;
            QueryAvailableDlDevices(HTuple("runtime"), HTuple("gpu"), &htGpus);
            // 20261126 ZJH 指定了 GPU 却没有
            if (strDevice == QLatin1String("gpu") && htGpus.Length() == 0) {
                strErr = QStringLiteral(
                    "「设备」选了 GPU，本机没有可用的 GPU（没有 NVIDIA 显卡或驱动不对）："
                    "改成自动或 CPU");
                return false;
            }
            bGpu = strDevice == QLatin1String("gpu") || (strDevice == QLatin1String("auto") && htGpus.Length() > 0);
            if (bGpu) {
                htDevice = htGpus[0];
            } else {
                HTuple htCpus;
                QueryAvailableDlDevices(HTuple("runtime"), HTuple("cpu"), &htCpus);
                if (htCpus.Length() == 0) {
                    strErr =
                        QStringLiteral("本机的 HALCON 深度学习认不到 CPU 设备（深度学习库没装全，或没有深度学习授权）");
                    return false;
                }
                htDevice = htCpus[0];
            }
        }
        QString strPath;
        if (!writeWeightsFile(baWeights, strHash, m.strFormat, strPath, strErr)) {
            return false;
        }
        HTuple htNew;
        try {
            ReadDlModel(HTuple(strPath.toUtf8().constData()), &htNew);
        } catch (const HException& ex) {
            strErr = m.strFormat == QLatin1String("onnx")
                         ? QStringLiteral("这个 ONNX 模型包本机的 HALCON 读不了（%1）：在标注软件里导出 hdl 包")
                               .arg(halconText(ex))
                         : QStringLiteral("模型读不了（%1）").arg(halconText(ex));
            qCWarning(lcDl).noquote() << "读模型失败" << m.strName << halconText(ex);
            return false;
        }
        SetDlModelParam(htNew, HTuple("device"), htDevice);
        // 20261126 ZJH TensorRT 包不能设 batch_size；其余一张一张推
        if (!m.needsGpu()) {
            SetDlModelParam(htNew, HTuple("batch_size"), HTuple(1));
        }
        HTuple htName;
        GetDlDeviceParam(htDevice, HTuple("name"), &htName);
        const QString strName = QString::fromUtf8(htName.S().Text());
        strDeviceText = (m.needsGpu() ? QStringLiteral("GPU（TensorRT）：")
                         : bGpu       ? QStringLiteral("GPU：")
                                      : QStringLiteral("CPU：")) +
                        strName;
        // 20261126 ZJH 包是在别的卡上转的：记一句，照试（TensorRT 包换卡可能跑不了，跑不了会报）
        if (bGpu && !m.strDeviceName.isEmpty() && m.strDeviceName != strName) {
            qCWarning(lcDl).noquote() << QStringLiteral("模型包「%1」是在「%2」上转的，本机是「%3」，照试")
                                             .arg(m.strName, m.strDeviceName, strName);
        }
        listClassIds.clear();
        try {
            HTuple htIds;
            GetDlModelParam(htNew, HTuple("class_ids"), &htIds);
            for (Hlong i = 0; i < htIds.Length(); ++i) {
                listClassIds << htIds[i].L();
            }
        } catch (const HException&) {
            // 20261126 ZJH 异常检测模型没有 class_ids
        }
        qCInfo(lcDl).noquote()
            << QStringLiteral("载入模型「%1」：%2，精度 %3").arg(m.strName, strDeviceText, m.strPrecision);
        htModel = htNew;
        strKey = strKeyNow;
        bLoaded = true;
        ++nLoads;
        return true;
    } catch (const HException& ex) {
        strErr = QStringLiteral("模型载入失败（%1）").arg(halconText(ex));
        return false;
    }
}

// 20261127 ZJH 确保 HALCON 自带的模型按这个设备、这个输入尺寸载好
bool DlModelCache::ensureBuiltin(const QString& strFile, const QString& strDevice, int nWidth, int nHeight,
                                 QString& strErr) {
    const QString strKeyNow = QStringLiteral("builtin:") + strFile + QLatin1Char('|') + strDevice;
    try {
        // 20261127 ZJH 文件、设备都没变：只看输入尺寸（框改了大小时会变），变了改一下就行，不重读文件
        if (bLoaded && strKeyNow == strKey) {
            if (nWidth != m_nBuiltinW || nHeight != m_nBuiltinH) {
                SetDlModelParam(htModel, HTuple("image_dimensions"),
                                HTuple(static_cast<Hlong>(nWidth)).Append(static_cast<Hlong>(nHeight)).Append(1));
                m_nBuiltinW = nWidth;
                m_nBuiltinH = nHeight;
            }
            return true;
        }
        bLoaded = false;
        // 20261127 ZJH 定设备：和模型包的 float32 包一样（自动 = 有 GPU 用 GPU，没有用 CPU）
        HTuple htDevice;
        bool bGpu = false;
        if (!dlPickRuntimeDevice(strDevice, htDevice, bGpu, strErr)) {
            return false;
        }
        HTuple htNew;
        try {
            ReadDlModel(HTuple(strFile.toUtf8().constData()), &htNew);
        } catch (const HException& ex) {
            // 20261127 ZJH 自带的模型在 HALCON 安装目录的 dl 里；只装了运行库、没装全的机器上没有
            strErr = QStringLiteral(
                         "HALCON 自带的模型 %1 读不了（%2）：本机 HALCON 的 dl 目录里要有这个文件，"
                         "还要有深度学习授权")
                         .arg(strFile, halconText(ex));
            qCWarning(lcDl).noquote() << "读自带模型失败" << strFile << halconText(ex);
            return false;
        }
        SetDlModelParam(htNew, HTuple("batch_size"), HTuple(1));
        SetDlModelParam(htNew, HTuple("image_dimensions"),
                        HTuple(static_cast<Hlong>(nWidth)).Append(static_cast<Hlong>(nHeight)).Append(1));
        SetDlModelParam(htNew, HTuple("device"), htDevice);
        HTuple htName, htMin, htMax, htIds;
        GetDlDeviceParam(htDevice, HTuple("name"), &htName);
        GetDlModelParam(htNew, HTuple("image_range_min"), &htMin);
        GetDlModelParam(htNew, HTuple("image_range_max"), &htMax);
        GetDlModelParam(htNew, HTuple("class_ids"), &htIds);
        dRangeMin = htMin[0].D();
        dRangeMax = htMax[0].D();
        listClassIds.clear();
        for (Hlong i = 0; i < htIds.Length(); ++i) {
            listClassIds << htIds[i].L();
        }
        strDeviceText =
            (bGpu ? QStringLiteral("GPU：") : QStringLiteral("CPU：")) + QString::fromUtf8(htName.S().Text());
        qCInfo(lcDl).noquote()
            << QStringLiteral("载入自带模型 %1：%2，输入 %3 × %4").arg(strFile, strDeviceText).arg(nWidth).arg(nHeight);
#ifdef GW_HAVE_ORT
        pOrt.reset();  // 20261127 ZJH 之前载过 ONNX 包的话放掉
#endif
        htModel = htNew;
        strKey = strKeyNow;
        m_nBuiltinW = nWidth;
        m_nBuiltinH = nHeight;
        bLoaded = true;
        ++nLoads;
        return true;
    } catch (const HException& ex) {
        strErr = QStringLiteral("模型载入失败（%1）").arg(halconText(ex));
        return false;
    }
}

}  // namespace gw
