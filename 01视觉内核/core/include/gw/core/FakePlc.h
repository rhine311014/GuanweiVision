// 20261119 ZJH 进程内的假 PLC（docs/03：本期发送结果写进程内假 PLC 的寄存器表，连通测试接它；真协议是 P2）
// 一张 32 位寄存器表（地址 -> 值），线程安全；界面、用例都能读
#pragma once

#include <QMap>
#include <atomic>
#include <mutex>

namespace gw {

class FakePlc {
public:
    // 20261119 ZJH 进程内唯一一个
    static FakePlc& instance();

    void write(int nAddress, qint32 nValue);                      // 20261119 ZJH 写一个寄存器
    qint32 read(int nAddress) const;                              // 20261119 ZJH 读一个寄存器；没写过的为 0
    QMap<int, qint32> snapshot() const;                           // 20261119 ZJH 整张表
    void clear();                                                 // 20261119 ZJH 清空（用例用）
    bool isOnline() const { return m_bOnline.load(); }            // 20261119 ZJH 是否“连着”（测试连通看它）
    void setOnlineForTest(bool bOnline) { m_bOnline = bOnline; }  // 20261119 ZJH 用例模拟断开
    quint64 writeCount() const;                                   // 20261119 ZJH 累计写次数

private:
    mutable std::mutex m_mutex;         // 20261119 ZJH 保护寄存器表
    QMap<int, qint32> m_mapRegs;        // 20261119 ZJH 寄存器：地址 -> 值
    std::atomic<bool> m_bOnline{true};  // 20261119 ZJH 在线（用例从别的线程改）
    quint64 m_nWrites = 0;              // 20261119 ZJH 写次数
};

}  // namespace gw
