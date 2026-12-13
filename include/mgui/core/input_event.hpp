// Unified input event flowing through the lock-free queue from producers
// (Win32 window proc on the UI thread, debug injection from any thread) to
// the UI dispatch loop.
#pragma once

#include "mgui/core/event.hpp"

#include <cstdint>

namespace mgui {

struct InputEvent {
    enum class Kind : uint8_t {
        Mouse = 0,
        Key = 1,
        Char = 2,
        Resize = 3,
        Close = 4,
    };

    Kind kind = Kind::Mouse;
    MouseEvent mouse;
    KeyEvent key;
    uint32_t codepoint = 0;
    ResizeEvent resize;
};

} // namespace mgui