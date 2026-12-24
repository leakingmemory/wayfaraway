#pragma once

#include <algorithm>
#include <span>

#include "retro_theme.hpp"
#include "wlr.hpp"

// Where the windows the compositor draws itself go, as pure functions so
// that tests/placement_test.cpp can check them without a compositor. Boxes
// include the frame.
namespace wfa::placement {

// `box`, moved and if need be made smaller to lie within `area`.
constexpr wlr_box keep_inside(wlr_box box, wlr_box area)
{
    box.width = std::min(box.width, area.width);
    box.height = std::min(box.height, area.height);
    box.x = std::clamp(box.x, area.x, area.x + area.width - box.width);
    box.y = std::clamp(box.y, area.y, area.y + area.height - box.height);
    return box;
}

// How far apart cascaded windows are: enough to see the title bar of the one
// behind.
inline constexpr int cascade_step = retro::frame_top;

// Where a new window goes on the monitor `area`: down a diagonal, starting
// over at the edge, at the first place where no window of `taken` is.
constexpr wlr_box cascade(int width, int height, wlr_box area, std::span<const wlr_box> taken)
{
    const wlr_box first = keep_inside({ area.x, area.y, width, height }, area);
    const int room_x = area.width - first.width;
    const int room_y = area.height - first.height;

    const auto place = [&](int i) {
        wlr_box box = first;
        box.x += (room_x / 4 + i * cascade_step) % (room_x + 1);
        box.y += (room_y / 4 + i * cascade_step) % (room_y + 1);
        return box;
    };
    const auto is_free = [&](const wlr_box& box) {
        return std::ranges::none_of(taken, [&](const wlr_box& other) {
            const int dx = box.x - other.x;
            const int dy = box.y - other.y;
            return std::max(dx, -dx) < cascade_step / 2 && std::max(dy, -dy) < cascade_step / 2;
        });
    };

    constexpr int tries = 100;
    for (int i = 0; i < tries; ++i) {
        if (const wlr_box box = place(i); is_free(box))
            return box;
    }
    return place(static_cast<int>(taken.size()) % tries);
}

} // namespace wfa::placement
