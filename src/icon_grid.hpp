#pragma once

#include <algorithm>

namespace wfa {

// The grid of captioned icons in the Programs and group windows: where the
// icons and the scrollbar go, which icon is selected, and how clicks, the
// wheel and the keyboard move through it. Only numbers, no drawing and no
// wlroots, so that tests/icon_grid_test.cpp can check it. Coordinates are
// relative to the top left of the grid's area.
class IconGrid {
public:
    struct Size {
        int width = 0;
        int height = 0;

        constexpr bool operator==(const Size&) const = default;
    };

    struct Rect {
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;

        constexpr bool contains(double px, double py) const
        {
            return px >= x && px < x + width && py >= y && py < y + height;
        }
        constexpr bool operator==(const Rect&) const = default;
    };

    enum class Move { Left, Right, Up, Down, First, Last };

    static constexpr int cell_width = 76;
    static constexpr int cell_height = 70;
    static constexpr int margin = 8;
    static constexpr int scrollbar_width = 16;

    // The area for `count` icons in at least `min_columns` and at most
    // `max_columns` columns, without scrolling unless they need more than
    // `max_rows` rows.
    static constexpr Size size_for(int count, int min_columns, int max_columns, int min_rows, int max_rows)
    {
        const int columns = std::clamp(count, min_columns, max_columns);
        const int rows = ceil_div(count, columns);
        Size size{ columns * cell_width + margin, std::clamp(rows, min_rows, max_rows) * cell_height + margin };
        if (rows > max_rows)
            size.width += scrollbar_width;
        return size;
    }

    constexpr void resize(Size size)
    {
        m_size = size;
        scroll_to(m_scroll);
    }

    // Replaces the icons, and says which of the new ones is selected (-1 for
    // none).
    constexpr void set_count(int count, int selected = -1)
    {
        m_count = std::max(0, count);
        select(selected);
        scroll_to(m_scroll);
    }

    constexpr int count() const { return m_count; }
    constexpr int selected() const { return m_selected; }
    constexpr void select(int index) { m_selected = index >= 0 && index < m_count ? index : -1; }

    // --- Layout ----------------------------------------------------------------
    // Whether there are too many icons to fit, which makes room for a scrollbar.
    constexpr bool scrolls() const { return content_height(columns_in(m_size.width)) > m_size.height; }
    constexpr int columns() const { return columns_in(view().width); }
    // Where the icons show: everything but the scrollbar.
    constexpr Rect view() const
    {
        return { 0, 0, m_size.width - (scrolls() ? scrollbar_width : 0), m_size.height };
    }
    // An icon's cell, which can be (partly) scrolled out of the view.
    constexpr Rect cell(int index) const
    {
        const int n = columns();
        return { (view().width - n * cell_width) / 2 + index % n * cell_width,
            margin / 2 + index / n * cell_height - m_scroll, cell_width, cell_height };
    }
    constexpr bool visible(int index) const
    {
        const Rect c = cell(index);
        return c.y + c.height > 0 && c.y < m_size.height;
    }
    // The icon at a point, or -1.
    constexpr int index_at(double x, double y) const
    {
        if (!view().contains(x, y))
            return -1;
        for (int i = 0; i < m_count; ++i) {
            if (cell(i).contains(x, y))
                return i;
        }
        return -1;
    }

    // --- Scrolling -------------------------------------------------------------
    constexpr int scroll() const { return m_scroll; }
    constexpr void scroll_by(int delta) { scroll_to(m_scroll + delta); }

    // Empty unless the grid scrolls. It has a square arrow button at each end.
    constexpr Rect scrollbar() const
    {
        if (!scrolls())
            return {};
        return { m_size.width - scrollbar_width, 0, scrollbar_width, m_size.height };
    }
    constexpr Rect thumb() const
    {
        if (!scrolls())
            return {};
        const int track = std::max(0, m_size.height - 2 * scrollbar_width);
        const int content = content_height(columns());
        const int height = std::min(track, std::max(12, track * m_size.height / content));
        return { m_size.width - scrollbar_width,
            scrollbar_width + (track - height) * m_scroll / std::max(1, max_scroll()), scrollbar_width, height };
    }
    // A click on the scrollbar: the arrows scroll a row, above and below the
    // thumb a page. False if there is no scrollbar at that point.
    constexpr bool press_scrollbar(double x, double y)
    {
        const Rect bar = scrollbar();
        if (!bar.contains(x, y))
            return false;
        const Rect t = thumb();
        if (y < scrollbar_width)
            scroll_by(-cell_height);
        else if (y >= bar.height - scrollbar_width)
            scroll_by(cell_height);
        else if (y < t.y)
            scroll_by(-m_size.height);
        else if (y >= t.y + t.height)
            scroll_by(m_size.height);
        return true;
    }

    // --- Keyboard --------------------------------------------------------------
    // Moves the selection and scrolls it into view. The first key only
    // selects an icon if none was.
    constexpr void move(Move move)
    {
        if (m_count == 0)
            return;
        const int last = m_count - 1;
        const int n = columns();
        int index = m_selected;
        if (index < 0) {
            index = move == Move::Last ? last : 0;
        } else {
            switch (move) {
            case Move::Left: index = std::max(0, index - 1); break;
            case Move::Right: index = std::min(last, index + 1); break;
            case Move::Up:
                if (index >= n)
                    index -= n;
                break;
            case Move::Down:
                // The last row can be shorter than the one above it.
                if (index / n < last / n)
                    index = std::min(last, index + n);
                break;
            case Move::First: index = 0; break;
            case Move::Last: index = last; break;
            }
        }
        m_selected = index;
        show(index);
    }

private:
    static constexpr int ceil_div(int a, int b) { return (a + b - 1) / b; }
    static constexpr int columns_in(int width) { return std::max(1, width / cell_width); }
    constexpr int content_height(int columns) const { return ceil_div(m_count, columns) * cell_height + margin; }
    constexpr int max_scroll() const { return std::max(0, content_height(columns()) - m_size.height); }
    constexpr void scroll_to(int scroll) { m_scroll = std::clamp(scroll, 0, max_scroll()); }
    constexpr void show(int index)
    {
        const Rect c = cell(index);
        if (c.y < 0)
            scroll_by(c.y - margin / 2);
        else if (c.y + c.height > m_size.height)
            scroll_by(c.y + c.height + margin / 2 - m_size.height);
    }

    Size m_size;
    int m_count = 0;
    int m_selected = -1;
    int m_scroll = 0;
};

} // namespace wfa
