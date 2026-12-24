#pragma once

#include <cstdint>
#include <string>

#include "view.hpp"
#include "wlr.hpp"

typedef struct _cairo cairo_t;

namespace wfa {

// A window that the compositor draws itself, such as Programs. It has no
// client, and otherwise is a window like any other: framed, stacked, focused,
// moved, resized, minimized and listed by Alt+Tab. The Server hands it
// the clicks inside its frame, the wheel and, while it has focus, the keys.
class ShellView : public View {
public:
    // Shows the window for the first time, with its frame filling `outer`.
    void open(wlr_box outer);

    wlr_surface* surface() const final { return nullptr; }
    std::string title() const final { return m_title; }
    std::string app_id() const final { return {}; }
    wlr_box geometry() const final { return { 0, 0, m_width, m_height }; }
    void request_size(int width, int height) final;
    bool placed_by_client() const final { return true; }
    bool maximized() const final { return m_maximized; }
    // Both also keep the window on its monitor.
    void toggle_maximized() final;
    void fit_to_output() final;

    // Input, relative to the top left inside the frame.
    virtual void press(double x, double y, std::uint32_t time_msec) = 0;
    virtual void scroll(double delta) = 0;
    virtual void key(xkb_keysym_t sym) = 0;

protected:
    ShellView(Server& server, std::string title);

    // The inside of the frame has a new size; repaint() follows.
    virtual void resized(int width, int height) = 0;
    virtual void paint(cairo_t* cr, int width, int height) = 0;
    void repaint();
    // Takes the window off the desktop and deletes it.
    void destroy();

private:
    bool initialized() const final { return true; }
    bool wants_frame() const final { return true; }
    void send_activated(bool activated) final { }
    void send_maximized(bool maximized) final { m_maximized = maximized; }
    void keep_on_output();

    std::string m_title;
    // Inside the frame.
    wlr_scene_buffer* m_content;
    int m_width = 0;
    int m_height = 0;
    bool m_maximized = false;
};

} // namespace wfa
