// runs commands as child processes for matron and lua

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SYSTEM_CMD_OK = 0,
    SYSTEM_CMD_FAILED, // the command exited non-zero, or was stopped
    SYSTEM_CMD_LOST,   // the command never started, or how it ended is unknown
} system_cmd_result_t;

typedef struct {
    system_cmd_result_t result;
    bool signalled;
    int code; // exit status, the signal that killed it, or errno when lost
} system_cmd_status_t;

typedef uint64_t system_cmd_id_t;

// consumes borrowed chunks on the worker, returns zero or an errno to stop
typedef int (*system_cmd_output_fn)(void *ctx, const char *buf, size_t len);
// called once on the worker with an errno, zero whenever the result is OK
typedef void (*system_cmd_done_fn)(void *ctx, const system_cmd_status_t *status, int error);

typedef struct {
    const char *const *argv; // copied, argv[0] may be a name on PATH
    bool capture_stderr;
    system_cmd_output_fn on_output; // NULL drains and discards stdout
    system_cmd_done_fn on_done;
    void *ctx; // caller keeps this alive until on_done returns
} system_cmd_request_t;

typedef struct system_cmd_pipe system_cmd_pipe_t;

extern void system_cmd_init(void);
// refuses new jobs and requests cancellation without waiting for callbacks
extern void system_cmd_stop(void);
// stops jobs and waits for their completion callbacks
extern void system_cmd_deinit(void);

extern bool system_cmd(const char *cmd, int ref);
// call on the lua thread once a system_cmd callback has returned
extern void system_cmd_handled(void);
extern bool system_cmd_sync(const char *cmd, char **out, size_t *size, system_cmd_status_t *status);
extern bool system_cmd_detached(const char *cmd, const char *unit, int ref);
extern bool system_action(const char *action, int ref);

// copies argv and queues the job, returns zero or an errno
// callbacks may run before return but after *id is set, and must not call lua
extern int system_cmd_submit(const system_cmd_request_t *request, system_cmd_id_t *id);
// requests cancellation without waiting, false once completion has begun
extern bool system_cmd_cancel(system_cmd_id_t id);

extern system_cmd_pipe_t *system_cmd_popen(const char *cmd, bool writable);
extern FILE *system_cmd_pipe_file(system_cmd_pipe_t *p);
extern void system_cmd_pclose(system_cmd_pipe_t *p, system_cmd_status_t *status);
extern void system_cmd_execute(const char *cmd, system_cmd_status_t *status);

#ifdef __cplusplus
}
#endif
