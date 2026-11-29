// 20261119 ZJH 编辑会话实现
#include "gw/core/Session.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>

#include "gw/core/Log.h"

namespace gw {

Session::Session(QObject* pParent) : QObject(pParent) {
    m_timerSave.setSingleShot(true);  // 20261119 ZJH 每次变化重启计时，静止一个窗口后写一次
    m_timerSave.setInterval(m_nMergeWindowMs);
    // 20261119 ZJH 计时到点：落盘，失败发信号给界面报警
    connect(&m_timerSave, &QTimer::timeout, this, [this] {
        QString strErr;
        if (!flush(strErr)) {
            Q_EMIT saveFailed(strErr);
        }
    });
    m_fnNowMs = [] { return QDateTime::currentMSecsSinceEpoch(); };  // 20261119 ZJH 缺省用系统时钟
    // 20261129 ZJH 监视方案目录：目录里一有增删改名（保存记录、保存日志都是改名放上去的）就攒一会儿再看保存记录。
    // 只看目录不看文件：文件被原子替换（改名）后 QFileSystemWatcher 会丢掉对它的监视，目录不会
    m_timerWatchDebounce.setSingleShot(true);
    m_timerWatchDebounce.setInterval(100);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_timerWatchDebounce.start(); });
    connect(&m_timerWatchDebounce, &QTimer::timeout, this, &Session::checkExternalStamp);
    m_timerWatchPoll.setInterval(2000);
    connect(&m_timerWatchPoll, &QTimer::timeout, this, [this] {
        startWatching();  // 20261129 ZJH 目录删了又建（或新建方案第一次存盘后才有）：重新加上
        checkExternalStamp();
    });
}

Session::~Session() {
    QString strErr;
    // 20261119 ZJH 退出前把没写的写掉；失败只能记日志
    if (!flush(strErr)) {
        qCCritical(lcCore).noquote() << "退出时保存方案失败：" << strErr;
    }
}

// 20261119 ZJH 打开方案
bool Session::openProject(const QString& strDir, QStringList& listWarnings, QString& strErr) {
    auto pStore = std::make_unique<ProjectStore>(strDir);  // 20261119 ZJH 新的读写对象
    const OpenResult opened = pStore->open();
    // 20261119 ZJH 打不开：当前方案保持不变
    if (!opened.bOk) {
        strErr = opened.strErr;
        return false;
    }
    closeProject();  // 20261119 ZJH 关掉旧的（先落盘）
    m_strDir = strDir;
    m_pStore = std::move(pStore);
    m_pStore->setWriterName(m_strWriter);
    m_baNotifiedStamp = m_pStore->saveRecordStamp();  // 20261129 ZJH 打开时读到的就是最新的
    startWatching();
    m_optDoc = opened.doc;
    m_state = m_pStore->readState();
    listWarnings = opened.listWarnings;
    // 20261119 ZJH 用了备份：立即用备份内容重写正式文件，下次打开不再报
    m_bDirty = !opened.listWarnings.isEmpty();
    if (m_bDirty) {
        scheduleSave();
    }
    qCInfo(lcCore).noquote() << "打开方案" << QDir::toNativeSeparators(strDir);
    Q_EMIT documentChanged();
    Q_EMIT undoStateChanged();
    return true;
}

// 20261119 ZJH 新建方案（可撤销）
bool Session::createProject(const QString& strDir, const Document& doc, QString& strErr) {
    // 20261119 ZJH 目录里已经有方案：不覆盖
    if (QFileInfo::exists(QDir(strDir).filePath(QStringLiteral("project.json")))) {
        strErr = QStringLiteral("目录 %1 里已经有方案了").arg(QDir::toNativeSeparators(strDir));
        return false;
    }
    closeProject();
    m_strDir = strDir;
    m_pStore = std::make_unique<ProjectStore>(strDir);
    m_pStore->setWriterName(m_strWriter);
    m_baNotifiedStamp.clear();
    startWatching();  // 20261129 ZJH 目录还没有时由兜底计时在第一次存盘后加上
    m_state = ProjectState{};
    Entry entry;  // 20261119 ZJH 撤销栈第一步：从“没有方案”到新方案
    entry.strName = QStringLiteral("新建方案");
    entry.nLastMs = nowMs();
    entry.after = doc;
    entry.nBytes = estimateBytes(entry.after);
    m_vecEntries.push_back(std::move(entry));
    m_nCursor = 1;
    applyState(doc);
    Q_EMIT undoStateChanged();
    return true;
}

