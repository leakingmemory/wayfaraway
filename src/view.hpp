#pragma once

#include <string>

#include "listener.hpp"
#include "retro_theme.hpp"
#include "wlr.hpp"

namespace wfa {

class Server;

// One window on the desktop. Placement, the frame, maximize and minimize are
// shared; the subclasses talk to the client: XdgView for Wayland windows,
// XwaylandView (xwayland.hpp) for X11 ones. ShellView (shell_view.hpp) has no
// client: the compositor draws it.
//
// Scene layout: m_root (positioned at the surface origin) holds the frame
// buffer, behind, and the client's surface tree. The frame is only drawn
// for clients that want server-side decorations.
class View {
public:
    virtual ~View();

    View(const View&) = delete;
    View& operator=(const View&) = delete;

    // Null for an X11 window that has no surface (is not mapped), and for a
    // window the compositor draws.
    virtual wlr_surface* surface() const = 0;
    // The node to raise, hide and hit-test.
    wlr_scene_tree* tree() const { return m_root; }
    bool mapped() const { return m_mapped; }
    virtual std::string title() const = 0;
    virtual std::string app_id() const = 0;

    // Position of the surface origin (not of the frame).
    int x() const { return m_x; }
    int y() const { return m_y; }
    void move_to(int x, int y);
    // The window geometry, relative to the surface origin.
    virtual wlr_box geometry() const = 0;
    // Asks the client to make its window geometry this size.
    virtual void request_size(int width, int height) = 0;
    // move_to and request_size in one.
    void move_resize(int x, int y, int width, int height);
    // The smallest window geometry to resize to with the mouse. Clients keep
    // to their own limits.
    virtual int min_width() const { return 1; }
    virtual int min_height() const { return 1; }
    // Whether the client chose its own position, to keep when it maps.
    virtual bool placed_by_client() const { return false; }

    bool activated() const { return m_activated; }
    void set_activated(bool activated);
    virtual void close() = 0;
    virtual bool maximized() const = 0;
    virtual void toggle_maximized();
    // Fits a maximized/fullscreen view to the output after a resize.
    virtual void fit_to_output();

    bool minimized() const { return m_minimized; }
    void set_minimized(bool minimized);

    // --- Server-side decorations ---------------------------------------------
    bool decorated() const { return m_decorated; }
    // The window geometry, in layout coordinates.
    wlr_box content_box() const;
    // The geometry plus the frame, if any.
    wlr_box outer_box() const;
    // What part of the frame is at a layout point (None if undecorated).
    retro::FrameHit frame_hit(double lx, double ly) const;
    static constexpr retro::FrameButtons frame_buttons{ true, true, true };

protected:
    explicit View(Server& server);

    // --- What the subclasses tell the client ---------------------------------
    // Whether the client may be configured yet.
    virtual bool initialized() const = 0;
    // Whether the client wants the frame.
    virtual bool wants_frame() const = 0;
    virtual void send_activated(bool activated) = 0;
    virtual void send_maximized(bool maximized) = 0;
    virtual void send_minimized(bool minimized) {}
    // The largest window geometry that fits on the view's monitor.
    virtual void send_bounds(int width, int height) {}
    // The surface origin moved to (x(), y()).
    virtual void send_position() {}

    // --- For the subclasses --------------------------------------------------
    void handle_map();
    void handle_unmap();
    // Repaints the frame if its size, title, state or mode changed.
    void update_frame();
    // move_to without send_position.
    void set_position(int x, int y);
    // The monitor this view is on: the one containing its centre, or, before
    // it is mapped, the one under the pointer (where it will be placed).
    wlr_box output_box() const;

    Server& m_server;
    wlr_scene_tree* m_root;

private:
    wlr_scene_buffer* m_frame;

    bool m_mapped = false;
    bool m_minimized = false;
    bool m_activated = false;
    int m_x = 0;
    int m_y = 0;
    wlr_box m_saved_geometry{};

    bool m_decorated = false;
    // What the frame buffer currently shows, to skip needless repaints.
    struct FrameState {
        int width = 0;
        int height = 0;
        bool active = false;
        bool maximized = false;
        std::string title;
        bool operator==(const FrameState&) const = default;
    } m_frame_state;
};

// An xdg toplevel: a Wayland window. It is framed once the client has
// accepted server-side decorations.
class XdgView final : public View {
public:
    XdgView(Server& server, wlr_xdg_toplevel* toplevel);
    ~XdgView() override;

    wlr_xdg_toplevel* toplevel() const { return m_toplevel; }
    wlr_surface* surface() const override { return m_toplevel->base->surface; }
    std::string title() const override { return m_toplevel->title ? m_toplevel->title : ""; }
    std::string app_id() const override { return m_toplevel->app_id ? m_toplevel->app_id : ""; }
    wlr_box geometry() const override { return m_toplevel->base->geometry; }
    void request_size(int width, int height) override;
    void close() override;
    bool maximized() const override { return m_toplevel->current.maximized; }

    void set_decoration(wlr_xdg_toplevel_decoration_v1* decoration);

private:
    bool initialized() const override { return m_toplevel->base->initialized; }
    bool wants_frame() const override;
    void send_activated(bool activated) override;
    void send_maximized(bool maximized) override;
    void send_bounds(int width, int height) override;
    void apply_decoration_mode();

    wlr_xdg_toplevel* m_toplevel;
    wlr_scene_tree* m_tree;
    wlr_xdg_toplevel_decoration_v1* m_decoration = nullptr;

    Listener m_map;
    Listener m_unmap;
    Listener m_commit;
    Listener m_destroy;
    Listener m_request_move;
    Listener m_request_resize;
    Listener m_request_maximize;
    Listener m_request_fullscreen;
    Listener m_request_minimize;
    Listener m_set_title;
    Listener m_decoration_request_mode;
    Listener m_decoration_destroy;
};

// Popups are owned by their wlr_xdg_popup and delete themselves on destroy.
class Popup {
public:
    explicit Popup(wlr_xdg_popup* popup);

private:
    wlr_xdg_popup* m_popup;
    Listener m_tree_destroy;
    Listener m_commit;
    Listener m_destroy;
};

} // namespace wfa
