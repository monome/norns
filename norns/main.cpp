#include <signal.h>
#include <stdio.h>
#include <string.h>

#include "crone_main.h"
#include "matron_main.h"

int main(int argc, char **argv) {
    // update.sh gates the final reboot on this. exiting 0 before any
    // jack/hardware init proves the new binary links
    if (argc > 1 && strcmp(argv[1], "--check") == 0) {
        printf("norns: --check ok\n");
        return 0;
    }

    signal(SIGPIPE, SIG_IGN);

    crone_main();
    matron_main(argc, argv);

    matron_cleanup();
    crone_cleanup();
    return 0;
}
