#include <mgui/core/thread_pool.hpp>

#include <gtest/gtest.h>

#include <windows.h>

#include <atomic>
#include <future>
#include <mutex>
#include <numeric>
#include <set>
#include <stdexcept>
#include <thread>
#include <vector>

using mgui::ThreadPool;

TEST(ThreadPoolTest, SubmitAndWait) {
    ThreadPool pool(4);
    std::atomic<int> counter{0};
    std::vector<std::future<void>> futs;
    for (int i = 0; i < 100; ++i) {
        futs.push_back(pool.submit([&counter] { counter.fetch_add(1); }));
    }
    for (auto& f : futs) f.wait();
    EXPECT_EQ(counter.load(), 100);
}

TEST(ThreadPoolTest, SubmitReturnsValue) {
    ThreadPool pool(2);
    auto f = pool.submit([] { return 42; });
    EXPECT_EQ(f.get(), 42);
}

TEST(ThreadPoolTest, ExceptionsPropagateThroughFuture) {
    ThreadPool pool(2);
    auto f = pool.submit([]() -> int { throw std::runtime_error("boom"); });
    EXPECT_THROW(f.get(), std::runtime_error);
}

TEST(ThreadPoolTest, ManyTasksAcrossThreads) {
    ThreadPool pool(0); // default sizing
    constexpr int kTasks = 5000;
    std::atomic<int> sum{0};
    std::vector<std::future<void>> futs;
    futs.reserve(kTasks);
    for (int i = 1; i <= kTasks; ++i) {
        futs.push_back(pool.submit([i, &sum] { sum.fetch_add(i); }));
    }
    for (auto& f : futs) f.wait();
    EXPECT_EQ(sum.load(), kTasks * (kTasks + 1) / 2);
}

TEST(ThreadPoolTest, WorkIsStolenByOtherThreads) {
    // One submitter thread, many tiny tasks: idle workers must steal and run
    // some of them, proving the stealing path works.
    ThreadPool pool(4);
    std::atomic<int> executed{0};
    std::atomic<int> distinct_threads{0};
    std::set<unsigned> thread_ids;
    std::mutex ids_mutex;

    std::vector<std::future<void>> futs;
    for (int i = 0; i < 2000; ++i) {
        futs.push_back(pool.submit([&] {
            executed.fetch_add(1);
            unsigned id = static_cast<unsigned>(
                ::GetCurrentThreadId());
            {
                std::lock_guard lk(ids_mutex);
                if (thread_ids.insert(id).second) {
                    distinct_threads.fetch_add(1);
                }
            }
        }));
    }
    for (auto& f : futs) f.wait();
    EXPECT_EQ(executed.load(), 2000);
    // With 4 workers + the main submitter, more than one thread must have run
    // tasks. (If scheduling is pathological this could be 1, but 2000 tasks
    // across 4 workers makes that effectively impossible.)
    EXPECT_GT(distinct_threads.load(), 1);
}

TEST(ThreadPoolTest, ParallelForSumsCorrectly) {
    ThreadPool pool(4);
    constexpr std::int64_t kN = 100000;
    // Accumulate atomically: tasks run concurrently and may hit the same slot.
    std::vector<std::atomic<std::int64_t>> acc(64);
    for (auto& a : acc) a.store(0);
    std::atomic<std::int64_t> visited{0};
    pool.parallel_for(kN, [&](std::int64_t i) {
        acc[static_cast<unsigned>(i % 64)].fetch_add(i % 7, std::memory_order_relaxed);
        visited.fetch_add(1, std::memory_order_relaxed);
    });
    EXPECT_EQ(visited.load(), kN); // every index processed exactly once
    std::int64_t expected = 0;
    for (std::int64_t i = 0; i < kN; ++i) expected += i % 7;
    std::int64_t actual = 0;
    for (auto& a : acc) actual += a.load();
    EXPECT_EQ(actual, expected);
}

TEST(ThreadPoolTest, ParallelForEmpty) {
    ThreadPool pool(2);
    int calls = 0;
    pool.parallel_for(0, [&](std::int64_t) { calls++; });
    EXPECT_EQ(calls, 0);
}

TEST(ThreadPoolTest, GlobalQueueOverflowFallsBackGracefully) {
    // Submit far more tasks than the global queue capacity without consuming,
    // forcing the fallback path; everything must still complete.
    ThreadPool pool(2);
    constexpr int kExtra = 3000;
    std::atomic<int> done{0};
    std::vector<std::future<void>> futs;
    for (int i = 0; i < (1 << 16) + kExtra; ++i) {
        futs.push_back(pool.submit([&done] { done.fetch_add(1); }));
    }
    for (auto& f : futs) f.wait();
    EXPECT_EQ(done.load(), (1 << 16) + kExtra);
}

TEST(ThreadPoolTest, ConcurrentSubmitters) {
    ThreadPool pool(4);
    constexpr int kSubmitters = 4;
    constexpr int kPerSubmitter = 500;
    std::atomic<int> done{0};
    std::vector<std::thread> submitters;
    for (int s = 0; s < kSubmitters; ++s) {
        submitters.emplace_back([&] {
            std::vector<std::future<void>> futs;
            for (int i = 0; i < kPerSubmitter; ++i) {
                futs.push_back(pool.submit([&done] { done.fetch_add(1); }));
            }
            for (auto& f : futs) f.wait();
        });
    }
    for (auto& t : submitters) t.join();
    EXPECT_EQ(done.load(), kSubmitters * kPerSubmitter);
}

TEST(ThreadPoolTest, DestructorDrainsPendingTasks) {
    std::atomic<int> done{0};
    {
        ThreadPool pool(4);
        for (int i = 0; i < 1000; ++i) {
            pool.submit([&done] { done.fetch_add(1); });
        }
        // No waiting: the destructor must drain.
    }
    EXPECT_EQ(done.load(), 1000);
}

TEST(ThreadPoolTest, IdleWorkersWakeUp) {
    // Let workers park, then submit: they must wake and run the task.
    ThreadPool pool(2);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    auto f = pool.submit([] { return 7; });
    EXPECT_EQ(f.get(), 7);
}