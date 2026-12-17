#include "mgui/app/application.hpp"

#include <windows.h>

#include <algorithm>
#include <cstdio>

namespace mgui {

namespace {
uint64_t g_now_ms() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch())
        .count();
}
} // namespace

uint64_t Application::now_ms() { return g_now_ms(); }

Application::Application(AppConfig cfg)
    : cfg_(std::move(cfg)),
      theme_(cfg_.high_contrast
                 ? widgets::Theme::high_contrast()
                 : (cfg_.light_theme ? widgets::Theme::light()
                                     : widgets::Theme::dark())),
      pool_(static_cast<unsigned>(std::max(0, cfg_.pool_threads))) {}

void Application::set_theme(const widgets::Theme& theme) {
    theme_ = theme;
    // Request a redraw so the next frame is built with the new theme.
    // root_.invalidate is wired to invalidate() in init(); before init it
    // is unset, so fall back to the public entry point directly.
    if (root_.invalidate) {
        root_.invalidate();
    } else {
        invalidate();
    }
}

Application::~Application() {
    stop();
    if (render_thread_.joinable()) {
        render_thread_.join();
    }
}

void Application::invalidate() {
    dirty_.store(true, std::memory_order_release);
}

uint32_t Application::load_image(const std::string& path) {
    // UI thread: decode synchronously (small images; large ones block --
    // documented limitation), then hand the pixels to the render thread via
    // the upload queue. The handle is reserved here (no GL calls) so the
    // caller can wire it into an ImageView immediately; frames rendered
    // before the upload is drained fall back to the solid texture.
    render::Image img = render::load_image_file(path);
    if (!img.valid()) return 0;

    const uint32_t id = renderer_.reserve_texture_id();
    if (id == 0) return 0;

    {
        std::lock_guard lk(image_mutex_);
        image_cache_.emplace(id, std::move(img));
        pending_image_uploads_.push_back(id);
    }
    return id;
}

void Application::drain_image_uploads() {
    // Render thread only: the GL context is current here. Uploads queued by
    // load_image() on the UI thread; cached pixels are dropped once the GL
    // texture owns them.
    std::vector<uint32_t> ids;
    {
        std::lock_guard lk(image_mutex_);
        ids.swap(pending_image_uploads_);
    }
    for (uint32_t id : ids) {
        render::Image img;
        {
            std::lock_guard lk(image_mutex_);
            auto it = image_cache_.find(id);
            if (it == image_cache_.end()) continue; // reserve raced shutdown
            img = std::move(it->second);
            image_cache_.erase(it);
        }
        renderer_.upload_texture_reserved(gl_, id, img.rgba.data(),
                                          img.width, img.height);
    }
}

void Application::stop() {
    running_.store(false, std::memory_order_release);
    publish_ready();
}

// ---------------------------------------------------------------------------
// Init
// ---------------------------------------------------------------------------

bool Application::init() {
    platform::Window::enable_dpi_awareness();

    platform::WindowConfig wc;
    wc.title = cfg_.title;
    wc.width = cfg_.width;
    wc.height = cfg_.height;
    if (!window_.create(wc)) return false;

    if (!gl_.create(window_.handle(), 0)) return false;
    if (!renderer_.init(gl_)) return false;
    if (!atlas_.bake(cfg_.font_face.c_str(), static_cast<int>(theme_.font_size))) {
        return false;
    }
    // The render thread owns the context from here on; a GL context can be
    // current on only one thread at a time, so release it here.
    gl_.release();

    // Window callbacks run on the UI thread during pump_messages(); they only
    // enqueue events, keeping dispatch decoupled from the message pump.
    auto push = [this](InputEvent& ev) {
        for (int spin = 0; !event_queue_.try_push(std::move(ev)); ++spin) {
            if (spin > 64) break; // drop rather than stall the pump
            std::this_thread::yield();
        }
    };

    window_.on_close = [push] {
        InputEvent ev;
        ev.kind = InputEvent::Kind::Close;
        push(ev);
    };
    window_.on_mouse = [push](const MouseEvent& m) {
        InputEvent ev;
        ev.kind = InputEvent::Kind::Mouse;
        ev.mouse = m;
        push(ev);
    };
    window_.on_key = [push](const KeyEvent& k) {
        InputEvent ev;
        ev.kind = InputEvent::Kind::Key;
        ev.key = k;
        push(ev);
    };
    window_.on_char = [push](uint32_t cp) {
        InputEvent ev;
        ev.kind = InputEvent::Kind::Char;
        ev.codepoint = cp;
        push(ev);
    };
    window_.on_resize = [push](const ResizeEvent& r) {
        InputEvent ev;
        ev.kind = InputEvent::Kind::Resize;
        ev.resize = r;
        push(ev);
    };

    root_.invalidate = [this] { invalidate(); };
    // Theme-driven motion: 0 makes every widget transition instant.
    root_.motion_scale = theme_.motion_scale;
    return true;
}

// ---------------------------------------------------------------------------
// Run loops
// ---------------------------------------------------------------------------

