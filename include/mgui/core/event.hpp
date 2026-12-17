// Input and application event types shared by the platform layer and the
// widget system.
#pragma once

#include <cstdint>
#include <string>

namespace mgui {

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;
};

enum class MouseButton : uint8_t { Left = 0, Right = 1, Middle = 2 };

enum class MouseEventType : uint8_t { Down = 0, Up = 1, Move = 2, Scroll = 3 };

// Modifier keys held during an event (Ctrl/Shift/Alt).
enum KeyMods : uint8_t {
    ModNone = 0,
    ModCtrl = 1,
    ModShift = 2,
    ModAlt = 4,
};

struct MouseEvent {
    MouseEventType type = MouseEventType::Move;
    MouseButton button = MouseButton::Left;
    Vec2 pos;          // client-area coordinates, pixels
    Vec2 pixel_delta;  // movement delta for this event
    float scroll_delta = 0.0f; // positive = scroll up (wheel away from user)
    // Modifier keys held during this event (ModNone by default: events
    // constructed without modifiers are unaffected).
    uint8_t mods = ModNone;
};

enum class Key : uint8_t {
    Unknown = 0,
    Backspace, Enter, Tab, Escape, Space,
    Left, Right, Up, Down,
    Home, End, PageUp, PageDown,
    Delete, Insert,
    Shift, Control, Alt,
    A, V, C, X, Z, Y,
    F1, F2, F3, F5, F11, F12,
};

struct KeyEvent {
    Key key = Key::Unknown;
    bool down = false;
    bool repeat = false;
    uint32_t unicode = 0; // UTF-32 codepoint for WM_CHAR, else 0
    uint8_t mods = ModNone;
};

struct ResizeEvent {
    int width = 0;
    int height = 0;
};

} // namespace mgui