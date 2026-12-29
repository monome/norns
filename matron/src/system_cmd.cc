#include <chrono>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "events.h"
#include "subprocess.h"
#include "system_cmd_platform.h"

#include "log.h"
#include "system_cmd.h"

//----------------------------
//--- types and variables

#define SYSTEM_CMD_TERM_GRACE_MS 2000
#define SYSTEM_CMD_DETACH_OUTPUT_BYTES 4096
#define SYSTEM_CMD_CAPTURE_MAX (1024 * 1024)

typedef struct {
    char *buf;
    size_t len;
    size_t room;
    size_t max; // zero for no limit
    bool truncated;
} capture_t;

typedef struct {
    subprocess_t *child;
    subprocess_cancel_t *cancel;
    int error; // an errno when norns stopped or lost the command, else zero
    bool output_ended;
    bool ended;
    system_cmd_status_t status;
} handle_t;

struct system_cmd_pipe {
    subprocess_t *child;
    FILE *file;
};

typedef struct {
    char text[SYSTEM_CMD_DETACH_OUTPUT_BYTES];
    size_t len;
} launch_output_t;

typedef struct job {
    bool detach;
    bool should_stop_norns;
    char *cmd;
    char *unit;
    int cb_ref;
    system_cmd_id_t id;
    system_cmd_request_t request;
    bool cancelled;
    struct job *next;
} job_t;

typedef struct {
    job_t *head;
    job_t *tail;
    job_t *active;
    bool quit;
    bool started;
    bool is_callback_pending;
    pthread_t thread;
    subprocess_cancel_t *cancel;
    const char *name;
} worker_t;

static pthread_mutex_t jobs_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t jobs_ready = PTHREAD_COND_INITIALIZER;
static worker_t commands = {};
static worker_t actions = {};
static worker_t native = {};
static worker_t *const workers[] = {&commands, &actions, &native};
static system_cmd_id_t next_id = 1;

static void cancel_pending_commands(void);