int Application::run() {
    running_.store(true, std::memory_order_release);
    window_.show();

    render_thread_ = std::thread([this] { render_loop(); });
    ui_loop();

    running_.store(false, std::memory_order_release);
    publish_ready(); // wake the render thread so it can drain and exit
    if (render_thread_.joinable()) {
        render_thread_.join();
    }

    renderer_.shutdown(gl_);
    gl_.destroy();
    window_.destroy();
    return 0;
}

void Application::ui_loop() {
    using namespace std::chrono;
    constexpr auto kPace = milliseconds(11); // cap animation rebuilds ~90 fps

    auto last = steady_clock::now();
    auto last_rebuild = steady_clock::now() - kPace * 4;

    while (running_.load(std::memory_order_relaxed)) {
        window_.pump_messages();
        pump_input();

        auto now = steady_clock::now();
        // Virtual clock: when a fixed dt is set (scripted visual tests),
        // every update() advances animations by exactly that step, making
        // phases a pure function of the update count. Default: wall clock.
        const float fdt = fixed_dt_.load(std::memory_order_relaxed);
        float dt = fdt > 0.0f ? fdt : duration<float>(now - last).count();
        last = now;
        root_.update(dt);
        ui_updates_.fetch_add(1, std::memory_order_relaxed);

        bool input_dirty = dirty_.exchange(false, std::memory_order_relaxed);
        bool repaint = repaint_requested_.exchange(false, std::memory_order_relaxed);
        bool animating = root_.any_animating();
        bool paced_out = (now - last_rebuild) < kPace;

        if (input_dirty || repaint || (animating && !paced_out)) {
            if (on_frame) on_frame();
            rebuild_frame();
            last_rebuild = steady_clock::now();
        }

        // Idle: block until a message arrives or a short timeout. Real input
        // wakes us immediately (QS_ALLINPUT); injected/pool-driven invalidations
        // are picked up within the timeout.
        DWORD wait_ms = 2;
        if (animating && paced_out) {
            auto remaining =
                duration_cast<milliseconds>(kPace - (steady_clock::now() - last_rebuild))
                    .count();
            wait_ms = static_cast<DWORD>(std::clamp<long long>(remaining, 1, 50));
        }
        MsgWaitForMultipleObjectsEx(0, nullptr, wait_ms, QS_ALLINPUT, 0);
    }
}

void Application::render_loop() {
    gl_.make_current();
    renderer_.set_atlas(gl_, atlas_);
    renderer_.set_clear_color(theme_.background);
    gl_.set_vsync(cfg_.vsync);

    auto last_work = std::chrono::steady_clock::now();
    for (;;) {
        // Top-of-iteration drain: image uploads queued by the UI thread
        // become visible to the next rendered frame.
        drain_image_uploads();

        if (auto claim = handoff_.acquire_ready()) {
            render::Frame& f = *claim->frame;
            auto t0 = std::chrono::steady_clock::now();

            renderer_.render(gl_, f);

            // Debug capture must read the back buffer before the swap.
            const int w = static_cast<int>(f.width);
            const int h = static_cast<int>(f.height);
            debug_.process_screenshot(renderer_, gl_, w, h);
            debug_.process_recording(renderer_, gl_, w, h);
            debug_.process_pixel_grab(renderer_, gl_, w, h);

            gl_.swap_buffers();

            double render_ms =
                std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - t0)
                    .count();
            const uint64_t now = now_ms();
            const double handoff_ms =
                f.publish_t != 0 ? static_cast<double>(now - f.publish_t) : 0.0;
            debug_.note_frame_rendered(f.frame_id, render_ms, handoff_ms);
            if (f.input_t != 0 && now - f.input_t < 1000) {
                debug_.stats().input_to_pixel_ms.store(
                    static_cast<double>(now - f.input_t), std::memory_order_relaxed);
            }

            handoff_.release(claim->index);
            last_work = std::chrono::steady_clock::now();
            continue;
        }

        if (!running_.load(std::memory_order_relaxed)) break;

        // Hot-spin briefly, then park on the condition variable.
        double idle_ms = std::chrono::duration<double, std::milli>(
                             std::chrono::steady_clock::now() - last_work)
                             .count();
        if (idle_ms < 1.0) {
            std::this_thread::yield();
            continue;
        }
        {
            std::unique_lock lk(render_mutex_);
            render_waiting_.store(true, std::memory_order_release);
            render_cv_.wait_for(lk, std::chrono::milliseconds(2));
            render_waiting_.store(false, std::memory_order_release);
        }
    }

    // Drain anything published during shutdown so the final state is drawn.
    // Uploads queued just before exit are processed first (still on this
    // thread, with the context current -- the UI thread's shutdown call
    // site runs after the context is released and cannot touch GL).
    drain_image_uploads();
    while (auto claim = handoff_.acquire_ready()) {
        renderer_.render(gl_, *claim->frame);
        gl_.swap_buffers();
        handoff_.release(claim->index);
    }
    gl_.release();
}

