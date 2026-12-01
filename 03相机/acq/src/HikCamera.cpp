// 20261123 ZJH 海康相机实现：运行时 LoadLibrary + GetProcAddress，海康头文件只用来拿类型和常量（不链接 .lib）
#include "gw/acq/HikCamera.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

#include "HikFrameRules.h"
#include "gw/core/Log.h"

#if defined(GW_HAVE_HIK)
#include <windows.h>

#include "MvCameraControl.h"
#endif

namespace gw {

// 20261123 ZJH 下拉里显示的说明
QString HikDeviceInfo::label() const {
    const QString strBase = QStringLiteral("%1 %2").arg(strModel, strSerial);
    return strUserName.isEmpty() ? strBase : QStringLiteral("%1（%2）").arg(strBase, strUserName);
}

#if defined(GW_HAVE_HIK)

namespace {

// 20261123 ZJH 用到的海康函数（名字照 SDK 导出名）
struct HikApi {
    decltype(&MV_CC_Initialize) pfnInitialize = nullptr;
    decltype(&MV_CC_EnumDevices) pfnEnumDevices = nullptr;
    decltype(&MV_CC_CreateHandle) pfnCreateHandle = nullptr;
    decltype(&MV_CC_DestroyHandle) pfnDestroyHandle = nullptr;
    int(__stdcall* pfnOpenDevice)(void*, unsigned int,
                                  unsigned short) = nullptr;  // 20261123 ZJH 头文件里有缺省参数的重载
    decltype(&MV_CC_CloseDevice) pfnCloseDevice = nullptr;
    decltype(&MV_CC_IsDeviceConnected) pfnIsDeviceConnected = nullptr;
    decltype(&MV_CC_RegisterImageCallBackEx) pfnRegisterImageCallBackEx = nullptr;
    decltype(&MV_CC_RegisterExceptionCallBack) pfnRegisterExceptionCallBack = nullptr;
    decltype(&MV_CC_StartGrabbing) pfnStartGrabbing = nullptr;
    decltype(&MV_CC_StopGrabbing) pfnStopGrabbing = nullptr;
    decltype(&MV_CC_SetEnumValueByString) pfnSetEnumValueByString = nullptr;
    decltype(&MV_CC_SetFloatValue) pfnSetFloatValue = nullptr;
    decltype(&MV_CC_SetIntValueEx) pfnSetIntValueEx = nullptr;
    decltype(&MV_CC_SetCommandValue) pfnSetCommandValue = nullptr;
    decltype(&MV_CC_GetOptimalPacketSize) pfnGetOptimalPacketSize = nullptr;
    decltype(&MV_CC_ConvertPixelTypeEx) pfnConvertPixelTypeEx = nullptr;
};

std::mutex s_mutexApi;  // 20261123 ZJH 保护加载
HikApi s_api;           // 20261123 ZJH 加载到的函数
bool s_bTried = false;  // 20261123 ZJH 试过加载
QString s_strLoadErr;   // 20261123 ZJH 加载失败的原因

// 20261123 ZJH 海康 x64 运行库目录：GW_MVS_RUNTIME 环境变量优先，其次 CommonProgramFiles(x86)\MVS\Runtime\Win64_x64
QString runtimeDir() {
    const QString strOverride = qEnvironmentVariable("GW_MVS_RUNTIME");
    // 20261123 ZJH 现场手动指定
    if (!strOverride.isEmpty()) {
        return strOverride;
    }
    const QString strCommon = qEnvironmentVariable("CommonProgramFiles(x86)");
    return strCommon.isEmpty() ? QString() : QDir(strCommon).filePath(QStringLiteral("MVS/Runtime/Win64_x64"));
}

// 20261123 ZJH 取一个函数
template <typename T>
bool resolve(HMODULE hModule, const char* pszName, T& pfnOut, QStringList& listMissing) {
    pfnOut = reinterpret_cast<T>(reinterpret_cast<void*>(GetProcAddress(hModule, pszName)));
    // 20261123 ZJH 没有这个函数（运行库版本太老）
    if (!pfnOut) {
        listMissing << QString::fromLatin1(pszName);
    }
    return pfnOut != nullptr;
}

// 20261123 ZJH 加载（锁里调）
bool loadLocked(QString& strErr) {
    // 20261123 ZJH 已经试过：照上次的结果
    if (s_bTried) {
        strErr = s_strLoadErr;
        return s_strLoadErr.isEmpty();
    }
    s_bTried = true;
    const QString strDir = runtimeDir();
    // 20261123 ZJH x64 运行库目录放到搜索路径最前（PATH 上常先命中 32 位版），加载完恢复
    if (!strDir.isEmpty() && QFileInfo(strDir).isDir()) {
        SetDllDirectoryW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(strDir).utf16()));
    }
    const HMODULE hModule = LoadLibraryW(L"MvCameraControl.dll");  // 20261123 ZJH 常驻，绝不 FreeLibrary
    const DWORD nLoadErr = GetLastError();
    SetDllDirectoryW(nullptr);
    // 20261123 ZJH 没装 MVS
    if (!hModule) {
        s_strLoadErr =
            nLoadErr == ERROR_BAD_EXE_FORMAT
                ? QStringLiteral("海康相机运行库是 32 位的，要装 64 位的 MVS")
                : QStringLiteral("没装海康相机运行库（MVS），找不到 MvCameraControl.dll（错误 %1）").arg(nLoadErr);
        strErr = s_strLoadErr;
        return false;
    }
    QStringList listMissing;  // 20261123 ZJH 缺的函数
    resolve(hModule, "MV_CC_EnumDevices", s_api.pfnEnumDevices, listMissing);
    resolve(hModule, "MV_CC_CreateHandle", s_api.pfnCreateHandle, listMissing);
    resolve(hModule, "MV_CC_DestroyHandle", s_api.pfnDestroyHandle, listMissing);
    resolve(hModule, "MV_CC_OpenDevice", s_api.pfnOpenDevice, listMissing);
    resolve(hModule, "MV_CC_CloseDevice", s_api.pfnCloseDevice, listMissing);
    resolve(hModule, "MV_CC_IsDeviceConnected", s_api.pfnIsDeviceConnected, listMissing);
    resolve(hModule, "MV_CC_RegisterImageCallBackEx", s_api.pfnRegisterImageCallBackEx, listMissing);
    resolve(hModule, "MV_CC_RegisterExceptionCallBack", s_api.pfnRegisterExceptionCallBack, listMissing);
    resolve(hModule, "MV_CC_StartGrabbing", s_api.pfnStartGrabbing, listMissing);
    resolve(hModule, "MV_CC_StopGrabbing", s_api.pfnStopGrabbing, listMissing);
    resolve(hModule, "MV_CC_SetEnumValueByString", s_api.pfnSetEnumValueByString, listMissing);
    resolve(hModule, "MV_CC_SetFloatValue", s_api.pfnSetFloatValue, listMissing);
    resolve(hModule, "MV_CC_SetIntValueEx", s_api.pfnSetIntValueEx, listMissing);
    resolve(hModule, "MV_CC_SetCommandValue", s_api.pfnSetCommandValue, listMissing);
    resolve(hModule, "MV_CC_GetOptimalPacketSize", s_api.pfnGetOptimalPacketSize, listMissing);
    resolve(hModule, "MV_CC_ConvertPixelTypeEx", s_api.pfnConvertPixelTypeEx, listMissing);
    QStringList listIgnored;
    resolve(hModule, "MV_CC_Initialize", s_api.pfnInitialize, listIgnored);  // 20261123 ZJH 老版本没有，可以不要
    // 20261123 ZJH 缺函数：版本太老
    if (!listMissing.isEmpty()) {
        s_strLoadErr =
            QStringLiteral("海康相机运行库版本太老，缺 %1（要 MVS 4.x）").arg(listMissing.join(QStringLiteral("、")));
        strErr = s_strLoadErr;
        return false;
    }
    // 20261123 ZJH 4.x 要先初始化
    if (s_api.pfnInitialize) {
        s_api.pfnInitialize();
    }
    return true;
}

