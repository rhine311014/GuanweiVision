// 20261127 ZJH 启动画面：开软件时先出一张小卡片，上面是图标、版本号、现在在干哪一步、干到第几步。
// 它只是把本来就要等的那几步摆出来看，自己不加等待：主窗口一出来就淡出，不挡操作（鼠标键盘都穿过去）
#pragma once

#include <QElapsedTimer>
#include <QString>
#include <QTimer>
#include <QWidget>

namespace gw {

class SplashScreen : public QWidget {
    Q_OBJECT

public:
    // 20261127 ZJH 这一步干活时界面线程还转不转
    enum class StageMode {
        Blocking,  // 20261127 ZJH 活在界面线程上干，画面会停住：进这一步时把图标画完整、立刻重画一次
        LoopRuns,  // 20261127 ZJH 活在别的线程上干，界面线程接着转：图标一笔一笔画出来，进度条慢慢往前走
    };

    // 20261127 ZJH 建启动画面（还没显示，调 show() 才出来；出来在主屏幕正中）
    // 参数: strVersion - 版本号，写在右下角；pParent - 父窗口（一般不给）
    explicit SplashScreen(const QString& strVersion, QWidget* pParent = nullptr);

    // 20261127 ZJH 进到第几步。步号从 1 起；步号不对（小于 1、大于总步数、往回走）不理
    // 参数: nStep - 第几步；nTotal - 一共几步；strText - 这一步在干什么（一句中文）；eMode - 见 StageMode
    void setStage(int nStep, int nTotal, const QString& strText, StageMode eMode = StageMode::Blocking);

    // 20261127 ZJH 这一步等得久时补一句（比如“已等 5 秒，最多等 30 秒”），写在步骤文字后面；给空串就去掉
    void setWaitNote(const QString& strNote);

    // 20261127 ZJH 都好了（主窗口已经显示出来之后调）：进度走满，提到主窗口上面淡出，淡完自己关掉、删掉。
    // 立刻返回，不等淡完
    void finish();

    // 20261127 ZJH 下面几个给用例和日志看
    QString stageText() const { return m_strStage; }      // 20261127 ZJH 现在这一步的文字
    QString waitNote() const { return m_strWaitNote; }    // 20261127 ZJH 等得久时补的那一句
    QString versionText() const { return m_strVersion; }  // 20261127 ZJH 右下角的版本文字
    int stage() const { return m_nStep; }                 // 20261127 ZJH 第几步（还没开始是 0）
    int stageCount() const { return m_nTotal; }           // 20261127 ZJH 一共几步
    double shownProgress() const { return m_dShown; }     // 20261127 ZJH 进度条画到几成（0 ~ 1，只增不减）
    double markProgress() const;                          // 20261127 ZJH 图标画到几成（0 ~ 1）
    bool isFinishing() const { return m_bFinishing; }     // 20261127 ZJH 是不是已经在淡出
    static int fadeOutMs() { return s_nFadeOutMs; }       // 20261127 ZJH 淡出用多少毫秒

protected:
    void paintEvent(QPaintEvent* pEvent) override;

private:
    // 20261127 ZJH 动画走一格：进度条往目标靠，重画
    void tick();
    // 20261127 ZJH 这一步的进度条该到哪：干完的步数占的份，界面线程还在转的那一步再按等了多久慢慢往前蹭（蹭不过这一步的九成）
    double targetProgress() const;

    static constexpr int s_nCardWidth = 520;   // 20261127 ZJH 卡片宽（逻辑像素）
    static constexpr int s_nCardHeight = 300;  // 20261127 ZJH 卡片高
    static constexpr int s_nIntroMs = 600;     // 20261127 ZJH 图标画出来用多少毫秒
    static constexpr int s_nFadeOutMs = 220;   // 20261127 ZJH 淡出用多少毫秒

    QString m_strVersion;                     // 20261127 ZJH 版本号
    QString m_strStage;                       // 20261127 ZJH 现在这一步的文字
    QString m_strWaitNote;                    // 20261127 ZJH 等得久时补的那一句
    int m_nStep = 0;                          // 20261127 ZJH 第几步（从 1 起，0 是还没开始）
    int m_nTotal = 1;                         // 20261127 ZJH 一共几步
    StageMode m_eMode = StageMode::Blocking;  // 20261127 ZJH 这一步界面线程转不转
    double m_dShown = 0.0;                    // 20261127 ZJH 进度条画到几成
    bool m_bIntroDone = false;                // 20261127 ZJH 图标是不是已经画完整（画完就不再回头）
    bool m_bFinishing = false;                // 20261127 ZJH 是不是已经在淡出
    QElapsedTimer m_timerIntro;               // 20261127 ZJH 图标从什么时候开始画的
    QElapsedTimer m_timerStage;               // 20261127 ZJH 这一步从什么时候开始的
    QTimer m_timerTick;                       // 20261127 ZJH 动画的节拍（约 60 帧/秒；界面线程被占住时自然停）
};

}  // namespace gw
