#include "shutdown_platform.h"

#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

static sigset_t sig_blocked;
static unsigned quit_grace_ms;
static void (*stop_callback)(void);
static void (*grace_callback)(void);

static void *signals_run(void *p) {
    (void)p;
    int sig;
    while (sigwait(&sig_blocked, &sig) != 0) {
    }
    stop_callback();

    struct timespec grace = {(time_t)(quit_grace_ms / 1000), (long)(quit_grace_ms % 1000) * 1000000L};
    while (nanosleep(&grace, &grace) != 0 && errno == EINTR) {
    }
    grace_callback();
    return NULL;
}

int shutdown_platform_listen(unsigned grace_ms, void (*on_stop)(void), void (*on_grace)(void)) {
    quit_grace_ms = grace_ms;
    stop_callback = on_stop;
    grace_callback = on_grace;
    sigemptyset(&sig_blocked);
    sigaddset(&sig_blocked, SIGTERM);
    sigaddset(&sig_blocked, SIGINT);

    int s = pthread_sigmask(SIG_BLOCK, &sig_blocked, NULL);
    if (s != 0) {
        fprintf(stderr, "shutdown_platform_listen(): error in pthread_sigmask(): %d\n", s);
        return -1;
    }

    pthread_t thread;
    s = pthread_create(&thread, NULL, &signals_run, NULL);
    if (s != 0) {
        fprintf(stderr, "shutdown_platform_listen(): error in pthread_create(): %d\n", s);
        return -1;
    }
    pthread_setname_np(thread, "signals_run");
    return 0;
}

[[noreturn]] void shutdown_platform_wait_for_exit(void) {
    for (;;) {
        pause();
    }
}
