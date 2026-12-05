/* SPDX-License-Identifier: MIT
 * A terminal page owns one PTY master and one direct shell child (from the native PTY terminal,
 * branch native/recovery-pty-terminal-1205). All parent-side I/O belongs to the renderer's loop:
 * the master is nonblocking, input waits in an ordered queue, the child is reaped by its pid only. */
#ifndef MAINLINE_TERMINAL_PTY_H
#define MAINLINE_TERMINAL_PTY_H

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    int fd, status;
    pid_t pid;
    bool exited, write_failed;
    unsigned char *queue;
    size_t start, end, capacity;
} NativeTerminalPty;

static inline bool nt_pty_resize(NativeTerminalPty *p, int rows, int cols)
{
    if (rows < 1 || cols < 1 || rows > USHRT_MAX || cols > USHRT_MAX) {
        errno = EINVAL;
        return false;
    }
    struct winsize size = { .ws_row = (unsigned short)rows, .ws_col = (unsigned short)cols };
    return ioctl(p->fd, TIOCSWINSZ, &size) == 0;
}

static inline void nt_pty_child_failed(int report)
{
    int error = errno;
    ssize_t n;
    do n = write(report, &error, sizeof(error)); while (n < 0 && errno == EINTR);
    _exit(127);
}

static inline pid_t nt_pty_wait(pid_t child, int *status, int flags)
{
    pid_t result;
    do result = waitpid(child, status, flags); while (result < 0 && errno == EINTR);
    return result;
}

/* Prepare the shell environment before forking from the graphical client.
 * Keep cwd, PATH, locale and the session environment supplied by the launcher. */
