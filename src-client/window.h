#ifndef WINDOWHED
#define WINDOWHED

#include "commonHeaders.h"

#include <SDL3/SDL_video.h>
#ifdef SDL_VIDEO_DRIVER_X11
#include <X11/Xlib.h>
#endif

#ifdef SDL_VIDEO_DRIVER_WAYLAND
#include <wayland-client.h>
#endif

struct Mouse {
    vec2 position, delta, scrollPos, scrollDelta;
};

extern struct Mouse mouse;
extern SDL_Window *gameWindow;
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
extern bool isVulkan;

int SDLInit(SDL_Window** _window, int* _initState, const char* _windowName, uint _width, uint _height, SDL_WindowFlags _windowFlags);
bgfx_init_t setup_bgfx(SDL_Window* _window, uint _width, uint _height);
bool windowSetAntialiasing(bool enabled);

#endif