// 20261123 ZJH 海康定长字符数组按长度截（不保证 '\0' 结尾）
QString fixedArrToStr(const unsigned char* pData, std::size_t nCap) {
    std::size_t nLen = 0;
    while (nLen < nCap && pData[nLen] != 0) {
        ++nLen;
    }
    return QString::fromLocal8Bit(reinterpret_cast<const char*>(pData), static_cast<qsizetype>(nLen)).trimmed();
}

// 20261123 ZJH 一台设备的说明
HikDeviceInfo infoOf(const MV_CC_DEVICE_INFO& dev) {
    HikDeviceInfo info;
    // 20261123 ZJH 按接口取字段
    if (dev.nTLayerType == MV_GIGE_DEVICE) {
        const MV_GIGE_DEVICE_INFO& gige = dev.SpecialInfo.stGigEInfo;
        info.strInterface = QStringLiteral("GigE");
        info.strSerial = fixedArrToStr(gige.chSerialNumber, sizeof(gige.chSerialNumber));
        info.strModel = fixedArrToStr(gige.chModelName, sizeof(gige.chModelName));
        info.strUserName = fixedArrToStr(gige.chUserDefinedName, sizeof(gige.chUserDefinedName));
        const unsigned int nIp = gige.nCurrentIp;
        info.strIp = QStringLiteral("%1.%2.%3.%4")
                         .arg((nIp >> 24) & 0xFF)
                         .arg((nIp >> 16) & 0xFF)
                         .arg((nIp >> 8) & 0xFF)
                         .arg(nIp & 0xFF);
    } else if (dev.nTLayerType == MV_USB_DEVICE) {
        const MV_USB3_DEVICE_INFO& usb = dev.SpecialInfo.stUsb3VInfo;
        info.strInterface = QStringLiteral("USB3");
        info.strSerial = fixedArrToStr(usb.chSerialNumber, sizeof(usb.chSerialNumber));
        info.strModel = fixedArrToStr(usb.chModelName, sizeof(usb.chModelName));
        info.strUserName = fixedArrToStr(usb.chUserDefinedName, sizeof(usb.chUserDefinedName));
    }
    return info;
}

