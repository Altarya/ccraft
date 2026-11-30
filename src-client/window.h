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

/* The game window */
extern SDL_Window *gameWindow;

/* The initialisation state of SDL for the main game window */
extern int sdl_init;

/* Initialises SDL and opens a window */
int SDLInit(SDL_Window** _window, int* _initState, const char* _windowName, uint _width, uint _height, SDL_WindowFlags _windowFlags);

/* Sets up bgfx with SDL's window */
bgfx_init_t setup_bgfx(SDL_Window* _window, uint _width, uint _height);

#endif