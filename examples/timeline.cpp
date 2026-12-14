// Timeline runner implementation — see timeline.hpp for the DSL reference.
#include "timeline.hpp"

#include "mgui/app/application.hpp"
#include "mgui/core/input_event.hpp"
#include "mgui/debug/png_writer.hpp"
#include "mgui/widgets/theme.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace mgui::demo_timeline {
namespace {

using Clock = std::chrono::steady_clock;

struct Capture {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba; // top-down RGBA, size w*h*4
};

enum class StepKind : uint8_t { Time, Input, Sync, CaptureStep, Check };

struct Step {
    StepKind kind = StepKind::Time;
    int line_no = 0;
    std::string raw;

    // t=
    double t = 0.0;

    // input=
    enum class InputKind : uint8_t { Click, Move, Key, Scroll, Text } input =
        InputKind::Click;
    float x = 0.0f, y = 0.0f;
    float scroll = 0.0f;
    Key key = Key::Unknown;
    uint8_t mods = ModNone;          // key= step modifiers (KeyEvent::mods)
    std::string text;                // text= step: UTF-8 char sequence

    // sync=
    std::string sync;

    // capture=
    std::string name;

    // check=
    enum class CheckKind : uint8_t { Diff, Converged, Order, Focus } check =
        CheckKind::Diff;
    std::string arg_a, arg_b;
    double threshold = 0.0;
};

std::string trim(const std::string& s) {
    const auto b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return {};
    const auto e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> out;
    size_t start = 0;
    for (;;) {
        const size_t p = s.find(sep, start);
        if (p == std::string::npos) {
            out.push_back(s.substr(start));
            break;
        }
        out.push_back(s.substr(start, p - start));
        start = p + 1;
    }
    return out;
}

std::string to_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

// Decode UTF-8 into codepoints for the text= step. Invalid/truncated
// sequences are skipped (the DSL is ASCII-oriented; this only ever affects
// malformed scripts, which should not wedge the runner).
std::vector<uint32_t> decode_utf8(const std::string& s) {
    std::vector<uint32_t> out;
    size_t i = 0;
    while (i < s.size()) {
        const uint8_t b = static_cast<uint8_t>(s[i]);
        uint32_t cp = 0;
        int extra = 0;
        if (b < 0x80) {
            cp = b;
        } else if ((b & 0xE0) == 0xC0) {
            cp = b & 0x1Fu;
            extra = 1;
        } else if ((b & 0xF0) == 0xE0) {
            cp = b & 0x0Fu;
            extra = 2;
        } else if ((b & 0xF8) == 0xF0) {
            cp = b & 0x07u;
            extra = 3;
        } else {
            ++i;
            continue;
        }
        bool ok = true;
        for (int k = 1; k <= extra; ++k) {
            if (i + static_cast<size_t>(k) >= s.size()) {
                ok = false;
                break;
            }
            const uint8_t cb = static_cast<uint8_t>(s[i + static_cast<size_t>(k)]);
            if ((cb & 0xC0) != 0x80) {
                ok = false;
                break;
            }
            cp = (cp << 6) | (cb & 0x3Fu);
        }
        if (ok) out.push_back(cp);
        i += static_cast<size_t>(extra) + 1;
    }
    return out;
}

bool parse_key_name(const std::string& name, Key& out) {
    static const struct {
        const char* name;
        Key key;
    } kKeys[] = {
        {"escape", Key::Escape},     {"enter", Key::Enter},
        {"tab", Key::Tab},           {"space", Key::Space},
        {"backspace", Key::Backspace}, {"left", Key::Left},
        {"right", Key::Right},       {"up", Key::Up},
        {"down", Key::Down},         {"home", Key::Home},
        {"end", Key::End},           {"pageup", Key::PageUp},
        {"pagedown", Key::PageDown}, {"delete", Key::Delete},
        {"insert", Key::Insert},     {"shift", Key::Shift},
        {"control", Key::Control},   {"alt", Key::Alt},
        {"a", Key::A},               {"v", Key::V},
        {"c", Key::C},               {"x", Key::X},
        {"z", Key::Z},               {"y", Key::Y},
        {"f1", Key::F1},             {"f2", Key::F2},
        {"f3", Key::F3},             {"f5", Key::F5},
        {"f11", Key::F11},           {"f12", Key::F12},
    };
    const std::string n = to_lower(name);
    for (const auto& e : kKeys) {
        if (n == e.name) {
            out = e.key;
            return true;
        }
    }
    return false;
}

// Percent of pixels that changed between two same-size captures; a pixel
// counts when any RGB channel differs by at least kPixelDelta (5/255).
constexpr int kPixelDelta = 5;

double changed_pct(const Capture& a, const Capture& b) {
    if (a.rgba.size() != b.rgba.size() || a.rgba.empty()) return -1.0;
    uint64_t changed = 0;
    const uint64_t total = a.rgba.size() / 4;
    for (uint64_t p = 0; p < total; ++p) {
        const uint8_t* pa = &a.rgba[p * 4];
        const uint8_t* pb = &b.rgba[p * 4];
        const int dr = std::abs(static_cast<int>(pa[0]) - static_cast<int>(pb[0]));
        const int dg = std::abs(static_cast<int>(pa[1]) - static_cast<int>(pb[1]));
        const int db = std::abs(static_cast<int>(pa[2]) - static_cast<int>(pb[2]));
        if (std::max({dr, dg, db}) >= kPixelDelta) ++changed;
    }
    return 100.0 * static_cast<double>(changed) / static_cast<double>(total);
}

// ---------------------------------------------------------------------------
// Parser
// ---------------------------------------------------------------------------

int parse_timeline(const std::string& path, std::vector<Step>& steps,
                   std::string& err) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        err = "cannot open timeline file: " + path;
        return 2;
    }

    std::string line;
    int line_no = 0;
    while (std::getline(file, line)) {
        ++line_no;
        const std::string s = trim(line);
        if (s.empty() || s[0] == '#') continue;

        auto fail = [&](const std::string& msg) {
            err = "line " + std::to_string(line_no) + ": " + msg + "  [in " + s + "]";
            return 2;
        };

        Step st;
        st.line_no = line_no;
        st.raw = s;

        if (s.rfind("t=", 0) == 0) {
            char* end = nullptr;
            const double t = std::strtod(s.c_str() + 2, &end);
            if (!end || *end != '\0' || !(t >= 0.0)) return fail("bad t value");
            st.kind = StepKind::Time;
            st.t = t;
        } else if (s.rfind("input=", 0) == 0) {
            st.kind = StepKind::Input;
            const std::string rest = s.substr(6);
            const size_t bar = rest.find('|');
            if (bar == std::string::npos) return fail("input missing '|'");
            const std::string kind = rest.substr(0, bar);
            const std::string arg = rest.substr(bar + 1);
            if (kind == "click" || kind == "move") {
                st.input = (kind == "click") ? Step::InputKind::Click
                                             : Step::InputKind::Move;
                const auto xy = split(arg, ',');
                if (xy.size() != 2) return fail("input " + kind + " needs x,y");
                char* e1 = nullptr;
                char* e2 = nullptr;
                st.x = std::strtof(xy[0].c_str(), &e1);
                st.y = std::strtof(xy[1].c_str(), &e2);
                if (!e1 || *e1 != '\0' || !e2 || *e2 != '\0')
                    return fail("input " + kind + " needs numeric x,y");
            } else if (kind == "key") {
                st.input = Step::InputKind::Key;
                // Optional third field: '+'-joined modifier names, e.g.
                // input=key|a|ctrl or input=key|left|ctrl+shift.
                const auto key_parts = split(arg, '|');
                if (key_parts.size() > 2)
                    return fail("key takes at most one '|K|mods' form");
                if (!parse_key_name(key_parts[0], st.key))
                    return fail("unsupported key name: " + key_parts[0]);
                if (key_parts.size() == 2) {
                    for (const std::string& m : split(key_parts[1], '+')) {
                        const std::string mn = to_lower(trim(m));
                        if (mn == "ctrl" || mn == "control")
                            st.mods |= ModCtrl;
                        else if (mn == "shift")
                            st.mods |= ModShift;
                        else if (mn == "alt")
                            st.mods |= ModAlt;
                        else
                            return fail("unknown modifier: " + m);
                    }
                }
            } else if (kind == "text") {
                st.input = Step::InputKind::Text;
                // Everything after the first '|' is the literal text.
                st.text = arg;
                if (st.text.empty()) return fail("input=text needs text to type");
            } else if (kind == "scroll") {
                st.input = Step::InputKind::Scroll;
                char* end = nullptr;
                st.scroll = std::strtof(arg.c_str(), &end);
                if (!end || *end != '\0') return fail("scroll needs a number");
            } else {
                return fail("unknown input kind: " + kind);
            }
        } else if (s.rfind("sync=", 0) == 0) {
            st.kind = StepKind::Sync;
            st.sync = to_lower(trim(s.substr(5)));
            if (st.sync != "blink") return fail("unknown sync kind: " + st.sync);
        } else if (s.rfind("capture=", 0) == 0) {
            st.kind = StepKind::CaptureStep;
            st.name = trim(s.substr(8));
            if (st.name.empty()) return fail("empty capture name");
        } else if (s.rfind("check=", 0) == 0) {
            st.kind = StepKind::Check;
            const std::string rest = s.substr(6);
            const auto parts = split(rest, '|');
            if (parts[0] == "diff" || parts[0] == "converged") {
                // check=diff|A|B|min=<pct>   /   check=converged|A|B|max=<pct>
                if (parts.size() != 4)
                    return fail("check needs |A|B|threshold (e.g. min=0.05)");
                st.check = (parts[0] == "diff") ? Step::CheckKind::Diff
                                                : Step::CheckKind::Converged;
                st.arg_a = trim(parts[1]);
                st.arg_b = trim(parts[2]);
                const std::string thr = parts[3];
                const bool is_min = thr.rfind("min=", 0) == 0;
                if (!is_min && thr.rfind("max=", 0) != 0)
                    return fail("threshold must be min= or max=");
                if (is_min != (st.check == Step::CheckKind::Diff))
                    return fail(st.check == Step::CheckKind::Diff
                                    ? "diff check uses min="
                                    : "converged check uses max=");
                char* end = nullptr;
                st.threshold = std::strtod(thr.c_str() + 4, &end);
                if (!end || *end != '\0' || !(st.threshold >= 0.0))
                    return fail("bad threshold value");
            } else if (parts[0] == "order") {
                if (parts.size() != 3 || trim(parts[1]) != "scrim" ||
                    trim(parts[2]) != "panel")
                    return fail("order check syntax: check=order|scrim|panel");
                st.check = Step::CheckKind::Order;
            } else if (parts[0] == "focus") {
                if (parts.size() != 2 || trim(parts[1]) != "outside_dialog")
                    return fail("focus check syntax: check=focus|outside_dialog");
                st.check = Step::CheckKind::Focus;
            } else {
                return fail("unknown check kind: " + parts[0]);
            }
        } else {
            return fail("unrecognized step");
        }

        steps.push_back(std::move(st));
    }
    return 0;
}

