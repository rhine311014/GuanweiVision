// 20261119 ZJH Pose2D 与 Region 实现
#include "gw/core/Geometry.h"

#include <algorithm>
#include <utility>

namespace gw {

// ------------------------------------------------------------------ Pose2D

// 20261119 ZJH 位姿转 JSON
QJsonObject Pose2D::toJson() const {
    return QJsonObject{
        {QStringLiteral("row"), dRow}, {QStringLiteral("col"), dCol}, {QStringLiteral("angleDeg"), dAngleDeg}};
}

// 20261119 ZJH 从 JSON 还原位姿；三个字段都必须是数
std::optional<Pose2D> Pose2D::fromJson(const QJsonObject& jsonObj) {
    const QJsonValue jsonRow = jsonObj.value(QStringLiteral("row"));
    const QJsonValue jsonCol = jsonObj.value(QStringLiteral("col"));
    const QJsonValue jsonAngle = jsonObj.value(QStringLiteral("angleDeg"));
    // 20261119 ZJH 任一字段缺失或不是数
    if (!jsonRow.isDouble() || !jsonCol.isDouble() || !jsonAngle.isDouble()) {
        return std::nullopt;
    }
    return Pose2D{jsonRow.toDouble(), jsonCol.toDouble(), jsonAngle.toDouble()};
}

// ------------------------------------------------------------------ Region

// 20261119 ZJH 矩形区域：每行一段游程
Region Region::fromRect(int nRow1, int nCol1, int nRow2, int nCol2) {
    // 20261119 ZJH 角点顺序不对就交换
    if (nRow1 > nRow2) {
        std::swap(nRow1, nRow2);
    }
    if (nCol1 > nCol2) {
        std::swap(nCol1, nCol2);
    }
    Region region;                                 // 20261119 ZJH 结果
    region.m_listRuns.reserve(nRow2 - nRow1 + 1);  // 20261119 ZJH 预分配行数
    // 20261119 ZJH 逐行生成，已经是规范形式，无需再排序合并
    for (int nRow = nRow1; nRow <= nRow2; ++nRow) {
        region.m_listRuns.append(Run{nRow, nCol1, nCol2});
    }
    return region;
}

// 20261119 ZJH 任意游程规范化
Region Region::fromRuns(QList<Run> listRuns) {
    // 20261119 ZJH 丢弃非法游程
    listRuns.removeIf([](const Run& run) { return run.nColBegin > run.nColEnd; });
    // 20261119 ZJH 按行、起始列排序
    std::sort(listRuns.begin(), listRuns.end(), [](const Run& a, const Run& b) {
        return a.nRow != b.nRow ? a.nRow < b.nRow : a.nColBegin < b.nColBegin;
    });
    Region region;  // 20261119 ZJH 结果
    // 20261119 ZJH 合并同行中重叠或相邻（end+1 == begin）的游程
    for (const Run& run : std::as_const(listRuns)) {
        // 20261119 ZJH 与上一段同行且相接：延长上一段
        if (!region.m_listRuns.isEmpty() && region.m_listRuns.last().nRow == run.nRow &&
            qint64(run.nColBegin) <= qint64(region.m_listRuns.last().nColEnd) + 1) {
            region.m_listRuns.last().nColEnd = std::max(region.m_listRuns.last().nColEnd, run.nColEnd);
        } else {
            region.m_listRuns.append(run);  // 20261119 ZJH 新的一段
        }
    }
    return region;
}

// 20261119 ZJH 面积 = 各游程长度之和
qint64 Region::area() const {
    qint64 nArea = 0;  // 20261119 ZJH 累加器，64 位防大图溢出
    for (const Run& run : m_listRuns) {
        nArea += qint64(run.nColEnd) - run.nColBegin + 1;
    }
    return nArea;
}

// 20261119 ZJH 点包含判断：二分找到该行第一段，再顺序比较
bool Region::contains(int nRow, int nCol) const {
    // 20261119 ZJH 找到第一个 (row, colEnd) >= (nRow, nCol) 的游程
    auto it = std::lower_bound(m_listRuns.cbegin(), m_listRuns.cend(), nRow,
                               [](const Run& run, int nKeyRow) { return run.nRow < nKeyRow; });
    // 20261119 ZJH 在该行的游程里查找
    for (; it != m_listRuns.cend() && it->nRow == nRow; ++it) {
        if (nCol >= it->nColBegin && nCol <= it->nColEnd) {
            return true;  // 20261119 ZJH 落在这段里
        }
    }
    return false;  // 20261119 ZJH 不在任何一段里
}

// 20261119 ZJH 外接矩形
bool Region::boundingBox(int& nRow1, int& nCol1, int& nRow2, int& nCol2) const {
    // 20261119 ZJH 空区域没有外接矩形
    if (m_listRuns.isEmpty()) {
        return false;
    }
    nRow1 = m_listRuns.first().nRow;  // 20261119 ZJH 游程按行排序，首尾即上下边界
    nRow2 = m_listRuns.last().nRow;
    nCol1 = m_listRuns.first().nColBegin;
    nCol2 = m_listRuns.first().nColEnd;
    // 20261119 ZJH 左右边界需遍历全部游程
    for (const Run& run : m_listRuns) {
        nCol1 = std::min(nCol1, run.nColBegin);
        nCol2 = std::max(nCol2, run.nColEnd);
    }
    return true;
}

// 20261119 ZJH 区域转 JSON
QJsonObject Region::toJson() const {
    QJsonArray jsonRuns;  // 20261119 ZJH 每段写成三元组
    for (const Run& run : m_listRuns) {
        jsonRuns.append(QJsonArray{run.nRow, run.nColBegin, run.nColEnd});
    }
    return QJsonObject{{QStringLiteral("runs"), jsonRuns}};
}

// 20261119 ZJH 从 JSON 还原区域；格式不对返回空
std::optional<Region> Region::fromJson(const QJsonObject& jsonObj) {
    const QJsonValue jsonRuns = jsonObj.value(QStringLiteral("runs"));
    // 20261119 ZJH 必须有 runs 数组
    if (!jsonRuns.isArray()) {
        return std::nullopt;
    }
    QList<Run> listRuns;  // 20261119 ZJH 解析出的游程
    for (const QJsonValue& jsonRun : jsonRuns.toArray()) {
        const QJsonArray arrTriple = jsonRun.toArray();
        // 20261119 ZJH 每段必须是 3 个整数
        if (arrTriple.size() != 3 || !arrTriple[0].isDouble() || !arrTriple[1].isDouble() || !arrTriple[2].isDouble()) {
            return std::nullopt;
        }
        listRuns.append(Run{arrTriple[0].toInt(), arrTriple[1].toInt(), arrTriple[2].toInt()});
    }
    return fromRuns(std::move(listRuns));  // 20261119 ZJH 规范化，容忍文件里顺序不规范
}

}  // namespace gw
