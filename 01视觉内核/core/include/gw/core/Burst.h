// 20261124 ZJH 连拍的张号对应（docs/07 第 4 节）：连拍开始后收到的第 1 帧是第 1 张，依次往后；
// 相机帧号跳号时跳了几号就记几张漏掉，后面的张号照样往后排，不往前挪（漏第 4 张时第 5 张仍是第 5 张）；
// 收满张数后再来的帧记“多了”；等下一张超时、连拍结束时没收齐，剩下的张都记漏。
// 只管编号，不碰图、不碰时间，等待和超时由调用方做（纯逻辑，用例直接喂帧号）。
#pragma once

#include <QList>
#include <QString>

namespace gw {

class BurstTracker {
public:
    explicit BurstTracker(int nCount);  // 20261124 ZJH 这一串应收几张（>= 1）

    // 20261124 ZJH 来了一帧（相机帧号，从 1 起递增；0 表示相机不给帧号，不查跳号）
    // 返回这一帧的张号（>= 1）；收满后再来的返回 0（多了一张）。listMissedOut 填因为跳号而记漏的张号
    int onFrame(quint64 nCameraSeq, QList<int>& listMissedOut);
    // 20261124 ZJH 等不到了（张间超时、连拍结束）：还没收到的张全记漏，返回这些张号
    QList<int> finish();

    int count() const { return m_nCount; }
    int received() const { return m_nReceived; }  // 20261124 ZJH 收到几张（不含多出来的）
    int missed() const { return m_listMissed.size(); }
    int extra() const { return m_nExtra; }            // 20261124 ZJH 多了几张
    bool full() const { return m_nNext > m_nCount; }  // 20261124 ZJH 每一张都有着落了（收到或记漏）
    const QList<int>& missedNos() const { return m_listMissed; }

private:
    int m_nCount = 1;         // 20261124 ZJH 应收几张
    int m_nNext = 1;          // 20261124 ZJH 下一帧该是第几张
    int m_nReceived = 0;      // 20261124 ZJH 收到几张
    int m_nExtra = 0;         // 20261124 ZJH 多了几张
    quint64 m_nLastSeq = 0;   // 20261124 ZJH 上一帧的相机帧号；0 表示还没收到过
    QList<int> m_listMissed;  // 20261124 ZJH 记漏的张号
};

}  // namespace gw
