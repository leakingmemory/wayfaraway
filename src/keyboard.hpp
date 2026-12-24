#pragma once

#include <cstdint>

struct xkb_keymap;

// The way from an RDP client's keys to keysyms, in two steps: RDP scancodes to
// Linux input codes, and the keymap that gives those their meaning. Apart from
// Server and RdpPeer so that the tests can reach it.
namespace wfa::keyboard {

// The Linux input code (KEY_*) of an RDP scancode, or 0 if it has none.
// `extended` is KBD_FLAGS_EXTENDED: it tells the arrows and their neighbours,
// the right Ctrl and Alt and the Windows keys from the keypad and left ones.
std::uint32_t input_code(std::uint8_t scancode, bool extended);

// The keymap for those codes, in the layout XKB_DEFAULT_LAYOUT and friends ask
// for, or US English if that one can't be had. The caller owns the reference.
// Null if there is no keymap at all, which has been logged then.
xkb_keymap* create_keymap();

} // namespace wfa::keyboard
