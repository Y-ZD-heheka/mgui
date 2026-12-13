// Visibility semantics: every gate the Widget::visible flag drives —
// hit_test, find_at / find_interactive, focus traversal, hover tracking,
// drawing, and the dump_tree diagnostic. Each test pins one gate against
// the implementation in src/widgets/widgets.cpp so a regression that starts
// (or stops) honoring `visible` fails loudly.

#include "mgui/widgets/controls.hpp"
#include "mgui/render/render_context.hpp"

#include <gtest/gtest.h>

#include <string>

using namespace mgui;
using namespace mgui::widgets;
using namespace mgui::render;

namespace {

// Baked once per process; glyph metrics are stable.
const FontAtlas& vis_atlas() {
    static FontAtlas a;
    static bool baked = false;
    if (!baked) baked = a.bake(L"Segoe UI", 18);
    return a;
}

// Glyph quads only: Label::draw emits exactly one Atlas quad per character,
// so the count equals the total length of the visible labels' texts.
size_t atlas_quads(const Frame& f) {
    size_t n = 0;
    for (const auto& q : f.quads) {
        if (q.texture == TextureSlot::Atlas) ++n;
    }
    return n;
}

Frame draw_frame(WidgetRoot& root, float w, float h) {
    Frame frame;
    RenderContext rc(vis_atlas());
    root.set_bounds(0, 0, w, h);
    rc.begin_frame(frame, w, h);
    root.draw_tree(rc, Theme{}, false);
    rc.end_frame();
    return frame;
}

// The single line of `text` containing `needle` ("<missing>" when absent).
std::string line_containing(const std::string& text,
                            const std::string& needle) {
    const size_t pos = text.find(needle);
    if (pos == std::string::npos) return "<missing>";
    const size_t b0 = text.rfind('\n', pos);
    const size_t e0 = text.find('\n', pos);
    const size_t b = (b0 == std::string::npos) ? 0 : b0 + 1;
    const size_t e = (e0 == std::string::npos) ? text.size() : e0;
    return text.substr(b, e - b);
}

} // namespace

// ---------------------------------------------------------------------------
// Hit testing
// ---------------------------------------------------------------------------

TEST(VisibilityTest, HitTestFalseWhenHidden) {
    WidgetRoot root;
    root.set_bounds(0, 0, 100, 100);
    auto* label = root.add_child<Label>("a");
    label->set_bounds(0, 0, 50, 50);

    EXPECT_TRUE(label->hit_test({25, 25}));
    label->visible = false;
    // hit_test gates on the visible flag before the bounds check.
    EXPECT_FALSE(label->hit_test({25, 25}));
    label->visible = true;
    EXPECT_TRUE(label->hit_test({25, 25}));
}

TEST(VisibilityTest, FindAtSkipsHiddenChildOnTop) {
    WidgetRoot root;
    root.set_bounds(0, 0, 100, 100);
    auto* panel = root.add_child<Panel>();
    panel->set_bounds(0, 0, 100, 100);
    auto* back = panel->add_child<Label>("back");
    back->set_bounds(0, 0, 100, 100);
    auto* front = panel->add_child<Button>("front", [] {});
    front->set_bounds(0, 0, 100, 100); // added last => drawn on top

    EXPECT_EQ(panel->find_at({50, 50}), front);
    front->visible = false;
    // find_at skips invisible children, so the widget behind wins.
    EXPECT_EQ(panel->find_at({50, 50}), back);
}

TEST(VisibilityTest, HiddenOverlayExcludedFromDrawAndHitTest) {
    WidgetRoot root;
    auto* behind = root.add_child<Label>("bg");
    behind->set_bounds(0, 0, 200, 200);
    auto* popup = root.add_child<Label>("pop");
    popup->set_bounds(50, 50, 60, 30);
    popup->overlay = true;

    // Visible overlay: drawn in the topmost pass and found first.
    EXPECT_EQ(root.find_interactive({75, 60}), popup);
    EXPECT_EQ(atlas_quads(draw_frame(root, 200, 200)), 5u); // "bg" + "pop"

    popup->visible = false;
    // Hidden overlay: excluded from both the topmost draw pass and the
    // overlay lookup, so the widget behind receives the hit.
    EXPECT_EQ(root.find_interactive({75, 60}), behind);
    EXPECT_EQ(atlas_quads(draw_frame(root, 200, 200)), 2u); // "bg" only
}

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------

TEST(VisibilityTest, HiddenLabelEmitsNoGlyphQuads) {
    WidgetRoot root;
    auto* shown = root.add_child<Label>("aa");
    shown->set_bounds(0, 0, 100, 30);
    auto* hidden_lbl = root.add_child<Label>("aaaaa");
    hidden_lbl->set_bounds(0, 40, 100, 30);
    hidden_lbl->visible = false;

    // Only the visible label contributes glyphs (2, not 7).
    EXPECT_EQ(atlas_quads(draw_frame(root, 300, 100)), 2u);

    hidden_lbl->visible = true;
    EXPECT_EQ(atlas_quads(draw_frame(root, 300, 100)), 7u);
}

TEST(VisibilityTest, HiddenParentHidesDescendantsFromDraw) {
    WidgetRoot root;
    auto* page = root.add_child<Panel>();
    page->set_bounds(0, 0, 200, 100);
    auto* label = page->add_child<Label>("aaaa");
    label->set_bounds(10, 10, 100, 30);

    // Visible page: the label's 4 glyph quads are drawn (the untitled panel
    // itself emits Solid quads only).
    EXPECT_EQ(atlas_quads(draw_frame(root, 200, 100)), 4u);

    // Hiding the page drops the whole subtree: draw_children skips children
    // with visible == false, so descendants are never visited.
    page->visible = false;
    EXPECT_EQ(atlas_quads(draw_frame(root, 200, 100)), 0u);
}

