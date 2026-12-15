// WM_MOUSEWHEEL coordinate-space regression: the wheel message's lParam
// carries SCREEN coordinates (MSDN: "relative to the upper-left corner of
// the screen"), unlike the other mouse messages whose lParam is client
// space. The window layer must convert screen -> client; without the
// conversion every wheel hit test is offset by the client origin, so the
// wheel lands on the wrong widget (observed in the field: wheel over the
// list hit the status bar, wheel over empty page hit the list).
#include "mgui/platform/window.hpp"

#include <gtest/gtest.h>

using namespace mgui;
using namespace mgui::platform;

TEST(WindowWheelCoordTest, WheelScreenLParamBecomesClientPos) {
    Window::enable_dpi_awareness();
    Window window;
    WindowConfig cfg;
    cfg.title = L"MGUI wheel coord test";
    cfg.width = 320;
    cfg.height = 240;
    ASSERT_TRUE(window.create(cfg));
    const HWND hwnd = window.handle();
    // Park at a non-zero origin so screen and client coordinates differ.
    ASSERT_TRUE(::SetWindowPos(hwnd, nullptr, 300, 200, 0, 0,
                               SWP_NOSIZE | SWP_NOZORDER | SWP_SHOWWINDOW));
    window.pump_messages();

    Vec2 got{-1.0f, -1.0f};
    window.on_mouse = [&](const MouseEvent& ev) {
        if (ev.type == MouseEventType::Scroll) got = ev.pos;
    };

    POINT want{120, 90}; // the client point we want the wheel at
    ASSERT_TRUE(::ClientToScreen(hwnd, &want)); // now in screen coords
    const LPARAM lp = static_cast<LPARAM>(
        static_cast<unsigned short>(want.x) |
        (static_cast<unsigned short>(want.y) << 16));
    ASSERT_TRUE(::PostMessageW(hwnd, WM_MOUSEWHEEL,
                               static_cast<WPARAM>(static_cast<SHORT>(120)),
                               lp));
    window.pump_messages();

    EXPECT_FLOAT_EQ(got.x, 120.0f);
    EXPECT_FLOAT_EQ(got.y, 90.0f);
}