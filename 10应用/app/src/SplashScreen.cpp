// 20261127 ZJH 启动画面实现
#include "SplashScreen.h"

#include <QFontMetricsF>
#include <QGuiApplication>
#include <QLinearGradient>
#include <QPainter>
#include <QPropertyAnimation>
#include <QScreen>
#include <algorithm>
#include <cmath>

#include "Brand.h"

namespace gw {

namespace {

constexpr int s_nTickMs = 16;             // 20261127 ZJH 动画节拍，约 60 帧/秒
constexpr double s_dCreepTauMs = 1500.0;  // 20261127 ZJH 进度条在一步里往前蹭的快慢（越大越慢）
constexpr double s_dCreepShare = 0.9;     // 20261127 ZJH 一步里最多蹭到这一步的九成，剩下的等这一步真干完
constexpr int s_nPulseMs = 1400;          // 20261127 ZJH 等着的时候中间像素往外散一圈，多少毫秒一次
constexpr double s_dMarkBox = 168.0;      // 20261127 ZJH 图标画在多大的方框里（逻辑像素）
constexpr double s_dMarkTop = 20.0;       // 20261127 ZJH 图标方框离卡片顶多远
constexpr double s_dMargin = 24.0;        // 20261127 ZJH 文字、进度条离卡片左右边多远

}  // namespace

SplashScreen::SplashScreen(const QString& strVersion, QWidget* pParent)
    // 20261127 ZJH 没有标题栏、不进任务栏、不抢焦点、鼠标键盘都穿过去；不置顶（等得久时不挡别的软件）
    : QWidget(pParent, Qt::SplashScreen | Qt::FramelessWindowHint | Qt::WindowTransparentForInput |
                           Qt::WindowDoesNotAcceptFocus),
      m_strVersion(QStringLiteral("版本 %1").arg(strVersion)) {
    setObjectName(QStringLiteral("splashScreen"));
    setToolTip(QStringLiteral("观微正在打开：下面写着现在在干哪一步"));
    setAttribute(Qt::WA_TranslucentBackground);  // 20261127 ZJH 圆角外面透明
    setAttribute(Qt::WA_ShowWithoutActivating);  // 20261127 ZJH 出来时不抢焦点
    setAttribute(Qt::WA_DeleteOnClose);          // 20261127 ZJH 淡完关掉就删
    setFixedSize(s_nCardWidth, s_nCardHeight);
    // 20261127 ZJH 放在主屏幕正中（主窗口也是在主屏幕上全屏）
    if (const QScreen* pScreen = QGuiApplication::primaryScreen()) {
        move(pScreen->geometry().center() - QPoint(s_nCardWidth / 2, s_nCardHeight / 2));
    }
    m_timerTick.setInterval(s_nTickMs);
    connect(&m_timerTick, &QTimer::timeout, this, &SplashScreen::tick);
    m_timerTick.start();
}

void SplashScreen::setStage(int nStep, int nTotal, const QString& strText, StageMode eMode) {
    // 20261127 ZJH 步号从 1 起；不对的、往回走的、已经在淡出的都不理
    if (m_bFinishing || nTotal < 1 || nStep < 1 || nStep > nTotal || nStep < m_nStep) {
        return;
    }
    m_nStep = nStep;
    m_nTotal = nTotal;
    m_strStage = strText;
    m_strWaitNote.clear();  // 20261127 ZJH 上一步补的那一句不带到这一步
    m_eMode = eMode;
    m_timerStage.start();
    m_dShown = std::max(m_dShown, static_cast<double>(nStep - 1) / nTotal);  // 20261127 ZJH 前面几步干完了
    if (eMode == StageMode::LoopRuns) {
        // 20261127 ZJH 界面线程还转：图标从这里开始一笔一笔画（已经在画、画完了的不重来）
        if (!m_bIntroDone && !m_timerIntro.isValid()) {
            m_timerIntro.start();
        }
        update();
        return;
    }
    // 20261127 ZJH 接下来界面线程要被占住：图标直接画完整，现在就画上去（等事件循环来画就晚了，画面会停在上一步）
    m_bIntroDone = true;
    repaint();
}

void SplashScreen::setWaitNote(const QString& strNote) {
    if (m_strWaitNote == strNote) {
        return;
    }
    m_strWaitNote = strNote;
    update();
}

void SplashScreen::finish() {
    if (m_bFinishing) {
        return;  // 20261127 ZJH 已经在淡出
    }
    m_bFinishing = true;
    m_bIntroDone = true;
    m_dShown = 1.0;  // 20261127 ZJH 都好了，进度走满
    m_strWaitNote.clear();
    m_timerTick.stop();
    raise();    // 20261127 ZJH 主窗口刚显示出来会盖住卡片：提到它上面再淡出
    repaint();  // 20261127 ZJH 走满的样子现在就画上去
    // 20261127 ZJH 淡出只是收尾：主窗口已经能用，鼠标键盘穿过卡片落在主窗口上
    auto* pFade = new QPropertyAnimation(this, "windowOpacity", this);
    pFade->setDuration(s_nFadeOutMs);
    pFade->setStartValue(1.0);
    pFade->setEndValue(0.0);
    pFade->setEasingCurve(QEasingCurve::InQuad);
    connect(pFade, &QPropertyAnimation::finished, this, &QWidget::close);
    pFade->start();
}

double SplashScreen::markProgress() const {
    if (m_bIntroDone) {
        return 1.0;
    }
    if (!m_timerIntro.isValid()) {
        return 0.0;  // 20261127 ZJH 还没开始画
    }
    return std::min(1.0, static_cast<double>(m_timerIntro.elapsed()) / s_nIntroMs);
}

double SplashScreen::targetProgress() const {
    if (m_bFinishing) {
        return 1.0;
    }
    if (m_nStep < 1) {
        return 0.0;
    }
    const double dSpan = 1.0 / m_nTotal;     // 20261127 ZJH 一步占多少
    double dTarget = (m_nStep - 1) * dSpan;  // 20261127 ZJH 干完的那几步
    if (m_eMode == StageMode::LoopRuns && m_timerStage.isValid()) {
        // 20261127 ZJH 这一步还在等：按等了多久慢慢往前蹭，让人看得出没卡死；蹭不到头，真干完才进下一步
        dTarget +=
            dSpan * s_dCreepShare * (1.0 - std::exp(-static_cast<double>(m_timerStage.elapsed()) / s_dCreepTauMs));
    }
    return dTarget;
}

void SplashScreen::tick() {
    if (!m_bIntroDone && m_timerIntro.isValid() && m_timerIntro.elapsed() >= s_nIntroMs) {
        m_bIntroDone = true;  // 20261127 ZJH 图标画完了
    }
    const double dTarget = targetProgress();
    if (dTarget > m_dShown) {
        m_dShown += (dTarget - m_dShown) * 0.18;  // 20261127 ZJH 每一格往目标靠一截，看着是顺的
        if (dTarget - m_dShown < 0.001) {
            m_dShown = dTarget;
        }
    }
    update();
}

void SplashScreen::paintEvent(QPaintEvent* /*pEvent*/) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);
    const double dWidth = width();

    // 20261127 ZJH 卡片：深色圆角，上亮下深，一圈细边（颜色跟界面的深色一路）
    QLinearGradient gradCard(0, 0, 0, height());
    gradCard.setColorAt(0, QColor(0x1e, 0x27, 0x35));
    gradCard.setColorAt(1, QColor(0x11, 0x15, 0x1b));
    painter.setPen(QPen(QColor(0x34, 0x40, 0x52), 1));
    painter.setBrush(gradCard);
    painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 12, 12);

    // 20261127 ZJH 图标
    const double dMark = markProgress();
    const QRectF rectMark((dWidth - s_dMarkBox) / 2, s_dMarkTop, s_dMarkBox, s_dMarkBox);
    // 20261127 ZJH 图标画完了、这一步还在等：中间的像素往外散一圈淡淡的绿框，表示还活着
    if (m_bIntroDone && !m_bFinishing && m_eMode == StageMode::LoopRuns && m_timerStage.isValid()) {
        const double dPhase = static_cast<double>(m_timerStage.elapsed() % s_nPulseMs) / s_nPulseMs;
        const double dHalf = (16.0 + 24.0 * dPhase) * s_dMarkBox / 256.0;  // 20261127 ZJH 从像素的大小往外放
        QColor colorPulse(0x40, 0xd6, 0x8c);
        colorPulse.setAlphaF(0.5 * (1.0 - dPhase));
        painter.setPen(QPen(colorPulse, 2));
        painter.setBrush(Qt::NoBrush);
        const QPointF ptCenter = rectMark.center();
        painter.drawRoundedRect(QRectF(ptCenter.x() - dHalf, ptCenter.y() - dHalf, 2 * dHalf, 2 * dHalf), dHalf * 0.3,
                                dHalf * 0.3);
    }
    paintBrandMark(painter, rectMark, dMark);

    // 20261127 ZJH 名字：图标画到一半开始浮出来
    const double dName = std::clamp((dMark - 0.45) / 0.4, 0.0, 1.0);
    QFont fontName = font();
    fontName.setPixelSize(30);
    fontName.setBold(true);
    fontName.setLetterSpacing(QFont::AbsoluteSpacing, 8);
    painter.setFont(fontName);
    QColor colorName(0xff, 0xff, 0xff);
    colorName.setAlphaF(dName);
    painter.setPen(colorName);
    // 20261127 ZJH 字距加在每个字后面，整体往右挪半个字距才是正中
    painter.drawText(QRectF(4, 176 + 6 * (1.0 - dName), dWidth, 42), Qt::AlignHCenter | Qt::AlignVCenter,
                     QStringLiteral("观微"));
    QFont fontSub = font();
    fontSub.setPixelSize(11);
    fontSub.setLetterSpacing(QFont::AbsoluteSpacing, 4);
    painter.setFont(fontSub);
    QColor colorSub(0x7f, 0x8d, 0xa3);
    colorSub.setAlphaF(dName);
    painter.setPen(colorSub);
    painter.drawText(QRectF(2, 218, dWidth, 16), Qt::AlignHCenter | Qt::AlignVCenter, QStringLiteral("GUANWEI VISION"));

    // 20261127 ZJH 底下一行：左边现在在干什么，右边版本号
    QFont fontLine = font();
    fontLine.setPixelSize(12);
    painter.setFont(fontLine);
    const QFontMetricsF metrics(fontLine);
    const QRectF rectLine(s_dMargin, 250, dWidth - 2 * s_dMargin, 20);
    painter.setPen(QColor(0x7f, 0x8d, 0xa3));
    painter.drawText(rectLine, Qt::AlignRight | Qt::AlignVCenter, m_strVersion);
    QString strLeft = m_strStage;
    if (!m_strWaitNote.isEmpty()) {
        strLeft += QStringLiteral("（%1）").arg(m_strWaitNote);
    }
    // 20261127 ZJH 太长就截短，不压到版本号上
    const double dLeftWidth = rectLine.width() - metrics.horizontalAdvance(m_strVersion) - 16;
    painter.setPen(QColor(0xaa, 0xb6, 0xc6));
    painter.drawText(rectLine, Qt::AlignLeft | Qt::AlignVCenter,
                     metrics.elidedText(strLeft, Qt::ElideRight, dLeftWidth));

    // 20261127 ZJH 进度条：细细一条
    const QRectF rectTrack(s_dMargin, 278, dWidth - 2 * s_dMargin, 4);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0x23, 0x2b, 0x36));
    painter.drawRoundedRect(rectTrack, 2, 2);
    if (m_dShown > 0) {
        QRectF rectFill = rectTrack;
        rectFill.setWidth(std::max(4.0, rectTrack.width() * std::min(1.0, m_dShown)));
        QLinearGradient gradFill(rectTrack.left(), 0, rectTrack.right(), 0);
        gradFill.setColorAt(0, QColor(0x2f, 0x6f, 0xd6));
        gradFill.setColorAt(1, QColor(0x63, 0xa2, 0xff));
        painter.setBrush(gradFill);
        painter.drawRoundedRect(rectFill, 2, 2);
    }
}

}  // namespace gw
