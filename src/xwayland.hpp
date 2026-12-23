#pragma once

#include <memory>
#include <string>

#include "listener.hpp"
#include "view.hpp"
#include "wlr.hpp"

namespace wfa {

class Server;

// X11 support. Xwayland is started when the first X11 client connects to
// DISPLAY (and stops a while after the last one leaves). Its windows become
// views like Wayland ones; menus and tooltips float above them.
class Xwayland {
public:
    // Null, after logging why, if Xwayland can't run (e.g. isn't installed).
    static std::unique_ptr<Xwayland> create(Server& server, wl_display* display, wlr_compositor* compositor,
        wlr_xcursor_manager* cursors);
    ~Xwayland();

    Xwayland(const Xwayland&) = delete;
    Xwayland& operator=(const Xwayland&) = delete;

    // The value for DISPLAY, such as ":1".
    const char* display_name() const { return m_display_name.c_str(); }

private:
    Xwayland(Server& server, wl_display* display, wlr_xwayland* xwayland);
    void finish();
    // Only Xwayland itself may see the xwayland_shell_v1 global.
    static bool filter_global(const wl_client* client, const wl_global* global, void* data);

    Server& m_server;
    wl_display* m_display;
    wlr_xwayland* m_xwayland;
    std::string m_display_name;

    Listener m_new_surface;
    Listener m_ready;
    Listener m_destroy;
};

// A managed X11 window: one the window manager places and frames.
class XwaylandView final : public View {
public:
    XwaylandView(Server& server, wlr_xwayland_surface* xsurface);
    ~XwaylandView() override;

    // Catches up if Xwayland associated (or mapped) the surface already,
    // once the view is in the server's list.
    void sync();

    wlr_surface* surface() const override { return m_xsurface->surface; }
    std::string title() const override { return m_xsurface->title ? m_xsurface->title : ""; }
    std::string app_id() const override { return m_xsurface->class_ ? m_xsurface->class_ : ""; }
    wlr_box geometry() const override;
    void request_size(int width, int height) override;
    bool placed_by_client() const override;
    void close() override;
    bool maximized() const override { return m_maximized; }

private:
    bool initialized() const override { return m_xsurface->surface != nullptr; }
    bool wants_frame() const override;
    void send_activated(bool activated) override;
    void send_maximized(bool maximized) override;
    void send_minimized(bool minimized) override;
    void send_position() override;

    void associate();
    void map();
    void unmap();
    // Maximized (or fullscreen, shown maximized) as the client asked.
    void follow_maximized(bool maximized);

    wlr_xwayland_surface* m_xsurface;
    // The surface's scene tree, while mapped.
    wlr_scene_tree* m_content = nullptr;
    bool m_maximized = false;

    Listener m_associate;
    Listener m_dissociate;
    Listener m_map;
    Listener m_unmap;
    Listener m_commit;
    Listener m_content_destroy;
    Listener m_destroy;
    Listener m_map_request;
    Listener m_request_configure;
    Listener m_request_move;
    Listener m_request_resize;
    Listener m_request_maximize;
    Listener m_request_fullscreen;
    Listener m_request_minimize;
    Listener m_request_activate;
    Listener m_request_close;
    Listener m_set_title;
    Listener m_set_decorations;
    Listener m_set_window_type;
    Listener m_set_override_redirect;
};

// An override-redirect X11 window: a menu, tooltip or drag icon. It places
// itself and has no frame. Owned by its X11 window: deletes itself when that
// goes away.
class XwaylandUnmanaged {
public:
    XwaylandUnmanaged(Server& server, wlr_xwayland_surface* xsurface);
    ~XwaylandUnmanaged();

private:
    void associate();
    void map();
    void unmap();

    Server& m_server;
    wlr_xwayland_surface* m_xsurface;
    wlr_scene_tree* m_content = nullptr;

    Listener m_associate;
    Listener m_dissociate;
    Listener m_map;
    Listener m_unmap;
    Listener m_content_destroy;
    Listener m_destroy;
    Listener m_request_configure;
    Listener m_set_geometry;
    Listener m_set_override_redirect;
};

} // namespace wfa
