// 20261126 ZJH 阵列图实现
#include "ArrayMapView.h"

#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

#include "ImageCanvas.h"

namespace gw {

namespace {

const QColor s_colorBack(24, 28, 34);     // 20261126 ZJH 底色
const QColor s_colorHint(141, 154, 173);  // 20261126 ZJH 提示文字
constexpr int s_nMargin = 10;             // 20261126 ZJH 图四周留白（像素）
constexpr qsizetype s_nFastDice = 20000;  // 20261126 ZJH 超过这么多颗：直接往位图里填格子（一颗一个 drawRect 太慢）

}  // namespace

// ================================================================ 阵列图

ArrayMapWidget::ArrayMapWidget(QWidget* pParent) : QWidget(pParent) {
    setMinimumSize(160, 120);
}

QColor ArrayMapWidget::stateColor(bluefilm::DieState eState) {
    switch (eState) {
        case bluefilm::DieState::Pending:
            return QColor(90, 100, 114);  // 20261126 ZJH 未取：灰
        case bluefilm::DieState::Given:
            return QColor(74, 163, 255);  // 20261126 ZJH 已给出：蓝
        case bluefilm::DieState::Picked:
            return QColor(64, 214, 140);  // 20261126 ZJH 已取：绿
        case bluefilm::DieState::Failed:
            return QColor(255, 92, 92);  // 20261126 ZJH 取失败：红
        case bluefilm::DieState::Unsure:
            return QColor(255, 214, 64);  // 20261126 ZJH 不确定：黄
    }
    return QColor(90, 100, 114);
}

void ArrayMapWidget::setWafer(const bluefilm::Wafer& wafer, const QString& strHint) {
    // 20261126 ZJH 换了一片：点中的那颗不作数了
    if (wafer.id() != m_wafer.id() || wafer.dice().size() != m_wafer.dice().size()) {
        m_nSelected = 0;
    }
    m_wafer = wafer;
    m_strHint = strHint;
    update();
}

ArrayMapWidget::Mapping ArrayMapWidget::mapping() const {
    Mapping map;
    const QList<bluefilm::Die>& listDice = m_wafer.dice();
    if (listDice.isEmpty()) {
        return map;
    }
    double dMinX = listDice.first().ptAxis.x(), dMaxX = dMinX;
    double dMinY = listDice.first().ptAxis.y(), dMaxY = dMinY;
    for (const bluefilm::Die& die : listDice) {
        dMinX = std::min(dMinX, die.ptAxis.x());
        dMaxX = std::max(dMaxX, die.ptAxis.x());
        dMinY = std::min(dMinY, die.ptAxis.y());
        dMaxY = std::max(dMaxY, die.ptAxis.y());
    }
    // 20261126 ZJH 相邻两颗隔多远（行距、列距里小的那个）：一格就画这么大的八成
    const bluefilm::ArraySolve& solve = m_wafer.solve();
    double dPitch = 0;
    for (const double dOne : {solve.dPitchRow, solve.dPitchCol}) {
        if (dOne > 0) {
            dPitch = dPitch > 0 ? std::min(dPitch, dOne) : dOne;
        }
    }
    dPitch = dPitch > 0 ? dPitch : 1.0;
    // 20261126 ZJH 范围四周各留半格，最外一圈的格子不出边
    const double dSpanX = (dMaxX - dMinX) + dPitch;
    const double dSpanY = (dMaxY - dMinY) + dPitch;
    const double dRoomW = std::max(1, width() - 2 * s_nMargin);
    const double dRoomH = std::max(1, height() - 2 * s_nMargin);
    map.dScale = std::min(dRoomW / dSpanX, dRoomH / dSpanY);
    map.dMinX = dMinX - dPitch / 2;
    map.dMaxY = dMaxY + dPitch / 2;
    // 20261126 ZJH 居中
    map.ptOrigin =
        QPointF(s_nMargin + (dRoomW - dSpanX * map.dScale) / 2, s_nMargin + (dRoomH - dSpanY * map.dScale) / 2);
    map.dCell = std::max(1.0, dPitch * map.dScale * 0.8);
    map.bValid = true;
    return map;
}

QPointF ArrayMapWidget::toWidget(const Mapping& map, const QPointF& ptAxis) const {
    // 20261126 ZJH 机台 Y 向上，窗口 y 向下
    return map.ptOrigin + QPointF((ptAxis.x() - map.dMinX) * map.dScale, (map.dMaxY - ptAxis.y()) * map.dScale);
}

QPointF ArrayMapWidget::dieCenterWidget(int nDieNo) const {
    const Mapping map = mapping();
    if (!map.bValid || nDieNo < 1 || nDieNo > m_wafer.dice().size()) {
        return {-1, -1};
    }
    return toWidget(map, m_wafer.dice()[nDieNo - 1].ptAxis);
}

void ArrayMapWidget::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.fillRect(rect(), s_colorBack);
    const Mapping map = mapping();
    // 20261126 ZJH 阵列还没定好：写一句话
    if (!map.bValid) {
        painter.setPen(s_colorHint);
        painter.drawText(rect().adjusted(8, 8, -8, -8), Qt::AlignCenter | Qt::TextWordWrap, m_strHint);
        return;
    }
    painter.setPen(Qt::NoPen);
    const double dHalf = map.dCell / 2;
    if (m_wafer.dice().size() > s_nFastDice) {
        // 20261126 ZJH 颗数多（一格只有一两个像素）：先填进一张位图再一次贴上去
        QImage image(size(), QImage::Format_RGB32);
        image.fill(s_colorBack);
        QRgb arrColors[5];  // 20261126 ZJH 五种取料状态的颜色
        for (const bluefilm::DieState eState :
             {bluefilm::DieState::Pending, bluefilm::DieState::Given, bluefilm::DieState::Picked,
              bluefilm::DieState::Failed, bluefilm::DieState::Unsure}) {
            arrColors[static_cast<int>(eState)] = stateColor(eState).rgb();
        }
        const int nCell = std::max(1, static_cast<int>(std::lround(map.dCell)));  // 20261126 ZJH 一格几个像素
        for (const bluefilm::Die& die : m_wafer.dice()) {
            const QPointF pt = toWidget(map, die.ptAxis);
            // 20261126 ZJH 这一格落在位图里的范围（出了边的裁掉）
            const int nX0 = std::max(0, static_cast<int>(std::lround(pt.x() - dHalf)));
            const int nY0 = std::max(0, static_cast<int>(std::lround(pt.y() - dHalf)));
            const int nX1 = std::min(image.width(), static_cast<int>(std::lround(pt.x() - dHalf)) + nCell);
            const int nY1 = std::min(image.height(), static_cast<int>(std::lround(pt.y() - dHalf)) + nCell);
            const QRgb nColor = arrColors[static_cast<int>(die.eState)];
            for (int nY = nY0; nY < nY1; ++nY) {
                QRgb* pLine = reinterpret_cast<QRgb*>(image.scanLine(nY));  // 20261126 ZJH 这一行的像素
                for (int nX = nX0; nX < nX1; ++nX) {
                    pLine[nX] = nColor;
                }
            }
        }
        painter.drawImage(0, 0, image);
    } else {
        for (const bluefilm::Die& die : m_wafer.dice()) {
            const QPointF pt = toWidget(map, die.ptAxis);
            painter.setBrush(stateColor(die.eState));
            painter.drawRect(QRectF(pt.x() - dHalf, pt.y() - dHalf, map.dCell, map.dCell));
        }
    }
    // 20261126 ZJH 点中的那颗：白框
    if (m_nSelected >= 1 && m_nSelected <= m_wafer.dice().size()) {
        const QPointF pt = toWidget(map, m_wafer.dice()[m_nSelected - 1].ptAxis);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(Qt::white, 2));
        painter.drawRect(QRectF(pt.x() - dHalf - 2, pt.y() - dHalf - 2, map.dCell + 4, map.dCell + 4));
    }
}

