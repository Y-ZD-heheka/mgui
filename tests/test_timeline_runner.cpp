// Timeline runner (examples/timeline.cpp) behavior tests:
//   - input=text|... injects Kind::Char sequences (the WM_CHAR text path)
//     that actually reach a focused TextBox,
//   - input=key|K|mods carries KeyMods (Ctrl+A select-all is observable),
//   - a stalled UI loop fails the run within cfg.wait_timeout with a
//     diagnostic instead of hanging forever,
//   - malformed input= lines are parse errors (rc 2).
//
// The runner implementation lives in examples/timeline.cpp and is compiled
// into mgui_demo (not into the mgui library), and the tests/ CMake glob only
// picks up this file, so the implementation is included directly here.
// A window flashes briefly per test (same pattern as test_integration.cpp).
#include "../examples/timeline.cpp"

#include "mgui/widgets/components.hpp"

#include <gtest/gtest.h>

#include <windows.h>
#include <io.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>

using namespace mgui;

namespace {

std::string temp_script(const std::string& tag, const std::string& body) {
    const std::filesystem::path p = std::filesystem::temp_directory_path() /
                                    ("mgui_timeline_test_" + tag + ".tl");
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f << body;
    f.close();
    return p.string();
}

std::string read_file(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

struct RunResult {
    int rc = -1;
    double seconds = -1.0;
};

// Drives run_timeline() on a driver thread while app.run() owns the UI loop
// on the calling thread (the same split examples/demo.cpp uses). fixed_dt is
// forced to 1/120 s so t= steps are tick-exact. The caller must not read the
// widget tree until this returns (the UI loop has exited by then).
RunResult run_with_app(Application& app, const std::string& tag,
                       const std::string& body,
                       demo_timeline::TimelineConfig cfg = {}) {
    const std::string path = temp_script(tag, body);
    cfg.fixed_dt = 1.0f / 120.0f;
    RunResult res;
    std::thread driver([&] {
        const auto t0 = std::chrono::steady_clock::now();
        res.rc = demo_timeline::run_timeline(app, path, cfg);
        res.seconds =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - t0)
                .count();
        app.stop();
    });
    app.run();
    driver.join();
    std::error_code ec;
    std::filesystem::remove(path, ec);
    return res;
}

} // namespace

// input=text must deliver every codepoint to the focused TextBox.
TEST(TimelineRunnerTest, TextStepInjectsCharEvents) {
    AppConfig cfg;
    cfg.title = L"MGUI timeline test — text step";
    cfg.width = 480;
    cfg.height = 320;
    cfg.vsync = false;
    Application app(cfg);
    if (!app.init()) {
        GTEST_SKIP() << "window/OpenGL initialization failed on this machine";
    }
    auto* box = app.root().add_child<widgets::TextBox>("name");
    box->focusable = true;
    box->set_bounds(40, 40, 200, 30);

    const RunResult r = run_with_app(
        app, "text",
        "input=click|140,55\n"
        "t=0.2\n"
        "input=text|Hello\n"
        "t=0.3\n");
    EXPECT_EQ(r.rc, 0);
    EXPECT_EQ(box->text(), "Hello");
}

// input=key|K|mods must carry KeyMods: Ctrl+A selects all, so the next
// text= step replaces the whole content (without mods it would append).
TEST(TimelineRunnerTest, KeyStepCarriesModifiers) {
    AppConfig cfg;
    cfg.title = L"MGUI timeline test — key mods";
    cfg.width = 480;
    cfg.height = 320;
    cfg.vsync = false;
    Application app(cfg);
    if (!app.init()) {
        GTEST_SKIP() << "window/OpenGL initialization failed on this machine";
    }
    auto* box = app.root().add_child<widgets::TextBox>("name");
    box->focusable = true;
    box->set_bounds(40, 40, 200, 30);

    const RunResult r = run_with_app(
        app, "mods",
        "input=click|140,55\n"
        "t=0.2\n"
        "input=text|Hello World\n"
        "t=0.2\n"
        "input=key|a|ctrl\n"
        "t=0.2\n"
        "input=text|Bye\n"
        "t=0.3\n");
    EXPECT_EQ(r.rc, 0);
    // Ctrl+A selected everything; "Bye" replaced the selection. A missing
    // mods field would leave "Hello WorldBye".
    EXPECT_EQ(box->text(), "Bye");
}

