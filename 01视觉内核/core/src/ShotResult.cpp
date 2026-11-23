// 20261119 ZJH 结果结构实现
#include "gw/core/ShotResult.h"

#include <QJsonArray>

namespace gw {

// 20261119 ZJH 工具状态码 -> 汇总码
int summaryCodeOf(int nToolStatus, bool bLocator) {
    // 20261119 ZJH 按状态码对应（见 docs/待确认.md）
    switch (nToolStatus) {
        case tool_status::s_nOk:
            return shot_code::s_nOk;
        case tool_status::s_nNotTrained:
            return shot_code::s_nNotTrained;
        case tool_status::s_nNoImage:
            return shot_code::s_nGrabFailed;
        case tool_status::s_nNoLocator:
            return shot_code::s_nLocateFailed;
        case tool_status::s_nTimeout:
            return shot_code::s_nTimeout;
        case tool_status::s_nBadImage:
        case tool_status::s_nCalcFailed:
            return shot_code::s_nCalcFailed;
        case tool_status::s_nJudgeNg:
            return shot_code::s_nNg;
        case tool_status::s_nOutOfImage:
        case tool_status::s_nNotFound:
            // 20261119 ZJH 定位工具没找到算定位失败；测量工具没找到边当作不良件
            return bLocator ? shot_code::s_nLocateFailed : shot_code::s_nNg;
        default:
            return shot_code::s_nCalcFailed;  // 20261119 ZJH 不认识的失败码按计算失败，不能当成功
    }
}

// 20261123 ZJH 一拍要画的东西
QList<Graphic> resultGraphics(const ShotResult& result) {
    QList<Graphic> listGraphics;
    for (const PieceResult& piece : result.listPieces) {
        for (const ToolRun& run : piece.listTools) {
            for (Graphic graphic : run.result.listGraphics) {
                // 20261122 ZJH 工具成功时，图形自己标的不合格（卡尺忽略的点）照样红
                graphic.bOk = graphic.bOk && run.result.ok();
                listGraphics << graphic;
            }
        }
        // 20261119 ZJH 每件一个状态标记（料盘时每个穴位一个；本期单件）
        Graphic mark;
        mark.eKind = Graphic::Kind::Text;
        mark.pt1 = piece.pose ? QPointF(piece.pose->dX, piece.pose->dY) : QPointF(20, 30);
        mark.strText = piece.eState == PieceState::Ok ? QStringLiteral("OK") : QStringLiteral("NG");
        mark.bOk = piece.eState == PieceState::Ok;
        listGraphics << mark;
    }
    return listGraphics;
}

// 20261119 ZJH 结论文字
QString verdictText(Verdict eVerdict) {
    switch (eVerdict) {
        case Verdict::Ok:
            return QStringLiteral("OK");
        case Verdict::Ng:
            return QStringLiteral("NG");
        case Verdict::None:
            return QStringLiteral("—");
    }
    return QStringLiteral("NG");
}

// 20261119 ZJH 生产记录的一行
QJsonObject ShotResult::toRecordJson() const {
    QJsonArray arrPieces;  // 20261119 ZJH 每件一项
    for (const PieceResult& piece : listPieces) {
        QJsonObject objValues;  // 20261119 ZJH 各项数值：<工具id>.<项> -> 值（算不出来的记 null）
        for (const ToolRun& run : piece.listTools) {
            for (const ItemValue& item : run.result.listItems) {
                const QString strKey = QStringLiteral("%1.%2").arg(run.nToolId).arg(item.strKey);
                objValues.insert(strKey, item.bValid ? QJsonValue(item.dValue) : QJsonValue());
            }
        }
        arrPieces.append(QJsonObject{{"index", piece.nIndex},
                                     {"state", static_cast<int>(piece.eState)},
                                     {"reason", piece.strReason},
                                     {"values", objValues}});
    }
    return QJsonObject{{"time", dtTime.toString(Qt::ISODateWithMs)},
                       {"seq", static_cast<qint64>(nSeq)},
                       {"station", nStationId},
                       {"shotNo", nShotNo},
                       {"recipe", nRecipeNo},
                       {"result", verdictText(eVerdict)},
                       {"code", nCode},
                       {"reason", strReason},
                       {"pieces", arrPieces},
                       {"msGrab", dMsGrab},
                       {"msInspect", dMsInspect}};
}

}  // namespace gw
