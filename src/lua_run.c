#include "lua_run.h"
#include "zb.h"
#include "ta.h"
#include <luajit-2.1/lua.h>
#include <luajit-2.1/lauxlib.h>
#include <luajit-2.1/lualib.h>
#include <stdio.h>

const char prelude[] = {
#embed "prelude.lua"
};

_Thread_local struct lua {
    lua_State *L;
    int run_ref;
} lua;

void print_lua_error(lua_State *L);

void run_lua(struct data *d, struct account *account, const char *path){
    if(lua_load_strategy(d, path) == 0) lua_run_strategy(account);
    lua_free_strategy();
}

int lua_load_strategy(struct data *d, const char *path){
    zb_set_data(d);

    lua_State *L = lua.L = luaL_newstate();
    if(!L){
        fprintf(stderr, "couldnt create lua state\n");
        return -1;
    }
    luaL_openlibs(L);

    // error handler at idx 1
    // adds the stack trace
    lua_getglobal(L, "debug");
    lua_getfield(L, -1, "traceback");
    lua_remove(L, -2);

    // prelude returns load which returns the run fn
    if(luaL_loadbuffer(L, prelude, sizeof(prelude), "=prelude") || lua_pcall(L, 0, 1, 1)){
        print_lua_error(L);
        return -1;
    }
    lua_pushstring(L, path);
    if(lua_pcall(L, 1, 1, 1)){
        print_lua_error(L);
        return -1;
    }
    lua.run_ref = luaL_ref(L, LUA_REGISTRYINDEX);
    return 0;
}

void lua_run_strategy(struct account *account){
    //run 1 backtest
    lua_State *L = lua.L;
    zb_init(zb_data(), account);

    lua_rawgeti(L, LUA_REGISTRYINDEX, lua.run_ref);
    if(lua_pcall(L, 0, 0, 1)) print_lua_error(L);

    ta_cleanup(NULL);
}

void lua_free_strategy(void){
    ta_cleanup(NULL);
    if(lua.L) lua_close(lua.L);
    lua = (struct lua){0};
}

void print_lua_error(lua_State *L){
    const char *msg = lua_tostring(L, -1);
    fprintf(stderr, "lua error: %s\n", msg ? msg : "(unknown)");
    lua_pop(L, 1);
}
