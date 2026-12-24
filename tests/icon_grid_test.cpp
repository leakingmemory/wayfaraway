// Checks of src/icon_grid.hpp: layout, clicks, scrolling and keyboard
// movement in the Programs and group windows. Every check is a static_assert
// as well, so a build that succeeds has passed them; running the program
// lists them for ctest.

#include <cstdio>
#include <initializer_list>

#include "icon_grid.hpp"

namespace {

using wfa::IconGrid;
using Move = IconGrid::Move;
using Rect = IconGrid::Rect;

constexpr int cell_w = IconGrid::cell_width;
constexpr int cell_h = IconGrid::cell_height;
constexpr int margin = IconGrid::margin;
constexpr int bar_w = IconGrid::scrollbar_width;

// A grid of 5 columns with room for `rows` rows.
constexpr IconGrid grid(int count, int rows, int selected = -1)
{
    IconGrid g;
    g.resize({ 5 * cell_w + margin + bar_w, rows * cell_h + margin });
    g.set_count(count, selected);
    return g;
}

// What is selected after these keys.
constexpr int after(IconGrid g, std::initializer_list<Move> moves)
{
    for (Move move : moves)
        g.move(move);
    return g.selected();
}

// The selected icon is all in view.
constexpr bool selected_in_view(const IconGrid& g)
{
    const Rect c = g.cell(g.selected());
    return c.y >= 0 && c.y + c.height <= g.view().height;
}

constexpr bool keys_keep_selected_in_view()
{
    IconGrid g = grid(33, 2);
    for (Move move : { Move::Last, Move::Up, Move::Up, Move::Up, Move::Left, Move::First, Move::Down, Move::Down,
             Move::Down, Move::Right, Move::Last, Move::First }) {
        g.move(move);
        if (!selected_in_view(g))
            return false;
    }
    return true;
}

// A click in the middle of any visible cell finds that cell's icon.
constexpr bool clicks_find_icons(IconGrid g)
{
    for (int i = 0; i < g.count(); ++i) {
        const Rect c = g.cell(i);
        const double x = c.x + c.width / 2.0;
        const double y = c.y + c.height / 2.0;
        if (g.view().contains(x, y) && g.index_at(x, y) != i)
            return false;
    }
    return true;
}

constexpr IconGrid scrolled(IconGrid g, int delta)
{
    g.scroll_by(delta);
    return g;
}

constexpr IconGrid pressed_bar(IconGrid g, double y, bool* hit = nullptr)
{
    const bool on_bar = g.press_scrollbar(g.scrollbar().x + 1, y);
    if (hit)
        *hit = on_bar;
    return g;
}

constexpr bool press_beside_scrollbar()
{
    IconGrid g = grid(33, 2);
    return g.press_scrollbar(g.scrollbar().x - 1, 5) || g.scroll() != 0;
}

constexpr IconGrid resized(IconGrid g, int width, int height)
{
    g.resize({ width, height });
    return g;
}

constexpr IconGrid recounted(IconGrid g, int count, int selected)
{
    g.set_count(count, selected);
    return g;
}

// A window sized for `count` icons shows them without a scrollbar.
constexpr bool fits(int count, int max_rows)
{
    IconGrid g;
    g.resize(IconGrid::size_for(count, 3, 5, 2, max_rows));
    g.set_count(count);
    return !g.scrolls();
}

constexpr bool sizes_fit()
{
    for (int count = 0; count <= 20; ++count) {
        if (!fits(count, 4))
            return false;
    }
    return !fits(21, 4);
}

constexpr int columns_when_scrolling()
{
    IconGrid g;
    g.resize(IconGrid::size_for(21, 3, 5, 2, 4));
    g.set_count(21);
    return g.columns();
}

struct Check {
    const char* name;
    bool ok;
};

constexpr Check checks[] = {
    // Sizes
    { "a new window shows up to 5 x 4 icons without scrolling", sizes_fit() },
    { "its scrollbar takes no column away", columns_when_scrolling() == 5 },
    { "an empty group has a size", IconGrid::size_for(0, 3, 5, 2, 4) == IconGrid::size_for(3, 3, 5, 2, 4) },
    // Layout
    { "a grid that fits has no scrollbar", !grid(10, 2).scrolls() && grid(10, 2).scrollbar() == Rect{} },
    { "one that doesn't has", grid(11, 2).scrolls() && grid(11, 2).view().width == 5 * cell_w + margin },
    { "the second row starts below the first",
        grid(10, 2).cell(5).x == grid(10, 2).cell(0).x && grid(10, 2).cell(5).y == grid(10, 2).cell(0).y + cell_h },
    // Clicks
    { "clicks find the icons", clicks_find_icons(grid(10, 2)) && clicks_find_icons(grid(33, 2)) },
    { "also when scrolled", clicks_find_icons(scrolled(grid(33, 2), 100)) },
    { "nothing beside the last icon", grid(7, 2).index_at(grid(10, 2).cell(7).x + 5, grid(10, 2).cell(7).y + 5) == -1 },
    { "nothing in the margin", grid(10, 2).index_at(0, 0) == -1 },
    { "nothing under the scrollbar", grid(33, 2).index_at(grid(33, 2).scrollbar().x + 1, 20) == -1 },
    { "nothing in an empty grid", grid(0, 2).index_at(50, 50) == -1 },
    // Scrolling
    { "scrolling stops at the top", scrolled(grid(33, 2), -500).scroll() == 0 },
    { "and at the bottom", scrolled(grid(33, 2), 5000).scroll() == 5 * cell_h },
    { "a grid that fits doesn't scroll", scrolled(grid(10, 2), 500).scroll() == 0 },
    { "the arrows scroll a row", pressed_bar(grid(33, 2), 2 * cell_h + margin - 1).scroll() == cell_h
            && pressed_bar(scrolled(grid(33, 2), 2 * cell_h), 0).scroll() == cell_h },
    { "below the thumb a page", pressed_bar(grid(33, 2), 2 * cell_h + margin - bar_w - 1).scroll() == 2 * cell_h + margin },
    { "above the thumb back", pressed_bar(scrolled(grid(33, 2), 5000), bar_w).scroll() == 3 * cell_h - margin },
    { "a click beside the scrollbar is not on it", !press_beside_scrollbar() },
    { "the thumb starts below the upper arrow", grid(33, 2).thumb().y == bar_w },
    { "and ends above the lower one", scrolled(grid(33, 2), 5000).thumb().y + scrolled(grid(33, 2), 5000).thumb().height
            == 2 * cell_h + margin - bar_w },
    { "a taller window scrolls back as needed",
        resized(scrolled(grid(33, 2), 5000), 5 * cell_w + margin + bar_w, 10 * cell_h).scroll() == 0 },
    // Keyboard, in rows of 5, 5 and 2
    { "the first key selects the first icon", after(grid(12, 3), { Move::Down }) == 0 },
    { "End the last", after(grid(12, 3), { Move::Last }) == 11 },
    { "Home the first", after(grid(12, 3, 7), { Move::First }) == 0 },
    { "Right goes on to the next row", after(grid(12, 3, 4), { Move::Right }) == 5 },
    { "Left goes back", after(grid(12, 3, 5), { Move::Left }) == 4 },
    { "Left stops at the first", after(grid(12, 3, 0), { Move::Left }) == 0 },
    { "Right stops at the last", after(grid(12, 3, 11), { Move::Right }) == 11 },
    { "Down and Up keep the column", after(grid(12, 3, 1), { Move::Down }) == 6 && after(grid(12, 3, 6), { Move::Up }) == 1 },
    { "Up stays in the first row", after(grid(12, 3, 3), { Move::Up }) == 3 },
    { "Down reaches a shorter last row", after(grid(12, 3, 9), { Move::Down }) == 11 },
    { "and stays there", after(grid(12, 3, 10), { Move::Down }) == 10 },
    { "keys do nothing in an empty grid", after(grid(0, 3), { Move::Down, Move::Last }) == -1 },
    { "the selected icon stays in view", keys_keep_selected_in_view() },
    // New programs
    { "an unknown icon can't be selected", recounted(grid(12, 3, 11), 5, 11).selected() == -1 },
    { "fewer icons scroll back", recounted(scrolled(grid(33, 2), 5000), 12, -1).scroll() == cell_h },
};

constexpr bool all_pass()
{
    for (const Check& check : checks) {
        if (!check.ok)
            return false;
    }
    return true;
}

static_assert(all_pass(), "the icon grid is off");

} // namespace

int main()
{
    int failures = 0;
    for (const Check& check : checks) {
        std::printf("%s %s\n", check.ok ? "ok  " : "FAIL", check.name);
        failures += !check.ok;
    }
    return failures == 0 ? 0 : 1;
}
