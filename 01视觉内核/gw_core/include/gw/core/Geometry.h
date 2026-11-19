// 20261119 ZJH 几何值类型：Pose2D（二维位姿）和 Region（游程编码区域）（任务 2.3）
// 坐标约定与 HALCON 一致：行（row，向下为正）、列（col，向右为正），像素中心为整数坐标；角度用度，逆时针为正
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <optional>

#include "gw/core/GwCoreExport.h"

namespace gw {

// 20261119 ZJH 二维位姿：位置加角度。形状匹配的结果、坐标转换的输入
struct GW_CORE_EXPORT Pose2D {
    double dRow = 0.0;       // 20261119 ZJH 行坐标（像素或毫米，由产生它的单元决定）
    double dCol = 0.0;       // 20261119 ZJH 列坐标
    double dAngleDeg = 0.0;  // 20261119 ZJH 角度（度），逆时针为正

    bool operator==(const Pose2D& other) const = default;  // 20261119 ZJH 逐字段精确比较

    QJsonObject toJson() const;  // 20261119 ZJH {"row":..,"col":..,"angleDeg":..}
    static std::optional<Pose2D> fromJson(const QJsonObject& jsonObj);  // 20261119 ZJH 缺字段返回空
};

// 20261119 ZJH 一段游程：第 nRow 行上从 nColBegin 到 nColEnd（含两端）的连续像素
struct Run {
    int nRow = 0;       // 20261119 ZJH 行
    int nColBegin = 0;  // 20261119 ZJH 起始列（含）
    int nColEnd = 0;    // 20261119 ZJH 结束列（含）

    bool operator==(const Run& other) const = default;
};

// 20261119 ZJH 区域：像素集合，内部用按行、列排序且互不重叠的游程表示（与 HALCON 区域同构，便于互转）
// 不可变；复制只增加引用计数（QList 隐式共享）
class GW_CORE_EXPORT Region {
public:
    Region() = default;  // 20261119 ZJH 空区域

    // 20261119 ZJH 轴对齐矩形，含两个角点；row1>row2 或 col1>col2 时自动交换
    static Region fromRect(int nRow1, int nCol1, int nRow2, int nCol2);
    // 20261119 ZJH 由任意游程构造：自动排序、合并重叠和相邻游程，丢弃 begin>end 的非法游程
    static Region fromRuns(QList<Run> listRuns);

    const QList<Run>& runs() const { return m_listRuns; }  // 20261119 ZJH 规范化后的游程
    bool isEmpty() const { return m_listRuns.isEmpty(); }  // 20261119 ZJH 是否空区域
    qint64 area() const;                                   // 20261119 ZJH 像素个数
    bool contains(int nRow, int nCol) const;               // 20261119 ZJH 点是否在区域内

    // 20261119 ZJH 外接矩形（含边界）；空区域返回 false
    bool boundingBox(int& nRow1, int& nCol1, int& nRow2, int& nCol2) const;

    bool operator==(const Region& other) const { return m_listRuns == other.m_listRuns; }

    // 20261119 ZJH JSON：{"runs":[[row,colBegin,colEnd],...]}
    QJsonObject toJson() const;
    static std::optional<Region> fromJson(const QJsonObject& jsonObj);

private:
    QList<Run> m_listRuns;  // 20261119 ZJH 规范化游程：按 (row, colBegin) 升序，同行互不重叠也不相邻
};

}  // namespace gw
