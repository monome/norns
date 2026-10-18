#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "subprocess.h"

struct subprocess {
    pid_t pid;
    int out_fd;
    int in_fd;
};

struct subprocess_cancel {
    int pipe[2];
};

static const int WAIT_POLL_MS = 20;

static void close_if_open(int fd) {
    if (fd >= 0) {
        close(fd);
    }
}

static int cloexec_pipe(int fds[2]) {
    return pipe2(fds, O_CLOEXEC) != 0 ? errno : 0;
}

static int set_cloexec(int fd) {
    const int flags = fcntl(fd, F_GETFD);
    if (flags < 0) {
        return errno == EBADF ? 0 : errno;
    }
    if (flags & FD_CLOEXEC) {
        return 0;
    }
    if (fcntl(fd, F_SETFD, flags | FD_CLOEXEC) < 0) {
        return errno == EBADF ? 0 : errno;
    }
    return 0;
}

static int mark_cloexec(void) {
    DIR *dir = opendir("/proc/self/fd");
    if (dir == NULL) {
        return errno;
    }
    const int own = dirfd(dir);
    int err = 0;
    while (err == 0) {
        errno = 0;
        const struct dirent *entry = readdir(dir);
        if (entry == NULL) {
            err = errno;
            break;
        }
        const int fd = atoi(entry->d_name);
        if (fd > STDERR_FILENO && fd != own) {
            err = set_cloexec(fd);
        }
    }
    closedir(dir);
    return err;
}

