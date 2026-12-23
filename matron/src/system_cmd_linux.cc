#include <grp.h>
#include <pthread.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "system_cmd_platform.h"

typedef struct {
    const char *name;
    const char *cmd;  // NULL when the command is built at call time
    const char *unit; // systemd unit the command is started as
} system_action_t;

static const system_action_t system_actions[] = {
    {"shutdown", "sleep 0.5; sudo shutdown now", "norns-shutdown"},
    {"reset", "sudo systemctl restart norns-sclang.service norns-main.service", "norns-reset"},
    {"update", NULL, "norns-update"},
};

static void build_update_cmd(char *buf, size_t len) {
    const char *home = getenv("HOME");
    if (home == NULL || home[0] == '\0') {
        home = "/home/we";
    }
    snprintf(buf, len, "/bin/bash %s/norns/update/update.sh", home);
}

bool system_cmd_platform_action(const char *action, char *buf, size_t len, const char **cmd, const char **unit) {
    for (size_t i = 0; i < sizeof(system_actions) / sizeof(system_actions[0]); ++i) {
        const system_action_t *a = &system_actions[i];
        if (strcmp(a->name, action) != 0) {
            continue;
        }
        if (a->cmd != NULL) {
            *cmd = a->cmd;
        } else {
            build_update_cmd(buf, len);
            *cmd = buf;
        }
        *unit = a->unit;
        return true;
    }
    return false;
}

bool system_cmd_platform_launcher(const char *cmd, const char *unit, system_cmd_launcher_t *out, const char **why) {
    char *unit_arg = out->text[0];
    char *user_prop = out->text[1];
    char *group_prop = out->text[2];
    const size_t room = sizeof(out->text[0]);

    if ((size_t)snprintf(unit_arg, room, "--unit=%s", unit) >= room) {
        *why = "unit name too long";
        return false;
    }

    struct passwd *pw = getpwuid(getuid());
    if (pw != NULL) {
        snprintf(user_prop, room, "User=%s", pw->pw_name);
    } else {
        snprintf(user_prop, room, "User=%u", (unsigned)getuid());
    }
    struct group *gr = getgrgid(getgid());
    if (gr != NULL) {
        snprintf(group_prop, room, "Group=%s", gr->gr_name);
    } else {
        snprintf(group_prop, room, "Group=%u", (unsigned)getgid());
    }

    const char *const argv[] = {
        "/usr/bin/sudo", "-n", "/usr/bin/env", "SYSTEMD_LOG_COLOR=0",
        "systemd-run", "--no-block", "--collect", unit_arg,
        "-p", user_prop, "-p", group_prop, "--service-type=oneshot",
        "/bin/sh", "-c", cmd, NULL};
    memcpy(out->argv, argv, sizeof(argv));
    return true;
}

void system_cmd_platform_shell(const char *cmd, const char **argv) {
    argv[0] = "/bin/sh";
    argv[1] = "-c";
    argv[2] = cmd;
    argv[3] = NULL;
}

void system_cmd_platform_thread_name(const char *name) {
    pthread_setname_np(pthread_self(), name);
}
