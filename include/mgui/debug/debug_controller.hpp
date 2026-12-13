// Debugging and QA facility: native screenshots, frame recording, input
// injection (framework-level queue and OS-level SendInput), and frame
// latency statistics.
//
// Screenshot / recording capture happens on the render thread right after
// drawing and before SwapBuffers (glReadPixels of the back buffer).
// Framework-level injected events flow through the same lock-free queue as
// real input, exercising the full UI pipeline.
#pragma once

#include "mgui/core/event.hpp"
#include "mgui/core/input_event.hpp"
#include "mgui/core/lockfree/mpmc_queue.hpp"
#include "mgui/platform/gl_context.hpp"
#include "mgui/render/frame.hpp"
#include "mgui/render/renderer.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <vector>

namespace mgui::debug {

struct FrameStats {
    std::atomic<uint64_t> frames_published{0};
    std::atomic<uint64_t> frames_rendered{0};
    std::atomic<double> fps{0.0};
    std::atomic<double> ui_build_ms{0.0};     // last UI frame build time
    std::atomic<double> render_ms{0.0};       // last GPU draw time
    std::atomic<double> handoff_ms{0.0};      // publish -> render start latency
    std::atomic<double> input_to_pixel_ms{0.0}; // last event -> frame presented

    std::string format() const;
};

class DebugController {
public:
    DebugController() = default;
    DebugController(const DebugController&) = delete;
    DebugController& operator=(const DebugController&) = delete;

    // ---- Screenshots (render thread honors the request) ----
    void request_screenshot(const std::string& path);
    bool has_pending_screenshot() const {
        return screenshot_requested_.load(std::memory_order_acquire);
    }
    // Call from the render loop after drawing, before SwapBuffers.
    void process_screenshot(render::Renderer& renderer,
                            platform::GlContext& gl, int width,
                            int height);

    // ---- Synchronous pixel readback (visual timeline checks) ----
    // request_pixel_grab() arms a one-shot grab; the render thread fulfils
    // it on the next frame it draws (after rendering, before SwapBuffers),
    // reusing the same Renderer::read_pixels_rgba path as screenshots.
    // wait_pixel_grab() blocks the calling (driver) thread until the grab is
    // fulfilled or the timeout elapses; returns false on timeout.
    void request_pixel_grab();
    bool wait_pixel_grab(std::vector<uint8_t>& out_rgba, int& out_width,
                         int& out_height, int timeout_ms);
    // Call from the render loop after drawing, before SwapBuffers.
    void process_pixel_grab(render::Renderer& renderer,
                            platform::GlContext& gl, int width,
                            int height);

    // ---- Recording (PNG frame sequence) ----
    void start_recording(const std::string& directory, int target_fps = 10);
    void stop_recording();
    bool is_recording() const { return recording_.load(std::memory_order_acquire); }
    // Call from the render loop after drawing, before SwapBuffers.
    void process_recording(render::Renderer& renderer,
                           platform::GlContext& gl, int width,
                           int height);

    // ---- Framework-level input injection (thread-safe) ----
    void inject(const InputEvent& event);
    // UI thread: drains injected events (returns false when empty).
    bool try_drain_injected(InputEvent& out);

    // ---- OS-level input injection (SendInput; moves the real cursor) ----
    static void send_mouse(HWND hwnd, const Vec2& client_pos,
                           MouseButton button, bool down);
    static void send_key(HWND hwnd, Key key, bool down);

    // ---- Statistics ----
    FrameStats& stats() { return stats_; }
    const FrameStats& stats() const { return stats_; }

    void note_frame_published(uint64_t frame_id, double build_ms,
                              uint64_t oldest_event_timestamp = 0);
    void note_frame_rendered(uint64_t frame_id, double render_ms,
                             double handoff_ms);

private:
    std::atomic<bool> screenshot_requested_{false};
    std::mutex screenshot_mutex_;
    std::string screenshot_path_;

    // One-shot pixel grab (request_pixel_grab / process_pixel_grab /
    // wait_pixel_grab). The render thread reads GL pixels; the driver thread
    // waits on grab_cv_.
    std::mutex grab_mutex_;
    std::condition_variable grab_cv_;
    bool grab_armed_ = false;
    bool grab_done_ = false;
    std::vector<uint8_t> grab_rgba_;
    int grab_w_ = 0;
    int grab_h_ = 0;

    std::atomic<bool> recording_{false};
    std::mutex record_mutex_;
    std::string record_dir_;
    int record_target_fps_ = 10;
    std::chrono::steady_clock::time_point last_capture_{};
    std::atomic<uint64_t> record_frame_index_{0};

    lf::MpmcQueue<InputEvent> inject_queue_{1 << 12};

    FrameStats stats_;
    double fps_window_start_ms_ = 0.0;
    uint64_t fps_window_frames_ = 0;
};

} // namespace mgui::debug