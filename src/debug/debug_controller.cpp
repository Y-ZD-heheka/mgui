#include "mgui/debug/debug_controller.hpp"

#include "mgui/debug/png_writer.hpp"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <thread>

namespace mgui::debug {

namespace {

uint64_t now_ms() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch())
        .count();
}

std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()),
                                nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

UINT key_to_vk(Key k) {
    switch (k) {
        case Key::Backspace: return VK_BACK;
        case Key::Enter: return VK_RETURN;
        case Key::Tab: return VK_TAB;
        case Key::Escape: return VK_ESCAPE;
        case Key::Space: return VK_SPACE;
        case Key::Left: return VK_LEFT;
        case Key::Right: return VK_RIGHT;
        case Key::Up: return VK_UP;
        case Key::Down: return VK_DOWN;
        case Key::Home: return VK_HOME;
        case Key::End: return VK_END;
        case Key::PageUp: return VK_PRIOR;
        case Key::PageDown: return VK_NEXT;
        case Key::Delete: return VK_DELETE;
        case Key::Insert: return VK_INSERT;
        case Key::Shift: return VK_SHIFT;
        case Key::Control: return VK_CONTROL;
        case Key::Alt: return VK_MENU;
        case Key::A: return 'A';
        case Key::V: return 'V';
        case Key::C: return 'C';
        case Key::X: return 'X';
        case Key::Z: return 'Z';
        case Key::Y: return 'Y';
        case Key::F1: return VK_F1;
        case Key::F2: return VK_F2;
        case Key::F3: return VK_F3;
        case Key::F5: return VK_F5;
        case Key::F11: return VK_F11;
        case Key::F12: return VK_F12;
        default: return 0;
    }
}

// Reads the back buffer as top-down RGBA for the PNG writer.
std::vector<uint8_t> capture_rgba(render::Renderer& renderer,
                                  platform::GlContext& gl, int width, int height) {
    return renderer.read_pixels_rgba(gl, width, height);
}

} // namespace

// ---------------------------------------------------------------------------
// Screenshots
// ---------------------------------------------------------------------------

void DebugController::request_screenshot(const std::string& path) {
    {
        std::lock_guard lk(screenshot_mutex_);
        screenshot_path_ = path;
    }
    screenshot_requested_.store(true, std::memory_order_release);
}

void DebugController::process_screenshot(render::Renderer& renderer,
                                         platform::GlContext& gl, int width,
                                         int height) {
    if (!screenshot_requested_.load(std::memory_order_acquire)) return;
    screenshot_requested_.store(false, std::memory_order_relaxed);

    std::string path;
    {
        std::lock_guard lk(screenshot_mutex_);
        path = screenshot_path_;
    }
    std::vector<uint8_t> rgba = capture_rgba(renderer, gl, width, height);
    if (rgba.empty()) return;
    write_png_rgba(path, width, height, rgba);
}

// ---------------------------------------------------------------------------
// Synchronous pixel readback (visual timeline checks)
// ---------------------------------------------------------------------------

void DebugController::request_pixel_grab() {
    std::lock_guard lk(grab_mutex_);
    grab_armed_ = true;
    grab_done_ = false;
    grab_rgba_.clear();
}

bool DebugController::wait_pixel_grab(std::vector<uint8_t>& out_rgba,
                                      int& out_width, int& out_height,
                                      int timeout_ms) {
    std::unique_lock lk(grab_mutex_);
    if (!grab_cv_.wait_for(lk, std::chrono::milliseconds(timeout_ms),
                           [this] { return grab_done_; })) {
        return false;
    }
    // One-shot: reset so a stale fulfilment can never satisfy a later wait.
    grab_done_ = false;
    out_rgba = std::move(grab_rgba_);
    out_width = grab_w_;
    out_height = grab_h_;
    return !out_rgba.empty();
}

void DebugController::process_pixel_grab(render::Renderer& renderer,
                                         platform::GlContext& gl, int width,
                                         int height) {
    {
        std::lock_guard lk(grab_mutex_);
        if (!grab_armed_) return;
        grab_armed_ = false;
    }
    // Same read path as screenshots: back buffer, top-down RGBA, before the
    // swap. Runs on the render thread with the context current.
    std::vector<uint8_t> rgba = capture_rgba(renderer, gl, width, height);
    {
        std::lock_guard lk(grab_mutex_);
        grab_rgba_ = std::move(rgba);
        grab_w_ = width;
        grab_h_ = height;
        grab_done_ = !grab_rgba_.empty();
    }
    grab_cv_.notify_all();
}

// ---------------------------------------------------------------------------
// Recording
// ---------------------------------------------------------------------------

void DebugController::start_recording(const std::string& directory,
                                      int target_fps) {
    {
        std::lock_guard lk(record_mutex_);
        record_dir_ = directory;
        record_target_fps_ = std::max(1, target_fps);
    }
    // Create the directory (UTF-8 path -> wide).
    std::wstring wdir = utf8_to_wide(directory);
    if (!wdir.empty()) {
        CreateDirectoryW(wdir.c_str(), nullptr); // ok if it already exists
    }
    record_frame_index_.store(0, std::memory_order_relaxed);
    last_capture_ = {};
    recording_.store(true, std::memory_order_release);
}

void DebugController::stop_recording() {
    recording_.store(false, std::memory_order_release);
}