static uint64_t now_ms(void) {
    return (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

static void status_of(const subprocess_exit_t *ended, system_cmd_status_t *status) {
    status->signalled = ended->signalled;
    status->code = ended->code;
    status->result = !ended->signalled && ended->code == 0 ? SYSTEM_CMD_OK : SYSTEM_CMD_FAILED;
}

static void status_lost(int err, system_cmd_status_t *status) {
    const system_cmd_status_t lost = {SYSTEM_CMD_LOST, false, err};
    *status = lost;
}

static void status_of_wait(const subprocess_t *child, system_cmd_status_t *status) {
    subprocess_exit_t ended;
    const int err = subprocess_wait(child, &ended, NULL, -1);
    if (err == 0) {
        status_of(&ended, status);
    } else {
        status_lost(err, status);
    }
}

static void handle_set_status(handle_t *h, const subprocess_exit_t *ended) {
    status_of(ended, &h->status);
    h->ended = true;
}

static void handle_set_lost(handle_t *h, int err) {
    h->error = err;
    status_lost(err, &h->status);
    h->ended = true;
}

static bool handle_wait(handle_t *h, int wait_ms) {
    subprocess_exit_t ended;
    const int err = subprocess_wait(h->child, &ended, h->cancel, wait_ms);
    if (err == 0) {
        handle_set_status(h, &ended);
    } else if (err == ECANCELED || err == ETIMEDOUT) {
        return false;
    } else {
        handle_set_lost(h, err);
    }
    return true;
}

static void handle_stop(handle_t *h) {
    if (h->ended) {
        return;
    }
    h->cancel = NULL;
    subprocess_stop(h->child);

    const uint64_t deadline = now_ms() + SYSTEM_CMD_TERM_GRACE_MS;
    while (!h->output_ended) {
        const uint64_t now = now_ms();
        if (now >= deadline) {
            break;
        }
        char scrap[4096];
        size_t size;
        const int err = subprocess_read(h->child, scrap, sizeof(scrap), &size, NULL, (int)(deadline - now));
        if (err != 0) {
            break;
        }
        h->output_ended = size == 0;
    }

    const uint64_t now = now_ms();
    if (!h->output_ended || !handle_wait(h, now < deadline ? (int)(deadline - now) : 0)) {
        subprocess_kill(h->child);
        handle_wait(h, -1);
    }
}

static void handle_fail(handle_t *h, int error) {
    h->error = error;
    handle_stop(h);
    h->status.result = SYSTEM_CMD_FAILED;
}

static handle_t *handle_start(const char *const argv[], int flags, int *err) {
    handle_t *h = (handle_t *)calloc(1, sizeof(handle_t));
    if (h == NULL) {
        *err = ENOMEM;
        return NULL;
    }

    *err = subprocess_start(argv, flags, &h->child);
    if (*err != 0) {
        norns_log(stderr, "system_cmd: could not start %s: %s\n", argv[0], strerror(*err));
        free(h);
        return NULL;
    }

    h->cancel = NULL;
    h->status.result = SYSTEM_CMD_OK;
    return h;
}

static handle_t *handle_open(const char *cmd, int *err) {
    const char *argv[4];
    system_cmd_platform_shell(cmd, argv);
    return handle_start(argv, SUBPROCESS_STDOUT, err);
}

static size_t handle_read(handle_t *h, char *out, size_t cap) {
    if (cap == 0 || h->ended) {
        return 0;
    }

    size_t size;
    const int err = subprocess_read(h->child, out, cap, &size, h->cancel, -1);
    if (err != 0) {
        handle_fail(h, err);
        return 0;
    }
    if (size == 0) {
        h->output_ended = true;
        if (!handle_wait(h, -1)) {
            handle_fail(h, ECANCELED);
        }
    }
    return size;
}

static void handle_read_all(handle_t *h, void *ctx, system_cmd_output_fn on_chunk) {
    for (;;) {
        char buf[4096];
        const size_t n = handle_read(h, buf, sizeof(buf));
        if (n == 0) {
            return;
        }
        const int err = on_chunk != NULL ? on_chunk(ctx, buf, n) : 0;
        if (err != 0) {
            handle_fail(h, err);
            return;
        }
    }
}

static void handle_close(handle_t *h, system_cmd_status_t *status) {
    handle_stop(h);
    subprocess_release(h->child);
    if (status != NULL) {
        *status = h->status;
    }
    free(h);
}

static int capture_append(void *ctx, const char *chunk, size_t size) {
    capture_t *cap = (capture_t *)ctx;
    const bool is_over = cap->max != 0 && size > cap->max - cap->len;
    const size_t take = is_over ? cap->max - cap->len : size;
    const size_t needed = cap->len + take;
    if (needed > cap->room) {
        size_t room = needed > cap->room * 2 ? needed : cap->room * 2;
        if (cap->max != 0 && room > cap->max) {
            room = cap->max;
        }
        char *grown = (char *)realloc(cap->buf, room);
        if (grown == NULL) {
            return ENOMEM;
        }
        cap->buf = grown;
        cap->room = room;
    }
    memcpy(cap->buf + cap->len, chunk, take);
    cap->len = needed;
    if (is_over && !cap->truncated) {
        cap->truncated = true;
        norns_log(stderr, "system_cmd: output exceeded cap, truncating\n");
    }
    return 0;
}

static int capture_finish(capture_t *cap, int error) {
    if (error == 0) {
        if (cap->truncated) {
            const char *last = (const char *)memrchr(cap->buf, '\n', cap->len);
            if (last != NULL) {
                cap->len = last - cap->buf + 1;
            }
        }
        char *out = (char *)realloc(cap->buf, cap->len + 1);
        if (out != NULL) {
            out[cap->len] = '\0';
            cap->buf = out;
            cap->len += 1;
            return 0;
        }
        error = ENOMEM;
    }
    free(cap->buf);
    cap->buf = NULL;
    cap->len = 0;
    return error;
}

// FIXME the settings password change passes a plaintext password through here,
// and stderr reaches the journal and maiden. system_cmd_popen could pass it on
// stdin instead
static void log_cmd_failure(const char *label, const char *cmd, const handle_t *h) {
    if (h->error != 0) {
        norns_log(stderr, "%s: command (%s) failed: %s\n", label, cmd, strerror(h->error));
    } else if (h->status.signalled) {
        norns_log(stderr, "%s: command (%s) failed: killed by signal %d\n", label, cmd, h->status.code);
    } else {
        norns_log(stderr, "%s: command (%s) failed: exit status %d\n", label, cmd, h->status.code);
    }
}

static void job_free(job_t *job) {
    free(job->cmd);
    free(job->unit);
    if (job->request.argv != NULL) {
        for (size_t i = 0; job->request.argv[i] != NULL; ++i) {
            free((void *)job->request.argv[i]);
        }
        free((void *)job->request.argv);
    }
    free(job);
}

static void job_enqueue(worker_t *worker, job_t *job) {
    if (worker->tail != NULL) {
        worker->tail->next = job;
    } else {
        worker->head = job;
    }
    worker->tail = job;
    pthread_cond_broadcast(&jobs_ready);
}

static job_t *job_new(const char *cmd, const char *unit, int cb_ref) {
    job_t *job = (job_t *)calloc(1, sizeof(job_t));
    if (job == NULL) {
        return NULL;
    }
    job->cb_ref = cb_ref;
    job->cmd = strdup(cmd);
    job->unit = unit != NULL ? strdup(unit) : NULL;
    if (job->cmd == NULL || (unit != NULL && job->unit == NULL)) {
        job_free(job);
        return NULL;
    }

    return job;
}

static bool job_post(worker_t *worker, job_t *job) {
    if (job == NULL) {
        return false;
    }
    job->detach = worker == &actions;
    pthread_mutex_lock(&jobs_lock);
    if (!worker->started || worker->quit) {
        pthread_mutex_unlock(&jobs_lock);
        job_free(job);
        return false;
    }
    job_enqueue(worker, job);
    pthread_mutex_unlock(&jobs_lock);
    return true;
}

static void post_cmd_result(int cb_ref, char *capture, size_t size, int error) {
    union event_data *ev = event_data_new(EVENT_SYSTEM_CMD);
    ev->system_cmd.capture = capture;
    ev->system_cmd.size = size;
    ev->system_cmd.error = error;
    ev->system_cmd.cb_ref = cb_ref;
    pthread_mutex_lock(&jobs_lock);
    commands.is_callback_pending = true;
    pthread_mutex_unlock(&jobs_lock);
    event_post(ev);
}

static void run_cmd_job(const job_t *job) {
    capture_t cap = {};
    cap.max = SYSTEM_CMD_CAPTURE_MAX;

    int err;
    handle_t *h = handle_open(job->cmd, &err);
    if (h != NULL) {
        h->cancel = commands.cancel;
        handle_read_all(h, &cap, capture_append);
        if (h->error != 0) {
            log_cmd_failure("system_cmd", job->cmd, h);
        }
        err = h->error;
        handle_close(h, NULL);
    }

    err = capture_finish(&cap, err);
    post_cmd_result(job->cb_ref, cap.buf, cap.len, err);
}

static void post_launch_done(int cb_ref, bool ok, const char *err) {
    union event_data *ev = event_data_new(EVENT_SYSTEM_CMD_DONE);
    ev->system_cmd_done.err = (!ok && err != NULL) ? strdup(err) : NULL;
    ev->system_cmd_done.cb_ref = cb_ref;
    ev->system_cmd_done.ok = ok;
    event_post(ev);
}

static int launch_append(void *ctx, const char *buf, size_t len) {
    launch_output_t *out = (launch_output_t *)ctx;
    const size_t room = sizeof(out->text) - 1 - out->len;
    const size_t take = len < room ? len : room;
    memcpy(out->text + out->len, buf, take);
    out->len += take;
    out->text[out->len] = '\0';
    return 0;
}

// the callback hears whether the launcher queued cmd, not how cmd ends
static void run_detach_job(const job_t *job) {
    system_cmd_launcher_t launcher;
    const char *why = NULL;
    if (!system_cmd_platform_launcher(job->cmd, job->unit, &launcher, &why)) {
        post_launch_done(job->cb_ref, false, why);
        return;
    }

    int err;
    handle_t *h = handle_start(launcher.argv, SUBPROCESS_STDOUT | SUBPROCESS_STDERR, &err);
    if (h == NULL) {
        norns_log(stderr, "system_cmd_detached: could not start the launcher for unit %s\n", job->unit);
        post_launch_done(job->cb_ref, false, "could not start the launcher");
        return;
    }

    launch_output_t out = {{0}, 0};
    h->cancel = actions.cancel;
    handle_read_all(h, &out, launch_append);

    const bool ok = h->status.result == SYSTEM_CMD_OK;
    if (!ok) {
        log_cmd_failure("system_cmd_detached", job->cmd, h);
        if (h->error != 0) {
            snprintf(out.text, sizeof(out.text), "launcher stopped: %s", strerror(h->error));
        } else if (out.len == 0 && h->status.signalled) {
            snprintf(out.text, sizeof(out.text), "launcher killed by signal %d", h->status.code);
        } else if (out.len == 0) {
            snprintf(out.text, sizeof(out.text), "launcher exit status %d", h->status.code);
        }
    }
    handle_close(h, NULL);

    if (job->should_stop_norns) {
        cancel_pending_commands();
    }
    post_launch_done(job->cb_ref, ok, out.text);
}

static void run_native_job(const job_t *job, system_cmd_status_t *status, int *error) {
    const system_cmd_request_t *request = &job->request;
    const int flags = SUBPROCESS_STDOUT | (request->capture_stderr ? SUBPROCESS_STDERR : 0);
    handle_t *h = handle_start(request->argv, flags, error);
    if (h == NULL) {
        status_lost(*error, status);
        return;
    }
    h->cancel = native.cancel;
    handle_read_all(h, request->ctx, request->on_output);
    *error = h->error;
    handle_close(h, status);
}

static void cancel_pending_commands(void) {
    pthread_mutex_lock(&jobs_lock);
    for (size_t i = 0; i < sizeof(workers) / sizeof(workers[0]); ++i) {
        worker_t *worker = workers[i];
        if (worker == &actions) {
            continue;
        }
        for (job_t *job = worker->head; job != NULL; job = job->next) {
            job->cancelled = true;
        }
        if (worker->active != NULL) {
            worker->active->cancelled = true;
            subprocess_cancel_signal(worker->cancel);
        }
    }
    pthread_mutex_unlock(&jobs_lock);
}

static bool is_worker_ready(const worker_t *worker) {
    if (worker->head == NULL || worker->is_callback_pending) {
        return false;
    }
    if (worker == &actions) {
        return true;
    }
    return actions.active == NULL || !actions.active->should_stop_norns;
}

static void *worker_main(void *ctx) {
    worker_t *worker = (worker_t *)ctx;
    system_cmd_platform_thread_name(worker->name);
    for (;;) {
        pthread_mutex_lock(&jobs_lock);
        while (!worker->quit && !is_worker_ready(worker)) {
            pthread_cond_wait(&jobs_ready, &jobs_lock);
        }
        job_t *job = worker->head;
        if (job == NULL) {
            pthread_mutex_unlock(&jobs_lock);
            return NULL;
        }
        worker->head = job->next;
        if (worker->head == NULL) {
            worker->tail = NULL;
        }
        worker->active = job;
        const bool is_cancelled = job->cancelled;
        const bool should_quit = worker->quit;
        pthread_mutex_unlock(&jobs_lock);

        system_cmd_status_t status = {SYSTEM_CMD_FAILED, false, 0};
        int error = ECANCELED;
        if (!is_cancelled && !should_quit) {
            if (job->id != 0) {
                run_native_job(job, &status, &error);
            } else if (job->detach) {
                run_detach_job(job);
            } else {
                run_cmd_job(job);
            }
        } else if (is_cancelled && job->id == 0 && !job->detach) {
            post_cmd_result(job->cb_ref, NULL, 0, ECANCELED);
        }

        pthread_mutex_lock(&jobs_lock);
        if (job->cancelled || worker->quit) {
            status.result = SYSTEM_CMD_FAILED;
            error = ECANCELED;
        }
        worker->active = NULL;
        if (job->should_stop_norns) {
            pthread_cond_broadcast(&jobs_ready);
        }
        subprocess_cancel_reset(worker->cancel);
        pthread_mutex_unlock(&jobs_lock);

        if (job->id != 0) {
            job->request.on_done(job->request.ctx, &status, error);
        }
        job_free(job);
    }
}

static void worker_start(worker_t *worker, const char *name) {
    if (worker->started) {
        return;
    }
    worker->cancel = subprocess_cancel_create();
    if (worker->cancel == NULL) {
        norns_log(stderr, "system_cmd: could not create the stop pipe\n");
        return;
    }
    worker->quit = false;
    worker->is_callback_pending = false;
    worker->name = name;
    if (pthread_create(&worker->thread, NULL, worker_main, worker) != 0) {
        subprocess_cancel_destroy(worker->cancel);
        norns_log(stderr, "system_cmd: could not start the command thread\n");
        return;
    }
    worker->started = true;
}

//-------------------------------
//-- extern function definitions

void system_cmd_init(void) {
    pthread_mutex_lock(&jobs_lock);
    worker_start(&commands, "system_cmd");
    worker_start(&actions, "system_actions");
    worker_start(&native, "system_cmd_jobs");
    pthread_mutex_unlock(&jobs_lock);
}

void system_cmd_stop(void) {
    pthread_mutex_lock(&jobs_lock);
    for (size_t i = 0; i < sizeof(workers) / sizeof(workers[0]); ++i) {
        worker_t *worker = workers[i];
        if (worker->started) {
            worker->quit = true;
            subprocess_cancel_signal(worker->cancel);
        }
    }
    pthread_cond_broadcast(&jobs_ready);
    pthread_mutex_unlock(&jobs_lock);
}

void system_cmd_deinit(void) {
    system_cmd_stop();
    for (size_t i = 0; i < sizeof(workers) / sizeof(workers[0]); ++i) {
        worker_t *worker = workers[i];
        if (worker->started) {
            pthread_join(worker->thread, NULL);
            pthread_mutex_lock(&jobs_lock);
            subprocess_cancel_destroy(worker->cancel);
            worker->started = false;
            pthread_mutex_unlock(&jobs_lock);
        }
    }
}

bool system_cmd(const char *cmd, int cb_ref) {
    return job_post(&commands, job_new(cmd, NULL, cb_ref));
}

void system_cmd_handled(void) {
    pthread_mutex_lock(&jobs_lock);
    commands.is_callback_pending = false;
    pthread_cond_broadcast(&jobs_ready);
    pthread_mutex_unlock(&jobs_lock);
}

bool system_cmd_sync(const char *cmd, char **out, size_t *size, system_cmd_status_t *status) {
    int err;
    handle_t *h = handle_open(cmd, &err);
    if (h == NULL) {
        if (status != NULL) {
            status_lost(err, status);
        }
        *out = NULL;
        *size = 0;
        errno = err;
        return false;
    }

    capture_t cap = {};
    handle_read_all(h, &cap, capture_append);
    if (h->error != 0) {
        log_cmd_failure("system_cmd_sync", cmd, h);
    }
    err = capture_finish(&cap, h->error);
    if (err != 0 && h->status.result == SYSTEM_CMD_OK) {
        h->status.result = SYSTEM_CMD_FAILED;
    }
    handle_close(h, status);
    *out = cap.buf;
    *size = cap.len;
    if (err != 0) {
        errno = err;
        return false;
    }
    return true;
}

bool system_cmd_detached(const char *cmd, const char *unit, int cb_ref) {
    return job_post(&actions, job_new(cmd, unit, cb_ref));
}

bool system_action(const char *action, int cb_ref) {
    char buf[512];
    const char *cmd = NULL;
    const char *unit = NULL;
    if (!system_cmd_platform_action(action, buf, sizeof(buf), &cmd, &unit)) {
        norns_log(stderr, "system_action: unknown action (%s)\n", action);
        return false;
    }
    job_t *job = job_new(cmd, unit, cb_ref);
    if (job == NULL) {
        return false;
    }
    job->should_stop_norns = strcmp(action, "shutdown") == 0 || strcmp(action, "reset") == 0;
    return job_post(&actions, job);
}

int system_cmd_submit(const system_cmd_request_t *request, system_cmd_id_t *id) {
    if (id == NULL) {
        return EINVAL;
    }
    *id = 0;
    if (request == NULL || request->argv == NULL || request->argv[0] == NULL || request->argv[0][0] == '\0' || request->on_done == NULL) {
        return EINVAL;
    }
    size_t count = 0;
    while (request->argv[count] != NULL) {
        ++count;
    }
    job_t *job = (job_t *)calloc(1, sizeof(job_t));
    if (job == NULL) {
        return ENOMEM;
    }
    job->request = *request;
    char **argv = (char **)calloc(count + 1, sizeof(char *));
    job->request.argv = argv;
    if (argv == NULL) {
        job_free(job);
        return ENOMEM;
    }
    for (size_t i = 0; i < count; ++i) {
        argv[i] = strdup(request->argv[i]);
        if (argv[i] == NULL) {
            job_free(job);
            return ENOMEM;
        }
    }

    pthread_mutex_lock(&jobs_lock);
    int err = 0;
    if (!native.started || native.quit) {
        err = ESHUTDOWN;
    } else {
        job->id = next_id++;
        *id = job->id;
        job_enqueue(&native, job);
    }
    pthread_mutex_unlock(&jobs_lock);
    if (err != 0) {
        job_free(job);
    }
    return err;
}

bool system_cmd_cancel(system_cmd_id_t id) {
    if (id == 0) {
        return false;
    }
    pthread_mutex_lock(&jobs_lock);
    job_t *job = native.active;
    if (job != NULL && job->id == id) {
        job->cancelled = true;
        subprocess_cancel_signal(native.cancel);
    } else {
        for (job = native.head; job != NULL; job = job->next) {
            if (job->id == id) {
                job->cancelled = true;
                break;
            }
        }
    }
    const bool found = job != NULL;
    pthread_mutex_unlock(&jobs_lock);
    return found;
}

system_cmd_pipe_t *system_cmd_popen(const char *cmd, bool writable) {
    system_cmd_pipe_t *p = (system_cmd_pipe_t *)calloc(1, sizeof(system_cmd_pipe_t));
    if (p == NULL) {
        errno = ENOMEM;
        return NULL;
    }
    const char *argv[4];
    system_cmd_platform_shell(cmd, argv);
    const int err = subprocess_start(argv, writable ? SUBPROCESS_STDIN : SUBPROCESS_STDOUT, &p->child);
    if (err != 0) {
        free(p);
        errno = err;
        return NULL;
    }
    p->file = subprocess_file(p->child, writable);
    if (p->file == NULL) {
        const int fail = errno;
        subprocess_kill(p->child);
        subprocess_exit_t ended;
        subprocess_wait(p->child, &ended, NULL, -1);
        subprocess_release(p->child);
        free(p);
        errno = fail;
        return NULL;
    }
    return p;
}

FILE *system_cmd_pipe_file(system_cmd_pipe_t *p) {
    return p->file;
}

void system_cmd_pclose(system_cmd_pipe_t *p, system_cmd_status_t *status) {
    const int closed = fclose(p->file);
    const int close_err = errno;
    status_of_wait(p->child, status);
    subprocess_release(p->child);
    // as in glibc's pclose, a failed exit outranks a failed final flush
    if (closed != 0 && status->result == SYSTEM_CMD_OK) {
        status_lost(close_err, status);
    }
    free(p);
}

void system_cmd_execute(const char *cmd, system_cmd_status_t *status) {
    const char *argv[4];
    system_cmd_platform_shell(cmd, argv);
    subprocess_t *child;
    const int err = subprocess_start(argv, 0, &child);
    if (err != 0) {
        status_lost(err, status);
        return;
    }
    status_of_wait(child, status);
    subprocess_release(child);
}