// 20261123 ZJH 海康错误码写成十六进制
QString codeText(int nRet) {
    return QStringLiteral("0x%1").arg(static_cast<unsigned int>(nRet), 8, 16, QChar('0')).toUpper();
}

}  // namespace

namespace hik {

bool compiledIn() {
    return true;
}

bool loadRuntime(QString& strErr) {
    std::lock_guard<std::mutex> lock(s_mutexApi);
    return loadLocked(strErr);
}

// 20261123 ZJH 枚举
QList<HikDeviceInfo> enumerate(QString& strErr) {
    // 20261123 ZJH 运行库不可用
    if (!loadRuntime(strErr)) {
        return {};
    }
    MV_CC_DEVICE_INFO_LIST list{};
    const int nRet = s_api.pfnEnumDevices(MV_GIGE_DEVICE | MV_USB_DEVICE, &list);
    // 20261123 ZJH 枚举失败
    if (nRet != MV_OK) {
        strErr = QStringLiteral("枚举海康相机失败（%1）").arg(codeText(nRet));
        return {};
    }
    QList<HikDeviceInfo> listInfos;
    for (unsigned int i = 0; i < list.nDeviceNum && i < MV_MAX_DEVICE_NUM; ++i) {
        if (list.pDeviceInfo[i]) {
            listInfos.append(infoOf(*list.pDeviceInfo[i]));
        }
    }
    return listInfos;
}

}  // namespace hik

// ================================================================ 一台相机

// 20261123 ZJH 两把锁：mutex 管句柄和对相机的操作（停采集、关设备时拿着它）；mutexCb 管回调用到的状态。
// SDK 的出帧、异常回调只拿 mutexCb，不拿 mutex：停采集要等正在跑的回调返回，回调要是也等 mutex 就死锁了
struct HikCamera::Impl {
    int nCameraId = 0;                          // 20261123 ZJH 方案里的相机 id
    Settings settings;                          // 20261123 ZJH 序列号、触发方式
    mutable std::mutex mutex;                   // 20261123 ZJH 保护句柄和对相机的操作
    mutable std::mutex mutexCb;                 // 20261123 ZJH 保护回调、帧号
    void* pHandle = nullptr;                    // 20261123 ZJH 海康句柄（mutex）
    std::atomic<void*> pHandleCb{nullptr};      // 20261123 ZJH 回调里转换像素用的句柄（不拿 mutex）
    std::atomic<bool> bOpen{false};             // 20261123 ZJH 调过 open 且没 close（掉线期间也算开着，在重连）
    std::atomic<bool> bConnected{false};        // 20261123 ZJH 现在连着
    bool bGrabbing = false;                     // 20261123 ZJH 要采集（重连上后接着采）
    TriggerMode eMode = TriggerMode::Software;  // 20261123 ZJH 现在的触发方式
    double dExposureUs = -1;                    // 20261123 ZJH 下发过的曝光（重连上再下发）；负数表示没设过
    double dGainDb = -1;                        // 20261123 ZJH 下发过的增益
    FrameCallback fnFrame;                      // 20261123 ZJH 出帧
    EventCallback fnEvent;                      // 20261123 ZJH 事件
    quint64 nSeq = 0;                           // 20261123 ZJH 出了几帧
    qint64 nLastFrameNum = -1;                  // 20261123 ZJH 上一帧的相机帧号；−1 表示刚开始采
    std::atomic<quint64> nFramesLost{0};        // 20261123 ZJH 丢帧
    std::atomic<quint64> nPacketsLost{0};       // 20261123 ZJH 丢包
    std::vector<unsigned char> vecConvert;      // 20261123 ZJH 像素转换缓冲（只在回调线程里用）
    std::thread threadReconnect;                // 20261123 ZJH 掉线后重连
    std::atomic<bool> bStopReconnect{false};    // 20261123 ZJH 停重连
    std::condition_variable cvReconnect;        // 20261123 ZJH 叫醒重连线程

    // 20261123 ZJH 发事件（不拿 mutex）
    void emitEvent(CameraEvent eEvent, const QString& strReason) {
        EventCallback fn;
        {
            std::lock_guard<std::mutex> lock(mutexCb);
            fn = fnEvent;
        }
        // 20261123 ZJH 有人要
        if (fn) {
            fn(eEvent, strReason);
        }
    }

