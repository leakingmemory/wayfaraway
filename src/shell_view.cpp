#include "shell_view.hpp"

#include <algorithm>

#include "cairo_buffer.hpp"
#include "frame.hpp"
#include "placement.hpp"
#include "server.hpp"

namespace wfa {

ShellView::ShellView(Server& server, std::string title)
    : View(server)
    , m_title(std::move(title))
    , m_content(wlr_scene_buffer_create(m_root, nullptr))
{
}

void ShellView::open(wlr_box outer)
{
    const wlr_box content = frame::inner_box(outer, true);
    move_resize(content.x, content.y, content.width, content.height);
    handle_map();
}

void ShellView::request_size(int width, int height)
{
    width = std::max(width, min_width());
    height = std::max(height, min_height());
    if (width == m_width && height == m_height)
        return;
    m_width = width;
    m_height = height;
    resized(width, height);
    repaint();
    update_frame();
}

void ShellView::toggle_maximized()
{
    View::toggle_maximized();
    // The monitor may have shrunk since the window was maximized.
    keep_on_output();
}

void ShellView::fit_to_output()
{
    View::fit_to_output();
    keep_on_output();
}

void ShellView::keep_on_output()
{
    if (maximized())
        return;
    const wlr_box content = frame::inner_box(placement::keep_inside(outer_box(), output_box()), true);
    move_resize(content.x, content.y, content.width, content.height);
}

void ShellView::repaint()
{
    CairoBuffer::show(m_content, m_width, m_height, [this](cairo_t* cr) { paint(cr, m_width, m_height); });
}

void ShellView::destroy()
{
    handle_unmap();
    m_server.view_destroyed(this); // deletes `this`
}

} // namespace wfa
