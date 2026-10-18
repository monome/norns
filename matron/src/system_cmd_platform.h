// platform-specific shell setup, system actions and worker names for system_cmd

#pragma once

#include <stdbool.h>
#include <stddef.h>

typedef struct {
    const char *argv[24];
    char text[4][128];
} system_cmd_launcher_t;

// the command and launch name of a named action, false for an unknown one.
// cmd may point into buf
extern bool system_cmd_platform_action(const char *action, char *buf, size_t len, const char **cmd, const char **unit);

// the argv that starts cmd outside norns under the name unit, so it outlives
// norns. false with why set when it cannot
extern bool system_cmd_platform_launcher(const char *cmd, const char *unit, system_cmd_launcher_t *out, const char **why);

// writes four argv entries, borrowing cmd
extern void system_cmd_platform_shell(const char *cmd, const char **argv);
extern void system_cmd_platform_thread_name(const char *name);
