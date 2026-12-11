// stop producers and finish their work before closing clients
#pragma once

// call once after events_init and before any thread is created. returns 0 or -1
int norns_shutdown_listen(void);
// call or register with atexit after crone_main returns.
void norns_shutdown(void);
