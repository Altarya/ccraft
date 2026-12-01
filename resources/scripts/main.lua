---@diagnostic disable: missing-parameter, param-type-mismatch
--Debugger
if os.getenv("LOCAL_LUA_DEBUGGER_VSCODE") == "1" then
    require("lldebugger").start()
end
require("resources/scripts/compat53/module")

--[[
    FFI Setup
]]
ffi = require "ffi"
package.cpath = "src-client/?.h"
ffi.cdef [[
    typedef unsigned int ALuint;
    typedef struct ALCdevice_struct ALCdevice;
    typedef struct ALCcontext_struct ALCcontext;

    typedef struct {
        ALuint buffer;
        ALuint source;
        bool active;
    } guiSound;

    extern ALCdevice* audioDevice;
    extern ALCcontext* audioContext;
    extern guiSound beep;
    extern guiSound boop;

    void testPrint(char *_mess);
    int printf (const char *__restrict __format, ...);
    ALuint loadSound(const char* _filename, bool _is3D);
    ALuint guiSoundSource(ALuint _buffer);
    void guiSoundPlay(ALuint _sound, float _volume, bool _loop);
    void guiSoundStop(ALuint _sound);
    void guiSoundFree(ALuint sound);
    void guiSoundFreeAll();
]]
--Test FFI
ffi.C.printf("printf() ran\nStandard C library functions work\n")
ffi.C.testPrint(ffi.cast("char *", "testPrint() ran\nccraft custom functions work"))
ffi.C.guiSoundPlay(ffi.C.beep.buffer, 1.0, false)
ffi.C.guiSoundPlay(ffi.C.boop.buffer, 1.0, false)

--[[
    Lua Functions And Globals
]]



--[[
    Load other scripts
]]
