// 20261119 ZJH Graphics 实现
#include "gw/core/Graphics.h"

#include <utility>

namespace gw {

namespace {

// 20261119 ZJH 状态名对照表
struct StatusName {
    GraphicStatus eStatus;  // 20261119 ZJH 枚举
    const char* pszName;    // 20261119 ZJH 存档名
};
constexpr StatusName s_arrStatusNames[] = {
    {GraphicStatus::Neutral, "neutral"}, {GraphicStatus::Ok, "ok"},     {GraphicStatus::Ng, "ng"},
    {GraphicStatus::Warn, "warn"},       {GraphicStatus::Info, "info"},
};

// 20261119 ZJH 从对象读一个必须存在的数；不存在或不是数时置 bOk=false
double readNumber(const QJsonObject& jsonObj, const char* pszKey, bool& bOk) {
    const QJsonValue jsonValue = jsonObj.value(QLatin1String(pszKey));
    // 20261119 ZJH 缺失或类型不对
    if (!jsonValue.isDouble()) {
        bOk = false;
        return 0.0;
    }
    return jsonValue.toDouble();  // 20261119 ZJH 正常值
}

}  // namespace

// 20261119 ZJH 状态转字符串
QString graphicStatusToString(GraphicStatus eStatus) {
    for (const StatusName& item : s_arrStatusNames) {
        if (item.eStatus == eStatus) {
            return QString::fromLatin1(item.pszName);
        }
    }
    return QStringLiteral("neutral");  // 20261119 ZJH 不会到这里
}

// 20261119 ZJH 字符串转状态
std::optional<GraphicStatus> graphicStatusFromString(const QString& strName) {
    for (const StatusName& item : s_arrStatusNames) {
        if (strName == QLatin1String(item.pszName)) {
            return item.eStatus;
        }
    }
    return std::nullopt;  // 20261119 ZJH 未知状态名
}

// 20261119 ZJH 图元转 JSON：按形状写不同字段
QJsonObject GraphicItem::toJson() const {
    QJsonObject jsonObj;                                                 // 20261119 ZJH 输出
    jsonObj[QStringLiteral("status")] = graphicStatusToString(eStatus);  // 20261119 ZJH 状态
    // 20261119 ZJH 轮廓
    if (const GContour* pContour = std::get_if<GContour>(&shape)) {
        jsonObj[QStringLiteral("kind")] = QStringLiteral("contour");
        QJsonArray jsonPoints;  // 20261119 ZJH 顶点写成 [row, col]
        for (const GPoint& pt : pContour->listPoints) {
            jsonPoints.append(QJsonArray{pt.dRow, pt.dCol});
        }
        jsonObj[QStringLiteral("points")] = jsonPoints;
        jsonObj[QStringLiteral("closed")] = pContour->bClosed;
    } else if (const GRect* pRect = std::get_if<GRect>(&shape)) {
        // 20261119 ZJH 旋转矩形
        jsonObj[QStringLiteral("kind")] = QStringLiteral("rect");
        jsonObj[QStringLiteral("row")] = pRect->dRow;
        jsonObj[QStringLiteral("col")] = pRect->dCol;
        jsonObj[QStringLiteral("halfLen1")] = pRect->dHalfLen1;
        jsonObj[QStringLiteral("halfLen2")] = pRect->dHalfLen2;
        jsonObj[QStringLiteral("angleDeg")] = pRect->dAngleDeg;
    } else if (const GCross* pCross = std::get_if<GCross>(&shape)) {
        // 20261119 ZJH 十字
        jsonObj[QStringLiteral("kind")] = QStringLiteral("cross");
        jsonObj[QStringLiteral("row")] = pCross->dRow;
        jsonObj[QStringLiteral("col")] = pCross->dCol;
        jsonObj[QStringLiteral("size")] = pCross->dSize;
        jsonObj[QStringLiteral("angleDeg")] = pCross->dAngleDeg;
    } else if (const GText* pText = std::get_if<GText>(&shape)) {
        // 20261119 ZJH 文字
        jsonObj[QStringLiteral("kind")] = QStringLiteral("text");
        jsonObj[QStringLiteral("row")] = pText->dRow;
        jsonObj[QStringLiteral("col")] = pText->dCol;
        jsonObj[QStringLiteral("text")] = pText->strText;
    }
    return jsonObj;  // 20261119 ZJH 返回 JSON
}

// 20261119 ZJH 从 JSON 还原图元
std::optional<GraphicItem> GraphicItem::fromJson(const QJsonObject& jsonObj) {
    const std::optional<GraphicStatus> optStatus =
        graphicStatusFromString(jsonObj.value(QStringLiteral("status")).toString());
    // 20261119 ZJH 状态必须合法
    if (!optStatus) {
        return std::nullopt;
    }
    GraphicItem item;                                                          // 20261119 ZJH 结果
    item.eStatus = *optStatus;                                                 // 20261119 ZJH 状态
    bool bOk = true;                                                           // 20261119 ZJH 字段读取是否全部成功
    const QString strKind = jsonObj.value(QStringLiteral("kind")).toString();  // 20261119 ZJH 形状种类
    // 20261119 ZJH 按种类读字段
    if (strKind == QLatin1String("contour")) {
        GContour contour;
        // 20261119 ZJH 每个顶点必须是 [row, col]
        for (const QJsonValue& jsonPt : jsonObj.value(QStringLiteral("points")).toArray()) {
            const QJsonArray arrPt = jsonPt.toArray();
            if (arrPt.size() != 2 || !arrPt[0].isDouble() || !arrPt[1].isDouble()) {
                return std::nullopt;
            }
            contour.listPoints.append(GPoint{arrPt[0].toDouble(), arrPt[1].toDouble()});
        }
        contour.bClosed = jsonObj.value(QStringLiteral("closed")).toBool();
        item.shape = std::move(contour);
    } else if (strKind == QLatin1String("rect")) {
        item.shape = GRect{readNumber(jsonObj, "row", bOk), readNumber(jsonObj, "col", bOk),
                           readNumber(jsonObj, "halfLen1", bOk), readNumber(jsonObj, "halfLen2", bOk),
                           readNumber(jsonObj, "angleDeg", bOk)};
    } else if (strKind == QLatin1String("cross")) {
        item.shape = GCross{readNumber(jsonObj, "row", bOk), readNumber(jsonObj, "col", bOk),
                            readNumber(jsonObj, "size", bOk), readNumber(jsonObj, "angleDeg", bOk)};
    } else if (strKind == QLatin1String("text")) {
        item.shape = GText{readNumber(jsonObj, "row", bOk), readNumber(jsonObj, "col", bOk),
                           jsonObj.value(QStringLiteral("text")).toString()};
    } else {
        return std::nullopt;  // 20261119 ZJH 未知种类
    }
    // 20261119 ZJH 有字段缺失
    if (!bOk) {
        return std::nullopt;
    }
    return item;
}

// 20261119 ZJH 以下便捷添加函数：组装图元后追加
void Graphics::addContour(QList<GPoint> listPoints, bool bClosed, GraphicStatus eStatus) {
    m_listItems.append(GraphicItem{GContour{std::move(listPoints), bClosed}, eStatus});
}
void Graphics::addRect(const GRect& rect, GraphicStatus eStatus) {
    m_listItems.append(GraphicItem{rect, eStatus});
}
void Graphics::addCross(double dRow, double dCol, double dSize, double dAngleDeg, GraphicStatus eStatus) {
    m_listItems.append(GraphicItem{GCross{dRow, dCol, dSize, dAngleDeg}, eStatus});
}
void Graphics::addText(double dRow, double dCol, const QString& strText, GraphicStatus eStatus) {
    m_listItems.append(GraphicItem{GText{dRow, dCol, strText}, eStatus});
}

// 20261119 ZJH 全部图元转 JSON 数组
QJsonArray Graphics::toJson() const {
    QJsonArray jsonArr;
    for (const GraphicItem& item : m_listItems) {
        jsonArr.append(item.toJson());
    }
    return jsonArr;
}

// 20261119 ZJH 从 JSON 数组还原
std::optional<Graphics> Graphics::fromJson(const QJsonArray& jsonArr) {
    Graphics gfx;  // 20261119 ZJH 结果
    for (const QJsonValue& jsonItem : jsonArr) {
        std::optional<GraphicItem> optItem = GraphicItem::fromJson(jsonItem.toObject());
        // 20261119 ZJH 任一图元不合法则整体失败（存档损坏要能发现）
        if (!optItem) {
            return std::nullopt;
        }
        gfx.m_listItems.append(*optItem);
    }
    return gfx;
}

}  // namespace gw