void DebugController::process_recording(render::Renderer& renderer,
                                        platform::GlContext& gl, int width,
                                        int height) {
    if (!recording_.load(std::memory_order_acquire)) return;

    // Throttle to the target frame rate.
    auto now = std::chrono::steady_clock::now();
    auto min_interval = std::chrono::milliseconds(1000 / record_target_fps_);
    if (now - last_capture_ < min_interval) return;
    last_capture_ = now;

    std::string dir;
    {
        std::lock_guard lk(record_mutex_);
        dir = record_dir_;
    }
    if (dir.empty()) return;

    std::vector<uint8_t> rgba = capture_rgba(renderer, gl, width, height);
    if (rgba.empty()) return;

    char name[64];
    snprintf(name, sizeof(name), "/frame_%06lu.png",
             static_cast<unsigned long>(
                 record_frame_index_.fetch_add(1, std::memory_order_relaxed)));
    write_png_rgba(dir + name, width, height, rgba);
}

// ---------------------------------------------------------------------------
// Framework-level injection
// ---------------------------------------------------------------------------

void DebugController::inject(const InputEvent& event) {
    while (!inject_queue_.try_push(event)) {
        std::this_thread::yield();
    }
}

bool DebugController::try_drain_injected(InputEvent& out) {
    return inject_queue_.try_pop(out);
}

// ---------------------------------------------------------------------------
// OS-level injection (SendInput)
// ---------------------------------------------------------------------------

void DebugController::send_mouse(HWND hwnd, const Vec2& client_pos,
                                 MouseButton button, bool down) {
    POINT pt = {static_cast<LONG>(client_pos.x), static_cast<LONG>(client_pos.y)};
    ClientToScreen(hwnd, &pt);

    // Normalize to the 0..65535 absolute coordinate space (primary monitor).
    const int sw = GetSystemMetrics(SM_CXSCREEN);
    const int sh = GetSystemMetrics(SM_CYSCREEN);
    int dx = MulDiv(pt.x, 65535, std::max(1, sw - 1));
    int dy = MulDiv(pt.y, 65535, std::max(1, sh - 1));
    dx = std::clamp(dx, 0, 65535);
    dy = std::clamp(dy, 0, 65535);

    DWORD flags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE;
    switch (button) {
        case MouseButton::Left:
            flags |= down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
            break;
        case MouseButton::Right:
            flags |= down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP;
            break;
        case MouseButton::Middle:
            flags |= down ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP;
            break;
    }

    INPUT input = {};
    input.type = INPUT_MOUSE;
    input.mi.dx = dx;
    input.mi.dy = dy;
    input.mi.dwFlags = flags;
    SendInput(1, &input, sizeof(INPUT));
}

void DebugController::send_key(HWND /*hwnd*/, Key key, bool down) {
    // SendInput keyboard events go to the foreground window; the caller
    // should bring the target window to the foreground first.
    UINT vk = key_to_vk(key);
    if (vk == 0) return;
    INPUT input = {};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = vk;
    input.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
    SendInput(1, &input, sizeof(INPUT));
}

// ---------------------------------------------------------------------------
// Statistics
// ---------------------------------------------------------------------------

std::string FrameStats::format() const {
    char buf[320];
    std::snprintf(buf, sizeof(buf),
                  "FPS %.1f | UI %.2f ms | GPU %.2f ms | handoff %.2f ms | "
                  "input->pixel %.2f ms | published %llu rendered %llu",
                  fps.load(std::memory_order_relaxed),
                  ui_build_ms.load(std::memory_order_relaxed),
                  render_ms.load(std::memory_order_relaxed),
                  handoff_ms.load(std::memory_order_relaxed),
                  input_to_pixel_ms.load(std::memory_order_relaxed),
                  static_cast<unsigned long long>(
                      frames_published.load(std::memory_order_relaxed)),
                  static_cast<unsigned long long>(
                      frames_rendered.load(std::memory_order_relaxed)));
    return buf;
}

void DebugController::note_frame_published(uint64_t frame_id, double build_ms,
                                           uint64_t /*oldest_event_timestamp*/) {
    (void)frame_id;
    stats_.ui_build_ms.store(build_ms, std::memory_order_relaxed);
    stats_.frames_published.fetch_add(1, std::memory_order_relaxed);
}

void DebugController::note_frame_rendered(uint64_t frame_id, double render_ms,
                                          double handoff_ms) {
    (void)frame_id;
    stats_.render_ms.store(render_ms, std::memory_order_relaxed);
    stats_.handoff_ms.store(handoff_ms, std::memory_order_relaxed);
    stats_.frames_rendered.fetch_add(1, std::memory_order_relaxed);

    // Sliding 500 ms FPS window.
    uint64_t now = now_ms();
    if (fps_window_start_ms_ == 0.0) {
        fps_window_start_ms_ = static_cast<double>(now);
    }
    fps_window_frames_++;
    double elapsed = static_cast<double>(now) - fps_window_start_ms_;
    if (elapsed >= 500.0) {
        stats_.fps.store(1000.0 * static_cast<double>(fps_window_frames_) / elapsed,
                         std::memory_order_relaxed);
        fps_window_start_ms_ = static_cast<double>(now);
        fps_window_frames_ = 0;
    }
}

} // namespace mgui::debug