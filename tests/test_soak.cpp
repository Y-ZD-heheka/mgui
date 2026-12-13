// Soak / stability tests (opt-in via environment).
//
// These drive a real Application (window + GL + render thread + lazy
// rendering) under sustained input or widget churn so AddressSanitizer builds
// can shake out memory errors over time. They are SKIPPED by default so the
// regular ctest gate stays fast; set MGUI_SOAK=1 to run them.
//
//   MGUI_SOAK=1             run the soak tests
//   MGUI_SOAK_SECONDS=N     duration budget per test (default 30)
//
// Run under the ASan build (binaryDir build-asan):
//   cmake --preset clang-cl-asan
//   cmake --build --preset build-asan
//   ctest --test-dir build-asan -R "^Soak" --timeout 600
// or directly:
//   build-asan/tests/mgui_tests.exe --gtest_filter=Soak*
//
// Conventions (see README "Soak 与 ASan"):
//   - Windows has no LeakSanitizer, so runs set ASAN_OPTIONS=halt_on_error=1
//     and do not rely on leak detection.
//   - Success criteria: process exits 0, no ASan report, frames keep being
//     published/rendered, and app.stop() shuts run() down cleanly.
//
// Note on WidgetChurnStaysHealthy: the design called for a ListView batch and
// removal, but the widget tree has no ListView and no remove/detach API yet
// (widget.hpp only grows the tree). The churn therefore appends
// Panel+Label "row" batches and hides the previous batch instead of removing
// it; teardown of the whole tree still happens when the Application dies.
#include "mgui/app/application.hpp"
#include "mgui/debug/png_writer.hpp"
#include "mgui/widgets/controls.hpp"
#include "mgui/widgets/image_view.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
#include <thread>
#include <vector>

using namespace mgui;
using namespace std::chrono_literals;

namespace {

// The UCRT marks std::getenv deprecated (it suggests _dupenv_s); the project
// is Windows/clang-cl only, so use the recommended variant directly.
std::string env_string(const char* name) {
    char* buf = nullptr;
    size_t len = 0;
    if (_dupenv_s(&buf, &len, name) != 0 || buf == nullptr) return {};
    std::string s(buf);
    std::free(buf);
    return s;
}

bool soak_enabled() {
    return env_string("MGUI_SOAK") == "1";
}

int soak_seconds() {
    const std::string v = env_string("MGUI_SOAK_SECONDS");
    if (v.empty()) return 30;
    const int n = std::atoi(v.c_str());
    if (n <= 0) return 30;
    return std::min(n, 3600);
}

AppConfig soak_app_config() {
    AppConfig cfg;
    cfg.title = L"MGUI soak test";
    cfg.width = 480;
    cfg.height = 320;
    cfg.vsync = false; // no display pacing: maximum frame pressure
    return cfg;
}

} // namespace

TEST(SoakTest, InputFloodStaysHealthy) {
    if (!soak_enabled()) {
        GTEST_SKIP() << "set MGUI_SOAK=1 to run the soak tests";
    }
    const int seconds = soak_seconds();

    Application app(soak_app_config());
    if (!app.init()) {
        GTEST_SKIP() << "window/OpenGL initialization failed on this machine";
    }

    // A few interactive targets so the flood has real widgets to hit (their
    // press/hover animations also keep the lazy-rendering chain busy).
    std::atomic<int> clicks{0};
    auto* button = app.root().add_child<widgets::Button>("click", [&clicks] {
        clicks.fetch_add(1);
    });
    button->set_bounds(100, 100, 120, 40);
    auto* slider = app.root().add_child<widgets::Slider>(0.5f, nullptr);
    slider->set_bounds(60, 200, 240, 24);

    std::atomic<uint64_t> base_published{0};
    std::atomic<uint64_t> base_rendered{0};
    std::atomic<bool> flood_done{false};

    std::thread driver([&] {
        // Let the first frames build and settle (root bounds sync with the
        // window), then snapshot the counters the flood must grow.
        std::this_thread::sleep_for(300ms);
        base_published.store(app.debug().stats().frames_published.load());
        base_rendered.store(app.debug().stats().frames_rendered.load());

        std::mt19937 rng(0x5EEDu); // fixed seed: reproducible floods
        std::uniform_int_distribution<int> x_dist(0, 479);
        std::uniform_int_distribution<int> y_dist(0, 319);
        std::uniform_int_distribution<int> chance(0, 99);

        // Function keys are deliberately excluded: F11/F12 start recordings
        // and screenshots (disk side effects), F2/F3 toggle debug overlays.
        static constexpr Key kSafeKeys[] = {
            Key::Tab,   Key::Left,  Key::Right, Key::Up,   Key::Down,
            Key::Enter, Key::Escape, Key::Space, Key::A,   Key::V,
            Key::C,     Key::X,     Key::Z,     Key::Y,
        };
        static constexpr uint32_t kSafeChars[] = {'a', 'b', 'x', '1', '7', ' ', '.'};
        constexpr size_t kSafeKeyCount = sizeof(kSafeKeys) / sizeof(kSafeKeys[0]);
        constexpr size_t kSafeCharCount = sizeof(kSafeChars) / sizeof(kSafeChars[0]);

        const auto deadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
        while (std::chrono::steady_clock::now() < deadline) {
            InputEvent move;
            move.kind = InputEvent::Kind::Mouse;
            move.mouse.type = MouseEventType::Move;
            move.mouse.pos = {static_cast<float>(x_dist(rng)),
                              static_cast<float>(y_dist(rng))};
            app.debug().inject(move);

            if (chance(rng) < 20) {
                InputEvent down;
                down.kind = InputEvent::Kind::Mouse;
                down.mouse.type = MouseEventType::Down;
                down.mouse.button = MouseButton::Left;
                down.mouse.pos = move.mouse.pos;
                app.debug().inject(down);

                InputEvent up = down;
                up.mouse.type = MouseEventType::Up;
                app.debug().inject(up);
            }
            if (chance(rng) < 30) {
                const Key k = kSafeKeys[chance(rng) % static_cast<int>(kSafeKeyCount)];
                InputEvent kd;
                kd.kind = InputEvent::Kind::Key;
                kd.key.key = k;
                kd.key.down = true;
                app.debug().inject(kd);

                InputEvent ku = kd;
                ku.key.down = false;
                app.debug().inject(ku);
            }
            if (chance(rng) < 40) {
                InputEvent ch;
                ch.kind = InputEvent::Kind::Char;
                ch.codepoint = kSafeChars[chance(rng) % static_cast<int>(kSafeCharCount)];
                app.debug().inject(ch);
            }
            std::this_thread::sleep_for(1ms);
        }
        flood_done.store(true);
        app.stop();
    });

    const int rc = app.run();
    driver.join();

    ASSERT_TRUE(flood_done.load()) << "flood thread did not finish";
    EXPECT_EQ(rc, 0) << "run() did not return cleanly after stop()";

    // The pipeline kept producing frames throughout the flood. The margin is
    // deliberately small: exact counts vary with machine speed and ASan
    // overhead, but even a slow machine publishes far more than a handful of
    // frames per second under continuous injected input.
    const uint64_t pub = app.debug().stats().frames_published.load();
    const uint64_t ren = app.debug().stats().frames_rendered.load();
    EXPECT_GE(pub - base_published.load(), 5u);
    EXPECT_GE(ren - base_rendered.load(), 5u);
}