void Application::publish_ready() {
    if (render_waiting_.load(std::memory_order_acquire)) {
        std::lock_guard lk(render_mutex_);
        render_cv_.notify_one();
    }
}

// ---------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------

void Application::pump_input() {
    InputEvent ev;
    for (;;) {
        bool got = event_queue_.try_pop(ev);
        if (!got && debug_.try_drain_injected(ev)) {
            got = true;
        }
        if (!got) break;
        handle_event(ev);
    }
}

void Application::handle_event(const InputEvent& ev) {
    last_input_ms_.store(now_ms(), std::memory_order_relaxed);
    switch (ev.kind) {
        case InputEvent::Kind::Mouse:
            root_.dispatch_mouse(ev.mouse);
            if (ev.mouse.type == MouseEventType::Move) {
                update_cursor(ev.mouse.pos);
            }
            invalidate();
            break;
        case InputEvent::Kind::Key:
            root_.dispatch_key(ev.key);
            handle_debug_hotkeys(ev.key.key, ev.key.down);
            invalidate();
            break;
        case InputEvent::Kind::Char:
            root_.dispatch_char(ev.codepoint);
            invalidate();
            break;
        case InputEvent::Kind::Resize:
            repaint_requested_.store(true, std::memory_order_relaxed);
            invalidate();
            break;
        case InputEvent::Kind::Close:
            running_.store(false, std::memory_order_relaxed);
            break;
    }
}

void Application::handle_debug_hotkeys(Key key, bool down) {
    if (!down) return;
    switch (key) {
        case Key::F12: {
            SYSTEMTIME st;
            GetLocalTime(&st);
            char path[128];
            std::snprintf(path, sizeof(path), "screenshot_%04u%02u%02u_%02u%02u%02u.png",
                          st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute,
                          st.wSecond);
            debug_.request_screenshot(path);
            break;
        }
        case Key::F11:
            if (debug_.is_recording()) {
                debug_.stop_recording();
            } else {
                debug_.start_recording("recordings", 10);
            }
            break;
        case Key::F3:
            show_stats_ = !show_stats_;
            invalidate();
            break;
        case Key::F2:
            debug_bounds_ = !debug_bounds_;
            invalidate();
            break;
        default:
            break;
    }
}

void Application::update_cursor(const Vec2& pos) {
    auto hint = root_.cursor_hint_at(pos);
    if (hint == last_cursor_) return;
    last_cursor_ = hint;
    LPCWSTR cursor_id = IDC_ARROW;
    switch (hint) {
        case widgets::CursorHint::Hand: cursor_id = IDC_HAND; break;
        case widgets::CursorHint::IBeam: cursor_id = IDC_IBEAM; break;
        case widgets::CursorHint::ResizeEW: cursor_id = IDC_SIZEWE; break;
        case widgets::CursorHint::ResizeNS: cursor_id = IDC_SIZENS; break;
        default: break;
    }
    SetCursor(LoadCursorW(nullptr, cursor_id));
}

// ---------------------------------------------------------------------------
// Frame building (UI thread)
// ---------------------------------------------------------------------------

void Application::rebuild_frame() {
    Vec2 size = window_.client_size();
    if (size.x <= 0.0f || size.y <= 0.0f) return; // minimized

    auto t0 = std::chrono::steady_clock::now();
    auto claim = handoff_.acquire_free(); // spins until a slot is free
    render::Frame& f = *claim.frame;

    render::RenderContext rc(atlas_);
    rc.begin_frame(f, size.x, size.y);

    // Keep the root in sync with the window so hit testing covers it all.
    root_.set_bounds(0, 0, size.x, size.y);

    rc.solid_rect(0, 0, size.x, size.y, theme_.background);
    root_.draw_tree(rc, theme_, debug_bounds_);
    if (show_stats_) {
        draw_stats_overlay(rc);
    }
    rc.end_frame();

    f.publish_t = now_ms();
    f.input_t = last_input_ms_.load(std::memory_order_relaxed);
    f.frame_id = frame_counter_.fetch_add(1, std::memory_order_relaxed) + 1;

    claim.publish();
    publish_ready();

    double build_ms =
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - t0)
            .count();
    debug_.note_frame_published(f.frame_id, build_ms);
}

void Application::draw_stats_overlay(render::RenderContext& rc) {
    const std::string stats = debug_.stats().format();
    char pool_line[160];
    std::snprintf(pool_line, sizeof(pool_line),
                  "pool: %u workers, %zu pending  |  F2 bounds  F3 stats  "
                  "F11 record  F12 screenshot",
                  pool_.size(), pool_.pending());

    const float w1 = rc.text_width(stats);
    const float w2 = rc.text_width(pool_line);
    const float box_w = std::max(w1, w2) + 24.0f;

    const float x = 12.0f, y = 14.0f;
    rc.solid_rect(x, y, box_w, 64.0f, {0, 0, 0, 170}, 8.0f);
    rc.text(stats, x + 12.0f, y + 26.0f, {210, 255, 214, 255});
    rc.text(pool_line, x + 12.0f, y + 50.0f, {178, 182, 194, 255});
}

} // namespace mgui