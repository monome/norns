#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <lauxlib.h>
#include <lua.h>

#include "system_cmd.h"

#include "lua_shell.h"

typedef struct {
    luaL_Stream stream;
    system_cmd_pipe_t *pipe;
} popen_stream_t;

static int push_result(lua_State *l, const system_cmd_status_t *status) {
    if (status->result == SYSTEM_CMD_LOST) {
        errno = status->code;
        return luaL_fileresult(l, 0, NULL);
    }
    if (status->result == SYSTEM_CMD_OK) {
        lua_pushboolean(l, 1);
    } else {
        lua_pushnil(l);
    }
    lua_pushstring(l, status->signalled ? "signal" : "exit");
    lua_pushinteger(l, status->code);
    return 3;
}

static int _os_execute(lua_State *l) {
    const char *cmd = luaL_optstring(l, 1, NULL);
    if (cmd == NULL) {
        lua_pushboolean(l, 1);
        return 1;
    }
    system_cmd_status_t status;
    system_cmd_execute(cmd, &status);
    return push_result(l, &status);
}

static int _popen_close(lua_State *l) {
    popen_stream_t *p = (popen_stream_t *)luaL_checkudata(l, 1, LUA_FILEHANDLE);
    system_cmd_status_t status;
    system_cmd_pclose(p->pipe, &status);
    p->pipe = NULL;
    return push_result(l, &status);
}

static bool popen_mode_valid(const char *mode) {
    return (mode[0] == 'r' || mode[0] == 'w') && (mode[1] == '\0' || strcmp(mode + 1, "e") == 0);
}

static int _io_popen(lua_State *l) {
    const char *cmd = luaL_checkstring(l, 1);
    const char *mode = luaL_optstring(l, 2, "r");

    popen_stream_t *p = (popen_stream_t *)lua_newuserdata(l, sizeof(popen_stream_t));
    p->stream.f = NULL;
    p->stream.closef = NULL;
    p->pipe = NULL;
    luaL_setmetatable(l, LUA_FILEHANDLE);

    if (!popen_mode_valid(mode)) {
        errno = EINVAL;
        return luaL_fileresult(l, 0, cmd);
    }
    fflush(NULL);
    p->pipe = system_cmd_popen(cmd, mode[0] == 'w');
    if (p->pipe == NULL) {
        return luaL_fileresult(l, 0, cmd);
    }
    p->stream.f = system_cmd_pipe_file(p->pipe);
    p->stream.closef = &_popen_close;
    return 1;
}

void lua_shell_install(lua_State *l) {
    lua_getglobal(l, "os");
    if (lua_istable(l, -1)) {
        lua_pushcfunction(l, _os_execute);
        lua_setfield(l, -2, "execute");
    }
    lua_pop(l, 1);

    lua_getglobal(l, "io");
    if (lua_istable(l, -1)) {
        lua_pushcfunction(l, _io_popen);
        lua_setfield(l, -2, "popen");
    }
    lua_pop(l, 1);
}
