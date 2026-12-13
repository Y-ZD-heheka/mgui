// Window OS-input blocking (timeline / scripted-run mode): when
// set_block_os_mouse(true), real WM_MOUSE*/WM_KEYDOWN/WM_KEYUP/WM_CHAR
// messages must never reach on_mouse/on_key/on_char -- only framework-
// injected events (DebugController) may drive the app. Resize/close and
// WM_SYSKEY* (Alt+F4 escape hatch) stay alive.
#include "mgui/platform/window.hpp"

#include <gtest/gtest.h>

#include <atomic>

using namespace mgui;
using namespace mgui::platform;

namespace {

struct Counters {
    std::atomic<int> mouse{0};
    std::atomic<int> key{0};
    std::atomic<int> chr{0};
    std::atomic<int> resize{0};
};

void wire(Window& w, Counters& c) {
    w.on_mouse = [&c](const MouseEvent&) { c.mouse.fetch_add(1); };
    w.on_key = [&c](const KeyEvent&) { c.key.fetch_add(1); };
    w.on_char = [&c](uint32_t) { c.chr.fetch_add(1); };
    w.on_resize = [&c](const ResizeEvent&) { c.resize.fetch_add(1); };
}

constexpr LPARAM kPoint(int x, int y) {
    return static_cast<LPARAM>(static_cast<unsigned short>(x) |
                               (static_cast<unsigned short>(y) << 16));
}

} // namespace

TEST(WindowInputBlockTest, RealMouseAndKeyMessagesAreDroppedWhenBlocked) {
    Window::enable_dpi_awareness();
    Window window;
    WindowConfig cfg;
    cfg.title = L"MGUI input-block test";
    cfg.width = 320;
    cfg.height = 240;
    cfg.resizable = false;
    ASSERT_TRUE(window.create(cfg)) << "window creation failed";

    Counters c;
    wire(window, c);
    window.set_block_os_mouse(true);
    ASSERT_TRUE(window.block_os_mouse());

    const HWND hwnd = window.handle();
    ASSERT_TRUE(::PostMessageW(hwnd, WM_MOUSEMOVE, 0, kPoint(10, 10)));
    ASSERT_TRUE(::PostMessageW(hwnd, WM_LBUTTONDOWN, 0, kPoint(10, 10)));
    ASSERT_TRUE(::PostMessageW(hwnd, WM_LBUTTONUP, 0, kPoint(10, 10)));
    ASSERT_TRUE(::PostMessageW(hwnd, WM_MOUSEWHEEL,
                               static_cast<WPARAM>(static_cast<SHORT>(120)),
                               kPoint(10, 10)));
    ASSERT_TRUE(::PostMessageW(hwnd, WM_KEYDOWN, static_cast<WPARAM>('A'), 0));
    ASSERT_TRUE(::PostMessageW(hwnd, WM_CHAR, static_cast<WPARAM>('a'), 0));
    window.pump_messages();

    EXPECT_EQ(c.mouse.load(), 0) << "blocked WM_MOUSE*/WM_*BUTTON* leaked";
    EXPECT_EQ(c.key.load(), 0) << "blocked WM_KEYDOWN leaked";
    EXPECT_EQ(c.chr.load(), 0) << "blocked WM_CHAR leaked";

    // Unblocking restores delivery: the same messages now reach callbacks.
    window.set_block_os_mouse(false);
    ASSERT_TRUE(::PostMessageW(hwnd, WM_MOUSEMOVE, 0, kPoint(11, 11)));
    ASSERT_TRUE(::PostMessageW(hwnd, WM_KEYDOWN, static_cast<WPARAM>('B'), 0));
    window.pump_messages();

    EXPECT_EQ(c.mouse.load(), 1);
    EXPECT_EQ(c.key.load(), 1);
}

TEST(WindowInputBlockTest, ResizeStillWorksWhenBlocked) {
    Window::enable_dpi_awareness();
    Window window;
    WindowConfig cfg;
    cfg.title = L"MGUI input-block test 2";
    cfg.width = 320;
    cfg.height = 240;
    ASSERT_TRUE(window.create(cfg));

    Counters c;
    wire(window, c);
    window.set_block_os_mouse(true);

    // WM_SIZE must survive blocking (relayout depends on it): resize for
    // real via MoveWindow and let the pump deliver the generated WM_SIZE.
    const HWND hwnd = window.handle();
    RECT outer = {};
    ::GetWindowRect(hwnd, &outer);
    ASSERT_TRUE(::MoveWindow(hwnd, outer.left, outer.top,
                             outer.right - outer.left + 320,
                             outer.bottom - outer.top + 240, TRUE));
    window.pump_messages();
    EXPECT_GE(c.resize.load(), 1);
    EXPECT_EQ(c.mouse.load(), 0);
    EXPECT_GE(window.client_size().x, 640.0f);
    EXPECT_GE(window.client_size().y, 480.0f);
}