// 20261119 ZJH 关闭方案
void Session::closeProject() {
    QString strErr;
    // 20261119 ZJH 先把没写的写掉
    if (!flush(strErr)) {
        Q_EMIT saveFailed(strErr);
    }
    const bool bHad = m_optDoc.has_value();  // 20261119 ZJH 关之前有没有方案
    stopWatching();
    m_optDoc.reset();
    m_pStore.reset();  // 20261129 ZJH 调机中标记随之放掉
    m_strDir.clear();
    m_vecEntries.clear();
    m_nCursor = 0;
    m_bDirty = false;
    // 20261119 ZJH 原来有方案才通知
    if (bHad) {
        Q_EMIT documentChanged();
        Q_EMIT undoStateChanged();
    }
}

// 20261119 ZJH 只读快照
std::shared_ptr<const Document> Session::snapshot() const {
    // 20261119 ZJH 没有方案
    if (!m_optDoc) {
        return nullptr;
    }
    return std::make_shared<const Document>(*m_optDoc);  // 20261119 ZJH 复制一份，模板字节隐式共享
}

// 20261119 ZJH 执行命令
bool Session::execute(const QString& strName, const EditFn& fnEdit, QString& strErr, const QString& strMergeKey) {
    // 20261119 ZJH 没有方案时不能改
    if (!m_optDoc) {
        strErr = QStringLiteral("还没有打开方案");
        return false;
    }
    Document docNew = *m_optDoc;  // 20261119 ZJH 在副本上改，失败时当前文档不受影响
    // 20261119 ZJH 修改失败：不进撤销栈
    if (!fnEdit(docNew, strErr)) {
        return false;
    }
    m_bLastMerged = false;  // 20261126 ZJH 先当没合并；下面真并进上一步时再置
    // 20261119 ZJH 改完和原来一样（例如把参数改成原值）：不算一步，也不落盘
    if (docNew == *m_optDoc) {
        return true;
    }
    const qint64 nNow = nowMs();
    m_vecEntries.resize(m_nCursor);  // 20261119 ZJH 新命令清掉可重做的步
    // 20261119 ZJH 能合并：合并键相同、在合并窗口内，就只更新上一步的“执行后”
    // 20261126 ZJH 合并键以 "hold:" 开头的不看合并窗口：按住拖一次（按下到松手）用同一个键，中间隔多久都算一步
    // （拖一根拖动条时每下发一次都要重算，工具多、算得慢时两次之间会超过窗口，不然一次拖动在撤销里拆成好几步）。
    // 调用方要保证每次按下换一个键，不然隔很久的两次修改也会并成一步
    const bool bHold = isHoldKey(strMergeKey);
    const bool bMerge = !strMergeKey.isEmpty() && m_nCursor > 0 && m_vecEntries.back().strMergeKey == strMergeKey &&
                        (bHold || nNow - m_vecEntries.back().nLastMs <= m_nMergeWindowMs);
    if (bMerge) {
        Entry& top = m_vecEntries.back();
        m_bLastMerged = true;  // 20261126 ZJH 并进了上一步
        top.after = docNew;
        top.nLastMs = nNow;
        top.nBytes = estimateBytes(top.before) + estimateBytes(top.after);
    } else {
        Entry entry;
        entry.strName = strName;
        entry.strMergeKey = strMergeKey;
        entry.nLastMs = nNow;
        entry.before = m_optDoc;
        entry.after = docNew;
        entry.nBytes = estimateBytes(entry.before) + estimateBytes(entry.after);
        m_vecEntries.push_back(std::move(entry));
        m_nCursor = static_cast<int>(m_vecEntries.size());
    }
    trimToMemoryLimit();
    applyState(docNew);
    Q_EMIT undoStateChanged();
    return true;
}

// 20261119 ZJH 撤销名
QString Session::undoName() const {
    return canUndo() ? m_vecEntries[m_nCursor - 1].strName : QString();
}

// 20261119 ZJH 重做名
QString Session::redoName() const {
    return canRedo() ? m_vecEntries[m_nCursor].strName : QString();
}

