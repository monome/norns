// starts child processes and controls their streams and lifetime

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

typedef struct subprocess subprocess_t;
typedef struct subprocess_cancel subprocess_cancel_t;

typedef struct {
    bool signalled;
    int code; // exit status, or the signal that ended it when signalled
} subprocess_exit_t;

enum {
    SUBPROCESS_STDIN = 1 << 0,
    SUBPROCESS_STDOUT = 1 << 1,
    SUBPROCESS_STDERR = 1 << 2,
};

// argv[0] is a path, or a name found on PATH. returns 0 or an errno
extern int subprocess_start(const char *const argv[], int flags, subprocess_t **out);
// closes owned streams and frees child. the caller must wait for it first
extern void subprocess_release(subprocess_t *child);

extern void subprocess_stop(const subprocess_t *child);
extern void subprocess_kill(const subprocess_t *child);

// returns 0 or an errno, including ECANCELED and ETIMEDOUT. -1 waits forever
extern int subprocess_wait(const subprocess_t *child, subprocess_exit_t *ended, const subprocess_cancel_t *cancel, int wait_ms);
// returns 0 or an errno. size is zero at EOF. -1 waits forever
extern int subprocess_read(const subprocess_t *child, char *buf, size_t cap, size_t *size, const subprocess_cancel_t *cancel, int wait_ms);
// transfers the stream to the caller, who must fclose it. NULL sets errno
extern FILE *subprocess_file(subprocess_t *child, bool writable);

// NULL on failure, with errno set. cancellation persists until reset
extern subprocess_cancel_t *subprocess_cancel_create(void);
extern void subprocess_cancel_signal(subprocess_cancel_t *cancel);
// reset only after the cancelled operation has returned
extern void subprocess_cancel_reset(subprocess_cancel_t *cancel);
extern void subprocess_cancel_destroy(subprocess_cancel_t *cancel);
