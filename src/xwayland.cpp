#include "xwayland.hpp"

#include <algorithm>
#include <cstdint>

#include "frame.hpp"
#include "server.hpp"

namespace wfa {

static_assert(frame::x11::no_border == static_cast<std::uint32_t>(WLR_XWAYLAND_SURFACE_DECORATIONS_NO_BORDER));
static_assert(frame::x11::no_title == static_cast<std::uint32_t>(WLR_XWAYLAND_SURFACE_DECORATIONS_NO_TITLE));

namespace {

// Menus, tooltips and the like place themselves; every other X11 window is
// a view.
void manage(Server& server, wlr_xwayland_surface* xsurface)
{
    if (xsurface->override_redirect) {
        new XwaylandUnmanaged(server, xsurface);
        return;
    }
    auto view = std::make_unique<XwaylandView>(server, xsurface);
    XwaylandView* raw = view.get();
    server.add_view(std::move(view));
    raw->sync();
}

// Windows of these types are never framed: they are not windows one moves
// about, and draw what they need themselves.
bool has_frameless_type(const wlr_xwayland_surface* xsurface)
{
    static constexpr wlr_xwayland_net_wm_window_type types[] = {
        WLR_XWAYLAND_NET_WM_WINDOW_TYPE_DESKTOP,
        WLR_XWAYLAND_NET_WM_WINDOW_TYPE_DOCK,
        WLR_XWAYLAND_NET_WM_WINDOW_TYPE_SPLASH,
        WLR_XWAYLAND_NET_WM_WINDOW_TYPE_MENU,
        WLR_XWAYLAND_NET_WM_WINDOW_TYPE_DROPDOWN_MENU,
        WLR_XWAYLAND_NET_WM_WINDOW_TYPE_POPUP_MENU,
        WLR_XWAYLAND_NET_WM_WINDOW_TYPE_TOOLTIP,
        WLR_XWAYLAND_NET_WM_WINDOW_TYPE_NOTIFICATION,
        WLR_XWAYLAND_NET_WM_WINDOW_TYPE_COMBO,
        WLR_XWAYLAND_NET_WM_WINDOW_TYPE_DND,
    };
    return std::ranges::any_of(
        types, [xsurface](auto type) { return wlr_xwayland_surface_has_window_type(xsurface, type); });
}

void configure(wlr_xwayland_surface* xsurface, int x, int y, int width, int height)
{
    wlr_xwayland_surface_configure(xsurface, static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
        static_cast<std::uint16_t>(std::clamp(width, 1, 0xffff)),
        static_cast<std::uint16_t>(std::clamp(height, 1, 0xffff)));
}

} // namespace

// --- Xwayland -----------------------------------------------------------------

std::unique_ptr<Xwayland> Xwayland::create(Server& server, wl_display* display, wlr_compositor* compositor,
    wlr_xcursor_manager* cursors)
{
    // Lazy: Xwayland only runs once an X11 client connects.
    wlr_xwayland* xwayland = wlr_xwayland_create(display, compositor, true);
    if (!xwayland) {
        wlr_log(WLR_ERROR, "Xwayland is not available (is it installed?), so X11 apps can't run; "
                           "DISPLAY stays unset");
        return nullptr;
    }

    // The root window's cursor, for X11 windows that don't set their own.
    if (wlr_xcursor* xcursor = wlr_xcursor_manager_get_xcursor(cursors, "default", 1)) {
        wlr_xcursor_image* image = xcursor->images[0];
        wlr_xwayland_set_cursor(xwayland, wlr_xcursor_image_get_buffer(image), image->hotspot_x, image->hotspot_y);
    }

    wlr_log(WLR_INFO, "Xwayland: DISPLAY=%s, started when an X11 app connects", xwayland->display_name);
    return std::unique_ptr<Xwayland>(new Xwayland(server, display, xwayland));
}

Xwayland::Xwayland(Server& server, wl_display* display, wlr_xwayland* xwayland)
    : m_server(server)
    , m_display(display)
    , m_xwayland(xwayland)
    , m_display_name(xwayland->display_name)
{
    // For the clipboard, and for input to reach X11 windows.
    wlr_xwayland_set_seat(xwayland, server.seat());
    wl_display_set_global_filter(display, &Xwayland::filter_global, this);

    m_new_surface.connect(&xwayland->events.new_surface, [this](void* data) {
        manage(m_server, static_cast<wlr_xwayland_surface*>(data));
    });
    m_ready.connect(&xwayland->events.ready, [this](void*) {
        wlr_log(WLR_INFO, "Xwayland is running on %s", m_display_name.c_str());
    });
    m_destroy.connect(&xwayland->events.destroy, [this](void*) {
        wlr_log(WLR_ERROR, "Xwayland went away; X11 apps can't run any more");
        finish();
    });
}

Xwayland::~Xwayland()
{
    if (wlr_xwayland* xwayland = m_xwayland) {
        finish();
        // Destroys the remaining X11 windows too.
        wlr_xwayland_destroy(xwayland);
    }
}

void Xwayland::finish()
{
    m_new_surface.disconnect();
    m_ready.disconnect();
    m_destroy.disconnect();
    wl_display_set_global_filter(m_display, nullptr, nullptr);
    m_xwayland = nullptr;
}

bool Xwayland::filter_global(const wl_client* client, const wl_global* global, void* data)
{
    const wlr_xwayland* xwayland = static_cast<const Xwayland*>(data)->m_xwayland;
    if (xwayland && xwayland->shell_v1 && global == xwayland->shell_v1->global)
        return xwayland->server && client == xwayland->server->client;
    return true;
}

// --- Managed windows ------------------------------------------------------------

XwaylandView::XwaylandView(Server& server, wlr_xwayland_surface* xsurface)
    : View(server)
    , m_xsurface(xsurface)
{
    set_position(xsurface->x, xsurface->y);

    // The wlr_surface comes and goes with the X11 window's mapping.
    m_associate.connect(&xsurface->events.associate, [this](void*) { associate(); });
    m_dissociate.connect(&xsurface->events.dissociate, [this](void*) {
        m_map.disconnect();
        m_unmap.disconnect();
        m_commit.disconnect();
    });
    m_destroy.connect(&xsurface->events.destroy, [this](void*) {
        // Deletes `this`.
        m_server.view_destroyed(this);
    });

    m_map_request.connect(&xsurface->events.map_request, [this](void*) {
        // Windows bigger than the monitor, frame included, are made to fit.
        const wlr_box room = frame::inner_box(output_box(), true);
        const int width = std::min<int>(m_xsurface->width, room.width);
        const int height = std::min<int>(m_xsurface->height, room.height);
        if (width != m_xsurface->width || height != m_xsurface->height) {
            set_position(m_xsurface->x, m_xsurface->y);
            request_size(width, height);
        }
    });
    m_request_configure.connect(&xsurface->events.request_configure, [this](void* data) {
        auto* event = static_cast<wlr_xwayland_surface_configure_event*>(data);
        if (mapped() && maximized()) {
            // It stays put, but ICCCM wants an answer all the same.
            configure(m_xsurface, x(), y(), m_xsurface->width, m_xsurface->height);
            return;
        }
        // X11 apps place and size their windows themselves.
        set_position(event->x, event->y);
        request_size(event->width, event->height);
    });
    m_request_move.connect(&xsurface->events.request_move, [this](void*) {
        m_server.begin_interactive(this, false, 0);
    });
    m_request_resize.connect(&xsurface->events.request_resize, [this](void* data) {
        auto* event = static_cast<wlr_xwayland_resize_event*>(data);
        m_server.begin_interactive(this, true, event->edges);
    });
    // wlroots has already updated the state to what the client asked for.
    m_request_maximize.connect(&xsurface->events.request_maximize, [this](void*) {
        if (mapped())
            follow_maximized(m_xsurface->maximized_horz && m_xsurface->maximized_vert);
    });
    m_request_fullscreen.connect(&xsurface->events.request_fullscreen, [this](void*) {
        // As for Wayland windows, fullscreen is shown maximized.
        if (mapped())
            follow_maximized(m_xsurface->fullscreen);
    });
    m_request_minimize.connect(&xsurface->events.request_minimize, [this](void* data) {
        auto* event = static_cast<wlr_xwayland_minimize_event*>(data);
        if (!mapped())
            return;
        if (event->minimize)
            m_server.minimize_view(this);
        else
            m_server.activate_view(this);
    });
    m_request_activate.connect(&xsurface->events.request_activate, [this](void*) { m_server.activate_view(this); });
    m_request_close.connect(&xsurface->events.request_close, [this](void*) { close(); });
    m_set_title.connect(&xsurface->events.set_title, [this](void*) {
        update_frame();
        m_server.view_title_changed(this);
    });
    // Either can take the frame away or bring it back.
    m_set_decorations.connect(&xsurface->events.set_decorations, [this](void*) { update_frame(); });
    m_set_window_type.connect(&xsurface->events.set_window_type, [this](void*) { update_frame(); });
    m_set_override_redirect.connect(&xsurface->events.set_override_redirect, [this](void*) {
        if (!m_xsurface->override_redirect)
            return;
        // A menu or the like after all.
        wlr_xwayland_surface* xsurface = m_xsurface;
        Server& server = m_server;
        if (mapped())
            unmap();
        server.view_destroyed(this); // deletes `this`
        manage(server, xsurface);
    });
}

XwaylandView::~XwaylandView() = default;

void XwaylandView::sync()
{
    if (!m_xsurface->surface)
        return;
    associate();
    if (m_xsurface->surface->mapped)
        map();
}

void XwaylandView::associate()
{
    wlr_surface* surface = m_xsurface->surface;
    m_map.connect(&surface->events.map, [this](void*) { map(); });
    m_unmap.connect(&surface->events.unmap, [this](void*) { unmap(); });
    // The size may have changed.
    m_commit.connect(&surface->events.commit, [this](void*) { update_frame(); });
}

void XwaylandView::map()
{
    m_content = wlr_scene_subsurface_tree_create(m_root, m_xsurface->surface);
    if (m_content) {
        // Goes with the surface, or in unmap().
        m_content_destroy.connect(&m_content->node.events.destroy, [this](void*) {
            m_content_destroy.disconnect();
            m_content = nullptr;
        });
    }
    set_position(m_xsurface->x, m_xsurface->y);
    // What decides the frame, for when it isn't what one expects (-v).
    wlr_log(WLR_DEBUG, "X11 window 0x%x \"%s\" (class %s): %dx%d at %d,%d, Motif decorations %u%s: %s",
        m_xsurface->window_id, title().c_str(), app_id().c_str(), m_xsurface->width, m_xsurface->height, x(), y(),
        m_xsurface->decorations, has_frameless_type(m_xsurface) ? ", frameless window type" : "",
        wants_frame() ? "framed" : "not framed");
    handle_map();
    // Asked for before it was mapped, perhaps.
    follow_maximized(m_xsurface->fullscreen || (m_xsurface->maximized_horz && m_xsurface->maximized_vert));
}

void XwaylandView::unmap()
{
    handle_unmap();
    if (m_content)
        wlr_scene_node_destroy(&m_content->node);
}

wlr_box XwaylandView::geometry() const
{
    // What the client has drawn, which can lag behind what it was asked for.
    if (const wlr_surface* surface = m_xsurface->surface; surface && surface->mapped)
        return { 0, 0, surface->current.width, surface->current.height };
    return { 0, 0, m_xsurface->width, m_xsurface->height };
}

void XwaylandView::request_size(int width, int height)
{
    // Within the window's own limits, which X11 apps often leave to the
    // window manager.
    if (const xcb_size_hints_t* hints = m_xsurface->size_hints) {
        if (hints->flags & XCB_ICCCM_SIZE_HINT_P_MAX_SIZE) {
            if (hints->max_width > 0)
                width = std::min(width, hints->max_width);
            if (hints->max_height > 0)
                height = std::min(height, hints->max_height);
        }
        if (hints->flags & XCB_ICCCM_SIZE_HINT_P_MIN_SIZE) {
            width = std::max(width, hints->min_width);
            height = std::max(height, hints->min_height);
        }
    }
    configure(m_xsurface, x(), y(), width, height);
}

bool XwaylandView::placed_by_client() const
{
    const xcb_size_hints_t* hints = m_xsurface->size_hints;
    return hints && (hints->flags & (XCB_ICCCM_SIZE_HINT_US_POSITION | XCB_ICCCM_SIZE_HINT_P_POSITION));
}

void XwaylandView::close()
{
    wlr_xwayland_surface_close(m_xsurface);
}

bool XwaylandView::wants_frame() const
{
    // Not for windows that draw their own: no title bar in their Motif
    // hints, or a type such as a splash screen. See frame::x11::wants_frame.
    return frame::x11::wants_frame(m_xsurface->decorations, has_frameless_type(m_xsurface));
}

void XwaylandView::send_activated(bool activated)
{
    wlr_xwayland_surface_activate(m_xsurface, activated);
    // X11's stacking order follows ours, for apps that look at it.
    if (activated && mapped())
        wlr_xwayland_surface_restack(m_xsurface, nullptr, XCB_STACK_MODE_ABOVE);
}

void XwaylandView::send_maximized(bool maximized)
{
    m_maximized = maximized;
    wlr_xwayland_surface_set_maximized(m_xsurface, maximized, maximized);
    // Fullscreen is shown maximized, so it ends with it.
    if (!maximized && m_xsurface->fullscreen)
        wlr_xwayland_surface_set_fullscreen(m_xsurface, false);
}

void XwaylandView::send_minimized(bool minimized)
{
    wlr_xwayland_surface_set_minimized(m_xsurface, minimized);
}

void XwaylandView::send_position()
{
    // X11 windows know where they are: apps place their menus by it.
    configure(m_xsurface, x(), y(), m_xsurface->width, m_xsurface->height);
}

void XwaylandView::follow_maximized(bool maximized)
{
    if (maximized != m_maximized)
        toggle_maximized();
    else
        send_maximized(m_maximized); // the client's idea of its state may be off
}

// --- Override-redirect windows ---------------------------------------------------

XwaylandUnmanaged::XwaylandUnmanaged(Server& server, wlr_xwayland_surface* xsurface)
    : m_server(server)
    , m_xsurface(xsurface)
{
    m_associate.connect(&xsurface->events.associate, [this](void*) { associate(); });
    m_dissociate.connect(&xsurface->events.dissociate, [this](void*) {
        m_map.disconnect();
        m_unmap.disconnect();
    });
    m_destroy.connect(&xsurface->events.destroy, [this](void*) { delete this; });
    m_request_configure.connect(&xsurface->events.request_configure, [this](void* data) {
        auto* event = static_cast<wlr_xwayland_surface_configure_event*>(data);
        configure(m_xsurface, event->x, event->y, event->width, event->height);
    });
    m_set_geometry.connect(&xsurface->events.set_geometry, [this](void*) {
        if (m_content)
            wlr_scene_node_set_position(&m_content->node, m_xsurface->x, m_xsurface->y);
    });
    m_set_override_redirect.connect(&xsurface->events.set_override_redirect, [this](void*) {
        if (m_xsurface->override_redirect)
            return;
        // A window to manage after all.
        wlr_xwayland_surface* xsurface = m_xsurface;
        Server& server = m_server;
        delete this;
        manage(server, xsurface);
    });

    if (xsurface->surface) {
        associate();
        if (xsurface->surface->mapped)
            map();
    }
}

XwaylandUnmanaged::~XwaylandUnmanaged()
{
    if (m_content)
        unmap();
}

void XwaylandUnmanaged::associate()
{
    wlr_surface* surface = m_xsurface->surface;
    m_map.connect(&surface->events.map, [this](void*) { map(); });
    m_unmap.connect(&surface->events.unmap, [this](void*) { unmap(); });
}

void XwaylandUnmanaged::map()
{
    m_content = wlr_scene_subsurface_tree_create(m_server.unmanaged_tree(), m_xsurface->surface);
    if (!m_content)
        return;
    m_content_destroy.connect(&m_content->node.events.destroy, [this](void*) {
        m_content_destroy.disconnect();
        m_content = nullptr;
    });
    wlr_scene_node_set_position(&m_content->node, m_xsurface->x, m_xsurface->y);
    // Most menus work through their window's focus; a few want their own.
    if (wlr_xwayland_surface_override_redirect_wants_focus(m_xsurface))
        m_server.focus_unmanaged(m_xsurface->surface);
}

void XwaylandUnmanaged::unmap()
{
    if (m_content)
        wlr_scene_node_destroy(&m_content->node);
    if (m_xsurface->surface)
        m_server.unmanaged_unmapped(m_xsurface->surface);
}

} // namespace wfa
