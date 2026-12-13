#include "mgui/debug/debug_controller.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <thread>
#include <vector>

using namespace mgui;
using namespace mgui::debug;

TEST(DebugControllerTest, InjectedEventsDrainInOrder) {
    DebugController dbg;

    InputEvent e1;
    e1.kind = InputEvent::Kind::Mouse;
    e1.mouse.type = MouseEventType::Down;
    e1.mouse.pos = {10, 20};

    InputEvent e2;
    e2.kind = InputEvent::Kind::Key;
    e2.key.key = Key::Space;
    e2.key.down = true;

    dbg.inject(e1);
    dbg.inject(e2);

    InputEvent out;
    ASSERT_TRUE(dbg.try_drain_injected(out));
    EXPECT_EQ(out.kind, InputEvent::Kind::Mouse);
    EXPECT_FLOAT_EQ(out.mouse.pos.x, 10.0f);

    ASSERT_TRUE(dbg.try_drain_injected(out));
    EXPECT_EQ(out.kind, InputEvent::Kind::Key);
    EXPECT_EQ(out.key.key, Key::Space);

    EXPECT_FALSE(dbg.try_drain_injected(out));
}

TEST(DebugControllerTest, ConcurrentInjection) {
    DebugController dbg;
    constexpr int kProducers = 4;
    constexpr int kPer = 5000;
    constexpr int kTotal = kProducers * kPer;

    std::vector<std::thread> producers;
    for (int p = 0; p < kProducers; ++p) {
        producers.emplace_back([&dbg, p] {
            for (int i = 0; i < kPer; ++i) {
                InputEvent ev;
                ev.kind = InputEvent::Kind::Key;
                ev.key.key = Key::Space;
                ev.key.unicode = static_cast<uint32_t>(p * kPer + i);
                dbg.inject(ev); // blocks while the queue is full
            }
        });
    }

    // Drain concurrently: inject() applies backpressure when full, so a
    // single-threaded drain of more than capacity events would deadlock.
    std::vector<uint32_t> seen;
    seen.reserve(kTotal);
    std::thread consumer([&] {
        InputEvent out;
        while (static_cast<int>(seen.size()) < kTotal) {
            if (dbg.try_drain_injected(out)) {
                seen.push_back(out.key.unicode);
            } else {
                std::this_thread::yield();
            }
        }
    });

    for (auto& t : producers) t.join();
    consumer.join();

    EXPECT_EQ(seen.size(), static_cast<size_t>(kTotal));
    std::sort(seen.begin(), seen.end());
    for (size_t i = 0; i < seen.size(); ++i) {
        EXPECT_EQ(seen[i], static_cast<uint32_t>(i));
    }
}

TEST(DebugControllerTest, StatsFormatAndNotes) {
    DebugController dbg;
    dbg.note_frame_published(1, 1.25);
    dbg.note_frame_rendered(1, 2.5, 0.75);

    std::string s = dbg.stats().format();
    EXPECT_NE(s.find("FPS"), std::string::npos);
    EXPECT_NE(s.find("handoff"), std::string::npos);
    EXPECT_EQ(dbg.stats().frames_published.load(), 1u);
    EXPECT_EQ(dbg.stats().frames_rendered.load(), 1u);
    EXPECT_DOUBLE_EQ(dbg.stats().ui_build_ms.load(), 1.25);
    EXPECT_DOUBLE_EQ(dbg.stats().render_ms.load(), 2.5);
}

TEST(DebugControllerTest, ScreenshotRequestFlag) {
    DebugController dbg;
    EXPECT_FALSE(dbg.has_pending_screenshot());
    dbg.request_screenshot("whatever.png");
    EXPECT_TRUE(dbg.has_pending_screenshot());
}

TEST(DebugControllerTest, RecordingToggle) {
    DebugController dbg;
    EXPECT_FALSE(dbg.is_recording());
    dbg.start_recording("mgui_test_rec_dir", 30);
    EXPECT_TRUE(dbg.is_recording());
    dbg.stop_recording();
    EXPECT_FALSE(dbg.is_recording());
}