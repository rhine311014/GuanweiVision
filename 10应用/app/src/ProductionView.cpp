// 20261119 ZJH 生产画面实现
#include "ProductionView.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QTabWidget>
#include <QTableWidget>
#include <QVBoxLayout>

#include "AppController.h"
#include "ImageCanvas.h"

namespace gw {

ProductionView::ProductionView(AppController& controller, QWidget* pParent) : QWidget(pParent), m_ctrl(controller) {
    setObjectName(QStringLiteral("productionView"));
    auto* pLayout = new QHBoxLayout(this);
    pLayout->setContentsMargins(4, 4, 4, 4);
    auto* pTiles = new QWidget(this);
    m_pTileGrid = new QGridLayout(pTiles);
    m_pTileGrid->setContentsMargins(0, 0, 0, 0);
    pLayout->addWidget(pTiles, 1);
    auto* pRight = new QWidget(this);
    pRight->setFixedWidth(330);
    auto* pRightLayout = new QVBoxLayout(pRight);
    m_pVerdict = new QLabel(QStringLiteral("未启动"), pRight);
    m_pVerdict->setObjectName(QStringLiteral("lineVerdict"));
    m_pVerdict->setToolTip(QStringLiteral("全线判定：OK / NG / 等件 / 未启动"));
    m_pVerdict->setAlignment(Qt::AlignCenter);
    m_pVerdict->setMinimumHeight(90);
    pRightLayout->addWidget(m_pVerdict);
    m_pStopLabel = new QLabel(pRight);
    m_pStopLabel->setObjectName(QStringLiteral("stopLabel"));
    m_pStopLabel->setToolTip(QStringLiteral("停线原因：排除后点复位才能再启动"));
    m_pStopLabel->setWordWrap(true);
    pRightLayout->addWidget(m_pStopLabel);
    m_pReset = new QPushButton(QStringLiteral("复位"), pRight);
    m_pReset->setObjectName(QStringLiteral("btnReset"));
    m_pReset->setToolTip(QStringLiteral("排除停线原因后点它，才能再启动"));
    connect(m_pReset, &QPushButton::clicked, this, [this] { m_ctrl.resetLine(); });
    pRightLayout->addWidget(m_pReset);
    m_pTabs = new QTabWidget(pRight);
    m_pTabs->setObjectName(QStringLiteral("prodTabs"));
    m_pTabs->setToolTip(QStringLiteral("检查项和报警"));
    m_pItems = new QTableWidget(0, 4, m_pTabs);
    m_pItems->setObjectName(QStringLiteral("itemTable"));
    m_pItems->setToolTip(QStringLiteral("最新一拍的检查项；悬停看原因"));
    m_pItems->setHorizontalHeaderLabels(
        {QStringLiteral("拍照位"), QStringLiteral("项"), QStringLiteral("值"), QStringLiteral("结果")});
    m_pItems->horizontalHeader()->setStretchLastSection(true);
    m_pItems->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_pTabs->addTab(m_pItems, QStringLiteral("检查项"));
    auto* pAlarmPage = new QWidget(m_pTabs);
    auto* pAlarmLayout = new QVBoxLayout(pAlarmPage);
    m_pAlarms = new QListWidget(pAlarmPage);
    m_pAlarms->setObjectName(QStringLiteral("alarmList"));
    m_pAlarms->setToolTip(QStringLiteral("报警保留到确认"));
    pAlarmLayout->addWidget(m_pAlarms);
    auto* pAck = new QPushButton(QStringLiteral("全部确认"), pAlarmPage);
    pAck->setObjectName(QStringLiteral("btnAckAll"));
    pAck->setToolTip(QStringLiteral("把所有报警标为已确认"));
    connect(pAck, &QPushButton::clicked, this, [this] { m_ctrl.ackAllAlarms(); });
    pAlarmLayout->addWidget(pAck);
    m_pTabs->addTab(pAlarmPage, QStringLiteral("报警"));
    pRightLayout->addWidget(m_pTabs, 1);
    pLayout->addWidget(pRight);
}

// 20261119 ZJH 按拍照位数重建图块：1 个占满，2–4 个两列，更多三列
void ProductionView::rebuildTiles() {
    QStringList listSig;
    const Document* pDoc = m_ctrl.doc();
    QList<std::pair<const Station*, const Shot*>> listShots;
    for (const Station& station : pDoc ? pDoc->project.listStations : QList<Station>()) {
        for (const Shot& shot : station.listShots) {
            listShots.append({&station, &shot});
            listSig << QString::number(shot.nId);
        }
    }
    const QString strSig = listSig.join(',');
    if (strSig == m_strTileSignature) {
        return;
    }
    m_strTileSignature = strSig;
    while (QLayoutItem* pItem = m_pTileGrid->takeAt(0)) {
        delete pItem->widget();
        delete pItem;
    }
    m_mapCanvas.clear();
    m_mapTitle.clear();
    const int nCols = listShots.size() <= 1 ? 1 : (listShots.size() <= 4 ? 2 : 3);
    for (int i = 0; i < listShots.size(); ++i) {
        auto* pTile = new QWidget(this);
        auto* pTileLayout = new QVBoxLayout(pTile);
        pTileLayout->setContentsMargins(2, 2, 2, 2);
        auto* pTitle = new QLabel(pTile);
        pTitle->setObjectName(QStringLiteral("tileTitle_%1").arg(listShots[i].second->nId));
        pTitle->setToolTip(QStringLiteral("工位、拍照位、相机、OK/NG 计数、本次结果"));
        pTileLayout->addWidget(pTitle);
        auto* pCanvas = new ImageCanvas(pTile);
        pCanvas->setObjectName(QStringLiteral("tileCanvas_%1").arg(listShots[i].second->nId));
        pCanvas->setPlaceholder(QStringLiteral("等件"));
        pTileLayout->addWidget(pCanvas, 1);
        m_pTileGrid->addWidget(pTile, i / nCols, i % nCols);
        m_mapCanvas.insert(listShots[i].second->nId, pCanvas);
        m_mapTitle.insert(listShots[i].second->nId, pTitle);
    }
}

void ProductionView::refresh() {
    rebuildTiles();
    m_pStopLabel->setText(m_ctrl.lineStopped() ? QStringLiteral("停线：%1").arg(m_ctrl.stopReason()) : QString());
    m_pStopLabel->setVisible(m_ctrl.lineStopped());
    m_pReset->setVisible(m_ctrl.lineStopped());
    m_pAlarms->clear();
    for (const AppController::Alarm& alarm : m_ctrl.alarms()) {
        auto* pItem = new QListWidgetItem(
            QStringLiteral("%1 %2").arg(alarm.dtTime.toString(QStringLiteral("HH:mm:ss")), alarm.strText), m_pAlarms);
        pItem->setForeground(alarm.bAcked ? QColor(141, 154, 173) : QColor(255, 92, 92));
        pItem->setToolTip(alarm.strText);
    }
    const int nUnacked = m_ctrl.unackedAlarms();
    m_pTabs->setTabText(1, nUnacked ? QStringLiteral("报警（%1）").arg(nUnacked) : QStringLiteral("报警"));
    refreshResults();
}

void ProductionView::refreshResults() {
    const Document* pDoc = m_ctrl.doc();
    if (!pDoc) {
        return;
    }
    bool bAnyResult = false, bAllOk = true;
    QList<QStringList> listRows;  // 20261119 ZJH 检查项表
    QList<bool> listPass;
    QList<QString> listWhy;
    for (const Station& station : pDoc->project.listStations) {
        for (const Shot& shot : station.listShots) {
            const auto pOut = m_ctrl.lastOutput(shot.nId);
            const AppController::ShotStat stat = m_ctrl.stat(shot.nId);
            QString strCamera;
            for (const Camera& camera : pDoc->project.listCameras) {
                if (shot.acquire.listCameraIds.contains(camera.nId)) {
                    strCamera = camera.strName;
                }
            }
            const QString strNow = pOut ? verdictText(pOut->pResult->eVerdict) : QStringLiteral("等件");
            if (QLabel* pTitle = m_mapTitle.value(shot.nId)) {
                pTitle->setText(QStringLiteral("%1 · %2 · %3　OK %4　NG %5　本次 %6")
                                    .arg(station.strName, shot.strName, strCamera)
                                    .arg(stat.nOk)
                                    .arg(stat.nNg)
                                    .arg(strNow));
            }
            if (!pOut) {
                continue;
            }
            bAnyResult = true;
            bAllOk = bAllOk && pOut->pResult->bOk;
            if (ImageCanvas* pCanvas = m_mapCanvas.value(shot.nId)) {
                pCanvas->setImage(pOut->images.isEmpty() ? Image() : pOut->images.first().image);
                QList<Graphic> listGraphics;
                for (const PieceResult& piece : pOut->pResult->listPieces) {
                    for (const ToolRun& run : piece.listTools) {
                        for (Graphic graphic : run.result.listGraphics) {
                            graphic.bOk =
                                graphic.bOk &&
                                run.result.ok();  // 20261122 ZJH 工具成功时，图形自己标的不合格（卡尺忽略的点）照样红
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
                    for (const JudgedItem& item : piece.listItems) {
                        if (!item.bOn) {
                            continue;
                        }
                        listRows.append({shot.strName, item.strLabel,
                                         item.bValid ? QStringLiteral("%1 %2").arg(QString::number(item.dValue, 'f', 4),
                                                                                   item.strUnit)
                                                     : QStringLiteral("—"),
                                         item.bPass ? QStringLiteral("OK") : QStringLiteral("NG")});
                        listPass << item.bPass;
                        listWhy << item.strReason;
                    }
                }
                pCanvas->setGraphics(listGraphics);
            }
        }
    }
    m_pItems->setRowCount(listRows.size());
    for (int i = 0; i < listRows.size(); ++i) {
        for (int k = 0; k < 4; ++k) {
            auto* pItem = new QTableWidgetItem(listRows[i][k]);
            pItem->setToolTip(listWhy[i].isEmpty() ? listRows[i][1] : listWhy[i]);
            pItem->setForeground(listPass[i] ? QColor(64, 214, 140) : QColor(255, 92, 92));
            m_pItems->setItem(i, k, pItem);
        }
    }
    // 20261119 ZJH 全线判定大字
    QString strVerdict = QStringLiteral("未启动");
    if (m_ctrl.running()) {
        strVerdict = !bAnyResult ? QStringLiteral("等件") : (bAllOk ? QStringLiteral("OK") : QStringLiteral("NG"));
    } else if (m_ctrl.lineStopped()) {
        strVerdict = QStringLiteral("停线");
    }
    m_pVerdict->setText(strVerdict);
    m_pVerdict->setProperty(
        "state", strVerdict == QStringLiteral("OK")
                     ? "ok"
                     : (strVerdict == QStringLiteral("NG") || strVerdict == QStringLiteral("停线") ? "ng" : "idle"));
    m_pVerdict->style()->unpolish(m_pVerdict);
    m_pVerdict->style()->polish(m_pVerdict);
}

}  // namespace gw
