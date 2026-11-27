#include "commonHeaders.h"

#ifdef SDL_VIDEO_DRIVER_X11
#include <X11/Xlib.h>
#endif

#ifdef SDL_VIDEO_DRIVER_WAYLAND
#include <wayland-client.h>
#endif
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_video.h>
#include <bgfx/c99/bgfx.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_video.h>

#include <bgfx/c99/bgfx.h>

#include <stdint.h>

#ifdef SDL_VIDEO_DRIVER_X11
#include <X11/Xlib.h>
#endif

#ifdef SDL_VIDEO_DRIVER_WAYLAND
#include <wayland-client.h>
#endif

void setup_bgfx(SDL_Window* _window)
{
    SDL_PropertiesID props = SDL_GetWindowProperties(_window);

    uint32_t width  = 1280;
	uint32_t height = 720;
	uint32_t reset  = BGFX_RESET_VSYNC;

	bgfx_init_t init;
	bgfx_init_ctor(&init);

	init.swapChain.width  = width;
	init.swapChain.height = height;

	init.platformData.type = (bgfx_native_window_handle_type_t)BGFX_RENDERER_TYPE_COUNT;

    const char* driver = SDL_GetCurrentVideoDriver();

    if (SDL_strcmp(driver, "x11") == 0)
    {
        init.swapChain.nwh = (void*)(uintptr_t)SDL_GetNumberProperty(
            props,
            SDL_PROP_WINDOW_X11_WINDOW_NUMBER,
            0
        );

        init.swapChain.ndt = SDL_GetPointerProperty(
            props,
            SDL_PROP_WINDOW_X11_DISPLAY_POINTER,
            NULL
        );
    }
    else if (SDL_strcmp(driver, "wayland") == 0)
    {
        init.swapChain.nwh = SDL_GetPointerProperty(
            props,
            SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER,
            NULL
        );

        init.swapChain.ndt = SDL_GetPointerProperty(
            props,
            SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER,
            NULL
        );
    }

    bgfx_init(&init);
    bgfx_reset(reset, &init.swapChain);
}

int main(int32_t _argc, char** _argv) {

    int sdl_init = SDL_Init(SDL_INIT_VIDEO);
    if (!sdl_init) {
        SDL_Log("SDL_Init() Error: %s", SDL_GetError());
        return -1;
    }

    SDL_Window *window = NULL;

    window = SDL_CreateWindow("ccraft", 1280, 720, 0);
    if (!window) {
        SDL_Log("SDL_CreateWindow() Error: %s", SDL_GetError());
        return -1;
    }

    if (sdl_init) {
        setup_bgfx(window);
        // Enable debug text.
        uint32_t debug  = BGFX_DEBUG_TEXT;
	    bgfx_set_debug(debug, (bgfx_frame_buffer_handle_t)BGFX_INVALID_HANDLE, 0);
        bgfx_set_view_clear(0
            , BGFX_CLEAR_COLOR|BGFX_CLEAR_DEPTH
            , 0x000000ff
            , 1.0f
            , 0
            );
        SDL_Event event;
        bool running = TRUE;

        SDL_FRect mouseRect;
        mouseRect.x = mouseRect.y = -1000; // ensure it's offscreen at startup
        mouseRect.w = mouseRect.h = 50;
        
        while (running) {
            while (SDL_PollEvent(&event)) {
                switch (event.type) {
                    case SDL_EVENT_QUIT: // triggered on window close
                        running = FALSE;
                        break;
                    case SDL_EVENT_KEY_DOWN: // triggered when user presses ESC key
                        if (event.key.key == SDLK_ESCAPE) {
                            running = FALSE;
                        }
                    case SDL_EVENT_MOUSE_MOTION:
                        mouseRect.x = event.motion.x - (mouseRect.w / 2.0f);
                        mouseRect.y = event.motion.y - (mouseRect.h / 2.0f);
                        break;
                }
            }

            // Set view 0 default viewport.
            bgfx_set_view_rect(0, 0, 0, (uint16_t)1280, (uint16_t)720, 0.0f, 1.0f);

            // This dummy draw call is here to make sure that view 0 is cleared
            // if no other draw calls are submitted to view 0.
            bgfx_encoder_t* encoder = bgfx_encoder_begin(true);
            bgfx_encoder_touch(encoder, 0);
            bgfx_encoder_end(encoder);

            bgfx_dbg_text_clear(0, false);

            bgfx_dbg_text_printf(0, 1, 0x0f, "Color can be changed with ANSI \x1b[9;me\x1b[10;ms\x1b[11;mc\x1b[12;ma\x1b[13;mp\x1b[14;me\x1b[0m code too.");

            bgfx_dbg_text_printf(80, 1, 0x0f, "\x1b[;0m    \x1b[;1m    \x1b[; 2m    \x1b[; 3m    \x1b[; 4m    \x1b[; 5m    \x1b[; 6m    \x1b[; 7m    \x1b[0m");
            bgfx_dbg_text_printf(80, 2, 0x0f, "\x1b[;8m    \x1b[;9m    \x1b[;10m    \x1b[;11m    \x1b[;12m    \x1b[;13m    \x1b[;14m    \x1b[;15m    \x1b[0m");

            bgfx_dbg_text_printf(0, 3, 0x1f, "No vibecoding! I did copy from the example tho, lmao");
            bgfx_dbg_text_printf(0, 4, 0x3f, "BGFX + SDL :D");

            // Advance to next frame. Rendering thread will be kicked to
            // process submitted rendering primitives.
            bgfx_frame(false);
        }

	bgfx_shutdown();
    SDL_DestroyWindow(window);
    SDL_Quit();
    exit(0);
    }
}