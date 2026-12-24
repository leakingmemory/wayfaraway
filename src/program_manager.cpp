#include "program_manager.hpp"

#include <algorithm>
#include <map>

#include "frame.hpp"
#include "icon_loader.hpp"
#include "placement.hpp"
#include "retro_theme.hpp"
#include "server.hpp"

namespace wfa {

namespace {

constexpr const char* other_group = "Other";

// A window around a grid of this size, at the origin.
constexpr wlr_box window_around(IconGrid::Size grid)
{
    wlr_box outer = frame::outer_box({ 0, 0, grid.width, grid.height }, true);
    outer.x = outer.y = 0;
    return outer;
}

} // namespace

std::vector<ProgramGroup> group_programs(const std::vector<DesktopEntry>& entries)
{
    std::map<std::string, std::vector<DesktopEntry>> by_name;
    for (const auto& entry : entries)
        by_name[entry.group()].push_back(entry);

    std::vector<ProgramGroup> groups;
    for (auto& [name, programs] : by_name)
        groups.push_back({ name, std::move(programs) });
    std::ranges::stable_partition(groups, [](const ProgramGroup& group) { return group.name != other_group; });
    return groups;
}

// --- Icon grids -------------------------------------------------------------------

void IconGridView::set_items(std::vector<Item> items)
{
    int selected = -1;
    if (m_grid.selected() >= 0) {
        const auto it = std::ranges::find(items, m_items[m_grid.selected()].id, &Item::id);
        if (it != items.end())
            selected = static_cast<int>(it - items.begin());
    }
    m_items = std::move(items);
    m_grid.set_count(static_cast<int>(m_items.size()), selected);
    m_clicks.reset();
    repaint();
}

void IconGridView::press(double x, double y, std::uint32_t time_msec)
{
    if (m_grid.press_scrollbar(x, y)) {
        m_clicks.reset();
        repaint();
        return;
    }

    const int index = m_grid.index_at(x, y);
    if (index != m_grid.selected()) {
        m_grid.select(index);
        repaint();
    }
    if (m_clicks.click(index < 0 ? nullptr : this, index, time_msec, x, y))
        activate(static_cast<std::size_t>(index));
}

void IconGridView::scroll(double delta)
{
    // One notch (15 units) scrolls half a row.
    const int before = m_grid.scroll();
    m_grid.scroll_by(static_cast<int>(delta / 15.0 * IconGrid::cell_height / 2));
    if (m_grid.scroll() != before)
        repaint();
}

void IconGridView::key(xkb_keysym_t sym)
{
    using Move = IconGrid::Move;
    switch (sym) {
    case XKB_KEY_Return:
    case XKB_KEY_KP_Enter:
        if (m_grid.selected() >= 0)
            activate(static_cast<std::size_t>(m_grid.selected()));
        return;
    case XKB_KEY_Tab: m_server.cycle_launcher(this, 1); return;
    case XKB_KEY_ISO_Left_Tab: m_server.cycle_launcher(this, -1); return;
    case XKB_KEY_Left: m_grid.move(Move::Left); break;
    case XKB_KEY_Right: m_grid.move(Move::Right); break;
    case XKB_KEY_Up: m_grid.move(Move::Up); break;
    case XKB_KEY_Down: m_grid.move(Move::Down); break;
    case XKB_KEY_Home: m_grid.move(Move::First); break;
    case XKB_KEY_End: m_grid.move(Move::Last); break;
    default: return;
    }
    repaint();
}

void IconGridView::paint(cairo_t* cr, int width, int height)
{
    retro::fill(cr, 0, 0, width, height, retro::workspace);
    if (m_items.empty()) {
        retro::paint_label(cr, empty_text(), width / 2.0, height / 2.0 - 8, width - 2 * IconGrid::margin, false);
        return;
    }

    const IconGrid::Rect view = m_grid.view();
    cairo_save(cr);
    cairo_rectangle(cr, view.x, view.y, view.width, view.height);
    cairo_clip(cr);
    for (int i = 0; i < m_grid.count(); ++i) {
        if (!m_grid.visible(i))
            continue;
        const IconGrid::Rect cell = m_grid.cell(i);
        retro::paint_icon(cr, icon(static_cast<std::size_t>(i)), cell.x + (cell.width - icon_size) / 2.0, cell.y + 4,
            icon_size);
        retro::paint_label(cr, m_items[i].label, cell.x + cell.width / 2.0, cell.y + icon_size + 8, cell.width - 4,
            i == m_grid.selected());
    }
    cairo_restore(cr);

    if (m_grid.scrolls()) {
        const IconGrid::Rect bar = m_grid.scrollbar();
        const IconGrid::Rect thumb = m_grid.thumb();
        retro::fill(cr, bar.x, bar.y, bar.width, bar.height, retro::face);
        retro::paint_arrow_button(cr, bar.x, bar.y, bar.width, true);
        retro::paint_arrow_button(cr, bar.x, bar.y + bar.height - bar.width, bar.width, false);
        retro::bevel(cr, thumb.x, thumb.y, thumb.width, thumb.height, true);
    }
}

// --- Programs ---------------------------------------------------------------------

ProgramsView::ProgramsView(Server& server, IconLoader& icons, OpenGroup open_group)
    : IconGridView(server, "Programs")
    , m_icons(icons)
    , m_open_group(std::move(open_group))
{
}

void ProgramsView::set_groups(const std::vector<ProgramGroup>& groups)
{
    m_groups.clear();
    std::vector<Item> items;
    for (const auto& group : groups) {
        m_groups.push_back(group.name);
        items.push_back({ group.name, group.name });
    }
    set_items(std::move(items));
}

wlr_box ProgramsView::initial_box(std::size_t groups, wlr_box monitor)
{
    wlr_box box = window_around(IconGrid::size_for(static_cast<int>(groups), 5, 5, 2, 4));
    box.x = monitor.x + (monitor.width - box.width) / 2;
    box.y = monitor.y + (monitor.height - box.height) / 3;
    return placement::keep_inside(box, monitor);
}

void ProgramsView::close()
{
    m_server.minimize_view(this);
}

cairo_surface_t* ProgramsView::icon(std::size_t)
{
    return m_icons.group_icon(icon_size);
}

void ProgramsView::activate(std::size_t index)
{
    m_open_group(m_groups[index]);
}

// --- A group ----------------------------------------------------------------------

GroupView::GroupView(Server& server, IconLoader& icons, Launch launch, const ProgramGroup& group)
    : IconGridView(server, group.name)
    , m_icons(icons)
    , m_launch(std::move(launch))
{
    set_programs(group.programs);
}

void GroupView::set_programs(std::vector<DesktopEntry> programs)
{
    m_programs = std::move(programs);
    std::vector<Item> items;
    for (const auto& program : m_programs)
        items.push_back({ program.id, program.name });
    set_items(std::move(items));
}

wlr_box GroupView::initial_size(std::size_t programs)
{
    return window_around(IconGrid::size_for(static_cast<int>(programs), 3, 5, 2, 4));
}

void GroupView::close()
{
    destroy();
}

cairo_surface_t* GroupView::icon(std::size_t index)
{
    return m_icons.get(m_programs[index].icon, icon_size);
}

void GroupView::activate(std::size_t index)
{
    m_launch(m_programs[index]);
}

} // namespace wfa
