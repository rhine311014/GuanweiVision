// 20261126 ZJH 界面控制器的标定页部分（用户 2026-11-26 定：标定单独一个界面，Mark 模板在里面做，不放在拍照位的工具列表里；
// 除了 PLC 触发的九点标定，还要标定板手动标定——先做棋盘格、圆点，只出像素当量和每点残差）。
// 按相机做：一台相机一份 Mark 模板（轮廓匹配的参数存在相机下面，模板文件在方案目录 calib/ 下，跟方案走）、
// 一份标定板标定的结果。改了就生效并落盘、能撤销（硬规则 2）。
#include <QDateTime>
#include <QElapsedTimer>
#include <cmath>
#include <exception>
#include <optional>

#include "AppController.h"
#include "gw/core/Log.h"
#include "gw/tools/BoardFinder.h"
#include "gw/tools/ModelContours.h"

namespace gw {

namespace {

const QString s_strShape = QStringLiteral("shape");  // 20261126 ZJH 找 Mark 用的工具类型：轮廓匹配
// 20261203 ZJH 标定 Mark 里记“定位点是人自己单独拖的”的那一项（有、为真时训练完不替他挪）
const QString s_strOriginManual = QStringLiteral("originManual");

// 20261126 ZJH 对象里的一个数；没有为 0
double numOf(const JsonNode* pNode, const char* pKey) {
    const JsonNode* pValue = pNode && pNode->isObject() ? pNode->find(QString::fromLatin1(pKey)) : nullptr;
    return pValue && pValue->isNumber() ? pValue->toNumber() : 0.0;
}

bool methodKnown(const QString& strMethod) {
    return strMethod == QStringLiteral("nine") || strMethod == QStringLiteral("chess") ||
           strMethod == QStringLiteral("dots") || strMethod == QStringLiteral("plate");
}

// 20261126 ZJH 轮廓匹配的主模板文件（形状模板 shm 或灰度模板 ncm）有没有内容
bool hasMainModel(const QMap<QString, QByteArray>& mapModels) {
    return !mapModels.value(QStringLiteral("shm")).isEmpty() || !mapModels.value(QStringLiteral("ncm")).isEmpty();
}

}  // namespace

// ================================================================ 选相机、看图

// 20261127 ZJH 一台相机的图像方向变了：标定页上它的图、标定板的点不要了，走到一半的标定作废
void AppController::dropOrientStale(int nCameraId) {
    QStringList listAborted;  // 20261127 ZJH 作废了哪种标定（报警用）
    {
        std::lock_guard<std::mutex> lock(m_mutexFilm);
        m_mapCalibView.remove(nCameraId);
        // 20261127 ZJH 九点标定走到一半
        if (m_calibRun.bActive && m_calibRun.nCameraId == nCameraId) {
            m_mapCalibNote.insert(nCameraId, QStringLiteral("上一次标定没做完：中途改了相机的图像方向"));
            m_calibRun.abort();
            listAborted << QStringLiteral("九点标定");
        }
        // 20261127 ZJH 对位标定走到一半
        if (m_alignRun.bActive && m_alignRun.nCameraId == nCameraId) {
            m_mapAlignNote.insert(nCameraId, QStringLiteral("上一次对位标定没做完：中途改了相机的图像方向"));
            m_alignRun.abort();
            listAborted << QStringLiteral("对位标定");
        }
    }
    m_mapBoardPoints.remove(nCameraId);
    m_mapLensImages.remove(nCameraId);  // 20261128 ZJH 攒的镜头畸变图是按旧方向（旧的去畸变）拍的
    // 20261127 ZJH 有作废的：报警说清（PLC 那边接着发走位完成会收到“没在标定中”）
    if (!listAborted.isEmpty()) {
        const Camera* pCamera = doc() ? findCamera(doc()->project, nCameraId) : nullptr;
        raiseAlarm(QStringLiteral("%1 的图像方向改了，走到一半的%2作废，要从头再标")
                       .arg(pCamera ? pCamera->strName : QStringLiteral("相机 %1").arg(nCameraId),
                            listAborted.join(QStringLiteral("、"))));
    }
    filmChanged();
}

void AppController::resetCalibPage() {
    {
        std::lock_guard<std::mutex> lock(m_mutexFilm);
        m_mapCalibView.clear();
    }
    m_mapBoardPoints.clear();
    m_mapLensImages.clear();  // 20261128 ZJH 攒的镜头畸变图是上一个方案的相机拍的
    m_nCalibCameraId = 0;
}

int AppController::calibCameraId() const {
    if (!doc() || doc()->project.listCameras.isEmpty()) {
        return 0;
    }
    // 20261126 ZJH 选过的还在就用它，否则第一台
    return findCamera(doc()->project, m_nCalibCameraId) ? m_nCalibCameraId : doc()->project.listCameras.first().nId;
}

void AppController::setCalibCamera(int nCameraId) {
    if (nCameraId != m_nCalibCameraId) {
        m_nCalibCameraId = nCameraId;
        Q_EMIT changed();
    }
}

AppController::CalibView AppController::calibView(int nCameraId) const {
    std::lock_guard<std::mutex> lock(m_mutexFilm);
    return m_mapCalibView.value(nCameraId);
}

void AppController::setCalibView(int nCameraId, const Frame& frame, const QList<Graphic>& listGraphics,
                                 const QString& strNote, const QString& strBoardTime) {
    {
        std::lock_guard<std::mutex> lock(m_mutexFilm);
        m_mapCalibView.insert(nCameraId, CalibView{frame, listGraphics, strNote, strBoardTime});
    }
    // 20261126 ZJH 可能在工作线程里（生产中 PLC 触发的标定）：排到界面线程去刷新
    QMetaObject::invokeMethod(this, [this] { Q_EMIT changed(); }, Qt::QueuedConnection);
}

// 20261126 ZJH 第一个用这台相机的拍照位（抓图时借它的图像源参数：曝光、增益）
const Shot* AppController::shotOfCamera(int nCameraId, const Station** ppStation) const {
    if (!doc()) {
        return nullptr;
    }
    for (const Station& station : doc()->project.listStations) {
        for (const Shot& shot : station.listShots) {
            if (shot.acquire.listCameraIds.contains(nCameraId)) {
                if (ppStation) {
                    *ppStation = &station;
                }
                return &shot;
            }
        }
    }
    return nullptr;
}

// 20261126 ZJH 标定页抓一帧的那一步（20261202 ZJH 拆出来：相机映射要两台相机各抓一张）
bool AppController::grabCalibFrame(int nCameraId, Frame& frameOut, QString& strErr) {
    const Camera* pCamera = doc() ? findCamera(doc()->project, nCameraId) : nullptr;
    if (!pCamera) {
        strErr = QStringLiteral("方案里还没有相机");
        return false;
    }
    if (m_bRunning) {
        strErr = QStringLiteral("生产中不能在标定页抓图，先停止");
        return false;
    }
    QString strIgnored;
    setLive(false, strIgnored);  // 20261126 ZJH 实时开着就关掉（相机要软触发拍一张）
    // 20261128 ZJH 只看这台相机打没打开（别的相机打不开不拦标定）
    if (!ensureCameras({nCameraId}, strErr)) {
        return false;
    }
    // 20261126 ZJH 借第一个用这台相机的拍照位的图像源参数（曝光、增益）；没有拍照位用它就按相机缺省的拍
    const Station* pStation = nullptr;
    const Shot* pShotOf = shotOfCamera(nCameraId, &pStation);
    Shot shotGrab = pShotOf ? *pShotOf : Shot{};
    shotGrab.acquire.strMode = QStringLiteral("single");
    shotGrab.acquire.listCameraIds = {nCameraId};
    std::optional<ParamSet> optSource;
    if (pShotOf) {
        for (const ToolEntry& tool : pShotOf->listTools) {
            if (tool.strType == QStringLiteral("source")) {
                optSource = paramsOf(tool);
                break;
            }
        }
        // 20261126 ZJH 模拟蓝膜相机按 PLC 的当前轴位出图（真相机不看这个）
        syncFilmSimAxisOf(pShotOf, pStation);
        syncAlignSimPoseOf(pShotOf, pStation);  // 20261126 ZJH 对位模拟相机同理（轴位和角度）
    }
    ShotImages images;
    // 20261127 ZJH 按相机分段的拍照位：用这台相机那一段的图像源（第一个图像源指定的是别的相机时，照它取会取成那一台）
    if (pShotOf && !segmentSources(*pShotOf).isEmpty()) {
        if (!grabCameraOfShot(*pShotOf, nCameraId, images, strErr)) {
            return false;
        }
    } else if (!m_pCameras->grab(shotGrab, optSource ? &*optSource : nullptr,
                                 camerasGrabTimeoutMs(doc()->project, shotGrab.acquire.listCameraIds), images,
                                 strErr)) {
        return false;
    }
    if (images.isEmpty() || images.first().isNull()) {
        strErr = QStringLiteral("%1 没给出图").arg(pCamera->strName);
        return false;
    }
    frameOut = images.first();
    return true;
}

// 20261126 ZJH 标定页〔抓一帧〕
bool AppController::calibGrab(QString& strErr) {
    const int nCameraId = calibCameraId();
    const Camera* pCamera = doc() ? findCamera(doc()->project, nCameraId) : nullptr;
    Frame frame;
    if (!grabCalibFrame(nCameraId, frame, strErr)) {
        return false;
    }
    setCalibView(nCameraId, frame, {}, QString());
    m_mapBoardPoints.remove(nCameraId);  // 20261126 ZJH 换了一张图，上一次标定板的点不对应了
    // 20261126 ZJH PLC 九点方式：这张图上马上找一遍 Mark 给人看；标定板方式不找（图里是标定板）
    if (pCamera->strCalibMethod == QStringLiteral("nine")) {
        showCalibMark(nCameraId);
    }
    return true;
}

// ================================================================ 九点标定的 Mark 模板

// 20261126 ZJH Mark 模板的状态：只看方案里存的东西（关软件重开、撤销以后都对）
AppController::MarkState AppController::markStateOf(const Document& docNow, int nCameraId) {
    const Camera* pCamera = findCamera(docNow.project, nCameraId);
    if (!pCamera || !pCamera->jsonCalibMark.isObject() || !hasMainModel(calibModelsOf(docNow, nCameraId))) {
        return MarkState::None;
    }
    const JsonNode& jsonMark = pCamera->jsonCalibMark;
    const JsonNode* pTrained = jsonMark.find(QStringLiteral("trained"));
    if (!pTrained || !pTrained->isBool() || !pTrained->toBool()) {
        return MarkState::None;
    }
    // 20261126 ZJH 训练时记下的那几项（训练框等）和现在的不一样：模板过期（轮廓匹配会拒用，要求重新训练）
    if (const JsonNode* pSig = jsonMark.find(QStringLiteral("trainSig")); pSig && pSig->isObject()) {
        for (const JsonMember& member : pSig->members()) {
            const JsonNode* pNow = jsonMark.find(member.first);
            if (pNow && !(*pNow == member.second)) {
                return MarkState::Stale;
            }
        }
    }
    return MarkState::Trained;
}

AppController::MarkState AppController::calibMarkState(int nCameraId) const {
    return doc() ? markStateOf(*doc(), nCameraId) : MarkState::None;
}

AppController::MarkBox AppController::calibMarkBox(int nCameraId) const {
    MarkBox box;
    const Camera* pCamera = doc() ? findCamera(doc()->project, nCameraId) : nullptr;
    const JsonNode* pBox = pCamera ? pCamera->jsonCalibMark.find(QStringLiteral("box")) : nullptr;
    if (pBox && numOf(pBox, "w") > 0 && numOf(pBox, "h") > 0) {
        box.ptCenter = QPointF(numOf(pBox, "x"), numOf(pBox, "y"));
        box.dW = numOf(pBox, "w");
        box.dH = numOf(pBox, "h");
        box.dAngleDeg = numOf(pBox, "a");
        const JsonNode* pOrigin = pCamera->jsonCalibMark.find(QStringLiteral("origin"));
        box.ptOrigin = pOrigin ? QPointF(numOf(pOrigin, "x"), numOf(pOrigin, "y")) : box.ptCenter;
        box.bSet = true;
        return box;
    }
    // 20261126 ZJH 没存过：放在图中间，占短边的四分之一（没图时给个 200 像素的）
    const CalibView view = calibView(nCameraId);
    const double dW = view.frame.isNull() ? 800 : view.frame.image.width();
    const double dH = view.frame.isNull() ? 600 : view.frame.image.height();
    box.ptCenter = QPointF((dW - 1) / 2.0, (dH - 1) / 2.0);
    box.dW = box.dH = std::max(40.0, std::min(dW, dH) / 4.0);
    box.ptOrigin = box.ptCenter;
    return box;
}

bool AppController::setCalibMarkBox(int nCameraId, const MarkBox& box, QString& strErr) {
    if (!std::isfinite(box.ptCenter.x()) || !std::isfinite(box.ptCenter.y()) || !(box.dW >= 4) || !(box.dH >= 4) ||
        !std::isfinite(box.dAngleDeg)) {
        strErr = QStringLiteral("标定 Mark 的训练框太小了（宽、高至少 4 个像素）");
        return false;
    }
    return commit(
        QStringLiteral("拖标定 Mark 的训练框"),
        [&](Document& docEdit, QString& strWhy) {
            Camera* pCamera = findCamera(docEdit.project, nCameraId);
            if (!pCamera) {
                strWhy = QStringLiteral("相机不存在");
                return false;
            }
            if (!pCamera->jsonCalibMark.isObject()) {
                pCamera->jsonCalibMark = JsonNode::object();
            }
            // 20261203 ZJH 框没动、只有定位点动了 = 人自己把定位点拖到了想要的地方：记下来，以后训练不再替他挪到 Mark 上。
            // 整个框拖走（定位点跟着走）、拖角改大小都不算
            const JsonNode* pBoxOld = pCamera->jsonCalibMark.find(QStringLiteral("box"));
            const JsonNode* pOriginOld = pCamera->jsonCalibMark.find(QStringLiteral("origin"));
            if (pBoxOld && pOriginOld) {
                const bool bBoxSame = std::abs(numOf(pBoxOld, "x") - box.ptCenter.x()) < 1e-9 &&
                                      std::abs(numOf(pBoxOld, "y") - box.ptCenter.y()) < 1e-9 &&
                                      std::abs(numOf(pBoxOld, "w") - box.dW) < 1e-9 &&
                                      std::abs(numOf(pBoxOld, "h") - box.dH) < 1e-9 &&
                                      std::abs(numOf(pBoxOld, "a") - box.dAngleDeg) < 1e-9;
                const bool bOriginMoved = std::abs(numOf(pOriginOld, "x") - box.ptOrigin.x()) > 1e-9 ||
                                          std::abs(numOf(pOriginOld, "y") - box.ptOrigin.y()) > 1e-9;
                if (bBoxSame && bOriginMoved) {
                    pCamera->jsonCalibMark.set(s_strOriginManual, JsonNode::boolean(true));
                }
            }
            pCamera->jsonCalibMark.set(QStringLiteral("box"),
                                       JsonNode::object({{"x", JsonNode::number(box.ptCenter.x())},
                                                         {"y", JsonNode::number(box.ptCenter.y())},
                                                         {"w", JsonNode::number(box.dW)},
                                                         {"h", JsonNode::number(box.dH)},
                                                         {"a", JsonNode::number(box.dAngleDeg)}}));
            pCamera->jsonCalibMark.set(QStringLiteral("origin"),
                                       JsonNode::object({{"x", JsonNode::number(box.ptOrigin.x())},
                                                         {"y", JsonNode::number(box.ptOrigin.y())}}));
            return true;
        },
        strErr, QStringLiteral("calibMarkBox:%1").arg(nCameraId));
}

// 20261126 ZJH 在一张图上找标定 Mark
bool AppController::findCalibMark(const JsonNode& jsonMark, const QMap<QString, QByteArray>& mapModels,
                                  const ShotImages& images, QPointF& ptOut, QString& strWhy, QList<Graphic>* pGraphics,
                                  int* pStatus, double* pAngleDeg) const {
    const auto fail = [&](int nStatus, const QString& strText) {
        if (pStatus) {
            *pStatus = nStatus;
        }
        strWhy = strText;
        return false;
    };
    if (!hasMainModel(mapModels)) {
        return fail(
            tool_status::s_nNotTrained,
            QStringLiteral("标定 Mark 的模板还没训练：到调机的〔标定〕页，把框拖到 Mark 上点〔训练标定 Mark〕"));
    }
    QString strErr;
    const std::unique_ptr<ITool> pTool = m_registry.create(s_strShape, strErr);
    if (!pTool) {
        return fail(tool_status::s_nCalcFailed, QStringLiteral("轮廓匹配用不了（%1），找不了标定 Mark").arg(strErr));
    }
    ToolResult result;
    // 20261126 ZJH 工具接不住的异常（内存不够之类）不能漏出去：生产中这是在工位的工作线程里，漏出去进程就没了、PLC 也收不到回复
    try {
        const ParamSet params(jsonMark.isObject() ? jsonMark : JsonNode::object(), pTool->params(), mapModels);
        const Calib calib;
        const Deadline deadline(5000);
        const QList<ToolRun> listEarlier;
        const ToolContext ctx{images, nullptr, calib, 1, deadline, listEarlier};
        result = pTool->run(ctx, params);
    } catch (const std::exception& ex) {
        qCWarning(lcCore).noquote() << "找标定 Mark 时出了异常：" << ex.what();
        return fail(tool_status::s_nCalcFailed, QStringLiteral("找标定 Mark 时计算出错，细节在日志里"));
    } catch (...) {
        qCWarning(lcCore).noquote() << "找标定 Mark 时出了不认识的异常";
        return fail(tool_status::s_nCalcFailed, QStringLiteral("找标定 Mark 时计算出错"));
    }
    if (pGraphics) {
        *pGraphics = result.listGraphics;
    }
    if (pStatus) {
        *pStatus = result.nStatus;
    }
    if (!result.ok() || !result.pose) {
        // 20261126 ZJH 模板过期（训练框改过没重训）、没训练：说到哪去训练
        if (result.nStatus == tool_status::s_nNotTrained) {
            return fail(result.nStatus,
                        QStringLiteral("标定 Mark 的模板要重新训练（%1）：到调机的〔标定〕页点〔训练标定 Mark〕")
                            .arg(result.strReason));
        }
        return fail(result.ok() ? tool_status::s_nNotFound : result.nStatus,
                    QStringLiteral("没找到标定 Mark（%1）")
                        .arg(result.strReason.isEmpty() ? toolStatusText(result.nStatus) : result.strReason));
    }
    ptOut = QPointF(result.pose->dX, result.pose->dY);
    if (pAngleDeg) {
        *pAngleDeg = result.pose->dAngleDeg;  // 20261126 ZJH Mark 在图里的角度
    }
    return true;
}

// 20261126 ZJH 标定页的图上重新找一遍 Mark、画出来
void AppController::showCalibMark(int nCameraId) {
    const Camera* pCamera = doc() ? findCamera(doc()->project, nCameraId) : nullptr;
    const CalibView view = calibView(nCameraId);
    if (!pCamera || view.frame.isNull() || calibMarkState(nCameraId) != MarkState::Trained) {
        return;
    }
    QPointF ptMark;
    QString strWhy;
    QList<Graphic> listGraphics;
    const bool bFound = findCalibMark(pCamera->jsonCalibMark, calibModelsOf(*doc(), nCameraId), {view.frame}, ptMark,
                                      strWhy, &listGraphics, nullptr);
    setCalibView(nCameraId, view.frame, listGraphics,
                 bFound ? QStringLiteral("这张图上找到了标定 Mark：(%1, %2) 像素")
                              .arg(ptMark.x(), 0, 'f', 2)
                              .arg(ptMark.y(), 0, 'f', 2)
                        : strWhy);
}

// 20261203 ZJH 模板轮廓（训练图坐标，轮廓匹配训练时存的那份）外接框的正中；没有轮廓（按灰度认的模板）返回空
std::optional<QPointF> AppController::contourCenterOf(const QMap<QString, QByteArray>& mapModels) {
    double dMinX = 0, dMinY = 0, dMaxX = 0, dMaxY = 0;  // 20261203 ZJH 所有轮廓点的范围
    bool bAny = false;                                  // 20261203 ZJH 有没有点
    for (const QList<QPointF>& listLine : decodePolylines(mapModels.value(QStringLiteral("tcf")))) {
        for (const QPointF& pt : listLine) {
            // 20261203 ZJH 第一个点起头，后面的往外撑
            dMinX = bAny ? std::min(dMinX, pt.x()) : pt.x();
            dMaxX = bAny ? std::max(dMaxX, pt.x()) : pt.x();
            dMinY = bAny ? std::min(dMinY, pt.y()) : pt.y();
            dMaxY = bAny ? std::max(dMaxY, pt.y()) : pt.y();
            bAny = true;
        }
    }
    if (!bAny) {
        return std::nullopt;  // 20261203 ZJH 没有轮廓
    }
    return QPointF((dMinX + dMaxX) / 2.0, (dMinY + dMaxY) / 2.0);  // 20261203 ZJH 外接框的正中
}

// 20261126 ZJH 训练 Mark 模板
bool AppController::trainCalibMark(QString& strErr) {
    const int nCameraId = calibCameraId();
    const Camera* pCamera = doc() ? findCamera(doc()->project, nCameraId) : nullptr;
    if (!pCamera) {
        strErr = QStringLiteral("方案里还没有相机");
        return false;
    }
    if (m_bRunning) {
        strErr = QStringLiteral("生产中不能训练标定 Mark，先停止");
        return false;
    }
    const CalibView view = calibView(nCameraId);
    if (view.frame.isNull()) {
        strErr = QStringLiteral("还没有图：先把标定 Mark 走到视野里，点〔抓一帧〕");
        return false;
    }
    const std::unique_ptr<ITool> pTool = m_registry.create(s_strShape, strErr);
    if (!pTool) {
        strErr = QStringLiteral("轮廓匹配用不了（%1），训练不了标定 Mark").arg(strErr);
        return false;
    }
    // 20261126 ZJH 框没存过：用图中间那个缺省框（界面上画的就是它）
    const MarkBox box = calibMarkBox(nCameraId);
    JsonNode jsonMark = pCamera->jsonCalibMark.isObject() ? pCamera->jsonCalibMark : JsonNode::object();
    jsonMark.set(QStringLiteral("box"), JsonNode::object({{"x", JsonNode::number(box.ptCenter.x())},
                                                          {"y", JsonNode::number(box.ptCenter.y())},
                                                          {"w", JsonNode::number(box.dW)},
                                                          {"h", JsonNode::number(box.dH)},
                                                          {"a", JsonNode::number(box.dAngleDeg)}}));
    jsonMark.set(QStringLiteral("origin"), JsonNode::object({{"x", JsonNode::number(box.ptOrigin.x())},
                                                             {"y", JsonNode::number(box.ptOrigin.y())}}));
    JsonNode jsonTrained;
    QMap<QString, QByteArray> mapTrained;
    try {
        ParamSet params(jsonMark, pTool->params(), calibModelsOf(*doc(), nCameraId));
        const ShotImages images{view.frame};
        const Calib calib;
        const Deadline deadline(30000);
        const QList<ToolRun> listEarlier;
        const ToolContext ctx{images, nullptr, calib, 1, deadline, listEarlier};
        const ToolResult result = pTool->train(ctx, params);
        if (!result.ok()) {
            strErr = QStringLiteral("标定 Mark 没训练成：%1")
                         .arg(result.strReason.isEmpty() ? toolStatusText(result.nStatus) : result.strReason);
            return false;
        }
        jsonTrained = params.stored();
        mapTrained = params.models();
    } catch (const std::exception& ex) {
        qCWarning(lcCore).noquote() << "训练标定 Mark 时出了异常：" << ex.what();
        strErr = QStringLiteral("标定 Mark 没训练成：计算出错，细节在日志里");
        return false;
    } catch (...) {
        strErr = QStringLiteral("标定 Mark 没训练成：计算出错");
        return false;
    }
    if (!hasMainModel(mapTrained)) {
        strErr = QStringLiteral("标定 Mark 没训练成：没有生成模板");
        return false;
    }
    // 20261203 ZJH 定位点自动放到 Mark 上（待确认 W15）：定位点缺省在训练框正中，框画得比 Mark 大、Mark 不在正中时
    // 它离 Mark 有几十上百个像素；找到的角度差零点零几度，乘上这段距离就是零点几个像素，算进标定旋转点的残差里
    // （真相机拍屏联调时定位点离 Mark 两百多像素、角度差 0.07°，合 0.3 像素）。离轮廓越近的点定得越准，放到模板轮廓外接框的正中。
    // 标定 Mark 上跟踪哪个点对标定结果没影响（九点标定只留线性部分，对位标定、手眼标定任意一个跟着平台动的点都行），
    // 所以可以替人挪；人单独拖过定位点的不动。轮廓匹配的定位点训练以后挪不用重新训练
    bool bOriginPlaced = false;  // 20261203 ZJH 这次替人挪了定位点
    {
        // 20261203 ZJH 人单独拖过定位点没有：看方案里这台相机原来存的（训练不会动这一项，这里照样带到新存的里面）
        const JsonNode* pManual = pCamera->jsonCalibMark.find(s_strOriginManual);
        const bool bManual = pManual && pManual->isBool() && pManual->toBool();
        if (bManual) {
            jsonTrained.set(s_strOriginManual, JsonNode::boolean(true));
        }
        const std::optional<QPointF> optBody = bManual ? std::nullopt : contourCenterOf(mapTrained);
        if (optBody && std::hypot(optBody->x() - box.ptOrigin.x(), optBody->y() - box.ptOrigin.y()) > 0.01) {
            jsonTrained.set(QStringLiteral("origin"), JsonNode::object({{"x", JsonNode::number(optBody->x())},
                                                                        {"y", JsonNode::number(optBody->y())}}));
            bOriginPlaced = true;
        }
    }
    if (!commit(
            QStringLiteral("训练标定 Mark"),
            [&](Document& docEdit, QString& strWhy) {
                Camera* pEdit = findCamera(docEdit.project, nCameraId);
                if (!pEdit) {
                    strWhy = QStringLiteral("相机不存在");
                    return false;
                }
                pEdit->jsonCalibMark = jsonTrained;
                // 20261126 ZJH 这台相机原来的模板文件先去掉，再放新的。内容为空的条目是工具在说“这个文件不要了”，不存
                const QString strPrefix = QStringLiteral("camera%1.").arg(nCameraId);
                for (auto it = docEdit.mapCalibModels.begin(); it != docEdit.mapCalibModels.end();) {
                    it = it.key().startsWith(strPrefix) ? docEdit.mapCalibModels.erase(it) : std::next(it);
                }
                for (auto it = mapTrained.cbegin(); it != mapTrained.cend(); ++it) {
                    if (!it.value().isEmpty()) {
                        docEdit.mapCalibModels.insert(calibModelFileName(nCameraId, it.key()), it.value());
                    }
                }
                return true;
            },
            strErr)) {
        return false;
    }
    showCalibMark(nCameraId);
    // 20261203 ZJH 定位点被挪过：在图下面那句话里说一声（人看见定位点跳了知道是怎么回事）
    if (bOriginPlaced) {
        const CalibView viewNow = calibView(nCameraId);
        setCalibView(nCameraId, viewNow.frame, viewNow.listGraphics,
                     viewNow.strNote + QStringLiteral("；定位点已自动放到 Mark 上（要换地方可以自己拖）"));
    }
    return true;
}

// ================================================================ 标定方式、标定板

bool AppController::setCameraCalibMethod(int nCameraId, const QString& strMethod, QString& strErr) {
    if (!methodKnown(strMethod)) {
        strErr = QStringLiteral("标定方式只认：PLC 九点、棋盘格、圆点、HALCON 标定板");
        return false;
    }
    return commit(
        QStringLiteral("改标定方式"),
        [&](Document& docEdit, QString& strWhy) {
            Camera* pCamera = findCamera(docEdit.project, nCameraId);
            if (!pCamera) {
                strWhy = QStringLiteral("相机不存在");
                return false;
            }
            pCamera->strCalibMethod = strMethod;
            return true;
        },
        strErr);
}

bool AppController::setCameraBoardPitch(int nCameraId, double dPitchMm, QString& strErr) {
    if (!std::isfinite(dPitchMm) || dPitchMm < 0 || dPitchMm > 1000) {
        strErr = QStringLiteral("标定板相邻两点的间距要在 0 ~ 1000 mm 之间");
        return false;
    }
    return commit(
        QStringLiteral("改标定板的间距"),
        [&](Document& docEdit, QString& strWhy) {
            Camera* pCamera = findCamera(docEdit.project, nCameraId);
            if (!pCamera) {
                strWhy = QStringLiteral("相机不存在");
                return false;
            }
            pCamera->dBoardPitchMm = dPitchMm;
            return true;
        },
        strErr, QStringLiteral("boardPitch:%1").arg(nCameraId));
}

QStringList AppController::plateFiles() const {
    return halconPlateFiles();
}

bool AppController::setCameraPlateFile(int nCameraId, const QString& strPlateFile, QString& strErr) {
    // 20261126 ZJH 只收 HALCON 的 calib 目录下有的（空 = 还没选）
    if (!strPlateFile.isEmpty() && !halconPlateFiles().contains(strPlateFile)) {
        strErr = QStringLiteral("标定板的描述文件 %1 不在 HALCON 的 calib 目录里").arg(strPlateFile);
        return false;
    }
    return commit(
        QStringLiteral("选标定板的描述文件"),
        [&](Document& docEdit, QString& strWhy) {
            Camera* pCamera = findCamera(docEdit.project, nCameraId);
            if (!pCamera) {
                strWhy = QStringLiteral("相机不存在");
                return false;
            }
            pCamera->strPlateFile = strPlateFile;
            return true;
        },
        strErr);
}

// 20261202 ZJH 做相机映射用哪种标定片、两台相机的图怎么对应
bool AppController::setCameraMapSetup(int nCameraId, const QString& strBoard, const QString& strRelation,
                                      QString& strErr) {
    // 20261202 ZJH 评审改：片只在换了的时候查——方案是从别的电脑拷来的、那块板的描述文件这台电脑上没有时，
    // 光改对应关系不该被拦（真做映射时找不到描述文件会明确失败）
    const Camera* pNow = doc() ? findCamera(doc()->project, nCameraId) : nullptr;
    const bool bBoardChanged = !pNow || pNow->strMapBoard != strBoard;
    if (bBoardChanged && !strBoard.isEmpty() && strBoard != QStringLiteral("chess") &&
        strBoard != QStringLiteral("dots") && !halconPlateFiles().contains(strBoard)) {
        strErr = QStringLiteral("标定片只认棋盘格、圆点片，或者 HALCON 的 calib 目录里的标定板描述文件（%1 不在里面）")
                     .arg(strBoard);
        return false;
    }
    bool bKnown = false;
    orient::fromName(strRelation, &bKnown);
    if (!bKnown) {
        strErr = QStringLiteral("“两台相机的图怎么对应”只认一样、左右相反、上下相反、转了 180°");
        return false;
    }
    return commit(
        QStringLiteral("选相机映射的标定片"),
        [&](Document& docEdit, QString& strWhy) {
            Camera* pCamera = findCamera(docEdit.project, nCameraId);
            if (!pCamera) {
                strWhy = QStringLiteral("相机不存在");
                return false;
            }
            pCamera->strMapBoard = strBoard;
            pCamera->strMapRelation = strRelation;
            return true;
        },
        strErr, QStringLiteral("cameraMapSetup:%1").arg(nCameraId));
}

// 20261202 ZJH 相机映射：选中的相机和来源相机各抓一张同一块标定片，算映射、存进方案
bool AppController::mapCameraFrom(int nFromCameraId, QString& strErr) {
    const int nCameraId = calibCameraId();
    const Camera* pCamera = doc() ? findCamera(doc()->project, nCameraId) : nullptr;
    const Camera* pFrom = doc() ? findCamera(doc()->project, nFromCameraId) : nullptr;
    if (!pCamera) {
        strErr = QStringLiteral("方案里还没有相机");
        return false;
    }
    if (!pFrom || nFromCameraId == nCameraId) {
        strErr = QStringLiteral("先选从哪台相机映射（要选另一台、做过对位标定的相机）");
        return false;
    }
    if (m_bRunning) {
        strErr = QStringLiteral("生产中不能做相机映射，先停止");
        return false;
    }
    if (pCamera->strMapBoard.isEmpty()) {
        strErr = QStringLiteral("先选两台相机一起拍的是哪种标定片");
        return false;
    }
    // 20261202 ZJH 评审改：级别不够、方案锁着的先说，别等两台相机抓完图、找完板才被拒
    if (!can(UserLevel::Engineer, strErr)) {
        return false;
    }
    if (projectLocked() && !m_bProjectUnlocked && level() < UserLevel::Admin) {
        strErr = QStringLiteral("方案锁了：这一步要改方案结构，先点顶栏〔解锁方案〕输方案口令");
        return false;
    }
    // 20261202 ZJH 镜头畸变开着的相机取到的图是去过畸变的，映射照这样的图做；两台各抓一张（板不动，先后拍没关系）
    Frame frameFrom, frameSelf;
    QString strGrab;
    if (!grabCalibFrame(nFromCameraId, frameFrom, strGrab)) {
        strErr = QStringLiteral("%1 没抓到图：%2").arg(pFrom->strName, strGrab);
        return false;
    }
    if (!grabCalibFrame(nCameraId, frameSelf, strGrab)) {
        strErr = QStringLiteral("%1 没抓到图：%2").arg(pCamera->strName, strGrab);
        return false;
    }
    CameraMap map;
    map.nFromCameraId = nFromCameraId;
    map.strTime = QDateTime::currentDateTime().toString(Qt::ISODate);
    QList<QPointF> listSelfPx, listFromPx;
    // 20261202 ZJH 两张图上配上的各对点：第一对画大一圈、标黄——两张图上黄的那个该是片上的同一个点，给人核对
    // （方阵板、棋盘格、圆点片认不出正反，“两台相机的图怎么对应”选错了软件看不出来，只有人看得出）
    const auto marksOf = [](const QList<QPointF>& listPx, int nImageWidth) {
        QList<Graphic> listMarks;
        for (const QPointF& pt : listPx) {
            Graphic mark;
            mark.pt1 = pt;
            mark.dRadius = 4;
            mark.bOk = true;
            listMarks << mark;
        }
        if (!listPx.isEmpty()) {
            // 20261202 ZJH 核对点（第一对）：黄圈加两个字，画在最后盖在别的点上面；圈的大小跟着图走，缩小了也看得见
            Graphic ring;
            ring.eKind = Graphic::Kind::Circle;
            ring.pt1 = listPx.first();
            ring.dRadius = std::max(12.0, nImageWidth / 50.0);
            ring.bWarn = true;
            Graphic label;
            label.eKind = Graphic::Kind::Text;
            label.pt1 = listPx.first() + QPointF(ring.dRadius * 1.2, -ring.dRadius * 1.2);
            label.strText = QStringLiteral("核对点");
            label.bWarn = true;
            listMarks << ring << label;
        }
        return listMarks;
    };
    QString strSolve;
    QElapsedTimer timerSolve;  // 20261202 ZJH 找板、算映射用了多久（记日志）
    timerSolve.start();
    const bool bSolved = solveCameraMap(frameSelf.image, frameFrom.image, pCamera->strMapBoard, pCamera->strMapRelation,
                                        pCamera->dCalibMaxResPx, map, &listSelfPx, &listFromPx, strSolve);
    qCInfo(lcCore).noquote() << "相机映射：两张图上找标定板、算映射用了" << timerSolve.elapsed() << "ms";
    if (!bSolved) {
        // 20261202 ZJH 没成：两台相机刚抓的图都放到标定页上给人看，原来的映射不动
        strErr = QStringLiteral("相机映射没做成（%1 ← %2）：%3").arg(pCamera->strName, pFrom->strName, strSolve);
        setCalibView(nFromCameraId, frameFrom, {}, strErr);
        setCalibView(nCameraId, frameSelf, {}, strErr);
        m_mapBoardPoints.remove(nCameraId);
        m_mapBoardPoints.remove(nFromCameraId);
        return false;
    }
    const QString strFromName = pFrom->strName;
    const QString strSelfName = pCamera->strName;
    if (!commit(
            QStringLiteral("做相机映射"),
            [&](Document& docEdit, QString& strWhy) {
                Camera* pEdit = findCamera(docEdit.project, nCameraId);
                if (!pEdit) {
                    strWhy = QStringLiteral("相机不存在");
                    return false;
                }
                pEdit->alignMap = map;
                return true;
            },
            strErr)) {
        return false;
    }
    // 20261202 ZJH 评审改：靠了“两台相机的图”那一项配的（方阵板、棋盘格、圆点片）才叫人去改它；
    // 六角圆点板自己认得出正反，核对点只是给人看一眼
    const QString strNote =
        QStringLiteral(
            "相机映射（%1 ← %2）：用了标定片上 %3 个点，残差 RMS %4、最大 %5 像素。"
            "两张图上黄圈圈住的“核对点”该是片上的同一个点%6")
            .arg(strSelfName, strFromName)
            .arg(map.nPoints)
            .arg(map.dRmsPx, 0, 'f', 3)
            .arg(map.dMaxPx, 0, 'f', 3)
            .arg(map.strRelation.isEmpty()
                     ? QString()
                     : QStringLiteral("，不是的话先看片摆正没有，再改“两台相机的图”那一项重做一次"));
    // 20261202 ZJH 评审改：图上的点、那句话带着这次映射的时间——撤销了、清掉了就不画、不写（同标定板标定的做法）
    setCalibView(nFromCameraId, frameFrom, marksOf(listFromPx, frameFrom.image.width()), strNote, map.strTime);
    setCalibView(nCameraId, frameSelf, marksOf(listSelfPx, frameSelf.image.width()), strNote, map.strTime);
    m_mapBoardPoints.remove(nCameraId);
    m_mapBoardPoints.remove(nFromCameraId);
    logOp(QStringLiteral("做相机映射（%1 ← %2，%3 个点，RMS %4 像素）")
              .arg(strSelfName, strFromName)
              .arg(map.nPoints)
              .arg(map.dRmsPx, 0, 'f', 3));
    Q_EMIT toast(strNote);
    return true;
}

// 20261202 ZJH 清掉相机映射
bool AppController::clearCameraMap(int nCameraId, QString& strErr) {
    return commit(
        QStringLiteral("清掉相机映射"),
        [&](Document& docEdit, QString& strWhy) {
            Camera* pCamera = findCamera(docEdit.project, nCameraId);
            if (!pCamera) {
                strWhy = QStringLiteral("相机不存在");
                return false;
            }
            pCamera->alignMap = CameraMap{};
            return true;
        },
        strErr);
}

// 20261126 ZJH 标定板标定
bool AppController::runBoardCalib(QString& strErr) {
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
    const QString strKind = pCamera->strCalibMethod;
    const bool bPlate = strKind == QStringLiteral("plate");  // 20261126 ZJH HALCON 标定板
    if (!bPlate && strKind != QStringLiteral("chess") && strKind != QStringLiteral("dots")) {
        strErr = QStringLiteral("标定方式先选棋盘格、圆点或 HALCON 标定板");
        return false;
    }
    if (bPlate && pCamera->strPlateFile.isEmpty()) {
        strErr = QStringLiteral("先选标定板的描述文件（和手上的板对应的那个）");
        return false;
    }
    if (!bPlate && pCamera->dBoardPitchMm <= 0) {
        strErr = strKind == QStringLiteral("chess") ? QStringLiteral("先填棋盘格一格的边长（mm）")
                                                    : QStringLiteral("先填相邻两个圆点的圆心距（mm）");
        return false;
    }
    const CalibView view = calibView(nCameraId);
    if (view.frame.isNull()) {
        strErr = QStringLiteral("还没有图：把标定板放进视野、放平，点〔抓一帧〕");
        return false;
    }
    QList<boardcalib::GridPoint> listGrid;
    BoardCalib calib;
    const QString strTime = QDateTime::currentDateTime().toString(Qt::ISODate);
    // 20261126 ZJH 没成时把找到的点画出来给人看（红的），写原因；原来的结果不动
    const auto showFailed = [&](const QList<QPointF>& listFoundPx) {
        QList<Graphic> listFound;
        for (const QPointF& pt : listFoundPx) {
            Graphic mark;
            mark.pt1 = pt;
            mark.dRadius = 4;
            mark.bOk = false;
            listFound << mark;
        }
        setCalibView(nCameraId, view.frame, listFound, strErr);
    };
    if (bPlate) {
        // 20261126 ZJH HALCON 标定板：板上每个点是哪一个、在板上什么位置由 HALCON 认出来，直接拟合
        if (!findHalconPlate(view.frame.image, pCamera->strPlateFile, listGrid, strErr)) {
            showFailed({});
            return false;
        }
        if (!boardcalib::fitPlate(listGrid, pCamera->strPlateFile, strTime, calib, strErr)) {
            QList<QPointF> listFoundPx;
            for (const boardcalib::GridPoint& point : std::as_const(listGrid)) {
                listFoundPx << point.ptPx;
            }
            showFailed(listFoundPx);
            return false;
        }
    } else {
        // 20261126 ZJH 同一张图按几种找法各找一遍（棋盘格几档阈值、圆点两种极性），挑排进格子最多、各项核对都过的那一组
        QList<QList<QPointF>> listCandidates;
        if (!findBoardCandidates(view.frame.image, strKind, listCandidates, strErr)) {
            showFailed({});
            return false;
        }
        if (!boardcalib::solveBoard(listCandidates, pCamera->dBoardPitchMm, strKind, strTime, calib, listGrid,
                                    strErr)) {
            // 20261126 ZJH 找到了点但不能用（排不成格子、核对没过）
            QList<QPointF> listMost;
            for (const QList<QPointF>& listOne : std::as_const(listCandidates)) {
                if (listOne.size() > listMost.size()) {
                    listMost = listOne;
                }
            }
            showFailed(listMost);
            return false;
        }
    }
    if (!commit(
            QStringLiteral("标定板标定"),
            [&](Document& docEdit, QString& strWhy) {
                Camera* pEdit = findCamera(docEdit.project, nCameraId);
                if (!pEdit) {
                    strWhy = QStringLiteral("相机不存在");
                    return false;
                }
                pEdit->board = calib;
                // 20261126 ZJH 像素当量跟着改：用这台相机的拍照位换毫米就用它（做过九点标定的相机按九点的算，待确认 374）
                pEdit->dMmPerPxX = calib.dMmPerPxX;
                pEdit->dMmPerPxY = calib.dMmPerPxY;
                return true;
            },
            strErr)) {
        return false;
    }
    // 20261126 ZJH 图上画：每个点一个十字，差得多的（超过 RMS 的 3 倍、且超过 0.5 像素）标黄
    QList<Graphic> listGraphics;
    for (const boardcalib::GridPoint& point : std::as_const(listGrid)) {
        Graphic mark;
        mark.pt1 = point.ptPx;
        mark.dRadius = 5;
        mark.bWarn = point.dResPx > 3 * calib.dRmsPx && point.dResPx > 0.5;
        listGraphics << mark;
    }
    m_mapBoardPoints.insert(nCameraId, {calib.strTime, listGrid});
    setCalibView(
        nCameraId, view.frame, listGraphics,
        bPlate ? QStringLiteral("认出标定板 %1 上的 %2 个点").arg(calib.strPlate).arg(calib.nPoints)
               : QStringLiteral("找到 %1 个点（%2 列 × %3 行）").arg(calib.nPoints).arg(calib.nCols).arg(calib.nRows),
        calib.strTime);
    Q_EMIT toast(QStringLiteral("标定板标定好了：X %1、Y %2 mm/像素，残差 RMS %3 像素")
                     .arg(calib.dMmPerPxX, 0, 'f', 6)
                     .arg(calib.dMmPerPxY, 0, 'f', 6)
                     .arg(calib.dRmsPx, 0, 'f', 3));
    return true;
}

// 20261126 ZJH 上一次标定板标定用到的点：只在它还是方案里那一次的结果时给（撤销了、清掉了、重开了就没有）
QList<boardcalib::GridPoint> AppController::boardPoints(int nCameraId) const {
    const Camera* pCamera = doc() ? findCamera(doc()->project, nCameraId) : nullptr;
    const auto it = m_mapBoardPoints.constFind(nCameraId);
    if (!pCamera || it == m_mapBoardPoints.cend() || !pCamera->board.isValid() || it->first != pCamera->board.strTime) {
        return {};
    }
    return it->second;
}

bool AppController::clearBoardCalib(int nCameraId, QString& strErr) {
    return commit(
        QStringLiteral("清掉标定板标定"),
        [&](Document& docEdit, QString& strWhy) {
            Camera* pCamera = findCamera(docEdit.project, nCameraId);
            if (!pCamera) {
                strWhy = QStringLiteral("相机不存在");
                return false;
            }
            // 20261126 ZJH 像素当量还是标定板标的那个数才一起清；后来手改过的留着
            if (pCamera->dMmPerPxX == pCamera->board.dMmPerPxX && pCamera->dMmPerPxY == pCamera->board.dMmPerPxY) {
                pCamera->dMmPerPxX = 0;
                pCamera->dMmPerPxY = 0;
            }
            pCamera->board = BoardCalib{};
            return true;
        },
        strErr);
}

}  // namespace gw
