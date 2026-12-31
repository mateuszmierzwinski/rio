#include "sketch.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"

#define ASK_EVERY 200       /* instructions between two looks at `stopped` */
#define SLEEP_STEP_MS 20u   /* a delay is slept in steps, so a stop is not kept waiting */
#define LINE_ROOM 256u
#define STOP_WORD "stopped"

static const struct sketch_port *port_of(lua_State *L) {
    return *(const struct sketch_port **)lua_getextraspace(L);
}

void sketch_pad_fault(uint32_t pad, int error, char *out, size_t room) {
    if (error == -EPERM) {
        snprintf(out, room, "GPIO%u is not a pin of the header a program may use", pad);
    } else if (error == -EBUSY) {
        snprintf(out, room, "GPIO%u is in use by another program, or was not made an OUTPUT first", pad);
    } else {
        snprintf(out, room, "GPIO%u: %s", pad, strerror(-error));
    }
}

/* The pad named by argument `at`; a Lua error for a number that is none. */
static uint32_t pad_at(lua_State *L, int at) {
    lua_Integer pad = luaL_checkinteger(L, at);
    luaL_argcheck(L, pad >= 0 && pad < 64, at, "a pad is a number from 0 to 63");
    return (uint32_t)pad;
}

/* Raises a Lua error that says what was wrong with the pad, when rc is one. */
static void check_pad(lua_State *L, uint32_t pad, int rc) {
    char why[LINE_ROOM];
    if (rc < 0) {
        sketch_pad_fault(pad, rc, why, sizeof why);
        luaL_error(L, "%s", why);
    }
}

static int l_pin_mode(lua_State *L) {
    uint32_t pad = pad_at(L, 1);
    check_pad(L, pad, port_of(L)->mode(port_of(L)->self, pad, luaL_checkinteger(L, 2) != 0));
    return 0;
}

static int l_digital_write(lua_State *L) {
    uint32_t pad = pad_at(L, 1);
    bool high = lua_isboolean(L, 2) ? lua_toboolean(L, 2) != 0 : luaL_checkinteger(L, 2) != 0;
    check_pad(L, pad, port_of(L)->write(port_of(L)->self, pad, high));
    return 0;
}

static int l_digital_read(lua_State *L) {
    uint32_t pad = pad_at(L, 1);
    int level = port_of(L)->read(port_of(L)->self, pad);
    check_pad(L, pad, level);
    lua_pushinteger(L, level);
    return 1;
}

static int l_delay(lua_State *L) {
    const struct sketch_port *p = port_of(L);
    lua_Integer left = luaL_checkinteger(L, 1);
    while (left > 0) {
        uint32_t step = left > (lua_Integer)SLEEP_STEP_MS ? SLEEP_STEP_MS : (uint32_t)left;
        if (p->stopped(p->self)) {
            return luaL_error(L, STOP_WORD);
        }
        p->sleep_ms(p->self, step);
        left -= step;
    }
    return 0;
}

static int l_millis(lua_State *L) {
    lua_pushinteger(L, (lua_Integer)port_of(L)->now_ms(port_of(L)->self));
    return 1;
}

/* print: its arguments as text with a space between, one line to the port. */
static int l_print(lua_State *L) {
    char line[LINE_ROOM];
    size_t at = 0;
    for (int i = 1; i <= lua_gettop(L) && at + 1 < sizeof line; i++) {
        const char *text = luaL_tolstring(L, i, NULL);
        at += (size_t)snprintf(line + at, sizeof line - at, "%s%s", i > 1 ? " " : "", text);
        lua_pop(L, 1);
    }
    line[at < sizeof line ? at : sizeof line - 1] = '\0';
    port_of(L)->say(port_of(L)->self, line);
    return 0;
}

static void asked_to_stop(lua_State *L, lua_Debug *ar) {
    (void)ar;
    if (port_of(L)->stopped(port_of(L)->self)) {
        luaL_error(L, STOP_WORD);
    }
}

/* The words a sketch has, and nothing that reaches outside it. */
static void give_the_words(lua_State *L) {
    static const luaL_Reg words[] = {{"pinMode", l_pin_mode}, {"digitalWrite", l_digital_write},
                                     {"digitalRead", l_digital_read}, {"delay", l_delay},
                                     {"millis", l_millis}, {"print", l_print}, {NULL, NULL}};
    static const char *const taken_away[] = {"dofile", "loadfile", "load", "require", "collectgarbage"};
    luaL_requiref(L, LUA_GNAME, luaopen_base, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
    luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1);
    luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1);
    lua_pop(L, 4);
    for (size_t i = 0; i < sizeof taken_away / sizeof taken_away[0]; i++) {
        lua_pushnil(L);
        lua_setglobal(L, taken_away[i]);
    }
    for (const luaL_Reg *w = words; w->name != NULL; w++) {
        lua_register(L, w->name, w->func);
    }
    lua_pushinteger(L, 1), lua_setglobal(L, "OUTPUT");
    lua_pushinteger(L, 0), lua_setglobal(L, "INPUT");
    lua_pushinteger(L, 1), lua_setglobal(L, "HIGH");
    lua_pushinteger(L, 0), lua_setglobal(L, "LOW");
}

/* Calls the global function `name` if the program has one. 1: called, 0:
 * there is none, -1: it failed (the message is on the stack). */
static int call_if_there(lua_State *L, const char *name) {
    if (lua_getglobal(L, name) != LUA_TFUNCTION) {
        lua_pop(L, 1);
        return 0;
    }
    return lua_pcall(L, 0, 0, 0) == LUA_OK ? 1 : -1;
}

/* The message on the stack as the run's end: a stop is no fault. */
static enum sketch_end ended_by_message(lua_State *L, char *fault) {
    const char *message = lua_tostring(L, -1);
    if (message != NULL && strstr(message, STOP_WORD) != NULL) {
        return SKETCH_STOPPED;
    }
    snprintf(fault, SKETCH_FAULT, "%s", message != NULL ? message : "the program failed");
    return SKETCH_FAULTED;
}

/* init() once, then loop() until stopped or `loops` turns were made. */
static enum sketch_end run_the_program(lua_State *L, const struct sketch_port *port, uint32_t loops, char *fault) {
    int called;
    if (luaL_dostring(L, lua_tostring(L, -1)) != LUA_OK || call_if_there(L, "init") < 0) {
        return ended_by_message(L, fault);
    }
    for (uint32_t turn = 0; loops == 0 || turn < loops; turn++) {
        if (port->stopped(port->self)) {
            break;
        }
        called = call_if_there(L, "loop");
        if (called == 0) {
            return SKETCH_NO_LOOP;
        }
        if (called < 0) {
            return ended_by_message(L, fault);
        }
    }
    return SKETCH_STOPPED;
}

enum sketch_end sketch_run(const char *source, const struct sketch_port *port, uint32_t loops, char *fault) {
    lua_State *L = luaL_newstate();
    enum sketch_end end;
    fault[0] = '\0';
    if (L == NULL) {
        snprintf(fault, SKETCH_FAULT, "no memory for the interpreter");
        return SKETCH_FAULTED;
    }
    *(const struct sketch_port **)lua_getextraspace(L) = port;
    give_the_words(L);
    lua_sethook(L, asked_to_stop, LUA_MASKCOUNT, ASK_EVERY);
    lua_pushstring(L, source);
    end = run_the_program(L, port, loops, fault);
    lua_close(L);
    return end;
}
