// 20261119 ZJH 线程间传数据的两种容器（docs/02 线程）
// LatestSlot：只留最新一份，来不及取就被覆盖（显示用：显示慢不拖检测）
// BoundedQueue：定长队列，满了丢最旧的并计数（存盘、记录用：磁盘慢不拖检测，丢了要报警）
// 所有等待都带超时（硬规则 8）
#pragma once

#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <optional>

#include <QtGlobal>

namespace gw {

// 20261119 ZJH 只留最新一份
template <typename T>
class LatestSlot {
public:
    // 20261119 ZJH 放入；原来没被取走的那份被覆盖（计入丢弃数）
    void put(T value) {
        std::lock_guard<std::mutex> lock(m_mutex);
        // 20261119 ZJH 上一份还没取走：覆盖掉
        if (m_optValue) {
            ++m_nOverwritten;
        }
        m_optValue = std::move(value);
        m_cv.notify_one();
    }

    // 20261119 ZJH 取走最新的一份；最多等 nTimeoutMs，没有返回空
    std::optional<T> take(int nTimeoutMs) {
        std::unique_lock<std::mutex> lock(m_mutex);
        m_cv.wait_for(lock, std::chrono::milliseconds(nTimeoutMs), [this] { return m_optValue.has_value(); });
        std::optional<T> result = std::move(m_optValue);
        m_optValue.reset();
        return result;
    }

    // 20261119 ZJH 被覆盖（没显示）的份数
    quint64 overwrittenCount() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_nOverwritten;
    }

private:
    mutable std::mutex m_mutex;    // 20261119 ZJH 保护下面的状态
    std::condition_variable m_cv;  // 20261119 ZJH 有新数据时唤醒取的一方
    std::optional<T> m_optValue;   // 20261119 ZJH 最新一份
    quint64 m_nOverwritten = 0;    // 20261119 ZJH 被覆盖的份数
};

// 20261119 ZJH 定长队列，满了丢最旧
template <typename T>
class BoundedQueue {
public:
    explicit BoundedQueue(std::size_t nCapacity) : m_nCapacity(std::max<std::size_t>(1, nCapacity)) {}

    // 20261119 ZJH 放入；满了先丢最旧的一份。返回这次是否丢了
    bool push(T value) {
        std::lock_guard<std::mutex> lock(m_mutex);
        bool bDropped = false;  // 20261119 ZJH 这次是否丢了
        // 20261119 ZJH 满了：丢最旧的
        if (m_deque.size() >= m_nCapacity) {
            m_deque.pop_front();
            ++m_nDropped;
            bDropped = true;
        }
        m_deque.push_back(std::move(value));
        m_cv.notify_one();
        return bDropped;
    }

    // 20261119 ZJH 放入；满了不放、返回 false（触发用：触发不能悄悄丢，满了要当场回失败）
    bool tryPush(T value) {
        std::lock_guard<std::mutex> lock(m_mutex);
        // 20261119 ZJH 满了
        if (m_deque.size() >= m_nCapacity) {
            return false;
        }
        m_deque.push_back(std::move(value));
        m_cv.notify_one();
        return true;
    }

    // 20261119 ZJH 取最旧的一份；最多等 nTimeoutMs，没有返回空
    std::optional<T> pop(int nTimeoutMs) {
        std::unique_lock<std::mutex> lock(m_mutex);
        m_cv.wait_for(lock, std::chrono::milliseconds(nTimeoutMs), [this] { return !m_deque.empty(); });
        // 20261119 ZJH 等到点还是空
        if (m_deque.empty()) {
            return std::nullopt;
        }
        T value = std::move(m_deque.front());
        m_deque.pop_front();
        return value;
    }

    std::size_t size() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_deque.size();
    }
    // 20261119 ZJH 累计丢弃数
    quint64 droppedCount() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_nDropped;
    }

private:
    const std::size_t m_nCapacity;  // 20261119 ZJH 容量
    mutable std::mutex m_mutex;     // 20261119 ZJH 保护下面的状态
    std::condition_variable m_cv;   // 20261119 ZJH 有新数据时唤醒取的一方
    std::deque<T> m_deque;          // 20261119 ZJH 数据
    quint64 m_nDropped = 0;         // 20261119 ZJH 累计丢弃数
};

}  // namespace gw
