// MGUI demo (1080p): application-shell DockPanel (edge docking + last-child
// fill), a draggable horizontal SplitPane between the controls column and
// the content tabs, a vertical SplitPane on the Results page (image | list),
// the upgraded GridLayout (row/column spans + track weights, non-equal
// columns), FlowLayout / FormLayout / AnchorLayout, interactive controls
// (button, checkbox, slider, textbox, radio group, toggle, combobox) with
// hover/press animation, focus rings (Tab), shadows and gradients, tabs,
// menu bar, modal dialog, animated progress (drives lazy rendering),
// thread-pool stress offload with cross-thread UI invalidation, and the
// debug hotkeys (F2 bounds, F3 stats, F11 record, F12 screenshot).
//
// relayout() clamps every computed extent at 0: the Win32 window has no
// minimum size, so shrinking the client area to a few pixels must never
// produce negative widths/heights.
#include "mgui/app/application.hpp"
#include "mgui/debug/png_writer.hpp"
#include "mgui/widgets/components.hpp"
#include "mgui/widgets/controls.hpp"
#include "mgui/widgets/image_view.hpp"
#include "mgui/widgets/layouts.hpp"
#include "mgui/widgets/list_view.hpp"
#include "timeline.hpp"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <thread>
#include <vector>

using namespace mgui;
using namespace mgui::widgets;

namespace {

struct DemoState {
    std::atomic<int> click_count{0};
    std::atomic<bool> stress_running{false};
    std::atomic<bool> ui_dirty{false};
    std::atomic<int64_t> stress_result{0};
    std::atomic<double> stress_ms{0};
    std::atomic<bool> animate{false};
};

// Progress bar that oscillates while enabled. is_animating() keeps the
// application rendering without input (lazy rendering stays lazy otherwise).
class AnimatedBar : public ProgressBar {
public:
    std::function<bool()> enabled_fn;
    float dir = 1.0f;

    void on_update(float dt) override {
        if (!enabled_fn || !enabled_fn()) return;
        float v = value() + dir * dt * 0.35f;
        if (v >= 1.0f) {
            v = 1.0f;
            dir = -1.0f;
        } else if (v <= 0.0f) {
            v = 0.0f;
            dir = 1.0f;
        }
        set_value(v);
    }

