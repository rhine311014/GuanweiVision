// 20261119 ZJH 用方案里的相机取图实现
#include "gw/acq/CameraImageSource.h"

#include "gw/acq/SimCameras.h"

namespace gw {

// 20261119 ZJH 建相机并打开
bool CameraImageSource::open(const Project& project, QString& strErr) {
    close();
    // 20261119 ZJH 逐台建
    for (const Camera& cfg : project.listCameras) {
        auto pSlot = std::make_unique<Slot>();
        pSlot->pCamera = createCamera(cfg, strErr);
        // 20261119 ZJH 建不了（种类不支持、来源没设）
        if (!pSlot->pCamera) {
            close();
            return false;
        }
        QString strWhy;
        // 20261119 ZJH 打不开（文件夹不存在等）
        if (!pSlot->pCamera->open(strWhy)) {
            strErr = QStringLiteral("%1：%2").arg(cfg.strName, strWhy);
            close();
            return false;
        }
        m_mapSlots[cfg.nId] = std::move(pSlot);
    }
    return true;
}

// 20261119 ZJH 关闭全部相机
void CameraImageSource::close() {
    for (auto& [nId, pSlot] : m_mapSlots) {
        pSlot->pCamera->close();
    }
    m_mapSlots.clear();
}

// 20261119 ZJH 取相机
ICamera* CameraImageSource::camera(int nCameraId) {
    const auto it = m_mapSlots.find(nCameraId);
    return it == m_mapSlots.end() ? nullptr : it->second->pCamera.get();
}

// 20261119 ZJH 给拍照位取图
bool CameraImageSource::grab(const Shot& shot, const ParamSet* pSourceParams, int nTimeoutMs, ShotImages& imagesOut,
                             QString& strErr) {
    imagesOut.clear();
    QList<int> listIds = shot.acquire.listCameraIds;  // 20261119 ZJH 拍照位用的相机
    const int nChosen = pSourceParams ? static_cast<int>(pSourceParams->number(QStringLiteral("camera"))) : 0;
    // 20261119 ZJH 图像源里指定了某台相机：只用它
    if (nChosen > 0) {
        listIds = {nChosen};
    }
    // 20261119 ZJH 拍照位没有相机
    if (listIds.isEmpty()) {
        strErr = QStringLiteral("%1 没有设相机").arg(shot.strName);
        return false;
    }
    const double dExposure = pSourceParams ? pSourceParams->number(QStringLiteral("exposureUs"), 5000) : 5000;
    const double dGain = pSourceParams ? pSourceParams->number(QStringLiteral("gain"), 0) : 0;
    // 20261119 ZJH 逐台取
    for (int nId : listIds) {
        const auto it = m_mapSlots.find(nId);
        // 20261119 ZJH 相机不存在
        if (it == m_mapSlots.end()) {
            strErr = QStringLiteral("相机 %1 不存在").arg(nId);
            return false;
        }
        Slot& slot = *it->second;
        std::lock_guard<std::mutex> lock(slot.mutex);  // 20261119 ZJH 一台相机同一时刻只给一个工位用
        // 20261119 ZJH 曝光、增益变了才下发
        if (slot.dExposureUs != dExposure) {
            if (!slot.pCamera->setExposureUs(dExposure, strErr)) {
                return false;
            }
            slot.dExposureUs = dExposure;
        }
        if (slot.dGainDb != dGain) {
            if (!slot.pCamera->setGainDb(dGain, strErr)) {
                return false;
            }
            slot.dGainDb = dGain;
        }
        std::optional<Frame> frame = slot.pCamera->grabOne(nTimeoutMs, strErr);
        // 20261119 ZJH 取不到：失败或超时
        if (!frame) {
            return false;
        }
        imagesOut.append(*frame);
    }
    return true;
}

}  // namespace gw
