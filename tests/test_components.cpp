#include "mgui/widgets/components.hpp"

#include <gtest/gtest.h>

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