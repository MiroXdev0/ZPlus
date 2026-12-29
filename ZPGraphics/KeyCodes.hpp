#pragma once

namespace zplus::graphics {

// Maps X11 keysyms to Windows-compatible virtual-key values.
constexpr int portableKeyCode(int key) {
    if (key >= 'a' && key <= 'z') return key - ('a' - 'A');
    switch (key) {
        case 0xff08: return 8;   // XK_BackSpace
        case 0xff0d:             // XK_Return
        case 0xff8d: return 13;  // XK_KP_Enter
        case 0xff1b: return 27;  // XK_Escape
        case 0xff50: return 36;  // XK_Home
        // XK_Left, XK_Up, XK_Right, and XK_Down
        case 0xff51: return 37;
        case 0xff52: return 38;
        case 0xff53: return 39;
        case 0xff54: return 40;
        // XK_Page_Up and XK_Page_Down
        case 0xff55: return 33;
        case 0xff56: return 34;
        case 0xffff: return 46;  // XK_Delete
        default: return key;
    }
}

} // namespace zplus::graphics
