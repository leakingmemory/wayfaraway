#include "server.hpp"

#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <system_error>
#include <vector>

#include <pwd.h>
#include <sys/wait.h>
#include <unistd.h>

#include "desktop_icons.hpp"
#include "frame.hpp"
#include "placement.hpp"
#include "program_manager.hpp"
#include "rdp_server.hpp"
#include "task_switcher.hpp"
#include "view.hpp"
#ifdef WAYFARAWAY_HAVE_XWAYLAND
#include "xwayland.hpp"
#endif

namespace wfa {

namespace {

// The cursor theme to use: $XCURSOR_THEME, else an installed theme that has
// cursors. Without one, libxcursor looks for a "default" theme, and if that
// is missing only wlroots' built-in arrow exists (no resize cursors).
std::string cursor_theme()
{
    if (const char* theme = std::getenv("XCURSOR_THEME"); theme && *theme)
        return theme;
    std::vector<std::filesystem::path> bases;
    if (const char* home = std::getenv("HOME"); home && *home) {
        bases.emplace_back(std::filesystem::path(home) / ".local/share/icons");
        bases.emplace_back(std::filesystem::path(home) / ".icons");
    }
    bases.emplace_back("/usr/local/share/icons");
    bases.emplace_back("/usr/share/icons");
    std::error_code ec;
    for (const char* preferred : { "default", "Adwaita", "breeze_cursors", "Breeze_Snow", "DMZ-White" }) {
        for (const auto& base : bases) {
            if (std::filesystem::is_directory(base / preferred / "cursors", ec))
                return preferred;
        }
    }
    for (const auto& base : bases) {
        for (const auto& entry : std::filesystem::directory_iterator(base, ec)) {
            if (std::filesystem::is_directory(entry.path() / "cursors", ec))
                return entry.path().filename().string();
        }
    }
    return {};
}

std::string current_user()
{
    if (const passwd* pw = getpwuid(getuid()); pw && pw->pw_name)
        return pw->pw_name;
    if (const char* user = std::getenv("USER"))
        return user;
    return "unknown";
}

} // namespace

Server::Server(Config config)
    : m_config(std::move(config))
{
    m_display = wl_display_create();
    m_loop = wl_display_get_event_loop(m_display);

    m_backend = wlr_headless_backend_create(m_loop);
    // A CPU renderer keeps every frame directly readable for the RDP encoder.
    m_renderer = wlr_pixman_renderer_create();
    wlr_renderer_init_wl_display(m_renderer, m_display);
    m_allocator = wlr_allocator_autocreate(m_backend, m_renderer);

    m_compositor = wlr_compositor_create(m_display, 6, m_renderer);
    wlr_subcompositor_create(m_display);
    wlr_data_device_manager_create(m_display);
    wlr_primary_selection_v1_device_manager_create(m_display);
    wlr_viewporter_create(m_display);

    m_output_layout = wlr_output_layout_create(m_display);
    wlr_xdg_output_manager_v1_create(m_display, m_output_layout);

    m_scene = wlr_scene_create();
    m_scene_layout = wlr_scene_attach_output_layout(m_scene, m_output_layout);

    static constexpr float background_color[4] = { static_cast<float>(retro::desktop.r),
        static_cast<float>(retro::desktop.g), static_cast<float>(retro::desktop.b), 1.0f };
    m_background = wlr_scene_rect_create(&m_scene->tree, 0, 0, background_color);
    m_desktop_tree = wlr_scene_tree_create(&m_scene->tree);
    // The first child of the desktop tree, so windows always stack above the
    // minimized icons.
    m_desktop_icons = std::make_unique<DesktopIcons>(m_desktop_tree);
    m_unmanaged_tree = wlr_scene_tree_create(m_desktop_tree);
    m_overlay_tree = wlr_scene_tree_create(&m_scene->tree);
    m_switcher = std::make_unique<TaskSwitcher>(m_overlay_tree);
    m_lock_tree = wlr_scene_tree_create(&m_scene->tree);
    // Fail closed: nothing on the desktop is visible until the first unlock.
    wlr_scene_node_set_enabled(&m_desktop_tree->node, false);

    m_xdg_shell = wlr_xdg_shell_create(m_display, 6);
    m_new_toplevel.connect(&m_xdg_shell->events.new_toplevel, [this](void* data) {
        add_view(std::make_unique<XdgView>(*this, static_cast<wlr_xdg_toplevel*>(data)));
    });
    m_new_popup.connect(&m_xdg_shell->events.new_popup, [](void* data) {
        new Popup(static_cast<wlr_xdg_popup*>(data));
    });

    // Server-side decorations: windows get the retro frame.
    m_decoration_manager = wlr_xdg_decoration_manager_v1_create(m_display);
    m_new_decoration.connect(&m_decoration_manager->events.new_toplevel_decoration, [this](void* data) {
        auto* decoration = static_cast<wlr_xdg_toplevel_decoration_v1*>(data);
        if (auto* view = dynamic_cast<XdgView*>(view_for_surface(decoration->toplevel->base->surface)))
            view->set_decoration(decoration);
    });

    m_cursor = wlr_cursor_create();
    wlr_cursor_attach_output_layout(m_cursor, m_output_layout);
    const std::string theme = cursor_theme();
    if (theme.empty()) {
        wlr_log(WLR_INFO, "No cursor theme installed; only the default arrow is available");
    } else {
        wlr_log(WLR_INFO, "Cursor theme: %s", theme.c_str());
        // Clients look the theme up themselves; give them the same one.
        setenv("XCURSOR_THEME", theme.c_str(), 0);
    }
    setenv("XCURSOR_SIZE", "24", 0);
    m_cursor_manager = wlr_xcursor_manager_create(theme.empty() ? nullptr : theme.c_str(), 24);
    wlr_xcursor_manager_load(m_cursor_manager, 1);

    m_seat = wlr_seat_create(m_display, "seat0");
    wlr_seat_set_capabilities(m_seat, WL_SEAT_CAPABILITY_POINTER | WL_SEAT_CAPABILITY_KEYBOARD);
    setup_keyboard();

    m_request_set_cursor.connect(&m_seat->events.request_set_cursor, [this](void* data) {
        auto* event = static_cast<wlr_seat_pointer_request_set_cursor_event*>(data);
        if (!locked() && event->seat_client == m_seat->pointer_state.focused_client)
            wlr_cursor_set_surface(m_cursor, event->surface, event->hotspot_x, event->hotspot_y);
    });
    m_request_set_selection.connect(&m_seat->events.request_set_selection, [this](void* data) {
        auto* event = static_cast<wlr_seat_request_set_selection_event*>(data);
        wlr_seat_set_selection(m_seat, event->source, event->serial);
    });
    m_request_set_primary_selection.connect(&m_seat->events.request_set_primary_selection, [this](void* data) {
        auto* event = static_cast<wlr_seat_request_set_primary_selection_event*>(data);
        wlr_seat_set_primary_selection(m_seat, event->source, event->serial);
    });

    m_authenticator = std::make_unique<Authenticator>(m_loop, m_config.pam_service, current_user());
    m_lock_screen = std::make_unique<LockScreen>(m_loop, m_lock_tree, *m_authenticator);
    m_lock_screen->on_unlock = [this] { on_unlocked(); };

    m_new_output.connect(&m_backend->events.new_output, [this](void* data) {
        create_output(static_cast<wlr_output*>(data));
    });
}

Server::~Server()
{
    set_frame_sink(nullptr);
    m_rdp.reset();
#ifdef WAYFARAWAY_HAVE_XWAYLAND
    // Before the clients: Xwayland restarts when its client goes.
    m_xwayland.reset();
#endif
    if (m_display)
        wl_display_destroy_clients(m_display);
    m_application_watcher.reset();
    m_programs = nullptr;
    m_views.clear();

    m_lock_screen.reset();
    m_switcher.reset();
    m_desktop_icons.reset();
    m_authenticator.reset();

    m_new_toplevel.disconnect();
    m_new_popup.disconnect();
    m_new_decoration.disconnect();
    m_request_set_cursor.disconnect();
    m_request_set_selection.disconnect();
    m_request_set_primary_selection.disconnect();
    m_keyboard_key.disconnect();
    m_keyboard_modifiers.disconnect();
    m_new_output.disconnect();

    wlr_scene_node_destroy(&m_scene->tree.node);
    wlr_xcursor_manager_destroy(m_cursor_manager);
    wlr_cursor_destroy(m_cursor);
    wlr_keyboard_finish(&m_keyboard);
    wlr_backend_destroy(m_backend);
    wl_display_destroy(m_display);
    wlr_allocator_destroy(m_allocator);
    wlr_renderer_destroy(m_renderer);
}

bool Server::start()
{
    // Without a keymap no key means anything, so nobody could even unlock.
    if (!m_keyboard.keymap) {
        wlr_log(WLR_ERROR, "Can't start without a keymap");
        return false;
    }

    const char* socket = wl_display_add_socket_auto(m_display);
    if (!socket) {
        wlr_log(WLR_ERROR, "Unable to create a Wayland socket");
        return false;
    }

    m_rdp = std::make_unique<RdpServer>(*this);
    set_frame_sink(m_rdp.get());

    if (!wlr_backend_start(m_backend)) {
        wlr_log(WLR_ERROR, "Unable to start the headless backend");
        return false;
    }
    // One output until an RDP client says how many monitors it has.
    set_monitor_layout({ { 0, 0, m_config.width, m_config.height, true } });
    if (m_outputs.empty()) {
        wlr_log(WLR_ERROR, "Unable to create the virtual output");
        return false;
    }
    wlr_cursor_set_xcursor(m_cursor, m_cursor_manager, "default");
    const wlr_box primary = primary_box();
    wlr_cursor_warp_closest(m_cursor, nullptr, primary.x + primary.width / 2.0, primary.y + primary.height / 2.0);

    if (!m_rdp->listen())
        return false;

    setenv("WAYLAND_DISPLAY", socket, 1);
    // Desktop files may be limited to (or hidden from) particular desktops.
    setenv("XDG_CURRENT_DESKTOP", std::string(desktop_name).c_str(), 1);
    auto programs = std::make_unique<ProgramsView>(*this, m_icon_loader,
        [this](const std::string& group) { open_group(group); });
    m_programs = programs.get();
    add_view(std::move(programs));
    reload_applications();
    m_programs->open(ProgramsView::initial_box(m_program_groups.size(), primary));
    m_application_watcher = std::make_unique<DesktopEntryWatcher>(m_loop, [this] { reload_applications(); });
    // X11 clients get our Xwayland, if any, and never whatever display we
    // might have been started from.
    unsetenv("DISPLAY");
#ifdef WAYFARAWAY_HAVE_XWAYLAND
    if (!m_config.xwayland)
        wlr_log(WLR_INFO, "Xwayland is turned off (--no-xwayland); X11 apps can't run");
    else if ((m_xwayland = Xwayland::create(*this, m_display, m_compositor, m_cursor_manager)))
        setenv("DISPLAY", m_xwayland->display_name(), 1);
#endif
    wlr_log(WLR_INFO, "Wayland socket: %s; desktop is locked", socket);

    for (const auto& command : m_config.startup_commands)
        spawn(command);
    return true;
}

void Server::run()
{
    wl_display_run(m_display);
}

void Server::lock()
{
    switcher_cancel();
    m_super_tap = false;
    if (locked()) {
        m_lock_screen->lock(); // resets any half-typed password
        return;
    }

    wlr_log(WLR_INFO, "Locking session");
    reset_cursor_mode();
    m_lock_screen->lock();
    wlr_scene_node_set_enabled(&m_desktop_tree->node, false);
    wlr_seat_keyboard_notify_clear_focus(m_seat);
    wlr_seat_pointer_notify_clear_focus(m_seat);
    wlr_cursor_set_xcursor(m_cursor, m_cursor_manager, "default");
    if (on_lock_changed)
        on_lock_changed(true);
}

void Server::on_unlocked()
{
    wlr_scene_node_set_enabled(&m_desktop_tree->node, true);
    if (on_lock_changed)
        on_lock_changed(false);
    focus_topmost();
    process_cursor_motion(0);
}

void Server::create_output(wlr_output* wlr_output)
{
    // Only outputs we asked for exist (headless backend); the monitor they
    // stand for was stashed by set_monitor_layout.
    const Monitor monitor = m_pending_monitor;

    wlr_output_init_render(wlr_output, m_allocator, m_renderer);

    wlr_output_state state;
    wlr_output_state_init(&state);
    wlr_output_state_set_enabled(&state, true);
    wlr_output_state_set_custom_mode(&state, monitor.width, monitor.height, 0);
    wlr_output_commit_state(wlr_output, &state);
    wlr_output_state_finish(&state);

    auto output = std::make_unique<Output>();
    Output* raw = output.get();
    raw->output = wlr_output;
    raw->frame.connect(&wlr_output->events.frame, [this, raw](void*) { render_frame(*raw); });
    raw->destroy.connect(&wlr_output->events.destroy, [this, raw](void*) {
        // Deletes `raw`, including the listener running this.
        std::erase_if(m_outputs, [raw](const auto& o) { return o.get() == raw; });
    });

    wlr_output_layout_output* layout_output = wlr_output_layout_add(m_output_layout, wlr_output, monitor.x, monitor.y);
    raw->scene_output = wlr_scene_output_create(m_scene, wlr_output);
    wlr_scene_output_layout_add_output(m_scene_layout, layout_output, raw->scene_output);

    m_outputs.push_back(std::move(output));
}

void Server::configure_output(Output& output, const Monitor& monitor)
{
    if (output.output->width != monitor.width || output.output->height != monitor.height) {
        wlr_output_state state;
        wlr_output_state_init(&state);
        wlr_output_state_set_custom_mode(&state, monitor.width, monitor.height, 0);
        if (!wlr_output_commit_state(output.output, &state))
            wlr_log(WLR_ERROR, "Failed to resize %s to %dx%d", output.output->name, monitor.width, monitor.height);
        wlr_output_state_finish(&state);
    }
    // Moves the output if it is already in the layout.
    wlr_output_layout_add(m_output_layout, output.output, monitor.x, monitor.y);
}

std::vector<Monitor> Server::set_monitor_layout(std::vector<Monitor> monitors)
{
    constexpr std::size_t max_monitors = 16;
    constexpr int min_size = 200;
    constexpr int max_size = 8192;

    if (monitors.empty())
        monitors.push_back({ 0, 0, m_config.width, m_config.height, true });
    if (monitors.size() > max_monitors)
        monitors.resize(max_monitors);

    for (auto& m : monitors) {
        m.width = std::clamp(m.width, min_size, max_size);
        m.height = std::clamp(m.height, min_size, max_size);
    }

    // Exactly one primary, and it comes first.
    auto primary = std::ranges::find_if(monitors, &Monitor::primary);
    if (primary == monitors.end())
        primary = monitors.begin();
    std::rotate(monitors.begin(), primary, primary + 1);
    for (std::size_t i = 0; i < monitors.size(); ++i)
        monitors[i].primary = i == 0;

    // Normalise so the desktop's top-left is (0, 0).
    const int min_x = std::ranges::min(monitors, {}, &Monitor::x).x;
    const int min_y = std::ranges::min(monitors, {}, &Monitor::y).y;
    int max_x = 0, max_y = 0;
    for (auto& m : monitors) {
        m.x -= min_x;
        m.y -= min_y;
        max_x = std::max(max_x, m.x + m.width);
        max_y = std::max(max_y, m.y + m.height);
    }
    if (max_x > max_size || max_y > max_size) {
        wlr_log(WLR_ERROR, "Monitor layout %dx%d exceeds %dx%d; using the primary monitor only", max_x, max_y,
            max_size, max_size);
        monitors.resize(1);
        monitors[0].x = monitors[0].y = 0;
    }

    if (monitors == m_monitors && m_outputs.size() == monitors.size())
        return m_monitors;

    // Reuse existing outputs (keeping windows where they are), then add or
    // remove the difference.
    for (std::size_t i = 0; i < monitors.size(); ++i) {
        if (i < m_outputs.size()) {
            configure_output(*m_outputs[i], monitors[i]);
        } else {
            m_pending_monitor = monitors[i];
            if (!wlr_headless_add_output(m_backend, monitors[i].width, monitors[i].height))
                wlr_log(WLR_ERROR, "Unable to create a virtual output");
        }
    }
    while (m_outputs.size() > monitors.size())
        wlr_output_destroy(m_outputs.back()->output); // erased by its destroy listener

    m_monitors = std::move(monitors);
    layout_changed();
    return m_monitors;
}

void Server::layout_changed()
{
    wlr_output_layout_get_box(m_output_layout, nullptr, &m_desktop);
    for (const auto& m : m_monitors)
        wlr_log(WLR_INFO, "Output %dx%d at %d,%d%s", m.width, m.height, m.x, m.y, m.primary ? " (primary)" : "");
    wlr_log(WLR_INFO, "Desktop is %dx%d", m_desktop.width, m_desktop.height);

    wlr_scene_rect_set_size(m_background, m_desktop.width, m_desktop.height);
    m_desktop_icons->set_area(primary_box());
    m_lock_screen->set_layout(m_desktop.width, m_desktop.height, primary_box());
    if (m_frame_sink)
        m_frame_sink->on_layout(m_desktop.width, m_desktop.height);

    // The sink starts from a blank desktop, so repaint every output in full.
    for (auto& output : m_outputs) {
        wlr_damage_ring_add_whole(&output->scene_output->damage_ring);
        wlr_output_schedule_frame(output->output);
    }

    // Windows left outside every output move to the primary one; maximized
    // windows follow the size of theirs.
    const wlr_box primary = primary_box();
    for (auto& view : m_views) {
        if (!view->mapped())
            continue;
        const wlr_box box = view->outer_box();
        if (!wlr_output_layout_intersects(m_output_layout, nullptr, &box)) {
            // Moving the outer box moves the surface by the same amount.
            view->move_to(view->x() + primary.x + std::max(0, (primary.width - box.width) / 2) - box.x,
                view->y() + primary.y + std::max(0, (primary.height - box.height) / 2) - box.y);
        }
        view->fit_to_output();
    }

    // Keep the pointer on the desktop.
    wlr_cursor_warp_closest(m_cursor, nullptr, m_cursor->x, m_cursor->y);
}

wlr_box Server::output_box_at(double lx, double ly) const
{
    wlr_output* output = wlr_output_layout_output_at(m_output_layout, lx, ly);
    if (!output) {
        double cx = 0, cy = 0;
        wlr_output_layout_closest_point(m_output_layout, nullptr, lx, ly, &cx, &cy);
        output = wlr_output_layout_output_at(m_output_layout, cx, cy);
    }
    if (!output)
        return primary_box();
    wlr_box box{};
    wlr_output_layout_get_box(m_output_layout, output, &box);
    return box;
}

wlr_box Server::primary_box() const
{
    if (m_monitors.empty())
        return { 0, 0, m_config.width, m_config.height };
    const Monitor& m = m_monitors.front();
    return { m.x, m.y, m.width, m.height };
}

void Server::render_frame(Output& output)
{
    wlr_output_state state;
    wlr_output_state_init(&state);

    if (wlr_scene_output_build_state(output.scene_output, &state, nullptr)) {
        if (m_frame_sink && (state.committed & WLR_OUTPUT_STATE_BUFFER) && state.buffer) {
            void* data = nullptr;
            std::uint32_t format = 0;
            std::size_t stride = 0;
            if (wlr_buffer_begin_data_ptr_access(state.buffer, WLR_BUFFER_DATA_PTR_ACCESS_READ, &data, &format, &stride)) {
                pixman_region32_t damage;
                if (state.committed & WLR_OUTPUT_STATE_DAMAGE) {
                    pixman_region32_init(&damage);
                    pixman_region32_copy(&damage, &state.damage);
                } else {
                    pixman_region32_init_rect(&damage, 0, 0, state.buffer->width, state.buffer->height);
                }

                wlr_box box{};
                wlr_output_layout_get_box(m_output_layout, output.output, &box);
                m_frame_sink->on_frame(static_cast<const std::byte*>(data), state.buffer->width,
                    state.buffer->height, stride, box.x, box.y, &damage);

                pixman_region32_fini(&damage);
                wlr_buffer_end_data_ptr_access(state.buffer);
            }
        }
        wlr_output_commit_state(output.output, &state);
    }
    wlr_output_state_finish(&state);

    timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    wlr_scene_output_send_frame_done(output.scene_output, &now);
}

void Server::spawn(const std::string& command) const
{
    // Double fork so children are reparented to init and never become
    // zombies; we cannot ignore SIGCHLD because PAM helpers need waitpid().
    pid_t child = fork();
    if (child < 0) {
        wlr_log_errno(WLR_ERROR, "fork failed");
        return;
    }
    if (child == 0) {
        setsid();
        if (fork() == 0) {
            execl("/bin/sh", "/bin/sh", "-c", command.c_str(), static_cast<char*>(nullptr));
            _exit(127);
        }
        _exit(0);
    }
    waitpid(child, nullptr, 0);
}

void Server::spawn(const std::vector<std::string>& argv, const std::string& directory) const
{
    if (argv.empty())
        return;
    // Built before forking: only async-signal-safe calls in the child.
    std::vector<char*> args;
    for (const auto& arg : argv)
        args.push_back(const_cast<char*>(arg.c_str()));
    args.push_back(nullptr);

    pid_t child = fork();
    if (child < 0) {
        wlr_log_errno(WLR_ERROR, "fork failed");
        return;
    }
    if (child == 0) {
        setsid();
        if (fork() == 0) {
            if (!directory.empty() && chdir(directory.c_str()) != 0) {
                // Run anyway, from the current directory.
            }
            execvp(args[0], args.data());
            _exit(127);
        }
        _exit(0);
    }
    waitpid(child, nullptr, 0);
}

// --- Desktop shell ----------------------------------------------------------

void Server::reload_applications()
{
    m_applications = load_desktop_entries();
    m_program_groups = group_programs(m_applications);
    m_programs->set_groups(m_program_groups);

    // Open groups follow, and close if they are gone.
    std::vector<GroupView*> open;
    for (const auto& view : m_views) {
        if (auto* group = dynamic_cast<GroupView*>(view.get()))
            open.push_back(group);
    }
    for (GroupView* view : open) {
        const auto group = std::ranges::find(m_program_groups, view->title(), &ProgramGroup::name);
        if (group != m_program_groups.end())
            view->set_programs(group->programs);
        else
            view->close();
    }
}

GroupView* Server::group_view(const std::string& name) const
{
    for (const auto& view : m_views) {
        if (auto* group = dynamic_cast<GroupView*>(view.get()); group && group->title() == name)
            return group;
    }
    return nullptr;
}

void Server::open_group(const std::string& name)
{
    if (GroupView* view = group_view(name)) {
        activate_view(view);
        return;
    }
    const auto group = std::ranges::find(m_program_groups, name, &ProgramGroup::name);
    if (group == m_program_groups.end())
        return;

    // Like any new window, on the monitor under the pointer.
    std::vector<wlr_box> taken;
    for (const auto& view : m_views) {
        if (view->mapped())
            taken.push_back(view->outer_box());
    }
    const wlr_box size = GroupView::initial_size(group->programs.size());
    const wlr_box box
        = placement::cascade(size.width, size.height, output_box_at(m_cursor->x, m_cursor->y), taken);

    auto view = std::make_unique<GroupView>(
        *this, m_icon_loader, [this](const DesktopEntry& entry) { launch(entry); }, *group);
    GroupView* raw = view.get();
    add_view(std::move(view));
    raw->open(box);
    process_cursor_motion(0);
}

void Server::launch(const DesktopEntry& entry)
{
    const auto argv = entry.argv(m_config.terminal);
    if (argv.empty()) {
        wlr_log(WLR_ERROR, "Launcher: cannot parse Exec of %s", entry.id.c_str());
        return;
    }
    wlr_log(WLR_INFO, "Launcher: starting %s", entry.id.c_str());
    spawn(argv, entry.path);
}

View* Server::view_for_surface(wlr_surface* surface) const
{
    if (!surface)
        return nullptr;
    for (const auto& view : m_views) {
        if (view->surface() == surface)
            return view.get();
    }
    return nullptr;
}

cairo_surface_t* Server::icon_for_view(const View& view)
{
    if (dynamic_cast<const ShellView*>(&view))
        return m_icon_loader.group_icon(32); // only the launcher has these
    const DesktopEntry* entry = find_entry_for_app_id(m_applications, view.app_id());
    return m_icon_loader.get(entry ? entry->icon : view.app_id(), 32);
}

void Server::minimize_view(View* view)
{
    if (view->minimized())
        return;
    if (m_grabbed_view == view)
        reset_cursor_mode();
    const bool was_focused = has_focus(view);
    view->set_minimized(true);
    view->set_activated(false);

    const std::string label = view->title().empty() ? view->app_id() : view->title();
    m_desktop_icons->add({ view, label, icon_for_view(*view), [this, view] { restore_view(view); } });

    if (was_focused) {
        wlr_seat_keyboard_notify_clear_focus(m_seat);
        focus_topmost();
    }
    process_cursor_motion(0);
}

void Server::restore_view(View* view)
{
    m_desktop_icons->remove(view);
    view->set_minimized(false);
    focus_view(view);
    process_cursor_motion(0);
}

void Server::view_title_changed(View* view)
{
    if (view->minimized())
        m_desktop_icons->set_label(view, view->title().empty() ? view->app_id() : view->title());
}

bool Server::has_focus(const View* view) const
{
    const wlr_surface* focused = m_seat->keyboard_state.focused_surface;
    return view->surface() ? focused == view->surface() : !focused && view->activated();
}

View* Server::focused_view() const
{
    const auto it = std::ranges::find_if(
        m_views, [](const auto& v) { return v->activated() && v->mapped() && !v->minimized(); });
    return it == m_views.end() ? nullptr : it->get();
}

View* Server::topmost_view(const View* except) const
{
    const auto it = std::ranges::find_if(
        m_views, [except](const auto& v) { return v.get() != except && v->mapped() && !v->minimized(); });
    return it == m_views.end() ? nullptr : it->get();
}

void Server::focus_topmost()
{
    focus_view(topmost_view());
}

// Super and Ctrl+Esc: open the launcher, or go back to the window you came
// from if it already has focus.
void Server::toggle_programs()
{
    if (has_focus(m_programs)) {
        focus_view(topmost_view(m_programs));
        process_cursor_motion(0);
    } else {
        activate_view(m_programs);
    }
}

void Server::cycle_launcher(View* from, int direction)
{
    std::vector<View*> windows{ m_programs };
    for (const auto& group : m_program_groups) {
        if (GroupView* view = group_view(group.name))
            windows.push_back(view);
    }
    std::erase_if(windows, [](const View* view) { return view->minimized(); });

    const auto it = std::ranges::find(windows, from);
    if (it == windows.end())
        return;
    const auto count = static_cast<int>(windows.size());
    focus_view(windows[(static_cast<int>(it - windows.begin()) + direction + count) % count]);
    process_cursor_motion(0);
}

// --- Alt+Tab ----------------------------------------------------------------

void Server::switcher_step(int direction)
{
    if (m_switcher->active()) {
        m_switcher->step(direction);
        return;
    }

    // Most recently used first: m_views is in focus order.
    std::vector<TaskSwitcher::Task> tasks;
    for (const auto& view : m_views) {
        if (!view->mapped())
            continue;
        tasks.push_back({ view.get(), view->title().empty() ? view->app_id() : view->title(), icon_for_view(*view),
            view->minimized() });
    }

    // The first press already moves to the next task, so a quick Alt+Tab
    // flips between the two most recent ones.
    const std::size_t count = tasks.size();
    const std::size_t initial = count < 2 ? 0 : direction > 0 ? 1 : count - 1;
    m_switcher->start(std::move(tasks), output_box_at(m_cursor->x, m_cursor->y), initial);
}

void Server::switcher_commit()
{
    const void* key = m_switcher->selected();
    m_switcher->hide();
    if (key)
        activate_task(key);
}

void Server::switcher_cancel()
{
    if (m_switcher)
        m_switcher->hide();
}

void Server::activate_task(const void* key)
{
    for (const auto& view : m_views) {
        if (view.get() != key)
            continue;
        if (view->minimized())
            restore_view(view.get());
        else
            focus_view(view.get());
        process_cursor_motion(0);
        return;
    }
}

// --- Views ---------------------------------------------------------------

void Server::add_view(std::unique_ptr<View> view)
{
    m_views.push_front(std::move(view));
    raise_unmanaged();
}

void Server::deactivate_views(View* except)
{
    for (const auto& view : m_views) {
        if (view.get() != except && view->activated())
            view->set_activated(false);
    }
}

void Server::raise_unmanaged()
{
    wlr_scene_node_raise_to_top(&m_unmanaged_tree->node);
}

void Server::activate_view(View* view)
{
    if (view->mapped())
        activate_task(view);
}

void Server::focus_unmanaged(wlr_surface* surface)
{
    if (locked())
        return;
    // The window it belongs to stays active. That isn't one of ours.
    if (View* view = focused_view(); view && !view->surface())
        view->set_activated(false);
    wlr_seat_keyboard_notify_enter(m_seat, surface, m_keyboard.keycodes, m_keyboard.num_keycodes,
        &m_keyboard.modifiers);
}

void Server::unmanaged_unmapped(wlr_surface* surface)
{
    if (m_seat->keyboard_state.focused_surface == surface) {
        wlr_seat_keyboard_notify_clear_focus(m_seat);
        focus_topmost();
    }
    if (m_seat->pointer_state.focused_surface == surface)
        process_cursor_motion(0);
}

void Server::focus_view(View* view)
{
    if (!view || view->minimized())
        return;

    auto it = std::ranges::find_if(m_views, [view](const auto& v) { return v.get() == view; });
    if (it == m_views.end())
        return;

    if (has_focus(view) && !locked())
        return;

    // Not just the one with keyboard focus: that can be an X11 menu, or
    // nothing while locked.
    deactivate_views(view);

    m_views.splice(m_views.begin(), m_views, it);
    wlr_scene_node_raise_to_top(&view->tree()->node);
    raise_unmanaged();
    view->set_activated(true);

    if (locked())
        return;

    // The keys for a window of ours don't go through the seat (see on_key).
    if (wlr_surface* surface = view->surface())
        wlr_seat_keyboard_notify_enter(m_seat, surface, m_keyboard.keycodes, m_keyboard.num_keycodes,
            &m_keyboard.modifiers);
    else
        wlr_seat_keyboard_notify_clear_focus(m_seat);
}

void Server::view_mapped(View* view)
{
    // Centre new windows (frame included) on the monitor under the pointer,
    // cascading so they do not stack exactly. X11 windows that chose their
    // own place keep it, if all of the window is on the desktop, as do ours.
    const wlr_box outer = view->outer_box();
    const bool keep = view->placed_by_client()
        && wlr_output_layout_contains_point(m_output_layout, nullptr, outer.x, outer.y)
        && wlr_output_layout_contains_point(m_output_layout, nullptr, outer.x + outer.width - 1,
            outer.y + outer.height - 1);
    if (!keep) {
        const wlr_box output = output_box_at(m_cursor->x, m_cursor->y);
        // Among the clients' windows; ours are placed apart.
        const int mapped = static_cast<int>(
            std::ranges::count_if(m_views, [](const auto& v) { return v->mapped() && v->surface(); }));
        const int offset = ((mapped - 1) % 8) * 32;
        view->move_to(view->x() + output.x + std::max(0, (output.width - outer.width) / 2 + offset) - outer.x,
            view->y() + output.y + std::max(0, (output.height - outer.height) / 2 + offset) - outer.y);
    }
    focus_view(view);
}

void Server::view_unmapped(View* view)
{
    if (m_grabbed_view == view)
        reset_cursor_mode();
    if (m_frame_view == view)
        m_frame_view = nullptr;
    switcher_cancel();
    m_desktop_icons->remove(view);
    if (view->minimized())
        view->set_minimized(false); // a remapped window comes back visible

    if (has_focus(view)) {
        wlr_seat_keyboard_notify_clear_focus(m_seat);
        // `view` is unmapped now, so it is skipped.
        focus_topmost();
    }
}

void Server::view_destroyed(View* view)
{
    if (m_grabbed_view == view)
        reset_cursor_mode();
    if (m_frame_view == view)
        m_frame_view = nullptr;
    m_frame_clicks.forget(view);
    switcher_cancel();
    m_desktop_icons->remove(view);
    std::erase_if(m_views, [view](const auto& v) { return v.get() == view; });
}

} // namespace wfa
