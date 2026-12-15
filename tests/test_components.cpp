#include "mgui/widgets/components.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <memory>

using namespace mgui;
using namespace mgui::widgets;

namespace {

// Baked once per process; glyph metrics are stable.
const render::FontAtlas& atlas() {
    static render::FontAtlas a;
    static bool baked = false;
    if (!baked) {
        baked = a.bake(L"Segoe UI", 18);
    }
    return a;
}

void draw_all(WidgetRoot& root) {
    render::Frame frame;
    render::RenderContext rc(atlas());
    root.set_bounds(0, 0, 800, 600);
    rc.begin_frame(frame, 800, 600);
    root.draw_tree(rc, Theme{}, false);
    rc.end_frame();
}

MouseEvent mouse(MouseEventType type, float x, float y) {
    MouseEvent ev;
    ev.type = type;
    ev.button = MouseButton::Left;
    ev.pos = {x, y};
    return ev;
}

} // namespace

// ---------------------------------------------------------------------------
// TextBox
// ---------------------------------------------------------------------------

TEST(TextBoxTest, TypingAndEditing) {
    TextBox box("placeholder");
    box.set_bounds(0, 0, 200, 30);
    box.focused = true;

    EXPECT_TRUE(box.on_char('H'));
    EXPECT_TRUE(box.on_char('i'));
    EXPECT_EQ(box.text(), "Hi");
    EXPECT_EQ(box.caret(), 2);

    // Arrow left then insert: caret moves, text splices.
    KeyEvent left;
    left.key = Key::Left;
    left.down = true;
    box.on_key(left);
    EXPECT_EQ(box.caret(), 1);
    EXPECT_TRUE(box.on_char('X'));
    EXPECT_EQ(box.text(), "HXi");
    EXPECT_EQ(box.caret(), 2);

    // Backspace deletes before caret.
    KeyEvent bs;
    bs.key = Key::Backspace;
    bs.down = true;
    box.on_key(bs);
    EXPECT_EQ(box.text(), "Hi");
    EXPECT_EQ(box.caret(), 1);

    // Select all then delete clears.
    KeyEvent sel;
    sel.key = Key::A;
    sel.down = true;
    sel.mods = ModCtrl;
    box.on_key(sel);
    EXPECT_TRUE(box.has_selection());
    EXPECT_EQ(box.selected_text(), "Hi");
    KeyEvent del;
    del.key = Key::Delete;
    del.down = true;
    box.on_key(del);
    EXPECT_EQ(box.text(), "");
    EXPECT_FALSE(box.has_selection());
}

TEST(TextBoxTest, MultibyteCodepointsUseCodepointCaret) {
    TextBox box;
    box.focused = true;
    // U+4F60 (ni) is 3 UTF-8 bytes but one codepoint.
    box.on_char(0x4F60);
    box.on_char(0x597D);
    EXPECT_EQ(box.text(), "你好");
    EXPECT_EQ(box.caret(), 2);

    KeyEvent left;
    left.key = Key::Left;
    left.down = true;
    box.on_key(left);
    EXPECT_EQ(box.caret(), 1);
    KeyEvent del;
    del.key = Key::Delete;
    del.down = true;
    box.on_key(del);
    EXPECT_EQ(box.text(), "你"); // delete removes the codepoint after caret
}

TEST(TextBoxTest, DrawsPlaceholderAndCaret) {
    WidgetRoot root;
    auto* box = root.add_child<TextBox>("type here");
    box->set_bounds(10, 10, 200, 30);

    render::Frame frame;
    render::RenderContext rc(atlas());
    rc.begin_frame(frame, 400, 100);
    box->draw(rc, Theme{});
    rc.end_frame();
    // Background + outline(4) + placeholder glyphs("type here" = 9).
    EXPECT_GE(frame.quads.size(), 12u);
}

// ---------------------------------------------------------------------------
// RadioButton / ToggleSwitch
// ---------------------------------------------------------------------------

