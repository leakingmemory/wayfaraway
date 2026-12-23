#pragma once

#include <cstdint>

#include "retro_theme.hpp"
#include "wlr.hpp"

// Rules for server-side window frames, as pure functions so that
// tests/frame_test.cpp can check them without a compositor.
namespace wfa::frame {

// How far the frame reaches out from the window geometry on each side:
// nothing for a window without one.
struct Extents {
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;
};

constexpr Extents extents(bool decorated)
{
    if (!decorated)
        return {};
    return { retro::frame_left, retro::frame_top, retro::frame_right, retro::frame_bottom };
}

// The window geometry `content` with its frame around it.
constexpr wlr_box outer_box(wlr_box content, bool decorated)
{
    const Extents e = extents(decorated);
    return { content.x - e.left, content.y - e.top, content.width + e.left + e.right,
        content.height + e.top + e.bottom };
}

// The window geometry whose frame exactly fills `outer`: where a maximized
// window goes on its monitor, and the most room a window can have there.
constexpr wlr_box inner_box(wlr_box outer, bool decorated)
{
    const Extents e = extents(decorated);
    return { outer.x + e.left, outer.y + e.top, outer.width - e.left - e.right, outer.height - e.top - e.bottom };
}

} // namespace wfa::frame

namespace wfa::frame::x11 {

// The bits of wlr_xwayland_surface::decorations, which is wlroots' reading of
// the window's _MOTIF_WM_HINTS. It is 0 (all decorations) for a window
// without the hints too.
inline constexpr std::uint32_t no_border = 1; // WLR_XWAYLAND_SURFACE_DECORATIONS_NO_BORDER
inline constexpr std::uint32_t no_title = 2; // WLR_XWAYLAND_SURFACE_DECORATIONS_NO_TITLE

// Whether an X11 window gets the frame. One that asks for a title bar does,
// with or without a border: Lazarus GTK2 forms of fixed size (BorderStyle
// bsSingle) ask for a title bar and buttons but no border. Windows that want
// no title bar draw their own (GTK3 header bars, Qt frameless windows); so do
// splash screens, panels and the like, which `frameless_type` says.
constexpr bool wants_frame(std::uint32_t decorations, bool frameless_type)
{
    return !(decorations & no_title) && !frameless_type;
}

} // namespace wfa::frame::x11
