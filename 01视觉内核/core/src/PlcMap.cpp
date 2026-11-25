// 20261119 ZJH PLC 寄存器对照表实现
#include "gw/core/PlcMap.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdlib>

namespace gw::plc {

// 20261123 ZJH 整数化
qint32 scaledValue(double dValue, int nDecimals) {
    // 20261123 ZJH 不是有限数：发 0（无效项本来就发 0）
    if (!std::isfinite(dValue)) {
        return 0;
    }
    const double dScaled = std::round(dValue * std::pow(10.0, nDecimals));  // 20261123 ZJH 乘倍率后四舍五入
    // 20261123 ZJH 超出 32 位：截到边上
    if (dScaled >= static_cast<double>(INT_MAX)) {
        return INT_MAX;
    }
    if (dScaled <= static_cast<double>(INT_MIN)) {
        return INT_MIN;
    }
    return static_cast<qint32>(dScaled);
}

// 20261125 ZJH 寄存器里的 ASCII 串
QString decodeAsciiWords(const QList<quint16>& listWords, int nFrom, int nCount) {
    QString strText;  // 20261125 ZJH 拼出来的串
    for (int i = nFrom; i < nFrom + nCount && i < listWords.size(); ++i) {
        // 20261125 ZJH 每字两个字节：低字节是前一个字符
        for (const int nByte : {listWords[i] & 0xFF, listWords[i] >> 8}) {
            // 20261125 ZJH 0 字节：串到头了
            if (nByte == 0) {
                return strText.trimmed();
            }
            strText += nByte >= 0x20 && nByte < 0x7F ? QChar(nByte) : QChar(u'?');
        }
    }
    return strText.trimmed();  // 20261125 ZJH 写满了也没有 0：整段都是
}

// 20261125 ZJH 串写成字
QList<quint16> encodeAsciiWords(const QString& strText, int nCount) {
    const QByteArray baText = strText.toLatin1();
    QList<quint16> listWords(nCount, 0);
    for (int i = 0; i < nCount * 2 && i < baText.size(); ++i) {
        const quint16 nByte = static_cast<quint8>(baText[i]);
        listWords[i / 2] |= i % 2 == 0 ? nByte : static_cast<quint16>(nByte << 8);  // 20261125 ZJH 低字节在前
    }
    return listWords;
}

// 20261119 ZJH 某工位的寄存器表
QList<RegisterRow> registerPlan(int nPlcBase, const QList<JudgedItem>& listItems, int nDecimals, bool bCpk) {
    const QString strScale =
        QStringLiteral("×%1").arg(static_cast<qint64>(std::pow(10.0, nDecimals)));  // 20261123 ZJH 倍率文字
    const QString strPlc = QStringLiteral("PLC 写");
    const QString strVision = QStringLiteral("视觉写");
    QList<RegisterRow> listRows{
        {nPlcBase + s_nPlcTrigger, strPlc, QStringLiteral("PLC 触发")},
        {nPlcBase + s_nCommand, strPlc, QStringLiteral("指令码")},
        {nPlcBase + s_nParam1, strPlc, QStringLiteral("参数 1（拍照号 / 品种号，双字）")},
        {nPlcBase + s_nParam2, strPlc,
         QStringLiteral("参数 2（双字；检测时是腔体号，0 = 没有；连拍开始时是这一串几张，0 = 用方案里的）")},
        {nPlcBase + s_nSerial, strPlc,
         QStringLiteral("序列号（+%1 ~ +%2，%3 个字 = %4 个 ASCII 字符，低字节在前，不足补 0；检测前写好）")
             .arg(s_nSerial)
             .arg(s_nSerial + s_nSerialWords - 1)
             .arg(s_nSerialWords)
             .arg(s_nSerialWords * 2)},
        {nPlcBase + s_nStatus, strVision, QStringLiteral("视觉状态（1 运行、2 停止、3 退出）")},
        {nPlcBase + s_nHeartbeat, strVision, QStringLiteral("心跳计数（每秒加 1）")},
        {nPlcBase + s_nVisionTrigger, strVision, QStringLiteral("视觉触发（写完数据后置 1）")},
        {nPlcBase + s_nEchoCommand, strVision, QStringLiteral("回显指令码")},
        {nPlcBase + s_nResultCode, strVision, QStringLiteral("结果码（1 OK、2 NG、0 没有判定、负数出错）")},
        {nPlcBase + s_nReplyData, strVision, QStringLiteral("回复数据（双字：检测回拍照号，查品种回品种号）")},
    };
    int nIndex = 0;  // 20261119 ZJH 第几个启用的项
    for (const JudgedItem& item : listItems) {
        if (!item.bOn) {
            continue;  // 20261119 ZJH 关掉的项不发
        }
        listRows.append({nPlcBase + s_nValues + 2 * nIndex++, strVision,
                         QStringLiteral("%1 %2（双字，低字在前）").arg(item.strLabel, strScale)});
    }
    // 20261119 ZJH 还没有判定项：只说明起始地址
    if (nIndex == 0) {
        listRows.append({nPlcBase + s_nValues, strVision, QStringLiteral("测量值（%1，双字）起始").arg(strScale)});
    }
    // 20261125 ZJH CPK：每项一格（够 30 件才有，不够写 0），最后一格“已就绪”（1 = 每项都有 CPK，0 = 还不够）
    if (bCpk) {
        for (const JudgedItem& item : cpkItemsOf(listItems)) {
            listRows.append({nPlcBase + s_nValues + 2 * nIndex++, strVision,
                             QStringLiteral("CPK：%1 %2（双字；样本不够写 0）").arg(item.strLabel, strScale)});
        }
        listRows.append({nPlcBase + s_nValues + 2 * nIndex++, strVision,
                         QStringLiteral("CPK 已就绪（双字：1 = 每项都算出来了，0 = 还不够 30 件）")});
    }
    return listRows;
}

// 20261125 ZJH 发 CPK 的项
QList<JudgedItem> cpkItemsOf(const QList<JudgedItem>& listItems) {
    QList<JudgedItem> listCpk;
    for (const JudgedItem& item : listItems) {
        if (item.bOn && item.bHasLimits) {
            listCpk.append(item);
        }
    }
    return listCpk;
}

// 20261119 ZJH 基址重叠
bool basesOverlap(int nBaseA, int nBaseB) {
    return std::abs(nBaseA - nBaseB) < s_nWordsPerStation;
}

// 20261124 ZJH 多件结果区基址
int multiAreaBase(const Station& station) {
    return station.nPlcMultiBase >= 0 ? station.nPlcMultiBase : station.nPlcBase + s_nMultiDefaultOffset;
}

// 20261124 ZJH 多件结果区字数
int multiAreaWords(const Station& station) {
    int nMax = 0;  // 20261124 ZJH 多件拍照位里最大的「最多几件」、连拍拍照位最大的张数
    for (const Shot& shot : station.listShots) {
        if (shot.strPieces == QStringLiteral("multi")) {
            nMax = std::max(nMax, shot.multi.nMaxCount);
        }
        if (shot.acquire.strMode == QStringLiteral("burst")) {
            nMax = std::max(nMax, shot.acquire.nCount);
        }
    }
    return nMax > 0 ? s_nMultiPieces + s_nWordsPerPiece * nMax : 0;
}

// 20261124 ZJH 打包多件结果区
QList<quint16> packMultiArea(const ShotResult* pResult, int nWords, int nDecimals) {
    QList<quint16> listWords(std::max(0, nWords), 0);
    // 20261124 ZJH 没检成：全 0（PLC 不会读到上一拍的数）
    if (!pResult || pResult->nCode < 0 || nWords < s_nMultiPieces) {
        return listWords;
    }
    const int nRoom = (nWords - s_nMultiPieces) / s_nWordsPerPiece;  // 20261124 ZJH 放得下几件
    const int nCount = std::min(nRoom, static_cast<int>(pResult->listPieces.size()));
    listWords[s_nMultiCount] = static_cast<quint16>(nCount);
    // 20261124 ZJH 逐件：状态、X、Y、角度
    for (int k = 0; k < nCount; ++k) {
        const PieceResult& piece = pResult->listPieces[k];
        const int nAt = s_nMultiPieces + s_nWordsPerPiece * k;  // 20261124 ZJH 这一件的起始偏移
        listWords[nAt + s_nPieceState] = piece.eState == PieceState::Ok ? 1 : 2;
        // 20261124 ZJH 没有坐标（不该有）：坐标写 0
        if (!piece.poseMm) {
            continue;
        }
        const qint32 nX = scaledValue(piece.poseMm->dX, nDecimals);
        const qint32 nY = scaledValue(piece.poseMm->dY, nDecimals);
        const qint32 nA = scaledValue(piece.poseMm->dAngleDeg, nDecimals);
        listWords[nAt + s_nPieceX] = lowWord(nX);
        listWords[nAt + s_nPieceX + 1] = highWord(nX);
        listWords[nAt + s_nPieceY] = lowWord(nY);
        listWords[nAt + s_nPieceY + 1] = highWord(nY);
        listWords[nAt + s_nPieceAngle] = lowWord(nA);
        listWords[nAt + s_nPieceAngle + 1] = highWord(nA);
    }
    return listWords;
}

// 20261124 ZJH 多件结果区的说明
QList<RegisterRow> multiRegisterRows(const Station& station, int nDecimals) {
    const int nWords = multiAreaWords(station);
    if (nWords == 0) {
        return {};  // 20261124 ZJH 工位里没有一图多件的拍照位
    }
    const int nBase = multiAreaBase(station);
    const int nMax = (nWords - s_nMultiPieces) / s_nWordsPerPiece;  // 20261124 ZJH 最多几件
    const QString strScale = QStringLiteral("×%1").arg(static_cast<qint64>(std::pow(10.0, nDecimals)));
    const QString strVision = QStringLiteral("视觉写");
    const int nFirst = nBase + s_nMultiPieces;  // 20261124 ZJH 第 1 件起始
    QList<RegisterRow> listRows{
        {nBase + s_nMultiCount, strVision, QStringLiteral("一图多件：件数（0 ~ %1）").arg(nMax)},
        {nFirst + s_nPieceState, strVision, QStringLiteral("第 1 件状态（1 OK、2 NG）")},
        {nFirst + s_nPieceX, strVision, QStringLiteral("第 1 件 X（毫米 %1，双字）").arg(strScale)},
        {nFirst + s_nPieceY, strVision, QStringLiteral("第 1 件 Y（毫米 %1，双字）").arg(strScale)},
        {nFirst + s_nPieceAngle, strVision, QStringLiteral("第 1 件角度（度 %1，双字）").arg(strScale)},
    };
    // 20261124 ZJH 不止一件：说怎么算，再列最后一件的起始
    if (nMax > 1) {
        listRows.append({nFirst + s_nWordsPerPiece, strVision,
                         QStringLiteral("第 2 件起每件 %1 个字，排法同第 1 件（第 k 件从 D%2 + %1 ×(k−1) 起）")
                             .arg(s_nWordsPerPiece)
                             .arg(nFirst)});
        listRows.append(
            {nFirst + s_nWordsPerPiece * (nMax - 1), strVision, QStringLiteral("第 %1 件状态（最后一件）").arg(nMax)});
    }
    return listRows;
}

// 20261124 ZJH 连拍一张的 8 个字
QList<quint16> packBurstFrame(const BurstFrame& frame, int nDecimals) {
    QList<quint16> listWords(s_nWordsPerPiece, 0);
    listWords[s_nPieceState] = static_cast<quint16>(static_cast<qint16>(frame.nCode));
    // 20261124 ZJH 前三个启用的判定项
    if (frame.pResult && !frame.pResult->listPieces.isEmpty()) {
        int nAt = s_nPieceX;  // 20261124 ZJH 从第 2 个字起写三个双字
        for (const JudgedItem& item : frame.pResult->listPieces.front().listItems) {
            if (!item.bOn || nAt > s_nPieceAngle) {
                continue;
            }
            const qint32 nValue = item.bValid ? scaledValue(item.dValue, nDecimals) : 0;
            listWords[nAt] = lowWord(nValue);
            listWords[nAt + 1] = highWord(nValue);
            nAt += 2;
        }
    }
    return listWords;
}

// 20261124 ZJH 整串
QList<quint16> packBurstArea(const ShotResult* pSeries, int nWords, int nDecimals) {
    QList<quint16> listWords(std::max(0, nWords), 0);
    if (!pSeries || nWords < s_nMultiPieces) {
        return listWords;
    }
    const int nRoom = (nWords - s_nMultiPieces) / s_nWordsPerPiece;  // 20261124 ZJH 放得下几张
    listWords[s_nMultiCount] = static_cast<quint16>(std::min(nRoom, pSeries->nBurstCount));
    for (const BurstFrame& frame : pSeries->listFrames) {
        if (frame.nNo < 1 || frame.nNo > nRoom) {
            continue;
        }
        const QList<quint16> listOne = packBurstFrame(frame, nDecimals);
        const int nAt = s_nMultiPieces + s_nWordsPerPiece * (frame.nNo - 1);
        for (int i = 0; i < s_nWordsPerPiece; ++i) {
            listWords[nAt + i] = listOne[i];
        }
    }
    return listWords;
}

// 20261124 ZJH 查寄存器区重叠
bool checkPlcAreas(const Project& project, QString& strErr) {
    // 20261124 ZJH 一块区：起始、字数、说明
    struct Area {
        int nFrom = 0;
        int nWords = 0;
        QString strWhat;
    };
    QList<Area> listAreas;
    for (const Station& station : project.listStations) {
        listAreas.append({station.nPlcBase, s_nWordsPerStation,
                          QStringLiteral("%1的寄存器区（%2 起 %3 个字）")
                              .arg(station.strName)
                              .arg(station.nPlcBase)
                              .arg(s_nWordsPerStation)});
        const int nWords = multiAreaWords(station);
        // 20261124 ZJH 有多件拍照位才有多件结果区
        if (nWords > 0) {
            listAreas.append({multiAreaBase(station), nWords,
                              QStringLiteral("%1的多件结果区（%2 起 %3 个字）")
                                  .arg(station.strName)
                                  .arg(multiAreaBase(station))
                                  .arg(nWords)});
        }
    }
    for (qsizetype i = 0; i < listAreas.size(); ++i) {
        for (qsizetype j = i + 1; j < listAreas.size(); ++j) {
            const Area& a = listAreas[i];
            const Area& b = listAreas[j];
            // 20261124 ZJH 两段 [from, from + words) 有交叠
            if (a.nFrom < b.nFrom + b.nWords && b.nFrom < a.nFrom + a.nWords) {
                strErr = QStringLiteral("%1和%2重叠了").arg(a.strWhat, b.strWhat);
                return false;
            }
        }
    }
    return true;
}

}  // namespace gw::plc