TEST(RadioButtonTest, GroupExclusivity) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* a = root.add_child<RadioButton>("a", "g1");
    a->set_bounds(0, 0, 100, 24);
    auto* b = root.add_child<RadioButton>("b", "g1");
    b->set_bounds(0, 40, 100, 24);
    auto* other = root.add_child<RadioButton>("o", "g2");
    other->set_bounds(0, 80, 100, 24);

    a->set_checked(true);
    root.dispatch_mouse(mouse(MouseEventType::Up, 50, 50)); // click b
    EXPECT_FALSE(a->checked());
    EXPECT_TRUE(b->checked());

    other->set_checked(true);
    EXPECT_TRUE(b->checked()); // different group: no interference
    EXPECT_TRUE(other->checked());
}

TEST(ToggleSwitchTest, TogglesAndAnimates) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    bool last = false;
    auto* sw = root.add_child<ToggleSwitch>(false, [&](bool v) { last = v; });
    sw->set_bounds(0, 0, 60, 28);

    EXPECT_FALSE(sw->on());
    root.dispatch_mouse(mouse(MouseEventType::Down, 30, 14));
    root.dispatch_mouse(mouse(MouseEventType::Up, 30, 14));
    EXPECT_TRUE(sw->on());
    EXPECT_TRUE(last);
    EXPECT_TRUE(sw->is_animating());
    for (int i = 0; i < 300; ++i) root.update(1.0f / 60.0f);
    EXPECT_FALSE(sw->is_animating());
}

// ---------------------------------------------------------------------------
// ComboBox
// ---------------------------------------------------------------------------

TEST(ComboBoxTest, OpenPickClose) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    size_t picked = 99;
    const std::vector<std::string> items{"alpha", "beta", "gamma"};
    auto* combo = root.add_child<ComboBox>(
        items, [&](size_t i, const std::string&) { picked = i; });
    combo->set_bounds(20, 20, 160, 30);

    // Open by clicking the closed combo.
    root.dispatch_mouse(mouse(MouseEventType::Down, 100, 35));
    EXPECT_TRUE(combo->is_open());

    // Draw to lay out the popup, then click the second row.
    draw_all(root);
    const float row_y = 20 + 30 + 4 + ComboBox::kRowHeight * 1.5f;
    root.dispatch_mouse(mouse(MouseEventType::Up, 100, row_y));
    EXPECT_EQ(picked, 1u);
    EXPECT_FALSE(combo->is_open());
    EXPECT_EQ(combo->value(), "beta");
}

TEST(ComboBoxTest, OutsideClickCloses) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    const std::vector<std::string> items{"one", "two"};
    auto* combo = root.add_child<ComboBox>(items);
    combo->set_bounds(20, 20, 160, 30);
    root.dispatch_mouse(mouse(MouseEventType::Down, 100, 35));
    EXPECT_TRUE(combo->is_open());
    root.dispatch_mouse(mouse(MouseEventType::Down, 300, 300));
    EXPECT_FALSE(combo->is_open());
}

TEST(ComboBoxTest, PopupSurvivesMouseMoveAcrossGap) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    const std::vector<std::string> items{"one", "two"};
    auto* combo = root.add_child<ComboBox>(items);
    combo->set_bounds(20, 20, 160, 30);
    draw_all(root);
    root.dispatch_mouse(mouse(MouseEventType::Down, 100, 35));
    ASSERT_TRUE(combo->is_open());
    draw_all(root); // popup bounds exist only after a draw pass
    // The popup sits below the combo with a few px of gap; crossing that gap
    // — or being anywhere outside both rects while moving — must not close
    // it, or the rows can never be clicked: the cursor has to pass through.
    root.dispatch_mouse(mouse(MouseEventType::Move, 100, 52)); // gap zone
    EXPECT_TRUE(combo->is_open());
    root.dispatch_mouse(mouse(MouseEventType::Move, 300, 300)); // far outside
    EXPECT_TRUE(combo->is_open());
    root.dispatch_mouse(mouse(MouseEventType::Move, 100, 70)); // over a row
    EXPECT_TRUE(combo->is_open());
    // A real click outside still closes it.
    root.dispatch_mouse(mouse(MouseEventType::Down, 300, 300));
    EXPECT_FALSE(combo->is_open());
}