// A UI loop that exits mid-timeline (here: a button whose callback calls
// app.stop()) must make the runner fail within cfg.wait_timeout with a
// timeout diagnostic — not hang forever.
TEST(TimelineRunnerTest, WaitTicksTimesOutOnStalledUI) {
    AppConfig cfg;
    cfg.title = L"MGUI timeline test — stall timeout";
    cfg.width = 480;
    cfg.height = 320;
    cfg.vsync = false;
    Application app(cfg);
    if (!app.init()) {
        GTEST_SKIP() << "window/OpenGL initialization failed on this machine";
    }
    auto* btn = app.root().add_child<widgets::Button>("stop", [&] { app.stop(); });
    btn->set_bounds(40, 40, 160, 40);

    // Redirect stderr into a file so the timeout diagnostic can be asserted.
    const std::string err_log =
        (std::filesystem::temp_directory_path() / "mgui_timeline_stall_err.log")
            .string();
    std::fflush(stderr);
    const int saved_fd = _dup(_fileno(stderr));
    ASSERT_GE(saved_fd, 0);
    FILE* reopened = nullptr;
    ASSERT_EQ(freopen_s(&reopened, err_log.c_str(), "w", stderr), 0);

    demo_timeline::TimelineConfig tl_cfg;
    tl_cfg.wait_timeout = std::chrono::seconds(2);
    tl_cfg.fail_dir =
        (std::filesystem::temp_directory_path() / "mgui_timeline_stall_fail")
            .string();

    // The click's own frame publishes once (the first sync=blink consumes
    // it); the UI loop then exits, so the second sync=blink waits for ticks
    // and publications that never come.
    const RunResult r = run_with_app(
        app, "stall",
        "input=click|120,60\n" // hits the button -> app.stop() -> UI loop exits
        "sync=blink\n"         // consumes the click's final frame publication
        "sync=blink\n",        // waits for ticks that never come
        tl_cfg);

    std::fflush(stderr);
    _dup2(saved_fd, _fileno(stderr));
    _close(saved_fd);

    EXPECT_EQ(r.rc, 2);
    // Well under the 60 s default: the 2 s configured timeout must fire.
    EXPECT_LT(r.seconds, 20.0) << "runner did not honour wait_timeout";
    const std::string err = read_file(err_log);
    EXPECT_NE(err.find("tick wait timed out"), std::string::npos)
        << "missing stall diagnostic; stderr was:\n" << err;
    std::error_code ec;
    std::filesystem::remove(err_log, ec);
}

// Malformed input= lines are parse errors (rc 2), never silent passes.
TEST(TimelineRunnerTest, MalformedInputStepsAreParseErrors) {
    struct Case {
        const char* tag;
        std::string body;
    };
    const Case cases[] = {
        {"badkind", "input=bogus|1\n"},
        {"emptytext", "input=text|\n"},
        {"badmod", "input=key|a|bogus\n"},
        {"toomanykeyfields", "input=key|a|ctrl|shift|alt\n"},
    };
    for (const Case& c : cases) {
        AppConfig cfg;
        cfg.title = L"MGUI timeline test — parse error";
        cfg.width = 480;
        cfg.height = 320;
        cfg.vsync = false;
        Application app(cfg);
        if (!app.init()) {
            GTEST_SKIP() << "window/OpenGL initialization failed on this machine";
        }
        const RunResult r = run_with_app(app, c.tag, c.body);
        EXPECT_EQ(r.rc, 2) << "case " << c.tag << ": expected parse error rc 2";
    }
}