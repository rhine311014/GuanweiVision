// 20261119 ZJH 进程内假 PLC 实现
#include "gw/core/FakePlc.h"

namespace gw {

// 20261119 ZJH 进程内唯一一个
FakePlc& FakePlc::instance() {
    static FakePlc s_plc;  // 20261119 ZJH 函数内静态：第一次用时构造，线程安全
    return s_plc;
}

// 20261119 ZJH 写
void FakePlc::write(int nAddress, qint32 nValue) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_mapRegs[nAddress] = nValue;
    ++m_nWrites;
}

// 20261119 ZJH 读
qint32 FakePlc::read(int nAddress) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_mapRegs.value(nAddress, 0);
}

// 20261119 ZJH 整张表
QMap<int, qint32> FakePlc::snapshot() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_mapRegs;
}

// 20261119 ZJH 清空
void FakePlc::clear() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_mapRegs.clear();
    m_nWrites = 0;
}

// 20261119 ZJH 写次数
quint64 FakePlc::writeCount() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_nWrites;
}

}  // namespace gw