    bool is_animating() const override { return enabled_fn && enabled_fn(); }
};

bool is_prime(std::int64_t n) {
    if (n < 2) return false;
    if (n % 2 == 0) return n == 2;
    for (std::int64_t d = 3; d * d <= n; d += 2) {
        if (n % d == 0) return false;
    }
    return true;
}

// Clamp a computed extent so relayout never emits negative sizes, no matter
// how small the client area gets (the window has no minimum size).
float clamp_ext(float v) { return v > 0.0f ? v : 0.0f; }

// Debug aid: verify no widget ended up with negative extents (the window can
// be dragged below any layout's ideal size). Reports to stderr.
void check_bounds(Widget& w, const std::string& path) {
    if (w.bounds().w < 0.0f || w.bounds().h < 0.0f) {
        std::fprintf(stderr, "NEGATIVE BOUNDS: %s (%s) w=%.1f h=%.1f\n",
                     path.c_str(), w.class_name().c_str(), w.bounds().w,
                     w.bounds().h);
    }
    for (const auto& c : w.children()) {
        check_bounds(*c, path + "/" + c->class_name());
    }
}

struct DemoUI {
    // Shell: DockPanel fills the client area (menu Top, status Bottom,
    // main_area is the last child and fills the remainder).
    DockPanel* dock = nullptr;
    MenuBar* menu = nullptr;
    Label* status = nullptr;
    Widget* main_area = nullptr;
    Label* title = nullptr;
    // Left/right columns separated by a draggable SplitPane handle.
    SplitPane* split = nullptr;
    bool split_sized = false; // one-shot set_sizes after first real bounds
    Panel* controls = nullptr;
    // The controls column scrolls: on short windows the rows below the fold
    // stay reachable (wheel / thumb) instead of being clipped away.
    ScrollView* controls_scroll = nullptr;
    float left_content_h = 0.0f; // content height of the last relayout pass
    Panel* results = nullptr;
    // Left panel: basic controls.
    Button* click_btn = nullptr;
    Label* click_label = nullptr;
    Checkbox* animate_cb = nullptr;
    Slider* slider = nullptr;
    Label* slider_label = nullptr;
    AnimatedBar* bar = nullptr;
    Button* stress_btn = nullptr;
    Separator* sep = nullptr;
    TextBox* name_box = nullptr;
    RadioButton* radio_a = nullptr;
    RadioButton* radio_b = nullptr;
    ToggleSwitch* toggle = nullptr;
    ComboBox* combo = nullptr;
    Button* about_btn = nullptr;
    // Right panel: tabs with two pages.
    Tabs* tabs = nullptr;
    Widget* page_results = nullptr;
    Widget* page_layouts = nullptr;
    // Results page (inside a ScrollView: short pages scroll instead of the
    // split pane being laid out on top of the help rows).
    ScrollView* page_scroll = nullptr;
    float page_content_h = 0.0f;
    Label* result_label = nullptr;
    Label* help1 = nullptr;
    Label* help2 = nullptr;
    Label* help3 = nullptr;
    SplitPane* res_split = nullptr; // vertical: image pane | list pane
    bool res_split_sized = false;
    Panel* image_panel = nullptr;
    Panel* list_panel = nullptr;
    Label* image_caption = nullptr;
    ImageView* image_view = nullptr;
    ListView* list = nullptr;
    // Layouts page.
    Label* grid_title = nullptr;
    Label* flow_title = nullptr;
    Label* form_title = nullptr;
    Label* anchor_title = nullptr;
    GridLayout* grid = nullptr;
    FlowLayout* flow = nullptr;
    FormLayout* form = nullptr;
    AnchorLayout* anchors = nullptr;
    Button* anchor_fill = nullptr;
    Button* anchor_right = nullptr;
    Dialog* about = nullptr;
};

void relayout(DemoUI& ui, float w, float h) {
    w = clamp_ext(w);
    h = clamp_ext(h);

    // ---- Shell: DockPanel fills the client area ----
    // menu docks Top, status docks Bottom, main_area is the last child and
    // fills whatever remains (WPF LastChildFill).
    ui.dock->set_bounds(0, 0, w, h);
    ui.dock->layout_children(); // fresh main_area bounds for this pass

    const float mw = ui.main_area->bounds().w;
    const float mh = ui.main_area->bounds().h;
    ui.title->set_bounds(24, 10, clamp_ext(mw - 48), 30);

    // ---- Horizontal SplitPane: controls | tabs ----
    ui.split->set_bounds(16, 48, clamp_ext(mw - 32), clamp_ext(mh - 64));
    // Desired extents must be applied once the pane has real bounds: with
    // zero-size bounds set_sizes would shrink-to-fit everything to 0.
    if (!ui.split_sized) {
        ui.split_sized = true;
        // Weights first: set_sizes triggers an immediate relayout, so the
        // stretch factors must already be in place when it runs.
        ui.split->set_stretch(0, 0.0f); // left column keeps its size...
        ui.split->set_stretch(1, 1.0f); // ...right column takes the surplus
        ui.split->set_sizes({430.0f, 430.0f});
    }
    ui.split->layout_children(); // fresh bounds for the two panels

    // Left panel: the controls live inside a ScrollView, so on short windows
    // the rows below the fold stay reachable (wheel / thumb) instead of being
    // clipped away. Rows are placed above the current scroll offset; a stale
    // offset (panel or content shrank since the last pass) is re-clamped
    // first so the thumb and the children stay in sync.
    const float cpw = ui.controls->bounds().w;
    const float cph = ui.controls->bounds().h;
    ui.controls_scroll->set_bounds(0, 0, cpw, cph);
    ui.controls_scroll->set_scroll_y(std::min(ui.controls_scroll->scroll_offset(),
                                              std::max(0.0f, ui.left_content_h - cph)));
    const float sy = ui.controls_scroll->scroll_offset();
    float lw = clamp_ext(cpw - 40.0f);
    // Narrow column: the symmetric 20px side margins leave 92.7px in a
    // 620px-wide panel, but "Volume: 40%" measures 105px through the baked
    // atlas and "Option A" needs 99px with its circle + gap -- short,
    // complete labels got ellipsized for want of 12px. Narrow mode reclaims
    // the margins: 12px left (the panel title's indent) and 8px right (the
    // ScrollView thumb band sits at right-8..right-4, so rows stop short of
    // it). Genuinely long captions ("Animate progress ...", 325px) still
    // ellipsize against the reclaimed width.
    const bool narrow = lw < 210.0f;
    const float lx = narrow ? 12.0f : 20.0f;
    if (narrow) lw = clamp_ext(cpw - 20.0f);
    float ly = 46 - sy;
    ui.click_btn->set_bounds(lx, ly, lw, 40);
    ly += 46;
    ui.click_label->set_bounds(lx, ly, lw, 24);
    ly += 30;
    ui.animate_cb->set_bounds(lx, ly, lw, 28);
    ly += 38;
    // Add order is label-then-slider: the rendered top-to-bottom order has
    // to match it (a slider drawn above its own caption read as a bug).
    ui.slider_label->set_bounds(lx, ly, lw, 24);
    ly += 30;
    ui.slider->set_bounds(lx, ly, lw, 28);
    ly += 34;
    ui.bar->set_bounds(lx, ly, lw, 16);
    ly += 26;
    ui.stress_btn->set_bounds(lx, ly, lw, 40);
    ly += 52;
    ui.sep->set_bounds(lx, ly, lw, 8);
    ly += 20;
    ui.name_box->set_bounds(lx, ly, lw, 30);
    ly += 40;
    if (!narrow) {
        ui.radio_a->set_bounds(lx, ly, clamp_ext(lw * 0.45f), 24);
        ui.radio_b->set_bounds(lx + clamp_ext(lw * 0.5f), ly,
                               clamp_ext(lw * 0.45f), 24);
        ly += 34;
    } else {
        // Narrow column: two "Option x" labels (73px each with the circle +
        // gap = 99px) cannot share one ~46px half-row slot -- their glyphs
        // interleave. Stack them, each spanning the reclaimed column width
        // (112.7px at a 620px panel), where circle + label fits in full.
        ui.radio_a->set_bounds(lx, ly, lw, 24);
        ui.radio_b->set_bounds(lx, ly + 28, lw, 24);
        ly += 62;
    }
    ui.toggle->set_bounds(lx, ly, 60, 28);
    ly += 38;
    ui.combo->set_bounds(lx, ly, clamp_ext(std::min(lw, 220.0f)), 30);
    ly += 44;
    ui.about_btn->set_bounds(lx, ly, lw, 36);
    ly += 48;
    ui.controls_scroll->set_content_height(ly);
    ui.left_content_h = ly;

    // Right panel: tabs fill the panel; pages are laid out by Tabs.
    const float rw = clamp_ext(ui.results->bounds().w - 24.0f);
    const float page_h =
        clamp_ext(clamp_ext(ui.results->bounds().h - 52.0f) - Tabs::kBarHeight);
    ui.tabs->set_bounds(12, 40, rw, clamp_ext(ui.results->bounds().h - 52.0f));

    // Results page: the rows live inside a ScrollView. The split pane keeps
    // a usable minimum height; on pages too short for help rows + pane the
    // page scrolls instead of the pane being laid out on top of the rows
    // (which made help2/help3 invisible).
    const float ppw = ui.page_results->bounds().w;
    const float pph = ui.page_results->bounds().h;
    ui.page_scroll->set_bounds(0, 0, ppw, pph);
    ui.page_scroll->set_scroll_y(
        std::min(ui.page_scroll->scroll_offset(),
                 std::max(0.0f, ui.page_content_h - pph)));
    const float py = ui.page_scroll->scroll_offset();

    // Results page (scroll-local; the tab bar sits above the page origin).
    ui.result_label->set_bounds(16, 12 - py, clamp_ext(rw - 32), 28);
    ui.help1->set_bounds(16, 48 - py, clamp_ext(rw - 32), 22);
    ui.help2->set_bounds(16, 74 - py, clamp_ext(rw - 32), 22);
    ui.help3->set_bounds(16, 100 - py, clamp_ext(rw - 32), 22);

    // Vertical SplitPane: image pane on top, list pane below. The pane
    // starts below the help rows and keeps a minimum height; short pages
    // scroll rather than clip the rows away.
    const float split_top = 132.0f - py;
    const float split_h = std::max(page_h - 140.0f, 240.0f);
    ui.res_split->set_bounds(16, split_top, clamp_ext(rw - 32), split_h);
    if (!ui.res_split_sized) {
        ui.res_split_sized = true;
        ui.res_split->set_stretch(0, 0.0f); // image pane keeps its size...
        ui.res_split->set_stretch(1, 1.0f); // ...list pane takes the surplus
        ui.res_split->set_sizes({340.0f, 340.0f});
    }
    ui.res_split->layout_children();
    ui.page_scroll->set_content_height(132.0f + split_h + 8.0f);
    ui.page_content_h = 132.0f + split_h + 8.0f;

    // Image pane (panel-local; the panel title occupies the top strip).
    const float iw = ui.image_panel->bounds().w;
    const float ih = ui.image_panel->bounds().h;
    // Panes too short for the caption strip (drag-collapsed) hide the
    // caption and start the image below the title band: the image must
    // never paint over the panel header or the caption row.
    const bool img_cap = ih >= 90.0f;
    ui.image_caption->visible = img_cap;
    ui.image_caption->set_bounds(12, 36, clamp_ext(iw - 24), 22);
    ui.image_view->set_bounds(12, img_cap ? 64.0f : 34.0f, clamp_ext(iw - 24),
                              clamp_ext(ih - (img_cap ? 76.0f : 42.0f)));

    // List pane: same rule -- on collapsed panes the list still starts
    // below the title band so the panel header stays visible.
    const float lw2 = ui.list_panel->bounds().w;
    const float lh2 = ui.list_panel->bounds().h;
    const bool list_cap = lh2 >= 90.0f;
    ui.list->set_bounds(8, list_cap ? 38.0f : 34.0f, clamp_ext(lw2 - 16),
                        clamp_ext(lh2 - (list_cap ? 46.0f : 42.0f)));

    // Layouts page.
    ui.grid_title->set_bounds(16, 10, clamp_ext(rw - 32), 24);
    ui.grid->set_bounds(16, 40, clamp_ext(rw - 32), 250);
    ui.flow_title->set_bounds(16, 306, clamp_ext(rw - 32), 24);
    ui.flow->set_bounds(16, 336, clamp_ext(rw - 32), 72);
    ui.form_title->set_bounds(16, 424, clamp_ext(rw - 32), 24);
    ui.form->set_bounds(16, 454, clamp_ext(rw - 32), 110);
    // AnchorLayout strip pinned near the page bottom.
    ui.anchor_title->set_bounds(16, clamp_ext(page_h - 108),
                                clamp_ext(rw - 32), 24);
    ui.anchors->set_bounds(16, clamp_ext(page_h - 78), clamp_ext(rw - 32), 60);
    ui.anchor_fill->set_bounds(0, 0, 120, 30);
    ui.anchor_right->set_bounds(0, 0, 120, 30);

    // Modal dialog covers the whole client area; its panel is centered.
    ui.about->set_bounds(0, 0, w, h);
}

} // namespace

