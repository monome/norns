#include <cstdlib>
#include <signal.h>
#include <stdio.h>
#include <string.h>

#include "crone_main.h"
#include "events.h"
#include "matron_main.h"
#include "shutdown.h"

int main(int argc, char **argv) {
    // update.sh gates the final reboot on this. exiting 0 before any
    // jack/hardware init proves the new binary links
    if (argc > 1 && strcmp(argv[1], "--check") == 0) {
        printf("norns: --check ok\n");
        return 0;
    }

    signal(SIGPIPE, SIG_IGN);

    events_init(); // <-- must come first!

    if (norns_shutdown_listen() != 0) {
        return 1;
    }

    crone_main();
    std::atexit(norns_shutdown);
    matron_main(argc, argv);

    matron_cleanup();
    fflush(NULL);
    norns_shutdown();
    std::_Exit(0);
}