    // 20261123 ZJH 找到序列号对应的设备并打开、配好（锁里调）
    bool connectLocked(QString& strErr) {
        MV_CC_DEVICE_INFO_LIST list{};
        int nRet = s_api.pfnEnumDevices(MV_GIGE_DEVICE | MV_USB_DEVICE, &list);
        // 20261123 ZJH 枚举失败
        if (nRet != MV_OK) {
            strErr = QStringLiteral("枚举海康相机失败（%1）").arg(codeText(nRet));
            return false;
        }
        MV_CC_DEVICE_INFO* pDev = nullptr;  // 20261123 ZJH 序列号对上的那台
        for (unsigned int i = 0; i < list.nDeviceNum && i < MV_MAX_DEVICE_NUM; ++i) {
            if (list.pDeviceInfo[i] && infoOf(*list.pDeviceInfo[i]).strSerial == settings.strSerial) {
                pDev = list.pDeviceInfo[i];
            }
        }
        // 20261123 ZJH 没找到这台
        if (!pDev) {
            strErr = QStringLiteral("找不到序列号 %1 的海康相机（共枚举到 %2 台）")
                         .arg(settings.strSerial)
                         .arg(list.nDeviceNum);
            return false;
        }
        nRet = s_api.pfnCreateHandle(&pHandle, pDev);
        // 20261123 ZJH 建不了句柄
        if (nRet != MV_OK) {
            pHandle = nullptr;
            strErr = QStringLiteral("海康相机 %1 建句柄失败（%2）").arg(settings.strSerial, codeText(nRet));
            return false;
        }
        nRet = s_api.pfnOpenDevice(pHandle, MV_ACCESS_Exclusive, 0);
        // 20261123 ZJH 打不开：多半被别的软件（MVS 客户端）占着
        if (nRet != MV_OK) {
            s_api.pfnDestroyHandle(pHandle);
            pHandle = nullptr;
            strErr = QStringLiteral("海康相机 %1 打不开（%2），是不是被 MVS 等别的软件占着")
                         .arg(settings.strSerial, codeText(nRet));
            return false;
        }
        // 20261123 ZJH GigE：设最佳包长（不设可能丢包）
        if (pDev->nTLayerType == MV_GIGE_DEVICE) {
            const int nPacket = s_api.pfnGetOptimalPacketSize(pHandle);
            if (nPacket > 0) {
                s_api.pfnSetIntValueEx(pHandle, "GevSCPSPacketSize", nPacket);
            }
        }
        s_api.pfnRegisterExceptionCallBack(pHandle, &Impl::onException, this);
        s_api.pfnRegisterImageCallBackEx(pHandle, &Impl::onImage, this);
        // 20261123 ZJH 显式设触发方式（插件、相机上电默认可能是硬触发，连续采集会一帧不出）
        if (!applyTriggerLocked(eMode, strErr)) {
            closeHandleLocked();
            return false;
        }
        // 20261123 ZJH 曝光、增益：设过的重新下发（重连上时）
        QString strIgnored;
        if (dExposureUs >= 0) {
            applyExposureLocked(dExposureUs, strIgnored);
        }
        if (dGainDb >= 0) {
            applyGainLocked(dGainDb, strIgnored);
        }
        resetFrameNum();
        pHandleCb = pHandle;
        // 20261123 ZJH 掉线前在采：接着采
        if (bGrabbing) {
            nRet = s_api.pfnStartGrabbing(pHandle);
            if (nRet != MV_OK) {
                strErr = QStringLiteral("海康相机 %1 开始采集失败（%2）").arg(settings.strSerial, codeText(nRet));
                closeHandleLocked();
                return false;
            }
        }
        bConnected = true;
        return true;
    }

    // 20261123 ZJH 重新开始采集时帧号从头算
    void resetFrameNum() {
        std::lock_guard<std::mutex> lock(mutexCb);
        nLastFrameNum = -1;
    }

    // 20261123 ZJH 关句柄（锁里调）：停采集、关设备、销毁句柄
    void closeHandleLocked() {
        // 20261123 ZJH 没句柄
        if (!pHandle) {
            return;
        }
        pHandleCb = nullptr;
        s_api.pfnStopGrabbing(pHandle);
        s_api.pfnCloseDevice(pHandle);
        s_api.pfnDestroyHandle(pHandle);
        pHandle = nullptr;
        bConnected = false;
    }

    // 20261123 ZJH 下发触发方式（锁里调）
    bool applyTriggerLocked(TriggerMode eNew, QString& strErr) {
        int nRet = MV_OK;
        // 20261123 ZJH 连续采集：关触发
        if (eNew == TriggerMode::Continuous) {
            nRet = s_api.pfnSetEnumValueByString(pHandle, "TriggerMode", "Off");
        } else {
            nRet = s_api.pfnSetEnumValueByString(pHandle, "TriggerMode", "On");
            const QByteArray baSource =
                eNew == TriggerMode::Software ? QByteArray("Software") : settings.strLine.toLatin1();
            nRet = nRet == MV_OK ? s_api.pfnSetEnumValueByString(pHandle, "TriggerSource", baSource.constData()) : nRet;
            // 20261123 ZJH 硬触发：设沿
            if (nRet == MV_OK && eNew == TriggerMode::Hardware) {
                nRet = s_api.pfnSetEnumValueByString(pHandle, "TriggerActivation",
                                                     settings.bRisingEdge ? "RisingEdge" : "FallingEdge");
            }
        }
        // 20261123 ZJH 设不了：说是哪一项
        if (nRet != MV_OK) {
            strErr = QStringLiteral("海康相机 %1 设触发方式失败（%2）").arg(settings.strSerial, codeText(nRet));
            return false;
        }
        eMode = eNew;
        return true;
    }

