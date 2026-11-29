#ifndef LUAENGINEHED
#define LUAENGINEHED
#include "commonHeaders.h"

#define LUA_USE_APICHECK
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
#include <lj_arch.h>
//#include <compat-5.3.h>
#include <luaconf.h>

struct LuaEngine {
    lua_State *Lua;
    uint_fast16_t GC;
};
extern struct LuaEngine LuaVM;

void testPrint(char *_mess);

void fatalLuaError(lua_State *L);

void nonFatalLuaError(lua_State *L);

void doFileLua(char *path);

void startLuaEngine();

#endif
