// IME wiring for the Win32 window:
//  (1) the default IME context is associated at window creation
//      (ImmGetContext(hwnd) != nullptr);
//  (2) WM_IME_SETCONTEXT / WM_IME_STARTCOMPOSITION / WM_IME_COMPOSITION /
//      WM_IME_ENDCOMPOSITION delivered to the window neither crash nor
//      produce spurious events;
//  (3) committed composition text (GCS_RESULTSTR) is converted to char
//      events -- seeded here by writing an HIMC composition string
//      directly, plus a direct unit test of the UTF-16 -> codepoint
//      conversion helper.
//
// Honest limitation: a real interactive IME session (candidate window,
// keystroke-driven composition) cannot be driven in headless CI, so the
// full OS-side composition flow is not covered here; everything the
// window layer owns (association, message handling, text conversion) is.
#include "mgui/platform/window.hpp"

#include <windows.h>
#include <imm.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

using namespace mgui::platform;

namespace {

void make_window(Window& window, const wchar_t* title) {
    Window::enable_dpi_awareness();
    WindowConfig cfg;
    cfg.title = title;
    cfg.width = 320;
    cfg.height = 240;
    ASSERT_TRUE(window.create(cfg));
}

} // namespace

TEST(ImeTest, ContextAssociatedAfterCreate) {
    Window window;
    make_window(window, L"MGUI ime assoc test");
    const HWND hwnd = window.handle();
    ASSERT_NE(hwnd, nullptr);

    // The creation path associates the default IME context; ImmGetContext
    // must therefore hand back a live HIMC.
    HIMC himc = ::ImmGetContext(hwnd);
    ASSERT_NE(himc, nullptr);
    ::ImmReleaseContext(hwnd, himc);
}

TEST(ImeTest, ImeMessagesDoNotCrashOrEmit) {
    Window window;
    make_window(window, L"MGUI ime msg test");
    const HWND hwnd = window.handle();
    ASSERT_NE(hwnd, nullptr);

    int char_events = 0;
    window.on_char = [&](uint32_t) { ++char_events; };

    // Drive the IME message sequence the OS would send around a
    // composition. None of them carry committed text here, so no char
    // events may be produced and nothing may crash.
    ::SendMessageW(hwnd, WM_IME_SETCONTEXT, 1, 0);
    ::SendMessageW(hwnd, WM_IME_STARTCOMPOSITION, 0, 0);
    ::SendMessageW(hwnd, WM_IME_COMPOSITION, 0, 0); // no GCS flags
    ::SendMessageW(hwnd, WM_IME_COMPOSITION, 0,
                   static_cast<LPARAM>(GCS_COMPSTR)); // comp, not result
    ::SendMessageW(hwnd, WM_IME_ENDCOMPOSITION, 0, 0);
    window.pump_messages();

    EXPECT_EQ(char_events, 0);
}

TEST(ImeTest, CompositionResultBecomesCharEvents) {
    Window window;
    make_window(window, L"MGUI ime result test");
    const HWND hwnd = window.handle();
    ASSERT_NE(hwnd, nullptr);

    std::vector<uint32_t> got;
    window.on_char = [&](uint32_t cp) { got.push_back(cp); };

    HIMC himc = ::ImmGetContext(hwnd);
    ASSERT_NE(himc, nullptr);

    // Seed the composition/read string with CJK text, as a real IME would
    // on commit. ImmSetCompositionStringW support varies by IME driver;
    // if seeding fails the OS-side flow is simply not exercisable here
    // (see the header comment), and the test skips rather than fakes.
    const std::wstring text = L"\u4E2D\u6587"; // 中文
    const DWORD byte_len =
        static_cast<DWORD>(text.size() * sizeof(wchar_t));
    wchar_t* buf = const_cast<wchar_t*>(text.c_str()); // API takes LPVOID
    const BOOL seeded =
        ::ImmSetCompositionStringW(himc, GCS_COMPREADSTR, buf, byte_len,
                                   buf, byte_len) ||
        ::ImmSetCompositionStringW(himc, GCS_COMPSTR | GCS_RESULTSTR, buf,
                                   byte_len, buf, byte_len);
    if (!seeded) {
        ::ImmReleaseContext(hwnd, himc);
        GTEST_SKIP() << "ImmSetCompositionStringW unsupported in this "
                        "environment; real IME composition cannot be "
                        "driven headlessly";
    }

    ::SendMessageW(hwnd, WM_IME_COMPOSITION, 0,
                   static_cast<LPARAM>(GCS_RESULTSTR));
    window.pump_messages();
    ::ImmReleaseContext(hwnd, himc);

    const std::vector<uint32_t> want = {0x4E2D, 0x6587};
    EXPECT_EQ(got, want);
}

TEST(Utf16ToCodepointsTest, ConvertsBmpAndSurrogatePairs) {
    // Empty string.
    EXPECT_TRUE(utf16_to_codepoints(L"").empty());

    // ASCII passes through unchanged.
    EXPECT_EQ(utf16_to_codepoints(L"abc"),
              (std::vector<uint32_t>{'a', 'b', 'c'}));

    // BMP CJK / kana.
    EXPECT_EQ(utf16_to_codepoints(L"\u4E2D\u6587\u3042"),
              (std::vector<uint32_t>{0x4E2D, 0x6587, 0x3042}));

    // Valid surrogate pair -> single codepoint above U+FFFF.
    const std::wstring pair = std::wstring() + static_cast<wchar_t>(0xD83D) +
                              static_cast<wchar_t>(0xDE00); // U+1F600
    EXPECT_EQ(utf16_to_codepoints(pair),
              (std::vector<uint32_t>{0x1F600}));

    // Lone surrogates pass through (no crash, no invention).
    const std::wstring lone_hi = std::wstring() + static_cast<wchar_t>(0xD83D);
    EXPECT_EQ(utf16_to_codepoints(lone_hi),
              (std::vector<uint32_t>{0xD83D}));
    const std::wstring lone_lo =
        std::wstring() + static_cast<wchar_t>(0xD83D) +
        static_cast<wchar_t>(0x0041); // high followed by non-low
    EXPECT_EQ(utf16_to_codepoints(lone_lo),
              (std::vector<uint32_t>{0xD83D, 'A'}));
}