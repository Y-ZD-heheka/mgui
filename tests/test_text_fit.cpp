// Text-fit regressions: widget captions must never paint outside their own
// rect (they used to overflow onto neighbours / the panel background, and
// Checkbox even shifted its label left under the box). Pins RenderContext::
// ellipsized plus the draw paths of Label / Button / Checkbox / RadioButton,
// and ScrollView::set_scroll_y (the vertical twin of set_scroll_x used by
// hosts that re-place children themselves). No GL needed.
#include "mgui/render/font_atlas.hpp"
#include "mgui/render/render_context.hpp"
#include "mgui/widgets/components.hpp"
#include "mgui/widgets/controls.hpp"

#include <gtest/gtest.h>

#include <string>

using namespace mgui;
using namespace mgui::widgets;
using namespace mgui::render;

namespace {

// Baked once per process; glyph metrics are stable.
const FontAtlas& fit_atlas() {
    static FontAtlas a;
    static bool baked = false;
    if (!baked) baked = a.bake(L"Segoe UI", 18);
    return a;
}

RenderContext fit_context() { return RenderContext(fit_atlas()); }

// Glyph quads of a drawn frame (Atlas texture only).
std::vector<const Quad*> atlas_quads(const Frame& f) {
    std::vector<const Quad*> out;
    for (const auto& q : f.quads) {
        if (q.texture == TextureSlot::Atlas) out.push_back(&q);
    }
    return out;
}

Frame draw_frame(WidgetRoot& root, float w, float h) {
    Frame frame;
    RenderContext rc(fit_atlas());
    root.set_bounds(0, 0, w, h);
    rc.begin_frame(frame, w, h);
    root.draw_tree(rc, Theme{}, false);
    rc.end_frame();
    return frame;
}

// Last byte of a UTF-8 sequence must not be a continuation byte after
// truncation (0x80..0xBF is a continuation byte).
bool ends_on_char_boundary(std::string_view s) {
    if (s.empty()) return true;
    return (static_cast<unsigned char>(s.back()) & 0xC0) != 0x80;
}

} // namespace

// ---------------------------------------------------------------------------
// RenderContext::ellipsized
// ---------------------------------------------------------------------------

TEST(EllipsizedTest, FittingTextUnchanged) {
    RenderContext rc = fit_context();
    const std::string text = "hello world";
    EXPECT_EQ(rc.ellipsized(text, rc.text_width(text) + 1.0f), text);
    EXPECT_EQ(rc.ellipsized(text, 100000.0f), text);
}

TEST(EllipsizedTest, OverWideTextGetsDotsAndFits) {
    RenderContext rc = fit_context();
    const std::string text = "Hover/press animations and shadows";
    const float max_w = rc.text_width(text) * 0.5f;
    const std::string shown = rc.ellipsized(text, max_w);
    EXPECT_LT(shown.size(), text.size());
    EXPECT_EQ(shown.substr(shown.size() - 3), "...");
    EXPECT_LE(rc.text_width(shown), max_w);
    EXPECT_TRUE(ends_on_char_boundary(shown));
}

TEST(EllipsizedTest, ZeroOrNegativeWidthDrawsNothing) {
    RenderContext rc = fit_context();
    EXPECT_TRUE(rc.ellipsized("abc", 0.0f).empty());
    EXPECT_TRUE(rc.ellipsized("abc", -5.0f).empty());
}

TEST(EllipsizedTest, DotsTooWideFallsBackToPlainPrefix) {
    RenderContext rc = fit_context();
    // Narrower than "..." itself: no room for the marker; the contract is
    // "never renders wider than max_w", not "always carries dots".
    const float narrow = rc.text_width("...") * 0.5f;
    const std::string shown = rc.ellipsized("abcdef", narrow);
    EXPECT_LE(rc.text_width(shown), narrow);
    EXPECT_TRUE(ends_on_char_boundary(shown));
}

TEST(EllipsizedTest, NeverSplitsUtf8Sequences) {
    RenderContext rc = fit_context();
    // Mix ASCII with out-of-atlas multibyte codepoints (billed at half the
    // pixel size); sweep every width and require clean boundaries.
    // Split literals: a hex escape would otherwise swallow the following
    // hex digits ("cd" after \xa9).
    const std::string text = "ab\xc3\xa9" "cd\xe4\xb8\xad" "ef gh";
    for (float w = 1.0f; w < rc.text_width(text); w += 3.0f) {
        const std::string shown = rc.ellipsized(text, w);
        EXPECT_TRUE(ends_on_char_boundary(shown))
            << "width=" << w << " shown=" << shown;
        EXPECT_LE(rc.text_width(shown), w + 0.001f);
    }
}

// ---------------------------------------------------------------------------
// Label / Button / Checkbox / RadioButton draw paths
// ---------------------------------------------------------------------------

