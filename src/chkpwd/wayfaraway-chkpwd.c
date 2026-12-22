/*
 * wayfaraway-chkpwd: tells whether a password is the calling user's own.
 *
 * FreeBSD only. There, the password hashes are in /etc/master.passwd, which
 * only root can read, and PAM's pam_unix has no helper for an unprivileged
 * process (Linux-PAM has unix_chkpwd). This program is that helper. It is
 * installed setuid root so that wayfaraway itself never needs root.
 *
 * It is kept small so it can be read and checked in one go:
 *
 *   - It takes no arguments. The account is always the caller's own (the
 *     real uid), so it cannot be used to try passwords for other users.
 *   - The password comes on standard input (from wayfaraway, over a socket),
 *     never in the arguments or the environment, so nothing shows it in ps,
 *     /proc or the environment. At most MAX_PASSWORD bytes are read.
 *   - Root is used for one thing only: reading the caller's password hash.
 *     Then the program gives up root for good and enters capability mode
 *     (Capsicum) before it hashes the password.
 *   - Locked (*LOCKED*), expired and password-less accounts never match.
 *   - The answer is the exit status, nothing is printed: 0 = the password is
 *     right, 1 = it is wrong, 2 = something went wrong. A wrong password
 *     costs one second, to slow down guessing.
 *   - The password and the hash are kept out of swap (mlock) and wiped
 *     before the program exits.
 */

#include <sys/types.h>
#include <sys/capsicum.h>
#include <sys/mman.h>

#include <errno.h>
#include <pwd.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum { OK = 0, WRONG = 1, ERROR = 2 };

#define MAX_PASSWORD 1024

/* Kept in static storage so they can be locked in memory and wiped. */
static char password[MAX_PASSWORD + 1];
static char hash[512];
static struct crypt_data crypt_buffer;

static void wipe(void)
{
    explicit_bzero(password, sizeof(password));
    explicit_bzero(hash, sizeof(hash));
    explicit_bzero(&crypt_buffer, sizeof(crypt_buffer));
}

static int finish(int result)
{
    wipe();
    if (result == WRONG)
        sleep(1);
    return result;
}

/* Reads the password from standard input: all of it, up to MAX_PASSWORD
 * bytes. Returns 0, or -1 if it is too long, empty or cannot be read. */
static int read_password(void)
{
    size_t length = 0;
    for (;;) {
        ssize_t n = read(STDIN_FILENO, password + length, sizeof(password) - 1 - length);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0)
            return -1;
        if (n == 0)
            break;
        length += (size_t)n;
        if (length == sizeof(password) - 1) {
            /* Full: anything more means the password is too long. */
            char extra;
            if (read(STDIN_FILENO, &extra, 1) != 0)
                return -1;
            break;
        }
    }
    password[length] = '\0';
    /* An embedded NUL would cut the password short in crypt_r. */
    if (length == 0 || strlen(password) != length)
        return -1;
    return 0;
}

int main(int argc, char **argv)
{
    static char *no_environment[] = { NULL };
    extern char **environ;
    (void)argv;

    /* Nothing from the caller's environment or open files is used. */
    environ = no_environment;
    closefrom(STDERR_FILENO + 1);

    if (argc != 1)
        return finish(ERROR);

    /* Locking memory needs root on FreeBSD, so do it before giving it up. */
    if (mlock(password, sizeof(password)) != 0 || mlock(hash, sizeof(hash)) != 0
        || mlock(&crypt_buffer, sizeof(crypt_buffer)) != 0)
        return finish(ERROR);

    if (read_password() != 0)
        return finish(WRONG);

    /* As root, getpwuid reads the hash from master.passwd. */
    const uid_t uid = getuid();
    const struct passwd *pw = getpwuid(uid);
    if (pw == NULL || pw->pw_passwd == NULL)
        return finish(ERROR);
    const int locked = strncmp(pw->pw_passwd, "*LOCKED*", 8) == 0;
    const int expired = pw->pw_expire != 0 && time(NULL) >= pw->pw_expire;
    const size_t hash_length = strlen(pw->pw_passwd);
    if (hash_length >= sizeof(hash))
        return finish(ERROR);
    memcpy(hash, pw->pw_passwd, hash_length + 1);
    endpwent();

    /* Give up root for good: real, effective and saved uid all become the
     * caller's. Then allow nothing but computing (Capsicum). */
    if (setuid(uid) != 0 || geteuid() != uid || getuid() != uid)
        return finish(ERROR);
    if (cap_enter() != 0 && errno != ENOSYS)
        return finish(ERROR);

    /* Locked, expired and password-less accounts never match. */
    if (locked || expired || hash_length == 0)
        return finish(WRONG);

    const char *computed = crypt_r(password, hash, &crypt_buffer);
    if (computed == NULL || strlen(computed) != hash_length
        || timingsafe_bcmp(computed, hash, hash_length) != 0)
        return finish(WRONG);
    return finish(OK);
}
