// Win32 window with event callbacks. All callbacks fire on the thread that
// calls pump_messages() (the UI thread in MGUI applications).
#pragma once

#include <mgui/core/event.hpp>

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace mgui::platform {

// Converts a UTF-16 string (e.g. IME composition result text, which the
// Win32 IME delivers as UTF-16) into its Unicode codepoint sequence.
// Surrogate pairs are combined; lone surrogates pass through as-is.
// Exposed for direct unit testing of the composition -> char-event path.
std::vector<uint32_t> utf16_to_codepoints(std::wstring_view s);

struct WindowConfig {
    std::wstring title = L"MGUI";
    // Client-area size in physical pixels (the outer window is expanded by
    // the frame via AdjustWindowRectEx).
    int width = 1280;
    int height = 720;
    bool resizable = true;
};

class Window {
public:
    Window() = default;
    ~Window() { destroy(); }

    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    // Call once per process before create().
    static void enable_dpi_awareness();

    bool create(const WindowConfig& cfg);
    void destroy();

    // Processes all pending Win32 messages, dispatching callbacks.
    void pump_messages();

    void request_close();
    bool is_closed() const { return closed_; }
    HWND handle() const { return hwnd_; }

    Vec2 client_size() const;
    void set_title(const std::wstring& title);
    void show();

    // Timeline / scripted-run mode: when set, real OS input messages are
    // dropped in the wndproc and never reach the callbacks -- only
    // framework-injected events (DebugController::inject, which bypasses
    // the window entirely) may drive the app. Dropped: WM_MOUSEMOVE,
    // WM_L/M/RBUTTONDOWN/UP, WM_MOUSEWHEEL/HWHEEL and WM_KEYDOWN/KEYUP/
    // WM_CHAR (a stray real Esc/Tab during a scripted run would otherwise
    // perturb the UI). WM_SYSKEY* is left to DefWindowProc so Alt+F4 can
    // still close a hung window; close/resize/paint are unaffected. IME
    // composition text (WM_IME_COMPOSITION results) is likewise not
    // delivered to on_char while blocking.
    // Thread-safe; off by default.
    void set_block_os_mouse(bool v) {
        block_os_mouse_.store(v, std::memory_order_relaxed);
    }
    bool block_os_mouse() const {
        return block_os_mouse_.load(std::memory_order_relaxed);
    }

    // Event sinks (UI thread only).
    std::function<void()> on_close;
    std::function<void(const MouseEvent&)> on_mouse;
    std::function<void(const KeyEvent&)> on_key;
    std::function<void(uint32_t codepoint)> on_char;
    std::function<void(const ResizeEvent&)> on_resize;

private:
    static LRESULT CALLBACK wndproc_stub(HWND, UINT, WPARAM, LPARAM);
    LRESULT wndproc(HWND, UINT, WPARAM, LPARAM);

    HWND hwnd_ = nullptr;
    bool closed_ = false;
    std::atomic<bool> block_os_mouse_{false};
};

} // namespace mgui::platform