#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "desktop_entry.hpp"
#include "double_click.hpp"
#include "icon_grid.hpp"
#include "shell_view.hpp"

typedef struct _cairo_surface cairo_surface_t;

namespace wfa {

class IconLoader;

// The launcher, in the style of a classic program manager: the Programs
// window shows an icon for every group of applications, and each group opens
// as a window of its own.

struct ProgramGroup {
    std::string name;
    std::vector<DesktopEntry> programs;
};

// Sorts applications into groups by category: in alphabetical order, with
// the catch-all "Other" last. Programs keep their order.
std::vector<ProgramGroup> group_programs(const std::vector<DesktopEntry>& entries);

// A window with a grid of captioned icons, one of which can be selected with
// the mouse or the keyboard and opened with a double-click or Enter.
class IconGridView : public ShellView {
public:
    int min_width() const final { return 2 * IconGrid::cell_width + IconGrid::scrollbar_width; }
    int min_height() const final { return IconGrid::cell_height + IconGrid::margin; }

    void press(double x, double y, std::uint32_t time_msec) final;
    void scroll(double delta) final;
    void key(xkb_keysym_t sym) final;

protected:
    struct Item {
        std::string id;
        std::string label;
    };

    static constexpr int icon_size = 32;

    using ShellView::ShellView;

    // Shows these icons instead. The selected one stays selected if it is
    // among them.
    void set_items(std::vector<Item> items);

    virtual cairo_surface_t* icon(std::size_t index) = 0;
    // An icon was double-clicked, or Enter pressed on it.
    virtual void activate(std::size_t index) = 0;
    // Shown when there are no icons.
    virtual const char* empty_text() const { return ""; }

private:
    void resized(int width, int height) final { m_grid.resize({ width, height }); }
    void paint(cairo_t* cr, int width, int height) final;

    IconGrid m_grid;
    std::vector<Item> m_items;
    DoubleClick m_clicks;
};

// The groups. There is one, which is there all the time: closing it only
// minimizes it.
class ProgramsView final : public IconGridView {
public:
    using OpenGroup = std::function<void(const std::string& name)>;

    ProgramsView(Server& server, IconLoader& icons, OpenGroup open_group);

    void set_groups(const std::vector<ProgramGroup>& groups);
    // The size of the window, frame included, for a monitor and these groups.
    static wlr_box initial_box(std::size_t groups, wlr_box monitor);

    void close() override;

private:
    cairo_surface_t* icon(std::size_t index) override;
    void activate(std::size_t index) override;
    const char* empty_text() const override { return "No applications found"; }

    IconLoader& m_icons;
    OpenGroup m_open_group;
    std::vector<std::string> m_groups;
};

// The programs of one group. The window's title is the group's name.
class GroupView final : public IconGridView {
public:
    using Launch = std::function<void(const DesktopEntry&)>;

    GroupView(Server& server, IconLoader& icons, Launch launch, const ProgramGroup& group);

    void set_programs(std::vector<DesktopEntry> programs);
    // The size of a window for this many programs, frame included.
    static wlr_box initial_size(std::size_t programs);

    void close() override;

private:
    cairo_surface_t* icon(std::size_t index) override;
    void activate(std::size_t index) override;

    IconLoader& m_icons;
    Launch m_launch;
    std::vector<DesktopEntry> m_programs;
};

} // namespace wfa