// 20261119 ZJH 撤销
bool Session::undo() {
    // 20261119 ZJH 没有可撤销的
    if (!canUndo()) {
        return false;
    }
    --m_nCursor;
    m_vecEntries[m_nCursor].strMergeKey.clear();  // 20261119 ZJH 撤销过的步不再接受合并
    applyState(m_vecEntries[m_nCursor].before);
    Q_EMIT undoStateChanged();
    return true;
}

// 20261124 ZJH 撤销以后会变成的样子
std::pair<bool, const std::optional<Document>*> Session::undoTarget() const {
    if (!canUndo()) {
        return {false, nullptr};
    }
    return {true, &m_vecEntries[m_nCursor - 1].before};
}

// 20261124 ZJH 重做以后会变成的样子
std::pair<bool, const std::optional<Document>*> Session::redoTarget() const {
    if (!canRedo()) {
        return {false, nullptr};
    }
    return {true, &m_vecEntries[m_nCursor].after};
}

// 20261119 ZJH 重做
bool Session::redo() {
    // 20261119 ZJH 没有可重做的
    if (!canRedo()) {
        return false;
    }
    applyState(m_vecEntries[m_nCursor].after);
    ++m_nCursor;
    Q_EMIT undoStateChanged();
    return true;
}

// 20261119 ZJH 有效的当前品种号
int Session::currentRecipeNo() const {
    // 20261119 ZJH 没有方案或没有品种
    if (!m_optDoc || m_optDoc->mapRecipes.isEmpty()) {
        return 0;
    }
    // 20261119 ZJH 记的号还在就用它
    if (m_optDoc->mapRecipes.contains(m_state.nCurrentRecipeNo)) {
        return m_state.nCurrentRecipeNo;
    }
    return m_optDoc->mapRecipes.firstKey();  // 20261119 ZJH 退到最小的品种号
}

// 20261119 ZJH 切品种：只改 state.json，不进撤销
bool Session::setCurrentRecipe(int nRecipeNo, QString& strErr) {
    // 20261119 ZJH 品种不存在
    if (!m_optDoc || !m_optDoc->mapRecipes.contains(nRecipeNo)) {
        strErr = QStringLiteral("品种 %1 不存在").arg(nRecipeNo);
        return false;
    }
    m_state.nCurrentRecipeNo = nRecipeNo;
    // 20261119 ZJH 立即写 state.json；写不了只影响下次启动选哪个品种
    if (!m_pStore->writeState(m_state, strErr)) {
        qCWarning(lcCore).noquote() << "保存当前品种失败：" << strErr;
    }
    Q_EMIT documentChanged();
    return true;
}

// 20261119 ZJH 立即落盘
bool Session::flush(QString& strErr) {
    m_timerSave.stop();
    // 20261119 ZJH 没有变化或没有目录
    if (!m_bDirty || !m_pStore) {
        return true;
    }
    // 20261119 ZJH 没有方案（撤销了新建）：删掉新建时写的文件
    if (!m_optDoc) {
        stopWatching();  // 20261129 ZJH Windows 上监视着的目录删不掉
        m_pStore->removeAll();
        m_bDirty = false;
        return true;
    }
    // 20261119 ZJH 写变化的文件；失败保留脏标记，下次再试
    if (!m_pStore->save(*m_optDoc, strErr)) {
        qCCritical(lcCore).noquote() << "保存方案失败：" << strErr;
        return false;
    }
    m_bDirty = false;
    return true;
}

// 20261129 ZJH 调机中标记
bool Session::setTuning(bool bOn, QString& strErr) {
    if (!bOn) {
        if (m_pStore) {
            m_pStore->endTuning();
        }
        return true;
    }
    if (!m_pStore || !m_optDoc) {
        strErr = QStringLiteral("还没有打开方案");
        return false;
    }
    return m_pStore->beginTuning(strErr);
}

bool Session::tuning() const {
    return m_pStore && m_pStore->holdsTuning();
}

void Session::setWriterName(const QString& strName) {
    m_strWriter = strName;
    if (m_pStore) {
        m_pStore->setWriterName(strName);
    }
}

// 20261129 ZJH 开始监视方案目录（目录还不在时什么都不做，兜底计时会再来）
void Session::startWatching() {
    if (!m_pStore) {
        return;
    }
    if (!m_timerWatchPoll.isActive()) {
        m_timerWatchPoll.start();
    }
    if (m_watcher.directories().isEmpty() && QFileInfo(m_strDir).isDir()) {
        m_watcher.addPath(m_strDir);
    }
}