// ---------------------------------------------------------------------------
// Tabs / MenuBar / Dialog / Separator
// ---------------------------------------------------------------------------

TEST(TabsTest, SwitchesPages) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    const std::vector<std::string> titles{"one", "two", "three"};
    auto* tabs = root.add_child<Tabs>(titles);
    tabs->set_bounds(0, 0, 400, 300);
    auto* p1 = tabs->add_child<Label>("page1");
    auto* p2 = tabs->add_child<Label>("page2");
    auto* p3 = tabs->add_child<Label>("page3");

    draw_all(root);
    EXPECT_TRUE(p1->visible);
    EXPECT_FALSE(p2->visible);

    // Tab widths are cached during draw; click the second tab's center.
    render::Frame probe;
    render::RenderContext rc(atlas());
    rc.begin_frame(probe, 400, 300);
    const float w1 = rc.text_width("one") + 24.0f;
    rc.end_frame();
    root.dispatch_mouse(mouse(MouseEventType::Down, 4 + w1 + 4 + 10, 17));

    EXPECT_EQ(tabs->active(), 1u);
    EXPECT_TRUE(p2->visible);
    EXPECT_FALSE(p1->visible);
    (void)p3;
}

TEST(MenuBarTest, OpensAndRunsItem) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    int action_hits = 0;
    auto* bar = root.add_child<MenuBar>();
    bar->set_bounds(0, 0, 400, 32);
    bar->add_menu("File", {
        {"New", [] {}},
        {"Quit", [&action_hits] { action_hits++; }},
    });

    draw_all(root);
    // Open the File menu.
    root.dispatch_mouse(mouse(MouseEventType::Down, 20, 16));
    EXPECT_TRUE(bar->has_open_menu());
    draw_all(root); // lays out the popup

    // Click the second item row.
    const float row_y = 32 + 4 + MenuBar::kItemHeight * 1.5f;
    root.dispatch_mouse(mouse(MouseEventType::Up, 30, row_y));
    EXPECT_EQ(action_hits, 1);
    EXPECT_FALSE(bar->has_open_menu());
}

TEST(DialogTest, ModalGating) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    int behind_clicks = 0;
    auto* behind = root.add_child<Button>("behind", [&behind_clicks] {
        behind_clicks++;
    });
    behind->set_bounds(10, 10, 100, 30);

    auto* dialog = root.add_child<Dialog>("Confirm");
    dialog->set_bounds(0, 0, 400, 300);
    dialog->set_panel_size(200, 100);
    int ok_clicks = 0;
    auto* ok = dialog->panel()->add_child<Button>("OK", [&ok_clicks] {
        ok_clicks++;
    });
    ok->set_bounds(60, 40, 80, 30); // panel-local

    root.open_modal(dialog);
    EXPECT_EQ(root.modal(), dialog);

    // Click behind the dialog: consumed by the modal gate, never dispatched.
    root.dispatch_mouse(mouse(MouseEventType::Down, 50, 25));
    root.dispatch_mouse(mouse(MouseEventType::Up, 50, 25));
    EXPECT_EQ(behind_clicks, 0);

    // Draw lays out the centered panel; then click its OK button.
    // Panel is centered: (400-200)/2=100, (300-100)/2=100 => button abs
    // (100+60, 100+40).
    draw_all(root);
    root.dispatch_mouse(mouse(MouseEventType::Down, 190, 155));
    root.dispatch_mouse(mouse(MouseEventType::Up, 190, 155));
    EXPECT_EQ(ok_clicks, 1);

    root.close_modal();
    dialog->visible = false; // app hides the dialog when closing the modal
    root.dispatch_mouse(mouse(MouseEventType::Down, 50, 25));
    root.dispatch_mouse(mouse(MouseEventType::Up, 50, 25));
    EXPECT_EQ(behind_clicks, 1);
}

TEST(SeparatorTest, EmitsOneQuad) {
    WidgetRoot root;
    auto* sep = root.add_child<Separator>();
    sep->set_bounds(0, 0, 200, 20);

    render::Frame frame;
    render::RenderContext rc(atlas());
    rc.begin_frame(frame, 400, 100);
    sep->draw(rc, Theme{});
    rc.end_frame();
    EXPECT_EQ(frame.quads.size(), 1u);
}

