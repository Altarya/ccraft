--Debugger
if os.getenv("LOCAL_LUA_DEBUGGER_VSCODE") == "1" then
    require("lldebugger").start()
end
require("resources/scripts/compat53/module")

--[[
    FFI Setup
]]
local ffi = require "ffi"
package.cpath = "src-client/?.h"
ffi.cdef [[
    typedef unsigned int ALuint;
    typedef struct ALCdevice_struct ALCdevice;
    typedef struct ALCcontext_struct ALCcontext;

    typedef struct {
        ALuint buffer;
        ALuint source;
        bool active;
    } soundObject;

    extern ALCdevice* audioDevice;
    extern ALCcontext* audioContext;
    extern soundObject beep;
    extern soundObject boop;

    void testPrint(char *_mess);
    int printf (const char *__restrict __format, ...);
    ALuint loadSound(const char* _filename, bool _is3D);
    ALuint guiSoundSource(ALuint _buffer);
    void soundPlay(ALuint _sound, float _volume, bool _loop);
    void soundStop(ALuint _sound);
    void soundFree(ALuint sound);
    void soundFreeAll();
]]
C = ffi.C
Ccast = ffi.cast
--Test FFI
C.printf("printf() ran\nStandard C library functions work\n")
C.testPrint(Ccast("char *", "testPrint() ran\nccraft custom functions work"))
C.soundPlay(C.beep.buffer, 1.0, false)
C.soundPlay(C.boop.buffer, 1.0, false)

--[[
    Lua Functions And Globals
]]



--[[
    Load other scripts
]]
