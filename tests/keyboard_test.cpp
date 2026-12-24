// Checks of src/keyboard.hpp: that the keys an RDP client sends end up as the
// right keysyms, whatever the environment says about xkb rules, and that the
// layout can still be chosen there.

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <utility>

#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon.h>

#include "keyboard.hpp"

namespace {

using namespace wfa;

constexpr bool extended = true;

struct KeyCase {
    const char* name;
    std::uint8_t scancode;
    bool extended;
    std::uint32_t code;
    xkb_keysym_t sym;
};

// With the US layout and Num Lock off.
constexpr KeyCase key_cases[] = {
    { "A", 0x1E, false, KEY_A, XKB_KEY_a },
    { "Enter", 0x1C, false, KEY_ENTER, XKB_KEY_Return },
    { "Up", 0x48, extended, KEY_UP, XKB_KEY_Up },
    { "Down", 0x50, extended, KEY_DOWN, XKB_KEY_Down },
    { "Left", 0x4B, extended, KEY_LEFT, XKB_KEY_Left },
    { "Right", 0x4D, extended, KEY_RIGHT, XKB_KEY_Right },
    { "Home", 0x47, extended, KEY_HOME, XKB_KEY_Home },
    { "End", 0x4F, extended, KEY_END, XKB_KEY_End },
    { "Page Up", 0x49, extended, KEY_PAGEUP, XKB_KEY_Page_Up },
    { "Page Down", 0x51, extended, KEY_PAGEDOWN, XKB_KEY_Page_Down },
    { "Insert", 0x52, extended, KEY_INSERT, XKB_KEY_Insert },
    { "Delete", 0x53, extended, KEY_DELETE, XKB_KEY_Delete },
    { "left Ctrl", 0x1D, false, KEY_LEFTCTRL, XKB_KEY_Control_L },
    { "right Ctrl", 0x1D, extended, KEY_RIGHTCTRL, XKB_KEY_Control_R },
    { "left Alt", 0x38, false, KEY_LEFTALT, XKB_KEY_Alt_L },
    { "right Alt", 0x38, extended, KEY_RIGHTALT, XKB_KEY_Alt_R },
    { "left Windows key", 0x5B, extended, KEY_LEFTMETA, XKB_KEY_Super_L },
    { "right Windows key", 0x5C, extended, KEY_RIGHTMETA, XKB_KEY_Super_R },
    { "Print Screen", 0x37, extended, KEY_SYSRQ, XKB_KEY_Print },
    // The keypad shares its scancodes with the keys above.
    { "keypad 8", 0x48, false, KEY_KP8, XKB_KEY_KP_Up },
    { "keypad 2", 0x50, false, KEY_KP2, XKB_KEY_KP_Down },
    { "keypad Enter", 0x1C, extended, KEY_KPENTER, XKB_KEY_KP_Enter },
    { "keypad /", 0x35, extended, KEY_KPSLASH, XKB_KEY_KP_Divide },
    { "no such key", 0x7F, extended, 0, XKB_KEY_NoSymbol },
};

struct LayoutCase {
    const char* name;
    const char* layout;
    const char* variant;
    const char* options;
    std::uint32_t code;
    xkb_keysym_t sym;
};

constexpr LayoutCase layout_cases[] = {
    { "layout no", "no", nullptr, nullptr, KEY_SEMICOLON, XKB_KEY_oslash },
    { "layout no: right Alt is AltGr", "no", nullptr, nullptr, KEY_RIGHTALT, XKB_KEY_ISO_Level3_Shift },
    { "layout us, variant dvorak", "us", "dvorak", nullptr, KEY_S, XKB_KEY_o },
    { "options ctrl:nocaps", nullptr, nullptr, "ctrl:nocaps", KEY_CAPSLOCK, XKB_KEY_Control_L },
    { "a layout that does not exist gives us", "nosuchlayout", nullptr, nullptr, KEY_SEMICOLON, XKB_KEY_semicolon },
};

void set_environment(const char* rules, const char* layout, const char* variant, const char* options)
{
    for (auto [name, value] : { std::pair{ "XKB_DEFAULT_RULES", rules }, { "XKB_DEFAULT_MODEL", nullptr },
             { "XKB_DEFAULT_LAYOUT", layout }, { "XKB_DEFAULT_VARIANT", variant },
             { "XKB_DEFAULT_OPTIONS", options } }) {
        if (value)
            setenv(name, value, 1);
        else
            unsetenv(name);
    }
}

// What a fresh keymap from the environment makes of a Linux input code.
xkb_keysym_t keysym(std::uint32_t code)
{
    xkb_keymap* keymap = keyboard::create_keymap();
    if (!keymap)
        return XKB_KEY_NoSymbol;
    xkb_state* state = xkb_state_new(keymap);
    const xkb_keysym_t sym = xkb_state_key_get_one_sym(state, code + 8);
    xkb_state_unref(state);
    xkb_keymap_unref(keymap);
    return sym;
}

bool check(bool ok, const char* rules, const char* name, std::uint32_t code, xkb_keysym_t sym)
{
    char sym_name[64];
    xkb_keysym_get_name(sym, sym_name, sizeof(sym_name));
    std::printf("%s rules %s: %s: code %u, %s\n", ok ? "ok  " : "FAIL", rules ? rules : "unset", name, code, sym_name);
    return ok;
}

} // namespace

int main()
{
    int failures = 0;
    // The codes are always evdev ones, so the rules must not follow the
    // environment: "base" numbers the arrows and the keys around them
    // differently.
    for (const char* rules : { static_cast<const char*>(nullptr), "evdev", "base" }) {
        set_environment(rules, nullptr, nullptr, nullptr);
        for (const KeyCase& c : key_cases) {
            const std::uint32_t code = keyboard::input_code(c.scancode, c.extended);
            const xkb_keysym_t sym = code ? keysym(code) : XKB_KEY_NoSymbol;
            failures += !check(code == c.code && sym == c.sym, rules, c.name, code, sym);
        }
        for (const LayoutCase& c : layout_cases) {
            set_environment(rules, c.layout, c.variant, c.options);
            const xkb_keysym_t sym = keysym(c.code);
            failures += !check(sym == c.sym, rules, c.name, c.code, sym);
        }
    }
    return failures == 0 ? 0 : 1;
}
