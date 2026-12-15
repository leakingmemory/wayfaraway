#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <format>
#include <print>
#include <string>

#include <sys/stat.h>
#include <unistd.h>

#include "config.hpp"
#include "server.hpp"

namespace {

// Wayland needs XDG_RUNTIME_DIR for its socket. Without a login manager to
// set it (on FreeBSD, or started from a plain shell) make a private one.
// Anyone can create a name in /tmp first, so an existing directory is only
// used when it is ours and nobody else's.
bool ensure_runtime_dir()
{
    if (const char* dir = std::getenv("XDG_RUNTIME_DIR"); dir && *dir)
        return true;

    const char* tmp = std::getenv("TMPDIR");
    const std::string path = std::format("{}/wayfaraway-{}", tmp && *tmp ? tmp : "/tmp", getuid());
    if (mkdir(path.c_str(), 0700) != 0 && errno != EEXIST) {
        wlr_log(WLR_ERROR, "XDG_RUNTIME_DIR is not set, and %s can't be created: %s", path.c_str(),
            std::strerror(errno));
        return false;
    }
    struct stat st{};
    if (lstat(path.c_str(), &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != getuid()
        || (st.st_mode & 077) != 0) {
        wlr_log(WLR_ERROR, "XDG_RUNTIME_DIR is not set, and %s is not a private directory of ours",
            path.c_str());
        return false;
    }
    setenv("XDG_RUNTIME_DIR", path.c_str(), 1);
    wlr_log(WLR_INFO, "XDG_RUNTIME_DIR is not set; using %s", path.c_str());
    return true;
}

} // namespace

int main(int argc, char** argv)
{
    auto config = wfa::parse_args(argc, argv);
    if (!config) {
        if (config.error().empty())
            return 0;
        std::println(stderr, "wayfaraway: {}", config.error());
        return 1;
    }

    wlr_log_init(config->verbose ? WLR_DEBUG : WLR_INFO, nullptr);
    wlr_log(WLR_INFO, "wayfaraway %s starting", WAYFARAWAY_VERSION);

    // A vanished RDP socket must not kill the whole session.
    std::signal(SIGPIPE, SIG_IGN);

    if (!ensure_runtime_dir())
        return 1;

    wfa::Server server(std::move(*config));
    if (!server.start())
        return 1;
    server.run();
    return 0;
}
