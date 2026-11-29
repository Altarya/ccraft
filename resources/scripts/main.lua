---@diagnostic disable: missing-parameter, param-type-mismatch
--[[
    Setup essential Lua functions and FFI bindings
]]

--Debugger
if os.getenv("LOCAL_LUA_DEBUGGER_VSCODE") == "1" then
    require("lldebugger").start()
end

--[[
    FFI Setup
]]
ffi = require "ffi"
package.cpath = "src-client/?.h"
ffi.cdef [[
    void testPrint(char *_mess);
    int printf (const char *__restrict __format, ...);
]]
--Test FFI
ffi.C.printf("printf() ran\nStandard C library functions work\n")
ffi.C.testPrint(ffi.cast("char *", "testPrint() ran\nccraft custom functions work"))

--[[
    Lua Functions And Globals
]]



--[[
    Load other scripts
]]
