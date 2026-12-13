// End-to-end integration test: real window + GL + render thread + lazy
// rendering + injected input + screenshot/recording capture + clean shutdown.
// A window flashes briefly on screen while this runs.
#include "mgui/app/application.hpp"
#include "mgui/widgets/controls.hpp"

#include <gtest/gtest.h>

#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <thread>
#include <vector>

using namespace mgui;
using namespace std::chrono_literals;

namespace {

std::vector<uint8_t> read_file(const std::string& path) {
    FILE* f = nullptr;
    fopen_s(&f, path.c_str(), "rb");
    if (!f) return {};
    std::vector<uint8_t> data;
    uint8_t buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        data.insert(data.end(), buf, buf + n);
    }
    fclose(f);
    return data;
}

} // namespace

TEST(IntegrationTest, RenderInjectCaptureStop) {
    AppConfig cfg;
    cfg.title = L"MGUI integration test";
    cfg.width = 480;
    cfg.height = 320;
    cfg.vsync = false;

    Application app(cfg);
    if (!app.init()) {
        GTEST_SKIP() << "window/OpenGL initialization failed on this machine";
    }

    std::atomic<int> clicks{0};
    auto* button = app.root().add_child<widgets::Button>("click", [&clicks] {
        clicks.fetch_add(1);
    });
    button->set_bounds(100, 100, 120, 40);
    button->set_id("target");

    const std::string shot_path = "integration_screenshot.png";
    const std::string rec_dir = "integration_recordings";

    std::remove(shot_path.c_str());
    std::filesystem::remove_all(rec_dir);

    std::thread driver([&] {
        // Let the first frame build (root bounds sync with the window).
        std::this_thread::sleep_for(300ms);

        // Injected click at the button center -- goes through the same
        // lock-free queue as real input.
        InputEvent down;
        down.kind = InputEvent::Kind::Mouse;
        down.mouse.type = MouseEventType::Down;
        down.mouse.button = MouseButton::Left;
        down.mouse.pos = {160, 120};
        app.debug().inject(down);

        InputEvent up = down;
        up.mouse.type = MouseEventType::Up;
        app.debug().inject(up);

        app.debug().request_screenshot(shot_path);
        app.invalidate();
        std::this_thread::sleep_for(300ms);

        // Recording: keep the UI busy so frames render.
        app.debug().start_recording(rec_dir, 20);
        for (int i = 0; i < 12; ++i) {
            app.invalidate();
            std::this_thread::sleep_for(25ms);
        }
        std::this_thread::sleep_for(200ms);
        app.debug().stop_recording();

        app.stop();
    });

    app.run();
    driver.join();

    // The injected click reached the widget.
    EXPECT_EQ(clicks.load(), 1);

    // Screenshot was captured and is a structurally sane PNG.
    std::vector<uint8_t> png = read_file(shot_path);
    ASSERT_FALSE(png.empty()) << "screenshot file missing";
    const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    ASSERT_GE(png.size(), 8u);
    EXPECT_EQ(memcmp(png.data(), sig, 8), 0) << "not a PNG";
    EXPECT_GT(png.size(), 1000u) << "screenshot suspiciously small";
    std::remove(shot_path.c_str());

    // Recording produced frame files.
    int frame_count = 0;
    if (std::filesystem::exists(rec_dir)) {
        for (const auto& entry : std::filesystem::directory_iterator(rec_dir)) {
            if (entry.path().extension() == ".png") frame_count++;
        }
    }
    EXPECT_GE(frame_count, 1) << "no recorded frames";
    std::filesystem::remove_all(rec_dir);

    // Stats show the pipeline ran.
    EXPECT_GE(app.debug().stats().frames_rendered.load(), 5u);
}

TEST(IntegrationTest, LazyRenderingIdleStaysIdle) {
    // With no input and no animation, the UI should publish at most a handful
    // of frames even though run() loops for a while.
    AppConfig cfg;
    cfg.width = 320;
    cfg.height = 240;
    cfg.vsync = false;

    Application app(cfg);
    if (!app.init()) {
        GTEST_SKIP() << "window/OpenGL initialization failed on this machine";
    }

    std::thread driver([&] {
        std::this_thread::sleep_for(700ms);
        app.stop();
    });

    auto t0 = std::chrono::steady_clock::now();
    app.run();
    driver.join();
    auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    ASSERT_GT(elapsed, 0.5); // ran for a meaningful stretch

    // Initial frame + resize settle frames only; no input, no animation.
    EXPECT_LT(app.debug().stats().frames_published.load(), 20u);
}