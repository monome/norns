#include "shutdown.h"

#include <atomic>
#include <cstdlib>

#include "crone_main.h"
#include "events.h"
#include "jack_client.h"
#include "log.h"
#include "matron_main.h"
#include "shutdown_platform.h"
#include "system_cmd.h"

static const unsigned quit_grace_ms = 2000;
static std::atomic<bool> is_quit_claimed;

static void shutdown_clients(void) {
    system_cmd_stop();
    crone_stop_input();
    system_cmd_deinit();
    crone_stop_audio();
    crone_finish_disk();
    jack_client_deinit();
    crone_cleanup();
}

static void on_stop(void) {
    system_cmd_stop();
    event_post(event_data_new(EVENT_QUIT));
}

static void on_grace(void) {
    if (!is_quit_claimed.exchange(true)) {
        norns_log(stderr, "shutdown grace expired\n");
        if (matron_initialized()) {
            shutdown_clients();
        }
        std::_Exit(0);
    }
}

int norns_shutdown_listen(void) {
    is_quit_claimed = false;
    return shutdown_platform_listen(quit_grace_ms, on_stop, on_grace);
}

void norns_shutdown(void) {
    if (is_quit_claimed.exchange(true)) {
        shutdown_platform_wait_for_exit();
    }
    shutdown_clients();
    norns_log(stderr, "matron shutdown complete\n");
}
