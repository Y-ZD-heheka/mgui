// Bounded work-stealing deque (single-producer, multi-consumer).
//
// Design notes:
//  - The owner thread pushes; every deque in the pool has exactly one owner.
//    Consumers (the owner itself and thieves) pop from the opposite end and
//    must win a CAS on top_ before reading a slot.
//  - Slot reuse safety: positions are monotonic 64-bit integers over a
//    power-of-two circular buffer, so position p and p + capacity share a
//    cell. A naive "count live elements" check is NOT sufficient: a consumer
//    may have won the CAS for position p - capacity but still be mid-read on
//    the shared cell. Instead each cell carries a sequence number that forms
//    a strict handshake:
//
//      cell.seq == p      -> cell free for the producer at position p
//      cell.seq == p + 1  -> cell holds data for the consumer at position p
//
//    The producer writes the task and only then publishes seq = p + 1; the
//    consumer moves the task out and only then publishes seq = p + capacity.
//    A push at position p therefore observes seq == p only after the reader
//    of position p - capacity has finished, which rules out any torn or
//    double-moved std::function.
//  - try semantics: pop() reports empty without consuming a position when no
//    data is present, so no task can ever be lost.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <thread>
#include <utility>

namespace mgui::lf {

using Task = std::function<void()>;

template <std::size_t kCapacity = 4096>
class WorkStealingDeque {
    static_assert((kCapacity & (kCapacity - 1)) == 0, "capacity must be power of two");

public:
    WorkStealingDeque() : cells_(std::make_unique<Cell[]>(kCapacity)) {
        for (std::size_t i = 0; i < kCapacity; ++i) {
            cells_[i].seq.store(static_cast<std::int64_t>(i), std::memory_order_relaxed);
        }
    }

    WorkStealingDeque(const WorkStealingDeque&) = delete;
    WorkStealingDeque& operator=(const WorkStealingDeque&) = delete;

    // Owner thread only. Returns false when the deque is full (the next cell
    // is still being read by a consumer).
    bool push(Task task) {
        std::int64_t pos = bottom_.load(std::memory_order_relaxed);
        Cell& cell = cells_[pos & kMask];
        if (cell.seq.load(std::memory_order_acquire) != pos) {
            return false; // cell not free yet -> full
        }
        cell.task = std::move(task);
        cell.seq.store(pos + 1, std::memory_order_release);
        bottom_.store(pos + 1, std::memory_order_relaxed);
        return true;
    }

    // Owner or thief. Returns false when empty.
    bool pop(Task& out) {
        std::int64_t pos = top_.load(std::memory_order_acquire);
        for (;;) {
            Cell& cell = cells_[pos & kMask];
            std::int64_t seq = cell.seq.load(std::memory_order_acquire);
            if (seq == pos + 1) {
                if (top_.compare_exchange_strong(pos, pos + 1,
                                                 std::memory_order_acq_rel,
                                                 std::memory_order_relaxed)) {
                    out = std::move(cell.task);
                    // Signal "read complete" so the producer may reuse the
                    // cell for position pos + capacity.
                    cell.seq.store(pos + static_cast<std::int64_t>(kCapacity),
                                   std::memory_order_release);
                    return true;
                }
                // Lost the race; CAS failure refreshed pos. Retry.
            } else if (seq == pos) {
                return false; // no data at this position -> empty
            } else {
                // Transient: the reader of the previous lap on this cell has
                // not published its seq update yet. Yield and retry.
                std::this_thread::yield();
                pos = top_.load(std::memory_order_acquire);
            }
        }
    }

    // Thief side; identical arbitration to pop().
    bool steal(Task& out) {
        return pop(out);
    }

    // Approximate size; useful for tests/metrics only.
    std::int64_t approximate_size() const {
        std::int64_t b = bottom_.load(std::memory_order_relaxed);
        std::int64_t t = top_.load(std::memory_order_relaxed);
        return b > t ? b - t : 0;
    }

private:
    static constexpr std::int64_t kMask = kCapacity - 1;

    struct alignas(64) Cell {
        std::atomic<std::int64_t> seq{0};
        Task task;
    };

    std::atomic<std::int64_t> top_{0};              // next consumer position
    std::atomic<std::int64_t> bottom_{0};           // next producer position
    std::unique_ptr<Cell[]> cells_;
};

} // namespace mgui::lf