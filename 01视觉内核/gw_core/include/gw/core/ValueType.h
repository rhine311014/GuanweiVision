// 20261119 ZJH 引脚和值的类型（单元接口第 2 版）
#pragma once

#include <QString>
#include <optional>

#include "gw/core/GwCoreExport.h"

namespace gw {

// 20261119 ZJH 值类型，与单元接口规格中 PinDesc::type 的取值一一对应
enum class ValueType {
    Image,      // 20261119 ZJH 图像：只读、引用计数，单元之间只传引用
    Region,     // 20261119 ZJH 区域：游程编码的像素集合（ROI、Blob 结果）
    Pose2D,     // 20261119 ZJH 二维位姿：行、列、角度
    Number,     // 20261119 ZJH 数值，统一用 double 存储
    Bool,       // 20261119 ZJH 布尔
    Text,       // 20261119 ZJH 文本
    Enum,       // 20261119 ZJH 枚举，值为选项字符串（选项列表在 PinDesc::options）
    File,       // 20261119 ZJH 附属文件名（相对流程文件目录）
    List,       // 20261119 ZJH 列表，元素类型由引擎推导
    Record,     // 20261119 ZJH 记录：字段名 -> 值
    PointCloud  // 20261119 ZJH 点云，阶段 4 才实现，目前只占位
};

// 20261119 ZJH 类型名与字符串互转（JSON 存档、日志用），例如 Pose2D <-> "pose2D"
GW_CORE_EXPORT QString valueTypeToString(ValueType eType);
// 20261119 ZJH 未知字符串返回空
GW_CORE_EXPORT std::optional<ValueType> valueTypeFromString(const QString& strName);

}  // namespace gw
