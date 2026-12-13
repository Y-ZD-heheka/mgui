// Lock-free work-stealing thread pool.
//
// Every worker owns a bounded Chase-Lev deque (see lockfree/work_stealing_deque.hpp).
// Submissions from pool threads land in the caller's local deque; submissions
// from external threads go to a global bounded MPMC queue, with a mutex-guarded
// fallback list used only when the global queue overflows. Idle workers first
// try their own deque, then steal from random victims, then drain the global
// queue, then park on a condition variable (after a short spin).
//
// Contract:
//  - Do not block waiting for a task from inside another task on the same pool.
//  - Do not submit after destruction has begun.
//  - The destructor drains: all tasks submitted before destruction complete.
#pragma once

#include <mgui/core/lockfree/mpmc_queue.hpp>
#include <mgui/core/lockfree/work_stealing_deque.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <deque>
#include <condition_variable>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#if defined(_MSC_VER)
#include <intrin.h>
#endif

namespace mgui {

namespace detail {
inline thread_local std::int32_t tls_worker_id = -1;
} // namespace detail

class ThreadPool {
public:
    explicit ThreadPool(unsigned num_threads = 0)
        : num_threads_(num_threads) {
        if (num_threads_ == 0) {
            unsigned hw = std::thread::hardware_concurrency();
            // Leave headroom for the UI and render threads in GUI workloads.
            num_threads_ = hw > 2 ? hw - 2 : 1;
        }
        deques_.reserve(num_threads_);
        for (unsigned i = 0; i < num_threads_; ++i) {
            deques_.push_back(std::make_unique<lf::WorkStealingDeque<>>());
        }
        workers_.reserve(num_threads_);
        for (unsigned i = 0; i < num_threads_; ++i) {
            workers_.emplace_back([this, i] { worker_loop(i); });
        }
    }

    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    ~ThreadPool() {
        {
            std::lock_guard lk(sleep_mutex_);
            stop_.store(true, std::memory_order_release);
        }
        wake_all();
        for (std::thread& t : workers_) {
            if (t.joinable()) t.join();
        }
    }

    unsigned size() const { return num_threads_; }

    // Approximate number of tasks not yet completed.
    std::size_t pending() const {
        return pending_.load(std::memory_order_relaxed);
    }

    template <typename F>
    requires std::invocable<F>
    auto submit(F&& f) {
        using R = std::invoke_result_t<F>;
        auto state = std::make_shared<std::packaged_task<R()>>(std::forward<F>(f));
        std::future<R> fut = state->get_future();
        pending_.fetch_add(1, std::memory_order_relaxed);

        lf::Task task = [state, this] {
            (*state)();
            pending_.fetch_sub(1, std::memory_order_relaxed);
        };

        bool queued = false;
        std::int32_t id = detail::tls_worker_id;
        if (id >= 0 && id < static_cast<std::int32_t>(deques_.size())) {
            queued = deques_[id]->push(std::move(task));
        }
        if (!queued) {
            enqueue_external(std::move(task));
        }
        wake_one();
        return fut;
    }

    // Blocks the caller until every task submitted through this call has run.
    // `f` is invoked with each index in [0, n); it must not block on the pool.
    template <typename F>
    requires std::invocable<F, std::int64_t>
    void parallel_for(std::int64_t n, F&& f) {
        if (n <= 0) return;
        std::int64_t chunks = static_cast<std::int64_t>(num_threads_) * 4;
        std::int64_t chunk = std::max<std::int64_t>(1, (n + chunks - 1) / chunks);
        std::vector<std::future<void>> futs;
        for (std::int64_t i = 0; i < n; i += chunk) {
            std::int64_t end = std::min(i + chunk, n);
            futs.push_back(submit([i, end, &f] {
                for (std::int64_t j = i; j < end; ++j) f(j);
            }));
        }
        for (std::future<void>& ft : futs) ft.wait();
    }

private:
    void worker_loop(unsigned id) {
        detail::tls_worker_id = static_cast<std::int32_t>(id);
        lf::Task task;
        for (;;) {
            if (deques_[id]->pop(task)) {
                task();
                continue;
            }
            if (try_steal(task)) {
                task();
                continue;
            }
            if (try_global(task)) {
                task();
                continue;
            }
            if (stop_.load(std::memory_order_acquire) && pending_.load(std::memory_order_relaxed) == 0) {
                break;
            }
            wait_for_work();
        }
        // Drain anything left in our own deque before exiting.
        while (deques_[id]->pop(task)) {
            task();
        }
    }

    bool try_steal(lf::Task& task) {
        // Random start victim to spread stealing.
        unsigned start = steal_cursor_.fetch_add(1, std::memory_order_relaxed) % num_threads_;
        for (unsigned i = 0; i < num_threads_; ++i) {
            unsigned victim = (start + i) % num_threads_;
            if (static_cast<std::int32_t>(victim) == detail::tls_worker_id) continue;
            if (deques_[victim]->steal(task)) return true;
        }
        return false;
    }

    bool try_global(lf::Task& task) {
        if (global_queue_.try_pop(task)) return true;
        std::lock_guard lk(fallback_mutex_);
        if (fallback_.empty()) return false;
        task = std::move(fallback_.front());
        fallback_.pop_front();
        return true;
    }

    void enqueue_external(lf::Task&& task) {
        if (global_queue_.try_push(std::move(task))) return;
        std::lock_guard lk(fallback_mutex_);
        fallback_.push_back(std::move(task));
    }

    void wait_for_work() {
        // Brief spin before parking: keeps wake-up latency low under bursts.
        for (int i = 0; i < 2000; ++i) {
            if (stop_.load(std::memory_order_acquire)) return;
            if (pending_.load(std::memory_order_relaxed) > 0) return;
#if defined(_MSC_VER)
            _mm_pause();
#else
            std::this_thread::yield();
#endif
        }
        std::unique_lock lk(sleep_mutex_);
        idle_count_.fetch_add(1, std::memory_order_relaxed);
        while (!stop_.load(std::memory_order_acquire) &&
               pending_.load(std::memory_order_relaxed) == 0) {
            // 1 ms timeout is a liveness backstop against missed notifications.
            sleep_cv_.wait_for(lk, std::chrono::milliseconds(1));
        }
        idle_count_.fetch_sub(1, std::memory_order_relaxed);
    }

    // Notify while holding sleep_mutex_ so a notification can never land
    // between a sleeper's condition re-check and its wait registration.
    void wake_one() {
        if (idle_count_.load(std::memory_order_acquire) == 0) return;
        std::lock_guard lk(sleep_mutex_);
        sleep_cv_.notify_one();
    }

    void wake_all() {
        std::lock_guard lk(sleep_mutex_);
        sleep_cv_.notify_all();
    }

    unsigned num_threads_;
    std::vector<std::unique_ptr<lf::WorkStealingDeque<>>> deques_;
    lf::MpmcQueue<lf::Task> global_queue_{1 << 16};
    std::mutex fallback_mutex_;
    std::deque<lf::Task> fallback_; // used only on global-queue overflow
    std::vector<std::thread> workers_;
    std::atomic<std::size_t> pending_{0};
    std::atomic<unsigned> steal_cursor_{0};
    std::atomic<bool> stop_{false};
    std::atomic<unsigned> idle_count_{0};
    std::mutex sleep_mutex_;
    std::condition_variable sleep_cv_;
};

} // namespace mgui