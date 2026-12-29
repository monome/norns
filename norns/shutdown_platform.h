// external stop notifications for application shutdown
#pragma once

// call once before other threads. returns 0 or -1. callbacks may block
// on_grace runs grace_ms after on_stop returns, both on a separate thread
int shutdown_platform_listen(unsigned grace_ms, void (*on_stop)(void), void (*on_grace)(void));

[[noreturn]] void shutdown_platform_wait_for_exit(void);
