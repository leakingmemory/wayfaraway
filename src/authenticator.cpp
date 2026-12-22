#include "authenticator.hpp"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <format>
#include <utility>

#include <security/pam_appl.h>
#include <sys/eventfd.h>
#include <unistd.h>

#ifdef WAYFARAWAY_CHKPWD_PATH
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#endif

#include "wlr.hpp"

namespace wfa {

namespace {

struct Conversation {
    const char* password;
    std::string message;
};

int converse(int count, const pam_message** messages, pam_response** responses, void* data)
{
    auto* conv = static_cast<Conversation*>(data);

    auto* replies = static_cast<pam_response*>(std::calloc(count, sizeof(pam_response)));
    if (!replies)
        return PAM_BUF_ERR;

    for (int i = 0; i < count; ++i) {
        switch (messages[i]->msg_style) {
        case PAM_PROMPT_ECHO_OFF:
        case PAM_PROMPT_ECHO_ON:
            replies[i].resp = strdup(conv->password);
            if (!replies[i].resp) {
                for (int j = 0; j < i; ++j)
                    std::free(replies[j].resp);
                std::free(replies);
                return PAM_BUF_ERR;
            }
            break;
        case PAM_ERROR_MSG:
        case PAM_TEXT_INFO:
            if (messages[i]->msg)
                conv->message = messages[i]->msg;
            break;
        default:
            break;
        }
    }

    *responses = replies;
    return PAM_SUCCESS;
}

#ifdef WAYFARAWAY_CHKPWD_PATH
// Asks the setuid helper wayfaraway-chkpwd whether `password` is the user's
// own (see src/chkpwd/). Used where an unprivileged process cannot check a
// password through PAM, as on FreeBSD. The password goes to the helper over
// a socket, never through its arguments or environment. Returns an empty
// message on success.
bool check_with_helper(const std::string& password, std::string& message)
{
    int fds[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, fds) != 0) {
        message = "Cannot check the password (socketpair failed)";
        return false;
    }

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, fds[1], STDIN_FILENO);
    char* const argv[] = { const_cast<char*>("wayfaraway-chkpwd"), nullptr };
    char* const envp[] = { nullptr };
    pid_t pid = -1;
    const int spawned = posix_spawn(&pid, WAYFARAWAY_CHKPWD_PATH, &actions, nullptr, argv, envp);
    posix_spawn_file_actions_destroy(&actions);
    close(fds[1]);
    if (spawned != 0) {
        close(fds[0]);
        message = std::format("Cannot run {}: {}", WAYFARAWAY_CHKPWD_PATH, std::strerror(spawned));
        return false;
    }

    // MSG_NOSIGNAL: if the helper is gone, this fails instead of raising
    // SIGPIPE in the compositor.
    std::size_t sent = 0;
    while (sent < password.size()) {
        const ssize_t n = send(fds[0], password.data() + sent, password.size() - sent, MSG_NOSIGNAL);
        if (n <= 0)
            break;
        sent += static_cast<std::size_t>(n);
    }
    shutdown(fds[0], SHUT_WR);
    close(fds[0]);

    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
    if (WIFEXITED(status) && WEXITSTATUS(status) == 0)
        return true;
    if (WIFEXITED(status) && WEXITSTATUS(status) == 1)
        message = "Authentication failed";
    else
        message = std::format("Cannot check the password: is {} installed setuid root?", WAYFARAWAY_CHKPWD_PATH);
    return false;
}
#endif

} // namespace

Authenticator::Authenticator(wl_event_loop* loop, std::string service, std::string user)
    : m_service(std::move(service))
    , m_user(std::move(user))
{
    m_eventfd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (m_eventfd < 0) {
        wlr_log_errno(WLR_ERROR, "eventfd failed; unlocking will be impossible");
        return;
    }
    m_source = wl_event_loop_add_fd(loop, m_eventfd, WL_EVENT_READABLE, &Authenticator::on_eventfd, this);
}

Authenticator::~Authenticator()
{
    if (m_worker.joinable())
        m_worker.join();
    if (m_source)
        wl_event_source_remove(m_source);
    if (m_eventfd >= 0)
        close(m_eventfd);
}

void Authenticator::authenticate(std::string password, ResultCallback callback)
{
    if (m_busy || !m_source) {
        explicit_bzero(password.data(), password.size());
        return;
    }

    if (m_worker.joinable())
        m_worker.join();

    m_busy = true;
    m_callback = std::move(callback);
    m_worker = std::thread([this, password = std::move(password)]() mutable { run(std::move(password)); });
}

void Authenticator::run(std::string password)
{
#ifdef WAYFARAWAY_CHKPWD_PATH
    std::string helper_message;
    const bool helper_success = check_with_helper(password, helper_message);
    explicit_bzero(password.data(), password.size());
    {
        std::scoped_lock lock(m_mutex);
        m_result_success = helper_success;
        m_result_message = std::move(helper_message);
    }
    std::uint64_t done = 1;
    [[maybe_unused]] auto written = write(m_eventfd, &done, sizeof(done));
    return;
#endif

    Conversation conv{ password.c_str(), {} };
    pam_conv pam_conversation{ &converse, &conv };
    pam_handle_t* handle = nullptr;

    int status = pam_start(m_service.c_str(), m_user.c_str(), &pam_conversation, &handle);
    if (status == PAM_SUCCESS)
        status = pam_authenticate(handle, 0);
    if (status == PAM_SUCCESS)
        status = pam_acct_mgmt(handle, 0);

    std::string message = conv.message;
    if (status != PAM_SUCCESS && message.empty())
        message = handle ? pam_strerror(handle, status) : "PAM initialisation failed";

    if (handle)
        pam_end(handle, status);

    explicit_bzero(password.data(), password.size());

    {
        std::scoped_lock lock(m_mutex);
        m_result_success = status == PAM_SUCCESS;
        m_result_message = std::move(message);
    }

    std::uint64_t one = 1;
    [[maybe_unused]] auto n = write(m_eventfd, &one, sizeof(one));
}

int Authenticator::on_eventfd(int fd, uint32_t mask, void* data)
{
    auto* self = static_cast<Authenticator*>(data);

    std::uint64_t value = 0;
    [[maybe_unused]] auto n = read(fd, &value, sizeof(value));

    if (self->m_worker.joinable())
        self->m_worker.join();

    bool success = false;
    std::string message;
    {
        std::scoped_lock lock(self->m_mutex);
        success = self->m_result_success;
        message = std::move(self->m_result_message);
    }

    self->m_busy = false;
    if (auto callback = std::exchange(self->m_callback, nullptr))
        callback(success, std::move(message));
    return 0;
}

} // namespace wfa