static int set_streams(posix_spawn_file_actions_t *actions, int flags, int in_fd, int out_fd) {
    int err;
    if (flags & SUBPROCESS_STDIN) {
        err = posix_spawn_file_actions_adddup2(actions, in_fd, STDIN_FILENO);
    } else {
        err = posix_spawn_file_actions_addopen(actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    }
    if (err == 0 && (flags & SUBPROCESS_STDOUT)) {
        err = posix_spawn_file_actions_adddup2(actions, out_fd, STDOUT_FILENO);
    }
    if (err == 0 && (flags & SUBPROCESS_STDERR)) {
        err = posix_spawn_file_actions_adddup2(actions, out_fd, STDERR_FILENO);
    }
    return err;
}

static int set_attributes(posix_spawnattr_t *attr) {
    sigset_t none;
    sigset_t all;
    sigemptyset(&none);
    sigfillset(&all);
    sigdelset(&all, SIGKILL);
    sigdelset(&all, SIGSTOP);
    int err = posix_spawnattr_setflags(attr, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
    if (err == 0) {
        err = posix_spawnattr_setpgroup(attr, 0);
    }
    if (err == 0) {
        err = posix_spawnattr_setsigmask(attr, &none);
    }
    if (err == 0) {
        err = posix_spawnattr_setsigdefault(attr, &all);
    }
    return err;
}

static int spawn(const char *const argv[], int flags, int in_fd, int out_fd, pid_t *pid) {
    posix_spawn_file_actions_t actions;
    posix_spawnattr_t attr;
    int err = posix_spawn_file_actions_init(&actions);
    if (err != 0) {
        return err;
    }
    err = posix_spawnattr_init(&attr);
    if (err != 0) {
        posix_spawn_file_actions_destroy(&actions);
        return err;
    }
    err = set_streams(&actions, flags, in_fd, out_fd);
    if (err == 0) {
        err = set_attributes(&attr);
    }
    if (err == 0) {
        err = mark_cloexec();
    }
    if (err == 0) {
        err = posix_spawnp(pid, argv[0], &actions, &attr, (char *const *)argv, environ);
    }
    posix_spawnattr_destroy(&attr);
    posix_spawn_file_actions_destroy(&actions);
    return err;
}

static uint64_t monotonic_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static int remaining_ms(int wait_ms, uint64_t deadline) {
    if (wait_ms < 0) {
        return -1;
    }
    const uint64_t now = monotonic_ms();
    return deadline > now ? (int)(deadline - now) : 0;
}

static void decode(int wstatus, subprocess_exit_t *ended) {
    ended->signalled = WIFSIGNALED(wstatus);
    ended->code = ended->signalled ? WTERMSIG(wstatus) : WEXITSTATUS(wstatus);
}

static int poll_child(const subprocess_t *child, subprocess_exit_t *ended, int flags) {
    int wstatus = 0;
    pid_t waited;
    do {
        waited = waitpid(child->pid, &wstatus, flags);
    } while (waited < 0 && errno == EINTR);
    if (waited <= 0) {
        return (int)waited;
    }
    decode(wstatus, ended);
    return 1;
}

int subprocess_start(const char *const argv[], int flags, subprocess_t **out) {
    if ((flags & SUBPROCESS_STDERR) && !(flags & SUBPROCESS_STDOUT)) {
        return EINVAL;
    }

    subprocess_t *child = (subprocess_t *)malloc(sizeof(subprocess_t));
    if (child == NULL) {
        return ENOMEM;
    }
    int in[2] = {-1, -1};
    int output[2] = {-1, -1};
    int err = 0;
    if (flags & SUBPROCESS_STDIN) {
        err = cloexec_pipe(in);
    }
    if (err == 0 && (flags & SUBPROCESS_STDOUT)) {
        err = cloexec_pipe(output);
    }
    pid_t pid = -1;
    if (err == 0) {
        err = spawn(argv, flags, in[0], output[1], &pid);
    }
    close_if_open(in[0]);
    close_if_open(output[1]);
    if (err != 0) {
        close_if_open(in[1]);
        close_if_open(output[0]);
        free(child);
        return err;
    }

    child->pid = pid;
    child->out_fd = output[0];
    child->in_fd = in[1];
    *out = child;
    return 0;
}

void subprocess_release(subprocess_t *child) {
    close_if_open(child->out_fd);
    close_if_open(child->in_fd);
    free(child);
}

void subprocess_stop(const subprocess_t *child) {
    kill(-child->pid, SIGTERM);
}

void subprocess_kill(const subprocess_t *child) {
    kill(-child->pid, SIGKILL);
}

int subprocess_wait(const subprocess_t *child, subprocess_exit_t *ended, const subprocess_cancel_t *cancel, int wait_ms) {
    if (wait_ms < 0 && cancel == NULL) {
        return poll_child(child, ended, 0) > 0 ? 0 : errno;
    }
    const uint64_t deadline = monotonic_ms() + (wait_ms < 0 ? 0 : (uint64_t)wait_ms);
    for (;;) {
        const int polled = poll_child(child, ended, WNOHANG);
        if (polled != 0) {
            return polled > 0 ? 0 : errno;
        }
        const int left = remaining_ms(wait_ms, deadline);
        if (left == 0) {
            return ETIMEDOUT;
        }
        const int pause = left < 0 || left > WAIT_POLL_MS ? WAIT_POLL_MS : left;
        struct pollfd pfd = {cancel != NULL ? cancel->pipe[0] : -1, POLLIN, 0};
        const int ready = poll(&pfd, 1, pause);
        if (ready > 0) {
            return ECANCELED;
        }
        if (ready < 0 && errno != EINTR) {
            return errno;
        }
    }
}

int subprocess_read(const subprocess_t *child, char *buf, size_t cap, size_t *size, const subprocess_cancel_t *cancel, int wait_ms) {
    *size = 0;
    if (cap == 0) {
        return 0;
    }
    if (child->out_fd < 0) {
        return EBADF;
    }
    const uint64_t deadline = monotonic_ms() + (wait_ms < 0 ? 0 : (uint64_t)wait_ms);
    for (;;) {
        struct pollfd pfds[] = {{child->out_fd, POLLIN, 0}, {cancel != NULL ? cancel->pipe[0] : -1, POLLIN, 0}};
        const int ready = poll(pfds, 2, remaining_ms(wait_ms, deadline));
        if (ready < 0 && errno == EINTR) {
            continue;
        }
        if (ready < 0) {
            return errno;
        }
        if (ready == 0) {
            return ETIMEDOUT;
        }
        if (pfds[1].revents != 0) {
            return ECANCELED;
        }
        const ssize_t n = read(child->out_fd, buf, cap);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0) {
            return errno;
        }
        *size = (size_t)n;
        return 0;
    }
}

FILE *subprocess_file(subprocess_t *child, bool writable) {
    int *fd = writable ? &child->in_fd : &child->out_fd;
    FILE *file = fdopen(*fd, writable ? "w" : "r");
    if (file != NULL) {
        *fd = -1;
    }
    return file;
}

subprocess_cancel_t *subprocess_cancel_create(void) {
    subprocess_cancel_t *cancel = (subprocess_cancel_t *)malloc(sizeof(subprocess_cancel_t));
    if (cancel == NULL) {
        return NULL;
    }
    if (pipe2(cancel->pipe, O_CLOEXEC | O_NONBLOCK) != 0) {
        const int err = errno;
        free(cancel);
        errno = err;
        return NULL;
    }
    return cancel;
}

void subprocess_cancel_signal(subprocess_cancel_t *cancel) {
    const char stop = 1;
    ssize_t sent;
    do {
        sent = write(cancel->pipe[1], &stop, sizeof(stop));
    } while (sent < 0 && errno == EINTR);
}

void subprocess_cancel_reset(subprocess_cancel_t *cancel) {
    char scrap[64];
    ssize_t n;
    do {
        n = read(cancel->pipe[0], scrap, sizeof(scrap));
    } while (n > 0 || (n < 0 && errno == EINTR));
}

void subprocess_cancel_destroy(subprocess_cancel_t *cancel) {
    close(cancel->pipe[0]);
    close(cancel->pipe[1]);
    free(cancel);
}
