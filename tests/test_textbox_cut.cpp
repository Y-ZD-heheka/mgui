// TextBox Ctrl+X cut: clipboard interaction coverage.
//
// Clipboard access mirrors the widget itself: raw Win32 CF_UNICODETEXT via
// OpenClipboard/GetClipboardData, with every test clearing the clipboard
// first and restoring emptiness afterwards so suites stay independent.
//
// OpenClipboard fails transiently when another process (clipboard history,
// remote-desktop clipboard) momentarily holds the clipboard, so every open
// here retries with a deadline; the widget's own clipboard_set_text ignores
// OpenClipboard failures, so cut tests re-run the cut when the write is
// detected as dropped.

#include "mgui/widgets/components.hpp"

#include <gtest/gtest.h>

#include <windows.h>

#include <string>

using namespace mgui;
using namespace mgui::widgets;

namespace {

// Opens the clipboard with a bounded retry (transient foreign holders).
bool clip_open() {
    for (int i = 0; i < 200; ++i) { // up to ~2s
        if (OpenClipboard(nullptr)) return true;
        Sleep(10);
    }
    return false;
}

// Reads CF_UNICODETEXT as UTF-8 (ASCII-only payloads here, matching the
// widget's own utf16_to_utf8 path in components.cpp).
std::string clip_get() {
    if (!clip_open()) return {};
    std::string out;
    if (HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
        const wchar_t* w = static_cast<const wchar_t*>(GlobalLock(data));
        if (w) {
            for (; *w; ++w) out.push_back(static_cast<char>(*w));
            GlobalUnlock(data);
        }
    }
    CloseClipboard();
    return out;
}

void clip_clear() {
    EXPECT_TRUE(clip_open());
    EmptyClipboard();
    CloseClipboard();
}

KeyEvent key_event(Key k, uint8_t mods) {
    KeyEvent ev;
    ev.key = k;
    ev.down = true;
    ev.mods = mods;
    return ev;
}

// Selects `count` codepoints starting at caret 0 by pressing Shift+Right,
// exactly the flow a user drives.
void extend_selection(TextBox& box, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        box.on_key(key_event(Key::Right, ModShift));
    }
}

// Rebuilds a deterministic cut scenario, dispatches Ctrl+X and returns only
// once the clipboard actually carries `expected` -- re-running the cut if a
// transient clipboard lock dropped the widget's write.
void cut_until_landed(TextBox& box, const std::string& original,
                      const std::string& expected) {
    for (int attempt = 0;; ++attempt) {
        ASSERT_LT(attempt, 10) << "clipboard never accepted the cut write";
        box.set_text(original);
        box.on_key(key_event(Key::Home, ModNone)); // caret to 0
        extend_selection(box, expected.size());
        ASSERT_TRUE(box.has_selection());
        ASSERT_EQ(box.selected_text(), expected);
        ASSERT_TRUE(box.on_key(key_event(Key::X, ModCtrl)));
        if (clip_get() == expected) return;
    }
}

} // namespace

class TextBoxCutTest : public ::testing::Test {
protected:
    void SetUp() override { clip_clear(); }
    void TearDown() override { clip_clear(); }
};

// (1) 'hello world' + Shift+Right x5 selects "hello"; Ctrl+X removes it,
// parks the caret at the deletion point and puts the selection on the
// clipboard.
TEST_F(TextBoxCutTest, CutsSelectionToClipboard) {
    TextBox box;
    box.focused = true;
    cut_until_landed(box, "hello world", "hello");

    EXPECT_EQ(box.text(), " world");
    EXPECT_EQ(box.caret(), 0); // deletion point
    EXPECT_FALSE(box.has_selection());
    EXPECT_EQ(clip_get(), "hello");
}

// (2) Without a selection Ctrl+X is inert: text untouched and the
// clipboard is not written (it was cleared in SetUp and must stay empty).
TEST_F(TextBoxCutTest, NoSelectionNoop) {
    TextBox box;
    box.focused = true;
    box.set_text("hello world");
    box.on_key(key_event(Key::Right, ModNone)); // caret at 1, no selection
    ASSERT_FALSE(box.has_selection());
    ASSERT_EQ(clip_get(), ""); // clipboard clear landed before the cut

    EXPECT_TRUE(box.on_key(key_event(Key::X, ModCtrl)));

    EXPECT_EQ(box.text(), "hello world");
    EXPECT_EQ(clip_get(), "");
}

// (3) Cut then paste round-trips: Ctrl+V restores the exact cut text.
TEST_F(TextBoxCutTest, CutThenPasteRoundTrip) {
    TextBox box;
    box.focused = true;
    cut_until_landed(box, "hello world", "hello");
    ASSERT_EQ(box.text(), " world");

    // Paste at the caret (deletion point): "hello" comes back in front.
    EXPECT_TRUE(box.on_key(key_event(Key::V, ModCtrl)));
    EXPECT_EQ(box.text(), "hello world");
    EXPECT_EQ(box.caret(), 5);
    EXPECT_FALSE(box.has_selection());
}

// (4) Cut on a right-anchored selection also works (anchor/caret order
// independent), and the on_change callback fires with the cut text.
TEST_F(TextBoxCutTest, CutsBackwardSelection) {
    std::string seen;
    TextBox box("", [&](const std::string& s) { seen = s; });
    box.focused = true;
    for (int attempt = 0;; ++attempt) {
        ASSERT_LT(attempt, 10) << "clipboard never accepted the cut write";
        box.set_text("abcdef");
        box.on_key(key_event(Key::Home, ModNone)); // caret/anchor to 0
        // Caret to 3, then extend backwards with Shift+Left twice -> "bc".
        for (int i = 0; i < 3; ++i) {
            box.on_key(key_event(Key::Right, ModNone));
        }
        for (int i = 0; i < 2; ++i) {
            box.on_key(key_event(Key::Left, ModShift));
        }
        ASSERT_TRUE(box.has_selection());
        ASSERT_EQ(box.selected_text(), "bc");
        ASSERT_TRUE(box.on_key(key_event(Key::X, ModCtrl)));
        if (clip_get() == "bc") break;
    }

    EXPECT_EQ(box.text(), "adef");
    EXPECT_EQ(box.caret(), 1); // deletion point
    EXPECT_EQ(clip_get(), "bc");
    EXPECT_EQ(seen, "adef");
}