void Session::stopWatching() {
    m_timerWatchPoll.stop();
    m_timerWatchDebounce.stop();
    if (!m_watcher.directories().isEmpty()) {
        m_watcher.removePaths(m_watcher.directories());
    }
}

// 20261129 ZJH 保存记录变了就通知（自己存的也会变：由 prepareExternal 按内容摘要分出是不是别人的）
void Session::checkExternalStamp() {
    if (!m_pStore || !m_optDoc) {
        return;
    }
    const QByteArray baStamp = m_pStore->saveRecordStamp();
    if (baStamp != m_baNotifiedStamp) {
        m_baNotifiedStamp = baStamp;
        Q_EMIT externalSaved();
    }
}

void Session::recheckExternal() {
    if (!m_pStore || !m_optDoc) {
        return;
    }
    m_baNotifiedStamp = m_pStore->saveRecordStamp();
    Q_EMIT externalSaved();
}

// 20261129 ZJH 读出别人保存的改动
Session::ExternalReload Session::prepareExternal() {
    ExternalReload reload;
    if (!m_pStore || !m_optDoc) {
        return reload;
    }
    // 20261129 ZJH 观微自己有没存上的：先存。和别人改的冲突时存不进去（后保存的失败），这时也不能换
    if (m_bDirty) {
        QString strErr;
        if (!flush(strErr)) {
            reload.eKind = ExternalReload::Kind::Failed;
            reload.strErr = QStringLiteral("观微里还没存上的改动存不进去：%1").arg(strErr);
            return reload;
        }
    }
    const ExternalChanges changes = m_pStore->externalChanges();
    if (changes.bBusy) {
        reload.eKind = ExternalReload::Kind::Busy;
        return reload;
    }
    if (changes.isEmpty()) {
        return reload;
    }
    reload.listRecipeNos = changes.listRecipeNos;
    reload.listWhat = changes.listWhat;
    const QString strWhat = changes.listWhat.join(QStringLiteral("；"));
    // 20261129 ZJH 方案文件、标定模板被改了：拍照位、工具都可能变了，开着的方案换不了
    if (changes.bStructure) {
        reload.eKind = ExternalReload::Kind::Failed;
        reload.strErr = QStringLiteral("%1；开着的方案换不了，要重新打开方案").arg(strWhat);
        return reload;
    }
    auto pDocDisk = std::make_shared<Document>();
    QString strErr;
    if (!m_pStore->readFromDisk(*pDocDisk, strErr)) {
        // 20261129 ZJH 读的时候别人又开始提交了：过一会儿再读
        if (m_pStore->externalChanges().bBusy) {
            reload.eKind = ExternalReload::Kind::Busy;
            return reload;
        }
        reload.eKind = ExternalReload::Kind::Failed;
        reload.strErr = QStringLiteral("%1，重新加载失败：%2").arg(strWhat, strErr);
        return reload;
    }
    auto pDocNew = std::make_shared<Document>(*m_optDoc);
    for (int nNo : changes.listRecipeNos) {
        if (pDocDisk->mapRecipes.contains(nNo)) {
            pDocNew->mapRecipes.insert(nNo, pDocDisk->mapRecipes.value(nNo));
        } else {
            pDocNew->mapRecipes.remove(nNo);
        }
    }
    reload.eKind = ExternalReload::Kind::Ready;
    reload.pDocDisk = std::move(pDocDisk);
    reload.pDocNew = std::move(pDocNew);
    return reload;
}

