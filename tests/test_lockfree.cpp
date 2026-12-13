#include <mgui/core/frame_handoff.hpp>
#include <mgui/core/lockfree/mpmc_queue.hpp>
#include <mgui/core/lockfree/work_stealing_deque.hpp>

#include <gtest/gtest.h>

#include <atomic>
#include <set>
#include <thread>
#include <vector>

using namespace mgui::lf;

// ---------------------------------------------------------------------------
// MpmcQueue
// ---------------------------------------------------------------------------

TEST(MpmcQueueTest, BasicPushPop) {
    MpmcQueue<int> q(4);
    EXPECT_TRUE(q.try_push(1));
    EXPECT_TRUE(q.try_push(2));
    int v = 0;
    EXPECT_TRUE(q.try_pop(v));
    EXPECT_EQ(v, 1);
    EXPECT_TRUE(q.try_pop(v));
    EXPECT_EQ(v, 2);
    EXPECT_FALSE(q.try_pop(v));
}

TEST(MpmcQueueTest, FailsWhenFull) {
    MpmcQueue<int> q(4); // capacity rounds up to 4
    for (int i = 0; i < 4; ++i) EXPECT_TRUE(q.try_push(i));
    EXPECT_FALSE(q.try_push(99));
    int v;
    EXPECT_TRUE(q.try_pop(v));
    EXPECT_TRUE(q.try_push(99)); // slot freed
}

TEST(MpmcQueueTest, MoveOnlyPayload) {
    MpmcQueue<std::unique_ptr<int>> q(8);
    q.try_push(std::make_unique<int>(5));
    std::unique_ptr<int> out;
    ASSERT_TRUE(q.try_pop(out));
    ASSERT_EQ(*out, 5);
}

TEST(MpmcQueueTest, ConcurrentProducersConsumersDeliverEveryValueExactlyOnce) {
    constexpr int kProducers = 4;
    constexpr int kConsumers = 3;
    constexpr int kPerProducer = 20000;
    MpmcQueue<int> q(kProducers * kPerProducer);

    std::vector<std::thread> threads;
    

    for (int p = 0; p < kProducers; ++p) {
        threads.emplace_back([&q, p] {
            for (int i = 0; i < kPerProducer; ++i) {
                int value = p * kPerProducer + i;
                while (!q.try_push(value)) {
                    std::this_thread::yield();
                }
            }
        });
    }

    std::atomic<int> consumed{0};
    std::vector<std::atomic<bool>> flags(kProducers * kPerProducer);
    std::atomic<int> violations{0};

    for (int c = 0; c < kConsumers; ++c) {
        threads.emplace_back([&] {
            int v;
            for (;;) {
                if (q.try_pop(v)) {
                    if (v < 0 || v >= kProducers * kPerProducer) {
                        violations.fetch_add(1);
                        continue;
                    }
                    bool expected = false;
                    if (!flags[v].compare_exchange_strong(expected, true)) {
                        violations.fetch_add(1);
                    }
                    consumed.fetch_add(1);
                } else if (consumed.load(std::memory_order_relaxed) ==
                           kProducers * kPerProducer) {
                    break;
                } else {
                    std::this_thread::yield();
                }
            }
        });
    }

    for (auto& t : threads) t.join();
    EXPECT_EQ(violations.load(), 0);
    EXPECT_EQ(consumed.load(), kProducers * kPerProducer);
}

// ---------------------------------------------------------------------------
// WorkStealingDeque
// ---------------------------------------------------------------------------

TEST(WorkStealingDequeTest, PushPopSingleThreaded) {
    WorkStealingDeque<16> d;
    std::vector<int> order;
    for (int i = 0; i < 5; ++i) {
        int v = i;
        EXPECT_TRUE(d.push([v, &order] { order.push_back(v); }));
    }
    Task t;
    EXPECT_TRUE(d.pop(t));
    t();
    EXPECT_TRUE(d.pop(t));
    t();
    const std::vector<int> expected = {0, 1}; // FIFO consumption order
    EXPECT_EQ(order, expected);
    while (d.pop(t)) t();
    const std::vector<int> expected_all = {0, 1, 2, 3, 4};
    EXPECT_EQ(order, expected_all);
    EXPECT_FALSE(d.pop(t));
}

TEST(WorkStealingDequeTest, StealConsumesOldestLikePop) {
    WorkStealingDeque<16> d;
    std::atomic<int> sum{0};
    for (int i = 1; i <= 4; ++i) {
        d.push([&sum, i] { sum.fetch_add(i); });
    }
    Task t;
    EXPECT_TRUE(d.steal(t));
    t();
    // Consumption is FIFO from the top end: the steal took the oldest task.
    EXPECT_EQ(sum.load(), 1);
    while (d.pop(t)) t();
    EXPECT_EQ(sum.load(), 1 + 2 + 3 + 4);
}

