// 20261119 ZJH Graphics：单元输出的结果图形（任务 2.3）
// 图形是数据：一组图元（轮廓、矩形、十字、文字），各带状态色，和结果一起缓存和存档。
// 编辑器、生产画面、历史回放用同一份数据画图；具体颜色由界面主题按状态决定（支持贴牌），这里不存颜色值
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <optional>
#include <variant>

#include "gw/core/GwCoreExport.h"

namespace gw {

// 20261119 ZJH 图元状态色
enum class GraphicStatus {
    Neutral,  // 20261119 ZJH 中性（ROI、辅助线）
    Ok,       // 20261119 ZJH 合格
    Ng,       // 20261119 ZJH 不合格
    Warn,     // 20261119 ZJH 警告（接近公差边界等）
    Info      // 20261119 ZJH 信息（标注文字、测量值）
};

// 20261119 ZJH 图像坐标点（行、列，可为亚像素）
struct GPoint {
    double dRow = 0.0;  // 20261119 ZJH 行
    double dCol = 0.0;  // 20261119 ZJH 列
    bool operator==(const GPoint& other) const = default;
};

// 20261119 ZJH 轮廓：折线或闭合多边形（形状匹配的模型轮廓、Blob 边界）
struct GContour {
    QList<GPoint> listPoints;  // 20261119 ZJH 顶点序列
    bool bClosed = false;      // 20261119 ZJH 是否首尾闭合
    bool operator==(const GContour& other) const = default;
};

// 20261119 ZJH 旋转矩形：中心、两个半边长、角度（与 HALCON rectangle2 同参数）
struct GRect {
    double dRow = 0.0;       // 20261119 ZJH 中心行
    double dCol = 0.0;       // 20261119 ZJH 中心列
    double dHalfLen1 = 0.0;  // 20261119 ZJH 沿角度方向的半边长
    double dHalfLen2 = 0.0;  // 20261119 ZJH 垂直方向的半边长
    double dAngleDeg = 0.0;  // 20261119 ZJH 角度（度），逆时针为正
    bool operator==(const GRect& other) const = default;
};

// 20261119 ZJH 十字：标注点位（匹配中心、拾取点）
struct GCross {
    double dRow = 0.0;       // 20261119 ZJH 中心行
    double dCol = 0.0;       // 20261119 ZJH 中心列
    double dSize = 10.0;     // 20261119 ZJH 臂长（像素）
    double dAngleDeg = 0.0;  // 20261119 ZJH 角度（度）
    bool operator==(const GCross& other) const = default;
};

// 20261119 ZJH 文字：左上角位置加内容（内容是已翻译好的文本或数值）
struct GText {
    double dRow = 0.0;  // 20261119 ZJH 左上角行
    double dCol = 0.0;  // 20261119 ZJH 左上角列
    QString strText;    // 20261119 ZJH 显示内容
    bool operator==(const GText& other) const = default;
};

// 20261119 ZJH 一个图元：形状 + 状态色
struct GW_CORE_EXPORT GraphicItem {
    std::variant<GContour, GRect, GCross, GText> shape;  // 20261119 ZJH 四种形状之一
    GraphicStatus eStatus = GraphicStatus::Neutral;      // 20261119 ZJH 状态色
    bool operator==(const GraphicItem& other) const = default;

    QJsonObject toJson() const;  // 20261119 ZJH {"kind":"cross","status":"ok",...}
    static std::optional<GraphicItem> fromJson(const QJsonObject& jsonObj);  // 20261119 ZJH 格式不对返回空
};

// 20261119 ZJH 一组图元，单元在 execute 里往里添加
class GW_CORE_EXPORT Graphics {
public:
    // 20261119 ZJH 添加图元的便捷函数
    void addContour(QList<GPoint> listPoints, bool bClosed, GraphicStatus eStatus);
    void addRect(const GRect& rect, GraphicStatus eStatus);
    void addCross(double dRow, double dCol, double dSize, double dAngleDeg, GraphicStatus eStatus);
    void addText(double dRow, double dCol, const QString& strText, GraphicStatus eStatus);
    void add(const GraphicItem& item) { m_listItems.append(item); }  // 20261119 ZJH 通用添加

    const QList<GraphicItem>& items() const { return m_listItems; }  // 20261119 ZJH 全部图元
    bool isEmpty() const { return m_listItems.isEmpty(); }           // 20261119 ZJH 是否无图元
    void clear() { m_listItems.clear(); }                            // 20261119 ZJH 清空（引擎重跑前调用）

    bool operator==(const Graphics& other) const { return m_listItems == other.m_listItems; }

    QJsonArray toJson() const;                                           // 20261119 ZJH 图元数组
    static std::optional<Graphics> fromJson(const QJsonArray& jsonArr);  // 20261119 ZJH 任一图元不合法返回空

private:
    QList<GraphicItem> m_listItems;  // 20261119 ZJH 按添加顺序绘制
};

// 20261119 ZJH 状态与字符串互转（存档用）
GW_CORE_EXPORT QString graphicStatusToString(GraphicStatus eStatus);
GW_CORE_EXPORT std::optional<GraphicStatus> graphicStatusFromString(const QString& strName);

}  // namespace gw
