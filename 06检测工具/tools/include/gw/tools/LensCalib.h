// 20261128 ZJH 镜头畸变（docs/20 第 4 节）：HALCON 标定板换位置、倾斜着拍几张标出镜头内参（calibrate_cameras），
// 取到图以后按它去畸变（gen_radial_distortion_map 生成映射，每张图 map_image）。接口不带 HALCON 类型。
#pragma once

#include <QList>
#include <QString>
#include <memory>

#include "gw/core/Image.h"
#include "gw/core/Model.h"

namespace gw::lens {

constexpr int s_nMinImages = 5;  // 20261128 ZJH 最少几张图（换位置、倾斜着拍，越多越准）

// 20261128 ZJH 用几张标定板的图标镜头畸变。
// 参数: listImages - 拍的标定板（同一台相机、同样大小、没去过畸变的原图）; strPlateFile - HALCON calib 目录下的描述文件名;
//       dFocusMm / dPixelUm - 镜头焦距、像元尺寸的起始值（看镜头、相机的说明书，差一点没关系）;
//       lensOut - 结果（相机模型、参数、图大小、张数、反投影误差、时间；bEnabled、起始值照参数填）;
//       listSkipped - 哪几张没认出板（从 1 起的序号，没认出的不用）
// 返回: 认出板的不到 s_nMinImages 张、图大小不一样、没装 HALCON、标定出错 false，strErr 说清
bool calibrate(const QList<Image>& listImages, const QString& strPlateFile, double dFocusMm, double dPixelUm,
               LensCalib& lensOut, QList<int>& listSkipped, QString& strErr);

// 20261128 ZJH 去畸变：按一份镜头标定生成一次映射，之后每张图套用（几个线程同时用同一个只读，可以）
class Undistorter {
public:
    Undistorter();
    ~Undistorter();
    Undistorter(const Undistorter&) = delete;
    Undistorter& operator=(const Undistorter&) = delete;

    // 20261128 ZJH 生成映射；标定结果不全、没装 HALCON、HALCON 报错 false
    bool prepare(const LensCalib& lens, QString& strErr);
    // 20261128 ZJH 一张图去畸变（灰度 8 / 16 位、彩色都行）；没 prepare、图大小和标定时不一样 false
    bool apply(const Image& imageIn, Image& imageOut, QString& strErr) const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_pImpl;
};

}  // namespace gw::lens
