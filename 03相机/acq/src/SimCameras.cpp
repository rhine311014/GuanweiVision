// 20261119 ZJH 模拟相机实现
#include "gw/acq/SimCameras.h"

#include <cstring>
#include "gw/acq/AlignSimCam.h"
#include "gw/acq/FilmSim.h"
#include "gw/acq/HikCamera.h"

#include <QCollator>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <cmath>

#include "gw/acq/ImageFile.h"

namespace gw {

namespace {

// 20261126 ZJH 图片类帧的重出记号前缀：后面跟文件名
const QString s_strReplayFile = QStringLiteral("file:");

// 20261119 ZJH 按倍率改亮度：返回新图（倍率为 1 时原样返回、不拷像素）
Image scaleBrightness(const Image& img, double dFactor) {
    // 20261119 ZJH 倍率 1 或非 8 位图：不处理
    if (std::abs(dFactor - 1.0) < 1e-9 || (img.format() != PixelFormat::Mono8 && img.format() != PixelFormat::Rgb8)) {
        return img;
    }
    const int nBytes = img.format() == PixelFormat::Mono8 ? img.width() : img.width() * 3;  // 20261119 ZJH 每行有效字节
    return Image::create(img.width(), img.height(), img.format(), [&](int, uchar* pPixels, qsizetype nStride) {
        for (int nRow = 0; nRow < img.height(); ++nRow) {
            const uchar* pSrc = img.constScanLine(nRow);
            uchar* pDst = pPixels + nRow * nStride;
            for (int i = 0; i < nBytes; ++i) {
                pDst[i] = static_cast<uchar>(std::clamp(std::lround(pSrc[i] * dFactor), 0L, 255L));
            }
        }
    });
}

}  // namespace

// ================================================================ SimCamera

SimCamera::SimCamera(int nCameraId) : m_nCameraId(nCameraId) {}

SimCamera::~SimCamera() {
    stop();  // 20261119 ZJH 停连续线程，回调不会在析构后再来
}

// 20261119 ZJH 打开
bool SimCamera::open(QString& strErr) {
    // 20261119 ZJH 子类检查（文件夹存在等）
    if (!onOpen(strErr)) {
        return false;
    }
    m_bOpen = true;
    m_bConnected = true;
    return true;
}

// 20261119 ZJH 关闭
void SimCamera::close() {
    stop();
    m_bOpen = false;
}

// 20261119 ZJH 改触发方式：采集中不能改
bool SimCamera::setTriggerMode(TriggerMode eMode, QString& strErr) {
    if (m_bStarted) {
        strErr = QStringLiteral("相机 %1 正在采集，先停止再改触发方式").arg(m_nCameraId);
        return false;
    }
    m_eMode = eMode;
    return true;
}

// 20261119 ZJH 曝光
bool SimCamera::setExposureUs(double dUs, QString& strErr) {
    // 20261119 ZJH 曝光必须为正、有限
    if (!(dUs > 0) || !std::isfinite(dUs)) {
        strErr = QStringLiteral("曝光应大于 0");
        return false;
    }
    m_dExposureUs = dUs;
    return true;
}

// 20261119 ZJH 增益
bool SimCamera::setGainDb(double dDb, QString& strErr) {
    // 20261119 ZJH 范围 0~48 dB，与常见工业相机一致
    if (!(dDb >= 0 && dDb <= 48)) {
        strErr = QStringLiteral("增益应在 0 到 48 dB 之间");
        return false;
    }
    m_dGainDb = dDb;
    return true;
}

// 20261119 ZJH 亮度倍率
double SimCamera::brightnessFactor() const {
    return (m_dExposureUs.load() / s_dReferenceExposureUs) * std::pow(10.0, m_dGainDb.load() / 20.0);
}

// 20261119 ZJH 开始采集
bool SimCamera::start(QString& strErr) {
    // 20261119 ZJH 没打开
    if (!m_bOpen) {
        strErr = QStringLiteral("相机 %1 还没打开").arg(m_nCameraId);
        return false;
    }
    // 20261119 ZJH 已在采集：不重复开
    if (m_bStarted) {
        return true;
    }
    m_bStarted = true;
    // 20261119 ZJH 连续模式起一个出帧线程
    if (m_eMode == TriggerMode::Continuous) {
        {
            std::lock_guard<std::mutex> lock(m_mutexLoop);
            m_bLoopStop = false;
        }
        m_threadContinuous = std::thread([this] { continuousLoop(); });
    }
    return true;
}

// 20261119 ZJH 停止采集
void SimCamera::stop() {
    m_bStarted = false;
    {
        std::lock_guard<std::mutex> lock(m_mutexLoop);
        m_bLoopStop = true;  // 20261119 ZJH 让连续线程退出
    }
    m_cvLoop.notify_all();
    // 20261119 ZJH 等连续线程结束
    if (m_threadContinuous.joinable()) {
        m_threadContinuous.join();
    }
}

// 20261119 ZJH 软触发
bool SimCamera::trigger(QString& strErr) {
    // 20261119 ZJH 不是软触发模式
    if (m_eMode != TriggerMode::Software) {
        strErr = QStringLiteral("相机 %1 不是软触发模式").arg(m_nCameraId);
        return false;
    }
    // 20261119 ZJH 软触发不要求先 start：模拟相机打开即可触发
    return produceAndDeliver(strErr);
}

// 20261126 ZJH 下一帧重出指定的那一帧（空 = 取消）
void SimCamera::setReplayNext(const QString& strReplay) {
    std::lock_guard<std::mutex> lock(m_mutexReplay);
    m_strReplayNext = strReplay;
}

// 20261126 ZJH 取走“下一帧重出哪一帧”的请求
QString SimCamera::takeReplayNext() {
    std::lock_guard<std::mutex> lock(m_mutexReplay);
    QString strReplay;
    strReplay.swap(m_strReplayNext);
    return strReplay;  // 20261126 ZJH 空 = 照常出
}

// 20261119 ZJH 模拟硬触发
bool SimCamera::simulateHardwareTrigger(QString& strErr) {
    // 20261119 ZJH 只有硬触发模式且已开始采集时才出帧（真相机也是这样）
    if (m_eMode != TriggerMode::Hardware || !m_bStarted) {
        strErr = QStringLiteral("相机 %1 不在硬触发采集状态").arg(m_nCameraId);
        return false;
    }
    return produceAndDeliver(strErr);
}

// 20261119 ZJH 模拟掉线
void SimCamera::simulateDisconnect() {
    m_bConnected = false;
    emitEvent(CameraEvent::Disconnected, QStringLiteral("相机 %1 掉线").arg(m_nCameraId));
}

// 20261119 ZJH 模拟重连
void SimCamera::simulateReconnect() {
    m_bConnected = true;
    emitEvent(CameraEvent::Reconnected, QStringLiteral("相机 %1 重新连上").arg(m_nCameraId));
}

// 20261119 ZJH 设帧回调
void SimCamera::setFrameCallback(FrameCallback fnFrame) {
    std::lock_guard<std::mutex> lock(m_mutexCallback);
    m_fnFrame = std::move(fnFrame);
}

// 20261119 ZJH 设事件回调
void SimCamera::setEventCallback(EventCallback fnEvent) {
    std::lock_guard<std::mutex> lock(m_mutexCallback);
    m_fnEvent = std::move(fnEvent);
}

// 20261119 ZJH 发事件
void SimCamera::emitEvent(CameraEvent eEvent, const QString& strReason) {
    EventCallback fnEvent;  // 20261119 ZJH 锁内取出，锁外调用，回调里可以再设回调
    {
        std::lock_guard<std::mutex> lock(m_mutexCallback);
        fnEvent = m_fnEvent;
    }
    if (fnEvent) {
        fnEvent(eEvent, strReason);
    }
}

// 20261119 ZJH 出一帧并交给回调
bool SimCamera::produceAndDeliver(QString& strErr) {
    // 20261119 ZJH 没打开
    if (!m_bOpen) {
        strErr = QStringLiteral("相机 %1 还没打开").arg(m_nCameraId);
        return false;
    }
    // 20261119 ZJH 掉线
    if (!m_bConnected) {
        strErr = QStringLiteral("相机 %1 掉线").arg(m_nCameraId);
        emitEvent(CameraEvent::GrabFailed, strErr);
        return false;
    }
    Frame frame;  // 20261119 ZJH 本帧
    QString strWhy;
    bool bOk = false;
    {
        std::lock_guard<std::mutex> lock(m_mutexProduce);  // 20261119 ZJH 连续线程和软触发不会同时出图
        m_strReplayOut.clear();                            // 20261126 ZJH 子类没报记号就是这一帧不能重出
        m_strReplayIn = takeReplayNext();                  // 20261126 ZJH 重出的请求在这里取走一次，只管这一次出图
        bOk = produce(frame.image, frame.strSourceName, strWhy);
        frame.strReplay = m_strReplayOut;
        m_strReplayIn.clear();
        // 20261119 ZJH 成功才占一个帧序号；20261124 ZJH 模拟丢帧时多跳几号
        if (bOk) {
            const int nSkip = m_nSkipNext.exchange(0);
            m_nSeq += static_cast<quint64>(nSkip);
            m_nLost += static_cast<quint64>(nSkip);
            frame.nSeq = ++m_nSeq;
            if (nSkip > 0) {
                strWhy = QStringLiteral("相机 %1 丢了 %2 帧（帧号跳号）").arg(m_nCameraId).arg(nSkip);
            }
        }
    }
    // 20261124 ZJH 丢了帧：和海康一样发事件（这一帧本身是好的）
    if (bOk && !strWhy.isEmpty()) {
        emitEvent(CameraEvent::FramesLost, strWhy);
    }
    // 20261119 ZJH 出图失败：发事件（grabOne 靠它结束等待）
    if (!bOk) {
        strErr = strWhy;
        emitEvent(CameraEvent::GrabFailed, strWhy);
        return false;
    }
    frame.dtTime = QDateTime::currentDateTime();
    frame.nCameraId = m_nCameraId;
    frame.dExposureUs = m_dExposureUs;
    FrameCallback fnFrame;  // 20261119 ZJH 锁内取出，锁外调用
    {
        std::lock_guard<std::mutex> lock(m_mutexCallback);
        fnFrame = m_fnFrame;
    }
    if (fnFrame) {
        fnFrame(frame);
    }
    return true;
}

// 20261119 ZJH 连续采集线程：每隔一个间隔出一帧，直到 stop
void SimCamera::continuousLoop() {
    std::unique_lock<std::mutex> lock(m_mutexLoop);
    while (!m_bLoopStop) {
        lock.unlock();
        QString strErr;
        produceAndDeliver(strErr);  // 20261119 ZJH 失败已经发了事件，这里不再处理
        lock.lock();
        // 20261119 ZJH 等一个间隔；stop 会提前唤醒
        m_cvLoop.wait_for(lock, std::chrono::milliseconds(m_nIntervalMs.load()), [this] { return m_bLoopStop; });
    }
}

// ================================================================ FolderCamera

FolderCamera::FolderCamera(int nCameraId, const QString& strFolder, bool bLoop)
    : SimCamera(nCameraId), m_strFolder(strFolder), m_bLoop(bLoop) {}

// 20261119 ZJH 文件列表
QStringList FolderCamera::files() const {
    return m_listFiles;
}

// 20261119 ZJH 打开：文件夹必须存在（可以是空的，取图时再报）
bool FolderCamera::onOpen(QString& strErr) {
    // 20261119 ZJH 文件夹不存在
    if (!QFileInfo(m_strFolder).isDir()) {
        strErr = QStringLiteral("图片文件夹 %1 不存在").arg(QDir::toNativeSeparators(m_strFolder));
        return false;
    }
    rescan();
    m_nNext = 0;
    return true;
}

// 20261119 ZJH 重新列文件：只要图片扩展名，按文件名自然顺序（img2 在 img10 前面）
void FolderCamera::rescan() {
    QStringList listAll = QDir(m_strFolder).entryList(QDir::Files);
    m_listFiles.clear();
    // 20261119 ZJH 非图片文件跳过
    for (const QString& strName : listAll) {
        if (isImageFileName(strName)) {
            m_listFiles << strName;
        }
    }
    QCollator collator;
    collator.setNumericMode(true);  // 20261119 ZJH 数字按大小比较
    std::sort(m_listFiles.begin(), m_listFiles.end(),
              [&](const QString& a, const QString& b) { return collator.compare(a, b) < 0; });
}

// 20261119 ZJH 出一张：读下一张图
bool FolderCamera::produce(Image& imgOut, QString& strSourceName, QString& strErr) {
    // 20261119 ZJH 列表空：可能是后来才放进图片，再扫一次
    if (m_listFiles.isEmpty()) {
        rescan();
        // 20261119 ZJH 还是空
        if (m_listFiles.isEmpty()) {
            strErr = QStringLiteral("图片文件夹 %1 里没有图片").arg(QDir::toNativeSeparators(m_strFolder));
            return false;
        }
    }
    // 20261126 ZJH 要重出指定的那一张：按文件名再读一遍，回放到第几张不动；文件已经不在了就说原因，不拿别的图顶替
    if (const QString strReplay = replayRequest(); !strReplay.isEmpty()) {
        const QString strFile =
            strReplay.startsWith(s_strReplayFile) ? strReplay.mid(s_strReplayFile.size()) : QString();
        if (strFile.isEmpty() || !m_listFiles.contains(strFile)) {
            strErr = QStringLiteral("图片文件夹 %1 里没有要重出的那张图（%2）")
                         .arg(QDir::toNativeSeparators(m_strFolder), strFile.isEmpty() ? strReplay : strFile);
            return false;
        }
        strSourceName = strFile;
        const Image imgAgain = readImageFile(QDir(m_strFolder).filePath(strFile), strErr);
        // 20261126 ZJH 读不出来（被删了、坏了）：报原因
        if (imgAgain.isNull()) {
            return false;
        }
        imgOut = scaleBrightness(imgAgain, brightnessFactor());
        noteReplay(strReplay);
        return true;
    }
    // 20261119 ZJH 放完了
    if (m_nNext >= m_listFiles.size()) {
        // 20261119 ZJH 不循环：报回放完了
        if (!m_bLoop) {
            strErr = QStringLiteral("图片文件夹回放完了（共 %1 张）").arg(m_listFiles.size());
            return false;
        }
        m_nNext = 0;  // 20261119 ZJH 循环：从头再来
    }
    strSourceName = m_listFiles[m_nNext++];  // 20261119 ZJH 这一张的文件名
    const Image img = readImageFile(QDir(m_strFolder).filePath(strSourceName), strErr);
    // 20261119 ZJH 坏图：报原因，下一次取下一张（不卡在坏图上）
    if (img.isNull()) {
        return false;
    }
    imgOut = scaleBrightness(img, brightnessFactor());
    noteReplay(s_strReplayFile + strSourceName);  // 20261126 ZJH 凭文件名能重出这一张
    return true;
}

// ================================================================ FileCamera

FileCamera::FileCamera(int nCameraId, const QString& strPath) : SimCamera(nCameraId), m_strPath(strPath) {}

// 20261119 ZJH 打开：文件要在，且是认得的图片
bool FileCamera::onOpen(QString& strErr) {
    // 20261119 ZJH 文件不在
    if (!QFileInfo(m_strPath).isFile()) {
        strErr = QStringLiteral("图片 %1 不存在").arg(QDir::toNativeSeparators(m_strPath));
        return false;
    }
    // 20261119 ZJH 不是图片扩展名
    if (!isImageFileName(m_strPath)) {
        strErr = QStringLiteral("%1 不是认得的图片（只认 %2）")
                     .arg(QDir::toNativeSeparators(m_strPath), imageFileSuffixes().join(QStringLiteral("、")));
        return false;
    }
    return true;
}

// 20261119 ZJH 出一张：每次都读这张图
bool FileCamera::produce(Image& imgOut, QString& strSourceName, QString& strErr) {
    strSourceName = QFileInfo(m_strPath).fileName();  // 20261119 ZJH 来源说明：文件名
    // 20261126 ZJH 要重出的不是这张图（别的文件、合成图的记号）：失败并说原因，不拿这张顶替；是这张就照常再读一遍
    if (const QString strReplay = replayRequest();
        !strReplay.isEmpty() && strReplay != s_strReplayFile + strSourceName) {
        strErr = QStringLiteral("相机 %1 出的是图片 %2，不是要重出的那一帧（%3）")
                     .arg(cameraId())
                     .arg(strSourceName, strReplay);
        return false;
    }
    const Image img = readImageFile(m_strPath, strErr);
    // 20261119 ZJH 读不出来（被删了、坏了）：报原因
    if (img.isNull()) {
        return false;
    }
    imgOut = scaleBrightness(img, brightnessFactor());
    noteReplay(s_strReplayFile + strSourceName);  // 20261126 ZJH 凭它能重出（就是再读一遍这张）
    return true;
}

// ================================================================ SynthCamera

SynthCamera::SynthCamera(int nCameraId, const SynthSeries& series) : SimCamera(nCameraId), m_series(series) {}

// 20261119 ZJH 打开：合成图总能打开
bool SynthCamera::onOpen(QString&) {
    return true;
}

// 20261119 ZJH 换预设
void SynthCamera::setPart(const SynthPart& part) {
    m_series.part = part;  // 20261119 ZJH 出图时读，下一张生效（简单赋值，P0 不跨线程改）
}

// 20261119 ZJH 最近一帧的真值
SynthTruth SynthCamera::lastTruth() const {
    std::lock_guard<std::mutex> lock(m_mutexTruth);
    return m_truthLast;
}

// 20261124 ZJH 最近一帧每一件的真值
QList<SynthTruth> SynthCamera::lastTruths() const {
    std::lock_guard<std::mutex> lock(m_mutexTruth);
    return m_listTruthsLast;
}

// 20261119 ZJH 出一张随机件
bool SynthCamera::produce(Image& imgOut, QString& strSourceName, QString& strErr) {
    quint64 nIndex = 0;  // 20261126 ZJH 这一帧画第几件（合成图的内容由种子和它决定）
    bool bBad = false;   // 20261126 ZJH 这一帧是不是强制不良
    // 20261126 ZJH 要重出指定的那一帧：记号是“synth:序号:是否不良”，照它再画一遍；自己出到第几件、“下一件不良”的请求都不动
    if (const QString strReplay = replayRequest(); !strReplay.isEmpty()) {
        const QStringList listParts = strReplay.split(QLatin1Char(':'));
        bool bIndexOk = false;
        nIndex =
            listParts.size() == 3 && listParts[0] == QStringLiteral("synth") ? listParts[1].toULongLong(&bIndexOk) : 0;
        // 20261126 ZJH 记号不是合成图的、序号不对：说原因，不拿别的件顶替
        if (!bIndexOk || nIndex == 0 || (listParts[2] != QStringLiteral("0") && listParts[2] != QStringLiteral("1"))) {
            strErr = QStringLiteral("相机 %1 认不得要重出的那一帧（%2）").arg(cameraId()).arg(strReplay);
            return false;
        }
        bBad = listParts[2] == QStringLiteral("1");
    } else {
        nIndex = ++m_nIndex;
        bBad = m_bBadNext.exchange(false);  // 20261119 ZJH 取走“下一件不良”的请求
    }
    noteReplay(QStringLiteral("synth:%1:%2").arg(nIndex).arg(bBad ? 1 : 0));  // 20261126 ZJH 凭它能重出这一帧
    // 20261124 ZJH 一图多件：“来一件不良”轮流坏在某一件上
    if (m_series.nPieces > 1) {
        const int nBadPiece = bBad ? static_cast<int>(nIndex % m_series.nPieces) + 1 : 0;
        QList<SynthParams> listPieces = synthSeriesMulti(m_series, nIndex, nBadPiece);
        SynthParams base = listPieces.front();
        base.dExposure *= brightnessFactor();  // 20261124 ZJH 曝光、增益按倍率改亮度（整张图）
        QList<SynthTruth> listTruths;
        imgOut = renderSynthMulti(base, listPieces, &listTruths);
        strSourceName = QStringLiteral("合成图 #%1（%2 件）").arg(nIndex).arg(listPieces.size());
        std::lock_guard<std::mutex> lock(m_mutexTruth);
        m_listTruthsLast = listTruths;
        m_truthLast = listTruths.value(0);
        return true;
    }
    SynthParams params = synthSeriesParams(m_series, nIndex, bBad ? std::optional<bool>(true) : std::nullopt);
    params.dExposure *= brightnessFactor();  // 20261119 ZJH 曝光、增益按倍率改亮度
    SynthTruth truth;
    imgOut = renderSynth(params, &truth);
    strSourceName = QStringLiteral("合成图 #%1").arg(nIndex);
    std::lock_guard<std::mutex> lock(m_mutexTruth);
    m_truthLast = truth;
    m_listTruthsLast = {truth};
    return true;
}

// ================================================================ LineScanSimCamera

LineScanSimCamera::LineScanSimCamera(int nCameraId, const SynthPart& part, const Spec& spec)
    : SimCamera(nCameraId), m_spec(spec) {
    // 20261124 ZJH 场景：几趟拼起来那么大；三件，中间那件压在第一、二趟的接缝上（验拼接）
    SynthParams base;
    base.part = part;
    base.nWidth = spec.nPasses * spec.nPassWidth - (spec.nPasses - 1) * spec.nOverlap;
    base.nHeight = spec.nPassLines;
    base.nSeed = static_cast<quint32>(nCameraId);
    QList<SynthParams> listPieces;
    const double dSeam = spec.nPassWidth - spec.nOverlap / 2.0;  // 20261124 ZJH 第一条接缝
    for (const QPointF& pt :
         {QPointF(base.nWidth * 0.16, spec.nPassLines * 0.3), QPointF(dSeam, spec.nPassLines * 0.62),
          QPointF(base.nWidth * 0.8, spec.nPassLines * 0.4)}) {
        SynthParams one = base;
        one.dCenterX = pt.x();
        one.dCenterY = pt.y();
        one.dAngleDeg = 6 * (listPieces.size() - 1);
        listPieces.append(one);
    }
    m_scene = renderSynthMulti(base, listPieces, &m_listTruths);
}

bool LineScanSimCamera::onOpen(QString&) {
    return true;
}

// 20261124 ZJH 出一块：第 p 趟第 b 块
bool LineScanSimCamera::produce(Image& imgOut, QString& strSourceName, QString& strErr) {
    // 20261126 ZJH 线扫是一块接一块往下出的，不会重出指定的一帧：有这种请求就失败，不拿下一块顶替
    if (!replayRequest().isEmpty()) {
        strErr = QStringLiteral("相机 %1 是线扫模拟相机，不能重出指定的一帧").arg(cameraId());
        return false;
    }
    const int nBlocksPerPass = std::max(1, m_spec.nPassLines / m_spec.nBlockLines);  // 20261124 ZJH 一趟几块
    const int nPass = m_nBlock / nBlocksPerPass;
    const int nRow = (m_nBlock % nBlocksPerPass) * m_spec.nBlockLines;
    const int nCol = nPass * (m_spec.nPassWidth - m_spec.nOverlap);
    const int nBpp = bytesPerPixel(m_scene.format());
    imgOut = Image::create(m_spec.nPassWidth, m_spec.nBlockLines, m_scene.format(),
                           [&](int, uchar* pPixels, qsizetype nStride) {
                               for (int y = 0; y < m_spec.nBlockLines; ++y) {
                                   std::memcpy(pPixels + y * nStride, m_scene.constScanLine(nRow + y) + nCol * nBpp,
                                               static_cast<size_t>(m_spec.nPassWidth) * nBpp);
                               }
                           });
    strSourceName = QStringLiteral("线扫第 %1 趟第 %2 块").arg(nPass + 1).arg(m_nBlock % nBlocksPerPass + 1);
    m_nBlock = (m_nBlock + 1) % (nBlocksPerPass * m_spec.nPasses);  // 20261124 ZJH 出完一遍从头再来
    return true;
}

QString lineScanPresetName() {
    return QStringLiteral("线扫 · φ8 小件（3 趟，每趟 1000 行，重叠 50）");
}

// ================================================================ 工厂

std::unique_ptr<ICamera> createCamera(const Camera& cameraCfg, QString& strErr) {
    // 20261123 ZJH 海康相机：来源是序列号
    if (cameraCfg.strKind == QStringLiteral("hik")) {
        HikCamera::Settings settings;
        settings.strSerial = cameraCfg.strSource.trimmed();
        settings.eTrigger =
            cameraCfg.strTrigger == QStringLiteral("hardware") ? TriggerMode::Hardware : TriggerMode::Software;
        settings.strLine = cameraCfg.strLine;
        settings.bRisingEdge = cameraCfg.strEdge != QStringLiteral("falling");
        return std::make_unique<HikCamera>(cameraCfg.nId, settings);
    }
    // 20261119 ZJH 本版本只有模拟相机（20261123 ZJH 和海康相机）
    if (cameraCfg.strKind != QStringLiteral("sim")) {
        strErr = QStringLiteral("%1：本版本不支持相机种类 %2").arg(cameraCfg.strName, cameraCfg.strKind);
        return nullptr;
    }
    static const QString s_strSynthPrefix = QStringLiteral("synth:");  // 20261119 ZJH 合成图来源前缀
    // 20261119 ZJH 合成图
    if (cameraCfg.strSource.startsWith(s_strSynthPrefix)) {
        const QString strPreset = cameraCfg.strSource.mid(s_strSynthPrefix.size());
        // 20261126 ZJH 蓝膜模拟：跟着当前轴位出图
        if (strPreset == filmSimPresetName()) {
            return std::make_unique<FilmSimCamera>(cameraCfg.nId);
        }
        // 20261126 ZJH 对位模拟：跟着平台当前的轴位和角度出图
        if (strPreset == alignSimPresetName()) {
            return std::make_unique<AlignSimCamera>(cameraCfg.nId);
        }
        // 20261124 ZJH 线扫模拟
        if (strPreset == lineScanPresetName()) {
            return std::make_unique<LineScanSimCamera>(cameraCfg.nId, *synthPreset(QStringLiteral("φ8 小件")),
                                                       LineScanSimCamera::Spec{});
        }
        const std::optional<SynthPart> part = synthPreset(strPreset);
        // 20261119 ZJH 预设名不认识
        if (!part) {
            strErr = QStringLiteral("%1：没有合成图预设“%2”（有 %3）")
                         .arg(cameraCfg.strName, strPreset, synthPresetNames().join(QStringLiteral("、")));
            return nullptr;
        }
        SynthSeries series;
        series.part = *part;
        series.nSeed = static_cast<quint32>(cameraCfg.nId);  // 20261119 ZJH 每台相机一个种子，可复现
        series.nPieces = synthPresetPieces(strPreset);       // 20261124 ZJH 一图多件的预设
        // 20261124 ZJH 一图多件：转角放到 ±10°，一成反面（正反检测调机用）
        if (series.nPieces > 1) {
            series.dAngleRange = 10;
            series.dFlipRatio = 0.1;
        }
        return std::make_unique<SynthCamera>(cameraCfg.nId, series);
    }
    // 20261119 ZJH 来源为空
    if (cameraCfg.strSource.trimmed().isEmpty()) {
        strErr = QStringLiteral("%1：还没设图片或图片文件夹").arg(cameraCfg.strName);
        return nullptr;
    }
    // 20261119 ZJH 单张图片：已有的文件，或者（文件还不在时）看扩展名
    const QFileInfo info(cameraCfg.strSource);
    if (info.isFile() || (!info.isDir() && isImageFileName(cameraCfg.strSource))) {
        return std::make_unique<FileCamera>(cameraCfg.nId, cameraCfg.strSource);
    }
    return std::make_unique<FolderCamera>(cameraCfg.nId, cameraCfg.strSource);  // 20261119 ZJH 图片文件夹
}

}  // namespace gw
