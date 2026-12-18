#include "mgui/platform/window.hpp"

#include <windows.h>
#include <windowsx.h>
#include <imm.h>

// IME API lives in imm32.lib; the mgui target cannot list it in
// CMakeLists (out of scope for this change), so link it from here.
#pragma comment(lib, "imm32")

#include <cstdio>
#include <cstdlib>
#include <string>

namespace mgui::platform {

std::vector<uint32_t> utf16_to_codepoints(std::wstring_view s) {
    std::vector<uint32_t> out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        const uint16_t w = static_cast<uint16_t>(s[i]);
        if (w >= 0xD800 && w <= 0xDBFF && i + 1 < s.size()) {
            const uint16_t lo = static_cast<uint16_t>(s[i + 1]);
            if (lo >= 0xDC00 && lo <= 0xDFFF) {
                out.push_back(0x10000u + ((static_cast<uint32_t>(w) - 0xD800)
                                          << 10) +
                              (lo - 0xDC00));
                ++i;
                continue;
            }
        }
        out.push_back(w);
    }
    return out;
}

namespace {

Key map_virtual_key(UINT vk) {
    switch (vk) {
        case VK_BACK: return Key::Backspace;
        case VK_RETURN: return Key::Enter;
        case VK_TAB: return Key::Tab;
        case VK_ESCAPE: return Key::Escape;
        case VK_SPACE: return Key::Space;
        case VK_LEFT: return Key::Left;
        case VK_RIGHT: return Key::Right;
        case VK_UP: return Key::Up;
        case VK_DOWN: return Key::Down;
        case VK_HOME: return Key::Home;
        case VK_END: return Key::End;
        case VK_PRIOR: return Key::PageUp;
        case VK_NEXT: return Key::PageDown;
        case VK_DELETE: return Key::Delete;
        case VK_INSERT: return Key::Insert;
        case VK_SHIFT: return Key::Shift;
        case VK_CONTROL: return Key::Control;
        case VK_MENU: return Key::Alt;
        case 'A': return Key::A;
        case 'V': return Key::V;
        case 'C': return Key::C;
        case 'X': return Key::X;
        case 'Z': return Key::Z;
        case 'Y': return Key::Y;
        case VK_F1: return Key::F1;
        case VK_F2: return Key::F2;
        case VK_F3: return Key::F3;
        case VK_F5: return Key::F5;
        case VK_F11: return Key::F11;
        case VK_F12: return Key::F12;
        default: return Key::Unknown;
    }
}

MouseButton map_mouse_button(UINT msg) {
    switch (msg) {
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
            return MouseButton::Right;
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP:
            return MouseButton::Middle;
        default:
            return MouseButton::Left;
    }
}

constexpr float kWheelDelta = static_cast<float>(WHEEL_DELTA);

} // namespace

void Window::enable_dpi_awareness() {
    // Per-monitor v2: client coordinates are physical pixels.
    static bool done = false;
    if (done) return;
    done = true;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
}

bool Window::create(const WindowConfig& cfg) {
    HINSTANCE instance = GetModuleHandle(nullptr);
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = wndproc_stub;
    wc.hInstance = instance;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"MGUIWindowClass";
    if (!RegisterClassExW(&wc)) {
        // A second Window in the same process finds the class already
        // registered (same wndproc/class name) -- that is fine; only a real
        // registration failure must abort.
        if (GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            return false;
        }
    }

    DWORD style = WS_OVERLAPPEDWINDOW;
    if (!cfg.resizable) {
        style &= ~WS_THICKFRAME;
    }

    // cfg.width/height are client-area pixels: expand to the outer rect so the
    // content (and screenshots) match the requested resolution exactly.
    RECT outer = {0, 0, cfg.width, cfg.height};
    AdjustWindowRectEx(&outer, style, FALSE, 0);
    const int outer_w = outer.right - outer.left;
    const int outer_h = outer.bottom - outer.top;

    // Center on the primary work area.
    RECT work = {};
    SystemParametersInfo(SPI_GETWORKAREA, 0, &work, 0);
    int x = work.left + ((work.right - work.left) - outer_w) / 2;
    int y = work.top + ((work.bottom - work.top) - outer_h) / 2;

    hwnd_ = CreateWindowExW(
        0, wc.lpszClassName, cfg.title.c_str(), style, x, y, outer_w, outer_h,
        nullptr, nullptr, instance, this);
    if (!hwnd_) {
        return false;
    }

    // Establish the default IME context association. ImmGetContext creates
    // the context on first call; associating it explicitly makes the
    // window's IME state well-defined before any WM_IME_* arrives (and is
    // what tests assert via ImmGetContext != nullptr).
    if (HIMC himc = ImmGetContext(hwnd_)) {
        ImmAssociateContext(hwnd_, himc);
        ImmReleaseContext(hwnd_, himc);
    }
    return true;
}