// ---------------------------------------------------------------------------
// Runner
// ---------------------------------------------------------------------------

class Runner {
public:
    Runner(Application& app, const TimelineConfig& cfg) : app_(app), cfg_(cfg) {}

    int run(const std::vector<Step>& steps);

private:
    uint64_t pub() const {
        return app_.debug().stats().frames_published.load(std::memory_order_relaxed);
    }
    uint64_t rendered() const {
        return app_.debug().stats().frames_rendered.load(std::memory_order_relaxed);
    }

    // Advances n UI-loop update ticks (the virtual clock in fixed-dt mode).
    // Bounded by cfg_.wait_timeout like wait_virtual(): a stalled or exited
    // UI loop must fail the run with a diagnostic, never hang the runner.
    // Returns false (and prints the failure) on timeout.
    bool wait_ticks(uint64_t n) {
        const uint64_t target = app_.ui_update_count() + n;
        const auto deadline = Clock::now() + cfg_.wait_timeout;
        while (app_.ui_update_count() < target) {
            if (Clock::now() > deadline) {
                fail_step("tick wait timed out: UI loop stalled "
                          "(ui_update_count stuck at " +
                          std::to_string(app_.ui_update_count()) + ", wanted " +
                          std::to_string(target) + " within " +
                          std::to_string(
                              static_cast<long long>(
                                  std::chrono::duration<double>(cfg_.wait_timeout)
                                      .count())) +
                          "s)");
                return false;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return true;
    }

    void inject(const InputEvent& ev) { app_.debug().inject(ev); }

    void inject_mouse(MouseEventType type, float x, float y) {
        InputEvent ev;
        ev.kind = InputEvent::Kind::Mouse;
        ev.mouse.type = type;
        ev.mouse.button = MouseButton::Left;
        ev.mouse.pos = {x, y};
        inject(ev);
    }

    bool wait_running();
    bool wait_virtual(double target);
    bool do_input(const Step& s);
    bool do_sync(const Step& s);
    bool do_capture(const Step& s);
    bool do_check(const Step& s);

    const Capture* find_capture(const std::string& name) const;
    void pass_step(const std::string& detail);
    bool fail_step(const std::string& detail); // prints + writes artifacts
    void write_fail_artifacts(const Capture& frame, const Capture* mask_ref);
    bool fail_step_pair(const std::string& detail, const Capture& frame,
                        const Capture& mask_ref);

    Application& app_;
    const TimelineConfig& cfg_;

    double vtime_ = 0.0;          // virtual seconds since runner start
    uint64_t base_ticks_ = 0;     // ui_update_count() at runner start
    Vec2 last_mouse_{960.0f, 540.0f};
    std::unordered_map<std::string, Capture> captures_;
    std::vector<std::string> capture_order_; // insertion order (dedup re-capture)
    int step_index_ = 0;
    int step_total_ = 0;
    std::string current_raw_;
};

bool Runner::wait_running() {
    const auto deadline = Clock::now() + std::chrono::seconds(30);
    while (app_.ui_update_count() == 0) {
        if (Clock::now() > deadline) {
            std::fprintf(stderr, "FAIL: UI loop never started (window/GL failure?)\n");
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    base_ticks_ = app_.ui_update_count();
    return true;
}

bool Runner::wait_virtual(double delta) {
    // t= is a delta: advance the virtual clock by `delta` seconds. With a
    // fixed dt the wait is tick-exact (target tick = base + vtime/dt); in
    // wall-clock mode the runner simply sleeps the span (animation phases
    // are then not reproducible).
    const double new_vtime = vtime_ + delta;
    if (cfg_.fixed_dt > 0.0f) {
        const uint64_t target_ticks =
            base_ticks_ + static_cast<uint64_t>(
                              std::llround(new_vtime / static_cast<double>(cfg_.fixed_dt)));
        const auto deadline = Clock::now() + cfg_.wait_timeout;
        while (app_.ui_update_count() < target_ticks) {
            if (Clock::now() > deadline) {
                fail_step("virtual time wait timed out: UI loop stalled "
                          "(ui_update_count=" +
                          std::to_string(app_.ui_update_count()) + ", wanted " +
                          std::to_string(target_ticks) + " within " +
                          std::to_string(static_cast<long long>(
                              std::chrono::duration<double>(cfg_.wait_timeout)
                                  .count())) +
                          "s)");
                return false;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    } else {
        std::this_thread::sleep_for(std::chrono::duration<double, std::milli>(
            delta * 1000.0));
    }
    vtime_ = new_vtime;
    return true;
}

bool Runner::do_input(const Step& s) {
    switch (s.input) {
        case Step::InputKind::Move:
        case Step::InputKind::Click: {
            last_mouse_ = {s.x, s.y};
            inject_mouse(MouseEventType::Move, s.x, s.y);
            if (s.input == Step::InputKind::Click) {
                inject_mouse(MouseEventType::Down, s.x, s.y);
                inject_mouse(MouseEventType::Up, s.x, s.y);
            }
            return true;
        }
        case Step::InputKind::Key: {
            InputEvent ev;
            ev.kind = InputEvent::Kind::Key;
            ev.key.key = s.key;
            ev.key.mods = s.mods; // e.g. Ctrl+A / Ctrl+V / Ctrl+C
            ev.key.down = true;
            inject(ev);
            ev.key.down = false;
            inject(ev);
            return true;
        }
        case Step::InputKind::Text: {
            // One Kind::Char event per codepoint — the WM_CHAR text path
            // (a bare Kind::Key a/v/c/x/z/y never inserts text).
            for (const uint32_t cp : decode_utf8(s.text)) {
                InputEvent ev;
                ev.kind = InputEvent::Kind::Char;
                ev.codepoint = cp;
                inject(ev);
            }
            return true;
        }
        case Step::InputKind::Scroll: {
            InputEvent ev;
            ev.kind = InputEvent::Kind::Mouse;
            ev.mouse.type = MouseEventType::Scroll;
            ev.mouse.button = MouseButton::Left;
            ev.mouse.pos = last_mouse_;
            ev.mouse.scroll_delta = s.scroll;
            inject(ev);
            return true;
        }
    }
    return true;
}

bool Runner::do_sync(const Step& s) {
    // Wait for the next frame publication. With a focused, caret-blinking
    // TextBox each blink toggle invalidates and publishes, so this aligns
    // the following capture with a phase boundary.
    (void)s;
    const uint64_t start = pub();
    const auto deadline = Clock::now() + std::chrono::seconds(5);
    while (pub() <= start) {
        if (Clock::now() > deadline) {
            fail_step("sync=blink: no frame published (is a caret blinking?)");
            return false;
        }
        if (!wait_ticks(1)) return false; // stalled UI: wait_ticks reported
    }
    return true;
}

bool Runner::do_capture(const Step& s) {
    // 1. Quiesce: wait until no new frame publications for a few ticks
    //    (all tweens settled, no pending rebuilds).
    uint64_t last_pub = pub();
    int stable = 0;
    auto deadline = Clock::now() + std::chrono::seconds(10);
    while (stable < 3) {
        if (!wait_ticks(2)) return false; // stalled UI: wait_ticks reported
        const uint64_t p = pub();
        stable = (p == last_pub) ? stable + 1 : 0;
        last_pub = p;
        if (Clock::now() > deadline) {
            fail_step("capture: UI never went quiescent");
            return false;
        }
    }
    // 2. Drain the render backlog so the grabbed frame is the latest state.
    // NOT "rendered == published": FrameHandoff is latest-wins and drops
    // stale Ready slots without rendering them (older frames behind a newer
    // publish), while frames_published counts every publish -- so rendered
    // can sit permanently one frame below pub after any publish burst and
    // the equality is unreachable. What matters for grab correctness is
    // that nothing is in flight or queued when the grab is armed: wait
    // until the rendered count stops advancing (an in-flight or queued
    // frame would bump it within a few ms), so the post-arm rebuild is the
    // next frame the render thread draws and fulfils the grab with.
    uint64_t last_rendered = rendered();
    int stable_rendered = 0;
    deadline = Clock::now() + std::chrono::seconds(10);
    while (stable_rendered < 3) {
        if (!wait_ticks(2)) return false; // stalled UI: wait_ticks reported
        const uint64_t r = rendered();
        stable_rendered = (r == last_rendered) ? stable_rendered + 1 : 0;
        last_rendered = r;
        if (Clock::now() > deadline) {
            // Diagnostics: which side froze. Ticks frozen = the UI thread is
            // blocked; ticks advancing + rendered frozen while pub keeps
            // rising = the render thread stalled behind the UI.
            fail_step("capture: render backlog never drained (pub=" +
                      std::to_string(pub()) + ", rendered=" +
                      std::to_string(rendered()) + ")");
            return false;
        }
    }
    // 3. Arm the one-shot grab and force exactly one rebuild; the render
    //    thread fulfils the grab after drawing that frame (before swap).
    app_.debug().request_pixel_grab();
    app_.invalidate();
    std::vector<uint8_t> rgba;
    int w = 0, h = 0;
    if (!app_.debug().wait_pixel_grab(rgba, w, h, 5000)) {
        fail_step("capture: pixel grab timed out");
        return false;
    }
    captures_[s.name] = Capture{w, h, std::move(rgba)};
    if (capture_order_.empty() || capture_order_.back() != s.name) {
        capture_order_.push_back(s.name);
    }
    char detail[128];
    std::snprintf(detail, sizeof(detail), "capture=%s (%dx%d)", s.name.c_str(), w, h);
    pass_step(detail);
    return true;
}

const Capture* Runner::find_capture(const std::string& name) const {
    auto it = captures_.find(name);
    return it == captures_.end() ? nullptr : &it->second;
}

void Runner::pass_step(const std::string& detail) {
    if (detail.empty()) {
        std::printf("PASS [%03d/%03d] %s\n", step_index_, step_total_,
                    current_raw_.c_str());
    } else {
        std::printf("PASS [%03d/%03d] %s  (%s)\n", step_index_, step_total_,
                    current_raw_.c_str(), detail.c_str());
    }
    std::fflush(stdout);
}

// Writes the failure artifacts: `frame` as PNG plus a diff mask (changed
// pixels white) against `mask_ref` when given. The mask's changed-pixel
// bounding box is printed to stderr to locate the regression.
void Runner::write_fail_artifacts(const Capture& frame, const Capture* mask_ref) {
    std::error_code ec;
    std::filesystem::create_directories(cfg_.fail_dir, ec);
    if (ec) {
        std::fprintf(stderr, "create_directories(%s) failed: %s\n",
                     cfg_.fail_dir.c_str(), ec.message().c_str());
    }
    const std::string stem =
        cfg_.fail_dir + "/step" + std::to_string(step_index_);
    const bool ok_frame =
        debug::write_png_rgba(stem + "_frame.png", frame.w, frame.h, frame.rgba);
    if (!ok_frame) {
        std::fprintf(stderr, "frame PNG write failed: %s\n",
                     (stem + "_frame.png").c_str());
    }
    if (mask_ref && mask_ref->w == frame.w && mask_ref->h == frame.h) {
        std::vector<uint8_t> mask(frame.rgba.size(), 0);
        int x0 = frame.w, y0 = frame.h, x1 = -1, y1 = -1;
        uint64_t changed = 0;
        for (int y = 0; y < frame.h; ++y) {
            for (int x = 0; x < frame.w; ++x) {
                const size_t p = (static_cast<size_t>(y) * frame.w + x) * 4;
                const int dr = std::abs(static_cast<int>(frame.rgba[p]) -
                                        static_cast<int>(mask_ref->rgba[p]));
                const int dg = std::abs(static_cast<int>(frame.rgba[p + 1]) -
                                        static_cast<int>(mask_ref->rgba[p + 1]));
                const int db = std::abs(static_cast<int>(frame.rgba[p + 2]) -
                                        static_cast<int>(mask_ref->rgba[p + 2]));
                if (std::max({dr, dg, db}) >= kPixelDelta) {
                    mask[p] = 255;
                    mask[p + 1] = 255;
                    mask[p + 2] = 255;
                    ++changed;
                    x0 = std::min(x0, x);
                    y0 = std::min(y0, y);
                    x1 = std::max(x1, x);
                    y1 = std::max(y1, y);
                }
                mask[p + 3] = 255;
            }
        }
        const bool ok_mask = debug::write_png_rgba(stem + "_diffmask.png",
                                                   frame.w, frame.h, mask);
        if (!ok_mask) {
            std::fprintf(stderr, "diffmask PNG write failed: %s\n",
                         (stem + "_diffmask.png").c_str());
        }
        if (x1 >= 0) {
            std::fprintf(stderr, "changed %llu px, bbox (%d,%d)-(%d,%d)\n",
                         static_cast<unsigned long long>(changed), x0, y0, x1, y1);
        } else {
            std::fprintf(stderr, "mask: 0 changed px (identical)\n");
        }
    }
    const std::string abs_stem =
        std::filesystem::absolute(std::filesystem::path(stem)).string();
    std::fprintf(stderr, "wrote %s_frame.png + %s_diffmask.png (abs: %s)\n",
                 stem.c_str(), stem.c_str(), abs_stem.c_str());
    std::fflush(stderr);
}

bool Runner::fail_step(const std::string& detail) {
    std::fprintf(stderr, "FAIL [%03d/%03d] %s: %s\n", step_index_, step_total_,
                 current_raw_.c_str(), detail.c_str());
    std::fflush(stderr);
    if (!capture_order_.empty()) {
        const Capture& frame = captures_[capture_order_.back()];
        const Capture* mask_ref =
            capture_order_.size() >= 2
                ? &captures_[capture_order_[capture_order_.size() - 2]]
                : nullptr;
        write_fail_artifacts(frame, mask_ref);
    }
    return false;
}

// Check failures pass the exact captures the check compared, so the diff
// mask localizes that check's regression (not merely the last two
// captures, which may be an unrelated pair).
bool Runner::fail_step_pair(const std::string& detail, const Capture& frame,
                            const Capture& mask_ref) {
    std::fprintf(stderr, "FAIL [%03d/%03d] %s: %s\n", step_index_, step_total_,
                 current_raw_.c_str(), detail.c_str());
    std::fflush(stderr);
    write_fail_artifacts(frame, &mask_ref);
    return false;
}

bool Runner::do_check(const Step& s) {
    if (s.check == Step::CheckKind::Diff || s.check == Step::CheckKind::Converged) {
        const Capture* a = find_capture(s.arg_a);
        const Capture* b = find_capture(s.arg_b);
        if (!a || !b) {
            fail_step(!a ? ("unknown capture: " + s.arg_a)
                         : ("unknown capture: " + s.arg_b));
            return false;
        }
        const double pct = changed_pct(*a, *b);
        if (pct < 0.0) {
            fail_step("captures differ in size (" + std::to_string(a->w) + "x" +
                      std::to_string(a->h) + " vs " + std::to_string(b->w) + "x" +
                      std::to_string(b->h) + ")");
            return false;
        }
        char buf[160];
        const bool is_diff = s.check == Step::CheckKind::Diff;
        const bool ok = is_diff ? (pct >= s.threshold) : (pct <= s.threshold);
        std::snprintf(buf, sizeof(buf), "changed=%.4f%% %s %s=%.4f%%", pct,
                      is_diff ? ">=" : "<=", is_diff ? "min" : "max", s.threshold);
        if (!ok) {
            // diff|A|B: the failing frame is the newer capture B, masked
            // against A. converged|A|B: A is the post-action frame, B the
            // baseline -- mask A against B to show what failed to settle.
            if (is_diff) return fail_step_pair(buf, *b, *a);
            return fail_step_pair(buf, *a, *b);
        }
        pass_step(buf);
        return true;
    }

    if (s.check == Step::CheckKind::Order) {
        // Draw-order pixel evidence for the demo modal dialog. Uses the two
        // most recent captures: latest = current (dialog open), previous =
        // baseline (dialog closed).
        if (capture_order_.size() < 2) {
            fail_step("order check needs two preceding captures");
            return false;
        }
        const Capture* cur = &captures_[capture_order_.back()];
        const Capture* base = &captures_[capture_order_[capture_order_.size() - 2]];
        if (cur->w != base->w || cur->h != base->h) {
            fail_step("order check: capture size mismatch");
            return false;
        }

        const widgets::Theme& th = app_.theme();
        const float keep = 1.0f - static_cast<float>(th.scrim.a) / 255.0f;

        // Panel rect: the demo dialog centers its panel in the client area.
        const float pw = cfg_.dialog_panel_w, ph = cfg_.dialog_panel_h;
        const float px0 = (static_cast<float>(cur->w) - pw) * 0.5f;
        const float py0 = (static_cast<float>(cur->h) - ph) * 0.5f;
        const float px1 = px0 + pw, py1 = py0 + ph;

        auto px = [&](int x, int y, int c) {
            return static_cast<int>(cur->rgba[(static_cast<size_t>(y) * cur->w + x) * 4 + c]);
        };
        auto bx = [&](int x, int y, int c) {
            return static_cast<int>(base->rgba[(static_cast<size_t>(y) * base->w + x) * 4 + c]);
        };

        // Scrim evidence: outside the panel, current must equal the baseline
        // darkened by the uniform scrim blend (scrim over everything).
        static const float kScrimPts[][2] = {
            {0.08f, 0.10f}, {0.92f, 0.10f}, {0.08f, 0.90f}, {0.92f, 0.90f},
            {0.50f, 0.06f},
        };
        int scrim_ok = 0;
        for (const auto& p : kScrimPts) {
            const int x = static_cast<int>(p[0] * static_cast<float>(cur->w));
            const int y = static_cast<int>(p[1] * static_cast<float>(cur->h));
            if (x >= px0 && x < px1 && y >= py0 && y < py1) {
                return fail_step_pair(
                    "scrim sample lands inside the panel rect (geometry mismatch)",
                    *cur, *base);
            }
            bool ok = true;
            for (int c = 0; c < 3; ++c) {
                const float expected =
                    std::lround(static_cast<float>(bx(x, y, c)) * keep);
                if (std::abs(px(x, y, c) - static_cast<int>(expected)) > 8) ok = false;
            }
            if (ok) ++scrim_ok;
        }

        // Panel evidence: panel-local sample points must stay at panel-surface
        // brightness (panel drawn over the scrim), i.e. above the midpoint
        // between the panel color and the same panel darkened by the scrim.
        static const float kPanelPts[][2] = {
            {40.0f, 140.0f}, {400.0f, 30.0f}, {300.0f, 196.0f}, {220.0f, 105.0f},
        };
        int panel_ok = 0;
        for (const auto& p : kPanelPts) {
            if (p[0] >= pw || p[1] >= ph) {
                return fail_step_pair(
                    "panel sample outside the configured panel size", *cur, *base);
            }
            const int x = static_cast<int>(px0 + p[0]);
            const int y = static_cast<int>(py0 + p[1]);
            bool ok = true;
            const float surf[3] = {
                static_cast<float>(th.panel.r),
                static_cast<float>(th.panel.g),
                static_cast<float>(th.panel.b),
            };
            for (int c = 0; c < 3; ++c) {
                const float mid = surf[c] * (1.0f + keep) * 0.5f;
                if (static_cast<float>(px(x, y, c)) < mid - 2.0f) ok = false;
            }
            if (ok) ++panel_ok;
        }

        char buf[160];
        std::snprintf(buf, sizeof(buf), "scrim %d/5, panel %d/4", scrim_ok, panel_ok);
        if (scrim_ok != 5 || panel_ok != 4) {
            return fail_step_pair(buf, *cur, *base);
        }
        pass_step(buf);
        return true;
    }

    // check=focus|outside_dialog
    if (!cfg_.focus_state) {
        fail_step("no focus-state provider configured");
        return false;
    }
    const int st = cfg_.focus_state();
    if (st == 2) {
        fail_step("focus is inside the dialog subtree (lingering)");
        return false;
    }
    pass_step(st == 0 ? "focus: none" : "focus: outside dialog");
    return true;
}

int Runner::run(const std::vector<Step>& steps) {
    step_total_ = static_cast<int>(steps.size());
    if (!wait_running()) return 2;

    for (size_t i = 0; i < steps.size(); ++i) {
        const Step& s = steps[i];
        step_index_ = static_cast<int>(i) + 1;
        current_raw_ = s.raw;
        bool ok = true;
        switch (s.kind) {
            case StepKind::Time:
                ok = wait_virtual(s.t);
                if (ok) pass_step("");
                break;
            case StepKind::Input:
                ok = do_input(s);
                if (ok) pass_step("");
                break;
            case StepKind::Sync:
                ok = do_sync(s);
                if (ok) pass_step("");
                break;
            case StepKind::CaptureStep:
                ok = do_capture(s); // prints its own PASS with dimensions
                break;
            case StepKind::Check:
                ok = do_check(s); // prints its own PASS with the metric
                break;
        }
        if (!ok) {
            std::fprintf(stderr, "TIMELINE FAILED at step %d/%d\n", step_index_,
                         step_total_);
            return (s.kind == StepKind::Check) ? 1 : 2;
        }
    }
    std::printf("TIMELINE OK: %d/%d steps passed\n", step_total_, step_total_);
    std::fflush(stdout);
    return 0;
}

} // namespace

int run_timeline(Application& app, const std::string& path,
                 const TimelineConfig& cfg) {
    std::vector<Step> steps;
    std::string err;
    if (const int rc = parse_timeline(path, steps, err); rc != 0) {
        std::fprintf(stderr, "timeline parse error: %s\n", err.c_str());
        return rc;
    }
    std::printf("timeline: %s (%zu steps, fixed_dt=%.6f%s)\n", path.c_str(),
                steps.size(), static_cast<double>(cfg.fixed_dt),
                cfg.fixed_dt > 0.0f ? ", tick-exact" : ", wall-clock (not reproducible)");
    std::fflush(stdout);

    Runner runner(app, cfg);
    return runner.run(steps);
}

} // namespace mgui::demo_timeline