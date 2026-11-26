// 20261119 ZJH 结果结构实现
#include "gw/core/ShotResult.h"

#include <QJsonArray>
#include <algorithm>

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

// 20261124 ZJH 一串的汇总
void summarizeBurst(ShotResult& series) {
    series.bBurst = true;
    series.nBurstReceived = 0;
    series.listPieces.clear();
    int nWorst = 0;           // 20261124 ZJH 0 全是“—”，1 有 OK，2 有 NG
    QString strFirstNg;       // 20261124 ZJH 第一张 NG 的原因
    int nFailCode = 0;        // 20261124 ZJH 第一张没检成的码
    QString strFirstFail;     // 20261124 ZJH 第一张没检成的原因
    QString strFirstMissing;  // 20261124 ZJH 第一张漏的原因
    for (const BurstFrame& frame : series.listFrames) {
        if (!frame.pResult) {
            // 20261124 ZJH 漏了
            if (strFirstMissing.isEmpty()) {
                strFirstMissing = QStringLiteral("第 %1 张：%2").arg(frame.nNo).arg(frame.strReason);
            }
            continue;
        }
        ++series.nBurstReceived;
        series.listPieces = frame.pResult->listPieces;  // 20261124 ZJH 最后收到的那一张
        if (frame.nCode < 0 && nFailCode == 0) {
            nFailCode = frame.nCode;
            strFirstFail = QStringLiteral("第 %1 张：%2").arg(frame.nNo).arg(frame.strReason);
        } else if (frame.nCode == shot_code::s_nNg) {
            nWorst = 2;
            if (strFirstNg.isEmpty()) {
                strFirstNg = QStringLiteral("第 %1 张：%2").arg(frame.nNo).arg(frame.strReason);
            }
        } else if (frame.nCode == shot_code::s_nOk) {
            nWorst = std::max(nWorst, 1);
        }
    }
    // 20261124 ZJH 漏张、多张：整串没检成（−3），不能拿收到的几张当整串
    if (!strFirstMissing.isEmpty() || series.nBurstExtra > 0) {
        series.nCode = shot_code::s_nGrabFailed;
        series.strReason =
            !strFirstMissing.isEmpty()
                ? strFirstMissing
                : QStringLiteral("多了 %1 张（应收 %2 张）").arg(series.nBurstExtra).arg(series.nBurstCount);
        series.eVerdict = Verdict::Ng;
    } else if (nFailCode != 0) {
        series.nCode = nFailCode;
        series.strReason = strFirstFail;
        series.eVerdict = Verdict::Ng;
    } else if (nWorst == 2) {
        series.nCode = shot_code::s_nNg;
        series.strReason = strFirstNg;
        series.eVerdict = Verdict::Ng;
    } else {
        series.nCode = nWorst == 1 ? shot_code::s_nOk : shot_code::s_nNone;
        series.strReason.clear();
        series.eVerdict = nWorst == 1 ? Verdict::Ok : Verdict::None;
    }
    series.bOk = series.eVerdict == Verdict::Ok;
}