// ---------------------------------------------------------------------------
// Tooltip & overlay hit priority
// ---------------------------------------------------------------------------

TEST(TooltipTest, ShowsAfterDwell) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* btn = root.add_child<Button>("hover me", [] {});
    btn->set_bounds(0, 0, 100, 40);
    btn->tooltip = "a helpful hint";

    root.dispatch_mouse(mouse(MouseEventType::Move, 50, 20));
    root.update(0.2f); // candidate registered, dwell starts at 0
    EXPECT_EQ(root.tooltip_widget(), nullptr);
    root.update(0.4f); // dwell 0.4 < 0.5
    EXPECT_EQ(root.tooltip_widget(), nullptr);
    root.update(0.2f); // dwell 0.6 >= 0.5
    EXPECT_EQ(root.tooltip_widget(), btn);

    root.dispatch_mouse(mouse(MouseEventType::Move, 300, 250));
    root.update(0.016f);
    EXPECT_EQ(root.tooltip_widget(), nullptr);
}

TEST(OverlayTest, PopupWinsHitTest) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    const std::vector<std::string> items{"x", "y"};
    auto* combo = root.add_child<ComboBox>(items);
    combo->set_bounds(20, 20, 160, 30);
    root.dispatch_mouse(mouse(MouseEventType::Down, 100, 35));
    draw_all(root);

    // The popup overlaps where a behind widget would be; hit test must
    // return the popup, not the widget below.
    Widget* hit = root.find_interactive({100, 20 + 30 + 4 + 10});
    ASSERT_NE(hit, nullptr);
    EXPECT_NE(hit, combo->parent);
    EXPECT_TRUE(hit->overlay || hit == combo);
}

// ---------------------------------------------------------------------------
// Gradient quads & dialog scrim (theme wiring)
// ---------------------------------------------------------------------------

TEST(GradientRectTest, EmitsSingleGradientQuad) {
    render::Frame frame;
    render::RenderContext rc(atlas());
    rc.begin_frame(frame, 100, 100);
    rc.gradient_rect(0, 0, 50, 50, {10, 20, 30, 255}, {200, 100, 50, 255},
                     render::GradientDir::Vertical, 4.0f);
    rc.end_frame();

    ASSERT_EQ(frame.quads.size(), 1u);
    const render::Quad& q = frame.quads[0];
    EXPECT_EQ(q.texture, render::TextureSlot::Solid);
    EXPECT_EQ(q.grad, render::GradientDir::Vertical);
    EXPECT_EQ(q.color.r, 10);
    EXPECT_EQ(q.color.g, 20);
    EXPECT_EQ(q.color.b, 30);
    EXPECT_EQ(q.color2.r, 200);
    EXPECT_EQ(q.color2.g, 100);
    EXPECT_EQ(q.color2.b, 50);
    EXPECT_FLOAT_EQ(q.radius, 4.0f);

    // Degenerate gradient (color == color2): the renderer interpolates a
    // constant, i.e. all four corners identical.
    render::Frame f2;
    render::RenderContext rc2(atlas());
    rc2.begin_frame(f2, 100, 100);
    rc2.gradient_rect(0, 0, 10, 10, {7, 8, 9, 255}, {7, 8, 9, 255},
                      render::GradientDir::Horizontal);
    rc2.end_frame();
    ASSERT_EQ(f2.quads.size(), 1u);
    EXPECT_EQ(f2.quads[0].grad, render::GradientDir::Horizontal);
    EXPECT_EQ(f2.quads[0].color.r, f2.quads[0].color2.r);
    EXPECT_EQ(f2.quads[0].color.g, f2.quads[0].color2.g);
    EXPECT_EQ(f2.quads[0].color.b, f2.quads[0].color2.b);
}

