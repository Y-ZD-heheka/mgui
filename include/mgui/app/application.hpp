// MGUI application: owns the window, GL context, render thread, work-stealing
// pool, debug controller and the widget tree.
//
// Threading model:
//  - UI thread (run()): message pump, input dispatch, widget updates, frame
//    building. Lazy rendering: frames are only rebuilt when input, animation
//    or an explicit invalidate() marks the UI dirty.
//  - Render thread: consumes published frames through a lock-free
//    latest-wins handoff, draws, captures debug output, presents.
//  - Worker pool: user work offload; completions may call invalidate()
//    from any thread to schedule a UI frame.
#pragma once

#include "mgui/core/frame_handoff.hpp"
#include "mgui/core/input_event.hpp"
#include "mgui/core/lockfree/mpmc_queue.hpp"
#include "mgui/core/thread_pool.hpp"
#include "mgui/debug/debug_controller.hpp"
#include "mgui/platform/gl_context.hpp"
#include "mgui/platform/window.hpp"
#include "mgui/render/font_atlas.hpp"
#include "mgui/render/image.hpp"
#include "mgui/render/renderer.hpp"
#include "mgui/widgets/controls.hpp"
#include "mgui/widgets/theme.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace mgui {

struct AppConfig {
    std::wstring title = L"MGUI";
    int width = 1280;
    int height = 720;
    bool vsync = true;
    int pool_threads = 0; // 0 = auto (hardware_concurrency - 2)
    bool light_theme = false;
    // High-contrast theme at startup; takes precedence over light_theme.
    bool high_contrast = false;
    std::wstring font_face = L"Segoe UI";
};

class Application {
public:
    explicit Application(AppConfig cfg = {});
    ~Application();

    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

    // Creates window, GL context, renderer, font atlas. Call before run().
    bool init();

    // Runs the UI loop; blocks until the window closes. Renders on the
    // render thread until then.
    int run();

    // Thread-safe: requests application exit.
    void stop();

    // ---- Widget tree (UI thread) ----
    widgets::WidgetRoot& root() { return root_; }

    // ---- Facilities ----
    ThreadPool& pool() { return pool_; }
    debug::DebugController& debug() { return debug_; }
    const widgets::Theme& theme() const { return theme_; }
    Vec2 client_size() const { return window_.client_size(); }

    // UI thread: swaps the active theme at runtime. The next frame is
    // rebuilt with the new theme (requests an invalidate through the
    // root_.invalidate wiring set up in init()). Note: font_size and
    // motion_scale are baked/wired once at init(); pick themes whose
    // font_size matches unless you re-init.
    void set_theme(const widgets::Theme& theme);

    // Thread-safe: schedules a new UI frame (lazy rendering wake-up).
    void invalidate();

    // ---- Images (UI thread) ----
    // Decodes a PNG/BMP file synchronously (fine for small images; large
    // ones block the UI thread -- known limitation), caches the pixels and
    // queues a GPU upload that the render thread drains. Returns a texture
    // handle for widgets::ImageView::set_texture, or 0 on failure (bad
    // path, corrupt or unsupported image).
    //
    // There is intentionally no unload_image(): uploaded textures live as
    // long as the Application, which avoids cross-thread release races.
    uint32_t load_image(const std::string& path);

    // Debug overlays.
    void set_show_stats(bool v) { show_stats_ = v; invalidate(); }
    void set_debug_bounds(bool v) { debug_bounds_ = v; invalidate(); }
    bool show_stats() const { return show_stats_; }
    bool debug_bounds() const { return debug_bounds_; }

    // ---- Virtual clock (scripted visual tests) ----
    // When fixed_dt > 0 the UI loop feeds root_.update() exactly this many
    // seconds per iteration instead of the wall-clock delta, so animation
    // phases become a pure function of the update count (reproducible).
    // Thread-safe; 0 (default) keeps wall-clock timing.
    void set_fixed_dt(float dt) {
        fixed_dt_.store(dt, std::memory_order_relaxed);
    }
    // Number of UI-loop updates since run() started (virtual-clock ticks).
    uint64_t ui_update_count() const {
        return ui_updates_.load(std::memory_order_relaxed);
    }

    // Timeline / scripted-run mode: when set, real OS mouse messages are
    // dropped in the window wndproc and never enqueued, so only events
    // injected through debug() can drive the UI (real cursor motion over
    // the window can no longer perturb hover state under test). Thread-safe;
    // safe to call before or after init(). Keyboard/close/resize are
    // unaffected.
    void set_block_os_mouse(bool v) { window_.set_block_os_mouse(v); }
    bool block_os_mouse() const { return window_.block_os_mouse(); }

    // Optional per-UI-frame hook (called before frame rebuild).
    std::function<void()> on_frame;

private:
    void ui_loop();
    void render_loop();
    void pump_input();
    void handle_event(const InputEvent& ev);
    void rebuild_frame();
    void drain_image_uploads(); // render thread: uploads queued by load_image
    void handle_debug_hotkeys(Key key, bool down);
    void update_cursor(const Vec2& pos);
    void draw_stats_overlay(render::RenderContext& rc);
    void publish_ready();

    static uint64_t now_ms();

    AppConfig cfg_;
    widgets::Theme theme_;

    platform::Window window_;
    platform::GlContext gl_;
    render::Renderer renderer_;
    render::FontAtlas atlas_;

    lf::FrameHandoff<render::Frame, 4> handoff_;
    lf::MpmcQueue<InputEvent> event_queue_{1 << 12};

    ThreadPool pool_;
    debug::DebugController debug_;
    widgets::WidgetRoot root_;

    std::atomic<bool> dirty_{true};
    std::atomic<bool> repaint_requested_{false};
    std::atomic<bool> running_{false};
    std::atomic<uint64_t> frame_counter_{0};
    std::atomic<uint64_t> last_input_ms_{0};
    std::atomic<float> fixed_dt_{0.0f};
    std::atomic<uint64_t> ui_updates_{0};

    bool show_stats_ = false;
    bool debug_bounds_ = false;
    widgets::CursorHint last_cursor_ = widgets::CursorHint::Arrow;

    std::thread render_thread_;
    std::mutex render_mutex_;
    std::condition_variable render_cv_;
    std::atomic<bool> render_waiting_{false};

    // Image loading (load_image on the UI thread, drained on the render
    // thread; both guarded by image_mutex_). Decoded pixels are staged in
    // image_cache_ under their reserved handle and dropped once uploaded
    // (the GL texture owns the data afterwards).
    std::mutex image_mutex_;
    std::unordered_map<uint32_t, render::Image> image_cache_;
    std::vector<uint32_t> pending_image_uploads_;
};

} // namespace mgui