TEST(WorkStealingDequeTest, FullDequeRejectsPush) {
    WorkStealingDeque<4> d;
    Task noop = [] {};
    EXPECT_TRUE(d.push(noop));
    EXPECT_TRUE(d.push(noop));
    EXPECT_TRUE(d.push(noop));
    EXPECT_TRUE(d.push(noop));
    EXPECT_FALSE(d.push(noop));
}

TEST(WorkStealingDequeTest, ConcurrentOwnerAndThievesLoseNoTasks) {
    WorkStealingDeque<1024> d;
    constexpr int kTasks = 50000;
    std::atomic<int> executed{0};
    std::atomic<bool> done_pushing{false};

    std::thread owner([&] {
        for (int i = 0; i < kTasks; ++i) {
            while (!d.push([&executed] { executed.fetch_add(1); })) {
                std::this_thread::yield();
            }
        }
        done_pushing.store(true, std::memory_order_release);
    });

    std::vector<std::thread> thieves;
    std::atomic<int> stolen{0};
    for (int t = 0; t < 3; ++t) {
        thieves.emplace_back([&] {
            Task task;
            while (!done_pushing.load(std::memory_order_acquire) ||
                   d.approximate_size() > 0) {
                if (d.steal(task)) {
                    task();
                    stolen.fetch_add(1);
                } else {
                    std::this_thread::yield();
                }
            }
        });
    }

    owner.join();
    // Owner drains its own deque.
    Task task;
    [[maybe_unused]] int own = 0;
    while (d.pop(task)) {
        task();
        own++;
    }
    for (auto& t : thieves) t.join();

    EXPECT_EQ(executed.load(), kTasks);
    EXPECT_GT(stolen.load(), 0); // thieves must have actually stolen something
}

// ---------------------------------------------------------------------------
// FrameHandoff
// ---------------------------------------------------------------------------

// Latest-wins contract: the consumer must never render an older frame after
// a newer one (that ordering jump is visible screen flicker under fast
// input). Stale Ready frames are dropped at acquire time, so "delivered
// count == published count" is no longer the contract; monotonicity and
// last-frame delivery are.
TEST(FrameHandoffTest, ConsumerSeesMonotonicLatestFrames) {
    struct Frame { int id; };
    FrameHandoff<Frame, 4> handoff;

    constexpr int kFrames = 1000;
    std::atomic<int> last_delivered{-1};
    std::atomic<bool> producer_done{false};

    std::thread producer([&] {
        for (int i = 0; i < kFrames; ++i) {
            auto claim = handoff.acquire_free();
            claim.frame->id = i;
            claim.publish();
        }
        producer_done.store(true, std::memory_order_release);
    });

    std::thread consumer([&] {
        int prev = -1;
        for (;;) {
            if (auto claim = handoff.acquire_ready()) {
                EXPECT_GT(claim->frame->id, prev);
                prev = claim->frame->id;
                last_delivered.store(prev, std::memory_order_release);
                handoff.release(claim->index);
            } else if (producer_done.load(std::memory_order_acquire) &&
                       handoff.idle()) {
                break;
            } else {
                std::this_thread::yield();
            }
        }
    });

    producer.join();
    consumer.join();
    EXPECT_EQ(last_delivered.load(), kFrames - 1);
}

// Explicit stale-drop sequence: with 1..4 queued and slot 0 reused for 5,
// the consumer sees 5 next (not 2), and 2..4 are dropped instead of being
// rendered as jump-backs.
TEST(FrameHandoffTest, StaleReadyFramesAreDroppedForLatest) {
    struct Frame { int id; };
    FrameHandoff<Frame, 4> handoff;

    for (int i = 1; i <= 4; ++i) {
        auto c = handoff.acquire_free();
        c.frame->id = i;
        c.publish();
    }
    auto c1 = handoff.acquire_ready();
    ASSERT_TRUE(c1.has_value());
    EXPECT_EQ(c1->frame->id, 4); // newest of the four queued frames
    handoff.release(c1->index);

    auto c5 = handoff.acquire_free();
    c5.frame->id = 5;
    c5.publish();

    auto c2 = handoff.acquire_ready();
    ASSERT_TRUE(c2.has_value());
    EXPECT_EQ(c2->frame->id, 5); // newest wins, not lowest slot index
    handoff.release(c2->index);

    EXPECT_FALSE(handoff.acquire_ready().has_value()); // 2,3,4 dropped as stale

    auto c6 = handoff.acquire_free();
    c6.frame->id = 6;
    c6.publish();
    auto c3 = handoff.acquire_ready();
    ASSERT_TRUE(c3.has_value());
    EXPECT_EQ(c3->frame->id, 6);
    handoff.release(c3->index);
}