    // 20261123 ZJH 下发曝光（锁里调）：先关自动曝光（自动时曝光只读）
    bool applyExposureLocked(double dUs, QString& strErr) {
        s_api.pfnSetEnumValueByString(pHandle, "ExposureAuto", "Off");  // 20261123 ZJH 有的机型没有这个节点，失败不管
        const int nRet = s_api.pfnSetFloatValue(pHandle, "ExposureTime", static_cast<float>(dUs));
        // 20261123 ZJH 超范围等
        if (nRet != MV_OK) {
            strErr = QStringLiteral("海康相机 %1 设曝光 %2 μs 失败（%3）")
                         .arg(settings.strSerial)
                         .arg(dUs)
                         .arg(codeText(nRet));
            return false;
        }
        return true;
    }

    // 20261123 ZJH 下发增益（锁里调）：先关自动增益
    bool applyGainLocked(double dDb, QString& strErr) {
        s_api.pfnSetEnumValueByString(pHandle, "GainAuto", "Off");  // 20261123 ZJH 有的机型没有这个节点，失败不管
        const int nRet = s_api.pfnSetFloatValue(pHandle, "Gain", static_cast<float>(dDb));
        // 20261123 ZJH 超范围、只读等
        if (nRet != MV_OK) {
            strErr = QStringLiteral("海康相机 %1 设增益 %2 dB 失败（%3）")
                         .arg(settings.strSerial)
                         .arg(dDb)
                         .arg(codeText(nRet));
            return false;
        }
        return true;
    }

    // 20261123 ZJH 出帧回调（SDK 的线程里）：拷出像素、记帧号
    static void __stdcall onImage(unsigned char* pData, MV_FRAME_OUT_INFO_EX* pInfo, void* pUser) {
        auto* pSelf = static_cast<Impl*>(pUser);
        // 20261123 ZJH 参数不对
        if (!pSelf || !pData || !pInfo) {
            return;
        }
        pSelf->handleFrame(pData, *pInfo);
    }

