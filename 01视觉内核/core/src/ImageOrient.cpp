// 20261127 ZJH 相机的图像方向实现（docs/18）
#include "gw/core/ImageOrient.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "gw/core/Executor.h"

namespace gw::orient {

namespace {

// 20261127 ZJH 一行像素搬到目的行：bReverse 时按像素倒着放（一个像素 nBpp 个字节，字节顺序不动）
void copyRow(const uchar* pSrc, uchar* pDst, int nWidth, int nBpp, bool bReverse) {
    // 20261127 ZJH 不反：整行拷
    if (!bReverse) {
        std::memcpy(pDst, pSrc, static_cast<size_t>(nWidth) * nBpp);
        return;
    }
    // 20261127 ZJH 一个像素一个字节（8 位灰度、平面存储的彩图）：整行倒着拷（标准库这里是成批搬的）
    if (nBpp == 1) {
        std::reverse_copy(pSrc, pSrc + nWidth, pDst);
        return;
    }
    // 20261127 ZJH 多字节的像素（16 位灰度、浮点、RGB 交错）：一个像素一个像素倒着放
    for (int nCol = 0; nCol < nWidth; ++nCol) {
        std::memcpy(pDst + static_cast<qsizetype>(nWidth - 1 - nCol) * nBpp, pSrc + static_cast<qsizetype>(nCol) * nBpp,
                    static_cast<size_t>(nBpp));
    }
}

// 20261127 ZJH 角度规整到 (−180, 180]
double normDeg(double dDeg) {
    double dOut = std::fmod(dDeg, 360.0);  // 20261127 ZJH (−360, 360)
    if (dOut > 180.0) {
        dOut -= 360.0;
    } else if (dOut <= -180.0) {
        dOut += 360.0;
    }
    return dOut;
}

// 20261127 ZJH 一行换算系数（毫米 = dCol·列 + dRow·行 + dConst）换到摆过的图上：
// 列反了时 列旧 = 宽 − 1 − 列新，代进去就是列系数取反、常数加上 列系数 ×（宽 − 1）；行同理
void reorientRow(double& dCol, double& dRow, double& dConst, bool bFlipCols, bool bFlipRows, int nWidth, int nHeight) {
    if (bFlipCols) {
        dConst += dCol * (nWidth - 1);
        dCol = -dCol;
    }
    if (bFlipRows) {
        dConst += dRow * (nHeight - 1);
        dRow = -dRow;
    }
}

// 20261127 ZJH 参数里训练过的模板（"trained": true，多模板在子对象、数组里）标成没训练；返回标了几个
int untrain(JsonNode& node) {
    int nCount = 0;
    // 20261127 ZJH 数组：逐个元素
    if (node.isArray()) {
        for (JsonNode& item : node.items()) {
            nCount += untrain(item);
        }
        return nCount;
    }
    // 20261127 ZJH 只有对象有成员
    if (!node.isObject()) {
        return 0;
    }
    for (JsonMember& member : node.members()) {
        if (member.first == QStringLiteral("trained") && member.second.isBool()) {
            // 20261127 ZJH 训练过的才算一个
            if (member.second.toBool()) {
                member.second = JsonNode::boolean(false);
                ++nCount;
            }
        } else {
            nCount += untrain(member.second);
        }
    }
    return nCount;
}

// 20261127 ZJH 这个品种里，拍照位的哪些工具用的是这台相机的图（工具在列表里的下标）。
// 按相机分段的拍照位：只有这台相机那几段；不分段的：图像源里指定了相机就看指定的那台，没指定看拍照位设的相机——
// 是这台就整个拍照位的工具都算
QList<int> toolsOnCamera(const Shot& shot, const Recipe& recipe, int nCameraId) {
    // 20261127 ZJH 图像源在这个品种里指定的相机号（没指定为 0）
    const auto cameraOf = [&](const ToolEntry& tool) {
        const auto it = recipe.mapToolParams.constFind(tool.nId);
        const JsonNode* pCamera = it == recipe.mapToolParams.cend() ? nullptr : it->find(QStringLiteral("camera"));
        return pCamera && pCamera->isNumber() ? static_cast<int>(pCamera->toNumber()) : 0;
    };
    QList<int> listIndexes;
    const int nTools = static_cast<int>(shot.listTools.size());
    const QList<CameraSegment> listSegments = cameraSegments(shot, cameraOf);
    // 20261127 ZJH 分段：从这台相机的图像源到下一段的图像源之前
    if (!listSegments.isEmpty()) {
        for (qsizetype i = 0; i < listSegments.size(); ++i) {
            if (listSegments[i].nCameraId != nCameraId) {
                continue;
            }
            const int nEnd = i + 1 < listSegments.size() ? listSegments[i + 1].nSourceIndex : nTools;
            for (int k = listSegments[i].nSourceIndex; k < nEnd; ++k) {
                listIndexes.append(k);
            }
        }
        return listIndexes;
    }
    // 20261127 ZJH 不分段：图像源指定了相机就只取那台，否则取拍照位设的每一台
    int nChosen = 0;
    for (const ToolEntry& tool : shot.listTools) {
        if (tool.strType == QStringLiteral("source") && cameraOf(tool) > 0) {
            nChosen = cameraOf(tool);
            break;
        }
    }
    const bool bUses = nChosen > 0 ? nChosen == nCameraId : shot.acquire.listCameraIds.contains(nCameraId);
    for (int k = 0; bUses && k < nTools; ++k) {
        listIndexes.append(k);
    }
    return listIndexes;
}

}  // namespace

QStringList names() {
    return {QStringLiteral("none"), QStringLiteral("leftright"), QStringLiteral("updown"), QStringLiteral("rot180")};
}

QString name(ImageOrient eOrient) {
    return names().value(static_cast<int>(eOrient), QStringLiteral("none"));
}

ImageOrient fromName(const QString& strName, bool* pKnown) {
    const qsizetype nIndex = names().indexOf(strName);  // 20261127 ZJH −1 = 不认识
    if (pKnown) {
        *pKnown = nIndex >= 0;
    }
    return nIndex >= 0 ? static_cast<ImageOrient>(nIndex) : ImageOrient::None;
}

QString label(ImageOrient eOrient) {
    switch (eOrient) {
        case ImageOrient::LeftRight:
            return QStringLiteral("左右镜像");
        case ImageOrient::UpDown:
            return QStringLiteral("上下镜像");
        case ImageOrient::Rot180:
            return QStringLiteral("转 180°");
        case ImageOrient::None:
            break;
    }
    return QStringLiteral("不变");
}

bool flipsCols(ImageOrient eOrient) {
    return eOrient == ImageOrient::LeftRight || eOrient == ImageOrient::Rot180;
}

bool flipsRows(ImageOrient eOrient) {
    return eOrient == ImageOrient::UpDown || eOrient == ImageOrient::Rot180;
}

ImageOrient between(ImageOrient eFrom, ImageOrient eTo) {
    // 20261127 ZJH 反两次等于没反：列、行各看两头一样不一样
    const bool bCols = flipsCols(eFrom) != flipsCols(eTo);
    const bool bRows = flipsRows(eFrom) != flipsRows(eTo);
    if (bCols && bRows) {
        return ImageOrient::Rot180;
    }
    if (bCols) {
        return ImageOrient::LeftRight;
    }
    return bRows ? ImageOrient::UpDown : ImageOrient::None;
}

Image apply(const Image& img, ImageOrient eOrient) {
    // 20261127 ZJH 不用摆、空图：原样（同一块像素）
    if (eOrient == ImageOrient::None || img.isNull()) {
        return img;
    }
    const int nWidth = img.width();
    const int nHeight = img.height();
    const int nBpp = bytesPerPixel(img.format());  // 20261127 ZJH 每个平面里一个像素几个字节
    const bool bCols = flipsCols(eOrient);
    const bool bRows = flipsRows(eOrient);
    // 20261127 ZJH 每个平面各搬一遍（平面存储的彩图三个平面摆法一样）
    return Image::create(nWidth, nHeight, img.format(), [&](int nPlane, uchar* pPixels, qsizetype nStride) {
        for (int nRow = 0; nRow < nHeight; ++nRow) {
            const int nDstRow = bRows ? nHeight - 1 - nRow : nRow;  // 20261127 ZJH 这一行搬到第几行
            copyRow(img.constScanLine(nRow, nPlane), pPixels + nDstRow * nStride, nWidth, nBpp, bCols);
        }
    });
}

QPointF mapPoint(const QPointF& ptPx, ImageOrient eOrient, int nWidth, int nHeight) {
    return {flipsCols(eOrient) ? nWidth - 1 - ptPx.x() : ptPx.x(),
            flipsRows(eOrient) ? nHeight - 1 - ptPx.y() : ptPx.y()};
}

double mapAngle(double dAngleDeg, ImageOrient eOrient) {
    // 20261127 ZJH 图里的方向在（列, 行）里是 (cos, −sin)：列反了是 180° − 角，行反了是 −角，都反了是 角 + 180°
    switch (eOrient) {
        case ImageOrient::LeftRight:
            return normDeg(180.0 - dAngleDeg);
        case ImageOrient::UpDown:
            return normDeg(-dAngleDeg);
        case ImageOrient::Rot180:
            return normDeg(dAngleDeg + 180.0);
        case ImageOrient::None:
            break;
    }
    return normDeg(dAngleDeg);
}

bool reorient(CameraCalib& calib, ImageOrient eDelta) {
    // 20261127 ZJH 没做过标定、图没再摆：不用动
    if (calib.strTime.isEmpty() || eDelta == ImageOrient::None) {
        return true;
    }
    // 20261127 ZJH 标定时图多大没记：换不了
    if (calib.nImageWidth <= 0 || calib.nImageHeight <= 0) {
        return false;
    }
    const bool bCols = flipsCols(eDelta);
    const bool bRows = flipsRows(eDelta);
    reorientRow(calib.dA, calib.dB, calib.dC, bCols, bRows, calib.nImageWidth, calib.nImageHeight);
    reorientRow(calib.dD, calib.dE, calib.dF, bCols, bRows, calib.nImageWidth, calib.nImageHeight);
    // 20261127 ZJH 标定页上列的九个点：图上的位置跟着换（轴位、残差不变）
    for (CalibPoint& point : calib.listPoints) {
        const QPointF ptNew = mapPoint({point.dPxX, point.dPxY}, eDelta, calib.nImageWidth, calib.nImageHeight);
        point.dPxX = ptNew.x();
        point.dPxY = ptNew.y();
    }
    return true;
}

bool reorient(AlignCalib& calib, ImageOrient eDelta) {
    // 20261127 ZJH 没做过标定、图没再摆：不用动
    if (calib.strTime.isEmpty() || eDelta == ImageOrient::None) {
        return true;
    }
    // 20261127 ZJH 标定时图多大没记：换不了
    if (calib.nImageWidth <= 0 || calib.nImageHeight <= 0) {
        return false;
    }
    const bool bCols = flipsCols(eDelta);
    const bool bRows = flipsRows(eDelta);
    reorientRow(calib.dA, calib.dB, calib.dC, bCols, bRows, calib.nImageWidth, calib.nImageHeight);
    reorientRow(calib.dD, calib.dE, calib.dF, bCols, bRows, calib.nImageWidth, calib.nImageHeight);
    // 20261127 ZJH θ 方向说的是平台坐标里往哪边转，和图怎么摆没关系：不动。各点图上的位置、Mark 的角度跟着换
    for (AlignCalibPoint& point : calib.listPoints) {
        const QPointF ptNew = mapPoint({point.dPxX, point.dPxY}, eDelta, calib.nImageWidth, calib.nImageHeight);
        point.dPxX = ptNew.x();
        point.dPxY = ptNew.y();
        point.dPxAngle = mapAngle(point.dPxAngle, eDelta);
    }
    return true;
}

QString ChangeNotes::text() const {
    QStringList listParts;  // 20261127 ZJH 一样一句
    if (bCalibConverted || bAlignConverted) {
        listParts << QStringLiteral("%1已经换到新的图像坐标，不用重新标定")
                         .arg(bCalibConverted && bAlignConverted ? QStringLiteral("九点标定、对位标定")
                              : bCalibConverted                  ? QStringLiteral("九点标定")
                                                                 : QStringLiteral("对位标定"));
    }
    if (bCalibCleared || bAlignCleared) {
        listParts << QStringLiteral("%1换不过去（标定时的图多大没记），清掉了，要重新标定")
                         .arg(bCalibCleared && bAlignCleared ? QStringLiteral("九点标定、对位标定")
                              : bCalibCleared                ? QStringLiteral("九点标定")
                                                             : QStringLiteral("对位标定"));
    }
    if (nMapsCleared > 0) {
        listParts << QStringLiteral("和这台相机有关的相机映射清掉了 %1 份，要重新做映射").arg(nMapsCleared);
    }
    if (nUntaught > 0) {
        listParts << QStringLiteral("用到这台相机的对位目标清掉了 %1 处，要重新示教").arg(nUntaught);
    }
    if (nUntrained > 0) {
        listParts << QStringLiteral("这台相机上 %1 个模板标成了没训练，要重新训练").arg(nUntrained);
    }
    return listParts.join(QStringLiteral("；"));
}

bool changeCamera(Document& doc, int nCameraId, const QString& strOrient, ChangeNotes& notesOut, QString& strWhy) {
    notesOut = {};
    bool bKnown = false;
    const ImageOrient eNew = fromName(strOrient, &bKnown);
    // 20261127 ZJH 方向不认识
    if (!bKnown) {
        strWhy = QStringLiteral("图像方向 %1 不认识（只认不变、左右镜像、上下镜像、转 180°）").arg(strOrient);
        return false;
    }
    Camera* pCamera = findCamera(doc.project, nCameraId);
    // 20261127 ZJH 相机不存在
    if (!pCamera) {
        strWhy = QStringLiteral("相机不存在");
        return false;
    }
    const ImageOrient eDelta = between(fromName(pCamera->strOrient), eNew);  // 20261127 ZJH 现在的图还要再怎么摆
    pCamera->strOrient = name(eNew);
    // 20261127 ZJH 方向没变：别的都不动
    if (eDelta == ImageOrient::None) {
        return true;
    }
    // 20261127 ZJH 九点标定：换过去；换不了清掉
    if (!pCamera->calib.strTime.isEmpty()) {
        if (reorient(pCamera->calib, eDelta)) {
            notesOut.bCalibConverted = true;
        } else {
            pCamera->calib = CameraCalib{};
            notesOut.bCalibCleared = true;
        }
    }
    // 20261127 ZJH 对位标定：同上
    if (!pCamera->align.strTime.isEmpty()) {
        if (reorient(pCamera->align, eDelta)) {
            notesOut.bAlignConverted = true;
        } else {
            pCamera->align = AlignCalib{};
            notesOut.bAlignCleared = true;
        }
    }
    // 20261202 ZJH 相机映射（docs/17 第 2.5 节）：这台相机的映射、别的相机从它映射过来的，图像坐标换了都不作数，清掉重做
    for (Camera& camera : doc.project.listCameras) {
        if (!camera.alignMap.strTime.isEmpty() &&
            (camera.nId == nCameraId || camera.alignMap.nFromCameraId == nCameraId)) {
            camera.alignMap = CameraMap{};
            ++notesOut.nMapsCleared;
        }
    }
    // 20261127 ZJH 各品种里示教的对位目标：工位里抓对位点的拍照位用这台相机，或者有一个点是这台相机拍的，这个工位的目标就整份清掉
    // （目标是一组点一起用的，只清一部分会和现在的对位点对不上，照样要重新示教）
    for (Recipe& recipe : doc.mapRecipes) {
        for (auto it = recipe.mapAligns.begin(); it != recipe.mapAligns.end(); ++it) {
            AlignRecipe& align = it.value();
            // 20261127 ZJH 没示教过：没有可清的
            if (!align.isTaught()) {
                continue;
            }
            const Station* pStation = findStation(doc.project, it.key());  // 20261202 ZJH 键是工位的 id
            const bool bShotUses =
                pStation &&
                std::any_of(pStation->listShots.cbegin(), pStation->listShots.cend(), [&](const Shot& shot) {
                    return shot.strPieces == QStringLiteral("align") && shot.acquire.listCameraIds.contains(nCameraId);
                });
            const bool bUses =
                bShotUses || std::any_of(align.listTargets.cbegin(), align.listTargets.cend(),
                                         [&](const AlignTarget& target) { return target.nCameraId == nCameraId; });
            if (bUses) {
                align.listTargets.clear();
                align.strTaughtTime.clear();
                ++notesOut.nUntaught;
            }
        }
    }
    // 20261127 ZJH 训练过的模板标成没训练：各品种里用这台相机的图的工具、这台相机的标定 Mark。
    // 模板文件留着（重新训练时盖掉）；没训练的工具明确报“没训练”，跟着它定位的工具也明确报
    for (Recipe& recipe : doc.mapRecipes) {
        for (const Station& station : doc.project.listStations) {
            for (const Shot& shot : station.listShots) {
                for (int nIndex : toolsOnCamera(shot, recipe, nCameraId)) {
                    const auto it = recipe.mapToolParams.find(shot.listTools[nIndex].nId);
                    if (it != recipe.mapToolParams.end()) {
                        notesOut.nUntrained += untrain(it.value());
                    }
                }
            }
        }
    }
    notesOut.nUntrained += untrain(pCamera->jsonCalibMark);
    return true;
}

}  // namespace gw::orient
