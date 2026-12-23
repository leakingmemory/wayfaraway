// Checks of src/frame.hpp: which X11 windows are framed, and the boxes
// around a frame. Every check is a static_assert as well, so a build that
// succeeds has passed them; running the program lists them for ctest.

#include <cstdint>
#include <cstdio>

#include "frame.hpp"

namespace {

using namespace wfa;

// --- Which X11 windows are framed ------------------------------------------------

// _MOTIF_WM_HINTS as apps write it.
constexpr std::uint32_t mwm_hints_functions = 1u << 0;
constexpr std::uint32_t mwm_hints_decorations = 1u << 1;
constexpr std::uint32_t decor_all = 1u << 0;
constexpr std::uint32_t decor_border = 1u << 1;
constexpr std::uint32_t decor_resizeh = 1u << 2;
constexpr std::uint32_t decor_title = 1u << 3;
constexpr std::uint32_t decor_menu = 1u << 4;
constexpr std::uint32_t decor_minimize = 1u << 5;
constexpr std::uint32_t decor_maximize = 1u << 6;

// What wlroots 0.20 makes of them for wlr_xwayland_surface::decorations
// (read_surface_motif_hints in xwayland/xwm.c).
constexpr std::uint32_t wlroots_decorations(std::uint32_t flags, std::uint32_t decorations)
{
    std::uint32_t result = 0;
    if ((flags & mwm_hints_decorations) && !(decorations & decor_all)) {
        if (!(decorations & decor_border))
            result |= frame::x11::no_border;
        if (!(decorations & decor_title))
            result |= frame::x11::no_title;
    }
    return result;
}

struct X11Case {
    const char* name;
    std::uint32_t mwm_flags;
    std::uint32_t mwm_decorations;
    bool frameless_type;
    bool framed;
};

constexpr X11Case x11_cases[] = {
    { "no Motif hints", 0, 0, false, true },
    { "Motif functions only", mwm_hints_functions, 0, false, true },
    { "GDK_DECOR_ALL", mwm_hints_decorations, decor_all, false, true },
    { "Lazarus GTK2 form, bsSizeable", mwm_hints_decorations,
        decor_border | decor_title | decor_menu | decor_minimize | decor_maximize | decor_resizeh, false, true },
    // No border bit, which used to cost these windows their frame.
    { "Lazarus GTK2 form, bsSingle (all of bhyvemgr's)", mwm_hints_decorations,
        decor_title | decor_menu | decor_minimize | decor_maximize, false, true },
    { "Lazarus GTK2 form, bsSingle with only biSystemMenu", mwm_hints_decorations, decor_title | decor_menu, false,
        true },
    { "Lazarus GTK2 form, bsDialog", mwm_hints_decorations, decor_border | decor_title | decor_menu | decor_minimize,
        false, true },
    { "Lazarus GTK2 form, bsToolWindow", mwm_hints_decorations, decor_title | decor_menu, false, true },
    { "Lazarus GTK2 form, bsNone", mwm_hints_decorations, 0, false, false },
    { "Qt window", mwm_hints_decorations,
        decor_border | decor_resizeh | decor_title | decor_menu | decor_minimize | decor_maximize, false, true },
    { "Qt frameless window, GTK3 header bar", mwm_hints_decorations, 0, false, false },
    { "border without a title bar", mwm_hints_decorations, decor_border | decor_resizeh, false, false },
    { "splash screen", 0, 0, true, false },
    { "splash screen asking for every decoration", mwm_hints_decorations, decor_all, true, false },
};

constexpr bool x11_framed(const X11Case& c)
{
    return frame::x11::wants_frame(wlroots_decorations(c.mwm_flags, c.mwm_decorations), c.frameless_type);
}

constexpr bool x11_all_pass()
{
    for (const X11Case& c : x11_cases) {
        if (x11_framed(c) != c.framed)
            return false;
    }
    return true;
}

static_assert(x11_all_pass(), "an X11 window is framed when it shouldn't be, or the other way round");

// --- Boxes around the frame ---------------------------------------------------------

constexpr bool same(wlr_box a, wlr_box b)
{
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

constexpr wlr_box content{ 100, 200, 640, 480 };
// A second monitor, right of the first.
constexpr wlr_box monitor{ 1920, 0, 1280, 1024 };

struct BoxCase {
    const char* name;
    wlr_box got;
    wlr_box want;
};

constexpr BoxCase box_cases[] = {
    { "frame around a window",
        frame::outer_box(content, true),
        { content.x - retro::frame_left, content.y - retro::frame_top,
            content.width + retro::frame_left + retro::frame_right,
            content.height + retro::frame_top + retro::frame_bottom } },
    { "no frame adds nothing", frame::outer_box(content, false), content },
    { "inner box undoes the outer box", frame::inner_box(frame::outer_box(content, true), true), content },
    { "maximized: the title bar at the monitor's top left",
        frame::inner_box(monitor, true),
        { monitor.x + retro::frame_left, monitor.y + retro::frame_top,
            monitor.width - retro::frame_left - retro::frame_right,
            monitor.height - retro::frame_top - retro::frame_bottom } },
    { "maximized: the frame fills the monitor", frame::outer_box(frame::inner_box(monitor, true), true), monitor },
    { "maximized without a frame fills the monitor", frame::inner_box(monitor, false), monitor },
};

constexpr bool boxes_all_pass()
{
    for (const BoxCase& c : box_cases) {
        if (!same(c.got, c.want))
            return false;
    }
    return true;
}

static_assert(boxes_all_pass(), "a frame box is off");

} // namespace

int main()
{
    int failures = 0;
    for (const X11Case& c : x11_cases) {
        const bool ok = x11_framed(c) == c.framed;
        std::printf("%s X11: %s: %s\n", ok ? "ok  " : "FAIL", c.name, c.framed ? "framed" : "not framed");
        failures += !ok;
    }
    for (const BoxCase& c : box_cases) {
        const bool ok = same(c.got, c.want);
        std::printf("%s box: %s: %d,%d %dx%d\n", ok ? "ok  " : "FAIL", c.name, c.got.x, c.got.y, c.got.width,
            c.got.height);
        failures += !ok;
    }
    return failures == 0 ? 0 : 1;
}
