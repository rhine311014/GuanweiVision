// 20261123 ZJH 海康相机（docs/05 第 6 节）：MvCameraControl.dll 运行时加载，机器上没装 MVS 时软件照常开，海康相机报原因
// 按序列号绑定（不按枚举顺序）；软触发、硬触发（Line0~3、上升沿 / 下降沿）、连续采集；掉线后每 1 秒重连，重连上重新下发
// 触发方式、曝光、增益并接着采集；记相机帧号，跳号报丢帧（CameraEvent::FramesLost）。
// 全局规则里海康踩过的坑都照做：DLL 加载一次常驻不卸载；加载前把 x64 运行库目录放到搜索路径最前；open 后显式设触发方式；
// 定长字符数组按长度截；写曝光、增益前先关自动。海康的类型只在 .cpp 里出现。
#pragma once

#include <QList>
#include <QString>
#include <memory>

#include "gw/acq/Camera.h"

namespace gw {

// 20261123 ZJH 枚举到的一台海康相机
struct HikDeviceInfo {
    QString strSerial;     // 20261123 ZJH 序列号（绑定用）
    QString strModel;      // 20261123 ZJH 型号
    QString strUserName;   // 20261123 ZJH 用户自定义名
    QString strInterface;  // 20261123 ZJH GigE / USB3
    QString strIp;         // 20261123 ZJH GigE 的当前 IP

    // 20261123 ZJH 下拉里显示：“型号 序列号（用户名）”
    QString label() const;
};

namespace hik {
// 20261123 ZJH 加载海康运行库（只加载一次，常驻不卸载）；没装或加载不了返回 false 并说原因
bool loadRuntime(QString& strErr);
// 20261123 ZJH 枚举 GigE、USB3 相机；运行库不可用时返回空并填原因
QList<HikDeviceInfo> enumerate(QString& strErr);
// 20261123 ZJH 本软件编译时带没带海康相机支持
bool compiledIn();
}  // namespace hik

class HikCamera : public ICamera {
public:
    // 20261123 ZJH 设置
    struct Settings {
        QString strSerial;                             // 20261123 ZJH 序列号
        TriggerMode eTrigger = TriggerMode::Software;  // 20261123 ZJH 触发方式
        QString strLine = QStringLiteral("Line0");     // 20261123 ZJH 硬触发的输入线
        bool bRisingEdge = true;                       // 20261123 ZJH 硬触发沿：上升沿 / 下降沿
    };

    HikCamera(int nCameraId, const Settings& settings);
    ~HikCamera() override;  // 20261123 ZJH 关相机、停重连线程

    int cameraId() const override;
    bool open(QString& strErr) override;
    void close() override;
    bool isOpen() const override;
    bool setTriggerMode(TriggerMode eMode, QString& strErr) override;
    TriggerMode triggerMode() const override;
    bool setExposureUs(double dUs, QString& strErr) override;
    bool setGainDb(double dDb, QString& strErr) override;
    bool start(QString& strErr) override;
    void stop() override;
    bool trigger(QString& strErr) override;
    void setFrameCallback(FrameCallback fnFrame) override;
    void setEventCallback(EventCallback fnEvent) override;

    quint64 framesLost() const override;  // 20261123 ZJH 按帧号跳号数出来的丢帧数
    quint64 packetsLost() const;          // 20261123 ZJH GigE 丢包数（各帧 nLostPacket 之和）

    std::optional<quint64> lastFrameSeq() const override;  // 20261129 ZJH 最后交出去的帧序号（跟着相机帧号跳）

private:
    struct Impl;                    // 20261123 ZJH 海康句柄、回调、重连线程（类型只在 .cpp 里）
    std::shared_ptr<Impl> m_pImpl;  // 20261123 ZJH SDK 回调持有它，关相机后迟到的回调不会碰到已删的对象
};

}  // namespace gw