// ---------------------------------------------------------------------------
// Focus traversal
// ---------------------------------------------------------------------------

TEST(VisibilityTest, FocusTraversalSkipsHiddenWidgets) {
    WidgetRoot root;
    root.set_bounds(0, 0, 200, 200);
    auto* b1 = root.add_child<Button>("b1", [] {});
    auto* b2 = root.add_child<Button>("b2", [] {});
    auto* b3 = root.add_child<Button>("b3", [] {});
    b2->visible = false;

    EXPECT_TRUE(root.move_focus(false));
    EXPECT_EQ(root.focused_widget(), b1);
    EXPECT_TRUE(root.move_focus(false));
    // b2 never joins the focus ring while hidden.
    EXPECT_EQ(root.focused_widget(), b3);
    EXPECT_TRUE(root.move_focus(false));
    EXPECT_EQ(root.focused_widget(), b1); // wraps around
    EXPECT_FALSE(b2->focused);
}

TEST(VisibilityTest, FocusTraversalSkipsHiddenAncestors) {
    WidgetRoot root;
    root.set_bounds(0, 0, 200, 200);
    auto* page1 = root.add_child<Panel>();
    page1->set_bounds(0, 0, 200, 100);
    auto* a1 = page1->add_child<Button>("a1", [] {});
    auto* page2 = root.add_child<Panel>(); // e.g. an inactive Tabs page
    page2->set_bounds(0, 100, 200, 100);
    auto* a2 = page2->add_child<Button>("a2", [] {});
    page2->visible = false;

    EXPECT_TRUE(root.move_focus(false));
    EXPECT_EQ(root.focused_widget(), a1);
    // a2's ancestor page2 is hidden, so a2 drops out of the traversal.
    EXPECT_TRUE(root.move_focus(false));
    EXPECT_EQ(root.focused_widget(), a1);
    EXPECT_FALSE(a2->focused);
}

// ---------------------------------------------------------------------------
// Hover & dispatch
// ---------------------------------------------------------------------------

TEST(VisibilityTest, HoverNeverLandsOnHiddenWidget) {
    WidgetRoot root;
    root.set_bounds(0, 0, 200, 100);
    auto* behind = root.add_child<Button>("behind", [] {});
    behind->set_bounds(0, 0, 200, 100);
    auto* front = root.add_child<Button>("front", [] {});
    front->set_bounds(0, 0, 100, 100); // covers the hover point, drawn later

    MouseEvent move;
    move.type = MouseEventType::Move;
    move.pos = {50, 50};
    root.dispatch_mouse(move);
    EXPECT_EQ(root.hovered_widget(), front);

    front->visible = false;
    root.dispatch_mouse(move); // same position, front now hidden
    EXPECT_EQ(root.hovered_widget(), behind);
    EXPECT_FALSE(front->hovered);
    EXPECT_TRUE(behind->hovered);
}

TEST(VisibilityTest, ClickOnHiddenButtonFiresVisibleOneBehind) {
    WidgetRoot root;
    root.set_bounds(0, 0, 200, 200);
    int behind_clicks = 0, front_clicks = 0;
    auto* behind =
        root.add_child<Button>("behind", [&behind_clicks] { behind_clicks++; });
    behind->set_bounds(0, 0, 200, 200);
    auto* front =
        root.add_child<Button>("front", [&front_clicks] { front_clicks++; });
    front->set_bounds(0, 0, 200, 200); // on top, but hidden

    front->visible = false;
    MouseEvent down;
    down.type = MouseEventType::Down;
    down.button = MouseButton::Left;
    down.pos = {100, 100};
    EXPECT_TRUE(root.dispatch_mouse(down));
    MouseEvent up = down;
    up.type = MouseEventType::Up;
    EXPECT_TRUE(root.dispatch_mouse(up));

    // The hidden front button never sees the click; the visible one behind
    // fires exactly once.
    EXPECT_EQ(behind_clicks, 1);
    EXPECT_EQ(front_clicks, 0);
}

// ---------------------------------------------------------------------------
// Diagnostics
// ---------------------------------------------------------------------------

TEST(VisibilityTest, DumpTreeMarksHiddenWidgets) {
    WidgetRoot root;
    auto* shown = root.add_child<Button>("shown", [] {});
    shown->set_id("shown");
    auto* hidden_btn = root.add_child<Button>("hidden", [] {});
    hidden_btn->set_id("hidden");
    hidden_btn->visible = false;

    // dump_node appends " HIDDEN" to the line of every widget with
    // visible == false — exactly one marker here, on the hidden button.
    const std::string dump = root.dump_tree();
    const std::string shown_line = line_containing(dump, "Button #shown");
    const std::string hidden_line = line_containing(dump, "Button #hidden");
    ASSERT_NE(shown_line, "<missing>");
    ASSERT_NE(hidden_line, "<missing>");
    EXPECT_NE(hidden_line.find("HIDDEN"), std::string::npos);
    EXPECT_EQ(shown_line.find("HIDDEN"), std::string::npos);
    EXPECT_EQ(dump.find("HIDDEN", dump.find("HIDDEN") + 1),
              std::string::npos);
}