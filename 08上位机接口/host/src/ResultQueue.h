// 20261126 ZJH 上位机接口的结果队列（docs/00 第 4 节：结果队列定长，满了丢最旧）
// 检测线程放、上位机取；取的时候可以等（有上限），先看最早的一个能不能取走（调用方缓冲区够不够），够了才取走。
// 只用标准库，不依赖 Qt，能单独测。
#pragma once

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>

namespace gw::host {

template <typename T>
class ResultQueue {
public:
    // 20261126 ZJH 取的结果
    enum class Take {
        Taken,     // 20261126 ZJH 取走了
        Empty,     // 20261126 ZJH 等到超时也没有
        Rejected,  // 20261126 ZJH 有，但调用方不收（缓冲区不够），留在队列里
        Closed,    // 20261129 ZJH 队列关了（实例在销毁），不再等也不再给
    };

    explicit ResultQueue(std::size_t nCapacity = 16) : m_nCapacity(nCapacity < 1 ? 1 : nCapacity) {}

    // 20261126 ZJH 放一个；满了丢最旧的并计数。返回这次丢了几个（0 或 1）
    std::size_t push(T item) {
        std::size_t nDropped = 0;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            while (m_deque.size() >= m_nCapacity) {
                m_deque.pop_front();
                ++m_nDropped;
                ++nDropped;
            }
            m_deque.push_back(std::move(item));
        }
        m_cv.notify_all();
        return nDropped;
    }

    // 20261126 ZJH 取最早的一个：最多等 nTimeoutMs；fnAccept 在锁里看一眼（要快），返回 true 才取走并放进 optOut
    Take take(int nTimeoutMs, const std::function<bool(const T&)>& fnAccept, std::optional<T>& optOut) {
        std::unique_lock<std::mutex> lock(m_mutex);
        const bool bHave = m_cv.wait_for(lock, std::chrono::milliseconds(nTimeoutMs < 0 ? 0 : nTimeoutMs),
                                         [this] { return !m_deque.empty() || m_bWake || m_bClosed; });
        m_bWake = false;
        // 20261129 ZJH 关了：等着的全部回“关了”（关闭标志不清，每个等着的都看得到）
        if (m_bClosed) {
            return Take::Closed;
        }
        if (!bHave || m_deque.empty()) {
            return Take::Empty;
        }
        if (fnAccept && !fnAccept(m_deque.front())) {
            return Take::Rejected;
        }
        optOut = std::move(m_deque.front());
        m_deque.pop_front();
        return Take::Taken;
    }

    // 20261126 ZJH 改长度（1 起）；改短时丢最旧的并计数
    void setCapacity(std::size_t nCapacity) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_nCapacity = nCapacity < 1 ? 1 : nCapacity;
        while (m_deque.size() > m_nCapacity) {
            m_deque.pop_front();
            ++m_nDropped;
        }
    }

    // 20261126 ZJH 叫醒正在等的（销毁前用，免得有人一直等到超时）
    void wakeAll() {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_bWake = true;
        }
        m_cv.notify_all();
    }

    // 20261129 ZJH 关掉（销毁前用）：正在等的全部马上回 Closed，之后再取也回 Closed；不能再打开
    void close() {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_bClosed = true;
        }
        m_cv.notify_all();
    }

    void clear() {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_deque.clear();
    }

    std::size_t size() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_deque.size();
    }

    std::size_t capacity() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_nCapacity;
    }

    unsigned long long droppedCount() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_nDropped;
    }

private:
    mutable std::mutex m_mutex;         // 20261126 ZJH 保护下面各项
    std::condition_variable m_cv;       // 20261126 ZJH 有新结果了
    std::deque<T> m_deque;              // 20261126 ZJH 最早的在前
    std::size_t m_nCapacity;            // 20261126 ZJH 长度
    unsigned long long m_nDropped = 0;  // 20261126 ZJH 满了丢掉的个数
    bool m_bWake = false;               // 20261126 ZJH 被叫醒（不是来了结果）
    bool m_bClosed = false;             // 20261129 ZJH 关了（实例在销毁）
};

}  // namespace gw::host
