// Bounded MPMC lock-free queue with try_push/try_pop semantics.
//
// Design: monotonic position counters (enqueue_pos_, dequeue_pos_) are
// claimed with CAS -- a position is only consumed if its cell handshake
// succeeds, so no position is ever "abandoned". Per-cell sequence numbers
// form the producer/consumer handshake:
//
//   cell.seq == pos       -> cell ready for the producer at position pos
//   cell.seq == pos + 1   -> cell holds data for position pos
//   cell.seq == pos + cap -> cell ready for the producer of the next lap
//
// Unlike a fetch_add-claim scheme, a consumer that finds a cell not yet
// produced simply reports "empty" without advancing dequeue_pos_, so items
// produced later at that position are never lost.
#pragma once

#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <thread>
#include <utility>

namespace mgui::lf {

template <typename T>
class MpmcQueue {
public:
    explicit MpmcQueue(std::size_t capacity) {
        if (capacity < 2) capacity = 2;
        capacity_ = std::bit_ceil(capacity);
        mask_ = capacity_ - 1;
        cells_ = std::make_unique<Cell[]>(capacity_);
        for (std::size_t i = 0; i < capacity_; ++i) {
            cells_[i].seq.store(i, std::memory_order_relaxed);
        }
    }

    MpmcQueue(const MpmcQueue&) = delete;
    MpmcQueue& operator=(const MpmcQueue&) = delete;

    // Returns false if the queue is (temporarily) full.
    bool try_push(const T& value) {
        std::optional<T> opt(value);
        return try_push_impl(std::move(opt));
    }

    bool try_push(T&& value) {
        std::optional<T> opt(std::move(value));
        return try_push_impl(std::move(opt));
    }

    // Returns false if the queue is (temporarily) empty.
    bool try_pop(T& out) {
        std::size_t pos = dequeue_pos_.load(std::memory_order_relaxed);
        for (;;) {
            Cell& cell = cells_[pos & mask_];
            std::size_t seq = cell.seq.load(std::memory_order_acquire);
            if (seq == pos + 1) {
                if (dequeue_pos_.compare_exchange_strong(
                        pos, pos + 1, std::memory_order_acq_rel,
                        std::memory_order_relaxed)) {
                    out = std::move(*cell.slot);
                    // Ready for the producer of the next lap (pos + capacity_).
                    cell.seq.store(pos + capacity_, std::memory_order_release);
                    return true;
                }
                // Lost the race; CAS failure refreshed `pos`. Retry.
            } else if (seq == pos) {
                return false; // position not produced yet -> empty
            } else {
                // Transient: a position claimed ahead of us has not published
                // its seq update yet. Yield and re-read the cursor.
                std::this_thread::yield();
                pos = dequeue_pos_.load(std::memory_order_relaxed);
            }
        }
    }

    bool empty() const {
        std::size_t e = enqueue_pos_.load(std::memory_order_relaxed);
        std::size_t d = dequeue_pos_.load(std::memory_order_relaxed);
        return e == d;
    }

    std::size_t capacity() const { return capacity_; }

private:
    bool try_push_impl(std::optional<T>&& value) {
        std::size_t pos = enqueue_pos_.load(std::memory_order_relaxed);
        for (;;) {
            Cell& cell = cells_[pos & mask_];
            std::size_t seq = cell.seq.load(std::memory_order_acquire);
            if (seq == pos) {
                if (enqueue_pos_.compare_exchange_strong(
                        pos, pos + 1, std::memory_order_acq_rel,
                        std::memory_order_relaxed)) {
                    cell.slot = std::move(value);
                    cell.seq.store(pos + 1, std::memory_order_release);
                    return true;
                }
                // Lost the race; CAS failure refreshed `pos`. Retry.
            } else if (seq < pos) {
                return false; // cell not drained yet -> full
            } else {
                // Transient stale state; yield and re-read the cursor.
                std::this_thread::yield();
                pos = enqueue_pos_.load(std::memory_order_relaxed);
            }
        }
    }

    struct alignas(64) Cell {
        std::atomic<std::size_t> seq{0};
        std::optional<T> slot;
    };

    std::size_t capacity_;
    std::size_t mask_;
    std::unique_ptr<Cell[]> cells_;
    std::atomic<std::size_t> enqueue_pos_{0};
    alignas(64) std::atomic<std::size_t> dequeue_pos_{0};
};

} // namespace mgui::lf