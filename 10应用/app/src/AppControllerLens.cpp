// 20261128 ZJH 界面控制器的镜头畸变部分（docs/20 第 4 节）：标定页上攒几张 HALCON 标定板的图、标镜头畸变、
// 开关去畸变。标定和去畸变在 gw/tools/LensCalib 里（HALCON 算子），去畸变在相机取到图、摆正以后做（reopenCameras 里装上）。
// 线程：都在界面线程。
#include <QEventLoop>
#include <QThread>
#include <cmath>

#include "AppController.h"
#include "gw/tools/BoardFinder.h"
#include "gw/tools/LensCalib.h"

namespace gw {

namespace {

// 20261128 ZJH 图的几何变了：这台相机按旧图做的标定都不能再用（硬规则 9：数据可能有错就不用），清掉。返回清了哪几种
// 20261202 ZJH 评审改：相机映射也是按旧图做的——这台相机的、别的相机从它映射过来的都清掉（要拿到整个方案）
QStringList dropGeometryCalibs(Project& project, int nCameraId) {
    QStringList listDropped;
    bool bMapDropped = false;  // 20261202 ZJH 清过相机映射
    for (Camera& other : project.listCameras) {
        if (!other.alignMap.strTime.isEmpty() &&
            (other.nId == nCameraId || other.alignMap.nFromCameraId == nCameraId)) {
            other.alignMap = CameraMap{};
            bMapDropped = true;
        }
    }
    Camera* pCamera = findCamera(project, nCameraId);
    if (!pCamera) {
        return listDropped;
    }
    Camera& camera = *pCamera;
    if (bMapDropped) {
        listDropped << QStringLiteral("相机映射");
    }
    if (camera.calib.isValid()) {
        listDropped << QStringLiteral("九点标定");
    }
    if (!camera.align.strTime.isEmpty()) {
        listDropped << QStringLiteral("对位标定");
    }
    if (!camera.handEye.strTime.isEmpty()) {
        listDropped << QStringLiteral("手眼标定");
    }
    if (camera.board.isValid()) {
        listDropped << QStringLiteral("标定板标定");
    }
    camera.calib = CameraCalib{};
    camera.align = AlignCalib{};
    camera.handEye = AlignCalib{};
    camera.board = BoardCalib{};
    return listDropped;
}

}  // namespace

int AppController::lensImageCount(int nCameraId) const {
    return static_cast<int>(m_mapLensImages.value(nCameraId).size());
}

bool AppController::addLensImage(QString& strErr) {
    const int nCameraId = calibCameraId();
    const Camera* pCamera = doc() ? findCamera(doc()->project, nCameraId) : nullptr;
    if (!pCamera) {
        strErr = QStringLiteral("方案里还没有相机");
        return false;
    }
    // 20261128 ZJH 开着去畸变时拍的图已经校正过了，拿它标畸变是错的
    if (pCamera->lens.bEnabled) {
        strErr = QStringLiteral("这台相机开着去畸变：先关掉去畸变再拍标定板的图");
        return false;
    }
    if (pCamera->strPlateFile.isEmpty()) {
        strErr = QStringLiteral("镜头畸变要用 HALCON 标定板：标定方式选“HALCON 标定板”，再选描述文件");
        return false;
    }
    const CalibView view = calibView(nCameraId);
    if (view.frame.isNull()) {
        strErr = QStringLiteral("还没有图：把标定板放进视野，点〔抓一帧〕");
        return false;
    }
    QList<Image>& listImages = m_mapLensImages[nCameraId];
    if (!listImages.isEmpty() && (listImages.first().width() != view.frame.image.width() ||
                                  listImages.first().height() != view.frame.image.height())) {
        strErr = QStringLiteral("这张图和前面攒的大小不一样：清掉重拍");
        return false;
    }
    // 20261128 ZJH 认不出板的图不收（标定时也用不上）
    QList<boardcalib::GridPoint> listGrid;
    if (!findHalconPlate(view.frame.image, pCamera->strPlateFile, listGrid, strErr)) {
        return false;
    }
    listImages.append(view.frame.image);
    Q_EMIT changed();
    return true;
}

void AppController::clearLensImages(int nCameraId) {
    m_mapLensImages.remove(nCameraId);
    Q_EMIT changed();
}

bool AppController::setLensStart(int nCameraId, double dFocusMm, double dPixelUm, QString& strErr) {
    if (!std::isfinite(dFocusMm) || !std::isfinite(dPixelUm) || dFocusMm <= 0 || dPixelUm <= 0) {
        strErr = QStringLiteral("镜头焦距、像元尺寸要大于 0");
        return false;
    }
    return commit(
        QStringLiteral("改镜头焦距、像元尺寸"),
        [&](Document& docEdit, QString& strWhy) {
            Camera* pCamera = findCamera(docEdit.project, nCameraId);
            if (!pCamera) {
                strWhy = QStringLiteral("相机不存在");
                return false;
            }
            pCamera->lens.dFocusMm = dFocusMm;
            pCamera->lens.dPixelUm = dPixelUm;
            return true;
        },
        strErr, QStringLiteral("lensStart:%1").arg(nCameraId));
}

bool AppController::calibrateLens(QString& strNote, QString& strErr) {
    const int nCameraId = calibCameraId();
    const Camera* pCamera = doc() ? findCamera(doc()->project, nCameraId) : nullptr;
    if (!pCamera) {
        strErr = QStringLiteral("方案里还没有相机");
        return false;
    }
    if (m_bRunning) {
        strErr = QStringLiteral("生产中不能标定，先停止");
        return false;
    }
    if (pCamera->lens.bEnabled) {
        strErr = QStringLiteral("这台相机开着去畸变：先关掉去畸变，重新拍标定板的图再标");
        return false;
    }
    const QList<Image> listImages = m_mapLensImages.value(nCameraId);
    LensCalib lensNew;
    QList<int> listSkipped;
    if (m_bBusy) {
        strErr = QStringLiteral("正忙着别的，等它做完");
        return false;
    }
    // 20261128 ZJH 十几张图要几秒：放到后台线程做，这里转着事件循环等（同训练：界面照常刷新，不收鼠标键盘）
    const QString strPlate = pCamera->strPlateFile;
    const double dFocusMm = pCamera->lens.dFocusMm;
    const double dPixelUm = pCamera->lens.dPixelUm;
    bool bOk = false;
    m_bBusy = true;
    Q_EMIT busyStarted(QStringLiteral("正在标镜头畸变"));
    QEventLoop loop;
    QThread* pWorker = QThread::create([&] {
        try {
            bOk = lens::calibrate(listImages, strPlate, dFocusMm, dPixelUm, lensNew, listSkipped, strErr);
        } catch (...) {
            bOk = false;
            strErr = QStringLiteral("镜头畸变标定出错");
        }
    });
    connect(pWorker, &QThread::finished, &loop, &QEventLoop::quit);
    pWorker->start();
    loop.exec(QEventLoop::ExcludeUserInputEvents);
    pWorker->wait();
    delete pWorker;
    m_bBusy = false;
    Q_EMIT busyFinished();
    if (!bOk) {
        return false;
    }
    if (!commit(
            QStringLiteral("标镜头畸变"),
            [&](Document& docEdit, QString& strWhy) {
                Camera* pEdit = findCamera(docEdit.project, nCameraId);
                if (!pEdit) {
                    strWhy = QStringLiteral("相机不存在");
                    return false;
                }
                pEdit->lens = lensNew;  // 20261128 ZJH 标完先关着：开不开由人定（开了要重做别的标定）
                return true;
            },
            strErr)) {
        return false;
    }
    m_mapLensImages.remove(nCameraId);
    strNote = QStringLiteral("镜头畸变标好了：用了 %1 张，反投影误差 %2 像素%3。勾上“取图后去畸变”才生效")
                  .arg(lensNew.nImages)
                  .arg(lensNew.dErrorPx, 0, 'f', 3)
                  .arg(listSkipped.isEmpty() ? QString() : QStringLiteral("（第 %1 张没认出板，没用）").arg([&] {
                      QStringList listText;
                      for (const int nNo : std::as_const(listSkipped)) {
                          listText << QString::number(nNo);
                      }
                      return listText.join(QStringLiteral("、"));
                  }()));
    return true;
}

bool AppController::setLensEnabled(int nCameraId, bool bOn, QString& strErr) {
    const Camera* pCamera = doc() ? findCamera(doc()->project, nCameraId) : nullptr;
    if (!pCamera) {
        strErr = QStringLiteral("相机不存在");
        return false;
    }
    if (pCamera->lens.bEnabled == bOn) {
        return true;
    }
    if (bOn && !pCamera->lens.isValid()) {
        strErr = QStringLiteral("还没标镜头畸变：先攒 %1 张以上标定板的图，点〔标镜头畸变〕").arg(lens::s_nMinImages);
        return false;
    }
    if (m_bRunning) {
        strErr = QStringLiteral("生产中不能开关去畸变，先停止");
        return false;
    }
    QStringList listDropped;
    if (!commit(
            bOn ? QStringLiteral("开去畸变") : QStringLiteral("关去畸变"),
            [&](Document& docEdit, QString& strWhy) {
                Camera* pEdit = findCamera(docEdit.project, nCameraId);
                if (!pEdit) {
                    strWhy = QStringLiteral("相机不存在");
                    return false;
                }
                pEdit->lens.bEnabled = bOn;
                listDropped = dropGeometryCalibs(docEdit.project, nCameraId);
                return true;
            },
            strErr)) {
        return false;
    }
    if (!listDropped.isEmpty()) {
        Q_EMIT toast(QStringLiteral("图的几何变了，%1的%2清掉了，要重新标（撤销可以恢复）")
                         .arg(pCamera->strName, listDropped.join(QStringLiteral("、"))));
    }
    return true;
}

bool AppController::clearLens(int nCameraId, QString& strErr) {
    const Camera* pCamera = doc() ? findCamera(doc()->project, nCameraId) : nullptr;
    if (!pCamera) {
        strErr = QStringLiteral("相机不存在");
        return false;
    }
    const bool bWasOn = pCamera->lens.bEnabled;
    if (bWasOn && m_bRunning) {
        strErr = QStringLiteral("生产中不能关去畸变，先停止");
        return false;
    }
    return commit(
        QStringLiteral("清掉镜头畸变"),
        [&](Document& docEdit, QString& strWhy) {
            Camera* pEdit = findCamera(docEdit.project, nCameraId);
            if (!pEdit) {
                strWhy = QStringLiteral("相机不存在");
                return false;
            }
            LensCalib lensNew;
            lensNew.dFocusMm = pEdit->lens.dFocusMm;  // 20261128 ZJH 起始值留着
            lensNew.dPixelUm = pEdit->lens.dPixelUm;
            pEdit->lens = lensNew;
            if (bWasOn) {
                dropGeometryCalibs(docEdit.project, pEdit->nId);
            }
            return true;
        },
        strErr);
}

}  // namespace gw