int main(int argc, char** argv) {
    // argv:
    //   --timeline=<path>   scripted visual regression (DSL in
    //                       examples/timeline.hpp, script in
    //                       examples/timelines/*.tl). The runner injects
    //                       input, captures pixels and evaluates checks on
    //                       its own thread; a failing check writes the frame
    //                       PNG + diff mask to build/visual_fail/ and the
    //                       process exits non-zero.
    //   --fixed-dt=<sec>    virtual clock: the UI loop feeds update() this
    //                       exact dt instead of the wall-clock delta, so
    //                       animation phases are a pure function of the
    //                       update count (reproducible). Without the flag
    //                       the demo keeps wall-clock behavior.
    std::string timeline_path;
    double fixed_dt = 0.0;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg.rfind("--timeline=", 0) == 0) {
            timeline_path = arg.substr(11);
            if (timeline_path.empty()) {
                std::fprintf(stderr, "--timeline= needs a path\n");
                return 2;
            }
        } else if (arg.rfind("--fixed-dt=", 0) == 0) {
            char* end = nullptr;
            fixed_dt = std::strtod(arg.c_str() + 11, &end);
            if (!end || *end != '\0' || !(fixed_dt > 0.0)) {
                std::fprintf(stderr, "invalid --fixed-dt value: %s\n",
                             arg.c_str() + 11);
                return 2;
            }
        } else {
            std::fprintf(stderr, "unknown argument: %s\n"
                             "usage: mgui_demo [--timeline=<path>] "
                             "[--fixed-dt=<seconds>]\n",
                         arg.c_str());
            return 2;
        }
    }

    AppConfig cfg;
    cfg.title = L"MGUI Demo — lock-free work-stealing OpenGL GUI (1080p)";
    cfg.width = 1920; // 1080p client area (WindowConfig is client-area size)
    cfg.height = 1080;

    // Optional light theme at startup. There is deliberately no runtime
    // theme API (Application::theme() is fixed at init and read by the
    // render thread), so the demo has no theme toggle button.
    char light_env[8] = {};
    GetEnvironmentVariableA("MGUI_DEMO_LIGHT", light_env, sizeof(light_env));
    cfg.light_theme = (light_env[0] == '1');

    Application app(cfg);
    if (!app.init()) {
        MessageBoxW(nullptr, L"MGUI failed to initialize (window/OpenGL).",
                    L"MGUI", MB_OK | MB_ICONERROR);
        return 1;
    }
    if (fixed_dt > 0.0) app.set_fixed_dt(static_cast<float>(fixed_dt));

    DemoState state;
    DemoUI ui;
    auto& root = app.root();
    root.set_id("root");

    auto open_about = [&] {
        ui.about->visible = true;
        root.open_modal(ui.about);
        app.invalidate();
    };

    // ---- Shell: DockPanel (edge docking + last-child fill) ----
    ui.dock = root.add_child<DockPanel>();

    ui.menu = ui.dock->add_child<MenuBar>();
    ui.menu->add_menu("File", {
        {"About...", open_about},
        {"Exit", [&] { app.stop(); }},
    });
    ui.menu->add_menu("Help", {
        {"About MGUI", open_about},
    });
    ui.dock->set_dock(ui.menu, DockPanel::Dock::Top);
    ui.dock->set_dock_extent(ui.menu, MenuBar::kBarHeight);

    ui.status = ui.dock->add_child<Label>(
        "Ready — drag the splitter handles · Tab cycles focus · "
        "F2 bounds  F3 stats  F11 record  F12 screenshot",
        TextAlign::Left);
    ui.dock->set_dock(ui.status, DockPanel::Dock::Bottom);
    ui.dock->set_dock_extent(ui.status, 30.0f);

    // Last child, no dock registration: fills the remaining rect.
    ui.main_area = ui.dock->add_child<Widget>();

    ui.title = ui.main_area->add_child<Label>(
        "MGUI Demo — 1080p style & layout showcase", TextAlign::Left);

    // ---- Horizontal SplitPane: controls | tabs (draggable divider) ----
    ui.split = ui.main_area->add_child<SplitPane>();
    ui.split->tooltip = "Drag the divider to resize the columns.";
    ui.controls = ui.split->add_child<Panel>("Controls");
    // The control rows live inside a ScrollView (fills the panel): short
    // windows scroll them into reach instead of clipping them away.
    ui.controls_scroll = ui.controls->add_child<ScrollView>();
    ui.results = ui.split->add_child<Panel>("Components & Layouts");

    // ---- Left panel: basic controls ----
    ui.click_btn = ui.controls_scroll->add_child<Button>("Click me", [&] {
        int c = state.click_count.fetch_add(1) + 1;
        char buf[64];
        std::snprintf(buf, sizeof(buf), "Clicks: %d", c);
        ui.click_label->set_text(buf);
    });

    ui.click_label =
        ui.controls_scroll->add_child<Label>("Clicks: 0", TextAlign::Left);

    ui.animate_cb = ui.controls_scroll->add_child<Checkbox>(
        "Animate progress (continuous rendering)", false,
        [&state](bool v) { state.animate.store(v); });

    ui.slider_label =
        ui.controls_scroll->add_child<Label>("Volume: 40%", TextAlign::Left);
    ui.slider = ui.controls_scroll->add_child<Slider>(0.4f, [&ui](float v) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "Volume: %.0f%%", v * 100.0f);
        ui.slider_label->set_text(buf);
    });

    ui.bar = ui.controls_scroll->add_child<AnimatedBar>();
    ui.bar->enabled_fn = [&state] { return state.animate.load(); };

    ui.stress_btn =
        ui.controls_scroll->add_child<Button>("Stress thread pool", [&] {
        if (state.stress_running.load()) return;
        state.stress_running.store(true);
        state.ui_dirty.store(true);

        constexpr std::int64_t kN = 300000;
        constexpr int kChunks = 16;
        const std::int64_t chunk = kN / kChunks;

        auto counter = std::make_shared<std::atomic<std::int64_t>>(0);
        auto done = std::make_shared<std::atomic<int>>(0);
        auto t0 = std::make_shared<std::chrono::steady_clock::time_point>(
            std::chrono::steady_clock::now());

        for (int c = 0; c < kChunks; ++c) {
            const std::int64_t lo = c * chunk;
            const std::int64_t hi = (c == kChunks - 1) ? kN : lo + chunk;
            // Fire-and-forget chunks; the last one to finish finalizes.
            // No thread ever blocks on another task (pool contract).
            app.pool().submit([lo, hi, counter, done, t0, &app, &state] {
                for (std::int64_t i = lo; i < hi; ++i) {
                    if (is_prime(i)) counter->fetch_add(1, std::memory_order_relaxed);
                }
                if (done->fetch_add(1) + 1 == kChunks) {
                    double ms = std::chrono::duration<double, std::milli>(
                                    std::chrono::steady_clock::now() - *t0)
                                    .count();
                    state.stress_result.store(counter->load());
                    state.stress_ms.store(ms);
                    state.stress_running.store(false);
                    state.ui_dirty.store(true);
                    app.invalidate(); // wake the UI from a pool thread
                }
            });
        }
    });

    // ---- Left panel: new components ----
    ui.sep = ui.controls_scroll->add_child<Separator>();

    ui.name_box =
        ui.controls_scroll->add_child<TextBox>("Type your name...", nullptr);
    ui.name_box->focusable = true;

    ui.radio_a = ui.controls_scroll->add_child<RadioButton>("Option A", "demo");
    ui.radio_b = ui.controls_scroll->add_child<RadioButton>("Option B", "demo");
    ui.radio_a->set_checked(true);

    ui.toggle = ui.controls_scroll->add_child<ToggleSwitch>(false, nullptr);

    const std::vector<std::string> sizes{"Small", "Medium", "Large"};
    ui.combo = ui.controls_scroll->add_child<ComboBox>(sizes, nullptr);

    ui.about_btn =
        ui.controls_scroll->add_child<Button>("Show dialog (modal)", open_about);

    // ---- Right panel: tabs with two pages ----
    const std::vector<std::string> tab_titles{"Results", "Layouts"};
    ui.tabs = ui.results->add_child<Tabs>(tab_titles);

    ui.page_results = ui.tabs->add_child<Widget>();
    // The page content scrolls: on short pages the help rows and the split
    // pane cannot both fit, so the page scrolls instead of overlapping.
    ui.page_scroll = ui.page_results->add_child<ScrollView>();
    ui.result_label =
        ui.page_scroll->add_child<Label>("Idle.", TextAlign::Left);
    ui.help1 = ui.page_scroll->add_child<Label>(
        "F12 screenshot   F11 record   F3 stats   F2 widget bounds",
        TextAlign::Left);
    ui.help2 = ui.page_scroll->add_child<Label>(
        "Hover/press animations · focus rings via Tab · shadows & gradients · "
        "drag the splitter handles.",
        TextAlign::Left);
    ui.help3 = ui.page_scroll->add_child<Label>(
        "Frames render lazily: idle UI costs ~0% CPU.", TextAlign::Left);

    // Vertical SplitPane: image pane above the list pane; drag the handle
    // to trade vertical space (QSplitter model, collapsible panes).
    ui.res_split = ui.page_scroll->add_child<SplitPane>(
        SplitPane::Orientation::Vertical);
    ui.res_split->tooltip = "Drag vertically to resize the image / list panes.";
    ui.image_panel = ui.res_split->add_child<Panel>(
        "ImageView — runtime-generated PNG");
    ui.list_panel = ui.res_split->add_child<Panel>(
        "ListView — 40 rows, wheel or thumb scrolls");

    // ---- Layouts page ----
    ui.page_layouts = ui.tabs->add_child<Widget>();

    // GridLayout: spans + track weights. Row 0 is a header spanning all
    // three columns; the first column spans rows 1-2. Column weights
    // 1:2:2 make the columns non-equal.
    ui.grid_title = ui.page_layouts->add_child<Label>(
        "GridLayout — col_span / row_span + track weights (columns 1 : 2 : 2)",
        TextAlign::Left);
    ui.grid = ui.page_layouts->add_child<GridLayout>(3, 3);
    ui.grid->set_spacing(10, 10);
    ui.grid->set_padding(10);
    ui.grid->set_col_weight(0, 1.0f);
    ui.grid->set_col_weight(1, 2.0f);
    ui.grid->set_col_weight(2, 2.0f);
    Button* g_header = ui.grid->add_child<Button>("Header — spans 3 columns",
                                                  nullptr);
    Button* g_side = ui.grid->add_child<Button>("row_span = 2", nullptr);
    ui.grid->place(g_header, 0, 0, 1, 3); // header covers the top row
    ui.grid->place(g_side, 1, 0, 2, 1);   // sidebar covers rows 1-2
    for (const char* label : {"Cell (1,1)", "Cell (1,2)", "Cell (2,1)",
                              "Cell (2,2)"}) {
        // Auto placement fills the remaining cells row-major.
        ui.grid->add_child<Button>(label, nullptr);
    }

    // FlowLayout: chips that wrap.
    ui.flow_title = ui.page_layouts->add_child<Label>("FlowLayout — wrapping chips",
                                                      TextAlign::Left);
    ui.flow = ui.page_layouts->add_child<FlowLayout>();
    ui.flow->set_child_height(26);
    const std::pair<const char*, float> chips[] = {
        {"Chip 1", 70}, {"Chip 2", 70}, {"Chip 3", 90},
        {"Chip 4", 70}, {"Chip 5", 86}, {"Chip 6", 70},
    };
    for (const auto& [text, w] : chips) {
        Label* chip = ui.flow->add_child<Label>(text, TextAlign::Center);
        chip->set_bounds(0, 0, w, 26);
    }

    // FormLayout: aligned label column.
    ui.form_title = ui.page_layouts->add_child<Label>("FormLayout — aligned label column",
                                                      TextAlign::Left);
    ui.form = ui.page_layouts->add_child<FormLayout>();
    ui.form->set_label_width(110);
    ui.form->add_row(std::make_unique<Label>("Name"),
                     std::make_unique<TextBox>("Jane Doe"));
    ui.form->add_row(std::make_unique<Label>("Email"),
                     std::make_unique<TextBox>("jane@example.com"));

    // AnchorLayout: one stretched button, one right-aligned.
    ui.anchor_title = ui.page_layouts->add_child<Label>(
        "AnchorLayout — stretch / align", TextAlign::Left);
    ui.anchors = ui.page_layouts->add_child<AnchorLayout>();
    ui.anchor_fill = ui.anchors->add_child<Button>("Stretch", nullptr);
    ui.anchor_right = ui.anchors->add_child<Button>("Right", nullptr);
    ui.anchors->set_anchor(ui.anchor_fill,
                           AnchorSpec{.stretch_x = true, .stretch_y = true});
    ui.anchors->set_anchor(ui.anchor_right,
                           AnchorSpec{.align_x = AlignH::Right});

    // ---- Modal dialog ----
    ui.about = root.add_child<Dialog>("About MGUI");
    ui.about->set_panel_size(440, 210);
    ui.about->visible = false;
    Label* about_text = ui.about->panel()->add_child<Label>(
        "C++23 lock-free GUI toolkit.", TextAlign::Left);
    about_text->set_bounds(24, 52, 392, 28);
    Label* about_text2 = ui.about->panel()->add_child<Label>(
        "Work-stealing pool, OpenGL renderer,", TextAlign::Left);
    about_text2->set_bounds(24, 82, 392, 24);
    Label* about_text3 = ui.about->panel()->add_child<Label>(
        "lazy rendering, built-in debug tools.", TextAlign::Left);
    about_text3->set_bounds(24, 106, 392, 24);
    Button* ok = ui.about->panel()->add_child<Button>("OK", [&] {
        root.close_modal();
        ui.about->visible = false;
        app.invalidate();
    });
    ok->set_bounds(170, 156, 100, 32);
    // Enter triggers, Escape cancels (Dialog keyboard conventions).
    ui.about->set_default_button(ok);
    ui.about->set_cancel_button(ok);

    // ---- Image demo ----
    // Pattern is generated at runtime, encoded with the built-in PNG writer
    // and read back through Application::load_image -- no binary assets.
    ui.image_caption = ui.image_panel->add_child<Label>(
        "Uniform fit, generated at runtime", TextAlign::Left);
    ui.image_view = ui.image_panel->add_child<ImageView>();
    ui.image_view->set_fit(ImageView::Fit::Uniform);
    {
        constexpr int kW = 192, kH = 128;
        std::vector<uint8_t> rgba(static_cast<size_t>(kW) * kH * 4);
        for (int y = 0; y < kH; ++y) {
            for (int x = 0; x < kW; ++x) {
                uint8_t* p = rgba.data() +
                             (static_cast<size_t>(y) * kW + x) * 4;
                // Diagonal gradient + checkerboard modulation + border.
                const int g = (x + y) * 255 / (kW + kH);
                const bool check = ((x / 16) + (y / 16)) % 2 == 0;
                const int m = check ? 255 : 128;
                p[0] = static_cast<uint8_t>(g);
                p[1] = static_cast<uint8_t>((255 - g) * m / 255);
                p[2] = static_cast<uint8_t>(g * m / 255 + (check ? 0 : 60));
                p[3] = 255;
                if (x < 3 || y < 3 || x >= kW - 3 || y >= kH - 3) {
                    p[0] = p[1] = p[2] = 250; // light frame
                }
            }
        }
        const std::string png_path = "mgui_demo_image.png";
        if (debug::write_png_rgba(png_path, kW, kH, rgba)) {
            const uint32_t tex = app.load_image(png_path);
            ui.image_view->set_texture(tex, kW, kH);
            // load_image decoded the file already; don't litter the cwd.
            std::remove(png_path.c_str());
        }
        // tex == 0 (load failed): ImageView draws its placeholder instead.
    }

    // ---- List demo ----
    // Multi-column ListView with internal vertical scrolling (wheel or the
    // draggable thumb). Click selects, double click activates; both report
    // back into the results label.
    ui.list = ui.list_panel->add_child<ListView>();
    ui.list->tooltip = "Click selects, double-click activates, wheel scrolls.";
    ui.list->set_column_widths({110.0f, 120.0f});
    {
        std::vector<std::vector<std::string>> rows;
        for (int i = 0; i < 40; ++i) {
            char id[16], name[24], value[16];
            std::snprintf(id, sizeof(id), "#%03d", i);
            std::snprintf(name, sizeof(name), "Row %d", i);
            std::snprintf(value, sizeof(value), "%d", (i * 37) % 100);
            rows.push_back({id, name, value});
        }
        ui.list->set_rows(std::move(rows));
    }
    ui.list->on_select = [&ui](size_t i) {
        char buf[96];
        std::snprintf(buf, sizeof(buf), "List: selected row %zu.", i);
        ui.result_label->set_text(buf);
    };
    ui.list->on_activate = [&ui](size_t i) {
        char buf[96];
        std::snprintf(buf, sizeof(buf), "List: activated row %zu.", i);
        ui.result_label->set_text(buf);
    };

    // Per-rendered-frame hook (UI thread): relayout on resize and pull async
    // results computed on pool threads into the widget tree.
    // Drag-flicker probe snapshot (UI thread writes, probe thread reads).
    std::atomic<float> probe_x0{-1.0f}, probe_x1{-1.0f}, probe_cy{-1.0f};
    // Split-drag probe snapshots (UI thread writes, probe thread reads).
    std::atomic<float> probe_ctrl_w{-1.0f}, probe_btn_w{-1.0f};
    std::atomic<float> probe_handle_x{-1.0f}, probe_handle_y{-1.0f};
    // Size-probe snapshots: which layer goes stale after a resize.
    std::atomic<float> probe_rs_h{-1.0f}, probe_lp_h{-1.0f}, probe_lv_h{-1.0f},
        probe_page_h{-1.0f}, probe_tabs_h{-1.0f}, probe_results_h{-1.0f};
    // Wheel-probe snapshots: list center (injection point) and scroll state.
    std::atomic<float> probe_list_cx{-1.0f}, probe_list_cy{-1.0f},
        probe_list_scroll{-1.0f}, probe_list_max{-1.0f}, probe_cs_scroll{-1.0f},
        probe_ps_scroll{-1.0f}, probe_img_cx{-1.0f}, probe_img_cy{-1.0f},
        probe_cap_cx{-1.0f}, probe_cap_cy{-1.0f};
    // Tree-dump probe: set by the MGUI_DUMPTREE thread once the layout has
    // settled; on_frame walks the widget tree on the UI thread and prints it,
    // so two window sizes can be diffed to see which widgets fail to follow.
    std::atomic<bool> dump_tree{false};
    float last_w = -1.0f, last_h = -1.0f;
    // Panel bounds cache: splitter drags resize the panels without a window
    // resize, and relayout() places the inner controls from those bounds.
    float last_cw = -1.0f, last_ch = -1.0f, last_rw = -1.0f, last_rh = -1.0f;
    // Page bounds are refreshed by Tabs::layout_pages at draw time (after
    // on_frame), so relayout must also re-run when they move, or the
    // page-placed controls keep stale geometry for a whole resize.
    float last_pw = -1.0f, last_ph = -1.0f;
    // Focus snapshot for the timeline runner's check=focus: the widget tree
    // is UI-thread only, so the classification is computed here (UI thread)
    // and read atomically by the runner thread: 0 = none, 1 = focus outside
    // the dialog, 2 = focus inside the dialog subtree.
    std::atomic<int> focus_state{0};
    app.on_frame = [&] {
        Vec2 sz = app.client_size();
        const float cw0 = ui.controls->bounds().w;
        const float ch0 = ui.controls->bounds().h;
        const float rw0 = ui.results->bounds().w;
        const float rh0 = ui.results->bounds().h;
        const float pw0 = ui.page_results->bounds().w;
        const float ph0 = ui.page_results->bounds().h;
        if (sz.x != last_w || sz.y != last_h || cw0 != last_cw ||
            ch0 != last_ch || rw0 != last_rw || rh0 != last_rh ||
            pw0 != last_pw || ph0 != last_ph) {
            relayout(ui, sz.x, sz.y);
            check_bounds(root, "root"); // no negative extents at any size
            // Cache the post-relayout bounds: splitter geometry is stable
            // after a pass, so this does not retrigger every frame.
            last_w = sz.x;
            last_h = sz.y;
            last_cw = ui.controls->bounds().w;
            last_ch = ui.controls->bounds().h;
            last_rw = ui.results->bounds().w;
            last_rh = ui.results->bounds().h;
            last_pw = ui.page_results->bounds().w;
            last_ph = ui.page_results->bounds().h;
        }
        if (dump_tree.exchange(false, std::memory_order_acq_rel)) {
            // Depth-first dump of the whole tree: class name, relative bounds
            // and visibility. Diffing two sizes shows stale widgets.
            const Vec2 cs = app.client_size();
            std::printf("client %.0fx%.0f\n", cs.x, cs.y);
            std::function<void(Widget&, int)> dump = [&](Widget& w, int depth) {
                const RectF b = w.bounds();
                std::printf("%*s%s %7.1f %7.1f %7.1f %7.1f%s\n", depth * 2, "",
                            w.class_name().c_str(), b.x, b.y, b.w, b.h,
                            w.visible ? "" : "  [hidden]");
                for (auto& child : w.children()) {
                    dump(*child, depth + 1);
                }
            };
            dump(root, 0);
            std::fflush(stdout);
            app.stop();
        }
        if (probe_x0.load(std::memory_order_relaxed) < 0.0f) {
            const RectF sb = ui.slider->absolute_bounds();
            probe_x0.store(sb.x);
            probe_x1.store(sb.right());
            probe_cy.store(sb.center_y());
        }
        probe_ctrl_w.store(ui.controls->bounds().w);
        probe_btn_w.store(ui.click_btn->bounds().w);
        probe_rs_h.store(ui.res_split->bounds().h);
        probe_lp_h.store(ui.list_panel->bounds().h);
        probe_lv_h.store(ui.list->bounds().h);
        probe_page_h.store(ui.page_results->bounds().h);
        probe_tabs_h.store(ui.tabs->bounds().h);
        probe_results_h.store(ui.results->bounds().h);
        {
            const RectF lb = ui.list->absolute_bounds();
            probe_list_cx.store(lb.center_x());
            probe_list_cy.store(lb.center_y());
            probe_list_scroll.store(ui.list->scroll_offset());
            probe_list_max.store(std::max(
                0.0f, static_cast<float>(ui.list->item_count()) *
                          ListView::kDefaultRowHeight - lb.h));
            probe_cs_scroll.store(ui.controls_scroll->scroll_offset());
            probe_ps_scroll.store(ui.page_scroll->scroll_offset());
            const RectF ib = ui.image_panel->absolute_bounds();
            // 25% across the image panel: blank area left of a centered
            // image (the uniform-fit image occupies the middle).
            probe_img_cx.store(ib.x + ib.w * 0.25f);
            probe_img_cy.store(ib.center_y());
            const RectF lb2 = ui.list_panel->absolute_bounds();
            probe_cap_cx.store(lb2.center_x());
            probe_cap_cy.store(lb2.y + 10.0f);
        }
        if (probe_handle_x.load(std::memory_order_relaxed) < 0.0f &&
            ui.split_sized) {
            const RectF sb = ui.split->absolute_bounds();
            probe_handle_x.store(sb.x + ui.split->sizes()[0] + 4.0f);
            probe_handle_y.store(sb.y + sb.h * 0.5f);
        }
        if (state.ui_dirty.exchange(false)) {
            char buf[192];
            if (state.stress_running.load()) {
                std::snprintf(buf, sizeof(buf), "Computing primes in [0, 300000)...");
            } else {
                std::snprintf(buf, sizeof(buf),
                              "Primes in [0,300000): %lld  |  %.1f ms  |  %u pool workers",
                              static_cast<long long>(state.stress_result.load()),
                              state.stress_ms.load(), app.pool().size());
            }
            ui.result_label->set_text(buf);
            ui.status->set_text(buf);
        }
        Widget* f = root.focused_widget();
        int st = 0;
        if (f) {
            bool in_dialog = false;
            for (Widget* w = f; w; w = w->parent) {
                if (w == ui.about) {
                    in_dialog = true;
                    break;
                }
            }
            st = in_dialog ? 2 : 1;
        }
        focus_state.store(st, std::memory_order_release);
    };

    // Scripted capture for automated verification / CI:
    //   set MGUI_DEMO_SHOT=path.png  -> capture after 2.5s and exit.
    //   set MGUI_DEMO_TAB=1          -> start on the Layouts tab.
    //   set MGUI_DEMO_DIALOG=1       -> open the modal dialog at startup.
    //   set MGUI_DEMO_SHRINK=WxH     -> resize the client area to WxH after
    //       1.2s (before the capture above) to exercise the clamp-at-minimum
    //       path; relayout reports negative extents on stderr if any.
    char shot_path[512] = {};
    GetEnvironmentVariableA("MGUI_DEMO_SHOT", shot_path, sizeof(shot_path));
    char tab_env[8] = {};
    GetEnvironmentVariableA("MGUI_DEMO_TAB", tab_env, sizeof(tab_env));
    if (tab_env[0] == '1') ui.tabs->set_active(1);
    char dialog_env[8] = {};
    GetEnvironmentVariableA("MGUI_DEMO_DIALOG", dialog_env, sizeof(dialog_env));
    if (dialog_env[0] == '1') open_about();
    if (shot_path[0] != '\0') {
        std::thread([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(2500));
            app.debug().request_screenshot(shot_path);
            app.invalidate();
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            app.stop();
        }).detach();
    }
    char shrink_env[32] = {};
    GetEnvironmentVariableA("MGUI_DEMO_SHRINK", shrink_env, sizeof(shrink_env));
    // Parse "WxH" (strtol, not the MSVC-deprecated sscanf).
    int shrink_w = 0, shrink_h = 0;
    bool shrink_ok = false;
    {
        char* end = nullptr;
        const long w = std::strtol(shrink_env, &end, 10);
        if (end && *end == 'x') {
            const long h = std::strtol(end + 1, &end, 10);
            shrink_w = static_cast<int>(w);
            shrink_h = static_cast<int>(h);
            shrink_ok = w > 0 && h > 0 && *end == '\0';
        }
    }
    if (shrink_ok) {
        std::thread([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(1200));
            HWND hwnd = FindWindowW(nullptr, cfg.title.c_str());
            if (!hwnd) return;
            RECT rc{0, 0, shrink_w, shrink_h};
            AdjustWindowRectEx(&rc, GetWindowLongW(hwnd, GWL_STYLE), FALSE, 0);
            SetWindowPos(hwnd, nullptr, 0, 0, rc.right - rc.left,
                         rc.bottom - rc.top, SWP_NOMOVE | SWP_NOZORDER);
        }).detach();
    }

    // Scripted visual regression (--timeline=<path>): the runner drives the
    // demo from its own thread (input injection, pixel grabs, checks) and
    // the app is stopped when the timeline finishes or fails. The wait for
    // the UI loop below guarantees app.stop() can never be lost before
    // run() starts.
    int timeline_rc = 0;
    std::thread timeline_thread;
    if (!timeline_path.empty()) {
        // Hard guarantee: real OS mouse messages (WM_MOUSEMOVE,
        // WM_LBUTTONDOWN/UP, wheel) are dropped in the window wndproc and
        // never enter the event queue -- only the timeline-injected events
        // (debug().inject) can drive the UI. A stray real cursor moving
        // over the window during the run can no longer close a just-opened
        // popup or perturb hover state under test.
        app.set_block_os_mouse(true);
        // Belt-and-braces: also park the real OS cursor off-screen, so the
        // OS itself has no hover target inside the window.
        SetCursorPos(-32000, -32000);
        timeline_thread = std::thread([&] {
            // Wait until the UI loop is actually running so app.stop() can
            // never be lost before run() starts.
            while (app.ui_update_count() == 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            // The config lives in THIS thread's frame: main proceeds to
            // app.run() while the timeline runs, so a config declared in
            // main's scope would dangle (stack-use-after-scope -- caught by
            // ASan). fixed_dt / timeline_path / focus_state live in main's
            // frame, which stays alive until run() returns -- and run()
            // only returns after app.stop() below.
            demo_timeline::TimelineConfig tl_cfg;
            tl_cfg.fixed_dt = static_cast<float>(fixed_dt);
            tl_cfg.focus_state = [&] {
                return focus_state.load(std::memory_order_acquire);
            };
            // Keep in sync with ui.about->set_panel_size(440, 210) above.
            tl_cfg.dialog_panel_w = 440.0f;
            tl_cfg.dialog_panel_h = 210.0f;
            timeline_rc = demo_timeline::run_timeline(app, timeline_path, tl_cfg);
            app.stop();
        });
    }

    // Drag-flicker probe (MGUI_DRAGPROBE=<dir>): after arming, capture the
    // back buffer once per rendered frame across an injected slider drag and
    // print per-frame change counts inside/outside the slider band; PNGs are
    // dumped for review. band_changed > 0 while quiescent (after Up) means
    // something flickers at rest; outside-band changes mean collateral.
    // Size probe (MGUI_SIZEPROBE=1): after the startup resize (MGUI_DEMO_SHRINK)
    // settles, print the bounds chain page -> res_split -> list_panel -> list
    // to see which layer fails to follow.
    // Tree dump (MGUI_DUMPTREE=<ms>): wait this long after startup (so an
    // optional MGUI_DEMO_SHRINK has settled), then dump the widget tree.
    char treeprobe[16] = {};
    GetEnvironmentVariableA("MGUI_DUMPTREE", treeprobe, sizeof(treeprobe));
    if (treeprobe[0] != '\0') {
        const int tree_delay =
            std::max(0, static_cast<int>(std::strtol(treeprobe, nullptr, 10)));
        // tree_delay lives in this block's scope: capture by VALUE or the
        // thread would dangle once the block ends (its stack slot gets
        // reused by the probes below).
        std::thread([&, tree_delay] {
            std::this_thread::sleep_for(std::chrono::milliseconds(tree_delay));
            dump_tree.store(true, std::memory_order_release);
        }).detach();
    }

    // Wheel probe (MGUI_WHEELPROBE=1): inject one Scroll event at the list
    // center after startup (optionally after MGUI_DEMO_SHRINK) and print the
    // list scroll state, to tell "wheel dead" from "wheel scrolls nothing".
    char wheelprobe[16] = {};
    GetEnvironmentVariableA("MGUI_WHEELPROBE", wheelprobe, sizeof(wheelprobe));
    if (wheelprobe[0] == '1') {
        std::thread([&] {
            // Wait past the MGUI_DEMO_SHRINK resize (1.2 s) so the probe can
            // compare first-launch vs post-resize wheel behaviour.
            std::this_thread::sleep_for(std::chrono::milliseconds(1500));
            for (int i = 0; i < 200 && probe_list_cx.load() < 0.0f; ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            std::printf(
                "wheel-probe pre: scroll=%.1f max=%.1f center=(%.0f,%.0f) "
                "cs=%.1f ps=%.1f\n",
                probe_list_scroll.load(), probe_list_max.load(),
                probe_list_cx.load(), probe_list_cy.load(),
                probe_cs_scroll.load(), probe_ps_scroll.load());
            // One injected Scroll per point; the deltas tell which scroll
            // surface consumes the wheel at each spot (list vs page vs none).
            auto inject_at = [&](float x, float y, const char* tag) {
                InputEvent ev;
                ev.kind = InputEvent::Kind::Mouse;
                ev.mouse.type = MouseEventType::Scroll;
                ev.mouse.button = MouseButton::Left;
                ev.mouse.pos = Vec2(x, y);
                ev.mouse.scroll_delta = -1.0f; // down
                app.debug().inject(ev);
                std::this_thread::sleep_for(std::chrono::milliseconds(150));
                std::printf(
                    "wheel-probe %s @(%.0f,%.0f): list=%.1f cs=%.1f ps=%.1f\n",
                    tag, x, y, probe_list_scroll.load(),
                    probe_cs_scroll.load(), probe_ps_scroll.load());
            };
            inject_at(probe_list_cx.load(), probe_list_cy.load(), "list-rows");
            inject_at(probe_img_cx.load(), probe_img_cy.load(),
                      "image-blank-left");
            inject_at(probe_cap_cx.load(), probe_cap_cy.load(), "list-caption");
            app.stop();
        }).detach();
    }

    char sizeprobe[16] = {};
    GetEnvironmentVariableA("MGUI_SIZEPROBE", sizeprobe, sizeof(sizeprobe));
    if (sizeprobe[0] == '1') {
        std::thread([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(1500));
            std::printf(
                "size-probe results_h=%.1f tabs_h=%.1f page_h=%.1f "
                "res_split_h=%.1f list_panel_h=%.1f list_h=%.1f\n",
                probe_results_h.load(), probe_tabs_h.load(),
                probe_page_h.load(), probe_rs_h.load(), probe_lp_h.load(),
                probe_lv_h.load());
            app.stop();
        }).detach();
    }

    // Split-drag probe (MGUI_SPLITPROBE=1): inject a drag on the horizontal
    // splitter handle through the framework queue and verify the panels AND
    // the inner controls re-layout (relayout() must re-run on panel-bounds
    // change, not only on window resize).
    char splitprobe[16] = {};
    GetEnvironmentVariableA("MGUI_SPLITPROBE", splitprobe, sizeof(splitprobe));
    if (splitprobe[0] == '1') {
        std::thread([&] {
            for (int w = 0; w < 300 && probe_ctrl_w.load() < 0.0f; ++w) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            const float hx = probe_handle_x.load();
            const float hy = probe_handle_y.load();
            const float w0 = probe_ctrl_w.load();
            const float b0 = probe_btn_w.load();
            if (hx < 0.0f || w0 < 0.0f) {
                std::printf("split-probe: not armed\n");
                app.stop();
                return;
            }
            InputEvent ev;
            ev.kind = InputEvent::Kind::Mouse;
            ev.mouse.type = MouseEventType::Down;
            ev.mouse.button = MouseButton::Left;
            ev.mouse.pos = {hx, hy};
            app.debug().inject(ev);
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            ev.mouse.type = MouseEventType::Move;
            ev.mouse.pos = {hx - 160.0f, hy};
            app.debug().inject(ev);
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            ev.mouse.type = MouseEventType::Up;
            ev.mouse.pos = {hx - 160.0f, hy};
            app.debug().inject(ev);
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
            const float w1 = probe_ctrl_w.load();
            const float b1 = probe_btn_w.load();
            std::printf("split-probe ctrl_w %.1f -> %.1f | btn_w %.1f -> %.1f\n",
                        w0, w1, b0, b1);
            app.stop();
        }).detach();
    }

    char dragprobe[512] = {};
    GetEnvironmentVariableA("MGUI_DRAGPROBE", dragprobe, sizeof(dragprobe));
    if (dragprobe[0] != '\0') {
        // Hardcoded for the flicker investigation: env-var-derived and
        // literal std::string buffers were both observed overwritten, so
        // build the path in static storage instead (rules heap out).
        static const char kOutDir[] =
            "C:/Users/15796/AppData/Local/Temp/mgui_flicker/run4";
        std::thread([&] {
            for (int w = 0; w < 300 && probe_x0.load() < 0.0f; ++w) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            if (probe_x0.load() < 0.0f) return;
            const float x0 = probe_x0.load();
            const float x1 = probe_x1.load();
            const float cy = probe_cy.load();
            std::vector<uint8_t> prev, cur;
            int pw = 0, ph = 0, cw = 0, chh = 0;
            for (int i = 0; i < 40; ++i) {
                if (i == 6) {
                    InputEvent ev;
                    ev.kind = InputEvent::Kind::Mouse;
                    ev.mouse.type = MouseEventType::Down;
                    ev.mouse.button = MouseButton::Left;
                    ev.mouse.pos = {x0 + (x1 - x0) * 0.4f, cy};
                    app.debug().inject(ev);
                } else if (i > 6 && i <= 30) {
                    InputEvent ev;
                    ev.kind = InputEvent::Kind::Mouse;
                    ev.mouse.type = MouseEventType::Move;
                    ev.mouse.pos = {x0 + (x1 - x0) * (0.4f + 0.018f * (i - 6)),
                                    cy};
                    app.debug().inject(ev);
                }
                app.invalidate();
                app.debug().request_pixel_grab();
                if (!app.debug().wait_pixel_grab(cur, cw, chh, 2000)) {
                    std::printf("grab %02d timeout\n", i);
                    continue;
                }
                int band_changed = 0, full_changed = 0;
                if (prev.size() == cur.size() && cw == pw && ph == chh) {
                    const int y_lo = int(cy) - 24, y_hi = int(cy) + 24;
                    for (int y = 0; y < chh; ++y) {
                        const bool in_band = y >= y_lo && y <= y_hi;
                        for (int x = 0; x < cw; ++x) {
                            const size_t p = (size_t(y * cw) + x) * 4;
                            const int d =
                                std::abs(int(cur[p]) - int(prev[p])) +
                                std::abs(int(cur[p + 1]) - int(prev[p + 1])) +
                                std::abs(int(cur[p + 2]) - int(prev[p + 2]));
                            if (d > 12) {
                                ++full_changed;
                                if (in_band) ++band_changed;
                            }
                        }
                    }
                }
                std::printf("grab %02d band=%d outside=%d\n", i, band_changed,
                            full_changed - band_changed);
                static char name[700];
                std::snprintf(name, sizeof(name), "%s/drag_%02d.png", kOutDir,
                              i);
                if (!debug::write_png_rgba(name, cw, chh, cur)) {
                    std::printf("write failed: %s (%dx%d)\n", name, cw, chh);
                }
                prev.swap(cur);
                pw = cw;
                ph = chh;
                std::this_thread::sleep_for(std::chrono::milliseconds(16));
            }
            app.stop();
        }).detach();
    }

    const int rc = app.run();
    if (timeline_thread.joinable()) timeline_thread.join();
    return timeline_path.empty() ? rc : timeline_rc;
}