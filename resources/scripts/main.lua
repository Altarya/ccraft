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
    void testPrint(char *_mess);
    int printf (const char *__restrict __format, ...);

    extern bool gameIsRunning;

    typedef enum {
        MAIN_MENU = 0,
        LOADING,
        INGAME,
    } gameStateList;

    typedef struct {
        void (*load)(void);
        void (*render)(void);
        void (*tick)(void);
        void (*input)(void*);
        void (*unload)(void);
    } gameScene;

    extern gameStateList gameState;
    extern gameScene gameSceneList[3];

    void *loadRmlDoc(char *_docName);
    void setRmlDocDisplay(void *_doc, bool _state);
    void unloadRmlDoc(void *_doc);
    void closeMainMenu();
    void showMainMenu();

    typedef int ivec2[2];
    typedef int ivec3[3];
    typedef int ivec4[4];

    typedef float vec2[2];
    typedef float vec3[3];
    typedef float vec4[4];
    typedef vec4 versor;
    typedef vec3 mat3[3];
    typedef vec2 mat3x2[3];
    typedef vec4 mat3x4[3];
    typedef vec2 mat2[2];
    typedef vec3 mat2x3[2];
    typedef vec4 mat2x4[2];
    typedef vec4 mat4[4];
    typedef vec2 mat4x2[4];
    typedef vec3 mat4x3[4];

    typedef char ALboolean;
    typedef char ALchar;
    typedef signed char ALbyte;
    typedef unsigned char ALubyte;
    typedef short ALshort;
    typedef unsigned short ALushort;
    typedef int ALint;
    typedef unsigned int ALuint;
    typedef int ALsizei;
    typedef int ALenum;
    typedef float ALfloat;
    typedef double ALdouble;
    typedef void ALvoid;
    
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

    soundObject loadSound(const char* _filename, bool _is3D);
    soundObject loadSound(const char* _filename, bool _is3D);
    void soundPlay(soundObject _sound, float _volume, bool _loop);
    void soundStop(soundObject _sound);
    void newSoundSource(soundObject *_sound);
    void updateSoundSource(ALuint _source, vec3 _pos, vec3 _vel);
    void updateSoundListener(vec3 _pos, vec3 _vel, ALfloat *_orientation);
    void soundFree(const soundObject *_sound);
]]
C = ffi.C
Ccast = ffi.cast
--Test FFI
C.printf("printf() ran\nStandard C library functions work\n")
C.testPrint(Ccast("char *", "testPrint() ran\nccraft custom functions work"))
C.soundPlay(C.beep, 1.0, false)
C.soundPlay(C.boop, 1.0, false)

--[[
    Lua Functions And Globals
]]



--[[
    Load other scripts
]]
