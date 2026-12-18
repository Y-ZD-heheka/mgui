// TextBox Ctrl+Z undo: step-by-step revert of text edits.
//
// Scenarios (acceptance list):
//  (1) typed chars + Backspace x2 undone one step at a time back to "abc";
//  (2) cut with a selection undone restores text; the clipboard keeps the
//      cut payload (undo only reverts text);
//  (3) paste undone removes the pasted text;
//  (4) Ctrl+Z on an empty stack is a no-op;
//  (5) an edit after an undo keeps the history linear (no redo).
//
// Clipboard access mirrors test_textbox_cut.cpp: raw Win32 CF_UNICODETEXT
// with bounded retry on transient foreign holders.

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

// Reads CF_UNICODETEXT as UTF-8 (ASCII-only payloads here).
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

// Replaces the clipboard with `utf8` (ASCII only) and confirms the write
// landed by reading it back; returns false on transient failures.
bool clip_set(const std::string& utf8) {
    if (!clip_open()) return false;
    const size_t wlen = utf8.size() + 1;
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, wlen * sizeof(wchar_t));
    bool ok = false;
    if (mem) {
        if (wchar_t* dst = static_cast<wchar_t*>(GlobalLock(mem))) {
            for (size_t i = 0; i < wlen; ++i) {
                dst[i] = (i < utf8.size())
                             ? static_cast<wchar_t>(
                                   static_cast<unsigned char>(utf8[i]))
                             : wchar_t(0);
            }
            GlobalUnlock(mem);
            ok = SetClipboardData(CF_UNICODETEXT, mem) != nullptr;
            if (!ok) GlobalFree(mem);
        } else {
            GlobalFree(mem);
        }
    }
    CloseClipboard();
    return ok && clip_get() == utf8;
}

void clip_clear() {
    EXPECT_TRUE(clip_open());
    EmptyClipboard();
    CloseClipboard();
}

// Writes `payload` to the clipboard, retrying while a transient holder
// drops the write.
void clip_set_until_landed(const std::string& payload) {
    for (int attempt = 0;; ++attempt) {
        ASSERT_LT(attempt, 10) << "clipboard never accepted the write";
        if (clip_set(payload)) return;
    }
}

KeyEvent key_event(Key k, uint8_t mods) {
    KeyEvent ev;
    ev.key = k;
    ev.down = true;
    ev.mods = mods;
    return ev;
}

// Types `s` through the widget's char path, exactly like a keyboard would.
void type_chars(TextBox& box, const std::string& s) {
    for (char c : s) {
        ASSERT_TRUE(box.on_char(static_cast<uint32_t>(
            static_cast<unsigned char>(c))));
    }
}

// Selects `count` codepoints starting at caret 0 via Shift+Right.
void extend_selection(TextBox& box, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        box.on_key(key_event(Key::Right, ModShift));
    }
}

} // namespace

class TextBoxUndoTest : public ::testing::Test {
protected:
    void SetUp() override { clip_clear(); }
    void TearDown() override { clip_clear(); }
};

// (1) Typed 'abc', Backspace x2, then Ctrl+Z twice: the two deletions are
// reverted one step at a time, landing on "abc" with the caret at the end.
TEST_F(TextBoxUndoTest, StepsBackThroughTypedAndDeleted) {
    TextBox box;
    box.focused = true;

    type_chars(box, "abc");
    ASSERT_EQ(box.text(), "abc");
    ASSERT_EQ(box.caret(), 3u);

    EXPECT_TRUE(box.on_key(key_event(Key::Backspace, ModNone)));
    EXPECT_TRUE(box.on_key(key_event(Key::Backspace, ModNone)));
    ASSERT_EQ(box.text(), "a");
    ASSERT_EQ(box.caret(), 1u);

    // First undo: the second Backspace (restores "ab", caret 2).
    EXPECT_TRUE(box.on_key(key_event(Key::Z, ModCtrl)));
    EXPECT_EQ(box.text(), "ab");
    EXPECT_EQ(box.caret(), 2u);
    EXPECT_FALSE(box.has_selection());

    // Second undo: the first Backspace (restores "abc", caret 3).
    EXPECT_TRUE(box.on_key(key_event(Key::Z, ModCtrl)));
    EXPECT_EQ(box.text(), "abc");
    EXPECT_EQ(box.caret(), 3u); // end of text
    EXPECT_FALSE(box.has_selection());
}