// 20261129 ZJH 换上别人改的品种
void Session::adoptExternal(const ExternalReload& reload) {
    if (reload.eKind != ExternalReload::Kind::Ready || !reload.pDocDisk || !m_pStore || !m_optDoc) {
        return;
    }
    m_pStore->adoptRecipes(*reload.pDocDisk, reload.listRecipeNos);
    const Document& docDisk = *reload.pDocDisk;
    // 20261129 ZJH 把一份文档里的这些品种换成盘上的
    const auto rebase = [&](std::optional<Document>& optDoc) {
        if (!optDoc) {
            return;
        }
        for (int nNo : reload.listRecipeNos) {
            if (docDisk.mapRecipes.contains(nNo)) {
                optDoc->mapRecipes.insert(nNo, docDisk.mapRecipes.value(nNo));
            } else {
                optDoc->mapRecipes.remove(nNo);
            }
        }
    };
    // 20261129 ZJH 这一步改没改过这些品种
    const auto touches = [&](const std::optional<Document>& optBefore, const std::optional<Document>& optAfter) {
        if (!optBefore || !optAfter) {
            return true;
        }
        for (int nNo : reload.listRecipeNos) {
            if (optBefore->mapRecipes.contains(nNo) != optAfter->mapRecipes.contains(nNo) ||
                optBefore->mapRecipes.value(nNo) != optAfter->mapRecipes.value(nNo)) {
                return true;
            }
        }
        return false;
    };
    m_vecEntries.resize(m_nCursor);  // 20261129 ZJH 重做的全丢：重做会把别人的改动盖回去
    int nKeepFrom = 0;               // 20261129 ZJH 从这一步起留着
    for (int i = m_nCursor - 1; i >= 0; --i) {
        Entry& entry = m_vecEntries[i];
        if (touches(entry.before, entry.after)) {
            nKeepFrom = i + 1;
            break;
        }
        rebase(entry.before);
        rebase(entry.after);
        entry.strMergeKey.clear();  // 20261129 ZJH 换过的步不再接受合并
    }
    m_vecEntries.erase(m_vecEntries.begin(), m_vecEntries.begin() + nKeepFrom);
    m_nCursor = static_cast<int>(m_vecEntries.size());
    rebase(m_optDoc);  // 20261129 ZJH 不置脏：盘上已经是这样
    qCInfo(lcCore).noquote() << "重新加载别人改的品种：" << reload.listWhat.join(QStringLiteral("；"));
    Q_EMIT documentChanged();
    Q_EMIT undoStateChanged();
}

// 20261119 ZJH 设置合并窗口
void Session::setMergeWindowMs(int nMs) {
    m_nMergeWindowMs = std::max(0, nMs);
    m_timerSave.setInterval(m_nMergeWindowMs);
}

// 20261119 ZJH 设置内存上限
void Session::setMemoryLimitBytes(qint64 nBytes) {
    m_nMemoryLimit = nBytes;
    trimToMemoryLimit();
}

// 20261119 ZJH 用例注入时钟
void Session::setClockForTest(std::function<qint64()> fnNowMs) {
    m_fnNowMs = std::move(fnNowMs);
}

// 20261119 ZJH 换状态
void Session::applyState(const std::optional<Document>& optDoc) {
    m_optDoc = optDoc;
    m_bDirty = true;
    scheduleSave();
    Q_EMIT documentChanged();
}

// 20261119 ZJH 安排落盘
void Session::scheduleSave() {
    m_timerSave.start();  // 20261119 ZJH 重启计时：连续修改时推迟到停下来再写
}

// 20261119 ZJH 超上限丢最旧的步（至少留最近一步）
void Session::trimToMemoryLimit() {
    qint64 nTotal = 0;  // 20261119 ZJH 当前总占用
    for (const Entry& entry : m_vecEntries) {
        nTotal += entry.nBytes;
    }
    // 20261119 ZJH 从最旧的开始丢，丢的必须是已执行的步（可重做的不能丢中间）
    while (nTotal > m_nMemoryLimit && m_nCursor > 1) {
        nTotal -= m_vecEntries.front().nBytes;
        m_vecEntries.erase(m_vecEntries.begin());
        --m_nCursor;
    }
}

// 20261119 ZJH 估算一份文档占的内存：各文件字节数之和（模板共享时会多算，宁大勿小）
qint64 Session::estimateBytes(const std::optional<Document>& optDoc) {
    // 20261119 ZJH 没有方案
    if (!optDoc) {
        return 0;
    }
    qint64 nBytes = 0;
    // 20261119 ZJH JSON 按每个对象几百字节粗估（不序列化，执行命令时要快），模板按字节数
    nBytes += 1024;
    for (const Station& station : optDoc->project.listStations) {
        for (const Shot& shot : station.listShots) {
            nBytes += 256 + 128 * shot.listTools.size();
        }
    }
    for (const Recipe& recipe : optDoc->mapRecipes) {
        nBytes += 256 + 128 * recipe.mapToolParams.size();
        for (const QByteArray& baModel : recipe.mapModels) {
            nBytes += baModel.size();
        }
    }
    return nBytes;
}

// 20261119 ZJH 当前时间
qint64 Session::nowMs() const {
    return m_fnNowMs();
}

}  // namespace gw