TEST(TextFitTest, LabelStaysInsideBounds) {
    WidgetRoot root;
    auto* label = root.add_child<Label>("wide label text", TextAlign::Left);
    label->set_bounds(0, 0, 60, 30);

    const Frame f = draw_frame(root, 200, 100);
    const auto quads = atlas_quads(f);
    ASSERT_FALSE(quads.empty());
    // Truncation happened (the full string is far wider than 60px)...
    EXPECT_LT(quads.size(), 15u);
    // ...and no glyph pen starts past the bounds: the baked atlas bills
    // cells (32px) while the pen advances per glyph, so q.x (the pen) is
    // the extent the ellipsis contract controls -- with the full text the
    // trailing pens would run past 60px.
    for (const Quad* q : quads) {
        EXPECT_GE(q->x, -0.5f);
        EXPECT_LT(q->x, 60.0f);
    }
}

TEST(TextFitTest, ButtonLabelInsideRect) {
    WidgetRoot root;
    auto* button = root.add_child<Button>("Stress thread pool", nullptr);
    button->set_bounds(0, 0, 92.7f, 40);

    const Frame f = draw_frame(root, 200, 100);
    const auto quads = atlas_quads(f);
    ASSERT_FALSE(quads.empty());
    EXPECT_LT(quads.size(), 18u); // ellipsized, not the full 18 glyphs
    for (const Quad* q : quads) {
        EXPECT_GE(q->x, 7.5f);   // centered inside the inner width
        EXPECT_LT(q->x, 92.7f);  // no pen past the button rect
    }
}

TEST(TextFitTest, CheckboxLabelStaysRightOfBox) {
    WidgetRoot root;
    auto* cb = root.add_child<Checkbox>(
        "Animate progress (continuous rendering)", false, nullptr);
    cb->set_bounds(0, 0, 92.7f, 28);

    const Frame f = draw_frame(root, 200, 100);
    const auto quads = atlas_quads(f);
    ASSERT_FALSE(quads.empty());
    // box = min(h, 20) = 20; the label must start right of it (the old
    // "keep inside bounds" shift drew the label's middle under the box).
    const float label_x = 20.0f + 8.0f; // box + theme.padding_small
    for (const Quad* q : quads) {
        EXPECT_GE(q->x, label_x - 0.5f);
        EXPECT_LT(q->x, 92.7f); // ellipsized, pens stay inside the widget
    }
}

TEST(TextFitTest, RadioLabelsNeverOverrunTheirWidget) {
    // Side-by-side radios in a narrow column: each label is ellipsized to
    // its own rect, so neither paints over the other's circle/glyphs.
    WidgetRoot root;
    auto* a = root.add_child<RadioButton>("Option A", "g");
    a->set_bounds(0, 0, 41.7f, 24);
    auto* b = root.add_child<RadioButton>("Option B", "g");
    b->set_bounds(46.35f, 0, 41.7f, 24);

    const Frame f = draw_frame(root, 200, 100);
    const auto quads = atlas_quads(f);
    ASSERT_GE(quads.size(), 2u); // both labels draw something
    for (const Quad* q : quads) {
        // Radio A occupies [0, 41.7), radio B [46.35, 88.05).
        const bool in_a = q->x < 44.0f;
        if (in_a) {
            // Label pen starts right of A's circle (18+8) and stays inside
            // A's 41.7px slot: the full label would run its pens past 41.7
            // and paint over B.
            EXPECT_GE(q->x, 25.5f);
            EXPECT_LT(q->x, 41.7f);
        } else {
            EXPECT_GE(q->x, 71.85f); // right of B's circle
            EXPECT_LT(q->x, 88.05f); // and inside B's slot
        }
    }
}

// ---------------------------------------------------------------------------
// ScrollView::set_scroll_y
// ---------------------------------------------------------------------------

TEST(ScrollViewVerticalTest, SetScrollYClampsAndShiftsChildren) {
    WidgetRoot root;
    root.set_bounds(0, 0, 400, 400);
    auto* sv = root.add_child<ScrollView>();
    sv->set_bounds(0, 0, 300, 200);
    sv->set_content_height(600);
    auto* child = sv->add_child<Label>("row", TextAlign::Left);
    child->set_bounds(0, 100, 100, 20);

    // Over-large request clamps to content_height - bounds.h = 400 and
    // shifts the child by the applied delta.
    sv->set_scroll_y(2000);
    EXPECT_FLOAT_EQ(sv->scroll_offset(), 400.0f);
    EXPECT_FLOAT_EQ(child->bounds().y, -300.0f);

    // Negative clamps to 0 (child shifts back).
    sv->set_scroll_y(-5);
    EXPECT_FLOAT_EQ(sv->scroll_offset(), 0.0f);
    EXPECT_FLOAT_EQ(child->bounds().y, 100.0f);

    // In-range value applied verbatim.
    sv->set_scroll_y(123.5f);
    EXPECT_FLOAT_EQ(sv->scroll_offset(), 123.5f);
    EXPECT_FLOAT_EQ(child->bounds().y, -23.5f);

    // Non-scrollable content: everything clamps to 0.
    sv->set_content_height(100);
    sv->set_scroll_y(50);
    EXPECT_FLOAT_EQ(sv->scroll_offset(), 0.0f);
}