// Multi-slot lock-free frame handoff between the UI thread (producer) and
// the render thread (consumer).
//
// The producer spins until it can claim a FREE slot, fills the frame, and
// publishes it (READY). The consumer picks up any READY frame, renders it,
// and returns the slot (FREE). With kSlots > 1 the producer never stalls on
// a slow render for longer than the slot pool takes to drain; the consumer
// always finds the most recently published frame first.
#pragma once

#include <atomic>
#include <cstddef>
#include <optional>
#include <thread>
#include <utility>

namespace mgui::lf {

enum class SlotState : int { Free = 0, Ready = 1, Rendering = 2 };

template <typename T, std::size_t kSlots = 4>
class FrameHandoff {
    static_assert(kSlots >= 2);

public:
    // Producer side: claims a free slot, blocking (with spin) until one is
    // available. Returns a reference the caller must fill, then publish().
    struct Claim {
        FrameHandoff* owner = nullptr;
        std::size_t index = 0;
        T* frame = nullptr;

        void publish() {
            // Stamp the publish sequence BEFORE making the slot Ready so the
            // consumer can pick the newest frame, not the lowest slot index.
            owner->slots_[index].seq.store(
                owner->next_seq_.fetch_add(1, std::memory_order_relaxed),
                std::memory_order_release);
            owner->slots_[index].state.store(SlotState::Ready, std::memory_order_release);
            owner = nullptr;
        }
    };

    Claim acquire_free() {
        for (;;) {
            for (std::size_t i = 0; i < kSlots; ++i) {
                SlotState expected = SlotState::Free;
                if (slots_[i].state.compare_exchange_strong(expected, SlotState::Rendering,
                                                            std::memory_order_acq_rel)) {
                    // Temporarily Rendering so no consumer can take it yet;
                    // the producer fills it and publishes as Ready.
                    return Claim{this, i, &slots_[i].frame};
                }
            }
            std::this_thread::yield();
        }
    }

    // Consumer side: takes the MOST RECENTLY published ready frame (highest
    // sequence), never the lowest slot index: with several frames queued,
    // index order would render older frames after newer ones and the screen
    // would jump back and forth (visible flicker during fast input).
    // The caller must call release() when done rendering.
    std::optional<Claim> acquire_ready() {
        std::size_t best = kSlots;
        uint64_t best_seq = 0;
        for (std::size_t i = 0; i < kSlots; ++i) {
            if (slots_[i].state.load(std::memory_order_acquire) != SlotState::Ready) {
                continue;
            }
            const uint64_t s = slots_[i].seq.load(std::memory_order_acquire);
            if (s > best_seq) {
                best_seq = s;
                best = i;
            }
        }
        if (best == kSlots) return std::nullopt;
        SlotState expected = SlotState::Ready;
        if (!slots_[best].state.compare_exchange_strong(expected, SlotState::Rendering,
                                                        std::memory_order_acq_rel)) {
            return std::nullopt; // lost a race to another consumer: nothing ready
        }
        // Latest-wins: older Ready frames are stale by definition. Dropping
        // them here (single-consumer policy) is what stops the screen from
        // ever rendering an older frame after a newer one. The scan above can
        // miss a slot that turns Ready mid-call (it still read Rendering), so
        // the sweep compares sequence numbers: a frame newer than the winner
        // must survive for the next acquire, or it would be dropped unseen.
        for (std::size_t i = 0; i < kSlots; ++i) {
            if (i != best &&
                slots_[i].state.load(std::memory_order_acquire) ==
                    SlotState::Ready &&
                slots_[i].seq.load(std::memory_order_acquire) < best_seq) {
                SlotState want = SlotState::Ready;
                slots_[i].state.compare_exchange_strong(want, SlotState::Free,
                                                        std::memory_order_acq_rel);
            }
        }
        return Claim{this, best, &slots_[best].frame};
    }

    void release(std::size_t index) {
        slots_[index].state.store(SlotState::Free, std::memory_order_release);
    }

    // True when no slot currently holds a published (Ready) frame.
    bool idle() const {
        for (std::size_t i = 0; i < kSlots; ++i) {
            if (slots_[i].state.load(std::memory_order_acquire) == SlotState::Ready) {
                return false;
            }
        }
        return true;
    }

private:
    struct alignas(64) Slot {
        std::atomic<SlotState> state{SlotState::Free};
        std::atomic<uint64_t> seq{0}; // publish stamp; higher = newer
        T frame{};
    };

    Slot slots_[kSlots];
    // Single producer: relaxed fetch_add is enough for a unique stamp.
    std::atomic<uint64_t> next_seq_{1};
};

} // namespace mgui::lf