void ArrayMapWidget::mousePressEvent(QMouseEvent* pEvent) {
    const Mapping map = mapping();
    if (!map.bValid || pEvent->button() != Qt::LeftButton) {
        return;
    }
    // 20261126 ZJH 找离点得最近的那颗；离得比一格还远不算点到
    int nBest = 0;
    double dBest = std::max(6.0, map.dCell);
    for (const bluefilm::Die& die : m_wafer.dice()) {
        const QPointF pt = toWidget(map, die.ptAxis) - pEvent->position();
        const double dDist = std::hypot(pt.x(), pt.y());
        if (dDist < dBest) {
            dBest = dDist;
            nBest = die.nNo;
        }
    }
    if (nBest > 0) {
        m_nSelected = nBest;
        update();
        Q_EMIT dieClicked(nBest);
    }
}

// ================================================================ 整块

ArrayTile::ArrayTile(int nShotId, QWidget* pParent) : QWidget(pParent), m_nShotId(nShotId) {
    auto* pLayout = new QVBoxLayout(this);
    pLayout->setContentsMargins(0, 0, 0, 0);
    pLayout->setSpacing(2);
    m_pInfo = new QLabel(this);
    m_pInfo->setObjectName(QStringLiteral("arrayInfo_%1").arg(nShotId));
    m_pInfo->setToolTip(QStringLiteral("这一片：片号、几行几列、已取几颗、取失败几颗、还剩几颗"));
    m_pInfo->setWordWrap(true);
    pLayout->addWidget(m_pInfo);
    m_pMap = new ArrayMapWidget(this);
    m_pMap->setObjectName(QStringLiteral("arrayMap_%1").arg(nShotId));
    m_pMap->setToolTip(
        QStringLiteral("阵列图：一格一颗，按机台坐标画（X 向右、Y 向上）；"
                       "灰 未取、蓝 已给出、绿 已取、红 取失败、黄 不确定。点一格看那一颗"));
    pLayout->addWidget(m_pMap, 3);
    connect(m_pMap, &ArrayMapWidget::dieClicked, this, [this](int nDieNo) { showDie(nDieNo); });
    // 20261126 ZJH 图例和点中那颗的信息
    auto* pLegendRow = new QHBoxLayout();
    for (const bluefilm::DieState eState :
         {bluefilm::DieState::Pending, bluefilm::DieState::Given, bluefilm::DieState::Picked,
          bluefilm::DieState::Failed, bluefilm::DieState::Unsure}) {
        auto* pLegend = new QLabel(QStringLiteral("<span style=\"color:%1\">■</span> %2")
                                       .arg(ArrayMapWidget::stateColor(eState).name(), bluefilm::dieStateText(eState)),
                                   this);
        pLegend->setToolTip(QStringLiteral("阵列图上这个颜色的格子是“%1”的晶粒").arg(bluefilm::dieStateText(eState)));
        pLegendRow->addWidget(pLegend);
    }
    pLegendRow->addStretch(1);
    pLayout->addLayout(pLegendRow);
    m_pDetail = new QLabel(this);
    m_pDetail->setObjectName(QStringLiteral("arrayDetail_%1").arg(nShotId));
    m_pDetail->setToolTip(QStringLiteral("在阵列图上点一格：这一颗的晶粒号、第几行第几列、吸嘴轴位 X、Y、取料状态"));
    m_pDetail->setText(QStringLiteral("点阵列图上的一格看那一颗"));
    pLayout->addWidget(m_pDetail);
    // 20261126 ZJH 四个角最近一张图
    auto* pCornerRow = new QHBoxLayout();
    pCornerRow->setSpacing(2);
    for (int nCorner = 1; nCorner <= 4; ++nCorner) {
        auto* pCanvas = new ImageCanvas(this);
        pCanvas->setObjectName(QStringLiteral("arrayCorner_%1_%2").arg(nShotId).arg(nCorner));
        pCanvas->setToolTip(
            QStringLiteral("角 %1 最近拍的一张：十字是找到的晶粒，圈是挑中的角上那颗（黄 = 贴着视野边）").arg(nCorner));
        pCanvas->setPlaceholder(QStringLiteral("角 %1").arg(nCorner));
        pCanvas->setMinimumHeight(70);
        pCornerRow->addWidget(pCanvas, 1);
        m_listCorners.append(pCanvas);
    }
    pLayout->addLayout(pCornerRow, 1);
}