void Window::destroy() {
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    closed_ = true;
}

void Window::request_close() {
    if (hwnd_) {
        PostMessageW(hwnd_, WM_CLOSE, 0, 0);
    }
}

void Window::show() {
    if (hwnd_) {
        ShowWindow(hwnd_, SW_SHOW);
        UpdateWindow(hwnd_);
    }
}

void Window::set_title(const std::wstring& title) {
    if (hwnd_) {
        SetWindowTextW(hwnd_, title.c_str());
    }
}

Vec2 Window::client_size() const {
    RECT rc = {};
    if (hwnd_) GetClientRect(hwnd_, &rc);
    return {static_cast<float>(rc.right - rc.left),
            static_cast<float>(rc.bottom - rc.top)};
}

void Window::pump_messages() {
    MSG msg = {};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) {
            closed_ = true;
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

LRESULT CALLBACK Window::wndproc_stub(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    Window* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<Window*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        if (self) self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) {
        return self->wndproc(hwnd, msg, wp, lp);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT Window::wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    // Timeline / scripted-run mode: real OS input must never reach the event
    // queue -- only framework-injected events (DebugController) are allowed.
    // Drop mouse and plain keyboard messages here, before any callback runs.
    // WM_SYSKEY* intentionally falls through to DefWindowProc (Alt+F4 must
    // still be able to close a hung window).
    if (block_os_mouse_.load(std::memory_order_relaxed)) {
        switch (msg) {
            case WM_MOUSEMOVE:
            case WM_LBUTTONDOWN:
            case WM_LBUTTONUP:
            case WM_MBUTTONDOWN:
            case WM_MBUTTONUP:
            case WM_RBUTTONDOWN:
            case WM_RBUTTONUP:
            case WM_MOUSEWHEEL:
            case WM_MOUSEHWHEEL:
            case WM_KEYDOWN:
            case WM_KEYUP:
            case WM_CHAR:
                return 0;
            default:
                break;
        }
    }
    switch (msg) {
        case WM_CLOSE:
            closed_ = true;
            if (on_close) on_close();
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;

        case WM_ERASEBKGND:
            return 1; // never GDI-erase; OpenGL owns the pixels

        case WM_PAINT:
            // Nothing to GDI-paint; validate to stop paint storms.
            ValidateRect(hwnd, nullptr);
            return 0;

        case WM_SIZE: {
            if (on_resize) {
                ResizeEvent ev;
                ev.width = LOWORD(lp);
                ev.height = HIWORD(lp);
                on_resize(ev);
            }
            return 0;
        }

        case WM_LBUTTONDOWN:
        case WM_MBUTTONDOWN:
        case WM_RBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_MBUTTONUP:
        case WM_RBUTTONUP: {
            if (on_mouse) {
                MouseEvent ev;
                ev.type = (msg == WM_LBUTTONDOWN || msg == WM_MBUTTONDOWN ||
                           msg == WM_RBUTTONDOWN)
                              ? MouseEventType::Down
                              : MouseEventType::Up;
                ev.button = map_mouse_button(msg);
                ev.pos = {static_cast<float>(GET_X_LPARAM(lp)),
                          static_cast<float>(GET_Y_LPARAM(lp))};
                // Modifier keys held during the click (Ctrl/Shift multi-
                // select); same idiom as the WM_KEY* path below.
                ev.mods = 0;
                if (GetKeyState(VK_CONTROL) & 0x8000) ev.mods |= ModCtrl;
                if (GetKeyState(VK_SHIFT) & 0x8000) ev.mods |= ModShift;
                if (GetKeyState(VK_MENU) & 0x8000) ev.mods |= ModAlt;
                on_mouse(ev);
            }
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (on_mouse) {
                MouseEvent ev;
                ev.type = MouseEventType::Move;
                ev.pos = {static_cast<float>(GET_X_LPARAM(lp)),
                          static_cast<float>(GET_Y_LPARAM(lp))};
                ev.mods = 0;
                if (GetKeyState(VK_CONTROL) & 0x8000) ev.mods |= ModCtrl;
                if (GetKeyState(VK_SHIFT) & 0x8000) ev.mods |= ModShift;
                if (GetKeyState(VK_MENU) & 0x8000) ev.mods |= ModAlt;
                on_mouse(ev);
            }
            return 0;
        }

        case WM_MOUSEWHEEL: {
            if (on_mouse) {
                MouseEvent ev;
                ev.type = MouseEventType::Scroll;
                ev.scroll_delta =
                    static_cast<float>(GET_WHEEL_DELTA_WPARAM(wp)) / kWheelDelta;
                // WM_MOUSEWHEEL's lParam carries SCREEN coordinates (unlike
                // the other mouse messages, whose lParam is client-space);
                // MSDN: "relative to the upper-left corner of the screen".
                // Using them as client coords shifts every wheel hit test by
                // the client origin — wheels land on the wrong widget.
                POINT pt{static_cast<LONG>(GET_X_LPARAM(lp)),
                         static_cast<LONG>(GET_Y_LPARAM(lp))};
                ScreenToClient(hwnd, &pt);
                ev.pos = {static_cast<float>(pt.x), static_cast<float>(pt.y)};
                // Modifier keys held during the wheel scroll (Shift+wheel
                // horizontal scrolling); same idiom as the Down/Move paths.
                ev.mods = 0;
                if (GetKeyState(VK_CONTROL) & 0x8000) ev.mods |= ModCtrl;
                if (GetKeyState(VK_SHIFT) & 0x8000) ev.mods |= ModShift;
                if (GetKeyState(VK_MENU) & 0x8000) ev.mods |= ModAlt;
                // Diagnostic tap (MGUI_DISPATCHLOG): ground truth for the
                // coordinate space — OS cursor, window rect, client origin —
                // next to the client coords this message carried.
                static const bool log_on =
                    std::getenv("MGUI_DISPATCHLOG") != nullptr;
                if (log_on) {
                    POINT cp{0, 0};
                    GetCursorPos(&cp);
                    RECT wr{0, 0, 0, 0};
                    GetWindowRect(hwnd, &wr);
                    POINT org{0, 0};
                    ClientToScreen(hwnd, &org);
                    const char* temp = std::getenv("TEMP");
                    if (!temp) temp = "C:/Users/15796/AppData/Local/Temp";
                    const std::string path =
                        std::string(temp) + "/mgui_dispatchlog.txt";
                    if (std::FILE* f = std::fopen(path.c_str(), "a")) {
                        std::fprintf(
                            f,
                            "WM_MOUSEWHEEL cursor=%ld,%ld win=%ld,%ld,%ld,%ld "
                            "client_origin=%ld,%ld raw_screen=%d,%d "
                            "client=%ld,%ld\n",
                            cp.x, cp.y, wr.left, wr.top, wr.right, wr.bottom,
                            org.x, org.y, GET_X_LPARAM(lp), GET_Y_LPARAM(lp),
                            pt.x, pt.y);
                        std::fflush(f);
                        std::fclose(f);
                    }
                }
                on_mouse(ev);
            }
            return 0;
        }

        case WM_KEYDOWN:
        case WM_KEYUP:
        case WM_SYSKEYDOWN:
        case WM_SYSKEYUP: {
            if (on_key) {
                KeyEvent ev;
                ev.key = map_virtual_key(static_cast<UINT>(wp));
                ev.down = (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN);
                ev.repeat = (lp & (1LL << 30)) != 0;
                ev.mods = 0;
                if (GetKeyState(VK_CONTROL) & 0x8000) ev.mods |= ModCtrl;
                if (GetKeyState(VK_SHIFT) & 0x8000) ev.mods |= ModShift;
                if (GetKeyState(VK_MENU) & 0x8000) ev.mods |= ModAlt;
                on_key(ev);
            }
            return 0;
        }

        case WM_CHAR: {
            if (on_char) {
                on_char(static_cast<uint32_t>(wp));
            }
            return 0;
        }

        case WM_IME_SETCONTEXT:
        case WM_IME_STARTCOMPOSITION:
        case WM_IME_ENDCOMPOSITION:
        case WM_IME_COMPOSITION: {
            // Committed composition text arrives as GCS_RESULTSTR on
            // WM_IME_COMPOSITION; convert it to char events so controls
            // receive CJK input through the same on_char path as WM_CHAR.
            // Still forward to DefWindowProc so the IME manager keeps its
            // caret/candidate-window bookkeeping. Scripted-run mode drops
            // the text (consistent with WM_CHAR being dropped above).
            if (msg == WM_IME_COMPOSITION && (lp & GCS_RESULTSTR) &&
                !block_os_mouse_.load(std::memory_order_relaxed)) {
                HIMC himc = ImmGetContext(hwnd);
                if (himc) {
                    const LONG len = ImmGetCompositionStringW(
                        himc, GCS_RESULTSTR, nullptr, 0);
                    if (len > 0) {
                        std::wstring text(
                            static_cast<size_t>(len) / sizeof(wchar_t),
                            L'\0');
                        const LONG got = ImmGetCompositionStringW(
                            himc, GCS_RESULTSTR, text.data(), len);
                        if (got > 0) {
                            text.resize(static_cast<size_t>(got) /
                                        sizeof(wchar_t));
                            if (on_char) {
                                for (uint32_t cp :
                                     utf16_to_codepoints(text)) {
                                    on_char(cp);
                                }
                            }
                        }
                    }
                    ImmReleaseContext(hwnd, himc);
                }
            }
            return DefWindowProcW(hwnd, msg, wp, lp);
        }

        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace mgui::platform