// 20261123 ZJH 一拍要画的东西
QList<Graphic> resultGraphics(const ShotResult& result, int nCameraId) {
    QList<Graphic> listGraphics;
    for (const PieceResult& piece : result.listPieces) {
        for (const ToolRun& run : piece.listTools) {
            // 20261125 ZJH 按相机分段：别的相机那段的不画
            if (nCameraId > 0 && run.nCameraId > 0 && run.nCameraId != nCameraId) {
                continue;
            }
            // 20261126 ZJH 在圆环展开后的图上量的：坐标不是拍到的这张图的，不画（画了位置全是错的）
            if (run.nSpaceId != 0) {
                continue;
            }
            for (Graphic graphic : run.result.listGraphics) {
                // 20261122 ZJH 工具成功时，图形自己标的不合格（卡尺忽略的点）照样红
                graphic.bOk = graphic.bOk && run.result.ok();
                listGraphics << graphic;
            }
            // 20261125 ZJH 量出来的值标在图上（用户 2026-11-25 要）：这个工具第一个启用的判定项，写在它最后一条线的中点
            // （两条边模式就是内边那条线）或圆心；合格绿、不合格红；一图多件不标（件多了满图都是字）
            const Graphic* pAnchor = nullptr;
            for (const Graphic& graphic : run.result.listGraphics) {
                if (graphic.eKind == Graphic::Kind::Line || graphic.eKind == Graphic::Kind::Circle) {
                    pAnchor = &graphic;
                }
            }
            for (const JudgedItem& item : result.bMulti || !pAnchor ? QList<JudgedItem>() : piece.listItems) {
                if (item.nToolId != run.nToolId || !item.bOn || !item.bValid) {
                    continue;
                }
                Graphic label;
                label.eKind = Graphic::Kind::Text;
                label.pt1 = pAnchor->eKind == Graphic::Kind::Line ? (pAnchor->pt1 + pAnchor->pt2) / 2 : pAnchor->pt1;
                label.strText =
                    QStringLiteral("%1 %2 %3")
                        .arg(item.strLabel.section(QStringLiteral(" · "), 0, 0),
                             QString::number(item.dValue, 'f', item.strUnit == QStringLiteral("mm") ? 4 : 2),
                             item.strUnit);
                label.bOk = item.bPass;
                listGraphics << label;
                break;  // 20261125 ZJH 一个工具只标一项
            }
        }
        // 20261126 ZJH 阵列（拍角）不判好坏：不写 OK / NG
        // 20261126 ZJH 对位的拍同样不写（只出补偿量）
        if (result.bArray || result.bAlign) {
            continue;
        }
        // 20261119 ZJH 每件一个状态标记；20261124 ZJH 一图多件时前面加件号
        Graphic mark;
        mark.eKind = Graphic::Kind::Text;
        // 20261125 ZJH 按相机分段：件的位置是第一段相机的，别的相机图上没意义，统一写左上角
        mark.pt1 = piece.pose && nCameraId <= 0 ? QPointF(piece.pose->dX, piece.pose->dY) : QPointF(20, 30);
        mark.strText = piece.eState == PieceState::Ok ? QStringLiteral("OK") : QStringLiteral("NG");
        if (result.bMulti) {
            mark.strText = QStringLiteral("%1 %2").arg(piece.nIndex).arg(mark.strText);
            // 20261124 ZJH 写在件的左上角外面一点，不压着定位十字和件上的东西
            if (piece.pose && piece.dWidth > 0 && piece.dHeight > 0) {
                mark.pt1 = poseToImage(*piece.pose, QPointF(-piece.dWidth / 2, -piece.dHeight / 2 - 6));
            }
        }
        mark.bOk = piece.eState == PieceState::Ok;
        listGraphics << mark;
        // 20261124 ZJH 一图多件 NG 的件：按件大小、转角画红框
        if (result.bMulti && piece.eState != PieceState::Ok && piece.pose && piece.dWidth > 0 && piece.dHeight > 0) {
            Graphic box;
            box.eKind = Graphic::Kind::Polyline;
            box.bOk = false;
            for (const QPointF& ptCorner :
                 {QPointF(-1, -1), QPointF(1, -1), QPointF(1, 1), QPointF(-1, 1), QPointF(-1, -1)}) {
                box.listPoints << poseToImage(
                    *piece.pose, QPointF(ptCorner.x() * piece.dWidth / 2, ptCorner.y() * piece.dHeight / 2));
            }
            listGraphics << box;
        }
    }
    // 20261124 ZJH 一图多件一件都没找到：写“空盘”
    if (result.bMulti && result.listPieces.isEmpty() && result.nCode == shot_code::s_nNg) {
        Graphic mark;
        mark.eKind = Graphic::Kind::Text;
        mark.pt1 = QPointF(20, 30);
        mark.strText = QStringLiteral("空盘");
        mark.bOk = false;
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
// 20261126 ZJH 读到的文字按件、按工具连起来（bFileOnly：只要勾了写进存图名的）
static QString joinTexts(const ShotResult& result, bool bFileOnly) {
    QStringList listParts;
    for (const PieceResult& piece : result.listPieces) {
        QStringList listPiece;  // 20261126 ZJH 这一件上各工具读到的
        for (const ToolRun& run : piece.listTools) {
            if (!run.result.strText.isEmpty() && (!bFileOnly || run.result.bTextInFileName)) {
                listPiece << run.result.strText;
            }
        }
        // 20261126 ZJH 一图多件：前面加件号，看得出是哪一件的码
        if (!listPiece.isEmpty()) {
            const QString strPiece = listPiece.join(QStringLiteral("; "));
            listParts << (result.bMulti ? QStringLiteral("件%1:%2").arg(piece.nIndex).arg(strPiece) : strPiece);
        }
    }
    return listParts.join(QStringLiteral("; "));
}

QString shotTextOf(const ShotResult& result) {
    return joinTexts(result, false);
}

QString shotFileTextOf(const ShotResult& result) {
    return joinTexts(result, true);
}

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
    QJsonObject objRecord{{"time", dtTime.toString(Qt::ISODateWithMs)},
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
    // 20261126 ZJH 读到的码 / 字：有才写
    const QString strText = shotTextOf(*this);
    if (!strText.isEmpty()) {
        objRecord.insert(QStringLiteral("text"), strText);
    }
    return objRecord;
}

}  // namespace gw
