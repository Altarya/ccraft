#include "commonHeaders.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

SDL_Window *window = NULL;
//SDL_Renderer *renderer = NULL;

int main() {

    int sdl_init = SDL_Init(SDL_INIT_VIDEO);
    if (!sdl_init) {
        SDL_Log("SDL_Init() Error: %s", SDL_GetError());
        return -1;
    }

    window = SDL_CreateWindow("ccraft", 1280, 720, 0);
    if (!window) {
        SDL_Log("SDL_CreateWindow() Error: %s", SDL_GetError());
        return -1;
    }

    /*renderer = SDL_CreateRenderer(window, NULL);
    if (!renderer) {
        SDL_Log("SDL_CreateRenderer() Error: %s", SDL_GetError());
        return -1;
    }*/

    if (sdl_init) {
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
            /*
            // clear the window to red fade color
            SDL_RenderClear(renderer);

            // set draw color to white
            SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255); // for SDL_RenderFillRect()

            // draw mouse rectangle
            SDL_RenderFillRect(renderer, &mouseRect);

            // draw everything to screen
            SDL_RenderPresent(renderer);*/
        }
    
    //SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    exit(0);
    }
}