void ArrayTile::setState(const AppController::FilmState& state, quint64 nVersion, const QString& strArraySize) {
    // 20261126 ZJH 没变：不重画（阵列大时省事）
    if (nVersion == m_nVersion) {
        return;
    }
    m_nVersion = nVersion;
    const bluefilm::Wafer& wafer = state.wafer;
    // 20261126 ZJH 换了一片：原来点开看的那颗不作数了（不然下面那行字写的是新片同号的那一颗）
    if (wafer.id() != m_pMap->wafer().id() || wafer.dice().size() != m_pMap->wafer().dice().size()) {
        showDie(0);
    }
    QString strHint;  // 20261126 ZJH 阵列没定好时阵列图中间写什么
    if (!wafer.started()) {
        m_pInfo->setText(QStringLiteral("等片：PLC 拍角 1 开始新的一片（%1）").arg(strArraySize));
        strHint = QStringLiteral("还没有片");
    } else if (!wafer.ready()) {
        // 20261126 ZJH 角拍到哪了；核对没过写原因
        QStringList listDone;
        for (const int nCorner : bluefilm::cornersNeeded(wafer.recipe(), wafer.setting())) {
            listDone << QStringLiteral("角 %1 %2")
                            .arg(nCorner)
                            .arg(wafer.corners().contains(nCorner) ? QStringLiteral("✓") : QStringLiteral("…"));
        }
        m_pInfo->setText(
            QStringLiteral("片 %1　%2　%3").arg(wafer.id(), strArraySize, listDone.join(QStringLiteral("　"))));
        strHint = wafer.cornersComplete() && !wafer.solve().bOk
                      ? QStringLiteral("阵列核对没过，这片不给取：\n%1").arg(wafer.solve().strWhy)
                      : QStringLiteral("正在拍角，拍全了定阵列");
    } else {
        const bluefilm::Wafer::Counts counts = wafer.counts();
        m_pInfo->setText(QStringLiteral("片 %1　%2 × %3　已取 %4　取失败 %5　剩 %6%7")
                             .arg(wafer.id())
                             .arg(wafer.recipe().nRows)
                             .arg(wafer.recipe().nCols)
                             .arg(counts.nPicked)
                             .arg(counts.nFailed)
                             .arg(counts.nPending + counts.nGiven)
                             .arg(counts.nUnsure > 0 ? QStringLiteral("　不确定 %1").arg(counts.nUnsure) : QString()));
    }
    m_pMap->setWafer(wafer, strHint);
    // 20261126 ZJH 正在看的那颗状态可能变了：重写一遍
    if (m_nShownDie > 0) {
        showDie(m_nShownDie);
    }
    for (int nCorner = 1; nCorner <= 4; ++nCorner) {
        ImageCanvas* pCanvas = m_listCorners[nCorner - 1];
        const auto it = state.mapCorners.constFind(nCorner);
        if (it == state.mapCorners.constEnd()) {
            pCanvas->setImage(Image());
            pCanvas->setGraphics({});
            continue;
        }
        pCanvas->setImage(it->frame.image);
        pCanvas->setGraphics(AppController::cornerGraphics(*it));
    }
}

void ArrayTile::showDie(int nDieNo) {
    const QList<bluefilm::Die>& listDice = m_pMap->wafer().dice();
    // 20261126 ZJH 换了一片，原来看的那颗没了
    if (nDieNo < 1 || nDieNo > listDice.size()) {
        m_nShownDie = 0;
        m_pDetail->setText(QStringLiteral("点阵列图上的一格看那一颗"));
        return;
    }
    m_nShownDie = nDieNo;
    const bluefilm::Die& die = listDice[nDieNo - 1];
    m_pDetail->setText(QStringLiteral("第 %1 颗：第 %2 行第 %3 列　X %4　Y %5 mm　%6")
                           .arg(die.nNo)
                           .arg(die.nRow)
                           .arg(die.nCol)
                           .arg(die.ptAxis.x(), 0, 'f', 4)
                           .arg(die.ptAxis.y(), 0, 'f', 4)
                           .arg(bluefilm::dieStateText(die.eState)));
}

}  // namespace gw
