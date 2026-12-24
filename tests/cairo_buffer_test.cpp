// Checks that what CairoBuffer::show draws reaches the next frame, with
// wlroots' scene graph and a headless output but without the compositor.
// In particular the last of several drawings between two frames, each of
// which can get the memory of the one just freed: a double-click draws
// twice.

#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "cairo_buffer.hpp"
#include "wlr.hpp"

namespace {

using namespace wfa;

constexpr int output_width = 320;
constexpr int output_height = 200;

constexpr std::uint32_t red = 0xff0000;
constexpr std::uint32_t green = 0x00ff00;
constexpr std::uint32_t blue = 0x0000ff;

int failures = 0;

void check(const char* name, bool ok)
{
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", name);
    failures += !ok;
}

void show(wlr_scene_buffer* node, int width, int height, std::uint32_t color)
{
    CairoBuffer::show(node, width, height, [color](cairo_t* cr) {
        cairo_set_source_rgb(cr, color >> 16 & 1, color >> 8 & 1, color & 1);
        cairo_paint(cr);
    });
}

struct Frame {
    bool drawn = false;   // all of the box has the colour
    bool damaged = false; // all of the box is damaged, so it is sent on
    bool any_damage = false;
};

// Renders a frame as Server::render_frame does, and looks for `color` in
// `box`.
Frame render(wlr_scene_output* scene_output, wlr_box box, std::uint32_t color)
{
    Frame frame;
    wlr_output_state state;
    wlr_output_state_init(&state);
    void* data = nullptr;
    std::uint32_t format = 0;
    std::size_t stride = 0;
    if (wlr_scene_output_build_state(scene_output, &state, nullptr) && state.buffer
        && wlr_buffer_begin_data_ptr_access(state.buffer, WLR_BUFFER_DATA_PTR_ACCESS_READ, &data, &format, &stride)) {
        frame.drawn = true;
        for (int y = box.y; y < box.y + box.height; ++y) {
            const auto* row = reinterpret_cast<const std::uint32_t*>(static_cast<const std::byte*>(data) + y * stride);
            for (int x = box.x; x < box.x + box.width; ++x)
                frame.drawn = frame.drawn && (row[x] & 0xffffff) == color;
        }
        wlr_buffer_end_data_ptr_access(state.buffer);

        pixman_box32_t extents{ box.x, box.y, box.x + box.width, box.y + box.height };
        frame.damaged = !(state.committed & WLR_OUTPUT_STATE_DAMAGE)
            || pixman_region32_contains_rectangle(&state.damage, &extents) == PIXMAN_REGION_IN;
        frame.any_damage = !(state.committed & WLR_OUTPUT_STATE_DAMAGE) || pixman_region32_not_empty(&state.damage);
        wlr_output_commit_state(scene_output->output, &state);
    }
    wlr_output_state_finish(&state);
    return frame;
}

} // namespace

int main()
{
    wl_event_loop* loop = wl_event_loop_create();
    wlr_backend* backend = wlr_headless_backend_create(loop);
    wlr_renderer* renderer = wlr_pixman_renderer_create();
    wlr_allocator* allocator = wlr_allocator_autocreate(backend, renderer);
    wlr_output* output = wlr_headless_add_output(backend, output_width, output_height);
    wlr_output_init_render(output, allocator, renderer);
    {
        wlr_output_state state;
        wlr_output_state_init(&state);
        wlr_output_state_set_enabled(&state, true);
        wlr_output_state_set_custom_mode(&state, output_width, output_height, 0);
        check("the headless output starts", wlr_output_commit_state(output, &state));
        wlr_output_state_finish(&state);
    }

    wlr_scene* scene = wlr_scene_create();
    wlr_scene_output* scene_output = wlr_scene_output_create(scene, output);
    constexpr float grey[4] = { 0.5f, 0.5f, 0.5f, 1.0f };
    wlr_scene_rect_create(&scene->tree, output_width, output_height, grey);
    wlr_scene_buffer* node = wlr_scene_buffer_create(&scene->tree, nullptr);
    wlr_scene_node_set_position(&node->node, 30, 20);
    const wlr_box box{ 30, 20, 200, 120 };
    render(scene_output, box, red);

    show(node, box.width, box.height, red);
    Frame frame = render(scene_output, box, red);
    check("a drawing is in the next frame", frame.drawn && frame.damaged);

    frame = render(scene_output, box, red);
    check("and in the one after, without damage", frame.drawn && !frame.any_damage);

    bool drawn = true;
    bool damaged = true;
    for (int i = 0; i < 20; ++i) {
        const std::uint32_t last = i % 2 ? red : blue;
        show(node, box.width, box.height, green);
        show(node, box.width, box.height, last);
        frame = render(scene_output, box, last);
        drawn = drawn && frame.drawn;
        damaged = damaged && frame.damaged;
    }
    check("the last of two drawings is in the next frame", drawn);
    check("and damaged, so it is sent", damaged);

    show(node, box.width, box.height, green);
    show(node, 100, 60, blue);
    frame = render(scene_output, { box.x, box.y, 100, 60 }, blue);
    check("also when it has another size", frame.drawn && frame.damaged);

    wlr_scene_node_destroy(&scene->tree.node);
    wlr_backend_destroy(backend);
    wlr_allocator_destroy(allocator);
    wlr_renderer_destroy(renderer);
    wl_event_loop_destroy(loop);
    return failures == 0 ? 0 : 1;
}