    void handleFrame(const unsigned char* pData, const MV_FRAME_OUT_INFO_EX& info) {
        const int nWidth = info.nExtendWidth ? static_cast<int>(info.nExtendWidth) : info.nWidth;
        const int nHeight = info.nExtendHeight ? static_cast<int>(info.nExtendHeight) : info.nHeight;
        const unsigned int nType = static_cast<unsigned int>(info.enPixelType);
        // 20261129 ZJH 帧号、序号先记：序号跟着相机帧号跳（丢了的帧也占号），丢包不用的帧也占一个号，
        // 连拍靠序号跳号认出漏了哪一张，grabOne 靠序号认出晚到的帧
        FrameCallback fn;      // 20261123 ZJH 出帧回调
        quint64 nLostNow = 0;  // 20261123 ZJH 这一帧前面跳了几帧
        quint64 nSeqThis = 0;  // 20261129 ZJH 这一帧的序号
        {
            std::lock_guard<std::mutex> lock(mutexCb);
            nLostNow = hik::framesSkipped(nLastFrameNum, info.nFrameNum);
            nLastFrameNum = info.nFrameNum;
            nSeq += nLostNow;
            nSeqThis = ++nSeq;
            fn = fnFrame;
        }
        // 20261123 ZJH 丢帧：记数、报事件
        if (nLostNow > 0) {
            nFramesLost += nLostNow;
            emitEvent(CameraEvent::FramesLost, QStringLiteral("海康相机 %1 丢了 %2 帧（帧号跳到 %3）")
                                                   .arg(settings.strSerial)
                                                   .arg(nLostNow)
                                                   .arg(info.nFrameNum));
        }
        // 20261129 ZJH 传输丢了包：图不完整，这一帧当取图失败，不交出去（硬规则 9：不能拿残帧检测）
        if (info.nLostPacket > 0) {
            nPacketsLost += info.nLostPacket;
            emitEvent(CameraEvent::GrabFailed,
                      hik::lostPacketReason(settings.strSerial, info.nFrameNum, info.nLostPacket));
            return;
        }
        // 20261129 ZJH 黑白还是彩色按格式码判（Bayer 也带 MONO 标志，是彩色），见 HikFrameRules.h
        const bool bMono = hik::convertsToMono(nType);
        Image image;
        // 20261123 ZJH Mono8：直接拷
        if (info.enPixelType == PixelType_Gvsp_Mono8) {
            image = Image::create(nWidth, nHeight, PixelFormat::Mono8, [&](int, uchar* pDst, qsizetype nStride) {
                for (int y = 0; y < nHeight; ++y) {
                    std::memcpy(pDst + y * nStride, pData + static_cast<qsizetype>(y) * nWidth, nWidth);
                }
            });
        } else {
            // 20261123 ZJH 别的格式：黑白转 Mono8，彩色（Bayer、RGB、YUV）转 RGB8
            const MvGvspPixelType eDst = bMono ? PixelType_Gvsp_Mono8 : PixelType_Gvsp_RGB8_Packed;
            const int nBytes = bMono ? 1 : 3;
            const std::size_t nSize = static_cast<std::size_t>(nWidth) * nHeight * nBytes;
            vecConvert.resize(nSize);
            MV_CC_PIXEL_CONVERT_PARAM_EX param{};
            param.nWidth = static_cast<unsigned int>(nWidth);
            param.nHeight = static_cast<unsigned int>(nHeight);
            param.enSrcPixelType = info.enPixelType;
            param.pSrcData = const_cast<unsigned char*>(pData);
            param.nSrcDataLen = info.nFrameLen;
            param.enDstPixelType = eDst;
            param.pDstBuffer = vecConvert.data();
            param.nDstBufferSize = static_cast<unsigned int>(nSize);
            void* pHandleNow = pHandleCb.load();  // 20261123 ZJH 不拿 mutex（见上面两把锁）
            const int nRet = pHandleNow ? s_api.pfnConvertPixelTypeEx(pHandleNow, &param) : -1;
            // 20261123 ZJH 转不了：这一帧报失败
            if (nRet != MV_OK) {
                emitEvent(CameraEvent::GrabFailed, QStringLiteral("海康相机 %1 像素格式 0x%2 转换失败（%3）")
                                                       .arg(settings.strSerial)
                                                       .arg(nType, 8, 16, QChar('0'))
                                                       .arg(codeText(nRet)));
                return;
            }
            image = Image::create(nWidth, nHeight, bMono ? PixelFormat::Mono8 : PixelFormat::Rgb8,
                                  [&](int, uchar* pDst, qsizetype nStride) {
                                      for (int y = 0; y < nHeight; ++y) {
                                          std::memcpy(pDst + y * nStride,
                                                      vecConvert.data() + static_cast<qsizetype>(y) * nWidth * nBytes,
                                                      static_cast<std::size_t>(nWidth) * nBytes);
                                      }
                                  });
        }
        Frame frame;
        frame.nSeq = nSeqThis;
        frame.image = image;
        frame.dtTime = QDateTime::currentDateTime();
        frame.nCameraId = nCameraId;
        frame.dExposureUs = info.fExposureTime;
        // 20261123 ZJH 交出去
        if (fn) {
            fn(frame);
        }
    }

    // 20261123 ZJH 异常回调（SDK 的线程里）：掉线就叫醒重连线程，不在这里关句柄
    static void __stdcall onException(unsigned int nMsgType, void* pUser) {
        auto* pSelf = static_cast<Impl*>(pUser);
        // 20261123 ZJH 只管掉线
        if (!pSelf || nMsgType != MV_EXCEPTION_DEV_DISCONNECT) {
            return;
        }
        // 20261123 ZJH 已经知道掉线了（不拿 mutex：此时别的线程可能正拿着它停采集）
        if (!pSelf->bConnected.exchange(false)) {
            return;
        }
        pSelf->emitEvent(CameraEvent::Disconnected,
                         QStringLiteral("海康相机 %1 掉线了（每秒重连一次）").arg(pSelf->settings.strSerial));
        pSelf->cvReconnect.notify_all();
    }

    // 20261123 ZJH 重连线程：掉线后每 1 秒试一次
    void reconnectLoop() {
        while (!bStopReconnect) {
            std::unique_lock<std::mutex> lock(mutex);
            cvReconnect.wait_for(lock, std::chrono::seconds(1),
                                 [this] { return bStopReconnect.load() || (bOpen && !bConnected); });
            // 20261123 ZJH 要停或连着
            if (bStopReconnect || bConnected || !bOpen) {
                continue;
            }
            closeHandleLocked();  // 20261123 ZJH 旧句柄没用了
            QString strErr;
            // 20261123 ZJH 连上了：报重连上（锁外报）
            if (connectLocked(strErr)) {
                lock.unlock();
                emitEvent(CameraEvent::Reconnected, QStringLiteral("海康相机 %1 重连上了").arg(settings.strSerial));
                continue;
            }
            lock.unlock();
            std::this_thread::sleep_for(std::chrono::seconds(1));  // 20261123 ZJH 连不上：隔 1 秒再试
        }
    }
};

HikCamera::HikCamera(int nCameraId, const Settings& settings) : m_pImpl(std::make_shared<Impl>()) {
    m_pImpl->nCameraId = nCameraId;
    m_pImpl->settings = settings;
    m_pImpl->eMode = settings.eTrigger;
}

