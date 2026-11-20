// 20261120 ZJH 模板轮廓存取实现
#include "gw/tools/ModelContours.h"

#include <QDataStream>
#include <QIODevice>

namespace gw {

// 20261120 ZJH 模板轮廓存取：标记、条数，每条点数和 (x, y)（单精度）
QByteArray encodePolylines(const QList<QList<QPointF>>& listLines) {
    QByteArray ba;
    QDataStream out(&ba, QIODevice::WriteOnly);
    out.setByteOrder(QDataStream::LittleEndian);
    out.setFloatingPointPrecision(QDataStream::SinglePrecision);
    out << quint32(0x31464354) << quint32(listLines.size());  // 20261120 ZJH "TCF1"
    for (const QList<QPointF>& poly : listLines) {
        out << quint32(poly.size());
        for (const QPointF& pt : poly) {
            out << static_cast<float>(pt.x()) << static_cast<float>(pt.y());
        }
    }
    return ba;
}

QList<QList<QPointF>> decodePolylines(const QByteArray& baData) {
    QDataStream in(baData);
    in.setByteOrder(QDataStream::LittleEndian);
    in.setFloatingPointPrecision(QDataStream::SinglePrecision);
    quint32 nMagic = 0, nLines = 0;
    in >> nMagic >> nLines;
    if (in.status() != QDataStream::Ok || nMagic != 0x31464354 || nLines > 10000000) {
        return {};
    }
    QList<QList<QPointF>> listLines;
    for (quint32 i = 0; i < nLines; ++i) {
        quint32 nPoints = 0;
        in >> nPoints;
        if (in.status() != QDataStream::Ok || nPoints > 100000000) {
            return {};
        }
        QList<QPointF> poly;
        poly.reserve(nPoints);
        for (quint32 k = 0; k < nPoints; ++k) {
            float fX = 0, fY = 0;
            in >> fX >> fY;
            poly << QPointF(fX, fY);
        }
        if (in.status() != QDataStream::Ok) {
            return {};
        }
        listLines.append(poly);
    }
    return listLines;
}

}  // namespace gw
