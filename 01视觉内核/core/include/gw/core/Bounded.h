// 20261127 ZJH 限时等一件事（硬规则 8：所有等待都有超时）。给那些自己不带超时、又可能一直不回来的调用用，
// 比如开机查 HALCON 许可（浮动许可的服务器连不上时 HALCON 会一直等，待确认 260 ②）。
// 做法：另开一条线程去做，调用的人最多等 nTimeoutMs；到时没做完就不再等。那条线程停不下来，留着自己做完，
// 结果丢掉——所以 fnRun 里用到的东西要活得比它久（按值捕获，或者用进程里一直在的对象）
#pragma once

#include <chrono>
#include <functional>
#include <future>
#include <optional>
#include <thread>
#include <utility>

namespace gw {

// 20261127 ZJH 另开一条线程跑 fnRun，最多等 nTimeoutMs 毫秒
// 参数: fnRun - 要做的事，返回 T；nTimeoutMs - 最多等多少毫秒，0 或负数按“不等”算
// 返回: 按时做完是它的返回值；到时没做完是空（std::nullopt）。fnRun 抛的异常原样抛给调用的人
template <typename T>
std::optional<T> runBounded(std::function<T()> fnRun, int nTimeoutMs) {
    std::packaged_task<T()> task(std::move(fnRun));  // 20261127 ZJH 把要做的事包起来，结果（或异常）经 future 取
    std::future<T> future = task.get_future();       // 20261127 ZJH 调用的人这一头：等结果用
    // 20261127 ZJH 放到自己的线程里做，不 join：到时没做完也不能卡住调用的人；任务对象搬进线程，线程在它就在
    std::thread(std::move(task)).detach();
    const auto timeout = std::chrono::milliseconds(nTimeoutMs > 0 ? nTimeoutMs : 0);  // 20261127 ZJH 负数当 0
    // 20261127 ZJH 到时还没做完：不等了（packaged_task 的 future 析构时不会等，和 std::async 的不一样）
    if (future.wait_for(timeout) != std::future_status::ready) {
        return std::nullopt;  // 20261127 ZJH 空 = 没等到
    }
    return future.get();  // 20261127 ZJH 做完了：取结果；fnRun 抛过异常的话在这里原样抛出
}

}  // namespace gw