TEST(DialogStyleTest, ScrimUsesThemeColor) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* dialog = root.add_child<Dialog>("Confirm");
    dialog->set_bounds(0, 0, 400, 300);
    root.open_modal(dialog);

    const Theme theme;
    render::Frame frame;
    render::RenderContext rc(atlas());
    rc.begin_frame(frame, 400, 300);
    root.draw_tree(rc, theme, false);
    rc.end_frame();

    // The full-frame scrim quad carries theme.scrim (was hardcoded
    // {0,0,0,150}).
    bool found = false;
    for (const auto& q : frame.quads) {
        if (q.color.r == theme.scrim.r && q.color.g == theme.scrim.g &&
            q.color.b == theme.scrim.b && q.color.a == theme.scrim.a &&
            q.x == 0.0f && q.y == 0.0f && q.w == 400.0f && q.h == 300.0f) {
            found = true;
            break;
        }
    }
    EXPECT_TRUE(found) << "dialog scrim quad with theme.scrim not emitted";
}

TEST(DialogStyleTest, LightThemeScrimDiffers) {
    WidgetRoot root;
    root.set_bounds(0, 0, 200, 200);
    auto* dialog = root.add_child<Dialog>("Confirm");
    dialog->set_bounds(0, 0, 200, 200);
    root.open_modal(dialog);

    const Theme theme = Theme::light();
    render::Frame frame;
    render::RenderContext rc(atlas());
    rc.begin_frame(frame, 200, 200);
    root.draw_tree(rc, theme, false);
    rc.end_frame();

    bool found = false;
    for (const auto& q : frame.quads) {
        if (q.color.a == theme.scrim.a && q.color.a == 90 &&
            q.x == 0.0f && q.y == 0.0f) {
            found = true;
            break;
        }
    }
    EXPECT_TRUE(found) << "light-theme scrim (alpha 90) not emitted";
}

// ---------------------------------------------------------------------------
// Interaction / lifecycle correctness (modal focus+capture+tooltip gating,
// hidden-ancestor overlays, popup hover, theme-aware TextBox hit origin)
// ---------------------------------------------------------------------------

namespace {

// Draws the tree into a fresh frame and returns it (draw_all discards it).
render::Frame draw_frame(WidgetRoot& root, float w, float h,
                         const Theme& t = Theme{}) {
    render::Frame frame;
    render::RenderContext rc(atlas());
    root.set_bounds(0, 0, w, h);
    rc.begin_frame(frame, w, h);
    root.draw_tree(rc, t, false);
    rc.end_frame();
    return frame;
}

bool same_color(render::Color a, render::Color b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

} // namespace

TEST(CloseModalFocusTest, CloseModalViaButtonClearsFocus) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    int ok_clicks = 0;
    auto* dialog = root.add_child<Dialog>("Confirm");
    dialog->set_bounds(0, 0, 400, 300);
    dialog->set_panel_size(200, 100);
    auto* ok = dialog->panel()->add_child<Button>("OK", [&ok_clicks, &root, &dialog] {
        ok_clicks++;
        root.close_modal();
        dialog->visible = false;
    });
    ok->set_bounds(60, 40, 80, 30); // panel-local
    dialog->set_default_button(ok);
    root.open_modal(dialog);
    draw_all(root); // lay out the centered panel

    // Click OK: panel centered at (100,100), button abs (160,140)-(240,170).
    root.dispatch_mouse(mouse(MouseEventType::Down, 190, 155));
    root.dispatch_mouse(mouse(MouseEventType::Up, 190, 155));
    ASSERT_EQ(ok_clicks, 1);
    EXPECT_EQ(root.modal(), nullptr);

    // close_modal must drop focus: nothing may linger inside the hidden
    // dialog (previously the OK button stayed focused).
    EXPECT_EQ(root.focused_widget(), nullptr);
    EXPECT_FALSE(ok->focused);

    // Enter must not re-trigger the hidden dialog's default button. Without
    // the fix the stale focus bubbles through the hidden dialog into
    // Dialog::on_key and fires the click a second time (ok_clicks == 2).
    KeyEvent enter;
    enter.key = Key::Enter;
    enter.down = true;
    root.dispatch_key(enter);
    EXPECT_EQ(ok_clicks, 1);

    // Characters are gated the same way.
    root.dispatch_char('x');
    EXPECT_EQ(ok_clicks, 1);
}

