#pragma once

// wlroots headers are C and use `[static N]` array parameters, which C++
// rejects. Pull in their system dependencies first (so they are unaffected),
// then include wlroots with `static` defined away.

#include <ctime>
#include <cstdint>
#include <sys/types.h>

#include <pixman.h>
#include <wayland-server-core.h>
#include <wayland-server-protocol.h>
#include <xkbcommon/xkbcommon.h>

#include <wlr/config.h>
#ifdef WAYFARAWAY_HAVE_XWAYLAND
#if !WLR_HAS_XWAYLAND
#error "wlroots was built without Xwayland support; configure with -DWAYFARAWAY_XWAYLAND=OFF"
#endif
#include <xcb/xcb.h>
#include <xcb/xcb_ewmh.h>
#include <xcb/xcb_icccm.h>
#endif

extern "C" {
#define static
#include <wlr/backend.h>
#include <wlr/backend/headless.h>
#include <wlr/interfaces/wlr_buffer.h>
#include <wlr/interfaces/wlr_keyboard.h>
#include <wlr/render/allocator.h>
#include <wlr/render/pixman.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/types/wlr_buffer.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_primary_selection.h>
#include <wlr/types/wlr_primary_selection_v1.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_subcompositor.h>
#include <wlr/types/wlr_viewporter.h>
#include <wlr/types/wlr_xcursor_manager.h>
#include <wlr/types/wlr_xdg_decoration_v1.h>
#include <wlr/types/wlr_xdg_output_v1.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/util/box.h>
#include <wlr/util/log.h>
#ifdef WAYFARAWAY_HAVE_XWAYLAND
// wlr_xwayland_surface has a member named `class`: it is `class_` here.
#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wkeyword-macro"
#endif
#define class class_
#include <wlr/xwayland.h>
#include <wlr/xwayland/shell.h>
#undef class
#ifdef __clang__
#pragma clang diagnostic pop
#endif
#endif
#undef static
}
