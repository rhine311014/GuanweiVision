// 20261119 ZJH PLC 寄存器对照表实现
#include "gw/core/PlcMap.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>

#include "gw/core/PlcSettings.h"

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

// 20261126 ZJH 整数还原成毫米
double unscaledValue(qint32 nValue, int nDecimals) {
    return static_cast<double>(nValue) / std::pow(10.0, nDecimals);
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
QList<RegisterRow> registerPlan(int nPlcBase, const QList<JudgedItem>& listItems, int nDecimals, bool bCpk,
                                const PlcHandshake& hs, const QList<PlcValueRow>* pRows) {
    const QString strScale =
        QStringLiteral("×%1").arg(static_cast<qint64>(std::pow(10.0, nDecimals)));  // 20261123 ZJH 倍率文字
    const QString strPlc = QStringLiteral("PLC 写");
    const QString strVision = QStringLiteral("视觉写");
    const QString strOrder = hs.bHighWordFirst ? QStringLiteral("高字在前") : QStringLiteral("低字在前");
    // 20261125 ZJH 握手区各项：地址按这个工位的布局，说明里写清占几个字
    QList<RegisterRow> listRows;
    for (const HandshakeField& field : handshakeFields(hs)) {
        QString strMeaning = field.strName;
        if (field.strKey == QStringLiteral("param1")) {
            strMeaning = QStringLiteral("参数 1（拍照号 / 品种号，双字，%1）").arg(strOrder);
        } else if (field.strKey == QStringLiteral("param2")) {
            strMeaning = QStringLiteral(
                             "参数 2（双字，%1；检测时是腔体号 1 ~ 999，0 = 没有，别的数回 "
                             "−2；连拍开始时是这一串几张，0 = 用方案里的）")
                             .arg(strOrder);
        } else if (field.strKey == QStringLiteral("serial")) {
            strMeaning = QStringLiteral("序列号（%1 个字 = %2 个 ASCII 字符，低字节在前，不足补 0；检测前写好）")
                             .arg(field.nWords)
                             .arg(field.nWords * 2);
        } else if (field.strKey == QStringLiteral("status")) {
            strMeaning = QStringLiteral("视觉状态（1 运行、2 停止、3 退出）");
        } else if (field.strKey == QStringLiteral("heartbeat")) {
            strMeaning = QStringLiteral("心跳计数（每秒加 1）");
        } else if (field.strKey == QStringLiteral("visionTrigger")) {
            strMeaning = QStringLiteral("视觉触发（写完数据后置 1）");
        } else if (field.strKey == QStringLiteral("result")) {
            strMeaning = QStringLiteral("结果码（1 OK、2 NG、0 没有判定、负数出错）");
        } else if (field.strKey == QStringLiteral("replyData")) {
            strMeaning = QStringLiteral("回复数据（双字，%1：检测回拍照号，查品种回品种号）").arg(strOrder);
            // 20261126 ZJH 设了当前轴位的工位（蓝膜）：回复数据最多连着 4 个双字，会盖到测量值区（两条指令不会同时回）
            if (hs.nAxis >= 0) {
                strMeaning =
                    QStringLiteral(
                        "回复数据（双字，%1：检测回拍照号，查品种回品种号；标定“请走到”、拍角回 X、Y 两个双字 %2；"
                        "取下一颗回晶粒号、X、Y、剩几颗四个双字，占到 +%3，和测量值区共用）")
                        .arg(strOrder, strScale)
                        .arg(hs.nReplyData + 2 * s_nArrayReplyDwords - 1);
            }
        } else if (field.strKey == QStringLiteral("axis")) {
            strMeaning = QStringLiteral("当前轴位 X、Y（两个双字，毫米 %1，%2；标定、拍角、对位前写好）")
                             .arg(strScale, strOrder);
        } else if (field.strKey == QStringLiteral("axisTheta")) {
            strMeaning = QStringLiteral("当前角度 θ（双字，度 %1，%2；对位标定、对位前写好）").arg(strScale, strOrder);
        }
        // 20261126 ZJH 设了当前角度的工位（对位）：回复数据同样最多连着 4 个双字
        if (field.strKey == QStringLiteral("replyData") && hs.nAxisTheta >= 0) {
            strMeaning +=
                QStringLiteral("；对位标定“请走到”回 X、Y、θ 三个双字，对位回 ΔX、ΔY、Δθ、到位四个双字 %1，占到 +%2")
                    .arg(strScale)
                    .arg(hs.nReplyData + 2 * s_nAlignReplyDwords - 1);
        }
        if (field.strKey == QStringLiteral("param2") && hs.nAxisTheta >= 0) {
            strMeaning += QStringLiteral(
                "；对位标定开始时是第几台相机（0 或 1 = 第一台）；相机移动的对位拍照位发对位时是第几个位置（1 起）");
        }
        // 20261126 ZJH 设了当前轴位的工位：参数 2 在阵列拍照位上是角号 / 晶粒号
        if (field.strKey == QStringLiteral("param2") && hs.nAxis >= 0) {
            strMeaning += QStringLiteral("；阵列拍照位：拍角时是角号 1 ~ 4，取失败时是晶粒号");
        }
        // 20261125 ZJH 测量值起始那一项在下面按项列
        if (field.strKey == QStringLiteral("values")) {
            continue;
        }
        listRows.append({nPlcBase + field.nOffset, field.bPlcWrites ? strPlc : strVision, strMeaning, field.strKey});
    }
    // 20261125 ZJH 结果区逐行定：按行列（项名从判定项里找，找不到说工具没了）
    if (pRows) {
        for (const PlcValueRow& row : *pRows) {
            const QString strKey = row.strSource.section(QLatin1Char(':'), 1);  // 20261125 ZJH "工具id.项"
            QString strLabel = strKey;
            for (const JudgedItem& item : listItems) {
                if (QStringLiteral("%1.%2").arg(item.nToolId).arg(item.strKey) == strKey) {
                    strLabel = item.strLabel;
                }
            }
            QString strWhat;
            if (row.strSource.startsWith(QStringLiteral("item:"))) {
                strWhat = strLabel;
            } else if (row.strSource.startsWith(QStringLiteral("cpk:"))) {
                strWhat = QStringLiteral("CPK：%1").arg(strLabel);
            } else if (row.strSource.startsWith(QStringLiteral("code:"))) {
                // 20261126 ZJH 码内容：工具名从它的判定项里取（“读码 · 读到个数”取前半）
                QString strTool = QStringLiteral("工具 %1").arg(strKey);
                for (const JudgedItem& item : listItems) {
                    if (QString::number(item.nToolId) == strKey) {
                        strTool = item.strLabel.section(QStringLiteral(" · "), 0, 0);
                    }
                }
                strWhat = QStringLiteral("码内容：%1").arg(strTool);
            } else if (row.strSource == QStringLiteral("cpkReady")) {
                strWhat = QStringLiteral("CPK 已就绪（1 = 每项都算出来了）");
            } else {
                strWhat = QStringLiteral("腔体号");
            }
            listRows.append(
                {nPlcBase + row.nOffset, strVision,
                 QStringLiteral("%1（%2）").arg(strWhat, rowFormatText(row, nDecimals, hs.bHighWordFirst))});
        }
        return listRows;
    }
    int nIndex = 0;  // 20261119 ZJH 第几个启用的项
    for (const JudgedItem& item : listItems) {
        if (!item.bOn) {
            continue;  // 20261119 ZJH 关掉的项不发
        }
        listRows.append({nPlcBase + hs.nValues + 2 * nIndex++, strVision,
                         QStringLiteral("%1 %2（双字，%3）").arg(item.strLabel, strScale, strOrder),
                         nIndex == 1 ? QStringLiteral("values") : QString()});
    }
    // 20261119 ZJH 还没有判定项：只说明起始地址
    if (nIndex == 0) {
        listRows.append({nPlcBase + hs.nValues, strVision, QStringLiteral("测量值（%1，双字）起始").arg(strScale),
                         QStringLiteral("values")});
    }
    // 20261125 ZJH CPK：每项一格（够 30 件才有，不够写 0），最后一格“已就绪”（1 = 每项都有 CPK，0 = 还不够）
    if (bCpk) {
        for (const JudgedItem& item : cpkItemsOf(listItems)) {
            listRows.append({nPlcBase + hs.nValues + 2 * nIndex++, strVision,
                             QStringLiteral("CPK：%1 %2（双字；样本不够写 0）").arg(item.strLabel, strScale)});
        }
        listRows.append({nPlcBase + hs.nValues + 2 * nIndex++, strVision,
                         QStringLiteral("CPK 已就绪（双字：1 = 每项都算出来了，0 = 还不够 30 件）")});
    }
    return listRows;
}

// 20261125 ZJH 回显和结果码连写
bool echoWrittenWithResult(const PlcHandshake& hs) {
    return hs.nResult == hs.nEcho + 2 && hs.nStatus != hs.nEcho + 1 && hs.nHeartbeat != hs.nEcho + 1 &&
           hs.nVisionTrigger != hs.nEcho + 1;
}

// 20261125 ZJH 一行用的小数位：自己定了按自己的；按 PLC 设置时浮点不乘（PLC 读浮点一般要原值，评审发现）
static int rowDecimals(const PlcValueRow& row, int nDefaultDecimals) {
    if (row.strSource == QStringLiteral("cpkReady") || row.strSource == QStringLiteral("cavity")) {
        return 0;  // 20261125 ZJH 已就绪、腔体号不乘
    }
    if (row.nDecimals >= 0) {
        return row.nDecimals;
    }
    return row.strType == QStringLiteral("float") ? 0 : nDefaultDecimals;
}

// 20261125 ZJH 一行几个字
int rowWords(const PlcValueRow& row) {
    // 20261126 ZJH 文字按设的字数
    if (row.strType == QStringLiteral("ascii")) {
        return row.nWords;
    }
    return row.strType == QStringLiteral("word") ? 1 : 2;
}

// 20261125 ZJH 一行的写法说明
QString rowFormatText(const PlcValueRow& row, int nDefaultDecimals, bool bStationHighFirst) {
    // 20261126 ZJH 文字：和序列号一样的写法
    if (row.strType == QStringLiteral("ascii")) {
        return QStringLiteral("ASCII %1 个字 = %2 个字符，低字节在前，不足补 0").arg(row.nWords).arg(row.nWords * 2);
    }
    const int nDec = rowDecimals(row, nDefaultDecimals);  // 20261125 ZJH 用的小数位
    const QString strType = row.strType == QStringLiteral("word")    ? QStringLiteral("单字")
                            : row.strType == QStringLiteral("float") ? QStringLiteral("浮点")
                                                                     : QStringLiteral("双字");
    QStringList listParts{strType};
    if (nDec > 0) {
        listParts << QStringLiteral("×%1").arg(static_cast<qint64>(std::pow(10.0, nDec)));
    }
    if (row.strType != QStringLiteral("float")) {
        listParts << (row.bSigned ? QStringLiteral("有符号") : QStringLiteral("无符号"));
    }
    if (rowWords(row) == 2) {
        const bool bHigh = row.strOrder.isEmpty() ? bStationHighFirst : row.strOrder == QStringLiteral("high");
        listParts << (bHigh ? QStringLiteral("高字在前") : QStringLiteral("低字在前"));
    }
    return listParts.join(QLatin1Char(' '));
}

// 20261125 ZJH 一行的基本检查
bool checkRow(const PlcValueRow& row, QString& strErr) {
    // 20261126 ZJH 码内容：code: 后面是工具 id，类型只能是文字，字数 1 ~ 32；文字类型也只给码内容
    if (row.strSource.startsWith(QStringLiteral("code:")) || row.strType == QStringLiteral("ascii")) {
        bool bIdOk = false;
        const int nToolId = row.strSource.section(QLatin1Char(':'), 1).toInt(&bIdOk);
        if (!row.strSource.startsWith(QStringLiteral("code:")) || !bIdOk || nToolId <= 0) {
            strErr = row.strType == QStringLiteral("ascii") && !row.strSource.startsWith(QStringLiteral("code:"))
                         ? QStringLiteral("ASCII 只能写码内容，%1 不是码内容").arg(row.strSource)
                         : QStringLiteral("数据项 %1 不认识").arg(row.strSource);
            return false;
        }
        if (row.strType != QStringLiteral("ascii")) {
            strErr = QStringLiteral("码内容的类型要选 ASCII");
            return false;
        }
        if (row.nWords < 1 || row.nWords > 32) {
            strErr = QStringLiteral("码内容的字数要是 1 ~ 32（现在是 %1）").arg(row.nWords);
            return false;
        }
        if (row.nOffset < 0 || row.nOffset + row.nWords > 10000) {
            strErr = QStringLiteral("地址要在工位基址往后 0 ~ 9999 个字以内");
            return false;
        }
        return true;  // 20261126 ZJH 码内容这一行对
    }
    // 20261125 ZJH 数据项：item:/cpk: 后面要是“工具id.项”，或者 cpkReady、cavity
    const bool bKeyed =
        row.strSource.startsWith(QStringLiteral("item:")) || row.strSource.startsWith(QStringLiteral("cpk:"));
    const QString strKey = row.strSource.section(QLatin1Char(':'), 1);
    bool bIdOk = false;
    const int nToolId = strKey.section(QLatin1Char('.'), 0, 0).toInt(&bIdOk);
    if (!(bKeyed && bIdOk && nToolId > 0 && !strKey.section(QLatin1Char('.'), 1).isEmpty()) &&
        row.strSource != QStringLiteral("cpkReady") && row.strSource != QStringLiteral("cavity")) {
        strErr = QStringLiteral("数据项 %1 不认识").arg(row.strSource);
        return false;
    }
    if (!QStringList{QStringLiteral("word"), QStringLiteral("dword"), QStringLiteral("float")}.contains(row.strType)) {
        strErr = QStringLiteral("类型 %1 不认识（只认单字、双字、浮点）").arg(row.strType);
        return false;
    }
    if (row.nDecimals < -1 || row.nDecimals > 6) {
        strErr = QStringLiteral("倍率要是 ×1 ~ ×1000000（小数位 0 ~ 6）");
        return false;
    }
    if (row.nOffset < 0 || row.nOffset + rowWords(row) > 10000) {
        strErr = QStringLiteral("地址要在工位基址往后 0 ~ 9999 个字以内");
        return false;
    }
    if (!row.strOrder.isEmpty() && row.strOrder != QStringLiteral("low") && row.strOrder != QStringLiteral("high")) {
        strErr = QStringLiteral("字序 %1 不认识").arg(row.strOrder);
        return false;
    }
    return true;
}

// 20261125 ZJH 结果区表的冲突
QStringList rowConflicts(const QList<PlcValueRow>& listRows, const PlcHandshake& hs) {
    QStringList listWhy(listRows.size());
    for (qsizetype i = 0; i < listRows.size(); ++i) {
        const int nFrom = listRows[i].nOffset;
        const int nEnd = nFrom + rowWords(listRows[i]);
        QStringList listHit;  // 20261125 ZJH 撞上了谁
        for (qsizetype k = 0; k < listRows.size(); ++k) {
            if (k != i && nFrom < listRows[k].nOffset + rowWords(listRows[k]) && listRows[k].nOffset < nEnd) {
                listHit << QStringLiteral("第 %1 行").arg(k + 1);
            }
        }
        for (const HandshakeField& field : handshakeFields(hs)) {
            // 20261125 ZJH 逐行定时“测量值起始”那块不用了，不算
            if (field.strKey != QStringLiteral("values") && nFrom < field.nOffset + field.nWords &&
                field.nOffset < nEnd) {
                listHit << QStringLiteral("「%1」").arg(field.strName);
            }
        }
        // 20261125 ZJH 回显和结果码连写时中间那格会写成 0（评审发现）
        if (echoWrittenWithResult(hs) && nFrom <= hs.nEcho + 1 && hs.nEcho + 1 < nEnd) {
            listHit << QStringLiteral("「回显后面那一格（回显、结果码一起写时清 0）」");
        }
        if (!listHit.isEmpty()) {
            listWhy[i] = QStringLiteral("和%1重叠").arg(listHit.join(QStringLiteral("、")));
        }
    }
    return listWhy;
}

// 20261125 ZJH 缺省的逐行表
QList<PlcValueRow> defaultRows(const QList<JudgedItem>& listItems, const PlcHandshake& hs, bool bCpk) {
    QList<PlcValueRow> listRows;
    int nAt = hs.nValues;  // 20261125 ZJH 从测量值起始排
    for (const JudgedItem& item : listItems) {
        if (item.bOn) {
            listRows.append({QStringLiteral("item:%1.%2").arg(item.nToolId).arg(item.strKey), nAt});
            nAt += 2;
        }
    }
    if (bCpk) {
        for (const JudgedItem& item : cpkItemsOf(listItems)) {
            listRows.append({QStringLiteral("cpk:%1.%2").arg(item.nToolId).arg(item.strKey), nAt});
            nAt += 2;
        }
        listRows.append({QStringLiteral("cpkReady"), nAt});
    }
    return listRows;
}

// 20261125 ZJH 逐行表打包成块
QList<std::pair<int, QList<quint16>>> packRows(const QList<PlcValueRow>& listRows, int nDefaultDecimals,
                                               bool bStationHighFirst,
                                               const std::function<std::optional<double>(const QString&)>& fnValue,
                                               const std::function<QString(const QString&)>& fnText) {
    // 20261125 ZJH 先每行算好（偏移、字），再按偏移排、挨着的并成一块
    QList<std::pair<int, QList<quint16>>> listOne;
    for (const PlcValueRow& row : listRows) {
        // 20261126 ZJH 码内容：ASCII 按字数写（没有写 0）
        if (row.strType == QStringLiteral("ascii")) {
            listOne.append({row.nOffset, encodeAsciiWords(fnText ? fnText(row.strSource) : QString(), row.nWords)});
            continue;
        }
        const std::optional<double> optValue = fnValue(row.strSource);
        const int nDec = rowDecimals(row, nDefaultDecimals);
        const double dScaled =
            optValue && std::isfinite(*optValue) ? *optValue * std::pow(10.0, nDec) : 0.0;  // 20261125 ZJH 没有写 0
        const bool bHigh = row.strOrder.isEmpty() ? bStationHighFirst : row.strOrder == QStringLiteral("high");
        QList<quint16> listWords;
        if (row.strType == QStringLiteral("word")) {
            // 20261125 ZJH 单字：四舍五入后截到边上
            const double dRound = std::round(dScaled);
            listWords << (row.bSigned ? static_cast<quint16>(static_cast<qint16>(std::clamp(dRound, -32768.0, 32767.0)))
                                      : static_cast<quint16>(std::clamp(dRound, 0.0, 65535.0)));
        } else if (row.strType == QStringLiteral("float")) {
            // 20261125 ZJH 浮点：IEEE 754 单精度的 32 位按字序拆
            const float fValue = static_cast<float>(dScaled);
            quint32 nBits = 0;
            std::memcpy(&nBits, &fValue, sizeof(nBits));
            listWords = splitDword(static_cast<qint32>(nBits), bHigh);
        } else {
            // 20261125 ZJH 双字：有符号截到 32 位有符号的边，无符号截到 0 ~ 4294967295
            const double dRound = std::round(dScaled);
            const quint32 nBits =
                row.bSigned
                    ? static_cast<quint32>(static_cast<qint32>(std::clamp(dRound, double(INT_MIN), double(INT_MAX))))
                    : static_cast<quint32>(std::clamp(dRound, 0.0, 4294967295.0));
            listWords = splitDword(static_cast<qint32>(nBits), bHigh);
        }
        listOne.append({row.nOffset, listWords});
    }
    std::sort(listOne.begin(), listOne.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    QList<std::pair<int, QList<quint16>>> listBlocks;
    for (const auto& [nOffset, listWords] : listOne) {
        // 20261125 ZJH 接着上一块：并进去
        if (!listBlocks.isEmpty() && listBlocks.last().first + listBlocks.last().second.size() == nOffset) {
            listBlocks.last().second.append(listWords);
        } else {
            listBlocks.append({nOffset, listWords});
        }
    }
    return listBlocks;
}

// 20261125 ZJH 握手区各项
QList<HandshakeField> handshakeFields(const PlcHandshake& hs) {
    QList<HandshakeField> listFields{
        {QStringLiteral("trigger"), QStringLiteral("PLC 触发"), hs.nTrigger, 1, true},
        {QStringLiteral("command"), QStringLiteral("指令码"), hs.nCommand, 1, true},
        {QStringLiteral("param1"), QStringLiteral("参数 1"), hs.nParam1, 2, true},
        {QStringLiteral("param2"), QStringLiteral("参数 2"), hs.nParam2, 2, true},
        {QStringLiteral("serial"), QStringLiteral("序列号"), hs.nSerial, hs.nSerialWords, true},
        {QStringLiteral("status"), QStringLiteral("视觉状态"), hs.nStatus, 1, false},
        {QStringLiteral("heartbeat"), QStringLiteral("心跳计数"), hs.nHeartbeat, 1, false},
        {QStringLiteral("visionTrigger"), QStringLiteral("视觉触发"), hs.nVisionTrigger, 1, false},
        {QStringLiteral("echo"), QStringLiteral("回显指令码"), hs.nEcho, 1, false},
        {QStringLiteral("result"), QStringLiteral("结果码"), hs.nResult, 1, false},
        {QStringLiteral("replyData"), QStringLiteral("回复数据"), hs.nReplyData, 2, false},
        {QStringLiteral("values"), QStringLiteral("测量值"), hs.nValues, 2 * s_nMaxValues, false},
    };
    // 20261126 ZJH 当前轴位：这个工位用了才有这一项（放在最后，前面各项的下标不变）
    if (hs.nAxis >= 0) {
        listFields.append({QStringLiteral("axis"), QStringLiteral("当前轴位"), hs.nAxis, s_nAxisWords, true});
    }
    // 20261126 ZJH 当前角度：有对位拍照位的工位才有（同样放在最后）
    if (hs.nAxisTheta >= 0) {
        listFields.append(
            {QStringLiteral("axisTheta"), QStringLiteral("当前角度"), hs.nAxisTheta, s_nAxisThetaWords, true});
    }
    return listFields;
}

// 20261125 ZJH 按键改偏移
bool setHandshakeOffset(PlcHandshake& hs, const QString& strKey, int nOffset) {
    // 20261125 ZJH 键 -> 成员
    const std::map<QString, int PlcHandshake::*> mapMembers{
        {QStringLiteral("trigger"), &PlcHandshake::nTrigger},
        {QStringLiteral("command"), &PlcHandshake::nCommand},
        {QStringLiteral("param1"), &PlcHandshake::nParam1},
        {QStringLiteral("param2"), &PlcHandshake::nParam2},
        {QStringLiteral("serial"), &PlcHandshake::nSerial},
        {QStringLiteral("status"), &PlcHandshake::nStatus},
        {QStringLiteral("heartbeat"), &PlcHandshake::nHeartbeat},
        {QStringLiteral("visionTrigger"), &PlcHandshake::nVisionTrigger},
        {QStringLiteral("echo"), &PlcHandshake::nEcho},
        {QStringLiteral("result"), &PlcHandshake::nResult},
        {QStringLiteral("replyData"), &PlcHandshake::nReplyData},
        {QStringLiteral("values"), &PlcHandshake::nValues},
        {QStringLiteral("axis"), &PlcHandshake::nAxis},            // 20261126 ZJH 当前轴位
        {QStringLiteral("axisTheta"), &PlcHandshake::nAxisTheta},  // 20261126 ZJH 当前角度（对位）
    };
    const auto it = mapMembers.find(strKey);
    // 20261125 ZJH 不认识的键
    if (it == mapMembers.end()) {
        return false;
    }
    hs.*(it->second) = nOffset;
    return true;
}

// 20261125 ZJH 检查一套握手区
bool checkHandshake(const PlcHandshake& hs, QString& strErr) {
    // 20261125 ZJH 序列号几个字
    if (hs.nSerialWords < 1 || hs.nSerialWords > 32) {
        strErr = QStringLiteral("序列号要占 1 ~ 32 个字（现在 %1）").arg(hs.nSerialWords);
        return false;
    }
    const QList<HandshakeField> listFields = handshakeFields(hs);
    for (qsizetype i = 0; i < listFields.size(); ++i) {
        const HandshakeField& a = listFields[i];
        // 20261125 ZJH 偏移超范围
        if (a.nOffset < 0 || a.nOffset + a.nWords > 10000) {
            strErr = QStringLiteral("「%1」的位置 +%2 不对：要在工位基址往后 0 ~ 9999 个字以内")
                         .arg(a.strName)
                         .arg(a.nOffset);
            return false;
        }
        for (qsizetype k = 0; k < i; ++k) {
            const HandshakeField& b = listFields[k];
            // 20261125 ZJH 两项占的字有交叠：写一项会把另一项盖掉
            if (a.nOffset < b.nOffset + b.nWords && b.nOffset < a.nOffset + a.nWords) {
                strErr = QStringLiteral("「%1」（+%2 起 %3 个字）和「%4」（+%5 起 %6 个字）重叠了")
                             .arg(a.strName)
                             .arg(a.nOffset)
                             .arg(a.nWords)
                             .arg(b.strName)
                             .arg(b.nOffset)
                             .arg(b.nWords);
                return false;
            }
        }
    }
    // 20261125 ZJH PLC 写的几项要能一次读完
    const auto [nFrom, nWords] = plcReadSpan(hs);
    if (nWords > 64) {
        strErr = QStringLiteral(
                     "PLC 写的几项（触发、指令码、参数、序列号、当前轴位、当前角度）从 +%1 到 +%2 隔了 %3 个字，"
                     "要放在 64 个字以内（每次轮询一次读完）")
                     .arg(nFrom)
                     .arg(nFrom + nWords - 1)
                     .arg(nWords);
        return false;
    }
    return true;
}

// 20261126 ZJH 有阵列拍照位的工位再查两样
bool checkArrayHandshake(const PlcHandshake& hs, QString& strErr) {
    // 20261126 ZJH 当前轴位没设地址：标定、拍角读不到轴位
    if (hs.nAxis < 0) {
        strErr = QStringLiteral("「当前轴位」还没设地址（阵列拍照位的标定、拍角要读它）：在寄存器表里给它填一个地址");
        return false;
    }
    const int nFrom = hs.nReplyData;                   // 20261126 ZJH 回复数据起始
    const int nEnd = nFrom + 2 * s_nArrayReplyDwords;  // 20261126 ZJH 取下一颗写到哪（不含）
    for (const HandshakeField& field : handshakeFields(hs)) {
        // 20261126 ZJH 自己、测量值区不算（检测和取下一颗不会同时回，允许共用）
        if (field.strKey == QStringLiteral("replyData") || field.strKey == QStringLiteral("values")) {
            continue;
        }
        if (nFrom < field.nOffset + field.nWords && field.nOffset < nEnd) {
            strErr = QStringLiteral(
                         "「回复数据」在阵列拍照位上要连着占 %1 个字（+%2 ~ +%3：晶粒号、X、Y、剩几颗），"
                         "和「%4」（+%5 起 %6 个字）重叠了")
                         .arg(2 * s_nArrayReplyDwords)
                         .arg(nFrom)
                         .arg(nEnd - 1)
                         .arg(field.strName)
                         .arg(field.nOffset)
                         .arg(field.nWords);
            return false;
        }
    }
    return true;
}

// 20261126 ZJH 配上当前轴位的缺省地址
bool placeAxisDefault(PlcHandshake& hs) {
    // 20261126 ZJH 已经设过
    if (hs.nAxis >= 0) {
        return false;
    }
    // 20261126 ZJH 从缺省的 +18 起往后试，放得下（不和别的项重叠、PLC 写区仍在 64 个字内）就用
    for (int nOffset = s_nAxis; nOffset < s_nAxis + 64; ++nOffset) {
        PlcHandshake hsTry = hs;
        hsTry.nAxis = nOffset;
        QString strIgnored;
        if (checkHandshake(hsTry, strIgnored)) {
            hs = hsTry;
            return true;
        }
    }
    return false;  // 20261126 ZJH 找不到位置：让人自己在寄存器表里填
}

// 20261126 ZJH 有对位拍照位的工位再查三样
bool checkAlignHandshake(const PlcHandshake& hs, QString& strErr) {
    // 20261126 ZJH 当前轴位、当前角度没设地址：对位标定、对位读不到平台在哪
    if (hs.nAxis < 0) {
        strErr = QStringLiteral("「当前轴位」还没设地址（对位标定、对位要读它）：在寄存器表里给它填一个地址");
        return false;
    }
    if (hs.nAxisTheta < 0) {
        strErr = QStringLiteral("「当前角度」还没设地址（对位标定要读它）：在寄存器表里给它填一个地址");
        return false;
    }
    const int nFrom = hs.nReplyData;                   // 20261126 ZJH 回复数据起始
    const int nEnd = nFrom + 2 * s_nAlignReplyDwords;  // 20261126 ZJH 对位写到哪（不含）
    for (const HandshakeField& field : handshakeFields(hs)) {
        // 20261126 ZJH 自己、测量值区不算（检测和对位不会同时回，允许共用）
        if (field.strKey == QStringLiteral("replyData") || field.strKey == QStringLiteral("values")) {
            continue;
        }
        if (nFrom < field.nOffset + field.nWords && field.nOffset < nEnd) {
            strErr = QStringLiteral(
                         "「回复数据」在对位拍照位上要连着占 %1 个字（+%2 ~ +%3：ΔX、ΔY、Δθ、到位），"
                         "和「%4」（+%5 起 %6 个字）重叠了")
                         .arg(2 * s_nAlignReplyDwords)
                         .arg(nFrom)
                         .arg(nEnd - 1)
                         .arg(field.strName)
                         .arg(field.nOffset)
                         .arg(field.nWords);
            return false;
        }
    }
    return true;
}

// 20261126 ZJH 配上当前角度的缺省地址
bool placeAxisThetaDefault(PlcHandshake& hs) {
    // 20261126 ZJH 已经设过
    if (hs.nAxisTheta >= 0) {
        return false;
    }
    // 20261126 ZJH 从缺省的 +22 起往后试，放得下（不和别的项重叠、PLC 写区仍在 64 个字内）就用
    for (int nOffset = s_nAxisTheta; nOffset < s_nAxisTheta + 64; ++nOffset) {
        PlcHandshake hsTry = hs;
        hsTry.nAxisTheta = nOffset;
        QString strIgnored;
        if (checkHandshake(hsTry, strIgnored)) {
            hs = hsTry;
            return true;
        }
    }
    return false;  // 20261126 ZJH 找不到位置：让人自己在寄存器表里填
}

// 20261126 ZJH 对位的三条指令
bool isAlignCommand(int nCode) {
    return nCode == s_nCmdAlignCalibStart || nCode == s_nCmdAlignCalibStep || nCode == s_nCmdAlign;
}

// 20261127 ZJH 一起拍：按位选的拍照号
QList<int> groupShotNos(int nMask) {
    // 20261127 ZJH 一个都没选、负数、选到了第 16 位以上：不认识
    if (nMask <= 0 || nMask >= (1 << s_nGroupMaxShots)) {
        return {};
    }
    QList<int> listShotNos;
    for (int nBit = 0; nBit < s_nGroupMaxShots; ++nBit) {
        if (nMask & (1 << nBit)) {
            listShotNos.append(nBit + 1);  // 20261127 ZJH 第 1 位是拍照号 1（编号从 1 起）
        }
    }
    return listShotNos;  // 20261127 ZJH 从小到大
}

// 20261127 ZJH 一起拍：结果码合起来
int mergedGroupCode(const QList<int>& listCodes) {
    // 20261127 ZJH 一个结果都没有
    if (listCodes.isEmpty()) {
        return shot_code::s_nBadParam;
    }
    int nFirstFailed = 0;  // 20261127 ZJH 按拍照号排最前的失败码（0 = 没有）
    bool bNg = false, bNone = false;
    for (int nCode : listCodes) {
        // 20261127 ZJH 评审改：取图失败（−3）、检测超时（−4）视觉这边会停线，PLC 得先知道，排在别的失败码前面
        if (nCode == shot_code::s_nGrabFailed || nCode == shot_code::s_nTimeout) {
            return nCode;
        }
        if (nCode < 0 && nFirstFailed == 0) {
            nFirstFailed = nCode;
        }
        bNg = bNg || nCode == shot_code::s_nNg;
        bNone = bNone || nCode == shot_code::s_nNone;
    }
    // 20261127 ZJH 没检成的：失败不能报成成功
    if (nFirstFailed != 0) {
        return nFirstFailed;
    }
    return bNg ? shot_code::s_nNg : (bNone ? shot_code::s_nNone : shot_code::s_nOk);
}

// 20261125 ZJH PLC 写的那几项的范围
std::pair<int, int> plcReadSpan(const PlcHandshake& hs) {
    int nFrom = INT_MAX;  // 20261125 ZJH 最前一项的起始
    int nEnd = 0;         // 20261125 ZJH 最后一项的末尾（不含）
    for (const HandshakeField& field : handshakeFields(hs)) {
        if (field.bPlcWrites) {
            nFrom = std::min(nFrom, field.nOffset);
            nEnd = std::max(nEnd, field.nOffset + field.nWords);
        }
    }
    return {nFrom, nEnd - nFrom};
}

// 20261125 ZJH 工位寄存器区多大
int stationAreaWords(const PlcHandshake& hs) {
    int nEnd = s_nWordsPerStation;  // 20261125 ZJH 至少原来那么大
    for (const HandshakeField& field : handshakeFields(hs)) {
        nEnd = std::max(nEnd, field.nOffset + field.nWords);
    }
    return nEnd;
}

// 20261125 ZJH 工位寄存器区多大（算上逐行定的行；一图多件的拍照位不用逐行定，不算）
int stationAreaWords(const Station& station) {
    int nEnd = stationAreaWords(station.plcHandshake);
    for (const Shot& shot : station.listShots) {
        const bool bUsed = shot.bPlcRowsCustom && shot.strPieces != QStringLiteral("multi");
        for (const PlcValueRow& row : bUsed ? shot.listPlcRows : QList<PlcValueRow>()) {
            nEnd = std::max(nEnd, row.nOffset + rowWords(row));
        }
    }
    return nEnd;
}

// 20261125 ZJH 双字拆两个字
QList<quint16> splitDword(qint32 nValue, bool bHighFirst) {
    return bHighFirst ? QList<quint16>{highWord(nValue), lowWord(nValue)}
                      : QList<quint16>{lowWord(nValue), highWord(nValue)};
}

// 20261125 ZJH 两个字拼回双字
qint32 joinDword(quint16 nFirst, quint16 nSecond, bool bHighFirst) {
    return bHighFirst ? joinWords(nSecond, nFirst) : joinWords(nFirst, nSecond);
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
QList<quint16> packMultiArea(const ShotResult* pResult, int nWords, int nDecimals, bool bHighFirst) {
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
        // 20261125 ZJH 双字按工位的字序
        for (const auto& [nOff, nValue] :
             {std::pair{s_nPieceX, nX}, std::pair{s_nPieceY, nY}, std::pair{s_nPieceAngle, nA}}) {
            const QList<quint16> listPair = splitDword(nValue, bHighFirst);
            listWords[nAt + nOff] = listPair[0];
            listWords[nAt + nOff + 1] = listPair[1];
        }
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
QList<quint16> packBurstFrame(const BurstFrame& frame, int nDecimals, bool bHighFirst) {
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
            const QList<quint16> listPair = splitDword(nValue, bHighFirst);  // 20261125 ZJH 按工位的字序
            listWords[nAt] = listPair[0];
            listWords[nAt + 1] = listPair[1];
            nAt += 2;
        }
    }
    return listWords;
}

// 20261124 ZJH 整串
QList<quint16> packBurstArea(const ShotResult* pSeries, int nWords, int nDecimals, bool bHighFirst) {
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
        const QList<quint16> listOne = packBurstFrame(frame, nDecimals, bHighFirst);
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
        int nStationId = 0;  // 20261125 ZJH 哪个工位的
        bool bRow = false;   // 20261125 ZJH 逐行定的一行
        bool bMain = false;  // 20261125 ZJH 工位寄存器区（握手区）
    };
    QList<Area> listAreas;
    for (const Station& station : project.listStations) {
        const int nArea = stationAreaWords(station.plcHandshake);  // 20261125 ZJH 握手区挪远了区就更大
        listAreas.append(
            {station.nPlcBase, nArea,
             QStringLiteral("%1的寄存器区（%2 起 %3 个字）").arg(station.strName).arg(station.nPlcBase).arg(nArea),
             station.nId, false, true});
        // 20261125 ZJH 逐行定的行各算一块，撞了说是哪个拍照位第几行（评审发现：原来连成一大块，报错不点名）
        for (const Shot& shot : station.listShots) {
            if (!shot.bPlcRowsCustom || shot.strPieces == QStringLiteral("multi")) {
                continue;
            }
            for (qsizetype k = 0; k < shot.listPlcRows.size(); ++k) {
                const PlcValueRow& row = shot.listPlcRows[k];
                listAreas.append({station.nPlcBase + row.nOffset, rowWords(row),
                                  QStringLiteral("%1 %2 的结果区第 %3 行（%4）")
                                      .arg(station.strName, shot.strName)
                                      .arg(k + 1)
                                      .arg(station.nPlcBase + row.nOffset),
                                  station.nId, true, false});
            }
        }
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
    // 20261129 ZJH 每块都要放得进所选协议、软元件的地址范围（不接 PLC 时不查）；超了写出去会被截断或被 PLC 拒
    PlcSettings settings;
    QString strIgnored;
    if (plcSettingsFromJson(project.plc, settings, strIgnored) && settings.isEnabled()) {
        const int nMax = plc_kind::maxAddress(settings.strKind, settings.strDevice);
        for (const Area& area : listAreas) {
            const qint64 nLast = static_cast<qint64>(area.nFrom) + std::max(area.nWords, 1) - 1;
            if (nLast > nMax) {
                strErr = QStringLiteral("%1超出 %2 %3 的地址范围（最大 %4）")
                             .arg(area.strWhat, settings.kindText(), settings.strDevice)
                             .arg(nMax);
                return false;
            }
        }
    }
    for (qsizetype i = 0; i < listAreas.size(); ++i) {
        for (qsizetype j = i + 1; j < listAreas.size(); ++j) {
            const Area& a = listAreas[i];
            const Area& b = listAreas[j];
            // 20261125 ZJH 同一个工位：行和握手区（rowConflicts 管）、行和行（各拍照位各写各的）不在这里比
            if (a.nStationId == b.nStationId && (a.bRow || b.bRow) && (a.bMain || b.bMain || (a.bRow && b.bRow))) {
                continue;
            }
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