TEST(ModalGateTest, ModalBlocksMouseCaptureAndTooltip) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 300);
    auto* slider = root.add_child<Slider>(0.0f, nullptr);
    slider->set_bounds(0, 100, 200, 20);
    auto* tip_btn = root.add_child<Button>("tip", [] {});
    tip_btn->set_bounds(250, 100, 100, 40);
    tip_btn->tooltip = "a hint";
    auto* dialog = root.add_child<Dialog>("m");
    dialog->set_bounds(0, 0, 400, 300);
    dialog->set_panel_size(200, 100);
    dialog->visible = false; // only shown while the modal is open

    // --- Tooltip armed on a widget the modal will cover ---
    root.dispatch_mouse(mouse(MouseEventType::Move, 300, 120)); // over tip_btn
    root.update(0.2f);
    root.update(0.4f);
    root.update(0.2f); // dwell 0.6 >= 0.5
    ASSERT_EQ(root.tooltip_widget(), tip_btn); // sanity: shows pre-modal

    const Theme theme;
    // Open the modal WITHOUT moving the mouse. draw_tree must not paint the
    // stale bubble above the scrim (gate repeated at draw time), and the
    // next update must clear the armed tooltip.
    dialog->visible = true;
    root.open_modal(dialog);
    render::Frame f_draw = draw_frame(root, 400, 300, theme);
    for (const auto& q : f_draw.quads) {
        EXPECT_FALSE(same_color(q.color, theme.tooltip_bg))
            << "tooltip bubble drawn above the modal scrim";
    }
    root.update(0.1f);
    EXPECT_EQ(root.tooltip_widget(), nullptr);
    render::Frame f_after = draw_frame(root, 400, 300, theme);
    for (const auto& q : f_after.quads) {
        EXPECT_FALSE(same_color(q.color, theme.tooltip_bg));
    }

    // --- Mouse capture is dropped when the modal opens mid-drag ---
    root.close_modal();
    dialog->visible = false; // app hides the dialog when closing the modal
    root.dispatch_mouse(mouse(MouseEventType::Down, 40, 110)); // slider -> 0.2
    ASSERT_NEAR(slider->value(), 0.2f, 0.001f);
    root.dispatch_mouse(mouse(MouseEventType::Move, 160, 110)); // drag -> 0.8
    ASSERT_NEAR(slider->value(), 0.8f, 0.001f);

    dialog->visible = true;
    root.open_modal(dialog); // mid-drag: capture must be released
    root.dispatch_mouse(mouse(MouseEventType::Move, 100, 110));
    EXPECT_NEAR(slider->value(), 0.8f, 0.001f)
        << "captured slider still driven from behind the modal";
    root.dispatch_mouse(mouse(MouseEventType::Move, 60, 110));
    EXPECT_NEAR(slider->value(), 0.8f, 0.001f);
}

TEST(HiddenAncestorOverlayTest, HiddenAncestorHidesOverlay) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* host = root.add_child<Widget>();
    host->set_bounds(0, 0, 200, 200);
    auto* combo = host->add_child<ComboBox>(
        std::vector<std::string>{"alpha", "beta"});
    combo->set_bounds(10, 10, 120, 30);
    combo->open(true); // programmatic: no focus/capture side effects

    // Popup lands below the combo: combo abs (10,10,120,30) -> popup
    // abs (10, 44, w, 2*28+8). A point over the popup's first row.
    const Vec2 over_popup{20.0f, 44.0f + 4.0f + 10.0f};

    // Sanity: with the host visible the popup wins the hit test and draws.
    render::Frame f_open = draw_frame(root, 400, 400);
    ASSERT_FALSE(f_open.quads.empty());
    Widget* hit = root.find_interactive(over_popup);
    ASSERT_NE(hit, nullptr);
    EXPECT_TRUE(hit->overlay) << "popup should be hit while host is visible";

    // Hide the host: the popup's ancestor chain is now invisible.
    host->visible = false;

    // Hit test must skip the popup (falls back to the root, not an overlay).
    Widget* hit2 = root.find_interactive(over_popup);
    EXPECT_NE(hit2, hit);
    EXPECT_FALSE(hit2 != nullptr && hit2->overlay)
        << "popup of a hidden host must not be hit-testable";

    // Draw must not emit the popup's quads: the host subtree is skipped and
    // the flat overlay pass respects the ancestor chain, leaving nothing.
    render::Frame f_hidden = draw_frame(root, 400, 400);
    EXPECT_TRUE(f_hidden.quads.empty())
        << "popup of a hidden host must not be drawn";
}

