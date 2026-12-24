#include "keyboard.hpp"

#include <cstdlib>

#include <winpr/input.h>

#include "wlr.hpp"

namespace wfa::keyboard {

std::uint32_t input_code(std::uint8_t scancode, bool extended)
{
    DWORD vk
        = GetVirtualKeyCodeFromVirtualScanCode(extended ? scancode | KBDEXT : scancode, WINPR_KBD_TYPE_IBM_ENHANCED);
    // WinPR drops the extended bit here, but its next table is keyed on it:
    // without it, the arrows and all other extended keys are not found.
    if (extended)
        vk |= KBDEXT;
    // WinPR 3's EVDEV type gives Linux input codes (KEY_*), which is what
    // wlroots expects; its XKB type would be these plus 8. 0 means unmapped.
    if (const DWORD code = GetKeycodeFromVirtualKeyCode(vk, WINPR_KEYCODE_TYPE_EVDEV))
        return code;
    return GetKeycodeFromVirtualKeyCode(vk & 0xFF, WINPR_KEYCODE_TYPE_EVDEV);
}

xkb_keymap* create_keymap()
{
    xkb_context* context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (!context) {
        wlr_log(WLR_ERROR, "Keyboard: no xkb context (is xkeyboard-config installed?)");
        return nullptr;
    }

    // The codes are Linux input codes on every system, so the rules have to be
    // evdev's, whatever the default: "base" numbers the arrows differently.
    // nullptr for the rest honours XKB_DEFAULT_LAYOUT etc. from the environment.
    xkb_rule_names names{ .rules = "evdev" };
    xkb_keymap* keymap = xkb_keymap_new_from_names(context, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
    if (!keymap) {
        const char* layout = std::getenv("XKB_DEFAULT_LAYOUT");
        wlr_log(WLR_ERROR, "Keyboard: no keymap for XKB_DEFAULT_LAYOUT=%s and the other XKB_DEFAULT_* variables; "
                           "using US English", layout ? layout : "");
        // Empty, not nullptr: that would ask the environment again.
        names = { .rules = "evdev", .model = "pc105", .layout = "us", .variant = "", .options = "" };
        keymap = xkb_keymap_new_from_names(context, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
    }
    xkb_context_unref(context);

    if (!keymap) {
        wlr_log(WLR_ERROR, "Keyboard: no keymap for US English either (is xkeyboard-config installed?)");
        return nullptr;
    }
    const char* name = xkb_keymap_layout_get_name(keymap, 0);
    wlr_log(WLR_INFO, "Keyboard layout: %s", name ? name : "unnamed");
    return keymap;
}

} // namespace wfa::keyboard
