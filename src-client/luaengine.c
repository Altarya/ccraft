#include "luaengine.h"

struct LuaEngine LuaVM = {
    .Lua = NULL,
    .GC = 0,
};

void testPrint(char *_mess) {
    SDL_Log("%s", _mess);
}

void fatalLuaError(lua_State *L) {
    char error[512];
    SDL_strlcpy(error, lua_tostring(L, -1), 512);
    SDL_Log("FATAL: Lua has encountered a FATAL error!\n %s", error);
    lua_close(L);
    exit(-2);
    return;
}

void nonFatalLuaError(lua_State *L) {
    char error[512];
    SDL_strlcpy(error, lua_tostring(L, -1), 512);
    SDL_Log("Lua has encountered an error!\n %s", error);
    return;
}

void doFileLua(char *path) {
    if (luaL_dofile(LuaVM.Lua, path) != LUA_OK) {
        fatalLuaError(LuaVM.Lua);
    }
}

void doFileLuaThread(lua_State *L, char *path) {
    lua_State *thread = lua_newthread(L);
    if (luaL_dofile(thread, path) != LUA_OK) {
        fatalLuaError(thread);
    }
}

void startLuaEngine() {
    SDL_Log("Starting Lua...");
    LuaVM.Lua = luaL_newstate();
    if (!LuaVM.Lua) {
        SDL_Log("FATAL: Lua failed to start!");
        exit(-1);
    } else {
        SDL_Log("Lua started successfullly");
    }
    luaL_openlibs(LuaVM.Lua);
    SDL_Log("Running lua dependencies...");
    doFileLua("resources/scripts/compat53/module.lua");
    doFileLua("resources/scripts/compat53/file_mt.lua");
    SDL_Log("Running main.lua...");
    doFileLua("resources/scripts/main.lua");
    //oFileLua("resources/scripts/test.lua");
}