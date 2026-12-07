--Debugger
if os.getenv("LOCAL_LUA_DEBUGGER_VSCODE") == "1" then
    require("lldebugger").start()
end
require("resources/scripts/compat53/module")

--[[
    FFI Setup
]]
local ffi = require "ffi"
ffi.cdef [[
    void testPrint(char *_mess);
    int printf (const char *__restrict __format, ...);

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
    void soundPlay(soundObject _sound, float _volume, bool _loop);
    void soundStop(soundObject _sound);
    void newSoundSource(soundObject *_sound);
    void updateSoundSource(ALuint _source, vec3 _pos, vec3 _vel);
    void updateSoundListener(vec3 _pos, vec3 _vel, ALfloat *_orientation);
    void soundFree(const soundObject *_sound);

    struct Mouse {
        vec2 position, delta, scrollPos, scrollDelta;
    };

    extern struct Mouse mouse;
    extern int sdl_init;
    extern bool gameIsRunning;
    extern uint64_t frames;
    extern uint64_t ticks;
    extern uint64_t lastFrame;
    extern uint64_t frameDelta;
    extern uint64_t lastSecond;
    extern uint64_t FPS;
    extern uint64_t TPS;
    extern uint64_t CUC;
    extern uint64_t AUC;
    extern uint64_t nanosecondsPerTick;
    extern uint64_t tickTime;
    extern uint64_t tickRemainder;
    extern uint64_t last;
    extern double frameDeltaMili;
    extern double frameDeltaSec;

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
    void setRmlDocElementProperty(void *_doc, const char *_class, const char *_property, const char *_value);
    void setRmlDocElementDisplay(void *_doc, const char *_class, bool _value);
    void rmlSetElementClass(void *_doc, const char *_id, const char *_className, int _enabled);
    void unloadRmlDoc(void *_doc);
    void closeMainMenu();
    void showMainMenu();

    struct Camera {
        mat4 view, proj, hudproj, hud;
        vec3 position, direction, up, right, movement;
        float pitch, yaw, fov, aspect, zNear, zFar, sensitivity;
        bool enableHUD, isAttached, controlEnabled;
        vec4 frustum[6];
        vec3 frustumBox[2];

        float roll;
        float rollSpeed;
        float rollAngle;

        float eyeHeight;
        float eyeHeightResponse;

        float bobPhase;
        float bobWeight;
        float bobVertical;
        float bobLateral;

        float landOffset;
        float landVelocity;

        float velocityPitch;
        float velocityPitchResponse;
        float velocityPitchScale;
    };
    extern struct Camera camera;

    double getCameraYaw(vec3 _dir);
    double getCameraPitch(vec3 _dir);
]]
C = ffi.C
Ccast = ffi.cast
---@diagnostic disable-next-line: undefined-field
NULL_POINTER = ffi.NULL
function Cstr (str)
    return Ccast("char *", str)
end
--Test FFI
C.printf("printf() ran\nStandard C library functions work\n")
C.testPrint(Cstr("testPrint() ran\nccraft custom functions work"))
C.soundPlay(C.beep, 0.25, false)
C.soundPlay(C.boop, 0.25, false)

--[[
    Lua Functions And Globals
]]



--[[
    Load other scripts
]]