// (2) Selection + Ctrl+X, then Ctrl+Z: the cut text and caret position come
// back while the clipboard keeps the cut payload -- undo only reverts text.
TEST_F(TextBoxUndoTest, CutUndoRestoresTextNotClipboard) {
    std::string seen;
    TextBox box("", [&](const std::string& s) { seen = s; });
    box.focused = true;

    // Cut "hello" off "hello world", re-running while a transient clipboard
    // holder drops the widget's write (same pattern as test_textbox_cut).
    for (int attempt = 0;; ++attempt) {
        ASSERT_LT(attempt, 10) << "clipboard never accepted the cut write";
        box.set_text("hello world");
        box.on_key(key_event(Key::Home, ModNone)); // caret/anchor to 0
        extend_selection(box, 5);
        ASSERT_TRUE(box.has_selection());
        ASSERT_EQ(box.selected_text(), "hello");
        ASSERT_TRUE(box.on_key(key_event(Key::X, ModCtrl)));
        if (clip_get() == "hello") break;
    }
    ASSERT_EQ(box.text(), " world");
    ASSERT_EQ(box.caret(), 0u);

    seen.clear();
    EXPECT_TRUE(box.on_key(key_event(Key::Z, ModCtrl)));

    EXPECT_EQ(box.text(), "hello world");
    EXPECT_EQ(box.caret(), 5u);         // caret where the selection ended
    EXPECT_FALSE(box.has_selection());  // undo clears the selection
    EXPECT_EQ(seen, "hello world");     // on_change fired for the restore
    EXPECT_EQ(clip_get(), "hello");     // clipboard untouched by undo
}

// (3) Ctrl+V pastes at the caret, Ctrl+Z removes the pasted text and
// restores the pre-paste state.
TEST_F(TextBoxUndoTest, PasteUndoRemovesPastedText) {
    TextBox box;
    box.focused = true;
    box.set_text("ab"); // caret parks at the end (2)
    ASSERT_EQ(box.caret(), 2u);

    clip_set_until_landed("XY");
    EXPECT_TRUE(box.on_key(key_event(Key::V, ModCtrl)));
    ASSERT_EQ(box.text(), "abXY");
    ASSERT_EQ(box.caret(), 4u);

    EXPECT_TRUE(box.on_key(key_event(Key::Z, ModCtrl)));
    EXPECT_EQ(box.text(), "ab");
    EXPECT_EQ(box.caret(), 2u);
    EXPECT_FALSE(box.has_selection());
}

// (4) Ctrl+Z with an empty undo stack: consumed as a no-op, text untouched.
TEST_F(TextBoxUndoTest, EmptyStackIsNoop) {
    TextBox box;
    box.focused = true;
    box.set_text("hello"); // programmatic set, no edit snapshots

    EXPECT_TRUE(box.on_key(key_event(Key::Z, ModCtrl)));
    EXPECT_EQ(box.text(), "hello");
    EXPECT_EQ(box.caret(), 5u);
    EXPECT_FALSE(box.has_selection());

    // Repeated presses on the empty stack stay inert.
    EXPECT_TRUE(box.on_key(key_event(Key::Z, ModCtrl)));
    EXPECT_EQ(box.text(), "hello");
}

// (5) Linear history: after an undo, the next edit starts a fresh history
// -- further Ctrl+Z presses only walk back the new edits, never redo or
// reach the pre-undo entries.
TEST_F(TextBoxUndoTest, EditAfterUndoTruncatesHistory) {
    TextBox box;
    box.focused = true;

    type_chars(box, "a");
    ASSERT_EQ(box.text(), "a");
    EXPECT_TRUE(box.on_key(key_event(Key::Z, ModCtrl))); // undo the 'a'
    ASSERT_EQ(box.text(), "");

    // Fresh edit after the undo.
    type_chars(box, "b");
    ASSERT_EQ(box.text(), "b");
    EXPECT_TRUE(box.on_key(key_event(Key::Z, ModCtrl))); // undo the 'b'
    EXPECT_EQ(box.text(), "");
    EXPECT_EQ(box.caret(), 0u);

    // The old 'a' entry is gone: the stack is empty again.
    EXPECT_TRUE(box.on_key(key_event(Key::Z, ModCtrl)));
    EXPECT_EQ(box.text(), "");

    // Two-entry new history walks back in order.
    type_chars(box, "x");
    type_chars(box, "y");
    ASSERT_EQ(box.text(), "xy");
    EXPECT_TRUE(box.on_key(key_event(Key::Z, ModCtrl)));
    EXPECT_EQ(box.text(), "x");
    EXPECT_TRUE(box.on_key(key_event(Key::Z, ModCtrl)));
    EXPECT_EQ(box.text(), "");
}