TEST(PopupHoverTest, PopupHoverRowClearedWhenCursorLeaves) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* combo = root.add_child<ComboBox>(
        std::vector<std::string>{"alpha", "beta"});
    combo->set_bounds(20, 20, 160, 30);
    combo->open(true);
    draw_frame(root, 400, 400); // lay out the popup

    // Popup abs = (20, 54, w, 64); row 1 hover rect = (22, 86, w-4, 28).
    // Row 0 is the selected row (accent), so (22,86,Solid,28) is unique to
    // the row-1 hover highlight.
    const auto row1_hover = [](const render::Frame& f) {
        int n = 0;
        for (const auto& q : f.quads) {
            if (q.texture == render::TextureSlot::Solid &&
                std::abs(q.x - 22.0f) < 0.5f && std::abs(q.y - 86.0f) < 0.5f &&
                std::abs(q.h - ComboBox::kRowHeight) < 0.5f) {
                ++n;
            }
        }
        return n;
    };

    // Hover row 1 -> highlight fades in.
    root.dispatch_mouse(mouse(MouseEventType::Move, 30.0f, 95.0f));
    for (int i = 0; i < 5; ++i) root.update(0.05f);
    ASSERT_GE(row1_hover(draw_frame(root, 400, 400)), 1)
        << "row-1 hover highlight should be drawn while hovered";

    // Move back onto the combo header: the popup stays open, but the cursor
    // is no longer over it. The root's hover target is now the combo, so
    // on_update must reset hover_row_ and the highlight must fade out.
    root.dispatch_mouse(mouse(MouseEventType::Move, 30.0f, 35.0f));
    for (int i = 0; i < 40; ++i) root.update(0.05f);
    EXPECT_EQ(row1_hover(draw_frame(root, 400, 400)), 0)
        << "stale row hover after the cursor left the popup";

    // Reopen after a close must not flash the previous highlight either.
    combo->open(false);
    root.update(0.05f);
    combo->open(true);
    for (int i = 0; i < 5; ++i) root.update(0.05f);
    EXPECT_EQ(row1_hover(draw_frame(root, 400, 400)), 0);
}

TEST(TextBoxPaddingTest, ClickOriginFollowsThemePadding) {
    const auto& a = atlas();
    ASSERT_TRUE(a.valid());
    const float advM = a.glyph('M').advance;
    ASSERT_GT(advM, 8.0f) << "test relies on the padding gap being meaningful";

    Theme theme;
    theme.padding_small = 16.0f; // non-default (default 8)

    WidgetRoot root;
    root.set_bounds(0, 0, 400, 100);
    auto* box = root.add_child<TextBox>();
    box->set_bounds(0, 0, 200, 30);
    box->set_text("MM");

    // Draw once: captures the prefix widths and the theme padding origin
    // (slot 0) that the hit path reads.
    render::Frame f = draw_frame(root, 400, 100, theme);
    // The text is drawn from x = padding_small (16), not the old 8.
    float first_glyph_x = -1.0f;
    for (const auto& q : f.quads) {
        if (q.texture == render::TextureSlot::Atlas) {
            first_glyph_x = q.x;
            break;
        }
    }
    ASSERT_GE(first_glyph_x, 0.0f);
    EXPECT_FLOAT_EQ(first_glyph_x, theme.padding_small);

    // Click 2px before the end of the first 'M', measured from the true
    // origin (16). The caret must land at codepoint 0. With the old
    // hardcoded 8px origin the same click measures from 8 and lands at 1.
    const float click_x = theme.padding_small + advM - 2.0f;
    root.dispatch_mouse(mouse(MouseEventType::Down, click_x, 15.0f));
    EXPECT_EQ(box->caret(), 0u);
}