HikCamera::~HikCamera() {
    close();
}

int HikCamera::cameraId() const {
    return m_pImpl->nCameraId;
}

// 20261123 ZJH 打开：加载运行库、按序列号找、打开、设触发方式，开重连线程
bool HikCamera::open(QString& strErr) {
    close();
    // 20261123 ZJH 运行库不可用
    if (!hik::loadRuntime(strErr)) {
        return false;
    }
    // 20261123 ZJH 没设序列号
    if (m_pImpl->settings.strSerial.trimmed().isEmpty()) {
        strErr = QStringLiteral("海康相机还没选是哪一台（序列号为空）");
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(m_pImpl->mutex);
        // 20261123 ZJH 连不上
        if (!m_pImpl->connectLocked(strErr)) {
            return false;
        }
        m_pImpl->bOpen = true;
    }
    m_pImpl->bStopReconnect = false;
    Impl* pImpl = m_pImpl.get();
    m_pImpl->threadReconnect = std::thread([pImpl] { pImpl->reconnectLoop(); });
    return true;
}

// 20261123 ZJH 关闭：停重连线程，关句柄（DLL 不卸载）
void HikCamera::close() {
    m_pImpl->bStopReconnect = true;
    m_pImpl->cvReconnect.notify_all();
    if (m_pImpl->threadReconnect.joinable()) {
        m_pImpl->threadReconnect.join();
    }
    std::lock_guard<std::mutex> lock(m_pImpl->mutex);
    m_pImpl->closeHandleLocked();
    m_pImpl->bOpen = false;
    m_pImpl->bGrabbing = false;
}

// 20261123 ZJH 不拿锁（重连时 mutex 会被拿着好一阵；取图方在自己的锁里也会问它）
bool HikCamera::isOpen() const {
    return m_pImpl->bOpen && m_pImpl->bConnected;
}

// 20261123 ZJH 换触发方式（采集中也能换）
bool HikCamera::setTriggerMode(TriggerMode eMode, QString& strErr) {
    std::lock_guard<std::mutex> lock(m_pImpl->mutex);
    // 20261123 ZJH 掉线中：记下，重连上再设
    if (!m_pImpl->bConnected) {
        m_pImpl->eMode = eMode;
        return true;
    }
    return m_pImpl->applyTriggerLocked(eMode, strErr);
}

TriggerMode HikCamera::triggerMode() const {
    std::lock_guard<std::mutex> lock(m_pImpl->mutex);
    return m_pImpl->eMode;
}

bool HikCamera::setExposureUs(double dUs, QString& strErr) {
    std::lock_guard<std::mutex> lock(m_pImpl->mutex);
    m_pImpl->dExposureUs = dUs;  // 20261123 ZJH 记下，重连上再下发
    // 20261123 ZJH 掉线中
    if (!m_pImpl->bConnected) {
        strErr = QStringLiteral("海康相机 %1 掉线了，设不了曝光").arg(m_pImpl->settings.strSerial);
        return false;
    }
    return m_pImpl->applyExposureLocked(dUs, strErr);
}

bool HikCamera::setGainDb(double dDb, QString& strErr) {
    std::lock_guard<std::mutex> lock(m_pImpl->mutex);
    m_pImpl->dGainDb = dDb;  // 20261123 ZJH 记下，重连上再下发
    // 20261123 ZJH 掉线中
    if (!m_pImpl->bConnected) {
        strErr = QStringLiteral("海康相机 %1 掉线了，设不了增益").arg(m_pImpl->settings.strSerial);
        return false;
    }
    return m_pImpl->applyGainLocked(dDb, strErr);
}

// 20261123 ZJH 开始采集
bool HikCamera::start(QString& strErr) {
    std::lock_guard<std::mutex> lock(m_pImpl->mutex);
    // 20261123 ZJH 已经在采
    if (m_pImpl->bGrabbing && m_pImpl->bConnected) {
        return true;
    }
    // 20261123 ZJH 掉线中
    if (!m_pImpl->bConnected) {
        strErr = QStringLiteral("海康相机 %1 没连上，不能开始采集").arg(m_pImpl->settings.strSerial);
        return false;
    }
    m_pImpl->resetFrameNum();
    const int nRet = s_api.pfnStartGrabbing(m_pImpl->pHandle);
    // 20261123 ZJH 开不了
    if (nRet != MV_OK) {
        strErr = QStringLiteral("海康相机 %1 开始采集失败（%2）").arg(m_pImpl->settings.strSerial, codeText(nRet));
        return false;
    }
    m_pImpl->bGrabbing = true;
    return true;
}

void HikCamera::stop() {
    std::lock_guard<std::mutex> lock(m_pImpl->mutex);
    // 20261123 ZJH 连着才停
    if (m_pImpl->pHandle && m_pImpl->bGrabbing) {
        s_api.pfnStopGrabbing(m_pImpl->pHandle);
    }
    m_pImpl->bGrabbing = false;
}