static inline bool nt_pty_open(NativeTerminalPty *p, int rows, int cols, const char *directory)
{
    *p = (NativeTerminalPty){ .fd = -1, .status = -1 };
    const char *shell = getenv("SHELL");
    if (!shell || !*shell) {
        struct passwd *user = getpwuid(getuid());
        shell = user && user->pw_shell && *user->pw_shell ? user->pw_shell : "/bin/sh";
    }
    char *shell_env = NULL;
    if (asprintf(&shell_env, "SHELL=%s", shell) < 0) return false;
    shell = shell_env + sizeof("SHELL=") - 1;
    extern char **environ;
    size_t count = 0;
    while (environ[count]) count++;
    char **env = calloc(count + 4, sizeof(*env));
    int slave = -1, report[2] = {-1, -1}, error;
    if (!env) goto failed;
    size_t used = 0;
    for (size_t i = 0; i < count; ++i) {
        if (strncmp(environ[i], "TERM=", 5) && strncmp(environ[i], "COLORTERM=", 10) &&
            strncmp(environ[i], "SHELL=", 6) && strncmp(environ[i], "LINES=", 6) &&
            strncmp(environ[i], "COLUMNS=", 8) && strncmp(environ[i], "WAYLAND_SOCKET=", 15) &&
            strncmp(environ[i], "DESKTOP_STARTUP_ID=", 19)) env[used++] = environ[i];
    }
    env[used++] = "TERM=xterm-256color";
    env[used++] = "COLORTERM=truecolor";
    env[used] = shell_env;

    p->fd = posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (p->fd < 0 || grantpt(p->fd) || unlockpt(p->fd)) goto failed;
    char name[PATH_MAX];
    error = ptsname_r(p->fd, name, sizeof(name));
    if (error) { errno = error; goto failed; }
    slave = open(name, O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (slave < 0 || !nt_pty_resize(p, rows, cols)) goto failed;
    struct termios mode;
    if (tcgetattr(slave, &mode) < 0) goto failed;
    mode.c_iflag |= IUTF8;
    if (tcsetattr(slave, TCSANOW, &mode) < 0 || pipe2(report, O_CLOEXEC) < 0) goto failed;

    long fd_limit = sysconf(_SC_OPEN_MAX);
    p->pid = fork();
    if (p->pid < 0) goto failed;
    if (!p->pid) {
        /* Reserve fd 3 for reporting errors through exec, even when the
         * parent was launched with closed standard descriptors. */
        int status_fd = report[1];
        close(report[0]);
        close(p->fd);
        if (status_fd < 3) {
            int copy = fcntl(status_fd, F_DUPFD_CLOEXEC, 3);
            if (copy < 0) nt_pty_child_failed(status_fd);
            close(status_fd);
            status_fd = copy;
        }
        if (setsid() < 0 || ioctl(slave, TIOCSCTTY, 0) < 0) nt_pty_child_failed(status_fd);
        for (int i = 0; i < 3; i++)
            if (dup2(slave, i) < 0 || fcntl(i, F_SETFD, 0) < 0) nt_pty_child_failed(status_fd);
        if (status_fd != 3 && dup3(status_fd, 3, O_CLOEXEC) < 0) nt_pty_child_failed(status_fd);
        if (close_range(4, ~0u, 0) < 0) {
            for (long i = 4; i < fd_limit; i++) close((int)i);
        }
        struct sigaction action = { .sa_handler = SIG_DFL };
        sigemptyset(&action.sa_mask);
        for (int n = 1; n < NSIG; n++) {
            if (n != SIGKILL && n != SIGSTOP) sigaction(n, &action, NULL);
        }
        sigset_t empty;
        sigemptyset(&empty);
        if (sigprocmask(SIG_SETMASK, &empty, NULL) < 0) nt_pty_child_failed(3);
        /* The folder the terminal was opened in (Files' Open in terminal); home when it is gone. */
        if (directory && *directory && chdir(directory) < 0) {
            const char *home = getenv("HOME");
            if ((!home || chdir(home) < 0) && chdir("/") < 0) nt_pty_child_failed(3);
        }
        char *const argv[] = { (char *)shell, "-i", NULL };
        execvpe(shell, argv, env);
        nt_pty_child_failed(3);
    }

    close(slave);
    slave = -1;
    close(report[1]);
    report[1] = -1;
    int child_error = EIO;
    ssize_t n;
    do n = read(report[0], &child_error, sizeof(child_error)); while (n < 0 && errno == EINTR);
    if (n != 0) {
        error = n < 0 ? errno : child_error;
        if (n < 0) kill(p->pid, SIGKILL);
        nt_pty_wait(p->pid, &p->status, 0);
        errno = error;
        goto failed;
    }
    close(report[0]);
    free(env);
    free(shell_env);
    return true;

failed:
    error = errno;
    if (slave >= 0) close(slave);
    if (report[0] >= 0) close(report[0]);
    if (report[1] >= 0) close(report[1]);
    if (p->fd >= 0) close(p->fd);
    *p = (NativeTerminalPty){ .fd = -1, .status = -1, .exited = true };
    free(env);
    free(shell_env);
    errno = error;
    return false;
}

static inline void nt_pty_flush(NativeTerminalPty *p)
{
    while (p->start < p->end) {
        ssize_t n = write(p->fd, p->queue + p->start, p->end - p->start);
        if (n > 0) { p->start += (size_t)n; continue; }
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return;
        p->write_failed = true;
        break;
    }
    p->start = p->end = 0;
}

/* Each caller's bytes occupy one contiguous position in the input stream,
 * including replies from the VT parser and pastes larger than the tty queue. */
static inline bool nt_pty_send(NativeTerminalPty *p, const void *bytes, size_t size)
{
    if (p->fd < 0 || p->pid <= 0 || p->write_failed) { errno = EPIPE; return false; }
    if (!size) return true;
    if (size > p->capacity - p->end) {
        size_t pending = p->end - p->start;
        if (size > SIZE_MAX - pending) { errno = ENOMEM; return false; }
        if (pending + size > p->capacity) {
            size_t cap = p->capacity <= SIZE_MAX / 2 ? 2 * p->capacity : p->capacity;
            if (cap < 256) cap = 256;
            if (cap < pending + size) cap = pending + size;
            unsigned char *queue = realloc(p->queue, cap);
            if (!queue) return false;
            p->queue = queue;
            p->capacity = cap;
        }
        if (p->start && pending) memmove(p->queue, p->queue + p->start, pending);
        p->start = 0;
        p->end = pending;
    }
    memcpy(p->queue + p->end, bytes, size);
    p->end += size;
    nt_pty_flush(p);
    return !p->write_failed;
}

static inline short nt_pty_events(const NativeTerminalPty *p)
{
    return p->fd >= 0 ? POLLIN | (p->end > p->start ? POLLOUT : 0) : 0;
}

static inline void nt_pty_disconnect(NativeTerminalPty *p)
{
    if (p->fd >= 0) close(p->fd);
    p->fd = -1;
    free(p->queue);
    p->queue = NULL;
    p->start = p->end = p->capacity = 0;
}

static inline bool nt_pty_pump(NativeTerminalPty *p,
                               void (*output)(void *, const void *, size_t), void *context)
{
    if (p->exited) return false;
    bool changed = false;
    /* Check child first, then drain the last writes. A detached job that still
     * has the slave open must not prevent exit of its parent shell's window. */
    if (p->pid > 0) {
        pid_t rc = nt_pty_wait(p->pid, &p->status, WNOHANG);
        if (rc > 0 || (rc < 0 && errno == ECHILD)) { p->pid = 0; changed = true; }
    }
    unsigned char buf[8192];
    if (p->fd >= 0) nt_pty_flush(p);
    for (unsigned i = 0; p->fd >= 0 && i < 8;) {
        ssize_t n = read(p->fd, buf, sizeof(buf));
        if (n > 0) {
            output(context, buf, (size_t)n);
            changed = true;
            i++;
        } else {
            if (n < 0 && errno == EINTR) continue;
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) && p->pid > 0) break;
            nt_pty_disconnect(p);
            changed = true;
            break;
        }
    }
    if (p->fd < 0 && p->pid <= 0) p->exited = true;
    return changed;
}

static inline void nt_pty_close(NativeTerminalPty *p)
{
    nt_pty_disconnect(p); /* Hang up the tty and its foreground job. */
    if (p->pid > 0) {
        kill(p->pid, SIGHUP);
        const struct timespec pause = { .tv_nsec = 5000000L };
        int tries = 20;
        pid_t rc;
        while ((rc = nt_pty_wait(p->pid, &p->status, WNOHANG)) == 0 && tries-- > 0)
            nanosleep(&pause, NULL);
        if (rc == 0) {
            kill(p->pid, SIGKILL);
            nt_pty_wait(p->pid, &p->status, 0);
        }
        p->pid = 0;
    }
    p->exited = true;
}
#endif
