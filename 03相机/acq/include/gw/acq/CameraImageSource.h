// 20261119 ZJH 用方案里的相机取图：实现 core 的 IImageSource（运行器经它取图）
// 按方案建好全部相机并打开；取图时按图像源参数设曝光、增益，再逐台软触发取一帧。
// 同一台相机同一时刻只给一个工位用（每台相机一把锁）。
#pragma once

#include <QMap>
#include <map>
#include <memory>
#include <mutex>

#include "gw/acq/Camera.h"
#include "gw/core/StationRunner.h"

namespace gw {

class CameraImageSource : public IImageSource {
public:
    // 20261119 ZJH 按方案建相机并打开；任何一台失败返回 false 并说明是哪台
    bool open(const Project& project, QString& strErr);
    void close();

    bool grab(const Shot& shot, const ParamSet* pSourceParams, int nTimeoutMs, ShotImages& imagesOut,
              QString& strErr) override;

    // 20261119 ZJH 取某台相机（界面“来一件不良”、调试用）；没有返回 nullptr
    ICamera* camera(int nCameraId);

private:
    // 20261119 ZJH 一台相机和它的锁、上次设下去的曝光增益（没变就不重设）
    struct Slot {
        std::unique_ptr<ICamera> pCamera;
        std::mutex mutex;
        double dExposureUs = -1;
        double dGainDb = -1;
    };
    std::map<int, std::unique_ptr<Slot>> m_mapSlots;  // 20261119 ZJH 相机 id -> 槽
};

}  // namespace gw