// 20261123 ZJH 软触发一次（没在采集时先开始采集）
bool HikCamera::trigger(QString& strErr) {
    // 20261123 ZJH 还没开始采集：开
    {
        std::lock_guard<std::mutex> lock(m_pImpl->mutex);
        const bool bNeedStart = !m_pImpl->bGrabbing;
        if (bNeedStart && m_pImpl->bConnected) {
            m_pImpl->resetFrameNum();
            const int nRet = s_api.pfnStartGrabbing(m_pImpl->pHandle);
            if (nRet != MV_OK) {
                strErr =
                    QStringLiteral("海康相机 %1 开始采集失败（%2）").arg(m_pImpl->settings.strSerial, codeText(nRet));
                return false;
            }
            m_pImpl->bGrabbing = true;
        }
        // 20261123 ZJH 掉线中
        if (!m_pImpl->bConnected) {
            strErr = QStringLiteral("海康相机 %1 掉线了").arg(m_pImpl->settings.strSerial);
            return false;
        }
        // 20261123 ZJH 不是软触发
        if (m_pImpl->eMode != TriggerMode::Software) {
            strErr = QStringLiteral("海康相机 %1 不是软触发，不能软触发").arg(m_pImpl->settings.strSerial);
            return false;
        }
        const int nRet = s_api.pfnSetCommandValue(m_pImpl->pHandle, "TriggerSoftware");
        // 20261123 ZJH 发不出去
        if (nRet != MV_OK) {
            strErr = QStringLiteral("海康相机 %1 软触发失败（%2）").arg(m_pImpl->settings.strSerial, codeText(nRet));
            return false;
        }
    }
    return true;
}

void HikCamera::setFrameCallback(FrameCallback fnFrame) {
    std::lock_guard<std::mutex> lock(m_pImpl->mutexCb);
    m_pImpl->fnFrame = std::move(fnFrame);
}

void HikCamera::setEventCallback(EventCallback fnEvent) {
    std::lock_guard<std::mutex> lock(m_pImpl->mutexCb);
    m_pImpl->fnEvent = std::move(fnEvent);
}

quint64 HikCamera::framesLost() const {
    return m_pImpl->nFramesLost;
}

quint64 HikCamera::packetsLost() const {
    return m_pImpl->nPacketsLost;
}

std::optional<quint64> HikCamera::lastFrameSeq() const {
    std::lock_guard<std::mutex> lock(m_pImpl->mutexCb);
    return m_pImpl->nSeq;
}

#else  // GW_HAVE_HIK

// ================================================================ 编译时没有海康头文件：一律回失败

struct HikCamera::Impl {
    int nCameraId = 0;
    Settings settings;
    TriggerMode eMode = TriggerMode::Software;
};

namespace {
const QString s_strNoHik = QStringLiteral("本软件编译时没带海康相机支持");
}

namespace hik {
bool compiledIn() {
    return false;
}
bool loadRuntime(QString& strErr) {
    strErr = s_strNoHik;
    return false;
}
QList<HikDeviceInfo> enumerate(QString& strErr) {
    strErr = s_strNoHik;
    return {};
}
}  // namespace hik

HikCamera::HikCamera(int nCameraId, const Settings& settings) : m_pImpl(std::make_shared<Impl>()) {
    m_pImpl->nCameraId = nCameraId;
    m_pImpl->settings = settings;
    m_pImpl->eMode = settings.eTrigger;
}
HikCamera::~HikCamera() = default;
int HikCamera::cameraId() const {
    return m_pImpl->nCameraId;
}
bool HikCamera::open(QString& strErr) {
    strErr = s_strNoHik;
    return false;
}
void HikCamera::close() {}
bool HikCamera::isOpen() const {
    return false;
}
bool HikCamera::setTriggerMode(TriggerMode eMode, QString&) {
    m_pImpl->eMode = eMode;
    return true;
}
TriggerMode HikCamera::triggerMode() const {
    return m_pImpl->eMode;
}
bool HikCamera::setExposureUs(double, QString& strErr) {
    strErr = s_strNoHik;
    return false;
}
bool HikCamera::setGainDb(double, QString& strErr) {
    strErr = s_strNoHik;
    return false;
}
bool HikCamera::start(QString& strErr) {
    strErr = s_strNoHik;
    return false;
}
void HikCamera::stop() {}
bool HikCamera::trigger(QString& strErr) {
    strErr = s_strNoHik;
    return false;
}
void HikCamera::setFrameCallback(FrameCallback) {}
void HikCamera::setEventCallback(EventCallback) {}
quint64 HikCamera::framesLost() const {
    return 0;
}
quint64 HikCamera::packetsLost() const {
    return 0;
}
std::optional<quint64> HikCamera::lastFrameSeq() const {
    return std::nullopt;
}

#endif  // GW_HAVE_HIK

}  // namespace gw