TEST(SoakTest, WidgetChurnStaysHealthy) {
    if (!soak_enabled()) {
        GTEST_SKIP() << "set MGUI_SOAK=1 to run the soak tests";
    }
    const int seconds = soak_seconds();
    // K scales with the duration budget: 200 iterations at the 30s default.
    const int iterations = std::max(10, seconds * 200 / 30);

    Application app(soak_app_config());
    if (!app.init()) {
        GTEST_SKIP() << "window/OpenGL initialization failed on this machine";
    }

    // Runtime-generated image asset (the repo carries no binary files).
    const std::string asset = "soak_churn_asset.png";
    {
        std::vector<uint8_t> rgba(64 * 64 * 4);
        for (int y = 0; y < 64; ++y) {
            for (int x = 0; x < 64; ++x) {
                uint8_t* p = &rgba[static_cast<size_t>(y * 64 + x) * 4];
                p[0] = static_cast<uint8_t>(x * 4);
                p[1] = static_cast<uint8_t>(y * 4);
                p[2] = 160;
                p[3] = 255;
            }
        }
        ASSERT_TRUE(debug::write_png_rgba(asset, 64, 64, rgba))
            << "could not write the generated PNG asset";
    }
    const uint32_t texture = app.load_image(asset);
    ASSERT_NE(texture, 0u) << "load_image failed on the generated PNG";

    std::atomic<int> churn_done{0};
    std::atomic<uint64_t> base_published{0};
    std::atomic<uint64_t> base_rendered{0};
    widgets::Panel* hidden_batch = nullptr; // touched on the UI thread only

    // The hook runs on the UI thread right before a frame rebuild
    // (Application::ui_loop), the only safe place to mutate the widget tree
    // while run() is active. Each invocation performs one churn step and
    // re-invalidates so the chain keeps going until K steps are done.
    app.on_frame = [&] {
        const int step = churn_done.load();
        if (step >= iterations) return;
        if (step == 0) {
            base_published.store(app.debug().stats().frames_published.load());
            base_rendered.store(app.debug().stats().frames_rendered.load());
        }

        // The previous batch stops being drawn so per-frame cost stays flat
        // while the tree grows (there is no remove API on Widget).
        if (hidden_batch != nullptr) hidden_batch->visible = false;

        // "List-like" batch: a panel with 50 label rows ...
        widgets::Panel* batch = app.root().add_child<widgets::Panel>("churn");
        batch->set_bounds(0, 0, 240, 300);
        for (int row = 0; row < 50; ++row) {
            auto* label = batch->add_child<widgets::Label>(
                "row " + std::to_string(step) + "-" + std::to_string(row));
            label->set_bounds(4, 4 + row * 12, 200, 12);
        }
        // ... plus one image view bound to the runtime-generated texture.
        auto* image = batch->add_child<widgets::ImageView>();
        image->set_bounds(260, 0, 200, 200);
        image->set_texture(texture, 64, 64);

        hidden_batch = batch;
        churn_done.store(step + 1);
        app.invalidate();
    };

    std::thread driver([&] {
        // Wait for the churn to finish; the deadline is a hang guard only --
        // 200 iterations take well under a second on a normal machine.
        const auto deadline = std::chrono::steady_clock::now()
                              + std::chrono::seconds(seconds) + 120s;
        while (churn_done.load() < iterations
               && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(10ms);
        }
        app.stop();
    });

    const int rc = app.run();
    driver.join();
    app.on_frame = nullptr;
    std::remove(asset.c_str());

    EXPECT_EQ(rc, 0) << "run() did not return cleanly after stop()";
    EXPECT_EQ(churn_done.load(), iterations)
        << "churn did not finish within the deadline";
    // Frames kept being published/rendered while the tree grew.
    EXPECT_GE(app.debug().stats().frames_published.load() - base_published.load(), 5u);
    EXPECT_GE(app.debug().stats().frames_rendered.load() - base_rendered.load(), 5u);
}