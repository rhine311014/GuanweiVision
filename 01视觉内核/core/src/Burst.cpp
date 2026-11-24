// 20261124 ZJH 连拍张号对应实现
#include "gw/core/Burst.h"

#include <algorithm>

namespace gw {

BurstTracker::BurstTracker(int nCount) : m_nCount(std::max(1, nCount)) {}

// 20261124 ZJH 来了一帧
int BurstTracker::onFrame(quint64 nCameraSeq, QList<int>& listMissedOut) {
    listMissedOut.clear();
    // 20261124 ZJH 相机帧号跳号：中间跳过的几号各记一张漏掉（最多记到这一串的最后一张）
    if (nCameraSeq > 0 && m_nLastSeq > 0 && nCameraSeq > m_nLastSeq + 1) {
        const quint64 nGap = nCameraSeq - m_nLastSeq - 1;  // 20261124 ZJH 跳了几号
        for (quint64 i = 0; i < nGap && m_nNext <= m_nCount; ++i) {
            m_listMissed.append(m_nNext);
            listMissedOut.append(m_nNext);
            ++m_nNext;
        }
    }
    if (nCameraSeq > 0) {
        m_nLastSeq = nCameraSeq;
    }
    // 20261124 ZJH 已经收满（或跳号把剩下的都记漏了）：这一帧是多出来的
    if (m_nNext > m_nCount) {
        ++m_nExtra;
        return 0;
    }
    ++m_nReceived;
    return m_nNext++;  // 20261124 ZJH 这一帧的张号
}

// 20261124 ZJH 收尾
QList<int> BurstTracker::finish() {
    QList<int> listNow;  // 20261124 ZJH 这次记漏的
    while (m_nNext <= m_nCount) {
        m_listMissed.append(m_nNext);
        listNow.append(m_nNext);
        ++m_nNext;
    }
    return listNow;
}

}  // namespace gw
