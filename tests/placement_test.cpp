// Checks of src/placement.hpp: where the Programs and group windows go.
// Every check is a static_assert as well, so a build that succeeds has
// passed them; running the program lists them for ctest.

#include <array>
#include <cstddef>
#include <cstdio>
#include <span>

#include "placement.hpp"

namespace {

using namespace wfa;

constexpr bool same(wlr_box a, wlr_box b)
{
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

constexpr bool inside(wlr_box box, wlr_box area)
{
    return box.x >= area.x && box.y >= area.y && box.x + box.width <= area.x + area.width
        && box.y + box.height <= area.y + area.height;
}

// A second monitor, right of the first.
constexpr wlr_box monitor{ 1920, 100, 1280, 1024 };
constexpr wlr_box small{ 0, 0, 200, 200 };

// Opens windows one after the other: each is on the monitor, in a place of
// its own.
template <std::size_t N>
constexpr bool cascades(int width, int height, wlr_box area)
{
    std::array<wlr_box, N> open{};
    for (std::size_t i = 0; i < N; ++i) {
        const wlr_box box = placement::cascade(width, height, area, std::span(open).first(i));
        if (!inside(box, area))
            return false;
        for (std::size_t j = 0; j < i; ++j) {
            if (box.x == open[j].x && box.y == open[j].y)
                return false;
        }
        open[i] = box;
    }
    return true;
}

// The second of three windows is closed: the next one takes its place.
constexpr bool reuses_gap()
{
    std::array<wlr_box, 3> open{};
    for (std::size_t i = 0; i < 3; ++i)
        open[i] = placement::cascade(400, 300, monitor, std::span(open).first(i));
    const std::array rest{ open[0], open[2] };
    return same(placement::cascade(400, 300, monitor, rest), open[1]);
}

constexpr bool shows_title_behind()
{
    const std::array first{ placement::cascade(400, 300, monitor, {}) };
    const wlr_box second = placement::cascade(400, 300, monitor, first);
    return second.y - first[0].y == retro::frame_top && second.x - first[0].x == retro::frame_top;
}

struct Check {
    const char* name;
    bool ok;
};

constexpr Check checks[] = {
    { "a window on the monitor stays put",
        same(placement::keep_inside({ 2000, 200, 400, 300 }, monitor), { 2000, 200, 400, 300 }) },
    { "one off its right and bottom edge moves in",
        same(placement::keep_inside({ 3000, 1000, 400, 300 }, monitor), { 2800, 824, 400, 300 }) },
    { "one off its left and top edge too",
        same(placement::keep_inside({ 1800, 0, 400, 300 }, monitor), { 1920, 100, 400, 300 }) },
    { "one bigger than the monitor shrinks to fill it",
        same(placement::keep_inside({ 0, 0, 5000, 5000 }, monitor), monitor) },
    { "a new window shows the title bar of the one before", shows_title_behind() },
    { "20 windows on one monitor each have their own place", cascades<20>(400, 300, monitor) },
    { "also on the smallest desktop there is", cascades<12>(180, 110, small) },
    { "a window bigger than the monitor fits all the same", cascades<1>(5000, 5000, small) },
    { "a closed window's place is used again", reuses_gap() },
};

constexpr bool all_pass()
{
    for (const Check& check : checks) {
        if (!check.ok)
            return false;
    }
    return true;
}

static_assert(all_pass(), "a window goes to the wrong place");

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
